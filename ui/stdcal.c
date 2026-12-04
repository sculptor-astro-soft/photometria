/* Photometria — ventana "Calibración fotométrica estándar": coeficientes de
 * extinción (k′, k″), de transformación (ε) y puntos cero por filtro, con
 * un campo a varias alturas o con varios campos a distintas alturas.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "../core/load.h"
#include "../core/stdcal.h"
#include "../core/airmass.h"
#include "../core/fits.h"
#include "i18n.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAXF 8

enum { I_NAME, I_FILT, I_BAND, I_TIME, I_EXP, I_X, I_XSRC, I_IDX, I_COLS };
enum { E_BAND, E_COLOR, E_FITK, E_KFIX, E_FITE, E_EFIX, E_FITK2, E_COLS };
enum { S_FIELD, S_ID, S_BAND, S_CALC, S_CAT, S_DIFF, S_COLS };

typedef struct {
    GtkWidget *page, *name, *catlabel, *tv;
    GtkListStore *store;
} FieldUI;

static struct {
    GtkWidget *win, *mode, *nfields, *kap, *clip, *lat, *lon, *fnb, *rnb, *coef, *rband, *raxis, *stv, *status;
    GtkListStore *eqs, *stars;
    FieldUI fu[MAXF];
    PmScField F[MAXF];
    int nf;
    PmScObs *obs;
    int nobs;
    PmScFitCfg cfg[PM_SC_MAXB];
    PmScFit fit[PM_SC_MAXB];
    int nb, fitted;
    PmPlot *pres, *pboug, *plam;
    char lastdir[1024];
} C;

/* ---------- campos ---------- */

static void fmt_time(char *o, size_t n, double jd)
{
    if (!isfinite(jd)) { snprintf(o, n, "—"); return; }
    double h = fmod(jd + 0.5, 1) * 24;
    snprintf(o, n, "%02d:%02d:%02d", (int)h, (int)(h * 60) % 60, (int)(h * 3600) % 60);
}

static void refill_field(int i)
{
    FieldUI *u = &C.fu[i];
    PmScField *F = &C.F[i];
    gtk_list_store_clear(u->store);
    for (int j = 0; j < F->nim; j++) {
        PmScImage *im = &F->im[j];
        char tm[16], ex[16] = "—", X[16] = "—";
        fmt_time(tm, sizeof tm, im->jd);
        if (isfinite(im->exptime)) snprintf(ex, sizeof ex, "%g", im->exptime);
        if (isfinite(im->airmass)) snprintf(X, sizeof X, "%.4f", im->airmass);
        static const char *src[] = { N_("a mano"), N_("cabecera"), N_("calculada") };   /* «calculada» también si la cabecera traía el sitio en 0,0 */
        GtkTreeIter it;
        gtk_list_store_append(u->store, &it);
        gtk_list_store_set(u->store, &it, I_NAME, im->name, I_FILT, im->filter, I_BAND, im->band, I_TIME, tm, I_EXP, ex, I_X, X,
                           I_XSRC, isfinite(im->airmass) ? _(src[im->airmass_src]) : _("falta"), I_IDX, j, -1);
    }
    char t[400];
    if (F->has_cat) {
        GString *g = g_string_new(NULL);
        for (int b = 0; b < F->cat.nb; b++) g_string_append_printf(g, "%s%s", b ? ", " : "", F->cat.band[b]);
        snprintf(t, sizeof t, _("Catálogo: %d estrellas, bandas %s"), F->cat.n, g->str);
        g_string_free(g, TRUE);
    } else snprintf(t, sizeof t, _("Sin catálogo: solo se puede medir k′ (Bouguer, con las mismas estrellas a distintas alturas)"));
    gtk_label_set_text(GTK_LABEL(u->catlabel), t);
}

static void site(double *lat, double *lon)
{
    *lat = NAN; *lon = NAN;
    pm_parse_angle(gtk_entry_get_text(GTK_ENTRY(C.lat)), lat, NULL);
    pm_parse_angle(gtk_entry_get_text(GTK_ENTRY(C.lon)), lon, NULL);
}

static void on_add(GtkButton *b, gpointer d)
{
    int i = GPOINTER_TO_INT(d);
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Imágenes del campo (calibradas)"), GTK_WINDOW(C.win), GTK_FILE_CHOOSER_ACTION_OPEN,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_ADD, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(fc), TRUE);
    if (C.lastdir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), C.lastdir);
    else if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *dir = gtk_file_chooser_get_current_folder(GTK_FILE_CHOOSER(fc));
        if (dir) { snprintf(C.lastdir, sizeof C.lastdir, "%s", dir); g_free(dir); }
        GSList *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(fc));
        PmScParams sp;
        pm_sc_params_defaults(&sp);
        site(&sp.lat, &sp.lon);
        int bad = 0;
        char first[400] = "";
        for (GSList *l = files; l; l = l->next) {
            PmScField *F = &C.F[i];
            PmScImage im;
            char msg[400];
            if (pm_sc_image_init(&im, l->data, &sp, msg, sizeof msg)) { if (!bad++) snprintf(first, sizeof first, "%s", msg); continue; }
            F->im = realloc(F->im, sizeof(PmScImage) * (size_t)(F->nim + 1));
            F->im[F->nim++] = im;
        }
        g_slist_free_full(files, g_free);
        refill_field(i);
        C.fitted = 0;
        if (bad) pm_message(GTK_MESSAGE_WARNING, _("%d archivos no se pudieron agregar:\n%s"), bad, first);
    }
    gtk_widget_destroy(fc);
}

static void on_remove(GtkButton *b, gpointer d)
{
    int i = GPOINTER_TO_INT(d);
    GtkTreeIter it;
    GtkTreeModel *m;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(C.fu[i].tv)), &m, &it)) return;
    int j;
    gtk_tree_model_get(m, &it, I_IDX, &j, -1);
    PmScField *F = &C.F[i];
    free(F->im[j].path);
    free(F->im[j].name);
    memmove(&F->im[j], &F->im[j + 1], sizeof(PmScImage) * (size_t)(F->nim - j - 1));
    F->nim--;
    refill_field(i);
}

static void on_catalog(GtkButton *b, gpointer d)
{
    int i = GPOINTER_TO_INT(d);
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Catálogo de estándares del campo (CSV)"), GTK_WINDOW(C.win), GTK_FILE_CHOOSER_ACTION_OPEN,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    if (C.lastdir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), C.lastdir);
    GtkWidget *lab = gtk_label_new(_("Encabezado: id, x, y, V, B-V, V-R… (x, y en píxeles FITS de la PRIMERA imagen del campo).\n"
                                   "Las magnitudes que falten se completan con los colores."));
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(fc), lab);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        PmScCatalog cat;
        char msg[400];
        if (pm_sc_catalog_load(p, &cat, msg, sizeof msg)) pm_message(GTK_MESSAGE_ERROR, "%s", msg);
        else {
            pm_sc_catalog_free(&C.F[i].cat);
            C.F[i].cat = cat;
            C.F[i].has_cat = 1;
            refill_field(i);
            if (msg[0]) pm_status(1, _("Catálogo: %s"), msg);
            pm_log("stdcal.catalog", "campo=%d file=%s estrellas=%d", i + 1, p, cat.n);
        }
        g_free(p);
    }
    gtk_widget_destroy(fc);
}

static void on_nocat(GtkButton *b, gpointer d)
{
    int i = GPOINTER_TO_INT(d);
    pm_sc_catalog_free(&C.F[i].cat);
    C.F[i].has_cat = 0;
    refill_field(i);
}

/* Abre la primera imagen del campo con las estrellas del catálogo marcadas. */
static void on_show(GtkButton *b, gpointer d)
{
    int i = GPOINTER_TO_INT(d);
    PmScField *F = &C.F[i];
    if (!F->nim) return;
    PmImage *img = NULL;
    char msg[400];
    if (pm_fits_read(F->im[0].path, -1, &img, msg, sizeof msg) != PM_OK) { pm_message(GTK_MESSAGE_ERROR, "%s", msg); return; }
    pm_open_image(img, PM_PRESET_AUTO);
    PmWin *w = A.active;
    if (!w || !F->cat.n) return;
    g_free(w->see_xy);
    w->see_xy = g_new(float, 3 * F->cat.n);
    for (int s = 0; s < F->cat.n; s++) {
        w->see_xy[3 * s] = (float)F->cat.s[s].x;
        w->see_xy[3 * s + 1] = (float)F->cat.s[s].y;
        w->see_xy[3 * s + 2] = 0;
    }
    w->see_n = F->cat.n;
    w->see_r = 8;
    pm_show_seeing_marks = 1;
    gtk_widget_queue_draw(w->area);
}

static void band_edited(GtkCellRendererText *r, char *path, char *text, gpointer d)
{
    int i = GPOINTER_TO_INT(d);
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(C.fu[i].store), &it, path)) return;
    int j;
    gtk_tree_model_get(GTK_TREE_MODEL(C.fu[i].store), &it, I_IDX, &j, -1);
    snprintf(C.F[i].im[j].band, sizeof C.F[i].im[j].band, "%s", text);
    refill_field(i);
}

static void x_edited(GtkCellRendererText *r, char *path, char *text, gpointer d)
{
    int i = GPOINTER_TO_INT(d);
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(C.fu[i].store), &it, path)) return;
    int j;
    gtk_tree_model_get(GTK_TREE_MODEL(C.fu[i].store), &it, I_IDX, &j, -1);
    double v = g_ascii_strtod(text, NULL);
    if (v >= 1 && v < 40) { C.F[i].im[j].airmass = v; C.F[i].im[j].airmass_src = 0; }
    refill_field(i);
}

static GtkWidget *tbtn(const char *l, const char *tip, GCallback cb, int i)
{
    GtkWidget *b = gtk_button_new_with_label(l);
    gtk_widget_set_tooltip_text(b, tip);
    gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
    g_signal_connect(b, "clicked", cb, GINT_TO_POINTER(i));
    return b;
}

static void build_field(int i)
{
    FieldUI *u = &C.fu[i];
    snprintf(C.F[i].name, sizeof C.F[i].name, _("Campo %d"), i + 1);
    u->page = gtk_vbox_new(FALSE, 3);
    gtk_container_set_border_width(GTK_CONTAINER(u->page), 3);
    GtkWidget *hb = gtk_hbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(hb), tbtn(_("Agregar imágenes…"), _("Imágenes calibradas de este campo, de todos los filtros"), G_CALLBACK(on_add), i), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), tbtn(_("Quitar"), _("Quitar la imagen elegida"), G_CALLBACK(on_remove), i), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), gtk_vseparator_new(), FALSE, FALSE, 3);
    gtk_box_pack_start(GTK_BOX(hb), tbtn(_("Catálogo…"), _("CSV de estándares: id, x, y, magnitudes y colores"), G_CALLBACK(on_catalog), i), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), tbtn(_("Sin catálogo"), _("Usar las estrellas brillantes del campo solo para k′"), G_CALLBACK(on_nocat), i), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), tbtn(_("Ver en la imagen"), _("Abrir la primera imagen con las estrellas del catálogo marcadas"), G_CALLBACK(on_show), i), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(u->page), hb, FALSE, FALSE, 0);
    u->catlabel = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(u->catlabel), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(u->page), u->catlabel, FALSE, FALSE, 0);
    u->store = gtk_list_store_new(I_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    u->tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(u->store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(u->tv), TRUE);
    const char *h[] = { _("Archivo"), "FILTER", _("Banda"), _("Hora UT"), "Exp. (s)", _("Masa de aire"), _("Origen de X") };
    for (int c = 0; c < 7; c++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (c == I_BAND || c == I_X) {
            g_object_set(r, "editable", TRUE, NULL);
            g_signal_connect(r, "edited", G_CALLBACK(c == I_BAND ? band_edited : x_edited), GINT_TO_POINTER(i));
        }
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(h[c], r, "text", c, NULL);
        gtk_tree_view_column_set_resizable(col, TRUE);
        if (!c) gtk_tree_view_column_set_expand(col, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(u->tv), col);
    }
    gtk_widget_set_tooltip_text(u->tv, _("Banda y masa de aire se pueden corregir con doble clic"));
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), u->tv);
    gtk_widget_set_size_request(sw, -1, 110);
    gtk_box_pack_start(GTK_BOX(u->page), sw, TRUE, TRUE, 0);
    gtk_widget_show_all(u->page);
    gtk_notebook_append_page(GTK_NOTEBOOK(C.fnb), u->page, gtk_label_new(C.F[i].name));
    refill_field(i);
}

static void set_nfields(int n)
{
    if (n < 1) n = 1;
    if (n > MAXF) n = MAXF;
    while (C.nf < n) build_field(C.nf++);
    while (C.nf > n) {
        C.nf--;
        gtk_notebook_remove_page(GTK_NOTEBOOK(C.fnb), C.nf);
        pm_sc_field_free(&C.F[C.nf]);
        memset(&C.fu[C.nf], 0, sizeof C.fu[0]);
    }
}

static void on_nfields(GtkSpinButton *s, gpointer d) { set_nfields(gtk_spin_button_get_value_as_int(s)); }

static void on_mode(GtkComboBox *c, gpointer d)
{
    int multi = gtk_combo_box_get_active(c) == 1;
    gtk_widget_set_sensitive(C.nfields, multi);
    if (!multi) gtk_spin_button_set_value(GTK_SPIN_BUTTON(C.nfields), 1);
    else if (C.nf < 3) gtk_spin_button_set_value(GTK_SPIN_BUTTON(C.nfields), 3);
}

/* ---------- ecuaciones ---------- */

static const char *default_color(const char *b)
{
    if (!strcmp(b, "U")) return "U-B";
    if (!strcmp(b, "B") || !strcmp(b, "V")) return "B-V";
    if (!strcmp(b, "R")) return "V-R";
    if (!strcmp(b, "I")) return "V-I";
    if (!strcmp(b, "g") || !strcmp(b, "r")) return "g-r";
    if (!strcmp(b, "i")) return "r-i";
    if (!strcmp(b, "z")) return "i-z";
    return "";
}

/* El color por omisión solo si el catálogo de algún campo lo puede calcular. */
static int color_available(const char *col)
{
    if (!col[0]) return 0;
    for (int i = 0; i < C.nf; i++)
        if (C.F[i].has_cat && C.F[i].cat.n && isfinite(pm_sc_color(&C.F[i].cat, &C.F[i].cat.s[0], col))) return 1;
    for (int i = 0; i < C.nf; i++)
        for (int s = 0; C.F[i].has_cat && s < C.F[i].cat.n; s++)
            if (isfinite(pm_sc_color(&C.F[i].cat, &C.F[i].cat.s[s], col))) return 1;
    return 0;
}

static void refill_eqs(void)
{
    gtk_list_store_clear(C.eqs);
    for (int b = 0; b < C.nb; b++) {
        PmScFitCfg *c = &C.cfg[b];
        char kf[16], ef[16];
        snprintf(kf, sizeof kf, "%.3f", c->k_fixed);
        snprintf(ef, sizeof ef, "%.3f", c->eps_fixed);
        GtkTreeIter it;
        gtk_list_store_append(C.eqs, &it);
        gtk_list_store_set(C.eqs, &it, E_BAND, c->band, E_COLOR, c->color, E_FITK, c->fit_k, E_KFIX, kf, E_FITE, c->fit_eps,
                           E_EFIX, ef, E_FITK2, c->fit_k2, -1);
    }
}

/* Bandas presentes en las imágenes, en orden UBVRI ugriz y después el resto. */
static void collect_bands(void)
{
    static const char *order[] = { "U", "B", "V", "R", "I", "u", "g", "r", "i", "z" };
    char seen[PM_SC_MAXB][12];
    int ns = 0;
    for (int i = 0; i < C.nf; i++)
        for (int j = 0; j < C.F[i].nim; j++) {
            int dup = 0;
            for (int k = 0; k < ns; k++) if (!strcmp(seen[k], C.F[i].im[j].band)) dup = 1;
            if (!dup && ns < PM_SC_MAXB) snprintf(seen[ns++], sizeof seen[0], "%s", C.F[i].im[j].band);
        }
    PmScFitCfg old[PM_SC_MAXB];
    int nold = C.nb;
    memcpy(old, C.cfg, sizeof old);
    C.nb = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < ns; k++) {
            int known = -1;
            for (size_t o = 0; o < sizeof order / sizeof order[0]; o++) if (!strcmp(order[o], seen[k])) known = (int)o;
            if ((pass == 0) != (known >= 0)) continue;
            (void)known;
            PmScFitCfg *c = &C.cfg[C.nb++];
            memset(c, 0, sizeof *c);
            snprintf(c->band, sizeof c->band, "%.11s", seen[k]);
            const char *dc = default_color(c->band);
            snprintf(c->color, sizeof c->color, "%s", color_available(dc) ? dc : "");
            c->fit_k = 1;
            c->fit_eps = c->color[0] != 0;
            c->clip = 2.5;
            for (int q = 0; q < nold; q++)
                if (!strcmp(old[q].band, c->band)) { *c = old[q]; break; }
        }
    /* ordenar la primera pasada según order */
    for (int a = 0; a < C.nb; a++)
        for (int b = a + 1; b < C.nb; b++) {
            int ia = 99, ib = 99;
            for (int o = 0; o < 10; o++) { if (!strcmp(order[o], C.cfg[a].band)) ia = o; if (!strcmp(order[o], C.cfg[b].band)) ib = o; }
            if (ib < ia) { PmScFitCfg t = C.cfg[a]; C.cfg[a] = C.cfg[b]; C.cfg[b] = t; }
        }
    refill_eqs();
}

static void eq_text_edited(GtkCellRendererText *r, char *path, char *text, gpointer d)
{
    int col = GPOINTER_TO_INT(d), b = atoi(path);
    if (b < 0 || b >= C.nb) return;
    PmScFitCfg *c = &C.cfg[b];
    if (col == E_COLOR) {
        snprintf(c->color, sizeof c->color, "%s", text);
        if (!c->color[0]) c->fit_eps = c->fit_k2 = 0;
    } else if (col == E_KFIX) c->k_fixed = g_ascii_strtod(text, NULL);
    else if (col == E_EFIX) c->eps_fixed = g_ascii_strtod(text, NULL);
    refill_eqs();
}

static void eq_toggled(GtkCellRendererToggle *r, char *path, gpointer d)
{
    int col = GPOINTER_TO_INT(d), b = atoi(path);
    if (b < 0 || b >= C.nb) return;
    PmScFitCfg *c = &C.cfg[b];
    if (col == E_FITK) c->fit_k = !c->fit_k;
    else if (col == E_FITE) c->fit_eps = c->color[0] ? !c->fit_eps : 0;
    else if (col == E_FITK2) c->fit_k2 = c->color[0] ? !c->fit_k2 : 0;
    refill_eqs();
}

/* ---------- medir y ajustar ---------- */

static int progress(int i, int n, const char *name, void *d)
{
    char t[300];
    snprintf(t, sizeof t, _("Midiendo %s (%d de %d)…"), name, i + 1, n);
    gtk_label_set_text(GTK_LABEL(C.status), t);
    while (gtk_events_pending()) gtk_main_iteration();
    return 0;
}

static void do_fit(void);

static void on_measure(GtkButton *b, gpointer d)
{
    int tot = 0;
    for (int i = 0; i < C.nf; i++) tot += C.F[i].nim;
    if (!tot) { pm_message(GTK_MESSAGE_INFO, _("Agregá las imágenes de cada campo.")); return; }
    for (int i = 0; i < C.nf; i++)
        for (int j = 0; j < C.F[i].nim; j++)
            if (!isfinite(C.F[i].im[j].airmass)) {
                pm_message(GTK_MESSAGE_WARNING, _("Falta la masa de aire de %s.\nEscribila en la tabla (doble clic), o poné la latitud y "
                           "longitud del sitio para calcularla con OBJCTRA/OBJCTDEC y la hora (hay que volver a agregar la imagen)."),
                           C.F[i].im[j].name);
                return;
            }
    PmScParams sp;
    pm_sc_params_defaults(&sp);
    sp.k_ap = gtk_spin_button_get_value(GTK_SPIN_BUTTON(C.kap));
    sp.gain = A.cfg.gain;
    sp.rdnoise = A.cfg.rdnoise;
    sp.saturation = A.cfg.saturation;
    site(&sp.lat, &sp.lon);
    free(C.obs);
    C.obs = NULL;
    C.nobs = 0;
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(C.win->window, cur);
    gdk_cursor_unref(cur);
    char msg[600];
    int rc = pm_sc_measure(C.F, C.nf, &sp, &C.obs, &C.nobs, progress, NULL, msg, sizeof msg);
    gdk_window_set_cursor(C.win->window, NULL);
    for (int i = 0; i < C.nf; i++) refill_field(i);
    if (rc) { gtk_label_set_text(GTK_LABEL(C.status), _("No se pudo medir.")); pm_message(GTK_MESSAGE_WARNING, "%s", msg[0] ? msg : _("sin mediciones")); return; }
    char t[700];
    snprintf(t, sizeof t, ngettext("%d medición%s%s", "%d mediciones%s%s", C.nobs), C.nobs, msg[0] ? " · " : "", msg);
    gtk_label_set_text(GTK_LABEL(C.status), t);
    pm_log("stdcal.measure", "campos=%d imagenes=%d mediciones=%d apertura=%.2fFWHM %s", C.nf, tot, C.nobs, sp.k_ap, msg);
    collect_bands();
    do_fit();
}

static int any_cat(void)
{
    for (int i = 0; i < C.nf; i++) if (C.F[i].has_cat) return 1;
    return 0;
}

static void show_results(void);

static void do_fit(void)
{
    if (!C.nobs) return;
    double clip = gtk_spin_button_get_value(GTK_SPIN_BUTTON(C.clip));
    for (int b = 0; b < C.nb; b++) {
        C.cfg[b].clip = clip;
        int hasband = 0;
        for (int i = 0; i < C.nf; i++) if (C.F[i].has_cat && pm_sc_band(&C.F[i].cat, C.cfg[b].band) >= 0) hasband = 1;
        if (hasband) pm_sc_fit(C.F, C.nf, C.obs, C.nobs, &C.cfg[b], &C.fit[b]);
        else pm_sc_bouguer(C.obs, C.nobs, C.cfg[b].band, clip, &C.fit[b]);
        PmScFit *f = &C.fit[b];
        pm_log("stdcal.fit", "banda=%s color=%s Z=%.4f±%.4f k=%.4f±%.4f eps=%.4f±%.4f k2=%.4f rms=%.4f n=%d/%d estrellas=%d campos=%d %s",
               C.cfg[b].band, C.cfg[b].color, f->Z, f->eZ, f->k, f->ek, f->eps, f->eeps, f->k2, f->rms, f->nused, f->n, f->nstars,
               f->nfields, f->msg);
    }
    C.fitted = 1;
    show_results();
}

static void on_fit(GtkButton *b, gpointer d)
{
    if (!C.nobs) { on_measure(NULL, NULL); return; }
    do_fit();
}

/* ---------- resultados ---------- */

static void plot_residuals(void)
{
    int b = gtk_combo_box_get_active(GTK_COMBO_BOX(C.rband)), ax = gtk_combo_box_get_active(GTK_COMBO_BOX(C.raxis));
    pm_plot_clear(C.pres);
    pm_plot_clear(C.pboug);
    if (b < 0 || b >= C.nb || !C.fitted) { pm_plot_redraw(C.pres); pm_plot_redraw(C.pboug); return; }
    PmScFitCfg *c = &C.cfg[b];
    PmScFit *f = &C.fit[b];
    double *x = g_new(double, C.nobs + 1), *y = g_new(double, C.nobs + 1), *xr = g_new(double, C.nobs + 1), *yr = g_new(double, C.nobs + 1);
    double *bx = g_new(double, C.nobs + 1), *by = g_new(double, C.nobs + 1);
    int n = 0, nr = 0, nbg = 0;
    for (int i = 0; i < C.nobs; i++) {
        PmScObs *o = &C.obs[i];
        if (strcmp(o->band, c->band) || !isfinite(o->resid)) continue;
        double xv = o->X;
        const PmScCatalog *cat = &C.F[o->field].cat;
        double col = C.F[o->field].has_cat ? pm_sc_color(cat, &cat->s[o->star], c->color) : NAN;
        if (ax == 1) xv = col;
        else if (ax == 2) {
            int ci = C.F[o->field].has_cat ? pm_sc_band(cat, c->band) : -1;
            xv = ci >= 0 ? cat->s[o->star].mag[ci] : o->m;
        } else if (ax == 3) xv = o->field + 1 + 0.6 * (o->image + 1) / (C.F[o->field].nim + 1) - 0.3;
        if (!isfinite(xv)) continue;
        if (o->used) { x[n] = xv; y[n++] = o->resid; } else { xr[nr] = xv; yr[nr++] = o->resid; }
        /* Bouguer: lo que queda después de sacar color y cero, contra X. */
        if (o->used) {
            bx[nbg] = o->X;
            by[nbg++] = f->bouguer ? o->resid + f->k * o->X : o->resid + f->k * o->X + f->k2 * o->X * (isfinite(col) ? col : 0);
        }
    }
    static const char *axn[] = { N_("masa de aire"), N_("índice de color"), N_("magnitud del catálogo"), N_("campo · imagen") };
    char lab[64];
    snprintf(lab, sizeof lab, _("residuos %s (mag)"), c->band);
    pm_plot_set(C.pres, 0, x, y, n, PM_PLOT_POINTS, 0.1, 0.3, 0.75, "usadas");
    pm_plot_set(C.pres, 1, xr, yr, nr, PM_PLOT_POINTS, 0.9, 0.15, 0.1, nr ? "descartadas" : NULL);
    pm_plot_labels(C.pres, ax == 1 && c->color[0] ? c->color : _(axn[ax]), lab);
    pm_plot_redraw(C.pres);

    double lx[2] = { f->Xmin, f->Xmax }, ly[2] = { f->k * f->Xmin, f->k * f->Xmax };
    pm_plot_set(C.pboug, 0, bx, by, nbg, PM_PLOT_POINTS, 0.1, 0.3, 0.75, f->bouguer ? _("m − ⟨m⟩ de cada estrella") : "m − M − Z − ε·c");
    char kl[64];
    snprintf(kl, sizeof kl, "k′ = %.3f ± %.3f", f->k, f->ek);
    if (f->ok) pm_plot_set(C.pboug, 1, lx, ly, 2, PM_PLOT_LINE, 0.85, 0.2, 0.1, kl);
    snprintf(lab, sizeof lab, _("%s (mag)"), c->band);
    pm_plot_labels(C.pboug, _("masa de aire X"), lab);
    pm_plot_redraw(C.pboug);
    g_free(x); g_free(y); g_free(xr); g_free(yr); g_free(bx); g_free(by);
}

static void show_results(void)
{
    GString *g = g_string_new("<tt>");
    g_string_append(g, _("<b>Banda  color    Z (punto cero)       k′ (extinción)     ε (color)          k″       rms    N     estrellas</b>\n"));
    for (int b = 0; b < C.nb; b++) {
        PmScFitCfg *c = &C.cfg[b];
        PmScFit *f = &C.fit[b];
        if (!f->ok) { g_string_append_printf(g, "%-6s <span foreground='#b00000'>%s</span>\n", c->band, f->msg); continue; }
        char z[40], k[40], e[40], k2[24];
        if (isfinite(f->Z)) snprintf(z, sizeof z, "%8.3f ± %.3f", f->Z, f->eZ); else snprintf(z, sizeof z, "      —        ");
        snprintf(k, sizeof k, c->fit_k || f->bouguer ? "%6.3f ± %.3f" : _("%6.3f (fijo)"), f->k, f->ek);
        if (f->bouguer || !c->color[0]) snprintf(e, sizeof e, "      —       ");
        else snprintf(e, sizeof e, c->fit_eps ? "%6.3f ± %.3f" : _("%6.3f (fijo)"), f->eps, f->eeps);
        if (c->fit_k2) snprintf(k2, sizeof k2, "%6.3f", f->k2); else snprintf(k2, sizeof k2, "   —  ");
        g_string_append_printf(g, "%-6s %-8s %-20s %-18s %-18s %s  %.3f  %d/%-3d %d%s\n", c->band, f->bouguer ? _("(Bouguer)") : c->color[0] ? c->color : "—",
                               z, k, e, k2, f->rms, f->nused, f->n, f->nstars, f->bouguer ? "" : "");
    }
    g_string_append(g, _("</tt>\nEcuación por banda: m_inst − M = Z + k′·X + ε·c + k″·X·c   (m_inst = −2.5·log₁₀(F/t))\n"
                       "Con la masa de aire en un rango chico, k′ queda mal determinado: fijalo con un valor conocido y ajustá el resto."));
    if (!any_cat()) g_string_append(g, _("\nSin catálogo: solo k′ por Bouguer (cada estrella con su constante)."));
    gtk_label_set_markup(GTK_LABEL(C.coef), g->str);
    g_string_free(g, TRUE);

    /* combos de banda */
    gtk_list_store_clear(GTK_LIST_STORE(gtk_combo_box_get_model(GTK_COMBO_BOX(C.rband))));
    for (int b = 0; b < C.nb; b++) gtk_combo_box_append_text(GTK_COMBO_BOX(C.rband), C.cfg[b].band);
    if (C.nb) gtk_combo_box_set_active(GTK_COMBO_BOX(C.rband), 0);
    plot_residuals();

    /* k(λ) */
    double lx[PM_SC_MAXB], ly[PM_SC_MAXB], lu[PM_SC_MAXB], ld[PM_SC_MAXB];
    int nl = 0;
    for (int b = 0; b < C.nb; b++) {
        double l = pm_sc_lambda(C.cfg[b].band);
        if (!isfinite(l) || !C.fit[b].ok || !isfinite(C.fit[b].k)) continue;
        lx[nl] = l; ly[nl] = C.fit[b].k;
        lu[nl] = C.fit[b].k + (isfinite(C.fit[b].ek) ? C.fit[b].ek : 0);
        ld[nl] = C.fit[b].k - (isfinite(C.fit[b].ek) ? C.fit[b].ek : 0);
        nl++;
    }
    pm_plot_clear(C.plam);
    pm_plot_set(C.plam, 0, lx, lu, nl, PM_PLOT_POINTS, 0.6, 0.6, 0.6, _("± error"));
    pm_plot_set(C.plam, 1, lx, ld, nl, PM_PLOT_POINTS, 0.6, 0.6, 0.6, NULL);
    pm_plot_set(C.plam, 2, lx, ly, nl, PM_PLOT_LINE, 0.1, 0.3, 0.75, "k′");
    pm_plot_set(C.plam, 3, lx, ly, nl, PM_PLOT_POINTS, 0.1, 0.3, 0.75, NULL);
    C.plam->ymin = 0;
    pm_plot_labels(C.plam, _("longitud de onda efectiva (Å)"), _("k′ (mag por masa de aire)"));
    pm_plot_redraw(C.plam);

    /* estrellas: inversión */
    gtk_list_store_clear(C.stars);
    PmScStd *sd = NULL;
    int nsd = 0;
    if (any_cat() && pm_sc_invert(C.F, C.nf, C.obs, C.nobs, C.cfg, C.fit, C.nb, &sd, &nsd) == 0) {
        for (int i = 0; i < nsd; i++)
            for (int b = 0; b < C.nb; b++) {
                if (!isfinite(sd[i].M[b])) continue;
                char mc[16], ct[16] = "—", df[16] = "—";
                snprintf(mc, sizeof mc, "%.3f", sd[i].M[b]);
                if (isfinite(sd[i].cat[b])) {
                    snprintf(ct, sizeof ct, "%.3f", sd[i].cat[b]);
                    snprintf(df, sizeof df, "%+.3f", sd[i].M[b] - sd[i].cat[b]);
                }
                GtkTreeIter it;
                gtk_list_store_append(C.stars, &it);
                gtk_list_store_set(C.stars, &it, S_FIELD, C.F[sd[i].field].name, S_ID, C.F[sd[i].field].cat.s[sd[i].star].id,
                                   S_BAND, C.cfg[b].band, S_CALC, mc, S_CAT, ct, S_DIFF, df, -1);
            }
    }
    free(sd);
}

static void on_res_changed(GtkComboBox *c, gpointer d) { plot_residuals(); }

static void on_export(GtkButton *b, gpointer d)
{
    if (!C.fitted) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Guardar coeficientes y mediciones"), GTK_WINDOW(C.win), GTK_FILE_CHOOSER_ACTION_SAVE,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "coeficientes.txt");
    if (C.lastdir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), C.lastdir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        FILE *f = fopen(p, "w");
        if (!f) pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), p);
        else {
            fprintf(f, "# Photometria %s: calibración fotométrica estándar\n# m_inst - M = Z + k1*X + eps*c + k2*X*c,  m_inst = -2.5 log10(F/t)\n", PM_VERSION);
            fprintf(f, "# banda,color,Z,eZ,k1,ek1,eps,eeps,k2,ek2,rms,n_usadas,n,estrellas,campos,metodo\n");
            for (int bb = 0; bb < C.nb; bb++) {
                PmScFit *r = &C.fit[bb];
                if (!r->ok) { fprintf(f, "# %s: %s\n", C.cfg[bb].band, r->msg); continue; }
                fprintf(f, "%s,%s,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%d,%d,%d,%d,%s\n", C.cfg[bb].band, C.cfg[bb].color, r->Z, r->eZ,
                        r->k, r->ek, r->eps, r->eeps, r->k2, r->ek2, r->rms, r->nused, r->n, r->nstars, r->nfields,
                        r->bouguer ? "bouguer" : "conjunta");
            }
            fprintf(f, "# mediciones\n# campo,imagen,estrella,banda,X,jd,m_inst,error,x,y,fwhm,usada,residuo\n");
            for (int i = 0; i < C.nobs; i++) {
                PmScObs *o = &C.obs[i];
                fprintf(f, "%s,%s,%s,%s,%.4f,%.6f,%.4f,%.4f,%.2f,%.2f,%.2f,%d,%.4f\n", C.F[o->field].name, C.F[o->field].im[o->image].name,
                        C.F[o->field].cat.s[o->star].id, o->band, o->X, o->jd, o->m, o->merr, o->x + 0.5, o->y + 0.5, o->fwhm, o->used, o->resid);
            }
            fclose(f);
            pm_status(1, _("Coeficientes guardados en %s"), p);
        }
        g_free(p);
    }
    gtk_widget_destroy(fc);
}

static void on_site_changed(GtkEditable *e, gpointer d)
{
    double la, lo;
    site(&la, &lo);
    A.cfg.site_lat = la;
    A.cfg.site_lon = lo;
}

static void on_export_plot(GtkButton *b, gpointer d)
{
    int pg = gtk_notebook_get_current_page(GTK_NOTEBOOK(C.rnb));
    PmPlot *p = pg == 1 ? C.pres : pg == 2 ? C.pboug : C.plam;
    pm_plot_export_dialog(p, GTK_WINDOW(C.win), pg == 1 ? "residuos.png" : pg == 2 ? "bouguer.png" : "extincion_lambda.png");
}

static GtkWidget *spin(GtkWidget *box, const char *label, const char *tip, double lo, double hi, double st, double v, int dg)
{
    GtkWidget *l = gtk_label_new(label);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 2);
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, st);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), dg);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), v);
    gtk_widget_set_tooltip_text(s, tip);
    gtk_box_pack_start(GTK_BOX(box), s, FALSE, FALSE, 0);
    return s;
}

static GtkWidget *scrolled(GtkWidget *w, int h)
{
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    if (GTK_IS_TREE_VIEW(w)) gtk_container_add(GTK_CONTAINER(sw), w);
    else gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(sw), w);
    if (h > 0) gtk_widget_set_size_request(sw, -1, h);
    return sw;
}

static void build(void)
{
    C.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(C.win), _("Calibración fotométrica estándar — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(C.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(C.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(C.win), 900, 780);
    g_signal_connect(C.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(C.win), vb);

    GtkWidget *hb = gtk_hbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Método")), FALSE, FALSE, 2);
    C.mode = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(C.mode), _("Un campo a varias alturas"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(C.mode), _("Varios campos a distintas alturas"));
    gtk_widget_set_tooltip_text(C.mode, _("Un campo: las mismas estrellas a varias masas de aire (Bouguer clásico).\n"
                                        "Varios campos: estrellas distintas, observadas casi a la vez a distintas alturas; "
                                        "el término de color absorbe las diferencias de color entre estrellas."));
    gtk_box_pack_start(GTK_BOX(hb), C.mode, FALSE, FALSE, 0);
    C.nfields = spin(hb, _("Campos"), _("Cantidad de campos (2 a 4 es lo usual)"), 1, MAXF, 1, 1, 0);
    C.kap = spin(hb, _("Apertura ×FWHM"), _("Radio de apertura en FWHM de cada imagen (para estándares conviene grande: 2.5 a 3)"), 1, 6, 0.1, 2.5, 1);
    C.clip = spin(hb, _("Recorte σ"), _("Rechazo de estrellas que se apartan del ajuste"), 1.5, 10, 0.1, 2.5, 1);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Lat.")), FALSE, FALSE, 4);
    C.lat = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(C.lat), 9);
    gtk_widget_set_tooltip_text(C.lat, _("Latitud del sitio (grados o g m s), para calcular X si la cabecera no trae AIRMASS"));
    gtk_box_pack_start(GTK_BOX(hb), C.lat, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Long. E")), FALSE, FALSE, 2);
    C.lon = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(C.lon), 9);
    gtk_widget_set_tooltip_text(C.lon, _("Longitud este positiva (oeste negativa: Uruguay ≈ −56)"));
    gtk_box_pack_start(GTK_BOX(hb), C.lon, FALSE, FALSE, 0);
    if (isfinite(A.cfg.site_lat)) { char t[32]; snprintf(t, sizeof t, "%.4f", A.cfg.site_lat); gtk_entry_set_text(GTK_ENTRY(C.lat), t); }
    if (isfinite(A.cfg.site_lon)) { char t[32]; snprintf(t, sizeof t, "%.4f", A.cfg.site_lon); gtk_entry_set_text(GTK_ENTRY(C.lon), t); }
    g_signal_connect(C.lat, "changed", G_CALLBACK(on_site_changed), NULL);
    g_signal_connect(C.lon, "changed", G_CALLBACK(on_site_changed), NULL);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);

    GtkWidget *pan = gtk_vpaned_new();
    GtkWidget *top = gtk_vbox_new(FALSE, 3);
    C.fnb = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(C.fnb), TRUE);
    gtk_box_pack_start(GTK_BOX(top), C.fnb, TRUE, TRUE, 0);

    /* ecuaciones */
    C.eqs = gtk_list_store_new(E_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_BOOLEAN);
    GtkWidget *etv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(C.eqs));
    struct { const char *t; int col, kind; } ec[] = {
        { _("Banda"), E_BAND, 0 }, { _("Índice de color c"), E_COLOR, 1 }, { _("Ajustar k′"), E_FITK, 2 }, { _("k′ si es fijo"), E_KFIX, 1 },
        { _("Término de color ε"), E_FITE, 2 }, { _("ε si es fijo"), E_EFIX, 1 }, { "k″ (X·c)", E_FITK2, 2 },
    };
    for (size_t c = 0; c < sizeof ec / sizeof ec[0]; c++) {
        GtkCellRenderer *r;
        GtkTreeViewColumn *col;
        if (ec[c].kind == 2) {
            r = gtk_cell_renderer_toggle_new();
            g_signal_connect(r, "toggled", G_CALLBACK(eq_toggled), GINT_TO_POINTER(ec[c].col));
            col = gtk_tree_view_column_new_with_attributes(ec[c].t, r, "active", ec[c].col, NULL);
        } else {
            r = gtk_cell_renderer_text_new();
            if (ec[c].kind == 1) {
                g_object_set(r, "editable", TRUE, NULL);
                g_signal_connect(r, "edited", G_CALLBACK(eq_text_edited), GINT_TO_POINTER(ec[c].col));
            }
            col = gtk_tree_view_column_new_with_attributes(ec[c].t, r, "text", ec[c].col, NULL);
        }
        gtk_tree_view_append_column(GTK_TREE_VIEW(etv), col);
    }
    gtk_widget_set_tooltip_text(etv, _("Una ecuación por banda. El índice de color se escribe como «B-V», «V-R»… con bandas del catálogo; vacío: sin término de color"));
    GtkWidget *ef = gtk_frame_new(_("Ecuaciones (m_inst − M = Z + k′·X + ε·c + k″·X·c)"));
    gtk_container_add(GTK_CONTAINER(ef), scrolled(etv, 124));
    gtk_box_pack_start(GTK_BOX(top), ef, FALSE, TRUE, 0);

    GtkWidget *bb = gtk_hbox_new(FALSE, 4);
    GtkWidget *mb = gtk_button_new_with_label(_("Medir y ajustar"));
    gtk_widget_set_tooltip_text(mb, _("Fotometría de apertura de las estrellas del catálogo en todas las imágenes, y ajuste"));
    g_signal_connect(mb, "clicked", G_CALLBACK(on_measure), NULL);
    GtkWidget *fb = gtk_button_new_with_label(_("Ajustar de nuevo"));
    gtk_widget_set_tooltip_text(fb, _("Con las mismas mediciones, después de cambiar las ecuaciones"));
    g_signal_connect(fb, "clicked", G_CALLBACK(on_fit), NULL);
    GtkWidget *xb = gtk_button_new_with_label(_("Guardar coeficientes…"));
    g_signal_connect(xb, "clicked", G_CALLBACK(on_export), NULL);
    GtkWidget *pb = gtk_button_new_with_label(_("Exportar gráfico…"));
    g_signal_connect(pb, "clicked", G_CALLBACK(on_export_plot), NULL);
    gtk_box_pack_start(GTK_BOX(bb), mb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bb), fb, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), xb, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), pb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top), bb, FALSE, FALSE, 0);
    C.status = gtk_label_new(_("Elegí el método, agregá las imágenes y el catálogo de cada campo."));
    gtk_misc_set_alignment(GTK_MISC(C.status), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(C.status), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(top), C.status, FALSE, FALSE, 0);
    gtk_paned_pack1(GTK_PANED(pan), top, TRUE, FALSE);

    /* resultados */
    C.rnb = gtk_notebook_new();
    C.coef = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(C.coef), 0, 0);
    gtk_label_set_selectable(GTK_LABEL(C.coef), TRUE);
    gtk_notebook_append_page(GTK_NOTEBOOK(C.rnb), scrolled(C.coef, 0), gtk_label_new(_("Coeficientes")));
    GtkWidget *rv = gtk_vbox_new(FALSE, 2);
    C.pres = pm_plot_new(600, 220);
    gtk_box_pack_start(GTK_BOX(rv), C.pres->area, TRUE, TRUE, 0);
    GtkWidget *rh = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(rh), gtk_label_new(_("Banda")), FALSE, FALSE, 0);
    C.rband = gtk_combo_box_new_text();
    g_signal_connect(C.rband, "changed", G_CALLBACK(on_res_changed), NULL);
    gtk_box_pack_start(GTK_BOX(rh), C.rband, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rh), gtk_label_new("contra"), FALSE, FALSE, 4);
    C.raxis = gtk_combo_box_new_text();
    const char *axes[] = { _("masa de aire"), _("índice de color"), "magnitud", _("campo e imagen") };
    for (int i = 0; i < 4; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(C.raxis), axes[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(C.raxis), 0);
    g_signal_connect(C.raxis, "changed", G_CALLBACK(on_res_changed), NULL);
    gtk_box_pack_start(GTK_BOX(rh), C.raxis, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rv), rh, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(C.rnb), rv, gtk_label_new(_("Residuos")));
    C.pboug = pm_plot_new(600, 240);
    gtk_notebook_append_page(GTK_NOTEBOOK(C.rnb), C.pboug->area, gtk_label_new(_("Bouguer")));
    C.plam = pm_plot_new(600, 240);
    gtk_notebook_append_page(GTK_NOTEBOOK(C.rnb), C.plam->area, gtk_label_new(_("k′ según λ")));
    C.stars = gtk_list_store_new(S_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    C.stv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(C.stars));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(C.stv), TRUE);
    const char *sh[] = { _("Campo"), _("Estrella"), _("Banda"), _("Calculada"), _("Catálogo"), _("Diferencia") };
    for (int c = 0; c < S_COLS; c++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (c >= S_CALC) g_object_set(r, "xalign", 1.0, NULL);
        gtk_tree_view_append_column(GTK_TREE_VIEW(C.stv), gtk_tree_view_column_new_with_attributes(sh[c], r, "text", c, NULL));
    }
    gtk_notebook_append_page(GTK_NOTEBOOK(C.rnb), scrolled(C.stv, 0), gtk_label_new(_("Estrellas transformadas")));
    gtk_paned_pack2(GTK_PANED(pan), C.rnb, TRUE, FALSE);
    gtk_box_pack_start(GTK_BOX(vb), pan, TRUE, TRUE, 0);

    gtk_widget_show_all(vb);
    set_nfields(1);
    g_signal_connect(C.nfields, "value-changed", G_CALLBACK(on_nfields), NULL);
    g_signal_connect(C.mode, "changed", G_CALLBACK(on_mode), NULL);
    gtk_combo_box_set_active(GTK_COMBO_BOX(C.mode), 0);
}

void pm_stdcal_window(void)
{
    if (!C.win) build();
    gtk_widget_show(C.win);
    gtk_window_present(GTK_WINDOW(C.win));
}

/* Para pruebas por línea de comandos: photometria --estandar campo1.csv a.fits b.fits -- campo2.csv c.fits … */
void pm_stdcal_load_args(char **a, int n)
{
    pm_stdcal_window();
    int nf = 1;
    for (int i = 0; i < n; i++) if (!strcmp(a[i], "--")) nf++;
    if (nf > 1) gtk_combo_box_set_active(GTK_COMBO_BOX(C.mode), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(C.nfields), nf);
    set_nfields(nf);
    int f = 0;
    PmScParams sp;
    pm_sc_params_defaults(&sp);
    site(&sp.lat, &sp.lon);
    for (int i = 0; i < n; i++) {
        if (!strcmp(a[i], "--")) { f++; continue; }
        char msg[400];
        size_t l = strlen(a[i]);
        if (l > 4 && !strcasecmp(a[i] + l - 4, ".csv")) {
            PmScCatalog cat;
            if (pm_sc_catalog_load(a[i], &cat, msg, sizeof msg) == 0) { C.F[f].cat = cat; C.F[f].has_cat = 1; }
        } else {
            PmScImage im;
            if (pm_sc_image_init(&im, a[i], &sp, msg, sizeof msg) == 0) {
                C.F[f].im = realloc(C.F[f].im, sizeof(PmScImage) * (size_t)(C.F[f].nim + 1));
                C.F[f].im[C.F[f].nim++] = im;
            }
        }
    }
    for (int i = 0; i < C.nf; i++) refill_field(i);
    on_measure(NULL, NULL);
}
