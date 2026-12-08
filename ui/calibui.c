#define _GNU_SOURCE
/* Photometria — ventana de calibración (bias, dark, flat, fringing, overscan).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/calib.h"
#include "../core/fits.h"
#include "../core/load.h"
#include "i18n.h"

#include <math.h>
#include <string.h>
#include <strings.h>

enum { K_BIAS = 0, K_DARK, K_FLAT, K_FRINGE, K_LIGHT, K_N };
enum { K_NMASTER = K_LIGHT };
enum { C_NAME, C_EXP, C_FILT, C_SIZE, C_PATH, C_DOC, C_COLS };

/* Los nombres de las pestañas y de los masters van siempre en inglés, como
 * se los conoce en todos los idiomas (decidido por el usuario el 6-dic-2026). */
static const char *const kname[K_N] = { "Bias", "Dark", "Flat", "Fringing", "Light" };

static struct {
    GtkWidget *win, *nb, *msgs, *progress, *cancel;
    GtkListStore *store[K_N];
    GtkWidget *tv[K_N];
    GtkWidget *os_mode, *os_deg, *os_hdr, *os_man, *os_sec;
    GtkWidget *trim, *trim_hdr, *trim_sec;
    GtkWidget *comb, *kappa, *scale_dark, *flat_norm, *flat_min;
    GtkWidget *out_win, *out_dir, *out_folder, *prefix;
    GtkWidget *mstat[K_NMASTER];
    GtkWidget *fr_apply, *fr_shift, *fr_mask, *fr_bg;
    PmMasters m;
    int dirty, busy, cancel_flag;
} K;

/* ---------- mensajes y avance ---------- */

static void say(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
static void say(const char *fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(K.msgs));
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(b, &end);
    gtk_text_buffer_insert(b, &end, buf, -1);
    gtk_text_buffer_insert(b, &end, "\n", 1);
    gtk_text_buffer_get_end_iter(b, &end);
    GtkTextMark *mk = gtk_text_buffer_create_mark(b, NULL, &end, FALSE);
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(K.msgs), mk);
    gtk_text_buffer_delete_mark(b, mk);
    while (gtk_events_pending()) gtk_main_iteration();
}

static int progress_cb(double frac, const char *what, void *d)
{
    char t[200];
    snprintf(t, sizeof t, "%s… %.0f %%", what, 100 * frac);
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(K.progress), CLAMP(frac, 0, 1));
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(K.progress), t);
    while (gtk_events_pending()) gtk_main_iteration();
    return K.cancel_flag;
}

static void set_busy(int on)
{
    K.busy = on;
    K.cancel_flag = 0;
    gtk_widget_set_sensitive(K.cancel, on);
    if (!on) {
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(K.progress), 0);
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(K.progress), "");
    }
    if (K.win->window) {
        GdkCursor *c = on ? gdk_cursor_new(GDK_WATCH) : NULL;
        gdk_window_set_cursor(K.win->window, c);
        if (c) gdk_cursor_unref(c);
    }
}

/* ---------- listas ---------- */

static int list_has(int k, const char *path, PmDoc *doc)
{
    GtkTreeIter it;
    gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(K.store[k]), &it);
    while (ok) {
        char *p; PmDoc *d;
        gtk_tree_model_get(GTK_TREE_MODEL(K.store[k]), &it, C_PATH, &p, C_DOC, &d, -1);
        int same = (doc && d == doc) || (path && p && !strcmp(p, path));
        g_free(p);
        if (same) return 1;
        ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(K.store[k]), &it);
    }
    return 0;
}

static void list_add(int k, const char *name, const PmHeader *h, int w, int hh, int nc, const char *path, PmDoc *doc)
{
    char filt[32] = "", size[48], exps[32] = "—";
    double e;
    pm_header_get_str(h, "FILTER", filt, sizeof filt);
    if (pm_header_get_double(h, "EXPTIME", &e) || pm_header_get_double(h, "EXPOSURE", &e)) snprintf(exps, sizeof exps, "%g s", e);
    snprintf(size, sizeof size, "%d×%d%s", w, hh, nc == 3 ? " RGB" : "");
    GtkTreeIter it;
    gtk_list_store_append(K.store[k], &it);
    gtk_list_store_set(K.store[k], &it, C_NAME, name, C_EXP, exps, C_FILT, filt, C_SIZE, size, C_PATH, path, C_DOC, doc, -1);
    K.dirty = 1;
}

/* Tipo de un cuadro por IMAGETYP (también para masters guardados). */
static int kind_of(const PmHeader *h, const char *name)
{
    char t[72] = "";
    if (!pm_header_get_str(h, "IMAGETYP", t, sizeof t)) pm_header_get_str(h, "FRAME", t, sizeof t);
    const char *s = t[0] ? t : name;
    if (strcasestr(s, "bias") || strcasestr(s, "zero") || strcasestr(s, "offset")) return K_BIAS;
    if (strcasestr(s, "dark")) return K_DARK;
    if (strcasestr(s, "flat")) return K_FLAT;
    if (strcasestr(s, "fring")) return K_FRINGE;
    return K_LIGHT;
}

static void from_session(int only)
{
    for (GList *l = A.docs; l; l = l->next) {
        PmDoc *d = l->data;
        int k = kind_of(d->img->hdr, pm_image_name(d->img));
        if (only >= 0 && k != only) continue;
        /* Las calibradas por este programa no vuelven a la lista. */
        if (k == K_LIGHT && pm_header_find(d->img->hdr, "FLATCOR") >= 0) continue;
        if (k == K_LIGHT && pm_header_find(d->img->hdr, "ZEROCOR") >= 0) continue;
        if (list_has(k, NULL, d)) continue;
        list_add(k, pm_image_name(d->img), d->img->hdr, d->img->w, d->img->h, d->img->nchan, NULL, d);
    }
}

static void add_files(int k)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Agregar archivos"), GTK_WINDOW(K.win), GTK_FILE_CHOOSER_ACTION_OPEN,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_ADD, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(fc), TRUE);
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    GtkFileFilter *f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, "FITS");
    const char *pat[] = { "*.fits", "*.fit", "*.fts", "*.FITS", "*.FIT", "*.FTS", NULL };
    for (int i = 0; pat[i]; i++) gtk_file_filter_add_pattern(f, pat[i]);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        GSList *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(fc));
        gtk_widget_hide(fc);
        int added = 0, other = 0;
        for (GSList *s = files; s; s = s->next) {
            const char *p = s->data;
            PmHeader *h = NULL;
            int w, hh, nc;
            char msg[256];
            if (pm_fits_read_header(p, &h, &w, &hh, &nc, msg, sizeof msg) != 0) {
                say("%s: %s", p, msg);
            } else if (!list_has(k, p, NULL)) {
                int real = kind_of(h, p);
                if (real != k) other++;
                char *base = g_path_get_basename(p);
                list_add(k, base, h, w, hh, nc, p, NULL);
                g_free(base);
                added++;
            }
            pm_header_free(h);
            g_free(s->data);
        }
        g_slist_free(files);
        if (other) say(_("Atención: %d de los archivos agregados a %s dicen en IMAGETYP que son de otro tipo."), other, kname[k]);
        if (added) {
            char *dir = gtk_file_chooser_get_current_folder(GTK_FILE_CHOOSER(fc));
            if (dir) { snprintf(A.last_dir, sizeof A.last_dir, "%s", dir); g_free(dir); }
        }
    }
    gtk_widget_destroy(fc);
}

static void on_add(GtkButton *b, gpointer d) { add_files(GPOINTER_TO_INT(d)); }
static void on_session(GtkButton *b, gpointer d) { from_session(GPOINTER_TO_INT(d)); }
static void on_remove(GtkButton *b, gpointer d)
{
    int k = GPOINTER_TO_INT(d);
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(K.tv[k]));
    GList *rows = gtk_tree_selection_get_selected_rows(sel, NULL);
    GList *refs = NULL;
    for (GList *r = rows; r; r = r->next) refs = g_list_append(refs, gtk_tree_row_reference_new(GTK_TREE_MODEL(K.store[k]), r->data));
    for (GList *r = refs; r; r = r->next) {
        GtkTreePath *p = gtk_tree_row_reference_get_path(r->data);
        GtkTreeIter it;
        if (p && gtk_tree_model_get_iter(GTK_TREE_MODEL(K.store[k]), &it, p)) gtk_list_store_remove(K.store[k], &it);
        gtk_tree_path_free(p);
        gtk_tree_row_reference_free(r->data);
    }
    g_list_free(refs);
    for (GList *r = rows; r; r = r->next) gtk_tree_path_free(r->data);
    g_list_free(rows);
    K.dirty = 1;
}
static void on_clear(GtkButton *b, gpointer d) { gtk_list_store_clear(K.store[GPOINTER_TO_INT(d)]); K.dirty = 1; }

/* Fuentes de una lista (las imágenes de la sesión que ya se cerraron se
 * descartan). */
static int sources(int k, PmCalSrc **out, char ***paths)
{
    int n = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(K.store[k]), NULL), m = 0;
    PmCalSrc *s = g_new0(PmCalSrc, n > 0 ? n : 1);
    char **p = g_new0(char *, n + 1);
    GtkTreeIter it;
    gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(K.store[k]), &it);
    while (ok) {
        char *path; PmDoc *d;
        gtk_tree_model_get(GTK_TREE_MODEL(K.store[k]), &it, C_PATH, &path, C_DOC, &d, -1);
        if (d && g_list_find(A.docs, d)) { s[m].img = d->img; m++; g_free(path); }
        else if (path) { p[m] = path; s[m].path = path; m++; }
        else g_free(path);
        ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(K.store[k]), &it);
    }
    *out = s;
    *paths = p;
    return m;
}

/* ---------- parámetros ---------- */

static int read_params(PmCalibParams *p)
{
    pm_calib_defaults(p);
    p->os_mode = (PmOverscan)gtk_combo_box_get_active(GTK_COMBO_BOX(K.os_mode));
    p->os_degree = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(K.os_deg));
    p->os_from_header = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(K.os_hdr));
    if (p->os_mode != PM_OS_OFF && !p->os_from_header &&
        pm_section_parse(gtk_entry_get_text(GTK_ENTRY(K.os_sec)), &p->os_sec)) {
        say(_("La región de overscan tiene que tener la forma [x1:x2,y1:y2] (en píxeles, desde 1)."));
        return -1;
    }
    p->trim = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(K.trim));
    p->trim_from_header = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(K.trim_hdr));
    if (p->trim && !p->trim_from_header && pm_section_parse(gtk_entry_get_text(GTK_ENTRY(K.trim_sec)), &p->trim_sec)) {
        say(_("La sección de recorte tiene que tener la forma [x1:x2,y1:y2]."));
        return -1;
    }
    static const PmCombine cm[] = { PM_COMB_MEDIAN, PM_COMB_MEAN, PM_COMB_SIGMA };
    p->comb = cm[CLAMP(gtk_combo_box_get_active(GTK_COMBO_BOX(K.comb)), 0, 2)];
    p->kappa = gtk_spin_button_get_value(GTK_SPIN_BUTTON(K.kappa));
    p->scale_dark = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(K.scale_dark));
    p->flat_norm_mean = gtk_combo_box_get_active(GTK_COMBO_BOX(K.flat_norm)) == 1;
    p->flat_min = gtk_spin_button_get_value(GTK_SPIN_BUTTON(K.flat_min));
    /* Presupuesto: 256 MB o menos (pensado para máquinas de 4 GB). */
    p->mem_budget = (size_t)256 << 20;
    p->fringe_apply = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(K.fr_apply));
    p->fringe_shift = gtk_spin_button_get_value(GTK_SPIN_BUTTON(K.fr_shift));
    p->fringe_mask = gtk_spin_button_get_value(GTK_SPIN_BUTTON(K.fr_mask));
    p->fringe_bg = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(K.fr_bg));
    return 0;
}

static void on_changed(GtkWidget *w, gpointer d)
{
    K.dirty = 1;
    int os = gtk_combo_box_get_active(GTK_COMBO_BOX(K.os_mode));
    gtk_widget_set_sensitive(K.os_deg, os == PM_OS_POLY);
    gtk_widget_set_sensitive(K.os_hdr, os != PM_OS_OFF);
    gtk_widget_set_sensitive(K.os_man, os != PM_OS_OFF);
    gtk_widget_set_sensitive(K.os_sec, os != PM_OS_OFF && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(K.os_man)));
    int tr = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(K.trim));
    gtk_widget_set_sensitive(K.trim_hdr, tr);
    gtk_widget_set_sensitive(K.trim_sec, tr && !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(K.trim_hdr)));
    gtk_widget_set_sensitive(K.kappa, gtk_combo_box_get_active(GTK_COMBO_BOX(K.comb)) == 2);
    gtk_widget_set_sensitive(K.out_folder, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(K.out_dir)));
}

/* ---------- masters ---------- */

static void master_label(int k)
{
    PmImage *m = k == K_BIAS ? K.m.bias : k == K_DARK ? K.m.dark : k == K_FLAT ? K.m.flat : K.m.fringe;
    char t[160];
    g_strlcpy(t, _("sin master"), sizeof t);
    if (m) {
        long n = 0;
        pm_header_get_int(m->hdr, "NCOMBINE", &n);
        int o = snprintf(t, sizeof t, _("master %d×%d de %ld"), m->w, m->h, n);
        if (k == 1) snprintf(t + o, sizeof t - (size_t)o, ", %g s, %s", K.m.dark_exp, K.m.dark_thermal ? _("sin bias (escalable)") : _("con bias"));
        if (k == K_FLAT && K.m.flat_filter[0]) snprintf(t + o, sizeof t - (size_t)o, _(", filtro %s"), K.m.flat_filter);
        if (k == K_FRINGE)
            snprintf(t + o, sizeof t - (size_t)o, _("%s%s, %d pares de control"), K.m.fringe_filter[0] ? _(", filtro ") : "",
                     K.m.fringe_filter, K.m.nfringe_pairs);
    }
    gtk_label_set_text(GTK_LABEL(K.mstat[k]), t);
}

/* Si la lista tiene un solo master ya armado (IMAGETYP "Master …"), se usa
 * tal cual. */
static int use_existing(int k, const PmCalSrc *s, int n)
{
    if (n != 1) return 0;
    PmImage *img = NULL;
    char msg[256], t[72] = "";
    if (s[0].img) img = pm_image_copy(s[0].img);
    else if (pm_load(s[0].path, &img, msg, sizeof msg) != 0) return 0;
    pm_header_get_str(img->hdr, "IMAGETYP", t, sizeof t);
    if (!strcasestr(t, "master")) { pm_image_free(img); return 0; }
    if (k == K_BIAS) { pm_image_free(K.m.bias); K.m.bias = img; }
    else if (k == K_DARK) {
        pm_image_free(K.m.dark); K.m.dark = img;
        double e = 0; long th = 1;
        pm_header_get_double(img->hdr, "EXPTIME", &e);
        char v[8] = "T";
        if (pm_header_get_str(img->hdr, "DARKTERM", v, sizeof v)) th = v[0] == 'T';
        K.m.dark_exp = e;
        K.m.dark_thermal = (int)th;
    } else if (k == K_FLAT) {
        pm_image_free(K.m.flat); K.m.flat = img;
        pm_header_get_str(img->hdr, "FILTER", K.m.flat_filter, sizeof K.m.flat_filter);
    } else {
        pm_image_free(K.m.fringe); K.m.fringe = img;
        K.m.fringe_filter[0] = 0;
        pm_header_get_str(img->hdr, "FILTER", K.m.fringe_filter, sizeof K.m.fringe_filter);
        pm_fringe_prepare(&K.m);
    }
    say(_("%s: se usa el master ya armado %s."), kname[k], pm_image_name(img));
    return 1;
}

static PmImage **master_slot(int k)
{
    return k == K_BIAS ? &K.m.bias : k == K_DARK ? &K.m.dark : k == K_FLAT ? &K.m.flat : &K.m.fringe;
}

/* Arma un master con su lista (o toma el ya armado si es uno solo). */
static int build_one(int k, const PmCalibParams *p)
{
    PmCalSrc *s;
    char **paths;
    int n = sources(k, &s, &paths);
    if (n == 0) { g_free(s); g_strfreev(paths); return 0; }
    pm_image_free(*master_slot(k));
    *master_slot(k) = NULL;
    if (!use_existing(k, s, n)) {
        char msg[2048];
        say(_("Armando el master %s con %d imágenes…"), kname[k], n);
        int r = pm_make_master(k, s, n, p, &K.m, progress_cb, NULL, msg, sizeof msg);
        if (msg[0]) say("%s", msg);
        if (r) {
            say(_("No se pudo armar el master %s."), kname[k]);
            g_free(s); g_strfreev(paths);
            master_label(k);
            return -1;
        }
        PmImage *mm = *master_slot(k);
        PmStats st;
        pm_stats_image(mm, mm->nchan == 3 ? 1 : 0, &st);
        if (k == K_FRINGE)
            say(_("Master %s listo: %d×%d, con %d de %d imágenes, σ %.2f %% del cielo, %d pares de control."), kname[k], mm->w, mm->h,
                K.m.fringe_used, K.m.fringe_total, 100 * st.sigma, K.m.nfringe_pairs);
        else say(_("Master %s listo: %d×%d, mediana %.6g, σ %.4g."), kname[k], mm->w, mm->h, st.median, st.sigma);
        pm_log("calib.master", "tipo=%s n=%d metodo=%s overscan=%d", kname[k], n, pm_combine_name(p->comb), p->os_mode);
    }
    master_label(k);
    g_free(s);
    g_strfreev(paths);
    return 0;
}

static int build_masters(void)
{
    PmCalibParams p;
    if (read_params(&p)) return -1;
    pm_masters_free(&K.m);
    for (int k = 0; k < K_NMASTER; k++) master_label(k);
    /* el de franjas al final: se arma con bias, dark y flat aplicados */
    for (int k = K_BIAS; k <= K_FRINGE; k++)
        if (build_one(k, &p)) return -1;
    K.dirty = 0;
    return 0;
}

/* Abre una copia del master k como imagen nueva (sin guardar). */
static void open_master(int k, const char *dir)
{
    static const char *const names[K_NMASTER] = { "master_bias.fits", "master_dark.fits", "master_flat.fits", "master_fringe.fits" };
    PmImage *m = *master_slot(k);
    if (!m) return;
    PmImage *c = pm_image_copy(m);
    char *p = g_build_filename(dir && dir[0] ? dir : A.last_dir[0] ? A.last_dir : ".", names[k], NULL);
    pm_image_set_path(c, p);
    g_free(p);
    c->modified = 1;
    pm_open_image(c, k == K_FLAT || k == K_FRINGE ? PM_PRESET_BRIGHT : PM_PRESET_AUTO);
}

static void on_masters(GtkButton *b, gpointer d)
{
    if (K.busy) return;
    set_busy(1);
    if (build_masters() == 0 && !K.m.bias && !K.m.dark && !K.m.flat && !K.m.fringe) say(_("Las listas de Bias, Dark, Flat y Fringing están vacías."));
    set_busy(0);
}

static void on_show_masters(GtkButton *b, gpointer d)
{
    if (K.dirty || (!K.m.bias && !K.m.dark && !K.m.flat && !K.m.fringe)) {
        set_busy(1);
        int r = build_masters();
        set_busy(0);
        if (r) return;
    }
    for (int k = 0; k < K_NMASTER; k++) open_master(k, NULL);
}

/* ---------- calibrar ---------- */

static int ensure_masters(void)
{
    if (!K.dirty && (K.m.bias || K.m.dark || K.m.flat || K.m.fringe)) return 0;
    return build_masters();
}

static char *out_path(const PmImage *img, const char *dir)
{
    const char *name = pm_image_name(img);
    const char *dot = strrchr(name, '.');
    int n = dot ? (int)(dot - name) : (int)strlen(name);
    const char *pre = gtk_entry_get_text(GTK_ENTRY(K.prefix));
    char *file = g_strdup_printf("%s%.*s.fits", pre, n, name);
    char *base = dir ? g_strdup(dir) : (img->path ? g_path_get_dirname(img->path) : g_strdup(A.last_dir[0] ? A.last_dir : "."));
    char *p = g_build_filename(base, file, NULL);
    g_free(file);
    g_free(base);
    return p;
}

static int calibrate_one(PmImage *raw, const PmCalibParams *p, int to_disk, const char *dir)
{
    PmImage *out = NULL;
    char msg[2048];
    int r = pm_calibrate(raw, p, &K.m, &out, msg, sizeof msg);
    if (r) { say("%s: %s", pm_image_name(raw), msg); return -1; }
    if (msg[0]) say("%s: %s", pm_image_name(raw), msg);
    char *path = out_path(raw, to_disk ? dir : NULL);
    pm_image_set_path(out, path);
    double fs = NAN;
    pm_header_get_double(out->hdr, "FRINGCOR", &fs);
    pm_log("calib", "file=%s out=%s bias=%d dark=%d flat=%d fringing=%g overscan=%d", raw->path ? raw->path : "-", path,
           K.m.bias != NULL, K.m.dark != NULL, K.m.flat != NULL, fs, p->os_mode);
    if (to_disk) {
        char m2[256];
        if (pm_fits_write(path, out, -32, m2, sizeof m2)) { say(_("%s: no se pudo guardar: %s"), path, m2); r = -1; }
        else say(_("Guardada %s"), path);
        pm_image_free(out);
    } else {
        PmWin *w = pm_open_image(out, PM_PRESET_AUTO);
        (void)w;
    }
    g_free(path);
    return r;
}

static void on_calib_active(GtkButton *b, gpointer d)
{
    if (K.busy) return;
    if (!A.active) { say(_("No hay una imagen activa.")); return; }
    PmImage *raw = A.active->doc->img;
    set_busy(1);
    PmCalibParams p;
    if (read_params(&p) == 0 && ensure_masters() == 0) {
        if (calibrate_one(raw, &p, 0, NULL) == 0) say(_("Calibrada %s."), pm_image_name(raw));
    }
    set_busy(0);
}

static void on_calib_all(GtkButton *b, gpointer d)
{
    if (K.busy) return;
    PmCalSrc *s;
    char **paths;
    int n = sources(K_LIGHT, &s, &paths);
    if (n == 0) { say(_("La lista de Light está vacía: agregá imágenes en la pestaña Light.")); g_free(s); g_strfreev(paths); return; }
    set_busy(1);
    PmCalibParams p;
    int to_disk = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(K.out_dir));
    char *dir = to_disk ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(K.out_folder)) : NULL;
    if (to_disk && !dir) { say(_("Elegí la carpeta de salida.")); set_busy(0); g_free(s); g_strfreev(paths); return; }
    if (!to_disk && n > 24) {
        say(_("Son %d imágenes: para no llenar la memoria se guardan en la carpeta de salida en lugar de abrirlas."), n);
        to_disk = 1;
        dir = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(K.out_folder));
        if (!dir) dir = g_strdup(A.last_dir[0] ? A.last_dir : ".");
    }
    int ok = 0, bad = 0;
    if (read_params(&p) == 0 && ensure_masters() == 0) {
        for (int i = 0; i < n && !K.cancel_flag; i++) {
            PmImage *raw = (PmImage *)s[i].img;
            int own = 0;
            if (!raw) {
                char msg[256];
                if (pm_load(s[i].path, &raw, msg, sizeof msg)) { say("%s: %s", s[i].path, msg); bad++; continue; }
                own = 1;
            }
            progress_cb((double)i / n, pm_image_name(raw), NULL);
            if (calibrate_one(raw, &p, to_disk, dir) == 0) ok++; else bad++;
            if (own) pm_image_free(raw);
        }
        say(_("Calibradas %d de %d imágenes%s."), ok, n, bad ? _(" (ver los mensajes)") : "");
        if (!to_disk && ok > 1) pm_mdi_tile(0);
    }
    g_free(dir);
    g_free(s);
    g_strfreev(paths);
    set_busy(0);
}

static void on_cancel(GtkButton *b, gpointer d) { K.cancel_flag = 1; }

static void on_copy_light(GtkButton *b, gpointer d)
{
    GtkTreeIter it;
    gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(K.store[K_LIGHT]), &it);
    int added = 0;
    while (ok) {
        char *name, *exps, *filt, *size, *path;
        PmDoc *doc;
        gtk_tree_model_get(GTK_TREE_MODEL(K.store[K_LIGHT]), &it, C_NAME, &name, C_EXP, &exps, C_FILT, &filt, C_SIZE, &size,
                           C_PATH, &path, C_DOC, &doc, -1);
        if (!list_has(K_FRINGE, path, doc)) {
            GtkTreeIter n;
            gtk_list_store_append(K.store[K_FRINGE], &n);
            gtk_list_store_set(K.store[K_FRINGE], &n, C_NAME, name, C_EXP, exps, C_FILT, filt, C_SIZE, size, C_PATH, path, C_DOC, doc, -1);
            added++;
        }
        g_free(name); g_free(exps); g_free(filt); g_free(size); g_free(path);
        ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(K.store[K_LIGHT]), &it);
    }
    if (added) K.dirty = 1;
    else say(_("La lista de Light está vacía (o ya están todas en Fringing)."));
}

/* ---------- construcción ---------- */

static GtkWidget *lab(const char *t);
static GtkWidget *spin(double lo, double hi, double st, int dig, double v);

static GtkWidget *list_page(int k)
{
    K.store[k] = gtk_list_store_new(C_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_POINTER);
    K.tv[k] = gtk_tree_view_new_with_model(GTK_TREE_MODEL(K.store[k]));
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(K.tv[k])), GTK_SELECTION_MULTIPLE);
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(K.tv[k]), TRUE);
    const char *t[] = { _("Imagen"), _("Exp."), _("Filtro"), _("Tamaño") };
    for (int c = 0; c < 4; c++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (c == 0) g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, NULL);
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(t[c], r, "text", c, NULL);
        if (c == 0) gtk_tree_view_column_set_expand(col, TRUE);
        gtk_tree_view_column_set_resizable(col, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(K.tv[k]), col);
    }
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), K.tv[k]);
    GtkWidget *vb = gtk_vbox_new(FALSE, 3);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_box_pack_start(GTK_BOX(vb), sw, TRUE, TRUE, 0);
    GtkWidget *bb = gtk_hbox_new(FALSE, 3);
    GtkWidget *add = gtk_button_new_with_label(_("Agregar archivos…"));
    GtkWidget *ses = gtk_button_new_with_label(_("De la sesión"));
    GtkWidget *rem = gtk_button_new_with_label(_("Quitar"));
    GtkWidget *clr = gtk_button_new_with_label(_("Vaciar"));
    gtk_widget_set_tooltip_text(add, _("Archivos FITS del disco: se leen por franjas, sin cargarlos enteros"));
    gtk_widget_set_tooltip_text(ses, _("Las imágenes abiertas que según IMAGETYP son de este tipo"));
    g_signal_connect(add, "clicked", G_CALLBACK(on_add), GINT_TO_POINTER(k));
    g_signal_connect(ses, "clicked", G_CALLBACK(on_session), GINT_TO_POINTER(k));
    g_signal_connect(rem, "clicked", G_CALLBACK(on_remove), GINT_TO_POINTER(k));
    g_signal_connect(clr, "clicked", G_CALLBACK(on_clear), GINT_TO_POINTER(k));
    gtk_box_pack_start(GTK_BOX(bb), add, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bb), ses, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), clr, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), rem, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 0);
    if (k == K_FRINGE) {
        GtkWidget *cp = gtk_button_new_with_label(_("Copiar de Light"));
        gtk_widget_set_tooltip_text(cp, _("Usar las mismas imágenes de la pestaña Light"));
        g_signal_connect(cp, "clicked", G_CALLBACK(on_copy_light), NULL);
        gtk_box_pack_start(GTK_BOX(bb), cp, FALSE, FALSE, 0);
        GtkWidget *f = gtk_frame_new(_("Patrón de franjas"));
        GtkWidget *t = gtk_table_new(4, 2, FALSE);
        gtk_container_set_border_width(GTK_CONTAINER(t), 4);
        gtk_table_set_row_spacings(GTK_TABLE(t), 2);
        gtk_table_set_col_spacings(GTK_TABLE(t), 4);
        K.fr_apply = gtk_check_button_new_with_label(_("Restar las franjas al calibrar"));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(K.fr_apply), TRUE);
        gtk_widget_set_tooltip_text(K.fr_apply, _("Después de bias, dark y flat se resta el patrón escalado en cada imagen: la escala sale de "
                                                "pares de puntos en máximos y mínimos de las franjas (Snodgrass y Carry 2013)"));
        g_signal_connect(K.fr_apply, "toggled", G_CALLBACK(on_changed), NULL);
        K.fr_shift = spin(0, 20, 0.5, 1, 2);
        gtk_widget_set_tooltip_text(K.fr_shift, _("Para armar el patrón se usan solo imágenes cuyas estrellas estén corridas al menos esto "
                                                "(en FWHM) respecto de las ya elegidas, así ningún lugar queda tapado por la misma estrella "
                                                "en todas. 0 = usar todas. Si quedan menos de 3, se usan todas"));
        K.fr_mask = spin(1, 8, 0.5, 1, 2.5);
        gtk_widget_set_tooltip_text(K.fr_mask, _("Radio del círculo que se tapa alrededor de cada estrella detectada, en FWHM (más grande para "
                                               "las brillantes). Más grande deja menos luz de las alas; más chico deja más píxeles"));
        K.fr_bg = spin(0, 4096, 16, 0, 0);
        gtk_widget_set_tooltip_text(K.fr_bg, _("Lado de las celdas con las que se quita del patrón la variación de gran escala (gradientes, "
                                             "luz parásita), en px. Tiene que ser varias veces la separación entre franjas. 0 = automático (un "
                                             "cuarto del lado menor de la imagen)"));
        gtk_table_attach(GTK_TABLE(t), K.fr_apply, 0, 2, 0, 1, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(t), lab(_("Corrimiento mínimo (FWHM)")), 0, 1, 1, 2, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(t), K.fr_shift, 1, 2, 1, 2, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(t), lab(_("Máscara de estrellas (FWHM)")), 0, 1, 2, 3, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(t), K.fr_mask, 1, 2, 2, 3, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(t), lab(_("Fondo de gran escala (px)")), 0, 1, 3, 4, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(t), K.fr_bg, 1, 2, 3, 4, GTK_FILL, 0, 0, 0);
        gtk_container_add(GTK_CONTAINER(f), t);
        GtkWidget *hint = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(hint), _("<small>Imágenes de la noche del mismo filtro (R, I, z), mejor con <i>dithering</i> "
                                               "(movidas unos segundos de arco entre tomas). Los flats no sirven: las franjas las hacen "
                                               "las líneas de emisión del cielo nocturno. Un master ya armado («Master Fringe») sirve "
                                               "para otras noches con la misma cámara y filtro.</small>"));
        gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
        gtk_misc_set_alignment(GTK_MISC(hint), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(vb), f, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), hint, FALSE, FALSE, 0);
    }
    if (k < K_NMASTER) {
        K.mstat[k] = gtk_label_new(_("sin master"));
        gtk_misc_set_alignment(GTK_MISC(K.mstat[k]), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(vb), K.mstat[k], FALSE, FALSE, 0);
    } else {
        GtkWidget *f = gtk_frame_new(_("Resultado"));
        GtkWidget *ov = gtk_vbox_new(FALSE, 2);
        gtk_container_set_border_width(GTK_CONTAINER(ov), 4);
        gtk_container_add(GTK_CONTAINER(f), ov);
        K.out_win = gtk_radio_button_new_with_label(NULL, _("Abrir en ventanas (hasta 24 imágenes)"));
        K.out_dir = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(K.out_win), _("Guardar en la carpeta, sin abrirlas:"));
        gtk_box_pack_start(GTK_BOX(ov), K.out_win, FALSE, FALSE, 0);
        GtkWidget *hb = gtk_hbox_new(FALSE, 4);
        gtk_box_pack_start(GTK_BOX(hb), K.out_dir, FALSE, FALSE, 0);
        K.out_folder = gtk_file_chooser_button_new(_("Carpeta de salida"), GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(K.out_folder), A.last_dir);
        gtk_box_pack_start(GTK_BOX(hb), K.out_folder, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(ov), hb, FALSE, FALSE, 0);
        GtkWidget *hp = gtk_hbox_new(FALSE, 4);
        gtk_box_pack_start(GTK_BOX(hp), gtk_label_new(_("Prefijo del nombre")), FALSE, FALSE, 0);
        K.prefix = gtk_entry_new();
        gtk_entry_set_text(GTK_ENTRY(K.prefix), "c_");
        gtk_entry_set_width_chars(GTK_ENTRY(K.prefix), 6);
        gtk_box_pack_start(GTK_BOX(hp), K.prefix, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(ov), hp, FALSE, FALSE, 0);
        g_signal_connect(K.out_dir, "toggled", G_CALLBACK(on_changed), NULL);
        gtk_box_pack_start(GTK_BOX(vb), f, FALSE, FALSE, 0);
    }
    return vb;
}

static GtkWidget *lab(const char *t)
{
    GtkWidget *l = gtk_label_new(t);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    return l;
}

static GtkWidget *spin(double lo, double hi, double st, int dig, double v)
{
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, st);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), (guint)dig);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), v);
    gtk_entry_set_width_chars(GTK_ENTRY(s), 5);
    g_signal_connect(s, "value-changed", G_CALLBACK(on_changed), NULL);
    return s;
}

static void build(void)
{
    memset(&K, 0, sizeof K);
    K.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(K.win), _("Calibración — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(K.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(K.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(K.win), 1000, 600);
    g_signal_connect(K.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);

    GtkWidget *hp = gtk_hpaned_new();
    gtk_container_set_border_width(GTK_CONTAINER(hp), 4);
    GtkWidget *outer = gtk_vbox_new(FALSE, 4);
    gtk_container_add(GTK_CONTAINER(K.win), outer);
    gtk_box_pack_start(GTK_BOX(outer), hp, TRUE, TRUE, 0);

    /* Izquierda: listas y mensajes. */
    GtkWidget *left = gtk_vpaned_new();
    K.nb = gtk_notebook_new();
    for (int k = 0; k < K_N; k++) gtk_notebook_append_page(GTK_NOTEBOOK(K.nb), list_page(k), gtk_label_new(kname[k]));
    gtk_paned_pack1(GTK_PANED(left), K.nb, TRUE, FALSE);
    K.msgs = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(K.msgs), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(K.msgs), GTK_WRAP_WORD_CHAR);
    {
        PangoFontDescription *fd = pango_font_description_from_string("Monospace 8");
        gtk_widget_modify_font(K.msgs, fd);
        pango_font_description_free(fd);
    }
    GtkWidget *msw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(msw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(msw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(msw), K.msgs);
    gtk_widget_set_size_request(msw, -1, 110);
    gtk_paned_pack2(GTK_PANED(left), msw, FALSE, TRUE);
    gtk_paned_pack1(GTK_PANED(hp), left, TRUE, FALSE);

    /* Derecha: opciones. */
    GtkWidget *right = gtk_vbox_new(FALSE, 4);
    gtk_widget_set_size_request(right, 360, -1);

    GtkWidget *fo = gtk_frame_new(_("Overscan y recorte"));
    GtkWidget *to = gtk_table_new(6, 3, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(to), 4);
    gtk_table_set_row_spacings(GTK_TABLE(to), 2);
    gtk_table_set_col_spacings(GTK_TABLE(to), 4);
    K.os_mode = gtk_combo_box_new_text();
    const char *om[] = { _("Sin overscan"), _("Constante (mediana)"), _("Línea por línea"), _("Polinomio") };
    for (int i = 0; i < 4; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(K.os_mode), om[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(K.os_mode), 0);
    gtk_widget_set_tooltip_text(K.os_mode, _("Cámaras sin bias: el nivel se mide en las columnas (o filas) de overscan de cada imagen"));
    K.os_deg = spin(0, 6, 1, 0, 1);
    gtk_widget_set_tooltip_text(K.os_deg, _("Grado del polinomio ajustado a lo largo de las filas (con rechazo a 3σ)"));
    K.os_hdr = gtk_radio_button_new_with_label(NULL, _("Región de la cabecera (BIASSEC)"));
    K.os_man = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(K.os_hdr), _("A mano:"));
    K.os_sec = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(K.os_sec), "[1025:1056,1:1024]");
    gtk_entry_set_width_chars(GTK_ENTRY(K.os_sec), 16);
    gtk_widget_set_tooltip_text(K.os_sec, _("[x1:x2,y1:y2] en píxeles, desde 1, como en IRAF"));
    K.trim = gtk_check_button_new_with_label(_("Recortar a la zona útil"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(K.trim), TRUE);
    K.trim_hdr = gtk_check_button_new_with_label(_("TRIMSEC/DATASEC de la cabecera"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(K.trim_hdr), TRUE);
    gtk_widget_set_tooltip_text(K.trim_hdr, _("Si no están, se saca la franja de overscan cuando está pegada a un borde"));
    K.trim_sec = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(K.trim_sec), "[1:1024,1:1024]");
    gtk_entry_set_width_chars(GTK_ENTRY(K.trim_sec), 16);
    gtk_table_attach(GTK_TABLE(to), lab(_("Overscan")), 0, 1, 0, 1, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(to), K.os_mode, 1, 2, 0, 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(to), lab(_("Grado")), 0, 1, 1, 2, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(to), K.os_deg, 1, 2, 1, 2, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(to), K.os_hdr, 0, 2, 2, 3, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(to), K.os_man, 0, 1, 3, 4, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(to), K.os_sec, 1, 2, 3, 4, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(to), K.trim, 0, 2, 4, 5, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(to), K.trim_hdr, 0, 2, 5, 6, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(to), lab(_("   o a mano:")), 0, 1, 6, 7, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(to), K.trim_sec, 1, 2, 6, 7, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    gtk_container_add(GTK_CONTAINER(fo), to);
    gtk_box_pack_start(GTK_BOX(right), fo, FALSE, FALSE, 0);

    GtkWidget *fc = gtk_frame_new(_("Masters"));
    GtkWidget *tc = gtk_table_new(5, 2, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(tc), 4);
    gtk_table_set_row_spacings(GTK_TABLE(tc), 2);
    gtk_table_set_col_spacings(GTK_TABLE(tc), 4);
    K.comb = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(K.comb), _("Mediana"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(K.comb), _("Promedio"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(K.comb), _("Promedio con sigma-clip"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(K.comb), 0);
    K.kappa = spin(1, 10, 0.1, 1, 3);
    gtk_widget_set_tooltip_text(K.kappa, _("Se descartan los valores a más de κ·σ de la mediana del píxel"));
    K.scale_dark = gtk_check_button_new_with_label(_("Escalar el dark por el tiempo de exposición"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(K.scale_dark), TRUE);
    gtk_widget_set_tooltip_text(K.scale_dark, _("Solo es posible si el dark no tiene bias (hay bias u overscan)"));
    K.flat_norm = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(K.flat_norm), "mediana");
    gtk_combo_box_append_text(GTK_COMBO_BOX(K.flat_norm), "media");
    gtk_combo_box_set_active(GTK_COMBO_BOX(K.flat_norm), 0);
    K.flat_min = spin(0, 0.9, 0.01, 2, 0.1);
    gtk_widget_set_tooltip_text(K.flat_min, _("Donde el flat normalizado es menor (bordes negros, polvo muy oscuro) la imagen queda sin dato"));
    gtk_table_attach(GTK_TABLE(tc), lab(_("Combinar")), 0, 1, 0, 1, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(tc), K.comb, 1, 2, 0, 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(tc), lab(_("κ (sigma)")), 0, 1, 1, 2, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(tc), K.kappa, 1, 2, 1, 2, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(tc), K.scale_dark, 0, 2, 2, 3, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(tc), lab(_("Normalizar flats por")), 0, 1, 3, 4, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(tc), K.flat_norm, 1, 2, 3, 4, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(tc), lab(_("Flat mínimo")), 0, 1, 4, 5, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(tc), K.flat_min, 1, 2, 4, 5, GTK_FILL, 0, 0, 0);
    gtk_container_add(GTK_CONTAINER(fc), tc);
    gtk_box_pack_start(GTK_BOX(right), fc, FALSE, FALSE, 0);

    GtkWidget *eq = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(eq), _("<small>Calibrada = (L − B − D·t<sub>L</sub>/t<sub>D</sub>) / F − s·R\n"
                                        "B: master Bias · D: master Dark sin bias · F: master Flat normalizado a 1\n"
                                        "R: master Fringing (franjas, en fracción del cielo) · s: su escala en cada imagen\n"
                                        "Sin bias ni overscan: (L − D) / F, con D de la misma exposición</small>"));
    gtk_misc_set_alignment(GTK_MISC(eq), 0, 0.5);
    gtk_label_set_line_wrap(GTK_LABEL(eq), TRUE);
    gtk_widget_set_size_request(eq, 320, -1);
    gtk_box_pack_start(GTK_BOX(right), eq, FALSE, FALSE, 2);

    GtkWidget *bm = gtk_hbox_new(TRUE, 3);
    GtkWidget *mk = gtk_button_new_with_label(_("Crear masters"));
    GtkWidget *sh = gtk_button_new_with_label(_("Ver masters"));
    gtk_widget_set_tooltip_text(sh, _("Abrir los masters en ventanas (para revisarlos o guardarlos)"));
    g_signal_connect(mk, "clicked", G_CALLBACK(on_masters), NULL);
    g_signal_connect(sh, "clicked", G_CALLBACK(on_show_masters), NULL);
    gtk_box_pack_start(GTK_BOX(bm), mk, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(bm), sh, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(right), bm, FALSE, FALSE, 0);
    GtkWidget *ca = gtk_button_new_with_label(_("Calibrar la imagen activa"));
    GtkWidget *call = gtk_button_new_with_label(_("Calibrar todas las Light"));
    gtk_widget_set_tooltip_text(call, _("Las de la pestaña Light: de la sesión o archivos del disco"));
    g_signal_connect(ca, "clicked", G_CALLBACK(on_calib_active), NULL);
    g_signal_connect(call, "clicked", G_CALLBACK(on_calib_all), NULL);
    gtk_box_pack_start(GTK_BOX(right), ca, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), call, FALSE, FALSE, 0);
    gtk_paned_pack2(GTK_PANED(hp), right, FALSE, FALSE);

    GtkWidget *pb = gtk_hbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(pb), 4);
    K.progress = gtk_progress_bar_new();
    K.cancel = gtk_button_new_with_label(_("Cancelar"));
    g_signal_connect(K.cancel, "clicked", G_CALLBACK(on_cancel), NULL);
    GtkWidget *close = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_widget_hide), K.win);
    gtk_box_pack_start(GTK_BOX(pb), K.progress, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(pb), K.cancel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pb), close, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(outer), pb, FALSE, FALSE, 0);

    g_signal_connect(K.os_mode, "changed", G_CALLBACK(on_changed), NULL);
    g_signal_connect(K.os_hdr, "toggled", G_CALLBACK(on_changed), NULL);
    g_signal_connect(K.os_sec, "changed", G_CALLBACK(on_changed), NULL);
    g_signal_connect(K.trim, "toggled", G_CALLBACK(on_changed), NULL);
    g_signal_connect(K.trim_hdr, "toggled", G_CALLBACK(on_changed), NULL);
    g_signal_connect(K.trim_sec, "changed", G_CALLBACK(on_changed), NULL);
    g_signal_connect(K.comb, "changed", G_CALLBACK(on_changed), NULL);
    g_signal_connect(K.scale_dark, "toggled", G_CALLBACK(on_changed), NULL);
    g_signal_connect(K.flat_norm, "changed", G_CALLBACK(on_changed), NULL);
    gtk_widget_show_all(outer);
    gtk_widget_set_sensitive(K.cancel, FALSE);
    on_changed(NULL, NULL);
    say(_("1. Cargá Bias, Dark y Flat (de la sesión o del disco) en sus pestañas.\n"
        "2. Si tu cámara no tiene bias, elegí un modo de overscan.\n"
        "3. Si las imágenes en R o I muestran franjas (cámaras de iluminación trasera), cargá imágenes de la noche en Fringing.\n"
        "4. «Calibrar la imagen activa» o, en la pestaña Light, «Calibrar todas las Light».\n"
        "Los masters se arman solos si faltan o si cambió algo."));
}

void pm_calib_window(void)
{
    if (!K.win) build();
    from_session(-1);
    /* Si alguna de calibración tiene BIASSEC, se sugiere el overscan. */
    for (GList *l = A.docs; l; l = l->next)
        if (pm_header_find(((PmDoc *)l->data)->img->hdr, "BIASSEC") >= 0 &&
            gtk_combo_box_get_active(GTK_COMBO_BOX(K.os_mode)) == 0) {
            say(_("Las imágenes traen BIASSEC en la cabecera: se puede usar el overscan."));
            break;
        }
    for (int k = 0; k < K_N; k++)
        if (gtk_tree_model_iter_n_children(GTK_TREE_MODEL(K.store[k]), NULL) == 0 && k < K_LIGHT) {
            gtk_notebook_set_current_page(GTK_NOTEBOOK(K.nb), k);
            break;
        }
    gtk_widget_show(K.win);
    gtk_window_present(GTK_WINDOW(K.win));
}

/* Para la serie: masters y parámetros actuales de la ventana de calibración.
 * Devuelve 0 si hay algo con qué calibrar; −1 si no hay nada configurado. */
int pm_calib_current(const PmMasters **m, PmCalibParams *p)
{
    if (!K.win) return -1;
    if (read_params(p)) return -1;
    if (ensure_masters()) return -1;
    if (!K.m.bias && !K.m.dark && !K.m.flat && !(K.m.fringe && p->fringe_apply) && p->os_mode == PM_OS_OFF) return -1;
    *m = &K.m;
    return 0;
}

void pm_calib_window_page(int page)
{
    pm_calib_window();
    gtk_notebook_set_current_page(GTK_NOTEBOOK(K.nb), CLAMP(page, 0, K_N - 1));
}

/* Desde la sesión (clic derecho en un grupo): arma el master del tipo k con
 * exactamente esas imágenes. Si hacen falta, arma antes los masters
 * anteriores (bias para el dark; bias y dark para el flat) con lo que haya
 * en sus listas. El resultado se abre como imagen nueva. */
void pm_calib_make_master(int k, GList *docs)
{
    if (k < K_BIAS || k > K_FLAT || !docs) return;
    if (!K.win) build();
    if (K.busy) return;
    from_session(-1);
    gtk_list_store_clear(K.store[k]);
    for (GList *l = docs; l; l = l->next) {
        PmDoc *d = l->data;
        list_add(k, pm_image_name(d->img), d->img->hdr, d->img->w, d->img->h, d->img->nchan, NULL, d);
    }
    gtk_notebook_set_current_page(GTK_NOTEBOOK(K.nb), k);
    gtk_widget_show(K.win);
    gtk_window_present(GTK_WINDOW(K.win));
    PmCalibParams p;
    if (read_params(&p)) return;
    set_busy(1);
    int r = 0;
    for (int kk = K_BIAS; kk < k && !r; kk++) r = build_one(kk, &p);
    if (!r) r = build_one(k, &p);
    set_busy(0);
    /* Las listas posteriores quedan con masters viejos: se rearman al calibrar. */
    K.dirty = k != K_FLAT;
    if (r) return;
    PmDoc *d0 = docs->data;
    char *dir = d0->img->path ? g_path_get_dirname(d0->img->path) : NULL;
    open_master(k, dir);
    g_free(dir);
}
