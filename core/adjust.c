/* Photometria — ajustes que cambian los datos (ver adjust.h).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "adjust.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EQ_BINS 4096
#define CL_BINS 256

const char *pm_scale_name(PmScale s)
{
    static const char *const n[] = { N_("Lineal"), N_("Logarítmica"), N_("Potencia (raíz)"), N_("Exponencial"), N_("Asinh"),
                                     N_("Tonos medios (MTF)"), N_("Ecualización"), N_("Ecualización adaptativa (CLAHE)") };
    return (s >= 0 && s < PM_SCALE_COUNT) ? n[s] : "?";
}

double pm_scale_default_param(PmScale s)
{
    switch (s) {
    case PM_SCALE_LOG: return 100;
    case PM_SCALE_POWER: return 2;
    case PM_SCALE_EXP: return 3;
    case PM_SCALE_ASINH: return 10;
    case PM_SCALE_MTF: return 0.25;
    case PM_SCALE_CLAHE: return 2.5;
    default: return 0;
    }
}

const char *pm_scale_param_name(PmScale s)
{
    switch (s) {
    case PM_SCALE_LOG: return N_("Intensidad a");
    case PM_SCALE_POWER: return N_("Exponente p");
    case PM_SCALE_EXP: return N_("Intensidad k");
    case PM_SCALE_ASINH: return N_("Intensidad β");
    case PM_SCALE_MTF: return N_("Tono medio m");
    case PM_SCALE_CLAHE: return N_("Límite de contraste");
    default: return NULL;
    }
}

void pm_tone_identity(PmToneCurve *c)
{
    c->n = 2;
    c->x[0] = 0; c->y[0] = 0;
    c->x[1] = 1; c->y[1] = 1;
}

int pm_tone_is_identity(const PmToneCurve *c)
{
    if (c->n < 2) return 1;
    for (int i = 0; i < c->n; i++) if (fabs(c->x[i] - c->y[i]) > 1e-9) return 0;
    return 1;
}

void pm_adjust_defaults(PmAdjust *a)
{
    memset(a, 0, sizeof *a);
    a->lo = 0; a->hi = 1;
    a->scale = PM_SCALE_LINEAR;
    a->clahe_tiles = 8;
    a->clahe_clip = 2.5;
    a->gamma = 1;
    a->out_black = 0; a->out_white = 1;
    for (int i = 0; i < 4; i++) pm_tone_identity(&a->curve[i]);
    a->contrast = 1;
    a->balance[0] = a->balance[1] = a->balance[2] = 1;
    a->saturation = 1;
    a->preserve_color = 1;
}

/* Cúbica monótona por tramos (Fritsch y Carlson 1980): no oscila ni se da vuelta. */
double pm_tone_eval(const PmToneCurve *c, int linear, double x)
{
    int n = c->n;
    if (n < 2) return x;
    if (x <= c->x[0]) return c->y[0];
    if (x >= c->x[n - 1]) return c->y[n - 1];
    int k = 0;
    while (k < n - 2 && x > c->x[k + 1]) k++;
    double h = c->x[k + 1] - c->x[k];
    if (!(h > 0)) return c->y[k + 1];
    double t = (x - c->x[k]) / h, y0 = c->y[k], y1 = c->y[k + 1];
    if (linear) return y0 + t * (y1 - y0);
    /* pendientes */
    double d[PM_CURVE_MAX], m[PM_CURVE_MAX];
    for (int i = 0; i < n - 1; i++) {
        double hh = c->x[i + 1] - c->x[i];
        d[i] = hh > 0 ? (c->y[i + 1] - c->y[i]) / hh : 0;
    }
    m[0] = d[0];
    m[n - 1] = d[n - 2];
    for (int i = 1; i < n - 1; i++) m[i] = d[i - 1] * d[i] <= 0 ? 0 : (d[i - 1] + d[i]) / 2;
    for (int i = 0; i < n - 1; i++) {
        if (d[i] == 0) { m[i] = m[i + 1] = 0; continue; }
        double a = m[i] / d[i], b = m[i + 1] / d[i], s = a * a + b * b;
        if (s > 9) { double tau = 3 / sqrt(s); m[i] = tau * a * d[i]; m[i + 1] = tau * b * d[i]; }
    }
    double t2 = t * t, t3 = t2 * t;
    double v = (2 * t3 - 3 * t2 + 1) * y0 + (t3 - 2 * t2 + t) * h * m[k] + (-2 * t3 + 3 * t2) * y1 + (t3 - t2) * h * m[k + 1];
    return v;
}

double pm_scale_eval(PmScale s, double p, double t)
{
    switch (s) {
    case PM_SCALE_LOG: return p > 0 ? log1p(p * t) / log1p(p) : t;
    case PM_SCALE_POWER: return p > 0 ? pow(t, 1 / p) : t;
    case PM_SCALE_EXP: return fabs(p) > 1e-9 ? expm1(p * t) / expm1(p) : t;
    case PM_SCALE_ASINH: return p > 0 ? asinh(p * t) / asinh(p) : t;
    case PM_SCALE_MTF:
        if (!(p > 0 && p < 1)) return t;
        if (t <= 0) return 0;
        if (t >= 1) return 1;
        return (p - 1) * t / ((2 * p - 1) * t - p);
    default: return t;
    }
}

static double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* Ecualización global: tabla t → F(t) con la distribución de los píxeles. */
static int histeq_map(const float *t, size_t n, double *map)
{
    unsigned *h = calloc(EQ_BINS, sizeof *h);
    if (!h) return -1;
    size_t tot = 0;
    for (size_t i = 0; i < n; i++)
        if (!isnan(t[i])) { h[(int)(t[i] * (EQ_BINS - 1) + 0.5)]++; tot++; }
    double acc = 0;
    for (int b = 0; b < EQ_BINS; b++) { acc += h[b]; map[b] = tot ? acc / tot : (double)b / (EQ_BINS - 1); }
    free(h);
    return 0;
}

/* CLAHE (Zuiderveld 1994): ecualización por celdas con el histograma
 * recortado, y mezcla bilineal entre las tablas de las cuatro celdas vecinas. */
static int clahe(float *t, int w, int h, int tiles, double clip)
{
    if (tiles < 1) tiles = 1;
    int tx = tiles, ty = tiles;
    double tw = (double)w / tx, th = (double)h / ty;
    float *map = malloc(sizeof(float) * (size_t)tx * ty * CL_BINS);
    unsigned *hist = malloc(sizeof(unsigned) * CL_BINS);
    if (!map || !hist) { free(map); free(hist); return -1; }
    for (int j = 0; j < ty; j++)
        for (int i = 0; i < tx; i++) {
            memset(hist, 0, sizeof(unsigned) * CL_BINS);
            int x0 = (int)(i * tw), x1 = (int)((i + 1) * tw), y0 = (int)(j * th), y1 = (int)((j + 1) * th);
            size_t n = 0;
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++) {
                    float v = t[(size_t)y * w + x];
                    if (!isnan(v)) { hist[(int)(v * (CL_BINS - 1) + 0.5)]++; n++; }
                }
            float *m = map + ((size_t)j * tx + i) * CL_BINS;
            if (!n) { for (int b = 0; b < CL_BINS; b++) m[b] = (float)b / (CL_BINS - 1); continue; }
            double lim = clip > 0 ? fmax(1, clip * (double)n / CL_BINS) : 1e300, excess = 0;
            double hd[CL_BINS];
            for (int b = 0; b < CL_BINS; b++) {
                hd[b] = hist[b];
                if (hd[b] > lim) { excess += hd[b] - lim; hd[b] = lim; }
            }
            double add = excess / CL_BINS, acc = 0;
            for (int b = 0; b < CL_BINS; b++) { acc += hd[b] + add; m[b] = (float)(acc / n); }
        }
    for (int y = 0; y < h; y++) {
        double gy = (y + 0.5) / th - 0.5;
        int j0 = (int)floor(gy);
        double fy = gy - j0;
        if (j0 < 0) { j0 = 0; fy = 0; }
        int j1 = j0 + 1;
        if (j1 >= ty) { j1 = ty - 1; if (j0 >= ty) j0 = ty - 1; fy = j0 == j1 ? 0 : fy; }
        for (int x = 0; x < w; x++) {
            float *p = t + (size_t)y * w + x;
            if (isnan(*p)) continue;
            double gx = (x + 0.5) / tw - 0.5;
            int i0 = (int)floor(gx);
            double fx = gx - i0;
            if (i0 < 0) { i0 = 0; fx = 0; }
            int i1 = i0 + 1;
            if (i1 >= tx) { i1 = tx - 1; if (i0 >= tx) i0 = tx - 1; fx = i0 == i1 ? 0 : fx; }
            int b = (int)(*p * (CL_BINS - 1) + 0.5);
            double v00 = map[((size_t)j0 * tx + i0) * CL_BINS + b], v10 = map[((size_t)j0 * tx + i1) * CL_BINS + b];
            double v01 = map[((size_t)j1 * tx + i0) * CL_BINS + b], v11 = map[((size_t)j1 * tx + i1) * CL_BINS + b];
            *p = (float)((1 - fy) * ((1 - fx) * v00 + fx * v10) + fy * ((1 - fx) * v01 + fx * v11));
        }
    }
    free(map);
    free(hist);
    return 0;
}

/* Escala (y ecualizaciones) sobre un plano de t en [0, 1]. */
static int scale_plane(float *t, int w, int h, const PmAdjust *a)
{
    size_t n = (size_t)w * h;
    if (a->scale == PM_SCALE_HISTEQ) {
        double *map = malloc(sizeof(double) * EQ_BINS);
        if (!map || histeq_map(t, n, map)) { free(map); return -1; }
        for (size_t i = 0; i < n; i++) if (!isnan(t[i])) t[i] = (float)map[(int)(t[i] * (EQ_BINS - 1) + 0.5)];
        free(map);
        return 0;
    }
    if (a->scale == PM_SCALE_CLAHE) return clahe(t, w, h, a->clahe_tiles, a->sparam > 0 ? a->sparam : a->clahe_clip);
    if (a->scale == PM_SCALE_LINEAR) return 0;
    for (size_t i = 0; i < n; i++) if (!isnan(t[i])) t[i] = (float)pm_scale_eval((PmScale)a->scale, a->sparam, t[i]);
    return 0;
}

PmImage *pm_adjust_apply(const PmImage *src, const PmAdjust *a, char *msg, size_t len)
{
    if (msg && len) msg[0] = '\0';
    double lo = a->lo, hi = a->hi;
    if (!(hi > lo)) { snprintf(msg, len, "%s", _("El blanco tiene que ser mayor que el negro.")); return NULL; }
    PmImage *out = pm_image_copy(src);
    if (!out) { snprintf(msg, len, "%s", _("Sin memoria.")); return NULL; }
    int w = src->w, h = src->h, nc = src->nchan;
    size_t n = (size_t)w * h;
    float *T[3];
    for (int c = 0; c < nc; c++) {
        T[c] = pm_plane(out, c);
        for (size_t i = 0; i < n; i++) if (!isnan(T[c][i])) T[c][i] = (float)clamp01((T[c][i] - lo) / (hi - lo));
    }
    /* 1. escala: sobre la luminancia (conserva el color) o canal por canal */
    if (a->scale != PM_SCALE_LINEAR) {
        if (nc == 3 && a->preserve_color) {
            float *L = malloc(sizeof(float) * n), *L0 = malloc(sizeof(float) * n);
            if (!L || !L0) { free(L); free(L0); pm_image_free(out); snprintf(msg, len, "%s", _("Sin memoria.")); return NULL; }
            for (size_t i = 0; i < n; i++) {
                float r = T[0][i], g = T[1][i], b = T[2][i];
                L[i] = isnan(r) || isnan(g) || isnan(b) ? NAN : (float)(0.2126 * r + 0.7152 * g + 0.0722 * b);
                L0[i] = L[i];
            }
            if (scale_plane(L, w, h, a)) { free(L); free(L0); pm_image_free(out); snprintf(msg, len, "%s", _("Sin memoria.")); return NULL; }
            for (size_t i = 0; i < n; i++) {
                if (isnan(L[i])) continue;
                if (L0[i] > 1e-7) {
                    double k = L[i] / L0[i], mx = 0;
                    for (int c = 0; c < 3; c++) mx = fmax(mx, T[c][i] * k);
                    if (mx > 1) k /= mx;   /* sin quemar un canal: se conserva el tono */
                    for (int c = 0; c < 3; c++) T[c][i] = (float)(T[c][i] * k);
                } else for (int c = 0; c < 3; c++) T[c][i] = L[i];
            }
            free(L);
            free(L0);
        } else
            for (int c = 0; c < nc; c++)
                if (scale_plane(T[c], w, h, a)) { pm_image_free(out); snprintf(msg, len, "%s", _("Sin memoria.")); return NULL; }
    }
    /* 2 a 5: gamma, niveles de salida, curvas, color */
    double g = a->gamma > 0.01 ? a->gamma : 1;
    int curv0 = !pm_tone_is_identity(&a->curve[0]);
    int curvc[3] = { 0 };
    for (int c = 0; c < 3; c++) curvc[c] = nc == 3 && !pm_tone_is_identity(&a->curve[c + 1]);
    double ob = a->out_black, ow = a->out_white;
    for (size_t i = 0; i < n; i++) {
        double v[3];
        int bad = 0;
        for (int c = 0; c < nc; c++) { v[c] = T[c][i]; if (isnan(v[c])) bad = 1; }
        if (bad) continue;
        for (int c = 0; c < nc; c++) {
            double t = v[c];
            if (g != 1) t = pow(t, 1 / g);
            t = ob + t * (ow - ob);
            if (curv0) t = pm_tone_eval(&a->curve[0], a->curve_linear, t);
            if (nc == 3 && curvc[c]) t = pm_tone_eval(&a->curve[c + 1], a->curve_linear, t);
            t = (t - 0.5) * a->contrast + 0.5 + a->brightness;
            if (nc == 3) t *= a->balance[c];
            v[c] = t;
        }
        if (nc == 3 && a->saturation != 1) {
            double L = 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2];
            for (int c = 0; c < 3; c++) v[c] = L + a->saturation * (v[c] - L);
        }
        for (int c = 0; c < nc; c++) T[c][i] = (float)clamp01(v[c]);
    }
    /* 6. unidades de salida */
    double o0 = a->out_units == 0 ? lo : 0, o1 = a->out_units == 0 ? hi : a->out_units == 2 ? 65535 : 1;
    for (int c = 0; c < nc; c++)
        for (size_t i = 0; i < n; i++) if (!isnan(T[c][i])) T[c][i] = (float)(o0 + T[c][i] * (o1 - o0));
    out->modified = 1;
    return out;
}

void pm_adjust_describe(const PmAdjust *a, char *out, size_t len)
{
    size_t k = 0;
    k += snprintf(out + k, len - k, "Ajuste: rango %.6g a %.6g, escala %s", a->lo, a->hi,
                  a->scale == PM_SCALE_LINEAR ? "lineal" : a->scale == PM_SCALE_LOG ? "log" : a->scale == PM_SCALE_POWER ? "potencia" :
                  a->scale == PM_SCALE_EXP ? "exp" : a->scale == PM_SCALE_ASINH ? "asinh" : a->scale == PM_SCALE_MTF ? "MTF" :
                  a->scale == PM_SCALE_HISTEQ ? "ecualizacion" : "CLAHE");
    if (pm_scale_param_name((PmScale)a->scale) && k < len) k += snprintf(out + k, len - k, " (%.4g)", a->sparam);
    if (a->scale == PM_SCALE_CLAHE && k < len) k += snprintf(out + k, len - k, " %dx%d celdas", a->clahe_tiles, a->clahe_tiles);
    if (a->gamma != 1 && k < len) k += snprintf(out + k, len - k, ", gamma %.3g", a->gamma);
    if ((a->out_black != 0 || a->out_white != 1) && k < len) k += snprintf(out + k, len - k, ", salida %.3g-%.3g", a->out_black, a->out_white);
    int curves = 0;
    for (int i = 0; i < 4; i++) if (!pm_tone_is_identity(&a->curve[i])) curves++;
    if (curves && k < len) k += snprintf(out + k, len - k, ", %d curvas %s", curves, a->curve_linear ? "a trazos" : "suaves");
    if (a->brightness != 0 && k < len) k += snprintf(out + k, len - k, ", brillo %+.3g", a->brightness);
    if (a->contrast != 1 && k < len) k += snprintf(out + k, len - k, ", contraste %.3g", a->contrast);
    if ((a->balance[0] != 1 || a->balance[1] != 1 || a->balance[2] != 1) && k < len)
        k += snprintf(out + k, len - k, ", balance %.3g/%.3g/%.3g", a->balance[0], a->balance[1], a->balance[2]);
    if (a->saturation != 1 && k < len) k += snprintf(out + k, len - k, ", saturacion %.3g", a->saturation);
}
