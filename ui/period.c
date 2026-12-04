/* Photometria — ventana «Periodograma»: Lomb-Scargle generalizado, PDM o
 * barrido de series de Fourier sobre la curva de luz; lista de los mejores
 * períodos, fase con el elegido y botón derecho para llevarlo a la curva.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "i18n.h"
#include "../core/period.h"
#include "../core/load.h"

#include <gdk/gdkkeysyms.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define NPEAKS 12

static struct {
    GtkWidget *win, *method, *order, *pmin, *pmax, *unit, *ovs, *xaxis, *tv, *info, *sel_lbl, *progress, *busy_box;
    GtkListStore *store;
    PmPlot *plot, *phase;
    double *t, *y, *e, *y0;        /* y0: los datos tal cual; y: con los ceros por noche restados (LS, PDM) */
    int *night, nn;
    char labels[PM_NIGHTS_MAX][24];
    GtkWidget *zeros;
    int n;
    char name[64];
    double *f, *pw;
    int nf, larger, method_done;
    int peaks[NPEAKS], npk;
    double pkf[NPEAKS], pkv[NPEAKS];   /* frecuencia y valor afinados de cada pico */
    double selP;                   /* período elegido (días) */
    PmUsePeriod use;
    void *use_data;
    int busy, cancel;
    double menuP;
} R;

enum { PC_N, PC_PD, PC_PH, PC_F, PC_POW, PC_FAP, PC_COLS };

static int use_zeros(void) { return R.nn > 1 && R.zeros && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(R.zeros)); }

static const double NCOL[8][3] = {
    { 0.85, 0.30, 0.10 }, { 0.15, 0.40, 0.85 }, { 0.10, 0.55, 0.20 }, { 0.55, 0.10, 0.60 },
    { 0.75, 0.55, 0.00 }, { 0.00, 0.60, 0.65 }, { 0.60, 0.30, 0.20 }, { 0.40, 0.40, 0.40 } };

/* Para LS y PDM: cada noche centrada en su promedio pesado (con un solo cero
 * por noche no se puede más sin suponer la forma; Fourier los ajusta bien). */
static void center_nights(void)
{
    memcpy(R.y, R.y0, sizeof(double) * (size_t)R.n);
    if (!use_zeros()) return;
    for (int j = 0; j < R.nn; j++) {
        double sw = 0, sy = 0;
        for (int i = 0; i < R.n; i++) if (R.night[i] == j) { double w = R.e[i] > 0 ? 1 / (R.e[i] * R.e[i]) : 1; sw += w; sy += w * R.y0[i]; }
        if (sw > 0) for (int i = 0; i < R.n; i++) if (R.night[i] == j) R.y[i] = R.y0[i] - sy / sw;
    }
}

static double unit_days(void) { return gtk_combo_box_get_active(GTK_COMBO_BOX(R.unit)) == 0 ? 1.0 / 24 : 1.0; }

static double span_days(void)
{
    double a = INFINITY, b = -INFINITY;
    for (int i = 0; i < R.n; i++) { a = fmin(a, R.t[i]); b = fmax(b, R.t[i]); }
    return R.n > 1 ? b - a : 0;
}

static double median_dt(void)
{
    if (R.n < 3) return NAN;
    double *d = g_new(double, R.n - 1);
    int m = 0;
    for (int i = 1; i < R.n; i++) { double q = R.t[i] - R.t[i - 1]; if (q > 0) d[m++] = q; }
    for (int a = 1; a < m; a++) for (int b = a; b > 0 && d[b - 1] > d[b]; b--) { double q = d[b]; d[b] = d[b - 1]; d[b - 1] = q; }
    double r = m ? d[m / 2] : NAN;
    g_free(d);
    return r;
}

static void fmt_period(double P, char *o, size_t n)
{
    if (P < 1) snprintf(o, n, "%.6f d (%.4f h)", P, P * 24);
    else snprintf(o, n, "%.6f d", P);
}

/* T0: época del máximo de brillo (mínimo de magnitud) del ajuste de Fourier,
 * en el primer ciclo después del primer dato. */
static double epoch_of_max(double P)
{
    int m = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(R.order));
    if (m < 2) m = 2;
    double c[2 * PM_FOURIER_MAX + 1], t0 = R.t[0];
    while (m >= 1 && pm_fourier_fit_nights(R.t, R.y0, R.e, R.night, use_zeros() ? R.nn : 1, R.n, 1 / P, m, t0, c, NULL, NULL)) m--;
    if (m < 1) return t0;
    double best = INFINITY, tb = t0;
    for (int k = 0; k < 2000; k++) {
        double t = t0 + P * k / 2000.0, v = pm_fourier_eval(c, m, 1 / P, t0, t);
        if (v < best) { best = v; tb = t; }
    }
    return tb;
}

/* La fase de los datos con el período elegido, con el ajuste de Fourier. */
static void update_phase(void)
{
    pm_plot_clear(R.phase);
    if (!(R.selP > 0) || R.n < 4) { pm_plot_redraw(R.phase); return; }
    double P = R.selP, T0 = epoch_of_max(P);
    int m = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(R.order));
    int nn = use_zeros() ? R.nn : 1;
    double c[2 * PM_FOURIER_MAX + 1], off[PM_NIGHTS_MAX] = { 0 }, rms = NAN;
    int fit = pm_fourier_fit_nights(R.t, R.y0, R.e, R.night, nn, R.n, 1 / P, m, T0, c, off, &rms) == 0;
    double *x = g_new(double, 2 * R.n), *y = g_new(double, 2 * R.n);
    int nights = R.night ? R.nn : 1;
    for (int j = 0; j < nights; j++) {
        int q = 0;
        for (int i = 0; i < R.n; i++) {
            if (R.night && R.night[i] != j) continue;
            double ph = pm_phase(R.t[i], P, T0), yy = R.y0[i] - (fit && nn > 1 ? off[j] : 0);
            x[q] = ph; y[q++] = yy;
            x[q] = ph + 1; y[q++] = yy;
        }
        const double *cl = NCOL[j % 8];
        pm_plot_set(R.phase, j, x, y, q, PM_PLOT_POINTS, cl[0], cl[1], cl[2], nights > 1 ? R.labels[j] : R.name);
    }
    char note[160] = "";
    if (fit) {
        double fx[401], fy[401], lo = INFINITY, hi = -INFINITY;
        for (int k = 0; k <= 400; k++) {
            fx[k] = 2.0 * k / 400;
            fy[k] = pm_fourier_eval(c, m, 1 / P, T0, T0 + fx[k] * P);
            lo = fmin(lo, fy[k]); hi = fmax(hi, fy[k]);
        }
        char lab[64];
        snprintf(lab, sizeof lab, _("Fourier orden %d"), m);
        pm_plot_set(R.phase, nights, fx, fy, 401, PM_PLOT_LINE, 0.1, 0.1, 0.1, lab);
        snprintf(note, sizeof note, _("amplitud %.3f mag · rms %.4f"), hi - lo, rms);
    }
    char pt[64];
    fmt_period(P, pt, sizeof pt);
    snprintf(R.phase->title, sizeof R.phase->title, _("Fase con P = %s"), pt);
    snprintf(R.phase->note, sizeof R.phase->note, "%s", note);
    pm_plot_labels(R.phase, _("fase (máximo de brillo en 0)"), _("Δm"));
    g_free(x); g_free(y);
    pm_plot_redraw(R.phase);
}

static double axis_x(int k) { return gtk_combo_box_get_active(GTK_COMBO_BOX(R.xaxis)) == 0 ? R.f[k] : 1 / R.f[k]; }

static void select_period(double P)
{
    R.selP = P;
    char pt[64], t[200];
    fmt_period(P, pt, sizeof pt);
    snprintf(t, sizeof t, _("Elegido: P = %s · clic derecho para llevarlo a la curva de luz"), pt);
    gtk_label_set_text(GTK_LABEL(R.sel_lbl), t);
    R.plot->cursor_x = gtk_combo_box_get_active(GTK_COMBO_BOX(R.xaxis)) == 0 ? 1 / P : P;
    pm_plot_redraw(R.plot);
    update_phase();
}

static void redraw_periodogram(void)
{
    pm_plot_clear(R.plot);
    if (!R.nf) { pm_plot_redraw(R.plot); return; }
    double *x = g_new(double, R.nf);
    int fr = gtk_combo_box_get_active(GTK_COMBO_BOX(R.xaxis)) == 0;
    for (int k = 0; k < R.nf; k++) x[k] = fr ? R.f[k] : 1 / R.f[k];
    int meth = R.method_done;
    const char *yl = meth == PM_PER_LS ? _("potencia (GLS)") : meth == PM_PER_PDM ? _("θ (PDM; menor = mejor)") : _("varianza explicada (Fourier)");
    pm_plot_set(R.plot, 0, x, R.pw, R.nf, PM_PLOT_LINE, 0.15, 0.35, 0.75, "");
    /* Los picos de la lista, marcados. */
    double px[NPEAKS], py[NPEAKS];
    for (int j = 0; j < R.npk; j++) { px[j] = fr ? R.pkf[j] : 1 / R.pkf[j]; py[j] = R.pkv[j]; }
    pm_plot_set(R.plot, 1, px, py, R.npk, PM_PLOT_POINTS, 0.85, 0.2, 0.1, "");
    R.plot->s[1].size = 6;
    int *ids = g_new(int, R.npk ? R.npk : 1);
    for (int j = 0; j < R.npk; j++) ids[j] = j;
    pm_plot_set_ids(R.plot, 1, ids);
    g_free(ids);
    R.plot->yinvert = meth == PM_PER_PDM;
    pm_plot_labels(R.plot, fr ? _("frecuencia (ciclos/día)") : _("período (días)"), yl);
    static const char *mn[] = { "Lomb-Scargle", "PDM", "Fourier" };
    snprintf(R.plot->title, sizeof R.plot->title, _("Periodograma (%s) — %s"), mn[meth], R.name);
    R.plot->cursor_x = R.selP > 0 ? (fr ? 1 / R.selP : R.selP) : NAN;
    g_free(x);
    pm_plot_redraw(R.plot);
}

static int progress(int done, int total)
{
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(R.progress), (double)done / (total > 0 ? total : 1));
    while (gtk_events_pending()) gtk_main_iteration();
    return R.cancel;
}

static void compute(void)
{
    if (R.busy || R.n < 6) {
        if (R.n < 6) gtk_label_set_text(GTK_LABEL(R.info), _("Hacen falta al menos 6 puntos medidos."));
        return;
    }
    double u = unit_days();
    double pmin = g_ascii_strtod(gtk_entry_get_text(GTK_ENTRY(R.pmin)), NULL) * u;
    double pmax = g_ascii_strtod(gtk_entry_get_text(GTK_ENTRY(R.pmax)), NULL) * u;
    double span = span_days();
    if (!(pmin > 0) || !(pmax > pmin)) { pm_message(GTK_MESSAGE_WARNING, "%s", _("El período mínimo tiene que ser positivo y menor que el máximo.")); return; }
    double ovs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(R.ovs));
    int maxn = 200000;
    int nf = pm_period_grid(pmin, pmax, span, ovs, NULL, maxn);
    if (nf < 3) { pm_message(GTK_MESSAGE_WARNING, "%s", _("La grilla de períodos quedó vacía.")); return; }
    g_free(R.f); g_free(R.pw);
    R.f = g_new(double, nf);
    R.pw = g_new(double, nf);
    pm_period_grid(pmin, pmax, span, ovs, R.f, nf);
    int meth = gtk_combo_box_get_active(GTK_COMBO_BOX(R.method));
    int m = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(R.order));
    center_nights();
    R.busy = 1; R.cancel = 0;
    gtk_widget_show(R.busy_box);
    GTimer *tm = g_timer_new();
    const int CH = 2000;
    int ok = 1;
    for (int k = 0; k < nf; k += CH) {
        int c = nf - k < CH ? nf - k : CH;
        if (meth == PM_PER_LS) pm_lomb_scargle(R.t, R.y, R.e, R.n, R.f + k, c, R.pw + k);
        else if (meth == PM_PER_PDM) pm_pdm(R.t, R.y, R.n, R.f + k, c, 10, R.pw + k);
        else if (use_zeros()) pm_fourier_scan_nights(R.t, R.y0, R.e, R.night, R.nn, R.n, R.f + k, c, m, R.pw + k);
        else pm_fourier_scan(R.t, R.y, R.e, R.n, R.f + k, c, m, R.pw + k);
        if (progress(k + c, nf)) { ok = 0; break; }
    }
    double secs = g_timer_elapsed(tm, NULL);
    g_timer_destroy(tm);
    gtk_widget_hide(R.busy_box);
    R.busy = 0;
    if (!ok) { R.nf = 0; redraw_periodogram(); gtk_label_set_text(GTK_LABEL(R.info), _("Cancelado.")); return; }
    R.nf = nf;
    R.method_done = meth;
    R.larger = meth != PM_PER_PDM;
    int sep = (int)(ovs > 1 ? ovs : 1);
    R.npk = pm_period_peaks(R.pw, nf, R.larger, NPEAKS, sep, R.peaks);
    /* Cada pico se afina con una grilla 200 veces más fina alrededor. */
    double df = nf > 1 ? R.f[1] - R.f[0] : 0;
    for (int j = 0; j < R.npk; j++)
        R.pkf[j] = pm_period_refine((PmPerMethod)meth, R.t, R.y, R.e, R.n, R.f[R.peaks[j]], df, m, &R.pkv[j]);
    gtk_list_store_clear(R.store);
    double mind = (R.f[nf - 1] - R.f[0]) * span;
    for (int j = 0; j < R.npk; j++) {
        double P = 1 / R.pkf[j], fk = R.pkf[j], vk = R.pkv[j];
        char pd[32], ph[32], fq[32], pw[32], fap[32] = "";
        snprintf(pd, sizeof pd, "%.6f", P);
        snprintf(ph, sizeof ph, "%.4f", P * 24);
        snprintf(fq, sizeof fq, "%.5f", fk);
        snprintf(pw, sizeof pw, "%.4f", vk);
        if (meth == PM_PER_LS) {
            double fa = pm_ls_fap(vk, R.n, mind);
            if (fa < 1e-12) snprintf(fap, sizeof fap, "< 1e-12");
            else snprintf(fap, sizeof fap, "%.2g", fa);
        }
        GtkTreeIter it;
        gtk_list_store_append(R.store, &it);
        gtk_list_store_set(R.store, &it, PC_N, j + 1, PC_PD, pd, PC_PH, ph, PC_F, fq, PC_POW, pw, PC_FAP, fap, -1);
    }
    char t[400], bp[64] = "—";
    if (R.npk) fmt_period(1 / R.pkf[0], bp, sizeof bp);
    if (R.nn > 1) snprintf(t, sizeof t, _("%d puntos de %d noches en %.3f d · %d frecuencias en %.1f s · mejor: %s"), R.n, R.nn, span, nf, secs, bp);
    else snprintf(t, sizeof t, _("%d puntos en %.3f d · %d frecuencias en %.1f s · mejor: %s"), R.n, span, nf, secs, bp);
    gtk_label_set_text(GTK_LABEL(R.info), t);
    pm_log("period", "metodo=%d puntos=%d pmin=%.6f pmax=%.6f nf=%d mejor=%.6f", meth, R.n, pmin, pmax, nf, R.npk ? 1 / R.pkf[0] : NAN);
    if (R.npk) select_period(1 / R.pkf[0]);
    redraw_periodogram();
    if (R.npk) {
        GtkTreePath *p = gtk_tree_path_new_from_indices(0, -1);
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(R.tv)), p);
        gtk_tree_path_free(p);
    }
}

static void on_compute(GtkButton *b, gpointer d) { compute(); }
static void on_cancel(GtkButton *b, gpointer d) { R.cancel = 1; }

/* El pico más cercano a x (en el eje mostrado): un pico de la lista si está a
 * menos de 2 % del ancho visible; si no, se sube por la curva desde el punto de
 * la grilla más cercano hasta el extremo local, y se afina. */
static double peak_near(double x)
{
    if (!R.nf) return NAN;
    int fr = gtk_combo_box_get_active(GTK_COMBO_BOX(R.xaxis)) == 0;
    double win = 0.02 * fabs(R.plot->map[1] - R.plot->map[0]), bd = INFINITY;
    int bj = -1;
    for (int j = 0; j < R.npk; j++) {
        double d = fabs((fr ? R.pkf[j] : 1 / R.pkf[j]) - x);
        if (d < win && d < bd) { bd = d; bj = j; }
    }
    if (bj >= 0) return 1 / R.pkf[bj];
    int k = 0;
    bd = INFINITY;
    for (int i = 0; i < R.nf; i++) { double d = fabs((fr ? R.f[i] : 1 / R.f[i]) - x); if (d < bd) { bd = d; k = i; } }
    double sg = R.larger ? 1 : -1;
    for (;;) {
        double v = sg * R.pw[k];
        if (k > 0 && sg * R.pw[k - 1] > v) k--;
        else if (k + 1 < R.nf && sg * R.pw[k + 1] > v) k++;
        else break;
    }
    for (int j = 0; j < R.npk; j++) if (R.peaks[j] == k) return 1 / R.pkf[j];
    double df = R.nf > 1 ? R.f[1] - R.f[0] : 0;
    int m = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(R.order));
    return 1 / pm_period_refine((PmPerMethod)R.method_done, R.t, R.y, R.e, R.n, R.f[k], df, m, NULL);
}

static void use_period(double P)
{
    if (!(P > 0) || !R.use) return;
    double T0 = epoch_of_max(P);
    R.use(P, T0, R.use_data);
    char pt[64];
    fmt_period(P, pt, sizeof pt);
    pm_status(1, _("Período %s llevado a la curva de luz (T0 = HJD %.5f)."), pt, T0);
    pm_log("period.use", "P=%.8f T0=%.6f", P, T0);
}

static void on_menu_use(GtkMenuItem *mi, gpointer d)
{
    double k = GPOINTER_TO_INT(d) == 1 ? 1 : GPOINTER_TO_INT(d) == 2 ? 2 : 0.5;
    use_period(R.menuP * k);
}

static void on_menu_copy(GtkMenuItem *mi, gpointer d)
{
    char t[32];
    snprintf(t, sizeof t, "%.8f", R.menuP);
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), t, -1);
}

static void popup_menu(double P, guint button, guint32 time)
{
    R.menuP = P;
    select_period(P);
    GtkWidget *menu = gtk_menu_new();
    char t[3][160], pt[64];
    fmt_period(P, pt, sizeof pt);
    snprintf(t[0], sizeof t[0], _("Usar P = %s en la curva de luz"), pt);
    fmt_period(2 * P, pt, sizeof pt);
    snprintf(t[1], sizeof t[1], _("Usar el doble, 2P = %s (curvas con dos mínimos)"), pt);
    fmt_period(P / 2, pt, sizeof pt);
    snprintf(t[2], sizeof t[2], _("Usar la mitad, P/2 = %s"), pt);
    for (int i = 0; i < 3; i++) {
        GtkWidget *mi = gtk_menu_item_new_with_label(t[i]);
        g_signal_connect(mi, "activate", G_CALLBACK(on_menu_use), GINT_TO_POINTER(i + 1));
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    }
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    GtkWidget *cp = gtk_menu_item_new_with_label(_("Copiar el período (días)"));
    g_signal_connect(cp, "activate", G_CALLBACK(on_menu_copy), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), cp);
    gtk_widget_show_all(menu);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, button, time);
}

static void on_plot_rclick(double x, double y, GdkEventButton *ev, void *d)
{
    double P = peak_near(x);
    if (P > 0) popup_menu(P, ev->button, ev->time);
}

static void on_plot_click(double x, double y, void *d)
{
    double P = peak_near(x);
    if (P > 0) select_period(P);
}

static void on_plot_pick(int series, int id, void *d)
{
    if (series == 1 && id >= 0 && id < R.npk) select_period(1 / R.pkf[id]);
    else if (series == 0 && id >= 0 && id < R.nf) select_period(peak_near(axis_x(id)));
}

static double row_period(GtkTreePath *p)
{
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter(GTK_TREE_MODEL(R.store), &it, p)) return NAN;
    int n;
    gtk_tree_model_get(GTK_TREE_MODEL(R.store), &it, PC_N, &n, -1);
    return (n >= 1 && n <= R.npk) ? 1 / R.pkf[n - 1] : NAN;
}

static void on_row_sel(GtkTreeSelection *sel, gpointer d)
{
    GtkTreeModel *m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(sel, &m, &it)) return;
    GtkTreePath *p = gtk_tree_model_get_path(m, &it);
    double P = row_period(p);
    gtk_tree_path_free(p);
    if (P > 0 && fabs(P - R.selP) > 1e-12) select_period(P);
}

static void on_row_activated(GtkTreeView *tv, GtkTreePath *p, GtkTreeViewColumn *c, gpointer d) { use_period(row_period(p)); }

static gboolean on_tv_press(GtkWidget *w, GdkEventButton *ev, gpointer d)
{
    if (ev->button != 3) return FALSE;
    GtkTreePath *p;
    if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(R.tv), (gint)ev->x, (gint)ev->y, &p, NULL, NULL, NULL)) return FALSE;
    gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(R.tv)), p);
    double P = row_period(p);
    gtk_tree_path_free(p);
    if (P > 0) popup_menu(P, ev->button, ev->time);
    return TRUE;
}

static void on_use_btn(GtkButton *b, gpointer d) { use_period(R.selP); }
static void on_axis(GtkComboBox *c, gpointer d) { pm_plot_reset_zoom(R.plot); redraw_periodogram(); }
static void on_order(GtkSpinButton *s, gpointer d) { update_phase(); }
static void on_fit(GtkButton *b, gpointer d) { pm_plot_reset_zoom(R.plot); }

static void on_unit(GtkComboBox *c, gpointer d)
{
    /* Mantener los mismos períodos al cambiar la unidad. */
    static int last = 0;
    int now = gtk_combo_box_get_active(c);
    if (now == last) return;
    double k = now == 0 ? 24 : 1.0 / 24;
    GtkWidget *e[2] = { R.pmin, R.pmax };
    for (int i = 0; i < 2; i++) {
        char t[32];
        snprintf(t, sizeof t, "%.6g", g_ascii_strtod(gtk_entry_get_text(GTK_ENTRY(e[i])), NULL) * k);
        gtk_entry_set_text(GTK_ENTRY(e[i]), t);
    }
    last = now;
}

static void on_png(GtkButton *b, gpointer d)
{
    pm_plot_export_dialog(R.plot, GTK_WINDOW(R.win), "periodograma.png");
}

static gboolean on_key(GtkWidget *w, GdkEventKey *ev, gpointer d)
{
    if (ev->keyval == GDK_Escape) { gtk_widget_hide(R.win); return TRUE; }
    return FALSE;
}

static GtkWidget *lab(const char *t) { GtkWidget *l = gtk_label_new(t); gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5); return l; }

static void build(GtkWindow *parent)
{
    R.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(R.win), _("Periodograma — Sculptor Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(R.win), parent);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(R.win), TRUE);
    {
        GdkScreen *sc = gdk_screen_get_default();
        int sw = gdk_screen_get_width(sc), sh = gdk_screen_get_height(sc);
        gtk_window_set_default_size(GTK_WINDOW(R.win), sw - 120 < 1100 ? sw - 120 : 1100, sh - 120 < 720 ? sh - 120 : 720);
    }
    g_signal_connect(R.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    g_signal_connect(R.win, "key-press-event", G_CALLBACK(on_key), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 6);
    gtk_container_add(GTK_CONTAINER(R.win), vb);

    GtkWidget *tb = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(tb), lab(_("Método")), FALSE, FALSE, 0);
    R.method = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.method), _("Lomb-Scargle"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.method), _("PDM (Stellingwerf)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.method), _("Fourier (Harris)"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(R.method), 0);
    gtk_widget_set_tooltip_text(R.method, _("Lomb-Scargle: rápido, supone una senoide. PDM: no supone forma, bueno para curvas "
                                          "no senoidales. Fourier: ajusta una serie de orden N en cada período (el estándar para asteroides)"));
    gtk_box_pack_start(GTK_BOX(tb), R.method, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), lab(_("Orden")), FALSE, FALSE, 4);
    R.order = gtk_spin_button_new_with_range(1, PM_FOURIER_MAX, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(R.order), 2);
    gtk_widget_set_tooltip_text(R.order, _("Orden de la serie de Fourier (para el método Fourier y el ajuste de la fase)"));
    g_signal_connect(R.order, "value-changed", G_CALLBACK(on_order), NULL);
    gtk_box_pack_start(GTK_BOX(tb), R.order, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), lab(_("Período de")), FALSE, FALSE, 8);
    R.pmin = gtk_entry_new();
    R.pmax = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(R.pmin), 9);
    gtk_entry_set_width_chars(GTK_ENTRY(R.pmax), 9);
    gtk_box_pack_start(GTK_BOX(tb), R.pmin, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), lab(_("a")), FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(tb), R.pmax, FALSE, FALSE, 0);
    R.unit = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.unit), _("horas"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.unit), _("días"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(R.unit), 0);
    g_signal_connect(R.unit, "changed", G_CALLBACK(on_unit), NULL);
    gtk_box_pack_start(GTK_BOX(tb), R.unit, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), lab(_("Sobremuestreo")), FALSE, FALSE, 8);
    R.ovs = gtk_spin_button_new_with_range(1, 100, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(R.ovs), 10);
    gtk_widget_set_tooltip_text(R.ovs, _("Paso de frecuencia = 1 / (N · duración de los datos)"));
    gtk_box_pack_start(GTK_BOX(tb), R.ovs, FALSE, FALSE, 0);
    R.zeros = gtk_check_button_new_with_label(_("Un cero por noche"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(R.zeros), TRUE);
    gtk_widget_set_tooltip_text(R.zeros, _("Con varias noches: Fourier ajusta un cero por noche junto con la curva (Harris); "
                                         "Lomb-Scargle y PDM centran cada noche en su promedio"));
    g_signal_connect_swapped(R.zeros, "toggled", G_CALLBACK(update_phase), NULL);
    gtk_box_pack_start(GTK_BOX(tb), R.zeros, FALSE, FALSE, 4);
    GtkWidget *calc = gtk_button_new_with_label(_("Calcular"));
    g_signal_connect(calc, "clicked", G_CALLBACK(on_compute), NULL);
    gtk_box_pack_start(GTK_BOX(tb), calc, FALSE, FALSE, 8);
    gtk_box_pack_start(GTK_BOX(tb), lab(_("Eje")), FALSE, FALSE, 4);
    R.xaxis = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.xaxis), _("Frecuencia"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.xaxis), _("Período"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(R.xaxis), 0);
    g_signal_connect(R.xaxis, "changed", G_CALLBACK(on_axis), NULL);
    gtk_box_pack_start(GTK_BOX(tb), R.xaxis, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), tb, FALSE, FALSE, 0);

    GtkWidget *hp = gtk_hpaned_new();
    GtkWidget *vp = gtk_vpaned_new();
    R.plot = pm_plot_new(500, 240);
    R.plot->interactive = 1;
    R.plot->on_click = on_plot_click;
    R.plot->on_pick = on_plot_pick;
    R.plot->on_rclick = on_plot_rclick;
    R.plot->no_legend = 1;
    R.phase = pm_plot_new(500, 200);
    R.phase->interactive = 1;
    R.phase->yinvert = 1;
    gtk_paned_pack1(GTK_PANED(vp), R.plot->area, TRUE, TRUE);
    gtk_paned_pack2(GTK_PANED(vp), R.phase->area, TRUE, TRUE);
    gtk_paned_pack1(GTK_PANED(hp), vp, TRUE, TRUE);

    GtkWidget *rv = gtk_vbox_new(FALSE, 4);
    R.store = gtk_list_store_new(PC_COLS, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    R.tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(R.store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(R.tv), TRUE);
    const char *h[] = { "#", _("P (d)"), _("P (h)"), _("f (1/d)"), _("Valor"), "FAP" };
    for (int c = 0; c < PC_COLS; c++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(h[c], r, "text", c, NULL);
        gtk_tree_view_column_set_resizable(col, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(R.tv), col);
    }
    gtk_widget_set_tooltip_text(R.tv, _("Los mejores picos. Doble clic: usar ese período en la curva de luz; clic derecho: más opciones. "
                                      "FAP: probabilidad de falsa alarma (solo Lomb-Scargle)"));
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(R.tv)), "changed", G_CALLBACK(on_row_sel), NULL);
    g_signal_connect(R.tv, "row-activated", G_CALLBACK(on_row_activated), NULL);
    g_signal_connect(R.tv, "button-press-event", G_CALLBACK(on_tv_press), NULL);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), R.tv);
    gtk_widget_set_size_request(sw, 320, -1);
    gtk_box_pack_start(GTK_BOX(rv), sw, TRUE, TRUE, 0);
    GtkWidget *use = gtk_button_new_with_label(_("Usar el elegido en la curva de luz"));
    g_signal_connect(use, "clicked", G_CALLBACK(on_use_btn), NULL);
    gtk_box_pack_start(GTK_BOX(rv), use, FALSE, FALSE, 0);
    GtkWidget *bh = gtk_hbox_new(TRUE, 4);
    GtkWidget *fit = gtk_button_new_with_label(_("Ajustar"));
    gtk_widget_set_tooltip_text(fit, _("Ver todo el periodograma (0 o doble clic en el gráfico)"));
    g_signal_connect(fit, "clicked", G_CALLBACK(on_fit), NULL);
    GtkWidget *png = gtk_button_new_with_label(_("Exportar…"));
    gtk_widget_set_tooltip_text(png, _("El periodograma en PNG o CSV"));
    g_signal_connect(png, "clicked", G_CALLBACK(on_png), NULL);
    gtk_box_pack_start(GTK_BOX(bh), fit, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(bh), png, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(rv), bh, FALSE, FALSE, 0);
    GtkWidget *tip = gtk_label_new(_("Una sola noche desde un sitio: cuidado con los alias de 1 día (f ± 1). En binarias "
                                     "eclipsantes y asteroides la curva tiene dos mínimos por ciclo: el período real suele ser 2P."));
    gtk_label_set_line_wrap(GTK_LABEL(tip), TRUE);
    gtk_widget_set_size_request(tip, 310, -1);
    gtk_misc_set_alignment(GTK_MISC(tip), 0, 0);
    gtk_box_pack_start(GTK_BOX(rv), tip, FALSE, FALSE, 4);
    gtk_paned_pack2(GTK_PANED(hp), rv, FALSE, TRUE);
    gtk_box_pack_start(GTK_BOX(vb), hp, TRUE, TRUE, 0);

    R.sel_lbl = lab("");
    gtk_box_pack_start(GTK_BOX(vb), R.sel_lbl, FALSE, FALSE, 0);
    R.busy_box = gtk_hbox_new(FALSE, 4);
    R.progress = gtk_progress_bar_new();
    GtkWidget *cancel = gtk_button_new_with_label(_("Cancelar"));
    g_signal_connect(cancel, "clicked", G_CALLBACK(on_cancel), NULL);
    gtk_box_pack_start(GTK_BOX(R.busy_box), R.progress, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(R.busy_box), cancel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), R.busy_box, FALSE, FALSE, 0);
    R.info = lab("");
    gtk_box_pack_start(GTK_BOX(vb), R.info, FALSE, FALSE, 0);
    GtkWidget *hint = lab(_("Clic en el periodograma: elegir el pico más cercano · clic derecho: llevarlo a la curva de luz "
                            "(P, 2P o P/2) · arrastrar: zoom · doble clic: ajustar"));
    gtk_label_set_ellipsize(GTK_LABEL(hint), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(vb), hint, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
    gtk_widget_hide(R.busy_box);
    int h0 = 700;
    gtk_paned_set_position(GTK_PANED(vp), (int)(h0 * 0.55));
}

void pm_period_window(GtkWindow *parent, const char *name, const double *t, const double *y, const double *e, int n,
                      const int *night, int nn, char (*labels)[24], PmUsePeriod use, void *data)
{
    if (R.busy) { gtk_window_present(GTK_WINDOW(R.win)); return; }
    int fresh = !R.win;
    if (fresh) build(parent);
    g_free(R.t); g_free(R.y); g_free(R.y0); g_free(R.e); g_free(R.night);
    R.n = n;
    R.t = g_memdup(t, sizeof(double) * (guint)(n ? n : 1));
    R.y = g_memdup(y, sizeof(double) * (guint)(n ? n : 1));
    R.y0 = g_memdup(y, sizeof(double) * (guint)(n ? n : 1));
    R.e = g_memdup(e, sizeof(double) * (guint)(n ? n : 1));
    if (nn > PM_NIGHTS_MAX) nn = PM_NIGHTS_MAX;
    R.nn = night && nn > 1 ? nn : 1;
    R.night = night && nn > 1 ? g_memdup(night, sizeof(int) * (guint)(n ? n : 1)) : NULL;
    for (int j = 0; j < R.nn; j++) snprintf(R.labels[j], sizeof R.labels[j], "%s", labels ? labels[j] : "");
    gtk_widget_set_sensitive(R.zeros, R.nn > 1);
    snprintf(R.name, sizeof R.name, "%s", name ? name : "");
    R.use = use;
    R.use_data = data;
    R.selP = NAN;
    /* Rango por defecto: de 2 veces la cadencia típica a la duración de los datos (máx. 30 d). */
    double span = span_days(), dt = median_dt();
    double pmin = isfinite(dt) ? fmax(2 * dt, 0.02) : 0.02, pmax = fmin(span > 0 ? span : 1, 30);
    if (pmax <= pmin) pmax = 2 * pmin;
    gtk_combo_box_set_active(GTK_COMBO_BOX(R.unit), pmax > 2 ? 1 : 0);
    double u = unit_days();
    char a[32], b[32];
    snprintf(a, sizeof a, "%.4g", pmin / u);
    snprintf(b, sizeof b, "%.4g", pmax / u);
    gtk_entry_set_text(GTK_ENTRY(R.pmin), a);
    gtk_entry_set_text(GTK_ENTRY(R.pmax), b);
    gtk_widget_show(R.win);
    gtk_window_present(GTK_WINDOW(R.win));
    while (gtk_events_pending()) gtk_main_iteration();
    compute();
}
