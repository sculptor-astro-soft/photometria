/* Photometria — ventana «Cúmulo»: diagrama color-magnitud, calibración con
 * un catálogo (APASS por VizieR o una tabla), isocrona superpuesta con
 * módulo de distancia y enrojecimiento, perfil radial con ajuste de King y
 * función de luminosidad.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "../core/cmd.h"
#include "../core/load.h"
#include "../core/platesolve.h"
#include "i18n.h"

#include <ctype.h>
#include <math.h>
#include <string.h>

#define NBAND 5
#define MAXISO 4000

static struct {
    GtkWidget *win, *img[NBAND], *ap, *nsig, *color, *magax, *isolated, *maxerr, *msg;
    GtkWidget *cal_lbl, *colterm, *dm, *ebv, *iso_lbl, *king_lim, *king_lbl, *nb;
    PmPlot *cmdp, *kingp, *lfp;
    PmDoc *docs[64];
    int ndocs;
    PmCmd c;
    int have;
    PmDoc *refdoc;
    int refw, refh;
    double *px, *py;              /* puntos del diagrama (para elegir una estrella) */
    int *pid, npts;
    /* isocrona: color intrínseco y magnitud absoluta */
    double iso_c[MAXISO], iso_m[MAXISO];
    int niso;
    char iso_name[256];
    int sel;
} K;

static const int band_order[NBAND] = { 0, 1, 2, 3, 4 };   /* B V R I L */

/* ---------- imágenes ---------- */

static PmDoc *row_doc(int b)
{
    int i = gtk_combo_box_get_active(GTK_COMBO_BOX(K.img[b])) - 1;
    if (i < 0 || i >= K.ndocs || !g_list_find(A.docs, K.docs[i])) return NULL;
    return K.docs[i];
}

static void refresh_docs(void)
{
    PmDoc *keep[NBAND];
    int any = 0;
    for (int b = 0; b < NBAND; b++) { keep[b] = row_doc(b); any |= keep[b] != NULL; }
    K.ndocs = 0;
    for (GList *l = A.docs; l && K.ndocs < 64; l = l->next) if (((PmDoc *)l->data)->img->nchan == 1) K.docs[K.ndocs++] = l->data;
    for (int b = 0; b < NBAND; b++) {
        GtkTreeModel *m = gtk_combo_box_get_model(GTK_COMBO_BOX(K.img[b]));
        while (gtk_tree_model_iter_n_children(m, NULL) > 0) gtk_combo_box_remove_text(GTK_COMBO_BOX(K.img[b]), 0);
        gtk_combo_box_append_text(GTK_COMBO_BOX(K.img[b]), _("(ninguna)"));
        int act = 0;
        for (int i = 0; i < K.ndocs; i++) {
            const PmImage *im = K.docs[i]->img;
            char f[32] = "", t[300];
            pm_header_get_str(im->hdr, "FILTER", f, sizeof f);
            snprintf(t, sizeof t, "%s%s%s%s", pm_image_name(im), f[0] ? "  [" : "", f, f[0] ? "]" : "");
            gtk_combo_box_append_text(GTK_COMBO_BOX(K.img[b]), t);
            if (K.docs[i] == keep[b]) act = i + 1;
            else if (!any && !act && pm_cmd_band_from_filter(f) == b) act = i + 1;
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(K.img[b]), act);
    }
}

static void set_msg(const char *t, int err)
{
    char *m = g_markup_printf_escaped(err ? "<span foreground='#c00000'>%s</span>" : "%s", t);
    gtk_label_set_markup(GTK_LABEL(K.msg), m);
    g_free(m);
}

/* ---------- ejes: colores y magnitudes posibles ---------- */

static int color_pair(int *a, int *b)
{
    char *t = gtk_combo_box_get_active_text(GTK_COMBO_BOX(K.color));
    if (!t) return -1;
    int ok = -1;
    for (int i = 0; i < NBAND && ok; i++)
        for (int j = 0; j < NBAND && ok; j++) {
            char n[16];
            snprintf(n, sizeof n, "%s−%s", pm_cmd_band_name(i), pm_cmd_band_name(j));
            if (!strcmp(t, n)) { *a = i; *b = j; ok = 0; }
        }
    g_free(t);
    return ok;
}

static int mag_band(void)
{
    char *t = gtk_combo_box_get_active_text(GTK_COMBO_BOX(K.magax));
    int r = -1;
    for (int i = 0; t && i < NBAND; i++) if (!strcmp(t, pm_cmd_band_name(i))) r = i;
    g_free(t);
    return r;
}

static void fill_axes(void)
{
    GtkTreeModel *m = gtk_combo_box_get_model(GTK_COMBO_BOX(K.color));
    while (gtk_tree_model_iter_n_children(m, NULL) > 0) gtk_combo_box_remove_text(GTK_COMBO_BOX(K.color), 0);
    m = gtk_combo_box_get_model(GTK_COMBO_BOX(K.magax));
    while (gtk_tree_model_iter_n_children(m, NULL) > 0) gtk_combo_box_remove_text(GTK_COMBO_BOX(K.magax), 0);
    int have[NBAND] = { 0 };
    for (int k = 0; k < K.c.nimg; k++) if (K.c.band[k] >= 0) have[K.c.band[k]] = 1;
    int nc = 0, def = 0, nm = 0, defm = 0;
    for (int i = 0; i < NBAND; i++)
        for (int j = i + 1; j < NBAND; j++) {
            if (!have[i] || !have[j]) continue;
            char n[16];
            /* L (sin filtro) va primero: L − R, L − B… */
            int a = j == 4 ? j : i, b = j == 4 ? i : j;
            snprintf(n, sizeof n, "%s−%s", pm_cmd_band_name(a), pm_cmd_band_name(b));
            gtk_combo_box_append_text(GTK_COMBO_BOX(K.color), n);
            if (i == 0 && j == 1) def = nc;
            nc++;
        }
    for (int i = 0; i < NBAND; i++) if (have[i]) {
        gtk_combo_box_append_text(GTK_COMBO_BOX(K.magax), pm_cmd_band_name(i));
        if (i == 1) defm = nm;
        nm++;
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(K.color), nc ? def : -1);
    gtk_combo_box_set_active(GTK_COMBO_BOX(K.magax), nm ? defm : -1);
}

/* ---------- dibujos ---------- */

static double star_mag(const PmCmdStar *s, int b) { return isfinite(s->cal[b]) ? s->cal[b] : s->inst[b]; }

static void hover(int series, int id, double x, double y, char *buf, size_t n, void *d)
{
    if (series > 1 || id < 0 || id >= K.c.n) { snprintf(buf, n, "%.3f  %.3f", x, y); return; }
    const PmCmdStar *s = &K.c.st[id];
    snprintf(buf, n, _("(%.1f, %.1f) · color %.3f · mag %.3f · a %.0f px del centro%s"), s->x + 0.5, s->y + 0.5, x, y, s->r,
             s->crowded ? _(" · con vecinas") : "");
}

static void center_on(int id)
{
    if (!K.refdoc || id < 0 || id >= K.c.n) return;
    const PmCmdStar *s = &K.c.st[id];
    for (GList *l = A.wins; l; l = l->next) {
        PmWin *w = l->data;
        if (w->doc != K.refdoc) continue;
        if (w->view.zoom < 1) pm_view_set_zoom(w, 1);
        double sx, sy;
        pm_image_to_view(w->doc->img, &w->view, s->x, s->y, &sx, &sy);
        pm_view_pan(w, sx - w->area->allocation.width / 2.0, sy - w->area->allocation.height / 2.0);
    }
}

static void pick(int series, int id, void *d)
{
    if (series > 1) return;
    K.sel = id;
    center_on(id);
}

static void draw_cmd(void)
{
    pm_plot_clear(K.cmdp);
    int a, b, mb = mag_band();
    if (!K.have || color_pair(&a, &b) || mb < 0) { pm_plot_redraw(K.cmdp); return; }
    int iso = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(K.isolated));
    double emax = gtk_spin_button_get_value(GTK_SPIN_BUTTON(K.maxerr));
    g_free(K.px); g_free(K.py); g_free(K.pid);
    K.px = g_new(double, K.c.n * 2 + 1); K.py = g_new(double, K.c.n * 2 + 1); K.pid = g_new(int, K.c.n * 2 + 1);
    int n0 = 0, n1 = K.c.n;   /* buenas al principio, las otras desde n1 */
    int nb = 0;
    for (int i = 0; i < K.c.n; i++) {
        const PmCmdStar *s = &K.c.st[i];
        double ma = star_mag(s, a), mbb = star_mag(s, b), m = star_mag(s, mb);
        if (!isfinite(ma) || !isfinite(mbb) || !isfinite(m) || s->saturated) continue;
        int good = !(iso && s->crowded) && s->err[a] < emax && s->err[b] < emax && s->err[mb] < emax;
        int k = good ? n0++ : n1 + nb++;
        K.px[k] = ma - mbb; K.py[k] = m; K.pid[k] = i;
    }
    int cal = K.c.calibrated[a] && K.c.calibrated[b] && K.c.calibrated[mb];
    pm_plot_set(K.cmdp, 0, K.px, K.py, n0, PM_PLOT_POINTS, 0.05, 0.05, 0.1, _("estrellas"));
    pm_plot_set_ids(K.cmdp, 0, K.pid);
    K.cmdp->s[0].size = 2;
    if (!iso || emax < 9) {
        pm_plot_set(K.cmdp, 1, K.px + n1, K.py + n1, nb, PM_PLOT_POINTS, 0.72, 0.72, 0.75, _("con vecinas o error grande"));
        pm_plot_set_ids(K.cmdp, 1, K.pid + n1);
        K.cmdp->s[1].size = 2;
    }
    /* isocrona corrida */
    if (K.niso > 1) {
        double dm = gtk_spin_button_get_value(GTK_SPIN_BUTTON(K.dm)), e = gtk_spin_button_get_value(GTK_SPIN_BUTTON(K.ebv));
        static double ix[MAXISO], iy[MAXISO];
        for (int i = 0; i < K.niso; i++) { ix[i] = K.iso_c[i] + e; iy[i] = K.iso_m[i] + dm; }
        pm_plot_set(K.cmdp, 2, ix, iy, K.niso, PM_PLOT_LINE, 0.85, 0.2, 0.1, K.iso_name);
    }
    char xl[64], yl[64];
    snprintf(xl, sizeof xl, "%s − %s%s", pm_cmd_band_name(a), pm_cmd_band_name(b), cal ? "" : _(" (instrumental)"));
    snprintf(yl, sizeof yl, "%s%s", pm_cmd_band_name(mb), cal ? "" : _(" (instrumental)"));
    pm_plot_labels(K.cmdp, xl, yl);
    K.cmdp->yinvert = 1;
    snprintf(K.cmdp->title, sizeof K.cmdp->title, "%s", _("Diagrama color-magnitud"));
    snprintf(K.cmdp->note, sizeof K.cmdp->note, _("%d estrellas (%d sin vecinas y con error < %.2f)"), n0 + nb, n0, emax);
    pm_plot_redraw(K.cmdp);
}

static void draw_lf(void)
{
    pm_plot_clear(K.lfp);
    int mb = mag_band();
    if (!K.have || mb < 0) { pm_plot_redraw(K.lfp); return; }
    double lo = INFINITY, hi = -INFINITY;
    for (int i = 0; i < K.c.n; i++) { double m = star_mag(&K.c.st[i], mb); if (isfinite(m)) { lo = fmin(lo, m); hi = fmax(hi, m); } }
    if (!(hi > lo)) { pm_plot_redraw(K.lfp); return; }
    static double x[200], y[200];
    double w = 0.25;
    int n = (int)((hi - lo) / w) + 1;
    if (n > 200) n = 200;
    for (int i = 0; i < n; i++) { x[i] = floor(lo / w) * w + (i + 0.5) * w; y[i] = 0; }
    for (int i = 0; i < K.c.n; i++) {
        double m = star_mag(&K.c.st[i], mb);
        if (!isfinite(m)) continue;
        int k = (int)((m - (x[0] - 0.5 * w)) / w);
        if (k >= 0 && k < n) y[k]++;
    }
    for (int i = 0; i < n; i++) y[i] = y[i] > 0 ? log10(y[i]) : NAN;
    pm_plot_set(K.lfp, 0, x, y, n, PM_PLOT_STEPS, 0.1, 0.3, 0.75, _("estrellas por 0.25 mag"));
    char xl[32];
    snprintf(xl, sizeof xl, "%s%s", pm_cmd_band_name(mb), K.c.calibrated[mb] ? "" : _(" (instrumental)"));
    pm_plot_labels(K.lfp, xl, _("log₁₀ N"));
    snprintf(K.lfp->title, sizeof K.lfp->title, "%s", _("Función de luminosidad"));
    snprintf(K.lfp->note, sizeof K.lfp->note, "%s", _("Donde deja de subir empieza a faltar lo débil (límite y estrellas encimadas)."));
    pm_plot_redraw(K.lfp);
}

static void draw_king(void)
{
    pm_plot_clear(K.kingp);
    int mb = mag_band();
    if (!K.have || mb < 0) { pm_plot_redraw(K.kingp); return; }
    double lim = gtk_spin_button_get_value(GTK_SPIN_BUTTON(K.king_lim));
    PmKing k;
    if (pm_cmd_king(&K.c, K.refw, K.refh, lim > 0 ? lim : NAN, mb, 18, &k) != 0) {
        gtk_label_set_text(GTK_LABEL(K.king_lbl), _("No alcanzan las estrellas para el perfil."));
        pm_plot_redraw(K.kingp);
        return;
    }
    static double r[64], d[64], e[64], mr[200], md[200];
    double sc = K.refdoc ? pm_arcsec_per_px(K.refdoc->img, NULL) : 0;
    double u = sc > 0 ? sc / 60 : 1;   /* minutos de arco o px */
    for (int i = 0; i < k.nb; i++) { r[i] = k.r[i] * u; d[i] = k.dens[i] > 0 ? log10(k.dens[i] / (u * u)) : NAN; e[i] = k.dens[i] > 0 ? 0.4343 * k.err[i] / k.dens[i] : NAN; }
    pm_plot_set(K.kingp, 0, r, d, k.nb, PM_PLOT_POINTS, 0.1, 0.3, 0.75, _("estrellas"));
    pm_plot_set_err(K.kingp, 0, e);
    K.kingp->show_err = 1;
    if (isfinite(k.rc)) {
        double rmax = k.r[k.nb - 1];
        for (int i = 0; i < 200; i++) { double rr = rmax * (i + 0.5) / 200; mr[i] = rr * u; md[i] = log10(fmax(pm_king_eval(&k, rr), 1e-12) / (u * u)); }
        pm_plot_set(K.kingp, 1, mr, md, 200, PM_PLOT_LINE, 0.85, 0.35, 0.05, _("King (1962)"));
    }
    pm_plot_labels(K.kingp, sc > 0 ? _("radio (′)") : _("radio (px)"), sc > 0 ? _("log₁₀ estrellas por ′²") : _("log₁₀ estrellas por px²"));
    snprintf(K.kingp->title, sizeof K.kingp->title, "%s", _("Perfil de densidad"));
    pm_plot_redraw(K.kingp);
    char t[400];
    if (sc > 0)
        snprintf(t, sizeof t, _("Centro (%.0f, %.0f) · radio del núcleo rc = %.1f ± %.1f px = %.2f′"), K.c.cx + 0.5, K.c.cy + 0.5, k.rc, k.rc_err, k.rc * u);
    else
        snprintf(t, sizeof t, _("Centro (%.0f, %.0f) · radio del núcleo rc = %.1f ± %.1f px"), K.c.cx + 0.5, K.c.cy + 0.5, k.rc, k.rc_err);
    size_t l = strlen(t);
    if (k.rt_free == 0) snprintf(t + l, sizeof t - l, "%s", _(" · radio de marea: fuera del campo"));
    else {
        char rt[40];
        snprintf(rt, sizeof rt, sc > 0 ? "%.1f′" : "%.0f px", k.rt * u);
        snprintf(t + l, sizeof t - l, k.rt_free == 1 ? _(" · radio de marea %s") : _(" · radio de marea %s (más allá del campo: extrapolado, poco confiable)"), rt);
    }
    gtk_label_set_text(GTK_LABEL(K.king_lbl), t);
}

static void redraw_all(void) { draw_cmd(); draw_lf(); draw_king(); }
static void on_view(GtkWidget *w, gpointer d) { redraw_all(); }

static void iso_label(void)
{
    if (K.niso < 2) { gtk_label_set_text(GTK_LABEL(K.iso_lbl), _("Sin isocrona")); return; }
    double dm = gtk_spin_button_get_value(GTK_SPIN_BUTTON(K.dm)), e = gtk_spin_button_get_value(GTK_SPIN_BUTTON(K.ebv));
    int a, b, mb = mag_band();
    char t[300];
    if (!color_pair(&a, &b) && a == 0 && b == 1 && mb == 1) {
        /* A_V = 3.1·E(B−V) (Cardelli, Clayton y Mathis 1989) */
        double mu0 = dm - 3.1 * e, d = pow(10, mu0 / 5 + 1);
        snprintf(t, sizeof t, _("A_V = %.2f · (m−M)₀ = %.2f · distancia %.0f pc (%.0f años luz)"), 3.1 * e, mu0, d, d * 3.2616);
    } else snprintf(t, sizeof t, "%s", _("La distancia se calcula con B−V y V (A_V = 3.1·E(B−V))"));
    gtk_label_set_text(GTK_LABEL(K.iso_lbl), t);
}

static void on_iso(GtkWidget *w, gpointer d) { iso_label(); draw_cmd(); }

/* ---------- medir ---------- */

static void on_measure(GtkButton *bt, gpointer d)
{
    PmImage *imgs[NBAND];
    int band[NBAND], n = 0, ref = -1;
    for (int b = 0; b < NBAND; b++) {
        PmDoc *doc = row_doc(b);
        if (!doc) continue;
        imgs[n] = doc->img;
        band[n] = b;
        if (b == 1 || (ref < 0 && b != 4)) { ref = n; K.refdoc = doc; }
        n++;
    }
    if (n < 2) { set_msg(_("Hacen falta imágenes en al menos dos filtros."), 1); return; }
    if (ref < 0) { ref = 0; K.refdoc = row_doc(band[0]); }
    PmCmdParams p;
    pm_cmd_defaults(&p);
    p.ap = gtk_spin_button_get_value(GTK_SPIN_BUTTON(K.ap));
    p.nsigma = gtk_spin_button_get_value(GTK_SPIN_BUTTON(K.nsig));
    if (A.cfg.saturation > 0) p.satlevel = A.cfg.saturation;
    if (K.have) pm_cmd_free(&K.c);
    char msg[400];
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(K.win->window, cur);
    gdk_cursor_unref(cur);
    while (gtk_events_pending()) gtk_main_iteration();
    K.have = pm_cmd_measure(imgs, band, n, ref, &p, &K.c, msg, sizeof msg) == 0;
    gdk_window_set_cursor(K.win->window, NULL);
    if (!K.have) { set_msg(msg, 1); return; }
    K.refw = imgs[ref]->w;
    K.refh = imgs[ref]->h;
    K.sel = -1;
    int nc = 0;
    for (int i = 0; i < K.c.n; i++) nc += K.c.st[i].crowded;
    char t[300];
    snprintf(t, sizeof t, _("%d estrellas medidas en %d filtros (%d con vecinas). Referencia: %s."), K.c.n, n, nc, pm_cmd_band_name(band[ref]));
    set_msg(t, 0);
    gtk_label_set_text(GTK_LABEL(K.cal_lbl), _("Sin calibrar: magnitudes instrumentales."));
    fill_axes();
    redraw_all();
    pm_log("cmd", "imagenes=%d estrellas=%d ref=%s", n, K.c.n, K.refdoc && K.refdoc->img->path ? K.refdoc->img->path : "-");
}

/* ---------- calibración ---------- */

static void calibrate_with(PmCmdCat *cat, int ncat, const char *src)
{
    int a, b;
    if (color_pair(&a, &b) || a == 4 || b == 4) { a = 0; b = 1; }   /* el color del término: B−V si se puede */
    char msg[600];
    int ct = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(K.colterm));
    if (pm_cmd_calibrate(&K.c, cat, ncat, a, b, 2.0, ct, msg, sizeof msg) != 0) { gtk_label_set_text(GTK_LABEL(K.cal_lbl), msg); return; }
    char t[800];
    snprintf(t, sizeof t, _("Con %s (%d estrellas del catálogo en el campo). Por filtro, m_inst − M = zp + k·(%s−%s):\n%s"),
             src, ncat, pm_cmd_band_name(a), pm_cmd_band_name(b), msg);
    gtk_label_set_text(GTK_LABEL(K.cal_lbl), t);
    pm_log("cmd_cal", "fuente=%s %s", src, msg);
    redraw_all();
}

/* Tabla de texto: columnas por nombre (x, y o ra, dec, y B V R I o Bmag…). */
static void on_cat_csv(GtkButton *bt, gpointer d)
{
    if (!K.have) { set_msg(_("Primero medí las estrellas."), 1); return; }
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Catálogo de estrellas (CSV)"), GTK_WINDOW(K.win), GTK_FILE_CHOOSER_ACTION_OPEN,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    char *path = NULL;
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!path) return;
    char *txt = NULL;
    if (!g_file_get_contents(path, &txt, NULL, NULL)) { g_free(path); return; }
    char **lines = g_strsplit(txt, "\n", -1);
    int col[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };   /* x y ra dec B V R I */
    PmCmdCat *cat = g_new0(PmCmdCat, g_strv_length(lines) + 1);
    int ncat = 0, header = 0, need_wcs = 0;
    for (int li = 0; lines[li]; li++) {
        char *l = g_strstrip(lines[li]);
        if (!*l || *l == '#') continue;
        char **f = g_strsplit_set(l, ",;\t", -1);
        if (!header) {
            for (int k = 0; f[k]; k++) {
                char *h = g_ascii_strdown(g_strstrip(f[k]), -1);
                if (!strcmp(h, "x")) col[0] = k;
                else if (!strcmp(h, "y")) col[1] = k;
                else if (!strncmp(h, "ra", 2)) col[2] = k;
                else if (!strncmp(h, "dec", 3) || !strncmp(h, "de", 2)) col[3] = k;
                else if (!strcmp(h, "b") || !strcmp(h, "bmag")) col[4] = k;
                else if (!strcmp(h, "v") || !strcmp(h, "vmag")) col[5] = k;
                else if (!strcmp(h, "r") || !strcmp(h, "rmag") || !strcmp(h, "rc")) col[6] = k;
                else if (!strcmp(h, "i") || !strcmp(h, "imag") || !strcmp(h, "ic")) col[7] = k;
                g_free(h);
            }
            header = 1;
            need_wcs = col[0] < 0 && col[2] >= 0;
            g_strfreev(f);
            continue;
        }
        int nf = (int)g_strv_length(f);
        PmCmdCat *c = &cat[ncat];
        for (int bb = 0; bb < PM_CMD_NB; bb++) c->mag[bb] = NAN;
        int ok = 1;
        if (need_wcs) {
            if (col[2] >= nf || col[3] >= nf) ok = 0;
            else ok = pm_sky2pix(K.refdoc->img, g_ascii_strtod(f[col[2]], NULL), g_ascii_strtod(f[col[3]], NULL), &c->x, &c->y) == 0;
        } else if (col[0] >= 0 && col[1] >= 0 && col[0] < nf && col[1] < nf) {
            c->x = g_ascii_strtod(f[col[0]], NULL) - 0.5;   /* FITS → memoria */
            c->y = g_ascii_strtod(f[col[1]], NULL) - 0.5;
        } else ok = 0;
        for (int bb = 0; bb < 4; bb++)
            if (col[4 + bb] >= 0 && col[4 + bb] < nf && *g_strstrip(f[col[4 + bb]])) c->mag[bb] = g_ascii_strtod(f[col[4 + bb]], NULL);
        g_strfreev(f);
        if (ok) ncat++;
    }
    g_strfreev(lines);
    g_free(txt);
    if (need_wcs && !ncat) set_msg(_("El catálogo tiene RA y Dec pero la imagen no tiene WCS: resolvé la placa (Ctrl+P) o usá x, y."), 1);
    else {
        char *base = g_path_get_basename(path);
        calibrate_with(cat, ncat, base);
        g_free(base);
    }
    g_free(cat);
    g_free(path);
}

/* APASS DR9 por VizieR: B y V de Johnson; R de Cousins desde r' e i'
 * (Jordi, Grebel y Ammon 2006: R − r = −0.153·(r − i) − 0.117). */
static void on_cat_apass(GtkButton *bt, gpointer d)
{
    if (!K.have || !K.refdoc) { set_msg(_("Primero medí las estrellas."), 1); return; }
    const PmImage *img = K.refdoc->img;
    double ra, dec, ra1, dec1;
    if (pm_pix2sky(img, img->w / 2.0, img->h / 2.0, &ra, &dec) != 0) {
        set_msg(_("Para APASS la imagen de referencia necesita WCS: resolvé la placa (Analizar → Resolver placa, Ctrl+P)."), 1);
        return;
    }
    pm_pix2sky(img, 0, 0, &ra1, &dec1);
    double rad = 0;
    {
        double c = sin(dec * M_PI / 180) * sin(dec1 * M_PI / 180) + cos(dec * M_PI / 180) * cos(dec1 * M_PI / 180) * cos((ra - ra1) * M_PI / 180);
        rad = acos(fmin(1, c)) * 180 / M_PI * 60 * 1.05;
    }
    char server[128] = "vizier.cds.unistra.fr";
    {
        char *cp = g_build_filename(g_get_user_config_dir(), "photometria", "astrometria.conf", NULL);
        GKeyFile *k = g_key_file_new();
        if (g_key_file_load_from_file(k, cp, G_KEY_FILE_NONE, NULL)) {
            char *s = g_key_file_get_string(k, "catalogo", "vizier", NULL);
            if (s && *s) snprintf(server, sizeof server, "%s", s);
            g_free(s);
        }
        g_key_file_free(k);
        g_free(cp);
    }
    char url[600];
    snprintf(url, sizeof url, "https://%s/viz-bin/asu-tsv?-source=II/336/apass9&-c=%.6f%%20%s%.6f&-c.rm=%.2f"
             "&-out=RAJ2000,DEJ2000,Bmag,Vmag,r'mag,i'mag&-out.max=50000", server, ra, dec < 0 ? "-" : "%2B", fabs(dec), rad);
    char *argv[] = { "curl", "-s", "-f", "-L", "--max-time", "60", url, NULL };
    char *out = NULL;
    int st = 0;
    set_msg(_("Bajando APASS de VizieR…"), 0);
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(K.win->window, cur);
    gdk_cursor_unref(cur);
    while (gtk_events_pending()) gtk_main_iteration();
    gboolean ok = g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, &st, NULL);
    gdk_window_set_cursor(K.win->window, NULL);
    if (!ok || st != 0 || !out || !*out) { set_msg(_("No se pudo bajar APASS (¿hay conexión y curl?)."), 1); g_free(out); return; }
    char **lines = g_strsplit(out, "\n", -1);
    PmCmdCat *cat = g_new0(PmCmdCat, g_strv_length(lines) + 1);
    int ncat = 0;
    for (int i = 0; lines[i]; i++) {
        char *l = lines[i];
        if (!*l || *l == '#' || *l == '-' || isalpha((unsigned char)*l)) continue;
        char **f = g_strsplit(l, "\t", -1);
        if (g_strv_length(f) >= 6) {
            /* RAJ2000 y DEJ2000 vienen en grados o en sexagesimal según el servidor */
            double r2 = g_ascii_strtod(f[0], NULL), d2 = g_ascii_strtod(f[1], NULL);
            if (strchr(f[0], ' ')) {
                double h, m, s, dd, dm, ds;
                if (sscanf(f[0], "%lf %lf %lf", &h, &m, &s) == 3) r2 = 15 * (h + m / 60 + s / 3600);
                if (sscanf(f[1], "%lf %lf %lf", &dd, &dm, &ds) == 3) d2 = (f[1][0] == '-' ? -1 : 1) * (fabs(dd) + dm / 60 + ds / 3600);
            }
            PmCmdCat *c = &cat[ncat];
            for (int bb = 0; bb < PM_CMD_NB; bb++) c->mag[bb] = NAN;
            char *e;
            double B = g_ascii_strtod(f[2], &e); if (e == f[2]) B = NAN;
            double V = g_ascii_strtod(f[3], &e); if (e == f[3]) V = NAN;
            double rr = g_ascii_strtod(f[4], &e); if (e == f[4]) rr = NAN;
            double ii = g_ascii_strtod(f[5], &e); if (e == f[5]) ii = NAN;
            c->mag[0] = B; c->mag[1] = V;
            c->mag[2] = isfinite(rr) && isfinite(ii) ? rr - 0.153 * (rr - ii) - 0.117 : NAN;
            if (pm_sky2pix(img, r2, d2, &c->x, &c->y) == 0 && c->x >= 0 && c->y >= 0 && c->x < img->w && c->y < img->h) ncat++;
        }
        g_strfreev(f);
    }
    g_strfreev(lines);
    g_free(out);
    if (ncat < 3) set_msg(_("APASS no tiene estrellas suficientes en este campo."), 1);
    else calibrate_with(cat, ncat, "APASS DR9");
    g_free(cat);
}

/* ---------- isocrona ---------- */

static void on_iso_load(GtkButton *bt, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Isocrona (color y magnitud absoluta)"), GTK_WINDOW(K.win), GTK_FILE_CHOOSER_ACTION_OPEN,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    GtkWidget *note = gtk_label_new(_("Texto con dos columnas: color intrínseco y magnitud absoluta (por ejemplo (B−V)₀ y M_V).\n"
                                      "Las tablas de PARSEC o MIST sirven guardando esas dos columnas; las líneas con # se ignoran."));
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(fc), note);
    char *path = NULL;
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!path) return;
    char *txt = NULL;
    K.niso = 0;
    if (g_file_get_contents(path, &txt, NULL, NULL)) {
        char **lines = g_strsplit(txt, "\n", -1);
        for (int i = 0; lines[i] && K.niso < MAXISO; i++) {
            char *l = g_strstrip(lines[i]);
            if (!*l || *l == '#') continue;
            char **f = g_strsplit_set(l, " ,;\t", -1);
            double v[2];
            int nv = 0;
            for (int k = 0; f[k] && nv < 2; k++) {
                if (!*f[k]) continue;
                char *e;
                double x = g_ascii_strtod(f[k], &e);
                if (e != f[k]) v[nv++] = x;
            }
            g_strfreev(f);
            if (nv == 2) { K.iso_c[K.niso] = v[0]; K.iso_m[K.niso] = v[1]; K.niso++; }
        }
        g_strfreev(lines);
        g_free(txt);
    }
    char *base = g_path_get_basename(path);
    snprintf(K.iso_name, sizeof K.iso_name, "%s", base);
    g_free(base);
    g_free(path);
    iso_label();
    draw_cmd();
}

/* ---------- exportar ---------- */

static void on_export(GtkButton *bt, gpointer d)
{
    if (!K.have) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Guardar la tabla de estrellas"), GTK_WINDOW(K.win), GTK_FILE_CHOOSER_ACTION_SAVE,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "cumulo.csv");
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        FILE *f = fopen(p, "w");
        if (f) {
            fprintf(f, "x,y,r_px,con_vecinas,saturada");
            for (int b = 0; b < NBAND; b++) fprintf(f, ",%s_inst,%s_err,%s", pm_cmd_band_name(b), pm_cmd_band_name(b), pm_cmd_band_name(b));
            fprintf(f, "\n");
            for (int i = 0; i < K.c.n; i++) {
                const PmCmdStar *s = &K.c.st[i];
                fprintf(f, "%.2f,%.2f,%.1f,%d,%d", s->x + 0.5, s->y + 0.5, s->r, s->crowded, s->saturated);
                for (int b = 0; b < NBAND; b++) fprintf(f, ",%.4f,%.4f,%.4f", s->inst[b], s->err[b], s->cal[b]);
                fprintf(f, "\n");
            }
            fclose(f);
            pm_status(1, _("Tabla guardada en %s"), p);
        }
        g_free(p);
    }
    gtk_widget_destroy(fc);
}

/* ---------- construcción ---------- */

static GtkWidget *spin(double lo, double hi, double st, int dg, double v, const char *tip, GCallback cb)
{
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, st);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), dg);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), v);
    if (tip) gtk_widget_set_tooltip_text(s, tip);
    if (cb) g_signal_connect(s, "value-changed", cb, NULL);
    return s;
}

static GtkWidget *frame(const char *t, GtkWidget *child)
{
    GtkWidget *f = gtk_frame_new(t);
    gtk_container_set_border_width(GTK_CONTAINER(child), 4);
    gtk_container_add(GTK_CONTAINER(f), child);
    return f;
}

static GtkWidget *wlabel(void)
{
    GtkWidget *l = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_selectable(GTK_LABEL(l), TRUE);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0);
    gtk_widget_set_size_request(l, 300, -1);
    return l;
}

static void build(void)
{
    K.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(K.win), _("Cúmulo: diagrama color-magnitud — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(K.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(K.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(K.win), 1060, 720);
    g_signal_connect(K.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *hp = gtk_hpaned_new();
    gtk_container_add(GTK_CONTAINER(K.win), hp);
    GtkWidget *lv = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(lv), 4);

    /* imágenes por filtro */
    GtkWidget *t = gtk_table_new(NBAND, 2, FALSE);
    for (int b = 0; b < NBAND; b++) {
        gtk_table_attach(GTK_TABLE(t), gtk_label_new(pm_cmd_band_name(band_order[b])), 0, 1, (guint)b, (guint)b + 1, GTK_FILL, 0, 4, 1);
        K.img[b] = gtk_combo_box_new_text();
        gtk_widget_set_size_request(K.img[b], 250, -1);
        gtk_widget_set_tooltip_text(K.img[b], _("Se eligen solas por el FILTER (Blue, Green y Red de las ruedas SBIG cuentan como B, V y R; L es sin filtro)"));
        gtk_table_attach(GTK_TABLE(t), K.img[b], 1, 2, (guint)b, (guint)b + 1, GTK_FILL | GTK_EXPAND, 0, 0, 1);
    }
    GtkWidget *iv = gtk_vbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(iv), t, FALSE, FALSE, 0);
    GtkWidget *ph = gtk_hbox_new(FALSE, 3);
    K.ap = spin(0.8, 4, 0.1, 1, 1.5, _("Radio de la apertura en FWHM de cada imagen; chico en cúmulos densos"), NULL);
    K.nsig = spin(2, 50, 0.5, 1, 5, _("Umbral de detección en σ del fondo (en la imagen de referencia)"), NULL);
    gtk_box_pack_start(GTK_BOX(ph), gtk_label_new(_("Apertura")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ph), K.ap, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ph), gtk_label_new(_("Umbral σ")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ph), K.nsig, FALSE, FALSE, 0);
    GtkWidget *go = gtk_button_new_with_label(_("Medir"));
    g_signal_connect(go, "clicked", G_CALLBACK(on_measure), NULL);
    gtk_box_pack_end(GTK_BOX(ph), go, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(iv), ph, FALSE, FALSE, 0);
    K.msg = wlabel();
    gtk_box_pack_start(GTK_BOX(iv), K.msg, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lv), frame(_("Imágenes"), iv), FALSE, FALSE, 0);

    /* ejes */
    GtkWidget *ax = gtk_table_new(4, 2, FALSE);
    K.color = gtk_combo_box_new_text();
    g_signal_connect(K.color, "changed", G_CALLBACK(on_iso), NULL);
    K.magax = gtk_combo_box_new_text();
    g_signal_connect(K.magax, "changed", G_CALLBACK(on_view), NULL);
    gtk_table_attach(GTK_TABLE(ax), gtk_label_new(_("Color")), 0, 1, 0, 1, GTK_FILL, 0, 4, 1);
    gtk_table_attach(GTK_TABLE(ax), K.color, 1, 2, 0, 1, GTK_FILL | GTK_EXPAND, 0, 0, 1);
    gtk_table_attach(GTK_TABLE(ax), gtk_label_new(_("Magnitud")), 0, 1, 1, 2, GTK_FILL, 0, 4, 1);
    gtk_table_attach(GTK_TABLE(ax), K.magax, 1, 2, 1, 2, GTK_FILL | GTK_EXPAND, 0, 0, 1);
    K.isolated = gtk_check_button_new_with_label(_("Destacar las que no tienen vecinas"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(K.isolated), TRUE);
    gtk_widget_set_tooltip_text(K.isolated, _("En negro las estrellas sin vecinas cerca; en gris las que comparten luz con otra (en el centro de un globular son casi todas)"));
    g_signal_connect(K.isolated, "toggled", G_CALLBACK(on_view), NULL);
    gtk_table_attach(GTK_TABLE(ax), K.isolated, 0, 2, 2, 3, GTK_FILL, 0, 4, 1);
    K.maxerr = spin(0.01, 9, 0.01, 2, 0.1, _("Error máximo en cada filtro para destacarla (mag)"), G_CALLBACK(on_view));
    gtk_table_attach(GTK_TABLE(ax), gtk_label_new(_("Error máx.")), 0, 1, 3, 4, GTK_FILL, 0, 4, 1);
    gtk_table_attach(GTK_TABLE(ax), K.maxerr, 1, 2, 3, 4, GTK_FILL, 0, 0, 1);
    gtk_box_pack_start(GTK_BOX(lv), frame(_("Diagrama"), ax), FALSE, FALSE, 0);

    /* calibración */
    GtkWidget *cv = gtk_vbox_new(FALSE, 3);
    GtkWidget *ch = gtk_hbox_new(TRUE, 3);
    GtkWidget *b1 = gtk_button_new_with_label(_("APASS en línea"));
    gtk_widget_set_tooltip_text(b1, _("B y V de Johnson y R de Cousins (desde r′ e i′); hace falta el WCS de la placa"));
    g_signal_connect(b1, "clicked", G_CALLBACK(on_cat_apass), NULL);
    GtkWidget *b2 = gtk_button_new_with_label(_("Tabla CSV…"));
    gtk_widget_set_tooltip_text(b2, _("Columnas x, y (píxeles FITS de la referencia) o ra, dec, y las magnitudes B, V, R, I"));
    g_signal_connect(b2, "clicked", G_CALLBACK(on_cat_csv), NULL);
    gtk_box_pack_start(GTK_BOX(ch), b1, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(ch), b2, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(cv), ch, FALSE, FALSE, 0);
    K.colterm = gtk_check_button_new_with_label(_("Término de color"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(K.colterm), TRUE);
    gtk_widget_set_tooltip_text(K.colterm, _("Lleva filtros que no son exactamente los estándar (como los RGB) al sistema de Johnson-Cousins"));
    gtk_box_pack_start(GTK_BOX(cv), K.colterm, FALSE, FALSE, 0);
    K.cal_lbl = wlabel();
    gtk_box_pack_start(GTK_BOX(cv), K.cal_lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lv), frame(_("Calibración"), cv), FALSE, FALSE, 0);

    /* isocrona */
    GtkWidget *iso = gtk_vbox_new(FALSE, 3);
    GtkWidget *il = gtk_button_new_with_label(_("Cargar isocrona…"));
    g_signal_connect(il, "clicked", G_CALLBACK(on_iso_load), NULL);
    gtk_box_pack_start(GTK_BOX(iso), il, FALSE, FALSE, 0);
    GtkWidget *ih = gtk_hbox_new(FALSE, 3);
    K.dm = spin(-5, 30, 0.05, 2, 13.5, _("Módulo de distancia aparente (m − M), con la extinción"), G_CALLBACK(on_iso));
    K.ebv = spin(-0.5, 3, 0.01, 2, 0.12, _("Enrojecimiento: corre la isocrona en color"), G_CALLBACK(on_iso));
    gtk_box_pack_start(GTK_BOX(ih), gtk_label_new("(m−M)"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ih), K.dm, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ih), gtk_label_new("E(color)"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ih), K.ebv, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(iso), ih, FALSE, FALSE, 0);
    K.iso_lbl = wlabel();
    gtk_box_pack_start(GTK_BOX(iso), K.iso_lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lv), frame(_("Isocrona"), iso), FALSE, FALSE, 0);

    GtkWidget *ex = gtk_button_new_with_label(_("Guardar la tabla…"));
    g_signal_connect(ex, "clicked", G_CALLBACK(on_export), NULL);
    gtk_box_pack_start(GTK_BOX(lv), ex, FALSE, FALSE, 0);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(sw), lv);
    gtk_widget_set_size_request(sw, 340, -1);
    gtk_paned_pack1(GTK_PANED(hp), sw, FALSE, FALSE);

    /* gráficos */
    K.nb = gtk_notebook_new();
    K.cmdp = pm_plot_new(600, 560);
    K.cmdp->interactive = 1;
    K.cmdp->on_pick = pick;
    K.cmdp->hover_text = hover;
    gtk_widget_set_tooltip_text(K.cmdp->area, _("Arrastrar: acercar · doble clic: todo · clic en una estrella: mostrarla en la imagen"));
    gtk_notebook_append_page(GTK_NOTEBOOK(K.nb), K.cmdp->area, gtk_label_new(_("Color-magnitud")));
    GtkWidget *kv = gtk_vbox_new(FALSE, 4);
    K.kingp = pm_plot_new(600, 480);
    gtk_box_pack_start(GTK_BOX(kv), K.kingp->area, TRUE, TRUE, 0);
    GtkWidget *kh = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(kh), gtk_label_new(_("Más brillantes que")), FALSE, FALSE, 4);
    K.king_lim = spin(0, 30, 0.25, 2, 0, _("Solo estrellas más brillantes que esta magnitud (0 = las 2500 más brillantes): las débiles faltan en el centro"), G_CALLBACK(on_view));
    gtk_box_pack_start(GTK_BOX(kh), K.king_lim, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(kv), kh, FALSE, FALSE, 0);
    K.king_lbl = wlabel();
    gtk_widget_set_size_request(K.king_lbl, 560, -1);
    gtk_box_pack_start(GTK_BOX(kv), K.king_lbl, FALSE, FALSE, 4);
    gtk_notebook_append_page(GTK_NOTEBOOK(K.nb), kv, gtk_label_new(_("Perfil (King)")));
    K.lfp = pm_plot_new(600, 480);
    gtk_notebook_append_page(GTK_NOTEBOOK(K.nb), K.lfp->area, gtk_label_new(_("Función de luminosidad")));
    gtk_paned_pack2(GTK_PANED(hp), K.nb, TRUE, FALSE);
    gtk_widget_show_all(hp);
    iso_label();
}

void pm_cumulo_window(void)
{
    if (!K.win) build();
    refresh_docs();
    gtk_widget_show(K.win);
    gtk_window_present(GTK_WINDOW(K.win));
}
