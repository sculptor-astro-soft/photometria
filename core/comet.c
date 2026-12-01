/* Photometria — filtros para cometas.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "comet.h"
#include "stats.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static PmImage *like(const PmImage *src)
{
    PmImage *o = pm_image_new(src->w, src->h, src->nchan);
    if (!o) return NULL;
    pm_header_free(o->hdr);
    o->hdr = pm_header_copy(src->hdr);
    return o;
}

/* Interpolación bilineal en coordenadas de memoria (centro del píxel en +0.5). */
static double bilin(const float *p, int w, int h, double x, double y)
{
    x -= 0.5; y -= 0.5;
    int i = (int)floor(x), j = (int)floor(y);
    if (i < 0 || j < 0 || i + 1 >= w || j + 1 >= h) return NAN;
    double fx = x - i, fy = y - j;
    const float *r0 = p + (size_t)j * w + i, *r1 = r0 + w;
    return (1 - fy) * ((1 - fx) * r0[0] + fx * r0[1]) + fy * ((1 - fx) * r1[0] + fx * r1[1]);
}

PmImage *pm_larson_sekanina(const PmImage *src, double cx, double cy, double dr, double dth)
{
    PmImage *o = like(src);
    if (!o) return NULL;
    double t = dth * M_PI / 180;
    for (int c = 0; c < src->nchan; c++) {
        const float *a = pm_plane(src, c);
        float *b = pm_plane(o, c);
        for (int y = 0; y < src->h; y++)
            for (int x = 0; x < src->w; x++) {
                double dx = x + 0.5 - cx, dy = y + 0.5 - cy, r = hypot(dx, dy), th = atan2(dy, dx);
                double r2 = r - dr;
                if (r2 < 0) r2 = 0;
                double v1 = bilin(a, src->w, src->h, cx + r2 * cos(th - t), cy + r2 * sin(th - t));
                double v2 = bilin(a, src->w, src->h, cx + r2 * cos(th + t), cy + r2 * sin(th + t));
                float v = a[(size_t)y * src->w + x];
                b[(size_t)y * src->w + x] = (isnan(v1) || isnan(v2) || isnan(v)) ? NAN : (float)(2 * v - v1 - v2);
            }
    }
    return o;
}

PmImage *pm_radial_rho(const PmImage *src, double cx, double cy, double bg)
{
    PmImage *o = like(src);
    if (!o) return NULL;
    for (int c = 0; c < src->nchan; c++) {
        const float *a = pm_plane(src, c);
        float *b = pm_plane(o, c);
        for (int y = 0; y < src->h; y++)
            for (int x = 0; x < src->w; x++) {
                double r = hypot(x + 0.5 - cx, y + 0.5 - cy);
                float v = a[(size_t)y * src->w + x];
                b[(size_t)y * src->w + x] = isnan(v) ? NAN : (float)((v - bg) * fmax(r, 0.5));
            }
    }
    return o;
}

PmImage *pm_azimuthal_div(const PmImage *src, double cx, double cy, double bg)
{
    PmImage *o = like(src);
    if (!o) return NULL;
    double rmax = 0;
    double corners[4][2] = { { 0, 0 }, { src->w, 0 }, { 0, src->h }, { src->w, src->h } };
    for (int k = 0; k < 4; k++) rmax = fmax(rmax, hypot(corners[k][0] - cx, corners[k][1] - cy));
    int nb = (int)(rmax * 2) + 2;
    size_t np = (size_t)src->w * src->h;
    int *bin = malloc(sizeof(int) * np), *cnt = calloc((size_t)nb, sizeof(int)), *start = malloc(sizeof(int) * (size_t)(nb + 1));
    float *vals = malloc(sizeof(float) * np), *prof = malloc(sizeof(float) * (size_t)nb);
    if (!bin || !cnt || !start || !vals || !prof) { free(bin); free(cnt); free(start); free(vals); free(prof); pm_image_free(o); return NULL; }
    for (int y = 0; y < src->h; y++)
        for (int x = 0; x < src->w; x++) {
            int k = (int)(hypot(x + 0.5 - cx, y + 0.5 - cy) * 2);
            bin[(size_t)y * src->w + x] = k;
            cnt[k]++;
        }
    for (int c = 0; c < src->nchan; c++) {
        const float *a = pm_plane(src, c);
        float *b = pm_plane(o, c);
        start[0] = 0;
        for (int k = 0; k < nb; k++) start[k + 1] = start[k] + cnt[k];
        int *fill = calloc((size_t)nb, sizeof(int));
        if (!fill) break;
        for (size_t i = 0; i < np; i++) {
            int k = bin[i];
            vals[start[k] + fill[k]++] = isnan(a[i]) ? NAN : a[i];
        }
        for (int k = 0; k < nb; k++) {
            /* mediana de los válidos del anillo */
            int m = 0;
            for (int q = start[k]; q < start[k] + fill[k]; q++) if (!isnan(vals[q])) vals[start[k] + m++] = vals[q];
            prof[k] = m ? (float)(pm_median_inplace(vals + start[k], (size_t)m) - bg) : NAN;
        }
        free(fill);
        for (size_t i = 0; i < np; i++) {
            float p = prof[bin[i]];
            b[i] = (isnan(a[i]) || !(fabsf(p) > 1e-6f)) ? NAN : (float)((a[i] - bg) / p);
        }
    }
    free(bin); free(cnt); free(start); free(vals); free(prof);
    return o;
}

void pm_bright_center(const PmImage *img, int c, double *x, double *y, int box)
{
    const float *p = pm_plane(img, c);
    int x0 = (int)*x - box, x1 = (int)*x + box, y0 = (int)*y - box, y1 = (int)*y + box;
    if (x0 < 1) x0 = 1;
    if (y0 < 1) y0 = 1;
    if (x1 > img->w - 2) x1 = img->w - 2;
    if (y1 > img->h - 2) y1 = img->h - 2;
    double best = -INFINITY;
    int bx = (int)*x, by = (int)*y;
    for (int j = y0; j <= y1; j++)
        for (int i = x0; i <= x1; i++) {
            double s = 0;
            for (int q = -1; q <= 1; q++)
                for (int r = -1; r <= 1; r++) { float v = p[(size_t)(j + q) * img->w + i + r]; if (!isnan(v)) s += v; }
            if (s > best) { best = s; bx = i; by = j; }
        }
    /* centroide 5×5 sobre el mínimo local */
    double sw = 0, sx = 0, sy = 0, mn = INFINITY;
    for (int q = -2; q <= 2; q++)
        for (int r = -2; r <= 2; r++) {
            int ii = bx + r, jj = by + q;
            if (ii < 0 || jj < 0 || ii >= img->w || jj >= img->h) continue;
            float v = p[(size_t)jj * img->w + ii];
            if (!isnan(v) && v < mn) mn = v;
        }
    for (int q = -2; q <= 2; q++)
        for (int r = -2; r <= 2; r++) {
            int ii = bx + r, jj = by + q;
            if (ii < 0 || jj < 0 || ii >= img->w || jj >= img->h) continue;
            float v = p[(size_t)jj * img->w + ii];
            if (isnan(v)) continue;
            double wv = v - mn;
            sw += wv; sx += wv * (ii + 0.5); sy += wv * (jj + 0.5);
        }
    if (sw > 0) { *x = sx / sw; *y = sy / sw; } else { *x = bx + 0.5; *y = by + 0.5; }
}
