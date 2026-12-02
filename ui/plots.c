/* Photometria — corte de intensidad, perfil radial, gráfico 3D y menú del
 * botón derecho.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "plot.h"
#include "../core/load.h"
#include "../core/profile.h"
#include "i18n.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Las ventanas de gráficos se abren abajo a la derecha de la ventana
 * principal (sobre el panel de la derecha), o arriba si ahí está el
 * puntero, para no tapar la imagen donde se está trabajando. */
static void place_tool(GtkWidget *win)
{
    if (GTK_WIDGET_VISIBLE(win)) return;
    if (g_object_get_data(G_OBJECT(win), "placed")) return;     /* después la ubica el usuario */
    g_object_set_data(G_OBJECT(win), "placed", GINT_TO_POINTER(1));
    int x, y, W, H, w, h, px, py;
    gtk_window_get_position(GTK_WINDOW(A.window), &x, &y);
    gtk_window_get_size(GTK_WINDOW(A.window), &W, &H);
    gtk_window_get_size(GTK_WINDOW(win), &w, &h);
    gdk_display_get_pointer(gdk_display_get_default(), NULL, &px, &py, NULL);
    int wx = x + W - w - 8, wy = y + H - h - 30;
    if (px >= wx && px <= wx + w && py >= wy && py <= wy + h) wy = y + 60;
    if (px >= wx && px <= wx + w && py >= wy && py <= wy + h) wx = x + 8;
    gtk_window_move(GTK_WINDOW(win), MAX(0, wx), MAX(0, wy));
}

static GtkWidget *tool_window(const char *title, int w, int h)
{
    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(win), title);
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(A.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(win), TRUE);
    gtk_window_set_type_hint(GTK_WINDOW(win), GDK_WINDOW_TYPE_HINT_UTILITY);
    gtk_window_set_default_size(GTK_WINDOW(win), w, h);
    g_signal_connect(win, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    return win;
}

static GtkWidget *small_label(void)
{
    GtkWidget *l = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    PangoFontDescription *fd = pango_font_description_from_string("Monospace 8");
    gtk_widget_modify_font(l, fd);
    pango_font_description_free(fd);
    return l;
}

static int ref_chan(const PmImage *img) { return img->nchan == 3 ? 1 : 0; }

/* ======================= corte de intensidad ======================= */

static struct {
    GtkWidget *win, *info, *width;
    PmPlot *plot;
    PmWin *src;
} C;

static void cut_export(GtkButton *b, gpointer d) { pm_plot_export_dialog(C.plot, GTK_WINDOW(C.win), "corte.csv"); }
static void cut_width(GtkSpinButton *s, gpointer d) { if (C.src && g_list_find(A.wins, C.src)) pm_cut_update(C.src); }

static void cut_build(void)
{
    C.win = tool_window(_("Corte de intensidad — Photometria"), 620, 400);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(C.win), vb);
    C.plot = pm_plot_new(560, 300);
    gtk_box_pack_start(GTK_BOX(vb), C.plot->area, TRUE, TRUE, 0);
    C.info = small_label();
    gtk_box_pack_start(GTK_BOX(vb), C.info, FALSE, FALSE, 0);
    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Ancho")), FALSE, FALSE, 0);
    C.width = gtk_spin_button_new_with_range(1, 99, 2);
    gtk_widget_set_tooltip_text(C.width, _("Píxeles promediados en dirección perpendicular a la línea"));
    g_signal_connect(C.width, "value-changed", G_CALLBACK(cut_width), NULL);
    gtk_box_pack_start(GTK_BOX(hb), C.width, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new("px"), FALSE, FALSE, 0);
    GtkWidget *ex = gtk_button_new_with_label(_("Exportar…"));
    gtk_widget_set_tooltip_text(ex, _("Guardar el gráfico como PNG o los datos como CSV"));
    g_signal_connect(ex, "clicked", G_CALLBACK(cut_export), NULL);
    gtk_box_pack_end(GTK_BOX(hb), ex, FALSE, FALSE, 0);
    GtkWidget *hint = gtk_label_new(_("Arrastrá los extremos o la línea con el botón izquierdo para moverla"));
    gtk_box_pack_start(GTK_BOX(hb), hint, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
}

void pm_cut_update(PmWin *w)
{
    if (!w || !w->has_line) return;
    if (!C.win) cut_build();
    C.src = w;
    PmImage *img = w->doc->img;
    double len = hypot(w->lx1 - w->lx0, w->ly1 - w->ly0);
    if (len < 1) return;
    int maxn = (int)len + 2;
    double *d = g_new(double, maxn), *v = g_new(double, maxn);
    double scale = pm_arcsec_per_px(img, NULL);
    double width = gtk_spin_button_get_value(GTK_SPIN_BUTTON(C.width));
    pm_plot_clear(C.plot);
    static const double col[3][3] = { { 0.85, 0.1, 0.1 }, { 0.1, 0.6, 0.1 }, { 0.15, 0.25, 0.9 } };
    double vmin = INFINITY, vmax = -INFINITY, sum = 0;
    int cnt = 0, n = 0;
    for (int c = 0; c < img->nchan; c++) {
        n = pm_line_profile(img, c, w->lx0, w->ly0, w->lx1, w->ly1, width, d, v, maxn);
        if (scale > 0) for (int i = 0; i < n; i++) d[i] *= scale;
        if (c == ref_chan(img))
            for (int i = 0; i < n; i++) if (isfinite(v[i])) {
                if (v[i] < vmin) vmin = v[i];
                if (v[i] > vmax) vmax = v[i];
                sum += v[i]; cnt++;
            }
        if (img->nchan == 3) pm_plot_set(C.plot, c, d, v, n, PM_PLOT_LINE, col[c][0], col[c][1], col[c][2], c == 0 ? "R" : c == 1 ? "G" : "B");
        else pm_plot_set(C.plot, 0, d, v, n, PM_PLOT_LINE, 0.1, 0.1, 0.5, NULL);
    }
    pm_plot_labels(C.plot, scale > 0 ? _("distancia (″)") : _("distancia (px)"), _("valor (ADU)"));
    pm_plot_redraw(C.plot);
    char ls[64], t[512];
    pm_fmt_length(ls, sizeof ls, len, img);
    double ang = atan2(w->ly1 - w->ly0, w->lx1 - w->lx0) * 180 / M_PI;
    snprintf(t, sizeof t, _("%s\nDe (%.1f, %.1f) a (%.1f, %.1f) · largo %s · ángulo %.1f°\n"
             "Mín %.6g · máx %.6g · media %.6g"),
             pm_image_name(img), w->lx0 + 0.5, w->ly0 + 0.5, w->lx1 + 0.5, w->ly1 + 0.5, ls, ang,
             vmin, vmax, cnt ? sum / cnt : NAN);
    gtk_label_set_text(GTK_LABEL(C.info), t);
    g_free(d);
    g_free(v);
    if (!GTK_WIDGET_VISIBLE(C.win)) { place_tool(C.win); gtk_widget_show(C.win); }
}

int pm_cut_visible(void) { return C.win && GTK_WIDGET_VISIBLE(C.win); }


/* ======================= perfil radial ======================= */

static struct {
    GtkWidget *win, *info, *rmax;
    PmPlot *plot;
    PmWin *src;
    double x, y;
} R;

static void radial_export(GtkButton *b, gpointer d) { pm_plot_export_dialog(R.plot, GTK_WINDOW(R.win), "perfil_radial.csv"); }
static void radial_redo(GtkSpinButton *s, gpointer d) { if (R.src && g_list_find(A.wins, R.src)) pm_radial_show(R.src, R.x, R.y); }

static void radial_build(void)
{
    R.win = tool_window(_("Perfil radial — Photometria"), 620, 440);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(R.win), vb);
    R.plot = pm_plot_new(560, 300);
    gtk_box_pack_start(GTK_BOX(vb), R.plot->area, TRUE, TRUE, 0);
    R.info = small_label();
    gtk_box_pack_start(GTK_BOX(vb), R.info, FALSE, FALSE, 0);
    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Radio máximo")), FALSE, FALSE, 0);
    R.rmax = gtk_spin_button_new_with_range(3, 300, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(R.rmax), 15);
    g_signal_connect(R.rmax, "value-changed", G_CALLBACK(radial_redo), NULL);
    gtk_box_pack_start(GTK_BOX(hb), R.rmax, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new("px"), FALSE, FALSE, 0);
    GtkWidget *ex = gtk_button_new_with_label(_("Exportar…"));
    g_signal_connect(ex, "clicked", G_CALLBACK(radial_export), NULL);
    gtk_box_pack_end(GTK_BOX(hb), ex, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
}

void pm_radial_show(PmWin *w, double x, double y)
{
    if (!w) return;
    if (!R.win) radial_build();
    PmImage *img = w->doc->img;
    int c = ref_chan(img);
    R.src = w; R.x = x; R.y = y;
    double cx = x, cy = y;
    int ok = pm_centroid(img, c, &cx, &cy, A.phot.r_ap, A.phot.r_in, A.phot.r_out);
    double rmax = gtk_spin_button_get_value(GTK_SPIN_BUTTON(R.rmax));
    int maxn = (int)(M_PI * (rmax + 2) * (rmax + 2)) + 16;
    double *r = g_new(double, maxn), *v = g_new(double, maxn);
    int n = pm_radial_profile(img, c, cx, cy, rmax, r, v, maxn);
    double sky, sig;
    int ns;
    if (!pm_sky_annulus(img, c, cx, cy, A.phot.r_in, A.phot.r_out, PM_SKY_MEDIAN, &sky, &sig, &ns)) sky = NAN;
    PmPsfFit fm, fg;
    pm_fit_moffat(r, v, n, sky, NAN, &fm);
    pm_fit_gauss(r, v, n, sky, NAN, &fg);

    double s = pm_arcsec_per_px(img, NULL), k = s > 0 ? s : 1;
    double *rs = g_new(double, maxn);
    for (int i = 0; i < n; i++) rs[i] = r[i] * k;
    pm_plot_clear(R.plot);
    pm_plot_set(R.plot, 0, rs, v, n, PM_PLOT_POINTS, 0.2, 0.2, 0.2, _("píxeles"));
    double mx[201], my[201], gy[201];
    for (int i = 0; i <= 200; i++) {
        double rr = rmax * i / 200.0;
        mx[i] = rr * k;
        my[i] = fm.ok ? pm_moffat_eval(&fm, rr) : NAN;
        gy[i] = fg.ok ? pm_gauss_eval(&fg, rr) : NAN;
    }
    if (fm.ok) pm_plot_set(R.plot, 1, mx, my, 201, PM_PLOT_LINE, 0.85, 0.15, 0.1, "Moffat");
    if (fg.ok) pm_plot_set(R.plot, 2, mx, gy, 201, PM_PLOT_LINE, 0.1, 0.35, 0.9, "Gauss");
    pm_plot_labels(R.plot, s > 0 ? _("radio (″)") : _("radio (px)"), _("valor (ADU)"));
    pm_plot_redraw(R.plot);

    char t[700], fwm[64] = "—", fwg[64] = "—";
    if (fm.ok) pm_fmt_length(fwm, sizeof fwm, fm.fwhm, img);
    if (fg.ok) pm_fmt_length(fwg, sizeof fwg, fg.fwhm, img);
    snprintf(t, sizeof t,
             _("%s · centro (%.2f, %.2f)%s\n"
             "Moffat: FWHM %s · β = %.2f · pico %.6g · fondo %.6g · rms %.3g\n"
             "Gauss:  FWHM %s · pico %.6g · rms %.3g\n"
             "Fondo del anillo: %.6g ± %.4g (%d px)%s"),
             pm_image_name(img), cx + 0.5, cy + 0.5, ok ? "" : _(" (sin centrar)"),
             fwm, fm.beta, fm.amp, fm.sky, fm.rms, fwg, fg.amp, fg.rms,
             sky, sig, ns, s > 0 ? "" : _("\nPara ver segundos de arco: Analizar → Telescopio, cámara y escala"));
    gtk_label_set_text(GTK_LABEL(R.info), t);
    pm_log("radial", "file=%s x=%.3f y=%.3f fwhm_moffat=%.3f beta=%.3f fwhm_gauss=%.3f escala=%.4f",
           img->path ? img->path : "-", cx + 0.5, cy + 0.5, fm.fwhm, fm.beta, fg.fwhm, s);
    g_free(r); g_free(v); g_free(rs);
    place_tool(R.win);
    gtk_widget_show(R.win);
    gtk_window_present(GTK_WINDOW(R.win));
}

void pm_cut_forget(PmWin *w)
{
    if (C.src == w) {
        C.src = NULL;
        if (C.plot) { pm_plot_clear(C.plot); pm_plot_redraw(C.plot); }
    }
    if (R.src == w) R.src = NULL;
}

/* ======================= gráfico 3D ======================= */

static struct {
    GtkWidget *win, *area, *info, *zscale, *logz, *mode;
    float *z;              /* normalizado 0..1 */
    int gw, gh;
    double az, el, zoom;
    int dragging;
    double dx, dy;
    double vmin, vmax;
    float *raw;
} S;

typedef struct { float key; int i, j; } Quad;

static int cmp_quad(const void *a, const void *b)
{
    float x = ((const Quad *)a)->key, y = ((const Quad *)b)->key;
    return (x < y) - (x > y);
}

static void colormap(double t, double *r, double *g, double *b)
{
    /* Azul oscuro → cian → amarillo → blanco. */
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    if (A.night) { *r = 0.15 + 0.85 * t; *g = *b = 0; return; }
    if (t < 0.33) { double u = t / 0.33; *r = 0.05; *g = 0.1 + 0.6 * u; *b = 0.35 + 0.55 * u; }
    else if (t < 0.66) { double u = (t - 0.33) / 0.33; *r = 0.05 + 0.9 * u; *g = 0.7 + 0.25 * u; *b = 0.9 - 0.7 * u; }
    else { double u = (t - 0.66) / 0.34; *r = 0.95 + 0.05 * u; *g = 0.95 + 0.05 * u; *b = 0.2 + 0.8 * u; }
}

static void surface_norm(void)
{
    int log = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S.logz));
    double lo = S.vmin, hi = S.vmax;
    for (int k = 0; k < S.gw * S.gh; k++) {
        double v = S.raw[k];
        double t = (v - lo) / (hi - lo > 0 ? hi - lo : 1);
        if (!isfinite(t)) t = 0;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        if (log) t = log10(1 + 999 * t) / 3.0;
        S.z[k] = (float)t;
    }
}

static void surface_draw(cairo_t *cr, int W, int H)
{
    if (A.night) cairo_set_source_rgb(cr, 0.03, 0, 0); else cairo_set_source_rgb(cr, 0.12, 0.12, 0.14);
    cairo_paint(cr);
    if (!S.z) return;
    double zs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.zscale));
    int mesh = gtk_combo_box_get_active(GTK_COMBO_BOX(S.mode)) == 1;
    double az = S.az * M_PI / 180, el = S.el * M_PI / 180;
    double ca = cos(az), sa = sin(az), ce = cos(el), se = sin(el);
    double asp = (double)S.gh / S.gw, sc = MIN(W, H) * 0.75 * S.zoom, cx = W / 2.0, cy = H / 2.0 + H * 0.08;
    int gw = S.gw, gh = S.gh;
    float *px = g_new(float, (gsize)gw * gh), *py = g_new(float, (gsize)gw * gh), *pk = g_new(float, (gsize)gw * gh);
    for (int j = 0; j < gh; j++)
        for (int i = 0; i < gw; i++) {
            double X = (double)i / (gw - 1) - 0.5, Y = ((double)j / (gh - 1) - 0.5) * asp;
            double Z = S.z[j * gw + i] * 0.5 * zs;
            double xr = X * ca - Y * sa, yr = X * sa + Y * ca;
            px[j * gw + i] = (float)(cx + xr * sc);
            py[j * gw + i] = (float)(cy - (Z * ce + yr * se) * sc);
            pk[j * gw + i] = (float)(yr * ce - Z * se);
        }
    int nq = (gw - 1) * (gh - 1);
    Quad *q = g_new(Quad, nq);
    int k = 0;
    for (int j = 0; j < gh - 1; j++)
        for (int i = 0; i < gw - 1; i++) {
            q[k].i = i; q[k].j = j;
            q[k].key = (pk[j * gw + i] + pk[j * gw + i + 1] + pk[(j + 1) * gw + i] + pk[(j + 1) * gw + i + 1]) / 4;
            k++;
        }
    qsort(q, (size_t)nq, sizeof *q, cmp_quad);
    cairo_set_line_width(cr, 0.6);
    for (k = 0; k < nq; k++) {
        int i = q[k].i, j = q[k].j;
        int a = j * gw + i, b = a + 1, c = a + gw + 1, d = a + gw;
        cairo_move_to(cr, px[a], py[a]);
        cairo_line_to(cr, px[b], py[b]);
        cairo_line_to(cr, px[c], py[c]);
        cairo_line_to(cr, px[d], py[d]);
        cairo_close_path(cr);
        double t = (S.z[a] + S.z[b] + S.z[c] + S.z[d]) / 4, r, g, bb;
        colormap(t, &r, &g, &bb);
        if (mesh) {
            if (A.night) cairo_set_source_rgb(cr, 0.03, 0, 0); else cairo_set_source_rgb(cr, 0.12, 0.12, 0.14);
            cairo_fill_preserve(cr);
            cairo_set_source_rgb(cr, r, g, bb);
            cairo_stroke(cr);
        } else {
            /* Sombreado simple por la pendiente, para que se lea el relieve. */
            double sl = (S.z[b] - S.z[a] + S.z[c] - S.z[d]) * 2 * zs;
            double f = 0.85 + 0.15 * tanh(-sl * 4);
            cairo_set_source_rgb(cr, r * f, g * f, bb * f);
            if (gw <= 70) {
                cairo_fill_preserve(cr);
                cairo_set_source_rgba(cr, 0, 0, 0, 0.25);
                cairo_stroke(cr);
            } else cairo_fill(cr);
        }
    }
    g_free(q); g_free(px); g_free(py); g_free(pk);
}

static gboolean surface_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d)
{
    cairo_t *cr = gdk_cairo_create(wd->window);
    surface_draw(cr, wd->allocation.width, wd->allocation.height);
    cairo_destroy(cr);
    return TRUE;
}

static gboolean surface_press(GtkWidget *wd, GdkEventButton *ev, gpointer d)
{
    S.dragging = 1; S.dx = ev->x; S.dy = ev->y;
    return TRUE;
}
static gboolean surface_release(GtkWidget *wd, GdkEventButton *ev, gpointer d) { S.dragging = 0; return TRUE; }
static gboolean surface_motion(GtkWidget *wd, GdkEventMotion *ev, gpointer d)
{
    if (S.dragging) {
        S.az += (ev->x - S.dx) * 0.5;
        S.el = CLAMP(S.el + (ev->y - S.dy) * 0.4, 0, 90);
        S.dx = ev->x; S.dy = ev->y;
        gtk_widget_queue_draw(wd);
    }
    gdk_event_request_motions(ev);
    return TRUE;
}
static gboolean surface_scroll(GtkWidget *wd, GdkEventScroll *ev, gpointer d)
{
    if (ev->state & GDK_SHIFT_MASK) {
        double z = gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.zscale));
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(S.zscale), z * (ev->direction == GDK_SCROLL_UP ? 1.15 : 1 / 1.15));
    } else {
        S.zoom *= ev->direction == GDK_SCROLL_UP ? 1.12 : 1 / 1.12;
        S.zoom = CLAMP(S.zoom, 0.2, 8);
    }
    gtk_widget_queue_draw(wd);
    return TRUE;
}
static void surface_changed(GtkWidget *w, gpointer d)
{
    if (w == S.logz) surface_norm();
    gtk_widget_queue_draw(S.area);
}

static void surface_export(GtkButton *b, gpointer d)
{
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Exportar gráfico 3D (PNG)"), GTK_WINDOW(S.win),
        GTK_FILE_CHOOSER_ACTION_SAVE, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "superficie.png");
    if (A.last_dir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.last_dir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        int W = MAX(400, S.area->allocation.width), H = MAX(300, S.area->allocation.height);
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H);
        cairo_t *cr = cairo_create(s);
        surface_draw(cr, W, H);
        cairo_destroy(cr);
        if (cairo_surface_write_to_png(s, path) != CAIRO_STATUS_SUCCESS) pm_message(GTK_MESSAGE_ERROR, _("No se pudo guardar «%s»."), path);
        cairo_surface_destroy(s);
        g_free(path);
    }
    gtk_widget_destroy(fc);
}

static void surface_build(void)
{
    S.win = tool_window(_("Gráfico 3D — Photometria"), 640, 560);
    GtkWidget *vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(S.win), vb);
    S.area = gtk_drawing_area_new();
    gtk_widget_set_size_request(S.area, 400, 320);
    gtk_widget_add_events(S.area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK |
                          GDK_POINTER_MOTION_HINT_MASK | GDK_SCROLL_MASK);
    gtk_widget_set_tooltip_text(S.area, _("Arrastrar: girar · Rueda: acercar · Mayús+rueda: escala vertical"));
    g_signal_connect(S.area, "expose-event", G_CALLBACK(surface_expose), NULL);
    g_signal_connect(S.area, "button-press-event", G_CALLBACK(surface_press), NULL);
    g_signal_connect(S.area, "button-release-event", G_CALLBACK(surface_release), NULL);
    g_signal_connect(S.area, "motion-notify-event", G_CALLBACK(surface_motion), NULL);
    g_signal_connect(S.area, "scroll-event", G_CALLBACK(surface_scroll), NULL);
    gtk_box_pack_start(GTK_BOX(vb), S.area, TRUE, TRUE, 0);
    S.info = small_label();
    gtk_box_pack_start(GTK_BOX(vb), S.info, FALSE, FALSE, 0);
    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Escala vertical")), FALSE, FALSE, 0);
    S.zscale = gtk_spin_button_new_with_range(0.05, 20, 0.05);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(S.zscale), 2);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(S.zscale), 1);
    g_signal_connect(S.zscale, "value-changed", G_CALLBACK(surface_changed), NULL);
    gtk_box_pack_start(GTK_BOX(hb), S.zscale, FALSE, FALSE, 0);
    S.logz = gtk_check_button_new_with_label(_("Logarítmica"));
    g_signal_connect(S.logz, "toggled", G_CALLBACK(surface_changed), NULL);
    gtk_box_pack_start(GTK_BOX(hb), S.logz, FALSE, FALSE, 0);
    S.mode = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(S.mode), _("Superficie"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(S.mode), _("Malla"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(S.mode), 0);
    g_signal_connect(S.mode, "changed", G_CALLBACK(surface_changed), NULL);
    gtk_box_pack_start(GTK_BOX(hb), S.mode, FALSE, FALSE, 0);
    GtkWidget *ex = gtk_button_new_with_label(_("Exportar PNG…"));
    g_signal_connect(ex, "clicked", G_CALLBACK(surface_export), NULL);
    gtk_box_pack_end(GTK_BOX(hb), ex, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);
    gtk_widget_show_all(vb);
    S.az = 30; S.el = 35; S.zoom = 1;
}

void pm_surface_show(PmWin *w, double x0, double y0, double x1, double y1)
{
    if (!w) return;
    PmImage *img = w->doc->img;
    int ix0 = (int)floor(MIN(x0, x1)), ix1 = (int)ceil(MAX(x0, x1));
    int iy0 = (int)floor(MIN(y0, y1)), iy1 = (int)ceil(MAX(y0, y1));
    ix0 = MAX(0, ix0); iy0 = MAX(0, iy0);
    ix1 = MIN(img->w, ix1); iy1 = MIN(img->h, iy1);
    int aw = ix1 - ix0, ah = iy1 - iy0;
    if (aw < 3 || ah < 3) { pm_status(1, _("El área para el gráfico 3D es demasiado chica.")); return; }
    if (!S.win) surface_build();
    /* Hasta 110 puntos por lado: bloques promediados. */
    int f = (MAX(aw, ah) + 109) / 110;
    int gw = aw / f, gh = ah / f;
    if (gw < 2 || gh < 2) { gw = MAX(2, gw); gh = MAX(2, gh); }
    g_free(S.z); g_free(S.raw);
    S.z = g_new(float, (gsize)gw * gh);
    S.raw = g_new(float, (gsize)gw * gh);
    S.gw = gw; S.gh = gh;
    int c = ref_chan(img);
    S.vmin = INFINITY; S.vmax = -INFINITY;
    for (int j = 0; j < gh; j++)
        for (int i = 0; i < gw; i++) {
            double s = 0; int n = 0;
            for (int b = 0; b < f; b++)
                for (int a = 0; a < f; a++) {
                    float v = pm_image_get(img, c, ix0 + i * f + a, iy0 + j * f + b);
                    if (!isnan(v)) { s += v; n++; }
                }
            float v = n ? (float)(s / n) : NAN;
            S.raw[j * gw + i] = v;
            if (v < S.vmin) S.vmin = v;
            if (v > S.vmax) S.vmax = v;
        }
    surface_norm();
    char t[400], sz[64], blk[64] = "";
    pm_fmt_length(sz, sizeof sz, aw, img);
    if (f > 1) snprintf(blk, sizeof blk, _(" · promediado en bloques de %d×%d"), f, f);
    snprintf(t, sizeof t, _("%s · área (%d, %d)–(%d, %d), %d×%d px (%s de lado)%s\nMín %.6g · máx %.6g"),
             pm_image_name(img), ix0 + 1, iy0 + 1, ix1, iy1, aw, ah, sz, blk, S.vmin, S.vmax);
    gtk_label_set_text(GTK_LABEL(S.info), t);
    pm_log("surface3d", "file=%s x0=%d y0=%d x1=%d y1=%d", img->path ? img->path : "-", ix0 + 1, iy0 + 1, ix1, iy1);
    place_tool(S.win);
    gtk_widget_show(S.win);
    gtk_window_present(GTK_WINDOW(S.win));
    gtk_widget_queue_draw(S.area);
}

/* ======================= menú del botón derecho ======================= */

typedef struct { PmWin *w; double x, y; } Ctx;
static Ctx ctx;

static int ctx_ok(void) { return ctx.w && g_list_find(A.wins, ctx.w); }

static void m_radial(GtkMenuItem *i, gpointer d) { if (ctx_ok()) pm_radial_show(ctx.w, ctx.x, ctx.y); }
static void m_iso(GtkMenuItem *i, gpointer d) { if (ctx_ok()) pm_isophote_show(ctx.w, ctx.x, ctx.y); }
static void m_measure(GtkMenuItem *i, gpointer d)
{
    if (!ctx_ok()) return;
    ctx.w->cur_x = ctx.x; ctx.w->cur_y = ctx.y; ctx.w->cur_in = 1;
    pm_view_measure_at_cursor(ctx.w);
}
static void m_3d_here(GtkMenuItem *i, gpointer d)
{
    if (ctx_ok()) pm_surface_show(ctx.w, ctx.x - 32, ctx.y - 32, ctx.x + 32, ctx.y + 32);
}
static void m_3d_visible(GtkMenuItem *i, gpointer d)
{
    if (!ctx_ok()) return;
    PmWin *w = ctx.w;
    double ax, ay, bx, by;
    pm_view_to_image(w->doc->img, &w->view, 0, 0, &ax, &ay);
    pm_view_to_image(w->doc->img, &w->view, w->area->allocation.width, w->area->allocation.height, &bx, &by);
    pm_surface_show(w, ax, ay, bx, by);
}
static void m_cut_show(GtkMenuItem *i, gpointer d) { if (ctx_ok()) pm_cut_update(ctx.w); }
static void m_cut_clear(GtkMenuItem *i, gpointer d)
{
    if (!ctx_ok()) return;
    ctx.w->has_line = 0;
    pm_cut_forget(ctx.w);
    gtk_widget_queue_draw(ctx.w->area);
}
static void m_stats(GtkMenuItem *i, gpointer d)
{
    GtkAction *a = gtk_action_group_get_action(A.actions, "Stats");
    if (a) gtk_action_activate(a);
}

static GtkWidget *mitem(GtkWidget *menu, const char *label, GCallback cb, gboolean sens)
{
    GtkWidget *it = gtk_menu_item_new_with_mnemonic(label);
    if (cb) g_signal_connect(it, "activate", cb, NULL);
    gtk_widget_set_sensitive(it, sens);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    return it;
}

void pm_context_menu(PmWin *w, GdkEventButton *ev)
{
    ctx.w = w;
    ctx.x = w->cur_x;
    ctx.y = w->cur_y;
    GtkWidget *menu = gtk_menu_new();
    int in = w->cur_in;
    mitem(menu, _("_Perfil radial de la estrella"), G_CALLBACK(m_radial), in);
    mitem(menu, _("_Isofotas alrededor (O)"), G_CALLBACK(m_iso), in);
    mitem(menu, _("_Medir aquí (fijar)"), G_CALLBACK(m_measure), in);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    mitem(menu, _("Gráfico _3D alrededor (64×64)"), G_CALLBACK(m_3d_here), in);
    mitem(menu, _("Gráfico 3D de lo _visible"), G_CALLBACK(m_3d_visible), TRUE);
    mitem(menu, _("   (Mayús + arrastrar con el botón derecho: 3D de un rectángulo)"), NULL, FALSE);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    mitem(menu, _("Ver el _corte"), G_CALLBACK(m_cut_show), w->has_line);
    mitem(menu, _("_Borrar el corte"), G_CALLBACK(m_cut_clear), w->has_line);
    mitem(menu, _("   (arrastrar con el botón derecho: trazar un corte)"), NULL, FALSE);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    mitem(menu, _("_Estadística de la imagen"), G_CALLBACK(m_stats), TRUE);
    gtk_widget_show_all(menu);
    g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, ev ? ev->button : 0, ev ? ev->time : gtk_get_current_event_time());
}
