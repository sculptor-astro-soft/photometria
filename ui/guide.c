/* guide.c (help.c in the other apps; here help.c was taken by the references) — the «Guía de uso» window of the desktop apps of Sculptor Astro Soft (the same file in every app). */
#include "help.h"
#include "i18n.h"
#include <string.h>

static GtkWidget *help_win;   /* one guide open at a time */

/* The guide in the language in use, else English, else Spanish, else the first one. */
static const char *pick(const HelpDoc *docs) {
    const char *want[] = { i18n_lang(), "en", "es" };
    for (size_t w = 0; w < G_N_ELEMENTS(want); w++)
        for (const HelpDoc *d = docs; d->lang; d++)
            if (!strcmp(d->lang, want[w])) return d->text;
    return docs->lang ? docs->text : "";
}

/* Inserts a line with its tag, turning **bold** and `code` into their tags. */
static void insert_inline(GtkTextBuffer *b, GtkTextIter *it, const char *s, const char *base) {
    const char *p = s;
    while (*p) {
        const char *bold = strstr(p, "**"), *code = strchr(p, '`');
        const char *next = bold && (!code || bold < code) ? bold : code;
        if (!next) { gtk_text_buffer_insert_with_tags_by_name(b, it, p, -1, base, NULL); break; }
        if (next > p) gtk_text_buffer_insert_with_tags_by_name(b, it, p, (gint)(next - p), base, NULL);
        const char *mark = next == bold ? "**" : "`";
        size_t ml = strlen(mark);
        const char *end = strstr(next + ml, mark);
        if (!end) { gtk_text_buffer_insert_with_tags_by_name(b, it, next, -1, base, NULL); break; }
        gtk_text_buffer_insert_with_tags_by_name(b, it, next + ml, (gint)(end - next - ml), base,
                                                 next == bold ? "bold" : "code", NULL);
        p = end + ml;
    }
}

static void on_section(GtkTreeSelection *sel, GtkTextView *tv) {
    GtkTreeModel *m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(sel, &m, &it)) return;
    char *name;
    gtk_tree_model_get(m, &it, 1, &name, -1);
    GtkTextMark *mk = gtk_text_buffer_get_mark(gtk_text_view_get_buffer(tv), name);
    if (mk) gtk_text_view_scroll_to_mark(tv, mk, 0.0, TRUE, 0.0, 0.0);
    g_free(name);
}

static void on_destroy(GtkWidget *w, gpointer d) { (void)w; (void)d; help_win = NULL; }

void help_show(GtkWindow *parent, const HelpDoc *docs) {
    if (help_win) { gtk_window_present(GTK_WINDOW(help_win)); return; }

    help_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_transient_for(GTK_WINDOW(help_win), parent);
    gtk_window_set_default_size(GTK_WINDOW(help_win), 860, 620);
    gtk_window_set_position(GTK_WINDOW(help_win), GTK_WIN_POS_CENTER_ON_PARENT);
    g_signal_connect(help_win, "destroy", G_CALLBACK(on_destroy), NULL);

    GtkWidget *vb = gtk_vbox_new(FALSE, 6), *pan = gtk_hpaned_new();
    gtk_container_set_border_width(GTK_CONTAINER(vb), 8);
    gtk_container_add(GTK_CONTAINER(help_win), vb);
    gtk_box_pack_start(GTK_BOX(vb), pan, TRUE, TRUE, 0);

    /* the text */
    GtkWidget *tv = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 14);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(tv), 14);
    gtk_text_view_set_pixels_below_lines(GTK_TEXT_VIEW(tv), 2);
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_create_tag(b, "p", "pixels-below-lines", 8, NULL);
    gtk_text_buffer_create_tag(b, "h1", "weight", PANGO_WEIGHT_BOLD, "scale", PANGO_SCALE_XX_LARGE,
                               "foreground", "#B8902F", "pixels-below-lines", 10, NULL);
    gtk_text_buffer_create_tag(b, "h2", "weight", PANGO_WEIGHT_BOLD, "scale", PANGO_SCALE_LARGE,
                               "foreground", "#B8902F", "pixels-above-lines", 14, "pixels-below-lines", 6, NULL);
    gtk_text_buffer_create_tag(b, "li", "left-margin", 34, "indent", -14, "pixels-below-lines", 3, NULL);
    gtk_text_buffer_create_tag(b, "bold", "weight", PANGO_WEIGHT_BOLD, NULL);
    gtk_text_buffer_create_tag(b, "code", "family", "Monospace", NULL);

    /* the index */
    GtkListStore *idx = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);

    GtkTextIter it;
    gtk_text_buffer_get_end_iter(b, &it);
    char **lines = g_strsplit(pick(docs), "\n", -1);
    GString *para = g_string_new(NULL);
    int nsec = 0;
    const char *title = NULL;
#define FLUSH() do { if (para->len) { insert_inline(b, &it, para->str, "p"); \
                     gtk_text_buffer_insert(b, &it, "\n", -1); g_string_truncate(para, 0); } } while (0)
    for (char **l = lines; *l; l++) {
        char *s = g_strstrip(*l);
        if (!*s) { FLUSH(); continue; }
        if (!strncmp(s, "## ", 3)) {
            FLUSH();
            char name[16];
            snprintf(name, sizeof name, "s%d", nsec++);
            gtk_text_buffer_create_mark(b, name, &it, TRUE);
            gtk_text_buffer_insert_with_tags_by_name(b, &it, s + 3, -1, "h2", NULL);
            gtk_text_buffer_insert(b, &it, "\n", -1);
            GtkTreeIter r;
            gtk_list_store_append(idx, &r);
            gtk_list_store_set(idx, &r, 0, s + 3, 1, name, -1);
        } else if (!strncmp(s, "# ", 2)) {
            FLUSH();
            if (!title) title = s + 2;
            gtk_text_buffer_create_mark(b, "top", &it, TRUE);
            gtk_text_buffer_insert_with_tags_by_name(b, &it, s + 2, -1, "h1", NULL);
            gtk_text_buffer_insert(b, &it, "\n", -1);
        } else if (!strncmp(s, "- ", 2)) {
            FLUSH();
            gtk_text_buffer_insert_with_tags_by_name(b, &it, "•  ", -1, "li", NULL);
            insert_inline(b, &it, s + 2, "li");
            gtk_text_buffer_insert(b, &it, "\n", -1);
        } else {
            if (para->len) g_string_append_c(para, ' ');
            g_string_append(para, s);
        }
    }
    FLUSH();
#undef FLUSH
    gtk_window_set_title(GTK_WINDOW(help_win), title ? title : _("Guía de uso"));
    g_strfreev(lines);
    g_string_free(para, TRUE);

    GtkWidget *list = gtk_tree_view_new_with_model(GTK_TREE_MODEL(idx));
    g_object_unref(idx);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(list), FALSE);
    GtkCellRenderer *cr = gtk_cell_renderer_text_new();
    g_object_set(cr, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(list), gtk_tree_view_column_new_with_attributes("", cr, "text", 0, NULL));
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(list)), "changed", G_CALLBACK(on_section), tv);

    GtkWidget *sl = gtk_scrolled_window_new(NULL, NULL), *st = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sl), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(st), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sl), GTK_SHADOW_IN);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(st), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sl), list);
    gtk_container_add(GTK_CONTAINER(st), tv);
    gtk_widget_set_size_request(sl, 200, -1);
    gtk_paned_pack1(GTK_PANED(pan), sl, FALSE, FALSE);
    gtk_paned_pack2(GTK_PANED(pan), st, TRUE, TRUE);

    GtkWidget *bb = gtk_hbutton_box_new(), *close = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bb), GTK_BUTTONBOX_END);
    gtk_box_pack_start(GTK_BOX(bb), close, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 0);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_widget_destroy), help_win);

    gtk_widget_show_all(help_win);
}
