/* Photometria — ventana «Cometa: coma, cola y estallidos»: pendiente del
 * perfil de la coma y producción de polvo; ángulo de posición de la cola y de
 * los chorros frente al antisolar y a −v, en una imagen o en todas las
 * abiertas (ángulo contra tiempo, al periodograma); estallidos en una curva.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "../core/cometphys.h"
#include "../core/comet.h"
#include "../core/platesolve.h"
#include "../core/diffphot.h"
#include "../core/load.h"
#include "i18n.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAXP 400
#define NSEC_MAX 360

static struct {
    GtkWidget *win, *nb, *cx, *cy, *cinfo;
    /* coma */
    GtkWidget *rmin, *rmax, *sky1, *sky2, *skyman, *skyval, *skyfree, *coma_lbl;
    GtkWidget *afrho, *rau, *gsize, *gdens, *galb, *gvel, *q_lbl;
    PmPlot *pcoma;
    /* cola */
    GtkWidget *r1, *r2, *nsec, *mv, *tail_lbl, *tv;
    GtkListStore *store;
    PmPlot *ptail, *pjet;
    double *jt, *jpa;
    int nj;
    /* estallidos */
    GtkWidget *win_d, *dmin, *nsig, *ob_lbl;
    PmPlot *pob;
    double *ot, *om, *oe;
    int on;
} C;

static PmImage *cur_image(PmWin **wout)
{
    PmWin *w = A.active;
    if (wout) *wout = w;
    return w && w->doc ? w->doc->img : NULL;
}

static GtkWidget *spin(double lo, double hi, double st, int dg, double v, const char *tip)
{
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, st);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), dg);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), v);
    if (tip) gtk_widget_set_tooltip_text(s, tip);
    return s;
}

static double sv(GtkWidget *s) { return gtk_spin_button_get_value(GTK_SPIN_BUTTON(s)); }

static double entry_num(GtkWidget *e)
{
    char b[64], *end;
    snprintf(b, sizeof b, "%s", gtk_entry_get_text(GTK_ENTRY(e)));
    g_strdelimit(b, ",", '.');
    double v = g_ascii_strtod(b, &end);
    return end == b ? NAN : v;
}

static GtkWidget *wlabel(int w)
{
    GtkWidget *l = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_selectable(GTK_LABEL(l), TRUE);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0);
    gtk_widget_set_size_request(l, w, -1);
    return l;
}

static void row(GtkWidget *t, int r, const char *lab, GtkWidget *w)
{
    GtkWidget *l = gtk_label_new(lab);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, (guint)r, (guint)r + 1, GTK_FILL, 0, 4, 1);
    gtk_table_attach(GTK_TABLE(t), w, 1, 2, (guint)r, (guint)r + 1, GTK_FILL | GTK_EXPAND, 0, 0, 1);
}

static GtkWidget *button(const char *t, const char *tip, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label(t);
    if (tip) gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, NULL);
    return b;
}

/* Centro en coordenadas internas (los spins muestran la convención FITS). */
static void center(double *x, double *y)
{
    *x = sv(C.cx) - 0.5;
    *y = sv(C.cy) - 0.5;
}

static void on_take_center(GtkButton *b, gpointer d)
{
    PmWin *w;
    PmImage *img = cur_image(&w);
    if (!img) { gtk_label_set_text(GTK_LABEL(C.cinfo), _("No hay imagen activa.")); return; }
    double x = w->has_mark ? w->mark.x : w->cur_in ? w->cur_x : img->w / 2.0;
    double y = w->has_mark ? w->mark.y : w->cur_in ? w->cur_y : img->h / 2.0;
    pm_bright_center(img, img->nchan == 3 ? 1 : 0, &x, &y, 12);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(C.cx), x + 0.5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(C.cy), y + 0.5);
    char t[300];
    snprintf(t, sizeof t, _("Centro de brillo en %s, cerca de la medición fijada (o del cursor)."), pm_image_name(img));
    gtk_label_set_text(GTK_LABEL(C.cinfo), t);
}

/* ---------- coma ---------- */

static void update_q(void)
{
    double af = entry_num(C.afrho), r = entry_num(C.rau);
    double v = entry_num(C.gvel);
    if (!isfinite(v) && isfinite(r)) v = pm_dust_velocity(r);
    GString *s = g_string_new(NULL);
    if (isfinite(af) && isfinite(v)) {
        double Q = pm_dust_production(af, sv(C.gsize) * 1e-6, sv(C.gdens), v, sv(C.galb));
        g_string_append_printf(s, _("v = %.0f m/s  →  <b>Q ≈ %.3g kg/s</b> (%.3g t por día)"), v, Q, Q * 86.4);
        g_string_append(s, _("\nOrden de magnitud: granos de un solo tamaño; con granos más grandes Q crece."));
    } else g_string_append(s, _("Escribí Afρ (de la ventana «Actividad y Afρ») y r, o la velocidad."));
    gtk_label_set_markup(GTK_LABEL(C.q_lbl), s->str);
    g_string_free(s, TRUE);
}

static void on_coma(GtkButton *b, gpointer d)
{
    PmImage *img = cur_image(NULL);
    if (!img) { gtk_label_set_text(GTK_LABEL(C.coma_lbl), _("No hay imagen activa.")); return; }
    int ch = img->nchan == 3 ? 1 : 0;
    double cx, cy;
    center(&cx, &cy);
    double s1 = sv(C.sky1), s2 = sv(C.sky2);
    double sky = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(C.skyman)) ? sv(C.skyval) : pm_coma_sky(img, ch, cx, cy, s1, s2);
    if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(C.skyman)) && isfinite(sky)) gtk_spin_button_set_value(GTK_SPIN_BUTTON(C.skyval), sky);
    double r[MAXP], v[MAXP], e[MAXP];
    int n = pm_coma_profile(img, ch, cx, cy, 0, fmin(s1, sv(C.rmax) * 1.5), 1, sky, r, v, e, MAXP);
    double sl, er, a = 0, cfree = 0, amp;
    int freesky = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(C.skyfree)), ok;
    if (freesky) {
        ok = pm_coma_slope_sky(r, v, e, n, sv(C.rmin), sv(C.rmax), &sl, &er, &amp, &cfree) == 0;
        a = ok ? log10(amp) : 0;
    } else ok = pm_coma_slope(r, v, e, n, sv(C.rmin), sv(C.rmax), &sl, &er, &a) == 0;
    double lx[MAXP], ly[MAXP], fx[2], fy[2];
    int k = 0;
    for (int i = 0; i < n; i++) if (r[i] > 0 && v[i] - cfree > 0) { lx[k] = log10(r[i]); ly[k++] = log10(v[i] - cfree); }
    pm_plot_clear(C.pcoma);
    pm_plot_set(C.pcoma, 0, lx, ly, k, PM_PLOT_POINTS, 0.1, 0.25, 0.75, _("anillos"));
    if (ok) {
        fx[0] = log10(sv(C.rmin)); fx[1] = log10(sv(C.rmax));
        fy[0] = a + sl * fx[0]; fy[1] = a + sl * fx[1];
        char lab[64];
        snprintf(lab, sizeof lab, _("pendiente %.2f"), sl);
        pm_plot_set(C.pcoma, 1, fx, fy, 2, PM_PLOT_LINE, 0.85, 0.3, 0.1, lab);
    }
    pm_plot_labels(C.pcoma, _("log ρ (px)"), _("log brillo superficial (ADU/px, sin cielo)"));
    snprintf(C.pcoma->title, sizeof C.pcoma->title, "%s", _("Perfil de la coma"));
    pm_plot_reset_zoom(C.pcoma);
    pm_plot_redraw(C.pcoma);
    GString *s = g_string_new(NULL);
    if (ok) {
        g_string_append_printf(s, _("<b>Pendiente %.2f ± %.2f</b> entre %.0f y %.0f px (cielo %.1f).\n"), sl, er, sv(C.rmin), sv(C.rmax), sky + cfree);
        if (sl > -0.85) g_string_append(s, _("Más plana que −1: producción que crece, gas o un estallido reciente; o cielo subestimado."));
        else if (sl > -1.2) g_string_append(s, _("Cerca de −1: coma estacionaria (producción constante, granos a velocidad constante); Afρ vale."));
        else if (sl > -1.7) g_string_append(s, _("Cerca de −1.5: coma barrida por la presión de radiación."));
        else g_string_append(s, _("Más empinada que −1.5: producción que cae, granos que se fragmentan o se subliman, o cielo sobreestimado."));
        g_string_append(s, _(" Afuera del seeing: el mínimo tiene que ser 2 o 3 FWHM."));
    } else g_string_append(s, _("No alcanzan los anillos con brillo sobre el cielo en ese rango."));
    gtk_label_set_markup(GTK_LABEL(C.coma_lbl), s->str);
    g_string_free(s, TRUE);
}

/* ---------- cola y chorros ---------- */

typedef struct { double pa, v; } PaV;

static int cmp_pav(const void *a, const void *b)
{
    double x = ((const PaV *)a)->pa, y = ((const PaV *)b)->pa;
    return (x > y) - (x < y);
}

/* Perfil azimutal en ángulo de posición (con WCS) o en ángulo de la imagen; el
 * máximo y el antisolar. Devuelve 1 si hubo WCS. */
static int azimuth(PmImage *img, double cx, double cy, PaV *out, int *nout, double *peak_pa, double *anti)
{
    int ch = img->nchan == 3 ? 1 : 0, nb = (int)sv(C.nsec);
    double r1 = sv(C.r1), r2 = sv(C.r2), rm = 0.5 * (r1 + r2);
    double ang[NSEC_MAX], v[NSEC_MAX];
    pm_azimuthal_profile(img, ch, cx, cy, r1, r2, nb, ang, v);
    double ra0, de0;
    int wcs = pm_pix2sky(img, cx, cy, &ra0, &de0);
    for (int i = 0; i < nb; i++) {
        double a = ang[i] * M_PI / 180, pa = ang[i];
        if (wcs) {
            double ra, de;
            pm_pix2sky(img, cx + rm * cos(a), cy + rm * sin(a), &ra, &de);
            pa = pm_position_angle(ra0, de0, ra, de);
        }
        out[i].pa = pa; out[i].v = v[i];
    }
    double pk = pm_circular_peak(v, nb), a = (pk + 0.5) * 2 * M_PI / nb;
    *peak_pa = NAN;
    if (isfinite(pk)) {
        if (wcs) {
            double ra, de;
            pm_pix2sky(img, cx + rm * cos(a), cy + rm * sin(a), &ra, &de);
            *peak_pa = pm_position_angle(ra0, de0, ra, de);
        } else *peak_pa = a * 180 / M_PI;
    }
    *anti = NAN;
    double jd = pm_header_jd_mid(img->hdr, 0);
    if (wcs && isfinite(jd) && jd > 2000000) *anti = pm_antisolar_pa(jd, ra0, de0);
    qsort(out, (size_t)nb, sizeof *out, cmp_pav);
    *nout = nb;
    return wcs;
}

static double pa_diff(double a, double b)
{
    double d = fmod(a - b + 540, 360) - 180;
    return d;
}

static void on_tail(GtkButton *b, gpointer d)
{
    PmImage *img = cur_image(NULL);
    if (!img) { gtk_label_set_text(GTK_LABEL(C.tail_lbl), _("No hay imagen activa.")); return; }
    double cx, cy, pk, anti;
    center(&cx, &cy);
    PaV pv[NSEC_MAX];
    int n;
    int wcs = azimuth(img, cx, cy, pv, &n, &pk, &anti);
    double x[NSEC_MAX], y[NSEC_MAX], mx[2], my[2], ymax = -INFINITY, ymin = INFINITY;
    for (int i = 0; i < n; i++) {
        x[i] = pv[i].pa; y[i] = pv[i].v;
        if (isfinite(y[i])) { ymax = fmax(ymax, y[i]); ymin = fmin(ymin, y[i]); }
    }
    pm_plot_clear(C.ptail);
    pm_plot_set(C.ptail, 0, x, y, n, PM_PLOT_LINEPOINTS, 0.1, 0.25, 0.75, _("perfil azimutal"));
    double mvpa = entry_num(C.mv);
    int s = 1;
    if (isfinite(anti)) {
        mx[0] = mx[1] = anti; my[0] = ymin; my[1] = ymax;
        pm_plot_set(C.ptail, s++, mx, my, 2, PM_PLOT_LINE, 0.85, 0.5, 0.1, _("antisolar"));
    }
    if (isfinite(mvpa)) {
        mx[0] = mx[1] = mvpa; my[0] = ymin; my[1] = ymax;
        pm_plot_set(C.ptail, s++, mx, my, 2, PM_PLOT_LINE, 0.4, 0.6, 0.2, _("−v"));
    }
    C.ptail->cursor_x = pk;
    C.ptail->xmin = 0; C.ptail->xmax = 360;
    pm_plot_labels(C.ptail, wcs ? _("ángulo de posición (°, N hacia E)") : _("ángulo en la imagen (°, desde +x)"), _("ADU/px"));
    snprintf(C.ptail->title, sizeof C.ptail->title, _("Perfil azimutal entre %.0f y %.0f px"), sv(C.r1), sv(C.r2));
    pm_plot_reset_zoom(C.ptail);
    C.ptail->xmin = 0; C.ptail->xmax = 360;
    pm_plot_redraw(C.ptail);
    GString *t = g_string_new(NULL);
    if (!wcs) g_string_append(t, _("<span foreground='#a05000'>La imagen no tiene WCS: los ángulos son de la imagen, sin norte ni antisolar (Analizar → Resolver placa).</span>\n"));
    g_string_append_printf(t, _("<b>Máximo en %.1f°</b>"), pk);
    if (isfinite(anti)) g_string_append_printf(t, _(" · antisolar %.1f° (diferencia %+.1f°)"), anti, pa_diff(pk, anti));
    if (isfinite(mvpa)) g_string_append_printf(t, _(" · −v %.1f° (diferencia %+.1f°)"), mvpa, pa_diff(pk, mvpa));
    g_string_append(t, _("\nUna cola de iones apunta al antisolar; la de polvo queda entre el antisolar y −v, curvada hacia −v."));
    gtk_label_set_markup(GTK_LABEL(C.tail_lbl), t->str);
    g_string_free(t, TRUE);
}

static void jets_plot(void)
{
    pm_plot_clear(C.pjet);
    if (C.nj) {
        double t0 = floor(C.jt[0]);
        double *x = g_new(double, C.nj);
        for (int i = 0; i < C.nj; i++) x[i] = (C.jt[i] - t0) * 24;
        pm_plot_set(C.pjet, 0, x, C.jpa, C.nj, PM_PLOT_LINEPOINTS, 0.85, 0.3, 0.1, _("ángulo del máximo"));
        char xl[64];
        snprintf(xl, sizeof xl, _("horas desde JD %.0f"), t0);
        pm_plot_labels(C.pjet, xl, _("ángulo de posición (°)"));
        g_free(x);
    }
    snprintf(C.pjet->title, sizeof C.pjet->title, "%s", _("Ángulo del máximo en cada imagen"));
    pm_plot_reset_zoom(C.pjet);
    pm_plot_redraw(C.pjet);
}

static void on_jets_all(GtkButton *b, gpointer d)
{
    double cx, cy;
    center(&cx, &cy);
    int n = g_list_length(A.docs);
    g_free(C.jt); g_free(C.jpa);
    C.jt = g_new(double, n + 1); C.jpa = g_new(double, n + 1);
    C.nj = 0;
    gtk_list_store_clear(C.store);
    double prev = NAN;
    for (GList *l = A.docs; l; l = l->next) {
        PmImage *img = ((PmDoc *)l->data)->img;
        double jd = pm_header_jd_mid(img->hdr, 0);
        if (!(jd > 2000000)) continue;
        double x = cx, y = cy, pk, anti;
        pm_bright_center(img, img->nchan == 3 ? 1 : 0, &x, &y, 15);
        PaV pv[NSEC_MAX];
        int np;
        azimuth(img, x, y, pv, &np, &pk, &anti);
        if (!isfinite(pk)) continue;
        /* Sin saltos de 360°. */
        if (isfinite(prev)) pk = prev + pa_diff(pk, prev);
        prev = pk;
        C.jt[C.nj] = jd; C.jpa[C.nj] = pk; C.nj++;
        GtkTreeIter it;
        char a[32], t[32];
        snprintf(t, sizeof t, "%.5f", jd);
        snprintf(a, sizeof a, "%.1f", fmod(pk + 720, 360));
        gtk_list_store_append(C.store, &it);
        gtk_list_store_set(C.store, &it, 0, pm_image_name(img), 1, t, 2, a, -1);
    }
    /* Por tiempo. */
    for (int i = 1; i < C.nj; i++)
        for (int j = i; j > 0 && C.jt[j] < C.jt[j - 1]; j--) {
            double u = C.jt[j]; C.jt[j] = C.jt[j - 1]; C.jt[j - 1] = u;
            u = C.jpa[j]; C.jpa[j] = C.jpa[j - 1]; C.jpa[j - 1] = u;
        }
    jets_plot();
    if (!C.nj) { gtk_label_set_text(GTK_LABEL(C.tail_lbl), _("Ninguna imagen abierta tiene fecha (DATE-OBS) para la serie.")); return; }
    if (C.nj < 3) return;
    /* Giro: recta del ángulo desenrollado contra el tiempo. */
    double st = 0, sa = 0, stt = 0, sta = 0;
    for (int i = 0; i < C.nj; i++) { double t = (C.jt[i] - C.jt[0]) * 24; st += t; sa += C.jpa[i]; stt += t * t; sta += t * C.jpa[i]; }
    double D = C.nj * stt - st * st, rate = (C.nj * sta - st * sa) / D, b0 = (sa - rate * st) / C.nj, rs = 0;
    for (int i = 0; i < C.nj; i++) { double t = (C.jt[i] - C.jt[0]) * 24, d = C.jpa[i] - b0 - rate * t; rs += d * d; }
    double erate = C.nj > 2 ? sqrt(rs / (C.nj - 2) * C.nj / D) : NAN, turn = fabs(C.jpa[C.nj - 1] - C.jpa[0]);
    GString *s = g_string_new(NULL);
    g_string_append_printf(s, _("%d imágenes. El máximo gira %.1f ± %.1f °/h (rms %.1f°)"), C.nj, rate, erate, sqrt(rs / C.nj));
    if (turn > 90 && fabs(rate) > 3 * erate)
        g_string_append_printf(s, _(": si es un chorro que gira con el núcleo, <b>P ≈ %.2f ± %.2f h</b>."), 360 / fabs(rate), 360 * erate / (rate * rate));
    else g_string_append(s, _(": no da una vuelta clara; si oscila, probá el periodograma."));
    gtk_label_set_markup(GTK_LABEL(C.tail_lbl), s->str);
    g_string_free(s, TRUE);
}

static void on_jets_period(GtkButton *b, gpointer d)
{
    if (C.nj < 6) { gtk_label_set_text(GTK_LABEL(C.tail_lbl), _("Hacen falta al menos 6 imágenes con fecha para buscar el período.")); return; }
    /* El seno del ángulo: periódico tanto si el chorro gira como si oscila. */
    double *e = g_new(double, C.nj), *y = g_new(double, C.nj);
    for (int i = 0; i < C.nj; i++) { e[i] = 0.03; y[i] = sin(C.jpa[i] * M_PI / 180); }
    pm_period_window(GTK_WINDOW(C.win), _("seno del ángulo del chorro"), C.jt, y, e, C.nj, NULL, 0, NULL, NULL, NULL);
    g_free(e); g_free(y);
}

/* ---------- estallidos ---------- */

static void ob_update(void)
{
    pm_plot_clear(C.pob);
    GString *s = g_string_new(NULL);
    if (!C.on) {
        g_string_append(s, _("Agregá las curvas del cometa (.pmcurve): de una o de muchas noches."));
        gtk_label_set_markup(GTK_LABEL(C.ob_lbl), s->str);
        g_string_free(s, TRUE);
        pm_plot_redraw(C.pob);
        return;
    }
    double *base = g_new(double, C.on), *x = g_new(double, C.on), *bx = g_new(double, C.on), *by = g_new(double, C.on);
    PmOutburst ob[64];
    int no = pm_find_outbursts(C.ot, C.om, C.oe, C.on, sv(C.win_d), sv(C.dmin), sv(C.nsig), ob, 64, base);
    double t0 = floor(C.ot[0]);
    for (int i = 0; i < C.on; i++) if (C.ot[i] < t0) t0 = floor(C.ot[i]);
    int kb = 0;
    for (int i = 0; i < C.on; i++) {
        x[i] = C.ot[i] - t0;
        if (isfinite(base[i])) { bx[kb] = x[i]; by[kb++] = base[i]; }
    }
    double px[64], py[64];
    for (int i = 0; i < no; i++) {
        px[i] = ob[i].t_peak - t0;
        py[i] = NAN;
        for (int j = 0; j < C.on; j++) if (C.ot[j] == ob[i].t_peak) py[i] = C.om[j];
    }
    pm_plot_set(C.pob, 0, x, C.om, C.on, PM_PLOT_POINTS, 0.1, 0.25, 0.75, _("cometa"));
    pm_plot_set_err(C.pob, 0, C.oe);
    pm_plot_set(C.pob, 1, bx, by, kb, PM_PLOT_POINTS, 0.6, 0.6, 0.6, _("base (mediana anterior)"));
    pm_plot_set(C.pob, 2, px, py, no, PM_PLOT_CROSSES, 0.85, 0.1, 0.1, _("pico del estallido"));
    C.pob->s[2].size = 9;
    C.pob->yinvert = 1;
    char xl[64];
    snprintf(xl, sizeof xl, _("días desde JD %.0f"), t0);
    pm_plot_labels(C.pob, xl, _("magnitud"));
    snprintf(C.pob->title, sizeof C.pob->title, "%s", _("Curva del cometa y estallidos"));
    pm_plot_reset_zoom(C.pob);
    pm_plot_redraw(C.pob);
    if (!no) g_string_append(s, _("Sin estallidos con estos umbrales."));
    for (int i = 0; i < no; i++)
        g_string_append_printf(s, _("<b>Estallido %d</b>: empezó entre JD %.4f y %.4f; pico de −%.2f mag (%.0fσ) en JD %.4f, %d puntos.\n"),
                               i + 1, ob[i].t_before, ob[i].t_onset, ob[i].dm_peak, ob[i].sig, ob[i].t_peak, ob[i].npts);
    gtk_label_set_markup(GTK_LABEL(C.ob_lbl), s->str);
    g_string_free(s, TRUE);
    g_free(base); g_free(x); g_free(bx); g_free(by);
}

static void on_ob_curves(GtkButton *b, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Curvas del cometa"), GTK_WINDOW(C.win), GTK_FILE_CHOOSER_ACTION_OPEN,
                                                GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(fc), TRUE);
    GtkFileFilter *f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("Curvas de luz (*.pmcurve)"));
    gtk_file_filter_add_pattern(f, "*.pmcurve");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        GSList *l = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(fc));
        for (GSList *x = l; x; x = x->next) {
            PmCurve c;
            char msg[400];
            if (pm_curve_load(x->data, NULL, &c, msg, sizeof msg)) { pm_status(0, "%s", msg); continue; }
            C.ot = g_renew(double, C.ot, C.on + c.n); C.om = g_renew(double, C.om, C.on + c.n); C.oe = g_renew(double, C.oe, C.on + c.n);
            for (int i = 0; i < c.n; i++) { C.ot[C.on] = c.jd[i]; C.om[C.on] = c.y[i]; C.oe[C.on] = c.e[i]; C.on++; }
            pm_curve_free(&c);
        }
        g_slist_free_full(l, g_free);
        ob_update();
    }
    gtk_widget_destroy(fc);
}

static void on_ob_clear(GtkButton *b, gpointer d)
{
    C.on = 0;
    ob_update();
}

static void on_save_plot(GtkButton *b, gpointer d)
{
    int pg = gtk_notebook_get_current_page(GTK_NOTEBOOK(C.nb));
    PmPlot *p = pg == 0 ? C.pcoma : pg == 1 ? C.ptail : C.pob;
    pm_plot_export_dialog(p, GTK_WINDOW(C.win), pg == 0 ? "coma.png" : pg == 1 ? "cola.png" : "estallidos.png");
}

/* ---------- construcción ---------- */

static GtkWidget *page_coma(void)
{
    GtkWidget *h = gtk_hbox_new(FALSE, 6);
    GtkWidget *l = gtk_vbox_new(FALSE, 4);
    GtkWidget *t = gtk_table_new(7, 2, FALSE);
    C.rmin = spin(0.5, 2000, 0.5, 1, 6, _("Radio interior del ajuste (px): fuera del seeing, 2 o 3 FWHM"));
    C.rmax = spin(1, 4000, 1, 0, 40, _("Radio exterior del ajuste (px), donde la coma todavía está clara sobre el cielo"));
    C.sky1 = spin(2, 5000, 1, 0, 120, NULL);
    C.sky2 = spin(3, 6000, 1, 0, 150, _("Anillo de cielo: bien afuera de la coma (una coma 1/ρ no termina nunca)"));
    C.skyman = gtk_check_button_new_with_label(_("Cielo a mano"));
    C.skyval = spin(-1e6, 1e7, 1, 1, 0, _("Cielo por píxel (ADU)"));
    row(t, 0, _("Ajuste desde (px)"), C.rmin);
    row(t, 1, _("hasta (px)"), C.rmax);
    row(t, 2, _("Cielo desde (px)"), C.sky1);
    row(t, 3, _("hasta (px)"), C.sky2);
    row(t, 4, _("Cielo (ADU)"), C.skyval);
    gtk_table_attach(GTK_TABLE(t), C.skyman, 0, 2, 5, 6, GTK_FILL, 0, 4, 1);
    C.skyfree = gtk_check_button_new_with_label(_("Ajustar también un resto de cielo"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(C.skyfree), TRUE);
    gtk_widget_set_tooltip_text(C.skyfree, _("Brillo = A ρ^k + c: corrige el cielo del anillo, que suele quedar dentro de la coma y empina la pendiente"));
    gtk_table_attach(GTK_TABLE(t), C.skyfree, 0, 2, 6, 7, GTK_FILL, 0, 4, 1);
    gtk_box_pack_start(GTK_BOX(l), t, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(l), button(_("Medir el perfil"), NULL, G_CALLBACK(on_coma)), FALSE, FALSE, 0);
    C.coma_lbl = wlabel(300);
    gtk_box_pack_start(GTK_BOX(l), C.coma_lbl, FALSE, FALSE, 0);
    /* polvo */
    GtkWidget *q = gtk_table_new(6, 2, FALSE);
    C.afrho = gtk_entry_new();
    C.rau = gtk_entry_new();
    C.gsize = spin(0.05, 1000, 0.1, 2, 0.5, _("Radio de los granos (µm)"));
    C.gdens = spin(100, 5000, 50, 0, 1000, _("Densidad de los granos (kg/m³)"));
    C.galb = spin(0.01, 0.5, 0.01, 3, 0.04, _("Albedo geométrico de los granos"));
    C.gvel = gtk_entry_new();
    gtk_widget_set_tooltip_text(C.gvel, _("Velocidad de los granos (m/s); vacío: 465 r^−0.5 m/s"));
    row(q, 0, _("Afρ (cm)"), C.afrho);
    row(q, 1, _("r (UA)"), C.rau);
    row(q, 2, _("Radio (µm)"), C.gsize);
    row(q, 3, _("Densidad"), C.gdens);
    row(q, 4, _("Albedo"), C.galb);
    row(q, 5, _("Velocidad (m/s)"), C.gvel);
    GtkWidget *qv = gtk_vbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(qv), q, FALSE, FALSE, 0);
    C.q_lbl = wlabel(300);
    gtk_box_pack_start(GTK_BOX(qv), C.q_lbl, FALSE, FALSE, 0);
    GtkWidget *fr = gtk_frame_new(_("Producción de polvo"));
    gtk_container_set_border_width(GTK_CONTAINER(qv), 4);
    gtk_container_add(GTK_CONTAINER(fr), qv);
    gtk_box_pack_start(GTK_BOX(l), fr, FALSE, FALSE, 4);
    if (!pm_experimental()) gtk_widget_set_no_show_all(fr, TRUE);   /* versión alfa: la producción de polvo sale de Afρ */
    GtkWidget *ws[] = { C.afrho, C.rau, C.gvel };
    for (int i = 0; i < 3; i++) g_signal_connect(ws[i], "changed", G_CALLBACK(update_q), NULL);
    GtkWidget *ss[] = { C.gsize, C.gdens, C.galb };
    for (int i = 0; i < 3; i++) g_signal_connect(ss[i], "value-changed", G_CALLBACK(update_q), NULL);
    gtk_box_pack_start(GTK_BOX(h), l, FALSE, FALSE, 0);
    C.pcoma = pm_plot_new(560, 460);
    C.pcoma->interactive = 1;
    gtk_box_pack_start(GTK_BOX(h), C.pcoma->area, TRUE, TRUE, 0);
    return h;
}

static GtkWidget *page_tail(void)
{
    GtkWidget *h = gtk_hbox_new(FALSE, 6);
    GtkWidget *l = gtk_vbox_new(FALSE, 4);
    GtkWidget *t = gtk_table_new(4, 2, FALSE);
    C.r1 = spin(1, 4000, 1, 0, 20, _("Radio interior del anillo (px): para chorros, cerca del núcleo; para la cola, más lejos"));
    C.r2 = spin(2, 5000, 1, 0, 60, NULL);
    C.nsec = spin(12, NSEC_MAX, 6, 0, 72, _("Sectores del anillo (72 = 5° cada uno)"));
    C.mv = gtk_entry_new();
    gtk_widget_set_tooltip_text(C.mv, _("Ángulo de posición de −v (en JPL Horizons, PsAMV, cantidad 27); vacío si no se sabe"));
    row(t, 0, _("Anillo desde (px)"), C.r1);
    row(t, 1, _("hasta (px)"), C.r2);
    row(t, 2, _("Sectores"), C.nsec);
    row(t, 3, _("−v (°)"), C.mv);
    gtk_box_pack_start(GTK_BOX(l), t, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(l), button(_("Medir en esta imagen"), NULL, G_CALLBACK(on_tail)), FALSE, FALSE, 0);
    GtkWidget *bh = gtk_hbox_new(TRUE, 3);
    gtk_box_pack_start(GTK_BOX(bh), button(_("En todas las abiertas"), _("El ángulo del máximo en cada imagen abierta con fecha, con el centro de brillo buscado cerca del de esta"), G_CALLBACK(on_jets_all)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Periodograma"), _("Periodograma del seno del ángulo: sirve si el chorro gira o si oscila"), G_CALLBACK(on_jets_period)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(l), bh, FALSE, FALSE, 0);
    C.tail_lbl = wlabel(300);
    gtk_box_pack_start(GTK_BOX(l), C.tail_lbl, FALSE, FALSE, 0);
    C.store = gtk_list_store_new(3, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    C.tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(C.store));
    const char *tit[3] = { _("Imagen"), "JD", _("Ángulo (°)") };
    for (int i = 0; i < 3; i++)
        gtk_tree_view_append_column(GTK_TREE_VIEW(C.tv), gtk_tree_view_column_new_with_attributes(tit[i], gtk_cell_renderer_text_new(), "text", i, NULL));
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sw), C.tv);
    gtk_box_pack_start(GTK_BOX(l), sw, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(h), l, FALSE, FALSE, 0);
    GtkWidget *pv = gtk_vpaned_new();
    C.ptail = pm_plot_new(560, 300);
    C.ptail->interactive = 1;
    C.pjet = pm_plot_new(560, 200);
    C.pjet->interactive = 1;
    gtk_paned_pack1(GTK_PANED(pv), C.ptail->area, TRUE, FALSE);
    gtk_paned_pack2(GTK_PANED(pv), C.pjet->area, TRUE, FALSE);
    gtk_box_pack_start(GTK_BOX(h), pv, TRUE, TRUE, 0);
    return h;
}

static GtkWidget *page_ob(void)
{
    GtkWidget *h = gtk_hbox_new(FALSE, 6);
    GtkWidget *l = gtk_vbox_new(FALSE, 4);
    GtkWidget *bh = gtk_hbox_new(TRUE, 3);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Agregar curvas…"), _("Las curvas .pmcurve del cometa en magnitudes de catálogo, de una o de muchas noches; conviene la misma apertura en km"), G_CALLBACK(on_ob_curves)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Vaciar"), NULL, G_CALLBACK(on_ob_clear)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(l), bh, FALSE, FALSE, 0);
    GtkWidget *t = gtk_table_new(3, 2, FALSE);
    C.win_d = spin(0.05, 365, 0.5, 2, 10, _("Días anteriores con los que se arma la base (mediana)"));
    C.dmin = spin(0.01, 5, 0.05, 2, 0.15, _("Aumento de brillo mínimo (mag)"));
    C.nsig = spin(1, 50, 0.5, 1, 4, _("Aumento mínimo en σ de la dispersión de la base"));
    row(t, 0, _("Base (días)"), C.win_d);
    row(t, 1, _("Mínimo (mag)"), C.dmin);
    row(t, 2, _("Mínimo (σ)"), C.nsig);
    gtk_box_pack_start(GTK_BOX(l), t, FALSE, FALSE, 0);
    GtkWidget *ss[] = { C.win_d, C.dmin, C.nsig };
    for (int i = 0; i < 3; i++) g_signal_connect(ss[i], "value-changed", G_CALLBACK(ob_update), NULL);
    C.ob_lbl = wlabel(300);
    gtk_box_pack_start(GTK_BOX(l), C.ob_lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), l, FALSE, FALSE, 0);
    C.pob = pm_plot_new(560, 460);
    C.pob->interactive = 1;
    C.pob->show_err = 1;
    gtk_box_pack_start(GTK_BOX(h), C.pob->area, TRUE, TRUE, 0);
    return h;
}

static void build(void)
{
    C.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(C.win), _("Cometa: coma, cola y estallidos — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(C.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(C.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(C.win), 1000, 640);
    g_signal_connect(C.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *v = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(v), 4);
    gtk_container_add(GTK_CONTAINER(C.win), v);
    GtkWidget *ch = gtk_hbox_new(FALSE, 4);
    C.cx = spin(-1e5, 1e5, 0.5, 1, 0, _("Centro x (convención FITS)"));
    C.cy = spin(-1e5, 1e5, 0.5, 1, 0, _("Centro y (convención FITS)"));
    gtk_box_pack_start(GTK_BOX(ch), gtk_label_new(_("Centro")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ch), C.cx, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ch), C.cy, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ch), button(_("Tomar el centro"), _("Centro de brillo cerca de la medición fijada (clic) o del cursor, en la imagen activa"), G_CALLBACK(on_take_center)), FALSE, FALSE, 0);
    C.cinfo = gtk_label_new("");
    gtk_box_pack_start(GTK_BOX(ch), C.cinfo, FALSE, FALSE, 6);
    gtk_box_pack_end(GTK_BOX(ch), button(_("Guardar el gráfico…"), NULL, G_CALLBACK(on_save_plot)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), ch, FALSE, FALSE, 0);
    C.nb = gtk_notebook_new();
    gtk_notebook_append_page(GTK_NOTEBOOK(C.nb), page_coma(), gtk_label_new(_("Coma y polvo")));
    gtk_notebook_append_page(GTK_NOTEBOOK(C.nb), page_tail(), gtk_label_new(_("Cola y chorros")));
    gtk_notebook_append_page(GTK_NOTEBOOK(C.nb), page_ob(), gtk_label_new(_("Estallidos")));
    gtk_box_pack_start(GTK_BOX(v), C.nb, TRUE, TRUE, 0);
    gtk_widget_show_all(v);
}

void pm_cometa_window(int page)
{
    int fresh = !C.win;
    if (fresh) build();
    if (fresh) on_take_center(NULL, NULL);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(C.nb), page);
    gtk_widget_show(C.win);
    gtk_window_present(GTK_WINDOW(C.win));
    update_q();
    ob_update();
}
