/* Photometria — configuración: telescopio, cámara, escala y punto cero.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Se guarda en ~/.config/photometria/photometria.conf (formato INI). */
#include "app.h"
#include "../core/load.h"
#include "i18n.h"

#include <math.h>
#include <string.h>

static char *conf_path(void)
{
    return g_build_filename(g_get_user_config_dir(), "photometria", "photometria.conf", NULL);
}

void pm_config_defaults(void)
{
    PmConfig *c = &A.cfg;
    memset(c, 0, sizeof *c);
    c->focal_mm = 0;
    c->aperture_mm = 0;
    c->pixel_um = 0;
    c->binning = 1;
    c->gain = 0;
    c->rdnoise = 0;
    c->saturation = 0;
    c->prefer_header = 1;
    A.blink_ms = 500;
    A.blink_speed = 0;
    c->zp = 25;
    c->zp_err = NAN;
    c->zp_n = 0;
    c->zp_filter[0] = '\0';
    c->site_lat = c->site_lon = NAN;
    c->cr_sigclip = 4.5;
    c->cr_objlim = 5;
}

void pm_config_load(void)
{
    pm_config_defaults();
    char *p = conf_path();
    GKeyFile *k = g_key_file_new();
    if (g_key_file_load_from_file(k, p, G_KEY_FILE_NONE, NULL)) {
        PmConfig *c = &A.cfg;
        GError *e = NULL;
#define GETD(grp, key, dst) do { double v = g_key_file_get_double(k, grp, key, &e); \
        if (!e) dst = v; else { g_error_free(e); e = NULL; } } while (0)
        GETD("telescopio", "focal_mm", c->focal_mm);
        GETD("telescopio", "apertura_mm", c->aperture_mm);
        GETD("camara", "pixel_um", c->pixel_um);
        GETD("camara", "escala_arcsec_px", c->plate_scale);
        GETD("camara", "ganancia", c->gain);
        GETD("camara", "ruido_lectura", c->rdnoise);
        GETD("camara", "saturacion", c->saturation);
        GETD("fotometria", "zp", c->zp);
        GETD("fotometria", "zp_error", c->zp_err);
        GETD("sitio", "latitud", c->site_lat);
        GETD("sitio", "longitud_este", c->site_lon);
        GETD("rayos_cosmicos", "umbral_sigma", c->cr_sigclip);
        GETD("rayos_cosmicos", "limite_estrellas", c->cr_objlim);
        GETD("fotometria", "apertura", A.phot.r_ap);
        GETD("fotometria", "anillo_int", A.phot.r_in);
        GETD("fotometria", "anillo_ext", A.phot.r_out);
        double bms = A.blink_ms, bsp = A.blink_speed;
        GETD("blink", "intervalo_ms", bms);
        GETD("blink", "velocidad", bsp);
        A.blink_ms = bms >= 50 && bms <= 10000 ? (int)bms : 500;
        A.blink_speed = bsp >= 0 && bsp < PM_BLINK_NSPEEDS ? (int)bsp : 0;
        double b = 1, ph = 1, zn = 0;
        GETD("camara", "binning", b);
        GETD("general", "preferir_cabecera", ph);
        GETD("fotometria", "zp_estrellas", zn);
#undef GETD
        c->binning = b >= 1 ? (int)b : 1;
        c->prefer_header = ph != 0;
        c->zp_n = (int)zn;
        char *f = g_key_file_get_string(k, "fotometria", "zp_filtro", NULL);
        if (f) { snprintf(c->zp_filter, sizeof c->zp_filter, "%s", f); g_free(f); }
        struct { const char *key; char *dst; size_t n; } os[] = {
            { "nombre", c->obs_name, sizeof c->obs_name }, { "contacto", c->obs_contact, sizeof c->obs_contact },
            { "codigo_aavso", c->obs_aavso, sizeof c->obs_aavso }, { "codigo_mpc", c->obs_mpc, sizeof c->obs_mpc } };
        for (size_t q = 0; q < sizeof os / sizeof os[0]; q++) {
            char *v = g_key_file_get_string(k, "observador", os[q].key, NULL);
            if (v) { snprintf(os[q].dst, os[q].n, "%s", v); g_free(v); }
        }
        if (!(A.phot.r_ap > 0)) A.phot.r_ap = 5;
        if (A.phot.r_in < A.phot.r_ap) A.phot.r_in = A.phot.r_ap + 4;
        if (A.phot.r_out < A.phot.r_in + 1) A.phot.r_out = A.phot.r_in + 5;
        A.phot.zp = c->zp;
    }
    g_key_file_free(k);
    g_free(p);
}

void pm_config_save(void)
{
    PmConfig *c = &A.cfg;
    GKeyFile *k = g_key_file_new();
    g_key_file_set_comment(k, NULL, NULL, _(" Photometria: configuración (se puede editar a mano)"), NULL);
    g_key_file_set_double(k, "telescopio", "focal_mm", c->focal_mm);
    g_key_file_set_double(k, "telescopio", "apertura_mm", c->aperture_mm);
    g_key_file_set_double(k, "camara", "pixel_um", c->pixel_um);
    g_key_file_set_double(k, "camara", "escala_arcsec_px", c->plate_scale);
    g_key_file_set_integer(k, "camara", "binning", c->binning);
    g_key_file_set_double(k, "camara", "ganancia", c->gain);
    g_key_file_set_double(k, "camara", "ruido_lectura", c->rdnoise);
    g_key_file_set_double(k, "camara", "saturacion", c->saturation);
    g_key_file_set_integer(k, "general", "preferir_cabecera", c->prefer_header);
    g_key_file_set_double(k, "fotometria", "zp", A.phot.zp);
    if (!isnan(c->zp_err)) g_key_file_set_double(k, "fotometria", "zp_error", c->zp_err);
    g_key_file_set_integer(k, "fotometria", "zp_estrellas", c->zp_n);
    if (isfinite(c->site_lat)) g_key_file_set_double(k, "sitio", "latitud", c->site_lat);
    if (isfinite(c->site_lon)) g_key_file_set_double(k, "sitio", "longitud_este", c->site_lon);
    g_key_file_set_string(k, "fotometria", "zp_filtro", c->zp_filter);
    if (c->obs_name[0]) g_key_file_set_string(k, "observador", "nombre", c->obs_name);
    if (c->obs_contact[0]) g_key_file_set_string(k, "observador", "contacto", c->obs_contact);
    if (c->obs_aavso[0]) g_key_file_set_string(k, "observador", "codigo_aavso", c->obs_aavso);
    if (c->obs_mpc[0]) g_key_file_set_string(k, "observador", "codigo_mpc", c->obs_mpc);
    g_key_file_set_integer(k, "blink", "intervalo_ms", A.blink_ms);
    g_key_file_set_integer(k, "blink", "velocidad", A.blink_speed);
    g_key_file_set_double(k, "rayos_cosmicos", "umbral_sigma", c->cr_sigclip);
    g_key_file_set_double(k, "rayos_cosmicos", "limite_estrellas", c->cr_objlim);
    g_key_file_set_double(k, "fotometria", "apertura", A.phot.r_ap);
    g_key_file_set_double(k, "fotometria", "anillo_int", A.phot.r_in);
    g_key_file_set_double(k, "fotometria", "anillo_ext", A.phot.r_out);
    char *p = conf_path();
    char *dir = g_path_get_dirname(p);
    g_mkdir_with_parents(dir, 0755);
    gsize len;
    char *data = g_key_file_to_data(k, &len, NULL);
    if (!g_file_set_contents(p, data, (gssize)len, NULL)) pm_status(1, _("No se pudo guardar la configuración en %s"), p);
    g_free(data);
    g_free(dir);
    g_free(p);
    g_key_file_free(k);
}

/* Escala en ″/píxel, en este orden:
 *   1. WCS de la cabecera (CD1_1… o CDELT1/2): la más exacta, viene de una
 *      reducción astrométrica.
 *   2. FOCALLEN y XPIXSZ de la cabecera (convención MaxIm: XPIXSZ ya incluye
 *      el binning), o PIXSCALE / SECPIX.
 *   3. La escala escrita a mano en Telescopio, cámara y escala.
 *   4. Focal y píxel de la configuración (por el binning de la imagen).
 * Las dos primeras solo si está marcado "usar la cabecera". 0 si no se sabe. */
double pm_arcsec_per_px(const PmImage *img, const char **source)
{
    double f, px, bin, a, b, c, d;
    if (source) *source = NULL;
    if (img && A.cfg.prefer_header) {
        if (pm_header_get_double(img->hdr, "CD1_1", &a) && pm_header_get_double(img->hdr, "CD2_2", &d)) {
            b = c = 0;
            pm_header_get_double(img->hdr, "CD1_2", &b);
            pm_header_get_double(img->hdr, "CD2_1", &c);
            double det = fabs(a * d - b * c);
            if (det > 0) { if (source) *source = _("WCS de la cabecera"); return sqrt(det) * 3600; }
        }
        if (pm_header_get_double(img->hdr, "CDELT1", &a) && pm_header_get_double(img->hdr, "CDELT2", &d) && a != 0 && d != 0) {
            if (source) *source = _("WCS de la cabecera");
            return sqrt(fabs(a * d)) * 3600;
        }
        if (pm_header_get_double(img->hdr, "FOCALLEN", &f) && f > 0 && pm_header_get_double(img->hdr, "XPIXSZ", &px) && px > 0) {
            if (source) *source = _("FOCALLEN y XPIXSZ de la cabecera");
            return 206.264806 * px / f;
        }
        double sc;
        if (pm_header_get_double(img->hdr, "PIXSCALE", &sc) && sc > 0) { if (source) *source = _("PIXSCALE de la cabecera"); return sc; }
        if (pm_header_get_double(img->hdr, "SECPIX", &sc) && sc > 0) { if (source) *source = _("SECPIX de la cabecera"); return sc; }
    }
    if (A.cfg.plate_scale > 0) {
        if (source) *source = _("escala escrita a mano");
        return A.cfg.plate_scale;
    }
    if (A.cfg.focal_mm > 0 && A.cfg.pixel_um > 0) {
        bin = A.cfg.binning > 0 ? A.cfg.binning : 1;
        if (img && pm_header_get_double(img->hdr, "XBINNING", &f) && f >= 1) bin = f;
        if (source) *source = _("focal y píxel de la configuración");
        return 206.264806 * A.cfg.pixel_um * bin / A.cfg.focal_mm;
    }
    return 0;
}

/* Parámetros de fotometría para una imagen: radios y ZP del panel, cámara
 * de la configuración, y la cabecera encima si así se eligió. */
void pm_phot_params_for(const PmImage *img, PmPhotParams *p)
{
    *p = A.phot;
    p->gain = A.cfg.gain;
    p->rdnoise = A.cfg.rdnoise;
    p->saturation = A.cfg.saturation;
    p->exptime = 0;
    if (!img) return;
    PmPhotParams h;
    pm_phot_defaults(&h);
    pm_phot_from_header(&h, img->hdr);
    p->exptime = h.exptime;
    int pref = A.cfg.prefer_header;
    if (h.gain > 0 && (pref || p->gain <= 0)) p->gain = h.gain;
    if (h.rdnoise > 0 && (pref || p->rdnoise <= 0)) p->rdnoise = h.rdnoise;
    if (h.saturation > 0 && (pref || p->saturation <= 0)) p->saturation = h.saturation;
}

void pm_fmt_length(char *out, size_t len, double px, const PmImage *img)
{
    double s = pm_arcsec_per_px(img, NULL);
    if (s > 0) {
        double as = px * s;
        if (as >= 120) snprintf(out, len, "%.1f px · %.2f′", px, as / 60);
        else snprintf(out, len, "%.2f px · %.2f″", px, as);
    } else snprintf(out, len, "%.2f px", px);
}

/* ---------- diálogo ---------- */

static GtkWidget *row_spin(GtkWidget *t, int row, const char *label, double lo, double hi, double step,
                           int dig, double val, const char *unit, const char *tip)
{
    GtkWidget *l = gtk_label_new(label);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), (guint)dig);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    gtk_widget_set_tooltip_text(s, tip);
    gtk_entry_set_activates_default(GTK_ENTRY(s), TRUE);
    GtkWidget *u = gtk_label_new(unit);
    gtk_misc_set_alignment(GTK_MISC(u), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, (guint)row, (guint)row + 1, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), s, 1, 2, (guint)row, (guint)row + 1, GTK_FILL | GTK_EXPAND, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), u, 2, 3, (guint)row, (guint)row + 1, GTK_FILL, 0, 4, 2);
    return s;
}

static struct { GtkWidget *focal, *ap, *pix, *bin, *info, *scale; } D;

static void update_info(GtkWidget *w, gpointer d)
{
    double f = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.focal));
    double a = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.ap));
    double px = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.pix));
    double b = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.bin));
    double direct = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.scale));
    char t[300];
    g_strlcpy(t, _("Completá focal y tamaño de píxel, o escribí la escala directamente."), sizeof t);
    if (direct > 0) {
        int n = snprintf(t, sizeof t, _("Escala: %.3f ″/px (escrita a mano)"), direct);
        if (a > 0) snprintf(t + n, sizeof t - (size_t)n, _("\n%.1f píxeles por disco de Rayleigh"), 138.0 / a / direct);
    } else if (f > 0 && px > 0) {
        double s = 206.264806 * px * b / f;
        int n = snprintf(t, sizeof t, _("Escala: %.3f ″/px"), s);
        if (a > 0) {
            double dawes = 116.0 / a, rayleigh = 138.0 / a;
            n += snprintf(t + n, sizeof t - (size_t)n, _("  ·  f/%.1f  ·  Dawes %.2f″, Rayleigh %.2f″"), f / a, dawes, rayleigh);
            /* Muestreo de Nyquist: 2 píxeles por resolución. */
            snprintf(t + n, sizeof t - (size_t)n, _("\n%.1f píxeles por disco de Rayleigh"), rayleigh / s);
        }
    }
    gtk_label_set_text(GTK_LABEL(D.info), t);
}

void pm_config_dialog(void)
{
    PmConfig *c = &A.cfg;
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Telescopio, cámara y escala"), GTK_WINDOW(A.window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    GtkWidget *vb = GTK_DIALOG(dlg)->vbox;
    gtk_container_set_border_width(GTK_CONTAINER(dlg), 6);

    GtkWidget *f1 = gtk_frame_new(_("Telescopio"));
    GtkWidget *t1 = gtk_table_new(2, 3, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(t1), 4);
    D.focal = row_spin(t1, 0, _("Distancia focal"), 0, 100000, 1, 0, c->focal_mm, "mm", _("Focal efectiva (con barlow o reductor)"));
    D.ap = row_spin(t1, 1, _("Abertura"), 0, 10000, 1, 0, c->aperture_mm, "mm", _("Diámetro del objetivo (para f/ y resolución)"));
    gtk_container_add(GTK_CONTAINER(f1), t1);
    gtk_box_pack_start(GTK_BOX(vb), f1, FALSE, FALSE, 4);

    GtkWidget *f2 = gtk_frame_new(_("Cámara"));
    GtkWidget *t2 = gtk_table_new(6, 3, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(t2), 4);
    D.pix = row_spin(t2, 0, _("Tamaño de píxel"), 0, 100, 0.01, 2, c->pixel_um, "µm", _("Sin binning"));
    D.bin = row_spin(t2, 1, _("Binning"), 1, 8, 1, 0, c->binning, "", _("Se usa XBINNING de la cabecera si está"));
    GtkWidget *gain = row_spin(t2, 2, _("Ganancia"), 0, 1000, 0.01, 3, c->gain, "e⁻/ADU", _("0 = desconocida (se usa la de la cabecera o el modelo empírico)"));
    GtkWidget *rn = row_spin(t2, 3, _("Ruido de lectura"), 0, 1000, 0.1, 2, c->rdnoise, "e⁻", "");
    GtkWidget *sat = row_spin(t2, 4, _("Saturación"), 0, 1e9, 100, 0, c->saturation, "ADU", _("0 = sin control de saturación"));
    gtk_container_add(GTK_CONTAINER(f2), t2);
    gtk_box_pack_start(GTK_BOX(vb), f2, FALSE, FALSE, 4);

    GtkWidget *f3 = gtk_frame_new(_("Escala de placa"));
    GtkWidget *v3 = gtk_vbox_new(FALSE, 2);
    gtk_container_set_border_width(GTK_CONTAINER(v3), 4);
    GtkWidget *t3 = gtk_table_new(1, 3, FALSE);
    D.scale = row_spin(t3, 0, _("Escala directa"), 0, 1000, 0.001, 4, c->plate_scale, "″/px",
                       _("0 = calcularla con la focal y el píxel. Útil si la medís con una astrometría o con una estrella doble conocida"));
    gtk_box_pack_start(GTK_BOX(v3), t3, FALSE, FALSE, 0);
    GtkWidget *ord = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(ord), _("<small>Orden en que se busca la escala de cada imagen:\n"
        "1. WCS de la cabecera (CD o CDELT, de una astrometría)\n"
        "2. FOCALLEN y XPIXSZ, PIXSCALE o SECPIX de la cabecera\n"
        "3. La escala directa de acá\n"
        "4. Focal × píxel × binning de acá\n"
        "(1 y 2 solo con «usar los valores de la cabecera» marcado)</small>"));
    gtk_misc_set_alignment(GTK_MISC(ord), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(v3), ord, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(f3), v3);
    gtk_box_pack_start(GTK_BOX(vb), f3, FALSE, FALSE, 4);

    GtkWidget *ph = gtk_check_button_new_with_label(_("Usar los valores de la cabecera FITS cuando estén (FOCALLEN, XPIXSZ, EGAIN, RDNOISE, SATURATE)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ph), c->prefer_header);
    gtk_box_pack_start(GTK_BOX(vb), ph, FALSE, FALSE, 4);
    D.info = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(D.info), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), D.info, FALSE, FALSE, 4);
    g_signal_connect(D.focal, "value-changed", G_CALLBACK(update_info), NULL);
    g_signal_connect(D.ap, "value-changed", G_CALLBACK(update_info), NULL);
    g_signal_connect(D.pix, "value-changed", G_CALLBACK(update_info), NULL);
    g_signal_connect(D.bin, "value-changed", G_CALLBACK(update_info), NULL);
    g_signal_connect(D.scale, "value-changed", G_CALLBACK(update_info), NULL);
    update_info(NULL, NULL);

    gtk_widget_show_all(dlg);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        c->focal_mm = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.focal));
        c->aperture_mm = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.ap));
        c->pixel_um = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.pix));
        c->plate_scale = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.scale));
        c->binning = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(D.bin));
        c->gain = gtk_spin_button_get_value(GTK_SPIN_BUTTON(gain));
        c->rdnoise = gtk_spin_button_get_value(GTK_SPIN_BUTTON(rn));
        c->saturation = gtk_spin_button_get_value(GTK_SPIN_BUTTON(sat));
        c->prefer_header = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ph));
        pm_config_save();
        pm_log("config", "escala=%.4f focal=%.1f apertura=%.1f pixel=%.3f bin=%d gain=%.3f rn=%.2f sat=%.0f cabecera=%d",
               c->plate_scale, c->focal_mm, c->aperture_mm, c->pixel_um, c->binning, c->gain, c->rdnoise, c->saturation, c->prefer_header);
        pm_mirilla_update(A.active);
    }
    gtk_widget_destroy(dlg);
}
