/* Photometria — ventana principal, menús, sesión, pestañas y teclado.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "about.h"
#include "app.h"
#include "sculptor_icons.h"
#include <gdk/gdkkeysyms.h>
#include "../core/fits.h"
#include "../core/load.h"
#include "i18n.h"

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
    sculptor_toolbar_apply(A.toolbar, A.night);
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

/* ---------- menú contextual de la sesión ---------- */

static GList *ctx_docs;   /* PmDoc* sobre los que actúa el menú */

static void ctx_add_children(GtkTreeModel *m, GtkTreeIter *parent)
{
    GtkTreeIter ch;
    gboolean ok = gtk_tree_model_iter_children(m, &ch, parent);
    while (ok) {
        PmDoc *d = NULL;
        gtk_tree_model_get(m, &ch, S_DOC, &d, -1);
        if (d && !g_list_find(ctx_docs, d)) ctx_docs = g_list_append(ctx_docs, d);
        ok = gtk_tree_model_iter_next(m, &ch);
    }
}

static void ctx_collect(GtkTreeView *tv)
{
    g_list_free(ctx_docs);
    ctx_docs = NULL;
    GtkTreeModel *m;
    GList *rows = gtk_tree_selection_get_selected_rows(gtk_tree_view_get_selection(tv), &m);
    for (GList *r = rows; r; r = r->next) {
        GtkTreeIter it;
        if (!gtk_tree_model_get_iter(m, &it, r->data)) continue;
        PmDoc *d = NULL;
        gtk_tree_model_get(m, &it, S_DOC, &d, -1);
        if (d) { if (!g_list_find(ctx_docs, d)) ctx_docs = g_list_append(ctx_docs, d); }
        else ctx_add_children(m, &it);
    }
    for (GList *r = rows; r; r = r->next) gtk_tree_path_free(r->data);
    g_list_free(rows);
}

/* Quita del conjunto las imágenes que se cerraron mientras el menú estaba abierto. */
static void ctx_prune(void)
{
    GList *keep = NULL;
    for (GList *l = ctx_docs; l; l = l->next) if (g_list_find(A.docs, l->data)) keep = g_list_append(keep, l->data);
    g_list_free(ctx_docs);
    ctx_docs = keep;
}

static PmWin *doc_window(PmDoc *d)
{
    for (GList *l = g_list_last(A.wins); l; l = l->prev) if (((PmWin *)l->data)->doc == d) return l->data;
    return NULL;
}

static void ctx_show(GtkMenuItem *mi, gpointer data)
{
    ctx_prune();
    for (GList *l = ctx_docs; l; l = l->next) {
        PmDoc *d = l->data;
        PmWin *w = doc_window(d);
        if (w) { pm_win_set_shaded(w, 0); pm_win_activate(w); }
        else {
            w = pm_win_new(d);
            pm_win_auto_stretch(w, d->img->src_bitpix == 8 ? PM_PRESET_MINMAX : PM_PRESET_AUTO);
        }
    }
    pm_histo_reset();
}

static void ctx_shade(GtkMenuItem *mi, gpointer data)
{
    int shade = GPOINTER_TO_INT(data);
    ctx_prune();
    for (GList *l = A.wins; l; l = l->next) {
        PmWin *w = l->data;
        int in = g_list_find(ctx_docs, w->doc) != NULL;
        /* 1: minimizar estas · 2: dejar solo estas (minimizar las demás) */
        int want = shade == 1 ? in : !in;
        if (want) pm_win_set_shaded(w, 1);
        else if (shade == 2) pm_win_set_shaded(w, 0);
    }
    gtk_widget_queue_draw(A.mesa);
}

static void ctx_close(GtkMenuItem *mi, gpointer data)
{
    ctx_prune();
    int nmod = 0, n = g_list_length(ctx_docs);
    for (GList *l = ctx_docs; l; l = l->next) if (((PmDoc *)l->data)->img->modified) nmod++;
    if (nmod) {
        GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(A.window), GTK_DIALOG_MODAL,
            GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
            nmod == 1 ? _("Una de las %d imágenes tiene cambios sin guardar.") : _("%d de las %d imágenes tienen cambios sin guardar."),
            nmod == 1 ? n : nmod, n);
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
            _("Si las cerrás, se descargan y los cambios se pierden. "
            "Para conservarlas: clic derecho → Guardar las modificadas en una carpeta."));
        gtk_dialog_add_buttons(GTK_DIALOG(d), _("Cancelar"), GTK_RESPONSE_CANCEL,
                               _("Cerrar solo las guardadas"), 1,
                               _("Cerrar todas y descartar"), GTK_RESPONSE_ACCEPT, NULL);
        gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
        int r = gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        if (r != GTK_RESPONSE_ACCEPT && r != 1) return;
        if (r == 1) {
            GList *keep = NULL;
            for (GList *l = ctx_docs; l; l = l->next) if (!((PmDoc *)l->data)->img->modified) keep = g_list_append(keep, l->data);
            g_list_free(ctx_docs);
            ctx_docs = keep;
        }
    }
    int closed = 0;
    for (GList *l = ctx_docs; l; l = l->next) { pm_doc_close(l->data, 1); closed++; }
    g_list_free(ctx_docs);
    ctx_docs = NULL;
    pm_log("session.close", "n=%d", closed);
    pm_status(1, _("Se cerraron %d imágenes."), closed);
    pm_session_refresh();
}

static void ctx_master(GtkMenuItem *mi, gpointer data)
{
    ctx_prune();
    if (ctx_docs) pm_calib_make_master(GPOINTER_TO_INT(data), ctx_docs);
}

static void ctx_calibrate(GtkMenuItem *mi, gpointer data) { pm_calib_window_page(4); }
static void ctx_align(GtkMenuItem *mi, gpointer data) { ctx_prune(); pm_process_preselect(ctx_docs); pm_align_dialog(); }
static void ctx_combine(GtkMenuItem *mi, gpointer data) { ctx_prune(); pm_process_preselect(ctx_docs); pm_combine_dialog(); }

static void ctx_save(GtkMenuItem *mi, gpointer data)
{
    ctx_prune();
    GList *mod = NULL;
    for (GList *l = ctx_docs; l; l = l->next) if (((PmDoc *)l->data)->img->modified) mod = g_list_append(mod, l->data);
    if (!mod) { pm_message(GTK_MESSAGE_INFO, _("No hay cambios sin guardar en esas imágenes.")); return; }
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Guardar las imágenes modificadas en la carpeta…"), GTK_WINDOW(A.window),
        GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    PmDoc *d0 = mod->data;
    if (d0->img->path) {
        char *dir = g_path_get_dirname(d0->img->path);
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), dir);
        g_free(dir);
    } else if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    char *dir = NULL;
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) dir = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!dir) { g_list_free(mod); return; }
    /* Si alguno ya existe, se pregunta una sola vez. */
    int exist = 0;
    for (GList *l = mod; l; l = l->next) {
        char *p = g_build_filename(dir, pm_image_name(((PmDoc *)l->data)->img), NULL);
        if (g_file_test(p, G_FILE_TEST_EXISTS)) exist++;
        g_free(p);
    }
    if (exist) {
        GtkWidget *q = gtk_message_dialog_new(GTK_WINDOW(A.window), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
            _("%d de los %d archivos ya existen en esa carpeta."), exist, g_list_length(mod));
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(q), _("Photometria no toca los originales salvo que lo confirmes."));
        gtk_dialog_add_buttons(GTK_DIALOG(q), _("Cancelar"), GTK_RESPONSE_CANCEL, _("Reemplazarlos"), GTK_RESPONSE_ACCEPT, NULL);
        gtk_dialog_set_default_response(GTK_DIALOG(q), GTK_RESPONSE_CANCEL);
        int r = gtk_dialog_run(GTK_DIALOG(q));
        gtk_widget_destroy(q);
        if (r != GTK_RESPONSE_ACCEPT) { g_free(dir); g_list_free(mod); return; }
    }
    int ok = 0, bad = 0;
    for (GList *l = mod; l; l = l->next) {
        PmDoc *d = l->data;
        PmImage *img = d->img;
        char *p = g_build_filename(dir, pm_image_name(img), NULL);
        char hist[700], msg[256];
        snprintf(hist, sizeof hist, "Photometria %s: guardado desde %s", PM_VERSION, img->path ? img->path : "(memoria)");
        pm_header_add_history(img->hdr, hist);
        if (pm_fits_write(p, img, -32, msg, sizeof msg) != 0) {
            pm_status(1, _("No se pudo guardar %s: %s"), p, msg);
            bad++;
        } else {
            pm_log("save", "file=%s out=%s bitpix=-32", img->path ? img->path : "-", p);
            pm_image_set_path(img, p);
            img->modified = 0;
            img->src_bitpix = -32;
            for (GList *w = A.wins; w; w = w->next) if (((PmWin *)w->data)->doc == d) pm_win_set_title(w->data);
            ok++;
        }
        g_free(p);
    }
    snprintf(A.last_dir, sizeof A.last_dir, "%s", dir);
    g_free(dir);
    g_list_free(mod);
    pm_session_refresh();
    pm_headedit_load(A.active);
    if (bad) pm_message(GTK_MESSAGE_WARNING, _("Se guardaron %d imágenes; %d no se pudieron guardar (ver el registro)."), ok, bad);
    else pm_status(1, _("Se guardaron %d imágenes (FITS de 32 bits en punto flotante)."), ok);
}

static GtkWidget *ctx_item(GtkWidget *menu, const char *label, GCallback cb, gpointer data, gboolean sens)
{
    GtkWidget *mi = gtk_menu_item_new_with_mnemonic(label);
    gtk_widget_set_sensitive(mi, sens);
    if (cb) g_signal_connect(mi, "activate", cb, data);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    return mi;
}

static void ctx_sep(GtkWidget *menu) { gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new()); }

static gboolean on_session_button(GtkWidget *tv, GdkEventButton *ev, gpointer data)
{
    if (ev->type != GDK_BUTTON_PRESS || ev->button != 3) return FALSE;
    GtkTreePath *path = NULL;
    if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(tv), (int)ev->x, (int)ev->y, &path, NULL, NULL, NULL)) return TRUE;
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(tv));
    if (!gtk_tree_selection_path_is_selected(sel, path)) {
        gtk_tree_selection_unselect_all(sel);
        gtk_tree_selection_select_path(sel, path);
    }
    gtk_tree_path_free(path);
    ctx_collect(GTK_TREE_VIEW(tv));
    int n = g_list_length(ctx_docs);
    if (!n) return TRUE;
    /* Tipo común (para el master) y cuántas tienen cambios. */
    const char *kind = ((PmDoc *)ctx_docs->data)->kind;
    int nmod = 0;
    for (GList *l = ctx_docs; l; l = l->next) {
        PmDoc *d = l->data;
        if (kind && strcmp(kind, d->kind)) kind = NULL;
        if (d->img->modified) nmod++;
    }
    int mk = !kind ? -1 : !strcmp(kind, "Bias") ? 0 : !strcmp(kind, "Dark") ? 1 : !strcmp(kind, "Flat") ? 2 : -1;
    char t[160];
    GtkWidget *menu = gtk_menu_new();
    snprintf(t, sizeof t, ngettext("%d imagen%s%s", "%d imágenes%s%s", n), n, kind ? " · " : "", kind ? kind : "");
    ctx_item(menu, t, NULL, NULL, FALSE);
    ctx_sep(menu);
    ctx_item(menu, _("_Mostrar"), G_CALLBACK(ctx_show), NULL, TRUE);
    ctx_item(menu, _("M_inimizar"), G_CALLBACK(ctx_shade), GINT_TO_POINTER(1), TRUE);
    ctx_item(menu, _("Dejar _solo estas a la vista"), G_CALLBACK(ctx_shade), GINT_TO_POINTER(2), TRUE);
    ctx_sep(menu);
    if (mk >= 0) {
        static const char *const ml[3] = { N_("Combinar en master _bias"), N_("Combinar en master _dark"), N_("Combinar en master _flat") };
        snprintf(t, sizeof t, "%s (%d)…", _(ml[mk]), n);
        ctx_item(menu, t, G_CALLBACK(ctx_master), GINT_TO_POINTER(mk), n >= 1);
        ctx_sep(menu);
    } else if (kind && !strcmp(kind, "Light")) {
        ctx_item(menu, _("_Calibrar…"), G_CALLBACK(ctx_calibrate), NULL, TRUE);
        ctx_item(menu, _("_Alinear…"), G_CALLBACK(ctx_align), NULL, n >= 2);
        ctx_item(menu, _("C_ombinar (apilar)…"), G_CALLBACK(ctx_combine), NULL, n >= 2);
        ctx_sep(menu);
    } else if (n >= 2) {
        ctx_item(menu, _("C_ombinar (apilar)…"), G_CALLBACK(ctx_combine), NULL, TRUE);
        ctx_sep(menu);
    }
    snprintf(t, sizeof t, _("_Guardar las modificadas en una carpeta… (%d)"), nmod);
    ctx_item(menu, t, G_CALLBACK(ctx_save), NULL, nmod > 0);
    snprintf(t, sizeof t, n == 1 ? _("_Cerrar") : _("_Cerrar las %d"), n);
    ctx_item(menu, t, G_CALLBACK(ctx_close), NULL, TRUE);
    gtk_widget_show_all(menu);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, ev->button, ev->time);
    g_object_ref_sink(menu);
    g_signal_connect(menu, "selection-done", G_CALLBACK(g_object_unref), NULL);
    return TRUE;
}

/* ---------- abrir, guardar, exportar ---------- */

void pm_open_file(const char *path)
{
    char msg[512];
    PmImage *img = NULL;
    pm_status(1, _("Abriendo %s…"), path);
    while (gtk_events_pending()) gtk_main_iteration();
    int r = pm_load(path, &img, msg, sizeof msg);
    if (r != 0) {
        pm_status(1, _("No se pudo abrir %s: %s"), path, msg);
        pm_log("open.error", "file=%s error=%s", path, msg);
        pm_message(GTK_MESSAGE_ERROR, _("No se pudo abrir «%s»:\n%s"), path, msg);
        return;
    }
    pm_log("open", "file=%s size=%dx%d chan=%d bitpix=%d kind=%s%s%s", path, img->w, img->h, img->nchan,
           img->src_bitpix, pm_image_kind(img), msg[0] ? " aviso=" : "", msg);
    char *dir = g_path_get_dirname(path);
    snprintf(A.last_dir, sizeof A.last_dir, "%s", dir);
    g_free(dir);
    pm_open_image(img, img->src_bitpix == 8 ? PM_PRESET_MINMAX : PM_PRESET_AUTO);
    if (msg[0]) pm_status(1, _("Aviso al abrir %s: %s"), pm_image_name(img), msg);
}

PmWin *pm_open_image(PmImage *img, int preset)
{
    PmDoc *doc = g_new0(PmDoc, 1);
    doc->img = img;
    doc->kind = g_strdup(pm_image_kind(img));
    pm_stats_image(img, img->nchan == 3 ? 1 : 0, &doc->stats);
    A.docs = g_list_append(A.docs, doc);
    PmWin *w = pm_win_new(doc);
    pm_win_auto_stretch(w, (PmPreset)preset);
    pm_session_refresh();
    pm_histo_reset();
    return w;
}

static void add_filters(GtkWidget *fc)
{
    GtkFileFilter *f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("Imágenes (FITS, BMP)"));
    const char *pat[] = { "*.fits", "*.fit", "*.fts", "*.FITS", "*.FIT", "*.FTS", "*.bmp", "*.BMP", NULL };
    for (int i = 0; pat[i]; i++) gtk_file_filter_add_pattern(f, pat[i]);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("Todos los archivos"));
    gtk_file_filter_add_pattern(f, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
}

static void act_open(GtkAction *a, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Abrir imágenes"), GTK_WINDOW(A.window),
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
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Guardar como FITS"), GTK_WINDOW(A.window),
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
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Formato de los datos:")), FALSE, FALSE, 0);
    GtkWidget *cb = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(cb), _("32 bits, punto flotante (BITPIX −32)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(cb), _("16 bits sin signo (BITPIX 16)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(cb), _("32 bits, enteros (BITPIX 32)"));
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
                GTK_BUTTONS_NONE, _("¿Reemplazar el archivo original?"));
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(q),
                _("Photometria no toca los originales salvo que lo confirmes. "
                "Conviene guardar con otro nombre."));
            gtk_dialog_add_buttons(GTK_DIALOG(q), _("Elegir otro nombre"), GTK_RESPONSE_CANCEL,
                                   _("Reemplazar el original"), GTK_RESPONSE_ACCEPT, NULL);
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
    if (!out) { pm_message(GTK_MESSAGE_ERROR, _("Sin memoria para guardar.")); g_free(path); return; }
    pm_header_add_history(out->hdr, hist);
    if (pm_fits_write(path, out, bitpix, msg, sizeof msg) != 0) {
        pm_message(GTK_MESSAGE_ERROR, _("No se pudo guardar «%s»:\n%s"), path, msg);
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
        pm_status(1, _("Guardado: %s"), path);
    }
    pm_image_free(out);
    g_free(path);
}

static void act_export(GtkAction *a, gpointer d)
{
    PmWin *w = A.active;
    if (!w) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Exportar imagen (8 bits, como se ve)"), GTK_WINDOW(A.window),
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
    GtkWidget *note = gtk_label_new(_("La extensión elige el formato: .png, .jpg o .bmp"));
    gtk_widget_show(note);
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(fc), note);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        char msg[256];
        if (pm_export_view(w, path, msg, sizeof msg) != 0)
            pm_message(GTK_MESSAGE_ERROR, _("No se pudo exportar:\n%s"), msg);
        else pm_status(1, _("Exportado: %s"), path);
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
        GTK_BUTTONS_NONE, n == 1 ? _("Hay una imagen con cambios sin guardar.") : _("Hay %d imágenes con cambios sin guardar."), n);
    gtk_dialog_add_buttons(GTK_DIALOG(d), _("Cancelar"), GTK_RESPONSE_CANCEL, _("Salir sin guardar"), GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    int r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return r == GTK_RESPONSE_ACCEPT;
}

static void act_quit(GtkAction *a, gpointer d)
{
    if (confirm_quit()) { pm_config_save(); gtk_main_quit(); }
}

static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer d)
{
    if (confirm_quit()) { pm_config_save(); gtk_main_quit(); return FALSE; }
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
static void act_blink(GtkToggleAction *t, gpointer d) { pm_blink_action(t); }
static void act_blink_interval(GtkAction *a, gpointer d) { pm_blink_interval_dialog(); }
static void act_speed(GtkRadioAction *a, GtkRadioAction *cur, gpointer d)
{
    pm_blink_set_speed(gtk_radio_action_get_current_value(cur));
    pm_config_save();
}
static void act_prev(GtkAction *a, gpointer d) { pm_mdi_next(-1); }
static void act_max(GtkAction *a, gpointer d) { if (A.active) pm_mdi_maximize(A.active, !A.active->maximized); }
static void act_measure(GtkAction *a, gpointer d) { pm_view_measure_at_cursor(A.active); }
static void act_auto(GtkAction *a, gpointer d) { pm_histo_apply_preset(PM_PRESET_AUTO); }

static void act_link(GtkToggleAction *t, gpointer d)
{
    A.link_views = gtk_toggle_action_get_active(t);
    if (A.link_views && A.active) pm_view_sync_from(A.active);
    pm_status(1, A.link_views ? _("Vistas enlazadas: zoom y desplazamiento en todas las ventanas.") : _("Vistas independientes."));
}

static void act_night(GtkToggleAction *t, gpointer d)
{
    A.night = gtk_toggle_action_get_active(t);
    pm_apply_theme();
}

static void act_language(GtkAction *a, gpointer d) { (void)a; (void)d; i18n_dialog(GTK_WINDOW(A.window)); }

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
    g_string_append_printf(s, _("%s\n%d × %d, %s, BITPIX %d\n\n"), pm_image_name(img), img->w, img->h,
                           img->nchan == 3 ? "RGB" : "monocromo", img->src_bitpix);
    for (int c = 0; c < img->nchan; c++) {
        PmStats st;
        if (pm_stats_image(img, c, &st) != 0) continue;
        if (img->nchan == 3) g_string_append_printf(s, _("Canal %s\n"), c == 0 ? "R" : c == 1 ? "G" : "B");
        g_string_append_printf(s,
            _("  píxeles válidos  %zu\n  mínimo           %.6g\n  máximo           %.6g\n"
            "  media            %.6g\n  mediana          %.6g\n  σ                %.6g\n"
            "  fondo (3σ)       %.6g ± %.5g\n%s\n"),
            st.n, st.min, st.max, st.mean, st.median, st.sigma, st.bg, st.bg_sigma,
            st.sampled ? _("  (mediana y fondo de una muestra de 1 millón de píxeles)\n") : "");
    }
    GtkWidget *dlg = gtk_message_dialog_new(GTK_WINDOW(A.window), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO,
                                            GTK_BUTTONS_CLOSE, _("Estadística de la imagen"));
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
    { "Ctrl+O", N_("Abrir imágenes FITS o BMP") },
    { "Ctrl+S", N_("Guardar como FITS") },
    { "Ctrl+E", N_("Exportar a PNG, JPG o BMP (como se ve)") },
    { "Ctrl+W", N_("Cerrar la ventana activa") },
    { "Ctrl+Q", N_("Salir") },
    { "+  −", N_("Acercar y alejar (también la rueda del mouse)") },
    { "0", N_("Ajustar la imagen a la ventana") },
    { "1  2  4", N_("Zoom 1:1, 2:1, 4:1") },
    { N_("Flechas"), N_("Desplazar la imagen") },
    { N_("Clic"), N_("Fijar la medición de la mirilla y anotarla en Fotometría") },
    { "M", N_("Medir en la mirilla (igual que el clic)") },
    { "[  ]", N_("Achicar y agrandar la apertura") },
    { "{  }", N_("Achicar y agrandar el gap (separación entre apertura y anillo)") },
    { "H", N_("Histograma automático") },
    { "A", N_("Aplicar el histograma a todas las ventanas") },
    { N_("Espacio  Tab"), N_("Ventana siguiente (blink a mano); con Mayús, la anterior") },
    { "B", N_("Blink automático de las imágenes a la vista (Esc para parar)") },
    { "C", N_("Ventanas en cascada") },
    { "T", N_("Ventanas en mosaico") },
    { "L", N_("Enlazar vistas (zoom y desplazamiento comunes)") },
    { "X", N_("Maximizar o restaurar la ventana activa") },
    { "I  R", N_("Pestañas Cabecera y Registro") },
    { "F", N_("Tabla de mediciones (calibrar ZP, exportar CSV)") },
    { "S", N_("Estadística de la imagen") },
    { "P", N_("Perfil radial de la estrella bajo el cursor (Moffat y gauss)") },
    { "O", N_("Isofotas alrededor del cursor (forma, elipticidad y ángulo por nivel)") },
    { N_("Mayús+O"), N_("Isofotas sobre toda la imagen (o quitarlas)") },
    { N_("Ctrl+Mayús+O"), N_("Mapa de isofotas (curvas de nivel con ejes; PNG, SVG o PDF)") },
    { N_("Botón derecho"), N_("Menú: perfil radial, medir, gráfico 3D, corte") },
    { N_("Arrastrar con el botón derecho"), N_("Trazar un corte de intensidad (los extremos se mueven con el izquierdo)") },
    { N_("Mayús + arrastrar botón derecho"), N_("Gráfico 3D del rectángulo") },
    { N_("Rueda sobre la lupa"), N_("Más o menos píxeles en la lupa") },
    { N_("Ctrl+L / Ctrl+K"), N_("Alinear / combinar imágenes") },
    { "Ctrl+B", N_("Calibración: Bias, Dark, Flat, Fringing y overscan") },
    { N_("Ctrl+Mayús+C"), N_("Rayos cósmicos: detectar, revisar y quitar") },
    { "Ctrl+I", N_("Operaciones entre imágenes (A, B, C…)") },
    { N_("Ctrl+Mayús+A"), N_("Transformación de escala, curvas y color de los datos") },
    { N_("Ctrl+Mayús+R"), N_("Combinar RGB / LRGB") },
    { "Ctrl+G", N_("Medir el seeing con todas las estrellas útiles") },
    { "Ctrl+U", N_("Curva de crecimiento y corrección de apertura") },
    { "Ctrl+M", N_("Análisis de magnitud límite") },
    { "Ctrl+P", N_("Resolver placa (agregar WCS)") },
    { N_("Arrastrar (izq.)"), N_("Región con estadística; un clic la borra") },
    { N_("Arrastrar (medio)"), N_("Mover la imagen") },
    { "Ctrl+R", N_("Serie de imágenes (cientos de cuadros)") },
    { "F8 (Esc)", N_("Imagen a pantalla completa") },
    { "N  F12", N_("Visión nocturna") },
    { "F11", N_("Pantalla completa") },
    { "F9", N_("Mostrar u ocultar los paneles") },
    { "F1", N_("Esta lista") },
    { N_("Doble clic en el título"), N_("Enrollar la ventana") },
};

static void act_keys(GtkAction *a, gpointer d)
{
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Teclas — Photometria"), GTK_WINDOW(A.window),
        GTK_DIALOG_DESTROY_WITH_PARENT, GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    GtkListStore *st = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    for (size_t i = 0; i < G_N_ELEMENTS(keys_help); i++) {
        GtkTreeIter it;
        gtk_list_store_append(st, &it);
        gtk_list_store_set(st, &it, 0, _(keys_help[i][0]), 1, _(keys_help[i][1]), -1);
    }
    GtkWidget *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(st));
    g_object_unref(st);
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(tv), TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv),
        gtk_tree_view_column_new_with_attributes(_("Tecla"), gtk_cell_renderer_text_new(), "text", 0, NULL));
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv),
        gtk_tree_view_column_new_with_attributes(_("Acción"), gtk_cell_renderer_text_new(), "text", 1, NULL));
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
    (void)a; (void)d;
    const AboutText t = { "photometria", "Photometria", PM_VERSION,
        "CCD image processing, photometry, light curves and digital filters",
        _("Calibración, alineado, apilado y fotometría de imágenes FITS, curvas de luz y filtros digitales.\n"
                 "\n"
                 "El nombre recuerda la Photometria de J. H. Lambert (1760).") };
    about_show(GTK_WINDOW(A.window), &t, NULL, NULL, NULL);
}

/* ---------- pestaña Fotometría ---------- */

enum { P_N, P_FILE, P_X, P_Y, P_FLUX, P_SNR, P_MAG, P_ERR, P_FWHM, P_SKY, P_CAT, P_M0, P_FILT, P_COLS };

void pm_phot_add_row(PmWin *w, const PmPhotResult *r)
{
    static int n = 0;
    PmImage *img = w->doc->img;
    char filt[32] = "";
    pm_header_get_str(img->hdr, "FILTER", filt, sizeof filt);
    double m0 = r->flux_rate > 0 ? -2.5 * log10(r->flux_rate) : NAN;
    double sc = pm_arcsec_per_px(img, NULL);
    GtkTreeIter it;
    gtk_list_store_append(A.phot_store, &it);
    gtk_list_store_set(A.phot_store, &it, P_N, ++n, P_FILE, pm_image_name(img),
                       P_X, r->x + 0.5, P_Y, r->y + 0.5, P_FLUX, r->flux, P_SNR, r->snr,
                       P_MAG, r->mag, P_ERR, r->mag_err, P_FWHM, sc > 0 ? r->fwhm * sc : r->fwhm, P_SKY, r->sky,
                       P_CAT, NAN, P_M0, m0, P_FILT, filt, -1);
    pm_status(1, _("Medición %d: centro %.2f, %.2f  flujo %.6g  SNR %.1f  m %.3f ± %.3f   (F: tabla de mediciones)"),
              n, r->x + 0.5, r->y + 0.5, r->flux, r->snr, r->mag, r->mag_err);
}

static void num_cell(GtkTreeViewColumn *c, GtkCellRenderer *cell, GtkTreeModel *m, GtkTreeIter *it, gpointer d)
{
    int col = GPOINTER_TO_INT(d);
    double v;
    gtk_tree_model_get(m, it, col, &v, -1);
    char buf[48];
    const char *fmt = (col == P_X || col == P_Y || col == P_FWHM) ? "%.2f" :
                      (col == P_MAG || col == P_ERR || col == P_CAT) ? "%.3f" : (col == P_SNR) ? "%.1f" : "%.6g";
    if (isnan(v)) snprintf(buf, sizeof buf, col == P_CAT ? "…" : "—"); else snprintf(buf, sizeof buf, fmt, v);
    g_object_set(cell, "text", buf, NULL);
}

static void cat_edited(GtkCellRendererText *cell, char *path, char *text, gpointer d)
{
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(A.phot_store), &it, path)) return;
    char *end;
    for (char *p = text; *p; p++) if (*p == ',') *p = '.';
    double v = g_ascii_strtod(text, &end);
    if (end == text) v = NAN;
    gtk_list_store_set(A.phot_store, &it, P_CAT, v, -1);
}

static void phot_recompute(void)
{
    GtkTreeIter it;
    gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(A.phot_store), &it);
    while (ok) {
        double m0;
        gtk_tree_model_get(GTK_TREE_MODEL(A.phot_store), &it, P_M0, &m0, -1);
        gtk_list_store_set(A.phot_store, &it, P_MAG, m0 + A.phot.zp, -1);
        ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(A.phot_store), &it);
    }
}

/* Estrellas de la tabla medidas en esta imagen con magnitud de catálogo:
 * x, y (memoria) y magnitud, de a tres. Devuelve cuántas. */
int pm_phot_cal_stars(const PmImage *img, double *xym, int max)
{
    GtkTreeIter it;
    int n = 0;
    const char *name = pm_image_name(img);
    if (!A.phot_store) return 0;
    for (gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(A.phot_store), &it); ok && n < max;
         ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(A.phot_store), &it)) {
        char *file;
        double x, y, cat;
        gtk_tree_model_get(GTK_TREE_MODEL(A.phot_store), &it, P_FILE, &file, P_X, &x, P_Y, &y, P_CAT, &cat, -1);
        if (file && !strcmp(file, name) && isfinite(cat)) {
            xym[3 * n] = x - 0.5;
            xym[3 * n + 1] = y - 0.5;
            xym[3 * n + 2] = cat;
            n++;
        }
        g_free(file);
    }
    return n;
}

/* ZP = promedio de (m_catálogo − m_instrumental) con rechazo a 3σ. */
static void phot_calibrate(GtkButton *b, gpointer d)
{
    double dv[512];
    char names[512][40], filt[32] = "";
    int n = 0, filt_mixed = 0;
    GtkTreeIter it;
    gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(A.phot_store), &it);
    while (ok && n < 512) {
        double cat, m0;
        int num;
        char *f;
        gtk_tree_model_get(GTK_TREE_MODEL(A.phot_store), &it, P_N, &num, P_CAT, &cat, P_M0, &m0, P_FILT, &f, -1);
        if (isfinite(cat) && isfinite(m0)) {
            dv[n] = cat - m0;
            snprintf(names[n], sizeof names[n], _("medición %d"), num);
            if (!n) snprintf(filt, sizeof filt, "%s", f ? f : "");
            else if (strcmp(filt, f ? f : "")) filt_mixed = 1;
            n++;
        }
        g_free(f);
        ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(A.phot_store), &it);
    }
    if (n == 0) {
        pm_message(GTK_MESSAGE_INFO, _("Para calibrar: medí una o más estrellas de magnitud conocida (clic sobre ellas) "
                   "y escribí su magnitud de catálogo en la columna «Cat.» de la tabla (doble clic en la celda)."));
        return;
    }
    int use[512];
    double zp = 0, sd = 0;
    int m = n;
    for (int i = 0; i < n; i++) use[i] = 1;
    for (int it2 = 0; it2 < 5; it2++) {
        double s = 0, s2 = 0;
        m = 0;
        for (int i = 0; i < n; i++) if (use[i]) { s += dv[i]; s2 += dv[i] * dv[i]; m++; }
        zp = s / m;
        sd = m > 1 ? sqrt(fmax(0, (s2 - m * zp * zp) / (m - 1))) : NAN;
        if (!(sd > 0) || m < 4) break;
        int changed = 0;
        for (int i = 0; i < n; i++) { int u = fabs(dv[i] - zp) <= 3 * sd; if (u != use[i]) { use[i] = u; changed = 1; } }
        if (!changed) break;
    }
    GString *r = g_string_new(NULL);
    g_string_append_printf(r, "ZP = %.3f", zp);
    if (m > 1) g_string_append_printf(r, _(" ± %.3f (σ) · error de la media %.3f"), sd, sd / sqrt(m));
    g_string_append_printf(r, ngettext("\n%d estrella%s\n\n", "\n%d estrellas%s\n\n", m), m, n > m ? _(" (se descartaron las marcadas)") : "");
    for (int i = 0; i < n; i++)
        g_string_append_printf(r, _("%-14s  m_cat − m_inst = %7.3f  residuo %+6.3f%s\n"), names[i], dv[i], dv[i] - zp, use[i] ? "" : "  ✗");
    if (filt_mixed) g_string_append(r, _("\nAtención: las mediciones son de filtros distintos."));
    g_string_append(r, _("\nSin corrección por extinción ni color: vale para imágenes a masa de aire parecida y en el mismo filtro."));
    GtkWidget *dlg = gtk_message_dialog_new(GTK_WINDOW(A.window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                                            _("Calibración del punto cero%s%s"), filt[0] ? _(" · filtro ") : "", filt);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dlg), "%s", r->str);
    GtkWidget *area = gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(dlg));
    GList *ch = gtk_container_get_children(GTK_CONTAINER(area));
    if (ch && ch->next) {
        PangoFontDescription *fd = pango_font_description_from_string("Monospace 8");
        gtk_widget_modify_font(GTK_WIDGET(ch->next->data), fd);
        pango_font_description_free(fd);
    }
    g_list_free(ch);
    gtk_dialog_add_buttons(GTK_DIALOG(dlg), _("Cancelar"), GTK_RESPONSE_CANCEL, _("Usar este ZP"), GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT);
    int resp = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    g_string_free(r, TRUE);
    if (resp != GTK_RESPONSE_ACCEPT) return;
    A.phot.zp = zp;
    A.cfg.zp = zp;
    A.cfg.zp_err = m > 1 ? sd / sqrt(m) : NAN;
    A.cfg.zp_n = m;
    snprintf(A.cfg.zp_filter, sizeof A.cfg.zp_filter, "%s", filt);
    pm_config_save();
    pm_mirilla_params_changed();
    phot_recompute();
    pm_mirilla_update(A.active);
    pm_log("zp.calibrate", "zp=%.4f sigma=%.4f n=%d filtro=%s", zp, sd, m, filt);
    pm_status(1, _("Punto cero calibrado: %.3f (%d estrellas, filtro %s). Las magnitudes de la mirilla ya están calibradas."),
              zp, m, filt[0] ? filt : "?");
}

static void phot_export(GtkButton *b, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Exportar mediciones (CSV)"), GTK_WINDOW(A.window),
        GTK_FILE_CHOOSER_ACTION_SAVE, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "fotometria.csv");
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        FILE *f = fopen(path, "w");
        if (!f) pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), path);
        else {
            int arcs = A.active && pm_arcsec_per_px(A.active->doc->img, NULL) > 0;
            fprintf(f, "n,archivo,filtro,x,y,flujo_adu,snr,m_inst,mag,mag_err,mag_catalogo,%s,fondo_adu,zp,r_ap,r_in,r_out\n",
                    arcs ? "fwhm_arcsec" : "fwhm_px");
            GtkTreeIter it;
            gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(A.phot_store), &it);
            while (ok) {
                int n; char *file, *filt; double x, y, fl, snr, m, e, fw, sky, cat, m0;
                gtk_tree_model_get(GTK_TREE_MODEL(A.phot_store), &it, P_N, &n, P_FILE, &file, P_X, &x, P_Y, &y,
                                   P_FLUX, &fl, P_SNR, &snr, P_MAG, &m, P_ERR, &e, P_FWHM, &fw, P_SKY, &sky,
                                   P_CAT, &cat, P_M0, &m0, P_FILT, &filt, -1);
                fprintf(f, "%d,\"%s\",\"%s\",%.3f,%.3f,%.4f,%.3f,%.5f,%.5f,%.5f,%.4f,%.3f,%.4f,%.4f,%.2f,%.2f,%.2f\n",
                        n, file, filt, x, y, fl, snr, m0, m, e, cat, fw, sky, A.phot.zp, A.phot.r_ap, A.phot.r_in, A.phot.r_out);
                g_free(file);
                g_free(filt);
                ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(A.phot_store), &it);
            }
            fclose(f);
            pm_log("phot.export", "out=%s", path);
            pm_status(1, _("Mediciones exportadas: %s"), path);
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
                                      G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_STRING);
    GtkWidget *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.phot_store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(tv), TRUE);
    const char *names[] = { "#", _("Archivo"), "X", "Y", _("Flujo"), "SNR", _("Mag"), "σ", "FWHM", _("Fondo"), _("Cat.") };
    const int order[] = { P_N, P_FILE, P_CAT, P_MAG, P_ERR, P_SNR, P_FWHM, P_X, P_Y, P_FLUX, P_SKY };
    for (size_t k = 0; k < G_N_ELEMENTS(order); k++) {
        int c = order[k];
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *col;
        if (c <= P_FILE) col = gtk_tree_view_column_new_with_attributes(names[c], r, "text", c, NULL);
        else {
            g_object_set(r, "xalign", 1.0, NULL);
            col = gtk_tree_view_column_new_with_attributes(names[c], r, NULL);
            gtk_tree_view_column_set_cell_data_func(col, r, num_cell, GINT_TO_POINTER(c), NULL);
        }
        if (c == P_CAT) {
            g_object_set(r, "editable", TRUE, NULL);
            g_signal_connect(r, "edited", G_CALLBACK(cat_edited), NULL);
            gtk_tree_view_column_set_title(col, _("Cat."));
        }
        if (c == P_FWHM) gtk_tree_view_column_set_title(col, "FWHM");
        gtk_tree_view_column_set_resizable(col, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), col);
    }
    gtk_widget_set_tooltip_text(tv, _("Cat.: magnitud de catálogo (doble clic para escribirla) · "
                                "FWHM en ″ si hay escala, si no en píxeles"));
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
    GtkWidget *ex = gtk_button_new_with_label("CSV");
    GtkWidget *cl = gtk_button_new_with_label(_("Borrar"));
    GtkWidget *zp = gtk_button_new_with_label(_("Calibrar ZP"));
    gtk_widget_set_tooltip_text(ex, _("Exportar las mediciones a CSV"));
    gtk_widget_set_tooltip_text(zp, _("Calcular el punto cero con las magnitudes de catálogo escritas en la columna Cat."));
    g_signal_connect(ex, "clicked", G_CALLBACK(phot_export), NULL);
    g_signal_connect(cl, "clicked", G_CALLBACK(phot_clear), NULL);
    g_signal_connect(zp, "clicked", G_CALLBACK(phot_calibrate), NULL);
    gtk_box_pack_end(GTK_BOX(bb), ex, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), zp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bb), cl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 0);
    return vb;
}

/* La tabla de mediciones va en una ventana aparte (F), así el panel
 * derecho queda más angosto. */
static GtkWidget *phot_win;

void pm_phot_window(void);
void pm_phot_window(void)
{
    if (!phot_win) return;
    if (!GTK_WIDGET_VISIBLE(phot_win)) {
        int x, y, w, h;
        gtk_window_get_position(GTK_WINDOW(A.window), &x, &y);
        gtk_window_get_size(GTK_WINDOW(A.window), &w, &h);
        gtk_window_move(GTK_WINDOW(phot_win), x + 10, y + h - 330);
    }
    gtk_widget_show(phot_win);
    gtk_window_present(GTK_WINDOW(phot_win));
}

static void phot_window_build(void)
{
    phot_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(phot_win), _("Mediciones — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(phot_win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(phot_win), TRUE);
    gtk_window_set_type_hint(GTK_WINDOW(phot_win), GDK_WINDOW_TYPE_HINT_UTILITY);
    gtk_window_set_default_size(GTK_WINDOW(phot_win), 640, 280);
    g_signal_connect(phot_win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *t = phot_tab();
    gtk_container_add(GTK_CONTAINER(phot_win), t);
    gtk_widget_show_all(t);
}

void pm_phot_calibrate_dialog(void);
void pm_phot_calibrate_dialog(void)
{
    pm_phot_window();
    phot_calibrate(NULL, NULL);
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
    gtk_widget_set_tooltip_text(l, _("El registro de hoy se guarda en este archivo"));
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
    pm_region_show(w);
    gboolean on = w != NULL;
    const char *need[] = { "Save", "Export", "Close", "ZoomIn", "ZoomOut", "Fit", "One", "Max", "Measure", "Stats", "AutoStretch",
                           "Radial", "FGauss", "FBox", "FMedian", "FMin", "FMax", "FHigh", "FUnsharp", "FLaplace", "FSobel", "FKernel", NULL };
    for (int i = 0; need[i]; i++) {
        GtkAction *a = gtk_action_group_get_action(A.actions, need[i]);
        if (a) gtk_action_set_sensitive(a, on);
    }
    if (!A.wins && A.mesa) gtk_widget_queue_draw(A.mesa);
    char t[400];
    if (w) snprintf(t, sizeof t, "Sculptor Photometria — %s", pm_image_name(w->doc->img));
    else snprintf(t, sizeof t, "Sculptor Photometria");
    gtk_window_set_title(GTK_WINDOW(A.window), t);
}

/* ---------- teclado ---------- */

static void act_radial(GtkAction *a, gpointer d);
static void tab(int page) { gtk_notebook_set_current_page(GTK_NOTEBOOK(A.notebook), page); }

static void bump_aperture(double d)
{
    /* El gap y el espesor del anillo se mantienen: el anillo acompaña. */
    double gap = A.phot.r_in - A.phot.r_ap, width = A.phot.r_out - A.phot.r_in;
    A.phot.r_ap = MAX(0.5, A.phot.r_ap + d);
    A.phot.r_in = A.phot.r_ap + MAX(0, gap);
    A.phot.r_out = A.phot.r_in + MAX(1, width);
    pm_mirilla_params_changed();
}

static void bump_annulus(double d)
{
    double width = A.phot.r_out - A.phot.r_in;
    A.phot.r_in = MAX(A.phot.r_ap, A.phot.r_in + d);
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
    case GDK_p: case GDK_P: act_radial(NULL, NULL); return TRUE;
    case GDK_o:
        if (w->cur_in) pm_isophote_show(w, w->cur_x, w->cur_y);
        else pm_status(1, _("Poné el cursor sobre la estrella o el objeto y apretá O (Mayús+O: isofotas en toda la imagen)."));
        return TRUE;
    case GDK_O: pm_isophote_overlay_dialog(); return TRUE;
    case GDK_b: case GDK_B: pm_blink_toggle(); return TRUE;
    case GDK_Escape:
        if (pm_blink_running()) { pm_blink_stop(); return TRUE; }
        if (A.image_only) {
            gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "ImageOnly")), FALSE);
            return TRUE;
        }
        return FALSE;
    case GDK_i: case GDK_I: tab(0); return TRUE;
    case GDK_f: case GDK_F: pm_phot_window(); return TRUE;
    case GDK_r: case GDK_R: tab(1); return TRUE;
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
    const char *t = _("Ctrl+O para abrir imágenes FITS o BMP, o arrastrarlas acá");
    cairo_text_extents_t te;
    cairo_text_extents(cr, t, &te);
    cairo_move_to(cr, (W - te.x_advance) / 2, H / 2.0);
    cairo_show_text(cr, t);
    cairo_destroy(cr);
    return FALSE;
}

/* ---------- procesar, filtros, análisis ---------- */

void pm_phot_calibrate_dialog(void);
static void act_align(GtkAction *a, gpointer d) { pm_align_dialog(); }
static void act_combine(GtkAction *a, gpointer d) { pm_combine_dialog(); }
static void act_camera(GtkAction *a, gpointer d) { pm_config_dialog(); }
static void act_calib(GtkAction *a, gpointer d) { pm_calib_window(); }
static void act_cosmic(GtkAction *a, gpointer d) { pm_cosmic_window(); }
static void act_seeing(GtkAction *a, gpointer d) { pm_seeing_dialog(); }
static void act_growth(GtkAction *a, gpointer d) { pm_growth_window(); }
static void act_limmag(GtkAction *a, gpointer d) { pm_limmag_window(); }
static void act_stdcal(GtkAction *a, gpointer d) { pm_stdcal_window(); }
static void act_solve(GtkAction *a, gpointer d) { pm_solve_dialog(); }
static void act_isov(GtkAction *a, gpointer d) { pm_isophote_overlay_dialog(); }
static void act_isomap(GtkAction *a, gpointer d) { pm_contourmap_window(); }
static void act_pixmath(GtkAction *a, gpointer d) { pm_pixmath_window(); }
static void act_adj_scale(GtkAction *a, gpointer d) { pm_adjust_window(0); }
static void act_adj_curves(GtkAction *a, gpointer d) { pm_adjust_window(1); }
static void act_adj_color(GtkAction *a, gpointer d) { pm_adjust_window(2); }
static void act_rgb(GtkAction *a, gpointer d) { pm_rgb_window(0); }
static void act_rgbalign(GtkAction *a, gpointer d) { pm_rgb_window(1); }
static void act_split(GtkAction *a, gpointer d) { pm_rgb_split_active(); }
static void act_cam(GtkAction *a, gpointer d) { pm_equipo_window(0); }
#ifndef PM_EXPERIMENTAL
#define PM_EXPERIMENTAL 0
#endif
int pm_experimental(void)
{
    static int v = -1;
    if (v < 0) {
        const char *e = g_getenv("PHOTOMETRIA_EXPERIMENTAL");
        v = (e && e[0]) ? (e[0] != '0') : PM_EXPERIMENTAL;
    }
    return v;
}

static void act_cumulo(GtkAction *a, gpointer d) { pm_cumulo_window(); }
static void act_fase(GtkAction *a, gpointer d) { pm_fase_window(NULL); }
static void act_minimos(GtkAction *a, gpointer d) { pm_minimos_window(); }
static void act_cometa(GtkAction *a, gpointer d) { pm_cometa_window(0); }
static void act_galaxia(GtkAction *a, gpointer d) { pm_galaxia_window(); }
static void act_dobles(GtkAction *a, gpointer d) { pm_dobles_window(); }
static void act_fieldmap(GtkAction *a, gpointer d) { pm_equipo_window(1); }
static void act_vignette(GtkAction *a, gpointer d) { pm_equipo_window(2); }
static void act_bands(GtkAction *a, gpointer d) { pm_bands_dialog(); }
static void act_ls(GtkAction *a, gpointer d) { pm_comet_dialog(0); }
static void act_rho(GtkAction *a, gpointer d) { pm_comet_dialog(1); }
static void act_az(GtkAction *a, gpointer d) { pm_comet_dialog(2); }
static void act_rl(GtkAction *a, gpointer d) { pm_deconv_dialog(); }
static void act_refs(GtkAction *a, gpointer d) { pm_help_refs(); }
/* La guía de uso: docs/ayuda/<idioma>.txt, metida en el programa por tools/make_help.sh. */
#include "help_text.h"
static void act_guide(GtkAction *a, gpointer d) { help_show(GTK_WINDOW(A.window), HELP_DOCS); }
static void act_series(GtkAction *a, gpointer d) { pm_series_window(); }
static void act_diffphot(GtkAction *a, gpointer d) { pm_diffphot_window(); }
static void act_phot_table(GtkAction *a, gpointer d) { pm_phot_window(); }
static void act_calzp(GtkAction *a, gpointer d) { pm_phot_calibrate_dialog(); }
static void act_radial(GtkAction *a, gpointer d)
{
    PmWin *w = A.active;
    if (!w) return;
    if (!w->cur_in) { pm_status(1, _("Poné el cursor sobre una estrella y apretá P (o clic derecho → Perfil radial).")); return; }
    pm_radial_show(w, w->cur_x, w->cur_y);
}
#define FILTER_ACT(name, type) static void name(GtkAction *a, gpointer d) { pm_filter_dialog(type); }
FILTER_ACT(act_f_gauss, 0)
FILTER_ACT(act_f_box, 1)
FILTER_ACT(act_f_median, 2)
FILTER_ACT(act_f_min, 3)
FILTER_ACT(act_f_max, 4)
FILTER_ACT(act_f_high, 5)
FILTER_ACT(act_f_unsharp, 6)
FILTER_ACT(act_f_laplace, 7)
FILTER_ACT(act_f_sobel, 8)
FILTER_ACT(act_f_kernel, 9)

static void act_image_only(GtkToggleAction *t, gpointer d)
{
    A.image_only = gtk_toggle_action_get_active(t);
    GtkWidget *hide[] = { A.menubar, A.toolbar, A.left_panel, A.right_panel, A.status[0] ? gtk_widget_get_parent(gtk_widget_get_parent(A.status[0])) : NULL };
    for (size_t i = 0; i < G_N_ELEMENTS(hide); i++) {
        if (!hide[i]) continue;
        if (A.image_only) gtk_widget_hide(hide[i]); else gtk_widget_show(hide[i]);
    }
    if (A.image_only) gtk_window_fullscreen(GTK_WINDOW(A.window));
    else if (!A.fullscreen) gtk_window_unfullscreen(GTK_WINDOW(A.window));
    if (A.active) {
        while (gtk_events_pending()) gtk_main_iteration();
        pm_mdi_maximize(A.active, A.image_only);
        if (A.image_only) pm_status(1, _("Imagen a pantalla completa. F8 o Esc para volver."));
    }
}

/* ---------- construcción ---------- */

static void act_hdrfix(GtkAction *a, gpointer d) { (void)a; (void)d; pm_hdrfix_window(); }

static const GtkActionEntry entries[] = {
    { "FileMenu", NULL, N_("_Archivo"), NULL, NULL, NULL },
    { "ViewMenu", NULL, N_("_Ver"), NULL, NULL, NULL },
    { "AnalyzeMenu", NULL, N_("A_nalizar"), NULL, NULL, NULL },
    { "WindowMenu", NULL, N_("Ve_ntana"), NULL, NULL, NULL },
    { "ProcessMenu", NULL, N_("_Procesar"), NULL, NULL, NULL },
    { "CalibMenu", NULL, N_("_Calibración"), NULL, NULL, NULL },
    { "Calib", "pm-calib", N_("_Calibrar imágenes…"), "<control>B", N_("Bias, Dark, Flat, Fringing y overscan: masters y calibración de las Light (Ctrl+B)"), G_CALLBACK(act_calib) },
    { "Cosmic", NULL, N_("_Rayos cósmicos…"), "<control><shift>C", N_("Detectar los rayos cósmicos de la imagen activa, revisarlos uno por uno y quitarlos (Ctrl+Mayús+C)"), G_CALLBACK(act_cosmic) },
    { "PhotTable", NULL, N_("_Tabla de mediciones"), NULL, N_("Las mediciones fijadas con clic; calibrar ZP y exportar CSV (F)"), G_CALLBACK(act_phot_table) },
    { "FilterMenu", NULL, N_("_Filtros"), NULL, NULL, NULL },
    { "ImageMenu", NULL, N_("_Imagen"), NULL, NULL, NULL },
    { "PixMath", NULL, N_("_Operaciones entre imágenes…"), "<control>I", N_("Sumar, restar, multiplicar, dividir, normalizar… con una cuenta escrita entre las imágenes abiertas (Ctrl+I)"), G_CALLBACK(act_pixmath) },
    { "AdjScale", NULL, N_("Transformación de _escala…"), "<control><shift>A", N_("Cambiar los datos con una escala lineal, logarítmica, potencia, exponencial, asinh, tonos medios o ecualización (Ctrl+Mayús+A)"), G_CALLBACK(act_adj_scale) },
    { "AdjCurves", NULL, N_("_Curvas…"), NULL, N_("Curvas suaves o a trazos, por canal, sobre el histograma"), G_CALLBACK(act_adj_curves) },
    { "AdjColor", NULL, N_("_Brillo, contraste y saturación…"), NULL, N_("Brillo, contraste, balance de color, saturación y niveles de salida"), G_CALLBACK(act_adj_color) },
    { "RgbCombine", NULL, N_("Combinar _RGB / LRGB…"), "<control><shift>R", N_("Imágenes de filtros R, G, B (y L) en una imagen color, con alineado estimado y balance con las estrellas (Ctrl+Mayús+R)"), G_CALLBACK(act_rgb) },
    { "RgbAlign", NULL, N_("_Alinear los canales RGB…"), NULL, N_("Corregir la dispersión atmosférica de una imagen color: R y B corridos para coincidir con G"), G_CALLBACK(act_rgbalign) },
    { "RgbSplit", NULL, N_("_Separar canales"), NULL, N_("Una imagen color en tres imágenes R, G y B"), G_CALLBACK(act_split) },
    { "Align", "pm-align", N_("_Alinear imágenes…"), "<control>L", N_("Alinear por estrellas, por un punto marcado, siguiendo un objeto o por centro de brillo (Ctrl+L)"), G_CALLBACK(act_align) },
    { "Seeing", "pm-seeing", N_("Medir _seeing…"), "<control>G", N_("FWHM del perfil promedio de todas las estrellas útiles, en segundos de arco (Ctrl+G)"), G_CALLBACK(act_seeing) },
    { "Growth", NULL, N_("Curva de _crecimiento…"), "<control>U", N_("Flujo encerrado según el radio de apertura: pérdida, corrección de apertura y radio de SNR máxima (Ctrl+U)"), G_CALLBACK(act_growth) },
    { "LimMag", NULL, N_("Análisis de _magnitud límite…"), "<control>M", N_("Cuentas de estrellas por magnitud, completitud, SNR y brillo del cielo, calibrado con estrellas del campo (Ctrl+M)"), G_CALLBACK(act_limmag) },
    { "DiffPhot", "pm-lightcurve", N_("_Fotometría diferencial…"), "<control>D", N_("Curva de luz de variables sobre una serie: marcar las estrellas una vez, revisar cuadro a cuadro y medir todo sin cargar las imágenes (Ctrl+D)"), G_CALLBACK(act_diffphot) },
    { "Series", "pm-series", N_("_Serie de imágenes…"), "<control>R", N_("Cientos de cuadros sin cargarlos: alineado sin remuestrear, calidad, película y exclusión (Ctrl+R)"), G_CALLBACK(act_series) },
    { "Combine", "pm-combine", N_("_Combinar imágenes…"), "<control>K", N_("Media, mediana, suma o sigma-clip de imágenes alineadas (Ctrl+K)"), G_CALLBACK(act_combine) },
    { "FGauss", NULL, N_("_Gaussiano (paso bajo)…"), NULL, NULL, G_CALLBACK(act_f_gauss) },
    { "FBox", NULL, N_("Media _móvil…"), NULL, NULL, G_CALLBACK(act_f_box) },
    { "FMedian", NULL, N_("_Mediana…"), NULL, N_("Quita píxeles calientes y rayos cósmicos"), G_CALLBACK(act_f_median) },
    { "FMin", NULL, N_("Mín_imo (erosión)…"), NULL, NULL, G_CALLBACK(act_f_min) },
    { "FMax", NULL, N_("Má_ximo (dilatación)…"), NULL, NULL, G_CALLBACK(act_f_max) },
    { "FHigh", NULL, N_("_Paso alto…"), NULL, N_("Original menos gaussiano: quita gradientes y fondo"), G_CALLBACK(act_f_high) },
    { "FUnsharp", NULL, N_("Máscara de _enfoque…"), NULL, NULL, G_CALLBACK(act_f_unsharp) },
    { "FLaplace", NULL, N_("_Laplaciano"), NULL, NULL, G_CALLBACK(act_f_laplace) },
    { "FSobel", NULL, N_("_Sobel (bordes)"), NULL, NULL, G_CALLBACK(act_f_sobel) },
    { "FKernel", NULL, N_("_Kernel del usuario…"), NULL, N_("Convolución con una matriz escrita a mano"), G_CALLBACK(act_f_kernel) },
    { "Radial", NULL, N_("_Perfil radial en la mirilla"), NULL, N_("Perfil radial con ajuste de Moffat y gauss (P)"), G_CALLBACK(act_radial) },
    { "CalZP", NULL, N_("_Calibrar el punto cero…"), NULL, N_("Magnitudes calibradas a partir de estrellas de catálogo"), G_CALLBACK(act_calzp) },
    { "HdrFix", NULL, N_("Sanear las _cabeceras FITS…"), NULL, N_("Completar y corregir las palabras clave de las imágenes abiertas y de la serie: fecha, hora, masa de aire, sitio, cámara…"), G_CALLBACK(act_hdrfix) },
    { "Cluster", NULL, N_("Cúmulo: diagrama _color-magnitud…"), NULL, N_("Fotometría de todas las estrellas en varios filtros, calibración con APASS o una tabla, isocrona, perfil de King y función de luminosidad"), G_CALLBACK(act_cumulo) },
    { "PhaseCurve", NULL, N_("Curva de _fase de asteroides…"), NULL, N_("Una magnitud por noche, magnitud reducida y ajuste H, G, H, G12* o H, G1, G2 con intervalos del 95 %"), G_CALLBACK(act_fase) },
    { "Minima", NULL, N_("Variables: _mínimos y O−C…"), NULL, N_("Tiempos de mínimo por Kwee y van Woerden, diagrama O−C con efeméride lineal o cuadrática, temperatura y distancia"), G_CALLBACK(act_minimos) },
    { "CometPhys", NULL, N_("C_ometa: coma, cola y estallidos…"), NULL, N_("Pendiente del perfil de la coma, producción de polvo, ángulo de la cola y de los chorros frente al antisolar, período por chorros y estallidos"), G_CALLBACK(act_cometa) },
    { "Galaxy", NULL, N_("_Galaxia: isofotas y perfil…"), NULL, N_("Isofotas elípticas, perfil en mag/″², Sérsic o bulbo + disco, radio efectivo, Petrosian, concentración, y el modelo y el residuo"), G_CALLBACK(act_galaxia) },
    { "Doubles", NULL, N_("Estrellas _dobles: speckle…"), NULL, N_("Separación, ángulo de posición y Δm de estrellas dobles por interferometría speckle o medición directa, con calibración por deriva"), G_CALLBACK(act_dobles) },
    { "EquipMenu", NULL, N_("_Equipo"), NULL, NULL, NULL },
    { "CamChar", NULL, N_("Caracterizar la _cámara…"), NULL, N_("Ganancia, ruido de lectura, linealidad, saturación y corriente oscura con flats, bias y darks"), G_CALLBACK(act_cam) },
    { "FieldMap", NULL, N_("Mapa de _FWHM en el campo…"), NULL, N_("Cómo cambian el FWHM y la elipticidad en el campo: inclinación del sensor, colimación, curvatura"), G_CALLBACK(act_fieldmap) },
    { "Vignette", NULL, N_("Mapa de _viñeteo…"), NULL, N_("Cuánta luz llega a cada parte del campo, a partir de un flat"), G_CALLBACK(act_vignette) },
    { "Camera", NULL, N_("_Telescopio, cámara y escala…"), NULL, N_("Focal, píxel o escala directa en ″/px; ganancia, ruido de lectura, saturación"), G_CALLBACK(act_camera) },
    { "HelpMenu", NULL, N_("Ay_uda"), NULL, NULL, NULL },
    { "Open", GTK_STOCK_OPEN, N_("_Abrir…"), "<control>O", N_("Abrir imágenes FITS o BMP (Ctrl+O)"), G_CALLBACK(act_open) },
    { "Save", GTK_STOCK_SAVE_AS, N_("_Guardar como FITS…"), "<control>S", N_("Guardar la imagen activa como FITS (Ctrl+S)"), G_CALLBACK(act_save) },
    { "Export", GTK_STOCK_CONVERT, N_("_Exportar imagen…"), "<control>E", N_("Exportar a PNG, JPG o BMP tal como se ve (Ctrl+E)"), G_CALLBACK(act_export) },
    { "Close", GTK_STOCK_CLOSE, N_("_Cerrar ventana"), "<control>W", N_("Cerrar la ventana activa (Ctrl+W)"), G_CALLBACK(act_close) },
    { "Quit", GTK_STOCK_QUIT, N_("_Salir"), "<control>Q", NULL, G_CALLBACK(act_quit) },
    { "ZoomIn", GTK_STOCK_ZOOM_IN, N_("_Acercar"), NULL, N_("Acercar (+)"), G_CALLBACK(act_zoom_in) },
    { "ZoomOut", GTK_STOCK_ZOOM_OUT, N_("A_lejar"), NULL, N_("Alejar (−)"), G_CALLBACK(act_zoom_out) },
    { "Fit", GTK_STOCK_ZOOM_FIT, N_("Ajustar a la _ventana"), NULL, N_("Ajustar a la ventana (0)"), G_CALLBACK(act_fit) },
    { "One", GTK_STOCK_ZOOM_100, N_("Zoom _1:1"), NULL, N_("Zoom 1:1 (1)"), G_CALLBACK(act_one) },
    { "AutoStretch", NULL, N_("_Histograma automático"), NULL, N_("Histograma automático (H)"), G_CALLBACK(act_auto) },
    { "Measure", NULL, N_("_Medir en la mirilla"), NULL, N_("Fijar la medición donde está el cursor (M o clic)"), G_CALLBACK(act_measure) },
    { "Stats", NULL, N_("_Estadística de la imagen"), NULL, N_("Estadística completa (S)"), G_CALLBACK(act_stats) },
    { "Cascade", "pm-cascade", N_("_Cascada"), NULL, N_("Ventanas en cascada (C)"), G_CALLBACK(act_cascade) },
    { "Tile", "pm-tile", N_("_Mosaico"), NULL, N_("Ventanas en mosaico (T)"), G_CALLBACK(act_tile) },
    { "TileH", NULL, N_("Mosaico _horizontal"), NULL, N_("Todas en una fila"), G_CALLBACK(act_tile_h) },
    { "TileV", NULL, N_("Mosaico _vertical"), NULL, N_("Todas en una columna"), G_CALLBACK(act_tile_v) },
    { "Max", NULL, N_("Ma_ximizar o restaurar"), NULL, N_("Maximizar en la mesa (X)"), G_CALLBACK(act_max) },
    { "Next", GTK_STOCK_GO_FORWARD, N_("_Siguiente"), NULL, N_("Ventana siguiente: blink a mano (Espacio o Tab)"), G_CALLBACK(act_next) },
    { "BlinkSpeedMenu", NULL, N_("_Velocidad del blink"), NULL, NULL, NULL },
    { "BlinkInterval", NULL, N_("_Intervalo del blink…"), NULL, N_("Cada cuánto cambia la imagen a 1× (por defecto 500 ms)"), G_CALLBACK(act_blink_interval) },
    { "Prev", GTK_STOCK_GO_BACK, N_("_Anterior"), NULL, N_("Ventana anterior (Mayús+Tab)"), G_CALLBACK(act_prev) },
    { "Guide", GTK_STOCK_HELP, N_("_Guía de uso"), NULL, NULL, G_CALLBACK(act_guide) },
    { "Keys", NULL, N_("_Teclas"), "F1", N_("Lista de teclas (F1)"), G_CALLBACK(act_keys) },
    { "Refs", NULL, N_("_Referencias y métodos"), "<shift>F1", N_("Libros, artículos y nombres de los métodos de cada operación"), G_CALLBACK(act_refs) },
    { "IsoView", NULL, N_("_Isofotas sobre la imagen…"), NULL, N_("Curvas de nivel en toda la imagen activa (Mayús+O)"), G_CALLBACK(act_isov) },
    { "IsoMap", NULL, N_("_Mapa de isofotas…"), "<control><shift>O", N_("La imagen como curvas de nivel con ejes y leyenda; se guarda en PNG, SVG o PDF (Ctrl+Mayús+O)"), G_CALLBACK(act_isomap) },
    { "FBands", NULL, N_("Isofotas en _bandas…"), NULL, N_("Imagen en escalones de brillo (niveles logarítmicos o lineales)"), G_CALLBACK(act_bands) },
    { "FLS", NULL, N_("_Larson-Sekanina (gradiente rotacional)…"), NULL, N_("Chorros y estructura de cometas alrededor del núcleo"), G_CALLBACK(act_ls) },
    { "FRho", NULL, N_("Normalización 1/_ρ…"), NULL, N_("Multiplica por la distancia al núcleo (comas)"), G_CALLBACK(act_rho) },
    { "FAz", NULL, N_("División por el perfil _azimutal…"), NULL, N_("Asimetrías de una coma respecto de su promedio por anillos"), G_CALLBACK(act_az) },
    { "FRL", NULL, N_("_Deconvolución Richardson-Lucy…"), NULL, N_("Recuperar resolución con una PSF conocida (no para medir)"), G_CALLBACK(act_rl) },
    { "Solve", "pm-plate", N_("Resolver _placa (WCS)…"), "<control>P", N_("Astrometría de la imagen con Gaia DR3 (reducción de Astrometria): agrega el WCS a la cabecera (Ctrl+P)"), G_CALLBACK(act_solve) },
    { "StdCal", NULL, N_("Calibración fotométrica _estándar…"), NULL, N_("Coeficientes de extinción, transformación y puntos cero con estándares: un campo a varias alturas o varios campos"), G_CALLBACK(act_stdcal) },
    { "Language", NULL, N_("_Idioma…"), NULL, N_("El idioma de las aplicaciones de Sculptor Astro Soft"), G_CALLBACK(act_language) },
    { "About", GTK_STOCK_ABOUT, N_("_Acerca de Photometria"), NULL, NULL, G_CALLBACK(act_about) },
};

static const GtkToggleActionEntry toggles[] = {
    { "Night", "pm-night", N_("Visión _nocturna"), "F12", N_("Rojo sobre negro en toda la aplicación (N o F12)"), G_CALLBACK(act_night), FALSE },
    { "Classic", NULL, N_("Tema _clásico Unix"), NULL, N_("Aspecto gris tipo Motif / Window Maker"), G_CALLBACK(act_classic), FALSE },
    { "Fullscreen", NULL, N_("_Pantalla completa"), "F11", NULL, G_CALLBACK(act_fullscreen), FALSE },
    { "Panels", NULL, N_("_Paneles laterales"), "F9", NULL, G_CALLBACK(act_panels), TRUE },
    { "ImageOnly", NULL, N_("_Imagen a pantalla completa"), "F8", N_("Solo la imagen activa, ocupando toda la pantalla (F8; Esc para volver)"), G_CALLBACK(act_image_only), FALSE },
    { "Blink", "pm-blink", N_("_Blink"), NULL, N_("Recorrer las imágenes a la vista, todas en el mismo lugar (B; Esc para parar)"), G_CALLBACK(act_blink), FALSE },
    { "Link", "pm-link", N_("_Enlazar vistas"), NULL, N_("Zoom y desplazamiento comunes a todas las ventanas (L)"), G_CALLBACK(act_link), FALSE },
};

static const GtkRadioActionEntry speeds[] = {
    { "Speed1", NULL, N_("_1× (normal)"), NULL, N_("Una imagen por intervalo"), 0 },
    { "Speed2", NULL, "_2×", NULL, NULL, 1 },
    { "Speed5", NULL, "_5×", NULL, NULL, 2 },
    { "Speed10", NULL, "1_0×", NULL, NULL, 3 },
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
"   <separator/><menuitem action='AutoStretch'/><menuitem action='IsoView'/><menuitem action='IsoMap'/>"
"   <separator/><menuitem action='Night'/><menuitem action='Classic'/><menuitem action='Language'/><menuitem action='Panels'/><menuitem action='Fullscreen'/><menuitem action='ImageOnly'/>"
"  </menu>"
"  <menu action='AnalyzeMenu'>"
"   <menuitem action='Measure'/><menuitem action='PhotTable'/><menuitem action='Radial'/><menuitem action='Stats'/>"
"   <separator/><menuitem action='Solve'/><separator/><menuitem action='CalZP'/><menuitem action='Camera'/><menuitem action='HdrFix'/>"
"   <separator/><menuitem action='Cluster'/><menuitem action='PhaseCurve'/><menuitem action='Minima'/><menuitem action='CometPhys'/><menuitem action='Galaxy'/><menuitem action='Doubles'/><menu action='EquipMenu'><menuitem action='CamChar'/><menuitem action='FieldMap'/><menuitem action='Vignette'/></menu>"
"  </menu>"
"  <menu action='CalibMenu'>"
"   <menuitem action='Calib'/><menuitem action='Cosmic'/><separator/><menuitem action='StdCal'/>"
"  </menu>"
"  <menu action='ProcessMenu'>"
"   <menuitem action='Align'/><menuitem action='Combine'/><separator/><menuitem action='Series'/><menuitem action='DiffPhot'/><separator/><menuitem action='Seeing'/><menuitem action='Growth'/><menuitem action='LimMag'/>"
"  </menu>"
"  <menu action='ImageMenu'>"
"   <menuitem action='PixMath'/>"
"   <separator/><menuitem action='AdjScale'/><menuitem action='AdjCurves'/><menuitem action='AdjColor'/>"
"   <separator/><menuitem action='RgbCombine'/><menuitem action='RgbAlign'/><menuitem action='RgbSplit'/>"
"  </menu>"
"  <menu action='FilterMenu'>"
"   <menuitem action='FGauss'/><menuitem action='FBox'/><menuitem action='FMedian'/>"
"   <menuitem action='FMin'/><menuitem action='FMax'/><separator/>"
"   <menuitem action='FHigh'/><menuitem action='FUnsharp'/><menuitem action='FLaplace'/><menuitem action='FSobel'/>"
"   <separator/><menuitem action='FKernel'/>"
"   <separator/><menuitem action='FBands'/>"
"   <separator/><menuitem action='FLS'/><menuitem action='FRho'/><menuitem action='FAz'/>"
"   <separator/><menuitem action='FRL'/>"
"  </menu>"
"  <menu action='WindowMenu'>"
"   <menuitem action='Cascade'/><menuitem action='Tile'/><menuitem action='TileH'/><menuitem action='TileV'/>"
"   <separator/><menuitem action='Max'/><menuitem action='Link'/>"
"   <separator/><menuitem action='Next'/><menuitem action='Prev'/><menuitem action='Blink'/>"
"   <menu action='BlinkSpeedMenu'><menuitem action='Speed1'/><menuitem action='Speed2'/><menuitem action='Speed5'/><menuitem action='Speed10'/></menu>"
"   <menuitem action='BlinkInterval'/>"
"  </menu>"
"  <menu action='HelpMenu'><menuitem action='Guide'/><menuitem action='Keys'/><menuitem action='Refs'/><separator/><menuitem action='About'/></menu>"
" </menubar>"
" <toolbar name='Tools'>"
"  <toolitem action='Open'/><toolitem action='Save'/><toolitem action='Export'/><separator/>"
"  <toolitem action='ZoomIn'/><toolitem action='ZoomOut'/><toolitem action='Fit'/><toolitem action='One'/><separator/>"
"  <toolitem action='Cascade'/><toolitem action='Tile'/><toolitem action='Link'/><separator/><toolitem action='Prev'/><toolitem action='Next'/><toolitem action='Blink'/><separator/>"
"  <toolitem action='Calib'/><toolitem action='Align'/><toolitem action='Combine'/><toolitem action='Series'/><toolitem action='DiffPhot'/><separator/>"
"  <toolitem action='Seeing'/><toolitem action='Solve'/><separator/>"
"  <toolitem action='Night'/>"
" </toolbar>"
"</ui>";

/* La primera vez que el panel derecho tiene tamaño: mirilla e histograma
 * enteros si entran, dejando al menos 170 px para las pestañas. */
static void on_rpaned_size(GtkWidget *p, GtkAllocation *a, gpointer d)
{
    static int done;
    if (done || a->height < 100) return;
    done = 1;
    GtkWidget *top = g_object_get_data(G_OBJECT(p), "top");
    GtkRequisition rq;
    gtk_widget_size_request(top, &rq);
    gtk_paned_set_position(GTK_PANED(p), MAX(150, MIN(rq.height + 4, a->height - 170)));
}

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
    gtk_window_set_title(GTK_WINDOW(A.window), "Sculptor Photometria");
    {
        GdkScreen *scr = gdk_screen_get_default();
        int sw = gdk_screen_get_width(scr), sh = gdk_screen_get_height(scr);
        gtk_window_set_default_size(GTK_WINDOW(A.window), MIN(1360, sw * 95 / 100), MIN(980, sh * 90 / 100));
    }
    g_signal_connect(A.window, "delete-event", G_CALLBACK(on_delete), NULL);
    g_signal_connect(A.window, "key-press-event", G_CALLBACK(on_key), NULL);

    pm_icons_init();
    A.actions = gtk_action_group_new("pm");
    gtk_action_group_set_translation_domain(A.actions, GETTEXT_PACKAGE);
    gtk_action_group_add_actions(A.actions, entries, G_N_ELEMENTS(entries), NULL);
    gtk_action_group_add_toggle_actions(A.actions, toggles, G_N_ELEMENTS(toggles), NULL);
    gtk_action_group_add_radio_actions(A.actions, speeds, G_N_ELEMENTS(speeds), A.blink_speed, G_CALLBACK(act_speed), NULL);
    A.ui = gtk_ui_manager_new();
    gtk_ui_manager_insert_action_group(A.ui, A.actions, 0);
    gtk_ui_manager_add_ui_from_string(A.ui, ui_xml, -1, NULL);
    gtk_window_add_accel_group(GTK_WINDOW(A.window), gtk_ui_manager_get_accel_group(A.ui));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Night"), _("Nocturna"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Link"), _("Enlazar"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Save"), _("Guardar"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Export"), _("Exportar"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Open"), _("Abrir"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Fit"), _("Ajustar"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "One"), "1:1");
    GtkWidget *vb = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(A.window), vb);
    A.menubar = gtk_ui_manager_get_widget(A.ui, "/Menu");
    A.toolbar = gtk_ui_manager_get_widget(A.ui, "/Tools");
    /* Solo íconos, con el nombre en el tooltip, como Astrometria; en visión
     * nocturna, solo texto (los íconos de color arruinan el rojo). */
    sculptor_toolbar_apply(A.toolbar, A.night);
    {   /* La velocidad del blink, justo después de su botón (como en Astrometria). */
        GtkToolItem *ti = pm_blink_speed_item();
        GtkWidget *bi = gtk_ui_manager_get_widget(A.ui, "/Tools/Blink");
        int at = bi ? gtk_toolbar_get_item_index(GTK_TOOLBAR(A.toolbar), GTK_TOOL_ITEM(bi)) + 1 : -1;
        gtk_toolbar_insert(GTK_TOOLBAR(A.toolbar), ti, at);
    }
    /* Los botones de la barra no toman el foco del teclado (como en las
     * aplicaciones clásicas): así Enter y Espacio siguen yendo a la imagen. */
    {
        int n = gtk_toolbar_get_n_items(GTK_TOOLBAR(A.toolbar));
        for (int i = 0; i < n; i++) {
            GtkToolItem *ti = gtk_toolbar_get_nth_item(GTK_TOOLBAR(A.toolbar), i);
            GtkWidget *ch = gtk_bin_get_child(GTK_BIN(ti));
            if (ch) GTK_WIDGET_UNSET_FLAGS(ch, GTK_CAN_FOCUS);
        }
    }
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
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(_("Imagen"), r, "text", S_NAME, NULL);
        gtk_tree_view_column_set_expand(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(A.session), c);
        GtkCellRenderer *r2 = gtk_cell_renderer_text_new();
        g_object_set(r2, "foreground", "#707070", "scale", 0.85, NULL);
        gtk_tree_view_append_column(GTK_TREE_VIEW(A.session),
            gtk_tree_view_column_new_with_attributes(_("Info"), r2, "text", S_INFO, NULL));
    }
    g_signal_connect(A.session, "row-activated", G_CALLBACK(on_session_activate), NULL);
    g_signal_connect(A.session, "button-press-event", G_CALLBACK(on_session_button), NULL);
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(A.session)), GTK_SELECTION_MULTIPLE);
    gtk_widget_set_has_tooltip(A.session, TRUE);
    g_signal_connect(A.session, "query-tooltip", G_CALLBACK(session_tooltip), NULL);
    GtkWidget *ssw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(ssw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(ssw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(ssw), A.session);
    A.left_panel = framed(_("Sesión"), ssw);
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
    gtk_box_pack_start(GTK_BOX(rtop), framed(_("Mirilla"), pm_mirilla_new()), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rtop), framed(_("Histograma"), pm_histo_new()), TRUE, TRUE, 0);
    A.notebook = gtk_notebook_new();
    gtk_notebook_append_page(GTK_NOTEBOOK(A.notebook), pm_headedit_new(), gtk_label_new(_("Cabecera")));
    gtk_notebook_append_page(GTK_NOTEBOOK(A.notebook), log_tab(), gtk_label_new(_("Registro")));
    /* El panel derecho se puede achicar: mirilla e histograma van en una
     * ventana con barra de desplazamiento, así la ventana principal no
     * impone una altura mínima mayor que la pantalla. */
    GtkWidget *rsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(rsw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(rsw), rtop);
    gtk_viewport_set_shadow_type(GTK_VIEWPORT(gtk_bin_get_child(GTK_BIN(rsw))), GTK_SHADOW_NONE);
    {
        GtkRequisition rq;
        gtk_widget_size_request(rtop, &rq);
        gtk_widget_set_size_request(rsw, -1, MIN(rq.height, 200));
    }
    GtkWidget *rpaned = gtk_vpaned_new();
    gtk_paned_pack1(GTK_PANED(rpaned), rsw, TRUE, TRUE);
    gtk_paned_pack2(GTK_PANED(rpaned), A.notebook, TRUE, TRUE);
    gtk_widget_set_size_request(A.notebook, -1, 120);
    g_object_set_data(G_OBJECT(rpaned), "top", rtop);
    A.right_panel = rpaned;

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

    phot_window_build();
    pm_log_set_listener(log_listener, NULL);
    pm_apply_theme();
    gtk_widget_show_all(A.window);
    if (!pm_experimental()) {
        /* Versión alfa: estas ventanas quedan en el código, pero fuera del menú hasta probarlas mejor.
         * Después de show_all, que mostraría también los elementos ocultos. */
        static const char *const exp_actions[] = { "Cluster", "Minima", "Doubles" };
        for (size_t i = 0; i < G_N_ELEMENTS(exp_actions); i++) {
            GtkAction *ea = gtk_action_group_get_action(A.actions, exp_actions[i]);
            if (ea) { gtk_action_set_visible(ea, FALSE); gtk_action_set_sensitive(ea, FALSE); }
        }
    }
    g_signal_connect(rpaned, "size-allocate", G_CALLBACK(on_rpaned_size), NULL);
    pm_active_changed();
}
