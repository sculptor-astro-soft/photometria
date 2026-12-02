/* Photometria — filtros astronómicos: bandas de isofotas, Larson-Sekanina,
 * normalización 1/ρ, división por el perfil azimutal y deconvolución de
 * Richardson-Lucy.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/comet.h"
#include "../core/contour.h"
#include "../core/load.h"
#include "../core/deconv.h"
#include "../core/seeing.h"
#include "i18n.h"
#include <gdk/gdkkeysyms.h>

#include <math.h>
#include <string.h>

static char *derived(const PmImage *src, const char *suffix)
{
    const char *name = pm_image_name(src);
    const char *dot = strrchr(name, '.');
    int n = dot ? (int)(dot - name) : (int)strlen(name);
    char *dir = src->path ? g_path_get_dirname(src->path) : g_strdup(A.last_dir[0] ? A.last_dir : ".");
    char *file = g_strdup_printf("%.*s%s.fits", n, name, suffix);
    char *p = g_build_filename(dir, file, NULL);
    g_free(dir);
    g_free(file);
    return p;
}

static void busy(int on)
{
    if (!A.window->window) return;
    GdkCursor *c = on ? gdk_cursor_new(GDK_WATCH) : NULL;
    gdk_window_set_cursor(A.window->window, c);
    if (c) gdk_cursor_unref(c);
    while (gtk_events_pending()) gtk_main_iteration();
}

static void open_result(PmImage *out, const PmImage *src, const char *suffix, const char *what)
{
    char *path = derived(src, suffix);
    pm_image_set_path(out, path);
    out->modified = 1;
    pm_header_add_history(out->hdr, what);
    pm_log("filter", "file=%s %s out=%s", src->path ? src->path : "-", what, path);
    g_free(path);
    pm_open_image(out, PM_PRESET_AUTO);
}

static GtkWidget *add_spin(GtkWidget *t, int row, const char *lab, double lo, double hi, double step, int dig, double val, const char *tip)
{
    GtkWidget *l = gtk_label_new(lab);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), dig);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    gtk_entry_set_activates_default(GTK_ENTRY(s), TRUE);
    if (tip) { gtk_widget_set_tooltip_text(s, tip); gtk_widget_set_tooltip_text(l, tip); }
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, (guint)row, (guint)row + 1, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), s, 1, 2, (guint)row, (guint)row + 1, GTK_FILL | GTK_EXPAND, 0, 4, 2);
    return s;
}

static GtkWidget *dialog(const char *title, GtkWidget **table, const char *note)
{
    GtkWidget *dlg = gtk_dialog_new_with_buttons(title, GTK_WINDOW(A.window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, _("Aplicar"), GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    *table = gtk_table_new(8, 2, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(*table), 6);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), *table, FALSE, FALSE, 0);
    if (note) {
        GtkWidget *l = gtk_label_new(note);
        gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
        gtk_widget_set_size_request(l, 380, -1);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), l, FALSE, FALSE, 6);
    }
    return dlg;
}

/* ---------- bandas de isofotas ---------- */

void pm_bands_dialog(void)
{
    PmWin *w = A.active;
    if (!w) { pm_message(GTK_MESSAGE_INFO, _("Primero abrí o elegí una imagen.")); return; }
    static double n = 10, kmin = 3;
    static int lg = 1;
    GtkWidget *t, *dlg = dialog(_("Isofotas en bandas"), &t,
        _("Cada píxel toma el valor de la isofota más alta que supera: la imagen queda en escalones que muestran la forma "
        "de la luz (galaxias, cometas, nebulosas, halos). El fondo queda por debajo del primer nivel."));
    GtkWidget *sn = add_spin(t, 0, _("Niveles"), 2, 64, 1, 0, n, NULL);
    GtkWidget *sk = add_spin(t, 1, _("El más bajo (σ del fondo)"), 0.5, 1000, 0.5, 1, kmin, NULL);
    GtkWidget *cl = gtk_check_button_new_with_label(_("Logarítmicos (igual paso en magnitudes)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(cl), lg);
    gtk_table_attach(GTK_TABLE(t), cl, 0, 2, 2, 3, GTK_FILL, 0, 4, 2);
    gtk_widget_show_all(dlg);
    gtk_widget_grab_focus(gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK));
    int r = gtk_dialog_run(GTK_DIALOG(dlg));
    n = gtk_spin_button_get_value(GTK_SPIN_BUTTON(sn));
    kmin = gtk_spin_button_get_value(GTK_SPIN_BUTTON(sk));
    lg = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(cl));
    gtk_widget_destroy(dlg);
    if (r != GTK_RESPONSE_OK) return;
    PmImage *img = w->doc->img;
    PmStats st;
    pm_stats_image(img, img->nchan == 3 ? 1 : 0, &st);
    double lev[64];
    int nl = pm_contour_levels(st.bg, st.bg_sigma, st.max, kmin, (int)n, lg, lev);
    if (!nl) { pm_message(GTK_MESSAGE_INFO, _("No hay señal por encima de %.1f σ."), kmin); return; }
    busy(1);
    PmImage *out = pm_isophote_bands(img, lev, nl);
    busy(0);
    if (!out) { pm_message(GTK_MESSAGE_ERROR, _("Sin memoria.")); return; }
    char what[160];
    snprintf(what, sizeof what, "Isofotas en bandas: %d niveles %s desde %.1f sigma", nl, lg ? "log" : "lineales", kmin);
    open_result(out, img, "_isofotas", what);
}

/* ---------- cometas ---------- */

enum { CF_LS = 0, CF_RHO, CF_AZ };

static void default_center(PmWin *w, double *x, double *y)
{
    PmImage *img = w->doc->img;
    if (w->has_mark) { *x = w->mark.x; *y = w->mark.y; return; }
    /* el máximo suavizado cerca del cursor, o del centro de la imagen */
    *x = w->cur_in ? w->cur_x : img->w / 2.0;
    *y = w->cur_in ? w->cur_y : img->h / 2.0;
    pm_bright_center(img, img->nchan == 3 ? 1 : 0, x, y, w->cur_in ? 15 : (int)(fmin(img->w, img->h) / 4));
}

void pm_comet_dialog(int kind)
{
    PmWin *w = A.active;
    if (!w) { pm_message(GTK_MESSAGE_INFO, _("Primero abrí o elegí una imagen del cometa.")); return; }
    PmImage *img = w->doc->img;
    static double dr = 0, dth = 10;
    double cx, cy;
    default_center(w, &cx, &cy);
    PmStats st;
    pm_stats_image(img, img->nchan == 3 ? 1 : 0, &st);
    static const char *titles[] = { N_("Larson-Sekanina (gradiente rotacional y radial)"), N_("Normalización 1/ρ"), N_("División por el perfil azimutal") };
    static const char *notes[] = {
        N_("B = 2·A(r, θ) − A(r − Δr, θ − Δθ) − A(r − Δr, θ + Δθ) alrededor del núcleo (Larson y Sekanina 1984). "
        "Con Δr = 0 es un gradiente rotacional puro: realza chorros, colas y estructura radial. Con Δθ = 0, un gradiente "
        "radial: realza capas y arcos. Δθ de 5° a 20° es lo usual. Crea artefactos simétricos: no sirve para medir."),
        N_("Multiplica (imagen − fondo) por la distancia al núcleo: una coma estacionaria cae como 1/ρ, así queda pareja y se "
        "ven las asimetrías (Samarasinha y Larson 2014)."),
        N_("Divide (imagen − fondo) por la mediana de cada anillo alrededor del núcleo: lo que es más brillante que el "
        "promedio a esa distancia queda por encima de 1 (chorros, colas, desprendimientos)."),
    };
    GtkWidget *t, *dlg = dialog(_(titles[kind]), &t, _(notes[kind]));
    GtkWidget *sx = add_spin(t, 0, _("Núcleo x"), 0, img->w, 0.1, 2, cx + 0.5, _("Convención FITS. Por omisión: la medición fijada con clic, o el centro de brillo"));
    GtkWidget *sy = add_spin(t, 1, _("Núcleo y"), 0, img->h, 0.1, 2, cy + 0.5, NULL);
    GtkWidget *refine = gtk_check_button_new_with_label(_("Buscar el centro de brillo cerca de ese punto"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(refine), TRUE);
    gtk_table_attach(GTK_TABLE(t), refine, 0, 2, 2, 3, GTK_FILL, 0, 4, 2);
    GtkWidget *sdr = NULL, *sth = NULL, *sbg = NULL;
    if (kind == CF_LS) {
        sdr = add_spin(t, 3, "Δr (px)", 0, 50, 0.5, 1, dr, _("0 = gradiente rotacional puro"));
        sth = add_spin(t, 4, _("Δθ (grados)"), 0, 90, 0.5, 1, dth, _("0 = gradiente radial puro"));
    } else sbg = add_spin(t, 3, _("Fondo (ADU)"), -1e9, 1e9, 1, 1, st.bg, _("Cielo lejos del cometa"));
    gtk_widget_show_all(dlg);
    gtk_widget_grab_focus(gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK));
    int r = gtk_dialog_run(GTK_DIALOG(dlg));
    cx = gtk_spin_button_get_value(GTK_SPIN_BUTTON(sx)) - 0.5;
    cy = gtk_spin_button_get_value(GTK_SPIN_BUTTON(sy)) - 0.5;
    int ref = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(refine));
    double bg = sbg ? gtk_spin_button_get_value(GTK_SPIN_BUTTON(sbg)) : 0;
    if (sdr) { dr = gtk_spin_button_get_value(GTK_SPIN_BUTTON(sdr)); dth = gtk_spin_button_get_value(GTK_SPIN_BUTTON(sth)); }
    gtk_widget_destroy(dlg);
    if (r != GTK_RESPONSE_OK) return;
    if (ref) pm_bright_center(img, img->nchan == 3 ? 1 : 0, &cx, &cy, 6);
    busy(1);
    PmImage *out = kind == CF_LS ? pm_larson_sekanina(img, cx, cy, dr, dth) : kind == CF_RHO ? pm_radial_rho(img, cx, cy, bg)
                                                                              : pm_azimuthal_div(img, cx, cy, bg);
    busy(0);
    if (!out) { pm_message(GTK_MESSAGE_ERROR, _("Sin memoria.")); return; }
    char what[200];
    if (kind == CF_LS) snprintf(what, sizeof what, "Larson-Sekanina dr=%.1f px dtheta=%.1f deg centro (%.2f, %.2f)", dr, dth, cx + 0.5, cy + 0.5);
    else snprintf(what, sizeof what, "%s centro (%.2f, %.2f) fondo %.6g", kind == CF_RHO ? "Normalizacion 1/rho" : "Division por perfil azimutal",
                  cx + 0.5, cy + 0.5, bg);
    open_result(out, img, kind == CF_LS ? "_ls" : kind == CF_RHO ? "_rho" : "_azimutal", what);
}

/* ---------- deconvolución ---------- */

static int cancel_flag;
static GtkWidget *prog_lbl;

static int deconv_progress(int it, int n, void *d)
{
    char t[120];
    snprintf(t, sizeof t, _("Richardson-Lucy: iteración %d de %d… (Esc cancela)"), it + 1, n);
    pm_status(1, "%s", t);
    while (gtk_events_pending()) gtk_main_iteration();
    return cancel_flag;
}

static gboolean deconv_key(GtkWidget *w, GdkEventKey *ev, gpointer d)
{
    if (ev->keyval == GDK_Escape) { cancel_flag = 1; return TRUE; }
    return FALSE;
}

static void on_psf_changed(GtkComboBox *c, GtkWidget **ws)
{
    int k = gtk_combo_box_get_active(c);
    gtk_widget_set_sensitive(ws[0], k != PM_PSF_STAR);
    gtk_widget_set_sensitive(ws[1], k == PM_PSF_MOFFAT);
    gtk_widget_set_sensitive(ws[2], k == PM_PSF_STAR);
}

void pm_deconv_dialog(void)
{
    PmWin *w = A.active;
    if (!w) { pm_message(GTK_MESSAGE_INFO, _("Primero abrí o elegí una imagen.")); return; }
    PmImage *img = w->doc->img;
    static PmDeconvParams p;
    static int init;
    if (!init) { pm_deconv_defaults(&p); init = 1; }
    /* FWHM por omisión: la medición fijada, o el seeing de la imagen. */
    double fw = p.fwhm;
    if (w->has_mark && isfinite(w->mark.fwhm) && w->mark.fwhm > 0.8) fw = w->mark.fwhm;
    GtkWidget *t, *dlg = dialog(_("Deconvolución de Richardson-Lucy"), &t,
        _("Sirve para ver detalle: planetas, la Luna, dobles cerradas, núcleos de cometas y galaxias. Recupera algo de la "
        "resolución que borró el seeing si se conoce la PSF (la forma de una estrella). Cada iteración afina más pero "
        "también amplifica el ruido y deja anillos oscuros alrededor de lo brillante: de 10 a 50 iteraciones suele "
        "alcanzar. Conserva el flujo total, pero no sirve para fotometría ni astrometría: medí siempre en la imagen original."));
    GtkWidget *psf = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(psf), _("Gaussiana (FWHM)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(psf), _("Moffat (FWHM y β)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(psf), w->has_mark ? _("La estrella fijada con clic") : _("La estrella fijada con clic (no hay ninguna)"));
    gtk_table_attach(GTK_TABLE(t), gtk_label_new("PSF"), 0, 1, 0, 1, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), psf, 1, 2, 0, 1, GTK_FILL | GTK_EXPAND, 0, 4, 2);
    GtkWidget *ws[3];
    ws[0] = add_spin(t, 1, _("FWHM (px)"), 0.5, 50, 0.1, 2, fw, _("De la medición fijada, del perfil radial o del seeing"));
    ws[1] = add_spin(t, 2, _("β (Moffat)"), 1.1, 20, 0.1, 2, p.beta, _("2.5 a 4 es típico de las estrellas reales"));
    ws[2] = add_spin(t, 3, _("Caja de la estrella (px)"), 7, 101, 2, 0, p.star_box, _("Lado de la región que se toma como PSF"));
    GtkWidget *it = add_spin(t, 4, _("Iteraciones"), 1, 500, 1, 0, p.iterations, NULL);
    g_signal_connect(psf, "changed", G_CALLBACK(on_psf_changed), ws);
    gtk_combo_box_set_active(GTK_COMBO_BOX(psf), p.psf == PM_PSF_STAR && !w->has_mark ? PM_PSF_GAUSS : p.psf);
    on_psf_changed(GTK_COMBO_BOX(psf), ws);
    gtk_widget_show_all(dlg);
    gtk_widget_grab_focus(gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK));
    int r;
    while ((r = gtk_dialog_run(GTK_DIALOG(dlg))) == GTK_RESPONSE_OK) {
        p.psf = gtk_combo_box_get_active(GTK_COMBO_BOX(psf));
        if (p.psf == PM_PSF_STAR && !w->has_mark) { pm_message(GTK_MESSAGE_INFO, _("Hacé clic sobre una estrella aislada y no saturada para fijarla.")); continue; }
        break;
    }
    p.fwhm = gtk_spin_button_get_value(GTK_SPIN_BUTTON(ws[0]));
    p.beta = gtk_spin_button_get_value(GTK_SPIN_BUTTON(ws[1]));
    p.star_box = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ws[2])) | 1;
    p.iterations = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(it));
    gtk_widget_destroy(dlg);
    if (r != GTK_RESPONSE_OK) return;
    PmDeconvParams q = p;
    if (q.psf == PM_PSF_STAR) { q.sx = w->mark.x; q.sy = w->mark.y; }
    cancel_flag = 0;
    gulong h = g_signal_connect(A.window, "key-press-event", G_CALLBACK(deconv_key), NULL);
    busy(1);
    char msg[200];
    GTimer *tm = g_timer_new();
    PmImage *out = pm_richardson_lucy(img, &q, deconv_progress, NULL, msg, sizeof msg);
    double secs = g_timer_elapsed(tm, NULL);
    g_timer_destroy(tm);
    busy(0);
    g_signal_handler_disconnect(A.window, h);
    (void)prog_lbl;
    if (!out) { pm_message(GTK_MESSAGE_WARNING, _("Deconvolución: %s"), msg); pm_status(1, " "); return; }
    char what[200];
    static const char *pn[] = { "gauss", "moffat", "estrella" };
    if (q.psf == PM_PSF_STAR) snprintf(what, sizeof what, "Richardson-Lucy %d iter, PSF estrella (%.1f, %.1f) caja %d", q.iterations, q.sx + 0.5, q.sy + 0.5, q.star_box);
    else snprintf(what, sizeof what, "Richardson-Lucy %d iter, PSF %s FWHM %.2f px%s", q.iterations, pn[q.psf], q.fwhm,
                  q.psf == PM_PSF_MOFFAT ? " beta" : "");
    open_result(out, img, "_rl", what);
    pm_status(1, _("Richardson-Lucy: %d iteraciones en %.1f s"), q.iterations, secs);
}
