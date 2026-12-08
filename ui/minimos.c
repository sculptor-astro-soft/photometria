/* Photometria — ventana «Variables: mínimos y O−C»: tiempos de mínimo por
 * Kwee y van Woerden en las curvas .pmcurve de cada noche, mínimos de una
 * tabla (literatura), diagrama O−C con efeméride lineal o cuadrática, y
 * estimaciones físicas: temperatura por el color y distancia por relaciones
 * período-luminosidad.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "../core/minima.h"
#include "../core/diffphot.h"
#include "i18n.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAXCURVES 200

enum { M_USE, M_SRC, M_T, M_ERR, M_TYPE, M_EP, M_OC, M_IDX, M_COLS };

typedef struct {
    PmMinimum m;
    int curve;                /* índice de la curva, −1 si vino de una tabla */
    double half;              /* semiancho de la ventana usada (d) */
    int used;
} Min;

static struct {
    GtkWidget *win, *t0, *per, *sec, *half, *tv, *quad, *res, *nb, *msg;
    GtkWidget *pl_kind, *vmean, *feh, *ebv, *bv, *phys;
    GtkListStore *store;
    PmPlot *lc, *oc;
    PmCurve cv[MAXCURVES];
    int ncv, catalog;
    Min *mn;
    int n, cap;
    PmEphemFit f;
    int sel;
} V;

/* ---------- utilidades ---------- */

static double entry_num(GtkWidget *e)
{
    const char *s = gtk_entry_get_text(GTK_ENTRY(e));
    char *end, b[64];
    snprintf(b, sizeof b, "%s", s);
    g_strdelimit(b, ",", '.');
    double v = g_ascii_strtod(b, &end);
    return end == b ? NAN : v;
}

static void set_entry(GtkWidget *e, const char *fmt, double v)
{
    char b[64];
    if (isfinite(v)) snprintf(b, sizeof b, fmt, v); else b[0] = 0;
    gtk_entry_set_text(GTK_ENTRY(e), b);
}

static void set_msg(const char *t, int err)
{
    char *m = g_markup_printf_escaped(err ? "<span foreground='#c00000'>%s</span>" : "%s", t ? t : "");
    gtk_label_set_markup(GTK_LABEL(V.msg), m);
    g_free(m);
}

static void add_min(const PmMinimum *m, int curve, double half, int used)
{
    if (V.n == V.cap) { V.cap = V.cap ? 2 * V.cap : 64; V.mn = realloc(V.mn, sizeof *V.mn * (size_t)V.cap); }
    Min *x = &V.mn[V.n++];
    x->m = *m; x->curve = curve; x->half = half; x->used = used;
}

static int cmp_min(const void *a, const void *b)
{
    double x = ((const Min *)a)->m.T, y = ((const Min *)b)->m.T;
    return (x > y) - (x < y);
}

/* Efeméride de referencia: la escrita; sin T0, el primer mínimo. */
static int ref_ephem(double *T0, double *P)
{
    *P = entry_num(V.per);
    *T0 = entry_num(V.t0);
    if (!isfinite(*T0)) for (int i = 0; i < V.n; i++) if (V.mn[i].m.use && !V.mn[i].m.secondary) { *T0 = V.mn[i].m.T; break; }
    return isfinite(*T0) && *P > 0;
}

/* ---------- tabla y gráficos ---------- */

static void fill_store(void)
{
    double T0, P;
    int have = ref_ephem(&T0, &P);
    gtk_list_store_clear(V.store);
    for (int i = 0; i < V.n; i++) {
        const PmMinimum *m = &V.mn[i].m;
        char t[32], e[24], E[24], oc[24];
        snprintf(t, sizeof t, "%.5f", m->T);
        if (isfinite(m->err)) snprintf(e, sizeof e, "%.0f", m->err * 86400); else snprintf(e, sizeof e, "—");
        if (have) {
            double ep = pm_epoch(m->T, T0, P, m->secondary);
            snprintf(E, sizeof E, "%.1f", ep);
            snprintf(oc, sizeof oc, "%+.2f", pm_o_minus_c(m->T, ep, T0, P, 0) * 1440);
        } else { snprintf(E, sizeof E, "—"); snprintf(oc, sizeof oc, "—"); }
        GtkTreeIter it;
        gtk_list_store_append(V.store, &it);
        gtk_list_store_set(V.store, &it, M_USE, m->use, M_SRC, m->source, M_T, t, M_ERR, e, M_TYPE, m->secondary ? "s" : "p",
                           M_EP, E, M_OC, oc, M_IDX, i, -1);
    }
}

static void plot_curve(void)
{
    pm_plot_clear(V.lc);
    if (V.sel < 0 || V.sel >= V.n || V.mn[V.sel].curve < 0) {
        snprintf(V.lc->title, sizeof V.lc->title, "%s", _("Elegí un mínimo medido en una curva"));
        V.lc->cursor_x = NAN;
        pm_plot_redraw(V.lc);
        return;
    }
    const Min *x = &V.mn[V.sel];
    const PmCurve *c = &V.cv[x->curve];
    double t0 = floor(x->m.T * 10) / 10;   /* tiempo relativo para leer los decimales */
    double *tx = g_new(double, c->n + 1), *ty = g_new(double, c->n + 1), *wx = g_new(double, c->n + 1), *wy = g_new(double, c->n + 1);
    int k = 0, kw = 0;
    for (int i = 0; i < c->n; i++) {
        double tt = (c->hjd[i] - t0) * 24;
        if (fabs(c->hjd[i] - x->m.T) <= x->half) { wx[kw] = tt; wy[kw++] = c->y[i]; }
        else { tx[k] = tt; ty[k++] = c->y[i]; }
    }
    pm_plot_set(V.lc, 0, tx, ty, k, PM_PLOT_POINTS, 0.65, 0.65, 0.65, _("fuera de la ventana"));
    pm_plot_set(V.lc, 1, wx, wy, kw, PM_PLOT_POINTS, 0.1, 0.25, 0.75, _("usados por Kwee y van Woerden"));
    char xl[96];
    snprintf(xl, sizeof xl, _("horas desde HJD %.1f"), t0);
    pm_plot_labels(V.lc, xl, c->catalog ? _("magnitud") : _("Δm"));
    V.lc->yinvert = 1;
    V.lc->cursor_x = (x->m.T - t0) * 24;
    snprintf(V.lc->title, sizeof V.lc->title, _("%s · mínimo %s en HJD %.5f ± %.0f s"), c->night,
             x->m.secondary ? _("secundario") : _("primario"), x->m.T, isfinite(x->m.err) ? x->m.err * 86400 : 0);
    pm_plot_reset_zoom(V.lc);
    pm_plot_redraw(V.lc);
    g_free(tx); g_free(ty); g_free(wx); g_free(wy);
}

static void plot_oc(void)
{
    pm_plot_clear(V.oc);
    double T0, P;
    if (!ref_ephem(&T0, &P)) {
        snprintf(V.oc->title, sizeof V.oc->title, "%s", _("Falta la efeméride: T0 y período"));
        pm_plot_redraw(V.oc);
        return;
    }
    int n = V.n;
    double *x[4], *y[4], *e[2];
    int k[4] = { 0 };
    for (int s = 0; s < 4; s++) { x[s] = g_new(double, s == 3 ? 202 : n + 1); y[s] = g_new(double, s == 3 ? 202 : n + 1); }
    e[0] = g_new(double, n + 1); e[1] = g_new(double, n + 1);
    double emin = INFINITY, emax = -INFINITY;
    for (int i = 0; i < n; i++) {
        const PmMinimum *m = &V.mn[i].m;
        double E = pm_epoch(m->T, T0, P, m->secondary), oc = pm_o_minus_c(m->T, E, T0, P, 0) * 1440;
        int s = !m->use ? 2 : m->secondary ? 1 : 0;
        x[s][k[s]] = E; y[s][k[s]] = oc;
        if (s < 2) e[s][k[s]] = isfinite(m->err) ? m->err * 1440 : 0;
        k[s]++;
        if (m->use) { if (E < emin) emin = E; if (E > emax) emax = E; }
    }
    if (V.f.ok && isfinite(emin)) {
        double pad = 0.05 * (emax - emin + 1);
        for (int j = 0; j <= 200; j++) {
            double E = emin - pad + (emax - emin + 2 * pad) * j / 200.0;
            x[3][k[3]] = E;
            y[3][k[3]] = ((V.f.T0 + V.f.P * E + V.f.Q * E * E) - (T0 + P * E)) * 1440;
            k[3]++;
        }
    }
    pm_plot_set(V.oc, 0, x[3], y[3], k[3], PM_PLOT_LINE, 0.1, 0.55, 0.2, V.f.quadratic ? _("efeméride cuadrática") : _("efeméride lineal"));
    pm_plot_set(V.oc, 1, x[0], y[0], k[0], PM_PLOT_POINTS, 0.1, 0.25, 0.75, _("primarios"));
    pm_plot_set_err(V.oc, 1, e[0]);
    pm_plot_set(V.oc, 2, x[1], y[1], k[1], PM_PLOT_POINTS, 0.85, 0.35, 0.1, _("secundarios"));
    pm_plot_set_err(V.oc, 2, e[1]);
    pm_plot_set(V.oc, 3, x[2], y[2], k[2], PM_PLOT_CROSSES, 0.7, 0.7, 0.7, _("quitados"));
    V.oc->s[1].size = V.oc->s[2].size = 5;
    V.oc->show_err = 1;
    pm_plot_labels(V.oc, _("época E"), _("O − C (minutos)"));
    snprintf(V.oc->title, sizeof V.oc->title, _("O − C con T0 = %.5f, P = %.7f d"), T0, P);
    pm_plot_reset_zoom(V.oc);
    pm_plot_redraw(V.oc);
    for (int s = 0; s < 4; s++) { g_free(x[s]); g_free(y[s]); }
    g_free(e[0]); g_free(e[1]);
}

/* ---------- estimaciones físicas ---------- */

static void phys_update(void)
{
    if (!V.phys) return;
    GString *s = g_string_new(NULL);
    double bv = entry_num(V.bv), ebv = gtk_spin_button_get_value(GTK_SPIN_BUTTON(V.ebv));
    if (isfinite(bv)) {
        double bv0 = bv - ebv;
        g_string_append_printf(s, _("(B−V)₀ = %.2f  →  <b>Teff ≈ %.0f K</b>\n"), bv0, pm_teff_bv(bv0));
    }
    double P = V.f.ok ? V.f.P : entry_num(V.per);
    PmPLKind k = (PmPLKind)gtk_combo_box_get_active(GTK_COMBO_BOX(V.pl_kind));
    double feh = gtk_spin_button_get_value(GTK_SPIN_BUTTON(V.feh)), v = entry_num(V.vmean);
    if ((int)k >= 0 && k < PM_PL_N) {
        double mv = pm_pl_mv(k, P, feh);
        if (isfinite(mv)) {
            g_string_append_printf(s, _("<b>M_V ≈ %.2f</b> (%s"), mv, pm_pl_name(k));
            if (k != PM_PL_RRLYR) g_string_append_printf(s, _(", P = %.5f d"), P);
            g_string_append(s, ")");
            if (isfinite(v)) {
                double d = pm_distance_pc(v, mv, ebv);
                g_string_append_printf(s, _("\n⟨V⟩ = %.2f, A_V = %.2f  →  <b>d ≈ %.0f pc</b> (%.0f años luz)"), v, 3.1 * ebv, d, d * 3.2616);
            } else g_string_append(s, _("\nCon la magnitud media en V da la distancia."));
        } else g_string_append(s, _("Falta el período para la relación período-luminosidad."));
    }
    gtk_label_set_markup(GTK_LABEL(V.phys), s->str);
    g_string_free(s, TRUE);
}

/* ---------- ajuste ---------- */

static void refit(void)
{
    double T0, P;
    char msg[256] = "";
    GString *s = g_string_new(NULL);
    memset(&V.f, 0, sizeof V.f);
    if (!V.n) g_string_append(s, _("Agregá las curvas de cada noche (.pmcurve) o una tabla de mínimos."));
    else if (!ref_ephem(&T0, &P)) g_string_append(s, _("Escribí el período (y T0 si lo sabés) para calcular el O − C."));
    else {
        PmMinimum *tmp = g_new(PmMinimum, V.n + 1);
        for (int i = 0; i < V.n; i++) tmp[i] = V.mn[i].m;
        int q = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(V.quad));
        if (pm_ephem_fit(tmp, V.n, T0, P, q, &V.f, msg, sizeof msg) == 0) {
            g_string_append_printf(s, _("<b>Efeméride %s</b> con %d mínimos:\n"), q ? _("cuadrática") : _("lineal"), V.f.n);
            g_string_append_printf(s, "  T0 = %.5f ± %.5f\n  P  = %.8f ± %.8f d\n", V.f.T0, V.f.eT0, V.f.P, V.f.eP);
            if (q) g_string_append_printf(s, _("  Q  = %.3e ± %.1e d\n  dP/dt = %.3g ± %.1g s/año\n"), V.f.Q, V.f.eQ,
                                          V.f.dPdt * 86400, 2 * V.f.eQ / V.f.P * 365.25 * 86400);
            g_string_append_printf(s, _("Residuo rms %.1f s."), V.f.rms * 86400);
        } else g_string_append_printf(s, "<span foreground='#a05000'>%s</span>", msg);
        g_free(tmp);
    }
    gtk_label_set_markup(GTK_LABEL(V.res), s->str);
    g_string_free(s, TRUE);
    fill_store();
    plot_oc();
    plot_curve();
    phys_update();
}

static void on_change(void) { refit(); }

/* ---------- medir ---------- */

static void measure_curve(int ci, double T0, double P, int have, int sec, double half_user)
{
    const PmCurve *c = &V.cv[ci];
    double tmin = INFINITY, tmax = -INFINITY;
    for (int i = 0; i < c->n; i++) { if (c->hjd[i] < tmin) tmin = c->hjd[i]; if (c->hjd[i] > tmax) tmax = c->hjd[i]; }
    double seeds[64];
    int sty[64], ns = 0;
    if (have) {
        for (int s2 = 0; s2 <= sec; s2++) {
            double off = s2 ? 0.5 : 0;
            for (double E = ceil((tmin - T0) / P - off) + off; ns < 64; E += 1) {
                double tp = T0 + E * P;
                if (tp > tmax) break;
                seeds[ns] = tp; sty[ns++] = s2;
            }
        }
    }
    double *tt = g_new(double, c->n + 1), *mm = g_new(double, c->n + 1);
    if (!have) {
        double tc, half = half_user, T, e;
        int comp, used;
        if (pm_find_minimum(c->hjd, c->y, c->n, &tc, &half, &comp) == 0 && comp &&
            pm_kvw(c->hjd, c->y, c->n, tc, half, &T, &e, &used) == 0) {
            PmMinimum m = { T, e, 0, 1, "" };
            snprintf(m.source, sizeof m.source, "%s", c->night);
            add_min(&m, ci, half, used);
        }
    }
    for (int s = 0; s < ns; s++) {
        double half = half_user > 0 ? half_user : 0.08 * P;
        int k = 0;
        for (int i = 0; i < c->n; i++) if (fabs(c->hjd[i] - seeds[s]) <= 1.5 * half) { tt[k] = c->hjd[i]; mm[k++] = c->y[i]; }
        double tc, h2 = half, T, e;
        int comp, used;
        if (k < 8 || pm_find_minimum(tt, mm, k, &tc, &h2, &comp) || !comp) continue;
        if (pm_kvw(c->hjd, c->y, c->n, tc, half, &T, &e, &used)) continue;
        /* Con la ventana a los dos lados del mínimo. */
        int left = 0, right = 0;
        for (int i = 0; i < c->n; i++) { if (c->hjd[i] < T - 0.6 * half) left = 1; if (c->hjd[i] > T + 0.6 * half) right = 1; }
        if (!left || !right) continue;
        PmMinimum m = { T, e, sty[s], 1, "" };
        snprintf(m.source, sizeof m.source, "%s", c->night);
        add_min(&m, ci, half, used);
    }
    g_free(tt); g_free(mm);
}

static void on_measure(GtkButton *b, gpointer d)
{
    /* Se vuelven a medir las curvas; los mínimos de tablas se quedan. */
    int k = 0;
    for (int i = 0; i < V.n; i++) if (V.mn[i].curve < 0) V.mn[k++] = V.mn[i];
    V.n = k;
    double T0, P = entry_num(V.per);
    T0 = entry_num(V.t0);
    int have = isfinite(T0) && P > 0;
    int sec = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(V.sec));
    double half = gtk_spin_button_get_value(GTK_SPIN_BUTTON(V.half)) / 24;
    int before = V.n;
    for (int c = 0; c < V.ncv; c++) measure_curve(c, T0, P, have, sec, half);
    qsort(V.mn, (size_t)V.n, sizeof *V.mn, cmp_min);
    char m[200];
    snprintf(m, sizeof m, _("%d mínimos medidos en %d curvas."), V.n - before, V.ncv);
    set_msg(V.ncv ? m : _("No hay curvas cargadas."), !V.ncv || V.n == before);
    V.sel = -1;
    for (int i = 0; i < V.n; i++) if (V.mn[i].curve >= 0) { V.sel = i; break; }
    refit();
}

/* ---------- edición ---------- */

static int row_index(const gchar *path)
{
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(V.store), &it, path)) return -1;
    int i;
    gtk_tree_model_get(GTK_TREE_MODEL(V.store), &it, M_IDX, &i, -1);
    return i >= 0 && i < V.n ? i : -1;
}

static void on_toggle(GtkCellRendererToggle *r, gchar *path, gpointer d)
{
    int i = row_index(path);
    if (i >= 0) { V.mn[i].m.use = !V.mn[i].m.use; refit(); }
}

static void on_type_edit(GtkCellRendererText *r, gchar *path, gchar *txt, gpointer d)
{
    int i = row_index(path);
    if (i < 0) return;
    V.mn[i].m.secondary = txt[0] == 's' || txt[0] == 'S';
    refit();
}

static void on_sel(GtkTreeSelection *s, gpointer d)
{
    GtkTreeModel *m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(s, &m, &it)) return;
    int i;
    gtk_tree_model_get(m, &it, M_IDX, &i, -1);
    V.sel = i;
    plot_curve();
}

static void on_use_fit(GtkButton *b, gpointer d)
{
    if (!V.f.ok) return;
    set_entry(V.t0, "%.6f", V.f.T0);
    set_entry(V.per, "%.9f", V.f.P);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(V.quad), FALSE);
    refit();
}

/* ---------- archivos ---------- */

static GtkWidget *chooser(const char *title, GtkFileChooserAction act)
{
    return gtk_file_chooser_dialog_new(title, GTK_WINDOW(V.win), act, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                       act == GTK_FILE_CHOOSER_ACTION_SAVE ? GTK_STOCK_SAVE : GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
}

static void mean_v(void)
{
    if (!V.catalog || isfinite(entry_num(V.vmean))) return;
    double s = 0;
    long k = 0;
    for (int c = 0; c < V.ncv; c++) for (int i = 0; i < V.cv[c].n; i++) if (isfinite(V.cv[c].y[i])) { s += V.cv[c].y[i]; k++; }
    if (k) set_entry(V.vmean, "%.2f", s / k);
}

static void load_curves(GSList *l)
{
    GString *err = g_string_new(NULL);
    for (GSList *x = l; x; x = x->next) {
        if (V.ncv == MAXCURVES) break;
        char msg[400];
        if (pm_curve_load(x->data, NULL, &V.cv[V.ncv], msg, sizeof msg)) { g_string_append_printf(err, "%s\n", msg); continue; }
        if (V.cv[V.ncv].catalog) V.catalog = 1;
        V.ncv++;
    }
    set_msg(err->len ? err->str : NULL, err->len > 0);
    g_string_free(err, TRUE);
    mean_v();
}

static void on_add_curves(GtkButton *b, gpointer d)
{
    GtkWidget *fc = chooser(_("Curvas de cada noche"), GTK_FILE_CHOOSER_ACTION_OPEN);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(fc), TRUE);
    GtkFileFilter *f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("Curvas de luz (*.pmcurve)"));
    gtk_file_filter_add_pattern(f, "*.pmcurve");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        GSList *l = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(fc));
        gtk_widget_destroy(fc);
        load_curves(l);
        g_slist_free_full(l, g_free);
        on_measure(NULL, NULL);
        return;
    }
    gtk_widget_destroy(fc);
}

static void on_add_table(GtkButton *b, gpointer d)
{
    GtkWidget *fc = chooser(_("Tabla de mínimos"), GTK_FILE_CHOOSER_ACTION_OPEN);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc)), msg[400];
        PmMinimum *v = NULL;
        int n = pm_minima_load(p, &v, msg, sizeof msg);
        if (n < 0) set_msg(msg, 1);
        for (int i = 0; i < n; i++) add_min(&v[i], -1, 0, 0);
        qsort(V.mn, (size_t)V.n, sizeof *V.mn, cmp_min);
        free(v);
        g_free(p);
        refit();
    }
    gtk_widget_destroy(fc);
}

static void on_clear(GtkButton *b, gpointer d)
{
    for (int c = 0; c < V.ncv; c++) pm_curve_free(&V.cv[c]);
    V.ncv = V.n = V.catalog = 0;
    V.sel = -1;
    set_msg(NULL, 0);
    refit();
}

static void on_save(GtkButton *b, gpointer d)
{
    GtkWidget *fc = chooser(_("Guardar los mínimos"), GTK_FILE_CHOOSER_ACTION_SAVE);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "minimos.csv");
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        FILE *o = fopen(p, "w");
        double T0, P;
        int have = ref_ephem(&T0, &P);
        if (o) {
            if (V.f.ok) fprintf(o, "# Photometria: T0 = %.6f +- %.6f, P = %.9f +- %.9f d, Q = %.4e +- %.1e d (Kwee y van Woerden 1956)\n",
                                V.f.T0, V.f.eT0, V.f.P, V.f.eP, V.f.Q, V.f.eQ);
            fprintf(o, "hjd,error_d,tipo,epoca,o_menos_c_d,usado,origen\n");
            for (int i = 0; i < V.n; i++) {
                const PmMinimum *m = &V.mn[i].m;
                double E = have ? pm_epoch(m->T, T0, P, m->secondary) : NAN;
                fprintf(o, "%.6f,%.6f,%s,%.1f,%.6f,%d,%s\n", m->T, m->err, m->secondary ? "s" : "p", E,
                        have ? pm_o_minus_c(m->T, E, T0, P, 0) : NAN, m->use, m->source);
            }
            fclose(o);
            pm_status(1, _("Tabla guardada en %s"), p);
        } else pm_status(0, _("no se pudo escribir «%s»"), p);
        g_free(p);
    }
    gtk_widget_destroy(fc);
}

static void on_plot_save(GtkButton *b, gpointer d)
{
    int pg = gtk_notebook_get_current_page(GTK_NOTEBOOK(V.nb));
    pm_plot_export_dialog(pg == 0 ? V.oc : V.lc, GTK_WINDOW(V.win), pg == 0 ? "o_menos_c.png" : "minimo.png");
}

/* ---------- construcción ---------- */

static GtkWidget *button(const char *t, const char *tip, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label(t);
    if (tip) gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, NULL);
    return b;
}

static GtkWidget *frame(const char *t, GtkWidget *child)
{
    GtkWidget *f = gtk_frame_new(t);
    gtk_container_set_border_width(GTK_CONTAINER(child), 4);
    gtk_container_add(GTK_CONTAINER(f), child);
    return f;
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

static void attach(GtkWidget *t, const char *lab, GtkWidget *w, int row, const char *tip)
{
    GtkWidget *l = gtk_label_new(lab);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, (guint)row, (guint)row + 1, GTK_FILL, 0, 4, 1);
    gtk_table_attach(GTK_TABLE(t), w, 1, 2, (guint)row, (guint)row + 1, GTK_FILL | GTK_EXPAND, 0, 0, 1);
    if (tip) gtk_widget_set_tooltip_text(w, tip);
}

static void col(const char *title, int c, const char *tip)
{
    GtkCellRenderer *r = gtk_cell_renderer_text_new();
    if (c != M_SRC) g_object_set(r, "xalign", 1.0, NULL);
    if (c == M_TYPE) {
        g_object_set(r, "editable", TRUE, NULL);
        g_signal_connect(r, "edited", G_CALLBACK(on_type_edit), NULL);
    }
    GtkTreeViewColumn *cl = gtk_tree_view_column_new_with_attributes(title, r, "text", c, NULL);
    if (tip) {
        GtkWidget *l = gtk_label_new(title);
        gtk_widget_set_tooltip_text(l, tip);
        gtk_widget_show(l);
        gtk_tree_view_column_set_widget(cl, l);
    }
    gtk_tree_view_append_column(GTK_TREE_VIEW(V.tv), cl);
}

static void build(void)
{
    V.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(V.win), _("Variables: mínimos y O−C — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(V.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(V.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(V.win), 1180, 780);
    g_signal_connect(V.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *hp = gtk_hpaned_new();
    gtk_container_add(GTK_CONTAINER(V.win), hp);
    GtkWidget *lv = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(lv), 4);

    /* datos y efeméride */
    GtkWidget *bh = gtk_hbox_new(TRUE, 3);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Agregar curvas…"), _("Las curvas .pmcurve de la Fotometría diferencial, una o varias por noche; tiempos en HJD"), G_CALLBACK(on_add_curves)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Tabla de mínimos…"), _("Mínimos publicados (por ejemplo de la base O−C de BRNO o de la literatura): columnas HJD, error y p o s"), G_CALLBACK(on_add_table)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Vaciar"), NULL, G_CALLBACK(on_clear)), TRUE, TRUE, 0);
    GtkWidget *dv = gtk_vbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(dv), bh, FALSE, FALSE, 0);
    GtkWidget *et = gtk_table_new(4, 2, FALSE);
    V.t0 = gtk_entry_new();
    V.per = gtk_entry_new();
    attach(et, _("T0 (HJD)"), V.t0, 0, _("Época de un mínimo primario; vacío: el primer mínimo medido"));
    attach(et, _("Período (d)"), V.per, 1, _("Período de la efeméride; con T0 y período se buscan todos los mínimos de cada noche"));
    V.half = gtk_spin_button_new_with_range(0, 24, 0.05);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(V.half), 2);
    attach(et, _("Semiancho (h)"), V.half, 2, _("Mitad de la ventana alrededor del mínimo. 0: sola (0.08 del período con efeméride; si no, hasta la mitad de la profundidad)"));
    V.sec = gtk_check_button_new_with_label(_("Buscar también los secundarios (fase 0.5)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(V.sec), TRUE);
    gtk_table_attach(GTK_TABLE(et), V.sec, 0, 2, 3, 4, GTK_FILL, 0, 4, 1);
    gtk_box_pack_start(GTK_BOX(dv), et, FALSE, FALSE, 0);
    GtkWidget *mb = button(_("Medir los mínimos"), _("Kwee y van Woerden (1956) en cada curva"), G_CALLBACK(on_measure));
    gtk_box_pack_start(GTK_BOX(dv), mb, FALSE, FALSE, 0);
    V.msg = wlabel(430);
    gtk_box_pack_start(GTK_BOX(dv), V.msg, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lv), frame(_("Datos y efeméride"), dv), FALSE, FALSE, 0);
    g_signal_connect(V.t0, "changed", G_CALLBACK(on_change), NULL);
    g_signal_connect(V.per, "changed", G_CALLBACK(on_change), NULL);

    /* tabla de mínimos */
    V.store = gtk_list_store_new(M_COLS, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                 G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    V.tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(V.store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(V.tv), TRUE);
    GtkCellRenderer *tg = gtk_cell_renderer_toggle_new();
    g_signal_connect(tg, "toggled", G_CALLBACK(on_toggle), NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(V.tv), gtk_tree_view_column_new_with_attributes(_("Usar"), tg, "active", M_USE, NULL));
    col(_("Origen"), M_SRC, NULL);
    col(_("HJD"), M_T, NULL);
    col(_("± s"), M_ERR, _("Error de Kwee y van Woerden, en segundos"));
    col(_("Tipo"), M_TYPE, _("p: primario, s: secundario (se puede cambiar)"));
    col("E", M_EP, _("Época"));
    col(_("O−C (min)"), M_OC, NULL);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(V.tv)), "changed", G_CALLBACK(on_sel), NULL);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sw), V.tv);
    gtk_widget_set_size_request(sw, -1, 200);
    gtk_box_pack_start(GTK_BOX(lv), sw, TRUE, TRUE, 0);

    /* ajuste */
    GtkWidget *fv = gtk_vbox_new(FALSE, 3);
    V.quad = gtk_check_button_new_with_label(_("Efeméride cuadrática (período que cambia)"));
    g_signal_connect(V.quad, "toggled", G_CALLBACK(on_change), NULL);
    gtk_box_pack_start(GTK_BOX(fv), V.quad, FALSE, FALSE, 0);
    V.res = wlabel(430);
    gtk_box_pack_start(GTK_BOX(fv), V.res, FALSE, FALSE, 0);
    GtkWidget *fh = gtk_hbox_new(TRUE, 3);
    gtk_box_pack_start(GTK_BOX(fh), button(_("Usar la nueva efeméride"), _("Pasa T0 y P ajustados a la efeméride de referencia"), G_CALLBACK(on_use_fit)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(fh), button(_("Guardar los mínimos…"), NULL, G_CALLBACK(on_save)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(fv), fh, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lv), frame(_("Efeméride"), fv), FALSE, FALSE, 0);

    /* estimaciones físicas */
    GtkWidget *pt = gtk_table_new(5, 2, FALSE);
    V.pl_kind = gtk_combo_box_new_text();
    for (int k = 0; k < PM_PL_N; k++) gtk_combo_box_append_text(GTK_COMBO_BOX(V.pl_kind), pm_pl_name(k));
    gtk_combo_box_set_active(GTK_COMBO_BOX(V.pl_kind), 1);
    attach(pt, _("Tipo"), V.pl_kind, 0, _("Relación período-luminosidad: Cefeidas de Benedict et al. (2007), RR Lyrae de Catelan y Cortés (2008), δ Scuti de McNamara et al. (2004)"));
    V.vmean = gtk_entry_new();
    attach(pt, _("⟨V⟩"), V.vmean, 1, _("Magnitud media en V (con curvas calibradas se toma el promedio)"));
    V.feh = gtk_spin_button_new_with_range(-3, 0.5, 0.05);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(V.feh), 2);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(V.feh), -1.5);
    attach(pt, "[Fe/H]", V.feh, 2, _("Metalicidad (RR Lyrae y δ Scuti)"));
    V.ebv = gtk_spin_button_new_with_range(0, 3, 0.01);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(V.ebv), 2);
    attach(pt, "E(B−V)", V.ebv, 3, _("Enrojecimiento; A_V = 3.1 E(B−V)"));
    V.bv = gtk_entry_new();
    attach(pt, "B−V", V.bv, 4, _("Color observado, para la temperatura (Ballesteros 2012)"));
    GtkWidget *pv = gtk_vbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(pv), pt, FALSE, FALSE, 0);
    V.phys = wlabel(430);
    gtk_box_pack_start(GTK_BOX(pv), V.phys, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lv), frame(_("Estimaciones físicas"), pv), FALSE, FALSE, 0);
    g_signal_connect(V.pl_kind, "changed", G_CALLBACK(phys_update), NULL);
    g_signal_connect(V.vmean, "changed", G_CALLBACK(phys_update), NULL);
    g_signal_connect(V.feh, "value-changed", G_CALLBACK(phys_update), NULL);
    g_signal_connect(V.ebv, "value-changed", G_CALLBACK(phys_update), NULL);
    g_signal_connect(V.bv, "changed", G_CALLBACK(phys_update), NULL);

    GtkWidget *lsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(lsw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(lsw), lv);
    gtk_widget_set_size_request(lsw, 470, -1);
    gtk_paned_pack1(GTK_PANED(hp), lsw, FALSE, FALSE);

    /* gráficos */
    GtkWidget *rv = gtk_vbox_new(FALSE, 3);
    V.nb = gtk_notebook_new();
    V.oc = pm_plot_new(640, 560);
    V.oc->interactive = 1;
    gtk_notebook_append_page(GTK_NOTEBOOK(V.nb), V.oc->area, gtk_label_new(_("O − C")));
    V.lc = pm_plot_new(640, 560);
    V.lc->interactive = 1;
    gtk_notebook_append_page(GTK_NOTEBOOK(V.nb), V.lc->area, gtk_label_new(_("Mínimo elegido")));
    gtk_box_pack_start(GTK_BOX(rv), V.nb, TRUE, TRUE, 0);
    GtkWidget *sh = gtk_hbox_new(FALSE, 3);
    gtk_box_pack_end(GTK_BOX(sh), button(_("Guardar el gráfico…"), NULL, G_CALLBACK(on_plot_save)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rv), sh, FALSE, FALSE, 0);
    gtk_paned_pack2(GTK_PANED(hp), rv, TRUE, FALSE);
    gtk_widget_show_all(hp);
    V.sel = -1;
}

void pm_minimos_window(void)
{
    if (!V.win) build();
    gtk_widget_show(V.win);
    gtk_window_present(GTK_WINDOW(V.win));
    refit();
}
