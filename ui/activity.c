/* Photometria — ventana «Actividad y Afρ» para un objeto móvil (o variable):
 * apilado sobre el objeto y sobre las estrellas, perfiles comparados
 * (Luu 1992; Martino 2022), residuo objeto − estrella y Afρ(ρ) (A'Hearn et al. 1984).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "i18n.h"
#include "../core/activity.h"
#include "../core/load.h"

#include <gdk/gdkkeysyms.h>
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static struct {
    GtkWidget *win, *half, *imgs, *verdict, *r, *delta, *alpha, *band, *msun, *beta, *scale, *sky, *afinfo, *progress, *busy_box;
    PmPlot *prof, *af;
    const PmSeries *s;
    const PmDiffPhot *d;
    int k, calibrate, busy, cancel;
    PmActStack st;
    PmActResult res;
    float *resid;
    char name[32];
    /* para exportar */
    double rho_px[256], rho_km[256], mag[256], afr[256], afr0[256];
    int naf;
} V;

static const struct { const char *band; double msun; } SUN[] = {
    /* Magnitud aparente del Sol: V −26.74 y R −27.15 como en los trabajos de Afρ (p. ej. Kyiv, La Sagra);
     * B −26.09 (Korsun et al.); sin filtro se usa V. Se puede escribir otra. */
    { "V", -26.74 }, { "R", -27.15 }, { "B", -26.09 }, { "C", -26.74 } };

static double num(GtkWidget *e)
{
    const char *t = gtk_entry_get_text(GTK_ENTRY(e));
    char *end;
    double v = g_ascii_strtod(t, &end);
    return end != t ? v : NAN;
}

static void set_num(GtkWidget *e, double v, const char *fmt)
{
    char t[48] = "";
    if (isfinite(v)) snprintf(t, sizeof t, fmt, v);
    gtk_entry_set_text(GTK_ENTRY(e), t);
}

/* ---------- imágenes ---------- */

static void draw_cut(cairo_t *cr, const float *img, int w, double x0, double y0, double size, double lo, double hi, const char *title)
{
    cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, w);
    unsigned char *px = cairo_image_surface_get_data(sf);
    int stride = cairo_image_surface_get_stride(sf);
    double k = asinh(10.0);
    for (int y = 0; y < w; y++) {
        guint32 *row = (guint32 *)(px + (size_t)(w - 1 - y) * stride);   /* fila 1 abajo */
        for (int x = 0; x < w; x++) {
            float v = img ? img[y * w + x] : NAN;
            double t = isfinite(v) ? (v - lo) / (hi - lo) : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : asinh(10 * t) / k;
            unsigned c = (unsigned)(t * 255 + 0.5);
            row[x] = A.night ? (c << 16) : (c << 16) | (c << 8) | c;
        }
    }
    cairo_surface_mark_dirty(sf);
    cairo_save(cr);
    cairo_translate(cr, x0, y0);
    cairo_scale(cr, size / w, size / w);
    cairo_set_source_surface(cr, sf, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_surface_destroy(sf);
    cairo_set_source_rgb(cr, A.night ? 0.9 : 0.1, A.night ? 0 : 0.1, A.night ? 0 : 0.1);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11);
    cairo_move_to(cr, x0, y0 + size + 14);
    cairo_show_text(cr, title);
}

static gboolean imgs_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    int W = wd->allocation.width, H = wd->allocation.height;
    cairo_set_source_rgb(cr, 0.93, 0.93, 0.93);
    cairo_paint(cr);
    if (!V.st.obj) {
        cairo_set_source_rgb(cr, 0.3, 0.3, 0.3);
        cairo_move_to(cr, 10, 20);
        cairo_show_text(cr, _("Calculando…"));
        cairo_destroy(cr);
        return TRUE;
    }
    double size = fmin((W - 40) / 3.0, H - 30);
    int w = V.st.w;
    /* misma escala para los tres: del cielo al pico del objeto */
    double sky = pm_act_sky(V.st.obj, w, V.st.half + 0.5, V.st.half + 0.5, 0.75 * V.st.half, V.st.half), peak = 0;
    for (int q = 0; q < w * w; q++) if (isfinite(V.st.obj[q])) peak = fmax(peak, V.st.obj[q] - sky);
    float *sc = g_new(float, w * w);
    double fo = pm_act_aperture(V.st.obj, w, V.st.half + 0.5, V.st.half + 0.5, 1.0 * V.st.fwhm, sky);
    double fs = pm_act_aperture(V.st.star, w, V.st.half + 0.5, V.st.half + 0.5, 1.0 * V.st.fwhm, 0);
    double k = fs > 0 ? fo / fs : 1;
    for (int q = 0; q < w * w; q++) sc[q] = (float)(V.st.star[q] * k + sky);
    char t1[80], t2[80];
    snprintf(t1, sizeof t1, _("%s: %d cuadros"), V.name, V.st.nobj);
    snprintf(t2, sizeof t2, _("estrellas: %d recortes"), V.st.nstar);
    draw_cut(cr, V.st.obj, w, 10, 5, size, sky - 0.02 * peak, sky + peak, t1);
    draw_cut(cr, sc, w, 20 + size, 5, size, sky - 0.02 * peak, sky + peak, t2);
    if (V.resid) draw_cut(cr, V.resid, w, 30 + 2 * size, 5, size, -0.05 * peak, 0.3 * peak, _("objeto − estrella (×3)"));
    g_free(sc);
    cairo_destroy(cr);
    return TRUE;
}

/* ---------- perfil y Afρ ---------- */

static void update_profile(void)
{
    pm_plot_clear(V.prof);
    if (!V.st.obj) { pm_plot_redraw(V.prof); return; }
    int w = V.st.w;
    double c0 = V.st.half + 0.5, fw = V.st.fwhm > 0.5 ? V.st.fwhm : 3;
    double ssky = pm_act_sky(V.st.star, w, c0, c0, 0.75 * V.st.half, V.st.half);
    double osky = pm_act_sky(V.st.obj, w, c0, c0, 0.75 * V.st.half, V.st.half);
    double scx = c0, scy = c0, ocx = c0, ocy = c0;
    pm_act_centroid(V.st.star, w, 1.5 * fw, ssky, &scx, &scy);
    pm_act_centroid(V.st.obj, w, 1.5 * fw, osky, &ocx, &ocy);
    double rs[400], vs[400], es[400], ro[400], vo[400], eo[400];
    double rmax = fmin(V.st.half, 8 * fw);
    int ns = pm_act_profile(V.st.star, w, scx, scy, rmax, 0.5, rs, vs, es, 400);
    int no = pm_act_profile(V.st.obj, w, ocx, ocy, rmax, 0.5, ro, vo, eo, 400);
    double s0 = 0, o0 = 0;
    for (int i = 0; i < ns; i++) vs[i] -= ssky;
    for (int i = 0; i < no; i++) vo[i] -= osky;
    s0 = ns ? vs[0] : 1;
    o0 = no ? vo[0] : 1;
    /* normalizados al centro, como en los perfiles de Luu (1992) */
    /* en log10: la coma está donde el perfil ya cayó a un pocos por ciento del centro */
    int ks = 0, ko = 0;
    for (int i = 0; i < ns; i++) {
        double t = vs[i] / s0;
        if (!(t > 1e-4)) continue;
        rs[ks] = rs[i]; vs[ks] = log10(t); es[ks] = es[i] / fabs(s0) / (t * log(10)); ks++;
    }
    for (int i = 0; i < no; i++) {
        double t = vo[i] / o0;
        if (!(t > 1e-4)) continue;
        ro[ko] = ro[i]; vo[ko] = log10(t); eo[ko] = fmin(eo[i] / fabs(o0) / (t * log(10)), 1); ko++;
    }
    ns = ks; no = ko;
    pm_plot_set(V.prof, 0, rs, vs, ns, PM_PLOT_LINE, 0.15, 0.4, 0.8, _("estrellas"));
    pm_plot_set(V.prof, 1, ro, vo, no, PM_PLOT_POINTS, 0.85, 0.3, 0.1, V.name);
    pm_plot_set_err(V.prof, 1, eo);
    V.prof->s[1].size = 4;
    V.prof->show_err = 1;
    /* la zona donde se mide el exceso */
    double ymin = 0;
    for (int i = 0; i < ns; i++) ymin = fmin(ymin, vs[i]);
    double bx[2] = { 1.5 * (V.res.fwhm_star > 0 ? V.res.fwhm_star : fw), 3 * (V.res.fwhm_star > 0 ? V.res.fwhm_star : fw) }, by[2] = { ymin, ymin };
    pm_plot_set(V.prof, 2, bx, by, 2, PM_PLOT_LINE, 0.4, 0.7, 0.4, _("1.5–3 FWHM"));
    snprintf(V.prof->title, sizeof V.prof->title, "%s", _("Perfil radial normalizado al centro"));
    pm_plot_labels(V.prof, _("radio (px)"), _("log₁₀ (intensidad / centro)"));
    pm_plot_redraw(V.prof);
}

static void update_verdict(void)
{
    char t[600];
    const char *v = V.res.verdict == 2 ? _("EXTENDIDO: el perfil queda por encima del estelar (posible coma)")
                  : V.res.verdict == 1 ? _("dudoso: algo por encima del perfil estelar")
                  : _("compatible con un objeto puntual");
    snprintf(t, sizeof t, _("FWHM objeto %.2f px · estrellas %.2f px · luz de más entre 1.5 y 3 FWHM: %+.1f %% ± %.1f %% de la del núcleo · "
                            "luz no explicada por la PSF %.1f %%\n→ %s"),
             V.res.fwhm_obj, V.res.fwhm_star, 100 * V.res.excess, 100 * V.res.excess_err, 100 * V.res.ext_frac, v);
    gtk_label_set_text(GTK_LABEL(V.verdict), t);
}

static void update_afrho(void)
{
    if (!pm_experimental()) return;
    pm_plot_clear(V.af);
    V.naf = 0;
    char info[600] = "";
    double r = num(V.r), de = num(V.delta), al = num(V.alpha), ms = num(V.msun), be = num(V.beta), sc = num(V.scale);
    int w = V.st.w;
    if (!V.st.obj) goto out;
    if (!isfinite(V.st.zp)) {
        snprintf(info, sizeof info, "%s", _("Para Afρ hacen falta magnitudes de catálogo en las comparaciones (columna «Catálogo» de la ventana principal)."));
        goto out;
    }
    if (!(r > 0) || !(de > 0) || !(sc > 0) || !isfinite(ms)) {
        snprintf(info, sizeof info, "%s", _("Completá r, Δ (UA) y la escala (″/px) para calcular Afρ."));
        goto out;
    }
    double c0 = V.st.half + 0.5, fw = V.st.fwhm > 0.5 ? V.st.fwhm : 3, cx = c0, cy = c0;
    double skyfrac = num(V.sky);
    if (!(skyfrac > 0.3 && skyfrac < 0.98)) skyfrac = 0.8;
    double sky = pm_act_sky(V.st.obj, w, c0, c0, skyfrac * V.st.half, V.st.half);
    pm_act_centroid(V.st.obj, w, 1.5 * fw, sky, &cx, &cy);
    /* Corrección de apertura de las comparaciones: flujo total del apilado de estrellas (normalizado a 1 con lo medido). */
    double ssky = pm_act_sky(V.st.star, w, c0, c0, skyfrac * V.st.half, V.st.half);
    double g = pm_act_aperture(V.st.star, w, c0, c0, fmin(5 * fw, skyfrac * V.st.half - 1), ssky);
    double zp = V.st.zp + (g > 0 ? 2.5 * log10(g) : 0);
    double phase = (isfinite(al) && isfinite(be)) ? be * al : 0;   /* Afρ(0°) con un coeficiente lineal */
    double x[256], y[256], y0[256];
    for (double rp = fw; rp < skyfrac * V.st.half - 1 && V.naf < 256; rp += fmax(0.5, fw / 2)) {
        double f = pm_act_aperture(V.st.obj, w, cx, cy, rp, sky);
        if (!(f > 0)) continue;
        double m = zp - 2.5 * log10(f), rk = pm_rho_km(rp, sc, de);
        double a = pm_afrho(m, ms, r, de, rk);
        V.rho_px[V.naf] = rp; V.rho_km[V.naf] = rk; V.mag[V.naf] = m; V.afr[V.naf] = a;
        V.afr0[V.naf] = a * pow(10, 0.4 * phase);
        x[V.naf] = rk; y[V.naf] = a; y0[V.naf] = V.afr0[V.naf];
        V.naf++;
    }
    if (!V.naf) { snprintf(info, sizeof info, "%s", _("No queda flujo del objeto en las aperturas.")); goto out; }
    pm_plot_set(V.af, 0, x, y, V.naf, PM_PLOT_LINEPOINTS, 0.85, 0.3, 0.1, _("Afρ(α)"));
    if (phase != 0) pm_plot_set(V.af, 1, x, y0, V.naf, PM_PLOT_LINEPOINTS, 0.15, 0.4, 0.8, _("Afρ(0°)"));
    snprintf(V.af->title, sizeof V.af->title, "%s", _("Afρ en función de ρ"));
    pm_plot_labels(V.af, _("ρ (km)"), _("Afρ (cm)"));
    /* resumen a 5000 y 10000 km */
    double a5 = NAN, a10 = NAN, m10 = NAN;
    for (int i = 1; i < V.naf; i++) {
        if (V.rho_km[i - 1] <= 5000 && V.rho_km[i] >= 5000) { double u = (5000 - V.rho_km[i - 1]) / (V.rho_km[i] - V.rho_km[i - 1]); a5 = V.afr[i - 1] + u * (V.afr[i] - V.afr[i - 1]); }
        if (V.rho_km[i - 1] <= 10000 && V.rho_km[i] >= 10000) {
            double u = (10000 - V.rho_km[i - 1]) / (V.rho_km[i] - V.rho_km[i - 1]);
            a10 = V.afr[i - 1] + u * (V.afr[i] - V.afr[i - 1]); m10 = V.mag[i - 1] + u * (V.mag[i] - V.mag[i - 1]);
        }
    }
    char s5[40] = "—", s10[40] = "—", sm[40] = "—";
    if (isfinite(a5)) snprintf(s5, sizeof s5, "%.1f cm", a5);
    if (isfinite(a10)) snprintf(s10, sizeof s10, "%.1f cm", a10);
    if (isfinite(m10)) snprintf(sm, sizeof sm, "%.2f", m10);
    snprintf(info, sizeof info, _("Afρ a 5000 km: %s · a 10 000 km: %s · m(10 000 km) = %s · ZP %.3f ± %.3f (con %+.3f de corrección de apertura) · "
                                  "cielo desde %.0f px. Un Afρ que cae con ρ indica un objeto puntual (el núcleo) o una coma que no es estacionaria."),
             s5, s10, sm, V.st.zp, V.st.zp_err, g > 0 ? 2.5 * log10(g) : 0, skyfrac * V.st.half);
out:
    gtk_label_set_text(GTK_LABEL(V.afinfo), info);
    pm_plot_redraw(V.af);
}

static int progress(int i, int n, const char *name, void *d)
{
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(V.progress), (double)i / (n > 0 ? n : 1));
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(V.progress), name);
    while (gtk_events_pending()) gtk_main_iteration();
    return V.cancel;
}

static void compute(void)
{
    if (V.busy) return;
    pm_act_free(&V.st);
    g_free(V.resid);
    V.resid = NULL;
    gtk_widget_queue_draw(V.imgs);
    const PmMasters *m = NULL;
    PmCalibParams cp, *pcp = NULL;
    if (V.calibrate && pm_calib_current(&m, &cp) == 0) pcp = &cp;
    V.busy = 1; V.cancel = 0;
    gtk_widget_show(V.busy_box);
    char msg[300];
    int r = pm_act_stack(V.s, V.d, V.k, m, pcp, gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(V.half)), &V.st, progress, NULL, msg, sizeof msg);
    gtk_widget_hide(V.busy_box);
    V.busy = 0;
    if (r) { gtk_label_set_text(GTK_LABEL(V.verdict), msg); return; }
    pm_act_compare(&V.st, &V.res);
    /* residuo: objeto − estrella escalada con el núcleo, ×3 para verlo */
    int w = V.st.w;
    double c0 = V.st.half + 0.5, sky = pm_act_sky(V.st.obj, w, c0, c0, 0.75 * V.st.half, V.st.half);
    double fo = pm_act_aperture(V.st.obj, w, c0, c0, 0.75 * V.st.fwhm, sky), fs = pm_act_aperture(V.st.star, w, c0, c0, 0.75 * V.st.fwhm, 0);
    double k = fs > 0 ? fo / fs : 0;
    float *sym = g_new(float, w * w);
    pm_act_symmetric(V.st.star, w, c0, c0, V.st.half, sym);
    V.resid = g_new(float, w * w);
    for (int q = 0; q < w * w; q++) V.resid[q] = isfinite(sym[q]) ? (float)(3 * (V.st.obj[q] - sky - k * sym[q])) : NAN;
    g_free(sym);
    pm_log("activity", "objeto=%s cuadros=%d fwhm_obj=%.3f fwhm_est=%.3f exceso=%.4f±%.4f extendida=%.3f veredicto=%d zp=%.3f",
           V.name, V.st.nobj, V.res.fwhm_obj, V.res.fwhm_star, V.res.excess, V.res.excess_err, V.res.ext_frac, V.res.verdict, V.st.zp);
    update_verdict();
    update_profile();
    update_afrho();
    gtk_widget_queue_draw(V.imgs);
}

static void on_compute(GtkButton *b, gpointer d) { compute(); }
static void on_cancel(GtkButton *b, gpointer d) { V.cancel = 1; }
static void on_af_changed(GtkWidget *w, gpointer d) { update_afrho(); }
static gboolean on_af_focus(GtkWidget *w, GdkEventFocus *e, gpointer d) { update_afrho(); return FALSE; }

static void on_band(GtkComboBox *c, gpointer d)
{
    int i = gtk_combo_box_get_active(c);
    if (i >= 0 && i < (int)(sizeof SUN / sizeof SUN[0])) set_num(V.msun, SUN[i].msun, "%.2f");
    update_afrho();
}

static void on_export(GtkButton *b, gpointer d)
{
    if (!V.st.obj) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(pm_experimental() ? _("Exportar perfil y Afρ (CSV)") : _("Exportar la actividad (CSV)"), GTK_WINDOW(V.win), GTK_FILE_CHOOSER_ACTION_SAVE,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    char def[64];
    snprintf(def, sizeof def, "%s_actividad.csv", V.name);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), def);
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    char *p = NULL;
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!p) return;
    FILE *f = fopen(p, "w");
    if (!f) { pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), p); g_free(p); return; }
    fprintf(f, "# Photometria — actividad de %s (%d cuadros, JD medio %.5f)\n", V.name, V.st.nobj, V.st.jd);
    fprintf(f, "# FWHM objeto %.3f px, estrellas %.3f px; exceso 1.5-3 FWHM %.4f +- %.4f; luz extendida %.4f; veredicto %d\n",
            V.res.fwhm_obj, V.res.fwhm_star, V.res.excess, V.res.excess_err, V.res.ext_frac, V.res.verdict);
    if (!pm_experimental()) {
        fclose(f);
        pm_status(1, _("Actividad exportada: %s"), p);
        g_free(p);
        return;
    }
    fprintf(f, "# r = %s UA, Delta = %s UA, alfa = %s grados, m_sol = %s, beta = %s mag/grado, escala = %s arcsec/px\n",
            gtk_entry_get_text(GTK_ENTRY(V.r)), gtk_entry_get_text(GTK_ENTRY(V.delta)), gtk_entry_get_text(GTK_ENTRY(V.alpha)),
            gtk_entry_get_text(GTK_ENTRY(V.msun)), gtk_entry_get_text(GTK_ENTRY(V.beta)), gtk_entry_get_text(GTK_ENTRY(V.scale)));
    fprintf(f, "rho_px,rho_km,mag,afrho_cm,afrho0_cm\n");
    for (int i = 0; i < V.naf; i++) fprintf(f, "%.2f,%.1f,%.4f,%.3f,%.3f\n", V.rho_px[i], V.rho_km[i], V.mag[i], V.afr[i], V.afr0[i]);
    fclose(f);
    pm_status(1, _("Actividad exportada: %s"), p);
    g_free(p);
}

static GtkWidget *entry(int chars, const char *tip)
{
    GtkWidget *e = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(e), chars);
    gtk_widget_set_tooltip_text(e, tip);
    g_signal_connect(e, "activate", G_CALLBACK(on_af_changed), NULL);
    g_signal_connect(e, "focus-out-event", G_CALLBACK(on_af_focus), NULL);
    return e;
}

static gboolean on_key(GtkWidget *w, GdkEventKey *ev, gpointer d)
{
    if (ev->keyval == GDK_Escape) { gtk_widget_hide(V.win); return TRUE; }
    return FALSE;
}

static void build(GtkWindow *parent)
{
    V.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(V.win), _("Actividad y Afρ — Sculptor Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(V.win), parent);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(V.win), TRUE);
    {
        GdkScreen *sc = gdk_screen_get_default();
        int sw = gdk_screen_get_width(sc), sh = gdk_screen_get_height(sc);
        gtk_window_set_default_size(GTK_WINDOW(V.win), sw - 120 < 1150 ? sw - 120 : 1150, sh - 80 < 760 ? sh - 80 : 760);
    }
    g_signal_connect(V.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    g_signal_connect(V.win, "key-press-event", G_CALLBACK(on_key), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 6);
    gtk_container_add(GTK_CONTAINER(V.win), vb);

    GtkWidget *tb = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(tb), gtk_label_new(_("Radio del recorte (px)")), FALSE, FALSE, 0);
    V.half = gtk_spin_button_new_with_range(10, 200, 1);
    gtk_widget_set_tooltip_text(V.half, _("Mitad del lado de los recortes apilados. Tiene que abarcar la coma y dejar cielo afuera: "
                                        "el cielo se toma en el borde del recorte"));
    gtk_box_pack_start(GTK_BOX(tb), V.half, FALSE, FALSE, 0);
    GtkWidget *calc = gtk_button_new_with_label(_("Apilar y comparar"));
    g_signal_connect(calc, "clicked", G_CALLBACK(on_compute), NULL);
    gtk_box_pack_start(GTK_BOX(tb), calc, FALSE, FALSE, 4);
    GtkWidget *exp = gtk_button_new_with_label(_("Exportar CSV…"));
    g_signal_connect(exp, "clicked", G_CALLBACK(on_export), NULL);
    gtk_box_pack_end(GTK_BOX(tb), exp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), tb, FALSE, FALSE, 0);

    GtkWidget *hp = gtk_hpaned_new();
    GtkWidget *lv = gtk_vbox_new(FALSE, 4);
    V.imgs = gtk_drawing_area_new();
    gtk_widget_set_size_request(V.imgs, 480, 180);
    g_signal_connect(V.imgs, "expose-event", G_CALLBACK(imgs_expose), NULL);
    gtk_box_pack_start(GTK_BOX(lv), V.imgs, FALSE, FALSE, 0);
    V.prof = pm_plot_new(460, 260);
    V.prof->interactive = 1;
    gtk_box_pack_start(GTK_BOX(lv), V.prof->area, TRUE, TRUE, 0);
    V.verdict = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(V.verdict), TRUE);
    gtk_misc_set_alignment(GTK_MISC(V.verdict), 0, 0);
    gtk_widget_set_size_request(V.verdict, 460, -1);
    gtk_box_pack_start(GTK_BOX(lv), V.verdict, FALSE, FALSE, 0);
    gtk_paned_pack1(GTK_PANED(hp), lv, TRUE, TRUE);

    GtkWidget *rv = gtk_vbox_new(FALSE, 4);
    GtkWidget *t = gtk_table_new(4, 6, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(t), 2);
    gtk_table_set_col_spacings(GTK_TABLE(t), 4);
    V.r = entry(7, _("Distancia al Sol (UA) a la hora media de los cuadros"));
    V.delta = entry(7, _("Distancia a la Tierra (UA)"));
    V.alpha = entry(6, _("Ángulo de fase (grados)"));
    V.scale = entry(6, _("Escala de placa (″/px): de la cabecera, del WCS o de la configuración"));
    V.msun = entry(7, _("Magnitud aparente del Sol en la banda de las comparaciones"));
    V.beta = entry(6, _("Coeficiente de fase lineal del polvo (mag/°) para llevar Afρ a 0°; 0 = sin corrección. "
                       "Es una aproximación: la función de fase compuesta de Schleicher es más precisa a ángulos grandes"));
    V.sky = entry(5, _("Dónde empieza el cielo, como fracción del radio del recorte"));
    set_num(V.beta, 0.035, "%.3f");
    set_num(V.sky, 0.8, "%.2f");
    V.band = gtk_combo_box_new_text();
    for (size_t i = 0; i < sizeof SUN / sizeof SUN[0]; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(V.band), SUN[i].band);
    g_signal_connect(V.band, "changed", G_CALLBACK(on_band), NULL);
    struct { const char *l; GtkWidget *w; } cells[] = {
        { "r (UA)", V.r }, { "Δ (UA)", V.delta }, { _("α (°)"), V.alpha },
        { _("Banda"), V.band }, { _("m☉"), V.msun }, { _("Escala ″/px"), V.scale },
        { _("β (mag/°)"), V.beta }, { _("Cielo desde"), V.sky } };
    for (int i = 0; i < 8; i++) {
        GtkWidget *l = gtk_label_new(cells[i].l);
        gtk_misc_set_alignment(GTK_MISC(l), 1, 0.5);
        int row = i / 3, col = (i % 3) * 2;
        gtk_table_attach(GTK_TABLE(t), l, (guint)col, (guint)col + 1, (guint)row, (guint)row + 1, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(t), cells[i].w, (guint)col + 1, (guint)col + 2, (guint)row, (guint)row + 1, GTK_FILL, 0, 0, 0);
    }
    GtkWidget *fr = gtk_frame_new(_("Afρ (A'Hearn et al. 1984)"));
    GtkWidget *fv = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(fv), 4);
    gtk_box_pack_start(GTK_BOX(fv), t, FALSE, FALSE, 0);
    V.af = pm_plot_new(420, 260);
    V.af->interactive = 1;
    gtk_box_pack_start(GTK_BOX(fv), V.af->area, TRUE, TRUE, 0);
    V.afinfo = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(V.afinfo), TRUE);
    gtk_misc_set_alignment(GTK_MISC(V.afinfo), 0, 0);
    gtk_widget_set_size_request(V.afinfo, 420, -1);
    gtk_box_pack_start(GTK_BOX(fv), V.afinfo, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(fr), fv);
    gtk_box_pack_start(GTK_BOX(rv), fr, TRUE, TRUE, 0);
    gtk_paned_pack2(GTK_PANED(hp), rv, TRUE, TRUE);
    gtk_box_pack_start(GTK_BOX(vb), hp, TRUE, TRUE, 0);

    V.busy_box = gtk_hbox_new(FALSE, 4);
    V.progress = gtk_progress_bar_new();
    GtkWidget *cancel = gtk_button_new_with_label(_("Cancelar"));
    g_signal_connect(cancel, "clicked", G_CALLBACK(on_cancel), NULL);
    gtk_box_pack_start(GTK_BOX(V.busy_box), V.progress, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(V.busy_box), cancel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), V.busy_box, FALSE, FALSE, 0);
    GtkWidget *note = gtk_label_new(_("Se apilan los cuadros siguiendo al objeto y, aparte, las comparaciones y el chequeo normalizados a su "
                                      "flujo. Un objeto inactivo tiene el mismo perfil que las estrellas; una coma lo levanta entre 1.5 y 3 "
                                      "FWHM (Luu 1992; Martino 2022). Afρ usa el apilado calibrado con las magnitudes de catálogo."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), note, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
    gtk_widget_hide(V.busy_box);
    if (!pm_experimental()) {
        /* Versión alfa: sin Afρ; queda la comparación de perfiles (¿tiene coma?). */
        gtk_widget_hide(fr);
        gtk_window_set_title(GTK_WINDOW(V.win), _("Actividad — Sculptor Photometria"));
        gtk_label_set_text(GTK_LABEL(note), _("Se apilan los cuadros siguiendo al objeto y, aparte, las comparaciones y el chequeo "
                                              "normalizados a su flujo. Un objeto inactivo tiene el mismo perfil que las estrellas; una "
                                              "coma lo levanta entre 1.5 y 3 FWHM (Luu 1992; Martino 2022)."));
    }
}

void pm_activity_window(GtkWindow *parent, const PmSeries *s, const PmDiffPhot *d, int k, int calibrate,
                        double r, double delta, double alpha, const char *band)
{
    if (V.busy) { gtk_window_present(GTK_WINDOW(V.win)); return; }
    if (!V.win) build(parent);
    V.s = s; V.d = d; V.k = k; V.calibrate = calibrate;
    snprintf(V.name, sizeof V.name, "%s", k >= 0 && k < d->nst ? d->st[k].name : "?");
    set_num(V.r, r, "%.4f");
    set_num(V.delta, delta, "%.4f");
    set_num(V.alpha, alpha, "%.2f");
    int bi = 0;
    for (size_t i = 0; i < sizeof SUN / sizeof SUN[0]; i++) if (band && band[0] && toupper((unsigned char)band[0]) == SUN[i].band[0]) bi = (int)i;
    gtk_combo_box_set_active(GTK_COMBO_BOX(V.band), bi);
    set_num(V.msun, SUN[bi].msun, "%.2f");
    /* escala de placa de la referencia */
    double fw = 3;
    if (s->ref >= 0 && s->ref < s->n) {
        char m2[300];
        PmImage *img = pm_series_load_frame(s, s->ref, NULL, NULL, m2, sizeof m2);
        if (img) { set_num(V.scale, pm_arcsec_per_px(img, NULL), "%.3f"); pm_image_free(img); }
        if (isfinite(s->f[s->ref].fwhm)) fw = s->f[s->ref].fwhm;
    }
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(V.half), fmax(25, ceil(10 * fw)));
    gtk_widget_show(V.win);
    gtk_window_present(GTK_WINDOW(V.win));
    while (gtk_events_pending()) gtk_main_iteration();
    compute();
}
