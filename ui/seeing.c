/* Photometria — tarea "Medir seeing": todas las estrellas útiles de una o
 * varias imágenes, perfil radial promedio y FWHM en segundos de arco.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "../core/load.h"
#include "../core/seeing.h"
#include "i18n.h"

#include <math.h>
#include <string.h>

int pm_show_seeing_marks = 1;

typedef struct {
    PmDoc *doc;
    char   name[256];
    double jd, scale;
    PmSeeingResult r;
} Row;

static PmSeeingParams P;
static int P_init;

static struct {
    GtkWidget *win, *tv, *info, *nb, *marks;
    GtkListStore *store;
    PmPlot *prof, *time;
    GPtrArray *rows;
} S;

enum { R_NAME, R_TIME, R_N, R_FWHM, R_MED, R_BETA, R_ELL, R_IDX, R_COLS };

static void rows_free(void)
{
    if (!S.rows) return;
    for (guint i = 0; i < S.rows->len; i++) {
        Row *r = g_ptr_array_index(S.rows, i);
        pm_seeing_free(&r->r);
        g_free(r);
    }
    g_ptr_array_set_size(S.rows, 0);
}

static void fmt_fwhm(char *o, size_t n, double px, double sc)
{
    if (!isfinite(px)) snprintf(o, n, "—");
    else if (sc > 0) snprintf(o, n, "%.2f″ (%.2f px)", px * sc, px);
    else snprintf(o, n, "%.2f px", px);
}

/* ---------- marcas sobre la imagen ---------- */

static void set_marks(PmDoc *doc, const PmSeeingResult *r)
{
    for (GList *l = A.wins; l; l = l->next) {
        PmWin *w = l->data;
        if (w->doc != doc) continue;
        g_free(w->see_xy);
        w->see_xy = NULL;
        w->see_n = 0;
        if (r && r->nstars) {
            w->see_xy = g_new(float, 3 * r->nstars);
            for (int i = 0; i < r->nstars; i++) {
                w->see_xy[3 * i] = (float)r->stars[i].x;
                w->see_xy[3 * i + 1] = (float)r->stars[i].y;
                w->see_xy[3 * i + 2] = (float)r->stars[i].status;
            }
            w->see_n = r->nstars;
            w->see_r = isfinite(r->fwhm_median) ? 1.5 * r->fwhm_median : 4;
        }
        gtk_widget_queue_draw(w->area);
    }
}

static void on_marks(GtkToggleButton *b, gpointer d)
{
    pm_show_seeing_marks = gtk_toggle_button_get_active(b);
    for (GList *l = A.wins; l; l = l->next) gtk_widget_queue_draw(((PmWin *)l->data)->area);
}

/* ---------- resultados ---------- */

static void show_row(int idx)
{
    if (!S.rows || idx < 0 || idx >= (int)S.rows->len) return;
    Row *row = g_ptr_array_index(S.rows, idx);
    PmSeeingResult *r = &row->r;
    double sc = row->scale, k = sc > 0 ? sc : 1;
    pm_plot_clear(S.prof);
    if (r->np > 0) {
        double *x = g_new(double, r->np);
        for (int i = 0; i < r->np; i++) x[i] = r->pr[i] * k;
        pm_plot_set(S.prof, 0, x, r->pv, r->np, PM_PLOT_POINTS, 0.15, 0.15, 0.15, _("perfil promedio"));
        g_free(x);
        double mx[201], my[201], gy[201];
        for (int i = 0; i <= 200; i++) {
            double rr = r->fit_radius * i / 200.0;
            mx[i] = rr * k;
            my[i] = r->fit.ok ? pm_moffat_eval(&r->fit, rr) : NAN;
            gy[i] = r->gfit.ok ? pm_gauss_eval(&r->gfit, rr) : NAN;
        }
        if (r->fit.ok) pm_plot_set(S.prof, 1, mx, my, 201, PM_PLOT_LINE, 0.85, 0.15, 0.1, "Moffat");
        if (r->gfit.ok) pm_plot_set(S.prof, 2, mx, gy, 201, PM_PLOT_LINE, 0.1, 0.35, 0.9, "Gauss");
    }
    pm_plot_labels(S.prof, sc > 0 ? _("radio (″)") : _("radio (px)"), _("intensidad normalizada"));
    pm_plot_redraw(S.prof);

    char a[64], b[64], c[64], t[1400], extra[96] = "";
    if (r->count[PM_SEE_EXTRA]) snprintf(extra, sizeof extra, _(", %d sobrantes (se usan las más brillantes)"), r->count[PM_SEE_EXTRA]);
    fmt_fwhm(a, sizeof a, r->fwhm_stack, sc);
    fmt_fwhm(b, sizeof b, r->fwhm_median, sc);
    fmt_fwhm(c, sizeof c, r->fwhm_gauss_stack, sc);
    const char *src = NULL;
    pm_arcsec_per_px(row->doc && g_list_find(A.docs, row->doc) ? row->doc->img : NULL, &src);
    char sd[64] = "—", be[48];
    if (isfinite(r->fwhm_sd)) {
        if (sc > 0) snprintf(sd, sizeof sd, "%.2f″ (%.2f px)", r->fwhm_sd * sc, r->fwhm_sd);
        else snprintf(sd, sizeof sd, "%.2f px", r->fwhm_sd);
    }
    if (r->beta_stack >= 29.9) snprintf(be, sizeof be, _("β > 30 (perfil gaussiano)"));
    else snprintf(be, sizeof be, "β = %.2f", r->beta_stack);
    int n = snprintf(t, sizeof t,
        _("%s\n"
        "FWHM del perfil promedio (Moffat): %s · %s · Gauss: %s\n"
        "Estrellas: mediana %s, σ %s, %d usadas de %d detectadas\n"
        "Descartadas: %d saturadas, %d con SNR baja, %d con vecinas cerca, %d alargadas, %d en el borde, %d ajuste malo, %d atípicas%s\n"
        "Elipticidad mediana %.2f · radio del perfil %.1f px"),
        row->name, a, be, c, b, sd,
        r->n_used, r->n_detected, r->count[PM_SEE_SATURATED], r->count[PM_SEE_LOWSNR], r->count[PM_SEE_CROWDED],
        r->count[PM_SEE_ELONGATED], r->count[PM_SEE_EDGE], r->count[PM_SEE_BADFIT], r->count[PM_SEE_OUTLIER],
        extra, r->ellip_median, r->fit_radius);
    if (sc > 0) n += snprintf(t + n, sizeof t - (size_t)n, _("\nEscala %.4f ″/px (%s)"), sc, src ? src : "?");
    else n += snprintf(t + n, sizeof t - (size_t)n, _("\nSin escala: el FWHM queda en píxeles. Configurala en Analizar → Telescopio, cámara y escala."));
    if (isfinite(r->fwhm_stack) && r->fwhm_stack < 2)
        n += snprintf(t + n, sizeof t - (size_t)n, _("\nAtención: FWHM menor que 2 px (submuestreo): el valor tiende a quedar sobrestimado."));
    if (sc > 0 && A.cfg.aperture_mm > 0 && isfinite(r->fwhm_stack)) {
        double diff = 1.028 * 550e-9 / (A.cfg.aperture_mm * 1e-3) * 206264.806;
        double meas = r->fwhm_stack * sc;
        n += snprintf(t + n, sizeof t - (size_t)n, _("\nDifracción a 550 nm con %.0f mm: FWHM %.2f″"), A.cfg.aperture_mm, diff);
        if (meas > diff) snprintf(t + n, sizeof t - (size_t)n, _(" · descontada en cuadratura (aprox.): seeing ≈ %.2f″"), sqrt(meas * meas - diff * diff));
    }
    gtk_label_set_text(GTK_LABEL(S.info), t);
    if (row->doc && g_list_find(A.docs, row->doc)) set_marks(row->doc, r);
}

static void on_sel(GtkTreeSelection *sel, gpointer d)
{
    GtkTreeIter it;
    GtkTreeModel *m;
    if (!gtk_tree_selection_get_selected(sel, &m, &it)) return;
    int idx;
    gtk_tree_model_get(m, &it, R_IDX, &idx, -1);
    show_row(idx);
}

static void time_plot(void)
{
    int n = 0;
    double *x = g_new(double, S.rows->len + 1), *y = g_new(double, S.rows->len + 1);
    double jd0 = NAN;
    int arcs = 1;
    for (guint i = 0; i < S.rows->len; i++) if (((Row *)g_ptr_array_index(S.rows, i))->scale <= 0) arcs = 0;
    for (guint i = 0; i < S.rows->len; i++) {
        Row *r = g_ptr_array_index(S.rows, i);
        if (!isfinite(r->r.fwhm_stack)) continue;
        double t = isfinite(r->jd) ? r->jd : NAN;
        if (isfinite(t) && !isfinite(jd0)) jd0 = floor(t - 0.5) + 0.5;   /* 0 h UT del día */
        x[n] = isfinite(t) ? (t - jd0) * 24 : i;
        y[n] = r->r.fwhm_stack * (arcs ? r->scale : 1);
        n++;
    }
    pm_plot_clear(S.time);
    pm_plot_set(S.time, 0, x, y, n, PM_PLOT_LINE, 0.1, 0.3, 0.7, NULL);
    pm_plot_set(S.time, 1, x, y, n, PM_PLOT_POINTS, 0.8, 0.1, 0.1, NULL);
    S.time->ymin = 0;    /* desde cero, para no exagerar variaciones chicas */
    pm_plot_labels(S.time, isfinite(jd0) ? _("hora UT (h)") : "imagen", arcs ? "FWHM (″)" : _("FWHM (px)"));
    pm_plot_redraw(S.time);
    g_free(x);
    g_free(y);
}

static void on_export(GtkButton *b, gpointer d)
{
    if (!S.rows || !S.rows->len) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Exportar seeing (CSV)"), GTK_WINDOW(S.win), GTK_FILE_CHOOSER_ACTION_SAVE,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "seeing.csv");
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        FILE *f = fopen(path, "w");
        if (!f) pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), path);
        else {
            fprintf(f, "archivo,jd_mitad,escala_arcsec_px,n_usadas,n_detectadas,fwhm_prom_px,fwhm_prom_arcsec,beta,"
                       "fwhm_gauss_px,fwhm_mediana_px,fwhm_sd_px,elipticidad\n");
            for (guint i = 0; i < S.rows->len; i++) {
                Row *r = g_ptr_array_index(S.rows, i);
                fprintf(f, "\"%s\",%.6f,%.5f,%d,%d,%.4f,%.4f,%.3f,%.4f,%.4f,%.4f,%.3f\n", r->name, r->jd, r->scale,
                        r->r.n_used, r->r.n_detected, r->r.fwhm_stack, r->scale > 0 ? r->r.fwhm_stack * r->scale : NAN,
                        r->r.beta_stack, r->r.fwhm_gauss_stack, r->r.fwhm_median, r->r.fwhm_sd, r->r.ellip_median);
            }
            fclose(f);
            pm_status(1, _("Seeing exportado: %s"), path);
        }
        g_free(path);
    }
    gtk_widget_destroy(fc);
}

static void build(void)
{
    S.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(S.win), _("Seeing — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(S.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(S.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(S.win), 720, 640);
    g_signal_connect(S.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(S.win), vb);

    S.store = gtk_list_store_new(R_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                 G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    S.tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(S.store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(S.tv), TRUE);
    const char *h[] = { _("Imagen"), _("Hora UT"), _("Estrellas"), _("FWHM promedio"), _("Mediana ± σ"), "β", _("Elipt.") };
    for (int c = 0; c < 7; c++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (c == 0) g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, NULL);
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(h[c], r, "text", c, NULL);
        gtk_tree_view_column_set_resizable(col, TRUE);
        if (c == 0) gtk_tree_view_column_set_expand(col, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(S.tv), col);
    }
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(S.tv)), "changed", G_CALLBACK(on_sel), NULL);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), S.tv);
    gtk_widget_set_size_request(sw, -1, 120);
    gtk_box_pack_start(GTK_BOX(vb), sw, FALSE, TRUE, 0);

    S.nb = gtk_notebook_new();
    S.prof = pm_plot_new(600, 280);
    S.time = pm_plot_new(600, 280);
    gtk_notebook_append_page(GTK_NOTEBOOK(S.nb), S.prof->area, gtk_label_new(_("Perfil promedio")));
    gtk_notebook_append_page(GTK_NOTEBOOK(S.nb), S.time->area, gtk_label_new(_("FWHM en el tiempo")));
    gtk_box_pack_start(GTK_BOX(vb), S.nb, TRUE, TRUE, 0);

    S.info = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(S.info), 0, 0.5);
    gtk_label_set_line_wrap(GTK_LABEL(S.info), TRUE);
    {
        PangoFontDescription *fd = pango_font_description_from_string("Monospace 8");
        gtk_widget_modify_font(S.info, fd);
        pango_font_description_free(fd);
    }
    gtk_box_pack_start(GTK_BOX(vb), S.info, FALSE, FALSE, 0);

    GtkWidget *bb = gtk_hbox_new(FALSE, 4);
    S.marks = gtk_check_button_new_with_label(_("Marcar las estrellas en la imagen (verde: usadas; rojo: descartadas)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S.marks), pm_show_seeing_marks);
    g_signal_connect(S.marks, "toggled", G_CALLBACK(on_marks), NULL);
    GtkWidget *ex = gtk_button_new_with_label(_("Exportar CSV…"));
    g_signal_connect(ex, "clicked", G_CALLBACK(on_export), NULL);
    GtkWidget *again = gtk_button_new_with_label(_("Medir de nuevo…"));
    g_signal_connect_swapped(again, "clicked", G_CALLBACK(pm_seeing_dialog), NULL);
    gtk_box_pack_start(GTK_BOX(bb), S.marks, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), ex, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), again, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
    S.rows = g_ptr_array_new();
}

static void run(GList *docs)
{
    if (!S.win) build();
    rows_free();
    gtk_list_store_clear(S.store);
    int k = 0;
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(A.window->window, cur);
    gdk_cursor_unref(cur);
    for (GList *l = docs; l; l = l->next, k++) {
        PmDoc *d = l->data;
        PmImage *img = d->img;
        pm_status(1, _("Midiendo el seeing en %s (%d de %d)…"), pm_image_name(img), k + 1, g_list_length(docs));
        while (gtk_events_pending()) gtk_main_iteration();
        PmPhotParams pp;
        pm_phot_params_for(img, &pp);
        PmSeeingParams p = P;
        p.gain = pp.gain;
        p.rdnoise = pp.rdnoise;
        Row *row = g_new0(Row, 1);
        row->doc = d;
        snprintf(row->name, sizeof row->name, "%s", pm_image_name(img));
        row->jd = pm_header_jd_mid(img->hdr, 0);
        row->scale = pm_arcsec_per_px(img, NULL);
        char msg[400];
        int ok = pm_seeing_measure(img, img->nchan == 3 ? 1 : 0, &p, &row->r, msg, sizeof msg) == 0;
        g_ptr_array_add(S.rows, row);
        char tm[32] = "—", ns[32], fw[64], md[420], be[16] = "—", el[16] = "—";
        char date[40];
        if (pm_header_get_str(img->hdr, "DATE-OBS", date, sizeof date)) {
            const char *T = strchr(date, 'T');
            snprintf(tm, sizeof tm, "%.8s", T ? T + 1 : date);
        }
        snprintf(ns, sizeof ns, "%d / %d", row->r.n_used, row->r.n_detected);
        fmt_fwhm(fw, sizeof fw, ok ? row->r.fwhm_stack : NAN, row->scale);
        if (ok) {
            double s = row->scale > 0 ? row->scale : 1;
            snprintf(md, sizeof md, "%.2f ± %.2f%s", row->r.fwhm_median * s, row->r.fwhm_sd * s, row->scale > 0 ? "″" : " px");
            snprintf(be, sizeof be, row->r.beta_stack >= 29.9 ? "> 30" : "%.2f", row->r.beta_stack);
            snprintf(el, sizeof el, "%.2f", row->r.ellip_median);
        } else snprintf(md, sizeof md, "%s", msg);
        GtkTreeIter it;
        gtk_list_store_append(S.store, &it);
        gtk_list_store_set(S.store, &it, R_NAME, row->name, R_TIME, tm, R_N, ns, R_FWHM, fw, R_MED, md, R_BETA, be,
                           R_ELL, el, R_IDX, (int)S.rows->len - 1, -1);
        pm_log("seeing", "file=%s usadas=%d detectadas=%d fwhm_px=%.3f fwhm_arcsec=%.3f beta=%.2f mediana_px=%.3f sd_px=%.3f escala=%.4f "
               "snr_min=%.0f sat=%.0f", img->path ? img->path : "-", row->r.n_used, row->r.n_detected, row->r.fwhm_stack,
               row->scale > 0 ? row->r.fwhm_stack * row->scale : NAN, row->r.beta_stack, row->r.fwhm_median, row->r.fwhm_sd,
               row->scale, P.min_snr, P.saturation);
        if (!ok) pm_status(1, "%s: %s", pm_image_name(img), msg);
    }
    gdk_window_set_cursor(A.window->window, NULL);
    time_plot();
    if (S.rows->len > 1) gtk_notebook_set_current_page(GTK_NOTEBOOK(S.nb), 1);
    GtkTreePath *p0 = gtk_tree_path_new_first();
    gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(S.tv)), p0);
    gtk_tree_path_free(p0);
    if (S.rows->len == 1) show_row(0);
    gtk_widget_show(S.win);
    gtk_window_present(GTK_WINDOW(S.win));
    if (S.rows->len) {
        Row *r = g_ptr_array_index(S.rows, 0);
        char fw[64];
        fmt_fwhm(fw, sizeof fw, r->r.fwhm_stack, r->scale);
        pm_status(1, _("Seeing de %s: FWHM %s con %d estrellas"), r->name, fw, r->r.n_used);
    }
}

static void open_camera(GtkButton *b, GtkWidget *lab)
{
    pm_config_dialog();
    const char *src = NULL;
    double sc = pm_arcsec_per_px(A.active ? A.active->doc->img : NULL, &src);
    char t[200];
    if (sc > 0) snprintf(t, sizeof t, _("Escala: %.4f ″/px (%s)"), sc, src);
    else snprintf(t, sizeof t, _("Sin escala: el resultado quedará en píxeles"));
    gtk_label_set_text(GTK_LABEL(lab), t);
}

static GtkWidget *row_spin(GtkWidget *t, int row, const char *label, double lo, double hi, double step, int dig,
                           double val, const char *unit, const char *tip)
{
    GtkWidget *l = gtk_label_new(label);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), (guint)dig);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    gtk_entry_set_activates_default(GTK_ENTRY(s), TRUE);
    gtk_widget_set_tooltip_text(s, tip);
    GtkWidget *u = gtk_label_new(unit);
    gtk_misc_set_alignment(GTK_MISC(u), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, (guint)row, (guint)row + 1, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), s, 1, 2, (guint)row, (guint)row + 1, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), u, 2, 3, (guint)row, (guint)row + 1, GTK_FILL, 0, 4, 2);
    return s;
}

void pm_seeing_dialog(void)
{
    if (!A.docs) { pm_message(GTK_MESSAGE_INFO, _("Abrí primero una o más imágenes (mejor ya calibradas).")); return; }
    if (!P_init) {
        pm_seeing_defaults(&P);
        if (A.cfg.saturation > 0) P.saturation = A.cfg.saturation * 0.65;
        P_init = 1;
    }
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Medir seeing"), GTK_WINDOW(A.window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, _("Medir"), GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    gtk_container_set_border_width(GTK_CONTAINER(dlg), 6);
    GtkWidget *vb = GTK_DIALOG(dlg)->vbox;
    GtkWidget *intro = gtk_label_new(_("Se usan todas las estrellas que pasan los filtros: se promedian sus perfiles "
                                     "radiales normalizados y se ajusta una Moffat al perfil promedio."));
    gtk_label_set_line_wrap(GTK_LABEL(intro), TRUE);
    gtk_misc_set_alignment(GTK_MISC(intro), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), intro, FALSE, FALSE, 4);

    GtkWidget *t = gtk_table_new(6, 3, FALSE);
    GtkWidget *snr = row_spin(t, 0, _("SNR mínima"), 5, 10000, 5, 0, P.min_snr, "", _("Solo estrellas con buena señal"));
    GtkWidget *sat = row_spin(t, 1, _("Pico máximo"), 100, 1e9, 1000, 0, P.saturation, "ADU",
                              _("Se descartan las estrellas con un píxel por encima (no lineales o saturadas). En cámaras de 16 bits, unos 42 000"));
    GtkWidget *ell = row_spin(t, 2, _("Elipticidad máxima"), 0.02, 0.9, 0.01, 2, P.max_ellip, "",
                              _("Descarta dobles, galaxias y estrellas movidas (1 − b/a)"));
    GtkWidget *sep = row_spin(t, 3, _("Separación mínima"), 0, 500, 1, 1, P.min_sep, "px", _("Distancia a la estrella vecina más cercana. 0 = 4 FWHM"));
    GtkWidget *rad = row_spin(t, 4, _("Radio del perfil"), 0, 300, 0.5, 1, P.fit_radius, "px", "0 = 3 FWHM");
    GtkWidget *mx = row_spin(t, 5, _("Máximo de estrellas"), 3, 5000, 10, 0, P.max_stars, "", _("Las más brillantes que pasan los filtros"));
    gtk_box_pack_start(GTK_BOX(vb), t, FALSE, FALSE, 4);

    GtkWidget *r1 = gtk_radio_button_new_with_label(NULL, _("Imagen activa"));
    GtkWidget *r2 = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(r1), _("Todas las imágenes Light abiertas (seeing a lo largo de la noche)"));
    gtk_box_pack_start(GTK_BOX(vb), r1, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), r2, FALSE, FALSE, 0);
    if (!A.active) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(r2), TRUE);

    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    const char *src = NULL;
    double sc = pm_arcsec_per_px(A.active ? A.active->doc->img : NULL, &src);
    char st[200];
    if (sc > 0) snprintf(st, sizeof st, _("Escala: %.4f ″/px (%s)"), sc, src);
    else snprintf(st, sizeof st, _("Sin escala: el resultado quedará en píxeles"));
    GtkWidget *sl = gtk_label_new(st);
    gtk_misc_set_alignment(GTK_MISC(sl), 0, 0.5);
    GtkWidget *cb = gtk_button_new_with_label(_("Telescopio, cámara y escala…"));
    g_signal_connect(cb, "clicked", G_CALLBACK(open_camera), sl);
    gtk_box_pack_start(GTK_BOX(hb), sl, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(hb), cb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 6);
    gtk_widget_show_all(dlg);
    gtk_widget_grab_focus(gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK));
    int resp = gtk_dialog_run(GTK_DIALOG(dlg));
    if (resp == GTK_RESPONSE_OK) {
        P.min_snr = gtk_spin_button_get_value(GTK_SPIN_BUTTON(snr));
        P.saturation = gtk_spin_button_get_value(GTK_SPIN_BUTTON(sat));
        P.max_ellip = gtk_spin_button_get_value(GTK_SPIN_BUTTON(ell));
        P.min_sep = gtk_spin_button_get_value(GTK_SPIN_BUTTON(sep));
        P.fit_radius = gtk_spin_button_get_value(GTK_SPIN_BUTTON(rad));
        P.max_stars = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(mx));
    }
    int all = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(r2));
    gtk_widget_destroy(dlg);
    if (resp != GTK_RESPONSE_OK) return;
    GList *docs = NULL;
    if (!all && A.active) docs = g_list_append(docs, A.active->doc);
    else
        for (GList *l = A.docs; l; l = l->next)
            if (!strcmp(((PmDoc *)l->data)->kind, "Light")) docs = g_list_append(docs, l->data);
    if (!docs) { pm_message(GTK_MESSAGE_INFO, _("No hay imágenes Light abiertas.")); return; }
    run(docs);
    g_list_free(docs);
}
