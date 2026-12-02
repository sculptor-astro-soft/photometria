/* Photometria — ventana "Curva de crecimiento": fracción del flujo encerrada
 * en función del radio de apertura, pérdida y corrección de apertura, y el
 * radio que maximiza la SNR.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "../core/growth.h"
#include "../core/load.h"
#include "../core/seeing.h"
#include "i18n.h"

#include <math.h>
#include <string.h>

static struct {
    GtkWidget *win, *tv, *info, *snr, *nb;
    GtkListStore *store;
    PmPlot *pf, *ps;
    PmGrowth g;
    int have;
    double scale;
    char name[256], path[4096];
    const PmImage *img;     /* solo para comparar, no se usa */
} G;

enum { C_LABEL, C_PX, C_AS, C_FRAC, C_LOSS, C_CORR, C_R, C_COLS };

double pm_growth_correction(const PmImage *img, double r)
{
    if (!G.have || !img) return NAN;
    if (img->path ? strcmp(img->path, G.path) : img != G.img) return NAN;
    double f = pm_growth_frac(&G.g, r);
    return f > 0 ? 2.5 * log10(f) : NAN;
}

static void add_row(const char *label, double r)
{
    double f = pm_growth_frac(&G.g, r);
    char px[32], as[32] = "—", fr[32] = "—", lo[32] = "—", co[32] = "—";
    snprintf(px, sizeof px, "%.2f", r);
    if (G.scale > 0) snprintf(as, sizeof as, "%.2f″", r * G.scale);
    if (isfinite(f)) {
        snprintf(fr, sizeof fr, "%.4f", f);
        snprintf(lo, sizeof lo, "%.2f %%", 100 * (1 - f));
        snprintf(co, sizeof co, "%+.4f", 2.5 * log10(f));
    }
    GtkTreeIter it;
    gtk_list_store_append(G.store, &it);
    gtk_list_store_set(G.store, &it, C_LABEL, label, C_PX, px, C_AS, as, C_FRAC, fr, C_LOSS, lo, C_CORR, co, C_R, r, -1);
}

static void show(void)
{
    PmGrowth *g = &G.g;
    double k = G.scale > 0 ? G.scale : 1;
    const char *xl = G.scale > 0 ? _("radio de apertura (″)") : _("radio de apertura (px)");
    /* Fracción: las curvas de cada estrella en gris (cortadas con NaN), la mediana en rojo. */
    int nc = g->ncurves, nn = nc * (g->nr + 2) + 1;
    double *x = g_new(double, nn), *y = g_new(double, nn);
    int n = 0;
    for (int i = 0; i < nc; i++) {
        x[n] = 0; y[n++] = 0;
        for (int j = 0; j < g->nr; j++) { x[n] = g->r[j] * k; y[n++] = g->curves[(size_t)i * g->nr + j]; }
        x[n] = NAN; y[n++] = NAN;
    }
    double mx[PM_GROWTH_NR + 1], my[PM_GROWTH_NR + 1], hi[PM_GROWTH_NR + 1], lo[PM_GROWTH_NR + 1];
    mx[0] = my[0] = hi[0] = lo[0] = 0;
    for (int j = 0; j < g->nr; j++) {
        mx[j + 1] = g->r[j] * k;
        my[j + 1] = g->frac[j];
        hi[j + 1] = g->frac[j] + g->frac_sd[j];
        lo[j + 1] = g->frac[j] - g->frac_sd[j];
    }
    pm_plot_clear(G.pf);
    pm_plot_set(G.pf, 0, x, y, n, PM_PLOT_LINE, 0.72, 0.72, 0.72, "estrellas");
    pm_plot_set(G.pf, 1, mx, hi, g->nr + 1, PM_PLOT_LINE, 0.95, 0.6, 0.5, _("mediana ± σ"));
    pm_plot_set(G.pf, 2, mx, lo, g->nr + 1, PM_PLOT_LINE, 0.95, 0.6, 0.5, NULL);
    pm_plot_set(G.pf, 3, mx, my, g->nr + 1, PM_PLOT_LINE, 0.85, 0.1, 0.05, "mediana");
    G.pf->ymin = 0;
    G.pf->ymax = 1.25;   /* lugar para la leyenda */
    G.pf->cursor_x = A.phot.r_ap * k;
    pm_plot_labels(G.pf, xl, _("fracción del flujo encerrada"));
    pm_plot_redraw(G.pf);
    g_free(x);
    g_free(y);

    double sx[PM_GROWTH_NR], st[PM_GROWTH_NR], sf[PM_GROWTH_NR];
    for (int j = 0; j < g->nr; j++) { sx[j] = g->r[j] * k; st[j] = g->snr_typ[j]; sf[j] = g->snr_faint[j]; }
    pm_plot_clear(G.ps);
    pm_plot_set(G.ps, 0, sx, st, g->nr, PM_PLOT_LINE, 0.1, 0.3, 0.8, _("estrella típica"));
    pm_plot_set(G.ps, 1, sx, sf, g->nr, PM_PLOT_LINE, 0.9, 0.45, 0.05, _("10 veces más débil"));
    G.ps->ymin = 0;
    G.ps->ymax = 1.25;
    G.ps->cursor_x = A.phot.r_ap * k;
    pm_plot_labels(G.ps, xl, _("SNR relativa al máximo"));
    pm_plot_redraw(G.ps);

    gtk_list_store_clear(G.store);
    static const double mult[] = { 1, 1.5, 2, 2.5, 3, 4 };
    char l[64];
    for (size_t i = 0; i < sizeof mult / sizeof mult[0]; i++) {
        snprintf(l, sizeof l, "%.1f FWHM", mult[i]);
        add_row(l, mult[i] * g->fwhm);
    }
    if (isfinite(g->r_opt_faint)) add_row(_("SNR máxima (débiles)"), g->r_opt_faint);
    if (isfinite(g->r_opt_typ)) add_row(_("SNR máxima (típicas)"), g->r_opt_typ);
    add_row(_("apertura actual"), A.phot.r_ap);

    char fw[64], t[1200];
    if (G.scale > 0) snprintf(fw, sizeof fw, "%.2f″ (%.2f px)", g->fwhm * G.scale, g->fwhm);
    else snprintf(fw, sizeof fw, "%.2f px", g->fwhm);
    snprintf(t, sizeof t,
        _("%s · FWHM %s · %d estrellas aisladas\n"
        "Referencia (flujo «total»): apertura de %.1f px = 5 FWHM, fondo en el anillo %.1f–%.1f px.\n"
        "Corrección de apertura: m_total = m_apertura + Δm (Δm negativo: la apertura pierde luz).\n"
        "Si todas las imágenes de una serie tienen el mismo seeing, en la fotometría diferencial la pérdida se cancela; "
        "si el seeing cambia, conviene un radio fijo en FWHM o aplicar Δm cuadro a cuadro."),
        G.name, fw, g->n_stars, g->r_ref, g->sky_in, g->sky_out);
    gtk_label_set_text(GTK_LABEL(G.info), t);
}

static void use_radius(GtkButton *b, gpointer d)
{
    GtkTreeIter it;
    GtkTreeModel *m;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(G.tv)), &m, &it)) {
        pm_message(GTK_MESSAGE_INFO, _("Elegí un radio de la tabla."));
        return;
    }
    double r;
    gtk_tree_model_get(m, &it, C_R, &r, -1);
    double din = A.phot.r_in - A.phot.r_ap, dout = A.phot.r_out - A.phot.r_in;
    A.phot.r_ap = round(r * 10) / 10;
    if (A.phot.r_in < A.phot.r_ap + 0.5) {
        A.phot.r_in = A.phot.r_ap + fmax(din, 2);
        A.phot.r_out = A.phot.r_in + fmax(dout, 3);
    }
    pm_mirilla_params_changed();
    for (GList *l = A.wins; l; l = l->next) gtk_widget_queue_draw(((PmWin *)l->data)->area);
    pm_mirilla_update(A.active);
    if (G.have) show();
    pm_status(1, _("Apertura de la mirilla: %.1f px"), A.phot.r_ap);
}

static void on_export(GtkButton *b, gpointer d)
{
    if (!G.have) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Exportar curva de crecimiento (CSV)"), GTK_WINDOW(G.win), GTK_FILE_CHOOSER_ACTION_SAVE,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "crecimiento.csv");
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        FILE *f = fopen(path, "w");
        if (!f) pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), path);
        else {
            fprintf(f, "# %s fwhm_px=%.4f estrellas=%d escala=%.5f\nradio_px,radio_fwhm,fraccion,sigma,correccion_mag,snr_tipica,snr_debil\n",
                    G.name, G.g.fwhm, G.g.n_stars, G.scale);
            for (int j = 0; j < G.g.nr; j++)
                fprintf(f, "%.4f,%.3f,%.5f,%.5f,%.5f,%.4f,%.4f\n", G.g.r[j], G.g.r[j] / G.g.fwhm, G.g.frac[j], G.g.frac_sd[j],
                        G.g.frac[j] > 0 ? 2.5 * log10(G.g.frac[j]) : NAN, G.g.snr_typ[j], G.g.snr_faint[j]);
            fclose(f);
            pm_status(1, _("Curva de crecimiento exportada: %s"), path);
        }
        g_free(path);
    }
    gtk_widget_destroy(fc);
}

static void compute(GtkButton *b, gpointer d)
{
    if (!A.active) { pm_message(GTK_MESSAGE_INFO, _("Abrí una imagen (mejor calibrada).")); return; }
    PmImage *img = A.active->doc->img;
    PmSeeingParams sp;
    pm_seeing_defaults(&sp);
    sp.min_snr = gtk_spin_button_get_value(GTK_SPIN_BUTTON(G.snr));
    if (A.cfg.saturation > 0) sp.saturation = A.cfg.saturation * 0.65;
    PmPhotParams pp;
    pm_phot_params_for(img, &pp);
    PmGrowth g;
    char msg[400];
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(A.window->window, cur);
    gdk_cursor_unref(cur);
    while (gtk_events_pending()) gtk_main_iteration();
    int r = pm_growth_measure(img, img->nchan == 3 ? 1 : 0, &sp, pp.gain, pp.rdnoise, &g, msg, sizeof msg);
    gdk_window_set_cursor(A.window->window, NULL);
    if (r) { pm_message(GTK_MESSAGE_WARNING, "%s: %s", pm_image_name(img), msg); return; }
    pm_growth_free(&G.g);
    G.g = g;
    G.have = 1;
    G.img = img;
    snprintf(G.path, sizeof G.path, "%s", img->path ? img->path : "");
    snprintf(G.name, sizeof G.name, "%s", pm_image_name(img));
    G.scale = pm_arcsec_per_px(img, NULL);
    show();
    pm_log("growth", "file=%s fwhm_px=%.3f estrellas=%d f1=%.4f f2=%.4f f3=%.4f r_opt_debil=%.2f r_opt_tipica=%.2f",
           img->path ? img->path : "-", g.fwhm, g.n_stars, pm_growth_frac(&g, g.fwhm), pm_growth_frac(&g, 2 * g.fwhm),
           pm_growth_frac(&g, 3 * g.fwhm), g.r_opt_faint, g.r_opt_typ);
    pm_status(1, _("Curva de crecimiento de %s: a 2 FWHM se pierde %.1f %%"), G.name, 100 * (1 - pm_growth_frac(&g, 2 * g.fwhm)));
    pm_mirilla_update(A.active);
}

static void build(void)
{
    G.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(G.win), _("Curva de crecimiento — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(G.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(G.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(G.win), 700, 660);
    g_signal_connect(G.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(G.win), vb);

    GtkWidget *hb = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("SNR mínima")), FALSE, FALSE, 0);
    G.snr = gtk_spin_button_new_with_range(5, 10000, 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(G.snr), 50);
    gtk_widget_set_tooltip_text(G.snr, _("Estrellas usadas: aisladas, no saturadas, redondas y con esta SNR (los mismos filtros que el seeing)"));
    gtk_box_pack_start(GTK_BOX(hb), G.snr, FALSE, FALSE, 0);
    GtkWidget *go = gtk_button_new_with_label(_("Calcular en la imagen activa"));
    g_signal_connect(go, "clicked", G_CALLBACK(compute), NULL);
    gtk_box_pack_start(GTK_BOX(hb), go, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);

    G.nb = gtk_notebook_new();
    G.pf = pm_plot_new(600, 260);
    G.ps = pm_plot_new(600, 260);
    gtk_notebook_append_page(GTK_NOTEBOOK(G.nb), G.pf->area, gtk_label_new(_("Flujo encerrado")));
    gtk_notebook_append_page(GTK_NOTEBOOK(G.nb), G.ps->area, gtk_label_new(_("SNR según el radio")));
    gtk_box_pack_start(GTK_BOX(vb), G.nb, TRUE, TRUE, 0);

    G.store = gtk_list_store_new(C_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                 G_TYPE_STRING, G_TYPE_DOUBLE);
    G.tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(G.store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(G.tv), TRUE);
    const char *h[] = { _("Apertura"), _("Radio (px)"), _("Radio (″)"), _("Fracción"), _("Pérdida"), _("Corrección Δm") };
    for (int c = 0; c < 6; c++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (c) g_object_set(r, "xalign", 1.0, NULL);
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(h[c], r, "text", c, NULL);
        gtk_tree_view_column_set_resizable(col, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(G.tv), col);
    }
    g_signal_connect_swapped(G.tv, "row-activated", G_CALLBACK(use_radius), NULL);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), G.tv);
    gtk_widget_set_size_request(sw, -1, 190);
    gtk_box_pack_start(GTK_BOX(vb), sw, FALSE, TRUE, 0);

    G.info = gtk_label_new(_("Calculá la curva sobre una imagen con estrellas aisladas."));
    gtk_misc_set_alignment(GTK_MISC(G.info), 0, 0.5);
    gtk_label_set_line_wrap(GTK_LABEL(G.info), TRUE);
    gtk_box_pack_start(GTK_BOX(vb), G.info, FALSE, FALSE, 0);

    GtkWidget *bb = gtk_hbox_new(FALSE, 4);
    GtkWidget *use = gtk_button_new_with_label(_("Usar el radio elegido en la mirilla"));
    gtk_widget_set_tooltip_text(use, _("También con doble clic en la fila"));
    g_signal_connect(use, "clicked", G_CALLBACK(use_radius), NULL);
    GtkWidget *ex = gtk_button_new_with_label(_("Exportar CSV…"));
    g_signal_connect(ex, "clicked", G_CALLBACK(on_export), NULL);
    gtk_box_pack_start(GTK_BOX(bb), use, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), ex, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
}

void pm_growth_window(void)
{
    if (!A.active) { pm_message(GTK_MESSAGE_INFO, _("Abrí primero una imagen con estrellas (mejor calibrada).")); return; }
    if (!G.win) build();
    gtk_widget_show(G.win);
    gtk_window_present(GTK_WINDOW(G.win));
    compute(NULL, NULL);
}
