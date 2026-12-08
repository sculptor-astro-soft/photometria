/* Photometria — histograma de la ventana activa.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Ajusta solo la vista. Manijas de negro y blanco arrastrables, zoom con la
 * rueda sobre el gráfico, paneo con el botón del medio y doble clic para
 * volver a ver todo el rango. "Aplicar a todas" copia el ajuste al resto de
 * las ventanas, en ADU (absoluto) o en unidades de fondo y σ (relativo). */
#include "app.h"
#include "../core/load.h"
#include "i18n.h"

#include <math.h>
#include <string.h>

#define NB_MAX 1024

static struct {
    GtkWidget *area, *preset, *transfer, *black, *white, *gamma, *cmap, *invert;
    GtkWidget *logy, *all, *rel;
    double lo, hi;              /* rango que se ve en el gráfico */
    unsigned bins[3][NB_MAX];
    int nb, nchan, bins_ok;
    PmWin *for_win;
    int updating;
    int dragging;               /* 1 negro, 2 blanco, 3 paneo */
    double drag_x, drag_lo, drag_hi;
} H;

static double x_to_val(double x)
{
    int w = H.area->allocation.width;
    return H.lo + (H.hi - H.lo) * x / (w > 1 ? w - 1 : 1);
}

static double val_to_x(double v)
{
    int w = H.area->allocation.width;
    return (v - H.lo) / (H.hi - H.lo) * (w > 1 ? w - 1 : 1);
}

static void compute_bins(void)
{
    PmWin *w = A.active;
    H.bins_ok = 0;
    if (!w) return;
    int width = H.area->allocation.width;
    H.nb = CLAMP(width, 16, NB_MAX);
    H.nchan = w->doc->img->nchan;
    for (int c = 0; c < H.nchan; c++)
        pm_histogram(w->doc->img, c, H.lo, H.hi, H.bins[c], H.nb);
    H.bins_ok = 1;
}

/* Rango completo de los datos (doble clic en el gráfico). */
static void set_full_range(PmWin *w)
{
    PmStats *s = &w->doc->stats;
    double lo = s->min, hi = s->max;
    if (w->doc->img->nchan == 3) {
        for (int c = 0; c < 3; c++) {
            PmStats st;
            if (pm_stats_image(w->doc->img, c, &st) == 0) {
                lo = MIN(lo, st.min);
                hi = MAX(hi, st.max);
            }
        }
    }
    lo = MIN(lo, w->disp.black);
    hi = MAX(hi, w->disp.white);
    if (!(hi > lo)) hi = lo + 1;
    H.lo = lo;
    H.hi = hi;
    H.bins_ok = 0;
}

/* Rango de trabajo: alrededor de negro y blanco, para que el fondo del
 * cielo no quede aplastado contra el borde por una estrella saturada. */
static void set_work_range(PmWin *w)
{
    double b = w->disp.black, wh = w->disp.white, span = wh - b;
    set_full_range(w);
    if (!(span > 0)) return;
    double lo = MAX(b - 0.6 * span, H.lo), hi = MIN(wh + 1.2 * span, H.hi);
    if (!(hi > lo)) { set_full_range(w); return; }
    H.lo = MIN(lo, b);
    H.hi = MAX(hi, wh);
    H.bins_ok = 0;
}

static gboolean on_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    int W = wd->allocation.width, Hh = wd->allocation.height;
    GtkStyle *st = gtk_widget_get_style(wd);
    gdk_cairo_set_source_color(cr, &st->base[GTK_STATE_NORMAL]);
    cairo_paint(cr);

    PmWin *w = A.active;
    if (!w) {
        gdk_cairo_set_source_color(cr, &st->text[GTK_STATE_INSENSITIVE]);
        cairo_move_to(cr, 8, Hh / 2.0);
        cairo_show_text(cr, _("Sin imagen"));
        cairo_destroy(cr);
        return TRUE;
    }
    if (!H.bins_ok || H.nb != CLAMP(W, 16, NB_MAX)) compute_bins();

    int logy = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(H.logy));
    double mx = 1;
    for (int c = 0; c < H.nchan; c++)
        for (int i = 0; i < H.nb; i++) {
            double v = logy ? log10(1 + H.bins[c][i]) : H.bins[c][i];
            if (v > mx) mx = v;
        }

    /* Zona entre negro y blanco, sombreada. */
    double xb = val_to_x(w->disp.black), xw = val_to_x(w->disp.white);
    cairo_set_source_rgba(cr, A.night ? 0.3 : 0.5, A.night ? 0 : 0.6, A.night ? 0 : 0.8, 0.15);
    cairo_rectangle(cr, xb, 0, xw - xb, Hh);
    cairo_fill(cr);

    static const double col[3][3] = { { 0.85, 0.15, 0.15 }, { 0.1, 0.65, 0.1 }, { 0.2, 0.3, 0.95 } };
    for (int c = 0; c < H.nchan; c++) {
        if (A.night) cairo_set_source_rgba(cr, 0.8, 0, 0, H.nchan == 3 ? 0.6 : 0.9);
        else if (H.nchan == 3) cairo_set_source_rgba(cr, col[c][0], col[c][1], col[c][2], 0.55);
        else gdk_cairo_set_source_color(cr, &st->text[GTK_STATE_NORMAL]);
        cairo_move_to(cr, 0, Hh);
        for (int i = 0; i < H.nb; i++) {
            double v = logy ? log10(1 + H.bins[c][i]) : H.bins[c][i];
            double x = (double)i * W / H.nb;
            double y = Hh - 2 - (Hh - 6) * v / mx;
            cairo_line_to(cr, x, y);
            cairo_line_to(cr, x + (double)W / H.nb, y);
        }
        cairo_line_to(cr, W, Hh);
        cairo_close_path(cr);
        if (H.nchan == 3) cairo_fill(cr); else cairo_fill(cr);
    }

    /* Curva de transferencia. */
    cairo_set_line_width(cr, 1);
    cairo_set_source_rgba(cr, A.night ? 0.6 : 0.9, A.night ? 0 : 0.5, 0, 0.9);
    for (int x = 0; x < W; x++) {
        float v = (float)x_to_val(x);
        double y = Hh - 1 - (Hh - 2) * pm_lut_apply(&w->lut, v) / 255.0;
        if (x == 0) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);

    /* Barra de color: cómo se ve cada valor (útil con falso color). */
    if (!A.night)
        for (int x = 0; x < W; x++) {
            unsigned char v = pm_lut_apply(&w->lut, (float)x_to_val(x));
            if (w->lut.cmap && w->doc->img->nchan == 1)
                cairo_set_source_rgb(cr, w->lut.rgb[v][0] / 255.0, w->lut.rgb[v][1] / 255.0, w->lut.rgb[v][2] / 255.0);
            else cairo_set_source_rgb(cr, v / 255.0, v / 255.0, v / 255.0);
            cairo_rectangle(cr, x, Hh - 4, 1, 4);
            cairo_fill(cr);
        }

    /* Manijas. */
    double xs[2] = { xb, xw };
    for (int k = 0; k < 2; k++) {
        if (A.night) cairo_set_source_rgb(cr, 1, 0, 0);
        else cairo_set_source_rgb(cr, k ? 0.9 : 0.1, k ? 0.9 : 0.1, k ? 0.9 : 0.1);
        cairo_set_line_width(cr, 2);
        cairo_move_to(cr, xs[k] + 0.5, 0);
        cairo_line_to(cr, xs[k] + 0.5, Hh);
        cairo_stroke(cr);
        cairo_move_to(cr, xs[k] - 5, Hh);
        cairo_line_to(cr, xs[k] + 5, Hh);
        cairo_line_to(cr, xs[k], Hh - 8);
        cairo_close_path(cr);
        cairo_fill_preserve(cr);
        cairo_set_source_rgb(cr, 0.4, 0.4, 0.4);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
    }

    /* Rango visible en el gráfico. */
    char t[64];
    gdk_cairo_set_source_color(cr, &st->text[GTK_STATE_NORMAL]);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 9);
    snprintf(t, sizeof t, "%.6g", H.lo);
    cairo_move_to(cr, 2, 10);
    cairo_show_text(cr, t);
    snprintf(t, sizeof t, "%.6g", H.hi);
    cairo_text_extents_t te;
    cairo_text_extents(cr, t, &te);
    cairo_move_to(cr, W - te.x_advance - 2, 10);
    cairo_show_text(cr, t);
    cairo_destroy(cr);
    return TRUE;
}

static void win_changed(PmWin *w)
{
    pm_win_lut(w);
    pm_view_redraw(w);
    pm_histo_refresh_values();
    gtk_widget_queue_draw(H.area);
    pm_histo_spread(w);
    pm_mirilla_update(w);
}

static gboolean on_press(GtkWidget *wd, GdkEventButton *ev, gpointer d)
{
    PmWin *w = A.active;
    if (!w) return TRUE;
    if (ev->type == GDK_2BUTTON_PRESS) {
        set_full_range(w);
        gtk_widget_queue_draw(wd);
        return TRUE;
    }
    if (ev->button == 1) {
        double xb = val_to_x(w->disp.black), xw = val_to_x(w->disp.white);
        double db = fabs(ev->x - xb), dw = fabs(ev->x - xw);
        H.dragging = db <= dw ? 1 : 2;
        double v = x_to_val(ev->x);
        if (H.dragging == 1) w->disp.black = MIN(v, w->disp.white - 1e-9 * fabs(w->disp.white) - 1e-12);
        else w->disp.white = MAX(v, w->disp.black + 1e-9 * fabs(w->disp.black) + 1e-12);
        win_changed(w);
    } else if (ev->button == 2) {
        H.dragging = 3;
        H.drag_x = ev->x;
        H.drag_lo = H.lo;
        H.drag_hi = H.hi;
    }
    return TRUE;
}

static gboolean on_motion(GtkWidget *wd, GdkEventMotion *ev, gpointer d)
{
    PmWin *w = A.active;
    if (!w || !H.dragging) { gdk_event_request_motions(ev); return TRUE; }
    double v = x_to_val(ev->x);
    if (H.dragging == 1 && v < w->disp.white) { w->disp.black = v; win_changed(w); }
    else if (H.dragging == 2 && v > w->disp.black) { w->disp.white = v; win_changed(w); }
    else if (H.dragging == 3) {
        double span = H.drag_hi - H.drag_lo;
        double dv = (ev->x - H.drag_x) / MAX(1, wd->allocation.width) * span;
        H.lo = H.drag_lo - dv;
        H.hi = H.drag_hi - dv;
        H.bins_ok = 0;
        gtk_widget_queue_draw(wd);
    }
    gdk_event_request_motions(ev);
    return TRUE;
}

static gboolean on_release(GtkWidget *wd, GdkEventButton *ev, gpointer d)
{
    if (H.dragging == 1 || H.dragging == 2) {
        PmWin *w = A.active;
        if (w) pm_log("display", "file=%s black=%.6g white=%.6g", w->doc->img->path ? w->doc->img->path : "-",
                      w->disp.black, w->disp.white);
    }
    H.dragging = 0;
    return TRUE;
}

static gboolean on_scroll(GtkWidget *wd, GdkEventScroll *ev, gpointer d)
{
    if (!A.active) return TRUE;
    double c = x_to_val(ev->x);
    double f = ev->direction == GDK_SCROLL_UP ? 1 / 1.4 : (ev->direction == GDK_SCROLL_DOWN ? 1.4 : 1);
    double lo = c - (c - H.lo) * f, hi = c + (H.hi - c) * f;
    if (hi - lo > 1e-9 * (fabs(lo) + fabs(hi)) + 1e-12) { H.lo = lo; H.hi = hi; }
    H.bins_ok = 0;
    gtk_widget_queue_draw(wd);
    return TRUE;
}

static void on_size(GtkWidget *wd, GtkAllocation *a, gpointer d) { H.bins_ok = 0; }

static void on_spin(GtkSpinButton *s, gpointer d)
{
    PmWin *w = A.active;
    if (H.updating || !w) return;
    double b = gtk_spin_button_get_value(GTK_SPIN_BUTTON(H.black));
    double wh = gtk_spin_button_get_value(GTK_SPIN_BUTTON(H.white));
    if (wh <= b) return;
    w->disp.black = b;
    w->disp.white = wh;
    w->disp.gamma = gtk_spin_button_get_value(GTK_SPIN_BUTTON(H.gamma));
    if (b < H.lo || wh > H.hi) set_full_range(w);
    win_changed(w);
}

static void on_transfer(GtkComboBox *c, gpointer d)
{
    PmWin *w = A.active;
    if (H.updating || !w) return;
    int t = gtk_combo_box_get_active(c);
    if (t < 0) return;
    w->disp.transfer = (PmTransfer)t;
    win_changed(w);
}

static void on_cmap(GtkWidget *c, gpointer d)
{
    PmWin *w = A.active;
    if (H.updating || !w) return;
    int k = gtk_combo_box_get_active(GTK_COMBO_BOX(H.cmap));
    if (k < 0) return;
    w->disp.cmap = k;
    w->disp.invert = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(H.invert));
    pm_log("display", "file=%s colormap=%s invert=%d", w->doc->img->path ? w->doc->img->path : "-",
           pm_cmap_name((PmColormap)k), w->disp.invert);
    win_changed(w);
}

/* Desde el menú Ver → Falso color. */
void pm_histo_set_cmap(int k)
{
    if (!A.active || k < 0 || k >= PM_CMAP_COUNT) return;
    gtk_combo_box_set_active(GTK_COMBO_BOX(H.cmap), k);
}

void pm_histo_apply_preset(int p)
{
    PmWin *w = A.active;
    if (!w || p < 0 || p >= PM_PRESET_COUNT) return;
    pm_win_auto_stretch(w, (PmPreset)p);
    set_work_range(w);
    pm_log("display", "file=%s preset=%s black=%.6g white=%.6g", w->doc->img->path ? w->doc->img->path : "-",
           pm_preset_name((PmPreset)p), w->disp.black, w->disp.white);
    win_changed(w);
}

static void on_preset(GtkComboBox *c, gpointer d)
{
    if (H.updating) return;
    int p = gtk_combo_box_get_active(c);
    pm_histo_apply_preset(p);
}

static void on_logy(GtkToggleButton *b, gpointer d) { gtk_widget_queue_draw(H.area); }

static void on_all(GtkToggleButton *b, gpointer d)
{
    A.apply_all = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(H.all));
    A.apply_relative = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(H.rel));
    gtk_widget_set_sensitive(H.rel, A.apply_all);
    if (A.apply_all && A.active) pm_histo_spread(A.active);
}

void pm_histo_spread(PmWin *src)
{
    if (!A.apply_all || !src) return;
    PmStats *ss = &src->doc->stats;
    double s_sig = ss->bg_sigma > 0 ? ss->bg_sigma : 1;
    double rb = (src->disp.black - ss->bg) / s_sig, rw = (src->disp.white - ss->bg) / s_sig;
    for (GList *l = A.wins; l; l = l->next) {
        PmWin *w = l->data;
        if (w == src) continue;
        if (A.apply_relative) {
            PmStats *s = &w->doc->stats;
            double sig = s->bg_sigma > 0 ? s->bg_sigma : 1;
            w->disp.black = s->bg + rb * sig;
            w->disp.white = s->bg + rw * sig;
        } else {
            w->disp.black = src->disp.black;
            w->disp.white = src->disp.white;
        }
        w->disp.gamma = src->disp.gamma;
        w->disp.transfer = src->disp.transfer;
        w->disp.invert = src->disp.invert;
        w->disp.cmap = src->disp.cmap;
        pm_win_lut(w);
        pm_view_redraw(w);
    }
}

void pm_histo_refresh_values(void)
{
    PmWin *w = A.active;
    H.updating = 1;
    gboolean on = w != NULL;
    gtk_widget_set_sensitive(H.black, on);
    gtk_widget_set_sensitive(H.white, on);
    gtk_widget_set_sensitive(H.gamma, on);
    gtk_widget_set_sensitive(H.transfer, on);
    gtk_widget_set_sensitive(H.preset, on);
    gtk_widget_set_sensitive(H.cmap, on && w->doc->img->nchan == 1);
    gtk_widget_set_sensitive(H.invert, on);
    if (w) {
        double span = fabs(H.hi - H.lo) + fabs(w->disp.white) + 1;
        int digits = span > 1000 ? 1 : span > 10 ? 2 : span > 0.1 ? 4 : 6;
        double big = 1e30;
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(H.black), (guint)digits);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(H.white), (guint)digits);
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(H.black), -big, big);
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(H.white), -big, big);
        double step = (H.hi - H.lo) / 200;
        if (!(step > 0)) step = 1;
        gtk_spin_button_set_increments(GTK_SPIN_BUTTON(H.black), step, step * 10);
        gtk_spin_button_set_increments(GTK_SPIN_BUTTON(H.white), step, step * 10);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(H.black), w->disp.black);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(H.white), w->disp.white);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(H.gamma), w->disp.gamma);
        gtk_combo_box_set_active(GTK_COMBO_BOX(H.transfer), w->disp.transfer);
        gtk_combo_box_set_active(GTK_COMBO_BOX(H.cmap), w->disp.cmap);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(H.invert), w->disp.invert);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(H.preset), -1);
    H.updating = 0;
}

void pm_histo_reset(void)
{
    H.for_win = NULL;
    pm_histo_update();
}

void pm_histo_update(void)
{
    PmWin *w = A.active;
    if (w != H.for_win) {
        H.for_win = w;
        if (w) set_work_range(w);
    }
    H.bins_ok = 0;
    pm_histo_refresh_values();
    gtk_widget_queue_draw(H.area);
}

static GtkWidget *spin(double lo, double hi, double step, int digits, const char *tip)
{
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), (guint)digits);
    gtk_entry_set_width_chars(GTK_ENTRY(s), 6);
    gtk_widget_set_tooltip_text(s, tip);
    g_signal_connect(s, "value-changed", G_CALLBACK(on_spin), NULL);
    return s;
}

GtkWidget *pm_histo_new(void)
{
    memset(&H, 0, sizeof H);
    H.lo = 0; H.hi = 1;
    GtkWidget *vb = gtk_vbox_new(FALSE, 3);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);

    H.area = gtk_drawing_area_new();
    gtk_widget_set_size_request(H.area, 180, 64);
    gtk_widget_set_tooltip_text(H.area,
        _("Arrastrar: mover negro o blanco · Rueda: zoom en el histograma · "
        "Botón del medio: correr · Doble clic: todo el rango"));
    gtk_widget_add_events(H.area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                          GDK_POINTER_MOTION_MASK | GDK_POINTER_MOTION_HINT_MASK | GDK_SCROLL_MASK);
    g_signal_connect(H.area, "expose-event", G_CALLBACK(on_expose), NULL);
    g_signal_connect(H.area, "button-press-event", G_CALLBACK(on_press), NULL);
    g_signal_connect(H.area, "button-release-event", G_CALLBACK(on_release), NULL);
    g_signal_connect(H.area, "motion-notify-event", G_CALLBACK(on_motion), NULL);
    g_signal_connect(H.area, "scroll-event", G_CALLBACK(on_scroll), NULL);
    g_signal_connect(H.area, "size-allocate", G_CALLBACK(on_size), NULL);
    GtkWidget *fr = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(fr), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(fr), H.area);
    gtk_box_pack_start(GTK_BOX(vb), fr, TRUE, TRUE, 0);

    GtkWidget *t = gtk_table_new(4, 4, FALSE);
    gtk_table_set_col_spacings(GTK_TABLE(t), 4);
    gtk_table_set_row_spacings(GTK_TABLE(t), 2);

    H.preset = gtk_combo_box_new_text();
    for (int p = 0; p < PM_PRESET_COUNT; p++) gtk_combo_box_append_text(GTK_COMBO_BOX(H.preset), _(pm_preset_name((PmPreset)p)));
    gtk_widget_set_tooltip_text(H.preset, _("Ajustes rápidos (H = Auto)"));
    g_signal_connect(H.preset, "changed", G_CALLBACK(on_preset), NULL);
    H.transfer = gtk_combo_box_new_text();
    for (int k = 0; k < PM_TF_COUNT; k++) gtk_combo_box_append_text(GTK_COMBO_BOX(H.transfer), _(pm_transfer_name((PmTransfer)k)));
    gtk_widget_set_tooltip_text(H.transfer, _("Función de transferencia"));
    g_signal_connect(H.transfer, "changed", G_CALLBACK(on_transfer), NULL);

    H.black = spin(-1e30, 1e30, 1, 1, _("Punto negro (ADU)"));
    H.white = spin(-1e30, 1e30, 1, 1, _("Punto blanco (ADU)"));
    H.gamma = spin(0.1, 5, 0.05, 2, _("Medios tonos (gamma)"));

    GtkWidget *l;
    l = gtk_label_new(_("Preset")); gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, 0, 1, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), H.preset, 1, 2, 0, 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    l = gtk_label_new(_("Curva")); gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 2, 3, 0, 1, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), H.transfer, 3, 4, 0, 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    l = gtk_label_new(_("Negro")); gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, 1, 2, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), H.black, 1, 2, 1, 2, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    l = gtk_label_new(_("Blanco")); gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 2, 3, 1, 2, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), H.white, 3, 4, 1, 2, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    l = gtk_label_new(_("Gamma")); gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, 2, 3, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), H.gamma, 1, 2, 2, 3, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    H.logy = gtk_check_button_new_with_label(_("Escala log"));
    gtk_widget_set_tooltip_text(H.logy, _("Eje vertical logarítmico"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(H.logy), TRUE);
    g_signal_connect(H.logy, "toggled", G_CALLBACK(on_logy), NULL);
    gtk_table_attach(GTK_TABLE(t), H.logy, 2, 4, 2, 3, GTK_FILL, 0, 0, 0);
    H.cmap = gtk_combo_box_new_text();
    for (int k = 0; k < PM_CMAP_COUNT; k++) gtk_combo_box_append_text(GTK_COMBO_BOX(H.cmap), _(pm_cmap_name((PmColormap)k)));
    gtk_widget_set_tooltip_text(H.cmap, _("Falso color: cada nivel de brillo con un color (solo imágenes de un canal; no toca los datos)"));
    g_signal_connect(H.cmap, "changed", G_CALLBACK(on_cmap), NULL);
    H.invert = gtk_check_button_new_with_label(_("Invertir"));
    gtk_widget_set_tooltip_text(H.invert, _("Negativo: estrellas oscuras sobre fondo claro"));
    g_signal_connect(H.invert, "toggled", G_CALLBACK(on_cmap), NULL);
    l = gtk_label_new(_("Color")); gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, 3, 4, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), H.cmap, 1, 2, 3, 4, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), H.invert, 2, 4, 3, 4, GTK_FILL, 0, 0, 0);
    gtk_box_pack_start(GTK_BOX(vb), t, FALSE, FALSE, 0);

    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    H.all = gtk_check_button_new_with_label(_("Aplicar a todas"));
    gtk_widget_set_tooltip_text(H.all, _("El mismo ajuste en todas las ventanas (A)"));
    H.rel = gtk_check_button_new_with_label(_("Relativo"));
    gtk_widget_set_tooltip_text(H.rel, _("Copiar el ajuste en unidades de fondo y σ de cada imagen, "
                                "así todas se ven igual aunque cambie el cielo (recomendado para blink)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(H.rel), TRUE);
    gtk_widget_set_sensitive(H.rel, FALSE);
    g_signal_connect(H.all, "toggled", G_CALLBACK(on_all), NULL);
    g_signal_connect(H.rel, "toggled", G_CALLBACK(on_all), NULL);
    gtk_box_pack_start(GTK_BOX(hb), H.all, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), H.rel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);
    A.apply_relative = 1;
    /* Controles en letra chica y angostos, para que el panel derecho no ocupe tanto. */
    {
        PangoFontDescription *f = pango_font_description_from_string("Sans 8");
        GList *ch = gtk_container_get_children(GTK_CONTAINER(t));
        for (GList *l = ch; l; l = l->next) {
            GtkWidget *wd = l->data;
            gtk_widget_modify_font(wd, f);
            if (GTK_IS_BIN(wd) && gtk_bin_get_child(GTK_BIN(wd))) gtk_widget_modify_font(gtk_bin_get_child(GTK_BIN(wd)), f);
        }
        g_list_free(ch);
        GtkWidget *cks[] = { H.all, H.rel };
        for (int i = 0; i < 2; i++) gtk_widget_modify_font(gtk_bin_get_child(GTK_BIN(cks[i])), f);
        pango_font_description_free(f);
        gtk_table_set_col_spacings(GTK_TABLE(t), 3);
        gtk_widget_set_size_request(H.black, 60, -1);
        gtk_widget_set_size_request(H.white, 60, -1);
        gtk_widget_set_size_request(H.gamma, 60, -1);
        gtk_widget_set_size_request(H.preset, 60, -1);
        gtk_widget_set_size_request(H.transfer, 60, -1);
        gtk_widget_set_size_request(H.cmap, 60, -1);
    }

    pm_histo_refresh_values();
    return vb;
}

/* Para el atajo A desde el teclado. */
void pm_histo_toggle_all(void);
void pm_histo_toggle_all(void)
{
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(H.all), !A.apply_all);
}
