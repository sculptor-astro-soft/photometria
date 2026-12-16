/* Photometria — Analizar → Resolver placa (WCS): agrega el WCS a la imagen
 * con la reducción de placa de Astrographia.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/airmass.h"
#include "../core/load.h"
#include "../core/platesolve.h"
#include "i18n.h"

#include <math.h>
#include <string.h>
#include "../core/sas_compat.h"

static struct {
    GtkWidget *dlg, *ra, *dec, *scale, *point, *order, *cat, *csvbtn, *mb, *mf, *info;
    PmSolveParams p;
    int loaded;
} S;

static char *conf(void) { return g_build_filename(g_get_user_config_dir(), "photometria", "astrometria.conf", NULL); }

static void load_conf(void)
{
    pm_solve_defaults(&S.p);
    char *path = conf();
    GKeyFile *k = g_key_file_new();
    if (g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL)) {
        GError *e = NULL;
        int v = g_key_file_get_integer(k, "catalogo", "fuente", &e);
        if (!e) S.p.catalog = v; else { g_error_free(e); e = NULL; }
        char *s;
        if ((s = g_key_file_get_string(k, "catalogo", "vizier", NULL))) { snprintf(S.p.vizier, sizeof S.p.vizier, "%s", s); g_free(s); }
        if ((s = g_key_file_get_string(k, "catalogo", "paquetes", NULL))) { snprintf(S.p.uast_dir, sizeof S.p.uast_dir, "%s", s); g_free(s); }
        if ((s = g_key_file_get_string(k, "catalogo", "csv", NULL))) { snprintf(S.p.csv, sizeof S.p.csv, "%s", s); g_free(s); }
        double d = g_key_file_get_double(k, "catalogo", "mag_brillante", &e);
        if (!e) S.p.mag_bright = d; else { g_error_free(e); e = NULL; }
        d = g_key_file_get_double(k, "catalogo", "mag_debil", &e);
        if (!e) S.p.mag_faint = d; else { g_error_free(e); e = NULL; }
        v = g_key_file_get_integer(k, "placa", "orden", &e);
        if (!e) S.p.order = v; else { g_error_free(e); e = NULL; }
        d = g_key_file_get_double(k, "placa", "error_centro_arcmin", &e);
        if (!e) S.p.pointing = d; else { g_error_free(e); e = NULL; }
    }
    g_key_file_free(k);
    g_free(path);
}

static void save_conf(void)
{
    GKeyFile *k = g_key_file_new();
    g_key_file_set_comment(k, NULL, NULL, _(" Photometria: solución de placa (catálogo y parámetros)"), NULL);
    g_key_file_set_integer(k, "catalogo", "fuente", S.p.catalog);
    g_key_file_set_comment(k, "catalogo", "fuente", _(" 0 = Gaia DR3 por VizieR (curl o wget), 1 = paquetes de Uranographia, 2 = tabla CSV"), NULL);
    g_key_file_set_string(k, "catalogo", "vizier", S.p.vizier);
    g_key_file_set_string(k, "catalogo", "paquetes", S.p.uast_dir);
    g_key_file_set_string(k, "catalogo", "csv", S.p.csv);
    g_key_file_set_double(k, "catalogo", "mag_brillante", S.p.mag_bright);
    g_key_file_set_double(k, "catalogo", "mag_debil", S.p.mag_faint);
    g_key_file_set_integer(k, "placa", "orden", S.p.order);
    g_key_file_set_double(k, "placa", "error_centro_arcmin", S.p.pointing);
    char *path = conf(), *dir = g_path_get_dirname(path);
    g_mkdir_with_parents(dir, 0755);
    gsize n;
    char *data = g_key_file_to_data(k, &n, NULL);
    g_file_set_contents(path, data, (gssize)n, NULL);
    g_free(data);
    g_free(dir);
    g_free(path);
    g_key_file_free(k);
}

static void fill_from_image(PmImage *img)
{
    double ra, dec;
    int src = pm_header_center(img, &ra, &dec);
    if (src) {
        char a[32], d[32];
        pm_fmt_ra(ra, a, sizeof a);
        pm_fmt_dec(dec, d, sizeof d);
        gtk_entry_set_text(GTK_ENTRY(S.ra), a);
        gtk_entry_set_text(GTK_ENTRY(S.dec), d);
    }
    double sc = pm_arcsec_per_px(img, NULL);
    if (sc > 0) {
        char t[32];
        snprintf(t, sizeof t, "%.4f", sc);
        gtk_entry_set_text(GTK_ENTRY(S.scale), t);
    }
    char t[300];
    snprintf(t, sizeof t, "%s: %s", pm_image_name(img),
             src == 2 ? _("ya tiene WCS (se vuelve a resolver desde ese centro)") : src == 1 ? _("centro de OBJCTRA/OBJCTDEC") :
             _("la cabecera no trae el centro: escribilo"));
    gtk_label_set_text(GTK_LABEL(S.info), t);
}

static void on_csv(GtkButton *b, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Catálogo (ra, dec, mag en grados)"), GTK_WINDOW(S.dlg), GTK_FILE_CHOOSER_ACTION_OPEN,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    if (S.p.csv[0]) gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(fc), S.p.csv);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        snprintf(S.p.csv, sizeof S.p.csv, "%s", p);
        gtk_button_set_label(GTK_BUTTON(S.csvbtn), sas_last_sep(p) ? sas_last_sep(p) + 1 : p);
        gtk_combo_box_set_active(GTK_COMBO_BOX(S.cat), PM_CAT_CSV);
        g_free(p);
    }
    gtk_widget_destroy(fc);
}

static int read_params(PmSolveParams *p)
{
    *p = S.p;
    p->ra = p->dec = NAN;
    const char *a = gtk_entry_get_text(GTK_ENTRY(S.ra)), *d = gtk_entry_get_text(GTK_ENTRY(S.dec));
    int sexa = 0;
    if (*a && pm_parse_angle(a, &p->ra, &sexa) && sexa) p->ra *= 15;   /* «hh mm ss» en horas; un número solo, en grados */
    if (*d) pm_parse_angle(d, &p->dec, NULL);
    p->scale = g_ascii_strtod(gtk_entry_get_text(GTK_ENTRY(S.scale)), NULL);
    p->pointing = gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.point));
    p->order = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(S.order));
    p->catalog = gtk_combo_box_get_active(GTK_COMBO_BOX(S.cat));
    p->mag_bright = gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.mb));
    p->mag_faint = gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.mf));
    p->saturation = A.cfg.saturation;
    S.p.catalog = p->catalog;
    S.p.order = p->order;
    S.p.pointing = p->pointing;
    S.p.mag_bright = p->mag_bright;
    S.p.mag_faint = p->mag_faint;
    save_conf();
    return 0;
}

static int solve_one(PmWin *w, const PmSolveParams *base, int use_entries, char *msg, size_t len)
{
    PmImage *img = w->doc->img;
    PmSolveParams p = *base;
    if (!use_entries) {   /* cada imagen con su propio centro y escala */
        p.ra = p.dec = NAN;
        double sc = pm_arcsec_per_px(img, NULL);
        if (sc > 0) p.scale = sc;
    }
    PmSolveResult r;
    int rc = pm_plate_solve(img, &p, &r, msg, len);
    pm_log("platesolve", "file=%s rc=%d %s", img->path ? img->path : "-", rc, msg);
    if (rc == 0) {
        g_free(w->see_xy);
        w->see_xy = g_new(float, 3 * (r.nref_xy ? r.nref_xy : 1));
        for (int i = 0; i < r.nref_xy; i++) {
            w->see_xy[3 * i] = (float)r.ref_xy[2 * i];
            w->see_xy[3 * i + 1] = (float)r.ref_xy[2 * i + 1];
            w->see_xy[3 * i + 2] = 0;
        }
        w->see_n = r.nref_xy;
        w->see_r = 6;
        pm_show_seeing_marks = 1;
        for (GList *l = A.wins; l; l = l->next) {
            PmWin *o = l->data;
            if (o->doc == w->doc) { gtk_widget_queue_draw(o->area); pm_win_set_title(o); }
        }
        if (w == A.active) pm_headedit_load(w);
    }
    pm_solve_result_free(&r);
    return rc;
}

static void on_solve(GtkButton *b, gpointer all)
{
    if (!A.active) { pm_message(GTK_MESSAGE_INFO, _("Abrí una imagen.")); return; }
    PmSolveParams p;
    read_params(&p);
    GdkCursor *cur = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(S.dlg->window, cur);
    gdk_cursor_unref(cur);
    gtk_label_set_text(GTK_LABEL(S.info), p.catalog == PM_CAT_GAIA_VIZIER ? _("Bajando Gaia DR3 de VizieR y resolviendo…") : _("Resolviendo…"));
    while (gtk_events_pending()) gtk_main_iteration();
    char msg[1200];
    if (!all) {
        int rc = solve_one(A.active, &p, 1, msg, sizeof msg);
        char t[1400];
        snprintf(t, sizeof t, "%s: %s%s", pm_image_name(A.active->doc->img), rc ? _("no se pudo resolver: ") : "", msg);
        gtk_label_set_text(GTK_LABEL(S.info), t);
        if (!rc) pm_status(1, _("WCS agregado a %s (guardá la imagen para conservarlo)"), pm_image_name(A.active->doc->img));
    } else {
        int ok = 0, n = 0;
        GString *g = g_string_new(NULL);
        GList *done = NULL;
        for (GList *l = A.wins; l; l = l->next) {
            PmWin *w = l->data;
            if (g_list_find(done, w->doc)) continue;
            done = g_list_prepend(done, w->doc);
            n++;
            int rc = solve_one(w, &p, 0, msg, sizeof msg);
            ok += rc == 0;
            g_string_append_printf(g, "%s: %s\n", pm_image_name(w->doc->img), rc ? msg : "resuelta");
            while (gtk_events_pending()) gtk_main_iteration();
        }
        g_list_free(done);
        g_string_append_printf(g, _("%d de %d imágenes con WCS (guardalas para conservarlo)."), ok, n);
        gtk_label_set_text(GTK_LABEL(S.info), g->str);
        g_string_free(g, TRUE);
    }
    gdk_window_set_cursor(S.dlg->window, NULL);
}

static void on_cat_changed(GtkComboBox *c, gpointer d)
{
    gtk_widget_set_sensitive(S.csvbtn, gtk_combo_box_get_active(c) == PM_CAT_CSV);
}

static GtkWidget *row(GtkWidget *t, int r, const char *label, GtkWidget *w, const char *tip)
{
    GtkWidget *l = gtk_label_new(label);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, (guint)r, (guint)r + 1, GTK_FILL, 0, 4, 2);
    gtk_table_attach(GTK_TABLE(t), w, 1, 2, (guint)r, (guint)r + 1, GTK_FILL | GTK_EXPAND, 0, 4, 2);
    if (tip) gtk_widget_set_tooltip_text(w, tip);
    return w;
}

void pm_solve_dialog(void)
{
    if (!A.active) { pm_message(GTK_MESSAGE_INFO, _("Abrí primero una imagen.")); return; }
    if (!S.loaded) { load_conf(); S.loaded = 1; }
    if (!S.dlg) {
        S.dlg = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        gtk_window_set_title(GTK_WINDOW(S.dlg), _("Resolver placa (WCS) — Photometria"));
        gtk_window_set_transient_for(GTK_WINDOW(S.dlg), GTK_WINDOW(A.window));
        gtk_window_set_destroy_with_parent(GTK_WINDOW(S.dlg), TRUE);
        g_signal_connect(S.dlg, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
        GtkWidget *vb = gtk_vbox_new(FALSE, 4);
        gtk_container_set_border_width(GTK_CONTAINER(vb), 6);
        gtk_container_add(GTK_CONTAINER(S.dlg), vb);
        GtkWidget *t = gtk_table_new(8, 2, FALSE);
        S.ra = row(t, 0, _("AR del centro"), gtk_entry_new(), _("hh mm ss (en horas) o grados"));
        S.dec = row(t, 1, _("Dec del centro"), gtk_entry_new(), _("±gg mm ss o grados"));
        S.scale = row(t, 2, _("Escala aproximada (″/px)"), gtk_entry_new(), /* xgettext:no-c-format */ _("De la focal y el píxel; se acepta un 5 % de error"));
        S.point = row(t, 3, _("Error del centro (′)"), gtk_spin_button_new_with_range(1, 120, 1), _("Cuánto puede estar corrido el centro"));
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(S.point), S.p.pointing);
        S.order = row(t, 4, _("Orden de la placa"), gtk_spin_button_new_with_range(1, 3, 1),
                      _("1: seis constantes (TAN); 2 o 3: absorbe la distorsión del campo (TAN-SIP)"));
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(S.order), S.p.order);
        S.cat = gtk_combo_box_new_text();
        gtk_combo_box_append_text(GTK_COMBO_BOX(S.cat), _("Gaia DR3 por VizieR (curl o wget)"));
        gtk_combo_box_append_text(GTK_COMBO_BOX(S.cat), _("Paquetes Gaia de Uranographia"));
        gtk_combo_box_append_text(GTK_COMBO_BOX(S.cat), _("Tabla CSV (ra, dec, mag)"));
        gtk_combo_box_set_active(GTK_COMBO_BOX(S.cat), S.p.catalog);
        row(t, 5, _("Catálogo"), S.cat, _("Lo bajado de VizieR queda en ~/.cache/photometria/vizier"));
        S.csvbtn = gtk_button_new_with_label(S.p.csv[0] ? (sas_last_sep(S.p.csv) ? sas_last_sep(S.p.csv) + 1 : S.p.csv) : _("Elegir tabla…"));
        g_signal_connect(S.csvbtn, "clicked", G_CALLBACK(on_csv), NULL);
        row(t, 6, _("Tabla"), S.csvbtn, NULL);
        GtkWidget *mh = gtk_hbox_new(FALSE, 4);
        S.mb = gtk_spin_button_new_with_range(-2, 22, 0.5);
        S.mf = gtk_spin_button_new_with_range(-2, 22, 0.5);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(S.mb), S.p.mag_bright);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(S.mf), S.p.mag_faint);
        gtk_box_pack_start(GTK_BOX(mh), S.mb, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(mh), gtk_label_new("a"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(mh), S.mf, FALSE, FALSE, 0);
        row(t, 7, _("Magnitudes del catálogo"), mh, _("Las más débiles que el límite de la imagen solo confunden"));
        gtk_box_pack_start(GTK_BOX(vb), t, FALSE, FALSE, 0);
        S.info = gtk_label_new("");
        gtk_misc_set_alignment(GTK_MISC(S.info), 0, 0);
        gtk_label_set_line_wrap(GTK_LABEL(S.info), TRUE);
        gtk_label_set_selectable(GTK_LABEL(S.info), TRUE);
        gtk_widget_set_size_request(S.info, 460, -1);
        gtk_box_pack_start(GTK_BOX(vb), S.info, FALSE, FALSE, 4);
        GtkWidget *bb = gtk_hbox_new(FALSE, 4);
        GtkWidget *b1 = gtk_button_new_with_label(_("Resolver la imagen activa"));
        g_signal_connect(b1, "clicked", G_CALLBACK(on_solve), GINT_TO_POINTER(0));
        GtkWidget *b2 = gtk_button_new_with_label(_("Resolver todas las abiertas"));
        gtk_widget_set_tooltip_text(b2, _("Cada una con el centro y la escala de su propia cabecera"));
        g_signal_connect(b2, "clicked", G_CALLBACK(on_solve), GINT_TO_POINTER(1));
        gtk_box_pack_start(GTK_BOX(bb), b1, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(bb), b2, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 0);
        g_signal_connect(S.cat, "changed", G_CALLBACK(on_cat_changed), NULL);
        on_cat_changed(GTK_COMBO_BOX(S.cat), NULL);
        gtk_widget_show_all(vb);
    }
    fill_from_image(A.active->doc->img);
    gtk_widget_show(S.dlg);
    gtk_window_present(GTK_WINDOW(S.dlg));
}

/* Para pruebas: photometria --resolver tabla.csv imagen.fits */
void pm_solve_cli(const char *csv)
{
    if (!S.loaded) { load_conf(); S.loaded = 1; }
    S.p.catalog = PM_CAT_CSV;
    snprintf(S.p.csv, sizeof S.p.csv, "%s", csv);
    pm_solve_dialog();
    gtk_combo_box_set_active(GTK_COMBO_BOX(S.cat), PM_CAT_CSV);
    gtk_button_set_label(GTK_BUTTON(S.csvbtn), sas_last_sep(csv) ? sas_last_sep(csv) + 1 : csv);
    on_solve(NULL, GINT_TO_POINTER(0));
}
