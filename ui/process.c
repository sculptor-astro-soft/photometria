/* Photometria — filtros, alineado y combinación desde la interfaz.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 * Todo crea imágenes nuevas en memoria: los originales no se tocan. */
#include "app.h"
#include "../core/align.h"
#include "../core/filter.h"
#include "../core/load.h"
#include "i18n.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static char *derived_path(const PmImage *src, const char *prefix, const char *suffix)
{
    const char *name = pm_image_name(src);
    const char *dot = strrchr(name, '.');
    int n = dot ? (int)(dot - name) : (int)strlen(name);
    char *dir = src->path ? g_path_get_dirname(src->path) : g_strdup(A.last_dir[0] ? A.last_dir : ".");
    char *file = g_strdup_printf("%s%.*s%s.fits", prefix, n, name, suffix);
    char *p = g_build_filename(dir, file, NULL);
    g_free(dir);
    g_free(file);
    return p;
}

static void focus_ok(GtkWidget *dlg)
{
    GtkWidget *b = gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    if (b) gtk_widget_grab_focus(b);
}

static void busy(int on)
{
    if (!A.window->window) return;
    GdkCursor *c = on ? gdk_cursor_new(GDK_WATCH) : NULL;
    gdk_window_set_cursor(A.window->window, c);
    if (c) gdk_cursor_unref(c);
    while (gtk_events_pending()) gtk_main_iteration();
}

/* ======================= filtros ======================= */

static const struct { const char *name; int w, h; double k[25]; } kpresets[] = {
    { N_("Enfocar 3×3"), 3, 3, { 0, -1, 0, -1, 5, -1, 0, -1, 0 } },
    { N_("Enfocar fuerte 3×3"), 3, 3, { -1, -1, -1, -1, 9, -1, -1, -1, -1 } },
    { N_("Bordes 3×3"), 3, 3, { -1, -1, -1, -1, 8, -1, -1, -1, -1 } },
    { N_("Relieve 3×3"), 3, 3, { -2, -1, 0, -1, 1, 1, 0, 1, 2 } },
    { N_("Gauss binomial 5×5"), 5, 5, { 1, 4, 6, 4, 1, 4, 16, 24, 16, 4, 6, 24, 36, 24, 6, 4, 16, 24, 16, 4, 1, 4, 6, 4, 1 } },
    { N_("Media 3×3"), 3, 3, { 1, 1, 1, 1, 1, 1, 1, 1, 1 } },
};

static GtkWidget *k_text;

static void k_preset(GtkComboBox *c, gpointer d)
{
    int i = gtk_combo_box_get_active(c);
    if (i < 0 || i >= (int)G_N_ELEMENTS(kpresets)) return;
    GString *s = g_string_new(NULL);
    for (int y = 0; y < kpresets[i].h; y++) {
        for (int x = 0; x < kpresets[i].w; x++)
            g_string_append_printf(s, "%s%g", x ? " " : "", kpresets[i].k[y * kpresets[i].w + x]);
        g_string_append_c(s, '\n');
    }
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(k_text)), s->str, -1);
    g_string_free(s, TRUE);
}

/* Lee la matriz: un renglón por fila, números separados por espacios,
 * comas o punto y coma. */
static double *parse_kernel(const char *txt, int *kw, int *kh, char *msg, size_t len)
{
    double *k = g_new0(double, 31 * 31);
    int rows = 0, cols = -1;
    char **lines = g_strsplit(txt, "\n", -1);
    for (int i = 0; lines[i]; i++) {
        char *l = g_strstrip(lines[i]);
        if (!*l) continue;
        int c = 0;
        char *p = l;
        while (*p) {
            while (*p && (isspace((unsigned char)*p) || *p == ',' || *p == ';')) p++;
            if (!*p) break;
            char *end;
            double v = g_ascii_strtod(p, &end);
            if (end == p) { snprintf(msg, len, _("renglón %d: «%s» no es un número"), rows + 1, p); g_strfreev(lines); g_free(k); return NULL; }
            if (c >= 31 || rows >= 31) { snprintf(msg, len, _("el kernel puede tener hasta 31×31")); g_strfreev(lines); g_free(k); return NULL; }
            k[rows * 31 + c++] = v;
            p = end;
        }
        if (cols < 0) cols = c;
        else if (c != cols) { snprintf(msg, len, _("el renglón %d tiene %d valores y el primero %d"), rows + 1, c, cols); g_strfreev(lines); g_free(k); return NULL; }
        rows++;
    }
    g_strfreev(lines);
    if (rows < 1 || cols < 1 || !(rows & 1) || !(cols & 1)) {
        snprintf(msg, len, _("el kernel tiene que tener una cantidad impar de filas y de columnas"));
        g_free(k);
        return NULL;
    }
    double *out = g_new(double, rows * cols);
    for (int y = 0; y < rows; y++) for (int x = 0; x < cols; x++) out[y * cols + x] = k[y * 31 + x];
    g_free(k);
    *kw = cols;
    *kh = rows;
    return out;
}

static GtkWidget *add_spin(GtkWidget *t, int row, const char *lab, double lo, double hi, double step, int dig, double val, const char *tip)
{
    GtkWidget *l = gtk_label_new(lab);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), (guint)dig);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    if (tip) gtk_widget_set_tooltip_text(s, tip);
    gtk_entry_set_activates_default(GTK_ENTRY(s), TRUE);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, (guint)row, (guint)row + 1, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), s, 1, 2, (guint)row, (guint)row + 1, GTK_FILL | GTK_EXPAND, 0, 4, 2);
    return s;
}

void pm_filter_dialog(int type)
{
    PmWin *w = A.active;
    if (!w) { pm_message(GTK_MESSAGE_INFO, _("Primero abrí o elegí una imagen.")); return; }
    static PmFilterParams last[PM_F_COUNT];
    static int init;
    if (!init) { for (int i = 0; i < PM_F_COUNT; i++) pm_filter_defaults(&last[i], (PmFilter)i); init = 1; }
    PmFilterParams p = last[type];
    double *kernel = NULL;

    if (type != PM_F_LAPLACE && type != PM_F_SOBEL) {
        char title[128];
        snprintf(title, sizeof title, "%s — %s", _(pm_filter_name((PmFilter)type)), pm_image_name(w->doc->img));
        GtkWidget *dlg = gtk_dialog_new_with_buttons(title, GTK_WINDOW(A.window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
            GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, _("Aplicar"), GTK_RESPONSE_OK, NULL);
        gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
        GtkWidget *vb = GTK_DIALOG(dlg)->vbox;
        GtkWidget *t = gtk_table_new(4, 2, FALSE);
        gtk_container_set_border_width(GTK_CONTAINER(t), 6);
        gtk_box_pack_start(GTK_BOX(vb), t, FALSE, FALSE, 0);
        GtkWidget *sg = NULL, *sz = NULL, *am = NULL, *th = NULL, *norm = NULL, *pre = NULL;
        int row = 0;
        switch (type) {
        case PM_F_GAUSS: case PM_F_HIGHPASS:
            sg = add_spin(t, row++, _("Sigma (px)"), 0.1, 60, 0.1, 2, p.sigma,
                          type == PM_F_HIGHPASS ? _("Lo que se resta: cuanto más grande, más fondo y gradiente se quita") : _("FWHM = 2.355·sigma"));
            break;
        case PM_F_BOX: case PM_F_MEDIAN: case PM_F_MIN: case PM_F_MAX:
            sz = add_spin(t, row++, _("Tamaño (impar)"), 3, 101, 2, 0, p.size, _("Lado de la ventana en píxeles"));
            break;
        case PM_F_UNSHARP:
            sg = add_spin(t, row++, _("Radio sigma (px)"), 0.1, 60, 0.1, 2, p.sigma, NULL);
            am = add_spin(t, row++, _("Cantidad"), 0, 20, 0.1, 2, p.amount, _("1 = duplica el detalle fino"));
            th = add_spin(t, row++, _("Umbral (ADU)"), 0, 1e6, 1, 1, p.threshold, _("No realza diferencias menores (ruido)"));
            break;
        case PM_F_KERNEL: {
            pre = gtk_combo_box_new_text();
            for (size_t i = 0; i < G_N_ELEMENTS(kpresets); i++) gtk_combo_box_append_text(GTK_COMBO_BOX(pre), _(kpresets[i].name));
            GtkWidget *l = gtk_label_new(_("Matriz (un renglón por fila; la primera fila es la de arriba):"));
            gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
            gtk_table_attach(GTK_TABLE(t), gtk_label_new(_("Ejemplos")), 0, 1, 0, 1, GTK_FILL, 0, 4, 2);
            gtk_table_attach(GTK_TABLE(t), pre, 1, 2, 0, 1, GTK_FILL | GTK_EXPAND, 0, 4, 2);
            gtk_table_attach(GTK_TABLE(t), l, 0, 2, 1, 2, GTK_FILL, 0, 4, 2);
            k_text = gtk_text_view_new();
            PangoFontDescription *fd = pango_font_description_from_string("Monospace 10");
            gtk_widget_modify_font(k_text, fd);
            pango_font_description_free(fd);
            GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
            gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
            gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
            gtk_widget_set_size_request(sw, 320, 140);
            gtk_container_add(GTK_CONTAINER(sw), k_text);
            gtk_table_attach(GTK_TABLE(t), sw, 0, 2, 2, 3, GTK_FILL | GTK_EXPAND, GTK_FILL | GTK_EXPAND, 4, 2);
            norm = gtk_check_button_new_with_label(_("Dividir por la suma (conserva el brillo medio)"));
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(norm), p.normalize);
            gtk_table_attach(GTK_TABLE(t), norm, 0, 2, 3, 4, GTK_FILL, 0, 4, 2);
            g_signal_connect(pre, "changed", G_CALLBACK(k_preset), NULL);
            gtk_combo_box_set_active(GTK_COMBO_BOX(pre), 0);
            break; }
        }
        GtkWidget *note = gtk_label_new(_("El resultado se abre en una ventana nueva; el original no cambia."));
        gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(vb), note, FALSE, FALSE, 4);
        gtk_widget_show_all(dlg);
        if (type != PM_F_KERNEL) focus_ok(dlg);
        char msg[200] = "";
        int ok = 0;
        while (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
            if (sg) p.sigma = gtk_spin_button_get_value(GTK_SPIN_BUTTON(sg));
            if (sz) p.size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(sz)) | 1;
            if (am) p.amount = gtk_spin_button_get_value(GTK_SPIN_BUTTON(am));
            if (th) p.threshold = gtk_spin_button_get_value(GTK_SPIN_BUTTON(th));
            if (type == PM_F_KERNEL) {
                GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(k_text));
                GtkTextIter s0, s1;
                gtk_text_buffer_get_bounds(b, &s0, &s1);
                char *txt = gtk_text_buffer_get_text(b, &s0, &s1, FALSE);
                g_free(kernel);
                kernel = parse_kernel(txt, &p.kw, &p.kh, msg, sizeof msg);
                g_free(txt);
                if (!kernel) { pm_message(GTK_MESSAGE_ERROR, "%s", msg); continue; }
                p.kernel = kernel;
                p.normalize = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(norm));
            }
            ok = 1;
            break;
        }
        gtk_widget_destroy(dlg);
        k_text = NULL;
        if (!ok) { g_free(kernel); return; }
    }
    if (type == PM_F_MEDIAN && p.size >= 15 && (double)w->doc->img->w * w->doc->img->h > 4e6)
        pm_status(1, _("La mediana de %d×%d sobre una imagen grande puede tardar…"), p.size, p.size);
    last[type] = p;
    last[type].kernel = NULL;

    busy(1);
    char msg[200];
    PmImage *out = pm_filter_apply(w->doc->img, &p, msg, sizeof msg);
    busy(0);
    if (!out) { pm_message(GTK_MESSAGE_ERROR, _("No se pudo aplicar el filtro: %s"), msg); g_free(kernel); return; }
    char d[128], suf[64];
    pm_filter_describe(&p, d, sizeof d);
    static const char *const sufs[] = { "_gauss", "_media", "_mediana", "_min", "_max", "_pasoalto", "_enfoque", "_laplace", "_sobel", "_kernel" };
    snprintf(suf, sizeof suf, "%s", sufs[type]);
    char *path = derived_path(w->doc->img, "", suf);
    pm_image_set_path(out, path);
    pm_log("filter", "file=%s %s out=%s", w->doc->img->path ? w->doc->img->path : "-", d, path);
    g_free(path);
    g_free(kernel);
    int keep_display = (type == PM_F_GAUSS || type == PM_F_BOX || type == PM_F_MEDIAN || type == PM_F_MIN ||
                        type == PM_F_MAX || type == PM_F_UNSHARP);
    PmDisplay disp = w->disp;
    PmWin *nw = pm_open_image(out, PM_PRESET_AUTO);
    if (nw && keep_display) {
        nw->disp = disp;
        pm_win_lut(nw);
        pm_view_redraw(nw);
        pm_histo_reset();
    }
}

/* ======================= alinear ======================= */

enum { L_USE, L_NAME, L_MARK, L_JD, L_DOC, L_N };

static PmWin *doc_window(PmDoc *d)
{
    for (GList *l = g_list_last(A.wins); l; l = l->prev)
        if (((PmWin *)l->data)->doc == d) return l->data;
    return NULL;
}

static int doc_mark(PmDoc *d, double *x, double *y)
{
    for (GList *l = A.wins; l; l = l->next) {
        PmWin *w = l->data;
        if (w->doc == d && w->has_mark) { *x = w->mark.x; *y = w->mark.y; return 1; }
    }
    return 0;
}

static GList *last_aligned;   /* PmDoc* de la última alineación, para Combinar */
static GList *presel;         /* elegidas desde la sesión (clic derecho); se usa una vez */

void pm_process_preselect(GList *docs)
{
    g_list_free(presel);
    presel = g_list_copy(docs);
}

static GtkWidget *doc_list(GtkListStore **store, int preselect_aligned)
{
    *store = gtk_list_store_new(L_N, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_DOUBLE, G_TYPE_POINTER);
    for (GList *l = A.docs; l; l = l->next) {
        PmDoc *d = l->data;
        double mx, my;
        int mk = doc_mark(d, &mx, &my);
        char m[48] = "—";
        if (mk) snprintf(m, sizeof m, "%.1f, %.1f", mx + 0.5, my + 0.5);
        gboolean use = presel ? g_list_find(presel, d) != NULL
                     : preselect_aligned && last_aligned ? g_list_find(last_aligned, d) != NULL
                                                         : !strcmp(d->kind, "Light");
        GtkTreeIter it;
        gtk_list_store_append(*store, &it);
        gtk_list_store_set(*store, &it, L_USE, use, L_NAME, pm_image_name(d->img), L_MARK, m,
                           L_JD, pm_header_jd_mid(d->img->hdr, 0), L_DOC, d, -1);
    }
    g_list_free(presel);
    presel = NULL;
    return gtk_tree_view_new_with_model(GTK_TREE_MODEL(*store));
}

static void on_toggle(GtkCellRendererToggle *r, char *path, GtkListStore *st)
{
    GtkTreeIter it;
    gboolean v;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(st), &it, path)) return;
    gtk_tree_model_get(GTK_TREE_MODEL(st), &it, L_USE, &v, -1);
    gtk_list_store_set(st, &it, L_USE, !v, -1);
}

static GtkWidget *list_widget(GtkListStore *st, GtkWidget *tv, int show_mark)
{
    GtkCellRenderer *tg = gtk_cell_renderer_toggle_new();
    g_signal_connect(tg, "toggled", G_CALLBACK(on_toggle), st);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), gtk_tree_view_column_new_with_attributes(_("Usar"), tg, "active", L_USE, NULL));
    GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(_("Imagen"), gtk_cell_renderer_text_new(), "text", L_NAME, NULL);
    gtk_tree_view_column_set_expand(c, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
    if (show_mark)
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv),
            gtk_tree_view_column_new_with_attributes(_("Marca (clic)"), gtk_cell_renderer_text_new(), "text", L_MARK, NULL));
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_widget_set_size_request(sw, 460, 200);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    return sw;
}

typedef struct { PmDoc *doc; double jd; int order; } Sel;

static int cmp_sel(const void *a, const void *b)
{
    const Sel *x = a, *y = b;
    if (isfinite(x->jd) && isfinite(y->jd) && x->jd != y->jd) return x->jd < y->jd ? -1 : 1;
    return x->order - y->order;
}

static int collect(GtkListStore *st, Sel **out)
{
    GtkTreeIter it;
    int n = 0, cap = 16;
    Sel *s = g_new(Sel, cap);
    gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(st), &it);
    int order = 0;
    while (ok) {
        gboolean use;
        PmDoc *d;
        double jd;
        gtk_tree_model_get(GTK_TREE_MODEL(st), &it, L_USE, &use, L_DOC, &d, L_JD, &jd, -1);
        if (use && g_list_find(A.docs, d)) {
            if (n == cap) { cap *= 2; s = g_renew(Sel, s, cap); }
            s[n].doc = d; s[n].jd = jd; s[n].order = order;
            n++;
        }
        order++;
        ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(st), &it);
    }
    *out = s;
    return n;
}

static int star_xform(PmDoc *ref, PmStar *rs, int nr, PmDoc *d, PmXform *t, char *why, size_t len, int *nm, double *rms)
{
    if (d == ref) { pm_xform_identity(t); *nm = nr; *rms = 0; return 0; }
    PmStar s[40];
    int c = d->img->nchan == 3 ? 1 : 0;
    int n = pm_detect_stars(d->img, c, 5, s, 40);
    if (n < 3) { snprintf(why, len, _("solo %d estrellas detectadas"), n); return -1; }
    if (pm_match_stars(rs, nr, s, n, t, nm, rms)) { snprintf(why, len, _("no se pudieron emparejar las estrellas")); return -1; }
    return 0;
}

void pm_align_dialog(void)
{
    if (g_list_length(A.docs) < 2) { pm_message(GTK_MESSAGE_INFO, _("Para alinear hacen falta al menos dos imágenes abiertas.")); return; }
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Alinear imágenes"), GTK_WINDOW(A.window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, _("Alinear"), GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    GtkWidget *vb = GTK_DIALOG(dlg)->vbox;
    gtk_container_set_border_width(GTK_CONTAINER(dlg), 6);
    GtkListStore *st;
    GtkWidget *tv = doc_list(&st, 0);
    gtk_box_pack_start(GTK_BOX(vb), list_widget(st, tv, 1), TRUE, TRUE, 4);

    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Referencia")), FALSE, FALSE, 0);
    GtkWidget *ref = gtk_combo_box_new_text();
    int k = 0, act = 0;
    for (GList *l = A.docs; l; l = l->next, k++) {
        gtk_combo_box_append_text(GTK_COMBO_BOX(ref), pm_image_name(((PmDoc *)l->data)->img));
        if (A.active && A.active->doc == l->data) act = k;
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(ref), act);
    gtk_box_pack_start(GTK_BOX(hb), ref, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 2);

    GtkWidget *fr = gtk_frame_new(_("Método"));
    GtkWidget *mv = gtk_vbox_new(FALSE, 2);
    gtk_container_set_border_width(GTK_CONTAINER(mv), 4);
    gtk_container_add(GTK_CONTAINER(fr), mv);
    const char *mt[] = {
        _("Estrellas (automático: traslación y rotación por triángulos de estrellas)"),
        _("Un punto marcado en cada imagen (clic sobre la misma estrella u objeto)"),
        _("Objeto en movimiento: estrellas + marca en la primera y la última (cometa, asteroide)"),
        _("Centro de brillo (planetas, Luna)"),
    };
    GtkWidget *rb[4];
    GSList *grp = NULL;
    for (int i = 0; i < 4; i++) {
        rb[i] = gtk_radio_button_new_with_label(grp, mt[i]);
        grp = gtk_radio_button_get_group(GTK_RADIO_BUTTON(rb[i]));
        gtk_box_pack_start(GTK_BOX(mv), rb[i], FALSE, FALSE, 0);
    }
    gtk_widget_set_tooltip_text(rb[2], _("Las estrellas quedan movidas y el objeto queda quieto. Se interpola la posición "
                                "del objeto por la hora de cada imagen (DATE-OBS) o, si no hay hora, por el orden."));
    gtk_box_pack_start(GTK_BOX(vb), fr, FALSE, FALSE, 4);
    GtkWidget *hb2 = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(hb2), gtk_label_new(_("Interpolación")), FALSE, FALSE, 0);
    GtkWidget *interp = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(interp), _("Bicúbica"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(interp), _("Bilineal"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(interp), 0);
    gtk_box_pack_start(GTK_BOX(hb2), interp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb2, FALSE, FALSE, 2);
    GtkWidget *note = gtk_label_new(_("Las marcas se ponen con un clic sobre la imagen (círculo naranja). "
                                    "Las alineadas se abren en ventanas nuevas con el prefijo a_."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), note, FALSE, FALSE, 4);
    gtk_widget_show_all(dlg);
    focus_ok(dlg);

    if (gtk_dialog_run(GTK_DIALOG(dlg)) != GTK_RESPONSE_OK) { gtk_widget_destroy(dlg); return; }
    int method = 0;
    for (int i = 0; i < 4; i++) if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(rb[i]))) method = i;
    int bicubic = gtk_combo_box_get_active(GTK_COMBO_BOX(interp)) == 0;
    PmDoc *refd = g_list_nth_data(A.docs, (guint)gtk_combo_box_get_active(GTK_COMBO_BOX(ref)));
    Sel *sel;
    int n = collect(st, &sel);
    gtk_widget_destroy(dlg);
    if (n < 1 || !refd) { g_free(sel); return; }
    qsort(sel, (size_t)n, sizeof *sel, cmp_sel);

    PmImage *ri = refd->img;
    int c = ri->nchan == 3 ? 1 : 0;
    PmStar rs[40];
    int nr = 0;
    double rmx = 0, rmy = 0;
    busy(1);
    if (method == 0 || method == 2) {
        nr = pm_detect_stars(ri, c, 5, rs, 40);
        if (nr < 3) { busy(0); pm_message(GTK_MESSAGE_ERROR, _("En la referencia se detectaron solo %d estrellas."), nr); g_free(sel); return; }
    } else if (method == 1) {
        if (!doc_mark(refd, &rmx, &rmy)) { busy(0); pm_message(GTK_MESSAGE_ERROR, _("La referencia no tiene marca: hacé clic sobre el objeto en ella.")); g_free(sel); return; }
    } else {
        if (pm_bright_centroid(ri, c, &rmx, &rmy)) { busy(0); pm_message(GTK_MESSAGE_ERROR, _("No se encontró el centro de brillo de la referencia.")); g_free(sel); return; }
    }

    PmXform *T = g_new(PmXform, n);
    int *ok = g_new0(int, n);
    GString *rep = g_string_new(NULL);
    for (int i = 0; i < n; i++) {
        PmDoc *d = sel[i].doc;
        char why[160] = "";
        int nm = 0;
        double rms = NAN;
        pm_status(1, _("Alineando %d de %d: %s…"), i + 1, n, pm_image_name(d->img));
        while (gtk_events_pending()) gtk_main_iteration();
        if (d->img->w != ri->w || d->img->h != ri->h) pm_status(1, _("%s tiene otro tamaño; se lleva al de la referencia"), pm_image_name(d->img));
        if (method == 0 || method == 2) {
            ok[i] = star_xform(refd, rs, nr, d, &T[i], why, sizeof why, &nm, &rms) == 0;
        } else if (method == 1) {
            double mx, my;
            if (doc_mark(d, &mx, &my)) { pm_xform_translation(&T[i], rmx - mx, rmy - my); ok[i] = 1; }
            else snprintf(why, sizeof why, _("sin marca"));
        } else {
            double bx, by;
            if (pm_bright_centroid(d->img, d->img->nchan == 3 ? 1 : 0, &bx, &by) == 0) { pm_xform_translation(&T[i], rmx - bx, rmy - by); ok[i] = 1; }
            else snprintf(why, sizeof why, _("sin centro de brillo"));
        }
        char extra[64] = "";
        if (method == 0 || method == 2) snprintf(extra, sizeof extra, _("  %d estrellas, rms %.2f px"), nm, rms);
        if (ok[i]) g_string_append_printf(rep, _("%-28s  dx %+8.2f  dy %+8.2f  rot %+6.3f°%s\n"), pm_image_name(d->img), T[i].c, T[i].f,
                                          pm_xform_rotation_deg(&T[i]), extra);
        else g_string_append_printf(rep, "%-28s  NO: %s\n", pm_image_name(d->img), why);
    }

    if (method == 2) {
        /* Objeto en movimiento: posición en el marco de referencia en la
         * primera y la última imagen, interpolada por la hora. */
        int a = -1, b = -1;
        for (int i = 0; i < n; i++) if (ok[i]) { if (a < 0) a = i; b = i; }
        double ax, ay, bx2, by2;
        if (a < 0 || a == b || !doc_mark(sel[a].doc, &ax, &ay) || !doc_mark(sel[b].doc, &bx2, &by2)) {
            busy(0);
            pm_message(GTK_MESSAGE_ERROR, _("Para seguir un objeto hace falta marcarlo (clic) en la primera y en la última imagen, "
                       "en orden de hora:\n«%s» y «%s»."), a >= 0 ? pm_image_name(sel[a].doc->img) : "?",
                       b >= 0 ? pm_image_name(sel[b].doc->img) : "?");
            g_free(sel); g_free(T); g_free(ok); g_string_free(rep, TRUE);
            return;
        }
        double pax, pay, pbx, pby;
        pm_xform_apply(&T[a], ax, ay, &pax, &pay);
        pm_xform_apply(&T[b], bx2, by2, &pbx, &pby);
        int usejd = isfinite(sel[a].jd) && isfinite(sel[b].jd) && sel[b].jd > sel[a].jd;
        double t0 = usejd ? sel[a].jd : a, t1 = usejd ? sel[b].jd : b;
        double tref = t0;
        for (int i = 0; i < n; i++) if (sel[i].doc == refd) tref = usejd ? sel[i].jd : i;
        if (usejd && !isfinite(tref)) tref = t0;
        double vx = (pbx - pax) / (t1 - t0), vy = (pby - pay) / (t1 - t0);
        g_string_append_printf(rep, _("\nObjeto: %.2f px por %s en x, %.2f en y (%s)\n"), vx * (usejd ? 1.0 / 24 : 1), usejd ? "hora" : "imagen",
                               vy * (usejd ? 1.0 / 24 : 1), usejd ? _("interpolado por DATE-OBS") : _("sin hora: por orden"));
        for (int i = 0; i < n; i++) {
            if (!ok[i]) continue;
            double ti = usejd ? sel[i].jd : i;
            pm_xform_then_translate(&T[i], -vx * (ti - tref), -vy * (ti - tref));
        }
    }

    g_list_free(last_aligned);
    last_aligned = NULL;
    int made = 0;
    for (int i = 0; i < n; i++) {
        if (!ok[i]) continue;
        PmImage *out = pm_resample(sel[i].doc->img, &T[i], ri->w, ri->h, bicubic);
        if (!out) continue;
        char *path = derived_path(sel[i].doc->img, "a_", "");
        pm_image_set_path(out, path);
        char hist[200];
        snprintf(hist, sizeof hist, "Photometria: alineada a %s dx=%.3f dy=%.3f rot=%.4f", pm_image_name(ri), T[i].c, T[i].f, pm_xform_rotation_deg(&T[i]));
        pm_header_add_history(out->hdr, hist);
        out->modified = 1;
        pm_log("align", "file=%s ref=%s method=%d dx=%.3f dy=%.3f rot=%.4f out=%s", sel[i].doc->img->path ? sel[i].doc->img->path : "-",
               ri->path ? ri->path : "-", method, T[i].c, T[i].f, pm_xform_rotation_deg(&T[i]), path);
        g_free(path);
        PmWin *src = doc_window(sel[i].doc);
        PmWin *nw = pm_open_image(out, PM_PRESET_AUTO);
        if (nw && src) { nw->disp = src->disp; pm_win_lut(nw); }
        if (nw) { last_aligned = g_list_append(last_aligned, nw->doc); made++; }
    }
    busy(0);
    if (made > 1) pm_mdi_tile(0);
    pm_status(1, _("Alineadas %d de %d imágenes. Combinar: Procesar → Combinar."), made, n);
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(A.window), GTK_DIALOG_MODAL, made ? GTK_MESSAGE_INFO : GTK_MESSAGE_WARNING,
                                          GTK_BUTTONS_CLOSE, _("Alineadas %d de %d imágenes"), made, n);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", rep->str);
    GtkWidget *area = gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(d));
    GList *ch = gtk_container_get_children(GTK_CONTAINER(area));
    if (ch && ch->next) {
        PangoFontDescription *fd = pango_font_description_from_string("Monospace 8");
        gtk_widget_modify_font(GTK_WIDGET(ch->next->data), fd);
        pango_font_description_free(fd);
    }
    g_list_free(ch);
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    g_string_free(rep, TRUE);
    g_free(sel); g_free(T); g_free(ok);
}

/* ======================= combinar ======================= */

void pm_combine_dialog(void)
{
    if (!A.docs) { pm_message(GTK_MESSAGE_INFO, _("No hay imágenes abiertas.")); return; }
    for (GList *l = last_aligned; l; ) {
        GList *nx = l->next;
        if (!g_list_find(A.docs, l->data)) last_aligned = g_list_delete_link(last_aligned, l);
        l = nx;
    }
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Combinar imágenes"), GTK_WINDOW(A.window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, _("Combinar"), GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    GtkWidget *vb = GTK_DIALOG(dlg)->vbox;
    gtk_container_set_border_width(GTK_CONTAINER(dlg), 6);
    GtkListStore *st;
    GtkWidget *tv = doc_list(&st, 1);
    gtk_box_pack_start(GTK_BOX(vb), list_widget(st, tv, 0), TRUE, TRUE, 4);
    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Método")), FALSE, FALSE, 0);
    GtkWidget *m = gtk_combo_box_new_text();
    for (int i = 0; i < PM_COMB_COUNT; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(m), _(pm_combine_name((PmCombine)i)));
    gtk_combo_box_set_active(GTK_COMBO_BOX(m), PM_COMB_SIGMA);
    gtk_box_pack_start(GTK_BOX(hb), m, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new("κ"), FALSE, FALSE, 0);
    GtkWidget *kap = gtk_spin_button_new_with_range(1, 10, 0.1);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(kap), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(kap), 3);
    gtk_widget_set_tooltip_text(kap, _("Sigma-clip: se descartan los valores a más de κ·σ de la mediana"));
    gtk_box_pack_start(GTK_BOX(hb), kap, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 4);
    GtkWidget *note = gtk_label_new(_("Las imágenes tienen que estar alineadas y tener el mismo tamaño. "
                                    "La suma corrige las zonas donde faltan imágenes (bordes del alineado)."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), note, FALSE, FALSE, 4);
    gtk_widget_show_all(dlg);
    focus_ok(dlg);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) != GTK_RESPONSE_OK) { gtk_widget_destroy(dlg); return; }
    PmCombine meth = (PmCombine)gtk_combo_box_get_active(GTK_COMBO_BOX(m));
    double kappa = gtk_spin_button_get_value(GTK_SPIN_BUTTON(kap));
    Sel *sel;
    int n = collect(st, &sel);
    gtk_widget_destroy(dlg);
    if (n < 2) { g_free(sel); pm_message(GTK_MESSAGE_INFO, _("Elegí al menos dos imágenes.")); return; }
    PmImage **imgs = g_new(PmImage *, n);
    for (int i = 0; i < n; i++) imgs[i] = sel[i].doc->img;
    busy(1);
    char msg[256];
    PmImage *out = pm_combine(imgs, n, meth, kappa, msg, sizeof msg);
    busy(0);
    if (!out) { pm_message(GTK_MESSAGE_ERROR, _("No se pudo combinar: %s"), msg); g_free(imgs); g_free(sel); return; }
    static const char *const suf[] = { "media", "mediana", "suma", "sigma" };
    char pre[64];
    snprintf(pre, sizeof pre, "%s%d_", suf[meth], n);
    char *path = derived_path(imgs[0], pre, "");
    pm_image_set_path(out, path);
    pm_log("combine", "n=%d method=%s kappa=%.2f out=%s first=%s", n, pm_combine_name(meth), kappa, path,
           imgs[0]->path ? imgs[0]->path : "-");
    g_free(path);
    pm_open_image(out, PM_PRESET_AUTO);
    g_free(imgs);
    g_free(sel);
}
