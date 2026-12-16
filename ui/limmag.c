/* Photometria — ventana "Análisis de magnitud límite": cuentas de estrellas
 * por magnitud, completitud, SNR en función de la magnitud y brillo del
 * cielo, calibrados con una o varias estrellas del campo.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "../core/limmag.h"
#include "../core/load.h"
#include "i18n.h"

#include <math.h>
#include <string.h>
#include "../core/sas_compat.h"

static struct {
    GtkWidget *win, *nb, *info, *calinfo, *tv;
    GtkWidget *k_ap, *nsig, *snr, *bin, *fwhm, *marks;
    GtkListStore *store;
    PmPlot *pd, *pc, *ps;
    PmLimResult r;
    PmLimParams p;
    int have;
    PmWin *w;                 /* ventana marcada */
    char name[256];
    double scale;
    PmLimCal *ext;            /* estrellas importadas de un CSV (memoria) */
    int next;
    char extname[256];
    double cmp_t[3], cmp_m50[3], cmp_snr[3];
    int cmp_n[3], have_cmp;
    double *cmp_x[3], *cmp_y[3];
    int cmp_nb[3];
} L;

enum { B_MAG, B_N, B_CUM, B_MODEL, B_COMP, B_SNR, B_COLS };

static const char *zp_text(char *o, size_t n)
{
    const PmLimResult *r = &L.r;
    if (r->zp_mode == PM_ZP_STARS) {
        if (isfinite(r->zp_err)) snprintf(o, n, _("ZP %.3f ± %.3f con %d estrella%s del campo"), r->zp, r->zp_err, r->ncal_used, r->ncal_used == 1 ? "" : "s");
        else snprintf(o, n, _("ZP %.3f con %d estrella%s del campo"), r->zp, r->ncal_used, r->ncal_used == 1 ? "" : "s");
    } else if (r->zp_mode == PM_ZP_REF)
        snprintf(o, n, _("ZP %.3f: el de la mirilla (%.3f, apertura %.1f px) llevado a esta apertura (%+.3f)"), r->zp,
                 L.p.zp_ref, L.p.r_ref, isfinite(r->dm_ref) ? -r->dm_ref : 0);
    else snprintf(o, n, _("sin calibrar: magnitudes relativas (ZP nominal %.0f)"), r->zp);
    return o;
}

static void fmt_m(char *o, size_t n, double m)
{
    if (isfinite(m)) snprintf(o, n, "%.2f", m); else snprintf(o, n, "—");
}

static void show(void)
{
    PmLimResult *r = &L.r;
    int nb = r->nb;
    double *x = g_new(double, nb + 2), *y = g_new(double, nb + 2), *ym = g_new(double, nb + 2), *xf = g_new(double, nb + 2), *yf = g_new(double, nb + 2);
    int k = 0, kf = 0;
    for (int b = 0; b < nb; b++) {
        x[b] = r->m_lo + (b + 0.5) * r->bin;
        y[b] = r->cnt[b] > 0 ? log10(r->cnt[b]) : NAN;
        ym[b] = r->model[b] > 0 ? log10(r->model[b]) : NAN;
        if (b >= r->fit_lo && b <= r->fit_hi && r->cnt[b] > 0) { xf[kf] = x[b]; yf[kf++] = y[b]; }
        k++;
    }
    const char *xl = r->zp_mode == PM_ZP_NOMINAL ? _("magnitud relativa") : "magnitud";
    pm_plot_clear(L.pd);
    pm_plot_set(L.pd, 0, x, ym, k, PM_PLOT_LINE, 0.55, 0.55, 0.55, r->slope_fixed ? _("ley de potencias (pendiente fija)") : _("ley de potencias ajustada"));
    pm_plot_set(L.pd, 1, x, y, k, PM_PLOT_STEPS, 0.1, 0.3, 0.75, _("estrellas por intervalo"));
    pm_plot_set(L.pd, 2, xf, yf, kf, PM_PLOT_POINTS, 0.85, 0.2, 0.1, _("intervalos del ajuste"));
    L.pd->cursor_x = r->m_50;
    L.pd->ymin = 0;
    {   /* lugar arriba para la leyenda */
        int mc = 1;
        for (int b = 0; b < nb; b++) if (r->cnt[b] > mc) mc = r->cnt[b];
        L.pd->ymax = log10(mc) + 0.8;
        double top = r->nb ? r->cum[nb - 1] : 1;
        for (int i = 0; L.have_cmp && i < 3; i++) if (L.cmp_n[i] > top) top = L.cmp_n[i];
        L.pc->ymax = log10(fmax(1, top)) + 0.8;
    }
    pm_plot_labels(L.pd, xl, _("log₁₀ N por intervalo"));
    pm_plot_redraw(L.pd);

    double *yc = g_new(double, nb + 2), *ycm = g_new(double, nb + 2), acc = 0;
    for (int b = 0; b < nb; b++) {
        yc[b] = r->cum[b] > 0 ? log10(r->cum[b]) : NAN;
        acc += r->model[b];
        ycm[b] = acc > 0 ? log10(acc) : NAN;
    }
    pm_plot_clear(L.pc);
    pm_plot_set(L.pc, 0, x, ycm, k, PM_PLOT_LINE, 0.55, 0.55, 0.55, _("modelo (completo)"));
    if (L.have_cmp) {
        static const double col[3][3] = { { 0, 0, 0 }, { 0.1, 0.3, 0.85 }, { 0.85, 0.15, 0.1 } };
        for (int i = 0; i < 3; i++) {
            char lb[64];
            snprintf(lb, sizeof lb, _("umbral %.1f σ: %d fuentes"), L.cmp_t[i], L.cmp_n[i]);
            pm_plot_set(L.pc, 1 + i, L.cmp_x[i], L.cmp_y[i], L.cmp_nb[i], PM_PLOT_LINE, col[i][0], col[i][1], col[i][2], lb);
        }
    } else pm_plot_set(L.pc, 1, x, yc, k, PM_PLOT_LINE, 0.1, 0.3, 0.75, _("observada N(< m)"));
    L.pc->cursor_x = r->m_50;
    L.pc->ymin = 0;   /* ymax ya puesto arriba */
    pm_plot_labels(L.pc, xl, _("log₁₀ N(< m)"));
    pm_plot_redraw(L.pc);

    /* SNR: todas las fuentes (hasta 4000) y la mediana por intervalo. */
    int ns = r->n < 4000 ? r->n : 4000, q = 0;
    double *sx = g_new(double, ns + 1), *sy = g_new(double, ns + 1), *ms = g_new(double, nb + 2);
    int step = r->n > 4000 ? r->n / 4000 + 1 : 1;
    for (int i = 0; i < r->n && q < ns; i += step)
        if (r->s[i].status != PM_LIM_SAT && r->s[i].snr > 0) { sx[q] = r->s[i].mag; sy[q++] = log10(r->s[i].snr); }
    for (int b = 0; b < nb; b++) ms[b] = r->snr_med[b];
    double hx[2] = { r->m_lo, r->m_lo + nb * r->bin }, hy[2];
    for (int i = 0; i < q; i++) { if (sx[i] < hx[0]) hx[0] = sx[i]; if (sx[i] > hx[1]) hx[1] = sx[i]; }
    hy[0] = hy[1] = log10(L.p.snr_lim);
    pm_plot_clear(L.ps);
    pm_plot_set(L.ps, 0, sx, sy, q, PM_PLOT_POINTS, 0.6, 0.65, 0.8, "fuentes");
    pm_plot_set(L.ps, 1, x, ms, k, PM_PLOT_LINE, 0.1, 0.25, 0.7, "mediana");
    char lab[40];
    snprintf(lab, sizeof lab, "SNR = %g", L.p.snr_lim);
    pm_plot_set(L.ps, 2, hx, hy, 2, PM_PLOT_LINE, 0.85, 0.2, 0.1, lab);
    L.ps->cursor_x = r->m_snr_meas;
    pm_plot_labels(L.ps, xl, _("log₁₀ SNR"));
    pm_plot_redraw(L.ps);
    g_free(x); g_free(y); g_free(ym); g_free(xf); g_free(yf); g_free(yc); g_free(ycm); g_free(sx); g_free(sy); g_free(ms);

    gtk_list_store_clear(L.store);
    for (int b = 0; b < nb; b++) {
        char m[32], n[16], c[16], mo[24], co[24], sn[24];
        snprintf(m, sizeof m, "%.2f – %.2f", r->m_lo + b * r->bin, r->m_lo + (b + 1) * r->bin);
        snprintf(n, sizeof n, "%d", r->cnt[b]);
        snprintf(c, sizeof c, "%.0f", r->cum[b]);
        snprintf(mo, sizeof mo, "%.1f", r->model[b]);
        if (r->model[b] > 0) snprintf(co, sizeof co, "%.0f %%", 100 * r->cnt[b] / r->model[b]); else snprintf(co, sizeof co, "—");
        if (isfinite(r->snr_med[b])) snprintf(sn, sizeof sn, "%.1f", pow(10, r->snr_med[b])); else snprintf(sn, sizeof sn, "—");
        GtkTreeIter it;
        gtk_list_store_append(L.store, &it);
        gtk_list_store_set(L.store, &it, B_MAG, m, B_N, n, B_CUM, c, B_MODEL, mo, B_COMP, co, B_SNR, sn, -1);
    }

    char zp[200], t1[16], t2[16], t3[16], t4[16], t5[16], fw[96], mu[200] = "", t[3000], extra[900] = "";
    zp_text(zp, sizeof zp);
    fmt_m(t1, sizeof t1, r->m_turn);
    fmt_m(t2, sizeof t2, r->m_50);
    fmt_m(t3, sizeof t3, r->m_snr_meas);
    fmt_m(t4, sizeof t4, r->m_snr_ccd);
    fmt_m(t5, sizeof t5, r->m_faint);
    if (L.scale > 0) snprintf(fw, sizeof fw, _("FWHM %.2f″ (%.2f px), apertura %.2f px"), r->fwhm * L.scale, r->fwhm, r->r_ap);
    else snprintf(fw, sizeof fw, _("FWHM %.2f px, apertura %.2f px"), r->fwhm, r->r_ap);
    if (isfinite(r->mu_sky)) snprintf(mu, sizeof mu, _("\nBrillo del cielo: %.2f mag/″² (aprox., con la pérdida de apertura %.3f mag)"), r->mu_sky,
                                      isfinite(r->dm_big) ? r->dm_big : 0);
    {
        size_t e = 0;
        if (isfinite(r->snr_at_thr))
            e += snprintf(extra + e, sizeof extra - e, _("\nLo que apenas pasa el umbral de %.1f σ (imagen filtrada) tiene SNR ≈ %.1f en la apertura."),
                          L.p.nsigma, r->snr_at_thr);
        if (r->n_second)
            e += snprintf(extra + e, sizeof extra - e, _(" %d fuentes aparecieron al restar las brillantes (segunda pasada)."), r->n_second);
        if (isfinite(r->m50_cat) || isfinite(r->m_cat_faint_det))
            e += snprintf(extra + e, sizeof extra - e, _("\n<b>Con las %d estrellas de catálogo:</b> 50 %% detectadas en %.2f; la más débil detectada, %.2f."),
                          r->ncal, r->m50_cat, r->m_cat_faint_det);
        if (L.have_cmp && e < sizeof extra) {
            e += snprintf(extra + e, sizeof extra - e, _("\nComparación de umbrales, contando todas las detecciones (50 %% de completitud):"));
            for (int i = 0; i < 3 && e < sizeof extra; i++)
                e += snprintf(extra + e, sizeof extra - e, "  %.1f σ → %.2f (SNR ≈ %.1f)", L.cmp_t[i], L.cmp_m50[i], L.cmp_snr[i]);
        }
    }
    char *esc = g_markup_escape_text(L.name, -1), *ezp = g_markup_escape_text(zp, -1);
    snprintf(t, sizeof t,
        _("<b>%s</b> · %d fuentes detectadas, %d contadas (%d saturadas, %d con SNR &lt; %g) · %s\n"
        "%s\n"
        "<b>Magnitud límite</b>\n"
        "   50 %% de completitud: <b>%s</b>   ·   codo de la distribución: %s\n"
        "   SNR = %g: %s medida en las estrellas, %s por la ecuación CCD con el fondo medido\n"
        "   fuente más débil contada: %s%s\n"
        "Pendiente de log N: %.3f por magnitud%s (típica 0.3–0.5; menos de 0.2 indica pocas estrellas o un campo muy particular)%s%s"),
        esc, r->n, r->n_ok, r->n_sat, r->n_low, L.p.snr_min, fw, ezp, t2, t1, L.p.snr_lim, t3, t4, t5,
        r->n_ok < 200 ? _("\n<span foreground='#b05000'>Pocas estrellas: la completitud es solo indicativa.</span>") : "",
        r->slope, r->slope_fixed ? _(" (fija: no alcanzaron las brillantes para ajustarla)") : "", mu, extra);
    g_free(esc);
    g_free(ezp);
    gtk_label_set_markup(GTK_LABEL(L.info), t);

    /* Calibración: residuos por estrella. */
    GString *g = g_string_new(NULL);
    if (r->ncal == 0)
        g_string_append(g, r->zp_mode == PM_ZP_REF ? _("Se usa el ZP calibrado en la tabla de mediciones (otra apertura, corregida). "
                                                    "Para calibrar acá con la misma apertura, medí estrellas de esta imagen con la mirilla "
                                                    "(clic) y escribí su magnitud en la columna «Cat.» de la tabla (F).")
                                                  : _("Para calibrar: medí una o varias estrellas de esta imagen con la mirilla (clic), "
                                                    "escribí su magnitud de catálogo en la columna «Cat.» de la tabla (F) y volvé a analizar."));
    if (r->ncal) {
        int nm = 0, nrej = 0, shown = 0;
        for (int i = 0; i < r->ncal; i++) { nm += r->cal[i].matched; nrej += r->cal[i].rejected; }
        g_string_append_printf(g, _("%d estrellas de calibración, %d detectadas. "), r->ncal, nm);
        if (r->zp_mode == PM_ZP_STARS) {
            g_string_append_printf(g, _("ZP con las %d de SNR ≥ %.0f (las débiles salen sesgadas por la detección y las vecinas):"), r->ncal_used, r->zp_snr_cut);
            for (int i = 0; i < r->ncal && shown < 10; i++) {
                const PmLimCalRes *c = &r->cal[i];
                if (!c->used) continue;
                g_string_append_printf(g, "%s cat %.2f %+.3f", shown++ ? "," : "", c->cat, c->resid);
            }
            if (r->ncal_used > shown) g_string_append(g, " …");
            if (nrej) {
                g_string_append_printf(g, _("\nDescartadas (¿emparejadas con una vecina, variables o mal identificadas?):"));
                for (int i = 0, k = 0; i < r->ncal && k < 6; i++)
                    if (r->cal[i].rejected) g_string_append_printf(g, "%s (%.1f, %.1f) cat %.2f %+.2f", k++ ? "," : "", r->cal[i].x + 0.5,
                                                                  r->cal[i].y + 0.5, r->cal[i].cat, r->cal[i].resid);
            }
        } else g_string_append(g, _("Ninguna quedó medible (¿saturadas o fuera del campo?)."));
        g_string_append(g, _(" El detalle de todas está en el CSV."));
    }
    if (L.next) g_string_append_printf(g, _("\nCatálogo importado: %s (%d estrellas)."), L.extname, L.next);
    gtk_label_set_text(GTK_LABEL(L.calinfo), g->str);
    g_string_free(g, TRUE);
}

static void set_marks(void)
{
    if (!L.w || !g_list_find(A.wins, L.w)) { L.w = NULL; return; }
    PmWin *w = L.w;
    g_free(w->see_xy);
    w->see_xy = NULL;
    w->see_n = 0;
    if (L.have && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(L.marks))) {
        w->see_xy = g_new(float, 3 * L.r.n);
        for (int i = 0; i < L.r.n; i++) {
            w->see_xy[3 * i] = (float)L.r.s[i].x;
            w->see_xy[3 * i + 1] = (float)L.r.s[i].y;
            w->see_xy[3 * i + 2] = (float)L.r.s[i].status;
        }
        w->see_n = L.r.n;
        w->see_r = L.r.r_ap;
        pm_show_seeing_marks = 1;
    }
    gtk_widget_queue_draw(w->area);
}

static void read_params(void)
{
    L.p.k_ap = gtk_spin_button_get_value(GTK_SPIN_BUTTON(L.k_ap));
    L.p.nsigma = gtk_spin_button_get_value(GTK_SPIN_BUTTON(L.nsig));
    L.p.snr_lim = gtk_spin_button_get_value(GTK_SPIN_BUTTON(L.snr));
    L.p.bin = gtk_spin_button_get_value(GTK_SPIN_BUTTON(L.bin));
    L.p.fwhm = gtk_spin_button_get_value(GTK_SPIN_BUTTON(L.fwhm));
}

static void on_rebin(GtkSpinButton *s, gpointer d)
{
    if (!L.have) return;
    read_params();
    pm_limmag_rebin(&L.r, &L.p);
    show();
}

static void compute(GtkButton *b, gpointer d)
{
    if (!A.active) { pm_message(GTK_MESSAGE_INFO, _("Abrí una imagen calibrada de un campo con estrellas.")); return; }
    PmImage *img = A.active->doc->img;
    pm_limmag_defaults(&L.p);
    read_params();
    PmPhotParams pp;
    pm_phot_params_for(img, &pp);
    L.p.gain = pp.gain;
    L.p.rdnoise = pp.rdnoise;
    L.p.saturation = pp.saturation;
    L.scale = pm_arcsec_per_px(img, NULL);
    L.p.scale = L.scale;
    static PmLimCal cal[PM_LIM_MAXCAL];
    static double xym[3 * PM_LIM_MAXCAL];
    int nc = pm_phot_cal_stars(img, xym, PM_LIM_MAXCAL);
    for (int i = 0; i < nc; i++) { cal[i].x = xym[3 * i]; cal[i].y = xym[3 * i + 1]; cal[i].mag = xym[3 * i + 2]; }
    for (int i = 0; i < L.next && nc < PM_LIM_MAXCAL; i++) cal[nc++] = L.ext[i];
    L.p.cal = cal;
    L.p.ncal = nc;
    if (A.cfg.zp_n > 0) { L.p.zp_ref = A.phot.zp; L.p.r_ref = A.phot.r_ap; }
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(L.win->window, cur);
    gdk_window_set_cursor(A.window->window, cur);
    gdk_cursor_unref(cur);
    while (gtk_events_pending()) gtk_main_iteration();
    PmLimResult r;
    char msg[400];
    int rc = pm_limmag_measure(img, img->nchan == 3 ? 1 : 0, &L.p, &r, msg, sizeof msg);
    gdk_window_set_cursor(L.win->window, NULL);
    gdk_window_set_cursor(A.window->window, NULL);
    if (rc) { pm_message(GTK_MESSAGE_WARNING, "%s: %s", pm_image_name(img), msg); return; }
    if (L.have) pm_limmag_free(&L.r);
    L.r = r;
    L.have_cmp = 0;
    L.have = 1;
    snprintf(L.name, sizeof L.name, "%s", pm_image_name(img));
    /* Filtro distinto al de la calibración de la mirilla: avisar. */
    char filt[32] = "";
    pm_header_get_str(img->hdr, "FILTER", filt, sizeof filt);
    if (r.zp_mode == PM_ZP_REF && A.cfg.zp_filter[0] && filt[0] && strcmp(filt, A.cfg.zp_filter))
        pm_status(1, _("Atención: el ZP de la mirilla es del filtro %s y esta imagen es %s"), A.cfg.zp_filter, filt);
    if (L.w && L.w != A.active && g_list_find(A.wins, L.w)) {   /* sacar las marcas de la ventana anterior */
        g_free(L.w->see_xy); L.w->see_xy = NULL; L.w->see_n = 0; gtk_widget_queue_draw(L.w->area);
    }
    L.w = A.active;
    show();
    set_marks();
    pm_log("limmag", "file=%s fuentes=%d contadas=%d fwhm=%.3f r_ap=%.2f zp=%.3f modo=%d ncal=%d m50=%.3f codo=%.3f msnr=%.3f mccd=%.3f "
           "pendiente=%.3f mu=%.2f", img->path ? img->path : "-", r.n, r.n_ok, r.fwhm, r.r_ap, r.zp, r.zp_mode, r.ncal_used,
           r.m_50, r.m_turn, r.m_snr_meas, r.m_snr_ccd, r.slope, r.mu_sky);
    if (isfinite(r.m_50)) pm_status(1, _("Magnitud límite de %s: %.2f (50 %% de completitud), %.2f (SNR = %g)"), L.name, r.m_50, r.m_snr_meas, L.p.snr_lim);
}

static void on_marks(GtkToggleButton *b, gpointer d) { set_marks(); }

static void on_export(GtkButton *b, gpointer d)
{
    if (!L.have) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Exportar magnitud límite (CSV)"), GTK_WINDOW(L.win), GTK_FILE_CHOOSER_ACTION_SAVE,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "magnitud_limite.csv");
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        FILE *f = fopen(path, "w");
        if (!f) pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), path);
        else {
            const PmLimResult *r = &L.r;
            char zp[200];
            fprintf(f, "# %s; %s; fwhm_px=%.3f r_ap=%.3f m50=%.3f codo=%.3f m_snr%g=%.3f m_ccd=%.3f pendiente=%.4f mu_cielo=%.3f\n",
                    L.name, zp_text(zp, sizeof zp), r->fwhm, r->r_ap, r->m_50, r->m_turn, L.p.snr_lim, r->m_snr_meas, r->m_snr_ccd,
                    r->slope, r->mu_sky);
            fprintf(f, "# intervalos\nm_desde,m_hasta,n,n_acumulado,modelo,completitud,snr_mediana\n");
            for (int b = 0; b < r->nb; b++)
                fprintf(f, "%.3f,%.3f,%d,%.0f,%.3f,%.4f,%.3f\n", r->m_lo + b * r->bin, r->m_lo + (b + 1) * r->bin, r->cnt[b], r->cum[b],
                        r->model[b], r->model[b] > 0 ? r->cnt[b] / r->model[b] : NAN, pow(10, r->snr_med[b]));
            if (r->ncal) {
                fprintf(f, "# estrellas de calibración (x, y FITS)\nx,y,cat,m_inst,residuo,snr,detectada,contada,usada_zp,descartada\n");
                for (int k = 0; k < r->ncal; k++) {
                    const PmLimCalRes *c = &r->cal[k];
                    fprintf(f, "%.3f,%.3f,%.3f,%.4f,%.4f,%.1f,%d,%d,%d,%d\n", c->x + 0.5, c->y + 0.5, c->cat, c->m0, c->resid, c->snr,
                            c->matched, c->counted, c->used, c->rejected);
                }
            }
            fprintf(f, "# fuentes (x, y en convención FITS)\nx,y,flujo_adu,snr,m_inst,mag,pico_adu,fondo_adu,estado\n");
            static const char *st[] = { "ok", "saturada", "snr_baja" };
            for (int i = 0; i < r->n; i++) {
                const PmLimStar *s = &r->s[i];
                fprintf(f, "%.3f,%.3f,%.2f,%.2f,%.4f,%.4f,%.1f,%.2f,%s\n", s->x + 0.5, s->y + 0.5, s->flux, s->snr, s->m0, s->mag,
                        s->peak, s->sky, st[s->status]);
            }
            fclose(f);
            pm_status(1, _("Magnitud límite exportada: %s"), path);
        }
        g_free(path);
    }
    gtk_widget_destroy(fc);
}

static void on_export_plot(GtkButton *b, gpointer d)
{
    int pg = gtk_notebook_get_current_page(GTK_NOTEBOOK(L.nb));
    PmPlot *p = pg == 0 ? L.pd : pg == 1 ? L.pc : L.ps;
    pm_plot_export_dialog(p, GTK_WINDOW(L.win), pg == 0 ? "cuentas.png" : pg == 1 ? "acumulada.png" : "snr_magnitud.png");
}

/* Tres umbrales (el elegido y ±1 σ), como se hace con SExtractor variando
 * DETECT_THRESH: las acumuladas coinciden en la parte brillante y se
 * separan donde cada umbral deja de detectar. */
static void on_compare(GtkButton *b, gpointer d)
{
    if (!L.have || !A.active) { compute(NULL, NULL); if (!L.have) return; }
    PmImage *img = A.active->doc->img;
    double t0 = gtk_spin_button_get_value(GTK_SPIN_BUTTON(L.nsig));
    double ts[3] = { t0 - 1, t0, t0 + 1 };
    if (ts[0] < 2) { ts[0] = 2; ts[1] = 3; ts[2] = 4; }
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(L.win->window, cur);
    gdk_cursor_unref(cur);
    while (gtk_events_pending()) gtk_main_iteration();
    for (int i = 0; i < 3; i++) {
        PmLimParams q = L.p;
        q.nsigma = ts[i];
        q.fwhm = L.r.fwhm;
        q.snr_min = 1;   /* contar todo lo que detecta cada umbral, como SExtractor */
        PmLimResult r;
        char msg[300];
        g_free(L.cmp_x[i]); g_free(L.cmp_y[i]);
        L.cmp_x[i] = L.cmp_y[i] = NULL;
        L.cmp_nb[i] = 0;
        L.cmp_t[i] = ts[i];
        L.cmp_m50[i] = L.cmp_snr[i] = NAN;
        L.cmp_n[i] = 0;
        if (pm_limmag_measure(img, img->nchan == 3 ? 1 : 0, &q, &r, msg, sizeof msg)) continue;
        /* misma escala de magnitudes que el análisis principal */
        r.zp = L.r.zp;
        pm_limmag_rebin(&r, &q);
        L.cmp_nb[i] = r.nb;
        L.cmp_x[i] = g_new(double, r.nb + 1);
        L.cmp_y[i] = g_new(double, r.nb + 1);
        for (int k = 0; k < r.nb; k++) {
            L.cmp_x[i][k] = r.m_lo + (k + 0.5) * r.bin;
            L.cmp_y[i][k] = r.cum[k] > 0 ? log10(r.cum[k]) : NAN;
        }
        L.cmp_m50[i] = r.m_50;
        L.cmp_snr[i] = r.snr_at_thr;
        L.cmp_n[i] = r.n_ok;
        pm_limmag_free(&r);
    }
    gdk_window_set_cursor(L.win->window, NULL);
    L.have_cmp = 1;
    show();
    gtk_notebook_set_current_page(GTK_NOTEBOOK(L.nb), 1);
    pm_log("limmag.compare", "file=%s umbrales=%.1f,%.1f,%.1f m50=%.3f,%.3f,%.3f", L.name, ts[0], ts[1], ts[2], L.cmp_m50[0], L.cmp_m50[1], L.cmp_m50[2]);
}

/* CSV con x, y (convención FITS) y magnitud; acepta coma, punto y coma,
 * tabulador o espacios, y saltea encabezados y comentarios. */
static void on_import(GtkButton *b, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Importar estrellas de catálogo (x, y, magnitud)"), GTK_WINDOW(L.win),
        GTK_FILE_CHOOSER_ACTION_OPEN, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    GtkWidget *clr = gtk_check_button_new_with_label(_("Quitar el catálogo importado (no leer ningún archivo)"));
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(fc), clr);
    int resp = gtk_dialog_run(GTK_DIALOG(fc));
    if (resp == GTK_RESPONSE_ACCEPT && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(clr))) {
        g_free(L.ext); L.ext = NULL; L.next = 0; L.extname[0] = '\0';
        pm_status(1, _("Catálogo importado quitado"));
    } else if (resp == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        FILE *f = path ? fopen(path, "r") : NULL;
        if (!f) pm_message(GTK_MESSAGE_ERROR, _("No se pudo abrir «%s»."), path ? path : "");
        else {
            PmLimCal *v = g_new(PmLimCal, PM_LIM_MAXCAL);
            int n = 0, bad = 0;
            char line[512];
            while (fgets(line, sizeof line, f) && n < PM_LIM_MAXCAL) {
                for (char *c = line; *c; c++) if (*c == ',' || *c == ';' || *c == '\t') *c = ' ';
                char *e = line;
                while (*e == ' ') e++;
                if (*e == '#' || *e == '\n' || *e == '\r' || !*e) continue;
                double x, y, m;
                if (sscanf(e, "%lf %lf %lf", &x, &y, &m) == 3 && isfinite(x) && isfinite(y) && isfinite(m)) {
                    v[n].x = x - 0.5; v[n].y = y - 0.5; v[n].mag = m; n++;
                } else bad++;
            }
            fclose(f);
            if (!n) { g_free(v); pm_message(GTK_MESSAGE_WARNING, _("«%s» no tiene renglones «x, y, magnitud»."), path); }
            else {
                g_free(L.ext);
                L.ext = v;
                L.next = n;
                const char *bn = sas_last_sep(path);
                snprintf(L.extname, sizeof L.extname, "%s", bn ? bn + 1 : path);
                pm_status(1, _("Catálogo: %d estrellas de %s%s"), n, L.extname, bad > 1 ? _(" (se saltearon renglones que no eran datos)") : "");
                pm_log("limmag.catalog", "file=%s estrellas=%d", path, n);
                compute(NULL, NULL);
            }
        }
        g_free(path);
    }
    gtk_widget_destroy(fc);
}

static GtkWidget *spin(GtkWidget *box, const char *label, const char *tip, double lo, double hi, double step, double val, int digits)
{
    GtkWidget *l = gtk_label_new(label);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 2);
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), digits);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    gtk_widget_set_tooltip_text(s, tip);
    gtk_widget_set_tooltip_text(l, tip);
    gtk_box_pack_start(GTK_BOX(box), s, FALSE, FALSE, 0);
    return s;
}

static void build(void)
{
    L.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(L.win), _("Análisis de magnitud límite — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(L.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(L.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(L.win), 790, 760);
    g_signal_connect(L.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(L.win), vb);

    GtkWidget *hb = gtk_hbox_new(FALSE, 2);
    L.k_ap = spin(hb, _("Apertura ×FWHM"), _("Radio de apertura en FWHM. Para estrellas débiles conviene 1 a 1.5 (ver la curva de crecimiento)"), 0.5, 5, 0.1, 1.5, 1);
    L.nsig = spin(hb, _("Umbral σ"), _("Umbral de detección en σ de la imagen filtrada con la PSF (más bajo: más fuentes y más falsas)"), 2, 20, 0.5, 4, 1);
    L.snr = spin(hb, _("SNR límite"), _("SNR que define la magnitud límite (5 es lo usual; 3 o 10 también se usan)"), 2, 50, 1, 5, 0);
    L.bin = spin(hb, _("Intervalo"), _("Ancho de los intervalos de magnitud (se recalcula sin medir de nuevo)"), 0.05, 1, 0.05, 0.25, 2);
    L.fwhm = spin(hb, _("FWHM px"), _("0: se mide en la imagen"), 0, 30, 0.1, 0, 2);
    g_signal_connect(L.bin, "value-changed", G_CALLBACK(on_rebin), NULL);
    g_signal_connect(L.snr, "value-changed", G_CALLBACK(on_rebin), NULL);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);
    GtkWidget *hb2 = gtk_hbox_new(FALSE, 4);
    GtkWidget *go = gtk_button_new_with_label(_("Analizar la imagen activa"));
    g_signal_connect(go, "clicked", G_CALLBACK(compute), NULL);
    gtk_box_pack_start(GTK_BOX(hb2), go, FALSE, FALSE, 0);
    L.marks = gtk_check_button_new_with_label(_("Marcar las fuentes en la imagen"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(L.marks), TRUE);
    g_signal_connect(L.marks, "toggled", G_CALLBACK(on_marks), NULL);
    gtk_box_pack_start(GTK_BOX(hb2), L.marks, FALSE, FALSE, 6);
    GtkWidget *cmpb = gtk_button_new_with_label(_("Comparar umbrales"));
    gtk_widget_set_tooltip_text(cmpb, _("Repetir con el umbral elegido y ±1 σ y superponer las acumuladas (como variando DETECT_THRESH en SExtractor)"));
    g_signal_connect(cmpb, "clicked", G_CALLBACK(on_compare), NULL);
    gtk_box_pack_start(GTK_BOX(hb2), cmpb, FALSE, FALSE, 0);
    GtkWidget *imp = gtk_button_new_with_label(_("Importar catálogo…"));
    gtk_widget_set_tooltip_text(imp, _("CSV con x, y (píxeles, convención FITS) y magnitud de estrellas del campo: calibran el ZP y, si son muchas, "
                                     "miden la completitud directamente (detectadas o no)"));
    g_signal_connect(imp, "clicked", G_CALLBACK(on_import), NULL);
    gtk_box_pack_start(GTK_BOX(hb2), imp, FALSE, FALSE, 0);
    GtkWidget *tb = gtk_button_new_with_label(_("Tabla (F)"));
    gtk_widget_set_tooltip_text(tb, _("Para calibrar: estrellas medidas en esta imagen con magnitud en la columna «Cat.»"));
    g_signal_connect(tb, "clicked", G_CALLBACK(pm_phot_window), NULL);
    gtk_box_pack_end(GTK_BOX(hb2), tb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb2, FALSE, FALSE, 0);

    L.nb = gtk_notebook_new();
    L.pd = pm_plot_new(640, 260);
    L.pc = pm_plot_new(640, 260);
    L.ps = pm_plot_new(640, 260);
    gtk_notebook_append_page(GTK_NOTEBOOK(L.nb), L.pd->area, gtk_label_new(_("Cuentas por magnitud")));
    gtk_notebook_append_page(GTK_NOTEBOOK(L.nb), L.pc->area, gtk_label_new(_("Acumulada")));
    gtk_notebook_append_page(GTK_NOTEBOOK(L.nb), L.ps->area, gtk_label_new(_("SNR según la magnitud")));
    gtk_box_pack_start(GTK_BOX(vb), L.nb, TRUE, TRUE, 0);

    L.info = gtk_label_new(_("Analizá una imagen calibrada de un campo bien poblado."));
    gtk_misc_set_alignment(GTK_MISC(L.info), 0, 0.5);
    gtk_label_set_line_wrap(GTK_LABEL(L.info), TRUE);
    gtk_label_set_selectable(GTK_LABEL(L.info), TRUE);
    gtk_widget_set_size_request(L.info, 760, -1);
    gtk_box_pack_start(GTK_BOX(vb), L.info, FALSE, FALSE, 0);
    GtkWidget *cf = gtk_frame_new(_("Calibración"));
    L.calinfo = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(L.calinfo), 0, 0.5);
    gtk_label_set_line_wrap(GTK_LABEL(L.calinfo), TRUE);
    gtk_misc_set_padding(GTK_MISC(L.calinfo), 4, 2);
    gtk_widget_set_size_request(L.calinfo, 750, -1);
    gtk_container_add(GTK_CONTAINER(cf), L.calinfo);
    gtk_box_pack_start(GTK_BOX(vb), cf, FALSE, FALSE, 0);

    L.store = gtk_list_store_new(B_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    L.tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(L.store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(L.tv), TRUE);
    const char *h[] = { _("Magnitud"), "N", "N(< m)", _("Modelo"), _("Completitud"), _("SNR mediana") };
    for (int c = 0; c < B_COLS; c++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (c) g_object_set(r, "xalign", 1.0, NULL);
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(h[c], r, "text", c, NULL);
        gtk_tree_view_column_set_resizable(col, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(L.tv), col);
    }
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), L.tv);
    gtk_widget_set_size_request(sw, -1, 150);
    gtk_box_pack_start(GTK_BOX(vb), sw, FALSE, TRUE, 0);

    GtkWidget *bb = gtk_hbox_new(FALSE, 4);
    GtkWidget *ep = gtk_button_new_with_label(_("Exportar gráfico…"));
    g_signal_connect(ep, "clicked", G_CALLBACK(on_export_plot), NULL);
    GtkWidget *ex = gtk_button_new_with_label(_("Exportar CSV…"));
    gtk_widget_set_tooltip_text(ex, _("Intervalos y lista de fuentes con sus magnitudes"));
    g_signal_connect(ex, "clicked", G_CALLBACK(on_export), NULL);
    gtk_box_pack_end(GTK_BOX(bb), ex, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), ep, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
}

void pm_limmag_window(void)
{
    if (!A.active) { pm_message(GTK_MESSAGE_INFO, _("Abrí primero una imagen calibrada de un campo con estrellas.")); return; }
    if (!L.win) build();
    gtk_widget_show(L.win);
    gtk_window_present(GTK_WINDOW(L.win));
    compute(NULL, NULL);
}
