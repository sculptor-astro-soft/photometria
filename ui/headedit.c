/* Photometria — editor de la cabecera FITS.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Se edita una copia; "Aplicar" valida y la pasa a la imagen (que queda
 * marcada como modificada). Las tarjetas estructurales (BITPIX, NAXIS...)
 * no se muestran: las regenera el escritor al guardar. */
#include "app.h"
#include "../core/load.h"
#include "i18n.h"
#include "hdrfixui.h"
#include "../core/fits.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { C_KEY, C_VAL, C_COM, C_STR, C_N };

static struct {
    GtkWidget *tree, *info, *apply, *revert;
    GtkListStore *store;
    PmWin *win;
    int dirty;
} E;

static void set_dirty(int d)
{
    E.dirty = d;
    gtk_widget_set_sensitive(E.apply, d);
    gtk_widget_set_sensitive(E.revert, d);
}

void pm_headedit_load(PmWin *w)
{
    E.win = w;
    gtk_list_store_clear(E.store);
    set_dirty(0);
    if (!w) {
        gtk_label_set_text(GTK_LABEL(E.info), _("Sin imagen"));
        return;
    }
    PmImage *img = w->doc->img;
    char info[200];
    snprintf(info, sizeof info, _("%s · BITPIX %d · %d×%d%s · %d tarjetas"),
             pm_image_name(img), img->src_bitpix, img->w, img->h,
             img->nchan == 3 ? "×3" : "", img->hdr->n);
    gtk_label_set_text(GTK_LABEL(E.info), info);
    for (int i = 0; i < img->hdr->n; i++) {
        char key[9], val[80], com[80];
        int is_str = 0;
        int hasv = pm_card_parse(img->hdr->cards[i].card, key, val, sizeof val, com, sizeof com, &is_str);
        GtkTreeIter it;
        gtk_list_store_append(E.store, &it);
        gtk_list_store_set(E.store, &it, C_KEY, key, C_VAL, hasv ? val : "", C_COM, com,
                           C_STR, is_str, -1);
    }
}

static void on_edited(GtkCellRendererText *cell, char *path, char *text, gpointer col)
{
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(E.store), &it, path)) return;
    int c = GPOINTER_TO_INT(col);
    if (c == C_KEY) {
        char k[16];
        int n = 0;
        for (const char *p = text; *p && n < 8; p++) if (!isspace((unsigned char)*p)) k[n++] = (char)toupper((unsigned char)*p);
        k[n] = '\0';
        gtk_list_store_set(E.store, &it, C_KEY, k, -1);
    } else {
        gtk_list_store_set(E.store, &it, c, text, -1);
    }
    set_dirty(1);
}

static void on_add(GtkButton *b, gpointer d)
{
    if (!E.win) return;
    GtkTreeIter it, sel;
    GtkTreeSelection *s = gtk_tree_view_get_selection(GTK_TREE_VIEW(E.tree));
    if (gtk_tree_selection_get_selected(s, NULL, &sel))
        gtk_list_store_insert_after(E.store, &it, &sel);
    else gtk_list_store_append(E.store, &it);
    gtk_list_store_set(E.store, &it, C_KEY, "NUEVA", C_VAL, "", C_COM, "", C_STR, FALSE, -1);
    GtkTreePath *p = gtk_tree_model_get_path(GTK_TREE_MODEL(E.store), &it);
    gtk_tree_view_set_cursor(GTK_TREE_VIEW(E.tree), p, gtk_tree_view_get_column(GTK_TREE_VIEW(E.tree), 0), TRUE);
    gtk_tree_path_free(p);
    set_dirty(1);
}

static void on_del(GtkButton *b, gpointer d)
{
    GtkTreeIter it;
    GtkTreeSelection *s = gtk_tree_view_get_selection(GTK_TREE_VIEW(E.tree));
    if (gtk_tree_selection_get_selected(s, NULL, &it)) {
        gtk_list_store_remove(E.store, &it);
        set_dirty(1);
    }
}

static void on_revert(GtkButton *b, gpointer d) { pm_headedit_load(E.win); }

/* ¿El texto es un número o un lógico FITS? */
static int looks_numeric(const char *v)
{
    while (*v == ' ') v++;
    if (!*v) return 0;
    if ((v[0] == 'T' || v[0] == 'F') && v[1] == '\0') return 1;
    char *end;
    strtod(v, &end);
    while (*end == ' ') end++;
    return *end == '\0';
}

static void on_apply(GtkButton *b, gpointer d)
{
    if (!E.win || !g_list_find(A.wins, E.win)) return;
    PmImage *img = E.win->doc->img;
    PmHeader *h = pm_header_new();
    GtkTreeIter it;
    gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(E.store), &it);
    int line = 0;
    while (ok) {
        char *key, *val, *com;
        gboolean was_str;
        line++;
        gtk_tree_model_get(GTK_TREE_MODEL(E.store), &it, C_KEY, &key, C_VAL, &val, C_COM, &com, C_STR, &was_str, -1);
        char card[PM_CARD_LEN + 1];
        int bad = 0;
        if (key[0] && !pm_key_valid(key)) bad = 1;
        else if (key[0] && pm_key_structural(key)) bad = 2;
        if (bad) {
            pm_message(GTK_MESSAGE_ERROR, bad == 1 ?
                _("Renglón %d: «%s» no es una palabra clave FITS válida (hasta 8 caracteres: A-Z, 0-9, - y _).") :
                _("Renglón %d: «%s» la escribe el programa al guardar; no se puede editar."), line, key);
            g_free(key); g_free(val); g_free(com);
            pm_header_free(h);
            return;
        }
        if (!key[0] || !strcmp(key, "COMMENT") || !strcmp(key, "HISTORY"))
            pm_card_make(card, key, NULL, 0, com[0] ? com : val);
        else {
            /* Una cadena sigue siendo cadena; un valor nuevo o numérico es
             * número o lógico si lo parece y cadena si no. */
            int is_str = was_str || !looks_numeric(val);
            pm_card_make(card, key, val, is_str, com);
        }
        pm_header_append_card(h, card);
        g_free(key); g_free(val); g_free(com);
        ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(E.store), &it);
    }
    int before = img->hdr->n;
    pm_header_free(img->hdr);
    img->hdr = h;
    img->modified = 1;
    pm_log("header.edit", "file=%s cards=%d->%d", img->path ? img->path : "-", before, h->n);
    for (GList *l = A.wins; l; l = l->next)
        if (((PmWin *)l->data)->doc == E.win->doc) pm_win_set_title(l->data);
    g_free(E.win->doc->kind);
    E.win->doc->kind = g_strdup(pm_image_kind(img));
    pm_session_refresh();
    pm_headedit_load(E.win);
    pm_mirilla_update(A.active);
    pm_status(1, _("Cabecera actualizada. Se escribe al guardar (Ctrl+S)."));
}

static GtkTreeViewColumn *col(const char *title, int c, int width)
{
    GtkCellRenderer *r = gtk_cell_renderer_text_new();
    g_object_set(r, "editable", TRUE, NULL);
    g_signal_connect(r, "edited", G_CALLBACK(on_edited), GINT_TO_POINTER(c));
    GtkTreeViewColumn *tc = gtk_tree_view_column_new_with_attributes(title, r, "text", c, NULL);
    gtk_tree_view_column_set_resizable(tc, TRUE);
    gtk_tree_view_column_set_sizing(tc, GTK_TREE_VIEW_COLUMN_FIXED);
    gtk_tree_view_column_set_fixed_width(tc, width);
    return tc;
}

GtkWidget *pm_headedit_new(void)
{
    memset(&E, 0, sizeof E);
    GtkWidget *vb = gtk_vbox_new(FALSE, 3);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 3);
    E.info = gtk_label_new(_("Sin imagen"));
    gtk_misc_set_alignment(GTK_MISC(E.info), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(E.info), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(vb), E.info, FALSE, FALSE, 0);

    E.store = gtk_list_store_new(C_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_BOOLEAN);
    E.tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(E.store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(E.tree), TRUE);
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(E.tree), TRUE);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(E.tree), C_KEY);
    gtk_tree_view_append_column(GTK_TREE_VIEW(E.tree), col(_("Clave"), C_KEY, 74));
    gtk_tree_view_append_column(GTK_TREE_VIEW(E.tree), col(_("Valor"), C_VAL, 130));
    gtk_tree_view_append_column(GTK_TREE_VIEW(E.tree), col(_("Comentario"), C_COM, 200));
    {
        PangoFontDescription *fd = pango_font_description_from_string("Monospace 8");
        gtk_widget_modify_font(E.tree, fd);
        pango_font_description_free(fd);
    }
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), E.tree);
    gtk_box_pack_start(GTK_BOX(vb), sw, TRUE, TRUE, 0);

    GtkWidget *bb = gtk_hbox_new(FALSE, 4);
    GtkWidget *add = gtk_button_new_with_label(_("Agregar"));
    GtkWidget *del = gtk_button_new_with_label(_("Borrar"));
    E.revert = gtk_button_new_with_label(_("Deshacer"));
    E.apply = gtk_button_new_with_label(_("Aplicar"));
    gtk_widget_set_tooltip_text(add, _("Agregar una tarjeta debajo de la seleccionada"));
    gtk_widget_set_tooltip_text(E.apply, _("Validar y pasar los cambios a la imagen (se escriben al guardar)"));
    g_signal_connect(add, "clicked", G_CALLBACK(on_add), NULL);
    g_signal_connect(del, "clicked", G_CALLBACK(on_del), NULL);
    g_signal_connect(E.revert, "clicked", G_CALLBACK(on_revert), NULL);
    g_signal_connect(E.apply, "clicked", G_CALLBACK(on_apply), NULL);
    gtk_box_pack_start(GTK_BOX(bb), add, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bb), del, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), E.apply, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), E.revert, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 0);
    {
        PangoFontDescription *f = pango_font_description_from_string("Sans 8");
        GtkWidget *bs[] = { add, del, E.revert, E.apply };
        for (int i = 0; i < 4; i++) gtk_widget_modify_font(gtk_bin_get_child(GTK_BIN(bs[i])), f);
        pango_font_description_free(f);
    }
    gtk_box_set_spacing(GTK_BOX(bb), 2);
    set_dirty(0);
    return vb;
}

/* ------------------------------------------------------------------ saneamiento de cabeceras */

void pm_hdrfix_config(HfConfig *h)
{
    hf_config_init(h);
    if (isfinite(A.cfg.site_lat) && isfinite(A.cfg.site_lon)) { h->lat = A.cfg.site_lat; h->lon = A.cfg.site_lon; }
    snprintf(h->observer, sizeof h->observer, "%.71s", A.cfg.obs_name);
    h->focal_mm = A.cfg.focal_mm;
    h->aperture_mm = A.cfg.aperture_mm;
    h->pixel_um = A.cfg.pixel_um > 0 ? A.cfg.pixel_um * (A.cfg.binning > 0 ? A.cfg.binning : 1) : 0;
    h->gain = A.cfg.gain;
    snprintf(h->software, sizeof h->software, "Photometria %s", PM_VERSION);
}

/* Escribe en el archivo (solo la cabecera) las entradas tildadas, con sus HISTORY. 0 si salió bien. */
int pm_hdrfix_write(const char *path, const HfList *l, const char *software, char *err, size_t errlen)
{
    const char *keys[128];
    if (hf_keys(l->it, l->n, keys, 128) == 0) return 0;
    if (access(path, W_OK)) { snprintf(err, errlen, "%s", _("el archivo es de solo lectura: no se toca")); return 1; }
    PmHeader *add = pm_header_new();
    for (int j = 0; j < l->n; j++) {
        const HfItem *it = &l->it[j];
        if (it->kind == HF_NOTE || !it->on || !it->key[0]) continue;
        char card[81];
        hf_card(it, software, card);
        pm_header_append_card(add, card);
    }
    for (int j = 0; j < l->n; j++) {
        const HfItem *it = &l->it[j];
        if (it->kind == HF_NOTE || !it->on || !it->key[0]) continue;
        char hist[200];
        hf_history(it, software, hist, sizeof hist);
        hf_add_history(add, hist);
    }
    int r = pm_fits_update_header(path, keys, add, err, errlen) != PM_OK;
    pm_header_free(add);
    return r;
}

typedef struct {
    char     *path, *name;
    PmHeader *hdr;          /* de la imagen abierta, o leída del archivo */
    int       own;          /* hdr leída acá (se libera) */
    PmDoc    *doc;          /* abierta en la mesa */
    int       series;       /* índice en la serie, o -1 */
    int       w, h;
} HfImg;

/* Las imágenes abiertas que vienen de un archivo y los cuadros de la serie, sin repetir. */
void pm_hdrfix_window(void)
{
    GArray *v = g_array_new(FALSE, TRUE, sizeof(HfImg));
    for (GList *l = A.docs; l; l = l->next) {
        PmDoc *d = l->data;
        if (!d->img->path) continue;
        HfImg x = { g_strdup(d->img->path), g_strdup(pm_image_name(d->img)), d->img->hdr, 0, d, -1, d->img->w, d->img->h };
        g_array_append_val(v, x);
    }
    PmSeries *s = pm_series_shared();
    for (int i = 0; s && i < s->n; i++) {
        int dup = 0;
        for (guint k = 0; k < v->len; k++) if (!strcmp(g_array_index(v, HfImg, k).path, s->f[i].path)) { g_array_index(v, HfImg, k).series = i; dup = 1; }
        if (dup) continue;
        PmHeader *h = NULL;
        int w, hh, nc;
        char m[256];
        if (pm_fits_read_header(s->f[i].path, &h, &w, &hh, &nc, m, sizeof m) != PM_OK) continue;
        HfImg x = { g_strdup(s->f[i].path), g_strdup(s->f[i].name), h, 1, NULL, i, w, hh };
        g_array_append_val(v, x);
    }
    int n = (int)v->len;
    if (!n) {
        pm_message(GTK_MESSAGE_INFO, "%s", _("No hay imágenes abiertas desde un archivo ni una serie: la cabecera se sanea en el archivo FITS."));
        g_array_free(v, TRUE);
        return;
    }
    HfConfig hc;
    pm_hdrfix_config(&hc);
    HfList *L = g_new0(HfList, n);
    char **names = g_new0(char *, n);
    for (int i = 0; i < n; i++) {
        HfImg *x = &g_array_index(v, HfImg, i);
        hf_analyze(x->hdr, x->w, x->h, &hc, &L[i]);
        names[i] = x->name;
    }
    static int backup = 0;
    if (hdrfix_dialog(GTK_WINDOW(A.window), n, names, L, &backup)) {
        GString *errs = g_string_new(NULL);
        int series_changed = 0;
        for (int i = 0; i < n; i++) {
            HfImg *x = &g_array_index(v, HfImg, i);
            const char *keys[128];
            if (hf_keys(L[i].it, L[i].n, keys, 128) == 0) continue;
            char err[400];
            if (backup && hdrfix_backup(x->path, err, sizeof err)) { g_string_append_printf(errs, "%s: %s\n", x->name, err); continue; }
            if (pm_hdrfix_write(x->path, &L[i], hc.software, err, sizeof err))
                g_string_append_printf(errs, "%s: %s\n", x->name, err);
            else {
                if (x->doc) hf_apply(x->doc->img->hdr, L[i].it, L[i].n, hc.software);   /* la abierta queda igual que el archivo */
                if (x->series >= 0) { pm_series_reread(s, x->series); series_changed = 1; }
            }
        }
        char t[200];
        hdrfix_summary(n, L, t, sizeof t);
        if (errs->len) pm_message(GTK_MESSAGE_ERROR, _("No se pudieron escribir algunas cabeceras:\n%s"), errs->str);
        else pm_status(0, "%s", t);
        g_string_free(errs, TRUE);
        if (series_changed) pm_series_shared_changed();
        if (E.win) pm_headedit_load(E.win);
    }
    for (int i = 0; i < n; i++) {
        HfImg *x = &g_array_index(v, HfImg, i);
        hf_list_free(&L[i]);
        if (x->own) pm_header_free(x->hdr);
        g_free(x->path); g_free(x->name);
    }
    g_free(L); g_free(names);
    g_array_free(v, TRUE);
}
