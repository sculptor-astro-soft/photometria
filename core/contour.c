/* Photometria — isofotas por cuadrados marchantes.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "contour.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

int pm_contour_levels(double bg, double sig, double peak, double kmin, int n, int lg, double *out)
{
    if (n < 1 || !isfinite(bg) || !isfinite(peak)) return 0;
    /* Fondo sin ruido (planetas y Luna apilados, con el cielo en cero):
     * el primer nivel queda a una milésima del pico. */
    if (!(sig > 0)) sig = (peak - bg) / 1000;
    if (!(sig > 0)) return 0;
    double lo = kmin * sig, hi = (peak - bg) * 0.95;
    if (!(hi > lo)) return 0;
    for (int i = 0; i < n; i++) {
        double t = n == 1 ? 0 : (double)i / (n - 1);
        out[i] = bg + (lg ? lo * pow(hi / lo, t) : lo + (hi - lo) * t);
    }
    return n;
}

int pm_contour_levels_range(double lo, double hi, int n, int spacing, double *out)
{
    if (n < 1 || !isfinite(lo) || !isfinite(hi) || !(hi > lo)) return 0;
    for (int i = 0; i < n; i++) {
        double t = n == 1 ? 0.5 : (double)i / (n - 1), f;
        switch (spacing) {
        case 1: f = (pow(1000, t) - 1) / 999; break;   /* inversa de la escala log de la vista */
        case 2: f = t * t; break;                       /* inversa de la raíz */
        default: f = t; break;
        }
        out[i] = lo + (hi - lo) * f;
    }
    return n;
}

static int cmp_d(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

int pm_contour_levels_parse(const char *s, double *out, int max)
{
    int n = 0;
    while (s && *s && n < max) {
        while (*s == ' ' || *s == ',' || *s == ';' || *s == '\t') s++;
        if (!*s) break;
        char *e;
        double v = strtod(s, &e);
        if (e == s) { s++; continue; }
        if (isfinite(v)) out[n++] = v;
        s = e;
    }
    qsort(out, (size_t)n, sizeof *out, cmp_d);
    int m = 0;
    for (int i = 0; i < n; i++) if (!m || out[i] != out[m - 1]) out[m++] = out[i];
    return m;
}

float *pm_contour_bin(const PmImage *img, int c, int x0, int y0, int x1, int y1, int k, int *bw, int *bh)
{
    if (k < 1) k = 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > img->w) x1 = img->w;
    if (y1 > img->h) y1 = img->h;
    int w = (x1 - x0) / k, h = (y1 - y0) / k;
    if (w < 2 || h < 2) return NULL;
    float *z = malloc(sizeof(float) * (size_t)w * h);
    if (!z) return NULL;
    const float *p = pm_plane(img, c);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            double s = 0;
            int n = 0;
            for (int y = y0 + j * k; y < y0 + (j + 1) * k; y++)
                for (int x = x0 + i * k; x < x0 + (i + 1) * k; x++) {
                    float v = p[(size_t)y * img->w + x];
                    if (!isnan(v)) { s += v; n++; }
                }
            z[(size_t)j * w + i] = n ? (float)(s / n) : NAN;
        }
    *bw = w;
    *bh = h;
    return z;
}

static int push(PmContours *c, float x0, float y0, float x1, float y1, int l)
{
    if (c->n == c->cap) {
        int cap = c->cap ? 2 * c->cap : 4096;
        float *xy = realloc(c->xy, sizeof(float) * 4 * (size_t)cap);
        if (!xy) return -1;
        c->xy = xy;
        unsigned char *lv = realloc(c->lev, (size_t)cap);
        if (!lv) return -1;
        c->lev = lv;
        c->cap = cap;
    }
    float *p = c->xy + 4 * (size_t)c->n;
    p[0] = x0; p[1] = y0; p[2] = x1; p[3] = y1;
    c->lev[c->n++] = (unsigned char)l;
    return 0;
}

void pm_contours_free(PmContours *c)
{
    free(c->xy);
    free(c->lev);
    memset(c, 0, sizeof *c);
}

/* Punto sobre la arista entre (xa,ya) con valor a y (xb,yb) con valor b. */
static void edge(double L, double a, double b, double xa, double ya, double xb, double yb, float *x, float *y)
{
    double t = (a == b) ? 0.5 : (L - a) / (b - a);
    *x = (float)(xa + t * (xb - xa));
    *y = (float)(ya + t * (yb - ya));
}

int pm_contours_grid(const float *z, int w, int h, double ox, double oy, const double *lev, int nlev, PmContours *out)
{
    for (int l = 0; l < nlev; l++) {
        double L = lev[l];
        for (int j = 0; j + 1 < h; j++)
            for (int i = 0; i + 1 < w; i++) {
                double a = z[(size_t)j * w + i], b = z[(size_t)j * w + i + 1];
                double c = z[(size_t)(j + 1) * w + i + 1], d = z[(size_t)(j + 1) * w + i];
                if (isnan(a) || isnan(b) || isnan(c) || isnan(d)) continue;
                int k = (a > L) | (b > L) << 1 | (c > L) << 2 | (d > L) << 3;
                if (k == 0 || k == 15) continue;
                double X = i + 0.5 + ox, Y = j + 0.5 + oy;
                float px[4], py[4];
                /* aristas: 0 abajo (a-b), 1 derecha (b-c), 2 arriba (d-c), 3 izquierda (a-d) */
                edge(L, a, b, X, Y, X + 1, Y, &px[0], &py[0]);
                edge(L, b, c, X + 1, Y, X + 1, Y + 1, &px[1], &py[1]);
                edge(L, d, c, X, Y + 1, X + 1, Y + 1, &px[2], &py[2]);
                edge(L, a, d, X, Y, X, Y + 1, &px[3], &py[3]);
                int e1 = -1, e2 = -1, e3 = -1, e4 = -1;
                switch (k) {
                case 1: case 14: e1 = 0; e2 = 3; break;
                case 2: case 13: e1 = 0; e2 = 1; break;
                case 3: case 12: e1 = 1; e2 = 3; break;
                case 4: case 11: e1 = 1; e2 = 2; break;
                case 6: case 9:  e1 = 0; e2 = 2; break;
                case 7: case 8:  e1 = 2; e2 = 3; break;
                case 5: case 10: {
                    /* punto de silla: decide el promedio del centro */
                    int high = (a + b + c + d) / 4 > L;
                    if ((k == 5) == high) { e1 = 0; e2 = 1; e3 = 2; e4 = 3; }
                    else { e1 = 0; e2 = 3; e3 = 1; e4 = 2; }
                    break; }
                }
                if (e1 >= 0 && push(out, px[e1], py[e1], px[e2], py[e2], l)) return -1;
                if (e3 >= 0 && push(out, px[e3], py[e3], px[e4], py[e4], l)) return -1;
            }
    }
    return 0;
}

int pm_contours(const PmImage *img, int c, int x0, int y0, int x1, int y1, const double *lev, int nlev, PmContours *out)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > img->w) x1 = img->w;
    if (y1 > img->h) y1 = img->h;
    int w = x1 - x0, h = y1 - y0;
    if (w < 2 || h < 2) return -1;
    float *z = malloc(sizeof(float) * (size_t)w * h);
    if (!z) return -1;
    const float *p = pm_plane(img, c);
    for (int j = 0; j < h; j++) memcpy(z + (size_t)j * w, p + (size_t)(y0 + j) * img->w + x0, sizeof(float) * (size_t)w);
    int r = pm_contours_grid(z, w, h, x0, y0, lev, nlev, out);
    free(z);
    return r;
}

PmImage *pm_isophote_bands(const PmImage *src, const double *lev, int nlev)
{
    PmImage *o = pm_image_new(src->w, src->h, src->nchan);
    if (!o) return NULL;
    pm_header_free(o->hdr);
    o->hdr = pm_header_copy(src->hdr);
    size_t np = (size_t)src->w * src->h;
    for (int c = 0; c < src->nchan; c++) {
        const float *s = pm_plane(src, c);
        float *d = (float *)pm_plane(o, c);
        for (size_t i = 0; i < np; i++) {
            float v = s[i];
            if (isnan(v)) { d[i] = NAN; continue; }
            int k = -1;
            for (int l = 0; l < nlev; l++) if (v > lev[l]) k = l;
            d[i] = k < 0 ? (float)(lev[0] - (nlev > 1 ? lev[1] - lev[0] : 1)) : (float)lev[k];
        }
    }
    return o;
}
