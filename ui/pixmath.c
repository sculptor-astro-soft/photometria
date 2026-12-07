/* Photometria — ventana de operaciones entre imágenes: cada imagen abierta
 * tiene una letra y se escribe la cuenta («(A − B) / norm(C)»). Las cuentas
 * usadas se guardan en ~/.config/photometria/cuentas.txt.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/pixmath.h"
#include "../core/load.h"
#include "i18n.h"
#include <gdk/gdkkeysyms.h>

#include <math.h>
#include <string.h>

#define MAXHIST 30

static struct {
    GtkWidget *win, *tv, *expr, *msg, *qa, *qop, *qb, *qnum, *fn, *name;
    GtkListStore *ls;
    PmDoc *docs[26];
    int ndocs;
} X;

static char *hist_path(void)
{
    return g_build_filename(g_get_user_config_dir(), "photometria", "cuentas.txt", NULL);
}

static void hist_load(void)
{
    char *p = hist_path(), *txt = NULL;
    if (g_file_get_contents(p, &txt, NULL, NULL)) {
        char **l = g_strsplit(txt, "\n", -1);
        for (int i = 0; l[i]; i++) if (*g_strstrip(l[i])) gtk_combo_box_append_text(GTK_COMBO_BOX(X.expr), l[i]);
        g_strfreev(l);
        g_free(txt);
    } else {
        /* ejemplos para empezar */
        static const char *const ej[] = { "A - B", "(A - B) / (C - B)", "A / median(A)", "norm(A)", "A - bg(A)",
                                          "log10(A - min(A) + 1)", "iif(A > bg(A) + 5*noise(A), A, 0)", "(A + B + C) / 3" };
        for (size_t i = 0; i < G_N_ELEMENTS(ej); i++) gtk_combo_box_append_text(GTK_COMBO_BOX(X.expr), ej[i]);
    }
    g_free(p);
}

static void hist_add(const char *e)
{
    GtkTreeModel *m = gtk_combo_box_get_model(GTK_COMBO_BOX(X.expr));
    GtkTreeIter it;
    int i = 0;
    /* sacar la repetida y ponerla primera */
    if (gtk_tree_model_get_iter_first(m, &it))
        do {
            char *s;
            gtk_tree_model_get(m, &it, 0, &s, -1);
            int same = !strcmp(s, e);
            g_free(s);
            if (same) { gtk_combo_box_remove_text(GTK_COMBO_BOX(X.expr), i); break; }
            i++;
        } while (gtk_tree_model_iter_next(m, &it));
    gtk_combo_box_prepend_text(GTK_COMBO_BOX(X.expr), e);
    while (gtk_tree_model_iter_n_children(m, NULL) > MAXHIST) gtk_combo_box_remove_text(GTK_COMBO_BOX(X.expr), MAXHIST);
    GString *g = g_string_new(NULL);
    if (gtk_tree_model_get_iter_first(m, &it))
        do {
            char *s;
            gtk_tree_model_get(m, &it, 0, &s, -1);
            g_string_append_printf(g, "%s\n", s);
            g_free(s);
        } while (gtk_tree_model_iter_next(m, &it));
    char *p = hist_path(), *dir = g_path_get_dirname(p);
    g_mkdir_with_parents(dir, 0755);
    g_file_set_contents(p, g->str, -1, NULL);
    g_free(dir);
    g_free(p);
    g_string_free(g, TRUE);
    gtk_entry_set_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(X.expr))), e);
}

/* Letras: en el orden de la lista de imágenes abiertas. */
static void refresh(void)
{
    gtk_list_store_clear(X.ls);
    X.ndocs = 0;
    for (GList *l = A.docs; l && X.ndocs < 26; l = l->next) {
        PmDoc *d = l->data;
        X.docs[X.ndocs] = d;
        char let[2] = { (char)('A' + X.ndocs), 0 }, size[40];
        snprintf(size, sizeof size, "%d×%d%s", d->img->w, d->img->h, d->img->nchan == 3 ? " RGB" : "");
        GtkTreeIter it;
        gtk_list_store_append(X.ls, &it);
        gtk_list_store_set(X.ls, &it, 0, let, 1, pm_image_name(d->img), 2, size, 3, d->kind ? d->kind : "", -1);
        X.ndocs++;
    }
    for (int i = X.ndocs; i < 26; i++) X.docs[i] = NULL;
    /* combos de la operación rápida */
    GtkWidget *cbs[2] = { X.qa, X.qb };
    for (int k = 0; k < 2; k++) {
        int act = gtk_combo_box_get_active(GTK_COMBO_BOX(cbs[k]));
        GtkTreeModel *m = gtk_combo_box_get_model(GTK_COMBO_BOX(cbs[k]));
        while (gtk_tree_model_iter_n_children(m, NULL) > 0) gtk_combo_box_remove_text(GTK_COMBO_BOX(cbs[k]), 0);
        for (int i = 0; i < X.ndocs; i++) {
            char t[300];
            snprintf(t, sizeof t, "%c  %s", 'A' + i, pm_image_name(X.docs[i]->img));
            gtk_combo_box_append_text(GTK_COMBO_BOX(cbs[k]), t);
        }
        if (k == 1) gtk_combo_box_append_text(GTK_COMBO_BOX(cbs[k]), _("un número →"));
        int n = X.ndocs + (k == 1);
        if (act < 0 || act >= n) act = k == 0 ? 0 : (X.ndocs > 1 ? 1 : X.ndocs);
        gtk_combo_box_set_active(GTK_COMBO_BOX(cbs[k]), n ? act : -1);
    }
}

static void insert(const char *t)
{
    GtkEditable *e = GTK_EDITABLE(gtk_bin_get_child(GTK_BIN(X.expr)));
    int pos = gtk_editable_get_position(e);
    gtk_editable_delete_selection(e);
    pos = gtk_editable_get_position(e);
    gtk_editable_insert_text(e, t, -1, &pos);
    gtk_editable_set_position(e, pos);
    gtk_widget_grab_focus(GTK_WIDGET(e));
    gtk_editable_select_region(e, pos, pos);
}

static void on_row(GtkTreeView *tv, GtkTreePath *p, GtkTreeViewColumn *c, gpointer d)
{
    int i = gtk_tree_path_get_indices(p)[0];
    char t[2] = { (char)('A' + i), 0 };
    insert(t);
}

static void on_insert(GtkButton *b, gpointer d) { insert(d); }

static void on_fn(GtkComboBox *c, gpointer d)
{
    int k = gtk_combo_box_get_active(c);
    if (k <= 0) return;
    char *t = gtk_combo_box_get_active_text(c);
    char *sp = strchr(t, ' ');
    if (sp) *sp = '\0';
    insert(t);
    g_free(t);
    gtk_combo_box_set_active(c, 0);
}

static void on_quick(GtkButton *b, gpointer d)
{
    int a = gtk_combo_box_get_active(GTK_COMBO_BOX(X.qa)), op = gtk_combo_box_get_active(GTK_COMBO_BOX(X.qop));
    int bb = gtk_combo_box_get_active(GTK_COMBO_BOX(X.qb));
    if (a < 0) return;
    char la = (char)('A' + a), rhs[48];
    if (bb < 0 || bb >= X.ndocs) g_ascii_formatd(rhs, sizeof rhs, "%.10g", gtk_spin_button_get_value(GTK_SPIN_BUTTON(X.qnum)));
    else snprintf(rhs, sizeof rhs, "%c", 'A' + bb);
    char e[200];
    switch (op) {
    case 0: snprintf(e, sizeof e, "%c + %s", la, rhs); break;
    case 1: snprintf(e, sizeof e, "%c - %s", la, rhs); break;
    case 2: snprintf(e, sizeof e, "%c * %s", la, rhs); break;
    case 3: snprintf(e, sizeof e, "%c / %s", la, rhs); break;
    case 4: snprintf(e, sizeof e, "%c ^ %s", la, rhs); break;
    case 5: snprintf(e, sizeof e, "(%c + %s) / 2", la, rhs); break;
    case 6: snprintf(e, sizeof e, "min(%c, %s)", la, rhs); break;
    case 7: snprintf(e, sizeof e, "max(%c, %s)", la, rhs); break;
    case 8: snprintf(e, sizeof e, "%c / median(%c) * median(%s)", la, la, rhs); break;
    case 9: snprintf(e, sizeof e, "%c - bg(%c) + bg(%s)", la, la, rhs); break;
    default: snprintf(e, sizeof e, "%c", la); break;
    }
    gtk_entry_set_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(X.expr))), e);
}

static void on_unary(GtkComboBox *c, gpointer d)
{
    int k = gtk_combo_box_get_active(c);
    int a = gtk_combo_box_get_active(GTK_COMBO_BOX(X.qa));
    if (k <= 0 || a < 0) return;
    char la = (char)('A' + a), e[200];
    switch (k) {
    case 1: snprintf(e, sizeof e, "norm(%c)", la); break;
    case 2: snprintf(e, sizeof e, "norm(%c) * 65535", la); break;
    case 3: snprintf(e, sizeof e, "%c / median(%c)", la, la); break;
    case 4: snprintf(e, sizeof e, "%c / mean(%c)", la, la); break;
    case 5: snprintf(e, sizeof e, "%c - bg(%c)", la, la); break;
    case 6: snprintf(e, sizeof e, "(%c - bg(%c)) / noise(%c)", la, la, la); break;
    case 7: snprintf(e, sizeof e, "(%c - mean(%c)) / std(%c)", la, la, la); break;
    case 8: snprintf(e, sizeof e, "-%c", la); break;
    default: snprintf(e, sizeof e, "max(%c) - %c + min(%c)", la, la, la); break;
    }
    gtk_entry_set_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(X.expr))), e);
    gtk_combo_box_set_active(c, 0);
}

static void set_msg(const char *t, int error)
{
    char *m = g_markup_printf_escaped(error ? "<span foreground='#c00000'>%s</span>" : "%s", t);
    gtk_label_set_markup(GTK_LABEL(X.msg), m);
    g_free(m);
}

static void on_compute(GtkWidget *w, gpointer d)
{
    refresh();
    const char *e = gtk_entry_get_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(X.expr))));
    if (!*e) return;
    char err[300];
    PmExpr *ex = pm_expr_parse(e, err, sizeof err);
    if (!ex) { set_msg(err, 1); return; }
    PmImage *imgs[26] = { 0 };
    for (int i = 0; i < X.ndocs; i++) imgs[i] = X.docs[i]->img;
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(X.win->window, cur);
    gdk_cursor_unref(cur);
    while (gtk_events_pending()) gtk_main_iteration();
    PmImage *out = pm_expr_eval(ex, imgs, err, sizeof err);
    gdk_window_set_cursor(X.win->window, NULL);
    unsigned used = pm_expr_images(ex);
    pm_expr_free(ex);
    if (!out) { set_msg(err, 1); return; }
    /* nombre y carpeta del resultado: los de la primera imagen usada */
    int first = 0;
    while (first < 26 && !(used >> first & 1)) first++;
    const PmImage *src = imgs[first];
    const char *name = gtk_entry_get_text(GTK_ENTRY(X.name));
    char *dir = src->path ? g_path_get_dirname(src->path) : g_strdup(A.last_dir[0] ? A.last_dir : ".");
    char *file = g_strdup_printf("%s.fits", *name ? name : "cuenta");
    char *path = g_build_filename(dir, file, NULL);
    pm_image_set_path(out, path);
    out->modified = 1;
    char h[600];
    snprintf(h, sizeof h, "Operacion entre imagenes: %s", e);
    pm_header_add_history(out->hdr, h);
    for (int i = 0; i < 26; i++)
        if (used >> i & 1) {
            snprintf(h, sizeof h, "  %c = %s", 'A' + i, pm_image_name(imgs[i]));
            pm_header_add_history(out->hdr, h);
        }
    pm_header_set_str(out->hdr, "IMAGETYP", "Pixel math", "resultado de una cuenta entre imagenes");
    GString *g = g_string_new(NULL);
    for (int i = 0; i < 26; i++) if (used >> i & 1) g_string_append_printf(g, " %c=%s", 'A' + i, imgs[i]->path ? imgs[i]->path : pm_image_name(imgs[i]));
    pm_log("pixmath", "expr=\"%s\"%s out=%s", e, g->str, path);
    g_string_free(g, TRUE);
    PmStats st;
    pm_stats_image(out, out->nchan == 3 ? 1 : 0, &st);
    char t[400];
    snprintf(t, sizeof t, _("Listo: %s (%d×%d%s) · mín %.6g · máx %.6g · mediana %.6g"), file, out->w, out->h,
             out->nchan == 3 ? " RGB" : "", st.min, st.max, st.median);
    set_msg(t, 0);
    hist_add(e);
    pm_open_image(out, PM_PRESET_AUTO);
    g_free(dir);
    g_free(file);
    g_free(path);
}

static void on_docs_changed(GtkWidget *w, gpointer d) { refresh(); }

static GtkWidget *small_button(const char *label, const char *ins, const char *tip)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_HALF);
    if (tip) gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", G_CALLBACK(on_insert), (gpointer)ins);
    return b;
}

static void build(void)
{
    X.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(X.win), _("Operaciones entre imágenes — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(X.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(X.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(X.win), 640, 600);
    g_signal_connect(X.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    g_signal_connect(X.win, "focus-in-event", G_CALLBACK(on_docs_changed), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 6);
    gtk_container_add(GTK_CONTAINER(X.win), vb);

    /* imágenes */
    X.ls = gtk_list_store_new(4, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    X.tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(X.ls));
    const char *cols[] = { N_("Letra"), N_("Imagen"), N_("Tamaño"), N_("Tipo") };
    for (int i = 0; i < 4; i++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (i == 0) g_object_set(r, "weight", 700, "xalign", 0.5, NULL);
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(_(cols[i]), r, "text", i, NULL);
        gtk_tree_view_column_set_resizable(c, TRUE);
        if (i == 1) gtk_tree_view_column_set_expand(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(X.tv), c);
    }
    gtk_widget_set_tooltip_text(X.tv, _("Doble clic: escribir la letra en la cuenta"));
    g_signal_connect(X.tv, "row-activated", G_CALLBACK(on_row), NULL);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), X.tv);
    gtk_widget_set_size_request(sw, -1, 130);
    GtkWidget *f = gtk_frame_new(_("Imágenes abiertas"));
    gtk_container_add(GTK_CONTAINER(f), sw);
    gtk_box_pack_start(GTK_BOX(vb), f, TRUE, TRUE, 0);

    /* operación rápida */
    GtkWidget *qf = gtk_frame_new(_("Operación rápida (escribe la cuenta)"));
    GtkWidget *qv = gtk_vbox_new(FALSE, 3);
    gtk_container_set_border_width(GTK_CONTAINER(qv), 4);
    gtk_container_add(GTK_CONTAINER(qf), qv);
    GtkWidget *qh = gtk_hbox_new(FALSE, 4);
    X.qa = gtk_combo_box_new_text();
    X.qop = gtk_combo_box_new_text();
    static const char *const ops[] = { N_("+ sumar"), N_("− restar"), N_("× multiplicar"), N_("÷ dividir"), N_("^ potencia"),
                                       N_("promedio"), N_("mínimo"), N_("máximo"), N_("igualar la mediana a"), N_("igualar el fondo a") };
    for (size_t i = 0; i < G_N_ELEMENTS(ops); i++) gtk_combo_box_append_text(GTK_COMBO_BOX(X.qop), _(ops[i]));
    gtk_combo_box_set_active(GTK_COMBO_BOX(X.qop), 1);
    X.qb = gtk_combo_box_new_text();
    X.qnum = gtk_spin_button_new_with_range(-1e12, 1e12, 1);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(X.qnum), 4);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(X.qnum), 1);
    gtk_widget_set_tooltip_text(X.qnum, _("El número, si a la derecha elegiste «un número»"));
    GtkWidget *qb = gtk_button_new_with_label(_("Escribir"));
    g_signal_connect(qb, "clicked", G_CALLBACK(on_quick), NULL);
    gtk_box_pack_start(GTK_BOX(qh), X.qa, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(qh), X.qop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(qh), X.qb, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(qh), X.qnum, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(qh), qb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(qv), qh, FALSE, FALSE, 0);
    GtkWidget *uh = gtk_hbox_new(FALSE, 4);
    GtkWidget *un = gtk_combo_box_new_text();
    static const char *const uns[] = { N_("Normalizar o escalar la imagen de la izquierda…"), N_("a 0 … 1 (mín y máx)"), N_("a 0 … 65535"),
                                       N_("dividir por la mediana (cielo = 1)"), N_("dividir por la media"), N_("restar el fondo del cielo"),
                                       N_("en σ sobre el fondo (S/R por píxel)"), N_("estandarizar (media 0, σ 1)"), N_("cambiar el signo"),
                                       N_("negativo (máx − valor + mín)") };
    for (size_t i = 0; i < G_N_ELEMENTS(uns); i++) gtk_combo_box_append_text(GTK_COMBO_BOX(un), _(uns[i]));
    gtk_combo_box_set_active(GTK_COMBO_BOX(un), 0);
    g_signal_connect(un, "changed", G_CALLBACK(on_unary), NULL);
    gtk_box_pack_start(GTK_BOX(uh), un, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(qv), uh, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), qf, FALSE, FALSE, 0);

    /* la cuenta */
    GtkWidget *ef = gtk_frame_new(_("Cuenta"));
    GtkWidget *ev = gtk_vbox_new(FALSE, 3);
    gtk_container_set_border_width(GTK_CONTAINER(ev), 4);
    gtk_container_add(GTK_CONTAINER(ef), ev);
    X.expr = gtk_combo_box_entry_new_text();
    GtkWidget *entry = gtk_bin_get_child(GTK_BIN(X.expr));
    PangoFontDescription *fd = pango_font_description_from_string("Monospace 11");
    gtk_widget_modify_font(entry, fd);
    pango_font_description_free(fd);
    gtk_widget_set_tooltip_text(X.expr, _("Enter: calcular. La lista tiene las últimas cuentas usadas"));
    g_signal_connect(entry, "activate", G_CALLBACK(on_compute), NULL);
    gtk_box_pack_start(GTK_BOX(ev), X.expr, FALSE, FALSE, 0);
    GtkWidget *bh = gtk_hbox_new(FALSE, 2);
    static const char *const bl[][3] = { { "+", " + ", NULL }, { "−", " - ", NULL }, { "×", " * ", NULL }, { "÷", " / ", NULL },
                                         { "^", "^", N_("Potencia") }, { "(", "(", NULL }, { ")", ")", NULL },
                                         { "<", " < ", N_("Comparar: da 1 o 0 (máscaras)") }, { ">", " > ", N_("Comparar: da 1 o 0 (máscaras)") } };
    for (size_t i = 0; i < G_N_ELEMENTS(bl); i++)
        gtk_box_pack_start(GTK_BOX(bh), small_button(bl[i][0], bl[i][1], bl[i][2] ? _(bl[i][2]) : NULL), FALSE, FALSE, 0);
    X.fn = gtk_combo_box_new_text();
    static const char *const fns[] = { N_("Funciones…"), "sqrt(", "log10(", "log(", "exp(", "abs(", "pow(", "min(", "max(", "clip(",
                                       "iif(", "norm(", "mean(", "median(", "std(", "sum(", "bg(", "noise(", "round(", "atan2(", "hypot(" };
    for (size_t i = 0; i < G_N_ELEMENTS(fns); i++) gtk_combo_box_append_text(GTK_COMBO_BOX(X.fn), i ? fns[i] : _(fns[i]));
    gtk_combo_box_set_active(GTK_COMBO_BOX(X.fn), 0);
    g_signal_connect(X.fn, "changed", G_CALLBACK(on_fn), NULL);
    gtk_box_pack_start(GTK_BOX(bh), X.fn, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(ev), bh, FALSE, FALSE, 0);
    GtkWidget *help = gtk_label_new(_("Imágenes: A, B, C… (del mismo tamaño; una mono se usa igual en los tres canales de una color). "
        "Operadores + − * / ^ y comparaciones < > <= >= == != (dan 1 o 0). "
        "De cada píxel: sqrt log log10 exp abs pow min(a,b) max(a,b) clip(v,lo,hi) iif(cond,sí,no) round; x, y, w, h. "
        "De toda la imagen: mean median std sum min(X) max(X) bg (fondo) noise (σ del fondo) norm(X) = 0…1. "
        "Dividir por cero deja el píxel sin dato."));
    gtk_label_set_line_wrap(GTK_LABEL(help), TRUE);
    gtk_widget_set_size_request(help, 600, -1);
    gtk_misc_set_alignment(GTK_MISC(help), 0, 0);
    {
        PangoFontDescription *sf = pango_font_description_from_string("Sans 8");
        gtk_widget_modify_font(help, sf);
        pango_font_description_free(sf);
    }
    gtk_box_pack_start(GTK_BOX(ev), help, FALSE, FALSE, 2);
    GtkWidget *oh = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(oh), gtk_label_new(_("Resultado")), FALSE, FALSE, 0);
    X.name = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(X.name), "cuenta");
    gtk_widget_set_tooltip_text(X.name, _("Nombre del archivo nuevo (se abre en una ventana; se guarda con Ctrl+S)"));
    gtk_box_pack_start(GTK_BOX(oh), X.name, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(oh), gtk_label_new(".fits"), FALSE, FALSE, 0);
    GtkWidget *go = gtk_button_new_with_label(_("Calcular"));
    g_signal_connect(go, "clicked", G_CALLBACK(on_compute), NULL);
    gtk_box_pack_end(GTK_BOX(oh), go, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ev), oh, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), ef, FALSE, FALSE, 0);

    X.msg = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(X.msg), TRUE);
    gtk_misc_set_alignment(GTK_MISC(X.msg), 0, 0.5);
    gtk_label_set_selectable(GTK_LABEL(X.msg), TRUE);
    gtk_box_pack_start(GTK_BOX(vb), X.msg, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
    hist_load();
}

void pm_pixmath_window(void)
{
    if (!X.win) build();
    refresh();
    gtk_widget_show(X.win);
    gtk_window_present(GTK_WINDOW(X.win));
    gtk_widget_grab_focus(gtk_bin_get_child(GTK_BIN(X.expr)));
}
