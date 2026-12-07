/* Photometria — ventana de color: combinar imágenes de filtros en RGB o
 * LRGB (con alineado estimado y balance con las estrellas), alinear los
 * canales de una imagen color (dispersión atmosférica en planetaria) y
 * separar canales.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/rgb.h"
#include "../core/load.h"
#include "i18n.h"

#include <math.h>
#include <string.h>

static const char *const chname[4] = { "L", "R", "G", "B" };

static struct {
    GtkWidget *win, *nb;
    /* combinar */
    GtkWidget *img[4], *wt[4], *cx[4], *cy[4], *info[4], *method, *subbg, *msg;
    PmXform xf[4];
    PmDoc *docs[64];
    int ndocs;
    /* alinear una color */
    GtkWidget *a_src, *a_method, *a_cx[3], *a_cy[3], *a_info[3], *a_msg;
    PmDoc *a_doc;
    PmXform a_xf[3];
    int updating;
} R;

static void set_msg(GtkWidget *l, const char *t, int err)
{
    char *m = g_markup_printf_escaped(err ? "<span foreground='#c00000'>%s</span>" : "%s", t);
    gtk_label_set_markup(GTK_LABEL(l), m);
    g_free(m);
}

static void busy(int on)
{
    GdkCursor *c = on ? gdk_cursor_new(GDK_WATCH) : NULL;
    if (R.win->window) gdk_window_set_cursor(R.win->window, c);
    if (c) gdk_cursor_unref(c);
    while (gtk_events_pending()) gtk_main_iteration();
}

/* ---------- combinar ---------- */

static PmDoc *row_doc(int k)
{
    int i = gtk_combo_box_get_active(GTK_COMBO_BOX(R.img[k])) - 1;
    if (i < 0 || i >= R.ndocs || !g_list_find(A.docs, R.docs[i])) return NULL;
    return R.docs[i];
}

static int row_chan(int k, const PmImage *img)
{
    if (img->nchan != 3) return 0;
    return k == 0 ? 1 : k - 1;
}

/* El canal por el filtro de la cabecera: R, Red, Rojo… */
static int guess_row(const PmImage *img)
{
    char t[32];
    if (!pm_header_get_str(img->hdr, "FILTER", t, sizeof t)) return -1;
    for (char *p = t; *p; p++) *p = (char)g_ascii_tolower(*p);
    g_strstrip(t);
    if (!strcmp(t, "l") || g_str_has_prefix(t, "lum") || !strcmp(t, "clear") || !strcmp(t, "c")) return 0;
    if (!strcmp(t, "r") || g_str_has_prefix(t, "red") || g_str_has_prefix(t, "rojo") || !strcmp(t, "rc")) return 1;
    if (!strcmp(t, "g") || g_str_has_prefix(t, "green") || g_str_has_prefix(t, "verde") || !strcmp(t, "v")) return 2;
    if (!strcmp(t, "b") || g_str_has_prefix(t, "blue") || g_str_has_prefix(t, "azul")) return 3;
    return -1;
}

static void show_xf(int k)
{
    R.updating = 1;
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(R.cx[k]), R.xf[k].c);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(R.cy[k]), R.xf[k].f);
    R.updating = 0;
}

static void refresh(void)
{
    PmDoc *keep[4];
    for (int k = 0; k < 4; k++) keep[k] = R.img[k] ? row_doc(k) : NULL;
    R.ndocs = 0;
    for (GList *l = A.docs; l && R.ndocs < 64; l = l->next) R.docs[R.ndocs++] = l->data;
    int auto_pick = !keep[1] && !keep[2] && !keep[3];
    for (int k = 0; k < 4; k++) {
        GtkTreeModel *m = gtk_combo_box_get_model(GTK_COMBO_BOX(R.img[k]));
        R.updating = 1;
        while (gtk_tree_model_iter_n_children(m, NULL) > 0) gtk_combo_box_remove_text(GTK_COMBO_BOX(R.img[k]), 0);
        gtk_combo_box_append_text(GTK_COMBO_BOX(R.img[k]), _("(ninguna)"));
        int act = 0;
        for (int i = 0; i < R.ndocs; i++) {
            const PmImage *im = R.docs[i]->img;
            char fb[32];
            const char *f = pm_header_get_str(im->hdr, "FILTER", fb, sizeof fb) ? fb : NULL;
            char t[300];
            snprintf(t, sizeof t, "%s%s%s%s%s", pm_image_name(im), f ? "  [" : "", f ? f : "", f ? "]" : "", im->nchan == 3 ? _("  (color)") : "");
            gtk_combo_box_append_text(GTK_COMBO_BOX(R.img[k]), t);
            if (R.docs[i] == keep[k]) act = i + 1;
            else if (auto_pick && !act && guess_row(im) == k) act = i + 1;
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(R.img[k]), act);
        R.updating = 0;
    }
}

static int ref_row(void)
{
    if (row_doc(2)) return 2;
    for (int k = 1; k <= 3; k++) if (row_doc(k)) return k;
    return -1;
}

static void on_img_changed(GtkWidget *w, gpointer d)
{
    if (R.updating) return;
    int k = GPOINTER_TO_INT(d);
    pm_xform_identity(&R.xf[k]);
    show_xf(k);
    gtk_label_set_text(GTK_LABEL(R.info[k]), "");
}

static void on_xf_spin(GtkWidget *w, gpointer d)
{
    if (R.updating) return;
    int k = GPOINTER_TO_INT(d);
    R.xf[k].c = gtk_spin_button_get_value(GTK_SPIN_BUTTON(R.cx[k]));
    R.xf[k].f = gtk_spin_button_get_value(GTK_SPIN_BUTTON(R.cy[k]));
}

static void on_estimate(GtkButton *b, gpointer d)
{
    int rr = ref_row();
    if (rr < 0) { set_msg(R.msg, _("Elegí al menos una imagen de color (R, G o B)."), 1); return; }
    int m = gtk_combo_box_get_active(GTK_COMBO_BOX(R.method));
    PmDoc *rd = row_doc(rr);
    busy(1);
    GString *g = g_string_new(NULL);
    for (int k = 0; k < 4; k++) {
        PmDoc *dd = row_doc(k);
        pm_xform_identity(&R.xf[k]);
        gtk_label_set_text(GTK_LABEL(R.info[k]), "");
        if (!dd || m == 0) { show_xf(k); continue; }
        if (k == rr) { show_xf(k); gtk_label_set_text(GTK_LABEL(R.info[k]), _("referencia")); continue; }
        double q;
        char msg[200], t[120];
        if (pm_rgb_estimate(rd->img, row_chan(rr, rd->img), dd->img, row_chan(k, dd->img), (PmShiftMethod)(m - 1), &R.xf[k], &q, msg, sizeof msg)) {
            snprintf(t, sizeof t, "%s", _("no se pudo"));
            g_string_append_printf(g, "%s: %s ", chname[k], msg);
        } else if (m - 1 == PM_SHIFT_STARS)
            snprintf(t, sizeof t, _("%.0f estrellas · giro %.2f° · escala %.4f"), q, pm_xform_rotation_deg(&R.xf[k]), pm_xform_scale(&R.xf[k]));
        else if (m - 1 == PM_SHIFT_PHASE) snprintf(t, sizeof t, _("pico %.2f"), q);
        else snprintf(t, sizeof t, "%s", _("centro de brillo"));
        gtk_label_set_text(GTK_LABEL(R.info[k]), t);
        show_xf(k);
    }
    busy(0);
    set_msg(R.msg, g->len ? g->str : _("Corrimientos estimados: se pueden retocar a mano antes de combinar."), g->len > 0);
    g_string_free(g, TRUE);
}

/* Las entradas y el tamaño del resultado (el de la referencia). */
static int inputs(PmRgbIn in[4], int *w, int *h, int unit_weights)
{
    int rr = ref_row();
    if (rr < 0) return -1;
    memset(in, 0, sizeof(PmRgbIn) * 4);
    for (int k = 0; k < 4; k++) {
        PmDoc *d = row_doc(k);
        if (!d) continue;
        in[k].img = d->img;
        in[k].chan = row_chan(k, d->img);
        in[k].t = R.xf[k];
        in[k].weight = unit_weights ? 1 : gtk_spin_button_get_value(GTK_SPIN_BUTTON(R.wt[k]));
    }
    *w = row_doc(rr)->img->w;
    *h = row_doc(rr)->img->h;
    return 0;
}

static void on_balance(GtkButton *b, gpointer d)
{
    PmRgbIn in[4];
    int w, h;
    if (inputs(in, &w, &h, 1) || !in[1].img || !in[2].img || !in[3].img) { set_msg(R.msg, _("Hacen falta R, G y B."), 1); return; }
    in[0].img = NULL;
    busy(1);
    char msg[200];
    PmImage *rgb = pm_rgb_combine(in, w, h, 1, msg, sizeof msg);
    double wt[3];
    int n = rgb ? pm_rgb_star_balance(rgb, wt) : 0;
    pm_image_free(rgb);
    busy(0);
    if (!n) { set_msg(R.msg, _("No hay suficientes estrellas sin saturar para el balance (hacen falta 3)."), 1); return; }
    for (int c = 0; c < 3; c++) gtk_spin_button_set_value(GTK_SPIN_BUTTON(R.wt[c + 1]), wt[c]);
    char t[200];
    snprintf(t, sizeof t, _("Balance con %d estrellas: R × %.3f, G × 1, B × %.3f (las estrellas quedan blancas en promedio)."), n, wt[0], wt[2]);
    set_msg(R.msg, t, 0);
}

static void on_combine(GtkButton *b, gpointer d)
{
    refresh();
    PmRgbIn in[4];
    int w, h;
    if (inputs(in, &w, &h, 0)) { set_msg(R.msg, _("Elegí al menos una imagen de color (R, G o B)."), 1); return; }
    busy(1);
    char msg[200];
    PmImage *out = pm_rgb_combine(in, w, h, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(R.subbg)), msg, sizeof msg);
    busy(0);
    if (!out) { set_msg(R.msg, msg, 1); return; }
    char hist[300];
    for (int k = 0; k < 4; k++) {
        if (!in[k].img) continue;
        snprintf(hist, sizeof hist, "Combinacion %s: %s = %s, peso %.4g, corrimiento %.3f %.3f", in[0].img ? "LRGB" : "RGB",
                 chname[k], pm_image_name(in[k].img), in[k].weight, in[k].t.c, in[k].t.f);
        pm_header_add_history(out->hdr, hist);
    }
    pm_header_set_str(out->hdr, "FILTER", in[0].img ? "LRGB" : "RGB", NULL);
    const PmImage *src = in[ref_row()].img;
    char *dir = src->path ? g_path_get_dirname(src->path) : g_strdup(A.last_dir[0] ? A.last_dir : ".");
    char *path = g_build_filename(dir, in[0].img ? "lrgb.fits" : "rgb.fits", NULL);
    pm_image_set_path(out, path);
    pm_log("rgb", "%s out=%s", in[0].img ? "LRGB" : "RGB", path);
    pm_open_image(out, PM_PRESET_BRIGHT);
    set_msg(R.msg, _("Listo: se abrió la imagen color (Ctrl+S para guardarla). Para estirarla: Imagen → Transformación de escala."), 0);
    g_free(dir);
    g_free(path);
}

/* ---------- alinear los canales de una imagen color ---------- */

static void a_show(void)
{
    R.updating = 1;
    for (int c = 0; c < 3; c++) {
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(R.a_cx[c]), R.a_xf[c].c);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(R.a_cy[c]), R.a_xf[c].f);
    }
    R.updating = 0;
}

static void a_use_active(void)
{
    R.a_doc = A.active && A.active->doc->img->nchan == 3 ? A.active->doc : NULL;
    for (int c = 0; c < 3; c++) { pm_xform_identity(&R.a_xf[c]); gtk_label_set_text(GTK_LABEL(R.a_info[c]), ""); }
    a_show();
    char t[300];
    if (R.a_doc) snprintf(t, sizeof t, _("Imagen color: %s"), pm_image_name(R.a_doc->img));
    else snprintf(t, sizeof t, "%s", _("La ventana activa no es una imagen color."));
    gtk_label_set_text(GTK_LABEL(R.a_src), t);
}

static void on_a_active(GtkButton *b, gpointer d) { a_use_active(); }

static void on_a_spin(GtkWidget *w, gpointer d)
{
    if (R.updating) return;
    int c = GPOINTER_TO_INT(d);
    R.a_xf[c].c = gtk_spin_button_get_value(GTK_SPIN_BUTTON(R.a_cx[c]));
    R.a_xf[c].f = gtk_spin_button_get_value(GTK_SPIN_BUTTON(R.a_cy[c]));
}

static void on_a_estimate(GtkButton *b, gpointer d)
{
    if (!R.a_doc || !g_list_find(A.docs, R.a_doc)) { set_msg(R.a_msg, _("Elegí una imagen color y apretá «Usar la activa»."), 1); return; }
    int m = gtk_combo_box_get_active(GTK_COMBO_BOX(R.a_method));
    const PmImage *img = R.a_doc->img;
    busy(1);
    for (int c = 0; c < 3; c += 2) {
        double q;
        char msg[200], t[100];
        if (pm_rgb_estimate(img, 1, img, c, (PmShiftMethod)m, &R.a_xf[c], &q, msg, sizeof msg)) {
            gtk_label_set_text(GTK_LABEL(R.a_info[c]), _("no se pudo"));
            set_msg(R.a_msg, msg, 1);
            continue;
        }
        if (m == PM_SHIFT_PHASE) snprintf(t, sizeof t, _("pico %.2f"), q);
        else if (m == PM_SHIFT_STARS) snprintf(t, sizeof t, _("%.0f estrellas"), q);
        else snprintf(t, sizeof t, "%s", _("centro de brillo"));
        gtk_label_set_text(GTK_LABEL(R.a_info[c]), t);
    }
    pm_xform_identity(&R.a_xf[1]);
    gtk_label_set_text(GTK_LABEL(R.a_info[1]), _("referencia"));
    busy(0);
    a_show();
    char t[200];
    snprintf(t, sizeof t, _("R se corre %.2f, %.2f px y B %.2f, %.2f px para coincidir con G."), R.a_xf[0].c, R.a_xf[0].f, R.a_xf[2].c, R.a_xf[2].f);
    set_msg(R.a_msg, t, 0);
}

static void on_a_apply(GtkButton *b, gpointer d)
{
    if (!R.a_doc || !g_list_find(A.docs, R.a_doc)) { set_msg(R.a_msg, _("Elegí una imagen color y apretá «Usar la activa»."), 1); return; }
    const PmImage *img = R.a_doc->img;
    PmRgbIn in[4];
    memset(in, 0, sizeof in);
    for (int c = 0; c < 3; c++) { in[c + 1].img = img; in[c + 1].chan = c; in[c + 1].t = R.a_xf[c]; in[c + 1].weight = 1; }
    busy(1);
    char msg[200];
    PmImage *out = pm_rgb_combine(in, img->w, img->h, 0, msg, sizeof msg);
    busy(0);
    if (!out) { set_msg(R.a_msg, msg, 1); return; }
    char hist[200];
    snprintf(hist, sizeof hist, "Canales alineados: R %.3f %.3f, B %.3f %.3f px", R.a_xf[0].c, R.a_xf[0].f, R.a_xf[2].c, R.a_xf[2].f);
    pm_header_add_history(out->hdr, hist);
    const char *name = pm_image_name(img), *dot = strrchr(name, '.');
    char *dir = img->path ? g_path_get_dirname(img->path) : g_strdup(A.last_dir[0] ? A.last_dir : ".");
    char *file = g_strdup_printf("%.*s_rgbalin.fits", dot ? (int)(dot - name) : (int)strlen(name), name);
    char *path = g_build_filename(dir, file, NULL);
    pm_image_set_path(out, path);
    pm_log("rgbalign", "file=%s %s out=%s", img->path ? img->path : "-", hist, path);
    pm_open_image(out, PM_PRESET_PLANET);
    g_free(dir); g_free(file); g_free(path);
    set_msg(R.a_msg, _("Listo: imagen nueva con los canales alineados (los bordes corridos quedan sin dato)."), 0);
}

/* ---------- separar ---------- */

void pm_rgb_split_active(void)
{
    PmWin *w = A.active;
    if (!w || w->doc->img->nchan != 3) { pm_message(GTK_MESSAGE_INFO, _("La ventana activa no es una imagen color.")); return; }
    PmImage *o[3];
    if (pm_rgb_split(w->doc->img, o)) { pm_message(GTK_MESSAGE_ERROR, _("Sin memoria.")); return; }
    const PmImage *img = w->doc->img;
    const char *name = pm_image_name(img), *dot = strrchr(name, '.');
    char *dir = img->path ? g_path_get_dirname(img->path) : g_strdup(A.last_dir[0] ? A.last_dir : ".");
    static const char *const suf[3] = { "R", "G", "B" };
    for (int c = 0; c < 3; c++) {
        char *file = g_strdup_printf("%.*s_%s.fits", dot ? (int)(dot - name) : (int)strlen(name), name, suf[c]);
        char *path = g_build_filename(dir, file, NULL);
        pm_image_set_path(o[c], path);
        o[c]->modified = 1;
        pm_header_set_str(o[c]->hdr, "FILTER", suf[c], _("canal de una imagen color"));
        char h[300];
        snprintf(h, sizeof h, "Canal %s de %s", suf[c], name);
        pm_header_add_history(o[c]->hdr, h);
        pm_open_image(o[c], PM_PRESET_AUTO);
        g_free(file);
        g_free(path);
    }
    g_free(dir);
    pm_log("rgbsplit", "file=%s", img->path ? img->path : "-");
    pm_mdi_tile(0);
}

/* ---------- construcción ---------- */

static GtkWidget *mkspin(double lo, double hi, double st, int dg, double v, GCallback cb, int k)
{
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, st);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), dg);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), v);
    gtk_entry_set_width_chars(GTK_ENTRY(s), 7);
    if (cb) g_signal_connect(s, "value-changed", cb, GINT_TO_POINTER(k));
    return s;
}

static GtkWidget *hdr(const char *t)
{
    GtkWidget *l = gtk_label_new(NULL);
    char *m = g_markup_printf_escaped("<b>%s</b>", t);
    gtk_label_set_markup(GTK_LABEL(l), m);
    g_free(m);
    return l;
}

static GtkWidget *note(const char *t)
{
    GtkWidget *l = gtk_label_new(t);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_widget_set_size_request(l, 640, -1);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0);
    PangoFontDescription *f = pango_font_description_from_string("Sans 8");
    gtk_widget_modify_font(l, f);
    pango_font_description_free(f);
    return l;
}

static void build(void)
{
    R.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(R.win), _("Color RGB — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(R.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(R.win), TRUE);
    g_signal_connect(R.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    R.nb = gtk_notebook_new();
    gtk_container_set_border_width(GTK_CONTAINER(R.nb), 6);
    gtk_container_add(GTK_CONTAINER(R.win), R.nb);

    /* combinar */
    GtkWidget *v = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(v), 6);
    GtkWidget *t = gtk_table_new(5, 7, FALSE);
    gtk_table_set_col_spacings(GTK_TABLE(t), 6);
    gtk_table_set_row_spacings(GTK_TABLE(t), 3);
    const char *hs[] = { N_("Canal"), N_("Imagen"), N_("Peso"), N_("Corregir x"), N_("Corregir y"), N_("Estimación") };
    for (int i = 0; i < 6; i++) gtk_table_attach(GTK_TABLE(t), hdr(_(hs[i])), (guint)i, (guint)i + 1, 0, 1, GTK_FILL, 0, 0, 0);
    for (int k = 0; k < 4; k++) {
        GtkWidget *l = gtk_label_new(chname[k]);
        gtk_table_attach(GTK_TABLE(t), l, 0, 1, (guint)k + 1, (guint)k + 2, GTK_FILL, 0, 0, 0);
        R.img[k] = gtk_combo_box_new_text();
        gtk_widget_set_size_request(R.img[k], 240, -1);
        g_signal_connect(R.img[k], "changed", G_CALLBACK(on_img_changed), GINT_TO_POINTER(k));
        gtk_table_attach(GTK_TABLE(t), R.img[k], 1, 2, (guint)k + 1, (guint)k + 2, GTK_FILL | GTK_EXPAND, 0, 0, 0);
        R.wt[k] = mkspin(0.01, 100, 0.01, 3, 1, NULL, k);
        gtk_widget_set_tooltip_text(R.wt[k], k ? _("Multiplicador del canal (balance de color)") : _("La luminancia se escala sola; el peso casi no influye"));
        gtk_table_attach(GTK_TABLE(t), R.wt[k], 2, 3, (guint)k + 1, (guint)k + 2, GTK_FILL, 0, 0, 0);
        R.cx[k] = mkspin(-5000, 5000, 0.05, 2, 0, G_CALLBACK(on_xf_spin), k);
        R.cy[k] = mkspin(-5000, 5000, 0.05, 2, 0, G_CALLBACK(on_xf_spin), k);
        gtk_widget_set_tooltip_text(R.cx[k], _("Píxeles que se corre el canal para coincidir con la referencia (G)"));
        gtk_widget_set_tooltip_text(R.cy[k], _("Píxeles que se corre el canal para coincidir con la referencia (G)"));
        gtk_table_attach(GTK_TABLE(t), R.cx[k], 3, 4, (guint)k + 1, (guint)k + 2, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(t), R.cy[k], 4, 5, (guint)k + 1, (guint)k + 2, GTK_FILL, 0, 0, 0);
        R.info[k] = gtk_label_new("");
        gtk_misc_set_alignment(GTK_MISC(R.info[k]), 0, 0.5);
        gtk_table_attach(GTK_TABLE(t), R.info[k], 5, 6, (guint)k + 1, (guint)k + 2, GTK_FILL, 0, 0, 0);
        pm_xform_identity(&R.xf[k]);
    }
    gtk_box_pack_start(GTK_BOX(v), t, FALSE, FALSE, 0);
    GtkWidget *h = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(h), gtk_label_new(_("Alinear con")), FALSE, FALSE, 0);
    R.method = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.method), _("Nada (ya están alineadas)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.method), _("Correlación de fase (planetas, Luna, nebulosas)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.method), _("Estrellas (también giro y escala)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.method), _("Centro de brillo"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(R.method), 1);
    gtk_box_pack_start(GTK_BOX(h), R.method, FALSE, FALSE, 0);
    GtkWidget *est = gtk_button_new_with_label(_("Estimar corrimientos"));
    g_signal_connect(est, "clicked", G_CALLBACK(on_estimate), NULL);
    gtk_box_pack_start(GTK_BOX(h), est, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), h, FALSE, FALSE, 0);
    GtkWidget *h2 = gtk_hbox_new(FALSE, 6);
    R.subbg = gtk_check_button_new_with_label(_("Restar el fondo de cada canal"));
    gtk_widget_set_tooltip_text(R.subbg, _("El cielo queda en cero en los tres canales: fondo neutro"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(R.subbg), TRUE);
    gtk_box_pack_start(GTK_BOX(h2), R.subbg, FALSE, FALSE, 0);
    GtkWidget *bal = gtk_button_new_with_label(_("Balance con las estrellas"));
    gtk_widget_set_tooltip_text(bal, _("Pesos para que las estrellas del campo salgan blancas en promedio"));
    g_signal_connect(bal, "clicked", G_CALLBACK(on_balance), NULL);
    gtk_box_pack_start(GTK_BOX(h2), bal, FALSE, FALSE, 0);
    GtkWidget *go = gtk_button_new_with_label(_("Combinar"));
    g_signal_connect(go, "clicked", G_CALLBACK(on_combine), NULL);
    gtk_box_pack_end(GTK_BOX(h2), go, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), h2, FALSE, FALSE, 0);
    R.msg = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(R.msg), TRUE);
    gtk_misc_set_alignment(GTK_MISC(R.msg), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(v), R.msg, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), note(_("Las imágenes se reconocen por el FILTER de la cabecera. La referencia es G (o el primer canal que haya); "
        "el resultado tiene su tamaño. Con L (luminancia) se hace LRGB: el detalle sale de L y el color de R, G y B. "
        "Las imágenes color de la lista aportan el canal que corresponde.")), FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(R.nb), v, gtk_label_new(_("Combinar R, G, B (y L)")));

    /* alinear una imagen color */
    GtkWidget *av = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(av), 6);
    GtkWidget *ah = gtk_hbox_new(FALSE, 6);
    R.a_src = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(R.a_src), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(ah), R.a_src, TRUE, TRUE, 0);
    GtkWidget *ua = gtk_button_new_with_label(_("Usar la activa"));
    g_signal_connect(ua, "clicked", G_CALLBACK(on_a_active), NULL);
    gtk_box_pack_end(GTK_BOX(ah), ua, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(av), ah, FALSE, FALSE, 0);
    GtkWidget *at = gtk_table_new(4, 4, FALSE);
    gtk_table_set_col_spacings(GTK_TABLE(at), 6);
    const char *ah2[] = { N_("Canal"), N_("Corregir x"), N_("Corregir y"), N_("Estimación") };
    for (int i = 0; i < 4; i++) gtk_table_attach(GTK_TABLE(at), hdr(_(ah2[i])), (guint)i, (guint)i + 1, 0, 1, GTK_FILL, 0, 0, 0);
    for (int c = 0; c < 3; c++) {
        gtk_table_attach(GTK_TABLE(at), gtk_label_new(chname[c + 1]), 0, 1, (guint)c + 1, (guint)c + 2, GTK_FILL, 0, 0, 0);
        R.a_cx[c] = mkspin(-500, 500, 0.05, 2, 0, G_CALLBACK(on_a_spin), c);
        R.a_cy[c] = mkspin(-500, 500, 0.05, 2, 0, G_CALLBACK(on_a_spin), c);
        gtk_widget_set_sensitive(R.a_cx[c], c != 1);
        gtk_widget_set_sensitive(R.a_cy[c], c != 1);
        gtk_table_attach(GTK_TABLE(at), R.a_cx[c], 1, 2, (guint)c + 1, (guint)c + 2, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(at), R.a_cy[c], 2, 3, (guint)c + 1, (guint)c + 2, GTK_FILL, 0, 0, 0);
        R.a_info[c] = gtk_label_new("");
        gtk_table_attach(GTK_TABLE(at), R.a_info[c], 3, 4, (guint)c + 1, (guint)c + 2, GTK_FILL, 0, 0, 0);
        pm_xform_identity(&R.a_xf[c]);
    }
    gtk_box_pack_start(GTK_BOX(av), at, FALSE, FALSE, 0);
    GtkWidget *ab = gtk_hbox_new(FALSE, 6);
    R.a_method = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.a_method), _("Correlación de fase"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.a_method), _("Estrellas"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.a_method), _("Centro de brillo"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(R.a_method), 0);
    gtk_box_pack_start(GTK_BOX(ab), R.a_method, FALSE, FALSE, 0);
    GtkWidget *ae = gtk_button_new_with_label(_("Estimar"));
    g_signal_connect(ae, "clicked", G_CALLBACK(on_a_estimate), NULL);
    gtk_box_pack_start(GTK_BOX(ab), ae, FALSE, FALSE, 0);
    GtkWidget *ap = gtk_button_new_with_label(_("Aplicar (imagen nueva)"));
    g_signal_connect(ap, "clicked", G_CALLBACK(on_a_apply), NULL);
    gtk_box_pack_end(GTK_BOX(ab), ap, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(av), ab, FALSE, FALSE, 0);
    R.a_msg = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(R.a_msg), TRUE);
    gtk_misc_set_alignment(GTK_MISC(R.a_msg), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(av), R.a_msg, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(av), note(_("Cerca del horizonte la atmósfera separa los colores: el planeta queda con un borde rojo de un lado y azul del otro. "
        "Se corren R y B, con fracciones de píxel, para que coincidan con G (como el «RGB align» de los programas de planetaria). "
        "Conviene hacerlo antes de enfocar o estirar.")), FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(R.nb), av, gtk_label_new(_("Alinear los canales de una imagen color")));
    gtk_widget_show_all(R.nb);
}

void pm_rgb_window(int page)
{
    if (!R.win) build();
    refresh();
    a_use_active();
    if (page >= 0) gtk_notebook_set_current_page(GTK_NOTEBOOK(R.nb), page);
    gtk_widget_show(R.win);
    gtk_window_present(GTK_WINDOW(R.win));
}
