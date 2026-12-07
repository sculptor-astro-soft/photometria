/* Photometria — ventanas internas sobre la mesa (MDI hecho a mano).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * GTK2 no trae ventanas internas, así que cada imagen es un GtkEventBox con
 * ventana propia, puesto en un GtkLayout. La barra de título se arrastra
 * para mover, la esquina para cambiar el tamaño, doble clic en el título la
 * enrolla (como Window Maker). La ventana activa es la última de A.wins. */
#include "app.h"
#include "../core/load.h"
#include "i18n.h"

#include <math.h>
#include <string.h>

#define MIN_W 160
#define MIN_H 100
#define CASCADE_STEP 26

static struct {
    PmWin *win;
    int    mode;          /* 1 mover, 2 cambiar tamaño */
    double rx, ry;        /* puntero (raíz) al empezar */
    int    x, y, w, h;    /* geometría al empezar */
} drag;

static void mesa_size(int *w, int *h)
{
    GtkAllocation *a = &A.mesa->allocation;
    *w = a->width > 50 ? a->width : 800;
    *h = a->height > 50 ? a->height : 600;
}

static void apply_geometry(PmWin *w)
{
    gtk_layout_move(GTK_LAYOUT(A.mesa), w->frame, w->x, w->y);
    gtk_widget_set_size_request(w->frame, w->w, w->shaded ? -1 : w->h);
}

void pm_win_apply_geometry(PmWin *w) { apply_geometry(w); }

void pm_win_set_shaded(PmWin *w, int on)
{
    on = !!on;
    if (w->shaded == on) return;
    w->shaded = on;
    if (on) gtk_widget_hide(w->body); else gtk_widget_show(w->body);
    apply_geometry(w);
}

void pm_win_set_title(PmWin *w)
{
    char t[512];
    PmImage *img = w->doc->img;
    char filt[32] = "";
    pm_header_get_str(img->hdr, "FILTER", filt, sizeof filt);
    snprintf(t, sizeof t, "%s%s%s%s", img->modified ? "* " : "", pm_image_name(img),
             filt[0] ? "  ·  " : "", filt);
    gtk_label_set_text(GTK_LABEL(w->title_lbl), t);

    /* Colores de la barra: activa con el color de selección del tema. */
    GtkStyle *st = gtk_widget_get_style(A.window);
    int act = (w == A.active);
    gtk_widget_modify_bg(w->title, GTK_STATE_NORMAL, act ? &st->bg[GTK_STATE_SELECTED] : &st->bg[GTK_STATE_ACTIVE]);
    gtk_widget_modify_fg(w->title_lbl, GTK_STATE_NORMAL, act ? &st->fg[GTK_STATE_SELECTED] : &st->fg[GTK_STATE_NORMAL]);

    char info[128];
    double z = w->view.zoom;
    if (z >= 1) snprintf(info, sizeof info, _("%d×%d  %s  zoom %.3g:1"), img->w, img->h,
                         img->nchan == 3 ? "RGB" : "mono", z);
    else snprintf(info, sizeof info, _("%d×%d  %s  zoom 1:%.3g"), img->w, img->h,
                  img->nchan == 3 ? "RGB" : "mono", 1 / z);
    gtk_label_set_text(GTK_LABEL(w->info_lbl), info);
}

void pm_win_activate(PmWin *w)
{
    if (!w) return;
    PmWin *old = A.active;
    A.wins = g_list_remove(A.wins, w);
    A.wins = g_list_append(A.wins, w);
    A.active = w;
    if (w->frame->window) gdk_window_raise(w->frame->window);
    if (old && old != w && g_list_find(A.wins, old)) pm_win_set_title(old);
    pm_win_set_title(w);
    if (old != w) pm_active_changed();
}

static gboolean on_frame_press(GtkWidget *wd, GdkEventButton *ev, PmWin *w)
{
    pm_win_activate(w);
    return FALSE;
}

static gboolean on_title_press(GtkWidget *wd, GdkEventButton *ev, PmWin *w)
{
    pm_win_activate(w);
    if (ev->button != 1) return FALSE;
    if (ev->type == GDK_2BUTTON_PRESS) {
        /* Doble clic: enrollar o desenrollar. */
        w->shaded = !w->shaded;
        if (w->shaded) gtk_widget_hide(w->body); else gtk_widget_show(w->body);
        apply_geometry(w);
        return TRUE;
    }
    if (w->maximized) return TRUE;
    drag.win = w; drag.mode = 1;
    drag.rx = ev->x_root; drag.ry = ev->y_root;
    drag.x = w->x; drag.y = w->y;
    gdk_pointer_grab(wd->window, FALSE, GDK_POINTER_MOTION_MASK | GDK_BUTTON_RELEASE_MASK,
                     NULL, NULL, ev->time);
    return TRUE;
}

static gboolean on_grip_press(GtkWidget *wd, GdkEventButton *ev, PmWin *w)
{
    pm_win_activate(w);
    if (ev->button != 1 || w->maximized || w->shaded) return TRUE;
    drag.win = w; drag.mode = 2;
    drag.rx = ev->x_root; drag.ry = ev->y_root;
    drag.w = w->w; drag.h = w->h;
    gdk_pointer_grab(wd->window, FALSE, GDK_POINTER_MOTION_MASK | GDK_BUTTON_RELEASE_MASK,
                     NULL, NULL, ev->time);
    return TRUE;
}

static gboolean on_drag_motion(GtkWidget *wd, GdkEventMotion *ev, PmWin *w)
{
    if (drag.win != w || !drag.mode) return FALSE;
    int mw, mh;
    mesa_size(&mw, &mh);
    int dx = (int)(ev->x_root - drag.rx), dy = (int)(ev->y_root - drag.ry);
    if (drag.mode == 1) {
        w->x = drag.x + dx;
        w->y = drag.y + dy;
        /* Que la barra de título siempre quede alcanzable. */
        if (w->x < -w->w + 60) w->x = -w->w + 60;
        if (w->x > mw - 60) w->x = mw - 60;
        if (w->y < 0) w->y = 0;
        if (w->y > mh - 20) w->y = mh - 20;
    } else {
        w->w = MAX(MIN_W, drag.w + dx);
        w->h = MAX(MIN_H, drag.h + dy);
    }
    apply_geometry(w);
    gdk_window_get_pointer(wd->window, NULL, NULL, NULL);   /* pedir el próximo evento */
    return TRUE;
}

static gboolean on_drag_release(GtkWidget *wd, GdkEventButton *ev, PmWin *w)
{
    if (drag.mode) {
        gdk_pointer_ungrab(ev->time);
        drag.mode = 0;
        drag.win = NULL;
    }
    return TRUE;
}

static void on_close_clicked(GtkButton *b, PmWin *w) { pm_win_close(w); }
static void on_max_clicked(GtkButton *b, PmWin *w) { pm_mdi_maximize(w, !w->maximized); }
static void on_shade_clicked(GtkButton *b, PmWin *w)
{
    w->shaded = !w->shaded;
    if (w->shaded) gtk_widget_hide(w->body); else gtk_widget_show(w->body);
    apply_geometry(w);
}

static GtkWidget *title_button(const char *text, const char *tip, GCallback cb, PmWin *w)
{
    GtkWidget *b = gtk_button_new_with_label(text);
    gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
    gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
    GTK_WIDGET_UNSET_FLAGS(b, GTK_CAN_FOCUS);
    gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, w);
    return b;
}

void pm_mdi_place(PmWin *w)
{
    int mw, mh;
    mesa_size(&mw, &mh);
    PmImage *img = w->doc->img;
    /* Tamaño inicial: la imagen entera si entra en el 70 % de la mesa,
     * si no, el 70 % de la mesa. */
    int ww = img->w + 6, hh = img->h + 44;
    int maxw = mw * 7 / 10, maxh = mh * 7 / 10;
    double s = MIN(1.0, MIN((double)maxw / ww, (double)maxh / hh));
    w->w = MAX(MIN_W, (int)(ww * s));
    w->h = MAX(MIN_H, (int)(hh * s));
    int off = (A.next_cascade % 10) * CASCADE_STEP;
    A.next_cascade++;
    w->x = 8 + off;
    w->y = 8 + off;
    if (w->x + w->w > mw) w->x = MAX(0, mw - w->w);
    if (w->y + w->h > mh) w->y = MAX(0, mh - w->h);
    apply_geometry(w);
}

PmWin *pm_win_new(PmDoc *doc)
{
    PmWin *w = g_new0(PmWin, 1);
    w->doc = doc;
    doc->nviews++;
    pm_display_default(&w->disp);
    w->view.zoom = 1;
    w->view.flip_y = 1;
    w->view.night = A.night;
    w->dirty = 1;

    w->frame = gtk_event_box_new();
    gtk_widget_add_events(w->frame, GDK_BUTTON_PRESS_MASK);
    g_signal_connect(w->frame, "button-press-event", G_CALLBACK(on_frame_press), w);

    GtkWidget *outer = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(outer), GTK_SHADOW_OUT);
    gtk_container_add(GTK_CONTAINER(w->frame), outer);
    GtkWidget *vb = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(outer), vb);

    /* Barra de título. */
    w->title = gtk_event_box_new();
    gtk_widget_add_events(w->title, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                          GDK_POINTER_MOTION_MASK | GDK_POINTER_MOTION_HINT_MASK);
    g_signal_connect(w->title, "button-press-event", G_CALLBACK(on_title_press), w);
    g_signal_connect(w->title, "motion-notify-event", G_CALLBACK(on_drag_motion), w);
    g_signal_connect(w->title, "button-release-event", G_CALLBACK(on_drag_release), w);
    GtkWidget *th = gtk_hbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w->title), th);
    w->title_lbl = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(w->title_lbl), 0, 0.5);
    gtk_misc_set_padding(GTK_MISC(w->title_lbl), 4, 1);
    gtk_label_set_ellipsize(GTK_LABEL(w->title_lbl), PANGO_ELLIPSIZE_MIDDLE);
    gtk_box_pack_start(GTK_BOX(th), w->title_lbl, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(th), title_button("–", _("Enrollar (doble clic en el título)"), G_CALLBACK(on_shade_clicked), w), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(th), title_button("□", _("Maximizar en la mesa"), G_CALLBACK(on_max_clicked), w), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(th), title_button("×", _("Cerrar (Ctrl+W)"), G_CALLBACK(on_close_clicked), w), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), w->title, FALSE, FALSE, 0);

    /* Cuerpo: lienzo y renglón de abajo con la esquina para el tamaño. */
    w->body = gtk_vbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), w->body, TRUE, TRUE, 0);
    w->area = pm_view_area_new(w);
    gtk_box_pack_start(GTK_BOX(w->body), w->area, TRUE, TRUE, 0);

    GtkWidget *bottom = gtk_hbox_new(FALSE, 0);
    w->info_lbl = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(w->info_lbl), 0, 0.5);
    gtk_misc_set_padding(GTK_MISC(w->info_lbl), 4, 0);
    gtk_label_set_ellipsize(GTK_LABEL(w->info_lbl), PANGO_ELLIPSIZE_END);
    {
        PangoFontDescription *fd = pango_font_description_from_string("Sans 8");
        gtk_widget_modify_font(w->info_lbl, fd);
        pango_font_description_free(fd);
    }
    gtk_box_pack_start(GTK_BOX(bottom), w->info_lbl, TRUE, TRUE, 0);
    GtkWidget *grip = gtk_event_box_new();
    gtk_widget_set_size_request(grip, 14, 14);
    gtk_widget_set_tooltip_text(grip, _("Arrastrar para cambiar el tamaño"));
    gtk_widget_add_events(grip, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                          GDK_POINTER_MOTION_MASK | GDK_POINTER_MOTION_HINT_MASK);
    g_signal_connect(grip, "button-press-event", G_CALLBACK(on_grip_press), w);
    g_signal_connect(grip, "motion-notify-event", G_CALLBACK(on_drag_motion), w);
    g_signal_connect(grip, "button-release-event", G_CALLBACK(on_drag_release), w);
    GtkWidget *garrow = gtk_label_new("◢");
    gtk_container_add(GTK_CONTAINER(grip), garrow);
    gtk_box_pack_end(GTK_BOX(bottom), grip, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(w->body), bottom, FALSE, FALSE, 0);

    gtk_layout_put(GTK_LAYOUT(A.mesa), w->frame, 0, 0);
    pm_mdi_place(w);
    gtk_widget_show_all(w->frame);
    gtk_widget_realize(grip);
    {
        GdkCursor *c = gdk_cursor_new(GDK_BOTTOM_RIGHT_CORNER);
        gdk_window_set_cursor(grip->window, c);
        gdk_cursor_unref(c);
    }
    A.wins = g_list_append(A.wins, w);
    if (A.wins->next == NULL) gtk_widget_queue_draw(A.mesa);   /* borrar la indicación de la mesa vacía */
    pm_win_activate(w);
    return w;
}

static void win_close(PmWin *w, int force, int activate)
{
    if (!w) return;
    PmDoc *doc = w->doc;
    if (!force && doc->img->modified && doc->nviews == 1) {
        GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(A.window), GTK_DIALOG_MODAL,
            GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
            _("«%s» tiene cambios sin guardar."), pm_image_name(doc->img));
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
            _("Si cerrás la ventana, la imagen se descarga y los cambios se pierden."));
        gtk_dialog_add_buttons(GTK_DIALOG(d), _("Cancelar"), GTK_RESPONSE_CANCEL,
                               _("Descartar cambios"), GTK_RESPONSE_ACCEPT, NULL);
        gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
        int r = gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        if (r != GTK_RESPONSE_ACCEPT) return;
    }
    A.wins = g_list_remove(A.wins, w);
    if (A.active == w) A.active = NULL;
    pm_cut_forget(w);
    pm_isophote_forget(w);
    gtk_widget_destroy(w->frame);
    g_free(w->buf);
    if (w->has_srect) pm_region_show(NULL);
    g_free(w->see_xy);
    if (--doc->nviews <= 0) {
        pm_cosmic_forget(doc);
        pm_log("close", "file=%s", doc->img->path ? doc->img->path : "-");
        A.docs = g_list_remove(A.docs, doc);
        pm_image_free(doc->img);
        g_free(doc->kind);
        g_free(doc);
        pm_session_refresh();
    }
    g_free(w);
    if (!activate) return;
    if (A.wins) pm_win_activate(g_list_last(A.wins)->data);
    else pm_active_changed();
}

void pm_win_close(PmWin *w) { win_close(w, 0, 1); }

/* Cierra todas las ventanas de una imagen (y la imagen). Con force no
 * pregunta por cambios sin guardar: quien llama ya preguntó. */
void pm_doc_close(PmDoc *doc, int force)
{
    if (!doc || !g_list_find(A.docs, doc)) return;
    GList *ws = NULL;
    for (GList *l = A.wins; l; l = l->next) if (((PmWin *)l->data)->doc == doc) ws = g_list_append(ws, l->data);
    for (GList *l = ws; l; l = l->next) {
        if (!force && !g_list_find(A.docs, doc)) break;
        win_close(l->data, force, 0);
    }
    if (!ws) {   /* imagen sin ventanas */
        pm_cosmic_forget(doc);
        pm_log("close", "file=%s", doc->img->path ? doc->img->path : "-");
        A.docs = g_list_remove(A.docs, doc);
        pm_image_free(doc->img);
        g_free(doc->kind);
        g_free(doc);
        pm_session_refresh();
    }
    g_list_free(ws);
    if (A.active && !g_list_find(A.wins, A.active)) A.active = NULL;
    if (!A.active && A.wins) pm_win_activate(g_list_last(A.wins)->data);
    else if (!A.wins) pm_active_changed();
}

void pm_mdi_maximize(PmWin *w, int on)
{
    if (!w) return;
    if (on && !w->maximized) {
        w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
        int mw, mh;
        mesa_size(&mw, &mh);
        w->x = 0; w->y = 0; w->w = mw; w->h = mh;
        if (w->shaded) { w->shaded = 0; gtk_widget_show(w->body); }
        w->maximized = 1;
    } else if (!on && w->maximized) {
        w->x = w->rx; w->y = w->ry; w->w = w->rw; w->h = w->rh;
        w->maximized = 0;
    }
    apply_geometry(w);
    pm_win_activate(w);
}

static void unmax_all(void)
{
    for (GList *l = A.wins; l; l = l->next) {
        PmWin *w = l->data;
        if (w->maximized) { w->maximized = 0; }
        if (w->shaded) { w->shaded = 0; gtk_widget_show(w->body); }
    }
}

void pm_mdi_cascade(void)
{
    int mw, mh, k = 0;
    mesa_size(&mw, &mh);
    unmax_all();
    int n = g_list_length(A.wins);
    int w0 = MAX(MIN_W, mw * 3 / 5), h0 = MAX(MIN_H, mh * 3 / 5);
    for (GList *l = A.wins; l; l = l->next, k++) {
        PmWin *w = l->data;
        int step = n > 1 ? MIN(CASCADE_STEP, (mh - h0) / (n - 1)) : 0;
        if (step < 8) step = 8;
        w->x = k * step;
        w->y = k * step;
        w->w = w0;
        w->h = h0;
        apply_geometry(w);
        if (w->frame->window) gdk_window_raise(w->frame->window);
    }
    A.next_cascade = k;
}

void pm_mdi_tile(int mode)
{
    int n = g_list_length(A.wins);
    if (n == 0) return;
    int mw, mh;
    mesa_size(&mw, &mh);
    unmax_all();
    int cols, rows;
    if (mode == 1) { cols = n; rows = 1; }
    else if (mode == 2) { cols = 1; rows = n; }
    else {
        cols = (int)ceil(sqrt((double)n));
        /* En pantallas anchas, más columnas que filas. */
        if (mw > mh * 1.3 && cols * (cols - 1) >= n) rows = cols - 1;
        else rows = (n + cols - 1) / cols;
        if (cols * rows < n) rows++;
    }
    int cw = mw / cols, ch = mh / rows, k = 0;
    for (GList *l = A.wins; l; l = l->next, k++) {
        PmWin *w = l->data;
        w->x = (k % cols) * cw;
        w->y = (k / cols) * ch;
        w->w = MAX(MIN_W, cw);
        w->h = MAX(MIN_H, ch);
        apply_geometry(w);
    }
}

void pm_mdi_next(int dir)
{
    if (g_list_length(A.wins) < 2 || !A.active) return;
    /* Recorre en el orden en que se abrieron, no en el de apilado, y salta
     * las minimizadas (salvo la activa). */
    GList *sorted = NULL;
    for (GList *l = A.docs; l; l = l->next)
        for (GList *m = A.wins; m; m = m->next) {
            PmWin *w = m->data;
            if (w->doc == l->data && (!w->shaded || w == A.active)) sorted = g_list_append(sorted, w);
        }
    int n = (int)g_list_length(sorted);
    if (n < 2) { g_list_free(sorted); return; }
    int i = g_list_index(sorted, A.active);
    int j = ((i + dir) % n + n) % n;
    PmWin *w = g_list_nth_data(sorted, (guint)j);
    g_list_free(sorted);
    if (w) pm_win_activate(w);
}
