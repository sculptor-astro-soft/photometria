/* Photometria — ventana de ajustes de imagen: transformación de escala
 * (lineal, logarítmica, potencia, exponencial, asinh, tonos medios,
 * ecualización y CLAHE), curvas suaves o a trazos, gamma, niveles de salida,
 * brillo, contraste, balance y saturación. Vista previa en vivo sobre una
 * copia reducida; «Aplicar» crea una imagen nueva.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/adjust.h"
#include "../core/load.h"
#include "i18n.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#define PREV 420          /* lado máximo de la copia reducida */
#define CE 240            /* lado del editor de curvas */

static struct {
    GtkWidget *win, *prev, *orig, *src_lbl, *msg, *nb;
    GtkWidget *lo, *hi, *scale, *sparam, *sparam_lbl, *tiles, *tiles_box, *keep, *gamma, *tfplot;
    GtkWidget *cchan, *cinterp, *ced;
    GtkWidget *bright, *contrast, *sat, *bal[3], *ob, *ow, *units;
    PmWin *src;
    PmDoc *doc;
    PmImage *small;        /* copia reducida de la imagen */
    PmImage *pre;          /* la copia con escala y gamma (sin curvas ni color): histograma del editor */
    PmImage *post;         /* la copia con todo */
    PmAdjust a;
    int chan;              /* curva que se edita: 0 todas, 1 R, 2 G, 3 B */
    int drag;              /* punto arrastrado, −1 ninguno */
    int updating;
    guint idle;
} J;

static int alive(void) { return J.doc && g_list_find(A.docs, J.doc); }

/* ---------- copia reducida y vista previa ---------- */

static PmImage *shrink(const PmImage *img)
{
    int k = (MAX(img->w, img->h) + PREV - 1) / PREV;
    if (k < 1) k = 1;
    int w = img->w / k, h = img->h / k;
    if (w < 2 || h < 2) { k = 1; w = img->w; h = img->h; }
    PmImage *o = pm_image_new(w, h, img->nchan);
    if (!o) return NULL;
    for (int c = 0; c < img->nchan; c++) {
        const float *p = pm_plane(img, c);
        float *d = pm_plane(o, c);
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++) {
                double s = 0;
                int n = 0;
                for (int y = j * k; y < (j + 1) * k; y++)
                    for (int x = i * k; x < (i + 1) * k; x++) {
                        float v = p[(size_t)y * img->w + x];
                        if (!isnan(v)) { s += v; n++; }
                    }
                d[(size_t)j * w + i] = n ? (float)(s / n) : NAN;
            }
    }
    return o;
}

static void read_params(void)
{
    PmAdjust *a = &J.a;
    a->lo = gtk_spin_button_get_value(GTK_SPIN_BUTTON(J.lo));
    a->hi = gtk_spin_button_get_value(GTK_SPIN_BUTTON(J.hi));
    a->scale = gtk_combo_box_get_active(GTK_COMBO_BOX(J.scale));
    a->sparam = gtk_spin_button_get_value(GTK_SPIN_BUTTON(J.sparam));
    a->clahe_tiles = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(J.tiles));
    a->preserve_color = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(J.keep));
    a->gamma = gtk_spin_button_get_value(GTK_SPIN_BUTTON(J.gamma));
    a->curve_linear = gtk_combo_box_get_active(GTK_COMBO_BOX(J.cinterp)) == 1;
    a->brightness = gtk_range_get_value(GTK_RANGE(J.bright));
    a->contrast = gtk_range_get_value(GTK_RANGE(J.contrast));
    a->saturation = gtk_range_get_value(GTK_RANGE(J.sat));
    for (int c = 0; c < 3; c++) a->balance[c] = gtk_spin_button_get_value(GTK_SPIN_BUTTON(J.bal[c]));
    a->out_black = gtk_spin_button_get_value(GTK_SPIN_BUTTON(J.ob));
    a->out_white = gtk_spin_button_get_value(GTK_SPIN_BUTTON(J.ow));
    a->out_units = gtk_combo_box_get_active(GTK_COMBO_BOX(J.units));
}

static void update_preview(void)
{
    pm_image_free(J.pre); J.pre = NULL;
    pm_image_free(J.post); J.post = NULL;
    if (!J.small) return;
    read_params();
    char msg[200];
    PmAdjust b = J.a;
    b.out_units = 1;
    J.post = pm_adjust_apply(J.small, &b, msg, sizeof msg);
    /* lo que entra a las curvas: escala, gamma y niveles de salida */
    for (int i = 0; i < 4; i++) pm_tone_identity(&b.curve[i]);
    b.brightness = 0; b.contrast = 1; b.saturation = 1;
    b.balance[0] = b.balance[1] = b.balance[2] = 1;
    J.pre = pm_adjust_apply(J.small, &b, msg, sizeof msg);
    gtk_label_set_text(GTK_LABEL(J.msg), J.post ? "" : msg);
    gtk_widget_queue_draw(J.prev);
    gtk_widget_queue_draw(J.ced);
    gtk_widget_queue_draw(J.tfplot);
}

static gboolean idle_preview(gpointer d) { J.idle = 0; update_preview(); return FALSE; }

static void changed(void)
{
    if (J.updating) return;
    if (!J.idle) J.idle = g_idle_add(idle_preview, NULL);
}

static void on_change(GtkWidget *w, gpointer d) { changed(); }

/* ---------- dibujo ---------- */

static gboolean on_prev_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    int W = wd->allocation.width, H = wd->allocation.height;
    cairo_set_source_rgb(cr, 0.12, 0.12, 0.14);
    cairo_paint(cr);
    int orig = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(J.orig));
    PmImage *im = J.post;
    if (orig && J.small) {
        /* el original con el negro y el blanco de la ventana: lineal */
        static PmImage *lin;
        pm_image_free(lin);
        PmAdjust b;
        pm_adjust_defaults(&b);
        b.lo = J.a.lo; b.hi = J.a.hi; b.out_units = 1;
        char m[100];
        lin = pm_adjust_apply(J.small, &b, m, sizeof m);
        im = lin;
    }
    if (im) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, im->w, im->h);
        unsigned char *dd = cairo_image_surface_get_data(s);
        int stride = cairo_image_surface_get_stride(s);
        size_t pl = (size_t)im->w * im->h;
        for (int j = 0; j < im->h; j++) {
            uint32_t *row = (uint32_t *)(dd + (size_t)(im->h - 1 - j) * stride);
            for (int i = 0; i < im->w; i++) {
                size_t q = (size_t)j * im->w + i;
                int r, g, b;
                if (im->nchan == 3) {
                    r = isnan(im->data[q]) ? 0 : (int)(im->data[q] * 255 + 0.5);
                    g = isnan(im->data[pl + q]) ? 0 : (int)(im->data[pl + q] * 255 + 0.5);
                    b = isnan(im->data[2 * pl + q]) ? 0 : (int)(im->data[2 * pl + q] * 255 + 0.5);
                } else r = g = b = isnan(im->data[q]) ? 0 : (int)(im->data[q] * 255 + 0.5);
                if (A.night) { r = (r * 77 + g * 150 + b * 29) >> 8; g = b = 0; }
                row[i] = (uint32_t)CLAMP(r, 0, 255) << 16 | (uint32_t)CLAMP(g, 0, 255) << 8 | (uint32_t)CLAMP(b, 0, 255);
            }
        }
        cairo_surface_mark_dirty(s);
        double z = fmin((double)W / im->w, (double)H / im->h);
        cairo_translate(cr, (W - z * im->w) / 2, (H - z * im->h) / 2);
        cairo_scale(cr, z, z);
        cairo_set_source_surface(cr, s, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), z >= 2 ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_GOOD);
        cairo_paint(cr);
        cairo_surface_destroy(s);
    }
    cairo_destroy(cr);
    return TRUE;
}

/* histograma de 128 casilleros del canal (o de la luminancia) de im */
static void hist128(const PmImage *im, int chan, double *h, double *mx)
{
    memset(h, 0, sizeof(double) * 128);
    *mx = 1;
    if (!im) return;
    size_t pl = (size_t)im->w * im->h;
    for (size_t q = 0; q < pl; q++) {
        double v;
        if (im->nchan == 3) {
            if (chan >= 1 && chan <= 3) v = im->data[(size_t)(chan - 1) * pl + q];
            else v = 0.2126 * im->data[q] + 0.7152 * im->data[pl + q] + 0.0722 * im->data[2 * pl + q];
        } else v = im->data[q];
        if (isnan(v)) continue;
        int b = (int)(v * 127 + 0.5);
        h[CLAMP(b, 0, 127)]++;
    }
    for (int b = 0; b < 128; b++) { h[b] = log10(1 + h[b]); if (h[b] > *mx) *mx = h[b]; }
}

static void ce_geom(GtkWidget *wd, double *x0, double *y0, double *s)
{
    int W = wd->allocation.width, H = wd->allocation.height;
    *s = MIN(W, H) - 16;
    *x0 = (W - *s) / 2;
    *y0 = (H - *s) / 2;
}

static gboolean on_ce_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    double x0, y0, s;
    ce_geom(wd, &x0, &y0, &s);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    /* histograma de lo que entra a la curva */
    double h[128], mx;
    hist128(J.pre, J.chan, h, &mx);
    cairo_set_source_rgb(cr, 0.82, 0.82, 0.85);
    for (int b = 0; b < 128; b++) {
        double hh = s * h[b] / mx;
        cairo_rectangle(cr, x0 + s * b / 128.0, y0 + s - hh, s / 128.0 + 0.5, hh);
    }
    cairo_fill(cr);
    /* cuadrícula */
    cairo_set_source_rgb(cr, 0.75, 0.75, 0.75);
    cairo_set_line_width(cr, 0.5);
    for (int i = 1; i < 4; i++) {
        cairo_move_to(cr, x0 + s * i / 4, y0); cairo_line_to(cr, x0 + s * i / 4, y0 + s);
        cairo_move_to(cr, x0, y0 + s * i / 4); cairo_line_to(cr, x0 + s, y0 + s * i / 4);
    }
    cairo_move_to(cr, x0, y0 + s); cairo_line_to(cr, x0 + s, y0);
    cairo_stroke(cr);
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_rectangle(cr, x0 + 0.5, y0 + 0.5, s, s);
    cairo_stroke(cr);
    /* curvas: las de los otros canales tenues, la que se edita fuerte */
    static const double col[4][3] = { { 0, 0, 0 }, { 0.85, 0.1, 0.1 }, { 0.1, 0.6, 0.1 }, { 0.15, 0.25, 0.9 } };
    for (int pass = 0; pass < 2; pass++)
        for (int c = 0; c < 4; c++) {
            if ((pass == 0) == (c == J.chan)) continue;
            if (pass == 0 && pm_tone_is_identity(&J.a.curve[c])) continue;
            PmToneCurve *cv = &J.a.curve[c];
            cairo_set_source_rgba(cr, col[c][0], col[c][1], col[c][2], pass ? 1 : 0.35);
            cairo_set_line_width(cr, pass ? 1.8 : 1);
            for (int i = 0; i <= (int)s; i++) {
                double x = i / s, y = pm_tone_eval(cv, J.a.curve_linear, x);
                y = y < 0 ? 0 : y > 1 ? 1 : y;
                if (!i) cairo_move_to(cr, x0 + i, y0 + s - y * s); else cairo_line_to(cr, x0 + i, y0 + s - y * s);
            }
            cairo_stroke(cr);
            if (pass)
                for (int k = 0; k < cv->n; k++) {
                    cairo_rectangle(cr, x0 + cv->x[k] * s - 3.5, y0 + s - cv->y[k] * s - 3.5, 7, 7);
                    cairo_fill(cr);
                }
        }
    cairo_destroy(cr);
    return TRUE;
}

static gboolean on_tf_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    double x0, y0, s;
    ce_geom(wd, &x0, &y0, &s);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    double h[128], mx;
    hist128(J.pre, 0, h, &mx);
    cairo_set_source_rgb(cr, 0.85, 0.85, 0.88);
    for (int b = 0; b < 128; b++) {
        double hh = s * h[b] / mx;
        cairo_rectangle(cr, x0 + s * b / 128.0, y0 + s - hh, s / 128.0 + 0.5, hh);
    }
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.7, 0.7, 0.7);
    cairo_set_line_width(cr, 0.5);
    cairo_move_to(cr, x0, y0 + s); cairo_line_to(cr, x0 + s, y0);
    cairo_stroke(cr);
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_rectangle(cr, x0 + 0.5, y0 + 0.5, s, s);
    cairo_stroke(cr);
    /* la función de escala con la gamma (las ecualizaciones dependen de la imagen: se dibuja su histograma) */
    if (J.a.scale != PM_SCALE_HISTEQ && J.a.scale != PM_SCALE_CLAHE) {
        cairo_set_source_rgb(cr, 0.85, 0.4, 0);
        cairo_set_line_width(cr, 1.8);
        for (int i = 0; i <= (int)s; i++) {
            double t = pm_scale_eval((PmScale)J.a.scale, J.a.sparam, i / s);
            if (J.a.gamma > 0.01 && J.a.gamma != 1) t = pow(t, 1 / J.a.gamma);
            t = J.a.out_black + t * (J.a.out_white - J.a.out_black);
            if (!i) cairo_move_to(cr, x0 + i, y0 + s - t * s); else cairo_line_to(cr, x0 + i, y0 + s - t * s);
        }
        cairo_stroke(cr);
    }
    cairo_set_font_size(cr, 9);
    cairo_set_source_rgb(cr, 0.3, 0.3, 0.3);
    cairo_move_to(cr, x0 + 3, y0 + 11);
    cairo_show_text(cr, _("salida"));
    cairo_move_to(cr, x0 + s - 40, y0 + s - 4);
    cairo_show_text(cr, _("entrada"));
    cairo_destroy(cr);
    return TRUE;
}

/* ---------- editor de curvas ---------- */

static void ce_pos(GtkWidget *wd, double ex, double ey, double *x, double *y)
{
    double x0, y0, s;
    ce_geom(wd, &x0, &y0, &s);
    *x = CLAMP((ex - x0) / s, 0, 1);
    *y = CLAMP(1 - (ey - y0) / s, 0, 1);
}

static int ce_hit(GtkWidget *wd, double ex, double ey)
{
    double x0, y0, s;
    ce_geom(wd, &x0, &y0, &s);
    PmToneCurve *c = &J.a.curve[J.chan];
    int best = -1;
    double bd = 9;
    for (int k = 0; k < c->n; k++) {
        double d = hypot(x0 + c->x[k] * s - ex, y0 + s - c->y[k] * s - ey);
        if (d < bd) { bd = d; best = k; }
    }
    return best;
}

static gboolean on_ce_press(GtkWidget *wd, GdkEventButton *ev, gpointer d)
{
    PmToneCurve *c = &J.a.curve[J.chan];
    int k = ce_hit(wd, ev->x, ev->y);
    if (ev->button == 3 || ev->type == GDK_2BUTTON_PRESS) {
        if (k > 0 && k < c->n - 1) {
            memmove(&c->x[k], &c->x[k + 1], sizeof(double) * (size_t)(c->n - k - 1));
            memmove(&c->y[k], &c->y[k + 1], sizeof(double) * (size_t)(c->n - k - 1));
            c->n--;
            J.drag = -1;
            changed();
        }
        return TRUE;
    }
    if (ev->button != 1) return TRUE;
    if (k < 0) {
        double x, y;
        ce_pos(wd, ev->x, ev->y, &x, &y);
        if (c->n >= PM_CURVE_MAX) return TRUE;
        int i = 0;
        while (i < c->n && c->x[i] < x) i++;
        if ((i < c->n && fabs(c->x[i] - x) < 0.01) || (i > 0 && fabs(c->x[i - 1] - x) < 0.01)) return TRUE;
        memmove(&c->x[i + 1], &c->x[i], sizeof(double) * (size_t)(c->n - i));
        memmove(&c->y[i + 1], &c->y[i], sizeof(double) * (size_t)(c->n - i));
        c->x[i] = x; c->y[i] = y;
        c->n++;
        k = i;
        changed();
    }
    J.drag = k;
    return TRUE;
}

static gboolean on_ce_motion(GtkWidget *wd, GdkEventMotion *ev, gpointer d)
{
    if (J.drag >= 0) {
        PmToneCurve *c = &J.a.curve[J.chan];
        double x, y;
        ce_pos(wd, ev->x, ev->y, &x, &y);
        int k = J.drag;
        double lo = k > 0 ? c->x[k - 1] + 0.01 : 0, hi = k < c->n - 1 ? c->x[k + 1] - 0.01 : 1;
        c->x[k] = CLAMP(x, lo, hi);
        c->y[k] = y;
        changed();
    }
    gdk_event_request_motions(ev);
    return TRUE;
}

static gboolean on_ce_release(GtkWidget *wd, GdkEventButton *ev, gpointer d) { J.drag = -1; return TRUE; }

static void on_cchan(GtkComboBox *c, gpointer d)
{
    J.chan = gtk_combo_box_get_active(c);
    if (J.chan < 0) J.chan = 0;
    gtk_widget_queue_draw(J.ced);
}

static void on_curve_reset(GtkButton *b, gpointer d)
{
    pm_tone_identity(&J.a.curve[J.chan]);
    changed();
}

/* Curva en S: más contraste en los medios tonos. */
static void on_curve_s(GtkButton *b, gpointer d)
{
    PmToneCurve *c = &J.a.curve[J.chan];
    c->n = 4;
    double x[] = { 0, 0.25, 0.75, 1 }, y[] = { 0, 0.18, 0.82, 1 };
    memcpy(c->x, x, sizeof x);
    memcpy(c->y, y, sizeof y);
    changed();
}

/* ---------- escala ---------- */

static void set_range(double lo, double hi)
{
    double span = fabs(hi - lo) + fabs(lo) + 1;
    int dg = span > 1000 ? 1 : span > 10 ? 3 : 5;
    double st = fabs(hi - lo) / 200;
    if (!(st > 0)) st = 1;
    GtkWidget *s[2] = { J.lo, J.hi };
    for (int i = 0; i < 2; i++) {
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s[i]), dg);
        gtk_spin_button_set_increments(GTK_SPIN_BUTTON(s[i]), st, st * 10);
    }
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(J.lo), lo);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(J.hi), hi);
}

static void scale_widgets(void)
{
    int s = gtk_combo_box_get_active(GTK_COMBO_BOX(J.scale));
    const char *pn = pm_scale_param_name((PmScale)s);
    gtk_widget_set_sensitive(J.sparam, pn != NULL);
    gtk_label_set_text(GTK_LABEL(J.sparam_lbl), pn ? _(pn) : _("(sin parámetro)"));
    gtk_widget_set_visible(J.tiles_box, s == PM_SCALE_CLAHE);
    double lo = 0.01, hi = 1e5, st = 1;
    int dg = 2;
    switch (s) {
    case PM_SCALE_LOG: lo = 1; hi = 1e5; st = 10; dg = 0; break;
    case PM_SCALE_POWER: lo = 0.1; hi = 10; st = 0.1; break;
    case PM_SCALE_EXP: lo = -20; hi = 20; st = 0.5; break;
    case PM_SCALE_ASINH: lo = 0.1; hi = 1e4; st = 1; dg = 1; break;
    case PM_SCALE_MTF: lo = 0.001; hi = 0.999; st = 0.01; dg = 3; break;
    case PM_SCALE_CLAHE: lo = 1; hi = 20; st = 0.5; dg = 1; break;
    }
    gtk_spin_button_set_range(GTK_SPIN_BUTTON(J.sparam), lo, hi);
    gtk_spin_button_set_increments(GTK_SPIN_BUTTON(J.sparam), st, st * 10);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(J.sparam), dg);
}

static void on_scale(GtkComboBox *c, gpointer d)
{
    J.updating = 1;
    scale_widgets();
    int s = gtk_combo_box_get_active(c);
    if (pm_scale_param_name((PmScale)s)) gtk_spin_button_set_value(GTK_SPIN_BUTTON(J.sparam), pm_scale_default_param((PmScale)s));
    J.updating = 0;
    changed();
}

/* Negro y blanco de la ventana y su curva: el ajuste deja los datos como se ven. */
static void on_from_view(GtkButton *b, gpointer d)
{
    if (!J.src || !g_list_find(A.wins, J.src)) return;
    PmDisplay *v = &J.src->disp;
    J.updating = 1;
    set_range(v->black, v->white);
    int sc = PM_SCALE_LINEAR;
    double p = 0;
    switch (v->transfer) {
    case PM_TF_SQRT: sc = PM_SCALE_POWER; p = 2; break;
    case PM_TF_LOG: sc = PM_SCALE_LOG; p = 1000; break;
    case PM_TF_ASINH: sc = PM_SCALE_ASINH; p = 10; break;
    case PM_TF_HISTEQ: sc = PM_SCALE_HISTEQ; break;
    case PM_TF_SQUARE: sc = PM_SCALE_POWER; p = 0.5; break;
    case PM_TF_POW: sc = PM_SCALE_EXP; p = log(1000); break;
    default: break;
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(J.scale), sc);
    scale_widgets();
    if (p) gtk_spin_button_set_value(GTK_SPIN_BUTTON(J.sparam), p);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(J.gamma), v->gamma);
    J.updating = 0;
    changed();
}

static void on_minmax(GtkButton *b, gpointer d)
{
    if (!alive()) return;
    PmImage *img = J.doc->img;
    double lo = INFINITY, hi = -INFINITY;
    for (int c = 0; c < img->nchan; c++) {
        PmStats st;
        if (pm_stats_image(img, c, &st) == 0) { lo = fmin(lo, st.min); hi = fmax(hi, st.max); }
    }
    if (hi > lo) { set_range(lo, hi); changed(); }
}

/* Igualar el fondo de los tres canales (la mediana de la vista previa). */
static void on_neutral(GtkButton *b, gpointer d)
{
    if (!J.pre || J.pre->nchan != 3) { pm_message(GTK_MESSAGE_INFO, _("Solo para imágenes color.")); return; }
    double med[3];
    for (int c = 0; c < 3; c++) {
        PmStats st;
        pm_stats_image(J.pre, c, &st);
        med[c] = st.bg;
    }
    J.updating = 1;
    for (int c = 0; c < 3; c++)
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(J.bal[c]), med[c] > 1e-4 ? CLAMP(med[1] / med[c], 0.2, 5) : 1);
    J.updating = 0;
    changed();
}

static void reset_all(void)
{
    J.updating = 1;
    PmAdjust d;
    pm_adjust_defaults(&d);
    J.a = d;
    gtk_combo_box_set_active(GTK_COMBO_BOX(J.scale), 0);
    scale_widgets();
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(J.gamma), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(J.tiles), 8);
    gtk_range_set_value(GTK_RANGE(J.bright), 0);
    gtk_range_set_value(GTK_RANGE(J.contrast), 1);
    gtk_range_set_value(GTK_RANGE(J.sat), 1);
    for (int c = 0; c < 3; c++) gtk_spin_button_set_value(GTK_SPIN_BUTTON(J.bal[c]), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(J.ob), 0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(J.ow), 1);
    J.updating = 0;
    on_from_view(NULL, NULL);
}

static void on_reset(GtkButton *b, gpointer d) { reset_all(); }

static void use_active(void)
{
    J.src = A.active;
    J.doc = A.active ? A.active->doc : NULL;
    pm_image_free(J.small);
    J.small = J.doc ? shrink(J.doc->img) : NULL;
    if (J.doc) {
        char t[300];
        snprintf(t, sizeof t, _("Imagen: %s (%d×%d%s)"), pm_image_name(J.doc->img), J.doc->img->w, J.doc->img->h,
                 J.doc->img->nchan == 3 ? " RGB" : "");
        gtk_label_set_text(GTK_LABEL(J.src_lbl), t);
        int color = J.doc->img->nchan == 3;
        gtk_widget_set_sensitive(J.keep, color);
        gtk_widget_set_sensitive(J.sat, color);
        for (int c = 0; c < 3; c++) gtk_widget_set_sensitive(J.bal[c], color);
        gtk_widget_set_sensitive(J.cchan, color);
        if (!color) { gtk_combo_box_set_active(GTK_COMBO_BOX(J.cchan), 0); J.chan = 0; }
    }
}

static void on_use_active(GtkButton *b, gpointer d)
{
    if (!A.active) return;
    use_active();
    on_from_view(NULL, NULL);
}

static void on_apply(GtkButton *b, gpointer d)
{
    if (!alive()) { pm_message(GTK_MESSAGE_INFO, _("La imagen se cerró: elegí otra y apretá «Usar la activa».")); return; }
    read_params();
    PmImage *img = J.doc->img;
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(J.win->window, cur);
    gdk_cursor_unref(cur);
    while (gtk_events_pending()) gtk_main_iteration();
    char msg[200];
    PmImage *out = pm_adjust_apply(img, &J.a, msg, sizeof msg);
    gdk_window_set_cursor(J.win->window, NULL);
    if (!out) { pm_message(GTK_MESSAGE_ERROR, "%s", msg); return; }
    char what[600];
    pm_adjust_describe(&J.a, what, sizeof what);
    pm_header_add_history(out->hdr, what);
    const char *name = pm_image_name(img), *dot = strrchr(name, '.');
    char *dir = img->path ? g_path_get_dirname(img->path) : g_strdup(A.last_dir[0] ? A.last_dir : ".");
    char *file = g_strdup_printf("%.*s_ajuste.fits", dot ? (int)(dot - name) : (int)strlen(name), name);
    char *path = g_build_filename(dir, file, NULL);
    pm_image_set_path(out, path);
    pm_log("adjust", "file=%s %s out=%s", img->path ? img->path : "-", what, path);
    pm_open_image(out, PM_PRESET_MINMAX);
    g_free(dir); g_free(file); g_free(path);
}

/* ---------- construcción ---------- */

static GtkWidget *spin(double lo, double hi, double st, int dg, double v, const char *tip)
{
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, st);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), dg);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), v);
    if (tip) gtk_widget_set_tooltip_text(s, tip);
    g_signal_connect(s, "value-changed", G_CALLBACK(on_change), NULL);
    return s;
}

static GtkWidget *slider(double lo, double hi, double st, double v, const char *tip)
{
    GtkWidget *s = gtk_hscale_new_with_range(lo, hi, st);
    gtk_range_set_value(GTK_RANGE(s), v);
    gtk_scale_set_digits(GTK_SCALE(s), 2);
    gtk_scale_set_value_pos(GTK_SCALE(s), GTK_POS_RIGHT);
    gtk_widget_set_size_request(s, 200, -1);
    if (tip) gtk_widget_set_tooltip_text(s, tip);
    g_signal_connect(s, "value-changed", G_CALLBACK(on_change), NULL);
    return s;
}

static void row(GtkWidget *t, int r, const char *l, GtkWidget *w)
{
    GtkWidget *lb = gtk_label_new(l);
    gtk_misc_set_alignment(GTK_MISC(lb), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), lb, 0, 1, (guint)r, (guint)r + 1, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), w, 1, 2, (guint)r, (guint)r + 1, GTK_FILL | GTK_EXPAND, 0, 4, 2);
}

static GtkWidget *hint(const char *t)
{
    GtkWidget *l = gtk_label_new(t);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_widget_set_size_request(l, 320, -1);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0);
    PangoFontDescription *f = pango_font_description_from_string("Sans 8");
    gtk_widget_modify_font(l, f);
    pango_font_description_free(f);
    return l;
}

static void build(void)
{
    J.drag = -1;
    J.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(J.win), _("Ajustes de imagen — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(J.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(J.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(J.win), 860, 560);
    g_signal_connect(J.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *top = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(top), 6);
    gtk_container_add(GTK_CONTAINER(J.win), top);
    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(top), hb, TRUE, TRUE, 0);

    /* vista previa */
    GtkWidget *lv = gtk_vbox_new(FALSE, 3);
    J.src_lbl = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(J.src_lbl), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(lv), J.src_lbl, FALSE, FALSE, 0);
    J.prev = gtk_drawing_area_new();
    gtk_widget_set_size_request(J.prev, 400, 400);
    g_signal_connect(J.prev, "expose-event", G_CALLBACK(on_prev_expose), NULL);
    gtk_box_pack_start(GTK_BOX(lv), J.prev, TRUE, TRUE, 0);
    GtkWidget *ph = gtk_hbox_new(FALSE, 4);
    J.orig = gtk_check_button_new_with_label(_("Ver el original"));
    gtk_widget_set_tooltip_text(J.orig, _("Comparar: la imagen sin ajustes, lineal entre el negro y el blanco"));
    g_signal_connect(J.orig, "toggled", G_CALLBACK(on_change), NULL);
    gtk_box_pack_start(GTK_BOX(ph), J.orig, FALSE, FALSE, 0);
    GtkWidget *ua = gtk_button_new_with_label(_("Usar la activa"));
    g_signal_connect(ua, "clicked", G_CALLBACK(on_use_active), NULL);
    gtk_box_pack_end(GTK_BOX(ph), ua, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lv), ph, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), lv, TRUE, TRUE, 0);

    GtkWidget *nb = J.nb = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(hb), nb, FALSE, FALSE, 0);

    /* Escala */
    GtkWidget *sv = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(sv), 6);
    GtkWidget *t = gtk_table_new(8, 2, FALSE);
    J.lo = spin(-1e30, 1e30, 1, 1, 0, _("Lo que queda en 0 (negro): lo de abajo se recorta"));
    J.hi = spin(-1e30, 1e30, 1, 1, 1, _("Lo que queda en 1 (blanco): lo de arriba se recorta"));
    row(t, 0, _("Negro"), J.lo);
    row(t, 1, _("Blanco"), J.hi);
    GtkWidget *rb = gtk_hbox_new(TRUE, 3);
    GtkWidget *b1 = gtk_button_new_with_label(_("Como la vista"));
    gtk_widget_set_tooltip_text(b1, _("Negro, blanco, curva y gamma de la ventana: los datos quedan como se ven"));
    g_signal_connect(b1, "clicked", G_CALLBACK(on_from_view), NULL);
    GtkWidget *b2 = gtk_button_new_with_label(_("Mín / Máx"));
    g_signal_connect(b2, "clicked", G_CALLBACK(on_minmax), NULL);
    gtk_box_pack_start(GTK_BOX(rb), b1, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(rb), b2, TRUE, TRUE, 0);
    gtk_table_attach(GTK_TABLE(t), rb, 0, 2, 2, 3, GTK_FILL, 0, 4, 2);
    J.scale = gtk_combo_box_new_text();
    for (int s = 0; s < PM_SCALE_COUNT; s++) gtk_combo_box_append_text(GTK_COMBO_BOX(J.scale), _(pm_scale_name((PmScale)s)));
    gtk_combo_box_set_active(GTK_COMBO_BOX(J.scale), 0);
    g_signal_connect(J.scale, "changed", G_CALLBACK(on_scale), NULL);
    row(t, 3, _("Escala"), J.scale);
    J.sparam = spin(0.01, 1e5, 1, 2, 1, _("Cuánto se curva la escala"));
    J.sparam_lbl = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(J.sparam_lbl), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), J.sparam_lbl, 0, 1, 4, 5, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), J.sparam, 1, 2, 4, 5, GTK_FILL | GTK_EXPAND, 0, 4, 2);
    J.tiles_box = gtk_hbox_new(FALSE, 3);
    J.tiles = spin(1, 64, 1, 0, 8, _("Celdas por lado: más celdas, contraste más local"));
    gtk_box_pack_start(GTK_BOX(J.tiles_box), gtk_label_new(_("Celdas por lado")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(J.tiles_box), J.tiles, FALSE, FALSE, 0);
    gtk_table_attach(GTK_TABLE(t), J.tiles_box, 0, 2, 5, 6, GTK_FILL, 0, 4, 2);
    J.gamma = spin(0.05, 10, 0.05, 2, 1, _("Medios tonos: más de 1 aclara, menos de 1 oscurece"));
    row(t, 6, _("Gamma"), J.gamma);
    J.keep = gtk_check_button_new_with_label(_("Conservar el color"));
    gtk_widget_set_tooltip_text(J.keep, _("En imágenes color la escala se aplica al brillo y el tono no cambia (como asinh de Lupton)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(J.keep), TRUE);
    g_signal_connect(J.keep, "toggled", G_CALLBACK(on_change), NULL);
    gtk_table_attach(GTK_TABLE(t), J.keep, 0, 2, 7, 8, GTK_FILL, 0, 4, 2);
    gtk_box_pack_start(GTK_BOX(sv), t, FALSE, FALSE, 0);
    J.tfplot = gtk_drawing_area_new();
    gtk_widget_set_size_request(J.tfplot, 200, 170);
    g_signal_connect(J.tfplot, "expose-event", G_CALLBACK(on_tf_expose), NULL);
    gtk_box_pack_start(GTK_BOX(sv), J.tfplot, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(sv), hint(_("Logarítmica y asinh sacan lo débil sin quemar lo brillante; potencia con p > 1 aclara (p = 2 es la raíz) "
        "y con p < 1 oscurece; exponencial realza lo brillante; tonos medios lleva el gris m al medio. Las ecualizaciones reparten los tonos "
        "según el histograma: CLAHE lo hace por zonas (Luna, planetas, nebulosas).")), FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), sv, gtk_label_new(_("Escala")));

    /* Curvas */
    GtkWidget *cv = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(cv), 6);
    GtkWidget *ch = gtk_hbox_new(FALSE, 4);
    J.cchan = gtk_combo_box_new_text();
    static const char *const chn[] = { N_("Los tres canales"), N_("Rojo"), N_("Verde"), N_("Azul") };
    for (int i = 0; i < 4; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(J.cchan), _(chn[i]));
    gtk_combo_box_set_active(GTK_COMBO_BOX(J.cchan), 0);
    g_signal_connect(J.cchan, "changed", G_CALLBACK(on_cchan), NULL);
    gtk_box_pack_start(GTK_BOX(ch), J.cchan, TRUE, TRUE, 0);
    J.cinterp = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(J.cinterp), _("Suave"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(J.cinterp), _("A trazos"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(J.cinterp), 0);
    gtk_widget_set_tooltip_text(J.cinterp, _("Suave: cúbica que no oscila. A trazos: rectas entre los puntos (escala por tramos)"));
    g_signal_connect(J.cinterp, "changed", G_CALLBACK(on_change), NULL);
    gtk_box_pack_start(GTK_BOX(ch), J.cinterp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(cv), ch, FALSE, FALSE, 0);
    J.ced = gtk_drawing_area_new();
    gtk_widget_set_size_request(J.ced, CE, CE);
    gtk_widget_add_events(J.ced, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK | GDK_POINTER_MOTION_HINT_MASK);
    g_signal_connect(J.ced, "expose-event", G_CALLBACK(on_ce_expose), NULL);
    g_signal_connect(J.ced, "button-press-event", G_CALLBACK(on_ce_press), NULL);
    g_signal_connect(J.ced, "motion-notify-event", G_CALLBACK(on_ce_motion), NULL);
    g_signal_connect(J.ced, "button-release-event", G_CALLBACK(on_ce_release), NULL);
    gtk_box_pack_start(GTK_BOX(cv), J.ced, TRUE, TRUE, 0);
    GtkWidget *cb = gtk_hbox_new(TRUE, 3);
    GtkWidget *bs = gtk_button_new_with_label(_("Curva en S"));
    gtk_widget_set_tooltip_text(bs, _("Más contraste en los medios tonos"));
    g_signal_connect(bs, "clicked", G_CALLBACK(on_curve_s), NULL);
    GtkWidget *br = gtk_button_new_with_label(_("Recta"));
    gtk_widget_set_tooltip_text(br, _("Volver a la diagonal (este canal)"));
    g_signal_connect(br, "clicked", G_CALLBACK(on_curve_reset), NULL);
    gtk_box_pack_start(GTK_BOX(cb), bs, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(cb), br, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(cv), cb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(cv), hint(_("Clic: agregar un punto · Arrastrar: moverlo · Doble clic o botón derecho: quitarlo. "
        "Al fondo, el histograma de lo que entra a la curva.")), FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), cv, gtk_label_new(_("Curvas")));

    /* Color y tono */
    GtkWidget *kv = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(kv), 6);
    GtkWidget *kt = gtk_table_new(9, 2, FALSE);
    J.bright = slider(-0.5, 0.5, 0.01, 0, _("Se suma a todo"));
    J.contrast = slider(0.2, 3, 0.01, 1, _("Alrededor del gris medio"));
    J.sat = slider(0, 3, 0.01, 1, _("0 = gris, 1 = igual, más de 1 = más color"));
    row(kt, 0, _("Brillo"), J.bright);
    row(kt, 1, _("Contraste"), J.contrast);
    row(kt, 2, _("Saturación"), J.sat);
    static const char *const bn[] = { N_("Balance R"), N_("Balance G"), N_("Balance B") };
    for (int c = 0; c < 3; c++) {
        J.bal[c] = spin(0.05, 20, 0.01, 3, 1, _("Multiplicador del canal"));
        row(kt, 3 + c, _(bn[c]), J.bal[c]);
    }
    GtkWidget *nbt = gtk_button_new_with_label(_("Fondo neutro"));
    gtk_widget_set_tooltip_text(nbt, _("Balance para que el fondo del cielo quede gris (mismo nivel en los tres canales)"));
    g_signal_connect(nbt, "clicked", G_CALLBACK(on_neutral), NULL);
    gtk_table_attach(GTK_TABLE(kt), nbt, 1, 2, 6, 7, GTK_FILL, 0, 4, 2);
    J.ob = spin(0, 1, 0.01, 3, 0, _("Niveles de salida: el negro sube a este valor"));
    J.ow = spin(0, 1, 0.01, 3, 1, _("Niveles de salida: el blanco baja a este valor"));
    row(kt, 7, _("Salida: negro"), J.ob);
    row(kt, 8, _("Salida: blanco"), J.ow);
    gtk_box_pack_start(GTK_BOX(kv), kt, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), kv, gtk_label_new(_("Color y tono")));

    /* abajo */
    GtkWidget *bh = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(bh), gtk_label_new(_("Valores del resultado")), FALSE, FALSE, 0);
    J.units = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(J.units), _("Entre el negro y el blanco"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(J.units), "0 … 1");
    gtk_combo_box_append_text(GTK_COMBO_BOX(J.units), "0 … 65535");
    gtk_combo_box_set_active(GTK_COMBO_BOX(J.units), 0);
    gtk_widget_set_tooltip_text(J.units, _("El resultado no sirve para medir flujos; es para ver, publicar o seguir procesando"));
    gtk_box_pack_start(GTK_BOX(bh), J.units, FALSE, FALSE, 0);
    J.msg = gtk_label_new("");
    gtk_box_pack_start(GTK_BOX(bh), J.msg, TRUE, TRUE, 0);
    GtkWidget *rs = gtk_button_new_with_label(_("Reiniciar"));
    g_signal_connect(rs, "clicked", G_CALLBACK(on_reset), NULL);
    GtkWidget *ap = gtk_button_new_with_label(_("Aplicar (imagen nueva)"));
    g_signal_connect(ap, "clicked", G_CALLBACK(on_apply), NULL);
    gtk_box_pack_end(GTK_BOX(bh), ap, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bh), rs, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top), bh, FALSE, FALSE, 0);
    gtk_widget_show_all(top);
    pm_adjust_defaults(&J.a);
    scale_widgets();
}

void pm_adjust_window(int page)
{
    if (!A.active) { pm_message(GTK_MESSAGE_INFO, _("Abrí una imagen.")); return; }
    if (!J.win) build();
    use_active();
    reset_all();
    gtk_widget_show(J.win);
    gtk_window_present(GTK_WINDOW(J.win));
    if (page >= 0) gtk_notebook_set_current_page(GTK_NOTEBOOK(J.nb), page);
    update_preview();
}
