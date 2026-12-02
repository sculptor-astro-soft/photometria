/* Photometria — filtros digitales clásicos.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "filter.h"
#include "stats.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *pm_filter_name(PmFilter f)
{
    static const char *const n[] = {
        N_("Gaussiano (paso bajo)"), N_("Media móvil"), N_("Mediana"), N_("Mínimo (erosión)"), N_("Máximo (dilatación)"),
        N_("Paso alto"), N_("Máscara de enfoque"), N_("Laplaciano"), N_("Sobel (bordes)"), N_("Kernel del usuario")
    };
    return (f >= 0 && f < PM_F_COUNT) ? n[f] : "?";
}

void pm_filter_defaults(PmFilterParams *p, PmFilter f)
{
    memset(p, 0, sizeof *p);
    p->type = f;
    p->sigma = (f == PM_F_HIGHPASS) ? 8.0 : (f == PM_F_UNSHARP) ? 2.0 : 1.5;
    p->size = 3;
    p->amount = 1.0;
    p->threshold = 0;
    p->normalize = 1;
}

void pm_filter_describe(const PmFilterParams *p, char *out, size_t len)
{
    switch (p->type) {
    case PM_F_GAUSS: case PM_F_HIGHPASS:
        snprintf(out, len, "%s sigma=%.2f", p->type == PM_F_GAUSS ? "gauss" : "pasoalto", p->sigma); break;
    case PM_F_BOX: snprintf(out, len, "media %dx%d", p->size, p->size); break;
    case PM_F_MEDIAN: snprintf(out, len, "mediana %dx%d", p->size, p->size); break;
    case PM_F_MIN: snprintf(out, len, "minimo %dx%d", p->size, p->size); break;
    case PM_F_MAX: snprintf(out, len, "maximo %dx%d", p->size, p->size); break;
    case PM_F_UNSHARP:
        snprintf(out, len, "enfoque sigma=%.2f cant=%.2f umbral=%.4g", p->sigma, p->amount, p->threshold); break;
    case PM_F_LAPLACE: snprintf(out, len, "laplaciano"); break;
    case PM_F_SOBEL: snprintf(out, len, "sobel"); break;
    case PM_F_KERNEL: snprintf(out, len, "kernel %dx%d%s", p->kw, p->kh, p->normalize ? " normalizado" : ""); break;
    default: snprintf(out, len, "?");
    }
}

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Convolución separable con un kernel 1D simétrico, normalizada por los
 * pesos de los píxeles válidos (NaN fuera). */
static int sep_conv(const float *in, float *out, int w, int h, const double *k, int r)
{
    float *tmp = malloc(sizeof(float) * (size_t)w * (size_t)h);
    if (!tmp) return -1;
    for (int y = 0; y < h; y++) {
        const float *row = in + (size_t)y * w;
        float *t = tmp + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            double s = 0, sw = 0;
            for (int j = -r; j <= r; j++) {
                float v = row[clampi(x + j, 0, w - 1)];
                if (isnan(v)) continue;
                s += k[j + r] * v;
                sw += k[j + r];
            }
            t[x] = sw > 0 ? (float)(s / sw) : NAN;
        }
    }
    for (int y = 0; y < h; y++) {
        float *o = out + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            double s = 0, sw = 0;
            for (int j = -r; j <= r; j++) {
                float v = tmp[(size_t)clampi(y + j, 0, h - 1) * w + x];
                if (isnan(v)) continue;
                s += k[j + r] * v;
                sw += k[j + r];
            }
            o[x] = sw > 0 ? (float)(s / sw) : NAN;
        }
    }
    free(tmp);
    return 0;
}

int pm_gauss_plane(const float *in, float *out, int w, int h, double sigma)
{
    if (sigma < 0.1) { memcpy(out, in, sizeof(float) * (size_t)w * h); return 0; }
    int r = (int)ceil(3.5 * sigma);
    if (r > 200) r = 200;
    double *k = malloc(sizeof(double) * (size_t)(2 * r + 1));
    if (!k) return -1;
    for (int j = -r; j <= r; j++) k[j + r] = exp(-0.5 * j * j / (sigma * sigma));
    int e = sep_conv(in, out, w, h, k, r);
    free(k);
    return e;
}

static int box_plane(const float *in, float *out, int w, int h, int size)
{
    int r = size / 2;
    double *k = malloc(sizeof(double) * (size_t)(2 * r + 1));
    if (!k) return -1;
    for (int j = 0; j <= 2 * r; j++) k[j] = 1;
    int e = sep_conv(in, out, w, h, k, r);
    free(k);
    return e;
}

/* Mínimo o máximo separable (ventana cuadrada). */
static int minmax_plane(const float *in, float *out, int w, int h, int size, int want_max)
{
    int r = size / 2;
    float *tmp = malloc(sizeof(float) * (size_t)w * h);
    if (!tmp) return -1;
    for (int pass = 0; pass < 2; pass++) {
        const float *src = pass == 0 ? in : tmp;
        float *dst = pass == 0 ? tmp : out;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                float best = NAN;
                for (int j = -r; j <= r; j++) {
                    float v = pass == 0 ? src[(size_t)y * w + clampi(x + j, 0, w - 1)]
                                        : src[(size_t)clampi(y + j, 0, h - 1) * w + x];
                    if (isnan(v)) continue;
                    if (isnan(best) || (want_max ? v > best : v < best)) best = v;
                }
                dst[(size_t)y * w + x] = best;
            }
    }
    free(tmp);
    return 0;
}

static int median_plane(const float *in, float *out, int w, int h, int size)
{
    int r = size / 2;
    float *buf = malloc(sizeof(float) * (size_t)size * size);
    if (!buf) return -1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            size_t n = 0;
            for (int j = -r; j <= r; j++) {
                const float *row = in + (size_t)clampi(y + j, 0, h - 1) * w;
                for (int i = -r; i <= r; i++) {
                    float v = row[clampi(x + i, 0, w - 1)];
                    if (!isnan(v)) buf[n++] = v;
                }
            }
            out[(size_t)y * w + x] = n ? (float)pm_median_inplace(buf, n) : NAN;
        }
    free(buf);
    return 0;
}

/* Convolución 2D general. Un vecino NaN se reemplaza por el centro. La fila
 * 0 del kernel es la de arriba en la pantalla (y más alta en la imagen). */
static void conv2d_plane(const float *in, float *out, int w, int h, const double *k, int kw, int kh,
                         double scale)
{
    int rx = kw / 2, ry = kh / 2;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float c = in[(size_t)y * w + x];
            if (isnan(c)) { out[(size_t)y * w + x] = NAN; continue; }
            double s = 0;
            for (int j = 0; j < kh; j++) {
                int yy = clampi(y + (ry - j), 0, h - 1);
                const float *row = in + (size_t)yy * w;
                for (int i = 0; i < kw; i++) {
                    float v = row[clampi(x + i - rx, 0, w - 1)];
                    if (isnan(v)) v = c;
                    s += k[j * kw + i] * v;
                }
            }
            out[(size_t)y * w + x] = (float)(s * scale);
        }
}

static void sobel_plane(const float *in, float *out, int w, int h)
{
    static const double gx[9] = { -1, 0, 1, -2, 0, 2, -1, 0, 1 };
    static const double gy[9] = { 1, 2, 1, 0, 0, 0, -1, -2, -1 };
    float *a = malloc(sizeof(float) * (size_t)w * h);
    if (!a) { memcpy(out, in, sizeof(float) * (size_t)w * h); return; }
    conv2d_plane(in, a, w, h, gx, 3, 3, 1);
    conv2d_plane(in, out, w, h, gy, 3, 3, 1);
    for (size_t i = 0; i < (size_t)w * h; i++) out[i] = hypotf(a[i], out[i]);
    free(a);
}

PmImage *pm_filter_apply(const PmImage *src, const PmFilterParams *p, char *msg, size_t len)
{
    if (msg && len) msg[0] = '\0';
    int size = p->size | 1;
    if ((p->type == PM_F_BOX || p->type == PM_F_MEDIAN || p->type == PM_F_MIN || p->type == PM_F_MAX) &&
        (size < 3 || size > 101)) {
        snprintf(msg, len, _("el tamaño de la ventana debe ser impar, entre 3 y 101"));
        return NULL;
    }
    if ((p->type == PM_F_GAUSS || p->type == PM_F_HIGHPASS || p->type == PM_F_UNSHARP) &&
        !(p->sigma > 0 && p->sigma <= 60)) {
        snprintf(msg, len, _("sigma debe estar entre 0 y 60 píxeles"));
        return NULL;
    }
    double kscale = 1;
    if (p->type == PM_F_KERNEL) {
        if (!p->kernel || p->kw < 1 || p->kh < 1 || !(p->kw & 1) || !(p->kh & 1) || p->kw > 31 || p->kh > 31) {
            snprintf(msg, len, _("el kernel debe tener lados impares de hasta 31"));
            return NULL;
        }
        if (p->normalize) {
            double s = 0;
            for (int i = 0; i < p->kw * p->kh; i++) s += p->kernel[i];
            if (fabs(s) > 1e-12) kscale = 1 / s;
        }
    }

    PmImage *dst = pm_image_new(src->w, src->h, src->nchan);
    if (!dst) { snprintf(msg, len, _("sin memoria")); return NULL; }
    pm_header_free(dst->hdr);
    dst->hdr = pm_header_copy(src->hdr);
    dst->src_bitpix = -32;
    int w = src->w, h = src->h;
    size_t n = (size_t)w * h;
    int err = 0;

    for (int c = 0; c < src->nchan && !err; c++) {
        const float *in = pm_plane(src, c);
        float *out = pm_plane(dst, c);
        switch (p->type) {
        case PM_F_GAUSS: err = pm_gauss_plane(in, out, w, h, p->sigma); break;
        case PM_F_BOX: err = box_plane(in, out, w, h, size); break;
        case PM_F_MEDIAN: err = median_plane(in, out, w, h, size); break;
        case PM_F_MIN: err = minmax_plane(in, out, w, h, size, 0); break;
        case PM_F_MAX: err = minmax_plane(in, out, w, h, size, 1); break;
        case PM_F_HIGHPASS:
            err = pm_gauss_plane(in, out, w, h, p->sigma);
            for (size_t i = 0; !err && i < n; i++) out[i] = in[i] - out[i];
            break;
        case PM_F_UNSHARP:
            err = pm_gauss_plane(in, out, w, h, p->sigma);
            for (size_t i = 0; !err && i < n; i++) {
                float d = in[i] - out[i];
                out[i] = fabsf(d) > p->threshold ? in[i] + (float)p->amount * d : in[i];
            }
            break;
        case PM_F_LAPLACE: {
            static const double k[9] = { 0, 1, 0, 1, -4, 1, 0, 1, 0 };
            conv2d_plane(in, out, w, h, k, 3, 3, 1);
            break; }
        case PM_F_SOBEL: sobel_plane(in, out, w, h); break;
        case PM_F_KERNEL: conv2d_plane(in, out, w, h, p->kernel, p->kw, p->kh, kscale); break;
        default: err = -1;
        }
    }
    if (err) {
        pm_image_free(dst);
        snprintf(msg, len, _("sin memoria para el filtro"));
        return NULL;
    }
    char d[128], hist[200];
    pm_filter_describe(p, d, sizeof d);
    snprintf(hist, sizeof hist, "Photometria: filtro %s", d);
    pm_header_add_history(dst->hdr, hist);
    dst->modified = 1;
    return dst;
}
