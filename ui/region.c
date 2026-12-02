/* Photometria — estadística del rectángulo que se arrastra con el botón
 * izquierdo sobre la imagen. Ocupa el lugar de los valores de la apertura
 * en la mirilla mientras la región existe; un clic en la imagen (o ✕) la
 * borra y vuelve la apertura que sigue al cursor.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/fits.h"
#include "../core/load.h"
#include "i18n.h"

#include <math.h>
#include <string.h>
#include <time.h>

enum { G_SIZE, G_N, G_MEAN, G_MED, G_SIG, G_MINMAX, G_BG, G_SUM, G_RGB, G_ROWS };
static const char *names[G_ROWS] = { N_("Región"), N_("Píxeles"), N_("Media"), N_("Mediana"), "σ", N_("Mín / máx"), N_("Fondo (clip)"), N_("Suma − fondo"), "R G B" };

static struct {
    GtkWidget *val[G_ROWS], *rgb_lbl, *box;
    PmWin *win;                 /* ventana de la última región mostrada */
    int x0, y0, x1, y1;         /* en memoria: [x0,x1) × [y0,y1) */
    PmStats st, r, b;
    int rgb;
} R;

/* ---------- texto (para copiar y exportar) ---------- */

static void region_text(GString *s)
{
    PmWin *w = R.win;
    if (!w || !g_list_find(A.wins, w) || !w->has_srect) return;
    PmImage *img = w->doc->img;
    char date[40] = "", filt[32] = "", now[40];
    double exp = NAN;
    pm_header_get_str(img->hdr, "DATE-OBS", date, sizeof date);
    pm_header_get_str(img->hdr, "FILTER", filt, sizeof filt);
    if (!pm_header_get_double(img->hdr, "EXPTIME", &exp)) pm_header_get_double(img->hdr, "EXPOSURE", &exp);
    time_t t = time(NULL);
    strftime(now, sizeof now, "%Y-%m-%dT%H:%M:%S", localtime(&t));
    g_string_append_printf(s, "# Photometria %s — estadística de una región\n", PM_VERSION);
    g_string_append_printf(s, _("# generado   %s\n"), now);
    g_string_append_printf(s, _("imagen       %s\n"), img->path ? img->path : pm_image_name(img));
    if (date[0]) g_string_append_printf(s, "DATE-OBS     %s\n", date);
    if (!isnan(exp)) g_string_append_printf(s, "EXPTIME      %g s\n", exp);
    if (filt[0]) g_string_append_printf(s, "FILTER       %s\n", filt);
    g_string_append_printf(s, _("tamaño       %d x %d px%s\n"), img->w, img->h, img->nchan == 3 ? _(" RGB (estadística en G)") : "");
    g_string_append_printf(s, _("sección      [%d:%d,%d:%d]   (FITS, desde 1, extremos incluidos)\n"), R.x0 + 1, R.x1, R.y0 + 1, R.y1);
    g_string_append_printf(s, _("región       %d x %d px"), R.x1 - R.x0, R.y1 - R.y0);
    double sc = pm_arcsec_per_px(img, NULL);
    if (sc > 0) g_string_append_printf(s, "  =  %.2f\" x %.2f\"  (%.4g \"/px)", (R.x1 - R.x0) * sc, (R.y1 - R.y0) * sc, sc);
    g_string_append(s, "\n");
    PmStats *st = &R.st;
    g_string_append_printf(s, _("pixeles      %zu%s\n"), st->n, st->sampled ? _("   (mediana y fondo sobre una muestra)") : "");
    g_string_append_printf(s, _("media        %.8g\n"), st->mean);
    g_string_append_printf(s, _("mediana      %.8g\n"), st->median);
    g_string_append_printf(s, _("sigma        %.6g\n"), st->sigma);
    g_string_append_printf(s, _("minimo       %.8g\n"), st->min);
    g_string_append_printf(s, _("maximo       %.8g\n"), st->max);
    g_string_append_printf(s, _("fondo        %.8g\n"), st->bg);
    g_string_append_printf(s, _("sigma_fondo  %.6g   (sigma-clip)\n"), st->bg_sigma);
    if (isfinite(st->mean) && isfinite(st->bg))
        g_string_append_printf(s, _("suma-fondo   %.8g\n"), (st->mean - st->bg) * (double)st->n);
    if (isfinite(st->sigma) && st->sigma > 0 && isfinite(st->mean))
        g_string_append_printf(s, _("media/sigma  %.4g\n"), st->mean / st->sigma);
    if (R.rgb) {
        g_string_append_printf(s, _("media_R      %.8g\n"), R.r.mean);
        g_string_append_printf(s, _("media_G      %.8g\n"), R.st.mean);
        g_string_append_printf(s, _("media_B      %.8g\n"), R.b.mean);
    }
}

static void on_copy(GtkButton *b, gpointer d)
{
    GString *s = g_string_new(NULL);
    region_text(s);
    if (s->len) {
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), s->str, (gint)s->len);
        pm_status(1, _("Estadística de la región copiada al portapapeles."));
    }
    g_string_free(s, TRUE);
}

static void on_export(GtkButton *b, gpointer d)
{
    if (!R.win || !g_list_find(A.wins, R.win) || !R.win->has_srect) return;
    PmImage *img = R.win->doc->img;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Exportar la estadística de la región"), GTK_WINDOW(A.window),
        GTK_FILE_CHOOSER_ACTION_SAVE, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    if (img->path) {
        char *dir = g_path_get_dirname(img->path);
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), dir);
        g_free(dir);
    } else if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    {
        const char *name = pm_image_name(img);
        const char *dot = strrchr(name, '.');
        int n = dot ? (int)(dot - name) : (int)strlen(name);
        char def[400];
        snprintf(def, sizeof def, "%.*s_region_%d-%d_%d-%d.txt", n, name, R.x0 + 1, R.x1, R.y0 + 1, R.y1);
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), def);
    }
    char *path = NULL;
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!path) return;
    GString *s = g_string_new(NULL);
    region_text(s);
    GError *err = NULL;
    if (!g_file_set_contents(path, s->str, (gssize)s->len, &err)) {
        pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»:\n%s"), path, err ? err->message : "?");
        if (err) g_error_free(err);
    } else {
        pm_log("region.export", "file=%s out=%s sec=[%d:%d,%d:%d]", img->path ? img->path : "-", path, R.x0 + 1, R.x1, R.y0 + 1, R.y1);
        pm_status(1, _("Estadística de la región guardada en %s"), path);
    }
    g_string_free(s, TRUE);
    g_free(path);
}

static void on_clear(GtkButton *b, gpointer d)
{
    PmWin *w = R.win;
    if (w && g_list_find(A.wins, w)) {
        w->has_srect = 0;
        gtk_widget_queue_draw(w->area);
    }
    pm_region_show(NULL);
}

static GtkWidget *small_button(const char *label, const char *tip, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_HALF);
    gtk_widget_set_tooltip_text(b, tip);
    GTK_WIDGET_UNSET_FLAGS(b, GTK_CAN_FOCUS);
    PangoFontDescription *f = pango_font_description_from_string("Sans 8");
    gtk_widget_modify_font(gtk_bin_get_child(GTK_BIN(b)), f);
    pango_font_description_free(f);
    g_signal_connect(b, "clicked", cb, NULL);
    return b;
}

GtkWidget *pm_region_new(void)
{
    memset(&R, 0, sizeof R);
    GtkWidget *vb = gtk_vbox_new(FALSE, 2);
    R.box = vb;
    GtkWidget *hb = gtk_hbox_new(FALSE, 2);
    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title), _("<b>Estadística de la región</b>"));
    gtk_misc_set_alignment(GTK_MISC(title), 0, 0.5);
    {
        PangoFontDescription *f = pango_font_description_from_string("Sans 8");
        gtk_widget_modify_font(title, f);
        pango_font_description_free(f);
    }
    gtk_box_pack_start(GTK_BOX(hb), title, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(hb), small_button("✕", _("Borrar la región y volver a la apertura del cursor (o un clic en la imagen)"),
                                                 G_CALLBACK(on_clear)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);

    GtkWidget *table = gtk_table_new(G_ROWS, 2, FALSE);
    gtk_table_set_col_spacings(GTK_TABLE(table), 8);
    PangoFontDescription *mono = pango_font_description_from_string("Monospace 8");
    PangoFontDescription *sm8 = pango_font_description_from_string("Sans 8");
    for (int r = 0; r < G_ROWS; r++) {
        GtkWidget *l = gtk_label_new(_(names[r]));
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0);
        gtk_widget_modify_font(l, sm8);
        if (r == G_RGB) R.rgb_lbl = l;
        R.val[r] = gtk_label_new("—");
        gtk_misc_set_alignment(GTK_MISC(R.val[r]), 0, 0.5);
        gtk_label_set_selectable(GTK_LABEL(R.val[r]), TRUE);
        gtk_label_set_ellipsize(GTK_LABEL(R.val[r]), PANGO_ELLIPSIZE_END);
        GTK_WIDGET_UNSET_FLAGS(R.val[r], GTK_CAN_FOCUS);
        gtk_widget_modify_font(R.val[r], mono);
        gtk_table_attach(GTK_TABLE(table), l, 0, 1, (guint)r, (guint)r + 1, GTK_FILL, GTK_FILL, 0, 0);
        gtk_table_attach(GTK_TABLE(table), R.val[r], 1, 2, (guint)r, (guint)r + 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    }
    pango_font_description_free(mono);
    pango_font_description_free(sm8);
    gtk_box_pack_start(GTK_BOX(vb), table, FALSE, FALSE, 0);
    GtkWidget *bb = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(bb), small_button(_("Copiar"), _("Copiar la estadística al portapapeles"), G_CALLBACK(on_copy)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bb), small_button(_("Exportar a texto…"), _("Guardar la estadística en un archivo .txt"), G_CALLBACK(on_export)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 2);
    gtk_widget_show_all(vb);
    gtk_widget_set_no_show_all(R.rgb_lbl, TRUE);
    gtk_widget_set_no_show_all(R.val[G_RGB], TRUE);
    gtk_widget_hide(R.rgb_lbl);
    gtk_widget_hide(R.val[G_RGB]);
    return vb;
}

static void set(int r, const char *fmt, double a, double b)
{
    char t[96];
    if (!isfinite(a)) snprintf(t, sizeof t, "—");
    else snprintf(t, sizeof t, fmt, a, b);
    gtk_label_set_text(GTK_LABEL(R.val[r]), t);
}

void pm_region_show(PmWin *w)
{
    if (!R.box) return;
    if (!w || !w->has_srect) {
        R.win = NULL;
        pm_mirilla_show_region(0);
        return;
    }
    PmImage *img = w->doc->img;
    int x0 = (int)floor(fmin(w->sx0, w->sx1)), x1 = (int)ceil(fmax(w->sx0, w->sx1));
    int y0 = (int)floor(fmin(w->sy0, w->sy1)), y1 = (int)ceil(fmax(w->sy0, w->sy1));
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > img->w) x1 = img->w;
    if (y1 > img->h) y1 = img->h;
    if (x1 <= x0 || y1 <= y0) return;
    R.win = w;
    R.x0 = x0; R.y0 = y0; R.x1 = x1; R.y1 = y1;
    int c = img->nchan == 3 ? 1 : 0;
    PmStats *st = &R.st;
    pm_stats_region(img, c, x0, y0, x1, y1, st);
    char t[160];
    double sc = pm_arcsec_per_px(img, NULL);
    int n = snprintf(t, sizeof t, _("[%d:%d, %d:%d]\n%d×%d px"), x0 + 1, x1, y0 + 1, y1, x1 - x0, y1 - y0);
    if (sc > 0 && n < (int)sizeof t) {
        double a = (x1 - x0) * sc, b = (y1 - y0) * sc;
        if (a > 120 || b > 120) snprintf(t + n, sizeof t - (size_t)n, " · %.1f′×%.1f′", a / 60, b / 60);
        else snprintf(t + n, sizeof t - (size_t)n, " · %.1f″×%.1f″", a, b);
    }
    gtk_label_set_text(GTK_LABEL(R.val[G_SIZE]), t);
    snprintf(t, sizeof t, "%zu%s", st->n, st->sampled ? _(" (muestra)") : "");
    gtk_label_set_text(GTK_LABEL(R.val[G_N]), t);
    set(G_MEAN, "%.6g", st->mean, 0);
    set(G_MED, "%.6g", st->median, 0);
    set(G_SIG, "%.5g", st->sigma, 0);
    set(G_MINMAX, "%.6g / %.6g", st->min, st->max);
    set(G_BG, "%.6g ± %.4g", st->bg, st->bg_sigma);
    /* Útil para objetos extendidos: lo que hay por encima del fondo de la región. */
    set(G_SUM, "%.6g", isfinite(st->mean) && isfinite(st->bg) ? (st->mean - st->bg) * (double)st->n : NAN, 0);
    R.rgb = img->nchan == 3;
    if (R.rgb) {
        pm_stats_region(img, 0, x0, y0, x1, y1, &R.r);
        pm_stats_region(img, 2, x0, y0, x1, y1, &R.b);
        snprintf(t, sizeof t, "%.5g  %.5g  %.5g", R.r.mean, st->mean, R.b.mean);
        gtk_label_set_text(GTK_LABEL(R.val[G_RGB]), t);
        gtk_widget_show(R.rgb_lbl);
        gtk_widget_show(R.val[G_RGB]);
    } else {
        gtk_widget_hide(R.rgb_lbl);
        gtk_widget_hide(R.val[G_RGB]);
    }
    pm_mirilla_show_region(1);
}
