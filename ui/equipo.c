/* Photometria — ventana «Cámara y óptica»: caracterización de la cámara con
 * flats, bias y darks (ganancia, ruido de lectura, linealidad, pozo lleno,
 * corriente oscura), mapa de FWHM y elipticidad en el campo y mapa de viñeteo.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "../core/camchar.h"
#include "../core/contour.h"
#include "../core/load.h"
#include "../core/fits.h"
#include "i18n.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

enum { K_FLAT = 0, K_BIAS, K_DARK, K_NONE };
static const char *const kname[] = { "Flat", "Bias", "Dark", "—" };

static struct {
    GtkWidget *win, *nb;
    /* cámara */
    GtkListStore *ls;
    GtkWidget *tv, *cam_txt, *use_cfg;
    PmPlot *ptc, *lin;
    PmCamResult cam;
    int cam_ok;
    /* campo */
    GtkWidget *f_area, *f_txt, *f_gx;
    PmFieldMap fm;
    int fm_ok, fw, fh;
    double fsc;
    /* viñeteo */
    GtkWidget *v_area, *v_txt;
    PmVignette vg;
    int vg_ok, vw, vh;
    PmContours vct;
    double vlev[12];
    int vnl;
} E;

/* ---------- cámara ---------- */

enum { C_PATH, C_NAME, C_KIND, C_EXP, C_TEMP, C_N };

static void add_file(const char *path)
{
    PmImage *img = NULL;
    char msg[300];
    PmHeader *h = NULL;
    int w, hh, nc;
    /* solo la cabecera: la imagen se lee al analizar */
    if (pm_fits_read_header(path, &h, &w, &hh, &nc, msg, sizeof msg) != PM_OK) {
        if (pm_load(path, &img, msg, sizeof msg) != 0) { pm_status(1, "%s: %s", path, msg); return; }
        h = pm_header_copy(img->hdr);
        pm_image_free(img);
    }
    PmImage tmp = { 0 };
    tmp.hdr = h;
    tmp.path = (char *)path;
    const char *k = pm_image_kind(&tmp);
    /* IMAGETYP = LIGHT en flats tomados como luz: manda el nombre del archivo */
    if (!strcmp(k, "Light") || !strcmp(k, "Master")) {
        char *low = g_ascii_strdown(path, -1), *b = strrchr(low, '/');
        b = b ? b + 1 : low;
        if (strstr(b, "flat")) k = "Flat";
        else if (strstr(b, "bias") || strstr(b, "offset") || strstr(b, "zero")) k = "Bias";
        else if (strstr(b, "dark")) k = "Dark";
        g_free(low);
    }
    int kind = !strcmp(k, "Flat") ? K_FLAT : !strcmp(k, "Bias") ? K_BIAS : !strcmp(k, "Dark") ? K_DARK : K_NONE;
    double e = NAN, t = NAN;
    if (!pm_header_get_double(h, "EXPTIME", &e)) pm_header_get_double(h, "EXPOSURE", &e);
    if (!pm_header_get_double(h, "CCD-TEMP", &t)) pm_header_get_double(h, "CCDTEMP", &t);
    char es[24] = "—", ts[24] = "—";
    if (isfinite(e)) snprintf(es, sizeof es, "%g", e);
    if (isfinite(t)) snprintf(ts, sizeof ts, "%.1f", t);
    char *base = g_path_get_basename(path);
    GtkTreeIter it;
    gtk_list_store_append(E.ls, &it);
    gtk_list_store_set(E.ls, &it, C_PATH, path, C_NAME, base, C_KIND, kname[kind], C_EXP, es, C_TEMP, ts, -1);
    g_free(base);
    pm_header_free(h);
}

static void on_add(GtkButton *b, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Flats, bias y darks"), GTK_WINDOW(E.win), GTK_FILE_CHOOSER_ACTION_OPEN,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(fc), TRUE);
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        GSList *l = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(fc));
        for (GSList *p = l; p; p = p->next) { add_file(p->data); g_free(p->data); }
        g_slist_free(l);
    }
    gtk_widget_destroy(fc);
}

static void on_add_open(GtkButton *b, gpointer d)
{
    for (GList *l = A.docs; l; l = l->next) {
        PmDoc *doc = l->data;
        if (doc->img->path && g_file_test(doc->img->path, G_FILE_TEST_EXISTS)) add_file(doc->img->path);
    }
}

static void on_remove(GtkButton *b, gpointer d)
{
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(E.tv));
    GList *rows = gtk_tree_selection_get_selected_rows(sel, NULL);
    for (GList *r = g_list_last(rows); r; r = r->prev) {
        GtkTreeIter it;
        if (gtk_tree_model_get_iter(GTK_TREE_MODEL(E.ls), &it, r->data)) gtk_list_store_remove(E.ls, &it);
    }
    for (GList *r = rows; r; r = r->next) gtk_tree_path_free(r->data);
    g_list_free(rows);
}

static void on_kind_edited(GtkCellRendererText *c, gchar *path, gchar *text, gpointer d)
{
    GtkTreeIter it;
    if (gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(E.ls), &it, path)) gtk_list_store_set(E.ls, &it, C_KIND, text, -1);
}

/* El recuadro central (el doble del que se mide), para no tener todo en memoria. */
static PmImage *load_center(const char *path, char *msg, size_t len)
{
    PmImage *img = NULL;
    if (pm_load(path, &img, msg, len) != 0) return NULL;
    int L = MIN(img->w / 2, img->h / 2);
    if (L > 512) L = 512;
    int S = 2 * L;
    if (S < 32 || S >= MIN(img->w, img->h)) return img;
    int x0 = (img->w - S) / 2, y0 = (img->h - S) / 2;
    PmImage *o = pm_image_new(S, S, img->nchan);
    if (!o) { pm_image_free(img); return NULL; }
    for (int c = 0; c < img->nchan; c++)
        for (int y = 0; y < S; y++)
            memcpy(pm_plane(o, c) + (size_t)y * S, pm_plane(img, c) + (size_t)(y0 + y) * img->w + x0, sizeof(float) * S);
    pm_header_free(o->hdr);
    o->hdr = pm_header_copy(img->hdr);
    pm_image_free(img);
    return o;
}

static void cam_text(void)
{
    PmCamResult *r = &E.cam;
    GString *g = g_string_new(NULL);
    g_string_append_printf(g, _("Recuadro medido: %s px (del centro)\n\n"), r->region);
    if (r->bias_level == 0 && r->read_var == 0) g_string_append(g, _("Sin bias: se supone nivel 0 y ruido de lectura 0. La ganancia vale si los flats\nestán bien expuestos; el ruido de lectura no se mide.\n"));
    else g_string_append_printf(g, _("Nivel de bias        %10.1f ADU\n"), r->bias_level);
    if (isfinite(r->gain)) g_string_append_printf(g, _("Ganancia             %10.3f ± %.3f e⁻/ADU\n"), r->gain, isfinite(r->gain_err) ? r->gain_err : 0);
    g_string_append_printf(g, _("Ruido de lectura     %10.2f ADU"), r->read_noise_adu);
    if (isfinite(r->read_noise_e)) g_string_append_printf(g, "  = %.2f e⁻", r->read_noise_e);
    g_string_append_printf(g, "%s\n", r->have_bias_pair ? "" : _("  (un solo bias: incluye el patrón fijo)"));
    if (isfinite(r->full_well_adu)) {
        g_string_append_printf(g, _("Saturación (meseta)  %10.0f ADU sobre el bias"), r->full_well_adu);
        if (isfinite(r->full_well_e)) g_string_append_printf(g, "  = %.0f e⁻", r->full_well_e);
        g_string_append_c(g, '\n');
        if (isfinite(r->read_noise_e) && isfinite(r->full_well_e) && r->read_noise_e > 0)
            g_string_append_printf(g, _("Rango dinámico       %10.0f  (%.1f dB, %.1f bits)\n"), r->full_well_e / r->read_noise_e,
                                   20 * log10(r->full_well_e / r->read_noise_e), log2(r->full_well_e / r->read_noise_e));
    } else g_string_append(g, _("Saturación           no se llegó: faltan flats más largos\n"));
    if (isfinite(r->lin_max_dev)) g_string_append_printf(g, _("Linealidad           %10.2f %% de desvío máximo (5–80 %% del pozo)\n"), r->lin_max_dev);
    if (r->ndark) {
        g_string_append_printf(g, _("Corriente oscura     %10.4f ADU/s/px"), r->dark_rate_adu);
        if (isfinite(r->dark_rate_e)) g_string_append_printf(g, "  = %.4f e⁻/s/px", r->dark_rate_e);
        g_string_append_c(g, '\n');
        if (isfinite(r->dark_doubling)) g_string_append_printf(g, _("Se duplica cada      %10.1f °C\n"), r->dark_doubling);
        if (isfinite(r->hot_frac)) g_string_append_printf(g, _("Píxeles calientes    %10.3f %% (más de 5σ en el dark más largo)\n"), 100 * r->hot_frac);
    }
    g_string_append(g, _("\nPares de flats (señal, varianza de la diferencia / 2):\n"));
    for (int i = 0; i < r->npt; i++)
        g_string_append_printf(g, "  t = %-7g  S = %9.1f  σ² = %10.2f%s\n", r->pt[i].exptime, r->pt[i].signal, r->pt[i].var,
                               isfinite(r->pt[i].var) ? (r->pt[i].used ? "" : _("  (no entra en el ajuste)")) : _("  (sin par)"));
    gtk_label_set_text(GTK_LABEL(E.cam_txt), g->str);
    g_string_free(g, TRUE);
}

static void cam_plots(void)
{
    PmCamResult *r = &E.cam;
    double x[128], y[128], fx[2], fy[2], lx[128], ly[128];
    int n = 0, nl = 0;
    double smax = 1;
    for (int i = 0; i < r->npt; i++) {
        if (isfinite(r->pt[i].var) && r->pt[i].signal > 0 && r->pt[i].var > 0) { x[n] = log10(r->pt[i].signal); y[n++] = log10(r->pt[i].var); }
        if (isfinite(r->pt[i].exptime)) { lx[nl] = r->pt[i].exptime; ly[nl++] = r->pt[i].signal; }
        smax = fmax(smax, r->pt[i].signal);
    }
    pm_plot_clear(E.ptc);
    pm_plot_set(E.ptc, 0, x, y, n, PM_PLOT_LINEPOINTS, 0.1, 0.3, 0.75, _("medido"));
    if (isfinite(r->gain)) {
        /* modelo: σ² = S/g + σ²_lectura */
        double mx[60], my[60];
        int m = 0;
        for (int i = 0; i < 60; i++) {
            double S = pow(10, 0.5 + i * (log10(smax) - 0.5) / 59);
            mx[m] = log10(S); my[m++] = log10(S / r->gain + r->read_var);
        }
        pm_plot_set(E.ptc, 1, mx, my, m, PM_PLOT_LINE, 0.85, 0.35, 0.05, _("ruido de fotones + lectura"));
    }
    pm_plot_labels(E.ptc, _("log₁₀ señal (ADU)"), _("log₁₀ varianza (ADU²)"));
    snprintf(E.ptc->title, sizeof E.ptc->title, "%s", _("Curva de transferencia de fotones"));
    pm_plot_redraw(E.ptc);
    pm_plot_clear(E.lin);
    pm_plot_set(E.lin, 0, lx, ly, nl, PM_PLOT_POINTS, 0.1, 0.3, 0.75, _("flats"));
    if (isfinite(r->lin_slope) && nl) {
        double t1 = 0;
        for (int i = 0; i < nl; i++) t1 = fmax(t1, lx[i]);
        /* recta por los puntos lineales (se dibuja por el origen y la pendiente) */
        double a = 0, cnt = 0;
        for (int i = 0; i < nl; i++) if (ly[i] < 0.8 * (isfinite(r->full_well_adu) ? r->full_well_adu : INFINITY)) { a += ly[i] - r->lin_slope * lx[i]; cnt++; }
        a = cnt ? a / cnt : 0;
        fx[0] = 0; fy[0] = a; fx[1] = t1; fy[1] = a + r->lin_slope * t1;
        pm_plot_set(E.lin, 1, fx, fy, 2, PM_PLOT_LINE, 0.85, 0.35, 0.05, _("recta"));
    }
    pm_plot_labels(E.lin, _("exposición (s)"), _("señal (ADU)"));
    snprintf(E.lin->title, sizeof E.lin->title, "%s", _("Linealidad"));
    pm_plot_redraw(E.lin);
}

static void on_analyze(GtkButton *b, gpointer d)
{
    GPtrArray *P[3] = { g_ptr_array_new(), g_ptr_array_new(), g_ptr_array_new() };
    GtkTreeIter it;
    gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(E.ls), &it);
    char msg[400];
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(E.win->window, cur);
    gdk_cursor_unref(cur);
    int n = 0;
    while (ok) {
        char *path, *kind;
        gtk_tree_model_get(GTK_TREE_MODEL(E.ls), &it, C_PATH, &path, C_KIND, &kind, -1);
        int k = !strcmp(kind, "Flat") ? K_FLAT : !strcmp(kind, "Bias") ? K_BIAS : !strcmp(kind, "Dark") ? K_DARK : K_NONE;
        if (k != K_NONE) {
            pm_status(1, _("Leyendo %s…"), path);
            while (gtk_events_pending()) gtk_main_iteration();
            PmImage *img = load_center(path, msg, sizeof msg);
            if (img) { g_ptr_array_add(P[k], img); n++; }
            else pm_status(1, "%s: %s", path, msg);
        }
        g_free(path);
        g_free(kind);
        ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(E.ls), &it);
    }
    E.cam_ok = pm_camchar((PmImage **)P[0]->pdata, (int)P[0]->len, (PmImage **)P[1]->pdata, (int)P[1]->len,
                          (PmImage **)P[2]->pdata, (int)P[2]->len, &E.cam, msg, sizeof msg) == 0;
    for (int k = 0; k < 3; k++) { for (guint i = 0; i < P[k]->len; i++) pm_image_free(P[k]->pdata[i]); g_ptr_array_free(P[k], TRUE); }
    gdk_window_set_cursor(E.win->window, NULL);
    if (!E.cam_ok) { gtk_label_set_text(GTK_LABEL(E.cam_txt), msg); gtk_widget_set_sensitive(E.use_cfg, FALSE); return; }
    cam_text();
    cam_plots();
    gtk_widget_set_sensitive(E.use_cfg, isfinite(E.cam.gain));
    pm_status(1, _("Cámara analizada con %d imágenes."), n);
    pm_log("camchar", "imagenes=%d ganancia=%.4f ruido_e=%.3f pozo_adu=%.0f oscura_adu_s=%.5f", n, E.cam.gain, E.cam.read_noise_e,
           E.cam.full_well_adu, E.cam.dark_rate_adu);
}

static void on_use_cfg(GtkButton *b, gpointer d)
{
    if (!E.cam_ok || !isfinite(E.cam.gain)) return;
    A.cfg.gain = E.cam.gain;
    A.cfg.rdnoise = E.cam.read_noise_e;
    if (isfinite(E.cam.full_well_adu)) A.cfg.saturation = E.cam.bias_level + 0.95 * E.cam.full_well_adu;
    pm_config_save();
    pm_status(1, _("Configuración: ganancia %.3f e⁻/ADU, ruido de lectura %.2f e⁻, saturación %.0f ADU."), A.cfg.gain, A.cfg.rdnoise, A.cfg.saturation);
}

/* ---------- campo ---------- */

static void field_text(PmImage *img)
{
    PmFieldMap *m = &E.fm;
    double sc = E.fsc;
    GString *g = g_string_new(NULL);
    if (sc > 0) g_string_append_printf(g, _("%d estrellas · FWHM mediana %.2f px = %.2f″\n"), m->n, m->fwhm_median, m->fwhm_median * sc);
    else g_string_append_printf(g, _("%d estrellas · FWHM mediana %.2f px\n"), m->n, m->fwhm_median);
    /* dirección en palabras, con la fila 1 abajo */
    static const char *const dirs[8] = { N_("la derecha"), N_("arriba a la derecha"), N_("arriba"), N_("arriba a la izquierda"),
                                         N_("la izquierda"), N_("abajo a la izquierda"), N_("abajo"), N_("abajo a la derecha") };
    int oct = (int)floor(fmod(m->tilt_dir + 360 + 22.5, 360) / 45) % 8;
    g_string_append_printf(g, _("Inclinación: el FWHM cambia %.0f %% de un lado al otro y aumenta hacia %s.\n"), m->tilt_pct, _(dirs[oct]));
    if (isfinite(m->curv_pct))
        g_string_append_printf(g, _("Centro frente a esquinas: %.2f px y %.2f px (%+.0f %%).\n"), m->center_fwhm, m->corner_fwhm, m->curv_pct);
    if (m->tilt_pct > 15) g_string_append(g, _("→ Posible sensor inclinado o colimación corrida (el foco cambia de un lado al otro).\n"));
    if (isfinite(m->curv_pct) && m->curv_pct > 15) g_string_append(g, _("→ Las esquinas están peor que el centro: curvatura de campo (falta o sobra aplanador; los trazos rojos apuntan hacia el centro o lo rodean).\n"));
    if (m->tilt_pct <= 15 && (!isfinite(m->curv_pct) || m->curv_pct <= 15)) g_string_append(g, _("→ El campo es parejo.\n"));
    gtk_label_set_text(GTK_LABEL(E.f_txt), g->str);
    g_string_free(g, TRUE);
    (void)img;
}

static void on_field(GtkButton *b, gpointer d)
{
    PmWin *w = A.active;
    if (!w) { pm_message(GTK_MESSAGE_INFO, _("Abrí una imagen con estrellas.")); return; }
    if (E.fm_ok) pm_field_map_free(&E.fm);
    PmImage *img = w->doc->img;
    int gx = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(E.f_gx));
    int gy = MAX(1, (int)lround(gx * (double)img->h / img->w));
    char msg[300];
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(E.win->window, cur);
    gdk_cursor_unref(cur);
    while (gtk_events_pending()) gtk_main_iteration();
    E.fm_ok = pm_field_map(img, img->nchan == 3 ? 1 : 0, gx, gy, &E.fm, msg, sizeof msg) == 0;
    gdk_window_set_cursor(E.win->window, NULL);
    E.fw = img->w; E.fh = img->h;
    E.fsc = pm_arcsec_per_px(img, NULL);
    if (!E.fm_ok) gtk_label_set_text(GTK_LABEL(E.f_txt), msg);
    else {
        field_text(img);
        pm_log("fieldmap", "file=%s estrellas=%d fwhm=%.3f inclinacion=%.1f%% dir=%.0f curvatura=%.1f%%", img->path ? img->path : "-",
               E.fm.n, E.fm.fwhm_median, E.fm.tilt_pct, E.fm.tilt_dir, E.fm.curv_pct);
    }
    gtk_widget_queue_draw(E.f_area);
}

/* rectángulo de la imagen dentro del área, con y hacia arriba */
static void fit_rect(int W, int H, int iw, int ih, double *ox, double *oy, double *z)
{
    *z = fmin((W - 70.0) / iw, (H - 20.0) / ih);
    *ox = 10;
    *oy = (H - *z * ih) / 2;
}

static void colorbar(cairo_t *cr, double x, double y, double h, double lo, double hi, const char *fmt, const char *title)
{
    for (int i = 0; i < (int)h; i++) {
        unsigned char c[3];
        pm_cmap_color(PM_CMAP_VIRIDIS, 1 - i / h, c);
        cairo_set_source_rgb(cr, c[0] / 255.0, c[1] / 255.0, c[2] / 255.0);
        cairo_rectangle(cr, x, y + i, 12, 1.2);
        cairo_fill(cr);
    }
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_set_font_size(cr, 9);
    char t[40];
    snprintf(t, sizeof t, fmt, hi);
    cairo_move_to(cr, x + 15, y + 8); cairo_show_text(cr, t);
    snprintf(t, sizeof t, fmt, lo);
    cairo_move_to(cr, x + 15, y + h); cairo_show_text(cr, t);
    cairo_move_to(cr, x, y - 5); cairo_show_text(cr, title);
}

static gboolean on_field_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    int W = wd->allocation.width, H = wd->allocation.height;
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    if (E.fm_ok) {
        PmFieldMap *m = &E.fm;
        double ox, oy, z;
        fit_rect(W, H, E.fw, E.fh, &ox, &oy, &z);
        double lo = INFINITY, hi = -INFINITY;
        for (int q = 0; q < m->gx * m->gy; q++) if (isfinite(m->gfwhm[q])) { lo = fmin(lo, m->gfwhm[q]); hi = fmax(hi, m->gfwhm[q]); }
        if (!(hi > lo)) hi = lo + 0.1;
        double cw = z * E.fw / m->gx, ch = z * E.fh / m->gy;
        for (int j = 0; j < m->gy; j++)
            for (int i = 0; i < m->gx; i++) {
                double v = m->gfwhm[(size_t)j * m->gx + i];
                if (isfinite(v)) {
                    unsigned char c[3];
                    pm_cmap_color(PM_CMAP_VIRIDIS, (v - lo) / (hi - lo), c);
                    cairo_set_source_rgb(cr, c[0] / 255.0, c[1] / 255.0, c[2] / 255.0);
                } else cairo_set_source_rgb(cr, 0.85, 0.85, 0.85);
                cairo_rectangle(cr, ox + i * cw, oy + (m->gy - 1 - j) * ch, cw + 0.5, ch + 0.5);
                cairo_fill(cr);
                if (isfinite(v)) {
                    char t[24];
                    snprintf(t, sizeof t, "%.2f", v);
                    cairo_set_font_size(cr, 10);
                    cairo_set_source_rgb(cr, (v - lo) / (hi - lo) > 0.6 ? 0 : 1, (v - lo) / (hi - lo) > 0.6 ? 0 : 1, (v - lo) / (hi - lo) > 0.6 ? 0 : 1);
                    cairo_move_to(cr, ox + i * cw + 4, oy + (m->gy - 1 - j) * ch + 13);
                    cairo_show_text(cr, t);
                }
            }
        /* elipticidad de cada estrella: un trazo en la dirección del eje mayor, largo según e */
        cairo_set_source_rgba(cr, 0.85, 0.1, 0.1, 0.9);
        cairo_set_line_width(cr, 1.2);
        double L = 60 * z;
        for (int s = 0; s < m->n; s++) {
            PmFieldStar *f = &m->st[s];
            if (!isfinite(f->ellip) || !isfinite(f->pa)) continue;
            double px = ox + f->x * z, py = oy + (E.fh - f->y) * z, l = L * f->ellip, a = f->pa * M_PI / 180;
            cairo_move_to(cr, px - 0.5 * l * cos(a), py + 0.5 * l * sin(a));
            cairo_line_to(cr, px + 0.5 * l * cos(a), py - 0.5 * l * sin(a));
        }
        cairo_stroke(cr);
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_set_line_width(cr, 1);
        cairo_rectangle(cr, ox + 0.5, oy + 0.5, z * E.fw, z * E.fh);
        cairo_stroke(cr);
        colorbar(cr, ox + z * E.fw + 10, oy + 12, z * E.fh - 12, lo, hi, "%.2f", _("FWHM px"));
    }
    cairo_destroy(cr);
    return TRUE;
}

/* ---------- viñeteo ---------- */

static void on_vignette(GtkButton *b, gpointer d)
{
    PmWin *w = A.active;
    if (!w) { pm_message(GTK_MESSAGE_INFO, _("Abrí un flat (mejor el master).")); return; }
    if (E.vg_ok) pm_vignette_free(&E.vg);
    pm_contours_free(&E.vct);
    PmImage *img = w->doc->img;
    char msg[300];
    E.vg_ok = pm_vignette(img, img->nchan == 3 ? 1 : 0, &E.vg, msg, sizeof msg) == 0;
    E.vw = img->w; E.vh = img->h;
    if (!E.vg_ok) { gtk_label_set_text(GTK_LABEL(E.v_txt), msg); gtk_widget_queue_draw(E.v_area); return; }
    static const double lv[] = { 0.5, 0.6, 0.7, 0.8, 0.9, 0.95 };
    E.vnl = 6;
    memcpy(E.vlev, lv, sizeof lv);
    pm_contours_grid(E.vg.map, E.vg.gw, E.vg.gh, 0, 0, E.vlev, E.vnl, &E.vct);
    PmVignette *v = &E.vg;
    GString *g = g_string_new(NULL);
    static const char *const cn[4] = { N_("abajo a la izquierda"), N_("abajo a la derecha"), N_("arriba a la izquierda"), N_("arriba a la derecha") };
    g_string_append(g, v->center_ok ? _("Luz que llega, respecto del centro óptico:\n") : _("Luz que llega, respecto del centro de la imagen:\n"));
    for (int q = 0; q < 4; q++)
        g_string_append_printf(g, _("  esquina %-22s %5.1f %%  (%.2f mag)\n"), _(cn[q]), 100 * v->corner[q], fabs(log10(fmax(v->corner[q], 1e-6))) < 0.002 ? 0.0 : -2.5 * log10(fmax(v->corner[q], 1e-6)));
    g_string_append_printf(g, _("  borde, lo más oscuro     %5.1f %%\n  promedio del campo       %5.1f %%\n"), 100 * v->edge_min, 100 * v->mean);
    if (isfinite(v->r90)) g_string_append_printf(g, _("Baja al 90 %% a %.0f px del centro óptico"), v->r90);
    else g_string_append_printf(g, _("No baja del 90 %% en ningún lado"));
    if (isfinite(v->r80)) g_string_append_printf(g, _(" y al 80 %% a %.0f px"), v->r80);
    if (v->center_ok)
        g_string_append_printf(g, _(".\nCentro óptico: (%.0f, %.0f), corrido %.0f px del centro de la imagen.\n"), v->cx + 0.5, v->cy + 0.5,
                               hypot(v->cx - E.vw / 2.0, v->cy - E.vh / 2.0));
    else g_string_append(g, _(".\nLa luz no cae hacia los bordes: no hay un centro óptico que ubicar (se compara con el centro de la imagen).\n"));
    if (v->max > 1.03) g_string_append_printf(g, _("Hay zonas más iluminadas que el centro (hasta %.1f %%): luz parásita, reflejos o un flat desparejo.\n"), 100 * v->max);
    if (v->center_ok && hypot(v->cx - E.vw / 2.0, v->cy - E.vh / 2.0) > 0.08 * hypot(E.vw, E.vh))
        g_string_append(g, _("→ El centro de la luz está corrido: la cámara o el portaocular no están centrados en el eje.\n"));
    gtk_label_set_text(GTK_LABEL(E.v_txt), g->str);
    g_string_free(g, TRUE);
    pm_log("vignette", "file=%s esquinas=%.3f,%.3f,%.3f,%.3f centro=%.1f,%.1f", img->path ? img->path : "-",
           v->corner[0], v->corner[1], v->corner[2], v->corner[3], v->cx + 0.5, v->cy + 0.5);
    gtk_widget_queue_draw(E.v_area);
}

static gboolean on_vig_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    int W = wd->allocation.width, H = wd->allocation.height;
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    if (E.vg_ok) {
        PmVignette *v = &E.vg;
        double ox, oy, z;
        fit_rect(W, H, E.vw, E.vh, &ox, &oy, &z);
        double lo = 1, hi = fmax(v->max, 1);
        for (int i = 0; i < v->gw * v->gh; i++) if (!isnan(v->map[i])) lo = fmin(lo, v->map[i]);
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, v->gw, v->gh);
        unsigned char *dd = cairo_image_surface_get_data(s);
        int st = cairo_image_surface_get_stride(s);
        for (int j = 0; j < v->gh; j++) {
            uint32_t *row = (uint32_t *)(dd + (size_t)(v->gh - 1 - j) * st);
            for (int i = 0; i < v->gw; i++) {
                unsigned char c[3] = { 200, 200, 200 };
                float q = v->map[(size_t)j * v->gw + i];
                if (!isnan(q)) pm_cmap_color(PM_CMAP_VIRIDIS, (q - lo) / fmax(1e-6, hi - lo), c);
                row[i] = (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
            }
        }
        cairo_surface_mark_dirty(s);
        cairo_save(cr);
        cairo_translate(cr, ox, oy);
        cairo_scale(cr, z * E.vw / v->gw, z * E.vh / v->gh);
        cairo_set_source_surface(cr, s, 0, 0);
        cairo_paint(cr);
        cairo_restore(cr);
        cairo_surface_destroy(s);
        /* curvas de 50 a 95 % */
        double kx = z * E.vw / v->gw, ky = z * E.vh / v->gh;
        cairo_set_source_rgba(cr, 1, 1, 1, 0.9);
        cairo_set_line_width(cr, 1);
        for (int s2 = 0; s2 < E.vct.n; s2++) {
            const float *p = E.vct.xy + 4 * (size_t)s2;
            cairo_move_to(cr, ox + p[0] * kx, oy + z * E.vh - p[1] * ky);
            cairo_line_to(cr, ox + p[2] * kx, oy + z * E.vh - p[3] * ky);
        }
        cairo_stroke(cr);
        /* centro óptico (cruz, si se pudo ubicar) y centro de la imagen (círculo) */
        double cx = ox + v->cx * z, cy = oy + (E.vh - v->cy) * z;
        cairo_set_source_rgb(cr, 1, 0.2, 0.2);
        cairo_set_line_width(cr, 2);
        if (v->center_ok) {
            cairo_move_to(cr, cx - 8, cy); cairo_line_to(cr, cx + 8, cy);
            cairo_move_to(cr, cx, cy - 8); cairo_line_to(cr, cx, cy + 8);
            cairo_stroke(cr);
        }
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_arc(cr, ox + z * E.vw / 2, oy + z * E.vh / 2, 5, 0, 2 * M_PI);
        cairo_stroke(cr);
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_set_line_width(cr, 1);
        cairo_rectangle(cr, ox + 0.5, oy + 0.5, z * E.vw, z * E.vh);
        cairo_stroke(cr);
        colorbar(cr, ox + z * E.vw + 10, oy + 12, z * E.vh - 12, 100 * lo, 100 * hi, "%.1f %%", _("Luz"));
    }
    cairo_destroy(cr);
    return TRUE;
}

/* ---------- construcción ---------- */

static GtkWidget *mono_label(void)
{
    GtkWidget *l = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0);
    gtk_label_set_selectable(GTK_LABEL(l), TRUE);
    PangoFontDescription *f = pango_font_description_from_string("Monospace 9");
    gtk_widget_modify_font(l, f);
    pango_font_description_free(f);
    return l;
}

static GtkWidget *button(GtkWidget *box, const char *label, const char *tip, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    if (tip) gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, NULL);
    gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
    return b;
}

static void build(void)
{
    E.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(E.win), _("Cámara y óptica — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(E.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(E.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(E.win), 980, 680);
    g_signal_connect(E.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    E.nb = gtk_notebook_new();
    gtk_container_set_border_width(GTK_CONTAINER(E.nb), 6);
    gtk_container_add(GTK_CONTAINER(E.win), E.nb);

    /* cámara */
    GtkWidget *ch = gtk_hpaned_new();
    GtkWidget *cl = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(cl), 4);
    E.ls = gtk_list_store_new(C_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    E.tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(E.ls));
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(E.tv)), GTK_SELECTION_MULTIPLE);
    {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, NULL);
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(_("Archivo"), r, "text", C_NAME, NULL);
        gtk_tree_view_column_set_expand(c, TRUE);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(E.tv), c);
        GtkListStore *kinds = gtk_list_store_new(1, G_TYPE_STRING);
        for (int k = 0; k < 4; k++) { GtkTreeIter it; gtk_list_store_append(kinds, &it); gtk_list_store_set(kinds, &it, 0, kname[k], -1); }
        GtkCellRenderer *rc = gtk_cell_renderer_combo_new();
        g_object_set(rc, "model", kinds, "text-column", 0, "editable", TRUE, "has-entry", FALSE, NULL);
        g_signal_connect(rc, "edited", G_CALLBACK(on_kind_edited), NULL);
        gtk_tree_view_append_column(GTK_TREE_VIEW(E.tv), gtk_tree_view_column_new_with_attributes(_("Tipo"), rc, "text", C_KIND, NULL));
        gtk_tree_view_append_column(GTK_TREE_VIEW(E.tv), gtk_tree_view_column_new_with_attributes("Exp. (s)", gtk_cell_renderer_text_new(), "text", C_EXP, NULL));
        gtk_tree_view_append_column(GTK_TREE_VIEW(E.tv), gtk_tree_view_column_new_with_attributes("T (°C)", gtk_cell_renderer_text_new(), "text", C_TEMP, NULL));
    }
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), E.tv);
    gtk_widget_set_size_request(sw, 430, 200);
    gtk_box_pack_start(GTK_BOX(cl), sw, TRUE, TRUE, 0);
    GtkWidget *bb = gtk_hbox_new(FALSE, 3);
    button(bb, _("Agregar…"), _("Pares de flats de varias exposiciones, dos o más bias y darks (opcional)"), G_CALLBACK(on_add));
    button(bb, _("Las abiertas"), _("Agregar las imágenes abiertas en la mesa"), G_CALLBACK(on_add_open));
    button(bb, _("Quitar"), NULL, G_CALLBACK(on_remove));
    gtk_box_pack_start(GTK_BOX(cl), bb, FALSE, FALSE, 0);
    GtkWidget *bb2 = gtk_hbox_new(FALSE, 3);
    button(bb2, _("Analizar"), NULL, G_CALLBACK(on_analyze));
    E.use_cfg = button(bb2, _("Usar en la configuración"), _("Ganancia, ruido de lectura y saturación medidos pasan a Telescopio, cámara y escala"), G_CALLBACK(on_use_cfg));
    gtk_widget_set_sensitive(E.use_cfg, FALSE);
    gtk_box_pack_start(GTK_BOX(cl), bb2, FALSE, FALSE, 0);
    E.cam_txt = mono_label();
    GtkWidget *sw2 = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw2), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(sw2), E.cam_txt);
    gtk_widget_set_size_request(sw2, 430, 220);
    gtk_box_pack_start(GTK_BOX(cl), sw2, TRUE, TRUE, 0);
    gtk_paned_pack1(GTK_PANED(ch), cl, FALSE, FALSE);
    GtkWidget *cr = gtk_vbox_new(TRUE, 4);
    E.ptc = pm_plot_new(420, 260);
    E.lin = pm_plot_new(420, 260);
    gtk_box_pack_start(GTK_BOX(cr), E.ptc->area, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(cr), E.lin->area, TRUE, TRUE, 0);
    gtk_paned_pack2(GTK_PANED(ch), cr, TRUE, FALSE);
    gtk_notebook_append_page(GTK_NOTEBOOK(E.nb), ch, gtk_label_new(_("Cámara")));

    /* campo */
    GtkWidget *fv = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(fv), 4);
    GtkWidget *fh = gtk_hbox_new(FALSE, 4);
    button(fh, _("Medir la activa"), _("Una imagen con muchas estrellas repartidas en todo el campo"), G_CALLBACK(on_field));
    gtk_box_pack_start(GTK_BOX(fh), gtk_label_new(_("Celdas a lo ancho")), FALSE, FALSE, 4);
    E.f_gx = gtk_spin_button_new_with_range(1, 12, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(E.f_gx), 5);
    gtk_box_pack_start(GTK_BOX(fh), E.f_gx, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(fv), fh, FALSE, FALSE, 0);
    E.f_area = gtk_drawing_area_new();
    gtk_widget_set_tooltip_text(E.f_area, _("Color: FWHM mediano de cada celda. Trazos rojos: elipticidad y dirección de cada estrella (largo según cuán alargada)"));
    g_signal_connect(E.f_area, "expose-event", G_CALLBACK(on_field_expose), NULL);
    gtk_box_pack_start(GTK_BOX(fv), E.f_area, TRUE, TRUE, 0);
    E.f_txt = mono_label();
    gtk_box_pack_start(GTK_BOX(fv), E.f_txt, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(E.nb), fv, gtk_label_new(_("Campo (FWHM)")));

    /* viñeteo */
    GtkWidget *vv = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vv), 4);
    GtkWidget *vh = gtk_hbox_new(FALSE, 4);
    button(vh, _("Medir la activa"), _("Un flat, mejor el master (sin bias ni dark)"), G_CALLBACK(on_vignette));
    gtk_box_pack_start(GTK_BOX(vv), vh, FALSE, FALSE, 0);
    E.v_area = gtk_drawing_area_new();
    gtk_widget_set_tooltip_text(E.v_area, _("Curvas al 95, 90, 80, 70, 60 y 50 %. Cruz roja: centro óptico; círculo blanco: centro de la imagen"));
    g_signal_connect(E.v_area, "expose-event", G_CALLBACK(on_vig_expose), NULL);
    gtk_box_pack_start(GTK_BOX(vv), E.v_area, TRUE, TRUE, 0);
    E.v_txt = mono_label();
    gtk_box_pack_start(GTK_BOX(vv), E.v_txt, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(E.nb), vv, gtk_label_new(_("Viñeteo")));
    gtk_widget_show_all(E.nb);
}

void pm_equipo_window(int page)
{
    if (!E.win) build();
    gtk_widget_show(E.win);
    if (page >= 0) gtk_notebook_set_current_page(GTK_NOTEBOOK(E.nb), page);
    gtk_window_present(GTK_WINDOW(E.win));
}
