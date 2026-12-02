/* Photometria — Richardson-Lucy con FFT.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "deconv.h"
#include "stats.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pm_deconv_defaults(PmDeconvParams *p)
{
    memset(p, 0, sizeof *p);
    p->psf = PM_PSF_GAUSS;
    p->fwhm = 3;
    p->beta = 3;
    p->star_box = 25;
    p->iterations = 20;
    p->bg = NAN;
}

/* ---------- FFT radix 2 ---------- */

static void fft1(float *d, int n, int inverse, const double *cw, const double *sw)
{
    /* inversión de bits */
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = d[2 * i]; d[2 * i] = d[2 * j]; d[2 * j] = t;
            t = d[2 * i + 1]; d[2 * i + 1] = d[2 * j + 1]; d[2 * j + 1] = t;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        int step = n / len;
        for (int i = 0; i < n; i += len)
            for (int k = 0; k < len / 2; k++) {
                double c = cw[k * step], s = inverse ? sw[k * step] : -sw[k * step];
                float *a = d + 2 * (i + k), *b = d + 2 * (i + k + len / 2);
                double br = b[0] * c - b[1] * s, bi = b[0] * s + b[1] * c;
                b[0] = (float)(a[0] - br); b[1] = (float)(a[1] - bi);
                a[0] = (float)(a[0] + br); a[1] = (float)(a[1] + bi);
            }
    }
}

int pm_fft2d(float *d, int nx, int ny, int inverse)
{
    int n = nx > ny ? nx : ny;
    double *cw = malloc(sizeof(double) * (size_t)n), *sw = malloc(sizeof(double) * (size_t)n);
    float *col = malloc(sizeof(float) * 2 * (size_t)ny);
    if (!cw || !sw || !col) { free(cw); free(sw); free(col); return -1; }
    for (int y = 0; y < ny; y++) {
        for (int k = 0; k < nx; k++) { cw[k] = cos(2 * M_PI * k / nx); sw[k] = sin(2 * M_PI * k / nx); }
        fft1(d + 2 * (size_t)y * nx, nx, inverse, cw, sw);
    }
    for (int k = 0; k < ny; k++) { cw[k] = cos(2 * M_PI * k / ny); sw[k] = sin(2 * M_PI * k / ny); }
    for (int x = 0; x < nx; x++) {
        for (int y = 0; y < ny; y++) { col[2 * y] = d[2 * ((size_t)y * nx + x)]; col[2 * y + 1] = d[2 * ((size_t)y * nx + x) + 1]; }
        fft1(col, ny, inverse, cw, sw);
        for (int y = 0; y < ny; y++) { d[2 * ((size_t)y * nx + x)] = col[2 * y]; d[2 * ((size_t)y * nx + x) + 1] = col[2 * y + 1]; }
    }
    if (inverse) {
        float s = 1.0f / ((float)nx * ny);
        for (size_t i = 0; i < 2 * (size_t)nx * ny; i++) d[i] *= s;
    }
    free(cw); free(sw); free(col);
    return 0;
}

static int pow2(int v) { int p = 1; while (p < v) p <<= 1; return p; }

/* Multiplica a por b (o por el conjugado de b) elemento a elemento. */
static void cmul(float *a, const float *b, size_t n, int conj)
{
    for (size_t i = 0; i < n; i++) {
        float ar = a[2 * i], ai = a[2 * i + 1], br = b[2 * i], bi = conj ? -b[2 * i + 1] : b[2 * i + 1];
        a[2 * i] = ar * br - ai * bi;
        a[2 * i + 1] = ar * bi + ai * br;
    }
}

PmImage *pm_richardson_lucy(const PmImage *src, const PmDeconvParams *p, PmDeconvProgress cb, void *cbd, char *msg, size_t len)
{
    int W = src->w, H = src->h;
    /* PSF en una caja impar. */
    int R;
    if (p->psf == PM_PSF_STAR) R = (p->star_box | 1) / 2;
    else R = (int)ceil((p->psf == PM_PSF_MOFFAT ? 6 : 3) * p->fwhm);
    if (R < 2) R = 2;
    if (R > 64) R = 64;
    int pw = 2 * R + 1;
    double *psf = calloc((size_t)pw * pw, sizeof(double));
    if (!psf) { snprintf(msg, len, _("sin memoria")); return NULL; }
    double sum = 0;
    int c0 = src->nchan == 3 ? 1 : 0;
    if (p->psf == PM_PSF_STAR) {
        /* La estrella, menos su fondo (mediana del borde de la caja), normalizada. */
        const float *pl = pm_plane(src, c0);
        int cx = (int)floor(p->sx), cy = (int)floor(p->sy);
        if (cx - R < 0 || cy - R < 0 || cx + R >= W || cy + R >= H) { free(psf); snprintf(msg, len, _("la estrella está muy cerca del borde")); return NULL; }
        float *edge = malloc(sizeof(float) * 4 * (size_t)pw);
        int ne = 0;
        for (int k = -R; k <= R; k++) {
            edge[ne++] = pl[(size_t)(cy - R) * W + cx + k];
            edge[ne++] = pl[(size_t)(cy + R) * W + cx + k];
            edge[ne++] = pl[(size_t)(cy + k) * W + cx - R];
            edge[ne++] = pl[(size_t)(cy + k) * W + cx + R];
        }
        double b0 = pm_median_inplace(edge, (size_t)ne);
        free(edge);
        for (int j = -R; j <= R; j++)
            for (int i = -R; i <= R; i++) {
                double v = pl[(size_t)(cy + j) * W + cx + i] - b0;
                if (!(v > 0) || hypot(i, j) > R) v = 0;
                psf[(j + R) * pw + i + R] = v;
                sum += v;
            }
    } else {
        double sg = p->fwhm / 2.35482, al = p->fwhm / (2 * sqrt(pow(2, 1 / p->beta) - 1));
        for (int j = -R; j <= R; j++)
            for (int i = -R; i <= R; i++) {
                double r2 = i * i + j * j, v;
                if (p->psf == PM_PSF_MOFFAT) v = pow(1 + r2 / (al * al), -p->beta);
                else v = exp(-r2 / (2 * sg * sg));
                psf[(j + R) * pw + i + R] = v;
                sum += v;
            }
    }
    if (!(sum > 0)) { free(psf); snprintf(msg, len, _("la PSF quedó vacía")); return NULL; }
    for (int i = 0; i < pw * pw; i++) psf[i] /= sum;

    int nx = pow2(W + 2 * R), ny = pow2(H + 2 * R);
    size_t N = (size_t)nx * ny;
    if (N > (size_t)8192 * 8192) { free(psf); snprintf(msg, len, _("la imagen es demasiado grande")); return NULL; }
    float *P = calloc(2 * N, sizeof(float)), *U = malloc(sizeof(float) * 2 * N), *T = malloc(sizeof(float) * 2 * N);
    float *D = malloc(sizeof(float) * N), *u = malloc(sizeof(float) * N);
    PmImage *out = pm_image_new(W, H, src->nchan);
    if (!P || !U || !T || !D || !u || !out) {
        free(P); free(U); free(T); free(D); free(u); free(psf); pm_image_free(out);
        snprintf(msg, len, _("sin memoria (%zu MB)"), 20 * N / 1048576);
        return NULL;
    }
    pm_header_free(out->hdr);
    out->hdr = pm_header_copy(src->hdr);
    /* PSF centrada en (0, 0), con la vuelta circular. */
    for (int j = -R; j <= R; j++)
        for (int i = -R; i <= R; i++) {
            size_t k = (size_t)((j + ny) % ny) * nx + (size_t)((i + nx) % nx);
            P[2 * k] = (float)psf[(j + R) * pw + i + R];
        }
    free(psf);
    pm_fft2d(P, nx, ny, 0);
    int ret = 0;
    for (int c = 0; c < src->nchan && !ret; c++) {
        const float *s = pm_plane(src, c);
        PmStats st;
        pm_stats_image(src, c, &st);
        double b = isfinite(p->bg) ? p->bg : st.bg;
        double floor_v = 1e-3 * (st.bg_sigma > 0 ? st.bg_sigma : 1);
        /* Datos con márgenes de al menos R a cada lado (el borde se repite): el
         * salto de la vuelta circular queda lejos de la imagen. */
        for (int y = 0; y < ny; y++)
            for (int x = 0; x < nx; x++) {
                int sx = x - R, sy = y - R;
                if (sx < 0) sx = 0;
                if (sy < 0) sy = 0;
                if (sx >= W) sx = W - 1;
                if (sy >= H) sy = H - 1;
                float v = s[(size_t)sy * W + sx];
                if (isnan(v)) v = (float)b;
                D[(size_t)y * nx + x] = v > 0 ? v : 0;
                double u0 = v - b;
                u[(size_t)y * nx + x] = (float)(u0 > floor_v ? u0 : floor_v);
            }
        for (int it = 0; it < p->iterations; it++) {
            if (cb && cb(it + c * p->iterations, p->iterations * src->nchan, cbd)) { ret = -1; snprintf(msg, len, "cancelado"); break; }
            for (size_t i = 0; i < N; i++) { U[2 * i] = u[i]; U[2 * i + 1] = 0; }
            pm_fft2d(U, nx, ny, 0);
            cmul(U, P, N, 0);
            pm_fft2d(U, nx, ny, 1);                          /* P ⊛ u */
            for (size_t i = 0; i < N; i++) {
                double m = U[2 * i] + b;
                T[2 * i] = (float)(m > 1e-12 ? D[i] / m : 1);
                T[2 * i + 1] = 0;
            }
            pm_fft2d(T, nx, ny, 0);
            cmul(T, P, N, 1);
            pm_fft2d(T, nx, ny, 1);                          /* Pᵀ ⊛ cociente */
            for (size_t i = 0; i < N; i++) {
                double v = u[i] * T[2 * i];
                u[i] = (float)(v > floor_v ? v : floor_v);
            }
        }
        float *o = pm_plane(out, c);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                float v = s[(size_t)y * W + x];
                o[(size_t)y * W + x] = isnan(v) ? NAN : (float)(u[(size_t)(y + R) * nx + x + R] + b);
            }
    }
    free(P); free(U); free(T); free(D); free(u);
    if (ret) { pm_image_free(out); return NULL; }
    return out;
}
