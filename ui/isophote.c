/* Photometria — isofotas: ventana con las curvas de nivel alrededor de una
 * estrella (o núcleo, galaxia, cometa) y curvas sobre toda la imagen.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/contour.h"
#include "../core/load.h"
#include "../core/filter.h"
#include "i18n.h"

#include <math.h>
#include <string.h>

#define MAXLEV 24

static struct {
    GtkWidget *win, *area, *info, *size, *nlev, *logc, *kmin, *fill, *smooth;
    PmWin *src;
    double x, y;            /* centro pedido */
    double cx, cy;          /* centro usado */
    int x0, y0, bw, bh;     /* caja */
    float *box;
    double lev[MAXLEV], bg, sig;
    int nl;
    PmContours ct;
} I;

static void colormap(double t, double *r, double *g, double *b)
{
    /* azul → cian → verde → amarillo → rojo */
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    double k = t * 4;
    int s = (int)k;
    double f = k - s;
    switch (s) {
    case 0: *r = 0; *g = f; *b = 1; break;
    case 1: *r = 0; *g = 1; *b = 1 - f; break;
    case 2: *r = f; *g = 1; *b = 0; break;
    case 3: *r = 1; *g = 1 - f; *b = 0; break;
    default: *r = 1; *g = 0; *b = 0; break;
    }
}

static void draw(cairo_t *cr, int W, int H)
{
    cairo_set_source_rgb(cr, 0.1, 0.1, 0.12);
    cairo_paint(cr);
    if (!I.box || I.bw < 2) return;
    double z = fmin((double)(W - 20) / I.bw, (double)(H - 20) / I.bh);
    double ox = (W - z * I.bw) / 2, oy = (H - z * I.bh) / 2;
    int fill = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(I.fill));
    /* fondo: imagen con asinh, o bandas de color */
    double top = I.nl ? I.lev[I.nl - 1] - I.bg : 1, soft = I.sig > 0 ? I.sig * 3 : 1;
    for (int j = 0; j < I.bh; j++)
        for (int i = 0; i < I.bw; i++) {
            double v = I.box[(size_t)j * I.bw + i] - I.bg, r, g, b;
            if (isnan(v)) { r = g = b = 0; }
            else if (fill) {
                int k = -1;
                for (int l = 0; l < I.nl; l++) if (v + I.bg > I.lev[l]) k = l;
                if (k < 0) r = g = b = 0.08;
                else colormap(I.nl > 1 ? (double)k / (I.nl - 1) : 1, &r, &g, &b);
            } else {
                double t = asinh(fmax(v, 0) / soft) / asinh(fmax(top, 1) / soft);
                r = g = b = t < 0 ? 0 : t > 1 ? 1 : t;
            }
            cairo_set_source_rgb(cr, r, g, b);
            /* y hacia arriba, como en la vista */
            cairo_rectangle(cr, ox + i * z, oy + (I.bh - 1 - j) * z, z + 0.5, z + 0.5);
            cairo_fill(cr);
        }
    cairo_set_line_width(cr, fill ? 1.0 : 1.4);
    for (int s = 0; s < I.ct.n; s++) {
        double r, g, b;
        if (fill) r = g = b = 0;
        else colormap(I.nl > 1 ? (double)I.ct.lev[s] / (I.nl - 1) : 1, &r, &g, &b);
        cairo_set_source_rgb(cr, r, g, b);
        const float *p = I.ct.xy + 4 * (size_t)s;
        cairo_move_to(cr, ox + (p[0] - I.x0) * z, oy + (I.bh - (p[1] - I.y0)) * z);
        cairo_line_to(cr, ox + (p[2] - I.x0) * z, oy + (I.bh - (p[3] - I.y0)) * z);
        cairo_stroke(cr);
    }
    /* centro */
    double px = ox + (I.cx - I.x0) * z, py = oy + (I.bh - (I.cy - I.y0)) * z;
    cairo_set_source_rgba(cr, 1, 1, 1, 0.8);
    cairo_set_line_width(cr, 1);
    cairo_move_to(cr, px - 5, py); cairo_line_to(cr, px + 5, py);
    cairo_move_to(cr, px, py - 5); cairo_line_to(cr, px, py + 5);
    cairo_stroke(cr);
    /* barra de escala */
    PmImage *img = I.src && g_list_find(A.wins, I.src) ? I.src->doc->img : NULL;
    double sc = img ? pm_arcsec_per_px(img, NULL) : 0;
    int npx = I.bw >= 40 ? 10 : 5;
    char t[40];
    if (sc > 0) snprintf(t, sizeof t, "%d px = %.1f″", npx, npx * sc); else snprintf(t, sizeof t, "%d px", npx);
    cairo_set_source_rgb(cr, 0.9, 0.9, 0.9);
    cairo_move_to(cr, 10, H - 8); cairo_line_to(cr, 10 + npx * z, H - 8);
    cairo_stroke(cr);
    cairo_set_font_size(cr, 10);
    cairo_move_to(cr, 14 + npx * z, H - 5);
    cairo_show_text(cr, t);
}

static gboolean on_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    draw(cr, wd->allocation.width, wd->allocation.height);
    cairo_destroy(cr);
    return TRUE;
}

/* Forma de cada isofota: área, radio equivalente, elipticidad y ángulo por
 * segundos momentos de los píxeles por encima del nivel (dentro de la caja). */
static void shapes(char *out, size_t len)
{
    PmImage *img = I.src->doc->img;
    double sc = pm_arcsec_per_px(img, NULL);
    size_t n = 0;
    n += snprintf(out + n, len - n, "%-4s %10s %8s %9s %6s %6s\n", "", _("sobre fondo"), _("área px"), sc > 0 ? _("r_eq ″") : _("r_eq px"), "e", "AP°");
    for (int l = I.nl - 1; l >= 0 && n < len; l--) {
        double s = 0, sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
        int a = 0;
        for (int j = 0; j < I.bh; j++)
            for (int i = 0; i < I.bw; i++) {
                double v = I.box[(size_t)j * I.bw + i];
                if (!(v > I.lev[l])) continue;
                double x = I.x0 + i + 0.5, y = I.y0 + j + 0.5, w = 1;
                s += w; sx += w * x; sy += w * y; sxx += w * x * x; syy += w * y * y; sxy += w * x * y;
                a++;
            }
        if (a < 3) continue;
        double mx = sx / s, my = sy / s, cxx = sxx / s - mx * mx, cyy = syy / s - my * my, cxy = sxy / s - mx * my;
        double tr = cxx + cyy, det = cxx * cyy - cxy * cxy, dd = sqrt(fmax(0, tr * tr / 4 - det));
        double l1 = tr / 2 + dd, l2 = tr / 2 - dd;
        double e = l1 > 0 ? 1 - sqrt(fmax(l2, 0) / l1) : 0;
        /* ángulo del eje mayor desde +y (norte si la imagen está con el norte arriba), hacia +x */
        double pa = 90 - 0.5 * atan2(2 * cxy, cxx - cyy) * 180 / M_PI;
        pa = fmod(pa + 180, 180);
        double req = sqrt(a / M_PI);
        n += snprintf(out + n, len - n, "%-4d %10.5g %8d %9.2f %6.3f %6.1f\n", l + 1, I.lev[l] - I.bg, a, sc > 0 ? req * sc : req, e, pa);
    }
}

static void recompute(void)
{
    if (!I.src || !g_list_find(A.wins, I.src)) return;
    PmImage *img = I.src->doc->img;
    int c = img->nchan == 3 ? 1 : 0;
    int half = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(I.size)) / 2;
    I.cx = I.x; I.cy = I.y;
    pm_centroid(img, c, &I.cx, &I.cy, A.phot.r_ap, A.phot.r_in, A.phot.r_out);
    I.x0 = (int)floor(I.cx) - half; I.y0 = (int)floor(I.cy) - half;
    int x1 = I.x0 + 2 * half + 1, y1 = I.y0 + 2 * half + 1;
    if (I.x0 < 0) I.x0 = 0;
    if (I.y0 < 0) I.y0 = 0;
    if (x1 > img->w) x1 = img->w;
    if (y1 > img->h) y1 = img->h;
    I.bw = x1 - I.x0; I.bh = y1 - I.y0;
    g_free(I.box);
    I.box = g_new(float, (size_t)(I.bw > 0 ? I.bw : 1) * (I.bh > 0 ? I.bh : 1));
    const float *p = pm_plane(img, c);
    double peak = -INFINITY;
    for (int j = 0; j < I.bh; j++)
        for (int i = 0; i < I.bw; i++) {
            float v = p[(size_t)(I.y0 + j) * img->w + I.x0 + i];
            I.box[(size_t)j * I.bw + i] = v;
            if (v > peak) peak = v;
        }
    int ns;
    if (!pm_sky_annulus(img, c, I.cx, I.cy, fmin(half * 0.8, A.phot.r_in), fmax(half, A.phot.r_out), PM_SKY_MEDIAN, &I.bg, &I.sig, &ns)) {
        PmStats st;
        pm_stats_image(img, c, &st);
        I.bg = st.bg; I.sig = st.bg_sigma;
    }
    int nl = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(I.nlev));
    I.nl = pm_contour_levels(I.bg, I.sig, peak, gtk_spin_button_get_value(GTK_SPIN_BUTTON(I.kmin)), nl,
                             gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(I.logc)), I.lev);
    pm_contours_free(&I.ct);
    double sm = gtk_spin_button_get_value(GTK_SPIN_BUTTON(I.smooth));
    if (I.nl && sm > 0) {
        float *z = g_new(float, (size_t)I.bw * I.bh);
        pm_gauss_plane(I.box, z, I.bw, I.bh, sm);
        pm_contours_grid(z, I.bw, I.bh, I.x0, I.y0, I.lev, I.nl, &I.ct);
        g_free(z);
    } else if (I.nl) pm_contours_grid(I.box, I.bw, I.bh, I.x0, I.y0, I.lev, I.nl, &I.ct);
    char sh[2400], t[3000];
    sh[0] = '\0';
    if (I.nl) shapes(sh, sizeof sh);
    snprintf(t, sizeof t, _("%s · centro (%.2f, %.2f) · fondo %.6g ± %.4g · %d niveles %s desde %.1f σ\n%s"),
             pm_image_name(img), I.cx + 0.5, I.cy + 0.5, I.bg, I.sig, I.nl,
             gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(I.logc)) ? _("logarítmicos") : "lineales",
             gtk_spin_button_get_value(GTK_SPIN_BUTTON(I.kmin)), I.nl ? sh : _("No hay señal por encima del umbral."));
    gtk_label_set_text(GTK_LABEL(I.info), t);
    gtk_widget_queue_draw(I.area);
}

static void on_change(GtkWidget *w, gpointer d) { recompute(); }

static void on_png(GtkButton *b, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Guardar las isofotas (PNG)"), GTK_WINDOW(I.win), GTK_FILE_CHOOSER_ACTION_SAVE,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "isofotas.png");
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 800, 800);
        cairo_t *cr = cairo_create(s);
        draw(cr, 800, 800);
        cairo_destroy(cr);
        if (cairo_surface_write_to_png(s, p) != CAIRO_STATUS_SUCCESS) pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), p);
        else pm_status(1, _("Isofotas guardadas en %s"), p);
        cairo_surface_destroy(s);
        g_free(p);
    }
    gtk_widget_destroy(fc);
}

static GtkWidget *spin(GtkWidget *box, const char *l, double lo, double hi, double st, double v, int dg, const char *tip)
{
    gtk_box_pack_start(GTK_BOX(box), gtk_label_new(l), FALSE, FALSE, 2);
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, st);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), dg);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), v);
    if (tip) gtk_widget_set_tooltip_text(s, tip);
    g_signal_connect(s, "value-changed", G_CALLBACK(on_change), NULL);
    gtk_box_pack_start(GTK_BOX(box), s, FALSE, FALSE, 0);
    return s;
}

static void build(void)
{
    I.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(I.win), _("Isofotas — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(I.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(I.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(I.win), 560, 720);
    g_signal_connect(I.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(I.win), vb);
    I.area = gtk_drawing_area_new();
    gtk_widget_set_size_request(I.area, 420, 420);
    g_signal_connect(I.area, "expose-event", G_CALLBACK(on_expose), NULL);
    gtk_box_pack_start(GTK_BOX(vb), I.area, TRUE, TRUE, 0);
    GtkWidget *hb = gtk_hbox_new(FALSE, 3);
    I.size = spin(hb, _("Caja"), 9, 401, 2, 41, 0, _("Lado de la región en píxeles"));
    I.nlev = spin(hb, _("Niveles"), 2, MAXLEV, 1, 8, 0, NULL);
    I.kmin = spin(hb, _("Desde σ"), 1, 100, 0.5, 3, 1, _("Nivel más bajo, en σ del fondo"));
    I.smooth = spin(hb, _("Suav."), 0, 10, 0.5, 0, 1, _("Suavizado gaussiano σ en px antes de trazar (solo las curvas)"));
    I.logc = gtk_check_button_new_with_label(_("Log"));
    gtk_widget_set_tooltip_text(I.logc, _("Niveles igualmente espaciados en magnitudes"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(I.logc), TRUE);
    g_signal_connect(I.logc, "toggled", G_CALLBACK(on_change), NULL);
    gtk_box_pack_start(GTK_BOX(hb), I.logc, FALSE, FALSE, 2);
    I.fill = gtk_check_button_new_with_label(_("Bandas"));
    gtk_widget_set_tooltip_text(I.fill, _("Rellenar entre isofotas con colores"));
    g_signal_connect(I.fill, "toggled", G_CALLBACK(on_change), NULL);
    gtk_box_pack_start(GTK_BOX(hb), I.fill, FALSE, FALSE, 2);
    GtkWidget *png = gtk_button_new_with_label(_("PNG…"));
    g_signal_connect(png, "clicked", G_CALLBACK(on_png), NULL);
    gtk_box_pack_end(GTK_BOX(hb), png, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);
    I.info = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(I.info), 0, 0);
    gtk_label_set_selectable(GTK_LABEL(I.info), TRUE);
    PangoFontDescription *fd = pango_font_description_from_string("Monospace 8");
    gtk_widget_modify_font(I.info, fd);
    pango_font_description_free(fd);
    gtk_box_pack_start(GTK_BOX(vb), I.info, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
}

void pm_isophote_show(PmWin *w, double x, double y)
{
    if (!w) return;
    if (!I.win) build();
    I.src = w; I.x = x; I.y = y;
    gtk_widget_show(I.win);
    gtk_window_present(GTK_WINDOW(I.win));
    recompute();
    pm_log("isophotes", "file=%s x=%.2f y=%.2f niveles=%d", w->doc->img->path ? w->doc->img->path : "-", I.cx + 0.5, I.cy + 0.5, I.nl);
}

/* ---------- isofotas sobre la imagen ---------- */

void pm_isophote_overlay_dialog(void)
{
    PmWin *w = A.active;
    if (!w) { pm_message(GTK_MESSAGE_INFO, _("Abrí una imagen.")); return; }
    static int n = 10, lg = 1, mode = 0;
    static double kmin = 3, smooth = 1;
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Isofotas sobre la imagen"), GTK_WINDOW(A.window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        _("Mapa…"), 2, _("Quitar"), 1, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, _("Dibujar"), GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    GtkWidget *t = gtk_table_new(5, 2, FALSE);
    GtkWidget *cm = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(cm), _("Entre el negro y el blanco de la vista"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(cm), _("Sobre el fondo, en σ"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(cm), mode);
    gtk_widget_set_tooltip_text(cm, _("«Entre el negro y el blanco» sirve para todo, también planetas y Luna sobre cielo negro (sin ruido de fondo)"));
    gtk_table_attach(GTK_TABLE(t), gtk_label_new(_("Niveles entre")), 0, 1, 4, 5, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), cm, 1, 2, 4, 5, GTK_FILL, 0, 4, 2);
    gtk_container_set_border_width(GTK_CONTAINER(t), 6);
    GtkWidget *sn = gtk_spin_button_new_with_range(2, MAXLEV, 1), *sk = gtk_spin_button_new_with_range(1, 1000, 0.5);
    GtkWidget *ss = gtk_spin_button_new_with_range(0, 20, 0.5);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(ss), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ss), smooth);
    gtk_widget_set_tooltip_text(ss, _("Gaussiana antes de trazar: las isofotas débiles quedan limpias (0 = sin suavizar)"));
    gtk_table_attach(GTK_TABLE(t), gtk_label_new(_("Suavizado σ (px)")), 0, 1, 3, 4, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), ss, 1, 2, 3, 4, GTK_FILL, 0, 4, 2);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(sn), n);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(sk), kmin);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(sk), 1);
    GtkWidget *cl = gtk_check_button_new_with_label(_("Niveles logarítmicos (igual paso en magnitudes)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(cl), lg);
    gtk_table_attach(GTK_TABLE(t), gtk_label_new(_("Niveles")), 0, 1, 0, 1, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), sn, 1, 2, 0, 1, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), gtk_label_new(_("El más bajo (σ del fondo)")), 0, 1, 1, 2, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), sk, 1, 2, 1, 2, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), cl, 0, 2, 2, 3, GTK_FILL, 0, 4, 2);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), t, FALSE, FALSE, 0);
    gtk_entry_set_activates_default(GTK_ENTRY(sn), TRUE);
    gtk_entry_set_activates_default(GTK_ENTRY(sk), TRUE);
    gtk_widget_show_all(dlg);
    int r = gtk_dialog_run(GTK_DIALOG(dlg));
    n = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(sn));
    kmin = gtk_spin_button_get_value(GTK_SPIN_BUTTON(sk));
    lg = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(cl));
    smooth = gtk_spin_button_get_value(GTK_SPIN_BUTTON(ss));
    mode = gtk_combo_box_get_active(GTK_COMBO_BOX(cm));
    gtk_widget_destroy(dlg);
    if (r == 2) { pm_contourmap_window(); return; }
    if (r != GTK_RESPONSE_OK && r != 1) return;
    PmContours *old = w->iso;
    w->iso = NULL;
    if (old) { pm_contours_free(old); g_free(old); }
    w->iso_nl = 0;
    if (r == GTK_RESPONSE_OK) {
        PmImage *img = w->doc->img;
        int c = img->nchan == 3 ? 1 : 0;
        PmStats st;
        pm_stats_image(img, c, &st);
        double lev[MAXLEV];
        int nl;
        if (mode == 0)
            nl = pm_contour_levels_range(w->disp.black + 0.05 * (w->disp.white - w->disp.black), w->disp.white, n, lg, lev);
        else nl = pm_contour_levels(st.bg, st.bg_sigma, st.max, kmin, n, lg, lev);
        if (!nl) { pm_message(GTK_MESSAGE_INFO, _("No hay señal por encima de %.1f σ."), kmin); return; }
        PmContours *ct = g_new0(PmContours, 1);
        GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
        gdk_window_set_cursor(A.window->window, cur);
        gdk_cursor_unref(cur);
        while (gtk_events_pending()) gtk_main_iteration();
        if (smooth > 0) {
            float *z = g_try_new(float, (size_t)img->w * img->h), *in = g_try_new(float, (size_t)img->w * img->h);
            if (z && in) {
                const float *p = pm_plane(img, c);
                for (size_t i = 0; i < (size_t)img->w * img->h; i++) in[i] = isnan(p[i]) ? (float)st.bg : p[i];
                pm_gauss_plane(in, z, img->w, img->h, smooth);
                pm_contours_grid(z, img->w, img->h, 0, 0, lev, nl, ct);
            } else pm_contours(img, c, 0, 0, img->w, img->h, lev, nl, ct);
            g_free(z);
            g_free(in);
        } else pm_contours(img, c, 0, 0, img->w, img->h, lev, nl, ct);
        gdk_window_set_cursor(A.window->window, NULL);
        w->iso = ct;
        w->iso_nl = nl;
        pm_status(1, _("Isofotas: %d niveles de %.6g a %.6g, suavizado %.1f px (%d segmentos). Mayús+O para quitarlas."), nl, lev[0], lev[nl - 1], smooth, ct->n);
    }
    for (GList *l = A.wins; l; l = l->next) gtk_widget_queue_draw(((PmWin *)l->data)->area);
}

/* Dibujo sobre la vista (lo llama view.c). */
void pm_isophote_draw(PmWin *w, cairo_t *cr)
{
    PmContours *ct = w->iso;
    if (!ct || !ct->n) return;
    cairo_set_line_width(cr, 1);
    int last = -1;
    for (int s = 0; s < ct->n; s++) {
        const float *p = ct->xy + 4 * (size_t)s;
        double ax, ay, bx, by;
        pm_image_to_view(w->doc->img, &w->view, p[0], p[1], &ax, &ay);
        pm_image_to_view(w->doc->img, &w->view, p[2], p[3], &bx, &by);
        if ((ax < 0 && bx < 0) || (ay < 0 && by < 0) || (ax > w->bw && bx > w->bw) || (ay > w->bh && by > w->bh)) continue;
        if (ct->lev[s] != last) {
            if (last >= 0) cairo_stroke(cr);
            last = ct->lev[s];
            double r, g, b;
            if (A.night) { r = 0.5 + 0.5 * last / fmax(1, w->iso_nl - 1); g = b = 0; }
            else colormap(w->iso_nl > 1 ? (double)last / (w->iso_nl - 1) : 1, &r, &g, &b);
            cairo_set_source_rgb(cr, r, g, b);
        }
        cairo_move_to(cr, ax, ay);
        cairo_line_to(cr, bx, by);
    }
    if (last >= 0) cairo_stroke(cr);
}

void pm_isophote_forget(PmWin *w)
{
    pm_contourmap_forget(w);
    if (I.src == w) I.src = NULL;
    if (w->iso) { pm_contours_free(w->iso); g_free(w->iso); w->iso = NULL; }
}
