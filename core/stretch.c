/* Photometria — estiramiento para la vista (no toca los datos).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "stretch.h"
#include "stats.h"
#include "gettext.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

const char *pm_transfer_name(PmTransfer t)
{
    static const char *const n[] = { N_("Lineal"), N_("Raíz"), N_("Logarítmica"), N_("Asinh"), N_("Ecualización"),
                                        N_("Cuadrática"), N_("Potencia"), N_("Sinh") };
    return (t >= 0 && t < PM_TF_COUNT) ? n[t] : "?";
}

const char *pm_preset_name(PmPreset p)
{
    static const char *const n[] = { N_("Mín/Máx"), N_("Auto"), N_("Débil"), N_("Brillante"), N_("Planetario"), N_("Luna") };
    return (p >= 0 && p < PM_PRESET_COUNT) ? n[p] : "?";
}

void pm_display_default(PmDisplay *d)
{
    d->black = 0;
    d->white = 1;
    d->gamma = 1.0;
    d->transfer = PM_TF_LINEAR;
    d->invert = 0;
    d->cmap = PM_CMAP_GRAY;
}

const char *pm_cmap_name(PmColormap m)
{
    static const char *const n[] = { N_("Grises"), N_("Calor"), N_("Arcoíris"), "Viridis", "Cubehelix",
                                     N_("Frío"), N_("Divergente"), N_("Bandas") };
    return (m >= 0 && m < PM_CMAP_COUNT) ? n[m] : "?";
}

static void lerp_table(const unsigned char (*tb)[3], int n, double t, unsigned char rgb[3])
{
    double k = t * (n - 1);
    int i = (int)k;
    if (i >= n - 1) i = n - 2;
    double f = k - i;
    for (int c = 0; c < 3; c++) rgb[c] = (unsigned char)(tb[i][c] + f * (tb[i + 1][c] - tb[i][c]) + 0.5);
}

static unsigned char u8(double v)
{
    v = v * 255 + 0.5;
    return (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v);
}

void pm_cmap_color(PmColormap m, double t, unsigned char rgb[3])
{
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    switch (m) {
    case PM_CMAP_HEAT:
        rgb[0] = u8(3 * t); rgb[1] = u8(3 * t - 1); rgb[2] = u8(3 * t - 2);
        break;
    case PM_CMAP_COOL:
        rgb[0] = u8(3 * t - 2); rgb[1] = u8(3 * t - 1); rgb[2] = u8(3 * t);
        break;
    case PM_CMAP_RAINBOW: {
        static const unsigned char tb[][3] = { { 0, 0, 0 }, { 110, 0, 160 }, { 0, 0, 255 }, { 0, 200, 255 }, { 0, 220, 0 },
                                               { 255, 240, 0 }, { 255, 128, 0 }, { 255, 0, 0 }, { 255, 255, 255 } };
        lerp_table(tb, 9, t, rgb);
        break; }
    case PM_CMAP_VIRIDIS: {
        /* matplotlib «viridis» muestreado en 17 puntos */
        static const unsigned char tb[][3] = { {68,1,84}, {72,24,106}, {71,45,123}, {66,64,134}, {59,82,139}, {51,99,141},
            {44,114,142}, {38,130,142}, {33,145,140}, {31,160,136}, {40,174,128}, {63,188,115}, {94,201,98},
            {132,212,75}, {173,220,48}, {216,226,25}, {253,231,37} };
        lerp_table(tb, 17, t, rgb);
        break; }
    case PM_CMAP_CUBEHELIX: {
        /* Green (2011), parámetros por omisión: inicio 0.5, −1.5 vueltas, h 1, γ 1 */
        double phi = 2 * M_PI * (0.5 / 3 + 1 - 1.5 * t), a = t * (1 - t) / 2;
        double cp = cos(phi), sp = sin(phi);
        rgb[0] = u8(t + a * (-0.14861 * cp + 1.78277 * sp));
        rgb[1] = u8(t + a * (-0.29227 * cp - 0.90649 * sp));
        rgb[2] = u8(t + a * (1.97294 * cp));
        break; }
    case PM_CMAP_DIVERGING: {
        static const unsigned char tb[][3] = { { 5, 48, 97 }, { 67, 147, 195 }, { 247, 247, 247 }, { 214, 96, 77 }, { 103, 0, 31 } };
        lerp_table(tb, 5, t, rgb);
        break; }
    case PM_CMAP_BANDS: {
        static const unsigned char tb[][3] = { { 0, 0, 0 }, { 40, 0, 110 }, { 0, 0, 220 }, { 0, 140, 255 }, { 0, 210, 200 },
            { 0, 170, 0 }, { 120, 230, 0 }, { 255, 255, 0 }, { 255, 160, 0 }, { 255, 60, 0 }, { 200, 0, 0 }, { 255, 255, 255 } };
        int k = (int)(t * 12);
        if (k > 11) k = 11;
        memcpy(rgb, tb[k], 3);
        break; }
    default:
        rgb[0] = rgb[1] = rgb[2] = u8(t);
        break;
    }
}

double pm_transfer_eval(PmTransfer tf, double t)
{
    switch (tf) {
    case PM_TF_SQRT:   return sqrt(t);
    case PM_TF_LOG:    return log10(1 + 1000 * t) / 3.0004340774793188;   /* log10(1001) */
    case PM_TF_ASINH:  return asinh(10 * t) / 2.99822295029797;           /* asinh(10) */
    case PM_TF_SQUARE: return t * t;
    case PM_TF_POW:    return (pow(1000, t) - 1) / 999;
    case PM_TF_SINH:   return sinh(3 * t) / 10.017874927409903;           /* sinh(3) */
    default:           return t;
    }
}

static int ref_channel(const PmImage *img)
{
    return img->nchan == 3 ? 1 : 0;   /* verde en color */
}

int pm_preset_range(const PmImage *img, PmPreset p, double *black, double *white)
{
    int c = ref_channel(img);
    double b = NAN, w = NAN;
    PmStats st;

    switch (p) {
    case PM_PRESET_MINMAX:
        if (pm_stats_image(img, c, &st) == 0) { b = st.min; w = st.max; }
        break;
    case PM_PRESET_AUTO:
    case PM_PRESET_FAINT:
        if (pm_stats_image(img, c, &st) == 0) {
            double s = st.bg_sigma > 0 ? st.bg_sigma : (st.sigma > 0 ? st.sigma : 1);
            if (p == PM_PRESET_AUTO) { b = st.bg - 2 * s; w = st.bg + 10 * s; }
            else                     { b = st.bg - 1 * s; w = st.bg + 3 * s; }
            if (b < st.min) b = st.min;
            if (w > st.max) w = st.max;
        }
        break;
    default: {
        static const double pr[][2] = {
            [PM_PRESET_BRIGHT] = { 0.5, 99.95 },
            [PM_PRESET_PLANET] = { 1.0, 99.9 },
            [PM_PRESET_MOON]   = { 0.1, 99.99 },
        };
        if (p < 0 || p >= PM_PRESET_COUNT) return -1;
        double out[2];
        pm_percentiles(img, c, pr[p], out, 2);
        b = out[0]; w = out[1];
        break; }
    }
    if (!isfinite(b) || !isfinite(w)) return -1;
    if (w <= b) w = b + 1;
    *black = b;
    *white = w;
    return 0;
}

void pm_lut_build(PmLut *lut, const PmDisplay *d, const PmImage *img)
{
    double b = d->black, w = d->white;
    if (!(w > b)) w = b + 1e-6 * (fabs(b) + 1);
    lut->black = b;
    lut->white = w;
    double g = d->gamma > 0.01 ? d->gamma : 0.01;

    double cdf[PM_LUT_SIZE];
    int have_cdf = 0;
    if (d->transfer == PM_TF_HISTEQ && img) {
        unsigned *bins = malloc(sizeof(unsigned) * PM_LUT_SIZE);
        if (bins) {
            pm_histogram(img, ref_channel(img), b, w, bins, PM_LUT_SIZE);
            double tot = 0;
            for (int i = 0; i < PM_LUT_SIZE; i++) tot += bins[i];
            if (tot > 0) {
                double acc = 0;
                for (int i = 0; i < PM_LUT_SIZE; i++) { acc += bins[i]; cdf[i] = acc / tot; }
                have_cdf = 1;
            }
            free(bins);
        }
    }

    for (int i = 0; i < PM_LUT_SIZE; i++) {
        double t = (double)i / (PM_LUT_SIZE - 1), y;
        y = d->transfer == PM_TF_HISTEQ ? (have_cdf ? cdf[i] : t) : pm_transfer_eval(d->transfer, t);
        if (g != 1.0) y = pow(y, 1.0 / g);
        if (d->invert) y = 1 - y;
        int v = (int)(y * 255 + 0.5);
        lut->v[i] = (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
    lut->cmap = (d->cmap > 0 && d->cmap < PM_CMAP_COUNT) ? d->cmap : 0;
    if (lut->cmap)
        for (int i = 0; i < 256; i++) pm_cmap_color(lut->cmap, i / 255.0, lut->rgb[i]);
}

void pm_view_to_image(const PmImage *img, const PmView *v, double sx, double sy,
                      double *ix, double *iy)
{
    double dx = v->x0 + sx / v->zoom;
    double dy = v->y0 + sy / v->zoom;
    *ix = v->flip_x ? img->w - dx : dx;
    *iy = v->flip_y ? img->h - dy : dy;
}

void pm_image_to_view(const PmImage *img, const PmView *v, double ix, double iy,
                      double *sx, double *sy)
{
    double dx = v->flip_x ? img->w - ix : ix;
    double dy = v->flip_y ? img->h - iy : iy;
    *sx = (dx - v->x0) * v->zoom;
    *sy = (dy - v->y0) * v->zoom;
}

void pm_render_rgb(const PmImage *img, const PmLut *lut, const PmView *v,
                   unsigned char *out, int ow, int oh, int stride, unsigned bg)
{
    unsigned char br = (unsigned char)(bg >> 16), bgc = (unsigned char)(bg >> 8), bb = (unsigned char)bg;
    int *xs = malloc(sizeof(int) * (size_t)(ow > 0 ? ow : 1));
    if (!xs) return;
    for (int ox = 0; ox < ow; ox++) {
        double dx = v->x0 + (ox + 0.5) / v->zoom;
        int ix = (int)floor(v->flip_x ? img->w - dx : dx);
        xs[ox] = (ix >= 0 && ix < img->w) ? ix : -1;
    }
    size_t plane = (size_t)img->w * (size_t)img->h;
    for (int oy = 0; oy < oh; oy++) {
        unsigned char *p = out + (size_t)oy * (size_t)stride;
        double dy = v->y0 + (oy + 0.5) / v->zoom;
        int iy = (int)floor(v->flip_y ? img->h - dy : dy);
        if (iy < 0 || iy >= img->h) {
            for (int ox = 0; ox < ow; ox++) { *p++ = br; *p++ = bgc; *p++ = bb; }
            continue;
        }
        const float *row = img->data + (size_t)iy * (size_t)img->w;
        for (int ox = 0; ox < ow; ox++) {
            int ix = xs[ox];
            if (ix < 0) { *p++ = br; *p++ = bgc; *p++ = bb; continue; }
            unsigned char r, g, b;
            if (img->nchan == 3) {
                r = pm_lut_apply(lut, row[ix]);
                g = pm_lut_apply(lut, row[plane + (size_t)ix]);
                b = pm_lut_apply(lut, row[2 * plane + (size_t)ix]);
            } else if (lut->cmap) {
                const unsigned char *c = lut->rgb[pm_lut_apply(lut, row[ix])];
                r = c[0]; g = c[1]; b = c[2];
            } else {
                r = g = b = pm_lut_apply(lut, row[ix]);
            }
            if (v->night) {
                /* Visión nocturna: luminancia en el canal rojo. */
                r = (unsigned char)((r * 77 + g * 150 + b * 29) >> 8);
                g = b = 0;
            }
            *p++ = r; *p++ = g; *p++ = b;
        }
    }
    free(xs);
}
