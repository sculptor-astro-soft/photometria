/* Photometria — panel "Región": estadística del rectángulo que se arrastra
 * con el botón izquierdo sobre la imagen. Un clic lo borra.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"

#include <math.h>
#include <string.h>

enum { G_SIZE, G_N, G_MEAN, G_MED, G_SIG, G_MINMAX, G_BG, G_SUM, G_RGB, G_ROWS };
static const char *names[G_ROWS] = { "Región", "Píxeles", "Media", "Mediana", "σ", "Mín / máx", "Fondo (clip)", "Suma − fondo", "R G B" };
static GtkWidget *val[G_ROWS], *hint, *table, *rgb_lbl;

GtkWidget *pm_region_new(void)
{
    GtkWidget *vb = gtk_vbox_new(FALSE, 1);
    hint = gtk_label_new("Arrastrá con el botón izquierdo sobre la imagen; un clic la borra. "
                         "El botón del medio mueve la imagen.");
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_misc_set_alignment(GTK_MISC(hint), 0, 0.5);
    PangoFontDescription *small = pango_font_description_from_string("Sans 7");
    gtk_widget_modify_font(hint, small);
    gtk_widget_set_size_request(hint, 250, -1);
    gtk_box_pack_start(GTK_BOX(vb), hint, FALSE, FALSE, 0);
    table = gtk_table_new(G_ROWS, 2, FALSE);
    gtk_table_set_col_spacings(GTK_TABLE(table), 8);
    PangoFontDescription *mono = pango_font_description_from_string("Monospace 8");
    PangoFontDescription *sm8 = pango_font_description_from_string("Sans 8");
    for (int r = 0; r < G_ROWS; r++) {
        GtkWidget *l = gtk_label_new(names[r]);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_widget_modify_font(l, sm8);
        if (r == G_RGB) rgb_lbl = l;
        val[r] = gtk_label_new("—");
        gtk_misc_set_alignment(GTK_MISC(val[r]), 0, 0.5);
        gtk_label_set_selectable(GTK_LABEL(val[r]), TRUE);
        gtk_widget_modify_font(val[r], mono);
        gtk_table_attach(GTK_TABLE(table), l, 0, 1, (guint)r, (guint)r + 1, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(table), val[r], 1, 2, (guint)r, (guint)r + 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    }
    pango_font_description_free(mono);
    pango_font_description_free(sm8);
    pango_font_description_free(small);
    gtk_box_pack_start(GTK_BOX(vb), table, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
    gtk_widget_set_no_show_all(table, TRUE);
    gtk_widget_hide(table);
    return vb;
}

static void set(int r, const char *fmt, double a, double b)
{
    char t[96];
    if (!isfinite(a)) snprintf(t, sizeof t, "—");
    else snprintf(t, sizeof t, fmt, a, b);
    gtk_label_set_text(GTK_LABEL(val[r]), t);
}

void pm_region_show(PmWin *w)
{
    if (!table) return;
    if (!w || !w->has_srect) {
        gtk_widget_hide(table);
        gtk_widget_show(hint);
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
    int c = img->nchan == 3 ? 1 : 0;
    PmStats st;
    pm_stats_region(img, c, x0, y0, x1, y1, &st);
    char t[160];
    double sc = pm_arcsec_per_px(img, NULL);
    int n = snprintf(t, sizeof t, "[%d:%d, %d:%d]\n%d×%d px", x0 + 1, x1, y0 + 1, y1, x1 - x0, y1 - y0);
    if (sc > 0 && n < (int)sizeof t) {
        double a = (x1 - x0) * sc, b = (y1 - y0) * sc;
        if (a > 120 || b > 120) snprintf(t + n, sizeof t - (size_t)n, " · %.1f′×%.1f′", a / 60, b / 60);
        else snprintf(t + n, sizeof t - (size_t)n, " · %.1f″×%.1f″", a, b);
    }
    gtk_label_set_text(GTK_LABEL(val[G_SIZE]), t);
    snprintf(t, sizeof t, "%zu%s", st.n, st.sampled ? " (mediana por muestra)" : "");
    gtk_label_set_text(GTK_LABEL(val[G_N]), t);
    set(G_MEAN, "%.6g", st.mean, 0);
    set(G_MED, "%.6g", st.median, 0);
    set(G_SIG, "%.5g", st.sigma, 0);
    set(G_MINMAX, "%.6g / %.6g", st.min, st.max);
    set(G_BG, "%.6g ± %.4g", st.bg, st.bg_sigma);
    /* Útil para objetos extendidos: lo que hay por encima del fondo de la región. */
    set(G_SUM, "%.6g", isfinite(st.mean) && isfinite(st.bg) ? (st.mean - st.bg) * (double)st.n : NAN, 0);
    if (img->nchan == 3) {
        PmStats r, b;
        pm_stats_region(img, 0, x0, y0, x1, y1, &r);
        pm_stats_region(img, 2, x0, y0, x1, y1, &b);
        snprintf(t, sizeof t, "%.5g  %.5g  %.5g", r.mean, st.mean, b.mean);
        gtk_label_set_text(GTK_LABEL(val[G_RGB]), t);
        gtk_widget_show(rgb_lbl);
        gtk_widget_show(val[G_RGB]);
    } else {
        gtk_widget_hide(rgb_lbl);
        gtk_widget_hide(val[G_RGB]);
    }
    gtk_widget_hide(hint);
    gtk_widget_show(table);
    for (int r = 0; r < G_ROWS; r++) if (r != G_RGB) { gtk_widget_show(val[r]); }
    GList *ch = gtk_container_get_children(GTK_CONTAINER(table));
    for (GList *l = ch; l; l = l->next) if (l->data != rgb_lbl && l->data != val[G_RGB]) gtk_widget_show(GTK_WIDGET(l->data));
    g_list_free(ch);
}
