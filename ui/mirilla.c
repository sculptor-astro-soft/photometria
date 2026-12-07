/* Photometria — panel de la mirilla: lupa y medición en tiempo real.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/airmass.h"
#include "../core/platesolve.h"
#include "../core/load.h"
#include "i18n.h"

#include <math.h>
#include <stdarg.h>
#include <string.h>

static int LUPA_PX = 15;   /* píxeles de imagen que muestra la lupa (rueda: cambiar) */
static const int lupa_sizes[] = { 5, 7, 9, 11, 15, 21, 31, 45, 63, 91 };

enum { R_POS, R_VAL, R_BOX, R_CEN, R_FWHM, R_SKY, R_FLUX, R_SNR, R_MAG, R_SAT, R_N };
static const char *const row_names[R_N] = {
    N_("Posición"), N_("Valor"), N_("Caja 15×15"), N_("Centro"), "FWHM", N_("Fondo"), N_("Flujo"), "SNR", N_("Magnitud"), N_("Saturación")
};

static struct {
    PmWin *win;
    GtkWidget *box_lbl, *lupa_lbl;
    GtkWidget *lupa, *val[R_N], *ap, *in, *out, *recenter, *sky, *zp, *noise, *stack;
    int updating;
    PmPhotResult res;
    int have;
} M;

static gboolean on_lupa_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    int W = wd->allocation.width, Hh = wd->allocation.height;
    if (A.night) cairo_set_source_rgb(cr, 0.05, 0, 0);
    else cairo_set_source_rgb(cr, 0.16, 0.16, 0.16);
    cairo_paint(cr);
    PmWin *w = M.win;
    if (w && !g_list_find(A.wins, w)) w = M.win = NULL;
    if (w && w->cur_in && w->lut_ok) {
        PmImage *img = w->doc->img;
        int cx = (int)floor(w->cur_x), cy = (int)floor(w->cur_y);
        double s = (double)MIN(W, Hh) / LUPA_PX;
        double ox = (W - s * LUPA_PX) / 2, oy = (Hh - s * LUPA_PX) / 2;
        size_t plane = (size_t)img->w * (size_t)img->h;
        for (int j = 0; j < LUPA_PX; j++) {
            /* La fila de arriba de la lupa es la y más alta (FITS abajo). */
            int iy = cy + LUPA_PX / 2 - j;
            for (int i = 0; i < LUPA_PX; i++) {
                int ix = cx - LUPA_PX / 2 + i;
                double r, g, b;
                if (ix < 0 || iy < 0 || ix >= img->w || iy >= img->h) { r = g = b = 0.1; }
                else {
                    size_t k = (size_t)iy * (size_t)img->w + (size_t)ix;
                    r = pm_lut_apply(&w->lut, img->data[k]) / 255.0;
                    if (img->nchan == 3) {
                        g = pm_lut_apply(&w->lut, img->data[plane + k]) / 255.0;
                        b = pm_lut_apply(&w->lut, img->data[2 * plane + k]) / 255.0;
                    } else if (w->lut.cmap) {
                        const unsigned char *c = w->lut.rgb[pm_lut_apply(&w->lut, img->data[k])];
                        r = c[0] / 255.0; g = c[1] / 255.0; b = c[2] / 255.0;
                    } else g = b = r;
                    if (A.night) { r = 0.3 * r + 0.59 * g + 0.11 * b; g = b = 0; }
                }
                cairo_set_source_rgb(cr, r, g, b);
                cairo_rectangle(cr, ox + i * s, oy + j * s, s, s);
                cairo_fill(cr);
            }
        }
        /* Píxel bajo el cursor y apertura. */
        cairo_set_line_width(cr, 1);
        cairo_set_source_rgba(cr, A.night ? 1 : 0.2, A.night ? 0 : 1, A.night ? 0 : 0.35, 0.9);
        cairo_rectangle(cr, ox + (LUPA_PX / 2) * s + 0.5, oy + (LUPA_PX / 2) * s + 0.5, s - 1, s - 1);
        cairo_stroke(cr);
        if (M.have) {
            double mx = ox + (M.res.x - (cx - LUPA_PX / 2)) * s;
            double my = oy + ((cy + LUPA_PX / 2 + 1) - M.res.y) * s;
            cairo_arc(cr, mx, my, A.phot.r_ap * s, 0, 2 * M_PI);
            cairo_stroke(cr);
            cairo_move_to(cr, mx - 4, my); cairo_line_to(cr, mx + 4, my);
            cairo_move_to(cr, mx, my - 4); cairo_line_to(cr, mx, my + 4);
            cairo_stroke(cr);
        }
    }
    cairo_destroy(cr);
    return TRUE;
}

static void lupa_labels(void)
{
    char t[64];
    snprintf(t, sizeof t, _("Caja %d×%d"), LUPA_PX, LUPA_PX);
    if (M.box_lbl) gtk_label_set_text(GTK_LABEL(M.box_lbl), t);
    snprintf(t, sizeof t, _("Lupa %d×%d · rueda"), LUPA_PX, LUPA_PX);
    if (M.lupa_lbl) gtk_label_set_text(GTK_LABEL(M.lupa_lbl), t);
    if (M.lupa) {
        char tt[128];
        snprintf(tt, sizeof tt, _("Lupa de %d×%d px alrededor del cursor. Rueda: más o menos píxeles"), LUPA_PX, LUPA_PX);
        gtk_widget_set_tooltip_text(M.lupa, tt);
    }
}

static gboolean on_lupa_scroll(GtkWidget *wd, GdkEventScroll *ev, gpointer d)
{
    int n = (int)G_N_ELEMENTS(lupa_sizes), k = 0;
    while (k < n - 1 && lupa_sizes[k] < LUPA_PX) k++;
    if (ev->direction == GDK_SCROLL_UP && k > 0) k--;          /* acercar: menos píxeles */
    else if (ev->direction == GDK_SCROLL_DOWN && k < n - 1) k++;
    LUPA_PX = lupa_sizes[k];
    lupa_labels();
    pm_mirilla_update(M.win);
    return TRUE;
}

static void setv(int r, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void setv(int r, const char *fmt, ...)
{
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    gtk_label_set_text(GTK_LABEL(M.val[r]), buf);
}

static void clear_values(void)
{
    for (int r = 0; r < R_N; r++) gtk_label_set_text(GTK_LABEL(M.val[r]), "—");
}

static void fmt_val(char *o, size_t n, double v)
{
    if (isnan(v)) snprintf(o, n, "NaN");
    else if (fabs(v) >= 1e6 || (fabs(v) < 1e-2 && v != 0)) snprintf(o, n, "%.4g", v);
    else if (v == floor(v)) snprintf(o, n, "%.0f", v);
    else snprintf(o, n, "%.2f", v);
}

void pm_mirilla_update(PmWin *w)
{
    M.win = w;
    gtk_widget_queue_draw(M.lupa);
    M.have = 0;
    if (!w) {
        clear_values();
        gtk_label_set_text(GTK_LABEL(M.noise), "");
        pm_status(0, " ");
        pm_status(1, " ");
        pm_status(2, _("Sin imagen. Archivo → Abrir (Ctrl+O) o arrastrá archivos FITS o BMP a la ventana."));
        return;
    }
    PmImage *img = w->doc->img;
    int c = img->nchan == 3 ? 1 : 0;

    /* Renglón 3: datos de la imagen. */
    {
        char filt[32] = "", date[40] = "", buf[512];
        double exp = NAN, am = NAN;
        pm_header_get_str(img->hdr, "FILTER", filt, sizeof filt);
        pm_header_get_str(img->hdr, "DATE-OBS", date, sizeof date);
        if (!pm_header_get_double(img->hdr, "EXPTIME", &exp)) pm_header_get_double(img->hdr, "EXPOSURE", &exp);
        double jd = pm_header_jd_mid(img->hdr, 0);
        /* AIRMASS de la cabecera, salvo que el sitio venga en 0,0 (MaxIm DL sin
         * sitio configurado): entonces se calcula con el sitio de la configuración. */
        int bad_site = pm_header_site_unset(img->hdr);
        am = pm_airmass_for(img->hdr, jd, A.cfg.site_lat, A.cfg.site_lon, NULL);
        int n = snprintf(buf, sizeof buf, "%s  ·  %s  ·  %d×%d", pm_image_name(img), w->doc->kind, img->w, img->h);
        if (!isnan(exp)) n += snprintf(buf + n, sizeof buf - (size_t)n, "  ·  %g s", exp);
        if (filt[0]) n += snprintf(buf + n, sizeof buf - (size_t)n, "  ·  %s", filt);
        if (!isnan(am)) n += snprintf(buf + n, sizeof buf - (size_t)n, bad_site ? _("  ·  X = %.3f (calculada: la cabecera trae el sitio en 0,0)") : "  ·  X = %.3f", am);
        else if (bad_site) n += snprintf(buf + n, sizeof buf - (size_t)n, "%s", _("  ·  X: la cabecera trae el sitio en 0,0 y su AIRMASS no sirve; poné el sitio en Calibración fotométrica estándar"));
        if (date[0]) n += snprintf(buf + n, sizeof buf - (size_t)n, "  ·  %s", date);
        if (!isnan(jd)) snprintf(buf + n, sizeof buf - (size_t)n, _("  ·  JD %.5f (mitad)"), jd);
        pm_status(2, "%s", buf);
    }

    if (!w->cur_in) {
        clear_values();
        PmStats *s = &w->doc->stats;
        pm_status(0, _("Imagen: mín %.6g  máx %.6g  media %.6g  mediana %.6g  σ %.4g"),
                  s->min, s->max, s->mean, s->median, s->sigma);
        pm_status(1, _("Fondo %.6g ± %.4g  ·  mové el cursor sobre la imagen para medir"), s->bg, s->bg_sigma);
        return;
    }

    int ix = (int)floor(w->cur_x), iy = (int)floor(w->cur_y);
    char v[128], vr[3][32];
    if (img->nchan == 3) {
        for (int k = 0; k < 3; k++) fmt_val(vr[k], sizeof vr[k], pm_image_get(img, k, ix, iy));
        snprintf(v, sizeof v, "%s, %s, %s", vr[0], vr[1], vr[2]);
    } else fmt_val(v, sizeof v, pm_image_get(img, 0, ix, iy));
    {
        double ra, de;
        if (pm_pix2sky(img, w->cur_x, w->cur_y, &ra, &de)) {
            char a[32], d[32];
            pm_fmt_ra(ra, a, sizeof a);
            pm_fmt_dec(de, d, sizeof d);
            setv(R_POS, "%d, %d\nα %s  δ %s", ix + 1, iy + 1, a, d);
        } else setv(R_POS, "%d, %d", ix + 1, iy + 1);
    }
    setv(R_VAL, "%s", v);

    PmStats bs;
    int hb = LUPA_PX / 2;
    if (pm_stats_region(img, c, ix - hb, iy - hb, ix + hb + 1, iy + hb + 1, &bs) == 0)
        setv(R_BOX, _("%.5g ± %.3g  (máx %.5g)"), bs.mean, bs.sigma, bs.max);
    else setv(R_BOX, "—");

    PmPhotParams p;
    pm_phot_params_for(img, &p);
    pm_phot_measure(img, c, w->cur_x, w->cur_y, &p, &M.res);
    M.have = M.res.ok;
    PmPhotResult *r = &M.res;
    if (r->ok) {
        setv(R_CEN, "%.2f, %.2f%s", r->x + 0.5, r->y + 0.5, r->centroid_ok ? "" : _("  (sin centrar)"));
        if (isnan(r->fwhm)) setv(R_FWHM, "—");
        else {
            char fl[64];
            pm_fmt_length(fl, sizeof fl, r->fwhm, img);
            setv(R_FWHM, "%s   e = %.2f", fl, isnan(r->ellipticity) ? 0 : r->ellipticity);
        }
        setv(R_SKY, "%.5g ± %.3g  (%d px)", r->sky, r->sky_sigma, r->n_sky);
        setv(R_FLUX, "%.6g ADU  (%.5g /s)", r->flux, r->flux_rate);
        setv(R_SNR, isnan(r->snr) ? "—" : "%.1f", r->snr);
        if (isnan(r->mag)) setv(R_MAG, "—");
        else if (A.cfg.zp_n > 0) setv(R_MAG, _("%.3f ± %.3f  (cal. %s)"), r->mag, r->mag_err, A.cfg.zp_filter[0] ? A.cfg.zp_filter : "");
        else setv(R_MAG, _("%.3f ± %.3f  (instr.)"), r->mag, r->mag_err);
        if (p.saturation > 0 && r->n_saturated) setv(R_SAT, _("¡%d px saturados! (pico %.6g)"), r->n_saturated, r->peak);
        else if (p.saturation > 0) setv(R_SAT, _("no · pico %.6g (límite %.6g)"), r->peak, p.saturation);
        else setv(R_SAT, _("pico %.6g (sin SATURATE)"), r->peak);
    } else {
        for (int k = R_CEN; k < R_N; k++) gtk_label_set_text(GTK_LABEL(M.val[k]), "—");
    }

    {
        char t[460];
        int n;
        if (p.gain > 0) n = snprintf(t, sizeof t, _("Ruido: ecuación CCD · g = %.3g e⁻/ADU · R = %.3g e⁻ · t = %g s"),
                                     p.gain, p.rdnoise, p.exptime > 0 ? p.exptime : 1);
        else n = snprintf(t, sizeof t, _("Ruido: σ del anillo (sin ganancia)%s"),
                          p.exptime > 0 ? "" : _(" · sin EXPTIME: t = 1 s"));
        const char *src;
        double sc = pm_arcsec_per_px(img, &src);
        if (sc > 0) n += snprintf(t + n, sizeof t - (size_t)n, _("\nEscala %.3f ″/px (%s) · apertura %.1f″"), sc, src, p.r_ap * sc);
        else n += snprintf(t + n, sizeof t - (size_t)n, _("\nSin escala: Analizar → Telescopio, cámara y escala"));
        double corr = pm_growth_correction(img, p.r_ap);
        if (isfinite(corr) && n < (int)sizeof t)
            n += snprintf(t + n, sizeof t - (size_t)n, _("\nCorrección de apertura %+.3f mag (pierde %.1f %%)"), corr, 100 * (1 - pow(10, corr / 2.5)));
        if (n < (int)sizeof t) snprintf(t + n, sizeof t - (size_t)n, _("\nArrastrar: estadística de una región · botón del medio: mover"));
        gtk_label_set_text(GTK_LABEL(M.noise), t);
    }

    pm_status(0, _("x %8.2f  y %8.2f   valor %s   caja: media %.6g  σ %.4g"),
              w->cur_x + 0.5, w->cur_y + 0.5, v, bs.mean, bs.sigma);
    if (r->ok) {
        char m[48] = "—", fl[64];
        pm_fmt_length(fl, sizeof fl, r->fwhm, img);
        if (!isnan(r->mag)) snprintf(m, sizeof m, "%.3f ± %.3f", r->mag, r->mag_err);
        pm_status(1, _("centro %.2f, %.2f   FWHM %s   fondo %.5g ± %.3g   flujo %.6g   SNR %.1f   m %s"),
                  r->x + 0.5, r->y + 0.5, fl, r->sky, r->sky_sigma, r->flux, r->snr, m);
    } else pm_status(1, " ");
}

static void on_param(GtkWidget *wd, gpointer d)
{
    if (M.updating) return;
    /* En la ventana: apertura, gap (separación entre la apertura y el anillo)
     * y espesor del anillo. Por dentro se guardan los tres radios. */
    double ap = gtk_spin_button_get_value(GTK_SPIN_BUTTON(M.ap));
    double gap = gtk_spin_button_get_value(GTK_SPIN_BUTTON(M.in));
    double width = gtk_spin_button_get_value(GTK_SPIN_BUTTON(M.out));
    double in = ap + fmax(gap, 0), out = in + fmax(width, 1);
    A.phot.r_ap = ap;
    A.phot.r_in = in;
    A.phot.r_out = out;
    A.phot.recenter = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(M.recenter));
    A.phot.sky = gtk_combo_box_get_active(GTK_COMBO_BOX(M.sky)) == 1 ? PM_SKY_MODE : PM_SKY_MEDIAN;
    double zp = gtk_spin_button_get_value(GTK_SPIN_BUTTON(M.zp));
    if (fabs(zp - A.phot.zp) > 1e-9) A.cfg.zp_n = 0;   /* ZP a mano: ya no es una calibración */
    A.phot.zp = zp;
    pm_mirilla_params_changed();
    for (GList *l = A.wins; l; l = l->next) gtk_widget_queue_draw(((PmWin *)l->data)->area);
    pm_mirilla_update(A.active);
}

void pm_mirilla_params_changed(void)
{
    M.updating = 1;
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(M.ap), A.phot.r_ap);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(M.in), A.phot.r_in - A.phot.r_ap);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(M.out), A.phot.r_out - A.phot.r_in);
    if (M.recenter) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(M.recenter), A.phot.recenter);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(M.zp), A.phot.zp);
    M.updating = 0;
}

static GtkWidget *pspin(double lo, double hi, double step, int dig, double val, const char *tip)
{
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), (guint)dig);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    gtk_entry_set_width_chars(GTK_ENTRY(s), 4);
    /* GTK 2 calcula el ancho por el rango (400.0, 40.00): se fija a mano. */
    gtk_widget_set_size_request(s, 54, -1);
    gtk_widget_set_tooltip_text(s, tip);
    g_signal_connect(s, "value-changed", G_CALLBACK(on_param), NULL);
    return s;
}

GtkWidget *pm_mirilla_new(void)
{
    memset(&M, 0, sizeof M);
    GtkWidget *vb = gtk_vbox_new(FALSE, 3);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);

    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    M.lupa = gtk_drawing_area_new();
    gtk_widget_set_size_request(M.lupa, 96, 96);
    gtk_widget_set_tooltip_text(M.lupa, _("Lupa alrededor del cursor. Rueda: más o menos píxeles"));
    gtk_widget_add_events(M.lupa, GDK_SCROLL_MASK);
    g_signal_connect(M.lupa, "expose-event", G_CALLBACK(on_lupa_expose), NULL);
    g_signal_connect(M.lupa, "scroll-event", G_CALLBACK(on_lupa_scroll), NULL);
    GtkWidget *lf = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(lf), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(lf), M.lupa);
    GtkWidget *lvb = gtk_vbox_new(FALSE, 1);
    gtk_box_pack_start(GTK_BOX(lvb), lf, FALSE, FALSE, 0);
    /* El rótulo de la lupa queda en su tooltip (la fila «Caja» ya dice el tamaño):
     * debajo va la casilla del centroide, sin gastar una fila de la tabla. */
    GtkWidget *lal = gtk_alignment_new(0, 0, 0, 0);
    gtk_container_add(GTK_CONTAINER(lal), lvb);
    gtk_box_pack_start(GTK_BOX(hb), lal, FALSE, FALSE, 0);

    /* Parámetros de la apertura al costado de la lupa. */
    GtkWidget *pt = gtk_table_new(5, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(pt), 0);
    gtk_table_set_col_spacings(GTK_TABLE(pt), 3);
    M.ap  = pspin(0.5, 200, 0.5, 1, A.phot.r_ap, _("Radio de la apertura en píxeles ([ y ]). Al cambiarla, el gap y el anillo se mantienen"));
    M.in  = pspin(0, 200, 0.5, 1, A.phot.r_in - A.phot.r_ap, _("Gap: separación entre el borde de la apertura y el anillo de cielo, en píxeles ({ y })"));
    M.out = pspin(1, 200, 0.5, 1, A.phot.r_out - A.phot.r_in, _("Espesor del anillo de cielo, en píxeles"));
    M.zp  = pspin(0, 40, 0.1, 2, A.phot.zp, _("Punto cero de la magnitud instrumental"));
    M.sky = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(M.sky), _("Mediana"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(M.sky), _("Modo"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(M.sky), 0);
    gtk_widget_set_tooltip_text(M.sky, _("Estimador del fondo en el anillo (con sigma-clip a 3σ)"));
    gtk_widget_set_size_request(M.sky, 70, -1);
    g_signal_connect(M.sky, "changed", G_CALLBACK(on_param), NULL);
    M.recenter = gtk_check_button_new_with_label(_("centroide"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(M.recenter), A.phot.recenter);
    gtk_widget_set_tooltip_text(M.recenter, _("Medir centrado en el centroide de la estrella más cercana al cursor "
                                "(si no, la apertura queda exactamente en el cursor). No afecta a la lupa, que sigue al cursor"));
    g_signal_connect(M.recenter, "toggled", G_CALLBACK(on_param), NULL);
    {
        PangoFontDescription *fd = pango_font_description_from_string("Sans 7");
        gtk_widget_modify_font(gtk_bin_get_child(GTK_BIN(M.recenter)), fd);
        pango_font_description_free(fd);
    }
    gtk_box_pack_start(GTK_BOX(lvb), M.recenter, FALSE, FALSE, 0);
    const char *pl[] = { _("Apert."), _("Gap"), _("Anillo"), _("Fondo"), "ZP" };
    GtkWidget *pw[] = { M.ap, M.in, M.out, M.sky, M.zp };
    for (int i = 0; i < 5; i++) {
        GtkWidget *l = gtk_label_new(pl[i]);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_table_attach(GTK_TABLE(pt), l, 0, 1, (guint)i, (guint)i + 1, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(pt), pw[i], 1, 2, (guint)i, (guint)i + 1, GTK_FILL, 0, 0, 0);
    }
    {
        PangoFontDescription *sf = pango_font_description_from_string("Sans 8");
        GList *ch = gtk_container_get_children(GTK_CONTAINER(pt));
        for (GList *l = ch; l; l = l->next) gtk_widget_modify_font(GTK_WIDGET(l->data), sf);
        g_list_free(ch);
        pango_font_description_free(sf);
    }
    gtk_box_pack_start(GTK_BOX(hb), pt, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);

    /* Valores. */
    GtkWidget *t = gtk_table_new(R_N, 2, FALSE);
    gtk_table_set_col_spacings(GTK_TABLE(t), 8);
    PangoFontDescription *mono = pango_font_description_from_string("Monospace 8");
    PangoFontDescription *small = pango_font_description_from_string("Sans 8");
    for (int r = 0; r < R_N; r++) {
        GtkWidget *l = gtk_label_new(_(row_names[r]));
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_widget_modify_font(l, small);
        if (r == R_BOX) M.box_lbl = l;
        M.val[r] = gtk_label_new("—");
        gtk_misc_set_alignment(GTK_MISC(M.val[r]), 0, 0.5);
        gtk_label_set_selectable(GTK_LABEL(M.val[r]), FALSE);
        /* Recortados: los valores largos no ensanchan el panel. */
        gtk_label_set_ellipsize(GTK_LABEL(M.val[r]), PANGO_ELLIPSIZE_END);
        gtk_widget_modify_font(M.val[r], mono);
        gtk_table_attach(GTK_TABLE(t), l, 0, 1, (guint)r, (guint)r + 1, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(t), M.val[r], 1, 2, (guint)r, (guint)r + 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    }
    pango_font_description_free(mono);
    pango_font_description_free(small);
    GtkWidget *apv = gtk_vbox_new(FALSE, 2);
    gtk_box_pack_start(GTK_BOX(apv), t, FALSE, FALSE, 0);

    M.noise = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(M.noise), 0, 0.5);
    gtk_label_set_line_wrap(GTK_LABEL(M.noise), TRUE);
    {
        PangoFontDescription *fd = pango_font_description_from_string("Sans 7");
        gtk_widget_modify_font(M.noise, fd);
        pango_font_description_free(fd);
    }
    gtk_widget_set_size_request(M.noise, 200, -1);
    gtk_box_pack_start(GTK_BOX(apv), M.noise, FALSE, FALSE, 0);

    /* Valores de la apertura o, si hay una región arrastrada, su estadística. */
    M.stack = gtk_notebook_new();
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(M.stack), FALSE);
    gtk_notebook_set_show_border(GTK_NOTEBOOK(M.stack), FALSE);
    gtk_notebook_append_page(GTK_NOTEBOOK(M.stack), apv, NULL);
    gtk_notebook_append_page(GTK_NOTEBOOK(M.stack), pm_region_new(), NULL);
    gtk_box_pack_start(GTK_BOX(vb), M.stack, FALSE, FALSE, 0);
    lupa_labels();
    return vb;
}

void pm_mirilla_show_region(int on)
{
    if (M.stack) gtk_notebook_set_current_page(GTK_NOTEBOOK(M.stack), on ? 1 : 0);
}
