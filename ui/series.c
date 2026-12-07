/* Photometria — ventana "Serie de imágenes": cientos de cuadros sin
 * cargarlos. Tabla de calidad (alineado, FWHM, fondo, transparencia),
 * miniaturas y película, gráficos en el tiempo, exclusión de cuadros malos
 * y apertura de cuadros completos (uno o uno de cada N).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "../core/load.h"
#include "../core/series.h"
#include "i18n.h"

#include <gdk/gdkkeysyms.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static struct {
    GtkWidget *win, *tv, *nb, *preview, *aligned, *calib, *every, *speed, *play, *progress, *cancel, *what, *info;
    GtkWidget *busy_box;
    GtkListStore *store;
    PmPlot *plot;
    PmSeries s;
    int cur;                 /* cuadro mostrado en la vista previa */
    guint timer;
    int busy, cancel_flag;
    char path[4096];         /* archivo .pmseries */
} Q;

enum { F_N, F_EXCL, F_NAME, F_TIME, F_FILT, F_EXP, F_AM, F_STARS, F_RMS, F_ROT, F_FWHM, F_BG, F_TRANSP, F_STATE, F_IDX, F_FG, F_COLS };

static double scale(void) { return pm_arcsec_per_px(NULL, NULL); }

static void fmt_time(char *o, size_t n, const PmFrame *f)
{
    const char *T = strchr(f->date, 'T');
    if (f->date[0]) snprintf(o, n, "%.8s", T ? T + 1 : f->date);
    else if (isfinite(f->jd)) {
        double h = fmod(f->jd + 0.5, 1) * 24;
        snprintf(o, n, "%02d:%02d:%02d", (int)h, (int)(h * 60) % 60, (int)(h * 3600) % 60);
    } else snprintf(o, n, "—");
}

/* Giro del campo respecto de la referencia (montura altacimutal): el ángulo
 * de la transformación de alineado, en grados. No se remuestrea: las
 * aperturas se llevan girando las posiciones. */
static double field_rot(const PmFrame *f)
{
    double r = -pm_xform_rotation_deg(&f->xf);
    return fabs(r) < 0.005 ? 0 : r;
}

static void set_row(GtkTreeIter *it, int i)
{
    PmFrame *f = &Q.s.f[i];
    char tm[32], ex[24] = "—", am[24] = "—", st[32] = "—", rms[24] = "—", rot[24] = "—", fw[40] = "—", bg[40] = "—", tr[24] = "—";
    const char *state = f->state == PM_FR_OK ? (i == Q.s.ref ? "referencia" : "ok") : f->state == PM_FR_FAILED ? f->why : _("sin analizar");
    fmt_time(tm, sizeof tm, f);
    if (isfinite(f->exptime)) snprintf(ex, sizeof ex, "%g", f->exptime);
    if (isfinite(f->airmass)) snprintf(am, sizeof am, "%.3f", f->airmass);
    if (f->state == PM_FR_OK) {
        snprintf(st, sizeof st, "%d / %d", f->nmatch, f->nstars);
        snprintf(rms, sizeof rms, "%.2f", f->rms);
        snprintf(rot, sizeof rot, "%+.2f°", field_rot(f));
        double sc = scale();
        if (isfinite(f->fwhm)) {
            if (sc > 0) snprintf(fw, sizeof fw, "%.2f″", f->fwhm * sc);
            else snprintf(fw, sizeof fw, "%.2f px", f->fwhm);
        }
        snprintf(bg, sizeof bg, "%.0f ± %.1f", f->bg, f->bg_sigma);
        if (isfinite(f->transp)) snprintf(tr, sizeof tr, "%.2f", f->transp);
    }
    const char *fg = f->excluded ? "#999999" : f->state == PM_FR_FAILED ? "#b00000" : i == Q.s.ref ? "#0040a0" : "#000000";
    gtk_list_store_set(Q.store, it, F_N, i + 1, F_EXCL, f->excluded, F_NAME, f->name, F_TIME, tm, F_FILT, f->filter, F_EXP, ex,
                       F_AM, am, F_STARS, st, F_RMS, rms, F_ROT, rot, F_FWHM, fw, F_BG, bg, F_TRANSP, tr, F_STATE, state, F_IDX, i,
                       F_FG, fg, -1);
}

static void refill(void)
{
    gtk_list_store_clear(Q.store);
    for (int i = 0; i < Q.s.n; i++) {
        GtkTreeIter it;
        gtk_list_store_append(Q.store, &it);
        set_row(&it, i);
    }
    char t[300];
    int ok = 0, ex = 0;
    for (int i = 0; i < Q.s.n; i++) { ok += Q.s.f[i].state == PM_FR_OK; ex += Q.s.f[i].excluded; }
    snprintf(t, sizeof t, _("%d cuadros · %d analizados · %d excluidos%s%s"), Q.s.n, ok, ex,
             Q.s.ref >= 0 ? _(" · referencia: ") : "", Q.s.ref >= 0 ? Q.s.f[Q.s.ref].name : "");
    gtk_label_set_text(GTK_LABEL(Q.info), t);
}

static void update_row(int i)
{
    GtkTreeIter it;
    if (gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(Q.store), &it, NULL, i)) set_row(&it, i);
}

/* ---------- gráfico en el tiempo ---------- */

static void quality_plot(void)
{
    int what = gtk_combo_box_get_active(GTK_COMBO_BOX(Q.what));
    int n = Q.s.n;
    double *x = g_new(double, n + 1), *y = g_new(double, n + 1), *xe = g_new(double, n + 1), *ye = g_new(double, n + 1);
    double jd0 = NAN, sc = scale();
    int k = 0, ke = 0;
    for (int i = 0; i < n; i++) if (isfinite(Q.s.f[i].jd)) { jd0 = floor(Q.s.f[i].jd - 0.5) + 0.5; break; }
    for (int i = 0; i < n; i++) {
        PmFrame *f = &Q.s.f[i];
        double v = NAN;
        switch (what) {
        case 0: v = f->state == PM_FR_OK ? f->fwhm * (sc > 0 ? sc : 1) : NAN; break;
        case 1: v = f->state == PM_FR_OK ? f->transp : NAN; break;
        case 2: v = f->state == PM_FR_OK ? f->bg : NAN; break;
        case 3: v = f->airmass; break;
        case 4: v = f->state == PM_FR_OK ? f->rms : NAN; break;
        case 5: v = f->state == PM_FR_OK ? field_rot(f) : NAN; break;
        }
        double t = isfinite(jd0) && isfinite(f->jd) ? (f->jd - jd0) * 24 : i + 1;
        if (f->excluded) { xe[ke] = t; ye[ke++] = v; }
        else { x[k] = t; y[k++] = v; }
    }
    pm_plot_clear(Q.plot);
    pm_plot_set(Q.plot, 0, x, y, k, PM_PLOT_LINE, 0.55, 0.65, 0.85, NULL);
    pm_plot_set(Q.plot, 1, x, y, k, PM_PLOT_POINTS, 0.1, 0.25, 0.7, "usados");
    pm_plot_set(Q.plot, 2, xe, ye, ke, PM_PLOT_POINTS, 0.85, 0.1, 0.1, ke ? "excluidos" : NULL);
    static const char *yl[] = { "FWHM", N_("transparencia relativa"), N_("fondo (ADU)"), N_("masa de aire"), N_("residuo del alineado (px)"), N_("giro del campo (°)") };
    char ylab[64];
    snprintf(ylab, sizeof ylab, "%s", what == 0 ? (sc > 0 ? "FWHM (″)" : _("FWHM (px)")) : _(yl[what]));
    Q.plot->ymin = (what == 3 || what == 5) ? NAN : 0;
    if (Q.cur >= 0 && Q.cur < n && isfinite(jd0) && isfinite(Q.s.f[Q.cur].jd)) Q.plot->cursor_x = (Q.s.f[Q.cur].jd - jd0) * 24;
    else Q.plot->cursor_x = NAN;
    pm_plot_labels(Q.plot, isfinite(jd0) ? _("hora UT (h)") : "cuadro", ylab);
    pm_plot_redraw(Q.plot);
    g_free(x); g_free(y); g_free(xe); g_free(ye);
}

/* ---------- vista previa ---------- */

static gboolean preview_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    int W = wd->allocation.width, H = wd->allocation.height;
    cairo_set_source_rgb(cr, 0.08, 0.08, 0.1);
    cairo_paint(cr);
    if (Q.cur < 0 || Q.cur >= Q.s.n || !Q.s.f[Q.cur].thumb) {
        cairo_set_source_rgb(cr, 0.7, 0.7, 0.7);
        cairo_move_to(cr, 10, 20);
        cairo_show_text(cr, Q.s.n ? _("Analizá la serie para ver las miniaturas") : _("Agregá imágenes a la serie"));
        cairo_destroy(cr);
        return TRUE;
    }
    PmFrame *f = &Q.s.f[Q.cur];
    int tw = f->tw, th = f->th, fac = Q.s.thumb_factor;
    int aligned = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(Q.aligned)) && f->state == PM_FR_OK;
    PmFrame *rf = Q.s.ref >= 0 ? &Q.s.f[Q.s.ref] : f;
    if (aligned) { tw = rf->tw; th = rf->th; }
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, tw, th);
    if (!pb) { cairo_destroy(cr); return TRUE; }
    guchar *px = gdk_pixbuf_get_pixels(pb);
    int rs = gdk_pixbuf_get_rowstride(pb);
    PmXform inv;
    if (aligned && pm_xform_invert(&f->xf, &inv)) aligned = 0;
    for (int ty = 0; ty < th; ty++)
        for (int tx = 0; tx < tw; tx++) {
            unsigned char v;
            if (aligned) {
                /* Píxel de la referencia → píxel del cuadro (solo para mirar: vecino más cercano). */
                double X = (tx + 0.5) * fac, Y = (th - 1 - ty + 0.5) * fac, x, y;
                pm_xform_apply(&inv, X, Y, &x, &y);
                int sx = (int)floor(x / fac), sy = f->th - 1 - (int)floor(y / fac);
                v = (sx >= 0 && sy >= 0 && sx < f->tw && sy < f->th) ? f->thumb[(size_t)sy * f->tw + sx] : 0;
            } else v = f->thumb[(size_t)ty * f->tw + tx];
            guchar *p = px + (size_t)ty * rs + tx * 3;
            p[0] = p[1] = p[2] = v;
        }
    double z = fmin((double)W / tw, (double)(H - 18) / th);
    if (z > 4) z = 4;
    int dw = (int)(tw * z), dh = (int)(th * z);
    if (dw > 0 && dh > 0) {
        GdkPixbuf *sc = gdk_pixbuf_scale_simple(pb, dw, dh, GDK_INTERP_BILINEAR);
        if (sc) {
            gdk_cairo_set_source_pixbuf(cr, sc, (W - dw) / 2, 0);
            cairo_paint(cr);
            g_object_unref(sc);
        }
    }
    g_object_unref(pb);
    char t[400], tm[32];
    fmt_time(tm, sizeof tm, f);
    snprintf(t, sizeof t, "%d/%d  %s  %s%s%s", Q.cur + 1, Q.s.n, f->name, tm, f->excluded ? _("  [excluido]") : "",
             aligned ? _("  · alineada (solo vista)") : "");
    cairo_set_source_rgb(cr, f->excluded ? 0.9 : 0.85, f->excluded ? 0.4 : 0.85, f->excluded ? 0.4 : 0.85);
    cairo_set_font_size(cr, 11);
    cairo_move_to(cr, 6, H - 5);
    cairo_show_text(cr, t);
    cairo_destroy(cr);
    return TRUE;
}

static void show_frame(int i)
{
    if (i < 0 || i >= Q.s.n) return;
    Q.cur = i;
    gtk_widget_queue_draw(Q.preview);
    quality_plot();
}

static void select_row(int i)
{
    GtkTreePath *p = gtk_tree_path_new_from_indices(i, -1);
    gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(Q.tv)), p);
    gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(Q.tv), p, NULL, FALSE, 0, 0);
    gtk_tree_path_free(p);
}

static int selected(void)
{
    GtkTreeIter it;
    GtkTreeModel *m;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(Q.tv)), &m, &it)) return -1;
    int i;
    gtk_tree_model_get(m, &it, F_IDX, &i, -1);
    return i;
}

static void on_sel(GtkTreeSelection *sel, gpointer d)
{
    int i = selected();
    if (i >= 0 && i != Q.cur) show_frame(i);
}

static gboolean tick(gpointer d)
{
    if (!Q.s.n) { Q.timer = 0; gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Q.play), FALSE); return FALSE; }
    int step = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(Q.every));
    int i = Q.cur;
    for (int k = 0; k < Q.s.n; k++) {
        i = (i + step) % Q.s.n;
        if (!Q.s.f[i].excluded && Q.s.f[i].thumb) break;
    }
    select_row(i);
    show_frame(i);
    return TRUE;
}

static void stop_play(void)
{
    if (Q.timer) g_source_remove(Q.timer);
    Q.timer = 0;
}

static void on_play(GtkToggleButton *b, gpointer d)
{
    stop_play();
    if (gtk_toggle_button_get_active(b)) {
        double fps = gtk_spin_button_get_value(GTK_SPIN_BUTTON(Q.speed));
        Q.timer = g_timeout_add((guint)(1000 / fmax(fps, 0.5)), tick, NULL);
        gtk_button_set_label(GTK_BUTTON(b), _("■ Detener"));
    } else gtk_button_set_label(GTK_BUTTON(b), _("▶ Película"));
}

static void on_speed(GtkSpinButton *s, gpointer d)
{
    if (Q.timer) on_play(GTK_TOGGLE_BUTTON(Q.play), NULL);
}

/* ---------- archivos ---------- */

static void set_busy(int on)
{
    Q.busy = on;
    Q.cancel_flag = 0;
    gtk_widget_set_sensitive(Q.tv, !on);
    if (on) gtk_widget_show(Q.busy_box); else gtk_widget_hide(Q.busy_box);
    GdkCursor *c = on ? gdk_cursor_new(GDK_WATCH) : NULL;
    if (Q.win->window) gdk_window_set_cursor(Q.win->window, c);
    if (c) gdk_cursor_unref(c);
    while (gtk_events_pending()) gtk_main_iteration();
}

static int add_files_to(GtkWindow *parent);

static void add_files(GtkButton *b, gpointer d) { add_files_to(GTK_WINDOW(Q.win)); }

static int add_files_to(GtkWindow *parent)
{
    if (Q.busy) return 0;
    int added = 0;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Agregar imágenes a la serie"), parent, GTK_FILE_CHOOSER_ACTION_OPEN,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_ADD, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(fc), TRUE);
    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, "FITS");
    gtk_file_filter_add_pattern(ff, "*.fits"); gtk_file_filter_add_pattern(ff, "*.fit"); gtk_file_filter_add_pattern(ff, "*.fts");
    gtk_file_filter_add_pattern(ff, "*.FITS"); gtk_file_filter_add_pattern(ff, "*.FIT"); gtk_file_filter_add_pattern(ff, "*.FTS");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        GSList *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(fc));
        char *dir = gtk_file_chooser_get_current_folder(GTK_FILE_CHOOSER(fc));
        if (dir) { snprintf(A.last_dir, sizeof A.last_dir, "%s", dir); g_free(dir); }
        gtk_widget_hide(fc);
        set_busy(1);
        int n = 0, bad = 0, tot = (int)g_slist_length(files);
        char first[400] = "";
        for (GSList *l = files; l && !Q.cancel_flag; l = l->next, n++) {
            char msg[400];
            if (pm_series_add(&Q.s, l->data, msg, sizeof msg)) { if (!bad++) snprintf(first, sizeof first, "%s", msg); }
            else added++;
            if (n % 10 == 0) {
                gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(Q.progress), (double)n / tot);
                gtk_progress_bar_set_text(GTK_PROGRESS_BAR(Q.progress), _("Leyendo cabeceras…"));
                while (gtk_events_pending()) gtk_main_iteration();
            }
        }
        g_slist_free_full(files, g_free);
        pm_series_sort(&Q.s);
        set_busy(0);
        refill();
        quality_plot();
        if (bad) pm_message(GTK_MESSAGE_WARNING, _("%d archivos no se pudieron agregar. El primero:\n%s"), bad, first);
    }
    gtk_widget_destroy(fc);
    return added;
}

static void on_remove(GtkButton *b, gpointer d)
{
    if (Q.busy) return;
    int i = selected();
    if (i < 0) return;
    pm_series_remove(&Q.s, i);
    if (Q.cur >= Q.s.n) Q.cur = Q.s.n - 1;
    refill();
    if (Q.s.n) select_row(i < Q.s.n ? i : Q.s.n - 1);
    quality_plot();
}

static void on_clear(GtkButton *b, gpointer d)
{
    if (Q.busy || !Q.s.n) return;
    stop_play();
    pm_series_free(&Q.s);
    Q.cur = -1;
    Q.path[0] = '\0';
    refill();
    quality_plot();
    gtk_widget_queue_draw(Q.preview);
}

static void on_ref(GtkButton *b, gpointer d)
{
    int i = selected();
    if (i < 0 || Q.busy) return;
    Q.s.ref = i;
    Q.s.analyzed = 0;
    for (int k = 0; k < Q.s.n; k++) Q.s.f[k].state = PM_FR_PENDING;
    refill();
    pm_status(1, _("Referencia: %s. Analizá la serie de nuevo."), Q.s.f[i].name);
}

static void on_excl_toggled(GtkCellRendererToggle *r, char *path, gpointer d)
{
    int i = atoi(path);
    if (i < 0 || i >= Q.s.n) return;
    Q.s.f[i].excluded = !Q.s.f[i].excluded;
    update_row(i);
    refill();
    quality_plot();
}

static void on_save(GtkButton *b, gpointer d)
{
    if (!Q.s.n) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Guardar la serie"), GTK_WINDOW(Q.win), GTK_FILE_CHOOSER_ACTION_SAVE,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    if (Q.path[0]) gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(fc), Q.path);
    else {
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "serie.pmseries");
        if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    }
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        if (pm_series_save(&Q.s, p)) pm_message(GTK_MESSAGE_ERROR, _("No se pudo guardar «%s»."), p);
        else { snprintf(Q.path, sizeof Q.path, "%s", p); pm_status(1, _("Serie guardada: %s"), p); }
        g_free(p);
    }
    gtk_widget_destroy(fc);
}

static void on_load(GtkButton *b, gpointer d)
{
    if (Q.busy) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Abrir una serie"), GTK_WINDOW(Q.win), GTK_FILE_CHOOSER_ACTION_OPEN,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, _("Series de Photometria"));
    gtk_file_filter_add_pattern(ff, "*.pmseries");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        gtk_widget_hide(fc);
        stop_play();
        set_busy(1);
        char msg[600];
        if (pm_series_load(&Q.s, p, msg, sizeof msg)) pm_message(GTK_MESSAGE_ERROR, "%s", msg);
        else {
            snprintf(Q.path, sizeof Q.path, "%s", p);
            if (msg[0]) pm_message(GTK_MESSAGE_WARNING, "%s", msg);
        }
        set_busy(0);
        Q.cur = Q.s.n ? 0 : -1;
        refill();
        quality_plot();
        gtk_widget_queue_draw(Q.preview);
        g_free(p);
    }
    gtk_widget_destroy(fc);
}

/* ---------- análisis ---------- */

static int last_i = -1;

static int progress(int i, int n, const char *name, void *d)
{
    if (last_i < 0 && Q.s.ref >= 0) update_row(Q.s.ref);
    if (last_i >= 0) {
        update_row(last_i);
        if (Q.s.f[last_i].thumb && gtk_notebook_get_current_page(GTK_NOTEBOOK(Q.nb)) == 0) {
            Q.cur = last_i;     /* se ve pasar la serie mientras se analiza */
            gtk_widget_queue_draw(Q.preview);
        }
    }
    last_i = i;
    char t[300];
    snprintf(t, sizeof t, _("Analizando %s (%d de %d)"), name, i + 1, n);
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(Q.progress), (double)i / n);
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(Q.progress), t);
    while (gtk_events_pending()) gtk_main_iteration();
    return Q.cancel_flag;
}

static void analyze(int only_pending)
{
    if (Q.busy || !Q.s.n) return;
    stop_play();
    const PmMasters *m = NULL;
    PmCalibParams cp, *pcp = NULL;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(Q.calib))) {
        if (pm_calib_current(&m, &cp)) {
            pm_message(GTK_MESSAGE_INFO, _("Para calibrar al vuelo, cargá bias, dark y/o flat en Calibración → Calibrar imágenes "
                                         "(no hace falta agregar las Light ahí)."));
            pm_calib_window();
            return;
        }
        pcp = &cp;
    }
    set_busy(1);
    last_i = -1;
    char msg[400];
    GTimer *tm = g_timer_new();
    int r = pm_series_analyze(&Q.s, m, pcp, only_pending, progress, NULL, msg, sizeof msg);
    double secs = g_timer_elapsed(tm, NULL);
    g_timer_destroy(tm);
    set_busy(0);
    refill();
    if (Q.cur < 0 && Q.s.n) Q.cur = Q.s.ref;
    show_frame(Q.cur);
    int ok = 0;
    for (int i = 0; i < Q.s.n; i++) ok += Q.s.f[i].state == PM_FR_OK;
    pm_log("series", "cuadros=%d ok=%d referencia=%s calibrada=%d segundos=%.1f %s", Q.s.n, ok,
           Q.s.ref >= 0 ? Q.s.f[Q.s.ref].path : "-", pcp != NULL, secs, msg);
    if (r) pm_message(GTK_MESSAGE_WARNING, "%s", msg);
    else pm_status(1, _("Serie analizada: %d de %d cuadros en %.0f s%s%s"), ok, Q.s.n, secs, msg[0] ? " · " : "", msg);
}

static void on_analyze(GtkButton *b, gpointer d) { analyze(0); }
static void on_analyze_pending(GtkButton *b, gpointer d) { analyze(1); }
static void on_cancel(GtkButton *b, gpointer d) { Q.cancel_flag = 1; }

static void on_auto_exclude(GtkButton *b, gpointer d)
{
    if (!Q.s.n) return;
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Excluir cuadros malos"), GTK_WINDOW(Q.win), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, _("Excluir"), GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    GtkWidget *t = gtk_table_new(4, 2, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(t), 6);
    GtkWidget *tr = gtk_spin_button_new_with_range(0, 1, 0.05);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(tr), 0.6);
    GtkWidget *fw = gtk_spin_button_new_with_range(1, 5, 0.05);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(fw), 1.5);
    GtkWidget *fa = gtk_check_button_new_with_label(_("Los que no se pudieron analizar o alinear"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(fa), TRUE);
    GtkWidget *l1 = gtk_label_new(_("Transparencia menor que")), *l2 = gtk_label_new(_("FWHM mayor que (× la mediana)"));
    gtk_misc_set_alignment(GTK_MISC(l1), 0, 0.5);
    gtk_misc_set_alignment(GTK_MISC(l2), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l1, 0, 1, 0, 1, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), tr, 1, 2, 0, 1, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), l2, 0, 1, 1, 2, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), fw, 1, 2, 1, 2, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), fa, 0, 2, 2, 3, GTK_FILL, 0, 4, 2);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), t, FALSE, FALSE, 0);
    gtk_entry_set_activates_default(GTK_ENTRY(tr), TRUE);
    gtk_entry_set_activates_default(GTK_ENTRY(fw), TRUE);
    gtk_widget_show_all(dlg);
    gtk_widget_grab_focus(gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK));
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        double tmin = gtk_spin_button_get_value(GTK_SPIN_BUTTON(tr)), fmul = gtk_spin_button_get_value(GTK_SPIN_BUTTON(fw));
        int failed = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(fa));
        float *v = g_new(float, Q.s.n);
        int k = 0;
        for (int i = 0; i < Q.s.n; i++) if (Q.s.f[i].state == PM_FR_OK && isfinite(Q.s.f[i].fwhm)) v[k++] = (float)Q.s.f[i].fwhm;
        double med = k ? pm_median_inplace(v, (size_t)k) : NAN;
        g_free(v);
        int nx = 0;
        for (int i = 0; i < Q.s.n; i++) {
            PmFrame *f = &Q.s.f[i];
            if (i == Q.s.ref) continue;
            int bad = (failed && f->state == PM_FR_FAILED) ||
                      (f->state == PM_FR_OK && isfinite(f->transp) && f->transp < tmin) ||
                      (f->state == PM_FR_OK && isfinite(med) && isfinite(f->fwhm) && f->fwhm > fmul * med);
            if (bad && !f->excluded) { f->excluded = 1; nx++; }
        }
        refill();
        quality_plot();
        pm_status(1, _("Se excluyeron %d cuadros más"), nx);
    }
    gtk_widget_destroy(dlg);
}

/* ---------- abrir cuadros completos ---------- */

static void open_frame(int i)
{
    const PmMasters *m = NULL;
    PmCalibParams cp, *pcp = NULL;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(Q.calib)) && pm_calib_current(&m, &cp) == 0) pcp = &cp;
    char msg[1024];
    PmImage *img = pm_series_load_frame(&Q.s, i, m, pcp, msg, sizeof msg);
    if (!img) { pm_message(GTK_MESSAGE_ERROR, "%s: %s", Q.s.f[i].name, msg); return; }
    pm_open_image(img, PM_PRESET_AUTO);
}

static void on_open(GtkButton *b, gpointer d)
{
    int i = selected();
    if (i < 0) { pm_message(GTK_MESSAGE_INFO, _("Elegí un cuadro de la tabla.")); return; }
    open_frame(i);
}

static void on_open_every(GtkButton *b, gpointer d)
{
    int step = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(Q.every));
    int cnt = 0;
    for (int i = 0; i < Q.s.n; i += step) if (!Q.s.f[i].excluded) cnt++;
    if (cnt > 24) {
        pm_message(GTK_MESSAGE_INFO, _("Serían %d ventanas: para no llenar la memoria se abren como máximo 24. "
                                     "Subí el «1 de cada» o usá la película."), cnt);
        return;
    }
    set_busy(1);
    int k = 0;
    for (int i = 0; i < Q.s.n && !Q.cancel_flag; i += step) {
        if (Q.s.f[i].excluded) continue;
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(Q.progress), (double)k++ / cnt);
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(Q.progress), Q.s.f[i].name);
        while (gtk_events_pending()) gtk_main_iteration();
        open_frame(i);
    }
    set_busy(0);
    if (k > 1) pm_mdi_tile(0);
}

static void on_row_activated(GtkTreeView *tv, GtkTreePath *p, GtkTreeViewColumn *c, gpointer d)
{
    int *idx = gtk_tree_path_get_indices(p);
    if (idx) open_frame(idx[0]);
}

static void on_export(GtkButton *b, gpointer d)
{
    if (!Q.s.n) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Exportar la tabla de la serie (CSV)"), GTK_WINDOW(Q.win), GTK_FILE_CHOOSER_ACTION_SAVE,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "serie.csv");
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        FILE *f = fopen(path, "w");
        if (!f) pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), path);
        else {
            fprintf(f, "n,archivo,jd_mitad,filtro,exptime,masa_aire,excluido,estado,estrellas,emparejadas,rms_px,fwhm_px,fondo_adu,"
                       "sigma_fondo,transparencia,giro_grados,a,b,c,d,e,f\n");
            for (int i = 0; i < Q.s.n; i++) {
                PmFrame *r = &Q.s.f[i];
                fprintf(f, "%d,\"%s\",%.6f,%s,%g,%.4f,%d,%s,%d,%d,%.3f,%.3f,%.2f,%.2f,%.4f,%.4f,%.8f,%.8f,%.4f,%.8f,%.8f,%.4f\n", i + 1,
                        r->name, r->jd, r->filter, r->exptime, r->airmass, r->excluded,
                        r->state == PM_FR_OK ? "ok" : r->state == PM_FR_FAILED ? "falla" : "pendiente", r->nstars, r->nmatch,
                        r->rms, r->fwhm, r->bg, r->bg_sigma, r->transp, r->state == PM_FR_OK ? field_rot(r) : NAN, r->xf.a, r->xf.b, r->xf.c, r->xf.d, r->xf.e, r->xf.f);
            }
            fclose(f);
            pm_status(1, _("Tabla de la serie exportada: %s"), path);
        }
        g_free(path);
    }
    gtk_widget_destroy(fc);
}

static void on_export_plot(GtkButton *b, gpointer d)
{
    pm_plot_export_dialog(Q.plot, GTK_WINDOW(Q.win), "serie_calidad.png");
}

static gboolean on_key(GtkWidget *w, GdkEventKey *ev, gpointer d)
{
    if (Q.busy || !Q.s.n) return FALSE;
    int i = Q.cur < 0 ? 0 : Q.cur;
    switch (ev->keyval) {
    case GDK_KEY_space: gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Q.play), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(Q.play))); return TRUE;
    case GDK_KEY_x: case GDK_KEY_Delete:
        if (gtk_widget_has_focus(Q.tv) || ev->keyval == GDK_KEY_x) {
            Q.s.f[i].excluded = !Q.s.f[i].excluded;
            update_row(i);
            refill();
            quality_plot();
            gtk_widget_queue_draw(Q.preview);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static GtkWidget *tbtn(const char *label, const char *tip, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    gtk_widget_set_tooltip_text(b, tip);
    gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
    g_signal_connect(b, "clicked", cb, NULL);
    return b;
}

static void build(void)
{
    Q.cur = -1;
    pm_series_init(&Q.s);
    Q.s.site_lat = A.cfg.site_lat;   /* para la masa de aire si la cabecera no sirve */
    Q.s.site_lon = A.cfg.site_lon;
    Q.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(Q.win), _("Serie de imágenes — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(Q.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(Q.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(Q.win), 900, 720);
    g_signal_connect(Q.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    g_signal_connect(Q.win, "key-press-event", G_CALLBACK(on_key), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(Q.win), vb);

    GtkWidget *tb = gtk_hbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(tb), tbtn(_("Agregar…"), _("Agregar archivos FITS (solo se leen las cabeceras)"), G_CALLBACK(add_files)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), tbtn(_("Quitar"), _("Quitar el cuadro elegido de la serie"), G_CALLBACK(on_remove)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), tbtn(_("Vaciar"), _("Empezar una serie nueva"), G_CALLBACK(on_clear)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), tbtn(_("Abrir serie…"), _("Abrir una lista guardada (.pmseries)"), G_CALLBACK(on_load)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), tbtn(_("Guardar serie…"), _("Guardar la lista de cuadros, la referencia y los excluidos"), G_CALLBACK(on_save)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), gtk_vseparator_new(), FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(tb), tbtn(_("Referencia"), _("Usar el cuadro elegido como referencia del alineado"), G_CALLBACK(on_ref)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), tbtn(_("Analizar"), _("Leer cada cuadro una vez: miniatura, alineado (sin remuestrear), FWHM, fondo y transparencia"),
                                         G_CALLBACK(on_analyze)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), tbtn(_("Analizar nuevos"), _("Solo los cuadros agregados después"), G_CALLBACK(on_analyze_pending)), FALSE, FALSE, 0);
    Q.calib = gtk_check_button_new_with_label(_("Calibrar al vuelo"));
    gtk_widget_set_tooltip_text(Q.calib, _("Aplicar bias, dark, flat y overscan de la ventana de calibración al leer cada cuadro "
                                         "(no se escribe nada a disco)"));
    gtk_box_pack_start(GTK_BOX(tb), Q.calib, FALSE, FALSE, 4);
    gtk_box_pack_end(GTK_BOX(tb), tbtn(_("Exportar CSV…"), _("Tabla de calidad y transformaciones"), G_CALLBACK(on_export)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), tb, FALSE, FALSE, 0);

    Q.store = gtk_list_store_new(F_COLS, G_TYPE_INT, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                 G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                 G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT, G_TYPE_STRING);
    Q.tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(Q.store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(Q.tv), TRUE);
    {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        gtk_tree_view_append_column(GTK_TREE_VIEW(Q.tv), gtk_tree_view_column_new_with_attributes("#", r, "text", F_N, "foreground", F_FG, NULL));
        GtkCellRenderer *t = gtk_cell_renderer_toggle_new();
        g_signal_connect(t, "toggled", G_CALLBACK(on_excl_toggled), NULL);
        gtk_tree_view_append_column(GTK_TREE_VIEW(Q.tv), gtk_tree_view_column_new_with_attributes(_("Excl."), t, "active", F_EXCL, NULL));
    }
    const char *h[] = { _("Archivo"), _("Hora UT"), _("Filtro"), "Exp. (s)", "X", _("Estrellas"), _("rms (px)"), _("Giro"), "FWHM", _("Fondo"), _("Transp."), _("Estado") };
    for (int c = 0; c < 12; c++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (c == 0) g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, NULL);
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(h[c], r, "text", F_NAME + c, "foreground", F_FG, NULL);
        gtk_tree_view_column_set_resizable(col, TRUE);
        if (c == 0) { gtk_tree_view_column_set_expand(col, TRUE); gtk_tree_view_column_set_min_width(col, 120); }
        gtk_tree_view_append_column(GTK_TREE_VIEW(Q.tv), col);
    }
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(Q.tv)), "changed", G_CALLBACK(on_sel), NULL);
    g_signal_connect(Q.tv, "row-activated", G_CALLBACK(on_row_activated), NULL);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), Q.tv);

    GtkWidget *pan = gtk_vpaned_new();
    gtk_paned_pack1(GTK_PANED(pan), sw, TRUE, TRUE);
    gtk_widget_set_size_request(sw, -1, 140);

    Q.nb = gtk_notebook_new();
    GtkWidget *pv = gtk_vbox_new(FALSE, 2);
    Q.preview = gtk_drawing_area_new();
    gtk_widget_set_size_request(Q.preview, 300, 220);
    g_signal_connect(Q.preview, "expose-event", G_CALLBACK(preview_expose), NULL);
    gtk_box_pack_start(GTK_BOX(pv), Q.preview, TRUE, TRUE, 0);
    GtkWidget *ph = gtk_hbox_new(FALSE, 4);
    Q.play = gtk_toggle_button_new_with_label(_("▶ Película"));
    gtk_widget_set_tooltip_text(Q.play, _("Pasar las miniaturas de los cuadros no excluidos (espacio). X excluye el cuadro mostrado"));
    g_signal_connect(Q.play, "toggled", G_CALLBACK(on_play), NULL);
    gtk_box_pack_start(GTK_BOX(ph), Q.play, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ph), gtk_label_new("cuadros/s"), FALSE, FALSE, 0);
    Q.speed = gtk_spin_button_new_with_range(0.5, 30, 0.5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(Q.speed), 5);
    g_signal_connect(Q.speed, "value-changed", G_CALLBACK(on_speed), NULL);
    gtk_box_pack_start(GTK_BOX(ph), Q.speed, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ph), gtk_label_new(_("1 de cada")), FALSE, FALSE, 4);
    Q.every = gtk_spin_button_new_with_range(1, 100, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(Q.every), 1);
    gtk_widget_set_tooltip_text(Q.every, _("Para la película y para abrir cuadros completos"));
    gtk_box_pack_start(GTK_BOX(ph), Q.every, FALSE, FALSE, 0);
    Q.aligned = gtk_check_button_new_with_label(_("Alineada (solo vista)"));
    gtk_widget_set_tooltip_text(Q.aligned, _("Muestra la miniatura llevada a la referencia. Es solo para mirar: "
                                           "la fotometría usa los píxeles originales de cada cuadro"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Q.aligned), TRUE);
    g_signal_connect_swapped(Q.aligned, "toggled", G_CALLBACK(gtk_widget_queue_draw), Q.preview);
    gtk_box_pack_start(GTK_BOX(ph), Q.aligned, FALSE, FALSE, 4);
    gtk_box_pack_end(GTK_BOX(ph), tbtn(_("Abrir 1 de cada N"), _("Abrir en ventanas los cuadros completos (como máximo 24)"), G_CALLBACK(on_open_every)), FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(ph), tbtn(_("Abrir cuadro"), _("Abrir el cuadro elegido en resolución completa (también con doble clic)"), G_CALLBACK(on_open)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pv), ph, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(Q.nb), pv, gtk_label_new(_("Miniaturas")));

    GtkWidget *qv = gtk_vbox_new(FALSE, 2);
    Q.plot = pm_plot_new(600, 240);
    gtk_box_pack_start(GTK_BOX(qv), Q.plot->area, TRUE, TRUE, 0);
    GtkWidget *qh = gtk_hbox_new(FALSE, 4);
    Q.what = gtk_combo_box_new_text();
    const char *opts[] = { _("FWHM (seeing)"), _("Transparencia (nubes)"), _("Fondo del cielo"), _("Masa de aire"), _("Residuo del alineado"), _("Giro del campo") };
    for (int i = 0; i < 6; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(Q.what), opts[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(Q.what), 0);
    g_signal_connect_swapped(Q.what, "changed", G_CALLBACK(quality_plot), NULL);
    gtk_box_pack_start(GTK_BOX(qh), Q.what, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(qh), tbtn(_("Excluir malos…"), _("Excluir por transparencia, por FWHM o por falla de alineado"),
                                         G_CALLBACK(on_auto_exclude)), FALSE, FALSE, 0);
    GtkWidget *ex = gtk_button_new_with_label(_("Exportar gráfico…"));
    g_signal_connect(ex, "clicked", G_CALLBACK(on_export_plot), NULL);
    gtk_box_pack_end(GTK_BOX(qh), ex, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(qv), qh, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(Q.nb), qv, gtk_label_new(_("Calidad en el tiempo")));
    gtk_paned_pack2(GTK_PANED(pan), Q.nb, TRUE, TRUE);
    gtk_box_pack_start(GTK_BOX(vb), pan, TRUE, TRUE, 0);

    Q.busy_box = gtk_hbox_new(FALSE, 4);
    Q.progress = gtk_progress_bar_new();
    Q.cancel = gtk_button_new_with_label(_("Cancelar"));
    g_signal_connect(Q.cancel, "clicked", G_CALLBACK(on_cancel), NULL);
    gtk_box_pack_start(GTK_BOX(Q.busy_box), Q.progress, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(Q.busy_box), Q.cancel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), Q.busy_box, FALSE, FALSE, 0);
    Q.info = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(Q.info), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), Q.info, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
    gtk_widget_hide(Q.busy_box);
    refill();
}

void pm_series_window(void)
{
    if (!Q.win) build();
    gtk_widget_show(Q.win);
    gtk_window_present(GTK_WINDOW(Q.win));
}

/* Para pruebas por línea de comandos: agregar archivos y analizar. */
void pm_series_add_paths(char **paths, int n, int analyze_now)
{
    pm_series_window();
    char msg[400];
    for (int i = 0; i < n; i++) pm_series_add(&Q.s, paths[i], msg, sizeof msg);
    pm_series_sort(&Q.s);
    refill();
    if (analyze_now) analyze(0);
}

/* ---------- la serie compartida (la usa la fotometría diferencial) ---------- */

PmSeries *pm_series_shared(void)
{
    if (!Q.win) build();
    return &Q.s;
}

void pm_series_shared_changed(void)
{
    if (!Q.win) return;
    refill();
    quality_plot();
    gtk_widget_queue_draw(Q.preview);
}

int pm_series_shared_add_dialog(GtkWindow *parent)
{
    if (!Q.win) build();
    return add_files_to(parent);
}

int pm_series_shared_busy(void) { return Q.busy; }
