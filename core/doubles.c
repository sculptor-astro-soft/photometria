/* Photometria — estrellas dobles (ver doubles.h).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "doubles.h"
#include "deconv.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEG (M_PI / 180.0)

int pm_speckle_init(PmSpeckle *s, int n)
{
    memset(s, 0, sizeof *s);
    if (n < 16 || (n & (n - 1))) return -1;
    s->n = n;
    size_t nn = (size_t)n * n;
    s->ps = calloc(nn, sizeof(double));
    s->saa = calloc(nn, sizeof(double));
    s->lucky = calloc(nn, sizeof(double));
    for (int k = 0; k < PM_SPK_SUB; k++) s->sub[k] = calloc(nn, sizeof(double));
    return s->ps && s->saa && s->lucky ? 0 : -1;
}

void pm_speckle_free(PmSpeckle *s)
{
    free(s->ps); free(s->saa); free(s->lucky);
    for (int k = 0; k < PM_SPK_SUB; k++) free(s->sub[k]);
    memset(s, 0, sizeof *s);
}

static int cmpf(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

/* Máximo de la suma 3×3 en una caja de lado box alrededor de (cx, cy). */
static void bright(const float *img, int w, int h, double cx, double cy, int box, int *bx, int *by)
{
    int x0 = (int)cx - box / 2, y0 = (int)cy - box / 2;
    double best = -INFINITY;
    *bx = (int)cx; *by = (int)cy;
    for (int j = y0 + 1; j < y0 + box - 1; j++) {
        if (j < 1 || j >= h - 1) continue;
        for (int i = x0 + 1; i < x0 + box - 1; i++) {
            if (i < 1 || i >= w - 1) continue;
            double s = 0;
            for (int dj = -1; dj <= 1; dj++) for (int di = -1; di <= 1; di++) {
                float v = img[(size_t)(j + dj) * w + i + di];
                if (isfinite(v)) s += v;
            }
            if (s > best) { best = s; *bx = i; *by = j; }
        }
    }
}

/* Recorte n×n centrado en (bx, by), con el fondo (mediana del borde) restado. */
static void crop(const float *img, int w, int h, int bx, int by, int n, float *out)
{
    int x0 = bx - n / 2, y0 = by - n / 2;
    float *edge = malloc(sizeof(float) * 8 * (size_t)n);
    int ne = 0;
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            int x = x0 + i, y = y0 + j;
            float v = (x >= 0 && y >= 0 && x < w && y < h) ? img[(size_t)y * w + x] : NAN;
            out[(size_t)j * n + i] = v;
            if ((i < 2 || j < 2 || i >= n - 2 || j >= n - 2) && isfinite(v)) edge[ne++] = v;
        }
    float bg = 0;
    if (ne) { qsort(edge, (size_t)ne, sizeof *edge, cmpf); bg = edge[ne / 2]; }
    for (size_t k = 0; k < (size_t)n * n; k++) out[k] = isfinite(out[k]) ? out[k] - bg : 0;
    free(edge);
}

int pm_speckle_add(PmSpeckle *s, const float *img, int w, int h, double *cx, double *cy)
{
    int n = s->n, bx, by;
    bright(img, w, h, *cx, *cy, n, &bx, &by);
    *cx = bx; *cy = by;
    float *c = malloc(sizeof(float) * (size_t)n * n), *f = malloc(sizeof(float) * 2 * (size_t)n * n);
    if (!c || !f) { free(c); free(f); return -1; }
    crop(img, w, h, bx, by, n, c);
    for (size_t k = 0; k < (size_t)n * n; k++) s->saa[k] += c[k];
    /* Borde suavizado (coseno en el octavo exterior) para que el recorte no deje franjas. */
    double edge = n / 8.0;
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            double d = fmin(fmin(i, n - 1 - i), fmin(j, n - 1 - j)), t = d < edge ? 0.5 * (1 - cos(M_PI * d / edge)) : 1;
            f[2 * ((size_t)j * n + i)] = (float)(c[(size_t)j * n + i] * t);
            f[2 * ((size_t)j * n + i) + 1] = 0;
        }
    pm_fft2d(f, n, n, 0);
    int k = s->nframes % PM_SPK_SUB;
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            double re = f[2 * ((size_t)j * n + i)], im = f[2 * ((size_t)j * n + i) + 1], p = re * re + im * im;
            size_t o = (size_t)((j + n / 2) % n) * n + (i + n / 2) % n;
            s->ps[o] += p;
            s->sub[k][o] += p;
        }
    s->nsub[k]++;
    s->nframes++;
    free(c); free(f);
    return 0;
}

double pm_frame_sharpness(const float *img, int w, int h, double cx, double cy, int n)
{
    int bx, by;
    bright(img, w, h, cx, cy, n, &bx, &by);
    float *c = malloc(sizeof(float) * (size_t)n * n);
    crop(img, w, h, bx, by, n, c);
    double sum = 0, pk = 0;
    for (size_t k = 0; k < (size_t)n * n; k++) { if (c[k] > 0) sum += c[k]; if (c[k] > pk) pk = c[k]; }
    free(c);
    return sum > 0 ? pk / sum : 0;
}

void pm_speckle_lucky(PmSpeckle *s, const float *img, int w, int h, double cx, double cy)
{
    int n = s->n, bx, by;
    bright(img, w, h, cx, cy, n, &bx, &by);
    /* Centrado en el píxel más brillante (desplazar y sumar). */
    int px = bx, py = by;
    float best = -INFINITY;
    for (int j = by - 2; j <= by + 2; j++) for (int i = bx - 2; i <= bx + 2; i++)
        if (i >= 0 && j >= 0 && i < w && j < h && img[(size_t)j * w + i] > best) { best = img[(size_t)j * w + i]; px = i; py = j; }
    float *c = malloc(sizeof(float) * (size_t)n * n);
    crop(img, w, h, px, py, n, c);
    for (size_t k = 0; k < (size_t)n * n; k++) s->lucky[k] += c[k];
    s->nlucky++;
    free(c);
}

/* ---------- resolución ---------- */

void pm_spk_defaults(PmSpkParams *p)
{
    p->fc = 0;
    p->rmin = 3;
    p->eps = 1e-3;
}

static int cmpd(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static double bias_of(const double *ps, int n, double fc)
{
    if (!(fc > 0) || 1.3 * fc > n / 2.0 - 2) return 0;
    double *v = malloc(sizeof(double) * (size_t)n * n);
    int k = 0;
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++)
            if (hypot(i - n / 2, j - n / 2) > 1.3 * fc) v[k++] = ps[(size_t)j * n + i];
    double b = 0;
    if (k > 50) { qsort(v, (size_t)k, sizeof *v, cmpd); b = v[k / 2]; }
    free(v);
    return b;
}

/* Autocorrelación del espectro (con o sin referencia); raw: antes de restar el halo. */
static int make_acf(const double *ps, int nf, const double *rps, int nr, int n, const PmSpkParams *p, double *raw, double *acf)
{
    double fc = p->fc > 0 ? p->fc : n / 2.0;
    double bo = bias_of(ps, n, p->fc), br = rps ? bias_of(rps, n, p->fc) : 0, rmax = 0;
    if (rps) for (size_t k = 0; k < (size_t)n * n; k++) rmax = fmax(rmax, rps[k] / nr - br / nr);
    float *f = calloc(2 * (size_t)n * n, sizeof(float));
    if (!f) return -1;
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            double r = hypot(i - n / 2, j - n / 2);
            if (r >= fc) continue;
            double wgt = 0.5 * (1 + cos(M_PI * r / fc));
            double v = (ps[(size_t)j * n + i] - bo) / nf;
            if (rps) v /= (rps[(size_t)j * n + i] - br) / nr + p->eps * rmax;
            /* vuelve al orden de la FFT (frecuencia 0 en el origen) */
            size_t o = (size_t)((j + n / 2) % n) * n + (i + n / 2) % n;
            f[2 * o] = (float)(v * wgt);
        }
    pm_fft2d(f, n, n, 1);
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++)
            raw[(size_t)((j + n / 2) % n) * n + (i + n / 2) % n] = f[2 * ((size_t)j * n + i)];
    free(f);
    /* Halo: mediana de cada anillo, restada. */
    int nb = n / 2 + 2;
    double **ring = calloc((size_t)nb, sizeof *ring);
    int *cnt = calloc((size_t)nb, sizeof(int)), *cap = calloc((size_t)nb, sizeof(int));
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            int b = (int)lround(hypot(i - n / 2, j - n / 2));
            if (b >= nb) continue;
            if (cnt[b] == cap[b]) { cap[b] = cap[b] ? 2 * cap[b] : 16; ring[b] = realloc(ring[b], sizeof(double) * (size_t)cap[b]); }
            ring[b][cnt[b]++] = raw[(size_t)j * n + i];
        }
    double *med = calloc((size_t)nb, sizeof(double));
    for (int b = 0; b < nb; b++) if (cnt[b]) { qsort(ring[b], (size_t)cnt[b], sizeof(double), cmpd); med[b] = ring[b][cnt[b] / 2]; }
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            int b = (int)lround(hypot(i - n / 2, j - n / 2));
            acf[(size_t)j * n + i] = raw[(size_t)j * n + i] - (b < nb ? med[b] : 0);
        }
    for (int b = 0; b < nb; b++) free(ring[b]);
    free(ring); free(cnt); free(cap); free(med);
    return 0;
}

/* Pico de la autocorrelación con r ≥ rmin; cerca de (hx, hy) si se da. Refinado con parábolas. */
static int find_peak(const double *a, int n, double rmin, const double *hint, double *px, double *py, double *val)
{
    double best = -INFINITY;
    int bi = -1, bj = -1;
    for (int j = 2; j < n - 2; j++)
        for (int i = 2; i < n - 2; i++) {
            double dx = i - n / 2, dy = j - n / 2, r = hypot(dx, dy);
            if (r < rmin || r > n / 2 - 3) continue;
            if (hint && hypot(dx - hint[0], dy - hint[1]) > 2.5 && hypot(dx + hint[0], dy + hint[1]) > 2.5) continue;
            double v = a[(size_t)j * n + i];
            if (v > best) { best = v; bi = i; bj = j; }
        }
    if (bi < 0) return -1;
    double c = a[(size_t)bj * n + bi];
    /* Centroide de lo que está sobre la mitad del pico en una caja de 5×5. */
    double sx = 0, sy = 0, sw = 0;
    for (int dj = -2; dj <= 2; dj++)
        for (int di = -2; di <= 2; di++) {
            double v = a[(size_t)(bj + dj) * n + bi + di] - 0.5 * c;
            if (v <= 0) continue;
            sx += v * di; sy += v * dj; sw += v;
        }
    *px = bi - n / 2 + (sw > 0 ? sx / sw : 0);
    *py = bj - n / 2 + (sw > 0 ? sy / sw : 0);
    *val = c;
    return 0;
}

static double aperture(const double *img, int n, double x, double y, double rad)
{
    double s = 0;
    for (int j = (int)floor(y - rad); j <= (int)ceil(y + rad); j++)
        for (int i = (int)floor(x - rad); i <= (int)ceil(x + rad); i++)
            if (i >= 0 && j >= 0 && i < n && j < n && hypot(i - x, j - y) <= rad) s += img[(size_t)j * n + i];
    return s;
}


/* ---------- ajuste de las franjas ----------
 * El espectro de una doble es P(f) = E(|f|) · (1 + b cos(2π f·v/n)), con E la función de
 * transferencia speckle (isótropa si la turbulencia lo es) y b = 2q/(1+q²). Se ajustan v y b
 * con E libre en cada anillo; con referencia, P es el cociente y E queda casi constante. */
typedef struct { const double *P; int n, rlo, rhi; } Fringe;

static double fringe_cost(const Fringe *F, double vx, double vy, double b)
{
    int n = F->n, nr = F->rhi + 1;
    double *sg = calloc((size_t)nr, sizeof(double)), *gg = calloc((size_t)nr, sizeof(double));
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            double fx = i - n / 2, fy = j - n / 2;
            int r = (int)lround(hypot(fx, fy));
            if (r < F->rlo || r > F->rhi || fy < 0 || (fy == 0 && fx < 0)) continue;   /* mitad del plano: P es simétrico */
            double g = 1 + b * cos(2 * M_PI * (fx * vx + fy * vy) / n);
            sg[r] += F->P[(size_t)j * n + i] * g;
            gg[r] += g * g;
        }
    double c = 0;
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            double fx = i - n / 2, fy = j - n / 2;
            int r = (int)lround(hypot(fx, fy));
            if (r < F->rlo || r > F->rhi || fy < 0 || (fy == 0 && fx < 0) || !(gg[r] > 0)) continue;
            double E = sg[r] / gg[r];
            if (!(fabs(E) > 0)) continue;
            double g = 1 + b * cos(2 * M_PI * (fx * vx + fy * vy) / n), d = (F->P[(size_t)j * n + i] - E * g) / E;
            c += d * d;
        }
    free(sg); free(gg);
    return c;
}

/* Nelder-Mead en (vx, vy, t) con b = 1/(1+e^−t). */
static int fringe_fit(const Fringe *F, double *vx, double *vy, double *b)
{
    double x[4][3], f[4];
    double t0 = log(fmax(0.05, fmin(0.95, *b)) / (1 - fmax(0.05, fmin(0.95, *b))));
    double st[3] = { 0.5, 0.5, 0.5 };
    for (int k = 0; k < 4; k++) {
        x[k][0] = *vx; x[k][1] = *vy; x[k][2] = t0;
        if (k) x[k][k - 1] += st[k - 1];
        f[k] = fringe_cost(F, x[k][0], x[k][1], 1 / (1 + exp(-x[k][2])));
    }
    for (int it = 0; it < 400; it++) {
        int hi = 0, lo = 0;
        for (int k = 1; k < 4; k++) { if (f[k] > f[hi]) hi = k; if (f[k] < f[lo]) lo = k; }
        int nh = lo;
        for (int k = 0; k < 4; k++) if (k != hi && f[k] > f[nh]) nh = k;
        if (fabs(f[hi] - f[lo]) <= 1e-10 * (fabs(f[lo]) + 1e-30)) break;
        double c[3] = { 0, 0, 0 };
        for (int k = 0; k < 4; k++) if (k != hi) for (int d = 0; d < 3; d++) c[d] += x[k][d] / 3;
        double xr[3], xe[3], xc[3];
        for (int d = 0; d < 3; d++) xr[d] = c[d] + (c[d] - x[hi][d]);
        double fr = fringe_cost(F, xr[0], xr[1], 1 / (1 + exp(-xr[2])));
        if (fr < f[lo]) {
            for (int d = 0; d < 3; d++) xe[d] = c[d] + 2 * (c[d] - x[hi][d]);
            double fe = fringe_cost(F, xe[0], xe[1], 1 / (1 + exp(-xe[2])));
            if (fe < fr) { memcpy(x[hi], xe, sizeof xe); f[hi] = fe; } else { memcpy(x[hi], xr, sizeof xr); f[hi] = fr; }
        } else if (fr < f[nh]) { memcpy(x[hi], xr, sizeof xr); f[hi] = fr; }
        else {
            for (int d = 0; d < 3; d++) xc[d] = c[d] + 0.5 * (x[hi][d] - c[d]);
            double fc = fringe_cost(F, xc[0], xc[1], 1 / (1 + exp(-xc[2])));
            if (fc < f[hi]) { memcpy(x[hi], xc, sizeof xc); f[hi] = fc; }
            else for (int k = 0; k < 4; k++) if (k != lo) {
                for (int d = 0; d < 3; d++) x[k][d] = x[lo][d] + 0.5 * (x[k][d] - x[lo][d]);
                f[k] = fringe_cost(F, x[k][0], x[k][1], 1 / (1 + exp(-x[k][2])));
            }
        }
    }
    int lo = 0;
    for (int k = 1; k < 4; k++) if (f[k] < f[lo]) lo = k;
    *vx = x[lo][0]; *vy = x[lo][1]; *b = 1 / (1 + exp(-x[lo][2]));
    return 0;
}

/* Espectro listo para ajustar: sin el sesgo de ruido y, con referencia, dividido por ella. */
static double *prep_ps(const double *ps, int nf, const double *rps, int nr, int n, const PmSpkParams *p)
{
    double bo = bias_of(ps, n, p->fc), br = rps ? bias_of(rps, n, p->fc) : 0, rmax = 0;
    if (rps) for (size_t k = 0; k < (size_t)n * n; k++) rmax = fmax(rmax, (rps[k] - br) / nr);
    double *P = malloc(sizeof(double) * (size_t)n * n);
    for (size_t k = 0; k < (size_t)n * n; k++) {
        double v = (ps[k] - bo) / nf;
        if (rps) v /= (rps[k] - br) / nr + p->eps * rmax;
        P[k] = v;
    }
    return P;
}

static int fringe_solve(const double *ps, int nf, const double *rps, int nr, int n, const PmSpkParams *p, double *vx, double *vy, double *b)
{
    double fc = p->fc > 0 ? p->fc : n / 2.0;
    Fringe F = { prep_ps(ps, nf, rps, nr, n, p), n, 2, (int)floor(fmin(0.9 * fc, n / 2.0 - 1)) };
    double x0 = *vx, y0 = *vy;
    fringe_fit(&F, vx, vy, b);
    free((void *)F.P);
    /* Si se fue lejos del pico de la autocorrelación, no se le cree. */
    if (hypot(*vx - x0, *vy - y0) > 3 && hypot(*vx + x0, *vy + y0) > 3) { *vx = x0; *vy = y0; return -1; }
    if (*vx * x0 + *vy * y0 < 0) { *vx = -*vx; *vy = -*vy; }
    return 0;
}

int pm_speckle_solve(const PmSpeckle *obj, const PmSpeckle *ref, const PmSpkParams *p, PmSpkResult *r, char *msg, size_t len)
{
    memset(r, 0, sizeof *r);
    r->q = r->dm = NAN;
    int n = obj->n;
    if (obj->nframes < 2) { snprintf(msg, len, _("hacen falta al menos 2 cuadros")); return -1; }
    if (ref && ref->n != n) { snprintf(msg, len, _("la referencia tiene otro tamaño de recorte")); return -1; }
    size_t nn = (size_t)n * n;
    double *raw = malloc(sizeof(double) * nn);
    r->acf = malloc(sizeof(double) * nn);
    if (make_acf(obj->ps, obj->nframes, ref ? ref->ps : NULL, ref ? ref->nframes : 1, n, p, raw, r->acf)) {
        free(raw); snprintf(msg, len, _("sin memoria")); return -1;
    }
    /* Con referencia el pico se busca antes de restar el halo (la resta corre el pico
     * hacia afuera donde el halo cae rápido); sin referencia, después. */
    const double *pk = ref ? raw : r->acf;
    double px, py, pv;
    if (find_peak(pk, n, p->rmin, NULL, &px, &py, &pv)) {
        free(raw); snprintf(msg, len, _("no hay un pico secundario más allá de %.1f px"), p->rmin); return -1;
    }
    /* Afinado con las franjas del espectro (con b = 2q/(1+q²) sale también el cociente de flujos). */
    double fb = 0.5;
    int fringe_ok = fringe_solve(obj->ps, obj->nframes, ref ? ref->ps : NULL, ref ? ref->nframes : 1, n, p, &px, &py, &fb) == 0;
    r->rho = hypot(px, py);
    r->ang = atan2(py, px) / DEG;
    /* Ruido: rms fuera del centro y lejos de los dos picos. */
    double ss = 0;
    long cnt = 0;
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            double dx = i - n / 2, dy = j - n / 2, rr = hypot(dx, dy);
            if (rr < p->rmin || rr > n / 2 - 3 || hypot(dx - px, dy - py) < 3 || hypot(dx + px, dy + py) < 3) continue;
            ss += pk[(size_t)j * n + i] * pk[(size_t)j * n + i];
            cnt++;
        }
    r->snr = cnt ? pv / sqrt(ss / cnt) : NAN;
    /* Subconjuntos. */
    double rs[PM_SPK_SUB], as[PM_SPK_SUB], hint[2] = { px, py };
    int ks = 0;
    double *sraw = malloc(sizeof(double) * nn), *sacf = malloc(sizeof(double) * nn);
    for (int k = 0; k < PM_SPK_SUB; k++) {
        if (obj->nsub[k] < 2) continue;
        double qx, qy, qv;
        if (make_acf(obj->sub[k], obj->nsub[k], ref ? ref->ps : NULL, ref ? ref->nframes : 1, n, p, sraw, sacf)) continue;
        qx = px; qy = py;
        double qb = fb;
        if (fringe_ok) {
            if (fringe_solve(obj->sub[k], obj->nsub[k], ref ? ref->ps : NULL, ref ? ref->nframes : 1, n, p, &qx, &qy, &qb)) continue;
        } else {
            if (find_peak(ref ? sraw : sacf, n, p->rmin, hint, &qx, &qy, &qv)) continue;
            if (qx * px + qy * py < 0) { qx = -qx; qy = -qy; }
        }
        rs[ks] = hypot(qx, qy);
        as[ks] = atan2(qy, qx) / DEG;
        ks++;
    }
    free(sraw); free(sacf);
    if (ks >= 2) {
        double mr = 0, ma = 0, vr = 0, va = 0;
        for (int k = 0; k < ks; k++) { mr += rs[k]; ma += remainder(as[k] - r->ang, 360); }
        mr /= ks; ma /= ks;
        for (int k = 0; k < ks; k++) { vr += (rs[k] - mr) * (rs[k] - mr); double d = remainder(as[k] - r->ang, 360) - ma; va += d * d; }
        r->rho_err = sqrt(vr / (ks - 1) / ks);
        r->ang_err = sqrt(va / (ks - 1) / ks);
    } else r->rho_err = r->ang_err = NAN;
    /* Cuadrante con la imagen afortunada (o desplazar y sumar). */
    const double *im = obj->nlucky ? obj->lucky : obj->saa;
    double c = n / 2, ap = fmax(1.0, fmin(3.0, 0.4 * r->rho));
    double fp = aperture(im, n, c + px, c + py, ap), fm = aperture(im, n, c - px, c - py, ap), f0 = aperture(im, n, c, c, ap);
    if (fp + fm != 0) r->quad = (fp - fm) / (fabs(fp) + fabs(fm));
    if (r->quad < 0) { r->ang += 180; r->quad = -r->quad; double t = fp; fp = fm; fm = t; }
    r->ang = fmod(r->ang + 360, 360);
    /* Δm: con referencia, del cociente de picos de la autocorrelación deconvolucionada:
     * lateral/central = q/(1+q²). Si no, de la imagen afortunada (compañera menos el halo
     * del lado opuesto, sobre la principal). */
    if (fringe_ok && fb > 0.02 && fb < 0.999) {
        r->q = (1 - sqrt(1 - fb * fb)) / fb;
        r->dm = -2.5 * log10(r->q);
        r->dm_from_ref = ref ? 1 : 2;
    }
    if (!isfinite(r->dm) && ref) {
        double C = raw[(size_t)(n / 2) * n + n / 2], S = 0;
        int ix = (int)lround(px) + n / 2, iy = (int)lround(py) + n / 2;
        if (ix >= 0 && iy >= 0 && ix < n && iy < n) S = raw[(size_t)iy * n + ix];
        double x = C > 0 ? S / C : NAN;
        if (x > 0 && x < 0.5) {
            r->q = (1 - sqrt(1 - 4 * x * x)) / (2 * x);
            r->dm = -2.5 * log10(r->q);
            r->dm_from_ref = 1;
        }
    }
    if (!isfinite(r->dm) && f0 > 0 && fp > fm) {
        r->q = (fp - fm) / f0;
        if (r->q > 0) r->dm = -2.5 * log10(fmin(r->q, 1));
    }
    free(raw);
    r->ok = 1;
    msg[0] = 0;
    return 0;
}

void pm_spk_result_free(PmSpkResult *r)
{
    free(r->acf);
    r->acf = NULL;
}

/* ---------- medición directa ---------- */

static void centroid(const double *img, int n, int x, int y, int rad, double bg, double *cx, double *cy, double *f)
{
    double sx = 0, sy = 0, s = 0;
    for (int j = y - rad; j <= y + rad; j++)
        for (int i = x - rad; i <= x + rad; i++) {
            if (i < 0 || j < 0 || i >= n || j >= n) continue;
            double v = img[(size_t)j * n + i] - bg;
            if (v <= 0) continue;
            sx += v * i; sy += v * j; s += v;
        }
    *cx = s > 0 ? sx / s : x;
    *cy = s > 0 ? sy / s : y;
    *f = s;
}

int pm_double_direct(const double *img, int n, double rmin, double *rho, double *ang, double *dm)
{
    double *t = malloc(sizeof(double) * (size_t)n * n);
    int k = 0;
    for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) if (i < 2 || j < 2 || i >= n - 2 || j >= n - 2) t[k++] = img[(size_t)j * n + i];
    qsort(t, (size_t)k, sizeof *t, cmpd);
    double bg = t[k / 2];
    free(t);
    int ax = 0, ay = 0, bx = -1, by = -1;
    for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) if (img[(size_t)j * n + i] > img[(size_t)ay * n + ax]) { ax = i; ay = j; }
    double best = -INFINITY;
    for (int j = 1; j < n - 1; j++)
        for (int i = 1; i < n - 1; i++) {
            if (hypot(i - ax, j - ay) < rmin) continue;
            double v = img[(size_t)j * n + i];
            int peak = 1;
            for (int dj = -1; dj <= 1 && peak; dj++) for (int di = -1; di <= 1; di++) if ((di || dj) && img[(size_t)(j + dj) * n + i + di] > v) { peak = 0; break; }
            if (peak && v > best) { best = v; bx = i; by = j; }
        }
    if (bx < 0) return -1;
    int rad = (int)fmax(1, fmin(3, 0.3 * hypot(bx - ax, by - ay)));
    double x1, y1, f1, x2, y2, f2;
    centroid(img, n, ax, ay, rad, bg, &x1, &y1, &f1);
    centroid(img, n, bx, by, rad, bg, &x2, &y2, &f2);
    *rho = hypot(x2 - x1, y2 - y1);
    *ang = fmod(atan2(y2 - y1, x2 - x1) / DEG + 360, 360);
    *dm = f1 > 0 && f2 > 0 ? -2.5 * log10(f2 / f1) : NAN;
    return 0;
}

/* ---------- calibración ---------- */

int pm_drift_fit(const double *t, const double *x, const double *y, int n, double dec_deg, double *scale, double *ang_west, double *rms)
{
    double st = 0, sx = 0, sy = 0, stt = 0, stx = 0, sty = 0;
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (!isfinite(t[i]) || !isfinite(x[i]) || !isfinite(y[i])) continue;
        st += t[i]; sx += x[i]; sy += y[i]; stt += t[i] * t[i]; stx += t[i] * x[i]; sty += t[i] * y[i];
        k++;
    }
    if (k < 3) return -1;
    double D = k * stt - st * st;
    if (!(D > 0)) return -1;
    double vx = (k * stx - st * sx) / D, vy = (k * sty - st * sy) / D, x0 = (sx - vx * st) / k, y0 = (sy - vy * st) / k;
    double v = hypot(vx, vy);
    if (!(v > 0)) return -1;
    double r2 = 0;
    for (int i = 0; i < n; i++) {
        if (!isfinite(t[i]) || !isfinite(x[i]) || !isfinite(y[i])) continue;
        /* distancia perpendicular a la recta */
        double ex = x[i] - x0 - vx * t[i], ey = y[i] - y0 - vy * t[i], d = (ex * vy - ey * vx) / v;
        r2 += d * d;
    }
    *scale = 15.0410686 * cos(dec_deg * DEG) / v;
    *ang_west = fmod(atan2(vy, vx) / DEG + 360, 360);
    if (rms) *rms = sqrt(r2 / k);
    return 0;
}

double pm_pa_from_image(double ang_img, double ang_west, int mirrored)
{
    double pa = mirrored ? (ang_west - 90) - ang_img : ang_img - (ang_west + 90);
    return fmod(fmod(pa, 360) + 360, 360);
}

double pm_besselian_year(double jd)
{
    return 1900.0 + (jd - 2415020.31352) / 365.242198781;
}
