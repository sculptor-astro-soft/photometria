/* Photometria — ventana «Curva de fase de asteroides»: una magnitud por noche
 * (desde las curvas .pmcurve guardadas en Fotometría diferencial o desde una
 * tabla), magnitud reducida m − 5 log(rΔ) y ajuste H, G / H, G12* / H, G1, G2
 * con intervalos del 95 %.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "../core/phase.h"
#include "../core/diffphot.h"
#include "../core/period.h"
#include "i18n.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { C_USE, C_NIGHT, C_R, C_D, C_A, C_M, C_E, C_N, C_RANGE, C_H, C_RES, C_IDX, C_COLS };

static struct {
    GtkWidget *win, *tv, *model, *weight, *res;
    GtkListStore *store;
    PmPlot *pl;
    PmPhaseNight *nt;
    int n, cap;
    int diff;                 /* alguna noche viene en magnitudes diferenciales */
    PmPhaseFit f;
    /* Puntos de cada noche (solo las que vinieron de una curva). */
    struct { double *jd, *m, *e; int n; } *pt;
    GtkWidget *type, *albedo, *vr, *amp, *amp_alpha, *size_lbl, *per_lbl;
    double P;                 /* período elegido (días), NaN si no */
} F;

static void add_night_pts(const PmPhaseNight *p, const double *jd, const double *m, const double *e, int n)
{
    if (F.n == F.cap) {
        F.cap = F.cap ? 2 * F.cap : 32;
        F.nt = realloc(F.nt, sizeof *F.nt * (size_t)F.cap);
        F.pt = realloc(F.pt, sizeof *F.pt * (size_t)F.cap);
    }
    F.nt[F.n] = *p;
    F.pt[F.n].n = jd ? n : 0;
    F.pt[F.n].jd = jd ? g_memdup(jd, sizeof(double) * (guint)n) : NULL;
    F.pt[F.n].m = jd ? g_memdup(m, sizeof(double) * (guint)n) : NULL;
    F.pt[F.n].e = jd ? g_memdup(e, sizeof(double) * (guint)n) : NULL;
    F.n++;
}

static void add_night(const PmPhaseNight *p) { add_night_pts(p, NULL, NULL, NULL, 0); }

static void free_pts(int i)
{
    g_free(F.pt[i].jd); g_free(F.pt[i].m); g_free(F.pt[i].e);
    F.pt[i].jd = F.pt[i].m = F.pt[i].e = NULL;
    F.pt[i].n = 0;
}

static void fmt(char *o, size_t n, const char *f, double v)
{
    if (isfinite(v)) snprintf(o, n, f, v); else snprintf(o, n, "—");
}

static void fill_store(void)
{
    gtk_list_store_clear(F.store);
    for (int i = 0; i < F.n; i++) {
        const PmPhaseNight *p = &F.nt[i];
        char r[16], d[16], a[16], m[16], e[16], rg[16], h[16], rs[16], nn[16];
        double hr = pm_reduced_mag(p->mag, p->r, p->delta);
        double res = F.f.ok && p->use ? hr - pm_phase_eval(F.f.model, F.f.p, p->alpha) : NAN;
        fmt(r, sizeof r, "%.4f", p->r); fmt(d, sizeof d, "%.4f", p->delta); fmt(a, sizeof a, "%.2f", p->alpha);
        fmt(m, sizeof m, "%.3f", p->mag); fmt(e, sizeof e, "%.3f", p->err); fmt(rg, sizeof rg, "%.2f", p->range);
        fmt(h, sizeof h, "%.3f", hr); fmt(rs, sizeof rs, "%+.3f", res);
        if (p->n > 0) snprintf(nn, sizeof nn, "%d", p->n); else snprintf(nn, sizeof nn, "—");
        GtkTreeIter it;
        gtk_list_store_append(F.store, &it);
        gtk_list_store_set(F.store, &it, C_USE, p->use, C_NIGHT, p->night, C_R, r, C_D, d, C_A, a, C_M, m, C_E, e,
                           C_N, nn, C_RANGE, rg, C_H, h, C_RES, rs, C_IDX, i, -1);
    }
}

static void plot(void)
{
    pm_plot_clear(F.pl);
    double *px = g_new(double, F.n + 1), *py = g_new(double, F.n + 1), *pe = g_new(double, F.n + 1);
    double *ux = g_new(double, F.n + 1), *uy = g_new(double, F.n + 1), cx[201], cy[201];
    int k = 0, ku = 0;
    double amax = 0;
    for (int i = 0; i < F.n; i++) {
        const PmPhaseNight *p = &F.nt[i];
        double h = pm_reduced_mag(p->mag, p->r, p->delta);
        if (!isfinite(h) || !isfinite(p->alpha)) continue;
        if (p->alpha > amax) amax = p->alpha;
        if (p->use) { px[k] = p->alpha; py[k] = h; pe[k] = isfinite(p->err) ? p->err : 0; k++; }
        else { ux[ku] = p->alpha; uy[ku] = h; ku++; }
    }
    int nc = 0;
    if (F.f.ok) {
        double top = fmax(amax * 1.15, amax + 2);
        for (int i = 0; i <= 200; i++) {
            double a = top * i / 200.0, y = pm_phase_eval(F.f.model, F.f.p, a);
            if (isfinite(y)) { cx[nc] = a; cy[nc] = y; nc++; }
        }
    }
    char lab[96];
    snprintf(lab, sizeof lab, _("ajuste %s"), pm_phase_model_name(F.f.model));
    pm_plot_set(F.pl, 0, cx, cy, nc, PM_PLOT_LINE, 0.1, 0.5, 0.2, lab);
    pm_plot_set(F.pl, 1, px, py, k, PM_PLOT_POINTS, 0.1, 0.2, 0.7, _("noches usadas"));
    pm_plot_set_err(F.pl, 1, pe);
    F.pl->s[1].size = 5;
    pm_plot_set(F.pl, 2, ux, uy, ku, PM_PLOT_CROSSES, 0.75, 0.75, 0.75, _("noches quitadas"));
    pm_plot_labels(F.pl, _("ángulo de fase α (°)"), _("magnitud reducida m − 5 log(rΔ)"));
    F.pl->show_err = 1;
    F.pl->yinvert = 1;
    F.pl->xmin = 0;
    if (F.f.ok) {
        GString *s = g_string_new(NULL);
        for (int j = 0; j < F.f.np; j++)
            g_string_append_printf(s, "%s%s = %.3f", j ? "   " : "", pm_phase_param_name(F.f.model, j), F.f.p[j]);
        snprintf(F.pl->note, sizeof F.pl->note, "%s", s->str);
        g_string_free(s, TRUE);
    } else F.pl->note[0] = 0;
    pm_plot_reset_zoom(F.pl);
    pm_plot_redraw(F.pl);
    g_free(px); g_free(py); g_free(pe); g_free(ux); g_free(uy);
}

static void size_update(void);
static GtkWidget *chooser(const char *title, GtkFileChooserAction act);

static void refit(void)
{
    double *a = g_new(double, F.n + 1), *h = g_new(double, F.n + 1), *e = g_new(double, F.n + 1);
    int k = 0;
    for (int i = 0; i < F.n; i++) {
        const PmPhaseNight *p = &F.nt[i];
        if (!p->use) continue;
        a[k] = p->alpha; h[k] = pm_reduced_mag(p->mag, p->r, p->delta); e[k] = p->err; k++;
    }
    PmPhaseModel m = (PmPhaseModel)gtk_combo_box_get_active(GTK_COMBO_BOX(F.model));
    if ((int)m < 0) m = PM_PHASE_HG;
    char msg[256] = "";
    int w = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(F.weight));
    GString *s = g_string_new(NULL);
    if (!F.n) g_string_append(s, _("Agregá las curvas de cada noche (.pmcurve) o abrí una tabla de noches."));
    else if (pm_phase_fit(m, a, h, e, k, w, &F.f, msg, sizeof msg) == 0) {
        g_string_append_printf(s, _("<b>%s</b> con %d noches, intervalos del 95 %%:\n"), pm_phase_model_name(m), F.f.n);
        for (int j = 0; j < F.f.np; j++)
            g_string_append_printf(s, "  <b>%s = %.3f</b>  [%.3f, %.3f]   (± %.3f)\n", pm_phase_param_name(m, j), F.f.p[j],
                                   F.f.lo[j], F.f.hi[j], F.f.se[j]);
        g_string_append_printf(s, _("Residuo rms %.3f mag."), F.f.rms);
        double amin = INFINITY, amax = 0;
        for (int i = 0; i < k; i++) { if (a[i] < amin) amin = a[i]; if (a[i] > amax) amax = a[i]; }
        g_string_append_printf(s, _(" Fases de %.1f° a %.1f°."), amin, amax);
        if ((m == PM_PHASE_HG12 && (F.f.p[1] < 0 || F.f.p[1] > 1)) || (m == PM_PHASE_HG1G2 && (F.f.p[1] < 0 || F.f.p[2] < 0 || F.f.p[1] + F.f.p[2] > 1)))
            g_string_append(s, _("\n<span foreground='#a05000'>La pendiente sale fuera del rango físico: las noches de fase chica pesan mucho o la rotación no se promedió bien.</span>"));
        if (m == PM_PHASE_HG1G2 && amax < 30)
            g_string_append(s, _("\n<span foreground='#a05000'>Con fases menores que 30° G1 y G2 quedan poco determinados; H, G12* es más estable.</span>"));
        if (amin > 3)
            g_string_append(s, _("\n<span foreground='#a05000'>Sin fases chicas el efecto de oposición no se ve y H sale incierto.</span>"));
        if (F.diff)
            g_string_append(s, _("\n<span foreground='#a05000'>Hay noches en magnitudes diferenciales: la pendiente vale si las comparaciones son las mismas, pero H no queda en una escala absoluta.</span>"));
    } else {
        g_string_append_printf(s, "<span foreground='#c00000'>%s</span>", msg);
        F.f.ok = 0;
    }
    gtk_label_set_markup(GTK_LABEL(F.res), s->str);
    g_string_free(s, TRUE);
    g_free(a); g_free(h); g_free(e);
    fill_store();
    plot();
    size_update();
}

static void on_change(void) { refit(); }

/* ---------- edición de la tabla ---------- */

static void on_toggle(GtkCellRendererToggle *r, gchar *path, gpointer d)
{
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(F.store), &it, path)) return;
    int i;
    gtk_tree_model_get(GTK_TREE_MODEL(F.store), &it, C_IDX, &i, -1);
    if (i >= 0 && i < F.n) F.nt[i].use = !F.nt[i].use;
    refit();
}

static void on_edit(GtkCellRendererText *r, gchar *path, gchar *txt, gpointer d)
{
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(F.store), &it, path)) return;
    int i, col = GPOINTER_TO_INT(d);
    gtk_tree_model_get(GTK_TREE_MODEL(F.store), &it, C_IDX, &i, -1);
    if (i < 0 || i >= F.n) return;
    PmPhaseNight *p = &F.nt[i];
    if (col == C_NIGHT) { snprintf(p->night, sizeof p->night, "%.15s", txt); fill_store(); return; }
    char *e;
    double v = g_ascii_strtod(g_strdelimit(txt, ",", '.'), &e);
    if (e == txt) v = NAN;
    switch (col) {
    case C_R: p->r = v; break;
    case C_D: p->delta = v; break;
    case C_A: p->alpha = v; break;
    case C_M: p->mag = v; break;
    case C_E: p->err = v; break;
    default: return;
    }
    refit();
}

/* ---------- archivos ---------- */

static GtkWidget *chooser(const char *title, GtkFileChooserAction act)
{
    return gtk_file_chooser_dialog_new(title, GTK_WINDOW(F.win), act, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                       act == GTK_FILE_CHOOSER_ACTION_SAVE ? GTK_STOCK_SAVE : GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
}

static void add_filter(GtkWidget *fc, const char *name, const char *pat)
{
    GtkFileFilter *f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, name);
    gtk_file_filter_add_pattern(f, pat);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
}

/* Orden por fecha de la noche (las tablas y las curvas pueden llegar en cualquier orden). */
static void sort_nights(void)
{
    for (int i = 1; i < F.n; i++)
        for (int j = i; j > 0 && strcmp(F.nt[j].night, F.nt[j - 1].night) < 0; j--) {
            PmPhaseNight t = F.nt[j]; F.nt[j] = F.nt[j - 1]; F.nt[j - 1] = t;
            __typeof__(*F.pt) u = F.pt[j]; F.pt[j] = F.pt[j - 1]; F.pt[j - 1] = u;
        }
}

static void on_add_curves(GtkButton *b, gpointer d)
{
    GtkWidget *fc = chooser(_("Curvas de cada noche"), GTK_FILE_CHOOSER_ACTION_OPEN);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(fc), TRUE);
    add_filter(fc, _("Curvas de luz (*.pmcurve)"), "*.pmcurve");
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        GSList *l = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(fc));
        GString *err = g_string_new(NULL);
        for (GSList *x = l; x; x = x->next) {
            PmCurve c;
            char msg[400];
            if (pm_curve_load(x->data, NULL, &c, msg, sizeof msg)) { g_string_append_printf(err, "%s\n", msg); continue; }
            PmPhaseNight p;
            memset(&p, 0, sizeof p);
            snprintf(p.night, sizeof p.night, "%s", c.night);
            pm_phase_night_from(c.y, c.e, c.n, &p);
            p.r = c.r; p.delta = c.delta; p.alpha = c.alpha;
            p.use = isfinite(p.alpha) && isfinite(p.r) && isfinite(p.delta);
            if (!c.catalog) F.diff = 1;
            add_night_pts(&p, c.jd, c.y, c.e, c.n);
            pm_curve_free(&c);
        }
        g_slist_free_full(l, g_free);
        sort_nights();
        if (err->len) pm_status(0, "%s", err->str);
        g_string_free(err, TRUE);
        refit();
    }
    gtk_widget_destroy(fc);
}

static void on_open(GtkButton *b, gpointer d)
{
    GtkWidget *fc = chooser(_("Tabla de noches"), GTK_FILE_CHOOSER_ACTION_OPEN);
    add_filter(fc, _("Tablas (*.csv, *.txt)"), "*.csv");
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc)), msg[400];
        PmPhaseNight *v = NULL;
        int n = pm_phase_load(p, &v, msg, sizeof msg);
        if (n < 0) pm_status(0, "%s", msg);
        for (int i = 0; i < n; i++) add_night(&v[i]);
        free(v);
        g_free(p);
        refit();
    }
    gtk_widget_destroy(fc);
}

static void on_save(GtkButton *b, gpointer d)
{
    GtkWidget *fc = chooser(_("Guardar la tabla de noches"), GTK_FILE_CHOOSER_ACTION_SAVE);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "fase.csv");
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc)), msg[400];
        if (pm_phase_save(p, F.nt, F.n, &F.f, msg, sizeof msg)) pm_status(0, "%s", msg);
        else pm_status(1, _("Tabla guardada en %s"), p);
        g_free(p);
    }
    gtk_widget_destroy(fc);
}

static void on_new_row(GtkButton *b, gpointer d)
{
    PmPhaseNight p = { "", NAN, NAN, NAN, NAN, NAN, NAN, 0, 1 };
    snprintf(p.night, sizeof p.night, _("noche %d"), F.n + 1);
    add_night(&p);
    refit();
}

static void on_remove(GtkButton *b, gpointer d)
{
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(F.tv));
    GtkTreeModel *m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(sel, &m, &it)) return;
    int i;
    gtk_tree_model_get(m, &it, C_IDX, &i, -1);
    if (i < 0 || i >= F.n) return;
    free_pts(i);
    memmove(&F.nt[i], &F.nt[i + 1], sizeof *F.nt * (size_t)(F.n - i - 1));
    memmove(&F.pt[i], &F.pt[i + 1], sizeof *F.pt * (size_t)(F.n - i - 1));
    F.n--;
    refit();
}

static void on_clear(GtkButton *b, gpointer d)
{
    for (int i = 0; i < F.n; i++) free_pts(i);
    F.n = 0;
    F.diff = 0;
    F.P = NAN;
    refit();
}


/* ---------- tamaño y forma ---------- */

static int n_points(void)
{
    int k = 0;
    for (int i = 0; i < F.n; i++) if (F.nt[i].use) k += F.pt[i].n;
    return k;
}

static void size_update(void)
{
    if (!F.size_lbl) return;
    GString *s = g_string_new(NULL);
    int ti = gtk_combo_box_get_active(GTK_COMBO_BOX(F.type));
    const PmAstType *ty = ti >= 0 && ti < 6 ? &pm_ast_types()[ti] : NULL;
    double pv = gtk_spin_button_get_value(GTK_SPIN_BUTTON(F.albedo)), vr = gtk_spin_button_get_value(GTK_SPIN_BUTTON(F.vr));
    if (F.f.ok) {
        double hv = F.f.p[0] + vr, D = pm_ast_diameter(hv, pv);
        g_string_append_printf(s, _("H en V = %.2f  →  <b>D ≈ %.1f km</b> con albedo %.3f"), hv, D, pv);
        if (ty) {
            double dmin = pm_ast_diameter(F.f.hi[0] + vr, ty->pv_hi), dmax = pm_ast_diameter(F.f.lo[0] + vr, ty->pv_lo);
            g_string_append_printf(s, _(" (de %.1f a %.1f km con el intervalo de H y los albedos %.2f–%.2f del tipo %s)"),
                                   dmin, dmax, ty->pv_lo, ty->pv_hi, ty->name);
        }
        g_string_append(s, ".\n");
    } else g_string_append(s, _("Falta el ajuste de la curva de fase para el diámetro.\n"));
    double A = gtk_spin_button_get_value(GTK_SPIN_BUTTON(F.amp)), al = gtk_spin_button_get_value(GTK_SPIN_BUTTON(F.amp_alpha));
    if (A > 0) {
        double slope = ty ? ty->slope : 0.018, a0 = pm_amp_at_zero(A, al, slope);
        g_string_append_printf(s, _("Amplitud a fase 0: %.2f mag (pendiente %.3f mag/°)  →  <b>a/b ≥ %.2f</b>"), a0, slope, pm_ast_elongation(a0));
    }
    if (isfinite(F.P))
        g_string_append_printf(s, _("\nPeríodo %.5f h (%.6f d)."), F.P * 24, F.P);
    gtk_label_set_markup(GTK_LABEL(F.size_lbl), s->str);
    g_string_free(s, TRUE);
    gtk_label_set_text(GTK_LABEL(F.per_lbl), "");
    if (!n_points()) gtk_label_set_text(GTK_LABEL(F.per_lbl), _("El período necesita las curvas de cada noche (.pmcurve)."));
}

static void on_type(GtkComboBox *c, gpointer d)
{
    int i = gtk_combo_box_get_active(c);
    if (i >= 0 && i < 6) {
        const PmAstType *t = &pm_ast_types()[i];
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(F.albedo), t->pv);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(F.vr), t->vr);
    }
    size_update();
}

/* Observaciones llevadas a α = 0 y r = Δ = 1 UA, con el tiempo de luz restado. */
static int corrected(double **t, double **y, double **e, int **night, char (**labels)[24], int *nn)
{
    int k = n_points();
    *t = g_new(double, k + 1); *y = g_new(double, k + 1); *e = g_new(double, k + 1); *night = g_new(int, k + 1);
    *labels = (char (*)[24])g_malloc0(24 * PM_NIGHTS_MAX);
    int j = 0, nj = 0;
    for (int i = 0; i < F.n; i++) {
        const PmPhaseNight *p = &F.nt[i];
        if (!p->use || !F.pt[i].n) continue;
        int ni = nj < PM_NIGHTS_MAX ? nj : PM_NIGHTS_MAX - 1;
        if (nj < PM_NIGHTS_MAX) snprintf((*labels)[nj], 24, "%s", p->night);
        nj++;
        for (int q = 0; q < F.pt[i].n; q++) {
            double v = pm_phase_correct(&F.f, F.pt[i].m[q], p->r, p->delta, p->alpha);
            if (!isfinite(v) || !isfinite(F.pt[i].jd[q])) continue;
            (*t)[j] = F.pt[i].jd[q] - pm_light_time(p->delta);
            (*y)[j] = v; (*e)[j] = F.pt[i].e[q]; (*night)[j] = ni; j++;
        }
    }
    *nn = nj < PM_NIGHTS_MAX ? nj : PM_NIGHTS_MAX;
    return j;
}

static void use_period(double P, double T0, void *d)
{
    double *t, *y, *e;
    int *night, nn;
    char (*labels)[24];
    int n = corrected(&t, &y, &e, &night, &labels, &nn);
    F.P = P;
    double c[2 * PM_FOURIER_MAX + 1], off[PM_NIGHTS_MAX] = { 0 }, rms;
    int m = 4, ok;
    if (nn > 1) ok = pm_fourier_fit_nights(t, y, e, night, nn, n, 1 / P, m, T0, c, off, &rms) == 0;
    else ok = pm_fourier_fit(t, y, e, n, 1 / P, m, T0, c, &rms) == 0;
    if (ok) {
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(F.amp), pm_fourier_amplitude(c, m));
        /* α típica de las noches usadas, para llevar la amplitud a fase 0. */
        double *al = g_new(double, F.n + 1);
        int k = 0;
        for (int i = 0; i < F.n; i++) if (F.nt[i].use && F.pt[i].n && isfinite(F.nt[i].alpha)) al[k++] = F.nt[i].alpha;
        for (int i = 1; i < k; i++) for (int q = i; q > 0 && al[q] < al[q - 1]; q--) { double x = al[q]; al[q] = al[q - 1]; al[q - 1] = x; }
        if (k) gtk_spin_button_set_value(GTK_SPIN_BUTTON(F.amp_alpha), k % 2 ? al[k / 2] : 0.5 * (al[k / 2 - 1] + al[k / 2]));
        g_free(al);
    }
    g_free(t); g_free(y); g_free(e); g_free(night); g_free(labels);
    size_update();
    gtk_window_present(GTK_WINDOW(F.win));
}

static void on_period(GtkButton *b, gpointer d)
{
    if (!F.f.ok) { pm_status(0, "%s", _("Primero hace falta el ajuste de la curva de fase.")); return; }
    double *t, *y, *e;
    int *night, nn;
    char (*labels)[24];
    int n = corrected(&t, &y, &e, &night, &labels, &nn);
    if (n < 10) pm_status(0, "%s", _("El período necesita las curvas de cada noche (.pmcurve)."));
    else pm_period_window(GTK_WINDOW(F.win), _("corregida a fase 0"), t, y, e, n, night, nn, labels, use_period, NULL);
    g_free(t); g_free(y); g_free(e); g_free(night); g_free(labels);
}

static void on_save_corr(GtkButton *b, gpointer d)
{
    if (!F.f.ok || !n_points()) { pm_status(0, "%s", _("El período necesita las curvas de cada noche (.pmcurve).")); return; }
    GtkWidget *fc = chooser(_("Guardar las observaciones corregidas"), GTK_FILE_CHOOSER_ACTION_SAVE);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "fase0.csv");
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        double *t, *y, *e;
        int *night, nn;
        char (*labels)[24];
        int n = corrected(&t, &y, &e, &night, &labels, &nn);
        FILE *o = fopen(p, "w");
        if (o) {
            fprintf(o, "# %s; H = %.4f; JD sin el tiempo de luz; magnitud a r = Δ = 1 UA y α = 0\n", pm_phase_model_name(F.f.model), F.f.p[0]);
            fprintf(o, "noche,jd,mag_fase0,error\n");
            for (int i = 0; i < n; i++) fprintf(o, "%s,%.6f,%.4f,%.4f\n", labels[night[i]], t[i], y[i], e[i]);
            fclose(o);
            pm_status(1, _("Tabla guardada en %s"), p);
        } else pm_status(0, _("no se pudo escribir «%s»"), p);
        g_free(t); g_free(y); g_free(e); g_free(night); g_free(labels);
        g_free(p);
    }
    gtk_widget_destroy(fc);
}

static void on_plot_save(GtkButton *b, gpointer d) { pm_plot_export_dialog(F.pl, GTK_WINDOW(F.win), "curva_de_fase.png"); }

/* ---------- construcción ---------- */

static void col_text(const char *title, int c, int editable, const char *tip)
{
    GtkCellRenderer *r = gtk_cell_renderer_text_new();
    if (c != C_NIGHT) g_object_set(r, "xalign", 1.0, NULL);
    if (editable) {
        g_object_set(r, "editable", TRUE, NULL);
        g_signal_connect(r, "edited", G_CALLBACK(on_edit), GINT_TO_POINTER(c));
    }
    GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(title, r, "text", c, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(F.tv), col);
    if (tip) {
        GtkWidget *l = gtk_label_new(title);
        gtk_widget_set_tooltip_text(l, tip);
        gtk_widget_show(l);
        gtk_tree_view_column_set_widget(col, l);
    }
}

static GtkWidget *button(const char *t, const char *tip, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label(t);
    if (tip) gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, NULL);
    return b;
}

static void build(void)
{
    F.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(F.win), _("Curva de fase de asteroides — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(F.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(F.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(F.win), 1040, 760);
    g_signal_connect(F.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *vp = gtk_vpaned_new();
    gtk_container_add(GTK_CONTAINER(F.win), vp);

    GtkWidget *top = gtk_hbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(top), 4);
    F.pl = pm_plot_new(620, 400);
    F.pl->interactive = 1;
    gtk_box_pack_start(GTK_BOX(top), F.pl->area, TRUE, TRUE, 0);
    GtkWidget *side = gtk_vbox_new(FALSE, 4);
    gtk_widget_set_size_request(side, 320, -1);
    GtkWidget *mh = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(mh), gtk_label_new(_("Modelo")), FALSE, FALSE, 0);
    F.model = gtk_combo_box_new_text();
    for (int m = 0; m < PM_PHASE_NMODELS; m++) gtk_combo_box_append_text(GTK_COMBO_BOX(F.model), pm_phase_model_name(m));
    gtk_combo_box_set_active(GTK_COMBO_BOX(F.model), 0);
    gtk_widget_set_tooltip_text(F.model, _("H, G: el sistema de la UAI desde 1985. H, G12*: un solo parámetro de pendiente, estable con pocas noches. H, G1, G2: el sistema de la UAI desde 2012, pide fases grandes."));
    g_signal_connect(F.model, "changed", G_CALLBACK(on_change), NULL);
    gtk_box_pack_start(GTK_BOX(mh), F.model, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(side), mh, FALSE, FALSE, 0);
    F.weight = gtk_check_button_new_with_label(_("Pesar con los errores de cada noche"));
    gtk_widget_set_tooltip_text(F.weight, _("Sin pesos, todas las noches cuentan igual: la rotación del asteroide suele dominar el error de una noche, no la fotometría"));
    g_signal_connect(F.weight, "toggled", G_CALLBACK(on_change), NULL);
    gtk_box_pack_start(GTK_BOX(side), F.weight, FALSE, FALSE, 0);
    F.res = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(F.res), TRUE);
    gtk_label_set_selectable(GTK_LABEL(F.res), TRUE);
    gtk_misc_set_alignment(GTK_MISC(F.res), 0, 0);
    gtk_widget_set_size_request(F.res, 310, -1);
    gtk_box_pack_start(GTK_BOX(side), F.res, FALSE, FALSE, 6);

    /* tamaño y forma */
    GtkWidget *sf = gtk_table_new(4, 4, FALSE);
    F.type = gtk_combo_box_new_text();
    for (const PmAstType *t = pm_ast_types(); t->name; t++) {
        char b[32];
        snprintf(b, sizeof b, _("tipo %s"), t->name);
        gtk_combo_box_append_text(GTK_COMBO_BOX(F.type), b);
    }
    gtk_widget_set_tooltip_text(F.type, _("Pone el albedo, el color V − R y el aumento de la amplitud con la fase típicos del tipo"));
    F.albedo = gtk_spin_button_new_with_range(0.01, 1, 0.01);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(F.albedo), 3);
    gtk_widget_set_tooltip_text(F.albedo, _("Albedo geométrico en V"));
    F.vr = gtk_spin_button_new_with_range(-1, 2, 0.01);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(F.vr), 2);
    gtk_widget_set_tooltip_text(F.vr, _("Color del asteroide entre V y el filtro de las magnitudes, para llevar H a V (0 si se midió en V; con R o sin filtro calibrado a R, V − R)"));
    F.amp = gtk_spin_button_new_with_range(0, 3, 0.01);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(F.amp), 2);
    gtk_widget_set_tooltip_text(F.amp, _("Amplitud pico a pico de la curva de rotación (la pone el período)"));
    F.amp_alpha = gtk_spin_button_new_with_range(0, 120, 0.1);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(F.amp_alpha), 1);
    gtk_widget_set_tooltip_text(F.amp_alpha, _("Ángulo de fase al que se midió la amplitud"));
    gtk_table_attach(GTK_TABLE(sf), F.type, 0, 2, 0, 1, GTK_FILL, 0, 2, 1);
    gtk_table_attach(GTK_TABLE(sf), gtk_label_new(_("Albedo")), 0, 1, 1, 2, GTK_FILL, 0, 2, 1);
    gtk_table_attach(GTK_TABLE(sf), F.albedo, 1, 2, 1, 2, GTK_FILL, 0, 2, 1);
    gtk_table_attach(GTK_TABLE(sf), gtk_label_new("V − R"), 2, 3, 1, 2, GTK_FILL, 0, 2, 1);
    gtk_table_attach(GTK_TABLE(sf), F.vr, 3, 4, 1, 2, GTK_FILL, 0, 2, 1);
    gtk_table_attach(GTK_TABLE(sf), gtk_label_new(_("Amplitud")), 0, 1, 2, 3, GTK_FILL, 0, 2, 1);
    gtk_table_attach(GTK_TABLE(sf), F.amp, 1, 2, 2, 3, GTK_FILL, 0, 2, 1);
    gtk_table_attach(GTK_TABLE(sf), gtk_label_new(_("a α (°)")), 2, 3, 2, 3, GTK_FILL, 0, 2, 1);
    gtk_table_attach(GTK_TABLE(sf), F.amp_alpha, 3, 4, 2, 3, GTK_FILL, 0, 2, 1);
    GtkWidget *pb = gtk_hbox_new(TRUE, 3);
    gtk_box_pack_start(GTK_BOX(pb), button(_("Período…"), _("Periodograma de las observaciones llevadas a fase 0 con la curva ajustada y sin el tiempo de luz; al elegir un período se ajusta una serie de Fourier y se toma la amplitud"), G_CALLBACK(on_period)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(pb), button(_("Guardar corregidas…"), _("Las observaciones llevadas a fase 0, en CSV"), G_CALLBACK(on_save_corr)), TRUE, TRUE, 0);
    gtk_table_attach(GTK_TABLE(sf), pb, 0, 4, 3, 4, GTK_FILL, 0, 2, 3);
    GtkWidget *sv = gtk_vbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(sv), sf, FALSE, FALSE, 0);
    F.size_lbl = gtk_label_new("");
    F.per_lbl = gtk_label_new("");
    for (int q = 0; q < 2; q++) {
        GtkWidget *l = q ? F.per_lbl : F.size_lbl;
        gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
        gtk_label_set_selectable(GTK_LABEL(l), TRUE);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0);
        gtk_widget_set_size_request(l, 300, -1);
        gtk_box_pack_start(GTK_BOX(sv), l, FALSE, FALSE, 0);
    }
    GtkWidget *fr = gtk_frame_new(_("Tamaño y forma"));
    gtk_container_set_border_width(GTK_CONTAINER(sv), 4);
    gtk_container_add(GTK_CONTAINER(fr), sv);
    gtk_box_pack_start(GTK_BOX(side), fr, FALSE, FALSE, 0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(F.type), 0);
    g_signal_connect(F.type, "changed", G_CALLBACK(on_type), NULL);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(F.albedo), pm_ast_types()[0].pv);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(F.vr), pm_ast_types()[0].vr);
    g_signal_connect(F.albedo, "value-changed", G_CALLBACK(size_update), NULL);
    g_signal_connect(F.vr, "value-changed", G_CALLBACK(size_update), NULL);
    g_signal_connect(F.amp, "value-changed", G_CALLBACK(size_update), NULL);
    g_signal_connect(F.amp_alpha, "value-changed", G_CALLBACK(size_update), NULL);
    gtk_box_pack_end(GTK_BOX(side), button(_("Guardar el gráfico…"), NULL, G_CALLBACK(on_plot_save)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top), side, FALSE, FALSE, 0);
    gtk_paned_pack1(GTK_PANED(vp), top, TRUE, FALSE);

    GtkWidget *bot = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(bot), 4);
    GtkWidget *bh = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Agregar curvas…"), _("Las curvas .pmcurve que guarda la Fotometría diferencial, una por noche: se toma la mediana de la noche y la geometría r, Δ, α guardada con el móvil"), G_CALLBACK(on_add_curves)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Abrir tabla…"), _("Columnas: noche, r, Δ, α, magnitud y error"), G_CALLBACK(on_open)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Nueva fila"), NULL, G_CALLBACK(on_new_row)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Quitar fila"), NULL, G_CALLBACK(on_remove)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bh), button(_("Vaciar"), NULL, G_CALLBACK(on_clear)), FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bh), button(_("Guardar la tabla…"), NULL, G_CALLBACK(on_save)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bot), bh, FALSE, FALSE, 0);

    F.store = gtk_list_store_new(C_COLS, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                 G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    F.tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(F.store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(F.tv), TRUE);
    GtkCellRenderer *tg = gtk_cell_renderer_toggle_new();
    g_signal_connect(tg, "toggled", G_CALLBACK(on_toggle), NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(F.tv), gtk_tree_view_column_new_with_attributes(_("Usar"), tg, "active", C_USE, NULL));
    col_text(_("Noche"), C_NIGHT, 1, NULL);
    col_text(_("r (UA)"), C_R, 1, _("Distancia al Sol"));
    col_text(_("Δ (UA)"), C_D, 1, _("Distancia a la Tierra"));
    col_text(_("α (°)"), C_A, 1, _("Ángulo de fase"));
    col_text(_("Magnitud"), C_M, 1, _("Mediana de la noche"));
    col_text(_("Error"), C_E, 1, _("√(Σσ²)/N de los puntos de la noche"));
    col_text("N", C_N, 0, _("Puntos de la noche"));
    col_text(_("Amplitud"), C_RANGE, 0, _("Percentil 90 menos percentil 10 de la noche: la variación por la rotación"));
    col_text(_("Reducida"), C_H, 0, _("m − 5 log(rΔ)"));
    col_text(_("Residuo"), C_RES, 0, _("Reducida menos el modelo"));
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sw), F.tv);
    gtk_box_pack_start(GTK_BOX(bot), sw, TRUE, TRUE, 0);
    gtk_paned_pack2(GTK_PANED(vp), bot, TRUE, FALSE);
    gtk_paned_set_position(GTK_PANED(vp), 430);

    gtk_widget_show_all(vp);
}

void pm_fase_window(const char *table)
{
    if (!F.win) build();
    if (table) {
        char msg[400];
        PmPhaseNight *v = NULL;
        int n = pm_phase_load(table, &v, msg, sizeof msg);
        for (int i = 0; i < n; i++) add_night(&v[i]);
        free(v);
    }
    if (!F.cap) {
        F.cap = 32;
        F.nt = calloc((size_t)F.cap, sizeof *F.nt);
        F.pt = calloc((size_t)F.cap, sizeof *F.pt);
        F.P = NAN;
    }
    gtk_widget_show(F.win);
    gtk_window_present(GTK_WINDOW(F.win));
    refit();
}
