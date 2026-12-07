/* Photometria — ventana «Galaxia: isofotas y perfil»: ajuste de isofotas
 * elípticas (Jedrzejewski 1987), perfil de brillo superficial en mag/″²,
 * elipticidad, ángulo y a4 contra el radio, curva de crecimiento, radio
 * efectivo, Petrosian, concentración, ajuste de Sérsic o bulbo + disco, las
 * elipses sobre la imagen, y el modelo y el residuo como imágenes nuevas.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "../core/galaxy.h"
#include "../core/contour.h"
#include "../core/cometphys.h"
#include "../core/comet.h"
#include "../core/stats.h"
#include "../core/platesolve.h"
#include "i18n.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAXISO 300

static struct {
    GtkWidget *win, *nb, *cx, *cy, *eps, *pa, *a0, *amin, *amax, *step, *skyman, *sky, *zp, *exptime, *scale;
    GtkWidget *fitkind, *rfit0, *rfit1, *r14, *res, *msg;
    PmPlot *pmu, *peps, *ppa, *pb4, *pgrow;
    PmIsophote iso[MAXISO];
    int n;
    PmSersicFit sf;
    PmGalPhot gp;
    PmWin *src;
    double skyv;
} G;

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
    gtk_label_set_markup(GTK_LABEL(G.msg), m);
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

static PmImage *src_image(void)
{
    if (G.src && g_list_find(A.wins, G.src) && G.src->doc) return G.src->doc->img;
    return NULL;
}

/* ---------- escalas ---------- */

/* Ángulo de posición en el cielo (°) de un ángulo de la imagen, en (x, y); NaN sin WCS. */
static double sky_pa(const PmImage *img, double x, double y, double ang)
{
    double ra0, de0, ra1, de1, a = ang * M_PI / 180;
    if (!pm_pix2sky(img, x, y, &ra0, &de0)) return NAN;
    pm_pix2sky(img, x + 10 * cos(a), y + 10 * sin(a), &ra1, &de1);
    return fmod(pm_position_angle(ra0, de0, ra1, de1), 180);
}

static double mu(double I)
{
    double t = sv(G.exptime), s = sv(G.scale);
    if (!(I > 0) || !(t > 0) || !(s > 0)) return NAN;
    return sv(G.zp) - 2.5 * log10(I / (t * s * s));
}

static double mag_flux(double F)
{
    double t = sv(G.exptime);
    if (!(F > 0) || !(t > 0)) return NAN;
    return sv(G.zp) - 2.5 * log10(F / t);
}

/* ---------- centro y valores de la imagen ---------- */

static void on_take_center(GtkButton *b, gpointer d)
{
    PmWin *w = A.active;
    if (!w || !w->doc) { set_msg(_("No hay imagen activa."), 1); return; }
    PmImage *img = w->doc->img;
    G.src = w;
    double x = w->has_mark ? w->mark.x : w->cur_in ? w->cur_x : img->w / 2.0;
    double y = w->has_mark ? w->mark.y : w->cur_in ? w->cur_y : img->h / 2.0;
    pm_bright_center(img, img->nchan == 3 ? 1 : 0, &x, &y, 12);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(G.cx), x + 0.5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(G.cy), y + 0.5);
    double t;
    if (pm_header_get_double(img->hdr, "EXPTIME", &t) || pm_header_get_double(img->hdr, "EXPOSURE", &t))
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(G.exptime), t);
    double ra, de, ra1, de1;
    if (pm_pix2sky(img, x, y, &ra, &de) && pm_pix2sky(img, x + 1, y, &ra1, &de1)) {
        double sc = hypot((ra1 - ra) * cos(de * M_PI / 180), de1 - de) * 3600;
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(G.scale), sc);
    }
    char m[300];
    snprintf(m, sizeof m, _("Centro de brillo en %s."), pm_image_name(img));
    set_msg(m, 0);
}

/* ---------- elipses sobre la imagen ---------- */

static void overlay(void)
{
    PmWin *w = G.src;
    if (!w || !g_list_find(A.wins, w)) return;
    if (w->iso) { pm_contours_free(w->iso); g_free(w->iso); w->iso = NULL; }
    w->iso_nl = 0;
    int show = 0;
    for (int i = 0; i < G.n; i++) if (G.iso[i].sma >= 2) show++;
    if (!show) return;
    PmContours *ct = g_new0(PmContours, 1);
    int seg = 72, step = show > 30 ? 2 : 1, ns = 0;
    ct->xy = malloc(sizeof(float) * 4 * (size_t)seg * (size_t)show);
    ct->lev = malloc((size_t)seg * (size_t)show);
    int li = 0, nl = 0;
    for (int i = 0; i < G.n; i++) {
        const PmIsophote *o = &G.iso[i];
        if (o->sma < 2) continue;
        if (li++ % step) continue;
        double c = cos(o->pa * M_PI / 180), s = sin(o->pa * M_PI / 180), b = o->sma * (1 - o->eps);
        for (int k = 0; k < seg; k++) {
            double e0 = 2 * M_PI * k / seg, e1 = 2 * M_PI * (k + 1) / seg;
            float *p = ct->xy + 4 * (size_t)ns;
            p[0] = (float)(o->x0 + o->sma * cos(e0) * c - b * sin(e0) * s);
            p[1] = (float)(o->y0 + o->sma * cos(e0) * s + b * sin(e0) * c);
            p[2] = (float)(o->x0 + o->sma * cos(e1) * c - b * sin(e1) * s);
            p[3] = (float)(o->y0 + o->sma * cos(e1) * s + b * sin(e1) * c);
            ct->lev[ns++] = (unsigned char)(nl > 254 ? 254 : nl);
        }
        nl++;
    }
    ct->n = ct->cap = ns;
    w->iso = ct;
    w->iso_nl = nl;
    gtk_widget_queue_draw(w->area);
}

/* ---------- dibujos y resultados ---------- */

static double xr(double a) { return gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.r14)) ? pow(a, 0.25) : a; }

static void plots(void)
{
    PmImage *img = src_image();
    int n = G.n;
    double x[MAXISO], y[MAXISO], e[MAXISO], fx[401], fy[401];
    const char *xl = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.r14)) ? _("a^(1/4) (px^(1/4))") : _("semieje mayor a (px)");
    /* perfil */
    pm_plot_clear(G.pmu);
    int k = 0;
    for (int i = 0; i < n; i++) {
        double m = mu(G.iso[i].intens);
        if (!isfinite(m)) continue;
        x[k] = xr(G.iso[i].sma); y[k] = m;
        e[k] = G.iso[i].intens > 0 ? 1.0857 * G.iso[i].int_err / G.iso[i].intens : 0;
        k++;
    }
    pm_plot_set(G.pmu, 0, x, y, k, PM_PLOT_POINTS, 0.1, 0.25, 0.75, _("isofotas"));
    pm_plot_set_err(G.pmu, 0, e);
    G.pmu->s[0].size = 4;
    int s = 1;
    if (G.sf.ok && n) {
        double amax = G.iso[n - 1].sma;
        int q = 0;
        for (int i = 0; i <= 400; i++) {
            double a = 0.5 + (amax - 0.5) * i / 400.0, m = mu(pm_sersic_fit_eval(&G.sf, a));
            if (isfinite(m)) { fx[q] = xr(a); fy[q++] = m; }
        }
        pm_plot_set(G.pmu, s++, fx, fy, q, PM_PLOT_LINE, 0.85, 0.3, 0.1, G.sf.bd ? _("bulbo + disco") : _("Sérsic"));
        if (G.sf.bd) {
            double bx[401], by[401], dx[401], dy[401];
            int qb = 0, qd = 0;
            for (int i = 0; i <= 400; i++) {
                double a = 0.5 + (amax - 0.5) * i / 400.0;
                double mb = mu(pm_sersic_eval(a, G.sf.Ie, G.sf.re, G.sf.n)), md = mu(G.sf.I0 * exp(-a / G.sf.h));
                if (isfinite(mb)) { bx[qb] = xr(a); by[qb++] = mb; }
                if (isfinite(md)) { dx[qd] = xr(a); dy[qd++] = md; }
            }
            pm_plot_set(G.pmu, s++, bx, by, qb, PM_PLOT_LINE, 0.85, 0.6, 0.2, _("bulbo"));
            pm_plot_set(G.pmu, s++, dx, dy, qd, PM_PLOT_LINE, 0.2, 0.6, 0.3, _("disco"));
        }
    }
    G.pmu->yinvert = 1;
    pm_plot_labels(G.pmu, xl, _("μ (mag/″²)"));
    snprintf(G.pmu->title, sizeof G.pmu->title, "%s", _("Perfil de brillo superficial"));
    pm_plot_reset_zoom(G.pmu);
    pm_plot_redraw(G.pmu);
    /* elipticidad, ángulo y a4 */
    double ee[MAXISO], pa[MAXISO], ep[MAXISO], b4[MAXISO], xs[MAXISO];
    int kp = 0, wcs = 0;
    for (int i = 0; i < n; i++) {
        const PmIsophote *o = &G.iso[i];
        x[i] = xr(o->sma); y[i] = o->eps; ee[i] = isfinite(o->eps_err) ? o->eps_err : 0; b4[i] = o->b4;
        double p = img ? sky_pa(img, o->x0, o->y0, o->pa) : NAN;
        if (isfinite(p)) wcs = 1; else p = o->pa;
        if (o->eps > 0.03) { xs[kp] = x[i]; pa[kp] = p; ep[kp++] = isfinite(o->pa_err) ? o->pa_err : 0; }
    }
    /* ángulo sin saltos de 180° */
    for (int i = 1; i < kp; i++) { while (pa[i] - pa[i - 1] > 90) pa[i] -= 180; while (pa[i] - pa[i - 1] < -90) pa[i] += 180; }
    pm_plot_clear(G.peps);
    pm_plot_set(G.peps, 0, x, y, n, PM_PLOT_LINEPOINTS, 0.1, 0.25, 0.75, _("elipticidad"));
    pm_plot_set_err(G.peps, 0, ee);
    G.peps->show_err = 1;
    pm_plot_labels(G.peps, xl, _("ε = 1 − b/a"));
    pm_plot_reset_zoom(G.peps);
    pm_plot_redraw(G.peps);
    pm_plot_clear(G.ppa);
    pm_plot_set(G.ppa, 0, xs, pa, kp, PM_PLOT_LINEPOINTS, 0.85, 0.3, 0.1, _("ángulo"));
    pm_plot_set_err(G.ppa, 0, ep);
    G.ppa->show_err = 1;
    pm_plot_labels(G.ppa, xl, wcs ? _("ángulo de posición (°, N hacia E)") : _("ángulo en la imagen (°)"));
    pm_plot_reset_zoom(G.ppa);
    pm_plot_redraw(G.ppa);
    pm_plot_clear(G.pb4);
    pm_plot_set(G.pb4, 0, x, b4, n, PM_PLOT_LINEPOINTS, 0.4, 0.2, 0.6, _("a4/a (> 0 disco, < 0 caja)"));
    pm_plot_labels(G.pb4, xl, "a4/a");
    pm_plot_reset_zoom(G.pb4);
    pm_plot_redraw(G.pb4);
    /* curva de crecimiento */
    pm_plot_clear(G.pgrow);
    k = 0;
    for (int i = 0; i < n; i++) {
        double m = mag_flux(G.iso[i].flux);
        if (isfinite(m)) { x[k] = xr(G.iso[i].sma); y[k++] = m; }
    }
    pm_plot_set(G.pgrow, 0, x, y, k, PM_PLOT_LINEPOINTS, 0.1, 0.25, 0.75, _("magnitud dentro de la elipse"));
    G.pgrow->cursor_x = isfinite(G.gp.r_e) ? xr(G.gp.r_e) : NAN;
    G.pgrow->yinvert = 1;
    pm_plot_labels(G.pgrow, xl, _("magnitud"));
    snprintf(G.pgrow->title, sizeof G.pgrow->title, "%s", _("Curva de crecimiento (línea: radio efectivo)"));
    pm_plot_reset_zoom(G.pgrow);
    pm_plot_redraw(G.pgrow);
}

static void results(void)
{
    GString *s = g_string_new(NULL);
    double sc = sv(G.scale);
    if (!G.n) { gtk_label_set_markup(GTK_LABEL(G.res), ""); g_string_free(s, TRUE); return; }
    int nfix = 0;
    for (int i = 0; i < G.n; i++) nfix += G.iso[i].fixed;
    g_string_append_printf(s, _("%d isofotas de %.1f a %.1f px (%d con la geometría fija); cielo %.2f.\n"),
                           G.n, G.iso[0].sma, G.iso[G.n - 1].sma, nfix, G.skyv);
    const PmGalPhot *g = &G.gp;
    double mt = mag_flux(g->total);
    if (isfinite(mt)) g_string_append_printf(s, _("<b>m total ≈ %.2f</b> (curva de crecimiento hasta 2 r_P)\n"), mt);
    if (isfinite(g->r_e))
        g_string_append_printf(s, _("<b>r_e = %.1f px = %.1f″</b> (semieje; circularizado %.1f″) · ε(r_e) = %.2f\n"),
                               g->r_e, g->r_e * sc, g->r_e * sc * sqrt(1 - (isfinite(g->eps_e) ? g->eps_e : 0)), g->eps_e);
    if (isfinite(g->r_pet)) g_string_append_printf(s, _("r Petrosian (η = 0.2) = %.1f px = %.1f″\n"), g->r_pet, g->r_pet * sc);
    if (isfinite(g->conc))
        g_string_append_printf(s, _("Concentración C = 5 log(r80/r20) = %.2f (%s)\n"), g->conc,
                               g->conc > 4 ? _("de tipo temprano, elíptica") : g->conc > 3 ? _("intermedia") : _("de disco"));
    const PmSersicFit *f = &G.sf;
    if (f->ok) {
        if (!f->bd)
            g_string_append_printf(s, _("<b>Sérsic: n = %.2f ± %.2f</b>, r_e = %.1f ± %.1f px (%.1f″), μ_e = %.2f, rms %.2f mag\n"),
                                   f->n, f->en, f->re, f->ere, f->re * sc, mu(f->Ie), f->rms);
        else {
            g_string_append_printf(s, _("<b>Bulbo</b> (n = %.2f%s): r_e = %.1f ± %.1f px (%.1f″), μ_e = %.2f\n"),
                                   f->n, f->fixn ? _(" fijo") : "", f->re, f->ere, f->re * sc, mu(f->Ie));
            g_string_append_printf(s, _("<b>Disco</b>: h = %.1f ± %.1f px (%.1f″), μ_0 = %.2f · <b>B/T = %.2f</b> · rms %.2f mag\n"),
                                   f->h, f->eh, f->h * sc, mu(f->I0), f->bt, f->rms);
        }
    }
    gtk_label_set_markup(GTK_LABEL(G.res), s->str);
    g_string_free(s, TRUE);
}

static void refit_profile(void)
{
    char msg[256];
    memset(&G.sf, 0, sizeof G.sf);
    if (G.n > 4) {
        int kind = gtk_combo_box_get_active(GTK_COMBO_BOX(G.fitkind));
        double r0 = sv(G.rfit0), r1 = sv(G.rfit1) > 0 ? sv(G.rfit1) : G.iso[G.n - 1].sma;
        if (kind > 0 && pm_sersic_fit(G.iso, G.n, r0, r1, kind >= 2, kind == 2 ? 4 : 0, &G.sf, msg, sizeof msg)) set_msg(msg, 1);
    }
    plots();
    results();
}

static void on_profile_change(void) { if (G.n) refit_profile(); }

static void on_fit(GtkButton *b, gpointer d)
{
    if (!src_image()) on_take_center(NULL, NULL);
    PmImage *img = src_image();
    if (!img) return;
    int c = img->nchan == 3 ? 1 : 0;
    PmIsoParams p;
    pm_iso_defaults(&p);
    p.x0 = sv(G.cx) - 0.5; p.y0 = sv(G.cy) - 0.5;
    p.eps = sv(G.eps); p.pa = sv(G.pa);
    p.sma0 = sv(G.a0); p.sma_min = sv(G.amin); p.sma_max = sv(G.amax); p.step = 1 + sv(G.step) / 100;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.skyman))) p.sky = sv(G.sky);
    else {
        double r = p.sma_max;
        p.sky = pm_coma_sky(img, c, p.x0, p.y0, 1.2 * r, 1.5 * r);
        if (!isfinite(p.sky)) { PmStats st; pm_stats_image(img, c, &st); p.sky = st.bg; }
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(G.sky), p.sky);
    }
    G.skyv = p.sky;
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(G.win->window, cur);
    gdk_cursor_unref(cur);
    while (gtk_events_pending()) gtk_main_iteration();
    char msg[256];
    G.n = pm_isophotes(img, c, &p, G.iso, MAXISO, msg, sizeof msg);
    gdk_window_set_cursor(G.win->window, NULL);
    if (G.n < 0) { G.n = 0; set_msg(msg, 1); plots(); results(); return; }
    set_msg(NULL, 0);
    pm_gal_photometry(G.iso, G.n, &G.gp);
    overlay();
    refit_profile();
}

static void on_model(GtkButton *b, gpointer d)
{
    PmImage *img = src_image();
    if (!img || G.n < 2) { set_msg(_("Primero ajustá las isofotas."), 1); return; }
    int c = img->nchan == 3 ? 1 : 0;
    PmImage *m = pm_iso_model(img, G.iso, G.n);
    if (!m) return;
    PmImage *r = pm_image_new(img->w, img->h, 1);
    const float *p = pm_plane(img, c);
    for (size_t i = 0; i < (size_t)img->w * img->h; i++) r->data[i] = (float)(p[i] - G.skyv - m->data[i]);
    char t[300];
    snprintf(t, sizeof t, "modelo_%s", pm_image_name(img));
    pm_image_set_path(m, t);
    snprintf(t, sizeof t, "residuo_%s", pm_image_name(img));
    pm_image_set_path(r, t);
    pm_header_add_history(m->hdr, "Photometria: modelo de isofotas elipticas (Jedrzejewski 1987)");
    pm_header_add_history(r->hdr, "Photometria: imagen menos cielo menos modelo de isofotas");
    pm_open_image(m, PM_PRESET_AUTO);
    pm_open_image(r, PM_PRESET_AUTO);
}

static void on_save(GtkButton *b, gpointer d)
{
    if (!G.n) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Guardar las isofotas"), GTK_WINDOW(G.win), GTK_FILE_CHOOSER_ACTION_SAVE,
                                                GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "isofotas.csv");
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        FILE *o = fopen(path, "w");
        PmImage *img = src_image();
        if (o) {
            fprintf(o, "sma_px,x0_fits,y0_fits,eps,eps_err,pa_imagen,pa_cielo,pa_err,intens,int_err,mu,a3,b3,a4,b4,flujo,mag_dentro,fija\n");
            for (int i = 0; i < G.n; i++) {
                const PmIsophote *q = &G.iso[i];
                fprintf(o, "%.3f,%.3f,%.3f,%.4f,%.4f,%.2f,%.2f,%.2f,%.4f,%.4f,%.3f,%.4f,%.4f,%.4f,%.4f,%.2f,%.3f,%d\n",
                        q->sma, q->x0 + 0.5, q->y0 + 0.5, q->eps, q->eps_err, q->pa, img ? sky_pa(img, q->x0, q->y0, q->pa) : NAN,
                        q->pa_err, q->intens, q->int_err, mu(q->intens), q->a3, q->b3, q->a4, q->b4, q->flux, mag_flux(q->flux), q->fixed);
            }
            fclose(o);
            pm_status(1, _("Tabla guardada en %s"), path);
        } else pm_status(0, _("no se pudo escribir «%s»"), path);
        g_free(path);
    }
    gtk_widget_destroy(fc);
}

static void on_save_plot(GtkButton *b, gpointer d)
{
    int pg = gtk_notebook_get_current_page(GTK_NOTEBOOK(G.nb));
    PmPlot *p = pg == 0 ? G.pmu : pg == 1 ? G.peps : pg == 2 ? G.ppa : pg == 3 ? G.pb4 : G.pgrow;
    pm_plot_export_dialog(p, GTK_WINDOW(G.win), "galaxia.png");
}

static void on_clear_overlay(GtkButton *b, gpointer d)
{
    PmWin *w = G.src;
    if (!w || !g_list_find(A.wins, w)) return;
    if (w->iso) { pm_contours_free(w->iso); g_free(w->iso); w->iso = NULL; }
    w->iso_nl = 0;
    gtk_widget_queue_draw(w->area);
}

/* ---------- construcción ---------- */

static PmPlot *mkplot(const char *tab)
{
    PmPlot *p = pm_plot_new(600, 460);
    p->interactive = 1;
    gtk_notebook_append_page(GTK_NOTEBOOK(G.nb), p->area, gtk_label_new(tab));
    return p;
}

static void build(void)
{
    G.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(G.win), _("Galaxia: isofotas y perfil — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(G.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(G.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(G.win), 1100, 720);
    g_signal_connect(G.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *hp = gtk_hpaned_new();
    gtk_container_add(GTK_CONTAINER(G.win), hp);
    GtkWidget *lv = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(lv), 4);

    GtkWidget *t = gtk_table_new(8, 4, FALSE);
    G.cx = spin(-1e5, 1e5, 0.5, 1, 0, _("Centro x (convención FITS)"));
    G.cy = spin(-1e5, 1e5, 0.5, 1, 0, _("Centro y (convención FITS)"));
    G.eps = spin(0, 0.9, 0.05, 2, 0.2, _("Elipticidad inicial 1 − b/a"));
    G.pa = spin(0, 180, 5, 1, 0, _("Ángulo inicial del eje mayor en la imagen (°, desde +x)"));
    G.a0 = spin(1, 5000, 1, 1, 10, _("Semieje de la primera isofota (px): donde la galaxia está clara, afuera del núcleo"));
    G.amin = spin(0.5, 100, 0.5, 1, 1, NULL);
    G.amax = spin(2, 10000, 5, 0, 100, _("Semieje máximo (px); también fija el anillo de cielo (1.2 a 1.5 veces)"));
    G.step = spin(2, 50, 1, 0, 10, _("Paso entre isofotas, en porcentaje del semieje"));
    row(t, 0, 0, _("Centro x"), G.cx);
    row(t, 0, 2, "y", G.cy);
    row(t, 1, 0, _("ε inicial"), G.eps);
    row(t, 1, 2, _("Ángulo"), G.pa);
    row(t, 2, 0, _("Semieje inicial"), G.a0);
    row(t, 2, 2, _("Paso (%)"), G.step);
    row(t, 3, 0, _("Semieje mín."), G.amin);
    row(t, 3, 2, _("máx."), G.amax);
    G.sky = spin(-1e6, 1e7, 1, 2, 0, _("Cielo por píxel (ADU)"));
    G.skyman = gtk_check_button_new_with_label(_("Cielo a mano"));
    gtk_widget_set_tooltip_text(G.skyman, _("Si no, la mediana del anillo entre 1.2 y 1.5 veces el semieje máximo"));
    row(t, 4, 0, _("Cielo"), G.sky);
    gtk_table_attach(GTK_TABLE(t), G.skyman, 2, 4, 4, 5, GTK_FILL, 0, 4, 1);
    G.zp = spin(-10, 40, 0.01, 3, 25, _("Punto cero: m = ZP − 2.5 log(cuentas/s), como en la mirilla"));
    G.exptime = spin(0.001, 1e5, 1, 3, 1, _("Exposición (s), de la cabecera"));
    G.scale = spin(0.01, 100, 0.01, 3, 1, _("Escala (″/px), del WCS si la imagen lo tiene"));
    row(t, 5, 0, "ZP", G.zp);
    row(t, 5, 2, _("Exposición"), G.exptime);
    row(t, 6, 0, _("Escala (″/px)"), G.scale);
    gtk_box_pack_start(GTK_BOX(lv), t, FALSE, FALSE, 0);
    GtkWidget *bh = gtk_hbox_new(TRUE, 3);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Tomar el centro"), _("Centro de brillo cerca de la medición fijada (clic) o del cursor, en la imagen activa"), G_CALLBACK(on_take_center)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Ajustar isofotas"), NULL, G_CALLBACK(on_fit)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(lv), bh, FALSE, FALSE, 0);
    G.msg = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(G.msg), TRUE);
    gtk_misc_set_alignment(GTK_MISC(G.msg), 0, 0);
    gtk_widget_set_size_request(G.msg, 360, -1);
    gtk_box_pack_start(GTK_BOX(lv), G.msg, FALSE, FALSE, 0);

    GtkWidget *ft = gtk_table_new(3, 4, FALSE);
    G.fitkind = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(G.fitkind), _("Sin ajuste"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(G.fitkind), _("Sérsic"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(G.fitkind), _("Bulbo de Vaucouleurs + disco"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(G.fitkind), _("Bulbo de Sérsic + disco"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(G.fitkind), 1);
    g_signal_connect(G.fitkind, "changed", G_CALLBACK(on_profile_change), NULL);
    gtk_table_attach(GTK_TABLE(ft), G.fitkind, 0, 4, 0, 1, GTK_FILL | GTK_EXPAND, 0, 0, 1);
    G.rfit0 = spin(0, 5000, 0.5, 1, 3, _("Radio mínimo del ajuste (px): afuera del seeing, unos 2 FWHM"));
    G.rfit1 = spin(0, 10000, 1, 0, 0, _("Radio máximo del ajuste (px); 0: todas las isofotas"));
    row(ft, 1, 0, _("Desde (px)"), G.rfit0);
    row(ft, 1, 2, _("hasta"), G.rfit1);
    g_signal_connect(G.rfit0, "value-changed", G_CALLBACK(on_profile_change), NULL);
    g_signal_connect(G.rfit1, "value-changed", G_CALLBACK(on_profile_change), NULL);
    G.r14 = gtk_check_button_new_with_label(_("Eje en a^(1/4)"));
    gtk_widget_set_tooltip_text(G.r14, _("Un perfil de de Vaucouleurs es una recta contra a^(1/4); uno exponencial, contra a"));
    g_signal_connect(G.r14, "toggled", G_CALLBACK(on_profile_change), NULL);
    gtk_table_attach(GTK_TABLE(ft), G.r14, 0, 4, 2, 3, GTK_FILL, 0, 4, 1);
    GtkWidget *fr = gtk_frame_new(_("Ajuste del perfil"));
    gtk_container_set_border_width(GTK_CONTAINER(ft), 4);
    gtk_container_add(GTK_CONTAINER(fr), ft);
    gtk_box_pack_start(GTK_BOX(lv), fr, FALSE, FALSE, 0);

    G.res = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(G.res), TRUE);
    gtk_label_set_selectable(GTK_LABEL(G.res), TRUE);
    gtk_misc_set_alignment(GTK_MISC(G.res), 0, 0);
    gtk_widget_set_size_request(G.res, 360, -1);
    gtk_box_pack_start(GTK_BOX(lv), G.res, FALSE, FALSE, 4);
    GtkWidget *b2 = gtk_hbox_new(TRUE, 3);
    gtk_box_pack_start(GTK_BOX(b2), button(_("Modelo y residuo"), _("Abre el modelo hecho con las isofotas y la imagen menos el modelo: barras, brazos, polvo y anillos"), G_CALLBACK(on_model)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(b2), button(_("Quitar las elipses"), NULL, G_CALLBACK(on_clear_overlay)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(lv), b2, FALSE, FALSE, 0);
    GtkWidget *b3 = gtk_hbox_new(TRUE, 3);
    gtk_box_pack_start(GTK_BOX(b3), button(_("Guardar las isofotas…"), NULL, G_CALLBACK(on_save)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(b3), button(_("Guardar el gráfico…"), NULL, G_CALLBACK(on_save_plot)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(lv), b3, FALSE, FALSE, 0);

    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(sw), lv);
    gtk_widget_set_size_request(sw, 400, -1);
    gtk_paned_pack1(GTK_PANED(hp), sw, FALSE, FALSE);
    G.nb = gtk_notebook_new();
    G.pmu = mkplot(_("Perfil"));
    G.peps = mkplot(_("Elipticidad"));
    G.ppa = mkplot(_("Ángulo"));
    G.pb4 = mkplot("a4");
    G.pgrow = mkplot(_("Curva de crecimiento"));
    gtk_paned_pack2(GTK_PANED(hp), G.nb, TRUE, FALSE);
    gtk_widget_show_all(hp);
}

void pm_galaxia_window(void)
{
    int fresh = !G.win;
    if (fresh) build();
    if (fresh || !src_image()) on_take_center(NULL, NULL);
    gtk_widget_show(G.win);
    gtk_window_present(GTK_WINDOW(G.win));
}
