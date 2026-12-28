/* Photometria — ventana "Fotometría diferencial": curva de luz de una o más
 * variables sobre una serie de cientos de cuadros, sin cargarlos.
 *
 * Flujo: lista de imágenes (la misma serie de la ventana Serie) → alinear
 * (transformaciones sin remuestrear) → recorrer los cuadros de a uno, o en
 * blink, en un solo marco que muestra cada cuadro llevado a la referencia
 * → marcar variable, comparaciones y chequeo con clics → medir todo (cada
 * cuadro se lee una vez) → revisar cuadro a cuadro dónde quedaron las
 * aperturas y corregir a mano las que se perdieron → curva, CSV y AAVSO.
 * En memoria hay un solo cuadro completo a la vez.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "i18n.h"
#include "../core/diffphot.h"
#include "../core/load.h"
#include "../core/stats.h"
#include "../core/airmass.h"
#include "../core/period.h"
#include "../core/platesolve.h"
#include "../core/timescale.h"

#include <gdk/gdkkeysyms.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const int SPEEDS[] = { 1, 2, 5, 10 };

static struct {
    GtkWidget *win, *view, *ftv, *stv, *busy_box, *progress, *info, *frame_lbl, *slider;
    GtkWidget *method, *psfr, *weights, *diam, *height;
    GtkWidget *role[5], *fix, *calib, *aligned, *play, *speed, *ap, *apunit, *gap, *width, *search, *sat, *contrast;
    GtkWidget *lat, *lon;
    GtkListStore *fstore, *sstore, *estore;
    GtkWidget *etv, *eview;        /* estrellas a borrar y «Ver sin ellas» */
    int esel;
    PmImage *clean;                /* el cuadro mostrado sin las estrellas a borrar (para ver) */
    /* Ventana aparte de la curva de luz. */
    GtkWidget *cwin, *xaxis, *lower, *errbars, *warnpts, *cstats;
    GtkWidget *cpaned, *per, *t0, *per_h, *cycles, *forder;
    PmPlot *plot, *cplot;
    double *cx_cache;              /* x de cada cuadro en el eje elegido (para los saltos) */
    /* Otras noches (curvas .pmcurve) y la de esta serie. */
    struct { PmCurve c; int visible; double off; } ext[PM_NIGHTS_MAX - 1];
    int next, cur_visible;
    double cur_off;
    double xbase;                  /* origen del eje x en HJD con varias noches */
    double auto_t0;                /* época por defecto (el primer dato) si el campo T0 está vacío */
    int multi;                     /* hay otras noches a la vista */
    GtkWidget *ntv, *autozero;
    /* Asteroide: geometría de esta noche, tiempo de luz y magnitudes reducidas. */
    GtkWidget *ast_box, *ast_r, *ast_d, *ast_a, *ast_ltc, *ast_red;
    GtkListStore *nstore;
    PmDiffPhot dp;
    int cur;                       /* cuadro mostrado */
    PmImage *img;                  /* ese cuadro, completo (el único en memoria) */
    int img_i;
    cairo_surface_t *surf;
    double zoom, cx, cy;           /* vista en coordenadas de la referencia */
    int fitted;
    int sel;                       /* estrella elegida */
    guint timer;
    int busy, cancel, updating;
    int pressed, moved;
    double px0, py0, pcx, pcy;
} D;

enum { FC_N, FC_EXCL, FC_TIME, FC_AM, FC_FWHM, FC_STATE, FC_DM, FC_WARN, FC_FG, FC_COLS };
enum { SC_ROLE, SC_NAME, SC_X, SC_Y, SC_CAT, SC_HERE, SC_FG, SC_COLS };

static PmSeries *S(void) { return pm_series_shared(); }

static void refresh_all(void);
static void show_frame(int i);
static void update_curve(void);
static void curve_cursor(void);
static void open_curve(void);
static void on_periodogram(GtkButton *b, gpointer d);
static GtkWidget *btn(const char *label, const char *tip, GCallback cb);
static GtkWidget *framed(const char *t, GtkWidget *w);

/* ---------- colores y nombres ---------- */

static void role_rgb(int role, double *r, double *g, double *b)
{
    if (role == PM_DP_VAR) { *r = 1.0; *g = 0.35; *b = 0.2; }
    else if (role == PM_DP_COMP) { *r = 0.25; *g = 0.9; *b = 0.35; }
    else { *r = 0.35; *g = 0.65; *b = 1.0; }
}

static const char *role_name(int r) { return r == PM_DP_VAR ? _("Variable") : r == PM_DP_COMP ? _("Comparación") : _("Chequeo"); }

static void flags_text(unsigned char f, char *o, size_t n)
{
    o[0] = 0;
    if (!f) { snprintf(o, n, "—"); return; }
    if (f & PM_DPF_LOST) snprintf(o + strlen(o), n - strlen(o), "%s", _("perdida "));
    if (f & PM_DPF_SAT) snprintf(o + strlen(o), n - strlen(o), "%s", _("saturada "));
    if (f & PM_DPF_EDGE) snprintf(o + strlen(o), n - strlen(o), "%s", _("borde "));
    if (f & PM_DPF_MANUAL) snprintf(o + strlen(o), n - strlen(o), "%s", _("a mano "));
    if (f & PM_DPF_BLEND) snprintf(o + strlen(o), n - strlen(o), "%s", _("mezclada "));
    if (!o[0]) snprintf(o, n, (f & PM_DPF_OK) ? "ok" : "—");
}

/* ---------- sincronía con la serie ---------- */

static void sync_tables(void)
{
    if (D.dp.nframes != S()->n) pm_dp_resize(&D.dp, S()->n);
    if (D.cur >= S()->n) D.cur = S()->n - 1;
}

static int frame_ready(int i)
{
    PmSeries *s = S();
    return i >= 0 && i < s->n && (i == s->ref || s->f[i].state == PM_FR_OK);
}

static void get_masters(const PmMasters **m, PmCalibParams *cp, PmCalibParams **pcp)
{
    *m = NULL;
    *pcp = NULL;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.calib)) && pm_calib_current(m, cp) == 0) *pcp = cp;
}

/* ---------- parámetros ---------- */

static void read_params(void)
{
    PmDpParams *p = &D.dp.p;
    p->ap_fwhm = gtk_combo_box_get_active(GTK_COMBO_BOX(D.apunit)) == 0;
    p->ap = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.ap));
    p->gap = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.gap));
    p->width = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.width));
    p->search = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.search));
    p->saturation = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.sat));
    p->method = gtk_combo_box_get_active(GTK_COMBO_BOX(D.method)) == 1 ? PM_DP_PSF : PM_DP_APERTURE;
    p->psf_r = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.psfr));
    p->weights = gtk_combo_box_get_active(GTK_COMBO_BOX(D.weights)) == 1 ? PM_DP_W_BROEG : PM_DP_W_ERR;
    p->diam = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.diam));
    p->height = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.height));
}

static void write_params(void)
{
    D.updating++;
    PmDpParams *p = &D.dp.p;
    gtk_combo_box_set_active(GTK_COMBO_BOX(D.apunit), p->ap_fwhm ? 0 : 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.ap), p->ap);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.gap), p->gap);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.width), p->width);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.search), p->search);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.sat), p->saturation);
    gtk_combo_box_set_active(GTK_COMBO_BOX(D.method), p->method == PM_DP_PSF ? 1 : 0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.psfr), p->psf_r > 0 ? p->psf_r : 1.5);
    gtk_combo_box_set_active(GTK_COMBO_BOX(D.weights), p->weights == PM_DP_W_BROEG ? 1 : 0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.diam), p->diam);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.height), p->height);
    D.updating--;
}

/* Pesos, diámetro y altura: solo cambian cómo se arma la curva, no hace falta medir de nuevo. */
static void on_curve_param(GtkWidget *w, gpointer d)
{
    if (D.updating) return;
    read_params();
    refresh_all();
}

static void on_param(GtkWidget *w, gpointer d)
{
    if (D.updating) return;
    read_params();
    int any = 0;
    for (int i = 0; i < D.dp.nframes; i++) any |= D.dp.done[i];
    if (any) {
        pm_dp_forget(&D.dp);
        pm_status(1, _("Cambiaron las aperturas: las mediciones se borraron; medí de nuevo."));
        refresh_all();
    }
    gtk_widget_queue_draw(D.view);
}

/* ---------- el cuadro mostrado ---------- */

static void build_surface(void)
{
    if (D.surf) { cairo_surface_destroy(D.surf); D.surf = NULL; }
    PmImage *img = D.img;
    if (D.clean) { pm_image_free(D.clean); D.clean = NULL; }
    if (img && D.eview && D.dp.ner && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.eview)) && (D.cur == S()->ref || frame_ready(D.cur))
        && (D.clean = pm_image_copy(img))) {
        PmPsfModel pm = D.cur < D.dp.nframes && D.dp.done[D.cur] ? D.dp.psf[D.cur] : (PmPsfModel){ 0 };
        int nb = 0, n = pm_dp_clean_image(&D.dp, S(), D.cur, D.clean, &pm, NULL, &nb);
        pm_status(1, _("Estrellas restadas en este cuadro: %d (PSF: FWHM %.2f px, forma medida con %d estrellas)%s"), n, pm.fwhm, pm.nstars,
                  nb ? _(" · alguna está tapada por un móvil: medí la serie para usar su flujo de los demás cuadros") : "");
        img = D.clean;
    }
    if (!img) return;
    int c = img->nchan == 3 ? 1 : 0;
    PmStats st;
    pm_stats_image(img, c, &st);
    double k = gtk_spin_button_get_value(GTK_SPIN_BUTTON(D.contrast));
    double lo = st.bg - 2 * st.bg_sigma, hi = st.bg + k * fmax(st.bg_sigma, 1e-3);
    if (!(hi > lo)) hi = lo + 1;
    D.surf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, img->w, img->h);
    if (cairo_surface_status(D.surf) != CAIRO_STATUS_SUCCESS) { cairo_surface_destroy(D.surf); D.surf = NULL; return; }
    unsigned char *px = cairo_image_surface_get_data(D.surf);
    int stride = cairo_image_surface_get_stride(D.surf);
    const float *p = pm_plane(img, c);
    double inv = 1 / (hi - lo);
    for (int y = 0; y < img->h; y++) {
        guint32 *row = (guint32 *)(px + (size_t)(img->h - 1 - y) * stride);   /* fila 1 abajo, como la vista */
        const float *src = p + (size_t)y * img->w;
        for (int x = 0; x < img->w; x++) {
            double t = isnan(src[x]) ? 0 : (src[x] - lo) * inv;
            t = t < 0 ? 0 : t > 1 ? 1 : sqrt(t);
            unsigned v = (unsigned)(t * 255 + 0.5);
            row[x] = A.night ? (v << 16) : (v << 16) | (v << 8) | v;
        }
    }
    cairo_surface_mark_dirty(D.surf);
}

static void load_current(void)
{
    if (D.img && D.img_i == D.cur) return;
    if (D.img) { pm_image_free(D.img); D.img = NULL; }
    D.img_i = -1;
    if (D.cur < 0 || D.cur >= S()->n) { build_surface(); return; }
    const PmMasters *m;
    PmCalibParams cp, *pcp;
    get_masters(&m, &cp, &pcp);
    char msg[600];
    D.img = pm_series_load_frame(S(), D.cur, m, pcp, msg, sizeof msg);
    if (!D.img) pm_status(1, "%s: %s", S()->f[D.cur].name, msg);
    else D.img_i = D.cur;
    build_surface();
}

/* Transformación del cuadro mostrado al marco de la vista. */
static PmXform view_xf(void)
{
    PmXform t;
    pm_xform_identity(&t);
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.aligned)) && frame_ready(D.cur) && D.cur != S()->ref) t = S()->f[D.cur].xf;
    return t;
}

static void ref_to_screen(double X, double Y, double *sx, double *sy)
{
    int W = D.view->allocation.width, H = D.view->allocation.height;
    *sx = W / 2.0 + D.zoom * (X - D.cx);
    *sy = H / 2.0 - D.zoom * (Y - D.cy);
}

static void screen_to_ref(double sx, double sy, double *X, double *Y)
{
    int W = D.view->allocation.width, H = D.view->allocation.height;
    *X = D.cx + (sx - W / 2.0) / D.zoom;
    *Y = D.cy - (sy - H / 2.0) / D.zoom;
}

/* Del cuadro (memoria) a la pantalla y al revés. */
static void frame_to_screen(double x, double y, double *sx, double *sy)
{
    PmXform t = view_xf();
    double X, Y;
    pm_xform_apply(&t, x, y, &X, &Y);
    ref_to_screen(X, Y, sx, sy);
}

static int screen_to_frame(double sx, double sy, double *x, double *y)
{
    PmXform t = view_xf(), inv;
    if (pm_xform_invert(&t, &inv)) return 0;
    double X, Y;
    screen_to_ref(sx, sy, &X, &Y);
    pm_xform_apply(&inv, X, Y, x, y);
    return 1;
}

static void fit_view(void)
{
    PmSeries *s = S();
    if (!s->n || s->ref < 0) return;
    int W = D.view->allocation.width, H = D.view->allocation.height;
    double w = s->f[s->ref].w, h = s->f[s->ref].h;
    if (W < 10 || H < 10 || w < 1 || h < 1) return;
    D.zoom = 0.98 * fmin(W / w, H / h);
    D.cx = w / 2;
    D.cy = h / 2;
    D.fitted = 1;
}

static double frame_rap(int i)
{
    if (i >= 0 && i < D.dp.nframes && isfinite(D.dp.rap[i])) return D.dp.rap[i];
    double f = (i >= 0 && i < S()->n) ? S()->f[i].fwhm : NAN;
    if (!(f > 0.5 && f < 50)) f = 3;
    double r = D.dp.p.ap_fwhm ? D.dp.p.ap * f : D.dp.p.ap;
    return r < 1.5 ? 1.5 : r;
}

static gboolean view_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    int W = wd->allocation.width, H = wd->allocation.height;
    cairo_set_source_rgb(cr, 0.12, 0.12, 0.14);
    cairo_paint(cr);
    PmSeries *s = S();
    if (!s->n) {
        cairo_set_source_rgb(cr, 0.75, 0.75, 0.75);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 13);
        const char *t = _("Agregá las imágenes con «Imágenes…» y alinealas con «Alinear».");
        cairo_text_extents_t te;
        cairo_text_extents(cr, t, &te);
        cairo_move_to(cr, (W - te.width) / 2, H / 2);
        cairo_show_text(cr, t);
        cairo_destroy(cr);
        return TRUE;
    }
    if (!D.fitted) fit_view();
    if (D.surf && D.img) {
        PmXform t = view_xf();
        int h = D.img->h;
        /* superficie (u, v) → cuadro (x = u, y = h − v) → referencia (t) → pantalla */
        cairo_matrix_t M;
        cairo_matrix_init(&M, D.zoom * t.a, -D.zoom * t.d, -D.zoom * t.b, D.zoom * t.e,
                          W / 2.0 + D.zoom * (t.b * h + t.c - D.cx), H / 2.0 - D.zoom * (t.e * h + t.f - D.cy));
        cairo_save(cr);
        cairo_transform(cr, &M);
        cairo_set_source_surface(cr, D.surf, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), D.zoom >= 2 ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_GOOD);
        cairo_paint(cr);
        cairo_restore(cr);
    }
    /* Las aperturas: dónde quedaron (medidas) o dónde se esperan. */
    int i = D.cur;
    double rap = frame_rap(i), rin = rap + D.dp.p.gap, rout = rin + D.dp.p.width;
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 12);
    for (int k = 0; k < D.dp.nst; k++) {
        double x, y;
        unsigned char fl = 0;
        int measured = i < D.dp.nframes && D.dp.done[i];
        if (measured) {
            PmDpMeas *m = pm_dp_meas(&D.dp, i, k);
            fl = m->flags;
            if (!fl) continue;
            x = m->x; y = m->y;
        } else if (!pm_dp_predict(&D.dp, s, i, k, &x, &y)) continue;
        double sx, sy, r, g, b;
        frame_to_screen(x, y, &sx, &sy);
        role_rgb(D.dp.st[k].role, &r, &g, &b);
        if (D.dp.st[k].moving) { r = 0.95; g = 0.4; b = 0.95; }
        if (A.night) { r = 0.9; g = b = 0; }
        if (D.dp.st[k].moving && isfinite(D.dp.st[k].t2)) {
            /* La traza del móvil entre sus dos puntos (en la referencia). */
            PmDpStar *st = &D.dp.st[k];
            PmXform t = view_xf(), inv;
            double a[2][2] = { { st->x, st->y }, { st->x2, st->y2 } }, q[2][2];
            int ok = 1;
            for (int z = 0; z < 2; z++) {
                /* referencia → cuadro mostrado → pantalla (la vista ya lleva el cuadro a la referencia si «Alineada») */
                double fx = a[z][0], fy = a[z][1];
                if (D.cur != s->ref && frame_ready(D.cur)) { if (pm_xform_invert(&s->f[D.cur].xf, &inv)) { ok = 0; break; } pm_xform_apply(&inv, a[z][0], a[z][1], &fx, &fy); }
                frame_to_screen(fx, fy, &q[z][0], &q[z][1]);
            }
            (void)t;
            if (ok) {
                double dsh[] = { 2, 4 };
                cairo_save(cr);
                cairo_set_source_rgba(cr, r, g, b, 0.7);
                cairo_set_line_width(cr, 1);
                cairo_set_dash(cr, dsh, 2, 0);
                cairo_move_to(cr, q[0][0], q[0][1]);
                cairo_line_to(cr, q[1][0], q[1][1]);
                cairo_stroke(cr);
                cairo_restore(cr);
            }
        }
        cairo_set_source_rgb(cr, r, g, b);
        cairo_set_line_width(cr, k == D.sel ? 2.4 : 1.3);
        double dash[] = { 4, 3 };
        if (!measured) cairo_set_dash(cr, dash, 2, 0);
        cairo_new_path(cr);
        cairo_arc(cr, sx, sy, fmax(3, rap * D.zoom), 0, 2 * M_PI);
        cairo_stroke(cr);
        cairo_set_dash(cr, dash, 2, 0);
        cairo_set_line_width(cr, 0.8);
        cairo_new_path(cr);
        cairo_arc(cr, sx, sy, fmax(5, rin * D.zoom), 0, 2 * M_PI);
        cairo_stroke(cr);
        cairo_new_path(cr);
        cairo_arc(cr, sx, sy, fmax(7, rout * D.zoom), 0, 2 * M_PI);
        cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0);
        if (fl & (PM_DPF_LOST | PM_DPF_SAT | PM_DPF_EDGE | PM_DPF_BLEND)) {   /* problema: cruz roja */
            cairo_set_source_rgb(cr, 1, 0.1, 0.1);
            cairo_set_line_width(cr, 2);
            double q = fmax(6, rap * D.zoom) + 3;
            cairo_move_to(cr, sx - q, sy - q); cairo_line_to(cr, sx + q, sy + q);
            cairo_move_to(cr, sx + q, sy - q); cairo_line_to(cr, sx - q, sy + q);
            cairo_stroke(cr);
            cairo_set_source_rgb(cr, r, g, b);
        }
        if (fl & PM_DPF_MANUAL) { cairo_rectangle(cr, sx - 2, sy - 2, 4, 4); cairo_fill(cr); }
        cairo_move_to(cr, sx + fmax(7, rout * D.zoom) * 0.75 + 2, sy - fmax(7, rout * D.zoom) * 0.75);
        cairo_show_text(cr, D.dp.st[k].name);
    }
    /* Estrellas a borrar: círculo con una cruz. */
    for (int j = 0; j < D.dp.ner; j++) {
        double x, y, sx, sy;
        if (!pm_dp_erase_pos(&D.dp, s, i, D.img_i == i ? D.img : NULL, j, &x, &y)) continue;
        frame_to_screen(x, y, &sx, &sy);
        double q = fmax(6, 1.2 * rap * D.zoom);
        cairo_set_source_rgb(cr, A.night ? 0.9 : 1.0, A.night ? 0 : 0.55, 0);
        cairo_set_line_width(cr, j == D.esel ? 2.4 : 1.3);
        cairo_new_path(cr);
        cairo_arc(cr, sx, sy, q, 0, 2 * M_PI);
        cairo_stroke(cr);
        double z = q * 0.7;
        cairo_move_to(cr, sx - z, sy - z); cairo_line_to(cr, sx + z, sy + z);
        cairo_move_to(cr, sx + z, sy - z); cairo_line_to(cr, sx - z, sy + z);
        cairo_stroke(cr);
        cairo_move_to(cr, sx + q * 0.75 + 2, sy - q * 0.75);
        cairo_show_text(cr, D.dp.er[j].name);
    }
    /* Rótulo del cuadro. */
    if (i >= 0 && i < s->n) {
        PmFrame *f = &s->f[i];
        char t[400];
        const char *T = strchr(f->date, 'T');
        snprintf(t, sizeof t, "%d / %d   %s   %s%s%s", i + 1, s->n, f->name, T ? T + 1 : f->date,
                 i == s->ref ? _("   · referencia") : "", f->excluded ? _("   · EXCLUIDO") : "");
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 12);
        cairo_set_source_rgba(cr, 0, 0, 0, 0.55);
        cairo_text_extents_t te;
        cairo_text_extents(cr, t, &te);
        cairo_rectangle(cr, 6, 6, te.x_advance + 12, 20);
        cairo_fill(cr);
        cairo_set_source_rgb(cr, A.night ? 0.9 : 1, A.night ? 0 : 1, A.night ? 0 : 1);
        cairo_move_to(cr, 12, 21);
        cairo_show_text(cr, t);
        if (!frame_ready(i)) {
            cairo_set_source_rgb(cr, 1, 0.4, 0.3);
            cairo_move_to(cr, 12, 40);
            cairo_show_text(cr, f->state == PM_FR_FAILED ? f->why : _("sin alinear: usá «Alinear»"));
        }
    }
    cairo_destroy(cr);
    return TRUE;
}

/* ---------- listas ---------- */

static void set_frame_row(GtkTreeIter *it, int i, const double *mv)
{
    PmSeries *s = S();
    PmFrame *f = &s->f[i];
    char tm[24] = "—", am[16] = "—", fw[24] = "—", dm[24] = "", warn[96] = "";
    const char *T = strchr(f->date, 'T');
    if (f->date[0]) snprintf(tm, sizeof tm, "%.8s", T ? T + 1 : f->date);
    if (isfinite(f->airmass)) snprintf(am, sizeof am, "%.3f", f->airmass);
    if (isfinite(f->fwhm)) snprintf(fw, sizeof fw, "%.2f", f->fwhm);
    const char *state = i == s->ref ? _("referencia") : f->state == PM_FR_OK ? _("alineado") : f->state == PM_FR_FAILED ? _("falla") : _("pendiente");
    if (mv && isfinite(mv[i])) snprintf(dm, sizeof dm, "%.4f", mv[i]);
    if (i < D.dp.nframes && D.dp.done[i]) {
        for (int k = 0; k < D.dp.nst; k++) {
            unsigned char fl = pm_dp_meas(&D.dp, i, k)->flags;
            if (fl & (PM_DPF_LOST | PM_DPF_SAT | PM_DPF_EDGE | PM_DPF_BLEND) || !(fl & PM_DPF_OK)) {
                char ft[48];
                flags_text(fl, ft, sizeof ft);
                size_t L = strlen(warn);
                if (L < sizeof warn - 20) snprintf(warn + L, sizeof warn - L, "%s%s %s", L ? ", " : "", D.dp.st[k].name, ft);
            }
        }
    }
    const char *fg = f->excluded ? "#999999" : warn[0] ? "#c04000" : f->state == PM_FR_FAILED ? "#b00000" : i == s->ref ? "#0040a0" : "#000000";
    gtk_list_store_set(D.fstore, it, FC_N, i + 1, FC_EXCL, f->excluded, FC_TIME, tm, FC_AM, am, FC_FWHM, fw, FC_STATE, state,
                       FC_DM, dm, FC_WARN, warn, FC_FG, fg, -1);
}

static int first_var(void)
{
    for (int k = 0; k < D.dp.nst; k++) if (D.dp.st[k].role == PM_DP_VAR) return k;
    return -1;
}

static void refill_frames(void)
{
    PmSeries *s = S();
    D.updating++;
    double *mv = NULL;
    int v = first_var();
    if (v >= 0 && s->n) {
        mv = g_new(double, s->n);
        double *e = g_new(double, s->n);
        pm_dp_curve(&D.dp, s, v, mv, e, NULL);
        g_free(e);
    }
    GtkTreeModel *mdl = GTK_TREE_MODEL(D.fstore);
    int rows = gtk_tree_model_iter_n_children(mdl, NULL);
    if (rows != s->n) {
        gtk_list_store_clear(D.fstore);
        for (int i = 0; i < s->n; i++) { GtkTreeIter it; gtk_list_store_append(D.fstore, &it); set_frame_row(&it, i, mv); }
    } else {
        GtkTreeIter it;
        int i = 0;
        for (gboolean ok = gtk_tree_model_get_iter_first(mdl, &it); ok; ok = gtk_tree_model_iter_next(mdl, &it)) set_frame_row(&it, i++, mv);
    }
    g_free(mv);
    D.updating--;
}

static void refill_stars(void)
{
    D.updating++;
    gtk_list_store_clear(D.sstore);
    int i = D.cur;
    for (int k = 0; k < D.dp.nst; k++) {
        PmDpStar *st = &D.dp.st[k];
        char x[24], y[24], cat[24] = "", here[64] = "—";
        snprintf(x, sizeof x, "%.1f", st->x + 0.5);
        snprintf(y, sizeof y, "%.1f", st->y + 0.5);
        if (isfinite(st->cat)) snprintf(cat, sizeof cat, "%.3f", st->cat);
        if (i >= 0 && i < D.dp.nframes && D.dp.done[i]) flags_text(pm_dp_meas(&D.dp, i, k)->flags, here, sizeof here);
        double r, g, b;
        role_rgb(st->role, &r, &g, &b);
        char fg[16];
        snprintf(fg, sizeof fg, "#%02x%02x%02x", (int)(r * 160), (int)(g * 160), (int)(b * 160));
        GtkTreeIter it;
        gtk_list_store_append(D.sstore, &it);
        gtk_list_store_set(D.sstore, &it, SC_ROLE, st->moving ? (isfinite(st->t2) ? _("Móvil") : _("Móvil (falta 2.º punto)")) : role_name(st->role), SC_NAME, st->name, SC_X, x, SC_Y, y, SC_CAT, cat,
                           SC_HERE, here, SC_FG, fg, -1);
    }
    if (D.sel >= 0 && D.sel < D.dp.nst) {
        GtkTreePath *p = gtk_tree_path_new_from_indices(D.sel, -1);
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(D.stv)), p);
        gtk_tree_path_free(p);
    }
    D.updating--;
}

static void refill_erase(void)
{
    if (!D.estore) return;
    D.updating++;
    gtk_list_store_clear(D.estore);
    for (int j = 0; j < D.dp.ner; j++) {
        PmDpErase *e = &D.dp.er[j];
        char x[24], y[24], ra[32] = "—", dec[32] = "—", ref[32] = "";
        snprintf(x, sizeof x, "%.1f", e->x + 0.5);
        snprintf(y, sizeof y, "%.1f", e->y + 0.5);
        if (isfinite(e->ra)) { pm_fmt_ra(e->ra, ra, sizeof ra); pm_fmt_dec(e->dec, dec, sizeof dec); }
        if (isfinite(D.dp.eref[j])) snprintf(ref, sizeof ref, "%.0f", D.dp.eref[j]);
        GtkTreeIter it;
        gtk_list_store_append(D.estore, &it);
        gtk_list_store_set(D.estore, &it, 0, e->name, 1, x, 2, y, 3, ra, 4, dec, 5, ref, -1);
    }
    if (D.esel >= 0 && D.esel < D.dp.ner) {
        GtkTreePath *p = gtk_tree_path_new_from_indices(D.esel, -1);
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(D.etv)), p);
        gtk_tree_path_free(p);
    }
    D.updating--;
}

static void update_info(void)
{
    PmSeries *s = S();
    int al = 0, ex = 0, me = 0;
    for (int i = 0; i < s->n; i++) {
        al += frame_ready(i);
        ex += s->f[i].excluded;
        me += i < D.dp.nframes && D.dp.done[i];
    }
    int nv = 0, nc = 0, nk = 0;
    for (int k = 0; k < D.dp.nst; k++) { nv += D.dp.st[k].role == PM_DP_VAR; nc += D.dp.st[k].role == PM_DP_COMP; nk += D.dp.st[k].role == PM_DP_CHECK; }
    char t[400];
    snprintf(t, sizeof t, _("%d cuadros · %d alineados · %d excluidos · %d medidos   |   %d variables, %d comparaciones, %d chequeo%s"),
             s->n, al, ex, me, nv, nc, nk, nc ? "" : _("   — marcá al menos una comparación"));
    gtk_label_set_text(GTK_LABEL(D.info), t);
}

static void refresh_all(void)
{
    sync_tables();
    refill_frames();
    refill_stars();
    refill_erase();
    update_curve();
    update_info();
    gtk_widget_queue_draw(D.view);
}

/* ---------- curva ---------- */

static double jd0_of(void)
{
    for (int i = 0; i < S()->n; i++) if (isfinite(S()->f[i].jd)) return floor(S()->f[i].jd - 0.5) + 0.5;
    return NAN;
}

static int xmode(void) { return D.xaxis ? gtk_combo_box_get_active(GTK_COMBO_BOX(D.xaxis)) : 0; }

static int cur_moving(void)
{
    for (int k = 0; k < D.dp.nst; k++) if (D.dp.st[k].role == PM_DP_VAR) return D.dp.st[k].moving;
    return 0;
}

static double entry_num(GtkWidget *e)
{
    if (!e) return NAN;
    const char *t = gtk_entry_get_text(GTK_ENTRY(e));
    char *end;
    double v = g_ascii_strtod(t, &end);
    return end != t ? v : NAN;
}

static int ast_ltc(void) { return D.ast_ltc && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.ast_ltc)); }
static int ast_red(void) { return D.ast_red && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.ast_red)); }

/* Corrección a magnitud reducida: 5 log10(r·Δ) (0 si falta algo o no se pidió). */
static double red_mag(double r, double delta) { return (ast_red() && r > 0 && delta > 0) ? 5 * log10(r * delta) : 0; }
static double cur_red(void) { return cur_moving() ? red_mag(entry_num(D.ast_r), entry_num(D.ast_d)) : 0; }

static int any_moving(void)
{
    if (cur_moving()) return 1;
    for (int j = 0; j < D.next; j++) if (D.ext[j].visible && D.ext[j].c.moving) return 1;
    return 0;
}

/* Tiempo y magnitud de un punto de otra noche (los móviles en JD, con tiempo de luz y reducidas si se pide). */
static double ext_t(int j, int k)
{
    PmCurve *c = &D.ext[j].c;
    if (!c->moving) return c->hjd[k];
    return c->jd[k] - (ast_ltc() ? pm_light_time(c->delta) : 0);
}

static double ext_y(int j, int k)
{
    PmCurve *c = &D.ext[j].c;
    return c->y[k] - (c->moving ? red_mag(c->r, c->delta) : 0);
}

/* Tiempo del cuadro i para la curva: HJD para estrellas; para un móvil, JD
 * (con tiempo de luz si se pide: la corrección heliocéntrica no le corresponde). */
static double hjd_of(int i)
{
    PmSeries *s = S();
    if (i < 0 || i >= s->n || !isfinite(s->f[i].jd)) return NAN;
    if (cur_moving()) return s->f[i].jd - (ast_ltc() ? pm_light_time(entry_num(D.ast_d)) : 0);
    PmFrame *r = &s->f[s->ref >= 0 ? s->ref : 0];
    double hc = pm_helio_correction(s->f[i].jd, r->ra, r->dec);
    return s->f[i].jd + (isfinite(hc) ? hc : 0);
}

/* Período y época de la ventana de la curva (NaN si no hay). */
static double cur_period(void)
{
    if (!D.per) return NAN;
    double P = g_ascii_strtod(gtk_entry_get_text(GTK_ENTRY(D.per)), NULL);
    return P > 0 ? P : NAN;
}

static double cur_t0(void)
{
    if (!D.t0) return NAN;
    const char *t = gtk_entry_get_text(GTK_ENTRY(D.t0));
    char *end;
    double v = g_ascii_strtod(t, &end);
    return end != t ? v : NAN;
}

/* La época que usan a la vez los puntos y el ajuste: la del campo o, si está
 * vacío, el primer dato a la vista. */
static double eff_t0(void)
{
    double T0 = cur_t0();
    return isfinite(T0) ? T0 : (isfinite(D.auto_t0) ? D.auto_t0 : 0);
}

static int phase_mode(void) { return xmode() == 4 && isfinite(cur_period()); }

/* Abscisa del cuadro i: 0 hora UT (h desde la 0 h UT de la noche), 1 HJD − día, 2 JD − día, 3 número de cuadro, 4 fase. */
static double tx(int i, double jd0)
{
    PmSeries *s = S();
    int mode = xmode();
    if (mode == 4) {
        double P = cur_period(), T0 = eff_t0(), h = hjd_of(i);
        if (isfinite(P) && isfinite(h)) return pm_phase(h, P, isfinite(T0) ? T0 : 0);
        mode = 0;
    }
    if ((mode == 3 && !D.multi) || !isfinite(jd0) || !isfinite(s->f[i].jd)) return i + 1;
    if (mode == 1) {
        double h = hjd_of(i);
        return h - (D.multi ? D.xbase : floor(jd0));
    }
    if (D.multi && mode != 2) { double h = hjd_of(i); return isfinite(h) ? h - D.xbase : NAN; }
    if (mode == 2) return s->f[i].jd - (D.multi ? D.xbase : floor(jd0));
    return (s->f[i].jd - jd0) * 24;
}

static int cmp_dbl(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static double quantile(double *v, int n, double q)
{
    if (n <= 0) return NAN;
    qsort(v, (size_t)n, sizeof(double), cmp_dbl);
    double t = q * (n - 1);
    int k = (int)t;
    return k + 1 < n ? v[k] + (t - k) * (v[k + 1] - v[k]) : v[n - 1];
}

static int frame_warn(int i)
{
    if (i < 0 || i >= D.dp.nframes || !D.dp.done[i]) return 0;
    for (int k = 0; k < D.dp.nst; k++) {
        unsigned char fl = pm_dp_meas(&D.dp, i, k)->flags;
        if (fl & (PM_DPF_LOST | PM_DPF_SAT | PM_DPF_EDGE | PM_DPF_BLEND)) return 1;
    }
    return 0;
}

enum { LOW_CHECK, LOW_COMPS, LOW_AIRMASS, LOW_FWHM, LOW_BG, LOW_TRANSP, LOW_RESID, LOW_PSF, LOW_QFIT };

static const double PALETTE[8][3] = {
    { 0.85, 0.30, 0.10 }, { 0.55, 0.10, 0.60 }, { 0.10, 0.55, 0.20 }, { 0.15, 0.40, 0.85 },
    { 0.75, 0.55, 0.00 }, { 0.00, 0.60, 0.65 }, { 0.60, 0.30, 0.20 }, { 0.40, 0.40, 0.40 } };

/* ---------- varias noches ---------- */

static const double NCOL[8][3] = {
    { 0.85, 0.30, 0.10 }, { 0.15, 0.40, 0.85 }, { 0.10, 0.55, 0.20 }, { 0.55, 0.10, 0.60 },
    { 0.75, 0.55, 0.00 }, { 0.00, 0.60, 0.65 }, { 0.60, 0.30, 0.20 }, { 0.40, 0.40, 0.40 } };

static int ext_visible(void)
{
    for (int j = 0; j < D.next; j++) if (D.ext[j].visible) return 1;
    return 0;
}

static void cur_night_label(char *o, size_t n)
{
    PmSeries *s = S();
    o[0] = 0;
    for (int i = 0; i < s->n; i++) if (isfinite(s->f[i].jd)) { pm_night_label(s->f[i].jd, o, n); return; }
    snprintf(o, n, "%s", _("esta serie"));
}

/* Todos los puntos de la primera variable a la vista: esta serie y las otras
 * noches. src ≥ 0: cuadro de esta serie; src < 0: −1 − (noche·2²⁰ + punto).
 * night: índice compacto (0 = la primera noche a la vista, la de referencia). */
static int gather_nights(double **pt, double **py, double **pe, int **pn, int **psrc, char (*labels)[24], int *pnn, int *map)
{
    PmSeries *s = S();
    int cap = s->n;
    for (int j = 0; j < D.next; j++) if (D.ext[j].visible) cap += D.ext[j].c.n;
    double *t = g_new(double, cap ? cap : 1), *y = g_new(double, cap ? cap : 1), *e = g_new(double, cap ? cap : 1);
    int *ni = g_new(int, cap ? cap : 1), *src = g_new(int, cap ? cap : 1), n = 0, nn = 0;
    int v0 = first_var();
    if (D.cur_visible && v0 >= 0 && s->n && D.dp.nframes == s->n) {
        double *mv = g_new(double, s->n), *ev = g_new(double, s->n);
        pm_dp_curve(&D.dp, s, v0, mv, ev, NULL);
        int any = 0;
        for (int i = 0; i < s->n; i++) {
            double h = hjd_of(i);
            if (!isfinite(mv[i]) || !isfinite(h)) continue;
            t[n] = h; y[n] = mv[i] - cur_red(); e[n] = ev[i]; ni[n] = nn; src[n] = i; n++; any = 1;
        }
        if (any) { if (labels) cur_night_label(labels[nn], 24); if (map) map[nn] = -1; nn++; }
        g_free(mv); g_free(ev);
    }
    for (int j = 0; j < D.next && nn < PM_NIGHTS_MAX; j++) {
        if (!D.ext[j].visible) continue;
        PmCurve *c = &D.ext[j].c;
        for (int k = 0; k < c->n; k++) { t[n] = ext_t(j, k); y[n] = ext_y(j, k); e[n] = c->e[k]; ni[n] = nn; src[n] = -1 - ((j << 20) | k); n++; }
        if (labels) snprintf(labels[nn], 24, "%s", c->night);
        if (map) map[nn] = j;
        nn++;
    }
    *pt = t; *py = y; *pe = e; *pn = ni; *psrc = src; *pnn = nn;
    return n;
}

/* Cero aplicado a una noche (−1 = esta serie). */
static double night_off(int j) { return j < 0 ? D.cur_off : D.ext[j].off; }

enum { NC_VIS, NC_COLOR, NC_NAME, NC_N, NC_OFF, NC_IDX, NC_COLS };

static void refill_nights(void)
{
    if (!D.nstore) return;
    gtk_list_store_clear(D.nstore);
    char lab[24], cnt[16], off[24];
    int col = 0;
    PmSeries *s = S();
    int v0 = first_var(), q = 0;
    if (v0 >= 0 && D.dp.nframes == s->n) for (int i = 0; i < s->n; i++) q += D.dp.done[i] && !s->f[i].excluded;
    cur_night_label(lab, sizeof lab);
    for (int j = -1; j < D.next; j++) {
        GtkTreeIter it;
        gtk_list_store_append(D.nstore, &it);
        const double *c = NCOL[col++ % 8];
        char hex[16], name[64];
        snprintf(hex, sizeof hex, "#%02x%02x%02x", (int)(c[0] * 255), (int)(c[1] * 255), (int)(c[2] * 255));
        if (j < 0) { snprintf(name, sizeof name, _("%s (esta serie)"), lab); snprintf(cnt, sizeof cnt, "%d", q); }
        else { snprintf(name, sizeof name, "%s · %s", D.ext[j].c.night, D.ext[j].c.star); snprintf(cnt, sizeof cnt, "%d", D.ext[j].c.n); }
        snprintf(off, sizeof off, "%+.4f", night_off(j));
        gtk_list_store_set(D.nstore, &it, NC_VIS, j < 0 ? D.cur_visible : D.ext[j].visible, NC_COLOR, hex, NC_NAME, name,
                           NC_N, cnt, NC_OFF, off, NC_IDX, j, -1);
    }
}

/* Dos ciclos de fase: cada punto se repite en x + 1. */
static void double_cycle(PmPlot *p)
{
    for (int k = 0; k < PM_PLOT_SERIES; k++) {
        PmPlotSeries *ps = &p->s[k];
        int n = ps->n;
        if (!n) continue;
        ps->x = g_renew(double, ps->x, 2 * n);
        ps->y = g_renew(double, ps->y, 2 * n);
        for (int i = 0; i < n; i++) { ps->x[n + i] = ps->x[i] + 1; ps->y[n + i] = ps->y[i]; }
        if (ps->e) { ps->e = g_renew(double, ps->e, 2 * n); memcpy(ps->e + n, ps->e, sizeof(double) * (size_t)n); }
        if (ps->id) { ps->id = g_renew(int, ps->id, 2 * n); memcpy(ps->id + n, ps->id, sizeof(int) * (size_t)n); }
        ps->n = 2 * n;
    }
}

static void update_curve(void)
{
    if (!D.cwin) return;
    if (D.ast_box) { if (any_moving()) gtk_widget_show_all(D.ast_box); else gtk_widget_hide(D.ast_box); }
    PmSeries *s = S();
    int n = s->n;
    pm_plot_clear(D.plot);
    pm_plot_clear(D.cplot);
    g_free(D.cx_cache);
    D.cx_cache = n ? g_new(double, n) : NULL;
    double jd0 = jd0_of();
    /* Con otras noches a la vista el eje es HJD desde el día de la primera. */
    D.multi = ext_visible();
    if (D.multi) {
        double mn = INFINITY;
        for (int i = 0; i < n; i++) { double h = hjd_of(i); if (isfinite(h)) mn = fmin(mn, h); }
        for (int j = 0; j < D.next; j++) if (D.ext[j].visible) for (int k = 0; k < D.ext[j].c.n; k++) mn = fmin(mn, ext_t(j, k));
        D.xbase = isfinite(mn) ? floor(mn) : 0;
    }
    {
        /* Época por defecto: el primer dato a la vista (la misma para los puntos y el ajuste). */
        double mn = INFINITY;
        for (int i = 0; i < n; i++) { double h = hjd_of(i); if (isfinite(h)) mn = fmin(mn, h); }
        for (int j = 0; j < D.next; j++) if (D.ext[j].visible) for (int k = 0; k < D.ext[j].c.n; k++) mn = fmin(mn, ext_t(j, k));
        D.auto_t0 = isfinite(mn) ? mn : NAN;
    }
    for (int i = 0; i < n; i++) D.cx_cache[i] = tx(i, jd0);
    int mode = xmode();
    char xl[64];
    int fold = phase_mode();
    if (fold) snprintf(xl, sizeof xl, "%s", _("fase"));
    else if (D.multi) snprintf(xl, sizeof xl, "%s − %.0f", any_moving() ? (ast_ltc() ? _("JD − tiempo de luz") : "JD") : mode == 2 ? "JD" : "HJD", D.xbase);
    else if (mode == 3 || !isfinite(jd0)) snprintf(xl, sizeof xl, "%s", _("cuadro"));
    else if (mode == 1 || mode == 4) snprintf(xl, sizeof xl, "%s − %.0f", any_moving() ? (ast_ltc() ? _("JD − tiempo de luz") : "JD") : "HJD", floor(jd0));
    else if (mode == 2) snprintf(xl, sizeof xl, "JD − %.0f", floor(jd0));
    else snprintf(xl, sizeof xl, "%s", _("hora UT (h)"));
    int errb = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.errbars));
    int warn = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.warnpts));
    D.plot->show_err = D.cplot->show_err = errb;
    int low = gtk_combo_box_get_active(GTK_COMBO_BOX(D.lower));
    char stats[400] = "";
    /* Todas las noches a la vista (primera variable) y, con un período, el ajuste
     * de Fourier con un cero por noche; los ceros se aplican antes de dibujar. */
    double *gt = NULL, *gy = NULL, *ge = NULL;
    int *gn = NULL, *gsrc = NULL, gnn = 0, gmap[PM_NIGHTS_MAX];
    char glab[PM_NIGHTS_MAX][24];
    int gcount = gather_nights(&gt, &gy, &ge, &gn, &gsrc, glab, &gnn, gmap);
    double fc[2 * PM_FOURIER_MAX + 1], fT0 = NAN, P = cur_period(), frms = NAN;
    int fm = D.forder ? gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(D.forder)) : 0, have_fit = 0;
    int autoz = D.autozero && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.autozero)) && gnn > 1;
    if (isfinite(P) && fm > 0 && gcount >= 2 * fm + 1 + gnn) {
        fT0 = eff_t0();
        double off[PM_NIGHTS_MAX] = { 0 };
        if (autoz) {
            if (pm_fourier_fit_nights(gt, gy, ge, gn, gnn, gcount, 1 / P, fm, fT0, fc, off, &frms) == 0) {
                have_fit = 1;
                for (int k = 0; k < gnn; k++) { if (gmap[k] < 0) D.cur_off = off[k]; else D.ext[gmap[k]].off = off[k]; }
            }
        } else {
            double *yy = g_new(double, gcount);
            for (int i = 0; i < gcount; i++) yy[i] = gy[i] - night_off(gmap[gn[i]]);
            have_fit = pm_fourier_fit(gt, yy, ge, gcount, 1 / P, fm, fT0, fc, &frms) == 0;
            g_free(yy);
        }
    } else if (autoz) {
        /* Sin período no hay con qué ajustar los ceros: quedan en 0. */
        D.cur_off = 0;
        for (int j = 0; j < D.next; j++) D.ext[j].off = 0;
    }
    if (!D.multi && !autoz && D.next == 0) D.cur_off = 0;
    if (n && D.dp.nframes == n) {
        double *x = g_new(double, n), *y = g_new(double, n), *e = g_new(double, n), *mv = g_new(double, n), *ev = g_new(double, n);
        int *id = g_new(int, n);
        int slot = 0, allcat = 1, ncomp = 0;
        for (int k = 0; k < D.dp.nst; k++) if (D.dp.st[k].role == PM_DP_COMP) { ncomp++; if (!isfinite(D.dp.st[k].cat)) allcat = 0; }
        /* Arriba: las variables; los cuadros con avisos, en cruces aparte. */
        int first = 1, v0 = first_var();
        for (int k = 0; k < D.dp.nst && slot < 5; k++) {
            if (D.dp.st[k].role != PM_DP_VAR || (k == v0 && !D.cur_visible && D.next)) continue;
            pm_dp_curve(&D.dp, s, k, mv, ev, NULL);
            if (k == v0) for (int i = 0; i < n; i++) mv[i] -= D.cur_off + cur_red();
            int m = 0, w = 0;
            double *wx = g_new(double, n), *wy = g_new(double, n);
            int *wid = g_new(int, n);
            for (int i = 0; i < n; i++) {
                if (!isfinite(mv[i])) continue;
                if (warn && frame_warn(i)) { wx[w] = D.cx_cache[i]; wy[w] = mv[i]; wid[w++] = i; continue; }
                x[m] = D.cx_cache[i]; y[m] = mv[i]; e[m] = ev[i]; id[m++] = i;
            }
            if (D.multi && k == v0) {
                char nl[24], lab[64];
                cur_night_label(nl, sizeof nl);
                snprintf(lab, sizeof lab, "%s %s", D.dp.st[k].name, nl);
                pm_plot_set(D.plot, slot, x, y, m, PM_PLOT_POINTS, NCOL[0][0], NCOL[0][1], NCOL[0][2], lab);
            } else pm_plot_set(D.plot, slot, x, y, m, PM_PLOT_POINTS, PALETTE[slot][0], PALETTE[slot][1], PALETTE[slot][2], D.dp.st[k].name);
            pm_plot_set_err(D.plot, slot, e);
            pm_plot_set_ids(D.plot, slot, id);
            D.plot->s[slot].size = 4;
            slot++;
            if (w) {
                char lab[64];
                snprintf(lab, sizeof lab, _("%s con avisos"), D.dp.st[k].name);
                pm_plot_set(D.plot, slot, wx, wy, w, PM_PLOT_CROSSES, 0.95, 0.5, 0.0, lab);
                pm_plot_set_ids(D.plot, slot, wid);
                D.plot->s[slot].size = 6;
                slot++;
            }
            g_free(wx); g_free(wy); g_free(wid);
            if (first) {
                /* Resumen de la primera variable. */
                first = 0;
                int q = 0;
                double t0 = INFINITY, t1 = -INFINITY;
                for (int i = 0; i < n; i++) if (isfinite(mv[i])) {
                    x[q] = mv[i]; e[q] = ev[i]; q++;
                    if (isfinite(s->f[i].jd)) { t0 = fmin(t0, s->f[i].jd); t1 = fmax(t1, s->f[i].jd); }
                }
                if (q) {
                    double lo = quantile(x, q, 0.02), hi = quantile(x, q, 0.98), me = quantile(e, q, 0.5);
                    snprintf(stats, sizeof stats, _("%s: %d puntos · %.2f h · amplitud (2–98 %%) %.3f mag · error típico %.4f"),
                             D.dp.st[k].name, q, isfinite(t0) ? (t1 - t0) * 24 : 0.0, hi - lo, me);
                }
            }
        }
        char yl[64];
        snprintf(yl, sizeof yl, "%s%s", allcat && ncomp ? _("magnitud (catálogo)") : _("Δm respecto del ensamble"),
                 any_moving() && ast_red() ? _(", reducida") : "");
        pm_plot_labels(D.plot, xl, yl);
        snprintf(D.plot->title, sizeof D.plot->title, "%s", _("Curva de luz"));
        snprintf(D.plot->note, sizeof D.plot->note, "%s", stats);

        /* Las otras noches, cada una con su color y su cero. */
        for (int j = 0; j < D.next && slot < PM_PLOT_SERIES - 2; j++) {
            if (!D.ext[j].visible) continue;
            PmCurve *c = &D.ext[j].c;
            double *ox = g_new(double, c->n), *oy = g_new(double, c->n), *oe = g_new(double, c->n);
            int *oid = g_new(int, c->n);
            for (int k = 0; k < c->n; k++) {
                ox[k] = fold ? pm_phase(ext_t(j, k), P, eff_t0()) : ext_t(j, k) - D.xbase;
                oy[k] = ext_y(j, k) - D.ext[j].off;
                oe[k] = c->e[k];
                oid[k] = -1 - ((j << 20) | k);
            }
            const double *cl = NCOL[(j + 1) % 8];
            char lab[64];
            snprintf(lab, sizeof lab, "%s %s", c->star, c->night);
            pm_plot_set(D.plot, slot, ox, oy, c->n, PM_PLOT_POINTS, cl[0], cl[1], cl[2], lab);
            pm_plot_set_err(D.plot, slot, oe);
            pm_plot_set_ids(D.plot, slot, oid);
            D.plot->s[slot].size = 4;
            slot++;
            g_free(ox); g_free(oy); g_free(oe); g_free(oid);
        }
        if (D.multi && gcount) {
            double t0 = INFINITY, t1 = -INFINITY;
            for (int i = 0; i < gcount; i++) { t0 = fmin(t0, gt[i]); t1 = fmax(t1, gt[i]); }
            snprintf(stats, sizeof stats, _("%d noches · %d puntos · %.2f d%s"), gnn, gcount, t1 - t0,
                     autoz ? (have_fit ? _(" · ceros ajustados") : _(" · ceros en 0 (falta un período)")) : "");
            snprintf(D.plot->note, sizeof D.plot->note, "%s", stats);
        }
        double *resid = g_new(double, n);
        for (int i = 0; i < n; i++) resid[i] = NAN;
        if (have_fit) {
            pm_dp_curve(&D.dp, s, v0, mv, ev, NULL);
            for (int i = 0; i < n; i++) {
                double h = hjd_of(i);
                if (isfinite(mv[i]) && isfinite(h)) resid[i] = mv[i] - D.cur_off - cur_red() - pm_fourier_eval(fc, fm, 1 / P, fT0, h);
            }
        }
        if (have_fit && slot < PM_PLOT_SERIES) {
            int m = 0;
            double *x = g_new(double, n + 402), *y = g_new(double, n + 402);   /* tapa las de afuera */
            double lo = INFINITY, hi = -INFINITY;
            if (fold) {
                for (int k = 0; k <= 400; k++) {
                    x[k] = k / 400.0;
                    y[k] = pm_fourier_eval(fc, fm, 1 / P, fT0, fT0 + x[k] * P);
                    lo = fmin(lo, y[k]); hi = fmax(hi, y[k]);
                }
                m = 401;
            } else if (D.multi) {
                /* Varias noches: el ajuste muestreado dentro de cada noche, cortado entre noches. */
                g_free(x); g_free(y);
                x = g_new(double, gnn * 202 + 2); y = g_new(double, gnn * 202 + 2);
                for (int k = 0; k < gnn; k++) {
                    double a = INFINITY, b = -INFINITY;
                    for (int i = 0; i < gcount; i++) if (gn[i] == k) { a = fmin(a, gt[i]); b = fmax(b, gt[i]); }
                    if (!isfinite(a)) continue;
                    for (int q = 0; q <= 200; q++) {
                        double h = a + (b - a) * q / 200;
                        x[m] = h - D.xbase; y[m] = pm_fourier_eval(fc, fm, 1 / P, fT0, h);
                        lo = fmin(lo, y[m]); hi = fmax(hi, y[m]); m++;
                    }
                    x[m] = x[m - 1]; y[m] = NAN; m++;
                }
            } else {
                /* En tiempo: la curva del ajuste muestreada fino entre cada par de cuadros. */
                for (int i = 0; i < n; i++) {
                    double h = hjd_of(i);
                    if (!isfinite(h) || s->f[i].excluded) continue;
                    x[m] = D.cx_cache[i];
                    y[m] = pm_fourier_eval(fc, fm, 1 / P, fT0, h);
                    lo = fmin(lo, y[m]); hi = fmax(hi, y[m]);
                    m++;
                }
            }
            char lab[80];
            snprintf(lab, sizeof lab, _("Fourier %d · A %.3f"), fm, hi - lo);
            pm_plot_set(D.plot, slot, x, y, m, PM_PLOT_LINE, 0.15, 0.15, 0.15, lab);
            slot++;
            size_t L = strlen(D.plot->note);
            snprintf(D.plot->note + L, sizeof D.plot->note - L, _(" · P %.6f d · rms del ajuste %.4f"), P, frms);
            g_free(x); g_free(y);
        }
        if (fold) {
            char pt[64];
            snprintf(pt, sizeof pt, _("Curva de luz en fase, P = %.6f d"), P);
            snprintf(D.plot->title, sizeof D.plot->title, "%s", pt);
        }

        /* Abajo: el control elegido. */
        const char *ylow = "";
        char note[400] = "";
        if (low == LOW_CHECK || low == LOW_COMPS) {
            int role = low == LOW_CHECK ? PM_DP_CHECK : PM_DP_COMP, sl = 0;
            /* Primero las curvas y su rms; las comparaciones van apiladas, una por franja. */
            int ks[PM_DP_MAX], nk = 0;
            double rms[PM_DP_MAX];
            for (int k = 0; k < D.dp.nst; k++) if (D.dp.st[k].role == role && nk < PM_PLOT_SERIES) ks[nk++] = k;
            double **cy = g_new0(double *, nk ? nk : 1), **ce = g_new0(double *, nk ? nk : 1);
            for (int q = 0; q < nk; q++) {
                cy[q] = g_new(double, n);
                ce[q] = g_new(double, n);
                pm_dp_curve(&D.dp, s, ks[q], cy[q], ce[q], NULL);
                int m = 0;
                for (int i = 0; i < n; i++) if (isfinite(cy[q][i])) e[m++] = cy[q][i];
                double med = quantile(e, m, 0.5), ss = 0;
                for (int i = 0; i < n; i++) if (isfinite(cy[q][i])) { cy[q][i] -= med; ss += cy[q][i] * cy[q][i]; }
                rms[q] = m ? sqrt(ss / m) : NAN;
            }
            double step = 0;
            if (low == LOW_COMPS && nk > 1) {
                double r[PM_DP_MAX];
                int nr = 0;
                for (int q = 0; q < nk; q++) if (isfinite(rms[q])) r[nr++] = rms[q];
                step = fmax(0.02, 6 * quantile(r, nr, 0.5));
            }
            char *np = note;
            size_t left = sizeof note;
            for (int q = 0; q < nk; q++) {
                int m = 0;
                for (int i = 0; i < n; i++) if (isfinite(cy[q][i])) {
                    x[m] = D.cx_cache[i]; y[m] = cy[q][i] + q * step; e[m] = ce[q][i]; id[m] = i; m++;
                }
                char lab[96];
                double tt[n > 0 ? n : 1], rr[n > 0 ? n : 1];
                int mm = 0;
                for (int i = 0; i < n; i++) if (isfinite(cy[q][i])) { tt[mm] = s->f[i].jd; rr[mm] = cy[q][i]; mm++; }
                double beta = pm_red_noise_beta(tt, rr, mm, 10 / 1440.0, 30 / 1440.0, NULL);
                if (isfinite(beta)) snprintf(lab, sizeof lab, _("%s  rms %.4f  β %.2f"), D.dp.st[ks[q]].name, rms[q], beta);
                else snprintf(lab, sizeof lab, "%s  rms %.4f", D.dp.st[ks[q]].name, rms[q]);
                int c = role == PM_DP_CHECK ? 3 : (q + 2) % 8;
                /* Las comparaciones, unidas en orden de tiempo para seguir cada una (en fase, solo puntos). */
                PmPlotStyle st = (low == LOW_COMPS && !fold) ? PM_PLOT_LINEPOINTS : PM_PLOT_POINTS;
                pm_plot_set(D.cplot, sl, x, y, m, st, PALETTE[c][0], PALETTE[c][1], PALETTE[c][2], lab);
                if (low == LOW_COMPS) {
                    snprintf(D.cplot->s[sl].tag, sizeof D.cplot->s[sl].tag, "%s", D.dp.st[ks[q]].name);
                    D.cplot->s[sl].tag_y = q * step;
                    D.cplot->s[sl].size = 2.5;
                }
                pm_plot_set_err(D.cplot, sl, e);
                pm_plot_set_ids(D.cplot, sl, id);
                sl++;
                if (low == LOW_COMPS && left > 20) {
                    int w = snprintf(np, left, "%s%s %.4f", q ? " · " : "", D.dp.st[ks[q]].name, rms[q]);
                    if (w > 0 && (size_t)w < left) { np += w; left -= (size_t)w; }
                }
            }
            for (int q = 0; q < nk; q++) { g_free(cy[q]); g_free(ce[q]); }
            g_free(cy); g_free(ce);
            D.cplot->no_legend = low == LOW_COMPS;
            ylow = low == LOW_CHECK ? _("chequeo − mediana") : _("comparaciones contra las demás");
            if (!sl) snprintf(note, sizeof note, "%s", low == LOW_CHECK ? _("no hay estrella de chequeo (K)") : _("hacen falta dos comparaciones o más"));
            else if (low == LOW_COMPS && nk > 1) {
                /* La de mayor rms es la sospechosa. */
                int worst = 0;
                for (int q = 1; q < nk; q++) if (rms[q] > rms[worst]) worst = q;
                size_t L = strlen(note);
                snprintf(note + L, sizeof note - L, _("   · la más dispersa: %s"), D.dp.st[ks[worst]].name);
                if (D.dp.p.weights == PM_DP_W_BROEG && first_var() >= 0) {
                    double w[PM_DP_MAX];
                    pm_dp_comp_weights(&D.dp, s, first_var(), w, NULL);
                    L = strlen(note);
                    snprintf(note + L, sizeof note - L, "%s", _("   · pesos:"));
                    for (int q = 0; q < nk; q++) {
                        L = strlen(note);
                        if (isfinite(w[ks[q]])) snprintf(note + L, sizeof note - L, " %s %.0f%%", D.dp.st[ks[q]].name, 100 * w[ks[q]]);
                    }
                }
            }
        } else if (low == LOW_PSF || low == LOW_QFIT) {
            /* Lo que deja la fotometría PSF: la forma de cada cuadro, y si la variable
             * (o el móvil) se aparta de esa forma más que las comparaciones. */
            int m = 0, m2 = 0;
            double *x2 = g_new(double, n), *y2 = g_new(double, n);
            int v0 = first_var();
            for (int i = 0; i < n; i++) {
                if (s->f[i].excluded || !D.dp.psf || !D.dp.psf[i].ok || !D.dp.done[i]) continue;
                if (low == LOW_PSF) {
                    x[m] = D.cx_cache[i]; y[m] = D.dp.psf[i].fwhm; id[m++] = i;
                    x2[m2] = D.cx_cache[i]; y2[m2++] = 10 * D.dp.psf[i].ell;
                } else if (v0 >= 0) {
                    double qv = pm_dp_meas(&D.dp, i, v0)->qfit, qs[PM_DP_MAX];
                    int nq = 0;
                    for (int k = 0; k < D.dp.nst; k++) {
                        PmDpMeas *mk = pm_dp_meas(&D.dp, i, k);
                        if (D.dp.st[k].role == PM_DP_VAR || D.dp.st[k].moving || !(mk->flags & PM_DPF_OK) || !isfinite(mk->qfit)) continue;
                        qs[nq++] = mk->qfit;
                    }
                    if (!isfinite(qv) || nq == 0) continue;
                    double med = quantile(qs, nq, 0.5);
                    if (!(med > 0)) continue;
                    x[m] = D.cx_cache[i]; y[m] = qv / med; id[m++] = i;
                }
            }
            if (low == LOW_PSF) {
                pm_plot_set(D.cplot, 0, x, y, m, PM_PLOT_LINEPOINTS, 0.15, 0.4, 0.8, _("FWHM (px)"));
                pm_plot_set_ids(D.cplot, 0, id);
                pm_plot_set(D.cplot, 1, x2, y2, m2, PM_PLOT_LINEPOINTS, 0.8, 0.4, 0.1, _("elongación × 10"));
                ylow = _("PSF de cada cuadro");
            } else {
                char lab[80];
                double med = m ? quantile(y, m, 0.5) : NAN;
                /* quantile ordena y: volver a calcular los valores en orden de tiempo */
                m = 0;
                for (int i = 0; i < n && v0 >= 0; i++) {
                    if (s->f[i].excluded || !D.dp.psf || !D.dp.psf[i].ok || !D.dp.done[i]) continue;
                    double qv = pm_dp_meas(&D.dp, i, v0)->qfit, qs[PM_DP_MAX];
                    int nq = 0;
                    for (int k = 0; k < D.dp.nst; k++) {
                        PmDpMeas *mk = pm_dp_meas(&D.dp, i, k);
                        if (D.dp.st[k].role == PM_DP_VAR || D.dp.st[k].moving || !(mk->flags & PM_DPF_OK) || !isfinite(mk->qfit)) continue;
                        qs[nq++] = mk->qfit;
                    }
                    if (!isfinite(qv) || nq == 0) continue;
                    double mq = quantile(qs, nq, 0.5);
                    if (!(mq > 0)) continue;
                    x[m] = D.cx_cache[i]; y[m] = qv / mq; id[m++] = i;
                }
                snprintf(lab, sizeof lab, _("%s / comparaciones · mediana %.2f"), v0 >= 0 ? D.dp.st[v0].name : "", med);
                pm_plot_set(D.cplot, 0, x, y, m, PM_PLOT_POINTS, 0.8, 0.2, 0.5, lab);
                pm_plot_set_ids(D.cplot, 0, id);
                ylow = _("qfit relativo (1 = como una estrella)");
                snprintf(note, sizeof note, "%s", _("Bastante más que 1 en muchos cuadros: el objeto no es puntual (coma) o está mezclado"));
            }
            if (!m) snprintf(note, sizeof note, "%s", _("Medí con el método PSF (Medición → Método) para ver esto"));
            D.cplot->no_legend = 0;
            g_free(x2); g_free(y2);
        } else if (low == LOW_RESID) {
            int m = 0;
            double ss = 0;
            for (int i = 0; i < n; i++) if (isfinite(resid[i])) {
                x[m] = D.cx_cache[i]; y[m] = resid[i]; id[m++] = i; ss += resid[i] * resid[i];
            }
            char lab[64];
            snprintf(lab, sizeof lab, "rms %.4f", m ? sqrt(ss / m) : NAN);
            pm_plot_set(D.cplot, 0, x, y, m, PM_PLOT_POINTS, NCOL[0][0], NCOL[0][1], NCOL[0][2], lab);
            pm_plot_set_ids(D.cplot, 0, id);
            D.cplot->no_legend = 0;
            int sl = 1;
            for (int j = 0; have_fit && j < D.next && sl < PM_PLOT_SERIES; j++) {
                if (!D.ext[j].visible) continue;
                PmCurve *c = &D.ext[j].c;
                double *ox = g_new(double, c->n), *oy = g_new(double, c->n), s2 = 0;
                for (int k = 0; k < c->n; k++) {
                    ox[k] = fold ? pm_phase(ext_t(j, k), P, fT0) : ext_t(j, k) - D.xbase;
                    oy[k] = ext_y(j, k) - D.ext[j].off - pm_fourier_eval(fc, fm, 1 / P, fT0, ext_t(j, k));
                    s2 += oy[k] * oy[k];
                }
                char lb[64];
                snprintf(lb, sizeof lb, "%s  rms %.4f", c->night, c->n ? sqrt(s2 / c->n) : NAN);
                const double *cl = NCOL[(j + 1) % 8];
                pm_plot_set(D.cplot, sl++, ox, oy, c->n, PM_PLOT_POINTS, cl[0], cl[1], cl[2], lb);
                g_free(ox); g_free(oy);
            }
            ylow = _("residuos del ajuste de Fourier");
            if (!m) snprintf(note, sizeof note, "%s", _("poné un período (o usá el periodograma) y un orden de Fourier mayor que 0"));
        } else {
            int m = 0;
            for (int i = 0; i < n; i++) {
                if (s->f[i].excluded) continue;
                double v = low == LOW_AIRMASS ? s->f[i].airmass : low == LOW_FWHM ? s->f[i].fwhm : low == LOW_BG ? s->f[i].bg : s->f[i].transp;
                if (!isfinite(v)) continue;
                x[m] = D.cx_cache[i]; y[m] = v; id[m++] = i;
            }
            D.cplot->no_legend = 1;
            ylow = low == LOW_AIRMASS ? _("masa de aire") : low == LOW_FWHM ? _("FWHM (px)") : low == LOW_BG ? _("fondo (ADU)") : _("transparencia relativa");
            pm_plot_set(D.cplot, 0, x, y, m, PM_PLOT_POINTS, 0.3, 0.3, 0.3, "");
            pm_plot_set_ids(D.cplot, 0, id);
            if (!m) snprintf(note, sizeof note, "%s", low == LOW_AIRMASS ? _("sin masa de aire: poné el sitio en la ventana principal") : _("sin datos: alineá la serie"));
        }
        D.cplot->yinvert = low == LOW_CHECK || low == LOW_COMPS || low == LOW_RESID;
        if (low == LOW_PSF || low == LOW_QFIT) D.cplot->yinvert = 0;
        g_free(resid);
        snprintf(D.cplot->note, sizeof D.cplot->note, "%s", note);
        snprintf(D.cplot->title, sizeof D.cplot->title, "%s", ylow);
        pm_plot_labels(D.cplot, xl, low == LOW_COMPS ? _("Δm, desplazadas") : ylow);
        g_free(x); g_free(y); g_free(e); g_free(mv); g_free(ev); g_free(id);
    } else {
        pm_plot_labels(D.plot, xl, _("Δm"));
        pm_plot_labels(D.cplot, xl, "");
    }
    g_free(gt); g_free(gy); g_free(ge); g_free(gn); g_free(gsrc);
    refill_nights();
    if (phase_mode() && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.cycles))) {
        double_cycle(D.plot);
        double_cycle(D.cplot);
    }
    /* La estadística va en el título del gráfico; abajo solo el aviso cuando no hay nada. */
    gtk_label_set_text(GTK_LABEL(D.cstats), _("Todavía no hay mediciones: marcá las estrellas y «Medir todo»."));
    if (stats[0]) gtk_widget_hide(D.cstats); else gtk_widget_show(D.cstats);
    D.cplot->xmin = D.plot->xmin;
    D.cplot->xmax = D.plot->xmax;
    if (D.multi && !phase_mode() && !isfinite(D.plot->xmin)) {
        /* Con varias noches, el gráfico de abajo (de esta noche) en el mismo eje que el de arriba. */
        double a = INFINITY, b = -INFINITY;
        for (int k = 0; k < PM_PLOT_SERIES; k++)
            for (int i = 0; i < D.plot->s[k].n; i++) if (isfinite(D.plot->s[k].x[i])) { a = fmin(a, D.plot->s[k].x[i]); b = fmax(b, D.plot->s[k].x[i]); }
        if (b > a) { D.cplot->xmin = a - 0.015 * (b - a); D.cplot->xmax = b + 0.015 * (b - a); }
    }
    curve_cursor();
}

/* Marca el cuadro mostrado en los gráficos. */
static void curve_cursor(void)
{
    if (!D.cwin || !D.cx_cache) return;
    PmSeries *s = S();
    int i = D.cur;
    double x = (i >= 0 && i < s->n) ? D.cx_cache[i] : NAN;
    D.plot->cursor_x = D.cplot->cursor_x = x;
    D.plot->cur_mark_x = D.plot->cur_mark_y = NAN;
    for (int k = 0; k < PM_PLOT_SERIES; k++) {
        PmPlotSeries *ps = &D.plot->s[k];
        for (int j = 0; j < ps->n; j++) if (ps->id && ps->id[j] == i) { D.plot->cur_mark_x = ps->x[j]; D.plot->cur_mark_y = ps->y[j]; break; }
        if (isfinite(D.plot->cur_mark_x)) break;
    }
    pm_plot_redraw(D.plot);
    pm_plot_redraw(D.cplot);
}

static void on_pick(int series, int id, void *data) { if (id >= 0) show_frame(id); }

static void hover_text(int series, int id, double x, double y, char *buf, size_t n, void *data)
{
    PmSeries *s = S();
    PmPlot *p = data;
    if (id < -1) {
        /* Punto de otra noche: −1 − (noche·2²⁰ + punto). */
        int j = (-1 - id) >> 20, k = (-1 - id) & 0xFFFFF;
        if (j < D.next && k < D.ext[j].c.n) {
            PmCurve *c = &D.ext[j].c;
            snprintf(buf, n, "%s %s  %s %.5f  %.4f ± %.4f", c->star, c->night, c->moving ? "JD" : "HJD", ext_t(j, k), y, c->e[k]);
            return;
        }
    }
    if (id < 0 || id >= s->n) { snprintf(buf, n, "%.5g  %.4f", x, y); return; }
    const char *T = strchr(s->f[id].date, 'T');
    const char *lab = (series >= 0 && series < PM_PLOT_SERIES) ? p->s[series].label : "";
    char nm[40];
    snprintf(nm, sizeof nm, "%s", lab);
    char *sp = strstr(nm, "  ");
    if (sp) *sp = 0;
    const PmPlotSeries *ps = &p->s[series];
    double err = NAN;
    if (ps->e) for (int j = 0; j < ps->n; j++) if (ps->id && ps->id[j] == id) { err = ps->e[j]; break; }
    if (isfinite(err)) snprintf(buf, n, "#%d  %.8s  %s %.4f ± %.4f", id + 1, T ? T + 1 : "", nm, y, err);
    else snprintf(buf, n, "#%d  %.8s  %s %.4g", id + 1, T ? T + 1 : "", nm, y);
}

static void on_zoom_top(void *data)
{
    D.cplot->xmin = D.plot->xmin;
    D.cplot->xmax = D.plot->xmax;
    pm_plot_redraw(D.cplot);
}

static void on_zoom_low(void *data)
{
    /* El zoom de abajo solo arrastra el eje x de arriba; y de arriba queda automático. */
    D.plot->xmin = D.cplot->xmin;
    D.plot->xmax = D.cplot->xmax;
    D.plot->ymin = D.plot->ymax = NAN;
    pm_plot_redraw(D.plot);
}

/* ---------- navegación ---------- */

static void select_frame_row(int i)
{
    if (i < 0 || i >= gtk_tree_model_iter_n_children(GTK_TREE_MODEL(D.fstore), NULL)) return;
    D.updating++;
    GtkTreePath *p = gtk_tree_path_new_from_indices(i, -1);
    gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(D.ftv)), p);
    if (GTK_WIDGET_REALIZED(D.ftv)) gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(D.ftv), p, NULL, FALSE, 0, 0);
    gtk_tree_path_free(p);
    D.updating--;
}

static void show_frame(int i)
{
    PmSeries *s = S();
    if (i < 0 || i >= s->n) return;
    D.cur = i;
    load_current();
    D.updating++;
    gtk_range_set_range(GTK_RANGE(D.slider), 1, s->n > 1 ? s->n : 2);
    gtk_range_set_value(GTK_RANGE(D.slider), i + 1);
    D.updating--;
    select_frame_row(i);
    refill_stars();
    curve_cursor();
    PmFrame *f = &s->f[i];
    char t[300];
    char xs[64];
    if (isfinite(f->airmass)) snprintf(xs, sizeof xs, "%.3f", f->airmass);
    else snprintf(xs, sizeof xs, "%s", _("— (poné el sitio)"));
    snprintf(t, sizeof t, _("FWHM %.2f px · fondo %.0f · X %s%s"), f->fwhm, f->bg, xs, D.img ? "" : _(" · no se pudo leer"));
    gtk_label_set_text(GTK_LABEL(D.frame_lbl), t);
    gtk_widget_queue_draw(D.view);
}

static int next_frame(int from, int dir, int skip_excluded)
{
    PmSeries *s = S();
    for (int k = 1; k <= s->n; k++) {
        int i = ((from + dir * k) % s->n + s->n) % s->n;
        if (skip_excluded && (s->f[i].excluded || !frame_ready(i))) continue;
        return i;
    }
    return from;
}

static void stop_play(void)
{
    if (D.timer) { g_source_remove(D.timer); D.timer = 0; }
    if (D.play && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.play))) {
        D.updating++;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.play), FALSE);
        D.updating--;
    }
}

static gboolean tick(gpointer d)
{
    if (!S()->n) { stop_play(); return FALSE; }
    show_frame(next_frame(D.cur, 1, 1));
    return TRUE;
}

static int interval(void)
{
    int k = gtk_combo_box_get_active(GTK_COMBO_BOX(D.speed));
    int ms = (A.blink_ms > 0 ? A.blink_ms : 500) / SPEEDS[k < 0 ? 0 : k > 3 ? 3 : k];
    return ms < 30 ? 30 : ms;
}

static void on_play(GtkToggleButton *b, gpointer d)
{
    if (D.updating) return;
    if (D.timer) { g_source_remove(D.timer); D.timer = 0; }
    if (gtk_toggle_button_get_active(b)) D.timer = g_timeout_add((guint)interval(), tick, NULL);
}

static void on_speed(GtkComboBox *c, gpointer d)
{
    if (D.timer) { g_source_remove(D.timer); D.timer = g_timeout_add((guint)interval(), tick, NULL); }
}

static void on_slider(GtkRange *r, gpointer d)
{
    if (D.updating) return;
    show_frame((int)gtk_range_get_value(r) - 1);
}

static void on_frame_sel(GtkTreeSelection *sel, gpointer d)
{
    if (D.updating) return;
    GtkTreeModel *m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(sel, &m, &it)) return;
    int n;
    gtk_tree_model_get(m, &it, FC_N, &n, -1);
    if (n - 1 != D.cur) show_frame(n - 1);
}

static void toggle_exclude(int i)
{
    PmSeries *s = S();
    if (i < 0 || i >= s->n || i == s->ref) return;
    s->f[i].excluded = !s->f[i].excluded;
    pm_series_shared_changed();
    refill_frames();
    update_curve();
    update_info();
    gtk_widget_queue_draw(D.view);
}

static void on_excl_toggled(GtkCellRendererToggle *r, char *path, gpointer d) { toggle_exclude(atoi(path)); }

/* ---------- estrellas ---------- */

static int star_at(double sx, double sy)
{
    int best = -1;
    double bd = INFINITY, rap = frame_rap(D.cur);
    for (int k = 0; k < D.dp.nst; k++) {
        double x, y;
        if (D.cur < D.dp.nframes && D.dp.done[D.cur] && pm_dp_meas(&D.dp, D.cur, k)->flags) {
            x = pm_dp_meas(&D.dp, D.cur, k)->x;
            y = pm_dp_meas(&D.dp, D.cur, k)->y;
        } else if (!pm_dp_predict(&D.dp, S(), D.cur, k, &x, &y)) continue;
        double qx, qy;
        frame_to_screen(x, y, &qx, &qy);
        double d = hypot(qx - sx, qy - sy);
        if (d < bd && d < fmax(10, rap * D.zoom + 4)) { bd = d; best = k; }
    }
    return best;
}

static int current_role(void)
{
    for (int r = 0; r < 5; r++) if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.role[r]))) return r;
    return PM_DP_VAR;
}

/* Centroide cerca de (x, y) en el cuadro mostrado. */
static int snap(double *x, double *y)
{
    if (!D.img) return 0;
    double cx = *x, cy = *y, r = fmax(3, frame_rap(D.cur));
    int c = D.img->nchan == 3 ? 1 : 0;
    if (!pm_centroid(D.img, c, &cx, &cy, fmax(r, 6), r + D.dp.p.gap, r + D.dp.p.gap + D.dp.p.width)) return 0;
    if (hypot(cx - *x, cy - *y) > fmax(8, 2 * r)) return 0;
    *x = cx; *y = cy;
    return 1;
}

static void measure_current(void)
{
    if (!D.img || !frame_ready(D.cur) || !D.dp.nst) return;
    read_params();
    pm_dp_measure_frame(&D.dp, S(), D.cur, D.img);
}

static void click_at(double sx, double sy)
{
    PmSeries *s = S();
    if (!s->n || D.cur < 0) return;
    if (!frame_ready(D.cur)) { pm_status(1, _("Este cuadro no está alineado: alineá la serie primero.")); return; }
    sync_tables();
    double x, y;
    if (!screen_to_frame(sx, sy, &x, &y)) return;
    int hit = star_at(sx, sy);
    int fix = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.fix));
    if (fix) {
        /* Corregir a mano la estrella elegida en este cuadro. */
        if (D.sel < 0 || D.sel >= D.dp.nst) { pm_status(1, _("Elegí en la lista la estrella a corregir.")); return; }
        snap(&x, &y);
        size_t o = (size_t)D.cur * PM_DP_MAX + D.sel;
        D.dp.ovx[o] = (float)x;
        D.dp.ovy[o] = (float)y;
        if (D.dp.done[D.cur]) measure_current();
        pm_status(1, _("%s puesta a mano en este cuadro (%.1f, %.1f)."), D.dp.st[D.sel].name, x + 0.5, y + 0.5);
        refresh_all();
        return;
    }
    if (current_role() == 4) {
        /* Estrella a borrar: clic sobre una ya marcada la elige; si no, se agrega al centroide. */
        for (int j = 0; j < D.dp.ner; j++) {
            double ex, ey, qx, qy;
            if (!pm_dp_erase_pos(&D.dp, s, D.cur, D.img, j, &ex, &ey)) continue;
            frame_to_screen(ex, ey, &qx, &qy);
            if (hypot(qx - sx, qy - sy) < fmax(10, frame_rap(D.cur) * D.zoom + 4)) { D.esel = j; refill_erase(); gtk_widget_queue_draw(D.view); return; }
        }
        if (!snap(&x, &y)) { pm_status(1, _("No hay una estrella ahí (o está saturada sin pico claro).")); return; }
        double X = x, Y = y, ra = NAN, dec = NAN;
        if (D.cur != s->ref) pm_xform_apply(&s->f[D.cur].xf, x, y, &X, &Y);
        if (D.img) pm_pix2sky(D.img, x, y, &ra, &dec);
        int had = 0;
        for (int i2 = 0; i2 < D.dp.nframes; i2++) had |= D.dp.done[i2];
        int j = pm_dp_add_erase(&D.dp, X, Y, ra, dec);
        if (j < 0) { pm_message(GTK_MESSAGE_INFO, _("Se pueden borrar hasta %d estrellas."), PM_DP_MAXER); return; }
        D.esel = j;
        pm_log("diffphot.erase", "nombre=%s x=%.2f y=%.2f ra=%.6f dec=%.6f", D.dp.er[j].name, X + 0.5, Y + 0.5, ra, dec);
        pm_status(1, _("%s: se va a restar con la PSF de cada cuadro antes de medir%s."), D.dp.er[j].name,
                  had ? _(" · las mediciones se borraron: medí de nuevo") : "");
        if (D.eview && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.eview))) build_surface();
        refresh_all();
        return;
    }
    if (current_role() == 3) {
        /* Móvil: segundo punto de la elegida si todavía le falta y este cuadro está lejos en el tiempo. */
        double jd = s->f[D.cur].jd;
        if (D.sel >= 0 && D.sel < D.dp.nst && D.dp.st[D.sel].moving && !isfinite(D.dp.st[D.sel].t2) &&
            isfinite(jd) && fabs(jd - D.dp.st[D.sel].t1) > 2.0 / 1440 && (hit < 0 || hit == D.sel)) {
            snap(&x, &y);
            double X = x, Y = y;
            if (D.cur != s->ref) pm_xform_apply(&s->f[D.cur].xf, x, y, &X, &Y);
            PmDpStar *st = &D.dp.st[D.sel];
            pm_dp_set_motion(&D.dp, D.sel, X, Y, jd);
            double rate = hypot(X - st->x, Y - st->y) / fabs(jd - st->t1) / 24;
            if (D.img) measure_current();
            pm_status(1, _("%s: %.2f px/h. Recorré los cuadros para ver si lo sigue; si se desvía, marcá el segundo punto de nuevo "
                           "(Quitar y volver a marcar) o corregilo a mano en ese cuadro."), st->name, rate);
            pm_log("diffphot.moving", "nombre=%s x1=%.2f y1=%.2f t1=%.6f x2=%.2f y2=%.2f t2=%.6f px_h=%.3f", st->name, st->x + 0.5, st->y + 0.5,
                   st->t1, X + 0.5, Y + 0.5, jd, rate);
            refresh_all();
            return;
        }
        if (hit >= 0) { D.sel = hit; refill_stars(); gtk_widget_queue_draw(D.view); return; }
        if (!snap(&x, &y)) { pm_status(1, _("No hay un objeto ahí (o está saturado sin pico claro).")); return; }
        double X = x, Y = y;
        if (D.cur != s->ref) pm_xform_apply(&s->f[D.cur].xf, x, y, &X, &Y);
        int k = pm_dp_add_moving(&D.dp, X, Y, jd);
        if (k < 0) { pm_message(GTK_MESSAGE_INFO, _("Se pueden marcar hasta %d estrellas."), PM_DP_MAX); return; }
        D.sel = k;
        pm_status(1, _("%s marcado. Ahora andá a otro cuadro lejano (End: el último) y hacé clic sobre el mismo objeto."), D.dp.st[k].name);
        refresh_all();
        return;
    }
    if (hit >= 0) { D.sel = hit; refill_stars(); gtk_widget_queue_draw(D.view); return; }
    /* Estrella nueva: al centroide, llevada a la referencia. */
    if (!snap(&x, &y)) { pm_status(1, _("No hay una estrella ahí (o está saturada sin pico claro).")); return; }
    double X = x, Y = y;
    if (D.cur != s->ref) pm_xform_apply(&s->f[D.cur].xf, x, y, &X, &Y);
    int k = pm_dp_add_star(&D.dp, current_role(), X, Y);
    if (k < 0) { pm_message(GTK_MESSAGE_INFO, _("Se pueden marcar hasta %d estrellas."), PM_DP_MAX); return; }
    D.sel = k;
    if (D.img && D.dp.done[D.cur] == 0) measure_current();
    pm_log("diffphot.star", "rol=%d nombre=%s x=%.2f y=%.2f", D.dp.st[k].role, D.dp.st[k].name, X + 0.5, Y + 0.5);
    refresh_all();
}

static void on_star_sel(GtkTreeSelection *sel, gpointer d)
{
    if (D.updating) return;
    GtkTreeModel *m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(sel, &m, &it)) return;
    GtkTreePath *p = gtk_tree_model_get_path(m, &it);
    D.sel = gtk_tree_path_get_indices(p)[0];
    gtk_tree_path_free(p);
    gtk_widget_queue_draw(D.view);
}

static void on_remove_star(GtkButton *b, gpointer d)
{
    if (D.sel < 0 || D.sel >= D.dp.nst) return;
    pm_dp_remove_star(&D.dp, D.sel);
    if (D.sel >= D.dp.nst) D.sel = D.dp.nst - 1;
    refresh_all();
}

static void on_clear_manual(GtkButton *b, gpointer d)
{
    if (D.sel < 0 || D.sel >= D.dp.nst || D.cur < 0 || D.cur >= D.dp.nframes) return;
    size_t o = (size_t)D.cur * PM_DP_MAX + D.sel;
    D.dp.ovx[o] = D.dp.ovy[o] = NAN;
    if (D.dp.done[D.cur]) measure_current();
    refresh_all();
}

static void on_name_edited(GtkCellRendererText *r, char *path, char *text, gpointer d)
{
    int k = atoi(path);
    if (k < 0 || k >= D.dp.nst || !text[0]) return;
    snprintf(D.dp.st[k].name, sizeof D.dp.st[k].name, "%s", text);
    for (char *p = D.dp.st[k].name; *p; p++) if (*p == ' ' || *p == ',') *p = '_';
    refresh_all();
}

static void on_cat_edited(GtkCellRendererText *r, char *path, char *text, gpointer d)
{
    int k = atoi(path);
    if (k < 0 || k >= D.dp.nst) return;
    char *end;
    double v = g_ascii_strtod(text, &end);
    D.dp.st[k].cat = (end != text && isfinite(v)) ? v : NAN;
    refresh_all();
}

/* ---------- mouse y teclado ---------- */

static gboolean on_press(GtkWidget *w, GdkEventButton *ev, gpointer d)
{
    gtk_widget_grab_focus(w);
    if (ev->type != GDK_BUTTON_PRESS) return TRUE;
    if (ev->button == 1 || ev->button == 2) {
        D.pressed = (int)ev->button;
        D.moved = 0;
        D.px0 = ev->x; D.py0 = ev->y;
        D.pcx = D.cx; D.pcy = D.cy;
    }
    return TRUE;
}

static gboolean on_motion(GtkWidget *w, GdkEventMotion *ev, gpointer d)
{
    if (!D.pressed) return TRUE;
    if (hypot(ev->x - D.px0, ev->y - D.py0) > 4) D.moved = 1;
    if (D.moved) {
        D.cx = D.pcx - (ev->x - D.px0) / D.zoom;
        D.cy = D.pcy + (ev->y - D.py0) / D.zoom;
        gtk_widget_queue_draw(D.view);
    }
    return TRUE;
}

static gboolean on_release(GtkWidget *w, GdkEventButton *ev, gpointer d)
{
    int was = D.pressed;
    D.pressed = 0;
    if (was == 1 && !D.moved) click_at(ev->x, ev->y);
    return TRUE;
}

static gboolean on_scroll(GtkWidget *w, GdkEventScroll *ev, gpointer d)
{
    double X, Y;
    screen_to_ref(ev->x, ev->y, &X, &Y);
    double f = ev->direction == GDK_SCROLL_UP ? 1.25 : ev->direction == GDK_SCROLL_DOWN ? 0.8 : 1;
    D.zoom = fmin(40, fmax(0.02, D.zoom * f));
    /* el punto bajo el cursor queda quieto */
    D.cx = X - (ev->x - w->allocation.width / 2.0) / D.zoom;
    D.cy = Y + (ev->y - w->allocation.height / 2.0) / D.zoom;
    gtk_widget_queue_draw(w);
    return TRUE;
}

static gboolean on_key(GtkWidget *w, GdkEventKey *ev, gpointer d)
{
    GtkWidget *f = gtk_window_get_focus(GTK_WINDOW(D.win));
    if (f && (GTK_IS_ENTRY(f) || GTK_IS_SPIN_BUTTON(f))) return FALSE;
    PmSeries *s = S();
    if (!s->n || D.busy) return FALSE;
    switch (ev->keyval) {
    case GDK_Right: case GDK_Page_Down: show_frame(next_frame(D.cur, 1, (ev->state & GDK_SHIFT_MASK) == 0)); return TRUE;
    case GDK_Left: case GDK_Page_Up: show_frame(next_frame(D.cur, -1, (ev->state & GDK_SHIFT_MASK) == 0)); return TRUE;
    case GDK_Home: show_frame(0); return TRUE;
    case GDK_End: show_frame(s->n - 1); return TRUE;
    case GDK_space: case GDK_b: case GDK_B:
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.play), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.play)));
        return TRUE;
    case GDK_Escape: stop_play(); return TRUE;
    case GDK_x: case GDK_X: toggle_exclude(D.cur); return TRUE;
    case GDK_0: case GDK_KP_0: fit_view(); gtk_widget_queue_draw(D.view); return TRUE;
    case GDK_plus: case GDK_KP_Add: case GDK_equal: D.zoom *= 1.25; gtk_widget_queue_draw(D.view); return TRUE;
    case GDK_minus: case GDK_KP_Subtract: D.zoom *= 0.8; gtk_widget_queue_draw(D.view); return TRUE;
    case GDK_v: case GDK_V: gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.role[0]), TRUE); return TRUE;
    case GDK_c: case GDK_C: gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.role[1]), TRUE); return TRUE;
    case GDK_k: case GDK_K: gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.role[2]), TRUE); return TRUE;
    case GDK_a: case GDK_A: gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.role[3]), TRUE); return TRUE;
    case GDK_e: case GDK_E: gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.role[4]), TRUE); return TRUE;
    case GDK_m: case GDK_M: gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.fix), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.fix))); return TRUE;
    case GDK_Delete: on_remove_star(NULL, NULL); return TRUE;
    case GDK_g: case GDK_G: open_curve(); return TRUE;
    }
    return FALSE;
}

/* ---------- tareas largas ---------- */

static void set_busy(int on)
{
    D.busy = on;
    D.cancel = 0;
    if (on) { stop_play(); gtk_widget_show(D.busy_box); } else gtk_widget_hide(D.busy_box);
    GdkCursor *c = on ? gdk_cursor_new(GDK_WATCH) : NULL;
    if (D.win->window) gdk_window_set_cursor(D.win->window, c);
    if (c) gdk_cursor_unref(c);
    while (gtk_events_pending()) gtk_main_iteration();
}

static int progress_cb(int i, int n, const char *name, void *d)
{
    const char *what = d;
    char t[300];
    snprintf(t, sizeof t, "%s %s (%d de %d)", what, name, i + 1, n);
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(D.progress), (double)i / (n > 0 ? n : 1));
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(D.progress), t);
    static gint64 last;
    gint64 now = g_get_monotonic_time();
    if (now - last > 400000) { last = now; refill_frames(); update_curve(); }
    while (gtk_events_pending()) gtk_main_iteration();
    return D.cancel;
}

static int need_align(void)
{
    PmSeries *s = S();
    for (int i = 0; i < s->n; i++) if (s->f[i].state == PM_FR_PENDING) return 1;
    return !s->analyzed;
}

static int do_align(void)
{
    PmSeries *s = S();
    if (!s->n || D.busy || pm_series_shared_busy()) return -1;
    const PmMasters *m;
    PmCalibParams cp, *pcp;
    get_masters(&m, &cp, &pcp);
    set_busy(1);
    char msg[400];
    GTimer *tm = g_timer_new();
    int r = pm_series_analyze(s, m, pcp, 0, progress_cb, (void *)_("Alineando"), msg, sizeof msg);
    double secs = g_timer_elapsed(tm, NULL);
    g_timer_destroy(tm);
    set_busy(0);
    /* Las transformaciones cambiaron: las mediciones viejas no valen. */
    pm_dp_forget(&D.dp);
    pm_series_shared_changed();
    D.fitted = 0;
    if (D.img) { pm_image_free(D.img); D.img = NULL; }
    D.img_i = -1;
    int ok = 0;
    for (int i = 0; i < s->n; i++) ok += frame_ready(i);
    pm_log("diffphot.align", "cuadros=%d alineados=%d segundos=%.1f calibrada=%d %s", s->n, ok, secs, pcp != NULL, msg);
    if (r && !D.cancel) pm_message(GTK_MESSAGE_WARNING, "%s", msg);
    else pm_status(1, _("Alineados %d de %d cuadros en %.0f s%s%s"), ok, s->n, secs, msg[0] ? " · " : "", msg);
    show_frame(D.cur >= 0 ? D.cur : s->ref);
    refresh_all();
    return r;
}

static void on_align(GtkButton *b, gpointer d) { do_align(); }

static void do_measure(int only_pending)
{
    PmSeries *s = S();
    if (!s->n || D.busy) return;
    int nc = 0;
    for (int k = 0; k < D.dp.nst; k++) nc += D.dp.st[k].role == PM_DP_COMP;
    if (!nc || first_var() < 0) {
        pm_message(GTK_MESSAGE_INFO, _("Marcá con clics al menos una variable (V) y una comparación (C) sobre la imagen. "
                                     "Conviene agregar una estrella de chequeo (K)."));
        return;
    }
    for (int k = 0; k < D.dp.nst; k++)
        if (D.dp.st[k].moving && !isfinite(D.dp.st[k].t2)) {
            pm_message(GTK_MESSAGE_INFO, _("%s tiene un solo punto: andá a otro cuadro lejano (End: el último) y, con «Móvil (A)», "
                                         "hacé clic sobre el mismo objeto."), D.dp.st[k].name);
            return;
        }
    if (need_align() && do_align()) return;
    read_params();
    sync_tables();
    const PmMasters *m;
    PmCalibParams cp, *pcp;
    get_masters(&m, &cp, &pcp);
    set_busy(1);
    char msg[400];
    GTimer *tm = g_timer_new();
    int r = pm_dp_measure_all(&D.dp, s, m, pcp, only_pending, progress_cb, (void *)_("Midiendo"), msg, sizeof msg);
    double secs = g_timer_elapsed(tm, NULL);
    g_timer_destroy(tm);
    set_busy(0);
    /* Cuántos cuadros tienen alguna estrella con problemas. */
    int warn = 0;
    for (int i = 0; i < D.dp.nframes; i++) {
        if (!D.dp.done[i]) continue;
        for (int k = 0; k < D.dp.nst; k++) {
            unsigned char fl = pm_dp_meas(&D.dp, i, k)->flags;
            if ((fl & (PM_DPF_LOST | PM_DPF_SAT | PM_DPF_EDGE | PM_DPF_BLEND)) || !(fl & PM_DPF_OK)) { warn++; break; }
        }
    }
    pm_log("diffphot.measure", "cuadros=%d estrellas=%d segundos=%.1f avisos=%d calibrada=%d %s", r, D.dp.nst, secs, warn, pcp != NULL, msg);
    refresh_all();
    show_frame(D.cur);
    if (D.dp.ner && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.eview))) { build_surface(); gtk_widget_queue_draw(D.view); }
    if (r > 0) open_curve();
    if (r < 0) pm_status(1, _("Medición cancelada."));
    else pm_status(1, _("Medidos %d cuadros en %.0f s%s%s"), r, secs,
                   warn ? _(" · revisá los cuadros en naranja (estrellas perdidas, saturadas o en el borde)") : "", msg[0] ? msg : "");
}

static void on_measure(GtkButton *b, gpointer d) { do_measure(0); }
static void on_measure_pending(GtkButton *b, gpointer d) { do_measure(1); }

static void on_measure_this(GtkButton *b, gpointer d)
{
    measure_current();
    refresh_all();
}

static void on_cancel(GtkButton *b, gpointer d) { D.cancel = 1; }

static void on_images(GtkButton *b, gpointer d)
{
    if (D.busy) return;
    int n0 = S()->n;
    if (pm_series_shared_add_dialog(GTK_WINDOW(D.win)) > 0) {
        sync_tables();
        D.fitted = 0;
        if (D.cur < 0 && S()->n) D.cur = S()->ref >= 0 ? S()->ref : 0;
        show_frame(D.cur);
        refresh_all();
        pm_status(1, _("%d imágenes en la lista (se agregaron %d). Ahora «Alinear»."), S()->n, S()->n - n0);
    }
}

static void on_series(GtkButton *b, gpointer d) { pm_series_window(); }

static int confirm(const char *text)
{
    GtkWidget *q = gtk_message_dialog_new(GTK_WINDOW(D.win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_OK_CANCEL, "%s", text);
    int r = gtk_dialog_run(GTK_DIALOG(q)) == GTK_RESPONSE_OK;
    gtk_widget_destroy(q);
    return r;
}

static void on_ref(GtkButton *b, gpointer d)
{
    PmSeries *s = S();
    if (D.busy || D.cur < 0 || D.cur >= s->n) return;
    if (D.dp.nst && !confirm(_("Las estrellas están marcadas sobre la referencia actual. Si cambiás la referencia "
                                         "hay que volver a marcarlas. ¿Seguir?"))) return;
    s->ref = D.cur;
    s->analyzed = 0;
    for (int k = 0; k < s->n; k++) s->f[k].state = PM_FR_PENDING;
    D.dp.nst = 0;
    pm_dp_forget(&D.dp);
    pm_series_shared_changed();
    refresh_all();
    pm_status(1, _("Referencia: %s. Alineá de nuevo."), s->f[D.cur].name);
}

static void on_contrast(GtkSpinButton *sp, gpointer d)
{
    build_surface();
    gtk_widget_queue_draw(D.view);
}

static void on_aligned(GtkToggleButton *b, gpointer d) { gtk_widget_queue_draw(D.view); }

static void on_calib(GtkToggleButton *b, gpointer d)
{
    if (gtk_toggle_button_get_active(b)) {
        const PmMasters *m;
        PmCalibParams cp;
        if (pm_calib_current(&m, &cp)) {
            pm_message(GTK_MESSAGE_INFO, _("Para calibrar al vuelo, armá los masters en Calibración (Ctrl+B) o con clic derecho "
                                         "en los grupos Bias, Dark y Flat de la sesión."));
            gtk_toggle_button_set_active(b, FALSE);
            return;
        }
    }
    if (D.img) { pm_image_free(D.img); D.img = NULL; }
    D.img_i = -1;
    pm_dp_forget(&D.dp);
    show_frame(D.cur);
    refresh_all();
}

/* ---------- exportar, guardar ---------- */

static char *save_dialog(const char *title, const char *defname)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(title, GTK_WINDOW(D.win), GTK_FILE_CHOOSER_ACTION_SAVE,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), defname);
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    char *p = NULL;
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    return p;
}

static void ref_radec(double *ra, double *dec)
{
    PmSeries *s = S();
    *ra = *dec = NAN;
    if (s->ref >= 0 && s->ref < s->n) { *ra = s->f[s->ref].ra; *dec = s->f[s->ref].dec; }
}

static void on_export_csv(GtkButton *b, gpointer d)
{
    if (!D.dp.nst) return;
    char *p = save_dialog(_("Exportar la fotometría (CSV)"), "fotometria_diferencial.csv");
    if (!p) return;
    double ra, dec;
    ref_radec(&ra, &dec);
    if (pm_dp_export_csv(&D.dp, S(), ra, dec, p)) pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), p);
    else { pm_status(1, _("Fotometría exportada: %s"), p); pm_log("diffphot.csv", "out=%s", p); }
    g_free(p);
}

static void on_export_aavso(GtkButton *b, gpointer d)
{
    int v = first_var();
    if (v < 0) return;
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Exportar para la AAVSO (formato extendido)"), GTK_WINDOW(D.win), GTK_DIALOG_MODAL,
                                                 GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    GtkWidget *t = gtk_table_new(4, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(t), 4);
    gtk_table_set_col_spacings(GTK_TABLE(t), 6);
    gtk_container_set_border_width(GTK_CONTAINER(t), 8);
    GtkWidget *obs = gtk_entry_new(), *name = gtk_entry_new(), *filt = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(name), D.dp.st[v].name);
    PmSeries *s = S();
    gtk_entry_set_text(GTK_ENTRY(filt), s->n && s->f[0].filter[0] ? s->f[0].filter : "CV");
    gtk_widget_set_tooltip_text(filt, _("Código de filtro de la AAVSO: V, B, R, I… o CV / CR para sin filtro con cero en V o en R"));
    const char *lab[] = { _("Código de observador"), _("Nombre de la variable (AAVSO)"), _("Filtro") };
    GtkWidget *ent[] = { obs, name, filt };
    for (int i = 0; i < 3; i++) {
        GtkWidget *l = gtk_label_new(lab[i]);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_table_attach(GTK_TABLE(t), l, 0, 1, (guint)i, (guint)i + 1, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(t), ent[i], 1, 2, (guint)i, (guint)i + 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
        gtk_entry_set_activates_default(GTK_ENTRY(ent[i]), TRUE);
    }
    GtkWidget *note = gtk_label_new(_("Fecha en HJD con el centro nominal del campo. Con varias comparaciones hace falta "
                                    "la magnitud de catálogo de cada una (columna «Catálogo»)."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_table_attach(GTK_TABLE(t), note, 0, 2, 3, 4, GTK_FILL, 0, 0, 4);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), t, TRUE, TRUE, 0);
    gtk_widget_show_all(dlg);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        char o[32], nm[64], f[16];
        snprintf(o, sizeof o, "%s", gtk_entry_get_text(GTK_ENTRY(obs)));
        snprintf(nm, sizeof nm, "%s", gtk_entry_get_text(GTK_ENTRY(name)));
        snprintf(f, sizeof f, "%s", gtk_entry_get_text(GTK_ENTRY(filt)));
        gtk_widget_hide(dlg);
        char *p = save_dialog(_("Guardar el informe AAVSO"), "aavso.txt");
        if (p) {
            double ra, dec;
            ref_radec(&ra, &dec);
            char msg[300];
            if (pm_dp_export_aavso(&D.dp, s, v, o, nm, f, ra, dec, p, msg, sizeof msg)) pm_message(GTK_MESSAGE_WARNING, "%s", msg);
            else pm_status(1, _("Informe AAVSO: %s (%s)"), p, msg);
            g_free(p);
        }
    }
    gtk_widget_destroy(dlg);
}


static void on_erase_sel(GtkTreeSelection *sel, gpointer d)
{
    if (D.updating) return;
    GtkTreeModel *m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(sel, &m, &it)) return;
    GtkTreePath *p = gtk_tree_model_get_path(m, &it);
    D.esel = gtk_tree_path_get_indices(p)[0];
    gtk_tree_path_free(p);
    gtk_widget_queue_draw(D.view);
}

static void erase_changed(void)
{
    if (D.eview && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.eview))) build_surface();
    refresh_all();
}

static void on_erase_remove(GtkButton *b, gpointer d)
{
    if (D.esel < 0 || D.esel >= D.dp.ner || D.busy) return;
    pm_dp_remove_erase(&D.dp, D.esel);
    if (D.esel >= D.dp.ner) D.esel = D.dp.ner - 1;
    erase_changed();
}

static void on_erase_clear(GtkButton *b, gpointer d)
{
    if (!D.dp.ner || D.busy) return;
    while (D.dp.ner) pm_dp_remove_erase(&D.dp, D.dp.ner - 1);
    D.esel = -1;
    erase_changed();
}

static void on_erase_view(GtkToggleButton *b, gpointer d)
{
    build_surface();
    gtk_widget_queue_draw(D.view);
}

static void on_erase_write(GtkButton *b, gpointer d)
{
    PmSeries *s = S();
    if (!s->n || D.busy) return;
    if (!D.dp.ner) { pm_message(GTK_MESSAGE_INFO, _("Primero marcá con «Borrar (E)» las estrellas que molestan.")); return; }
    if (need_align() && do_align()) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Carpeta para los cuadros sin las estrellas"), GTK_WINDOW(D.win),
                                                GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                                GTK_STOCK_OK, GTK_RESPONSE_ACCEPT, NULL);
    char *dir = gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc)) : NULL;
    gtk_widget_destroy(fc);
    if (!dir) return;
    read_params();
    sync_tables();
    const PmMasters *m;
    PmCalibParams cp, *pcp;
    get_masters(&m, &cp, &pcp);
    set_busy(1);
    char msg[400];
    int r = pm_dp_write_clean(&D.dp, s, m, pcp, dir, progress_cb, (void *)_("Borrando estrellas"), msg, sizeof msg);
    set_busy(0);
    pm_log("diffphot.erase_write", "dir=%s cuadros=%d estrellas=%d %s", dir, r, D.dp.ner, msg);
    if (r < 0) pm_status(1, _("Cancelado."));
    else pm_status(1, _("%d cuadros sin %d estrellas en %s (nombre_limpio.fits)%s%s"), r, D.dp.ner, dir, msg[0] ? " · " : "", msg);
    g_free(dir);
}

static void on_save_stars(GtkButton *b, gpointer d)
{
    if (!D.dp.nst) return;
    char *p = save_dialog(_("Guardar las estrellas marcadas"), "estrellas.pmdiff");
    if (!p) return;
    read_params();
    if (pm_dp_save(&D.dp, p)) pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), p);
    else pm_status(1, _("Estrellas guardadas: %s"), p);
    g_free(p);
}

static void load_stars(const char *p)
{
    char msg[300];
    if (pm_dp_load(&D.dp, p, msg, sizeof msg)) { pm_message(GTK_MESSAGE_ERROR, "%s", msg); return; }
    sync_tables();
    write_params();
    D.sel = D.dp.nst ? 0 : -1;
    refresh_all();
    pm_status(1, _("Estrellas: %s (%s). Se marcan sobre la referencia de la serie."), p, msg);
}

static void on_load_stars(GtkButton *b, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Abrir estrellas marcadas"), GTK_WINDOW(D.win), GTK_FILE_CHOOSER_ACTION_OPEN,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, _("Estrellas de Photometria (.pmdiff)"));
    gtk_file_filter_add_pattern(ff, "*.pmdiff");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    char *p = NULL;
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (p) { load_stars(p); g_free(p); }
}

/* ---------- sitio: masa de aire cuando la cabecera no sirve ---------- */

static void recompute_airmass(void)
{
    PmSeries *s = S();
    for (int i = 0; i < s->n; i++) {
        PmFrame *f = &s->f[i];
        if (!isfinite(s->site_lat) || !isfinite(s->site_lon) || !isfinite(f->jd) || !isfinite(f->ra) || !isfinite(f->dec)) continue;
        double alt = pm_altitude(f->jd, f->ra, f->dec, s->site_lat, s->site_lon);
        f->airmass = alt > 3 ? pm_airmass_hardie(alt) : NAN;
    }
}

static void on_site(GtkEditable *e, gpointer d)
{
    if (D.updating) return;
    double la = NAN, lo = NAN;
    pm_parse_angle(gtk_entry_get_text(GTK_ENTRY(D.lat)), &la, NULL);
    pm_parse_angle(gtk_entry_get_text(GTK_ENTRY(D.lon)), &lo, NULL);
    if (!isfinite(la) || !isfinite(lo) || fabs(la) > 90 || fabs(lo) > 360) return;
    A.cfg.site_lat = S()->site_lat = la;
    A.cfg.site_lon = S()->site_lon = lo;
    recompute_airmass();
    refill_frames();
    if (D.cur >= 0) show_frame(D.cur);
}

/* ---------- la ventana de la curva de luz ---------- */

static gboolean curve_key(GtkWidget *w, GdkEventKey *ev, gpointer d)
{
    /* Mientras se escribe en un campo (período, época, r, Δ…), las teclas son del campo. */
    GtkWidget *f = gtk_window_get_focus(GTK_WINDOW(D.cwin));
    if (f && (GTK_IS_ENTRY(f) || GTK_IS_SPIN_BUTTON(f))) return FALSE;
    PmSeries *s = S();
    if (!s->n || D.busy) return FALSE;
    switch (ev->keyval) {
    case GDK_Right: case GDK_Page_Down: show_frame(next_frame(D.cur, 1, (ev->state & GDK_SHIFT_MASK) == 0)); return TRUE;
    case GDK_Left: case GDK_Page_Up: show_frame(next_frame(D.cur, -1, (ev->state & GDK_SHIFT_MASK) == 0)); return TRUE;
    case GDK_Home: show_frame(0); return TRUE;
    case GDK_End: show_frame(s->n - 1); return TRUE;
    case GDK_x: case GDK_X: toggle_exclude(D.cur); return TRUE;
    case GDK_0: case GDK_KP_0: pm_plot_reset_zoom(D.plot); pm_plot_reset_zoom(D.cplot); return TRUE;
    case GDK_Escape: gtk_widget_hide(D.cwin); return TRUE;
    case GDK_p: case GDK_P: on_periodogram(NULL, NULL); return TRUE;
    }
    return FALSE;
}

static void on_fit_curve(GtkButton *b, gpointer d)
{
    pm_plot_reset_zoom(D.plot);
    pm_plot_reset_zoom(D.cplot);
}

/* PNG con los dos gráficos, como se ven (con el zoom elegido). */
static void on_curve_png(GtkButton *b, gpointer d)
{
    char *p = save_dialog(_("Guardar la curva de luz (PNG)"), "curva_de_luz.png");
    if (!p) return;
    int W = 1400, H1 = 620, H2 = 300;
    cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H1 + H2);
    cairo_t *cr = cairo_create(sf);
    pm_plot_render(D.plot, cr, W, H1);
    cairo_translate(cr, 0, H1);
    pm_plot_render(D.cplot, cr, W, H2);
    cairo_destroy(cr);
    int ok = cairo_surface_write_to_png(sf, p) == CAIRO_STATUS_SUCCESS;
    cairo_surface_destroy(sf);
    if (!ok) pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), p);
    else { pm_status(1, _("Curva de luz guardada: %s"), p); pm_log("diffphot.png", "out=%s", p); }
    g_free(p);
}

static void on_curve_close(GtkButton *b, gpointer d) { gtk_widget_hide(D.cwin); }

static void set_period_text(double P, double T0)
{
    char t[48];
    snprintf(t, sizeof t, "%.8f", P);
    gtk_entry_set_text(GTK_ENTRY(D.per), t);
    if (isfinite(T0)) { snprintf(t, sizeof t, "%.6f", T0); gtk_entry_set_text(GTK_ENTRY(D.t0), t); }
}

static void on_period_edit(GtkWidget *w, gpointer d)
{
    double P = cur_period();
    char t[64] = "";
    if (isfinite(P)) snprintf(t, sizeof t, "d  (%.4f h)", P * 24);
    else snprintf(t, sizeof t, "d");
    gtk_label_set_text(GTK_LABEL(D.per_h), t);
    if (phase_mode() || xmode() == 4) pm_plot_reset_zoom(D.plot), pm_plot_reset_zoom(D.cplot);
    update_curve();
}

static gboolean on_period_focus_out(GtkWidget *w, GdkEventFocus *ev, gpointer d) { on_period_edit(w, d); return FALSE; }

/* Del periodograma: P y T0 a la curva, que pasa a fase. */
static void use_period_cb(double P, double T0, void *data)
{
    if (!D.cwin) return;
    set_period_text(P, T0);
    if (gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(D.forder)) < 1) gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.forder), 2);
    gtk_combo_box_set_active(GTK_COMBO_BOX(D.xaxis), 4);   /* dispara la actualización */
    on_period_edit(NULL, NULL);
    gtk_window_present(GTK_WINDOW(D.cwin));
}

static void on_periodogram(GtkButton *b, gpointer d)
{
    double *t, *y, *e;
    int *ni, *src, nn, map[PM_NIGHTS_MAX];
    char labels[PM_NIGHTS_MAX][24];
    int n = gather_nights(&t, &y, &e, &ni, &src, labels, &nn, map);
    int v0 = first_var();
    const char *name = v0 >= 0 ? D.dp.st[v0].name : (D.next ? D.ext[0].c.star : "");
    if (n < 6) pm_message(GTK_MESSAGE_INFO, "%s", _("Hacen falta al menos 6 puntos medidos de la variable (en esta serie o en otras noches)."));
    else pm_period_window(GTK_WINDOW(D.cwin), name, t, y, e, n, ni, nn, labels, use_period_cb, NULL);
    g_free(t); g_free(y); g_free(e); g_free(ni); g_free(src);
}

/* ---------- panel de noches ---------- */

static void on_night_toggled(GtkCellRendererToggle *r, char *path, gpointer d)
{
    int row = atoi(path), j = row - 1;
    if (j < 0) D.cur_visible = !D.cur_visible;
    else if (j < D.next) D.ext[j].visible = !D.ext[j].visible;
    pm_plot_reset_zoom(D.plot);
    pm_plot_reset_zoom(D.cplot);
    update_curve();
}

static void on_off_edited(GtkCellRendererText *r, char *path, char *text, gpointer d)
{
    int j = atoi(path) - 1;
    char *end;
    double v = g_ascii_strtod(text, &end);
    if (end == text || !isfinite(v)) return;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.autozero))) {
        pm_status(1, "%s", _("Los ceros se ajustan solos: desmarcá «Ajustar los ceros» para ponerlos a mano."));
        return;
    }
    if (j < 0) D.cur_off = v; else if (j < D.next) D.ext[j].off = v;
    update_curve();
}

static void on_add_nights(GtkButton *b, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Agregar noches (curvas .pmcurve)"), GTK_WINDOW(D.cwin), GTK_FILE_CHOOSER_ACTION_OPEN,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(fc), TRUE);
    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, _("Curvas de luz de Photometria (.pmcurve)"));
    gtk_file_filter_add_pattern(ff, "*.pmcurve");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    GSList *files = NULL;
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    int v0 = first_var(), added = 0;
    for (GSList *l = files; l; l = l->next) {
        char msg[300];
        if (D.next >= PM_NIGHTS_MAX - 1) { pm_message(GTK_MESSAGE_INFO, _("Se pueden combinar hasta %d noches."), PM_NIGHTS_MAX); break; }
        PmCurve c;
        if (pm_curve_load(l->data, v0 >= 0 ? D.dp.st[v0].name : NULL, &c, msg, sizeof msg)) { pm_message(GTK_MESSAGE_WARNING, "%s", msg); continue; }
        D.ext[D.next].c = c;
        D.ext[D.next].visible = 1;
        D.ext[D.next].off = 0;
        D.next++;
        added++;
        pm_log("diffphot.night", "in=%s %s", (char *)l->data, msg);
    }
    g_slist_free_full(files, g_free);
    if (added) {
        pm_plot_reset_zoom(D.plot);
        pm_plot_reset_zoom(D.cplot);
        update_curve();
        pm_status(1, _("%d noches agregadas. Con un período y «Ajustar los ceros», cada noche queda con su cero."), added);
    }
}

static void on_save_night(GtkButton *b, gpointer d)
{
    if (first_var() < 0) { pm_message(GTK_MESSAGE_INFO, "%s", _("Primero marcá una variable y medí la serie.")); return; }
    char nl[24], def[64];
    cur_night_label(nl, sizeof nl);
    snprintf(def, sizeof def, "%s_%s.pmcurve", D.dp.st[first_var()].name, nl);
    char *p = save_dialog(_("Guardar la curva de esta noche"), def);
    if (!p) return;
    char msg[300];
    double geom[3] = { entry_num(D.ast_r), entry_num(D.ast_d), entry_num(D.ast_a) };
    int hasg = cur_moving() && (isfinite(geom[0]) || isfinite(geom[1]));
    if (pm_dp_save_curve(&D.dp, S(), hasg ? geom : NULL, p, msg, sizeof msg)) pm_message(GTK_MESSAGE_ERROR, "%s", msg);
    else { pm_status(1, _("Curva de la noche guardada: %s (%s)"), p, msg); pm_log("diffphot.curve", "out=%s %s", p, msg); }
    g_free(p);
}

static void on_remove_night(GtkButton *b, gpointer d)
{
    GtkTreeModel *m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(D.ntv)), &m, &it)) return;
    int j;
    gtk_tree_model_get(m, &it, NC_IDX, &j, -1);
    if (j < 0) { pm_status(1, "%s", _("Esta serie no se quita: se puede ocultar con su casilla.")); return; }
    pm_curve_free(&D.ext[j].c);
    memmove(&D.ext[j], &D.ext[j + 1], sizeof D.ext[0] * (size_t)(D.next - j - 1));
    D.next--;
    update_curve();
}

static GtkWidget *build_nights_panel(void)
{
    GtkWidget *v = gtk_vbox_new(FALSE, 4);
    D.cur_visible = 1;
    D.nstore = gtk_list_store_new(NC_COLS, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    D.ntv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(D.nstore));
    GtkCellRenderer *tg = gtk_cell_renderer_toggle_new();
    g_signal_connect(tg, "toggled", G_CALLBACK(on_night_toggled), NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(D.ntv), gtk_tree_view_column_new_with_attributes("", tg, "active", NC_VIS, NULL));
    GtkCellRenderer *sw = gtk_cell_renderer_text_new();
    g_object_set(sw, "text", "■", NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(D.ntv), gtk_tree_view_column_new_with_attributes("", sw, "foreground", NC_COLOR, NULL));
    GtkCellRenderer *r = gtk_cell_renderer_text_new();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(_("Noche"), r, "text", NC_NAME, NULL);
    gtk_tree_view_column_set_expand(c, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(D.ntv), c);
    gtk_tree_view_append_column(GTK_TREE_VIEW(D.ntv), gtk_tree_view_column_new_with_attributes("N", gtk_cell_renderer_text_new(), "text", NC_N, NULL));
    GtkCellRenderer *ro = gtk_cell_renderer_text_new();
    g_object_set(ro, "editable", TRUE, NULL);
    g_signal_connect(ro, "edited", G_CALLBACK(on_off_edited), NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(D.ntv), gtk_tree_view_column_new_with_attributes(_("Cero"), ro, "text", NC_OFF, NULL));
    gtk_widget_set_tooltip_text(D.ntv, _("Casilla: mostrar u ocultar la noche. Cero: lo que se le resta a esa noche para llevarla a la escala "
                                       "de la primera; se ajusta solo con un período, o se escribe a mano"));
    GtkWidget *scw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scw), D.ntv);
    gtk_widget_set_size_request(scw, 250, 120);
    gtk_box_pack_start(GTK_BOX(v), scw, TRUE, TRUE, 0);
    D.autozero = gtk_check_button_new_with_label(_("Ajustar los ceros (con el período)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.autozero), TRUE);
    gtk_widget_set_tooltip_text(D.autozero, _("Un cero por noche ajustado junto con la serie de Fourier (Harris et al. 1989). Hace falta "
                                            "un período y un orden de Fourier; sin catálogo, cada noche tiene su propio cero"));
    g_signal_connect_swapped(D.autozero, "toggled", G_CALLBACK(update_curve), NULL);
    gtk_box_pack_start(GTK_BOX(v), D.autozero, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), btn(_("Agregar noches…"), _("Curvas de otras noches del mismo campo (.pmcurve, guardadas con el botón de abajo)"),
                                       G_CALLBACK(on_add_nights)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), btn(_("Guardar esta noche…"), _("La curva de esta serie (variables y chequeo, en HJD) para combinarla después con otras noches"),
                                       G_CALLBACK(on_save_night)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), btn(_("Quitar noche"), _("Quitar la noche elegida en la lista"), G_CALLBACK(on_remove_night)), FALSE, FALSE, 0);
    return v;
}

/* ALCDEF: un bloque por noche a la vista (la de esta serie y las agregadas que sean móviles). */
static void on_alcdef(GtkButton *b, gpointer d)
{
    int v0 = first_var();
    if (!any_moving()) { pm_message(GTK_MESSAGE_INFO, "%s", _("ALCDEF es para asteroides: marcá el objeto como «Móvil (A)» o agregá noches de un móvil.")); return; }
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Exportar a ALCDEF (curvas de luz de asteroides)"), GTK_WINDOW(D.cwin), GTK_DIALOG_MODAL,
                                                 GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    GtkWidget *t = gtk_table_new(9, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(t), 3);
    gtk_table_set_col_spacings(GTK_TABLE(t), 6);
    gtk_container_set_border_width(GTK_CONTAINER(t), 8);
    static char num[16], nam[32], desig[32], filt[8] = "C", band[8] = "V";
    if (!nam[0] && v0 >= 0) snprintf(nam, sizeof nam, "%s", D.dp.st[v0].name);
    const char *lab[] = { _("Número (0 si no tiene)"), _("Nombre"), _("Designación MPC (opcional)"), _("Observador (CONTACTNAME)"),
                          _("Contacto (correo, dirección)"), _("Código MPC del observatorio"), _("Filtro (C = sin filtro)"), _("Banda de las magnitudes") };
    const char *val[] = { num, nam, desig, A.cfg.obs_name, A.cfg.obs_contact, A.cfg.obs_mpc, filt, band };
    GtkWidget *e[8];
    for (int i = 0; i < 8; i++) {
        GtkWidget *l = gtk_label_new(lab[i]);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        e[i] = gtk_entry_new();
        gtk_entry_set_text(GTK_ENTRY(e[i]), val[i]);
        gtk_entry_set_activates_default(GTK_ENTRY(e[i]), TRUE);
        gtk_table_attach(GTK_TABLE(t), l, 0, 1, (guint)i, (guint)i + 1, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(t), e[i], 1, 2, (guint)i, (guint)i + 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    }
    GtkWidget *note = gtk_label_new(_("Un bloque por noche, con JD a mitad de exposición sin corregir por tiempo de luz y magnitudes sin "
                                    "reducir, como pide el estándar (v2.3). Diferenciales si las comparaciones no tienen catálogo."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_widget_set_size_request(note, 380, -1);
    gtk_table_attach(GTK_TABLE(t), note, 0, 2, 8, 9, GTK_FILL, 0, 0, 6);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), t, TRUE, TRUE, 0);
    gtk_widget_show_all(dlg);
    int ok = gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK;
    if (ok) {
        snprintf(num, sizeof num, "%s", gtk_entry_get_text(GTK_ENTRY(e[0])));
        snprintf(nam, sizeof nam, "%s", gtk_entry_get_text(GTK_ENTRY(e[1])));
        snprintf(desig, sizeof desig, "%s", gtk_entry_get_text(GTK_ENTRY(e[2])));
        snprintf(A.cfg.obs_name, sizeof A.cfg.obs_name, "%s", gtk_entry_get_text(GTK_ENTRY(e[3])));
        snprintf(A.cfg.obs_contact, sizeof A.cfg.obs_contact, "%s", gtk_entry_get_text(GTK_ENTRY(e[4])));
        snprintf(A.cfg.obs_mpc, sizeof A.cfg.obs_mpc, "%s", gtk_entry_get_text(GTK_ENTRY(e[5])));
        snprintf(filt, sizeof filt, "%s", gtk_entry_get_text(GTK_ENTRY(e[6])));
        snprintf(band, sizeof band, "%s", gtk_entry_get_text(GTK_ENTRY(e[7])));
        pm_config_save();
    }
    gtk_widget_destroy(dlg);
    if (!ok) return;
    char def[64];
    snprintf(def, sizeof def, "%s.alcdef.txt", nam[0] ? nam : "asteroide");
    for (char *q = def; *q; q++) if (*q == ' ' || *q == '/') *q = '_';
    char *p = save_dialog(_("Guardar el archivo ALCDEF"), def);
    if (!p) return;
    FILE *f = fopen(p, "w");
    if (!f) { pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), p); g_free(p); return; }
    PmAlcdefMeta m;
    memset(&m, 0, sizeof m);
    m.number = atoi(num);
    snprintf(m.name, sizeof m.name, "%s", nam);
    snprintf(m.desig, sizeof m.desig, "%s", desig);
    snprintf(m.contact, sizeof m.contact, "%s", A.cfg.obs_name);
    snprintf(m.contactinfo, sizeof m.contactinfo, "%s", A.cfg.obs_contact);
    snprintf(m.observers, sizeof m.observers, "%s", A.cfg.obs_name);
    snprintf(m.mpccode, sizeof m.mpccode, "%s", A.cfg.obs_mpc);
    snprintf(m.filter, sizeof m.filter, "%s", filt);
    snprintf(m.magband, sizeof m.magband, "%s", band);
    m.lat = A.cfg.site_lat;
    m.lon = A.cfg.site_lon;
    int blocks = 0, pts = 0;
    PmSeries *s = S();
    if (D.cur_visible && cur_moving() && s->n && D.dp.nframes == s->n) {
        int n = s->n, allcat = 1, ncomp = 0;
        for (int k = 0; k < D.dp.nst; k++) if (D.dp.st[k].role == PM_DP_COMP) { ncomp++; if (!isfinite(D.dp.st[k].cat)) allcat = 0; }
        double *jd = g_new(double, n), *mv = g_new(double, n), *ev = g_new(double, n);
        pm_dp_curve(&D.dp, s, v0, mv, ev, NULL);
        for (int i = 0; i < n; i++) jd[i] = s->f[i].jd;
        m.differ = !(allcat && ncomp);
        m.phase = entry_num(D.ast_a);
        m.exposure = (int)lround(s->f[s->ref >= 0 ? s->ref : 0].exptime);
        if (pm_alcdef_block(f, &m, jd, mv, ev, n) == 0) { blocks++; for (int i = 0; i < n; i++) pts += isfinite(mv[i]); }
        g_free(jd); g_free(mv); g_free(ev);
    }
    for (int j = 0; j < D.next; j++) {
        PmCurve *c = &D.ext[j].c;
        if (!D.ext[j].visible || !c->moving) continue;
        m.differ = !c->catalog;
        m.phase = c->alpha;
        m.exposure = 0;
        if (pm_alcdef_block(f, &m, c->jd, c->y, c->e, c->n) == 0) { blocks++; pts += c->n; }
    }
    int bad = fclose(f) != 0;
    if (bad || !blocks) pm_message(GTK_MESSAGE_WARNING, _("No se escribió ninguna noche en «%s»."), p);
    else { pm_status(1, _("ALCDEF: %d noches, %d puntos en %s"), blocks, pts, p); pm_log("diffphot.alcdef", "out=%s noches=%d puntos=%d", p, blocks, pts); }
    g_free(p);
}

static void on_activity(GtkButton *b, gpointer d)
{
    int k = -1;
    for (int j = 0; j < D.dp.nst && k < 0; j++) if (D.dp.st[j].moving) k = j;
    if (k < 0) k = first_var();
    PmSeries *s = S();
    if (k < 0 || D.dp.nframes != s->n) { pm_message(GTK_MESSAGE_INFO, "%s", _("Primero marcá el objeto y medí la serie.")); return; }
    int any = 0;
    for (int i = 0; i < s->n; i++) any |= D.dp.done[i];
    if (!any) { pm_message(GTK_MESSAGE_INFO, "%s", _("Primero marcá el objeto y medí la serie.")); return; }
    const char *band = s->ref >= 0 && s->ref < s->n ? s->f[s->ref].filter : "";
    pm_activity_window(GTK_WINDOW(D.cwin), s, &D.dp, k, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(D.calib)),
                       entry_num(D.ast_r), entry_num(D.ast_d), entry_num(D.ast_a), band);
}

static void on_ast_changed(GtkWidget *w, gpointer d) { pm_plot_reset_zoom(D.plot); pm_plot_reset_zoom(D.cplot); update_curve(); }
static gboolean on_ast_focus_out(GtkWidget *w, GdkEventFocus *ev, gpointer d) { update_curve(); return FALSE; }

static GtkWidget *build_ast_row(void)
{
    GtkWidget *h = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(h), gtk_label_new(_("Asteroide:")), FALSE, FALSE, 0);
    const char *lab[] = { "r", _("UA   Δ"), _("UA   α"), "°" };
    GtkWidget **ent[] = { &D.ast_r, &D.ast_d, &D.ast_a };
    const char *tip[] = { _("Distancia al Sol de esta noche (UA), de una efeméride (JPL Horizons, MPC)"),
                          _("Distancia a la Tierra de esta noche (UA): da el tiempo de luz y la magnitud reducida"),
                          _("Ángulo de fase de esta noche (grados); va al ALCDEF") };
    for (int i = 0; i < 3; i++) {
        gtk_box_pack_start(GTK_BOX(h), gtk_label_new(lab[i]), FALSE, FALSE, 0);
        *ent[i] = gtk_entry_new();
        gtk_entry_set_width_chars(GTK_ENTRY(*ent[i]), 7);
        gtk_widget_set_tooltip_text(*ent[i], tip[i]);
        g_signal_connect(*ent[i], "activate", G_CALLBACK(on_ast_changed), NULL);
        g_signal_connect(*ent[i], "focus-out-event", G_CALLBACK(on_ast_focus_out), NULL);
        gtk_box_pack_start(GTK_BOX(h), *ent[i], FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(h), gtk_label_new(lab[3]), FALSE, FALSE, 0);
    D.ast_ltc = gtk_check_button_new_with_label(_("Tiempo de luz"));
    gtk_widget_set_tooltip_text(D.ast_ltc, _("Restar Δ/c a los tiempos (cada noche con su Δ): necesario para juntar noches con distancias distintas"));
    g_signal_connect(D.ast_ltc, "toggled", G_CALLBACK(on_ast_changed), NULL);
    gtk_box_pack_start(GTK_BOX(h), D.ast_ltc, FALSE, FALSE, 8);
    D.ast_red = gtk_check_button_new_with_label(_("Magnitudes reducidas"));
    gtk_widget_set_tooltip_text(D.ast_red, _("Restar 5·log10(r·Δ) (cada noche con su r y Δ). La variación por el ángulo de fase queda en el cero de cada noche"));
    g_signal_connect(D.ast_red, "toggled", G_CALLBACK(on_ast_changed), NULL);
    gtk_box_pack_start(GTK_BOX(h), D.ast_red, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(h), pm_experimental() ? btn(_("Actividad y Afρ…"), _("Apilar siguiendo al objeto y comparar su perfil con el de las estrellas (¿tiene coma?), "
                                                                "y calcular Afρ en función de ρ"), G_CALLBACK(on_activity))
                                                : btn(_("Actividad…"), _("Apilar siguiendo al objeto y comparar su perfil con el de las estrellas (¿tiene coma?)"),
                                                      G_CALLBACK(on_activity)), FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(h), btn(_("ALCDEF…"), _("Exportar las noches del asteroide al formato ALCDEF (curvas de luz de asteroides)"),
                                     G_CALLBACK(on_alcdef)), FALSE, FALSE, 0);
    return h;
}

static void build_curve(void)
{
    D.cwin = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(D.cwin), _("Curva de luz — Sculptor Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(D.cwin), GTK_WINDOW(D.win));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(D.cwin), TRUE);
    {
        GdkScreen *sc = gdk_screen_get_default();
        int sw = gdk_screen_get_width(sc), sh = gdk_screen_get_height(sc);
        gtk_window_set_default_size(GTK_WINDOW(D.cwin), sw - 80 < 1100 ? sw - 80 : 1100, sh - 100 < 720 ? sh - 100 : 720);
    }
    g_signal_connect(D.cwin, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    g_signal_connect(D.cwin, "key-press-event", G_CALLBACK(curve_key), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 6);
    gtk_container_add(GTK_CONTAINER(D.cwin), vb);

    GtkWidget *tb = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(tb), gtk_label_new(_("Eje x")), FALSE, FALSE, 0);
    D.xaxis = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(D.xaxis), _("Hora UT"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(D.xaxis), "HJD");
    gtk_combo_box_append_text(GTK_COMBO_BOX(D.xaxis), "JD");
    gtk_combo_box_append_text(GTK_COMBO_BOX(D.xaxis), _("Cuadro"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(D.xaxis), _("Fase"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(D.xaxis), 0);
    gtk_widget_set_tooltip_text(D.xaxis, _("«Fase» pliega la curva con el período y la época de abajo (HJD)"));
    g_signal_connect_swapped(D.xaxis, "changed", G_CALLBACK(on_fit_curve), NULL);
    g_signal_connect_swapped(D.xaxis, "changed", G_CALLBACK(update_curve), NULL);
    gtk_box_pack_start(GTK_BOX(tb), D.xaxis, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), gtk_label_new(_("Abajo")), FALSE, FALSE, 6);
    D.lower = gtk_combo_box_new_text();
    const char *lows[] = { _("Chequeo"), _("Comparaciones"), _("Masa de aire"), _("FWHM"), _("Fondo"), _("Transparencia"), _("Residuos del ajuste"),
                           _("PSF: FWHM y elongación"), _("PSF: ¿extendido? (qfit)") };
    for (int k = 0; k < 9; k++) gtk_combo_box_append_text(GTK_COMBO_BOX(D.lower), lows[k]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(D.lower), 0);
    gtk_widget_set_tooltip_text(D.lower, _("Qué mostrar debajo de la curva para controlarla: la estrella de chequeo, cada comparación "
                                         "contra las demás, o las condiciones de cada cuadro"));
    g_signal_connect_swapped(D.lower, "changed", G_CALLBACK(update_curve), NULL);
    gtk_box_pack_start(GTK_BOX(tb), D.lower, FALSE, FALSE, 0);
    D.errbars = gtk_check_button_new_with_label(_("Barras de error"));
    g_signal_connect_swapped(D.errbars, "toggled", G_CALLBACK(update_curve), NULL);
    gtk_box_pack_start(GTK_BOX(tb), D.errbars, FALSE, FALSE, 6);
    D.warnpts = gtk_check_button_new_with_label(_("Separar cuadros con avisos"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.warnpts), TRUE);
    gtk_widget_set_tooltip_text(D.warnpts, _("Mostrar en cruces naranjas los cuadros donde alguna estrella quedó perdida, saturada o en el borde"));
    g_signal_connect_swapped(D.warnpts, "toggled", G_CALLBACK(update_curve), NULL);
    gtk_box_pack_start(GTK_BOX(tb), D.warnpts, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(tb), btn(_("Cerrar"), _("Cerrar esta ventana (Esc); la curva no se pierde"), G_CALLBACK(on_curve_close)), FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(tb), btn(_("AAVSO…"), _("Formato extendido de la AAVSO para la primera variable"), G_CALLBACK(on_export_aavso)), FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(tb), btn(_("Datos CSV…"), _("Todos los cuadros: tiempos (JD, HJD, BJD_TDB), Δm, errores, posiciones, flujos, cielo, picos y avisos"),
                                      G_CALLBACK(on_export_csv)), FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(tb), btn(_("PNG…"), _("Guardar los dos gráficos como se ven, en una imagen"), G_CALLBACK(on_curve_png)), FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(tb), btn(_("Ajustar"), _("Volver a ver todos los puntos (0 o doble clic en el gráfico)"), G_CALLBACK(on_fit_curve)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), tb, FALSE, FALSE, 0);

    /* Período: plegado en fase, ajuste de Fourier y periodograma. */
    GtkWidget *pb = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(pb), gtk_label_new(_("Período")), FALSE, FALSE, 0);
    D.per = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(D.per), 12);
    gtk_widget_set_tooltip_text(D.per, _("Período en días (Enter para aplicar). Se puede traer del periodograma con clic derecho"));
    g_signal_connect(D.per, "activate", G_CALLBACK(on_period_edit), NULL);
    g_signal_connect(D.per, "focus-out-event", G_CALLBACK(on_period_focus_out), NULL);
    gtk_box_pack_start(GTK_BOX(pb), D.per, FALSE, FALSE, 0);
    D.per_h = gtk_label_new("d");
    gtk_box_pack_start(GTK_BOX(pb), D.per_h, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pb), gtk_label_new(_("Época T0 (HJD)")), FALSE, FALSE, 8);
    D.t0 = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(D.t0), 15);
    gtk_widget_set_tooltip_text(D.t0, _("Fase 0. Desde el periodograma: el máximo de brillo del ajuste. Para una eclipsante, poné el mínimo primario"));
    g_signal_connect(D.t0, "activate", G_CALLBACK(on_period_edit), NULL);
    g_signal_connect(D.t0, "focus-out-event", G_CALLBACK(on_period_focus_out), NULL);
    gtk_box_pack_start(GTK_BOX(pb), D.t0, FALSE, FALSE, 0);
    D.cycles = gtk_check_button_new_with_label(_("Dos ciclos"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.cycles), TRUE);
    g_signal_connect_swapped(D.cycles, "toggled", G_CALLBACK(update_curve), NULL);
    gtk_box_pack_start(GTK_BOX(pb), D.cycles, FALSE, FALSE, 8);
    gtk_box_pack_start(GTK_BOX(pb), gtk_label_new(_("Fourier")), FALSE, FALSE, 4);
    D.forder = gtk_spin_button_new_with_range(0, PM_FOURIER_MAX, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.forder), 2);
    gtk_widget_set_tooltip_text(D.forder, _("Orden de la serie de Fourier que se ajusta con el período (0 = sin ajuste). "
                                          "Amplitud y residuos salen de este ajuste"));
    g_signal_connect_swapped(D.forder, "value-changed", G_CALLBACK(update_curve), NULL);
    gtk_box_pack_start(GTK_BOX(pb), D.forder, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(pb), btn(_("Periodograma…"), _("Buscar el período: Lomb-Scargle, PDM o Fourier, en otra ventana (P)"),
                                      G_CALLBACK(on_periodogram)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), pb, FALSE, FALSE, 0);
    D.ast_box = build_ast_row();
    gtk_box_pack_start(GTK_BOX(vb), D.ast_box, FALSE, FALSE, 0);

    D.plot = pm_plot_new(500, 260);
    D.cplot = pm_plot_new(500, 120);
    PmPlot *ps[2] = { D.plot, D.cplot };
    for (int k = 0; k < 2; k++) {
        ps[k]->yinvert = 1;
        ps[k]->interactive = 1;
        ps[k]->on_pick = on_pick;
        ps[k]->hover_text = hover_text;
        ps[k]->click_data = ps[k];
    }
    D.plot->on_zoom = on_zoom_top;
    D.cplot->on_zoom = on_zoom_low;
    D.cpaned = gtk_vpaned_new();
    gtk_paned_pack1(GTK_PANED(D.cpaned), D.plot->area, TRUE, TRUE);
    gtk_paned_pack2(GTK_PANED(D.cpaned), D.cplot->area, TRUE, TRUE);
    GtkWidget *hp = gtk_hpaned_new();
    gtk_paned_pack1(GTK_PANED(hp), D.cpaned, TRUE, TRUE);
    gtk_paned_pack2(GTK_PANED(hp), framed(_("Noches"), build_nights_panel()), FALSE, TRUE);
    gtk_box_pack_start(GTK_BOX(vb), hp, TRUE, TRUE, 0);
    D.cstats = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(D.cstats), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(D.cstats), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(vb), D.cstats, FALSE, FALSE, 0);
    GtkWidget *hint = gtk_label_new(_("Clic en un punto: muestra ese cuadro en la ventana principal · arrastrar: zoom de caja · "
                                     "doble clic o 0: ajustar · ← →: cuadro anterior y siguiente · X: excluir"));
    gtk_misc_set_alignment(GTK_MISC(hint), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(hint), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(vb), hint, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
}

static void open_curve(void)
{
    int fresh = !D.cwin;
    if (fresh) build_curve();
    gtk_widget_show(D.cwin);
    if (fresh) {
        int h = D.cwin->allocation.height > 100 ? D.cwin->allocation.height : 700;
        gtk_paned_set_position(GTK_PANED(D.cpaned), (int)(h * 0.58));
    }
    gtk_window_present(GTK_WINDOW(D.cwin));
    update_curve();
}

/* ---------- la ventana ---------- */

static GtkWidget *btn(const char *label, const char *tip, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    gtk_widget_set_tooltip_text(b, tip);
    gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
    g_signal_connect(b, "clicked", cb, NULL);
    return b;
}

static GtkWidget *spin(double lo, double hi, double step, int digits, double val, const char *tip)
{
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), (guint)digits);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    gtk_widget_set_tooltip_text(s, tip);
    gtk_widget_set_size_request(s, 62, -1);
    g_signal_connect(s, "value-changed", G_CALLBACK(on_param), NULL);
    return s;
}

static GtkWidget *framed(const char *t, GtkWidget *w)
{
    GtkWidget *f = gtk_frame_new(t);
    gtk_container_set_border_width(GTK_CONTAINER(w), 4);
    gtk_container_add(GTK_CONTAINER(f), w);
    return f;
}

static void build(void)
{
    pm_dp_init(&D.dp);
    D.cur = -1;
    D.img_i = -1;
    D.sel = -1;
    D.zoom = 1;
    D.dp.p.saturation = A.cfg.saturation;
    D.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(D.win), _("Fotometría diferencial — Sculptor Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(D.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(D.win), TRUE);
    {
        GdkScreen *sc = gdk_screen_get_default();
        int sw = gdk_screen_get_width(sc), sh = gdk_screen_get_height(sc);
        gtk_window_set_default_size(GTK_WINDOW(D.win), sw - 40 < 1280 ? sw - 40 : 1280, sh - 60 < 860 ? sh - 60 : 860);
    }
    g_signal_connect(D.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    g_signal_connect(D.win, "key-press-event", G_CALLBACK(on_key), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 3);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(D.win), vb);

    /* Barra: los pasos en orden. */
    GtkWidget *tb = gtk_hbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(tb), btn(_("1. Imágenes…"), _("Agregar archivos FITS a la lista (solo se leen las cabeceras); es la misma lista de la ventana Serie"),
                                        G_CALLBACK(on_images)), FALSE, FALSE, 0);
    D.calib = gtk_check_button_new_with_label(_("Calibrar al vuelo"));
    gtk_widget_set_tooltip_text(D.calib, _("Aplicar los masters de Calibración al leer cada cuadro (no se escribe nada a disco)"));
    {
        const PmMasters *m;
        PmCalibParams cp;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.calib), pm_calib_current(&m, &cp) == 0);
    }
    g_signal_connect(D.calib, "toggled", G_CALLBACK(on_calib), NULL);
    gtk_box_pack_start(GTK_BOX(tb), D.calib, FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(tb), btn(_("2. Alinear"), _("Leer cada cuadro una vez y calcular su transformación a la referencia (sin remuestrear)"),
                                        G_CALLBACK(on_align)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), btn(_("Referencia"), _("Usar el cuadro mostrado como referencia"), G_CALLBACK(on_ref)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), gtk_vseparator_new(), FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(tb), gtk_label_new(_("3. Marcar:")), FALSE, FALSE, 0);
    const char *rl[] = { _("Variable (V)"), _("Comparación (C)"), _("Chequeo (K)"), _("Móvil (A)"), _("Borrar (E)") };
    GSList *grp = NULL;
    for (int r = 0; r < 5; r++) {
        D.role[r] = gtk_radio_button_new_with_label(grp, rl[r]);
        grp = gtk_radio_button_get_group(GTK_RADIO_BUTTON(D.role[r]));
        gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(D.role[r]), FALSE);
        gtk_widget_set_tooltip_text(D.role[r], r == 4 ? _("Estrella que molesta (junto a la traza de un asteroide, pegada a una comparación…): "
                                                         "un clic la agrega a la lista «Estrellas a borrar»; en cada cuadro se ajusta con la PSF "
                                                         "y se resta antes de medir. Se ubica con el alineado o con el WCS")
                                             : r == 3 ? _("Asteroide o cometa: un clic en un cuadro y otro clic en otro cuadro lejano (el último, "
                                                         "por ejemplo); en los demás se interpola por la hora")
                                                    : _("Un clic sobre una estrella de la imagen la agrega con este papel (al centroide)"));
        gtk_box_pack_start(GTK_BOX(tb), D.role[r], FALSE, FALSE, 0);
    }
    D.fix = gtk_toggle_button_new_with_label(_("A mano (M)"));
    gtk_widget_set_tooltip_text(D.fix, _("Con esto apretado, un clic pone la estrella elegida en la lista en ese lugar, solo en este cuadro "
                                       "(para estrellas perdidas). Se vuelve a medir el cuadro"));
    gtk_box_pack_start(GTK_BOX(tb), D.fix, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(tb), gtk_vseparator_new(), FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(tb), btn(_("4. Medir todo"), _("Leer cada cuadro alineado y no excluido una vez y medir todas las estrellas"),
                                        G_CALLBACK(on_measure)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), btn(_("Medir pendientes"), _("Solo los cuadros que todavía no se midieron"), G_CALLBACK(on_measure_pending)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), gtk_vseparator_new(), FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(tb), btn(_("5. Curva de luz…"), _("Abrir la ventana de la curva de luz (G); se abre sola al terminar de medir"),
                                        G_CALLBACK(open_curve)), FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(tb), btn(_("Serie…"), _("Abrir la ventana Serie: calidad, transparencia, FWHM y exclusión automática"),
                                      G_CALLBACK(on_series)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), tb, FALSE, FALSE, 0);

    /* Centro: cuadros | imagen | estrellas y parámetros. */
    GtkWidget *hp = gtk_hpaned_new();
    D.fstore = gtk_list_store_new(FC_COLS, G_TYPE_INT, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                  G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    D.ftv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(D.fstore));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(D.ftv), TRUE);
    {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        gtk_tree_view_append_column(GTK_TREE_VIEW(D.ftv), gtk_tree_view_column_new_with_attributes("#", r, "text", FC_N, "foreground", FC_FG, NULL));
        GtkCellRenderer *t = gtk_cell_renderer_toggle_new();
        g_signal_connect(t, "toggled", G_CALLBACK(on_excl_toggled), NULL);
        gtk_tree_view_append_column(GTK_TREE_VIEW(D.ftv), gtk_tree_view_column_new_with_attributes(_("Excl."), t, "active", FC_EXCL, NULL));
        const char *h[] = { _("Hora UT"), "X", "FWHM", _("Estado"), "Δm V", _("Avisos") };
        for (int c = 0; c < 6; c++) {
            GtkCellRenderer *rr = gtk_cell_renderer_text_new();
            GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(h[c], rr, "text", FC_TIME + c, "foreground", FC_FG, NULL);
            gtk_tree_view_column_set_resizable(col, TRUE);
            gtk_tree_view_append_column(GTK_TREE_VIEW(D.ftv), col);
        }
    }
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(D.ftv)), "changed", G_CALLBACK(on_frame_sel), NULL);
    GtkWidget *fsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(fsw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(fsw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(fsw), D.ftv);
    gtk_widget_set_size_request(fsw, 300, -1);
    gtk_paned_pack1(GTK_PANED(hp), fsw, FALSE, TRUE);

    GtkWidget *hp2 = gtk_hpaned_new();
    GtkWidget *cv = gtk_vbox_new(FALSE, 2);
    D.view = gtk_drawing_area_new();
    gtk_widget_set_size_request(D.view, 380, 260);
    GTK_WIDGET_SET_FLAGS(D.view, GTK_CAN_FOCUS);
    gtk_widget_add_events(D.view, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK | GDK_SCROLL_MASK);
    g_signal_connect(D.view, "expose-event", G_CALLBACK(view_expose), NULL);
    g_signal_connect(D.view, "button-press-event", G_CALLBACK(on_press), NULL);
    g_signal_connect(D.view, "button-release-event", G_CALLBACK(on_release), NULL);
    g_signal_connect(D.view, "motion-notify-event", G_CALLBACK(on_motion), NULL);
    g_signal_connect(D.view, "scroll-event", G_CALLBACK(on_scroll), NULL);
    gtk_box_pack_start(GTK_BOX(cv), D.view, TRUE, TRUE, 0);
    GtkWidget *nav = gtk_hbox_new(FALSE, 3);
    D.play = gtk_toggle_button_new_with_label(_("▶ Blink"));
    gtk_widget_set_tooltip_text(D.play, _("Pasar los cuadros alineados y no excluidos de a uno (Espacio o B; Esc para). "
                                        "Solo hay un cuadro en memoria a la vez"));
    g_signal_connect(D.play, "toggled", G_CALLBACK(on_play), NULL);
    gtk_box_pack_start(GTK_BOX(nav), D.play, FALSE, FALSE, 0);
    D.speed = gtk_combo_box_new_text();
    for (int k = 0; k < 4; k++) { char t[8]; snprintf(t, sizeof t, "%d×", SPEEDS[k]); gtk_combo_box_append_text(GTK_COMBO_BOX(D.speed), t); }
    gtk_combo_box_set_active(GTK_COMBO_BOX(D.speed), A.blink_speed >= 0 && A.blink_speed < 4 ? A.blink_speed : 0);
    gtk_widget_set_tooltip_text(D.speed, _("Velocidad del blink (1× = el intervalo de Ventana → Intervalo del blink)"));
    g_signal_connect(D.speed, "changed", G_CALLBACK(on_speed), NULL);
    gtk_box_pack_start(GTK_BOX(nav), D.speed, FALSE, FALSE, 0);
    D.slider = gtk_hscale_new_with_range(1, 2, 1);
    gtk_scale_set_digits(GTK_SCALE(D.slider), 0);
    gtk_scale_set_value_pos(GTK_SCALE(D.slider), GTK_POS_LEFT);
    g_signal_connect(D.slider, "value-changed", G_CALLBACK(on_slider), NULL);
    gtk_box_pack_start(GTK_BOX(nav), D.slider, TRUE, TRUE, 4);
    D.aligned = gtk_check_button_new_with_label(_("Alineada"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(D.aligned), TRUE);
    gtk_widget_set_tooltip_text(D.aligned, _("Mostrar cada cuadro llevado a la referencia (solo para mirar: se mide sobre los píxeles originales)"));
    g_signal_connect(D.aligned, "toggled", G_CALLBACK(on_aligned), NULL);
    gtk_box_pack_start(GTK_BOX(nav), D.aligned, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(nav), gtk_label_new(_("Contraste")), FALSE, FALSE, 2);
    D.contrast = gtk_spin_button_new_with_range(5, 2000, 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(D.contrast), 40);
    gtk_widget_set_tooltip_text(D.contrast, _("Blanco en fondo + N·σ"));
    g_signal_connect(D.contrast, "value-changed", G_CALLBACK(on_contrast), NULL);
    gtk_box_pack_start(GTK_BOX(nav), D.contrast, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(cv), nav, FALSE, FALSE, 0);
    D.frame_lbl = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(D.frame_lbl), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(cv), D.frame_lbl, FALSE, FALSE, 0);
    gtk_paned_pack1(GTK_PANED(hp2), cv, TRUE, TRUE);

    /* Derecha: estrellas y aperturas. */
    GtkWidget *rv = gtk_vbox_new(FALSE, 4);
    D.sstore = gtk_list_store_new(SC_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    D.stv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(D.sstore));
    {
        const char *h[] = { _("Papel"), _("Nombre"), "x", "y", _("Catálogo"), _("En este cuadro") };
        for (int c = 0; c < 6; c++) {
            GtkCellRenderer *r = gtk_cell_renderer_text_new();
            if (c == SC_NAME) { g_object_set(r, "editable", TRUE, NULL); g_signal_connect(r, "edited", G_CALLBACK(on_name_edited), NULL); }
            if (c == SC_CAT) { g_object_set(r, "editable", TRUE, NULL); g_signal_connect(r, "edited", G_CALLBACK(on_cat_edited), NULL); }
            GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(h[c], r, "text", c, "foreground", SC_FG, NULL);
            gtk_tree_view_column_set_resizable(col, TRUE);
            gtk_tree_view_append_column(GTK_TREE_VIEW(D.stv), col);
        }
    }
    gtk_widget_set_tooltip_text(D.stv, _("Nombre y magnitud de catálogo se editan con un clic. Con catálogo en todas las comparaciones "
                                       "la curva queda en esa escala"));
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(D.stv)), "changed", G_CALLBACK(on_star_sel), NULL);
    GtkWidget *ssw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(ssw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(ssw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(ssw), D.stv);
    gtk_widget_set_size_request(ssw, 320, 150);
    GtkWidget *sv = gtk_vbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(sv), ssw, TRUE, TRUE, 0);
    GtkWidget *sb = gtk_hbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(sb), btn(_("Quitar"), _("Quitar la estrella elegida (Supr)"), G_CALLBACK(on_remove_star)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(sb), btn(_("Quitar la corrección"), _("Volver a la posición automática en este cuadro"), G_CALLBACK(on_clear_manual)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(sb), btn(_("Medir este cuadro"), _("Medir solo el cuadro mostrado"), G_CALLBACK(on_measure_this)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(sv), sb, FALSE, FALSE, 0);
    GtkWidget *sb2 = gtk_hbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(sb2), btn(_("Guardar…"), _("Guardar estrellas, nombres, catálogo y aperturas (.pmdiff) para otra noche del mismo campo"),
                                         G_CALLBACK(on_save_stars)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(sb2), btn(_("Abrir…"), _("Abrir estrellas guardadas (.pmdiff)"), G_CALLBACK(on_load_stars)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(sv), sb2, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rv), framed(_("Estrellas"), sv), TRUE, TRUE, 0);

    D.estore = gtk_list_store_new(6, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    D.etv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(D.estore));
    {
        const char *h[] = { _("Nombre"), "x", "y", _("AR"), _("Dec"), _("Flujo") };
        for (int c = 0; c < 6; c++) {
            GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(h[c], gtk_cell_renderer_text_new(), "text", c, NULL);
            gtk_tree_view_column_set_resizable(col, TRUE);
            gtk_tree_view_append_column(GTK_TREE_VIEW(D.etv), col);
        }
    }
    gtk_widget_set_tooltip_text(D.etv, _("Estrellas que se restan con la PSF en todos los cuadros antes de medir. x, y en la referencia; "
                                       "AR y Dec si la referencia tiene WCS (así se ubican también en cuadros con WCS). "
                                       "Flujo: el de la estrella donde está aislada, que se usa cuando un móvil le pasa por encima"));
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(D.etv)), "changed", G_CALLBACK(on_erase_sel), NULL);
    D.esel = -1;
    GtkWidget *esw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(esw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(esw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(esw), D.etv);
    gtk_widget_set_size_request(esw, 320, 80);
    GtkWidget *erv = gtk_vbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(erv), esw, TRUE, TRUE, 0);
    GtkWidget *erb = gtk_hbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(erb), btn(_("Quitar"), _("Quitar de la lista la estrella elegida"), G_CALLBACK(on_erase_remove)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(erb), btn(_("Vaciar"), _("Quitar todas"), G_CALLBACK(on_erase_clear)), FALSE, FALSE, 0);
    D.eview = gtk_toggle_button_new_with_label(_("Ver sin ellas"));
    gtk_widget_set_tooltip_text(D.eview, _("Mostrar el cuadro con las estrellas de la lista restadas, para ver si quedaron bien borradas"));
    g_signal_connect(D.eview, "toggled", G_CALLBACK(on_erase_view), NULL);
    gtk_box_pack_start(GTK_BOX(erb), D.eview, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(erb), btn(_("Guardar cuadros…"), _("Escribir todos los cuadros usables sin estas estrellas (FITS de 32 bits, «nombre_limpio.fits») "
                                                                 "en una carpeta, para usarlos en otro programa"), G_CALLBACK(on_erase_write)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(erv), erb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rv), framed(_("Estrellas a borrar (PSF)"), erv), FALSE, FALSE, 0);

    GtkWidget *pt = gtk_table_new(7, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(pt), 2);
    gtk_table_set_col_spacings(GTK_TABLE(pt), 6);
    D.apunit = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(D.apunit), _("× FWHM"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(D.apunit), "px");
    g_signal_connect(D.apunit, "changed", G_CALLBACK(on_param), NULL);
    D.ap = spin(0.5, 100, 0.1, 2, 1.5, _("Radio de la apertura: en múltiplos del FWHM de cada cuadro (sigue al seeing) o fijo en píxeles"));
    D.gap = spin(0, 100, 0.5, 1, 4, _("Separación entre el borde de la apertura y el anillo de cielo, px"));
    D.width = spin(1, 200, 0.5, 1, 6, _("Espesor del anillo de cielo, px"));
    D.search = spin(1, 50, 0.5, 1, 5, _("Si el centroide se aleja más que esto de lo esperado, la estrella se marca perdida y se mide en la posición prevista"));
    D.sat = spin(0, 1e9, 100, 0, A.cfg.saturation, _("ADU; las estrellas con algún píxel por encima no se usan (0 = sin control). "
                                                    "Conviene un valor algo menor que el de saturación real de la cámara"));
    GtkWidget *aph = gtk_hbox_new(FALSE, 2);
    gtk_box_pack_start(GTK_BOX(aph), D.ap, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(aph), D.apunit, FALSE, FALSE, 0);
    D.method = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(D.method), _("Apertura"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(D.method), _("PSF (ajuste de Moffat)"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(D.method), 0);
    gtk_widget_set_tooltip_text(D.method, _("Apertura: suma en el círculo menos el cielo del anillo. PSF: en cada cuadro se mide la forma "
                                          "de las estrellas (Moffat elíptico) con las comparaciones, y cada estrella se ajusta con "
                                          "flujo, posición y fondo; las cercanas, juntas. Mejor en campos poblados y para móviles "
                                          "que pasan junto a estrellas"));
    g_signal_connect(D.method, "changed", G_CALLBACK(on_param), NULL);
    D.psfr = spin(0.8, 6, 0.1, 1, 3.0, _("PSF: radio del disco de ajuste alrededor de cada estrella, en FWHM (al menos 4 px). Más chico "
                                         "separa mejor estrellas pegadas; más grande es más estable si la PSF real no es exactamente un Moffat"));
    D.weights = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(D.weights), _("Por el error de cada punto"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(D.weights), _("Por la dispersión (Broeg)"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(D.weights), 0);
    gtk_widget_set_tooltip_text(D.weights, _("Cómo se promedian las comparaciones en cada cuadro. Por el error: 1/σ² de cada medición. "
                                           "Por la dispersión (Broeg et al. 2005): cada comparación pesa según lo que se dispersa contra "
                                           "las demás en toda la serie, así una que varía o tiene problemas casi no cuenta. "
                                           "Recomendado para tránsitos"));
    g_signal_connect(D.weights, "changed", G_CALLBACK(on_curve_param), NULL);
    D.diam = spin(0, 5000, 1, 0, A.cfg.aperture_mm > 0 ? A.cfg.aperture_mm : 0,
                  _("Diámetro del telescopio en mm, para sumar el ruido de centelleo a los errores (Young 1967 × 1.5, Osborn et al. 2015). "
                    "Con estrellas brillantes y telescopios chicos suele ser el ruido dominante. 0 = no se suma"));
    g_signal_connect(D.diam, "value-changed", G_CALLBACK(on_curve_param), NULL);
    const char *pl[] = { _("Método"), _("Apertura"), _("Gap"), _("Anillo"), _("Búsqueda"), _("Saturación"), _("Ajuste PSF (×FWHM)"),
                         _("Pesos"), _("Telescopio (mm)") };
    GtkWidget *pw[] = { D.method, aph, D.gap, D.width, D.search, D.sat, D.psfr, D.weights, D.diam };
    gtk_table_resize(GTK_TABLE(pt), 9, 2);
    for (int i = 0; i < 9; i++) {
        GtkWidget *l = gtk_label_new(pl[i]);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_table_attach(GTK_TABLE(pt), l, 0, 1, (guint)i, (guint)i + 1, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(pt), pw[i], 1, 2, (guint)i, (guint)i + 1, GTK_FILL, 0, 0, 0);
    }
    gtk_box_pack_start(GTK_BOX(rv), framed(_("Medición"), pt), FALSE, FALSE, 0);
    GtkWidget *st = gtk_table_new(2, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(st), 2);
    gtk_table_set_col_spacings(GTK_TABLE(st), 6);
    D.lat = gtk_entry_new();
    D.lon = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(D.lat), 12);
    gtk_entry_set_width_chars(GTK_ENTRY(D.lon), 12);
    gtk_widget_set_tooltip_text(D.lat, _("Latitud del sitio, grados (−34.75 o −34 45 00). Se usa para la masa de aire cuando la cabecera "
                                       "no la trae o trae el sitio en 0 (MaxIm DL sin configurar)"));
    gtk_widget_set_tooltip_text(D.lon, _("Longitud del sitio, grados, este positivo (oeste negativo: −56.19)"));
    if (isfinite(A.cfg.site_lat)) { char t[32]; snprintf(t, sizeof t, "%.4f", A.cfg.site_lat); gtk_entry_set_text(GTK_ENTRY(D.lat), t); }
    if (isfinite(A.cfg.site_lon)) { char t[32]; snprintf(t, sizeof t, "%.4f", A.cfg.site_lon); gtk_entry_set_text(GTK_ENTRY(D.lon), t); }
    g_signal_connect(D.lat, "changed", G_CALLBACK(on_site), NULL);
    g_signal_connect(D.lon, "changed", G_CALLBACK(on_site), NULL);
    D.height = spin(-500, 6000, 10, 0, 0, _("Altura del sitio sobre el nivel del mar, m (para el centelleo)"));
    g_signal_connect(D.height, "value-changed", G_CALLBACK(on_curve_param), NULL);
    const char *sl[] = { _("Latitud"), _("Longitud (E+)"), _("Altura (m)") };
    GtkWidget *sw[] = { D.lat, D.lon, D.height };
    gtk_table_resize(GTK_TABLE(st), 3, 2);
    for (int i = 0; i < 3; i++) {
        GtkWidget *l = gtk_label_new(sl[i]);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_table_attach(GTK_TABLE(st), l, 0, 1, (guint)i, (guint)i + 1, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(st), sw[i], 1, 2, (guint)i, (guint)i + 1, GTK_FILL, 0, 0, 0);
    }
    gtk_box_pack_start(GTK_BOX(rv), framed(_("Sitio (masa de aire)"), st), FALSE, FALSE, 0);
    GtkWidget *eb = gtk_vbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(eb), btn(_("Exportar CSV…"), _("Todos los cuadros: tiempos (JD, HJD), Δm, errores, posiciones, flujos, cielo, picos y avisos"),
                                        G_CALLBACK(on_export_csv)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(eb), btn(_("Exportar AAVSO…"), _("Formato extendido de la AAVSO para la primera variable"),
                                        G_CALLBACK(on_export_aavso)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rv), framed(_("Resultados"), eb), FALSE, FALSE, 0);
    GtkWidget *rsw = gtk_scrolled_window_new(NULL, NULL);   /* entra en pantallas de 768 px */
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(rsw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(rsw), rv);
    gtk_viewport_set_shadow_type(GTK_VIEWPORT(gtk_bin_get_child(GTK_BIN(rsw))), GTK_SHADOW_NONE);
    gtk_widget_set_size_request(rsw, 350, -1);
    gtk_paned_pack2(GTK_PANED(hp2), rsw, FALSE, TRUE);
    gtk_paned_pack2(GTK_PANED(hp), hp2, TRUE, TRUE);

    gtk_box_pack_start(GTK_BOX(vb), hp, TRUE, TRUE, 0);
    GtkWidget *hint = gtk_label_new(_("← → recorren los cuadros · X excluye el mostrado · rueda: zoom · arrastrar: mover · 0 ajusta"));
    gtk_misc_set_alignment(GTK_MISC(hint), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), hint, FALSE, FALSE, 0);

    D.busy_box = gtk_hbox_new(FALSE, 4);
    D.progress = gtk_progress_bar_new();
    GtkWidget *cancel = gtk_button_new_with_label(_("Cancelar"));
    g_signal_connect(cancel, "clicked", G_CALLBACK(on_cancel), NULL);
    gtk_box_pack_start(GTK_BOX(D.busy_box), D.progress, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(D.busy_box), cancel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), D.busy_box, FALSE, FALSE, 0);
    D.info = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(D.info), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), D.info, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
    gtk_widget_hide(D.busy_box);
    read_params();
}

void pm_diffphot_window(void)
{
    if (!D.win) build();
    gtk_widget_show(D.win);
    gtk_window_present(GTK_WINDOW(D.win));
    sync_tables();
    if (D.cur < 0 && S()->n) D.cur = S()->ref >= 0 ? S()->ref : 0;
    if (D.cur >= 0) show_frame(D.cur);
    refresh_all();
}

/* photometria --diferencial [--estrellas e.pmdiff] [--medir] archivos… */
void pm_diffphot_cli(char **paths, int n, const char *stars, int measure)
{
    PmSeries *s = S();
    char msg[400];
    /* Los .pmcurve son curvas de otras noches; el resto, imágenes de esta. */
    int nc = 0;
    char **curves = g_new0(char *, n + 1);
    for (int i = 0; i < n; i++) {
        size_t L = strlen(paths[i]);
        if (L > 8 && !g_ascii_strcasecmp(paths[i] + L - 8, ".pmcurve")) { curves[nc++] = paths[i]; continue; }
        pm_series_add(s, paths[i], msg, sizeof msg);
    }
    pm_series_sort(s);
    pm_series_shared_changed();
    pm_diffphot_window();
    while (gtk_events_pending()) gtk_main_iteration();
    if (stars) load_stars(stars);
    if (measure) {
        if (stars && D.dp.nst) do_measure(0);
        else do_align();
    }
    if (nc) {
        open_curve();
        int v0 = first_var();
        for (int i = 0; i < nc && D.next < PM_NIGHTS_MAX - 1; i++) {
            PmCurve c;
            if (pm_curve_load(curves[i], v0 >= 0 ? D.dp.st[v0].name : NULL, &c, msg, sizeof msg)) { pm_status(1, "%s", msg); continue; }
            D.ext[D.next].c = c;
            D.ext[D.next].visible = 1;
            D.ext[D.next].off = 0;
            D.next++;
        }
        update_curve();
    }
    g_free(curves);
}
