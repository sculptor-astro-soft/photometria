/* Photometria — Ayuda → Referencias y métodos (texto de docs/REFERENCIAS.md,
 * incluido al compilar).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "i18n.h"

#include <string.h>

static const char REFS[] =
#include "refs.inc"
;

static GtkWidget *win;

/* Saca los * y ** de Markdown y aplica negrita/cursiva con etiquetas. */
static void insert_inline(GtkTextBuffer *b, GtkTextIter *it, const char *s, size_t n, const char *base)
{
    size_t i = 0;
    while (i < n) {
        if (s[i] == '*' || s[i] == '`') {
            int dbl = s[i] == '*' && i + 1 < n && s[i + 1] == '*';
            char mk = s[i];
            size_t st = i + (dbl ? 2 : 1), e = st;
            while (e < n && !(s[e] == mk && (!dbl || (e + 1 < n && s[e + 1] == '*')))) e++;
            if (e >= n) { gtk_text_buffer_insert_with_tags_by_name(b, it, s + i, 1, base, NULL); i++; continue; }
            const char *tag = mk == '`' ? "mono" : dbl ? "bold" : "ital";
            gtk_text_buffer_insert_with_tags_by_name(b, it, s + st, (gint)(e - st), base, tag, NULL);
            i = e + (dbl ? 2 : 1);
            continue;
        }
        size_t e = i;
        while (e < n && s[e] != '*' && s[e] != '`') e++;
        gtk_text_buffer_insert_with_tags_by_name(b, it, s + i, (gint)(e - i), base, NULL);
        i = e;
    }
}

static void fill(GtkTextBuffer *b)
{
    gtk_text_buffer_create_tag(b, "h1", "weight", PANGO_WEIGHT_BOLD, "scale", 1.5, "pixels-below-lines", 6, NULL);
    gtk_text_buffer_create_tag(b, "h2", "weight", PANGO_WEIGHT_BOLD, "scale", 1.2, "pixels-above-lines", 10, "pixels-below-lines", 3, NULL);
    gtk_text_buffer_create_tag(b, "li", "left-margin", 22, "indent", -12, NULL);
    gtk_text_buffer_create_tag(b, "li2", "left-margin", 44, "indent", -12, NULL);
    gtk_text_buffer_create_tag(b, "p", "pixels-below-lines", 4, NULL);
    gtk_text_buffer_create_tag(b, "bold", "weight", PANGO_WEIGHT_BOLD, NULL);
    gtk_text_buffer_create_tag(b, "ital", "style", PANGO_STYLE_ITALIC, NULL);
    gtk_text_buffer_create_tag(b, "mono", "family", "monospace", NULL);
    GtkTextIter it;
    gtk_text_buffer_get_end_iter(b, &it);
    const char *p = REFS;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n == 0) { p += 1; continue; }
        if (!strncmp(p, "## ", 3)) insert_inline(b, &it, p + 3, n - 3, "h2");
        else if (!strncmp(p, "# ", 2)) insert_inline(b, &it, p + 2, n - 2, "h1");
        else if (!strncmp(p, "  - ", 4)) { gtk_text_buffer_insert_with_tags_by_name(b, &it, "◦ ", -1, "li2", NULL); insert_inline(b, &it, p + 4, n - 4, "li2"); }
        else if (!strncmp(p, "- ", 2)) { gtk_text_buffer_insert_with_tags_by_name(b, &it, "• ", -1, "li", NULL); insert_inline(b, &it, p + 2, n - 2, "li"); }
        else insert_inline(b, &it, p, n, "p");
        gtk_text_buffer_insert(b, &it, "\n", 1);
        p += n + (e ? 1 : 0);
    }
}

void pm_help_refs(void)
{
    if (!win) {
        win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        gtk_window_set_title(GTK_WINDOW(win), _("Referencias y métodos — Photometria"));
        gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(A.window));
        gtk_window_set_destroy_with_parent(GTK_WINDOW(win), TRUE);
        gtk_window_set_default_size(GTK_WINDOW(win), 760, 680);
        g_signal_connect(win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
        GtkWidget *tv = gtk_text_view_new();
        gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
        gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
        gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD);
        gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 10);
        gtk_text_view_set_right_margin(GTK_TEXT_VIEW(tv), 10);
        fill(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv)));
        GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
        gtk_container_add(GTK_CONTAINER(sw), tv);
        gtk_container_add(GTK_CONTAINER(win), sw);
        gtk_widget_show_all(sw);
    }
    gtk_widget_show(win);
    gtk_window_present(GTK_WINDOW(win));
}
