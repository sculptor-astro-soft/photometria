/* Photometria — ventana principal, menús, sesión, pestañas y teclado.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include <gdk/gdkkeysyms.h>
#include "../core/fits.h"
#include "../core/load.h"

#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

App A;

void pm_histo_toggle_all(void);

/* ---------- utilidades ---------- */

void pm_status(int line, const char *fmt, ...)
{
    if (line < 0 || line > 2 || !A.status[line]) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    gtk_label_set_text(GTK_LABEL(A.status[line]), buf);
}

void pm_message(GtkMessageType type, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(A.window), GTK_DIALOG_MODAL, type,
                                          GTK_BUTTONS_CLOSE, "%s", buf);
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

int pm_typing(void)
{
    GtkWidget *f = gtk_window_get_focus(GTK_WINDOW(A.window));
    if (!f) return 0;
    if (GTK_IS_EDITABLE(f) || GTK_IS_TEXT_VIEW(f)) return 1;
    if (GTK_IS_TREE_VIEW(f)) return 1;       /* búsqueda y edición de celdas */
    return 0;
}

/* ---------- temas ---------- */

void pm_apply_theme(void)
{
    int n = 0;
    while (A.rc_default && A.rc_default[n]) n++;
    char **files = g_new0(char *, n + 3);
    int k = 0;
    for (int i = 0; i < n; i++) files[k++] = g_strdup(A.rc_default[i]);
    if (A.theme == 1) files[k++] = g_build_filename(A.datadir, "themes", "classic.gtkrc", NULL);
    if (A.night) files[k++] = g_build_filename(A.datadir, "themes", "night.gtkrc", NULL);
    gtk_rc_set_default_files(files);
    gtk_rc_reparse_all_for_settings(gtk_settings_get_default(), TRUE);
    gtk_rc_reset_styles(gtk_settings_get_default());
    g_strfreev(files);
    if (A.mesa) {
        GdkColor c;
        gdk_color_parse(A.night ? "#140000" : A.theme == 1 ? "#6b7383" : "#5e6268", &c);
        gtk_widget_modify_bg(A.mesa, GTK_STATE_NORMAL, &c);
    }
    for (GList *l = A.wins; l; l = l->next) {
        PmWin *w = l->data;
        w->view.night = A.night;
        pm_win_set_title(w);
        pm_view_redraw(w);
    }
    pm_histo_update();
    pm_mirilla_update(A.active);
}

/* ---------- registro ---------- */

static void log_listener(const char *line, void *d)
{
    if (!A.log_view) return;
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(A.log_view));
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(b, &end);
    gtk_text_buffer_insert(b, &end, line, -1);
    gtk_text_buffer_insert(b, &end, "\n", 1);
    GtkTextMark *m = gtk_text_buffer_get_mark(b, "fin");
    if (!m) m = gtk_text_buffer_create_mark(b, "fin", &end, FALSE);
    else gtk_text_buffer_move_mark(b, m, &end);
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(A.log_view), m);
}

/* ---------- sesión (lista de la izquierda) ---------- */

enum { S_NAME, S_INFO, S_DOC, S_N };

void pm_session_refresh(void)
{
    static const char *const kinds[] = { "Light", "Dark", "Flat", "Bias", "Master" };
    gtk_tree_store_clear(A.session_store);
    for (int k = 0; k < 5; k++) {
        GtkTreeIter g;
        int have = 0;
        for (GList *l = A.docs; l; l = l->next) {
            PmDoc *d = l->data;
            if (strcmp(d->kind, kinds[k])) continue;
            if (!have) {
                gtk_tree_store_append(A.session_store, &g, NULL);
                gtk_tree_store_set(A.session_store, &g, S_NAME, kinds[k], S_INFO, "", S_DOC, NULL, -1);
                have = 1;
            }
            char info[96] = "", filt[24] = "";
            double exp = NAN;
            pm_header_get_str(d->img->hdr, "FILTER", filt, sizeof filt);
            if (!pm_header_get_double(d->img->hdr, "EXPTIME", &exp)) pm_header_get_double(d->img->hdr, "EXPOSURE", &exp);
            int n = 0;
            if (!isnan(exp)) n += snprintf(info + n, sizeof info - (size_t)n, "%g s ", exp);
            if (filt[0]) n += snprintf(info + n, sizeof info - (size_t)n, "%s", filt);
            char name[300];
            snprintf(name, sizeof name, "%s%s", d->img->modified ? "* " : "", pm_image_name(d->img));
            GtkTreeIter it;
            gtk_tree_store_append(A.session_store, &it, &g);
            gtk_tree_store_set(A.session_store, &it, S_NAME, name, S_INFO, info, S_DOC, d, -1);
        }
    }
    gtk_tree_view_expand_all(GTK_TREE_VIEW(A.session));
}

static void on_session_activate(GtkTreeView *tv, GtkTreePath *path, GtkTreeViewColumn *c, gpointer d)
{
    GtkTreeIter it;
    PmDoc *doc = NULL;
    if (!gtk_tree_model_get_iter(GTK_TREE_MODEL(A.session_store), &it, path)) return;
    gtk_tree_model_get(GTK_TREE_MODEL(A.session_store), &it, S_DOC, &doc, -1);
    if (!doc) return;
    /* Si ya hay una ventana con esa imagen, se trae al frente. */
    for (GList *l = g_list_last(A.wins); l; l = l->prev) {
        PmWin *w = l->data;
        if (w->doc == doc) {
            if (w->shaded) { w->shaded = 0; gtk_widget_show(w->body); }
            pm_win_activate(w);
            return;
        }
    }
    PmWin *w = pm_win_new(doc);
    pm_win_auto_stretch(w, doc->img->src_bitpix == 8 ? PM_PRESET_MINMAX : PM_PRESET_AUTO);
    pm_histo_reset();
}

static gboolean session_tooltip(GtkWidget *wd, gint x, gint y, gboolean kb, GtkTooltip *tip, gpointer d)
{
    GtkTreeIter it;
    GtkTreeModel *m;
    GtkTreePath *p = NULL;
    if (!gtk_tree_view_get_tooltip_context(GTK_TREE_VIEW(wd), &x, &y, kb, &m, &p, &it)) return FALSE;
    PmDoc *doc = NULL;
    gtk_tree_model_get(m, &it, S_DOC, &doc, -1);
    gtk_tree_path_free(p);
    if (!doc || !doc->img->path) return FALSE;
    gtk_tooltip_set_text(tip, doc->img->path);
    return TRUE;
}

/* ---------- abrir, guardar, exportar ---------- */

void pm_open_file(const char *path)
{
    char msg[512];
    PmImage *img = NULL;
    pm_status(1, "Abriendo %s…", path);
    while (gtk_events_pending()) gtk_main_iteration();
    int r = pm_load(path, &img, msg, sizeof msg);
    if (r != 0) {
        pm_status(1, "No se pudo abrir %s: %s", path, msg);
        pm_log("open.error", "file=%s error=%s", path, msg);
        pm_message(GTK_MESSAGE_ERROR, "No se pudo abrir «%s»:\n%s", path, msg);
        return;
    }
    PmDoc *doc = g_new0(PmDoc, 1);
    doc->img = img;
    doc->kind = g_strdup(pm_image_kind(img));
    pm_stats_image(img, img->nchan == 3 ? 1 : 0, &doc->stats);
    A.docs = g_list_append(A.docs, doc);
    pm_log("open", "file=%s size=%dx%d chan=%d bitpix=%d kind=%s%s%s", path, img->w, img->h, img->nchan,
           img->src_bitpix, doc->kind, msg[0] ? " aviso=" : "", msg);
    if (msg[0]) pm_status(1, "Aviso al abrir %s: %s", pm_image_name(img), msg);
    char *dir = g_path_get_dirname(path);
    snprintf(A.last_dir, sizeof A.last_dir, "%s", dir);
    g_free(dir);

    PmWin *w = pm_win_new(doc);
    pm_win_auto_stretch(w, img->src_bitpix == 8 ? PM_PRESET_MINMAX : PM_PRESET_AUTO);
    pm_session_refresh();
    pm_histo_reset();
}

static void add_filters(GtkWidget *fc)
{
    GtkFileFilter *f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, "Imágenes (FITS, BMP)");
    const char *pat[] = { "*.fits", "*.fit", "*.fts", "*.FITS", "*.FIT", "*.FTS", "*.bmp", "*.BMP", NULL };
    for (int i = 0; pat[i]; i++) gtk_file_filter_add_pattern(f, pat[i]);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, "Todos los archivos");
    gtk_file_filter_add_pattern(f, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
}

static void act_open(GtkAction *a, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new("Abrir imágenes", GTK_WINDOW(A.window),
        GTK_FILE_CHOOSER_ACTION_OPEN, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
        GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(fc), TRUE);
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    add_filters(fc);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        GSList *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(fc));
        gtk_widget_destroy(fc);
        int n = 0;
        for (GSList *s = files; s; s = s->next, n++) {
            pm_open_file(s->data);
            g_free(s->data);
        }
        g_slist_free(files);
        if (n > 1) pm_mdi_tile(0);
        return;
    }
    gtk_widget_destroy(fc);
}

static char *default_name(PmImage *img, const char *ext)
{
    const char *name = pm_image_name(img);
    const char *dot = strrchr(name, '.');
    size_t n = dot ? (size_t)(dot - name) : strlen(name);
    return g_strdup_printf("%.*s%s", (int)n, name, ext);
}

static void act_save(GtkAction *a, gpointer d)
{
    PmWin *w = A.active;
    if (!w) return;
    PmImage *img = w->doc->img;
    GtkWidget *fc = gtk_file_chooser_dialog_new("Guardar como FITS", GTK_WINDOW(A.window),
        GTK_FILE_CHOOSER_ACTION_SAVE, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
        GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    if (img->path) {
        char *dir = g_path_get_dirname(img->path);
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), dir);
        g_free(dir);
    }
    char *def = default_name(img, ".fits");
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), def);
    g_free(def);

    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new("Formato de los datos:"), FALSE, FALSE, 0);
    GtkWidget *cb = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(cb), "32 bits, punto flotante (BITPIX −32)");
    gtk_combo_box_append_text(GTK_COMBO_BOX(cb), "16 bits sin signo (BITPIX 16)");
    gtk_combo_box_append_text(GTK_COMBO_BOX(cb), "32 bits, enteros (BITPIX 32)");
    gtk_combo_box_set_active(GTK_COMBO_BOX(cb), img->src_bitpix == 16 || img->src_bitpix == 8 ? 1 : 0);
    gtk_box_pack_start(GTK_BOX(hb), cb, FALSE, FALSE, 0);
    gtk_widget_show_all(hb);
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(fc), hb);

    char *path = NULL;
    int bitpix = -32;
    while (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        int sel = gtk_combo_box_get_active(GTK_COMBO_BOX(cb));
        bitpix = sel == 1 ? 16 : sel == 2 ? 32 : -32;
        if (img->path && !strcmp(path, img->path)) {
            GtkWidget *q = gtk_message_dialog_new(GTK_WINDOW(fc), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING,
                GTK_BUTTONS_NONE, "¿Reemplazar el archivo original?");
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(q),
                "Photometria no toca los originales salvo que lo confirmes. "
                "Conviene guardar con otro nombre.");
            gtk_dialog_add_buttons(GTK_DIALOG(q), "Elegir otro nombre", GTK_RESPONSE_CANCEL,
                                   "Reemplazar el original", GTK_RESPONSE_ACCEPT, NULL);
            gtk_dialog_set_default_response(GTK_DIALOG(q), GTK_RESPONSE_CANCEL);
            int r = gtk_dialog_run(GTK_DIALOG(q));
            gtk_widget_destroy(q);
            if (r != GTK_RESPONSE_ACCEPT) { g_free(path); path = NULL; continue; }
        }
        break;
    }
    gtk_widget_destroy(fc);
    if (!path) return;

    char hist[700], msg[256];
    snprintf(hist, sizeof hist, "Photometria %s: guardado desde %s", PM_VERSION, img->path ? img->path : "(memoria)");
    PmImage *out = pm_image_copy(img);
    if (!out) { pm_message(GTK_MESSAGE_ERROR, "Sin memoria para guardar."); g_free(path); return; }
    pm_header_add_history(out->hdr, hist);
    if (pm_fits_write(path, out, bitpix, msg, sizeof msg) != 0) {
        pm_message(GTK_MESSAGE_ERROR, "No se pudo guardar «%s»:\n%s", path, msg);
    } else {
        pm_header_add_history(img->hdr, hist);
        pm_log("save", "file=%s out=%s bitpix=%d", img->path ? img->path : "-", path, bitpix);
        pm_image_set_path(img, path);
        img->modified = 0;
        img->src_bitpix = bitpix;
        for (GList *l = A.wins; l; l = l->next)
            if (((PmWin *)l->data)->doc == w->doc) pm_win_set_title(l->data);
        pm_session_refresh();
        pm_headedit_load(w);
        pm_status(1, "Guardado: %s", path);
    }
    pm_image_free(out);
    g_free(path);
}

static void act_export(GtkAction *a, gpointer d)
{
    PmWin *w = A.active;
    if (!w) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new("Exportar imagen (8 bits, como se ve)", GTK_WINDOW(A.window),
        GTK_FILE_CHOOSER_ACTION_SAVE, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
        GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    if (w->doc->img->path) {
        char *dir = g_path_get_dirname(w->doc->img->path);
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), dir);
        g_free(dir);
    }
    char *def = default_name(w->doc->img, ".png");
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), def);
    g_free(def);
    GtkWidget *note = gtk_label_new("La extensión elige el formato: .png, .jpg o .bmp");
    gtk_widget_show(note);
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(fc), note);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        char msg[256];
        if (pm_export_view(w, path, msg, sizeof msg) != 0)
            pm_message(GTK_MESSAGE_ERROR, "No se pudo exportar:\n%s", msg);
        else pm_status(1, "Exportado: %s", path);
        g_free(path);
    }
    gtk_widget_destroy(fc);
}

static void act_close(GtkAction *a, gpointer d) { pm_win_close(A.active); }

static gboolean confirm_quit(void)
{
    int n = 0;
    for (GList *l = A.docs; l; l = l->next) if (((PmDoc *)l->data)->img->modified) n++;
    if (!n) return TRUE;
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(A.window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
        GTK_BUTTONS_NONE, n == 1 ? "Hay una imagen con cambios sin guardar." : "Hay %d imágenes con cambios sin guardar.", n);
    gtk_dialog_add_buttons(GTK_DIALOG(d), "Cancelar", GTK_RESPONSE_CANCEL, "Salir sin guardar", GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    int r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return r == GTK_RESPONSE_ACCEPT;
}

static void act_quit(GtkAction *a, gpointer d)
{
    if (confirm_quit()) gtk_main_quit();
}

static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer d)
{
    if (confirm_quit()) { gtk_main_quit(); return FALSE; }
    return TRUE;
}

/* ---------- ver y ventana ---------- */

static void act_zoom_in(GtkAction *a, gpointer d)
{
    if (A.active) pm_view_zoom(A.active, 2, A.active->area->allocation.width / 2.0, A.active->area->allocation.height / 2.0);
}
static void act_zoom_out(GtkAction *a, gpointer d)
{
    if (A.active) pm_view_zoom(A.active, 0.5, A.active->area->allocation.width / 2.0, A.active->area->allocation.height / 2.0);
}
static void act_fit(GtkAction *a, gpointer d)
{
    if (!A.active) return;
    A.active->user_zoom = 0;
    pm_view_fit(A.active);
    if (A.link_views) pm_view_sync_from(A.active);
}
static void act_one(GtkAction *a, gpointer d) { pm_view_set_zoom(A.active, 1); }
static void act_cascade(GtkAction *a, gpointer d) { pm_mdi_cascade(); }
static void act_tile(GtkAction *a, gpointer d) { pm_mdi_tile(0); }
static void act_tile_h(GtkAction *a, gpointer d) { pm_mdi_tile(1); }
static void act_tile_v(GtkAction *a, gpointer d) { pm_mdi_tile(2); }
static void act_next(GtkAction *a, gpointer d) { pm_mdi_next(1); }
static void act_prev(GtkAction *a, gpointer d) { pm_mdi_next(-1); }
static void act_max(GtkAction *a, gpointer d) { if (A.active) pm_mdi_maximize(A.active, !A.active->maximized); }
static void act_measure(GtkAction *a, gpointer d) { pm_view_measure_at_cursor(A.active); }
static void act_auto(GtkAction *a, gpointer d) { pm_histo_apply_preset(PM_PRESET_AUTO); }

static void act_link(GtkToggleAction *t, gpointer d)
{
    A.link_views = gtk_toggle_action_get_active(t);
    if (A.link_views && A.active) pm_view_sync_from(A.active);
    pm_status(1, A.link_views ? "Vistas enlazadas: zoom y desplazamiento en todas las ventanas." : "Vistas independientes.");
}

static void act_night(GtkToggleAction *t, gpointer d)
{
    A.night = gtk_toggle_action_get_active(t);
    pm_apply_theme();
}

static void act_classic(GtkToggleAction *t, gpointer d)
{
    A.theme = gtk_toggle_action_get_active(t) ? 1 : 0;
    pm_apply_theme();
}

static void act_fullscreen(GtkToggleAction *t, gpointer d)
{
    A.fullscreen = gtk_toggle_action_get_active(t);
    if (A.fullscreen) gtk_window_fullscreen(GTK_WINDOW(A.window));
    else gtk_window_unfullscreen(GTK_WINDOW(A.window));
}

static void act_panels(GtkToggleAction *t, gpointer d)
{
    gboolean on = gtk_toggle_action_get_active(t);
    if (on) { gtk_widget_show(A.left_panel); gtk_widget_show(A.right_panel); }
    else { gtk_widget_hide(A.left_panel); gtk_widget_hide(A.right_panel); }
}

static void act_stats(GtkAction *a, gpointer d)
{
    PmWin *w = A.active;
    if (!w) return;
    PmImage *img = w->doc->img;
    GString *s = g_string_new(NULL);
    g_string_append_printf(s, "%s\n%d × %d, %s, BITPIX %d\n\n", pm_image_name(img), img->w, img->h,
                           img->nchan == 3 ? "RGB" : "monocromo", img->src_bitpix);
    for (int c = 0; c < img->nchan; c++) {
        PmStats st;
        if (pm_stats_image(img, c, &st) != 0) continue;
        if (img->nchan == 3) g_string_append_printf(s, "Canal %s\n", c == 0 ? "R" : c == 1 ? "G" : "B");
        g_string_append_printf(s,
            "  píxeles válidos  %zu\n  mínimo           %.6g\n  máximo           %.6g\n"
            "  media            %.6g\n  mediana          %.6g\n  σ                %.6g\n"
            "  fondo (3σ)       %.6g ± %.5g\n%s\n",
            st.n, st.min, st.max, st.mean, st.median, st.sigma, st.bg, st.bg_sigma,
            st.sampled ? "  (mediana y fondo de una muestra de 1 millón de píxeles)\n" : "");
    }
    GtkWidget *dlg = gtk_message_dialog_new(GTK_WINDOW(A.window), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO,
                                            GTK_BUTTONS_CLOSE, "Estadística de la imagen");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dlg), "%s", s->str);
    GtkWidget *area = gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(dlg));
    GList *ch = gtk_container_get_children(GTK_CONTAINER(area));
    if (ch && ch->next) {
        PangoFontDescription *fd = pango_font_description_from_string("Monospace 9");
        gtk_widget_modify_font(GTK_WIDGET(ch->next->data), fd);
        pango_font_description_free(fd);
    }
    g_list_free(ch);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    pm_log("stats", "file=%s", img->path ? img->path : "-");
}

static const char *const keys_help[][2] = {
    { "Ctrl+O", "Abrir imágenes FITS o BMP" },
    { "Ctrl+S", "Guardar como FITS" },
    { "Ctrl+E", "Exportar a PNG, JPG o BMP (como se ve)" },
    { "Ctrl+W", "Cerrar la ventana activa" },
    { "Ctrl+Q", "Salir" },
    { "+  −", "Acercar y alejar (también la rueda del mouse)" },
    { "0", "Ajustar la imagen a la ventana" },
    { "1  2  4", "Zoom 1:1, 2:1, 4:1" },
    { "Flechas", "Desplazar la imagen" },
    { "Clic", "Fijar la medición de la mirilla y anotarla en Fotometría" },
    { "Arrastrar", "Desplazar (también con el botón del medio)" },
    { "M", "Medir en la mirilla (igual que el clic)" },
    { "[  ]", "Achicar y agrandar la apertura" },
    { "{  }", "Achicar y agrandar el anillo de cielo" },
    { "H", "Histograma automático" },
    { "A", "Aplicar el histograma a todas las ventanas" },
    { "Espacio  Tab", "Ventana siguiente (blink a mano); con Mayús, la anterior" },
    { "C", "Ventanas en cascada" },
    { "T", "Ventanas en mosaico" },
    { "L", "Enlazar vistas (zoom y desplazamiento comunes)" },
    { "X", "Maximizar o restaurar la ventana activa" },
    { "I  F  R", "Pestañas Cabecera, Fotometría y Registro" },
    { "S", "Estadística de la imagen" },
    { "N  F12", "Visión nocturna" },
    { "F11", "Pantalla completa" },
    { "F9", "Mostrar u ocultar los paneles" },
    { "F1", "Esta lista" },
    { "Doble clic en el título", "Enrollar la ventana" },
};

static void act_keys(GtkAction *a, gpointer d)
{
    GtkWidget *dlg = gtk_dialog_new_with_buttons("Teclas — Photometria", GTK_WINDOW(A.window),
        GTK_DIALOG_DESTROY_WITH_PARENT, GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    GtkListStore *st = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    for (size_t i = 0; i < G_N_ELEMENTS(keys_help); i++) {
        GtkTreeIter it;
        gtk_list_store_append(st, &it);
        gtk_list_store_set(st, &it, 0, keys_help[i][0], 1, keys_help[i][1], -1);
    }
    GtkWidget *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(st));
    g_object_unref(st);
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(tv), TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv),
        gtk_tree_view_column_new_with_attributes("Tecla", gtk_cell_renderer_text_new(), "text", 0, NULL));
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv),
        gtk_tree_view_column_new_with_attributes("Acción", gtk_cell_renderer_text_new(), "text", 1, NULL));
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    gtk_widget_set_size_request(sw, 520, 460);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), sw, TRUE, TRUE, 0);
    gtk_widget_show_all(dlg);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

static void act_about(GtkAction *a, gpointer d)
{
    const char *authors[] = { "Sculptor Astro Soft", NULL };
    gtk_show_about_dialog(GTK_WINDOW(A.window),
        "program-name", "Photometria",
        "version", PM_VERSION,
        "comments", "Procesamiento y fotometría de imágenes astronómicas.\n"
                    "El nombre recuerda la Photometria de J. H. Lambert (1760).",
        "copyright", "© 2026 Sculptor Astro Soft",
        "license", "GNU General Public License, versión 3 o posterior.",
        "website", "https://github.com/sculptor-astro-soft/photometria",
        "authors", authors,
        NULL);
}

/* ---------- pestaña Fotometría ---------- */

enum { P_N, P_FILE, P_X, P_Y, P_FLUX, P_SNR, P_MAG, P_ERR, P_FWHM, P_SKY, P_COLS };

void pm_phot_add_row(PmWin *w, const PmPhotResult *r)
{
    static int n = 0;
    GtkTreeIter it;
    gtk_list_store_append(A.phot_store, &it);
    gtk_list_store_set(A.phot_store, &it, P_N, ++n, P_FILE, pm_image_name(w->doc->img),
                       P_X, r->x + 0.5, P_Y, r->y + 0.5, P_FLUX, r->flux, P_SNR, r->snr,
                       P_MAG, r->mag, P_ERR, r->mag_err, P_FWHM, r->fwhm, P_SKY, r->sky, -1);
    pm_status(1, "Medición %d: centro %.2f, %.2f  flujo %.6g  SNR %.1f  m %.3f ± %.3f",
              n, r->x + 0.5, r->y + 0.5, r->flux, r->snr, r->mag, r->mag_err);
}

static void num_cell(GtkTreeViewColumn *c, GtkCellRenderer *cell, GtkTreeModel *m, GtkTreeIter *it, gpointer d)
{
    int col = GPOINTER_TO_INT(d);
    double v;
    gtk_tree_model_get(m, it, col, &v, -1);
    char buf[48];
    const char *fmt = (col == P_X || col == P_Y || col == P_FWHM) ? "%.2f" :
                      (col == P_MAG || col == P_ERR) ? "%.4f" : (col == P_SNR) ? "%.1f" : "%.6g";
    if (isnan(v)) snprintf(buf, sizeof buf, "—"); else snprintf(buf, sizeof buf, fmt, v);
    g_object_set(cell, "text", buf, NULL);
}

static void phot_export(GtkButton *b, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new("Exportar mediciones (CSV)", GTK_WINDOW(A.window),
        GTK_FILE_CHOOSER_ACTION_SAVE, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "fotometria.csv");
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        FILE *f = fopen(path, "w");
        if (!f) pm_message(GTK_MESSAGE_ERROR, "No se pudo escribir «%s».", path);
        else {
            fprintf(f, "n,archivo,x,y,flujo_adu,snr,mag,mag_err,fwhm_px,fondo_adu,r_ap,r_in,r_out\n");
            GtkTreeIter it;
            gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(A.phot_store), &it);
            while (ok) {
                int n; char *file; double x, y, fl, snr, m, e, fw, sky;
                gtk_tree_model_get(GTK_TREE_MODEL(A.phot_store), &it, P_N, &n, P_FILE, &file, P_X, &x, P_Y, &y,
                                   P_FLUX, &fl, P_SNR, &snr, P_MAG, &m, P_ERR, &e, P_FWHM, &fw, P_SKY, &sky, -1);
                fprintf(f, "%d,\"%s\",%.3f,%.3f,%.4f,%.3f,%.5f,%.5f,%.3f,%.4f,%.2f,%.2f,%.2f\n",
                        n, file, x, y, fl, snr, m, e, fw, sky, A.phot.r_ap, A.phot.r_in, A.phot.r_out);
                g_free(file);
                ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(A.phot_store), &it);
            }
            fclose(f);
            pm_log("phot.export", "out=%s", path);
            pm_status(1, "Mediciones exportadas: %s", path);
        }
        g_free(path);
    }
    gtk_widget_destroy(fc);
}

static void phot_clear(GtkButton *b, gpointer d)
{
    gtk_list_store_clear(A.phot_store);
    for (GList *l = A.wins; l; l = l->next) { PmWin *w = l->data; w->has_mark = 0; gtk_widget_queue_draw(w->area); }
}

static GtkWidget *phot_tab(void)
{
    A.phot_store = gtk_list_store_new(P_COLS, G_TYPE_INT, G_TYPE_STRING, G_TYPE_DOUBLE, G_TYPE_DOUBLE,
                                      G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE,
                                      G_TYPE_DOUBLE, G_TYPE_DOUBLE);
    GtkWidget *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.phot_store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(tv), TRUE);
    const char *names[] = { "#", "Archivo", "X", "Y", "Flujo", "SNR", "Mag", "σ", "FWHM", "Fondo" };
    for (int c = 0; c < P_COLS; c++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *col;
        if (c <= P_FILE) col = gtk_tree_view_column_new_with_attributes(names[c], r, "text", c, NULL);
        else {
            g_object_set(r, "xalign", 1.0, NULL);
            col = gtk_tree_view_column_new_with_attributes(names[c], r, NULL);
            gtk_tree_view_column_set_cell_data_func(col, r, num_cell, GINT_TO_POINTER(c), NULL);
        }
        gtk_tree_view_column_set_resizable(col, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), col);
    }
    PangoFontDescription *fd = pango_font_description_from_string("Monospace 8");
    gtk_widget_modify_font(tv, fd);
    pango_font_description_free(fd);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    GtkWidget *vb = gtk_vbox_new(FALSE, 3);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 3);
    gtk_box_pack_start(GTK_BOX(vb), sw, TRUE, TRUE, 0);
    GtkWidget *bb = gtk_hbox_new(FALSE, 4);
    GtkWidget *ex = gtk_button_new_with_label("Exportar CSV");
    GtkWidget *cl = gtk_button_new_with_label("Borrar");
    g_signal_connect(ex, "clicked", G_CALLBACK(phot_export), NULL);
    g_signal_connect(cl, "clicked", G_CALLBACK(phot_clear), NULL);
    gtk_box_pack_end(GTK_BOX(bb), ex, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bb), cl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 0);
    return vb;
}

static GtkWidget *log_tab(void)
{
    A.log_view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(A.log_view), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(A.log_view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(A.log_view), GTK_WRAP_CHAR);
    PangoFontDescription *fd = pango_font_description_from_string("Monospace 8");
    gtk_widget_modify_font(A.log_view, fd);
    pango_font_description_free(fd);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), A.log_view);
    GtkWidget *vb = gtk_vbox_new(FALSE, 2);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 3);
    gtk_box_pack_start(GTK_BOX(vb), sw, TRUE, TRUE, 0);
    GtkWidget *l = gtk_label_new(pm_log_path());
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_START);
    gtk_label_set_selectable(GTK_LABEL(l), TRUE);
    gtk_widget_set_tooltip_text(l, "El registro de hoy se guarda en este archivo");
    gtk_box_pack_start(GTK_BOX(vb), l, FALSE, FALSE, 0);
    return vb;
}

/* ---------- cambio de ventana activa ---------- */

void pm_active_changed(void)
{
    PmWin *w = A.active;
    pm_histo_update();
    pm_headedit_load(w);
    pm_mirilla_update(w);
    gboolean on = w != NULL;
    const char *need[] = { "Save", "Export", "Close", "ZoomIn", "ZoomOut", "Fit", "One", "Max", "Measure", "Stats", "AutoStretch", NULL };
    for (int i = 0; need[i]; i++) {
        GtkAction *a = gtk_action_group_get_action(A.actions, need[i]);
        if (a) gtk_action_set_sensitive(a, on);
    }
    if (!A.wins && A.mesa) gtk_widget_queue_draw(A.mesa);
    char t[400];
    if (w) snprintf(t, sizeof t, "Photometria — %s", pm_image_name(w->doc->img));
    else snprintf(t, sizeof t, "Photometria");
    gtk_window_set_title(GTK_WINDOW(A.window), t);
}

/* ---------- teclado ---------- */

static void tab(int page) { gtk_notebook_set_current_page(GTK_NOTEBOOK(A.notebook), page); }

static void bump_aperture(double d)
{
    A.phot.r_ap = MAX(0.5, A.phot.r_ap + d);
    if (A.phot.r_in < A.phot.r_ap + 0.5) A.phot.r_in = A.phot.r_ap + 0.5;
    if (A.phot.r_out < A.phot.r_in + 1) A.phot.r_out = A.phot.r_in + 1;
    pm_mirilla_params_changed();
}

static void bump_annulus(double d)
{
    double width = A.phot.r_out - A.phot.r_in;
    A.phot.r_in = MAX(A.phot.r_ap + 0.5, A.phot.r_in + d);
    A.phot.r_out = A.phot.r_in + width;
    pm_mirilla_params_changed();
}

static gboolean on_key(GtkWidget *wd, GdkEventKey *ev, gpointer d)
{
    if (ev->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK)) return FALSE;   /* aceleradores */
    if (pm_typing()) return FALSE;
    PmWin *w = A.active;
    double step = 48;
    switch (ev->keyval) {
    case GDK_plus: case GDK_equal: case GDK_KP_Add: act_zoom_in(NULL, NULL); return TRUE;
    case GDK_minus: case GDK_KP_Subtract: act_zoom_out(NULL, NULL); return TRUE;
    case GDK_0: case GDK_KP_0: act_fit(NULL, NULL); return TRUE;
    case GDK_1: case GDK_KP_1: pm_view_set_zoom(w, 1); return TRUE;
    case GDK_2: case GDK_KP_2: pm_view_set_zoom(w, 2); return TRUE;
    case GDK_4: case GDK_KP_4: pm_view_set_zoom(w, 4); return TRUE;
    case GDK_Left:  pm_view_pan(w, -step, 0); return TRUE;
    case GDK_Right: pm_view_pan(w, step, 0); return TRUE;
    case GDK_Up:    pm_view_pan(w, 0, -step); return TRUE;
    case GDK_Down:  pm_view_pan(w, 0, step); return TRUE;
    case GDK_space: case GDK_Tab: pm_mdi_next(1); return TRUE;
    case GDK_ISO_Left_Tab: pm_mdi_next(-1); return TRUE;
    case GDK_bracketleft:  bump_aperture(-0.5); break;
    case GDK_bracketright: bump_aperture(0.5); break;
    case GDK_braceleft:    bump_annulus(-1); break;
    case GDK_braceright:   bump_annulus(1); break;
    case GDK_m: case GDK_M: pm_view_measure_at_cursor(w); return TRUE;
    case GDK_h: case GDK_H: act_auto(NULL, NULL); return TRUE;
    case GDK_a: case GDK_A: pm_histo_toggle_all(); return TRUE;
    case GDK_c: case GDK_C: pm_mdi_cascade(); return TRUE;
    case GDK_t: case GDK_T: pm_mdi_tile(0); return TRUE;
    case GDK_x: case GDK_X: act_max(NULL, NULL); return TRUE;
    case GDK_s: case GDK_S: act_stats(NULL, NULL); return TRUE;
    case GDK_i: case GDK_I: tab(0); return TRUE;
    case GDK_f: case GDK_F: tab(1); return TRUE;
    case GDK_r: case GDK_R: tab(2); return TRUE;
    case GDK_l: case GDK_L: {
        GtkToggleAction *t = GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Link"));
        gtk_toggle_action_set_active(t, !gtk_toggle_action_get_active(t));
        return TRUE; }
    case GDK_n: case GDK_N: {
        GtkToggleAction *t = GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Night"));
        gtk_toggle_action_set_active(t, !gtk_toggle_action_get_active(t));
        return TRUE; }
    default: return FALSE;
    }
    /* Cambió la apertura: redibujar. */
    for (GList *l = A.wins; l; l = l->next) gtk_widget_queue_draw(((PmWin *)l->data)->area);
    pm_mirilla_update(A.active);
    return TRUE;
}

/* ---------- arrastrar archivos ---------- */

static void on_drop(GtkWidget *wd, GdkDragContext *ctx, gint x, gint y, GtkSelectionData *sel,
                    guint info, guint time, gpointer d)
{
    char **uris = gtk_selection_data_get_uris(sel);
    int n = 0;
    for (int i = 0; uris && uris[i]; i++) {
        char *path = g_filename_from_uri(uris[i], NULL, NULL);
        if (path) { pm_open_file(path); g_free(path); n++; }
    }
    g_strfreev(uris);
    if (n > 1) pm_mdi_tile(0);
    gtk_drag_finish(ctx, n > 0, FALSE, time);
}

static void on_mesa_size(GtkWidget *wd, GtkAllocation *a, gpointer d)
{
    for (GList *l = A.wins; l; l = l->next) {
        PmWin *w = l->data;
        if (w->maximized) {
            w->w = a->width;
            w->h = a->height;
            gtk_widget_set_size_request(w->frame, w->w, w->h);
        }
    }
}

static gboolean on_mesa_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    /* La mesa: un fondo liso y, si está vacía, una indicación. */
    if (A.wins) return FALSE;
    cairo_t *cr = gdk_cairo_create(GTK_LAYOUT(wd)->bin_window);
    int W = wd->allocation.width, H = wd->allocation.height;
    if (A.night) cairo_set_source_rgb(cr, 0.35, 0, 0); else cairo_set_source_rgb(cr, 0.55, 0.55, 0.58);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 13);
    const char *t = "Ctrl+O para abrir imágenes FITS o BMP, o arrastrarlas acá";
    cairo_text_extents_t te;
    cairo_text_extents(cr, t, &te);
    cairo_move_to(cr, (W - te.x_advance) / 2, H / 2.0);
    cairo_show_text(cr, t);
    cairo_destroy(cr);
    return FALSE;
}

/* ---------- construcción ---------- */

static const GtkActionEntry entries[] = {
    { "FileMenu", NULL, "_Archivo", NULL, NULL, NULL },
    { "ViewMenu", NULL, "_Ver", NULL, NULL, NULL },
    { "AnalyzeMenu", NULL, "A_nalizar", NULL, NULL, NULL },
    { "WindowMenu", NULL, "Ve_ntana", NULL, NULL, NULL },
    { "HelpMenu", NULL, "Ay_uda", NULL, NULL, NULL },
    { "Open", GTK_STOCK_OPEN, "_Abrir…", "<control>O", "Abrir imágenes FITS o BMP (Ctrl+O)", G_CALLBACK(act_open) },
    { "Save", GTK_STOCK_SAVE_AS, "_Guardar como FITS…", "<control>S", "Guardar la imagen activa como FITS (Ctrl+S)", G_CALLBACK(act_save) },
    { "Export", GTK_STOCK_CONVERT, "_Exportar imagen…", "<control>E", "Exportar a PNG, JPG o BMP tal como se ve (Ctrl+E)", G_CALLBACK(act_export) },
    { "Close", GTK_STOCK_CLOSE, "_Cerrar ventana", "<control>W", "Cerrar la ventana activa (Ctrl+W)", G_CALLBACK(act_close) },
    { "Quit", GTK_STOCK_QUIT, "_Salir", "<control>Q", NULL, G_CALLBACK(act_quit) },
    { "ZoomIn", GTK_STOCK_ZOOM_IN, "_Acercar", NULL, "Acercar (+)", G_CALLBACK(act_zoom_in) },
    { "ZoomOut", GTK_STOCK_ZOOM_OUT, "A_lejar", NULL, "Alejar (−)", G_CALLBACK(act_zoom_out) },
    { "Fit", GTK_STOCK_ZOOM_FIT, "Ajustar a la _ventana", NULL, "Ajustar a la ventana (0)", G_CALLBACK(act_fit) },
    { "One", GTK_STOCK_ZOOM_100, "Zoom _1:1", NULL, "Zoom 1:1 (1)", G_CALLBACK(act_one) },
    { "AutoStretch", NULL, "_Histograma automático", NULL, "Histograma automático (H)", G_CALLBACK(act_auto) },
    { "Measure", NULL, "_Medir en la mirilla", NULL, "Fijar la medición donde está el cursor (M o clic)", G_CALLBACK(act_measure) },
    { "Stats", NULL, "_Estadística de la imagen", NULL, "Estadística completa (S)", G_CALLBACK(act_stats) },
    { "Cascade", NULL, "_Cascada", NULL, "Ventanas en cascada (C)", G_CALLBACK(act_cascade) },
    { "Tile", NULL, "_Mosaico", NULL, "Ventanas en mosaico (T)", G_CALLBACK(act_tile) },
    { "TileH", NULL, "Mosaico _horizontal", NULL, "Todas en una fila", G_CALLBACK(act_tile_h) },
    { "TileV", NULL, "Mosaico _vertical", NULL, "Todas en una columna", G_CALLBACK(act_tile_v) },
    { "Max", NULL, "Ma_ximizar o restaurar", NULL, "Maximizar en la mesa (X)", G_CALLBACK(act_max) },
    { "Next", NULL, "_Siguiente", NULL, "Ventana siguiente (Espacio o Tab)", G_CALLBACK(act_next) },
    { "Prev", NULL, "_Anterior", NULL, "Ventana anterior (Mayús+Tab)", G_CALLBACK(act_prev) },
    { "Keys", NULL, "_Teclas", "F1", "Lista de teclas (F1)", G_CALLBACK(act_keys) },
    { "About", GTK_STOCK_ABOUT, "_Acerca de Photometria", NULL, NULL, G_CALLBACK(act_about) },
};

static const GtkToggleActionEntry toggles[] = {
    { "Night", NULL, "Visión _nocturna", "F12", "Rojo sobre negro en toda la aplicación (N o F12)", G_CALLBACK(act_night), FALSE },
    { "Classic", NULL, "Tema _clásico Unix", NULL, "Aspecto gris tipo Motif / Window Maker", G_CALLBACK(act_classic), FALSE },
    { "Fullscreen", NULL, "_Pantalla completa", "F11", NULL, G_CALLBACK(act_fullscreen), FALSE },
    { "Panels", NULL, "_Paneles laterales", "F9", NULL, G_CALLBACK(act_panels), TRUE },
    { "Link", NULL, "_Enlazar vistas", NULL, "Zoom y desplazamiento comunes a todas las ventanas (L)", G_CALLBACK(act_link), FALSE },
};

static const char *ui_xml =
"<ui>"
" <menubar name='Menu'>"
"  <menu action='FileMenu'>"
"   <menuitem action='Open'/><menuitem action='Save'/><menuitem action='Export'/>"
"   <separator/><menuitem action='Close'/><separator/><menuitem action='Quit'/>"
"  </menu>"
"  <menu action='ViewMenu'>"
"   <menuitem action='ZoomIn'/><menuitem action='ZoomOut'/><menuitem action='Fit'/><menuitem action='One'/>"
"   <separator/><menuitem action='AutoStretch'/>"
"   <separator/><menuitem action='Night'/><menuitem action='Classic'/><menuitem action='Panels'/><menuitem action='Fullscreen'/>"
"  </menu>"
"  <menu action='AnalyzeMenu'>"
"   <menuitem action='Measure'/><menuitem action='Stats'/>"
"  </menu>"
"  <menu action='WindowMenu'>"
"   <menuitem action='Cascade'/><menuitem action='Tile'/><menuitem action='TileH'/><menuitem action='TileV'/>"
"   <separator/><menuitem action='Max'/><menuitem action='Link'/>"
"   <separator/><menuitem action='Next'/><menuitem action='Prev'/>"
"  </menu>"
"  <menu action='HelpMenu'><menuitem action='Keys'/><menuitem action='About'/></menu>"
" </menubar>"
" <toolbar name='Tools'>"
"  <toolitem action='Open'/><toolitem action='Save'/><toolitem action='Export'/><separator/>"
"  <toolitem action='ZoomIn'/><toolitem action='ZoomOut'/><toolitem action='Fit'/><toolitem action='One'/><separator/>"
"  <toolitem action='Cascade'/><toolitem action='Tile'/><toolitem action='Link'/><separator/>"
"  <toolitem action='Night'/>"
" </toolbar>"
"</ui>";

static GtkWidget *framed(const char *title, GtkWidget *child)
{
    GtkWidget *f = gtk_frame_new(title);
    gtk_container_set_border_width(GTK_CONTAINER(f), 2);
    gtk_container_add(GTK_CONTAINER(f), child);
    return f;
}

void pm_app_build(void)
{
    A.rc_default = g_strdupv(gtk_rc_get_default_files());
    A.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(A.window), "Photometria");
    {
        GdkScreen *scr = gdk_screen_get_default();
        int sw = gdk_screen_get_width(scr), sh = gdk_screen_get_height(scr);
        gtk_window_set_default_size(GTK_WINDOW(A.window), MIN(1280, sw * 95 / 100), MIN(840, sh * 90 / 100));
    }
    g_signal_connect(A.window, "delete-event", G_CALLBACK(on_delete), NULL);
    g_signal_connect(A.window, "key-press-event", G_CALLBACK(on_key), NULL);

    A.actions = gtk_action_group_new("pm");
    gtk_action_group_add_actions(A.actions, entries, G_N_ELEMENTS(entries), NULL);
    gtk_action_group_add_toggle_actions(A.actions, toggles, G_N_ELEMENTS(toggles), NULL);
    A.ui = gtk_ui_manager_new();
    gtk_ui_manager_insert_action_group(A.ui, A.actions, 0);
    gtk_ui_manager_add_ui_from_string(A.ui, ui_xml, -1, NULL);
    gtk_window_add_accel_group(GTK_WINDOW(A.window), gtk_ui_manager_get_accel_group(A.ui));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Night"), "Nocturna");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Link"), "Enlazar");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Save"), "Guardar");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Export"), "Exportar");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Open"), "Abrir");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Fit"), "Ajustar");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "One"), "1:1");
    /* Las acciones sin ícono muestran su nombre en la barra. */
    const char *textual[] = { "Cascade", "Tile", "Link", "Night", NULL };
    for (int i = 0; textual[i]; i++)
        g_object_set(gtk_action_group_get_action(A.actions, textual[i]), "is-important", TRUE, NULL);

    GtkWidget *vb = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(A.window), vb);
    A.menubar = gtk_ui_manager_get_widget(A.ui, "/Menu");
    A.toolbar = gtk_ui_manager_get_widget(A.ui, "/Tools");
    gtk_toolbar_set_style(GTK_TOOLBAR(A.toolbar), GTK_TOOLBAR_BOTH_HORIZ);
    gtk_toolbar_set_icon_size(GTK_TOOLBAR(A.toolbar), GTK_ICON_SIZE_SMALL_TOOLBAR);
    gtk_box_pack_start(GTK_BOX(vb), A.menubar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), A.toolbar, FALSE, FALSE, 0);

    /* Izquierda: sesión. */
    A.session_store = gtk_tree_store_new(S_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_POINTER);
    A.session = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.session_store));
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(A.session), FALSE);
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(A.session), FALSE);
    {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, NULL);
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes("Imagen", r, "text", S_NAME, NULL);
        gtk_tree_view_column_set_expand(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(A.session), c);
        GtkCellRenderer *r2 = gtk_cell_renderer_text_new();
        g_object_set(r2, "foreground", "#707070", "scale", 0.85, NULL);
        gtk_tree_view_append_column(GTK_TREE_VIEW(A.session),
            gtk_tree_view_column_new_with_attributes("Info", r2, "text", S_INFO, NULL));
    }
    g_signal_connect(A.session, "row-activated", G_CALLBACK(on_session_activate), NULL);
    gtk_widget_set_has_tooltip(A.session, TRUE);
    g_signal_connect(A.session, "query-tooltip", G_CALLBACK(session_tooltip), NULL);
    GtkWidget *ssw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(ssw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(ssw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(ssw), A.session);
    A.left_panel = framed("Sesión", ssw);
    gtk_widget_set_size_request(A.left_panel, 200, -1);

    /* Centro: la mesa. */
    A.mesa = gtk_layout_new(NULL, NULL);
    gtk_widget_set_size_request(A.mesa, 320, 240);
    g_signal_connect(A.mesa, "size-allocate", G_CALLBACK(on_mesa_size), NULL);
    g_signal_connect(A.mesa, "expose-event", G_CALLBACK(on_mesa_expose), NULL);
    static const GtkTargetEntry targets[] = { { "text/uri-list", 0, 0 } };
    gtk_drag_dest_set(A.window, GTK_DEST_DEFAULT_ALL, targets, 1, GDK_ACTION_COPY);
    g_signal_connect(A.window, "drag-data-received", G_CALLBACK(on_drop), NULL);
    GtkWidget *mesa_frame = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(mesa_frame), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(mesa_frame), A.mesa);

    /* Derecha: mirilla, histograma y pestañas. */
    GtkWidget *rtop = gtk_vbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rtop), framed("Mirilla", pm_mirilla_new()), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rtop), framed("Histograma", pm_histo_new()), TRUE, TRUE, 0);
    A.notebook = gtk_notebook_new();
    gtk_notebook_append_page(GTK_NOTEBOOK(A.notebook), pm_headedit_new(), gtk_label_new("Cabecera"));
    gtk_notebook_append_page(GTK_NOTEBOOK(A.notebook), phot_tab(), gtk_label_new("Fotometría"));
    gtk_notebook_append_page(GTK_NOTEBOOK(A.notebook), log_tab(), gtk_label_new("Registro"));
    GtkWidget *rpaned = gtk_vpaned_new();
    gtk_paned_pack1(GTK_PANED(rpaned), rtop, FALSE, FALSE);
    gtk_paned_pack2(GTK_PANED(rpaned), A.notebook, TRUE, FALSE);
    A.right_panel = rpaned;
    gtk_widget_set_size_request(A.right_panel, 340, -1);

    GtkWidget *p2 = gtk_hpaned_new();
    gtk_paned_pack1(GTK_PANED(p2), mesa_frame, TRUE, FALSE);
    gtk_paned_pack2(GTK_PANED(p2), A.right_panel, FALSE, FALSE);
    GtkWidget *p1 = gtk_hpaned_new();
    gtk_paned_pack1(GTK_PANED(p1), A.left_panel, FALSE, FALSE);
    gtk_paned_pack2(GTK_PANED(p1), p2, TRUE, FALSE);
    gtk_box_pack_start(GTK_BOX(vb), p1, TRUE, TRUE, 0);

    /* Abajo: tres renglones de información. */
    GtkWidget *sf = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(sf), GTK_SHADOW_IN);
    GtkWidget *sv = gtk_vbox_new(TRUE, 0);
    gtk_container_set_border_width(GTK_CONTAINER(sv), 2);
    PangoFontDescription *mono = pango_font_description_from_string("Monospace 9");
    for (int i = 0; i < 3; i++) {
        A.status[i] = gtk_label_new(" ");
        gtk_misc_set_alignment(GTK_MISC(A.status[i]), 0, 0.5);
        gtk_label_set_ellipsize(GTK_LABEL(A.status[i]), PANGO_ELLIPSIZE_END);
        gtk_widget_modify_font(A.status[i], mono);
        gtk_box_pack_start(GTK_BOX(sv), A.status[i], FALSE, FALSE, 0);
    }
    pango_font_description_free(mono);
    gtk_container_add(GTK_CONTAINER(sf), sv);
    gtk_box_pack_start(GTK_BOX(vb), sf, FALSE, FALSE, 0);

    pm_log_set_listener(log_listener, NULL);
    pm_apply_theme();
    gtk_widget_show_all(A.window);
    pm_active_changed();
}
