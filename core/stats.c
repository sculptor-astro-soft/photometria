/* Photometria — estadística de imagen (respeta NaN).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "stats.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SAMPLE 1000000

static int cmp_float(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

/* k-ésimo menor (algoritmo de Wirth), O(n) promedio. Al volver,
 * v[0..k-1] <= v[k] <= v[k+1..n-1]. */
static float select_k(float *v, size_t n, size_t kk)
{
    ptrdiff_t l = 0, m = (ptrdiff_t)n - 1, k = (ptrdiff_t)kk;
    while (l < m) {
        float x = v[k];
        ptrdiff_t i = l, j = m;
        do {
            while (v[i] < x) i++;
            while (x < v[j]) j--;
            if (i <= j) {
                float t = v[i]; v[i] = v[j]; v[j] = t;
                i++; j--;
            }
        } while (i <= j);
        if (j < k) l = i;
        if (k < i) m = j;
    }
    return v[k];
}

double pm_median_inplace(float *v, size_t n)
{
    if (n == 0) return NAN;
    if (n < 32) {
        qsort(v, n, sizeof *v, cmp_float);
        return n % 2 ? v[n / 2] : 0.5 * ((double)v[n / 2 - 1] + v[n / 2]);
    }
    float a = select_k(v, n, n / 2);
    if (n % 2) return a;
    /* El otro valor central es el máximo de la mitad inferior. */
    float b = v[0];
    for (size_t i = 1; i < n / 2; i++) if (v[i] > b) b = v[i];
    return 0.5 * ((double)a + b);
}

void pm_clipped_stats(float *v, size_t n, double kappa, int iters,
                      double *median, double *sigma, size_t *nused)
{
    /* El recorte usa la desviación absoluta mediana (MAD), que no se deja
     * arrastrar por las estrellas o el disco de un planeta; la σ que se
     * informa es la de los valores que quedan. */
    double med = NAN, sig = NAN;
    size_t m = n;
    float *dev = n ? malloc(n * sizeof *dev) : NULL;
    for (int it = 0; it < iters && m > 2 && dev; it++) {
        med = pm_median_inplace(v, m);
        for (size_t i = 0; i < m; i++) dev[i] = fabsf(v[i] - (float)med);
        double mad = 1.4826 * pm_median_inplace(dev, m);
        if (!(mad > 0)) break;
        double lo = med - kappa * mad, hi = med + kappa * mad;
        size_t k = 0;
        for (size_t i = 0; i < m; i++)
            if (v[i] >= lo && v[i] <= hi) v[k++] = v[i];
        if (k == m || k < 3) { m = k < 3 ? m : k; break; }
        m = k;
    }
    free(dev);
    if (m > 0) {
        double s = 0, s2 = 0;
        for (size_t i = 0; i < m; i++) { s += v[i]; s2 += (double)v[i] * v[i]; }
        double mean = s / (double)m;
        double var = s2 / (double)m - mean * mean;
        sig = var > 0 ? sqrt(var * (double)m / (double)(m > 1 ? m - 1 : 1)) : 0;
        med = pm_median_inplace(v, m);
    }
    if (median) *median = med;
    if (sigma) *sigma = sig;
    if (nused) *nused = m;
}

/* Muestra regular de hasta MAX_SAMPLE valores válidos de la región. */
static float *sample_region(const PmImage *img, int c, int x0, int y0, int x1, int y1,
                            size_t *n, int *sampled)
{
    size_t total = (size_t)(x1 - x0) * (size_t)(y1 - y0);
    size_t step = total > MAX_SAMPLE ? (total + MAX_SAMPLE - 1) / MAX_SAMPLE : 1;
    size_t cap = total / step + 1;
    float *v = malloc(cap * sizeof *v);
    if (!v) { *n = 0; return NULL; }
    const float *pl = pm_plane(img, c);
    size_t k = 0, idx = 0;
    int w = x1 - x0;
    for (size_t t = 0; t < total; t += step, idx++) {
        int yy = y0 + (int)(t / (size_t)w), xx = x0 + (int)(t % (size_t)w);
        float f = pl[(size_t)yy * (size_t)img->w + (size_t)xx];
        if (!isnan(f) && k < cap) v[k++] = f;
    }
    *n = k;
    *sampled = step > 1;
    return v;
}

static void clip_rect(const PmImage *img, int *x0, int *y0, int *x1, int *y1)
{
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
    if (*x1 > img->w) *x1 = img->w;
    if (*y1 > img->h) *y1 = img->h;
}

int pm_stats_region(const PmImage *img, int c, int x0, int y0, int x1, int y1, PmStats *st)
{
    memset(st, 0, sizeof *st);
    st->min = st->max = st->mean = st->sigma = st->median = st->bg = st->bg_sigma = NAN;
    if (c < 0 || c >= img->nchan) return -1;
    clip_rect(img, &x0, &y0, &x1, &y1);
    if (x1 <= x0 || y1 <= y0) return -1;

    const float *pl = pm_plane(img, c);
    double s = 0, s2 = 0, mn = INFINITY, mx = -INFINITY;
    size_t n = 0;
    for (int y = y0; y < y1; y++) {
        const float *row = pl + (size_t)y * (size_t)img->w;
        for (int x = x0; x < x1; x++) {
            float v = row[x];
            if (isnan(v)) continue;
            s += v; s2 += (double)v * v; n++;
            if (v < mn) mn = v;
            if (v > mx) mx = v;
        }
    }
    st->n = n;
    if (n == 0) return -1;
    st->min = mn;
    st->max = mx;
    st->mean = s / (double)n;
    double var = s2 / (double)n - st->mean * st->mean;
    st->sigma = var > 0 ? sqrt(var * (double)n / (double)(n > 1 ? n - 1 : 1)) : 0;

    size_t m;
    float *v = sample_region(img, c, x0, y0, x1, y1, &m, &st->sampled);
    if (v && m) {
        float *w = malloc(m * sizeof *w);
        if (w) {
            memcpy(w, v, m * sizeof *w);
            st->median = pm_median_inplace(w, m);
            free(w);
        }
        pm_clipped_stats(v, m, 3.0, 5, &st->bg, &st->bg_sigma, NULL);
    }
    free(v);
    return 0;
}

int pm_stats_image(const PmImage *img, int c, PmStats *st)
{
    return pm_stats_region(img, c, 0, 0, img->w, img->h, st);
}

void pm_percentiles(const PmImage *img, int c, const double *p, double *out, int np)
{
    size_t m;
    int sampled;
    for (int i = 0; i < np; i++) out[i] = NAN;
    if (c < 0 || c >= img->nchan) return;
    float *v = sample_region(img, c, 0, 0, img->w, img->h, &m, &sampled);
    if (!v) return;
    if (m) {
        qsort(v, m, sizeof *v, cmp_float);
        for (int i = 0; i < np; i++) {
            double q = p[i] / 100.0 * (double)(m - 1);
            if (q < 0) q = 0;
            if (q > (double)(m - 1)) q = (double)(m - 1);
            size_t a = (size_t)q;
            size_t b = a + 1 < m ? a + 1 : a;
            double f = q - (double)a;
            out[i] = v[a] * (1 - f) + v[b] * f;
        }
    }
    free(v);
}

double pm_percentile(const PmImage *img, int c, double p)
{
    double r;
    pm_percentiles(img, c, &p, &r, 1);
    return r;
}

void pm_histogram(const PmImage *img, int c, double lo, double hi, unsigned *bins, int n)
{
    memset(bins, 0, sizeof(unsigned) * (size_t)n);
    if (c < 0 || c >= img->nchan || !(hi > lo) || n <= 0) return;
    const float *pl = pm_plane(img, c);
    size_t npix = (size_t)img->w * (size_t)img->h;
    double scale = (double)n / (hi - lo);
    for (size_t i = 0; i < npix; i++) {
        float v = pl[i];
        if (!(v >= lo && v <= hi)) continue;     /* también descarta NaN */
        int b = (int)((v - lo) * scale);
        if (b >= n) b = n - 1;
        bins[b]++;
    }
}
