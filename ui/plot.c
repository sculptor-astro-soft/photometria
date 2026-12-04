/* Photometria — gráfico XY simple con Cairo.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "plot.h"
#include "app.h"
#include "i18n.h"

#include <math.h>
#include <string.h>
#include <strings.h>

PmPlot *pm_plot_new(int w, int h);

static double nice_step(double span, int target)
{
    double raw = span / target, mag = pow(10, floor(log10(raw))), f = raw / mag;
    double nf = f < 1.5 ? 1 : f < 3 ? 2 : f < 7 ? 5 : 10;
    return nf * mag;
}

static void range(PmPlot *p, double *x0, double *x1, double *y0, double *y1)
{
    double a = INFINITY, b = -INFINITY, c = INFINITY, d = -INFINITY;
    for (int k = 0; k < PM_PLOT_SERIES; k++)
        for (int i = 0; i < p->s[k].n; i++) {
            double x = p->s[k].x[i], y = p->s[k].y[i];
            if (!isfinite(x) || !isfinite(y)) continue;
            if (x < a) a = x;
            if (x > b) b = x;
            if (y < c) c = y;
            if (y > d) d = y;
        }
    if (!isfinite(a)) { a = 0; b = 1; c = 0; d = 1; }
    if (b <= a) b = a + 1;
    if (d <= c) { d = c + 1; c -= 1; }
    double m = 0.05 * (d - c);
    c -= m; d += m;
    if (p->interactive) { double mx = 0.015 * (b - a); a -= mx; b += mx; }   /* que no se corten los puntos del borde */
    if (isfinite(p->xmin)) a = p->xmin;
    if (isfinite(p->xmax)) b = p->xmax;
    if (isfinite(p->ymin)) c = p->ymin;
    if (isfinite(p->ymax)) d = p->ymax;
    *x0 = a; *x1 = b; *y0 = c; *y1 = d;
}

static void draw(PmPlot *p, cairo_t *cr, int W, int H, int night, GtkStyle *st)
{
    double bgc[3] = { 1, 1, 1 }, fgc[3] = { 0, 0, 0 }, grid[3] = { 0.88, 0.88, 0.88 };
    if (night) { bgc[0] = 0.04; bgc[1] = bgc[2] = 0; fgc[0] = 0.75; fgc[1] = fgc[2] = 0; grid[0] = 0.18; grid[1] = grid[2] = 0; }
    cairo_set_source_rgb(cr, bgc[0], bgc[1], bgc[2]);
    cairo_paint(cr);
    double x0, x1, y0, y1;
    range(p, &x0, &x1, &y0, &y1);
    const double L = 62, R = 12, B = 38;
    double T = p->title[0] ? 26 : 10;
    double pw = W - L - R, ph = H - T - B;
    if (pw < 20 || ph < 20) return;
    p->map[0] = x0; p->map[1] = x1; p->map[2] = y0; p->map[3] = y1;
    p->map[4] = L; p->map[5] = T; p->map[6] = pw; p->map[7] = ph;
    int inv = p->yinvert;
#define SX(v) (L + ((v) - x0) / (x1 - x0) * pw)
#define SY(v) (inv ? T + ((v) - y0) / (y1 - y0) * ph : T + ph - ((v) - y0) / (y1 - y0) * ph)
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10);
    cairo_set_line_width(cr, 1);
    char t[64];
    cairo_text_extents_t te;
    double sx = nice_step(x1 - x0, 8), sy = nice_step(y1 - y0, 6);
    for (double v = ceil(x0 / sx) * sx; v <= x1 + 1e-9 * sx; v += sx) {
        cairo_set_source_rgb(cr, grid[0], grid[1], grid[2]);
        cairo_move_to(cr, floor(SX(v)) + 0.5, T); cairo_line_to(cr, floor(SX(v)) + 0.5, T + ph); cairo_stroke(cr);
        cairo_set_source_rgb(cr, fgc[0], fgc[1], fgc[2]);
        snprintf(t, sizeof t, "%.6g", fabs(v) < 1e-12 * sx ? 0 : v);
        cairo_text_extents(cr, t, &te);
        cairo_move_to(cr, SX(v) - te.x_advance / 2, T + ph + 14);
        cairo_show_text(cr, t);
    }
    for (double v = ceil(y0 / sy) * sy; v <= y1 + 1e-9 * sy; v += sy) {
        cairo_set_source_rgb(cr, grid[0], grid[1], grid[2]);
        cairo_move_to(cr, L, floor(SY(v)) + 0.5); cairo_line_to(cr, L + pw, floor(SY(v)) + 0.5); cairo_stroke(cr);
        cairo_set_source_rgb(cr, fgc[0], fgc[1], fgc[2]);
        snprintf(t, sizeof t, "%.6g", fabs(v) < 1e-12 * sy ? 0 : v);
        cairo_text_extents(cr, t, &te);
        cairo_move_to(cr, L - te.x_advance - 4, SY(v) + 4);
        cairo_show_text(cr, t);
    }
    cairo_set_source_rgb(cr, fgc[0], fgc[1], fgc[2]);
    cairo_rectangle(cr, L + 0.5, T + 0.5, pw, ph);
    cairo_stroke(cr);
    cairo_text_extents(cr, p->xlabel, &te);
    cairo_move_to(cr, L + pw / 2 - te.x_advance / 2, H - 6);
    cairo_show_text(cr, p->xlabel);
    cairo_save(cr);
    cairo_text_extents(cr, p->ylabel, &te);
    cairo_move_to(cr, 12, T + ph / 2 + te.x_advance / 2);
    cairo_rotate(cr, -M_PI / 2);
    cairo_show_text(cr, p->ylabel);
    cairo_restore(cr);
    if (p->title[0]) {
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 12);
        cairo_move_to(cr, L, 17);
        cairo_show_text(cr, p->title);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 10);
        if (p->note[0]) {
            cairo_text_extents(cr, p->note, &te);
            cairo_move_to(cr, L + pw - te.x_advance, 17);
            cairo_show_text(cr, p->note);
        }
    }

    cairo_save(cr);
    cairo_rectangle(cr, L, T, pw, ph);
    cairo_clip(cr);
    int legend = 0;
    for (int k = 0; k < PM_PLOT_SERIES; k++) {
        PmPlotSeries *s = &p->s[k];
        if (!s->n) continue;
        if (night) cairo_set_source_rgb(cr, 0.5 + 0.5 * s->r, 0, 0);
        else cairo_set_source_rgb(cr, s->r, s->g, s->b);
        double z = s->size > 0 ? s->size : 3;
        if (s->e && p->show_err) {
            cairo_save(cr);
            cairo_set_line_width(cr, 0.8);
            if (night) cairo_set_source_rgba(cr, 0.5 + 0.5 * s->r, 0, 0, 0.6);
            else cairo_set_source_rgba(cr, s->r, s->g, s->b, 0.55);
            for (int i = 0; i < s->n; i++) {
                if (!isfinite(s->y[i]) || !isfinite(s->e[i])) continue;
                double X = floor(SX(s->x[i])) + 0.5;
                cairo_move_to(cr, X, SY(s->y[i] - s->e[i]));
                cairo_line_to(cr, X, SY(s->y[i] + s->e[i]));
            }
            cairo_stroke(cr);
            cairo_restore(cr);
        }
        if (s->style == PM_PLOT_POINTS) {
            for (int i = 0; i < s->n; i++) {
                if (!isfinite(s->y[i])) continue;
                cairo_rectangle(cr, SX(s->x[i]) - z / 2, SY(s->y[i]) - z / 2, z, z);
            }
            cairo_fill(cr);
        } else if (s->style == PM_PLOT_CROSSES) {
            cairo_set_line_width(cr, 1.2);
            for (int i = 0; i < s->n; i++) {
                if (!isfinite(s->y[i])) continue;
                double X = SX(s->x[i]), Y = SY(s->y[i]), q = z / 2 + 0.5;
                cairo_move_to(cr, X - q, Y - q); cairo_line_to(cr, X + q, Y + q);
                cairo_move_to(cr, X + q, Y - q); cairo_line_to(cr, X - q, Y + q);
            }
            cairo_stroke(cr);
        } else {
            if (s->style == PM_PLOT_LINEPOINTS) {
                for (int i = 0; i < s->n; i++) {
                    if (!isfinite(s->y[i])) continue;
                    cairo_rectangle(cr, SX(s->x[i]) - z / 2, SY(s->y[i]) - z / 2, z, z);
                }
                cairo_fill(cr);
            }
            cairo_set_line_width(cr, s->style == PM_PLOT_LINEPOINTS ? 1.0 : 1.4);
            int pen = 0;
            for (int i = 0; i < s->n; i++) {
                if (!isfinite(s->y[i])) { pen = 0; continue; }
                if (s->style == PM_PLOT_STEPS && pen) cairo_line_to(cr, SX(s->x[i]), SY(s->y[i - 1]));
                if (pen) cairo_line_to(cr, SX(s->x[i]), SY(s->y[i]));
                else cairo_move_to(cr, SX(s->x[i]), SY(s->y[i]));
                pen = 1;
            }
            cairo_stroke(cr);
        }
        if (s->tag[0] && isfinite(s->tag_y)) {
            cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_text_extents(cr, s->tag, &te);
            double tx = L + pw - te.x_advance - 4, ty = SY(s->tag_y) + 4;
            cairo_set_source_rgba(cr, bgc[0], bgc[1], bgc[2], 0.8);
            cairo_rectangle(cr, tx - 2, ty - 10, te.x_advance + 4, 13);
            cairo_fill(cr);
            if (night) cairo_set_source_rgb(cr, 0.5 + 0.5 * s->r, 0, 0);
            else cairo_set_source_rgb(cr, s->r, s->g, s->b);
            cairo_move_to(cr, tx, ty);
            cairo_show_text(cr, s->tag);
            cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        }
        if (s->label[0] && !p->no_legend) {
            double ly = T + 14 + 14 * legend++;
            if (s->style == PM_PLOT_POINTS) { cairo_rectangle(cr, L + pw - 147, ly - 7, 5, 5); cairo_fill(cr); }
            else if (s->style == PM_PLOT_CROSSES) {
                cairo_set_line_width(cr, 1.2);
                cairo_move_to(cr, L + pw - 148, ly - 8); cairo_line_to(cr, L + pw - 142, ly - 2);
                cairo_move_to(cr, L + pw - 142, ly - 8); cairo_line_to(cr, L + pw - 148, ly - 2);
                cairo_stroke(cr);
            } else { cairo_rectangle(cr, L + pw - 150, ly - 6, 12, 3); cairo_fill(cr); }
            cairo_set_source_rgb(cr, fgc[0], fgc[1], fgc[2]);
            cairo_move_to(cr, L + pw - 133, ly);
            cairo_show_text(cr, s->label);
        }
    }
    if (isfinite(p->cursor_x)) {
        double dash[] = { 3, 3 };
        cairo_set_dash(cr, dash, 2, 0);
        cairo_set_source_rgba(cr, fgc[0], fgc[1], fgc[2], 0.6);
        cairo_move_to(cr, SX(p->cursor_x), T);
        cairo_line_to(cr, SX(p->cursor_x), T + ph);
        cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0);
    }
    if (isfinite(p->cur_mark_x) && isfinite(p->cur_mark_y)) {
        cairo_set_source_rgb(cr, night ? 1 : 0.85, night ? 0.3 : 0.1, night ? 0.3 : 0.1);
        cairo_set_line_width(cr, 2);
        cairo_new_path(cr);
        cairo_arc(cr, SX(p->cur_mark_x), SY(p->cur_mark_y), 6, 0, 2 * M_PI);
        cairo_stroke(cr);
    }
    if (p->interactive && p->hs >= 0 && p->hs < PM_PLOT_SERIES && p->hi >= 0 && p->hi < p->s[p->hs].n) {
        PmPlotSeries *s = &p->s[p->hs];
        double X = SX(s->x[p->hi]), Y = SY(s->y[p->hi]);
        cairo_set_source_rgb(cr, fgc[0], fgc[1], fgc[2]);
        cairo_set_line_width(cr, 1);
        cairo_new_path(cr);
        cairo_arc(cr, X, Y, 5, 0, 2 * M_PI);
        cairo_stroke(cr);
        char ht[200];
        int id = s->id ? s->id[p->hi] : p->hi;
        if (p->hover_text) p->hover_text(p->hs, id, s->x[p->hi], s->y[p->hi], ht, sizeof ht, p->click_data);
        else snprintf(ht, sizeof ht, "%s  %.6g  %.6g", s->label, s->x[p->hi], s->y[p->hi]);
        cairo_text_extents(cr, ht, &te);
        double bx = X + 10, by = Y - 22;
        if (bx + te.x_advance + 8 > L + pw) bx = X - 10 - te.x_advance - 8;
        if (by < T + 2) by = Y + 8;
        cairo_set_source_rgba(cr, bgc[0], bgc[1], bgc[2], 0.9);
        cairo_rectangle(cr, bx, by, te.x_advance + 8, 16);
        cairo_fill_preserve(cr);
        cairo_set_source_rgb(cr, fgc[0], fgc[1], fgc[2]);
        cairo_stroke(cr);
        cairo_move_to(cr, bx + 4, by + 12);
        cairo_show_text(cr, ht);
    }
    if (p->drag == 2) {
        cairo_set_source_rgba(cr, 0.2, 0.4, 0.9, 0.15);
        cairo_rectangle(cr, fmin(p->dx0, p->dx1), fmin(p->dy0, p->dy1), fabs(p->dx1 - p->dx0), fabs(p->dy1 - p->dy0));
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, 0.2, 0.4, 0.9, 0.8);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
    }
    cairo_restore(cr);
#undef SX
#undef SY
}

static gboolean on_expose(GtkWidget *wd, GdkEventExpose *ev, PmPlot *p)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    draw(p, cr, wd->allocation.width, wd->allocation.height, A.night, wd->style);
    cairo_destroy(cr);
    return TRUE;
}

static int to_data(PmPlot *p, double sx, double sy, double *x, double *y)
{
    if (!(p->map[6] > 0) || !(p->map[7] > 0)) return 0;
    double fx = (sx - p->map[4]) / p->map[6], fy = (sy - p->map[5]) / p->map[7];
    *x = p->map[0] + fx * (p->map[1] - p->map[0]);
    *y = p->yinvert ? p->map[2] + fy * (p->map[3] - p->map[2]) : p->map[3] - fy * (p->map[3] - p->map[2]);
    return fx >= 0 && fx <= 1 && fy >= 0 && fy <= 1;
}

static void to_screen(PmPlot *p, double x, double y, double *sx, double *sy)
{
    *sx = p->map[4] + (x - p->map[0]) / (p->map[1] - p->map[0]) * p->map[6];
    double f = (y - p->map[2]) / (p->map[3] - p->map[2]);
    *sy = p->map[5] + (p->yinvert ? f : 1 - f) * p->map[7];
}

/* Punto más cercano en pantalla (≤ lim px). */
static int nearest(PmPlot *p, double sx, double sy, double lim, int *ks, int *ki)
{
    double best = lim * lim;
    *ks = *ki = -1;
    for (int k = 0; k < PM_PLOT_SERIES; k++)
        for (int i = 0; i < p->s[k].n; i++) {
            if (!isfinite(p->s[k].x[i]) || !isfinite(p->s[k].y[i])) continue;
            double X, Y;
            to_screen(p, p->s[k].x[i], p->s[k].y[i], &X, &Y);
            double d = (X - sx) * (X - sx) + (Y - sy) * (Y - sy);
            if (d < best) { best = d; *ks = k; *ki = i; }
        }
    return *ks >= 0;
}

void pm_plot_reset_zoom(PmPlot *p)
{
    p->xmin = p->xmax = p->ymin = p->ymax = NAN;
    gtk_widget_queue_draw(p->area);
}

static gboolean on_motion(GtkWidget *wd, GdkEventMotion *ev, PmPlot *p)
{
    if (!p->interactive) return FALSE;
    if (p->drag) {
        p->dx1 = ev->x; p->dy1 = ev->y;
        if (fabs(p->dx1 - p->dx0) > 5 || fabs(p->dy1 - p->dy0) > 5) p->drag = 2;
        gtk_widget_queue_draw(wd);
        return TRUE;
    }
    int ks, ki;
    nearest(p, ev->x, ev->y, 10, &ks, &ki);
    if (ks != p->hs || ki != p->hi) { p->hs = ks; p->hi = ki; gtk_widget_queue_draw(wd); }
    return TRUE;
}

static gboolean on_leave(GtkWidget *wd, GdkEventCrossing *ev, PmPlot *p)
{
    if (p->hs >= 0) { p->hs = p->hi = -1; gtk_widget_queue_draw(wd); }
    return FALSE;
}

static gboolean on_release(GtkWidget *wd, GdkEventButton *ev, PmPlot *p)
{
    if (!p->interactive || ev->button != 1 || !p->drag) return FALSE;
    int was = p->drag;
    p->drag = 0;
    if (was == 2) {
        double xa, ya, xb, yb;
        to_data(p, p->dx0, p->dy0, &xa, &ya);
        to_data(p, ev->x, ev->y, &xb, &yb);
        if (xb != xa && yb != ya) {
            p->xmin = fmin(xa, xb); p->xmax = fmax(xa, xb);
            p->ymin = fmin(ya, yb); p->ymax = fmax(ya, yb);
            if (p->on_zoom) p->on_zoom(p->click_data);
        }
        gtk_widget_queue_draw(wd);
        return TRUE;
    }
    int ks, ki;
    if (p->on_pick && nearest(p, ev->x, ev->y, 12, &ks, &ki)) {
        p->on_pick(ks, p->s[ks].id ? p->s[ks].id[ki] : ki, p->click_data);
        return TRUE;
    }
    double x, y;
    if (p->on_click && to_data(p, ev->x, ev->y, &x, &y)) p->on_click(x, y, p->click_data);
    return TRUE;
}

static gboolean on_press(GtkWidget *wd, GdkEventButton *ev, PmPlot *p)
{
    if (p->interactive) {
        if (ev->button == 3 && ev->type == GDK_BUTTON_PRESS && p->on_rclick) {
            double x, y;
            if (to_data(p, ev->x, ev->y, &x, &y)) p->on_rclick(x, y, ev, p->click_data);
            return TRUE;
        }
        if (ev->button != 1) return FALSE;
        if (ev->type == GDK_2BUTTON_PRESS) {
            p->drag = 0;
            pm_plot_reset_zoom(p);
            if (p->on_zoom) p->on_zoom(p->click_data);
            return TRUE;
        }
        if (ev->type != GDK_BUTTON_PRESS) return TRUE;
        p->drag = 1;
        p->dx0 = p->dx1 = ev->x;
        p->dy0 = p->dy1 = ev->y;
        return TRUE;
    }
    if (ev->button != 1 || !p->on_click || !(p->map[6] > 0) || !(p->map[7] > 0)) return FALSE;
    double fx = (ev->x - p->map[4]) / p->map[6], fy = (ev->y - p->map[5]) / p->map[7];
    if (fx < 0 || fx > 1 || fy < 0 || fy > 1) return FALSE;
    double x = p->map[0] + fx * (p->map[1] - p->map[0]);
    double y = p->yinvert ? p->map[2] + fy * (p->map[3] - p->map[2]) : p->map[3] - fy * (p->map[3] - p->map[2]);
    p->on_click(x, y, p->click_data);
    return TRUE;
}

PmPlot *pm_plot_new(int w, int h)
{
    PmPlot *p = g_new0(PmPlot, 1);
    p->xmin = p->xmax = p->ymin = p->ymax = NAN;
    p->cursor_x = NAN;
    p->cur_mark_x = p->cur_mark_y = NAN;
    p->hs = p->hi = -1;
    p->area = gtk_drawing_area_new();
    gtk_widget_set_size_request(p->area, w, h);
    g_signal_connect(p->area, "expose-event", G_CALLBACK(on_expose), p);
    gtk_widget_add_events(p->area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK | GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(p->area, "button-press-event", G_CALLBACK(on_press), p);
    g_signal_connect(p->area, "button-release-event", G_CALLBACK(on_release), p);
    g_signal_connect(p->area, "motion-notify-event", G_CALLBACK(on_motion), p);
    g_signal_connect(p->area, "leave-notify-event", G_CALLBACK(on_leave), p);
    return p;
}

void pm_plot_clear(PmPlot *p)
{
    for (int k = 0; k < PM_PLOT_SERIES; k++) {
        g_free(p->s[k].x);
        g_free(p->s[k].y);
        g_free(p->s[k].e);
        g_free(p->s[k].id);
        memset(&p->s[k], 0, sizeof p->s[k]);
    }
    p->hs = p->hi = -1;
}

void pm_plot_set(PmPlot *p, int i, const double *x, const double *y, int n, PmPlotStyle st,
                 double r, double g, double b, const char *label)
{
    if (i < 0 || i >= PM_PLOT_SERIES) return;
    PmPlotSeries *s = &p->s[i];
    g_free(s->x);
    g_free(s->y);
    g_free(s->e);
    g_free(s->id);
    s->e = NULL;
    s->id = NULL;
    s->size = 0;
    s->tag[0] = 0;
    s->tag_y = NAN;
    s->x = n > 0 ? g_memdup(x, sizeof(double) * (guint)n) : NULL;
    s->y = n > 0 ? g_memdup(y, sizeof(double) * (guint)n) : NULL;
    s->n = n > 0 ? n : 0;
    s->style = st;
    s->r = r; s->g = g; s->b = b;
    snprintf(s->label, sizeof s->label, "%s", label ? label : "");
}

void pm_plot_labels(PmPlot *p, const char *xl, const char *yl)
{
    snprintf(p->xlabel, sizeof p->xlabel, "%s", xl);
    snprintf(p->ylabel, sizeof p->ylabel, "%s", yl);
}

void pm_plot_redraw(PmPlot *p) { gtk_widget_queue_draw(p->area); }

void pm_plot_set_err(PmPlot *p, int i, const double *e)
{
    if (i < 0 || i >= PM_PLOT_SERIES) return;
    PmPlotSeries *s = &p->s[i];
    g_free(s->e);
    s->e = (e && s->n) ? g_memdup(e, sizeof(double) * (guint)s->n) : NULL;
}

void pm_plot_set_ids(PmPlot *p, int i, const int *id)
{
    if (i < 0 || i >= PM_PLOT_SERIES) return;
    PmPlotSeries *s = &p->s[i];
    g_free(s->id);
    s->id = (id && s->n) ? g_memdup(id, sizeof(int) * (guint)s->n) : NULL;
}

void pm_plot_render(PmPlot *p, cairo_t *cr, int w, int h)
{
    int hs = p->hs, dr = p->drag;
    p->hs = -1;          /* sin la lectura del cursor ni la caja */
    p->drag = 0;
    draw(p, cr, w, h, 0, NULL);
    p->hs = hs;
    p->drag = dr;
}

int pm_plot_save_png(PmPlot *p, const char *path, int w, int h)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
    cairo_t *cr = cairo_create(s);
    pm_plot_render(p, cr, w, h);
    cairo_destroy(cr);
    int ok = cairo_surface_write_to_png(s, path) == CAIRO_STATUS_SUCCESS;
    cairo_surface_destroy(s);
    return ok ? 0 : -1;
}

int pm_plot_save_csv(PmPlot *p, const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    for (int k = 0; k < PM_PLOT_SERIES; k++) {
        PmPlotSeries *s = &p->s[k];
        if (!s->n) continue;
        fprintf(f, "# %s\n%s,%s%s\n", s->label[0] ? s->label : "serie", p->xlabel, p->ylabel, s->e ? ",err" : "");
        for (int i = 0; i < s->n; i++) {
            if (s->e) fprintf(f, "%.6f,%.6f,%.6f\n", s->x[i], s->y[i], s->e[i]);
            else fprintf(f, "%.6f,%.6f\n", s->x[i], s->y[i]);
        }
        fprintf(f, "\n");
    }
    fclose(f);
    return 0;
}

void pm_plot_export_dialog(PmPlot *p, GtkWindow *parent, const char *defname)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Exportar gráfico (PNG o CSV)"), parent,
        GTK_FILE_CHOOSER_ACTION_SAVE, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), defname);
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    GtkWidget *note = gtk_label_new(_("La extensión elige el formato: .png (imagen) o .csv (datos)"));
    gtk_widget_show(note);
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(fc), note);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        const char *dot = strrchr(path, '.');
        int r = (dot && !strcasecmp(dot, ".csv")) ? pm_plot_save_csv(p, path) : pm_plot_save_png(p, path, 900, 560);
        if (r) pm_message(GTK_MESSAGE_ERROR, _("No se pudo guardar «%s»."), path);
        else pm_status(1, _("Gráfico guardado: %s"), path);
        g_free(path);
    }
    gtk_widget_destroy(fc);
}
