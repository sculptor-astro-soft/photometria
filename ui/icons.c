/* Photometria — íconos de la barra, dibujados con Cairo en una grilla de
 * 24×24 y rasterizados a 16, 20 y 24 px. Mismo estilo que Astrographia
 * (blink, alinear, placa y visión nocturna son los mismos dibujos).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"

#include <math.h>

GtkIconSize pm_toolbar_icon_size = GTK_ICON_SIZE_SMALL_TOOLBAR;

#define INK    0.1, 0.1, 0.15
#define GRAY   0.45, 0.45, 0.5
#define TITLE  0.25, 0.42, 0.75

/* Una ventana interna: marco, barra de título azul y fondo oscuro. */
static void win(cairo_t *cr, double x, double y, double w, double h, int filled)
{
    if (filled) {
        cairo_set_source_rgb(cr, 0.2, 0.2, 0.25);
        cairo_rectangle(cr, x, y, w, h);
        cairo_fill(cr);
    }
    cairo_set_source_rgb(cr, TITLE);
    cairo_rectangle(cr, x, y, w, 3);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, INK);
    cairo_set_line_width(cr, 1.1);
    cairo_rectangle(cr, x + 0.5, y + 0.5, w - 1, h - 1);
    cairo_stroke(cr);
}

static void star(cairo_t *cr, double x, double y, double r)
{
    cairo_new_path(cr);
    cairo_arc(cr, x, y, r, 0, 2 * M_PI);
    cairo_fill(cr);
}

static void icon_cascade(cairo_t *cr)
{
    win(cr, 1.5, 1.5, 13, 11, 1);
    win(cr, 5.5, 5.5, 13, 11, 1);
    win(cr, 9.5, 9.5, 13, 11, 1);
    cairo_set_source_rgb(cr, 1, 1, 1);
    star(cr, 16, 16, 1.3);
}

static void icon_tile(cairo_t *cr)
{
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) win(cr, 1.5 + i * 11, 2.5 + j * 10, 10, 9, 1);
    cairo_set_source_rgb(cr, 1, 1, 1);
    star(cr, 6.5, 8, 1);
    star(cr, 17.5, 8.5, 0.9);
    star(cr, 7, 17.5, 0.9);
    star(cr, 17, 18, 1.1);
}

static void icon_link(cairo_t *cr)
{
    cairo_set_line_width(cr, 2.2);
    cairo_set_source_rgb(cr, GRAY);
    for (int k = 0; k < 2; k++) {
        cairo_save(cr);
        cairo_translate(cr, k ? 15 : 9, k ? 9 : 15);
        cairo_rotate(cr, -M_PI / 4);
        double w = 11, r = 3;
        cairo_new_path(cr);
        cairo_arc(cr, -w / 2 + r, 0, r, M_PI / 2, 3 * M_PI / 2);
        cairo_arc(cr, w / 2 - r, 0, r, -M_PI / 2, M_PI / 2);
        cairo_close_path(cr);
        cairo_restore(cr);
        cairo_stroke(cr);
        cairo_set_source_rgb(cr, INK);
    }
}

/* Bias (gris), dark (negro) y flat (claro, con viñeteo). */
static void icon_calib(cairo_t *cr)
{
    cairo_set_line_width(cr, 1);
    cairo_set_source_rgb(cr, 0.6, 0.6, 0.62);
    cairo_rectangle(cr, 1.5, 1.5, 11, 11);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, INK);
    cairo_stroke(cr);
    cairo_set_source_rgb(cr, 0.08, 0.08, 0.1);
    cairo_rectangle(cr, 6.5, 6.5, 11, 11);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, 0.5, 0.5, 0.55);
    cairo_stroke(cr);
    cairo_pattern_t *g = cairo_pattern_create_radial(17, 17, 1, 17, 17, 8.5);
    cairo_pattern_add_color_stop_rgb(g, 0, 1, 1, 0.97);
    cairo_pattern_add_color_stop_rgb(g, 1, 0.68, 0.68, 0.72);
    cairo_rectangle(cr, 11.5, 11.5, 11, 11);
    cairo_set_source(cr, g);
    cairo_fill_preserve(cr);
    cairo_pattern_destroy(g);
    cairo_set_source_rgb(cr, INK);
    cairo_stroke(cr);
}

/* Igual que en Astrographia. */
static void icon_align(cairo_t *cr)
{
    cairo_set_line_width(cr, 1.3);
    cairo_set_source_rgb(cr, GRAY);
    cairo_rectangle(cr, 2.5, 2.5, 14, 12);
    cairo_stroke(cr);
    cairo_set_source_rgb(cr, INK);
    cairo_rectangle(cr, 7.5, 8.5, 14, 12);
    cairo_stroke(cr);
    cairo_move_to(cr, 4, 4);
    cairo_line_to(cr, 9, 10);
    cairo_stroke(cr);
    cairo_move_to(cr, 9, 10);
    cairo_line_to(cr, 5.5, 9.2);
    cairo_line_to(cr, 8.2, 6.5);
    cairo_close_path(cr);
    cairo_fill(cr);
    star(cr, 14.5, 14.5, 1.6);
}

/* Varias exposiciones apiladas en una: la del frente, con la estrella brillante. */
static void icon_combine(cairo_t *cr)
{
    cairo_set_line_width(cr, 1);
    cairo_set_source_rgb(cr, 0.55, 0.55, 0.6);
    for (int i = 0; i < 3; i++) {
        cairo_rectangle(cr, 1.5 + i * 2.5, 1.5 + i * 2.5, 14, 12);
        cairo_stroke(cr);
    }
    cairo_set_source_rgb(cr, 0.1, 0.1, 0.15);
    cairo_rectangle(cr, 8.5, 9.5, 14, 12);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, INK);
    cairo_stroke(cr);
    cairo_pattern_t *g = cairo_pattern_create_radial(15.5, 15.5, 0, 15.5, 15.5, 4.5);
    cairo_pattern_add_color_stop_rgba(g, 0, 1, 1, 1, 1);
    cairo_pattern_add_color_stop_rgba(g, 0.35, 1, 1, 0.9, 0.9);
    cairo_pattern_add_color_stop_rgba(g, 1, 1, 1, 1, 0);
    cairo_set_source(cr, g);
    star(cr, 15.5, 15.5, 4.5);
    cairo_pattern_destroy(g);
    cairo_set_source_rgb(cr, 1, 1, 1);
    star(cr, 11, 19, 0.7);
    star(cr, 20, 12, 0.6);
}

/* Blink de Astrographia: dos cuadros y la flecha. */
static void icon_blink(cairo_t *cr)
{
    cairo_set_line_width(cr, 1.2);
    cairo_set_source_rgb(cr, 0.55, 0.55, 0.6);
    cairo_rectangle(cr, 2.5, 6.5, 13, 11);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, INK);
    cairo_rectangle(cr, 8.5, 2.5, 13, 11);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, 0.6, 0.6, 0.65);
    cairo_stroke(cr);
    cairo_set_source_rgb(cr, 1, 1, 1);
    star(cr, 12, 6, 1);
    star(cr, 17, 10, 1.3);
    cairo_set_source_rgb(cr, 0.95, 0.5, 0.1);
    star(cr, 14.5, 8, 1.1);
    cairo_set_source_rgb(cr, INK);
    cairo_move_to(cr, 3, 20);
    cairo_line_to(cr, 21, 20);
    cairo_stroke(cr);
    cairo_move_to(cr, 21, 20);
    cairo_line_to(cr, 17.5, 17.8);
    cairo_line_to(cr, 17.5, 22.2);
    cairo_close_path(cr);
    cairo_fill(cr);
}

/* Placa de Astrographia: grilla y estrellas identificadas. */
static void icon_plate(cairo_t *cr)
{
    cairo_set_source_rgb(cr, 0.55, 0.6, 0.75);
    cairo_set_line_width(cr, 1);
    for (int i = 0; i < 4; i++) {
        double v = 3.5 + i * 5.7;
        cairo_move_to(cr, v, 2); cairo_line_to(cr, v, 22);
        cairo_move_to(cr, 2, v); cairo_line_to(cr, 22, v);
    }
    cairo_stroke(cr);
    double p[][3] = { { 7, 6, 1.8 }, { 16, 9, 1.4 }, { 10, 16, 2.2 }, { 19, 19, 1.2 } };
    cairo_set_source_rgb(cr, INK);
    for (int i = 0; i < 4; i++) star(cr, p[i][0], p[i][1], p[i][2]);
    cairo_set_source_rgb(cr, 0.2, 0.4, 0.9);
    cairo_set_line_width(cr, 1.4);
    for (int i = 0; i < 4; i++) {
        cairo_move_to(cr, p[i][0] - 4, p[i][1]); cairo_line_to(cr, p[i][0] + 4, p[i][1]);
        cairo_move_to(cr, p[i][0], p[i][1] - 4); cairo_line_to(cr, p[i][0], p[i][1] + 4);
    }
    cairo_stroke(cr);
}

/* Serie: tira de película con cuadros. */
static void icon_series(cairo_t *cr)
{
    cairo_set_source_rgb(cr, INK);
    cairo_rectangle(cr, 1, 5, 22, 14);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.85, 0.85, 0.85);
    for (int i = 0; i < 6; i++) {
        cairo_rectangle(cr, 2 + i * 3.6, 6, 1.8, 1.5);
        cairo_rectangle(cr, 2 + i * 3.6, 16.5, 1.8, 1.5);
    }
    cairo_fill(cr);
    for (int i = 0; i < 3; i++) {
        cairo_set_source_rgb(cr, 0.3, 0.32, 0.4);
        cairo_rectangle(cr, 2.5 + i * 6.7, 8.5, 5.6, 7);
        cairo_fill(cr);
        cairo_set_source_rgb(cr, 1, 1, 1);
        star(cr, 4.5 + i * 6.9, 11 + (i == 1 ? 1.5 : 0), 0.9);
    }
}

/* Perfil radial: la estrella y su curva. */
static void icon_seeing(cairo_t *cr)
{
    cairo_set_source_rgb(cr, GRAY);
    cairo_set_line_width(cr, 1);
    cairo_move_to(cr, 2, 21.5); cairo_line_to(cr, 22, 21.5);
    cairo_stroke(cr);
    cairo_set_source_rgb(cr, 0.95, 0.5, 0.1);
    cairo_set_line_width(cr, 1.6);
    for (int i = 0; i <= 40; i++) {
        double x = 2 + i * 0.5, u = (x - 12) / 3.2;
        double y = 21 - 17 * pow(1 + u * u, -2.5);
        if (i == 0) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);
    cairo_set_source_rgb(cr, TITLE);
    cairo_set_line_width(cr, 1.1);
    double dsh[2] = { 1.5, 1.2 };
    cairo_set_dash(cr, dsh, 2, 0);
    cairo_move_to(cr, 8.6, 12.5); cairo_line_to(cr, 15.4, 12.5);
    cairo_stroke(cr);
}

static void icon_night(cairo_t *cr)
{
    cairo_set_source_rgb(cr, 0.75, 0.05, 0.05);
    star(cr, 12, 12, 8.5);
    cairo_set_source_rgb(cr, 0.1, 0, 0);
    star(cr, 15.5, 9.5, 7);
}

static GdkPixbuf *render(void (*draw)(cairo_t *), int sz)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, sz, sz);
    cairo_t *cr = cairo_create(s);
    cairo_scale(cr, sz / 24.0, sz / 24.0);
    draw(cr);
    cairo_destroy(cr);
    cairo_surface_flush(s);
    /* ARGB32 premultiplicado → RGBA de GdkPixbuf, sin depender del orden de bytes. */
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, sz, sz);
    unsigned char *src = cairo_image_surface_get_data(s), *dst = gdk_pixbuf_get_pixels(pb);
    int ss = cairo_image_surface_get_stride(s), ds = gdk_pixbuf_get_rowstride(pb);
    for (int y = 0; y < sz; y++)
        for (int x = 0; x < sz; x++) {
            guint32 v = *(guint32 *)(src + y * ss + x * 4);
            unsigned a = v >> 24, r = (v >> 16) & 255, g = (v >> 8) & 255, b = v & 255;
            unsigned char *o = dst + y * ds + x * 4;
            o[0] = (unsigned char)(a ? r * 255 / a : 0);
            o[1] = (unsigned char)(a ? g * 255 / a : 0);
            o[2] = (unsigned char)(a ? b * 255 / a : 0);
            o[3] = (unsigned char)a;
        }
    cairo_surface_destroy(s);
    return pb;
}

void pm_icons_init(void)
{
    /* Un poco más chicos que los LARGE_TOOLBAR (24 px) de Astrographia. */
    pm_toolbar_icon_size = gtk_icon_size_from_name("sculptor-toolbar");
    if (pm_toolbar_icon_size == GTK_ICON_SIZE_INVALID)
        pm_toolbar_icon_size = gtk_icon_size_register("sculptor-toolbar", 20, 20);
    struct { const char *id; void (*draw)(cairo_t *); } I[] = {
        { "pm-cascade", icon_cascade }, { "pm-tile", icon_tile }, { "pm-link", icon_link },
        { "pm-calib", icon_calib }, { "pm-align", icon_align }, { "pm-combine", icon_combine },
        { "pm-blink", icon_blink }, { "pm-plate", icon_plate }, { "pm-seeing", icon_seeing }, { "pm-series", icon_series },
        { "pm-night", icon_night },
    };
    GtkIconFactory *fac = gtk_icon_factory_new();
    for (size_t i = 0; i < G_N_ELEMENTS(I); i++) {
        GtkIconSet *set = gtk_icon_set_new();
        static const int sizes[] = { 16, 20, 24 };
        for (int k = 0; k < 3; k++) {
            GdkPixbuf *pb = render(I[i].draw, sizes[k]);
            GtkIconSource *src = gtk_icon_source_new();
            gtk_icon_source_set_pixbuf(src, pb);
            gtk_icon_source_set_size(src, k == 0 ? GTK_ICON_SIZE_MENU : k == 1 ? pm_toolbar_icon_size : GTK_ICON_SIZE_LARGE_TOOLBAR);
            gtk_icon_source_set_size_wildcarded(src, k == 2);
            gtk_icon_set_add_source(set, src);
            gtk_icon_source_free(src);
            g_object_unref(pb);
        }
        gtk_icon_factory_add(fac, I[i].id, set);
        gtk_icon_set_unref(set);
    }
    gtk_icon_factory_add_default(fac);
    g_object_unref(fac);
}
