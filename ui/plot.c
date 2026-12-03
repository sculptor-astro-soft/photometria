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
    const double L = 62, R = 12, T = 10, B = 38;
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

    cairo_save(cr);
    cairo_rectangle(cr, L, T, pw, ph);
    cairo_clip(cr);
    int legend = 0;
    for (int k = 0; k < PM_PLOT_SERIES; k++) {
        PmPlotSeries *s = &p->s[k];
        if (!s->n) continue;
        if (night) cairo_set_source_rgb(cr, 0.5 + 0.5 * s->r, 0, 0);
        else cairo_set_source_rgb(cr, s->r, s->g, s->b);
        if (s->style == PM_PLOT_POINTS) {
            for (int i = 0; i < s->n; i++) {
                if (!isfinite(s->y[i])) continue;
                cairo_rectangle(cr, SX(s->x[i]) - 1.5, SY(s->y[i]) - 1.5, 3, 3);
            }
            cairo_fill(cr);
        } else {
            cairo_set_line_width(cr, 1.4);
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
        if (s->label[0]) {
            double ly = T + 14 + 14 * legend++;
            cairo_rectangle(cr, L + pw - 150, ly - 6, 12, 3);
            cairo_fill(cr);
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

static gboolean on_press(GtkWidget *wd, GdkEventButton *ev, PmPlot *p)
{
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
    p->area = gtk_drawing_area_new();
    gtk_widget_set_size_request(p->area, w, h);
    g_signal_connect(p->area, "expose-event", G_CALLBACK(on_expose), p);
    gtk_widget_add_events(p->area, GDK_BUTTON_PRESS_MASK);
    g_signal_connect(p->area, "button-press-event", G_CALLBACK(on_press), p);
    return p;
}

void pm_plot_clear(PmPlot *p)
{
    for (int k = 0; k < PM_PLOT_SERIES; k++) {
        g_free(p->s[k].x);
        g_free(p->s[k].y);
        memset(&p->s[k], 0, sizeof p->s[k]);
    }
}

void pm_plot_set(PmPlot *p, int i, const double *x, const double *y, int n, PmPlotStyle st,
                 double r, double g, double b, const char *label)
{
    if (i < 0 || i >= PM_PLOT_SERIES) return;
    PmPlotSeries *s = &p->s[i];
    g_free(s->x);
    g_free(s->y);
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

int pm_plot_save_png(PmPlot *p, const char *path, int w, int h)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
    cairo_t *cr = cairo_create(s);
    draw(p, cr, w, h, 0, NULL);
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
        fprintf(f, "# %s\n%s,%s\n", s->label[0] ? s->label : "serie", p->xlabel, p->ylabel);
        for (int i = 0; i < s->n; i++) fprintf(f, "%.6f,%.6f\n", s->x[i], s->y[i]);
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
