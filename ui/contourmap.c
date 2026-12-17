/* Photometria — mapa de isofotas: la imagen como gráfico de curvas de nivel,
 * con ejes, leyenda de niveles y exportación a PNG, SVG o PDF.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/contour.h"
#include "../core/filter.h"
#include "../core/load.h"
#include "i18n.h"

#include <cairo-pdf.h>
#include <cairo-svg.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#define MAXLEV 64
#define MAXGRID 1200      /* lado máximo de la grilla donde se trazan las curvas */

enum { LV_VIEW = 0, LV_SIGMA, LV_LIST };
enum { BG_WHITE = 0, BG_VIEW, BG_FAINT };
enum { LN_LEVEL = 0, LN_BLACK, LN_WHITE };

static struct {
    GtkWidget *win, *area, *mode, *nlev, *spacing, *kmin, *lo, *hi, *list, *smooth;
    GtkWidget *bg, *lines, *region, *units, *info, *row_range, *row_sigma, *row_list;
    PmWin *src;
    PmDoc *doc;
    int x0, y0, x1, y1, k;           /* región en píxeles de imagen y factor de agrupado */
    int gw, gh;
    float *grid;
    double lev[MAXLEV];
    int nl;
    PmContours ct;
    cairo_surface_t *bgs;            /* fondo (imagen) a la resolución de la grilla */
    int updating;
} M;

static int alive(void)
{
    return M.doc && g_list_find(A.docs, M.doc) && M.src && g_list_find(A.wins, M.src);
}

/* ---------- cálculo ---------- */

static void free_data(void)
{
    g_free(M.grid);
    M.grid = NULL;
    pm_contours_free(&M.ct);
    if (M.bgs) cairo_surface_destroy(M.bgs);
    M.bgs = NULL;
    M.nl = 0;
}

static void region(PmWin *w)
{
    PmImage *img = w->doc->img;
    int r = gtk_combo_box_get_active(GTK_COMBO_BOX(M.region));
    M.x0 = 0; M.y0 = 0; M.x1 = img->w; M.y1 = img->h;
    if (r == 1) {                       /* lo que se ve */
        double ax, ay, bx, by;
        pm_view_to_image(img, &w->view, 0, 0, &ax, &ay);
        pm_view_to_image(img, &w->view, w->bw, w->bh, &bx, &by);
        M.x0 = (int)floor(fmin(ax, bx)); M.x1 = (int)ceil(fmax(ax, bx));
        M.y0 = (int)floor(fmin(ay, by)); M.y1 = (int)ceil(fmax(ay, by));
    } else if (r == 2 && w->has_rect) { /* rectángulo marcado */
        M.x0 = (int)floor(fmin(w->rx0_, w->rx1_)); M.x1 = (int)ceil(fmax(w->rx0_, w->rx1_));
        M.y0 = (int)floor(fmin(w->ry0_, w->ry1_)); M.y1 = (int)ceil(fmax(w->ry0_, w->ry1_));
    }
    M.x0 = CLAMP(M.x0, 0, img->w); M.x1 = CLAMP(M.x1, 0, img->w);
    M.y0 = CLAMP(M.y0, 0, img->h); M.y1 = CLAMP(M.y1, 0, img->h);
    if (M.x1 - M.x0 < 4 || M.y1 - M.y0 < 4) { M.x0 = 0; M.y0 = 0; M.x1 = img->w; M.y1 = img->h; }
}

static void show_rows(void)
{
    int m = gtk_combo_box_get_active(GTK_COMBO_BOX(M.mode));
    gtk_widget_set_visible(M.row_range, m == LV_VIEW);
    gtk_widget_set_visible(M.row_sigma, m == LV_SIGMA);
    gtk_widget_set_visible(M.row_list, m == LV_LIST);
    gtk_widget_set_sensitive(M.nlev, m != LV_LIST);
    gtk_widget_set_sensitive(M.spacing, m != LV_LIST);
}

static void recompute(void)
{
    if (M.updating) return;
    free_data();
    if (!alive()) {
        gtk_label_set_text(GTK_LABEL(M.info), _("La imagen se cerró: elegí otra y apretá «Usar la activa»."));
        gtk_widget_queue_draw(M.area);
        return;
    }
    PmWin *w = M.src;
    PmImage *img = w->doc->img;
    int c = img->nchan == 3 ? 1 : 0;
    region(w);
    int rw = M.x1 - M.x0, rh = M.y1 - M.y0;
    M.k = (MAX(rw, rh) + MAXGRID - 1) / MAXGRID;
    if (M.k < 1) M.k = 1;
    M.grid = pm_contour_bin(img, c, M.x0, M.y0, M.x1, M.y1, M.k, &M.gw, &M.gh);
    if (!M.grid) { gtk_label_set_text(GTK_LABEL(M.info), _("Región demasiado chica o sin memoria.")); return; }

    /* niveles */
    int mode = gtk_combo_box_get_active(GTK_COMBO_BOX(M.mode));
    int n = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(M.nlev));
    int sp = gtk_combo_box_get_active(GTK_COMBO_BOX(M.spacing));
    char how[200];
    if (mode == LV_LIST) {
        M.nl = pm_contour_levels_parse(gtk_entry_get_text(GTK_ENTRY(M.list)), M.lev, MAXLEV);
        snprintf(how, sizeof how, _("%d niveles escritos a mano"), M.nl);
    } else if (mode == LV_SIGMA) {
        PmStats st;
        pm_stats_image(img, c, &st);
        double peak = pm_percentile(img, c, 99.995), kmin = gtk_spin_button_get_value(GTK_SPIN_BUTTON(M.kmin));
        if (!(peak > st.bg)) peak = st.max;
        M.nl = pm_contour_levels(st.bg, st.bg_sigma, peak, kmin, n, sp == 1, M.lev);
        snprintf(how, sizeof how, _("%d niveles desde %.1f σ sobre el fondo %.6g (σ %.4g)"), M.nl, kmin, st.bg, st.bg_sigma);
    } else {
        double lo = gtk_spin_button_get_value(GTK_SPIN_BUTTON(M.lo)), hi = gtk_spin_button_get_value(GTK_SPIN_BUTTON(M.hi));
        M.nl = pm_contour_levels_range(lo, hi, n, sp, M.lev);
        snprintf(how, sizeof how, _("%d niveles de %.6g a %.6g"), M.nl, lo, hi);
    }

    /* curvas (sobre la grilla suavizada, si se pidió) */
    double sm = gtk_spin_button_get_value(GTK_SPIN_BUTTON(M.smooth)) / M.k;
    if (M.nl) {
        size_t np = (size_t)M.gw * M.gh;
        if (sm > 0.05) {
            float *in = g_try_new(float, np), *z = g_try_new(float, np);
            if (in && z) {
                double s = 0; size_t m = 0;
                for (size_t i = 0; i < np; i++) if (!isnan(M.grid[i])) { s += M.grid[i]; m++; }
                float fill = m ? (float)(s / m) : 0;
                for (size_t i = 0; i < np; i++) in[i] = isnan(M.grid[i]) ? fill : M.grid[i];
                pm_gauss_plane(in, z, M.gw, M.gh, sm);
                for (size_t i = 0; i < np; i++) if (isnan(M.grid[i])) z[i] = NAN;
                pm_contours_grid(z, M.gw, M.gh, 0, 0, M.lev, M.nl, &M.ct);
            } else pm_contours_grid(M.grid, M.gw, M.gh, 0, 0, M.lev, M.nl, &M.ct);
            g_free(in);
            g_free(z);
        } else pm_contours_grid(M.grid, M.gw, M.gh, 0, 0, M.lev, M.nl, &M.ct);
    }

    /* fondo: la imagen como se ve en su ventana (con su falso color) o atenuada */
    int bg = gtk_combo_box_get_active(GTK_COMBO_BOX(M.bg));
    if (bg != BG_WHITE) {
        M.bgs = cairo_image_surface_create(CAIRO_FORMAT_RGB24, M.gw, M.gh);
        unsigned char *d = cairo_image_surface_get_data(M.bgs);
        int stride = cairo_image_surface_get_stride(M.bgs);
        size_t plane = (size_t)img->w * img->h;
        for (int j = 0; j < M.gh; j++) {
            uint32_t *row = (uint32_t *)(d + (size_t)(M.gh - 1 - j) * stride);   /* y hacia arriba */
            for (int i = 0; i < M.gw; i++) {
                unsigned char r, g, b;
                if (img->nchan == 3 && M.k == 1) {
                    size_t q = (size_t)(M.y0 + j) * img->w + M.x0 + i;
                    r = pm_lut_apply(&w->lut, img->data[q]);
                    g = pm_lut_apply(&w->lut, img->data[plane + q]);
                    b = pm_lut_apply(&w->lut, img->data[2 * plane + q]);
                } else {
                    unsigned char v = pm_lut_apply(&w->lut, M.grid[(size_t)j * M.gw + i]);
                    if (w->lut.cmap && img->nchan == 1) { r = w->lut.rgb[v][0]; g = w->lut.rgb[v][1]; b = w->lut.rgb[v][2]; }
                    else r = g = b = v;
                }
                if (bg == BG_FAINT) {
                    int l = (r * 77 + g * 150 + b * 29) >> 8;
                    r = g = b = (unsigned char)(255 - (255 - l) * 0.35);
                }
                row[i] = (uint32_t)r << 16 | (uint32_t)g << 8 | b;
            }
        }
        cairo_surface_mark_dirty(M.bgs);
    }

    char t[600], kk[60] = "";
    if (M.k > 1) snprintf(kk, sizeof kk, _(" (agrupado %d×%d)"), M.k, M.k);
    snprintf(t, sizeof t, _("%s · región %d–%d × %d–%d px%s · %s · %d segmentos"),
             pm_image_name(img), M.x0 + 1, M.x1, M.y0 + 1, M.y1, kk, how, M.ct.n);
    if (!M.nl) {
        size_t l = strlen(t);
        snprintf(t + l, sizeof t - l, "\n%s", _("Ningún nivel: revisá el rango o la lista."));
    }
    gtk_label_set_text(GTK_LABEL(M.info), t);
    gtk_widget_queue_draw(M.area);
}

/* ---------- dibujo ---------- */

static double nice_step(double span, int want)
{
    double raw = span / (want > 0 ? want : 1), p = pow(10, floor(log10(raw))), f = raw / p;
    return (f < 1.5 ? 1 : f < 3.5 ? 2 : f < 7.5 ? 5 : 10) * p;
}

static void level_color(int l, double *r, double *g, double *b)
{
    int lines = gtk_combo_box_get_active(GTK_COMBO_BOX(M.lines));
    if (lines == LN_BLACK) { *r = *g = *b = 0; return; }
    if (lines == LN_WHITE) { *r = *g = *b = 1; return; }
    unsigned char c[3];
    pm_cmap_color(PM_CMAP_RAINBOW, 0.12 + 0.88 * (M.nl > 1 ? (double)l / (M.nl - 1) : 1), c);
    *r = c[0] / 255.0; *g = c[1] / 255.0; *b = c[2] / 255.0;
}

static void draw(cairo_t *cr, double W, double H)
{
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    if (!M.grid || M.gw < 2) return;
    PmImage *img = alive() ? M.doc->img : NULL;
    double sc = img ? pm_arcsec_per_px(img, NULL) : 0;
    int ax = gtk_combo_box_get_active(GTK_COMBO_BOX(M.units));
    int arcsec = ax == 1 && sc > 0, bare = ax == 2;

    double L = 64, R = 120, T = 30, B = 46;
    if (bare) L = R = T = B = 8;
    double pw = W - L - R, ph = H - T - B;
    double rw = M.x1 - M.x0, rh = M.y1 - M.y0;
    double z = fmin(pw / rw, ph / rh);
    double ox = L + (pw - z * rw) / 2, oy = T + (ph - z * rh) / 2;   /* esquina superior izquierda del marco */
    double fw = z * rw, fh = z * rh;

    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    /* título */
    if (img && !bare) {
        char t[300];
        snprintf(t, sizeof t, _("Isofotas de %s"), pm_image_name(img));
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_set_font_size(cr, 13);
        cairo_move_to(cr, ox, 18);
        cairo_show_text(cr, t);
    }

    /* fondo */
    if (M.bgs) {
        cairo_save(cr);
        cairo_rectangle(cr, ox, oy, fw, fh);
        cairo_clip(cr);
        cairo_translate(cr, ox, oy);
        cairo_scale(cr, fw / M.gw, fh / M.gh);
        cairo_set_source_surface(cr, M.bgs, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), z * M.k >= 2 ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_GOOD);
        cairo_paint(cr);
        cairo_restore(cr);
    }

    /* curvas: coordenadas de grilla → imagen → papel (y hacia arriba) */
    cairo_save(cr);
    cairo_rectangle(cr, ox, oy, fw, fh);
    cairo_clip(cr);
    cairo_set_line_width(cr, fmax(0.5, fmin(1.1, W / 1100)));
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    int last = -1;
    for (int s = 0; s < M.ct.n; s++) {
        const float *p = M.ct.xy + 4 * (size_t)s;
        if (M.ct.lev[s] != last) {
            if (last >= 0) cairo_stroke(cr);
            last = M.ct.lev[s];
            double r, g, b;
            level_color(last, &r, &g, &b);
            cairo_set_source_rgb(cr, r, g, b);
        }
        cairo_move_to(cr, ox + p[0] * M.k * z, oy + fh - p[1] * M.k * z);
        cairo_line_to(cr, ox + p[2] * M.k * z, oy + fh - p[3] * M.k * z);
    }
    if (last >= 0) cairo_stroke(cr);
    cairo_restore(cr);

    if (bare) return;
    /* marco y ejes */
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_set_line_width(cr, 1);
    cairo_rectangle(cr, ox + 0.5, oy + 0.5, fw, fh);
    cairo_stroke(cr);
    cairo_set_font_size(cr, 10);
    /* eje x: píxeles FITS (1 = primer píxel) o segundos de arco desde el centro de la región */
    double cx = (M.x0 + M.x1) / 2.0, cy = (M.y0 + M.y1) / 2.0;
    for (int axis = 0; axis < 2; axis++) {
        double a0 = axis ? M.y0 : M.x0, a1 = axis ? M.y1 : M.x1, c0 = axis ? cy : cx;
        double u0 = arcsec ? (a0 - c0) * sc : a0 + 0.5, u1 = arcsec ? (a1 - c0) * sc : a1 + 0.5;
        double st = nice_step(u1 - u0, axis ? (int)(fh / 60) : (int)(fw / 80));
        for (double u = ceil(u0 / st) * st; u <= u1 + 1e-9; u += st) {
            double px = arcsec ? c0 + u / sc : u - 0.5;   /* coordenada de memoria */
            char t[32];
            snprintf(t, sizeof t, "%g", fabs(u) < st * 1e-6 ? 0 : u);
            cairo_text_extents_t te;
            cairo_text_extents(cr, t, &te);
            if (!axis) {
                double x = ox + (px - M.x0) * z;
                cairo_move_to(cr, x, oy + fh); cairo_line_to(cr, x, oy + fh + 5);
                cairo_move_to(cr, x, oy); cairo_line_to(cr, x, oy - 4);
                cairo_stroke(cr);
                cairo_move_to(cr, x - te.x_advance / 2, oy + fh + 17);
            } else {
                double y = oy + fh - (px - M.y0) * z;
                cairo_move_to(cr, ox, y); cairo_line_to(cr, ox - 5, y);
                cairo_move_to(cr, ox + fw, y); cairo_line_to(cr, ox + fw + 4, y);
                cairo_stroke(cr);
                cairo_move_to(cr, ox - 8 - te.x_advance, y + 3.5);
            }
            cairo_show_text(cr, t);
        }
    }
    const char *xl = arcsec ? _("Δx (″)") : _("x (px)"), *yl = arcsec ? _("Δy (″)") : _("y (px)");
    cairo_text_extents_t te;
    cairo_text_extents(cr, xl, &te);
    cairo_move_to(cr, ox + fw / 2 - te.x_advance / 2, oy + fh + 34);
    cairo_show_text(cr, xl);
    cairo_save(cr);
    cairo_text_extents(cr, yl, &te);
    cairo_move_to(cr, ox - 48, oy + fh / 2 + te.x_advance / 2);
    cairo_rotate(cr, -M_PI / 2);
    cairo_show_text(cr, yl);
    cairo_restore(cr);

    /* leyenda: valor de cada nivel, del más alto al más bajo */
    if (M.nl) {
        double lx = ox + fw + 16, ly = oy + 4;
        cairo_set_font_size(cr, 9.5);
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_move_to(cr, lx, ly + 6);
        cairo_show_text(cr, _("Niveles"));
        int step = M.nl > (int)((fh - 20) / 13) ? (M.nl + (int)((fh - 20) / 13) - 1) / MAX(1, (int)((fh - 20) / 13)) : 1;
        double y = ly + 20;
        for (int l = M.nl - 1; l >= 0; l -= step) {
            double r, g, b;
            level_color(l, &r, &g, &b);
            if (gtk_combo_box_get_active(GTK_COMBO_BOX(M.lines)) == LN_WHITE) r = g = b = 0.45;
            cairo_set_source_rgb(cr, r, g, b);
            cairo_set_line_width(cr, 2.5);
            cairo_move_to(cr, lx, y - 3); cairo_line_to(cr, lx + 16, y - 3);
            cairo_stroke(cr);
            char t[32];
            snprintf(t, sizeof t, "%.5g", M.lev[l]);
            cairo_set_source_rgb(cr, 0, 0, 0);
            cairo_move_to(cr, lx + 21, y);
            cairo_show_text(cr, t);
            y += 13;
        }
    }
    /* norte arriba si el WCS lo dice no se sabe: se aclara la orientación */
    cairo_set_font_size(cr, 8.5);
    cairo_set_source_rgb(cr, 0.35, 0.35, 0.35);
    cairo_move_to(cr, ox, H - 6);
    cairo_show_text(cr, _("Fila 1 abajo (convención FITS) · Sculptor Photometria"));
}

static gboolean on_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    draw(cr, wd->allocation.width, wd->allocation.height);
    cairo_destroy(cr);
    return TRUE;
}

/* ---------- controles ---------- */

static void on_change(GtkWidget *w, gpointer d) { show_rows(); recompute(); }

static void take_view(void)
{
    if (!alive()) return;
    M.updating = 1;
    double b = M.src->disp.black, wh = M.src->disp.white, span = fabs(wh - b) + fabs(b) + 1;
    int dg = span > 1000 ? 1 : span > 10 ? 3 : 5;
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(M.lo), dg);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(M.hi), dg);
    double st = fabs(wh - b) / 100;
    if (!(st > 0)) st = 1;
    gtk_spin_button_set_increments(GTK_SPIN_BUTTON(M.lo), st, st * 10);
    gtk_spin_button_set_increments(GTK_SPIN_BUTTON(M.hi), st, st * 10);
    /* el primer nivel apenas por encima del negro: el negro es el cielo */
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(M.lo), b + 0.05 * (wh - b));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(M.hi), wh);
    M.updating = 0;
}

static void on_take_view(GtkButton *b, gpointer d) { take_view(); recompute(); }

static void use_active(void)
{
    M.src = A.active;
    M.doc = A.active ? A.active->doc : NULL;
    take_view();
}

static void on_use_active(GtkButton *b, gpointer d)
{
    if (!A.active) { pm_message(GTK_MESSAGE_INFO, _("Abrí una imagen.")); return; }
    use_active();
    recompute();
}

static void on_export(GtkButton *b, gpointer d)
{
    if (!M.grid) return;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Guardar el mapa de isofotas"), GTK_WINDOW(M.win), GTK_FILE_CHOOSER_ACTION_SAVE,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    char name[256];
    const char *src = alive() ? pm_image_name(M.doc->img) : "imagen";
    const char *dot = strrchr(src, '.');
    snprintf(name, sizeof name, "%.*s_isofotas.png", dot ? (int)(dot - src) : (int)strlen(src), src);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), name);
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    GtkWidget *note = gtk_label_new(_("El formato sale de la extensión: .png (imagen), .svg o .pdf (vectorial, para publicar)."));
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(fc), note);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        const char *ext = strrchr(p, '.');
        cairo_surface_t *s;
        double W = 1400, H = 1100;
        if (ext && !g_ascii_strcasecmp(ext, ".svg")) { W = 760; H = 600; s = cairo_svg_surface_create(p, W, H); }
        else if (ext && !g_ascii_strcasecmp(ext, ".pdf")) { W = 760; H = 600; s = cairo_pdf_surface_create(p, W, H); }
        else s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)W, (int)H);
        cairo_t *cr = cairo_create(s);
        draw(cr, W, H);
        cairo_destroy(cr);
        cairo_status_t st;
        if (cairo_surface_get_type(s) == CAIRO_SURFACE_TYPE_IMAGE) st = cairo_surface_write_to_png(s, p);
        else { cairo_surface_finish(s); st = cairo_surface_status(s); }
        cairo_surface_destroy(s);
        if (st != CAIRO_STATUS_SUCCESS) pm_message(GTK_MESSAGE_ERROR, _("No se pudo escribir «%s»."), p);
        else {
            pm_status(1, _("Mapa de isofotas guardado en %s"), p);
            pm_log("contourmap", "file=%s out=%s niveles=%d", alive() && M.doc->img->path ? M.doc->img->path : "-", p, M.nl);
        }
        g_free(p);
    }
    gtk_widget_destroy(fc);
}

static GtkWidget *mkspin(double lo, double hi, double st, int dg, double v, const char *tip)
{
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, st);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), dg);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), v);
    if (tip) gtk_widget_set_tooltip_text(s, tip);
    g_signal_connect(s, "value-changed", G_CALLBACK(on_change), NULL);
    return s;
}

static GtkWidget *mkcombo(const char *const *items, int n, int act, const char *tip)
{
    GtkWidget *c = gtk_combo_box_new_text();
    for (int i = 0; i < n; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(c), _(items[i]));
    gtk_combo_box_set_active(GTK_COMBO_BOX(c), act);
    if (tip) gtk_widget_set_tooltip_text(c, tip);
    g_signal_connect(c, "changed", G_CALLBACK(on_change), NULL);
    return c;
}

static void pack(GtkWidget *box, const char *label, GtkWidget *w)
{
    if (label) gtk_box_pack_start(GTK_BOX(box), gtk_label_new(label), FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(box), w, FALSE, FALSE, 0);
}

static void build(void)
{
    M.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(M.win), _("Mapa de isofotas — Photometria"));
    gtk_window_set_transient_for(GTK_WINDOW(M.win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(M.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(M.win), 820, 760);
    g_signal_connect(M.win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(M.win), vb);
    M.area = gtk_drawing_area_new();
    gtk_widget_set_size_request(M.area, 480, 380);
    g_signal_connect(M.area, "expose-event", G_CALLBACK(on_expose), NULL);
    gtk_box_pack_start(GTK_BOX(vb), M.area, TRUE, TRUE, 0);

    static const char *const modes[] = { N_("Entre dos valores (de la vista)"), N_("Sobre el fondo, en σ"), N_("Lista escrita a mano") };
    static const char *const spacings[] = { N_("Lineal"), N_("Logarítmico"), N_("Raíz") };
    static const char *const bgs[] = { N_("Blanco (solo curvas)"), N_("La imagen como se ve"), N_("La imagen atenuada") };
    static const char *const lines[] = { N_("Un color por nivel"), N_("Negras"), N_("Blancas") };
    static const char *const regions[] = { N_("Toda la imagen"), N_("Lo que se ve en la ventana"), N_("El rectángulo marcado") };
    static const char *const units[] = { N_("Píxeles"), N_("Segundos de arco"), N_("Sin ejes ni leyenda") };

    GtkWidget *h1 = gtk_hbox_new(FALSE, 3);
    M.mode = mkcombo(modes, 3, LV_SIGMA, _("Cómo se eligen los niveles. «Entre dos valores» sirve para todo, también planetas y Luna sobre cielo negro"));
    pack(h1, _("Niveles"), M.mode);
    M.nlev = mkspin(2, MAXLEV, 1, 0, 12, _("Cantidad de isofotas"));
    pack(h1, NULL, M.nlev);
    M.spacing = mkcombo(spacings, 3, 1, _("Logarítmico: igual paso en magnitudes, más curvas en lo débil"));
    pack(h1, _("espaciado"), M.spacing);
    GtkWidget *use = gtk_button_new_with_label(_("Usar la activa"));
    gtk_widget_set_tooltip_text(use, _("Trazar la imagen de la ventana activa"));
    g_signal_connect(use, "clicked", G_CALLBACK(on_use_active), NULL);
    gtk_box_pack_end(GTK_BOX(h1), use, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), h1, FALSE, FALSE, 0);

    GtkWidget *h2 = gtk_hbox_new(FALSE, 3);
    M.row_range = gtk_hbox_new(FALSE, 3);
    M.lo = mkspin(-1e30, 1e30, 1, 1, 0, _("Nivel más bajo (en las unidades de la imagen)"));
    M.hi = mkspin(-1e30, 1e30, 1, 1, 1, _("Nivel más alto"));
    gtk_entry_set_width_chars(GTK_ENTRY(M.lo), 9);
    gtk_entry_set_width_chars(GTK_ENTRY(M.hi), 9);
    pack(M.row_range, _("de"), M.lo);
    pack(M.row_range, _("a"), M.hi);
    GtkWidget *tv = gtk_button_new_with_label(_("Tomar de la vista"));
    gtk_widget_set_tooltip_text(tv, _("Del negro (un poco más arriba) al blanco del histograma de la ventana"));
    g_signal_connect(tv, "clicked", G_CALLBACK(on_take_view), NULL);
    gtk_box_pack_start(GTK_BOX(M.row_range), tv, FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(h2), M.row_range, FALSE, FALSE, 0);
    M.row_sigma = gtk_hbox_new(FALSE, 3);
    M.kmin = mkspin(0.5, 1000, 0.5, 1, 3, _("El nivel más bajo, en σ del fondo"));
    pack(M.row_sigma, _("desde"), M.kmin);
    gtk_box_pack_start(GTK_BOX(M.row_sigma), gtk_label_new("σ"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h2), M.row_sigma, FALSE, FALSE, 0);
    M.row_list = gtk_hbox_new(FALSE, 3);
    M.list = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(M.list), 34);
    gtk_widget_set_tooltip_text(M.list, _("Valores separados por comas o espacios, en las unidades de la imagen (Enter para trazar)"));
    g_signal_connect(M.list, "activate", G_CALLBACK(on_change), NULL);
    pack(M.row_list, _("valores"), M.list);
    gtk_box_pack_start(GTK_BOX(h2), M.row_list, FALSE, FALSE, 0);
    M.smooth = mkspin(0, 20, 0.5, 1, 1.5, _("Suavizado gaussiano σ en px antes de trazar: curvas débiles más limpias (0 = sin suavizar)"));
    gtk_box_pack_end(GTK_BOX(h2), M.smooth, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(h2), gtk_label_new(_("Suavizado σ")), FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(vb), h2, FALSE, FALSE, 0);

    GtkWidget *h3 = gtk_hbox_new(FALSE, 3);
    M.region = mkcombo(regions, 3, 0, NULL);
    pack(h3, _("Región"), M.region);
    M.bg = mkcombo(bgs, 3, BG_WHITE, NULL);
    pack(h3, _("Fondo"), M.bg);
    M.lines = mkcombo(lines, 3, LN_BLACK, NULL);
    pack(h3, _("Curvas"), M.lines);
    M.units = mkcombo(units, 3, 0, _("Segundos de arco desde el centro, si se conoce la escala"));
    pack(h3, _("Ejes"), M.units);
    GtkWidget *exp = gtk_button_new_with_label(_("Guardar…"));
    gtk_widget_set_tooltip_text(exp, _("PNG, SVG o PDF"));
    g_signal_connect(exp, "clicked", G_CALLBACK(on_export), NULL);
    gtk_box_pack_end(GTK_BOX(h3), exp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), h3, FALSE, FALSE, 0);

    M.info = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(M.info), 0, 0);
    gtk_label_set_line_wrap(GTK_LABEL(M.info), TRUE);
    gtk_label_set_selectable(GTK_LABEL(M.info), TRUE);
    gtk_box_pack_start(GTK_BOX(vb), M.info, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
}

void pm_contourmap_window(void)
{
    if (!A.active) { pm_message(GTK_MESSAGE_INFO, _("Abrí una imagen.")); return; }
    if (!M.win) build();
    use_active();
    show_rows();
    gtk_widget_show(M.win);
    gtk_window_present(GTK_WINDOW(M.win));
    recompute();
}

void pm_contourmap_forget(PmWin *w)
{
    if (M.src == w) { M.src = NULL; M.doc = NULL; free_data(); if (M.win) gtk_widget_queue_draw(M.area); }
}
