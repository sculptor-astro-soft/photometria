/* Photometria — ventana «Estrellas dobles»: interferometría speckle con un video
 * (SER, AVI) o una serie de cuadros, con estrella de referencia opcional;
 * autocorrelación, imagen afortunada para el cuadrante, separación, ángulo de
 * posición y Δm con sus errores; medición directa para pares abiertos; escala y
 * orientación por la focal y el píxel o por la deriva de una estrella.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/doubles.h"
#include "../core/video.h"
#include "i18n.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static struct {
    GtkWidget *win, *name, *obj_lbl, *ref_lbl, *box, *lucky, *maxf, *focal, *pixel, *scale, *west, *mirror, *lambda, *aper;
    GtkWidget *dec, *fps, *date, *res, *msg, *area, *run;
    char *obj_path, *ref_path;
    PmSpeckle obj, ref;
    int have_obj, have_ref, busy, cancel;
    PmSpkResult r;
    double jd;                 /* instante medio de la doble */
    double drho, dang, ddm;    /* medición directa */
    int direct_ok;
} D;

static GtkWidget *spin(double lo, double hi, double st, int dg, double v, const char *tip)
{
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, st);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), dg);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), v);
    if (tip) gtk_widget_set_tooltip_text(s, tip);
    return s;
}

static double sv(GtkWidget *s) { return gtk_spin_button_get_value(GTK_SPIN_BUTTON(s)); }

static void set_msg(const char *t, int err)
{
    char *m = g_markup_printf_escaped(err ? "<span foreground='#c00000'>%s</span>" : "%s", t ? t : "");
    gtk_label_set_markup(GTK_LABEL(D.msg), m);
    g_free(m);
}

static GtkWidget *button(const char *t, const char *tip, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label(t);
    if (tip) gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, NULL);
    return b;
}

static void row(GtkWidget *t, int r, int col, const char *lab, GtkWidget *w)
{
    GtkWidget *l = gtk_label_new(lab);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, (guint)col, (guint)col + 1, (guint)r, (guint)r + 1, GTK_FILL, 0, 4, 1);
    gtk_table_attach(GTK_TABLE(t), w, (guint)col + 1, (guint)col + 2, (guint)r, (guint)r + 1, GTK_FILL | GTK_EXPAND, 0, 0, 1);
}

static GtkWidget *frame(const char *t, GtkWidget *child)
{
    GtkWidget *f = gtk_frame_new(t);
    gtk_container_set_border_width(GTK_CONTAINER(child), 4);
    gtk_container_add(GTK_CONTAINER(f), child);
    return f;
}

static void pump(void)
{
    while (gtk_events_pending()) gtk_main_iteration();
}

/* ---------- escala ---------- */

static void on_optics(void)
{
    double f = sv(D.focal), p = sv(D.pixel);
    if (f > 0 && p > 0) gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.scale), 206.264806 * p / f);
}

/* Corte de frecuencia en píxeles de la FFT: n · escala (rad) · D/λ. */
static double cutoff(int n)
{
    double sc = sv(D.scale) / 206264.806, dd = sv(D.aper) * 1e-3, lam = sv(D.lambda) * 1e-9;
    return n * sc * dd / lam;
}

/* λ/D en píxeles. */
static double res_px(void)
{
    return sv(D.lambda) * 1e-9 / (sv(D.aper) * 1e-3) * 206264.806 / sv(D.scale);
}

/* ---------- lectura de un video ---------- */

/* Cuadro i en un plano (si es color, la suma de los canales). */
static int frame_mono(PgVideo *v, int i, float *buf, float *mono)
{
    char m[256];
    int w = pg_video_width(v), h = pg_video_height(v), c = pg_video_channels(v);
    if (pg_video_read(v, i, buf, m, sizeof m)) return -1;
    size_t np = (size_t)w * h;
    if (c == 1) memcpy(mono, buf, sizeof(float) * np);
    else for (size_t k = 0; k < np; k++) mono[k] = buf[k] + buf[np + k] + buf[2 * np + k];
    return 0;
}

static int cmp_desc(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x < y) - (x > y);
}

/* Acumula el speckle de un video; con lucky > 0 también la imagen afortunada. */
static int accumulate(const char *path, PmSpeckle *s, int n, double lucky, double *jd_mid, const char *what)
{
    char m[400];
    PgVideo *v = pg_video_open(path, m, sizeof m);
    if (!v) { set_msg(m, 1); return -1; }
    pg_video_set_debayer(v, 0);
    int w = pg_video_width(v), h = pg_video_height(v), nf = pg_video_frames(v), c = pg_video_channels(v);
    int maxf = (int)sv(D.maxf);
    if (maxf > 0 && nf > maxf) nf = maxf;
    if (w < n || h < n) {
        snprintf(m, sizeof m, _("el cuadro (%d×%d) es más chico que el recorte (%d)"), w, h, n);
        set_msg(m, 1);
        pg_video_close(v);
        return -1;
    }
    float *buf = malloc(sizeof(float) * (size_t)w * h * c), *mono = malloc(sizeof(float) * (size_t)w * h);
    double *sharp = malloc(sizeof(double) * (size_t)nf), *cxs = malloc(sizeof(double) * (size_t)nf), *cys = malloc(sizeof(double) * (size_t)nf);
    pm_speckle_free(s);
    pm_speckle_init(s, n);
    double cx = w / 2.0, cy = h / 2.0;
    /* Primer cuadro: la estrella es lo más brillante. */
    if (frame_mono(v, 0, buf, mono) == 0) {
        double best = -INFINITY;
        for (int j = 2; j < h - 2; j++)
            for (int i = 2; i < w - 2; i++) {
                double t = 0;
                for (int dj = -2; dj <= 2; dj++) for (int di = -2; di <= 2; di++) t += mono[(size_t)(j + dj) * w + i + di];
                if (t > best) { best = t; cx = i; cy = j; }
            }
    }
    int ok = 0;
    for (int i = 0; i < nf && !D.cancel; i++) {
        if (frame_mono(v, i, buf, mono)) { sharp[i] = -1; continue; }
        pm_speckle_add(s, mono, w, h, &cx, &cy);
        cxs[i] = cx; cys[i] = cy;
        sharp[i] = lucky > 0 ? pm_frame_sharpness(mono, w, h, cx, cy, n) : 0;
        ok++;
        if (i % 25 == 0) {
            snprintf(m, sizeof m, _("%s: cuadro %d de %d"), what, i + 1, nf);
            set_msg(m, 0);
            pump();
        }
    }
    if (lucky > 0 && ok && !D.cancel) {
        double *srt = malloc(sizeof(double) * (size_t)nf);
        memcpy(srt, sharp, sizeof(double) * (size_t)nf);
        qsort(srt, (size_t)nf, sizeof *srt, cmp_desc);
        int keep = (int)fmax(1, ceil(nf * lucky / 100));
        double thr = srt[keep - 1];
        free(srt);
        for (int i = 0; i < nf && s->nlucky < keep && !D.cancel; i++) {
            if (sharp[i] < thr || sharp[i] < 0) continue;
            if (frame_mono(v, i, buf, mono)) continue;
            pm_speckle_lucky(s, mono, w, h, cxs[i], cys[i]);
            if (i % 50 == 0) pump();
        }
    }
    if (jd_mid) {
        double a = pg_video_frame_jd(v, 0), b = pg_video_frame_jd(v, nf - 1);
        *jd_mid = isfinite(a) && isfinite(b) ? 0.5 * (a + b) : pg_video_start_jd(v);
    }
    free(buf); free(mono); free(sharp); free(cxs); free(cys);
    pg_video_close(v);
    if (D.cancel) { set_msg(_("Cancelado."), 1); return -1; }
    return ok > 1 ? 0 : -1;
}

/* ---------- dibujo ---------- */

static void paint(cairo_t *cr, const double *img, int n, double x0, double y0, double size, int asinh_)
{
    if (!img) return;
    double lo = INFINITY, hi = -INFINITY;
    for (int k = 0; k < n * n; k++) {
        double v = img[k];
        if (asinh_ && hypot(k % n - n / 2, k / n - n / 2) < 2) continue;   /* el pico central de la autocorrelación tapa todo */
        lo = fmin(lo, v); hi = fmax(hi, v);
    }
    if (!(hi > lo)) return;
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, n, n);
    unsigned char *px = cairo_image_surface_get_data(s);
    int stride = cairo_image_surface_get_stride(s);
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            double t = (img[(size_t)(n - 1 - j) * n + i] - lo) / (hi - lo);
            t = fmax(0, fmin(1, t));
            if (asinh_) t = asinh(10 * t) / asinh(10);
            else t = sqrt(t);
            unsigned char g = (unsigned char)(255 * t);
            uint32_t *p = (uint32_t *)(px + j * stride) + i;
            *p = (uint32_t)g << 16 | (uint32_t)g << 8 | g;
        }
    cairo_surface_mark_dirty(s);
    cairo_save(cr);
    cairo_translate(cr, x0, y0);
    cairo_scale(cr, size / n, size / n);
    cairo_set_source_surface(cr, s, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_surface_destroy(s);
}

static gboolean on_expose(GtkWidget *w, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(w->window);
    int W = w->allocation.width, H = w->allocation.height;
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    double size = fmin((W - 30) / 2.0, H - 40);
    if (size < 40) { cairo_destroy(cr); return FALSE; }
    cairo_set_source_rgb(cr, 0.2, 0.2, 0.2);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 12);
    cairo_move_to(cr, 10, 16);
    cairo_show_text(cr, _("Autocorrelación"));
    cairo_move_to(cr, 20 + size, 16);
    cairo_show_text(cr, _("Imagen afortunada"));
    if (D.have_obj && D.r.acf) {
        int n = D.obj.n;
        paint(cr, D.r.acf, n, 10, 26, size, 1);
        /* los dos picos (el elegido con círculo lleno) */
        double k = size / n, a = D.r.ang * M_PI / 180;
        double dx = D.r.rho * cos(a), dy = D.r.rho * sin(a);
        cairo_set_line_width(cr, 1.5);
        for (int s = 1; s >= -1; s -= 2) {
            double x = 10 + (n / 2 + s * dx + 0.5) * k, y = 26 + (n - 1 - (n / 2 + s * dy) + 0.5) * k;
            cairo_set_source_rgb(cr, s > 0 ? 0.9 : 0.5, s > 0 ? 0.2 : 0.5, s > 0 ? 0.1 : 0.5);
            cairo_new_path(cr);
            cairo_arc(cr, x, y, fmax(5, 1.5 * k), 0, 2 * M_PI);
            cairo_stroke(cr);
        }
        const double *li = D.obj.nlucky ? D.obj.lucky : D.obj.saa;
        paint(cr, li, n, 20 + size, 26, size, 0);
        double x = 20 + size + (n / 2 + dx + 0.5) * k, y = 26 + (n - 1 - (n / 2 + dy) + 0.5) * k;
        cairo_set_source_rgb(cr, 0.9, 0.2, 0.1);
        cairo_new_path(cr);
        cairo_arc(cr, x, y, fmax(5, 1.5 * k), 0, 2 * M_PI);
        cairo_stroke(cr);
    } else {
        cairo_rectangle(cr, 10, 26, size, size);
        cairo_rectangle(cr, 20 + size, 26, size, size);
        cairo_set_source_rgb(cr, 0.85, 0.85, 0.85);
        cairo_stroke(cr);
    }
    cairo_destroy(cr);
    return FALSE;
}

/* ---------- resultados ---------- */

static double pa_of(double ang) { return pm_pa_from_image(ang, sv(D.west), gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.mirror))); }

static void show_results(void)
{
    GString *s = g_string_new(NULL);
    double sc = sv(D.scale), rl = res_px();
    if (D.r.ok) {
        double pa = pa_of(D.r.ang);
        g_string_append_printf(s, _("<b>ρ = %.2f″ ± %.2f</b> (%.2f px) · <b>θ = %.1f° ± %.1f</b>"), D.r.rho * sc, D.r.rho_err * sc, D.r.rho, pa, D.r.ang_err);
        if (isfinite(D.r.dm))
            g_string_append_printf(s, _(" · <b>Δm = %.2f</b> (%s)"), D.r.dm, D.r.dm_from_ref == 1 ? _("franjas con la referencia") :
                                   D.r.dm_from_ref == 2 ? _("franjas sin referencia") : _("de la imagen afortunada"));
        g_string_append_c(s, '\n');
        if (isfinite(D.jd)) g_string_append_printf(s, _("Época %.4f · "), pm_besselian_year(D.jd));
        g_string_append_printf(s, _("%d cuadros (%d en la imagen afortunada) · S/R del pico %.0f"), D.obj.nframes, D.obj.nlucky, D.r.snr);
        if (D.have_ref) g_string_append_printf(s, _(" · referencia: %d cuadros"), D.ref.nframes);
        g_string_append_printf(s, _("\nCuadrante: %.0f %% más luz del lado elegido en la imagen afortunada"), 100 * D.r.quad);
        if (D.r.quad < 0.15) g_string_append(s, _(" <span foreground='#a05000'>(dudoso: puede estar a 180°)</span>"));
        if (D.r.rho < rl) g_string_append_printf(s, _("\n<span foreground='#a05000'>Por debajo de λ/D (%.1f px): el pico puede ser un artefacto.</span>"), rl);
        if (D.r.snr < 5) g_string_append(s, _("\n<span foreground='#a05000'>Pico débil: hacen falta más cuadros o una referencia.</span>"));
    }
    if (D.direct_ok) {
        g_string_append_printf(s, _("\nMedición directa en la imagen afortunada (pares abiertos): ρ = %.2f″, θ = %.1f°"), D.drho * sc, pa_of(D.dang));
        if (isfinite(D.ddm)) g_string_append_printf(s, _(", Δm = %.2f"), D.ddm);
    }
    gtk_label_set_markup(GTK_LABEL(D.res), s->str);
    g_string_free(s, TRUE);
    gtk_widget_queue_draw(D.area);
}

static void solve(void)
{
    if (!D.have_obj) return;
    pm_spk_result_free(&D.r);
    PmSpkParams p;
    pm_spk_defaults(&p);
    int n = D.obj.n;
    p.fc = cutoff(n);
    if (p.fc > n / 2.0) p.fc = n / 2.0;
    p.rmin = fmax(2.5, 0.8 * res_px());
    char m[256];
    if (pm_speckle_solve(&D.obj, D.have_ref ? &D.ref : NULL, &p, &D.r, m, sizeof m)) set_msg(m, 1);
    const double *li = D.obj.nlucky ? D.obj.lucky : D.obj.saa;
    /* Directa solo para pares abiertos: más de 3 λ/D, donde la compañera no es un anillo de difracción. */
    D.direct_ok = pm_double_direct(li, n, fmax(3, 3 * res_px()), &D.drho, &D.dang, &D.ddm) == 0 && D.drho > 3 * res_px() &&
                  (!isfinite(D.ddm) || D.ddm < 5);
    show_results();
}

static void on_param(void) { if (D.have_obj && !D.busy) solve(); else show_results(); }

static void choose(char **path, GtkWidget *lbl, const char *title)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(title, GTK_WINDOW(D.win), GTK_FILE_CHOOSER_ACTION_OPEN, GTK_STOCK_CANCEL,
                                                GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    GtkFileFilter *f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("Videos y cuadros (SER, AVI, FITS, lista .txt)"));
    const char *pat[] = { "*.ser", "*.SER", "*.avi", "*.AVI", "*.fit", "*.fits", "*.fts", "*.FIT", "*.txt", NULL };
    for (int i = 0; pat[i]; i++) gtk_file_filter_add_pattern(f, pat[i]);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        g_free(*path);
        *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        char m[400], d[200];
        PgVideo *v = pg_video_open(*path, m, sizeof m);
        if (v) {
            pg_video_describe(v, d, sizeof d);
            char *b = g_path_get_basename(*path);
            char *t = g_strdup_printf("%s\n%s", b, d);
            gtk_label_set_text(GTK_LABEL(lbl), t);
            g_free(t); g_free(b);
            double jd = pg_video_start_jd(v);
            if (lbl == D.obj_lbl && isfinite(jd)) {
                char e[32];
                snprintf(e, sizeof e, "%.4f", pm_besselian_year(jd));
                gtk_entry_set_text(GTK_ENTRY(D.date), e);
            }
            pg_video_close(v);
        } else { set_msg(m, 1); g_free(*path); *path = NULL; }
    }
    gtk_widget_destroy(fc);
}

static void on_obj(GtkButton *b, gpointer d) { choose(&D.obj_path, D.obj_lbl, _("Video o cuadros de la doble")); }
static void on_ref(GtkButton *b, gpointer d) { choose(&D.ref_path, D.ref_lbl, _("Video o cuadros de la estrella de referencia")); }
static void on_noref(GtkButton *b, gpointer d)
{
    g_free(D.ref_path);
    D.ref_path = NULL;
    D.have_ref = 0;
    gtk_label_set_text(GTK_LABEL(D.ref_lbl), _("Sin referencia: se resta el halo de la autocorrelación."));
    on_param();
}

static void on_run(GtkButton *b, gpointer d)
{
    if (D.busy) { D.cancel = 1; return; }
    if (!D.obj_path) { set_msg(_("Elegí primero el video de la doble."), 1); return; }
    D.busy = 1;
    D.cancel = 0;
    gtk_button_set_label(GTK_BUTTON(D.run), _("Cancelar"));
    int n = 32 << gtk_combo_box_get_active(GTK_COMBO_BOX(D.box));
    D.have_obj = accumulate(D.obj_path, &D.obj, n, sv(D.lucky), &D.jd, _("Doble")) == 0;
    D.have_ref = D.have_obj && D.ref_path && accumulate(D.ref_path, &D.ref, n, 0, NULL, _("Referencia")) == 0;
    if (!isfinite(D.jd)) {
        /* fecha escrita a mano: año besseliano */
        const char *t = gtk_entry_get_text(GTK_ENTRY(D.date));
        double y = g_ascii_strtod(t, NULL);
        if (y > 1800) D.jd = 2415020.31352 + (y - 1900) * 365.242198781;
    }
    D.busy = 0;
    gtk_button_set_label(GTK_BUTTON(D.run), _("Procesar"));
    if (D.have_obj) { set_msg(NULL, 0); solve(); }
}

/* ---------- calibración por deriva ---------- */

static void drift_from(const char *path)
{
    char m[400];
    PgVideo *v = pg_video_open(path, m, sizeof m);
    if (!v) { set_msg(m, 1); return; }
    pg_video_set_debayer(v, 0);
    int w = pg_video_width(v), h = pg_video_height(v), nf = pg_video_frames(v), c = pg_video_channels(v);
    double fps = pg_video_fps(v) > 0 ? pg_video_fps(v) : sv(D.fps), jd0 = pg_video_frame_jd(v, 0);
    float *buf = malloc(sizeof(float) * (size_t)w * h * c), *mono = malloc(sizeof(float) * (size_t)w * h);
    double *t = malloc(sizeof(double) * (size_t)nf), *x = malloc(sizeof(double) * (size_t)nf), *y = malloc(sizeof(double) * (size_t)nf);
    int k = 0;
    for (int i = 0; i < nf; i++) {
        if (frame_mono(v, i, buf, mono)) continue;
        /* estrella: el máximo suavizado; centroide 7×7 sobre la mediana */
        double best = -INFINITY;
        int bx = 0, by = 0;
        for (int j = 2; j < h - 2; j += 1)
            for (int ii = 2; ii < w - 2; ii++) {
                double s = mono[(size_t)j * w + ii] + mono[(size_t)j * w + ii - 1] + mono[(size_t)j * w + ii + 1] + mono[(size_t)(j - 1) * w + ii] + mono[(size_t)(j + 1) * w + ii];
                if (s > best) { best = s; bx = ii; by = j; }
            }
        if (bx < 5 || by < 5 || bx >= w - 5 || by >= h - 5) continue;     /* saliendo del cuadro */
        double sx = 0, sy = 0, sw = 0, bg = mono[(size_t)(by - 5) * w + bx - 5];
        for (int j = by - 3; j <= by + 3; j++)
            for (int ii = bx - 3; ii <= bx + 3; ii++) { double q = mono[(size_t)j * w + ii] - bg; if (q > 0) { sx += q * ii; sy += q * j; sw += q; } }
        if (sw <= 0) continue;
        double jd = pg_video_frame_jd(v, i);
        t[k] = isfinite(jd) && isfinite(jd0) ? (jd - jd0) * 86400 : i / fps;
        x[k] = sx / sw; y[k] = sy / sw;
        k++;
        if (i % 50 == 0) pump();
    }
    pg_video_close(v);
    double sc, aw, rms;
    if (k >= 5 && pm_drift_fit(t, x, y, k, sv(D.dec), &sc, &aw, &rms) == 0) {
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.scale), sc);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.west), aw);
        snprintf(m, sizeof m, _("Deriva con %d cuadros: %.4f ″/px, oeste a %.2f° en la imagen (rms %.2f px)."), k, sc, aw, rms);
        set_msg(m, 0);
    } else set_msg(_("No se pudo seguir la estrella en la deriva (hacen falta 5 cuadros con la estrella adentro)."), 1);
    free(buf); free(mono); free(t); free(x); free(y);
    on_param();
}

static void on_drift(GtkButton *b, gpointer d)
{
    char *path = NULL;
    GtkWidget *lbl = gtk_label_new("");
    choose(&path, lbl, _("Video de la deriva (motor apagado)"));
    gtk_widget_destroy(lbl);
    if (path) drift_from(path);
    g_free(path);
}

/* ---------- guardar y ver ---------- */

static void open_array(const double *a, int n, const char *name)
{
    PmImage *im = pm_image_new(n, n, 1);
    for (int k = 0; k < n * n; k++) im->data[k] = (float)a[k];
    pm_image_set_path(im, name);
    pm_open_image(im, PM_PRESET_AUTO);
}

static void on_view(GtkButton *b, gpointer d)
{
    if (!D.have_obj || !D.r.acf) return;
    int n = D.obj.n;
    open_array(D.r.acf, n, "autocorrelacion");
    open_array(D.obj.nlucky ? D.obj.lucky : D.obj.saa, n, "imagen_afortunada");
    double *ps = malloc(sizeof(double) * (size_t)n * n);
    for (int k = 0; k < n * n; k++) ps[k] = log10(fmax(D.obj.ps[k] / D.obj.nframes, 1e-30));
    open_array(ps, n, "espectro_de_potencia_log");
    free(ps);
}

static void on_save(GtkButton *b, gpointer d)
{
    if (!D.r.ok) { set_msg(_("Todavía no hay una medición."), 1); return; }
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Agregar la medición a una tabla"), GTK_WINDOW(D.win), GTK_FILE_CHOOSER_ACTION_SAVE,
                                                GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "dobles.csv");
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        int fresh = !g_file_test(p, G_FILE_TEST_EXISTS);
        FILE *o = fopen(p, "a");
        if (o) {
            double sc = sv(D.scale);
            if (fresh) fprintf(o, "nombre,epoca,rho_arcsec,rho_err,theta_grados,theta_err,dm,cuadros,referencia,escala_arcsec_px,oeste_grados,espejada,cuadrante,archivo\n");
            char *bn = D.obj_path ? g_path_get_basename(D.obj_path) : g_strdup("");
            fprintf(o, "\"%s\",%.4f,%.3f,%.3f,%.2f,%.2f,%.2f,%d,%d,%.5f,%.2f,%d,%.2f,\"%s\"\n", gtk_entry_get_text(GTK_ENTRY(D.name)),
                    isfinite(D.jd) ? pm_besselian_year(D.jd) : NAN, D.r.rho * sc, D.r.rho_err * sc, pa_of(D.r.ang), D.r.ang_err, D.r.dm,
                    D.obj.nframes, D.have_ref, sc, sv(D.west), gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.mirror)), D.r.quad, bn);
            g_free(bn);
            fclose(o);
            pm_status(1, _("Medición agregada a %s"), p);
        } else pm_status(0, _("no se pudo escribir «%s»"), p);
        g_free(p);
    }
    gtk_widget_destroy(fc);
}

/* ---------- construcción ---------- */

static void build(void)
{
    D.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(D.win), _("Estrellas dobles: speckle — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(D.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(D.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(D.win), 1060, 680);
    g_signal_connect(D.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *hp = gtk_hpaned_new();
    gtk_container_add(GTK_CONTAINER(D.win), hp);
    GtkWidget *lv = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(lv), 4);

    /* doble */
    GtkWidget *ov = gtk_vbox_new(FALSE, 3);
    GtkWidget *nt = gtk_table_new(1, 2, FALSE);
    D.name = gtk_entry_new();
    gtk_widget_set_tooltip_text(D.name, _("Designación (WDS, descubridor), para la tabla"));
    row(nt, 0, 0, _("Nombre"), D.name);
    gtk_box_pack_start(GTK_BOX(ov), nt, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ov), button(_("Video o cuadros…"), _("SER, AVI sin comprimir, una imagen de una serie numerada o una lista .txt; cuadros de pocos milisegundos"), G_CALLBACK(on_obj)), FALSE, FALSE, 0);
    D.obj_lbl = gtk_label_new(_("Sin video."));
    gtk_misc_set_alignment(GTK_MISC(D.obj_lbl), 0, 0);
    gtk_box_pack_start(GTK_BOX(ov), D.obj_lbl, FALSE, FALSE, 0);
    GtkWidget *pt = gtk_table_new(3, 4, FALSE);
    D.box = gtk_combo_box_new_text();
    const char *bs[] = { "32", "64", "128", "256" };
    for (int i = 0; i < 4; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(D.box), bs[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(D.box), 1);
    gtk_widget_set_tooltip_text(D.box, _("Lado del recorte alrededor de la estrella (px): unas 3 veces la separación más el baile de la imagen"));
    D.lucky = spin(0, 100, 1, 0, 10, _("Porcentaje de cuadros más nítidos para la imagen afortunada (cuadrante y pares abiertos)"));
    D.maxf = spin(0, 1e6, 100, 0, 0, _("Cuadros a usar como máximo (0: todos)"));
    D.date = gtk_entry_new();
    gtk_widget_set_tooltip_text(D.date, _("Época (año besseliano) si el video no trae la fecha"));
    row(pt, 0, 0, _("Recorte (px)"), D.box);
    row(pt, 0, 2, _("Afortunada (%)"), D.lucky);
    row(pt, 1, 0, _("Cuadros máx."), D.maxf);
    row(pt, 1, 2, _("Época"), D.date);
    gtk_box_pack_start(GTK_BOX(ov), pt, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lv), frame(_("Doble"), ov), FALSE, FALSE, 0);

    /* referencia */
    GtkWidget *rv = gtk_vbox_new(FALSE, 3);
    GtkWidget *rh = gtk_hbox_new(TRUE, 3);
    gtk_box_pack_start(GTK_BOX(rh), button(_("Video de referencia…"), _("Una estrella simple de brillo parecido, cerca en el cielo y tomada justo antes o después, con la misma cámara y exposición"), G_CALLBACK(on_ref)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(rh), button(_("Sin referencia"), NULL, G_CALLBACK(on_noref)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(rv), rh, FALSE, FALSE, 0);
    D.ref_lbl = gtk_label_new(_("Sin referencia: se resta el halo de la autocorrelación."));
    gtk_label_set_line_wrap(GTK_LABEL(D.ref_lbl), TRUE);
    gtk_misc_set_alignment(GTK_MISC(D.ref_lbl), 0, 0);
    gtk_box_pack_start(GTK_BOX(rv), D.ref_lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lv), frame(_("Estrella de referencia"), rv), FALSE, FALSE, 0);

    /* escala */
    GtkWidget *st = gtk_table_new(5, 4, FALSE);
    D.focal = spin(10, 50000, 10, 0, 1200, _("Distancia focal efectiva (mm), con Barlow si hay"));
    D.pixel = spin(0.5, 50, 0.01, 2, 1.45, _("Tamaño del píxel (µm)"));
    D.scale = spin(0.001, 100, 0.001, 4, 0.2493, _("Escala (″/px): de la focal y el píxel, o medida con la deriva"));
    D.west = spin(-360, 360, 0.1, 2, 0, _("Ángulo en la imagen hacia donde se mueve una estrella con el motor apagado (°, desde +x)"));
    D.mirror = gtk_check_button_new_with_label(_("Imagen espejada"));
    gtk_widget_set_tooltip_text(D.mirror, _("Con una diagonal (un espejo) la imagen queda espejada; conviene verificarlo con una doble conocida"));
    D.dec = spin(-90, 90, 0.5, 1, -30, _("Declinación de la estrella de la deriva (°)"));
    D.fps = spin(0.1, 1000, 1, 1, 30, _("Cuadros por segundo, si el video de la deriva no trae los tiempos"));
    D.lambda = spin(300, 1100, 10, 0, 600, _("Longitud de onda efectiva (nm) del filtro"));
    D.aper = spin(10, 5000, 1, 0, 80, _("Diámetro del objetivo (mm)"));
    row(st, 0, 0, _("Focal (mm)"), D.focal);
    row(st, 0, 2, _("Píxel (µm)"), D.pixel);
    row(st, 1, 0, _("Escala (″/px)"), D.scale);
    row(st, 1, 2, _("Oeste (°)"), D.west);
    row(st, 2, 0, _("λ (nm)"), D.lambda);
    row(st, 2, 2, _("D (mm)"), D.aper);
    row(st, 3, 0, _("δ deriva (°)"), D.dec);
    row(st, 3, 2, _("Cuadros/s"), D.fps);
    gtk_table_attach(GTK_TABLE(st), D.mirror, 0, 2, 4, 5, GTK_FILL, 0, 4, 1);
    gtk_table_attach(GTK_TABLE(st), button(_("Medir con una deriva…"), _("Un video de una estrella cruzando el campo con el motor apagado: da la escala y la dirección del oeste"), G_CALLBACK(on_drift)), 2, 4, 4, 5, GTK_FILL, 0, 4, 1);
    gtk_box_pack_start(GTK_BOX(lv), frame(_("Escala y orientación"), st), FALSE, FALSE, 0);
    g_signal_connect(D.focal, "value-changed", G_CALLBACK(on_optics), NULL);
    g_signal_connect(D.pixel, "value-changed", G_CALLBACK(on_optics), NULL);
    GtkWidget *ps[] = { D.scale, D.west, D.lambda, D.aper };
    for (int i = 0; i < 4; i++) g_signal_connect(ps[i], "value-changed", G_CALLBACK(on_param), NULL);
    g_signal_connect(D.mirror, "toggled", G_CALLBACK(on_param), NULL);

    D.run = button(_("Procesar"), _("Espectro de potencia promedio, autocorrelación (Labeyrie 1970) e imagen afortunada"), G_CALLBACK(on_run));
    gtk_box_pack_start(GTK_BOX(lv), D.run, FALSE, FALSE, 0);
    D.msg = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(D.msg), TRUE);
    gtk_misc_set_alignment(GTK_MISC(D.msg), 0, 0);
    gtk_widget_set_size_request(D.msg, 380, -1);
    gtk_box_pack_start(GTK_BOX(lv), D.msg, FALSE, FALSE, 0);

    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(sw), lv);
    gtk_widget_set_size_request(sw, 420, -1);
    gtk_paned_pack1(GTK_PANED(hp), sw, FALSE, FALSE);

    GtkWidget *right = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(right), 4);
    D.area = gtk_drawing_area_new();
    gtk_widget_set_size_request(D.area, 560, 300);
    g_signal_connect(D.area, "expose-event", G_CALLBACK(on_expose), NULL);
    gtk_box_pack_start(GTK_BOX(right), D.area, TRUE, TRUE, 0);
    D.res = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(D.res), TRUE);
    gtk_label_set_selectable(GTK_LABEL(D.res), TRUE);
    gtk_misc_set_alignment(GTK_MISC(D.res), 0, 0);
    gtk_widget_set_size_request(D.res, 560, -1);
    gtk_box_pack_start(GTK_BOX(right), D.res, FALSE, FALSE, 0);
    GtkWidget *bh = gtk_hbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Abrir como imágenes"), _("La autocorrelación, la imagen afortunada y el espectro de potencia como imágenes, para mirarlas con la mirilla"), G_CALLBACK(on_view)), FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bh), button(_("Agregar a la tabla…"), _("Agrega la medición a un CSV (se crea si no existe)"), G_CALLBACK(on_save)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), bh, FALSE, FALSE, 0);
    gtk_paned_pack2(GTK_PANED(hp), right, TRUE, FALSE);
    gtk_widget_show_all(hp);
    D.jd = NAN;
}

void pm_dobles_window(void)
{
    if (!D.win) build();
    gtk_widget_show(D.win);
    gtk_window_present(GTK_WINDOW(D.win));
}
