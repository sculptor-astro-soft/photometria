/* Photometria — rayos cósmicos: detectar, revisar uno por uno y quitar.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Imagen por imagen (los rayos cósmicos son al azar): se detectan con
 * L.A.Cosmic (core/cosmic.c), se marcan con un círculo en la imagen y se
 * listan; cada uno se mira ampliado con su estadística, se confirma o se
 * descarta, y al final se quitan todos los no descartados. El umbral queda
 * guardado en la configuración para la próxima vez. */
#include "app.h"
#include "../core/cosmic.h"
#include "../core/load.h"
#include "i18n.h"

#include <gdk/gdkkeysyms.h>

#include <math.h>
#include <string.h>

enum { C_N, C_X, C_Y, C_NPIX, C_PEAK, C_SNR, C_STATE, C_COLS };
#define ZHALF 12        /* el zoom muestra 25×25 píxeles */

static struct {
    GtkWidget *win, *tv, *zoom, *stats, *sig, *obj, *img_lbl, *count_lbl, *undo_btn;
    GtkListStore *store;
    PmDoc *doc;            /* la imagen de la detección */
    PmCr *cr;
    int n, *lab, sel;
    PmImage *undo;         /* copia de antes de quitar */
    PmDoc *undo_doc;
    int updating;
} C;

/* ---------- la imagen ---------- */

static void redraw_doc(PmDoc *d)
{
    for (GList *l = A.wins; l; l = l->next) {
        PmWin *w = l->data;
        if (w->doc != d) continue;
        w->dirty = 1;
        pm_win_set_title(w);
        pm_view_redraw(w);
    }
}

void pm_cosmic_draw(PmWin *w, cairo_t *cr)
{
    if (!C.win || !GTK_WIDGET_VISIBLE(C.win) || w->doc != C.doc || !C.n) return;
    double z = w->view.zoom;
    for (int i = 0; i < C.n; i++) {
        const PmCr *r = &C.cr[i];
        double sx, sy;
        pm_image_to_view(w->doc->img, &w->view, r->x, r->y, &sx, &sy);
        if (sx < -30 || sy < -30 || sx > w->bw + 30 || sy > w->bh + 30) continue;
        double ext = 0.5 * hypot(r->x1 - r->x0 + 1, r->y1 - r->y0 + 1);
        double rad = MAX(6, ext * z + 4);
        int selected = i == C.sel;
        if (A.night) cairo_set_source_rgb(cr, r->state == PM_CR_REJECTED ? 0.45 : 1, 0, 0);
        else if (r->state == PM_CR_OK) cairo_set_source_rgb(cr, 0.2, 0.95, 0.3);
        else if (r->state == PM_CR_REJECTED) cairo_set_source_rgb(cr, 0.6, 0.6, 0.6);
        else cairo_set_source_rgb(cr, 1, 0.55, 0.1);
        cairo_set_line_width(cr, selected ? 2.5 : 1.2);
        if (r->state == PM_CR_REJECTED) {
            double dash[] = { 3, 3 };
            cairo_set_dash(cr, dash, 2, 0);
        }
        cairo_new_path(cr);
        cairo_arc(cr, sx, sy, rad, 0, 2 * M_PI);
        cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0);
        if (selected) {
            cairo_move_to(cr, sx + rad + 3, sy - rad);
            char t[16];
            snprintf(t, sizeof t, "%d", i + 1);
            cairo_show_text(cr, t);
        }
    }
}

static void forget_results(void)
{
    g_free(C.cr); C.cr = NULL;
    g_free(C.lab); C.lab = NULL;
    C.n = 0;
    C.sel = -1;
    if (C.store) gtk_list_store_clear(C.store);
}

void pm_cosmic_forget(PmDoc *doc)
{
    if (C.undo_doc == doc) { pm_image_free(C.undo); C.undo = NULL; C.undo_doc = NULL; }
    if (C.doc != doc) return;
    PmDoc *d = C.doc;
    forget_results();
    C.doc = NULL;
    if (C.win) {
        gtk_label_set_text(GTK_LABEL(C.img_lbl), _("La imagen se cerró."));
        gtk_label_set_text(GTK_LABEL(C.count_lbl), "");
        gtk_widget_queue_draw(C.zoom);
        gtk_label_set_text(GTK_LABEL(C.stats), "");
        if (C.undo_btn) gtk_widget_set_sensitive(C.undo_btn, FALSE);
    }
    (void)d;
}

/* ---------- lista ---------- */

static const char *state_text(int s)
{
    return s == PM_CR_OK ? _("confirmado") : s == PM_CR_REJECTED ? _("descartado") : "—";
}

static void update_count(void)
{
    int ok = 0, rej = 0;
    for (int i = 0; i < C.n; i++) { ok += C.cr[i].state == PM_CR_OK; rej += C.cr[i].state == PM_CR_REJECTED; }
    char t[200];
    snprintf(t, sizeof t, _("%d candidatos · %d confirmados · %d descartados · se quitarían %d"), C.n, ok, rej, C.n - rej);
    gtk_label_set_text(GTK_LABEL(C.count_lbl), t);
}

static void fill_list(void)
{
    C.updating++;
    gtk_list_store_clear(C.store);
    for (int i = 0; i < C.n; i++) {
        const PmCr *r = &C.cr[i];
        GtkTreeIter it;
        gtk_list_store_append(C.store, &it);
        char x[24], y[24], pk[24], sn[24];
        snprintf(x, sizeof x, "%.1f", r->x + 0.5);   /* coordenadas FITS */
        snprintf(y, sizeof y, "%.1f", r->y + 0.5);
        snprintf(pk, sizeof pk, "%.0f", r->peak);
        snprintf(sn, sizeof sn, "%.1f", r->snr);
        gtk_list_store_set(C.store, &it, C_N, i + 1, C_X, x, C_Y, y, C_NPIX, r->npix, C_PEAK, pk, C_SNR, sn,
                           C_STATE, state_text(r->state), -1);
    }
    C.updating--;
    update_count();
}

static void set_row_state(int i)
{
    GtkTreeIter it;
    GtkTreePath *p = gtk_tree_path_new_from_indices(i, -1);
    if (gtk_tree_model_get_iter(GTK_TREE_MODEL(C.store), &it, p))
        gtk_list_store_set(C.store, &it, C_STATE, state_text(C.cr[i].state), -1);
    gtk_tree_path_free(p);
    update_count();
}

/* La ventana de la imagen, centrada en el rayo (sin cambiar el zoom, salvo que sea menor que 1). */
static void center_on(int i)
{
    const PmCr *r = &C.cr[i];
    for (GList *l = A.wins; l; l = l->next) {
        PmWin *w = l->data;
        if (w->doc != C.doc) continue;
        if (w->view.zoom < 1) pm_view_set_zoom(w, 1);
        double sx, sy;
        pm_image_to_view(w->doc->img, &w->view, r->x, r->y, &sx, &sy);
        GtkAllocation *a = &w->area->allocation;
        pm_view_pan(w, sx - a->width / 2.0, sy - a->height / 2.0);
    }
}

static void show_stats(void)
{
    if (C.sel < 0 || C.sel >= C.n) { gtk_label_set_text(GTK_LABEL(C.stats), ""); return; }
    const PmCr *r = &C.cr[C.sel];
    /* el píxel máximo y dónde está */
    const PmImage *img = C.doc->img;
    const float *d = pm_plane(img, r->chan);
    const int *L = C.lab + (size_t)img->w * img->h * r->chan;
    int px = r->x0, py = r->y0;
    double best = -1e30;
    for (int y = r->y0; y <= r->y1; y++)
        for (int x = r->x0; x <= r->x1; x++) {
            size_t q = (size_t)y * img->w + x;
            if (L[q] == C.sel + 1 && d[q] > best) { best = d[q]; px = x; py = y; }
        }
    char t[1024];
    int o = snprintf(t, sizeof t,
        _("<b>Rayo %d de %d</b> · %s\n"
          "Píxel máximo: <b>%.0f</b> ADU en (%d, %d)\n"
          "Fondo local: %.1f ± %.1f ADU\n"
          "Sobre el fondo: %.0f ADU = <b>%.1f σ</b>\n"
          "Píxeles: %d (caja de %d×%d)\n"
          "Flujo sobre el fondo: %.0f ADU\n"
          "Nitidez (laplaciano / estructura fina): %.1f"),
        C.sel + 1, C.n, state_text(r->state), r->peak, px + 1, py + 1, r->bg, r->sigma, r->peak - r->bg, r->snr,
        r->npix, r->x1 - r->x0 + 1, r->y1 - r->y0 + 1, r->flux, r->sharp);
    if (img->nchan == 3) {
        static const char *const cn[3] = { "R", "G", "B" };
        snprintf(t + o, sizeof t - (size_t)o, _("\nCanal: %s"), cn[r->chan]);
    }
    gtk_label_set_markup(GTK_LABEL(C.stats), t);
}

static void select_row(int i)
{
    if (i < 0 || i >= C.n) return;
    GtkTreePath *p = gtk_tree_path_new_from_indices(i, -1);
    gtk_tree_view_set_cursor(GTK_TREE_VIEW(C.tv), p, NULL, FALSE);
    gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(C.tv), p, NULL, FALSE, 0, 0);
    gtk_tree_path_free(p);
}

static void on_sel(GtkTreeSelection *sel, gpointer d)
{
    if (C.updating) return;
    GtkTreeModel *m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(sel, &m, &it)) return;
    GtkTreePath *p = gtk_tree_model_get_path(m, &it);
    C.sel = gtk_tree_path_get_indices(p)[0];
    gtk_tree_path_free(p);
    show_stats();
    gtk_widget_queue_draw(C.zoom);
    center_on(C.sel);
    redraw_doc(C.doc);
}

static void mark(int state, int advance)
{
    if (C.sel < 0 || C.sel >= C.n) return;
    C.cr[C.sel].state = state;
    set_row_state(C.sel);
    show_stats();
    redraw_doc(C.doc);
    gtk_widget_queue_draw(C.zoom);
    if (advance && C.sel + 1 < C.n) select_row(C.sel + 1);
}

static void on_ok(GtkButton *b, gpointer d) { mark(PM_CR_OK, 1); }
static void on_reject(GtkButton *b, gpointer d) { mark(PM_CR_REJECTED, 1); }
static void on_prev(GtkButton *b, gpointer d) { if (C.sel > 0) select_row(C.sel - 1); }
static void on_next(GtkButton *b, gpointer d) { if (C.sel + 1 < C.n) select_row(C.sel + 1); }

static void on_all_ok(GtkButton *b, gpointer d)
{
    for (int i = 0; i < C.n; i++) if (C.cr[i].state == PM_CR_PENDING) C.cr[i].state = PM_CR_OK;
    fill_list();
    if (C.sel >= 0) select_row(C.sel);
    redraw_doc(C.doc);
}

/* ---------- zoom ---------- */

static gboolean on_zoom_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer data)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    int W = wd->allocation.width, H = wd->allocation.height;
    if (A.night) cairo_set_source_rgb(cr, 0.05, 0, 0); else cairo_set_source_rgb(cr, 0.15, 0.15, 0.15);
    cairo_paint(cr);
    if (!C.doc || C.sel < 0 || C.sel >= C.n) { cairo_destroy(cr); return TRUE; }
    const PmCr *r = &C.cr[C.sel];
    const PmImage *img = C.doc->img;
    const float *d = pm_plane(img, r->chan);
    const int *L = C.lab + (size_t)img->w * img->h * r->chan;
    int n = 2 * ZHALF + 1;
    double cell = floor(MIN(W, H) / (double)n);
    double ox = (W - cell * n) / 2, oy = (H - cell * n) / 2;
    int cx = (int)floor(r->x), cy = (int)floor(r->y);
    /* estiramiento: del fondo − 3σ a un cuarto del pico (raíz): se ve el ruido del fondo y el rayo queda blanco */
    double lo = r->bg - 3 * r->sigma, hi = r->bg + MAX(12 * r->sigma, 0.25 * (r->peak - r->bg));
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            int x = cx - ZHALF + i, y = cy - ZHALF + j;
            double g = 0;
            if (x >= 0 && y >= 0 && x < img->w && y < img->h) {
                double v = d[(size_t)y * img->w + x];
                g = isnan(v) ? 0 : sqrt(CLAMP((v - lo) / (hi - lo), 0, 1));
            }
            if (A.night) cairo_set_source_rgb(cr, g, 0, 0); else cairo_set_source_rgb(cr, g, g, g);
            /* la imagen va con el y hacia arriba, como en las ventanas */
            cairo_rectangle(cr, ox + i * cell, oy + (n - 1 - j) * cell, cell, cell);
            cairo_fill(cr);
        }
    /* bordes de los píxeles de rayos: el elegido en color, los otros finos */
    cairo_set_line_width(cr, 1.5);
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            int x = cx - ZHALF + i, y = cy - ZHALF + j;
            if (x < 0 || y < 0 || x >= img->w || y >= img->h) continue;
            int l = L[(size_t)y * img->w + x];
            if (!l) continue;
            const PmCr *o = &C.cr[l - 1];
            if (l - 1 == C.sel) {
                if (A.night) cairo_set_source_rgb(cr, 1, 0.3, 0.3);
                else if (o->state == PM_CR_OK) cairo_set_source_rgb(cr, 0.2, 0.95, 0.3);
                else if (o->state == PM_CR_REJECTED) cairo_set_source_rgb(cr, 0.6, 0.6, 0.6);
                else cairo_set_source_rgb(cr, 1, 0.55, 0.1);
                cairo_set_line_width(cr, 2);
            } else {
                cairo_set_source_rgba(cr, 0.4, 0.6, 1, 0.8);
                cairo_set_line_width(cr, 1);
            }
            /* solo el contorno del grupo: los lados que dan a un píxel de otro grupo o a ninguno */
            double X0 = ox + i * cell, Y0 = oy + (n - 1 - j) * cell;
            const int nb[4][2] = { { 0, 1 }, { 0, -1 }, { -1, 0 }, { 1, 0 } };   /* arriba, abajo, izquierda, derecha (en la imagen) */
            for (int e = 0; e < 4; e++) {
                int xx = x + nb[e][0], yy = y + nb[e][1];
                int same = xx >= 0 && yy >= 0 && xx < img->w && yy < img->h && L[(size_t)yy * img->w + xx] == l;
                if (same) continue;
                if (e == 0) { cairo_move_to(cr, X0, Y0); cairo_line_to(cr, X0 + cell, Y0); }
                else if (e == 1) { cairo_move_to(cr, X0, Y0 + cell); cairo_line_to(cr, X0 + cell, Y0 + cell); }
                else if (e == 2) { cairo_move_to(cr, X0, Y0); cairo_line_to(cr, X0, Y0 + cell); }
                else { cairo_move_to(cr, X0 + cell, Y0); cairo_line_to(cr, X0 + cell, Y0 + cell); }
            }
            cairo_stroke(cr);
        }
    cairo_destroy(cr);
    return TRUE;
}

/* ---------- detectar y quitar ---------- */

static void busy(int on)
{
    if (!C.win->window) return;
    GdkCursor *c = on ? gdk_cursor_new(GDK_WATCH) : NULL;
    gdk_window_set_cursor(C.win->window, c);
    if (c) gdk_cursor_unref(c);
    while (gtk_events_pending()) gtk_main_iteration();
}

static void detect(void)
{
    if (!A.active) { gtk_label_set_text(GTK_LABEL(C.img_lbl), _("No hay una imagen activa.")); return; }
    PmDoc *doc = A.active->doc;
    PmDoc *old = C.doc;
    forget_results();
    C.doc = doc;
    if (old && old != doc) redraw_doc(old);
    char t[512];
    snprintf(t, sizeof t, _("Imagen: %s"), pm_image_name(doc->img));
    gtk_label_set_text(GTK_LABEL(C.img_lbl), t);
    PmCrParams p;
    pm_cr_defaults(&p);
    p.sigclip = gtk_range_get_value(GTK_RANGE(C.sig));
    p.objlim = gtk_spin_button_get_value(GTK_SPIN_BUTTON(C.obj));
    PmPhotParams pp;
    pm_phot_params_for(doc->img, &pp);
    p.gain = pp.gain;
    p.rdnoise = pp.rdnoise;
    p.satlevel = pp.saturation;
    /* recordar el ajuste para la próxima */
    A.cfg.cr_sigclip = p.sigclip;
    A.cfg.cr_objlim = p.objlim;
    pm_config_save();
    gtk_label_set_text(GTK_LABEL(C.count_lbl), _("Buscando…"));
    busy(1);
    char msg[256];
    int r = pm_cr_detect(doc->img, &p, &C.cr, &C.n, &C.lab, msg, sizeof msg);
    busy(0);
    if (r) { gtk_label_set_text(GTK_LABEL(C.count_lbl), msg); return; }
    pm_log("cosmic.detect", "file=%s umbral=%.2f objlim=%.1f ganancia=%g n=%d", doc->img->path ? doc->img->path : "-",
           p.sigclip, p.objlim, p.gain, C.n);
    fill_list();
    redraw_doc(doc);
    if (C.n) select_row(0);
    else { show_stats(); gtk_widget_queue_draw(C.zoom); }
}

static void on_detect(GtkButton *b, gpointer d) { detect(); }

static void on_clean(GtkButton *b, gpointer d)
{
    if (!C.doc || !C.n) return;
    int k = 0;
    for (int i = 0; i < C.n; i++) k += C.cr[i].state != PM_CR_REJECTED;
    if (!k) { gtk_label_set_text(GTK_LABEL(C.count_lbl), _("Están todos descartados: no hay nada para quitar.")); return; }
    pm_image_free(C.undo);
    C.undo = pm_image_copy(C.doc->img);
    C.undo_doc = C.doc;
    busy(1);
    int n = pm_cr_clean(C.doc->img, C.lab, C.cr, C.n);
    busy(0);
    char h[200];
    snprintf(h, sizeof h, "Photometria: %d rayos cosmicos quitados (L.A.Cosmic, umbral %.1f sigma, objlim %.1f)", n,
             gtk_range_get_value(GTK_RANGE(C.sig)), gtk_spin_button_get_value(GTK_SPIN_BUTTON(C.obj)));
    pm_header_add_history(C.doc->img->hdr, h);
    long prev = 0;
    pm_header_get_int(C.doc->img->hdr, "CRCLEAN", &prev);
    pm_header_set_int(C.doc->img->hdr, "CRCLEAN", (int)prev + n, "rayos cosmicos quitados");
    pm_stats_image(C.doc->img, C.doc->img->nchan == 3 ? 1 : 0, &C.doc->stats);
    pm_log("cosmic.clean", "file=%s quitados=%d", C.doc->img->path ? C.doc->img->path : "-", n);
    PmDoc *doc = C.doc;
    forget_results();
    C.doc = doc;
    char t[200];
    snprintf(t, sizeof t, _("Se quitaron %d rayos cósmicos. Guardá la imagen para conservar el cambio (o Deshacer)."), n);
    gtk_label_set_text(GTK_LABEL(C.count_lbl), t);
    gtk_label_set_text(GTK_LABEL(C.stats), "");
    gtk_widget_queue_draw(C.zoom);
    gtk_widget_set_sensitive(C.undo_btn, TRUE);
    redraw_doc(doc);
    pm_histo_update();
    pm_mirilla_update(A.active);
}

static void on_undo(GtkButton *b, gpointer d)
{
    if (!C.undo || !C.undo_doc || !g_list_find(A.docs, C.undo_doc)) return;
    PmImage *img = C.undo_doc->img;
    if (C.undo->w != img->w || C.undo->h != img->h || C.undo->nchan != img->nchan) return;
    memcpy(img->data, C.undo->data, sizeof(float) * (size_t)img->w * img->h * img->nchan);
    pm_header_free(img->hdr);
    img->hdr = pm_header_copy(C.undo->hdr);
    pm_stats_image(img, img->nchan == 3 ? 1 : 0, &C.undo_doc->stats);
    pm_image_free(C.undo);
    C.undo = NULL;
    redraw_doc(C.undo_doc);
    C.undo_doc = NULL;
    gtk_widget_set_sensitive(C.undo_btn, FALSE);
    gtk_label_set_text(GTK_LABEL(C.count_lbl), _("Se volvió a la imagen de antes. «Detectar» para revisar otra vez."));
    pm_histo_update();
}

static gboolean on_key(GtkWidget *wd, GdkEventKey *ev, gpointer d)
{
    if (GTK_IS_ENTRY(gtk_window_get_focus(GTK_WINDOW(C.win)))) return FALSE;
    switch (ev->keyval) {
    case GDK_c: case GDK_C: case GDK_Return: case GDK_KP_Enter: mark(PM_CR_OK, 1); return TRUE;
    case GDK_d: case GDK_D: case GDK_Delete: case GDK_BackSpace: mark(PM_CR_REJECTED, 1); return TRUE;
    case GDK_Page_Up: on_prev(NULL, NULL); return TRUE;
    case GDK_Page_Down: on_next(NULL, NULL); return TRUE;
    default: return FALSE;
    }
}

static void on_hide(GtkWidget *w, gpointer d)
{
    if (C.doc) redraw_doc(C.doc);
}

/* ---------- ventana ---------- */

static GtkWidget *button(const char *label, const char *tip, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    if (tip) gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, NULL);
    return b;
}

static void build(void)
{
    memset(&C, 0, sizeof C);
    C.sel = -1;
    C.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(C.win), _("Rayos cósmicos — Sculptor Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(C.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(C.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(C.win), 860, 560);
    g_signal_connect(C.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    g_signal_connect(C.win, "hide", G_CALLBACK(on_hide), NULL);
    g_signal_connect(C.win, "key-press-event", G_CALLBACK(on_key), NULL);

    GtkWidget *outer = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(outer), 6);
    gtk_container_add(GTK_CONTAINER(C.win), outer);

    /* arriba: imagen, umbral y detectar */
    C.img_lbl = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(C.img_lbl), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(C.img_lbl), PANGO_ELLIPSIZE_MIDDLE);
    gtk_box_pack_start(GTK_BOX(outer), C.img_lbl, FALSE, FALSE, 0);
    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Umbral (σ)")), FALSE, FALSE, 0);
    C.sig = gtk_hscale_new_with_range(2, 15, 0.1);
    gtk_scale_set_digits(GTK_SCALE(C.sig), 1);
    gtk_range_set_value(GTK_RANGE(C.sig), A.cfg.cr_sigclip > 0 ? A.cfg.cr_sigclip : 4.5);
    gtk_widget_set_size_request(C.sig, 220, -1);
    gtk_widget_set_tooltip_text(C.sig, _("Cuánto tiene que sobresalir el borde (el laplaciano) sobre el ruido esperado para ser un "
                                       "rayo cósmico. Más bajo encuentra rayos más débiles (y más falsos); más alto, solo los "
                                       "evidentes. Se recuerda para la próxima vez"));
    gtk_box_pack_start(GTK_BOX(hb), C.sig, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Rechazo de estrellas")), FALSE, FALSE, 0);
    C.obj = gtk_spin_button_new_with_range(1, 30, 0.5);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(C.obj), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(C.obj), A.cfg.cr_objlim > 0 ? A.cfg.cr_objlim : 5);
    gtk_widget_set_tooltip_text(C.obj, _("Cuánto más abrupto que una estrella tiene que ser (laplaciano / estructura fina). "
                                       "Subilo si marca centros de estrellas chicas; bajalo si se le escapan rayos sobre "
                                       "estrellas o nebulosas. Se recuerda para la próxima vez"));
    gtk_box_pack_start(GTK_BOX(hb), C.obj, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), button(_("Detectar"), _("Buscar en la imagen activa con estos valores"), G_CALLBACK(on_detect)),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(outer), hb, FALSE, FALSE, 0);

    GtkWidget *hp = gtk_hpaned_new();
    gtk_box_pack_start(GTK_BOX(outer), hp, TRUE, TRUE, 0);

    /* izquierda: la lista */
    C.store = gtk_list_store_new(C_COLS, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING,
                                 G_TYPE_STRING);
    C.tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(C.store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(C.tv), TRUE);
    const char *h[C_COLS] = { "#", "x", "y", _("Píxeles"), _("Pico (ADU)"), _("σ"), _("Estado") };
    for (int c = 0; c < C_COLS; c++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (c != C_STATE) g_object_set(r, "xalign", 1.0, NULL);
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(h[c], r, "text", c, NULL);
        gtk_tree_view_column_set_resizable(col, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(C.tv), col);
    }
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(C.tv)), "changed", G_CALLBACK(on_sel), NULL);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), C.tv);
    gtk_widget_set_size_request(sw, 380, -1);
    gtk_paned_pack1(GTK_PANED(hp), sw, TRUE, FALSE);

    /* derecha: zoom, estadística y botones */
    GtkWidget *rv = gtk_vbox_new(FALSE, 4);
    C.zoom = gtk_drawing_area_new();
    gtk_widget_set_size_request(C.zoom, 275, 275);
    g_signal_connect(C.zoom, "expose-event", G_CALLBACK(on_zoom_expose), NULL);
    gtk_box_pack_start(GTK_BOX(rv), C.zoom, FALSE, FALSE, 0);
    C.stats = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(C.stats), 0, 0);
    gtk_label_set_selectable(GTK_LABEL(C.stats), TRUE);
    gtk_box_pack_start(GTK_BOX(rv), C.stats, FALSE, FALSE, 0);
    GtkWidget *nav = gtk_hbox_new(TRUE, 3);
    gtk_box_pack_start(GTK_BOX(nav), button(_("◀ Anterior"), _("Re Pág"), G_CALLBACK(on_prev)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(nav), button(_("Siguiente ▶"), _("Av Pág"), G_CALLBACK(on_next)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(rv), nav, FALSE, FALSE, 0);
    GtkWidget *mk = gtk_hbox_new(TRUE, 3);
    gtk_box_pack_start(GTK_BOX(mk), button(_("Confirmar (C)"), _("Es un rayo cósmico: se quita (C o Enter, y pasa al siguiente)"),
                                           G_CALLBACK(on_ok)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(mk), button(_("Descartar (D)"), _("No es un rayo cósmico (una estrella, un detalle real): no se toca "
                                                                 "(D o Supr, y pasa al siguiente)"), G_CALLBACK(on_reject)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(rv), mk, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rv), button(_("Confirmar los que faltan"), _("Los que no se revisaron pasan a confirmados"),
                                           G_CALLBACK(on_all_ok)), FALSE, FALSE, 0);
    GtkWidget *cl = button(_("Quitar los rayos cósmicos"), _("Reemplaza los píxeles de todos los no descartados (y uno alrededor) por "
                                                             "la mediana de los vecinos. Se puede deshacer hasta detectar en otra imagen"),
                           G_CALLBACK(on_clean));
    gtk_box_pack_start(GTK_BOX(rv), cl, FALSE, FALSE, 4);
    C.undo_btn = button(_("Deshacer"), _("Volver a la imagen de antes de quitar"), G_CALLBACK(on_undo));
    gtk_widget_set_sensitive(C.undo_btn, FALSE);
    gtk_box_pack_start(GTK_BOX(rv), C.undo_btn, FALSE, FALSE, 0);
    gtk_paned_pack2(GTK_PANED(hp), rv, FALSE, FALSE);

    C.count_lbl = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(C.count_lbl), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(outer), C.count_lbl, FALSE, FALSE, 0);
    GtkWidget *bb = gtk_hbox_new(FALSE, 4);
    GtkWidget *hint = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(hint), _("<small>L.A.Cosmic (van Dokkum 2001). Imagen por imagen: los rayos cósmicos caen al azar. "
                                           "Naranja: sin revisar · verde: confirmado · gris: descartado.</small>"));
    gtk_misc_set_alignment(GTK_MISC(hint), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(bb), hint, TRUE, TRUE, 0);
    GtkWidget *close = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_widget_hide), C.win);
    gtk_box_pack_end(GTK_BOX(bb), close, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(outer), bb, FALSE, FALSE, 0);
    gtk_widget_show_all(outer);
}

void pm_cosmic_window(void)
{
    if (!C.win) build();
    gtk_widget_show(C.win);
    gtk_window_present(GTK_WINDOW(C.win));
    /* Si la activa no es la de la detección, se detecta en ella. */
    if (A.active && A.active->doc != C.doc) detect();
    else if (!A.active) gtk_label_set_text(GTK_LABEL(C.img_lbl), _("Abrí una imagen y volvé a «Detectar»."));
    else redraw_doc(C.doc);
}
