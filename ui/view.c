/* Photometria — lienzo de cada ventana: dibujo, zoom, paneo y mirilla.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/load.h"
#include "i18n.h"

#include <math.h>
#include <string.h>

#define ZMIN (1.0 / 64)
#define ZMAX 64.0

static guint mirilla_idle;
static PmWin *hover;          /* ventana bajo el cursor: la que mide la mirilla */

static gboolean mirilla_idle_cb(gpointer d)
{
    mirilla_idle = 0;
    if (hover && !g_list_find(A.wins, hover)) hover = NULL;
    pm_mirilla_update(hover ? hover : A.active);
    return FALSE;
}

static void schedule_mirilla(PmWin *w)
{
    hover = w;
    if (!mirilla_idle) mirilla_idle = g_idle_add_full(G_PRIORITY_LOW, mirilla_idle_cb, NULL, NULL);
}

void pm_win_lut(PmWin *w)
{
    pm_lut_build(&w->lut, &w->disp, w->doc->img);
    w->lut_ok = 1;
    w->dirty = 1;
}

void pm_win_auto_stretch(PmWin *w, PmPreset p)
{
    double b, wh;
    if (pm_preset_range(w->doc->img, p, &b, &wh) == 0) {
        w->disp.black = b;
        w->disp.white = wh;
    }
    pm_win_lut(w);
}

void pm_view_redraw(PmWin *w)
{
    if (!w) return;
    w->dirty = 1;
    gtk_widget_queue_draw(w->area);
}

static void clamp_view(PmWin *w)
{
    /* Se permite correr la imagen, pero no perderla del todo. */
    GtkAllocation *a = &w->area->allocation;
    PmImage *img = w->doc->img;
    double vw = a->width / w->view.zoom, vh = a->height / w->view.zoom;
    double mx = 0.9 * vw, my = 0.9 * vh;
    if (w->view.x0 < -mx) w->view.x0 = -mx;
    if (w->view.y0 < -my) w->view.y0 = -my;
    if (w->view.x0 > img->w - 0.1 * vw) w->view.x0 = img->w - 0.1 * vw;
    if (w->view.y0 > img->h - 0.1 * vh) w->view.y0 = img->h - 0.1 * vh;
}

void pm_view_fit(PmWin *w)
{
    if (!w) return;
    GtkAllocation *a = &w->area->allocation;
    PmImage *img = w->doc->img;
    if (a->width < 2 || a->height < 2) return;
    double z = MIN((double)a->width / img->w, (double)a->height / img->h);
    /* A escalas grandes, potencias de 2 para no deformar los píxeles. */
    if (z >= 1) z = pow(2, floor(log2(z)));
    z = CLAMP(z, ZMIN, ZMAX);
    w->view.zoom = z;
    w->view.x0 = img->w / 2.0 - a->width / (2 * z);
    w->view.y0 = img->h / 2.0 - a->height / (2 * z);
    w->fitted = 1;
    pm_win_set_title(w);
    pm_view_redraw(w);
}

void pm_view_zoom(PmWin *w, double factor, double sx, double sy)
{
    if (!w) return;
    w->user_zoom = 1;
    double z = CLAMP(w->view.zoom * factor, ZMIN, ZMAX);
    /* Cerca de 1:1 se engancha en 1:1. */
    if (fabs(log(z)) < 0.08) z = 1;
    double dx = w->view.x0 + sx / w->view.zoom, dy = w->view.y0 + sy / w->view.zoom;
    w->view.zoom = z;
    w->view.x0 = dx - sx / z;
    w->view.y0 = dy - sy / z;
    clamp_view(w);
    pm_win_set_title(w);
    pm_view_redraw(w);
    if (A.link_views) pm_view_sync_from(w);
}

void pm_view_set_zoom(PmWin *w, double zoom)
{
    if (!w) return;
    GtkAllocation *a = &w->area->allocation;
    pm_view_zoom(w, zoom / w->view.zoom, a->width / 2.0, a->height / 2.0);
}

void pm_view_pan(PmWin *w, double dx, double dy)
{
    if (!w) return;
    w->user_zoom = 1;
    w->view.x0 += dx / w->view.zoom;
    w->view.y0 += dy / w->view.zoom;
    clamp_view(w);
    pm_view_redraw(w);
    if (A.link_views) pm_view_sync_from(w);
}

void pm_view_sync_from(PmWin *src)
{
    for (GList *l = A.wins; l; l = l->next) {
        PmWin *w = l->data;
        if (w == src) continue;
        w->view.zoom = src->view.zoom;
        w->view.x0 = src->view.x0;
        w->view.y0 = src->view.y0;
        w->user_zoom = 1;
        pm_win_set_title(w);
        pm_view_redraw(w);
    }
}

static int ref_chan(const PmImage *img) { return img->nchan == 3 ? 1 : 0; }

void pm_view_measure_at_cursor(PmWin *w)
{
    if (!w || !w->cur_in) return;
    PmImage *img = w->doc->img;
    PmPhotParams p;
    pm_phot_params_for(img, &p);
    PmPhotResult r;
    pm_phot_measure(img, ref_chan(img), w->cur_x, w->cur_y, &p, &r);
    if (!r.ok) { pm_status(1, _("No se pudo medir ahí.")); return; }
    w->mark = r;
    w->has_mark = 1;
    pm_phot_add_row(w, &r);
    pm_log("phot", "file=%s x=%.3f y=%.3f ap=%.2f in=%.2f out=%.2f flux=%.1f snr=%.1f mag=%.4f err=%.4f fwhm=%.2f",
           img->path ? img->path : "-", r.x + 0.5, r.y + 0.5, p.r_ap, p.r_in, p.r_out,
           r.flux, r.snr, r.mag, r.mag_err, r.fwhm);
    gtk_widget_queue_draw(w->area);
}

/* ---------- dibujo ---------- */

static void draw_aperture(cairo_t *cr, PmWin *w, double ix, double iy, int fixed)
{
    double sx, sy;
    pm_image_to_view(w->doc->img, &w->view, ix, iy, &sx, &sy);
    double z = w->view.zoom;
    double night = A.night;

    cairo_set_line_width(cr, 1.0);
    /* Sombra oscura bajo las líneas para que se vean sobre cualquier fondo. */
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 0) { cairo_set_source_rgba(cr, 0, 0, 0, 0.6); cairo_set_line_width(cr, 3); }
        else {
            cairo_set_line_width(cr, 1);
            if (night) cairo_set_source_rgb(cr, 0.9, 0, 0);
            else if (fixed) cairo_set_source_rgb(cr, 1.0, 0.55, 0.1);
            else cairo_set_source_rgb(cr, 0.2, 1.0, 0.35);
        }
        cairo_new_path(cr);
        cairo_arc(cr, sx, sy, A.phot.r_ap * z, 0, 2 * M_PI);
        cairo_stroke(cr);
        double dash[] = { 4, 3 };
        cairo_set_dash(cr, dash, 2, 0);
        cairo_arc(cr, sx, sy, A.phot.r_in * z, 0, 2 * M_PI);
        cairo_stroke(cr);
        cairo_arc(cr, sx, sy, A.phot.r_out * z, 0, 2 * M_PI);
        cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0);
        if (!fixed) {
            /* Cruz de la mirilla: corta en el centro para no tapar la estrella. */
            double g = MAX(4, A.phot.r_ap * z * 0.5), L = A.phot.r_out * z + 10;
            cairo_move_to(cr, sx - L, sy + 0.5); cairo_line_to(cr, sx - g, sy + 0.5);
            cairo_move_to(cr, sx + g, sy + 0.5); cairo_line_to(cr, sx + L, sy + 0.5);
            cairo_move_to(cr, sx + 0.5, sy - L); cairo_line_to(cr, sx + 0.5, sy - g);
            cairo_move_to(cr, sx + 0.5, sy + g); cairo_line_to(cr, sx + 0.5, sy + L);
            cairo_stroke(cr);
        } else {
            double s = 3;
            cairo_move_to(cr, sx - s, sy); cairo_line_to(cr, sx + s, sy);
            cairo_move_to(cr, sx, sy - s); cairo_line_to(cr, sx, sy + s);
            cairo_stroke(cr);
        }
    }
}

static gboolean on_expose(GtkWidget *wd, GdkEventExpose *ev, PmWin *w)
{
    int ww = wd->allocation.width, hh = wd->allocation.height;
    if (ww <= 0 || hh <= 0) return TRUE;
    if (!w->fitted) pm_view_fit(w);
    if (!w->lut_ok) pm_win_lut(w);

    if (!w->buf || w->bw != ww || w->bh != hh) {
        g_free(w->buf);
        w->buf = g_malloc((gsize)ww * (gsize)hh * 3);
        w->bw = ww;
        w->bh = hh;
        w->dirty = 1;
    }
    w->view.night = A.night;
    if (w->dirty) {
        unsigned bg = A.night ? 0x0c0000 : 0x2a2a2a;
        pm_render_rgb(w->doc->img, &w->lut, &w->view, w->buf, ww, hh, ww * 3, bg);
        w->dirty = 0;
    }
    gdk_draw_rgb_image(wd->window, wd->style->fg_gc[GTK_STATE_NORMAL],
                       ev->area.x, ev->area.y, ev->area.width, ev->area.height,
                       GDK_RGB_DITHER_NONE,
                       w->buf + ((size_t)ev->area.y * (size_t)ww + (size_t)ev->area.x) * 3, ww * 3);

    cairo_t *cr = gdk_cairo_create(wd->window);
    gdk_cairo_region(cr, ev->region);
    cairo_clip(cr);
    if (w->has_line || w->tool == PM_TOOL_LINE_NEW) {
        double ax, ay, bx, by;
        pm_image_to_view(w->doc->img, &w->view, w->lx0, w->ly0, &ax, &ay);
        pm_image_to_view(w->doc->img, &w->view, w->lx1, w->ly1, &bx, &by);
        for (int pass = 0; pass < 2; pass++) {
            if (pass == 0) { cairo_set_source_rgba(cr, 0, 0, 0, 0.6); cairo_set_line_width(cr, 3); }
            else {
                cairo_set_line_width(cr, 1.2);
                if (A.night) cairo_set_source_rgb(cr, 1, 0.1, 0.1); else cairo_set_source_rgb(cr, 1, 0.9, 0.1);
            }
            cairo_move_to(cr, ax, ay);
            cairo_line_to(cr, bx, by);
            cairo_stroke(cr);
            cairo_rectangle(cr, ax - 3, ay - 3, 6, 6);
            cairo_rectangle(cr, bx - 3, by - 3, 6, 6);
            if (pass) cairo_fill(cr); else cairo_stroke(cr);
        }
    }
    if (w->has_srect) {
        double ax, ay, bx, by;
        pm_image_to_view(w->doc->img, &w->view, w->sx0, w->sy0, &ax, &ay);
        pm_image_to_view(w->doc->img, &w->view, w->sx1, w->sy1, &bx, &by);
        double dash[] = { 5, 3 };
        cairo_set_line_width(cr, 1);
        cairo_set_source_rgba(cr, 0, 0, 0, 0.6);
        cairo_rectangle(cr, floor(MIN(ax, bx)) + 0.5, floor(MIN(ay, by)) + 0.5, floor(fabs(bx - ax)), floor(fabs(by - ay)));
        cairo_stroke(cr);
        cairo_set_dash(cr, dash, 2, 0);
        if (A.night) cairo_set_source_rgb(cr, 1, 0.2, 0.2); else cairo_set_source_rgb(cr, 1, 0.85, 0.2);
        cairo_rectangle(cr, floor(MIN(ax, bx)) + 0.5, floor(MIN(ay, by)) + 0.5, floor(fabs(bx - ax)), floor(fabs(by - ay)));
        cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0);
    }
    if (w->tool == PM_TOOL_RECT) {
        double ax, ay, bx, by;
        pm_image_to_view(w->doc->img, &w->view, w->rx0_, w->ry0_, &ax, &ay);
        pm_image_to_view(w->doc->img, &w->view, w->rx1_, w->ry1_, &bx, &by);
        double dash[] = { 4, 3 };
        cairo_set_dash(cr, dash, 2, 0);
        cairo_set_line_width(cr, 1);
        if (A.night) cairo_set_source_rgb(cr, 1, 0, 0); else cairo_set_source_rgb(cr, 0.3, 0.8, 1);
        cairo_rectangle(cr, MIN(ax, bx) + 0.5, MIN(ay, by) + 0.5, fabs(bx - ax), fabs(by - ay));
        cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0);
    }
    pm_isophote_draw(w, cr);
    pm_cosmic_draw(w, cr);
    if (w->see_n && pm_show_seeing_marks) {
        double rr = MAX(3, w->see_r * w->view.zoom);
        cairo_set_line_width(cr, 1);
        for (int i = 0; i < w->see_n; i++) {
            double sx, sy;
            pm_image_to_view(w->doc->img, &w->view, w->see_xy[3 * i], w->see_xy[3 * i + 1], &sx, &sy);
            if (sx < -20 || sy < -20 || sx > w->bw + 20 || sy > w->bh + 20) continue;
            int used = w->see_xy[3 * i + 2] == 0;
            if (A.night) cairo_set_source_rgba(cr, used ? 1 : 0.5, 0, 0, 0.9);
            else if (used) cairo_set_source_rgba(cr, 0.2, 1, 0.3, 0.9);
            else cairo_set_source_rgba(cr, 1, 0.3, 0.2, 0.7);
            if (used) { cairo_arc(cr, sx, sy, rr, 0, 2 * M_PI); cairo_stroke(cr); }
            else {
                double q = MIN(rr, 4);
                cairo_move_to(cr, sx - q, sy - q); cairo_line_to(cr, sx + q, sy + q);
                cairo_move_to(cr, sx - q, sy + q); cairo_line_to(cr, sx + q, sy - q);
                cairo_stroke(cr);
            }
        }
    }
    if (w->has_mark) draw_aperture(cr, w, w->mark.x, w->mark.y, 1);
    if (w->cur_in) draw_aperture(cr, w, w->cur_x, w->cur_y, 0);
    cairo_destroy(cr);
    return TRUE;
}

static void update_cursor(PmWin *w, double ex, double ey)
{
    double ix, iy;
    pm_view_to_image(w->doc->img, &w->view, ex, ey, &ix, &iy);
    w->cur_x = ix;
    w->cur_y = iy;
    w->cur_in = ix >= 0 && iy >= 0 && ix < w->doc->img->w && iy < w->doc->img->h;
}

static guint cut_idle;
static PmWin *cut_win;
static gboolean cut_idle_cb(gpointer d)
{
    cut_idle = 0;
    if (cut_win && g_list_find(A.wins, cut_win)) pm_cut_update(cut_win);
    return FALSE;
}
static void schedule_cut(PmWin *w)
{
    cut_win = w;
    if (!cut_idle) cut_idle = g_idle_add_full(G_PRIORITY_LOW, cut_idle_cb, NULL, NULL);
}

static void tool_motion(PmWin *w, double ex, double ey)
{
    double ix, iy;
    pm_view_to_image(w->doc->img, &w->view, ex, ey, &ix, &iy);
    double dx = ix - w->tool_ix, dy = iy - w->tool_iy;
    switch (w->tool) {
    case PM_TOOL_MENU:
        if (fabs(ex - w->drag_x) + fabs(ey - w->drag_y) <= 4) return;
        w->tool = PM_TOOL_LINE_NEW;
        w->lx0 = w->tool_ix; w->ly0 = w->tool_iy;
        /* fall through */
    case PM_TOOL_LINE_NEW: w->lx1 = ix; w->ly1 = iy; break;
    case PM_TOOL_LINE_P0: w->lx0 = ix; w->ly0 = iy; break;
    case PM_TOOL_LINE_P1: w->lx1 = ix; w->ly1 = iy; break;
    case PM_TOOL_LINE_MOVE:
        w->lx0 = w->line_off[0] + dx; w->ly0 = w->line_off[1] + dy;
        w->lx1 = w->line_off[2] + dx; w->ly1 = w->line_off[3] + dy;
        break;
    case PM_TOOL_RECT: w->rx1_ = ix; w->ry1_ = iy; break;
    case PM_TOOL_STATS:
        w->sx1 = ix; w->sy1 = iy;
        pm_region_show(w);    /* en vivo: son sumas sobre la región, rápidas */
        return;
    default: return;
    }
    /* Mientras se traza una línea nueva no se abre el gráfico (taparía el
     * trazo): se abre al soltar. Al mover una línea, el gráfico se
     * actualiza en vivo si ya está a la vista. */
    if (w->tool != PM_TOOL_RECT && w->tool != PM_TOOL_LINE_NEW && w->has_line && pm_cut_visible()) schedule_cut(w);
    if (w->tool == PM_TOOL_LINE_NEW && hypot(w->lx1 - w->lx0, w->ly1 - w->ly0) > 2) w->has_line = 1;
}

static gboolean on_motion(GtkWidget *wd, GdkEventMotion *ev, PmWin *w)
{
    if (w->tool) tool_motion(w, ev->x, ev->y);
    else if (w->drag == 1) {
        /* Arrastrar con el botón izquierdo: región de estadística (la imagen no se mueve). */
        if (fabs(ev->x - w->drag_x) + fabs(ev->y - w->drag_y) > 4) {
            w->drag = 0;
            w->tool = PM_TOOL_STATS;
            w->has_srect = 1;
            w->sx0 = w->tool_ix; w->sy0 = w->tool_iy;
            tool_motion(w, ev->x, ev->y);
        }
    } else if (w->drag) {
        double dx = ev->x - w->drag_x, dy = ev->y - w->drag_y;
        if (fabs(dx) + fabs(dy) > 3) w->drag_moved = 1;
        if (w->drag_moved) {
            w->drag_x = ev->x;
            w->drag_y = ev->y;
            pm_view_pan(w, -dx, -dy);
        }
    }
    update_cursor(w, ev->x, ev->y);
    gtk_widget_queue_draw(wd);
    schedule_mirilla(w);
    gdk_event_request_motions(ev);
    return TRUE;
}

static gboolean on_leave(GtkWidget *wd, GdkEventCrossing *ev, PmWin *w)
{
    w->cur_in = 0;
    gtk_widget_queue_draw(wd);
    return FALSE;
}

static gboolean on_press(GtkWidget *wd, GdkEventButton *ev, PmWin *w)
{
    pm_win_activate(w);
    gtk_widget_grab_focus(wd);
    if (ev->type != GDK_BUTTON_PRESS) return TRUE;
    double ix, iy;
    pm_view_to_image(w->doc->img, &w->view, ev->x, ev->y, &ix, &iy);
    w->drag_x = ev->x;
    w->drag_y = ev->y;
    w->tool_ix = ix;
    w->tool_iy = iy;
    if (ev->button == 3) {
        if (ev->state & GDK_SHIFT_MASK) {
            w->tool = PM_TOOL_RECT;
            w->rx0_ = w->rx1_ = ix;
            w->ry0_ = w->ry1_ = iy;
        } else w->tool = PM_TOOL_MENU;
        return TRUE;
    }
    if (ev->button == 1 && w->has_line) {
        /* ¿Cerca de un extremo o de la línea? Entonces se mueve la línea. */
        double ax, ay, bx, by;
        pm_image_to_view(w->doc->img, &w->view, w->lx0, w->ly0, &ax, &ay);
        pm_image_to_view(w->doc->img, &w->view, w->lx1, w->ly1, &bx, &by);
        double da = hypot(ev->x - ax, ev->y - ay), db = hypot(ev->x - bx, ev->y - by);
        double L2 = (bx - ax) * (bx - ax) + (by - ay) * (by - ay);
        double t = L2 > 0 ? ((ev->x - ax) * (bx - ax) + (ev->y - ay) * (by - ay)) / L2 : 0;
        double dl = (t > 0 && t < 1) ? fabs((bx - ax) * (ay - ev->y) - (ax - ev->x) * (by - ay)) / sqrt(L2) : 1e9;
        if (da < 8 || db < 8 || dl < 5) {
            w->tool = da < 8 ? PM_TOOL_LINE_P0 : db < 8 ? PM_TOOL_LINE_P1 : PM_TOOL_LINE_MOVE;
            w->line_off[0] = w->lx0; w->line_off[1] = w->ly0;
            w->line_off[2] = w->lx1; w->line_off[3] = w->ly1;
            return TRUE;
        }
    }
    if (ev->button == 1 || ev->button == 2) {
        w->drag = ev->button;
        w->drag_moved = ev->button == 2;   /* el botón del medio mueve la imagen */
        w->drag_x = ev->x;
        w->drag_y = ev->y;
        if (ev->button == 2) {
            GdkCursor *c = gdk_cursor_new(GDK_FLEUR);
            gdk_window_set_cursor(wd->window, c);
            gdk_cursor_unref(c);
        }
    }
    return TRUE;
}

static gboolean on_release(GtkWidget *wd, GdkEventButton *ev, PmWin *w)
{
    if (w->tool) {
        int tool = w->tool;
        w->tool = PM_TOOL_NONE;
        update_cursor(w, ev->x, ev->y);
        if (tool == PM_TOOL_MENU) {
            update_cursor(w, w->drag_x, w->drag_y);
            pm_context_menu(w, ev);
        } else if (tool == PM_TOOL_STATS) {
            pm_region_show(w);
            if (fabs(w->sx1 - w->sx0) < 1 || fabs(w->sy1 - w->sy0) < 1) { w->has_srect = 0; pm_region_show(NULL); }
            else pm_log("region", "file=%s x0=%.0f y0=%.0f x1=%.0f y1=%.0f", w->doc->img->path ? w->doc->img->path : "-",
                        floor(fmin(w->sx0, w->sx1)) + 1, floor(fmin(w->sy0, w->sy1)) + 1, ceil(fmax(w->sx0, w->sx1)), ceil(fmax(w->sy0, w->sy1)));
        } else if (tool == PM_TOOL_RECT) {
            gtk_widget_queue_draw(wd);
            pm_surface_show(w, w->rx0_, w->ry0_, w->rx1_, w->ry1_);
        } else if (w->has_line) {
            pm_cut_update(w);
            pm_log("cut", "file=%s x0=%.2f y0=%.2f x1=%.2f y1=%.2f", w->doc->img->path ? w->doc->img->path : "-",
                   w->lx0 + 0.5, w->ly0 + 0.5, w->lx1 + 0.5, w->ly1 + 0.5);
        }
        gtk_widget_queue_draw(wd);
        return TRUE;
    }
    if (w->drag == 1 && !w->drag_moved) {
        if (w->has_srect) {
            /* Un clic borra la región. */
            w->has_srect = 0;
            pm_region_show(NULL);
            gtk_widget_queue_draw(wd);
        } else {
            /* Clic sin arrastrar: fija la medición. */
            update_cursor(w, ev->x, ev->y);
            pm_view_measure_at_cursor(w);
        }
    }
    if (w->drag) {
        GdkCursor *c = gdk_cursor_new(GDK_CROSSHAIR);
        gdk_window_set_cursor(wd->window, c);
        gdk_cursor_unref(c);
    }
    w->drag = 0;
    return TRUE;
}

static gboolean on_scroll(GtkWidget *wd, GdkEventScroll *ev, PmWin *w)
{
    pm_win_activate(w);
    double f = 1.25;
    if (ev->direction == GDK_SCROLL_UP) pm_view_zoom(w, f, ev->x, ev->y);
    else if (ev->direction == GDK_SCROLL_DOWN) pm_view_zoom(w, 1 / f, ev->x, ev->y);
    update_cursor(w, ev->x, ev->y);
    schedule_mirilla(w);
    return TRUE;
}

static void on_realize(GtkWidget *wd, PmWin *w)
{
    GdkCursor *c = gdk_cursor_new(GDK_CROSSHAIR);
    gdk_window_set_cursor(wd->window, c);
    gdk_cursor_unref(c);
}

static void on_size(GtkWidget *wd, GtkAllocation *a, PmWin *w)
{
    w->dirty = 1;
    /* Mientras el usuario no haya tocado el zoom, la imagen sigue
     * ajustada a la ventana (al abrir, en mosaico, en cascada). */
    if (!w->user_zoom) w->fitted = 0;
}

GtkWidget *pm_view_area_new(PmWin *w)
{
    GtkWidget *a = gtk_drawing_area_new();
    gtk_widget_set_size_request(a, 64, 48);
    GTK_WIDGET_SET_FLAGS(a, GTK_CAN_FOCUS);
    gtk_widget_set_double_buffered(a, TRUE);
    gtk_widget_add_events(a, GDK_POINTER_MOTION_MASK | GDK_POINTER_MOTION_HINT_MASK |
                          GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                          GDK_SCROLL_MASK | GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(a, "expose-event", G_CALLBACK(on_expose), w);
    g_signal_connect(a, "motion-notify-event", G_CALLBACK(on_motion), w);
    g_signal_connect(a, "leave-notify-event", G_CALLBACK(on_leave), w);
    g_signal_connect(a, "button-press-event", G_CALLBACK(on_press), w);
    g_signal_connect(a, "button-release-event", G_CALLBACK(on_release), w);
    g_signal_connect(a, "scroll-event", G_CALLBACK(on_scroll), w);
    g_signal_connect(a, "realize", G_CALLBACK(on_realize), w);
    g_signal_connect(a, "size-allocate", G_CALLBACK(on_size), w);
    return a;
}
