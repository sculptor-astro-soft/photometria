/* Photometria — galaxias (ver galaxy.h).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "galaxy.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEG (M_PI / 180.0)
#define MAXS 720

void pm_iso_defaults(PmIsoParams *p)
{
    memset(p, 0, sizeof *p);
    p->eps = 0.2;
    p->sma0 = 10;
    p->sma_min = 1;
    p->sma_max = 100;
    p->step = 1.1;
    p->maxgerr = 0.5;
    p->nclip = 3;
}

/* ---------- muestreo ---------- */

static double bilin(const float *p, int w, int h, double x, double y)
{
    double u = x - 0.5, v = y - 0.5;
    int i = (int)floor(u), j = (int)floor(v);
    if (i < 0 || j < 0 || i >= w - 1 || j >= h - 1) return NAN;
    double fu = u - i, fv = v - j;
    const float *r0 = p + (size_t)j * w + i, *r1 = r0 + w;
    double a = r0[0], b = r0[1], c = r1[0], d = r1[1];
    if (!isfinite(a) || !isfinite(b) || !isfinite(c) || !isfinite(d)) return NAN;
    return (1 - fv) * ((1 - fu) * a + fu * b) + fv * ((1 - fu) * c + fu * d);
}

typedef struct { double x0, y0, eps, pa; } Geom;

/* Puntos de la elipse de semieje a: ángulo excéntrico E e intensidad (cielo restado). */
static int sample(const float *p, int w, int h, const Geom *g, double a, double sky, double *E, double *I, int *nout)
{
    int n = (int)ceil(2 * M_PI * a);
    if (n < 24) n = 24;
    if (n > MAXS) n = MAXS;
    double b = a * (1 - g->eps), c = cos(g->pa * DEG), s = sin(g->pa * DEG);
    int k = 0;
    for (int i = 0; i < n; i++) {
        double e = 2 * M_PI * i / n, xe = a * cos(e), ye = b * sin(e);
        double v = bilin(p, w, h, g->x0 + xe * c - ye * s, g->y0 + xe * s + ye * c);
        if (isfinite(v)) { E[k] = e; I[k] = v - sky; k++; }
    }
    *nout = n;
    return k;
}

/* Mínimos cuadrados de I = c0 + Σ (A_k sin kE + B_k cos kE) para los órdenes dados. */
static int harm_fit(const double *E, const double *I, const int *use, int n, const int *ord, int nord, double *c, double *sig, double *rms)
{
    int np = 1 + 2 * nord;
    double N[9][9] = { { 0 } }, b[9] = { 0 };
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (use && !use[i]) continue;
        double x[9];
        x[0] = 1;
        for (int q = 0; q < nord; q++) { x[1 + 2 * q] = sin(ord[q] * E[i]); x[2 + 2 * q] = cos(ord[q] * E[i]); }
        for (int a = 0; a < np; a++) { b[a] += x[a] * I[i]; for (int d = 0; d < np; d++) N[a][d] += x[a] * x[d]; }
        k++;
    }
    if (k <= np) return -1;
    /* Gauss-Jordan con la inversa (para los errores). */
    double A[9][18];
    for (int a = 0; a < np; a++) for (int d = 0; d < np; d++) { A[a][d] = N[a][d]; A[a][d + np] = a == d; }
    for (int col = 0; col < np; col++) {
        int pv = col;
        for (int r = col + 1; r < np; r++) if (fabs(A[r][col]) > fabs(A[pv][col])) pv = r;
        if (fabs(A[pv][col]) < 1e-12) return -1;
        if (pv != col) for (int d = 0; d < 2 * np; d++) { double t = A[col][d]; A[col][d] = A[pv][d]; A[pv][d] = t; }
        double f = A[col][col];
        for (int d = 0; d < 2 * np; d++) A[col][d] /= f;
        for (int r = 0; r < np; r++) if (r != col) {
            double g = A[r][col];
            for (int d = 0; d < 2 * np; d++) A[r][d] -= g * A[col][d];
        }
    }
    for (int a = 0; a < np; a++) { c[a] = 0; for (int d = 0; d < np; d++) c[a] += A[a][d + np] * b[d]; }
    double ss = 0;
    for (int i = 0; i < n; i++) {
        if (use && !use[i]) continue;
        double m = c[0];
        for (int q = 0; q < nord; q++) m += c[1 + 2 * q] * sin(ord[q] * E[i]) + c[2 + 2 * q] * cos(ord[q] * E[i]);
        ss += (I[i] - m) * (I[i] - m);
    }
    double s2 = ss / (k - np);
    *rms = sqrt(ss / k);
    if (sig) for (int a = 0; a < np; a++) sig[a] = sqrt(fabs(A[a][a + np]) * s2);
    return k;
}

/* Ajuste de armónicos 1 y 2 con recorte de puntos (estrellas). */
static int fit12(const double *E, const double *I, int n, double nclip, int *use, double *c, double *sig, double *rms)
{
    static const int ord[2] = { 1, 2 };
    for (int i = 0; i < n; i++) use[i] = 1;
    int k = harm_fit(E, I, use, n, ord, 2, c, sig, rms);
    for (int pass = 0; k > 0 && nclip > 0 && pass < 2; pass++) {
        int changed = 0;
        for (int i = 0; i < n; i++) {
            double m = c[0] + c[1] * sin(E[i]) + c[2] * cos(E[i]) + c[3] * sin(2 * E[i]) + c[4] * cos(2 * E[i]);
            int u = fabs(I[i] - m) <= nclip * *rms * 1.2533;
            if (u != use[i]) { use[i] = u; changed = 1; }
        }
        if (!changed) break;
        k = harm_fit(E, I, use, n, ord, 2, c, sig, rms);
    }
    return k;
}

/* Intensidad media sobre una elipse (con recorte). */
static double mean_on(const float *p, int w, int h, const Geom *g, double a, double sky, double nclip, double *err, int *ok)
{
    static double E[MAXS], I[MAXS];
    static int use[MAXS];
    int nn, k = sample(p, w, h, g, a, sky, E, I, &nn);
    *ok = k >= 0.75 * nn && k > 8;
    if (k < 8) return NAN;
    double c[5], s[5], rms;
    if (fit12(E, I, k, nclip, use, c, s, &rms) <= 0) return NAN;
    if (err) *err = s[0];
    return c[0];
}

static int fit_one(const float *p, int w, int h, const PmIsoParams *pr, double a, Geom *g, int fix, PmIsophote *o)
{
    static double E[MAXS], I[MAXS];
    static int use[MAXS];
    memset(o, 0, sizeof *o);
    o->sma = a;
    o->fixed = fix;
    double c[5], s[5], rms = 0;
    int it, k = 0, nn;
    for (it = 0; it < 60; it++) {
        k = sample(p, w, h, g, a, pr->sky, E, I, &nn);
        if (k < 0.75 * nn || k < 12) return -1;
        if (fit12(E, I, k, pr->nclip, use, c, s, &rms) <= 0) return -1;
        /* Gradiente radial con una elipse un 10 % más grande. */
        double e1, e0 = s[0];
        int ok1;
        double i1 = mean_on(p, w, h, g, a * 1.1, pr->sky, pr->nclip, &e1, &ok1);
        if (!ok1 || !isfinite(i1)) { i1 = mean_on(p, w, h, g, a / 1.1, pr->sky, pr->nclip, &e1, &ok1); o->grad = (c[0] - i1) / (a - a / 1.1); }
        else o->grad = (i1 - c[0]) / (0.1 * a);
        double gerr = sqrt(e0 * e0 + e1 * e1) / (0.1 * a);
        if (!(o->grad < 0) || fabs(gerr / o->grad) > pr->maxgerr) { o->fixed = fix = 1; }
        if (fix) break;
        /* El armónico más grande decide la corrección (Jedrzejewski 1987). */
        int j0 = pr->fix_center ? 3 : 1, jm = j0;
        for (int j = j0; j <= 4; j++) if (fabs(c[j]) > fabs(c[jm])) jm = j;
        if (fabs(c[jm]) < 0.04 * rms && it >= 2) break;
        double gr = o->grad, q = 1 - g->eps, cp = cos(g->pa * DEG), sp = sin(g->pa * DEG);
        /* Pasos limitados: la corrección es lineal y lejos de la solución se pasa de largo. */
        double lim = fmax(0.5, 0.1 * a);
        if (jm == 2) { double d = fmax(-lim, fmin(lim, -c[2] / gr)); g->x0 += d * cp; g->y0 += d * sp; }
        else if (jm == 1) { double d = fmax(-lim, fmin(lim, -c[1] * q / gr)); g->x0 -= d * sp; g->y0 += d * cp; }
        else if (jm == 4) {
            double de = fmax(-0.1, fmin(0.1, -2 * c[4] * q / (a * gr)));
            g->eps += de;
            if (g->eps < 0) { g->eps = fmin(-g->eps, 0.95); g->pa += 90; }
            if (g->eps > 0.95) g->eps = 0.95;
        } else {
            double dp = 2 * c[3] * q / (a * gr * (q * q - 1));
            if (g->eps < 0.02) dp = 0;          /* casi circular: el ángulo no está definido */
            dp = fmax(-10 * DEG, fmin(10 * DEG, dp));
            g->pa += dp / DEG;
        }
        g->pa = fmod(fmod(g->pa, 180) + 180, 180);
    }
    k = sample(p, w, h, g, a, pr->sky, E, I, &nn);
    if (k < 12 || fit12(E, I, k, pr->nclip, use, c, s, &rms) <= 0) return -1;
    o->niter = it;
    o->nsample = k;
    o->x0 = g->x0; o->y0 = g->y0; o->eps = g->eps; o->pa = g->pa;
    o->intens = c[0];
    o->int_err = s[0];
    if (o->grad < 0) {
        double q = 1 - g->eps;
        o->eps_err = fabs(2 * s[4] * q / (a * o->grad));
        o->pa_err = g->eps > 0.02 ? fabs(2 * s[3] * q / (a * o->grad * (q * q - 1))) / DEG : NAN;
        static const int ord34[2] = { 3, 4 };
        double h[5], hs[5], hr;
        int u2[MAXS];
        for (int i = 0; i < k; i++) u2[i] = use[i];
        if (harm_fit(E, I, u2, k, ord34, 2, h, hs, &hr) > 0) {
            double nrm = -1 / (a * o->grad);
            o->a3 = h[1] * nrm; o->b3 = h[2] * nrm; o->a4 = h[3] * nrm; o->b4 = h[4] * nrm;
        }
    } else o->eps_err = o->pa_err = NAN;
    o->ok = 1;
    return 0;
}

static void ellipse_flux(const float *p, int w, int h, double sky, PmIsophote *o)
{
    double a = o->sma, b = a * (1 - o->eps), c = cos(o->pa * DEG), s = sin(o->pa * DEG);
    int x0 = (int)floor(o->x0 - a - 1), x1 = (int)ceil(o->x0 + a + 1), y0 = (int)floor(o->y0 - a - 1), y1 = (int)ceil(o->y0 + a + 1);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w - 1) x1 = w - 1;
    if (y1 > h - 1) y1 = h - 1;
    double f = 0;
    int k = 0;
    for (int j = y0; j <= y1; j++)
        for (int i = x0; i <= x1; i++) {
            double dx = i + 0.5 - o->x0, dy = j + 0.5 - o->y0, u = dx * c + dy * s, v = -dx * s + dy * c;
            if ((u * u) / (a * a) + (v * v) / (b * b) > 1) continue;
            float val = p[(size_t)j * w + i];
            if (isfinite(val)) { f += val - sky; k++; }
        }
    o->flux = f;
    o->npix = k;
}

static int cmp_iso(const void *a, const void *b)
{
    double x = ((const PmIsophote *)a)->sma, y = ((const PmIsophote *)b)->sma;
    return (x > y) - (x < y);
}

int pm_isophotes(const PmImage *img, int c, const PmIsoParams *pr, PmIsophote *out, int maxn, char *msg, size_t len)
{
    const float *p = pm_plane(img, c);
    int w = img->w, h = img->h, n = 0;
    Geom g0 = { pr->x0, pr->y0, pr->eps, pr->pa };
    PmIsophote o;
    /* La primera: varios intentos achicando o agrandando si no converge. */
    double a0 = pr->sma0;
    if (fit_one(p, w, h, pr, a0, &g0, 0, &o) != 0) {
        snprintf(msg, len, _("no se pudo ajustar la primera isofota (semieje %.1f px): revisá el centro y el cielo"), a0);
        return -1;
    }
    out[n++] = o;
    Geom gs = { o.x0, o.y0, o.eps, o.pa };
    /* Hacia afuera. */
    Geom g = gs;
    int fix = o.fixed;
    for (double a = a0 * pr->step; a <= pr->sma_max && n < maxn; a *= pr->step) {
        Geom gt = g;
        if (fit_one(p, w, h, pr, a, &gt, fix, &o) != 0) break;
        /* Un salto grande de geometría es mala señal: se deja la anterior. */
        if (!fix && (fabs(gt.eps - g.eps) > 0.25 || hypot(gt.x0 - g.x0, gt.y0 - g.y0) > 0.2 * a)) {
            gt = g;
            fit_one(p, w, h, pr, a, &gt, 1, &o);
        }
        if (o.fixed) fix = 1;
        g = gt;
        out[n++] = o;
    }
    /* Hacia adentro (bajo 2 px, geometría fija). */
    g = gs;
    for (double a = a0 / pr->step; a >= pr->sma_min && n < maxn; a /= pr->step) {
        Geom gt = g;
        if (fit_one(p, w, h, pr, a, &gt, a < 2, &o) != 0) continue;
        if (fabs(gt.eps - g.eps) > 0.25 || hypot(gt.x0 - g.x0, gt.y0 - g.y0) > 1.5) { gt = g; fit_one(p, w, h, pr, a, &gt, 1, &o); }
        g = gt;
        out[n++] = o;
    }
    qsort(out, (size_t)n, sizeof *out, cmp_iso);
    for (int i = 0; i < n; i++) ellipse_flux(p, w, h, pr->sky, &out[i]);
    msg[0] = 0;
    return n;
}

/* ---------- modelo ---------- */

static double ell_r(const PmIsophote *o, double x, double y)
{
    double c = cos(o->pa * DEG), s = sin(o->pa * DEG), dx = x - o->x0, dy = y - o->y0;
    double u = dx * c + dy * s, v = (-dx * s + dy * c) / (1 - o->eps);
    return hypot(u, v);
}

PmImage *pm_iso_model(const PmImage *img, const PmIsophote *iso, int n)
{
    PmImage *m = pm_image_new(img->w, img->h, 1);
    if (!m || n < 2) return m;
    const PmIsophote *last = &iso[n - 1];
    for (int j = 0; j < img->h; j++)
        for (int i = 0; i < img->w; i++) {
            double x = i + 0.5, y = j + 0.5;
            int k = n - 1;
            double r = 0;
            for (int t = 0; t < 4; t++) {
                r = ell_r(&iso[k], x, y);
                int kk = 0;
                while (kk < n - 1 && iso[kk + 1].sma <= r) kk++;
                if (kk == k) break;
                k = kk;
            }
            float v = 0;
            if (r > last->sma) v = 0;
            else if (r <= iso[0].sma) v = (float)iso[0].intens;
            else {
                int a = k < n - 1 ? k : n - 2;
                double t = (r - iso[a].sma) / (iso[a + 1].sma - iso[a].sma);
                v = (float)(iso[a].intens + t * (iso[a + 1].intens - iso[a].intens));
            }
            m->data[(size_t)j * img->w + i] = v;
        }
    return m;
}

/* ---------- fotometría integrada ---------- */

static double interp_r(const PmIsophote *iso, int n, double target)
{
    for (int i = 1; i < n; i++)
        if (iso[i].flux >= target && iso[i - 1].flux < target)
            return iso[i - 1].sma + (target - iso[i - 1].flux) / (iso[i].flux - iso[i - 1].flux) * (iso[i].sma - iso[i - 1].sma);
    return NAN;
}

void pm_gal_photometry(const PmIsophote *iso, int n, PmGalPhot *g)
{
    memset(g, 0, sizeof *g);
    g->r_e = g->r20 = g->r80 = g->r_pet = g->conc = g->eps_e = NAN;
    if (n < 3) return;
    /* Petrosian: η = I(a) / ⟨I⟩(<a) = 0.2. */
    double prev = NAN;
    for (int i = 0; i < n; i++) {
        if (iso[i].npix <= 0) continue;
        double eta = iso[i].intens / (iso[i].flux / iso[i].npix);
        if (isfinite(prev) && prev >= 0.2 && eta < 0.2) {
            g->r_pet = iso[i - 1].sma + (prev - 0.2) / (prev - eta) * (iso[i].sma - iso[i - 1].sma);
            break;
        }
        prev = eta;
    }
    double rmax = isfinite(g->r_pet) ? 2 * g->r_pet : iso[n - 1].sma;
    g->total = iso[n - 1].flux;
    for (int i = 1; i < n; i++)
        if (iso[i].sma >= rmax) {
            g->total = iso[i - 1].flux + (rmax - iso[i - 1].sma) / (iso[i].sma - iso[i - 1].sma) * (iso[i].flux - iso[i - 1].flux);
            break;
        }
    g->r_e = interp_r(iso, n, 0.5 * g->total);
    g->r20 = interp_r(iso, n, 0.2 * g->total);
    g->r80 = interp_r(iso, n, 0.8 * g->total);
    if (g->r20 > 0 && g->r80 > 0) g->conc = 5 * log10(g->r80 / g->r20);
    for (int i = 1; i < n; i++)
        if (iso[i].sma >= g->r_e) {
            double t = (g->r_e - iso[i - 1].sma) / (iso[i].sma - iso[i - 1].sma);
            g->eps_e = iso[i - 1].eps + t * (iso[i].eps - iso[i - 1].eps);
            break;
        }
}

/* ---------- Sérsic ---------- */

double pm_sersic_b(double n)
{
    return 2 * n - 1.0 / 3 + 4 / (405 * n) + 46 / (25515 * n * n) + 131 / (1148175 * n * n * n);
}

double pm_sersic_eval(double r, double Ie, double re, double n)
{
    return Ie * exp(-pm_sersic_b(n) * (pow(r / re, 1 / n) - 1));
}

double pm_sersic_total(double Ie, double re, double n, double q)
{
    double b = pm_sersic_b(n);
    return 2 * M_PI * n * re * re * Ie * exp(b) * pow(b, -2 * n) * tgamma(2 * n) * q;
}

/* Parámetros internos: ln Ie, ln re, [n], [ln I0, ln h]. */
typedef struct { int bd, fixn; double nfix; } Spec;

static void unpack(const Spec *s, const double *p, double *Ie, double *re, double *n, double *I0, double *h)
{
    int k = 0;
    *Ie = exp(p[k++]);
    *re = exp(p[k++]);
    *n = s->fixn ? s->nfix : p[k++];
    if (s->bd) { *I0 = exp(p[k++]); *h = exp(p[k++]); } else { *I0 = 0; *h = 1; }
}

static double model_mag(const Spec *s, const double *p, double r)
{
    double Ie, re, n, I0, h;
    unpack(s, p, &Ie, &re, &n, &I0, &h);
    if (!(n > 0.2 && n < 12)) return NAN;
    double v = pm_sersic_eval(r, Ie, re, n) + (s->bd ? I0 * exp(-r / h) : 0);
    return v > 0 ? -2.5 * log10(v) : NAN;
}

static int solve_n(double A[5][5], double *b, int n)
{
    for (int k = 0; k < n; k++) {
        int pv = k;
        for (int i = k + 1; i < n; i++) if (fabs(A[i][k]) > fabs(A[pv][k])) pv = i;
        if (fabs(A[pv][k]) < 1e-300) return -1;
        if (pv != k) {
            for (int j = 0; j < n; j++) { double t = A[k][j]; A[k][j] = A[pv][j]; A[pv][j] = t; }
            double t = b[k]; b[k] = b[pv]; b[pv] = t;
        }
        for (int i = k + 1; i < n; i++) {
            double f = A[i][k] / A[k][k];
            for (int j = k; j < n; j++) A[i][j] -= f * A[k][j];
            b[i] -= f * b[k];
        }
    }
    for (int k = n - 1; k >= 0; k--) {
        for (int j = k + 1; j < n; j++) b[k] -= A[k][j] * b[j];
        b[k] /= A[k][k];
    }
    return 0;
}

static double chi2(const Spec *s, const double *p, const double *r, const double *m, const double *w, int k)
{
    double c = 0;
    for (int i = 0; i < k; i++) {
        double d = m[i] - model_mag(s, p, r[i]);
        if (!isfinite(d)) return INFINITY;
        c += w[i] * d * d;
    }
    return c;
}

static int lm(const Spec *s, double *p, int np, const double *r, const double *m, const double *w, int k, double *cov, double *chiout)
{
    double lam = 1e-3, c = chi2(s, p, r, m, w, k), J[5][5];
    if (!isfinite(c)) return -1;
    for (int it = 0; it < 400; it++) {
        double N[5][5] = { { 0 } }, g[5] = { 0 };
        for (int i = 0; i < k; i++) {
            double f0 = model_mag(s, p, r[i]), d[5];
            for (int j = 0; j < np; j++) {
                double q[5];
                memcpy(q, p, sizeof q);
                q[j] += 1e-5;
                d[j] = (model_mag(s, q, r[i]) - f0) / 1e-5;
            }
            double res = m[i] - f0;
            for (int a = 0; a < np; a++) { g[a] += w[i] * d[a] * res; for (int b = 0; b < np; b++) N[a][b] += w[i] * d[a] * d[b]; }
        }
        memcpy(J, N, sizeof J);
        int better = 0;
        double step = 0;
        while (lam < 1e12) {
            double A[5][5], b[5];
            memcpy(A, N, sizeof A);
            for (int a = 0; a < np; a++) { A[a][a] *= 1 + lam; b[a] = g[a]; }
            if (solve_n(A, b, np)) { lam *= 10; continue; }
            double q[5];
            memcpy(q, p, sizeof q);
            for (int a = 0; a < np; a++) q[a] += b[a];
            double cn = chi2(s, q, r, m, w, k);
            if (cn < c) {
                step = 0;
                for (int a = 0; a < np; a++) step = fmax(step, fabs(b[a]));
                memcpy(p, q, sizeof q);
                better = cn < c * (1 - 1e-10);
                c = cn; lam = fmax(lam / 10, 1e-12);
                break;
            }
            lam *= 10;
        }
        if (!better || step < 1e-8) break;
    }
    for (int j = 0; j < np; j++) {
        double A[5][5], b[5] = { 0 };
        memcpy(A, J, sizeof A);
        b[j] = 1;
        cov[j] = solve_n(A, b, np) ? NAN : b[j];
    }
    *chiout = c;
    return 0;
}

int pm_sersic_fit(const PmIsophote *iso, int n, double rmin, double rmax, int bd, double nfix, PmSersicFit *f, char *msg, size_t len)
{
    memset(f, 0, sizeof *f);
    f->bd = bd;
    f->fixn = nfix > 0;
    double r[512], m[512], w[512];
    int k = 0;
    for (int i = 0; i < n && k < 512; i++) {
        if (!iso[i].ok || iso[i].sma < rmin || iso[i].sma > rmax || !(iso[i].intens > 0)) continue;
        double em = 1.0857 * (iso[i].int_err > 0 ? iso[i].int_err : 0) / iso[i].intens;
        em = sqrt(em * em + 0.02 * 0.02);
        r[k] = iso[i].sma; m[k] = -2.5 * log10(iso[i].intens); w[k] = 1 / (em * em); k++;
    }
    Spec s = { bd, nfix > 0, nfix };
    int np = 2 + (nfix > 0 ? 0 : 1) + (bd ? 2 : 0);
    if (k <= np + 1) { snprintf(msg, len, _("hacen falta más isofotas con brillo positivo entre %.1f y %.1f px"), rmin, rmax); return -1; }
    /* Comienzo: re en la mitad del rango; Ie interpolado ahí. Disco por recta de ln I en la mitad externa. */
    double best = INFINITY, bp[5] = { 0 }, cov[5], chi;
    double ns[3] = { 1, 2.5, 4 };
    for (int t = 0; t < (nfix > 0 ? 1 : 3); t++) {
        double p[5];
        int q = 0;
        double re0 = bd ? r[0] + 0.15 * (r[k - 1] - r[0]) : 0.5 * (r[0] + r[k - 1]);
        int i0 = 0;
        while (i0 < k - 1 && r[i0] < re0) i0++;
        p[q++] = -0.4 * m[i0] * M_LN10 - (bd ? 0.7 : 0);
        p[q++] = log(re0);
        if (nfix <= 0) p[q++] = ns[t];
        if (bd) {
            double sx = 0, sy = 0, sxx = 0, sxy = 0;
            int c = 0;
            for (int i = k / 2; i < k; i++) { double y = -0.4 * m[i] * M_LN10; sx += r[i]; sy += y; sxx += r[i] * r[i]; sxy += r[i] * y; c++; }
            double sl = (c * sxy - sx * sy) / (c * sxx - sx * sx), ic = (sy - sl * sx) / c;
            if (!(sl < 0)) sl = -1 / (0.3 * r[k - 1]);
            p[q++] = ic;
            p[q++] = log(-1 / sl);
        }
        if (lm(&s, p, np, r, m, w, k, cov, &chi) == 0 && chi < best) { best = chi; memcpy(bp, p, sizeof bp); }
    }
    if (!isfinite(best)) { snprintf(msg, len, _("el ajuste de Sérsic no convergió")); return -1; }
    /* Errores con la covarianza del mejor: se recalcula. */
    double p[5];
    memcpy(p, bp, sizeof p);
    lm(&s, p, np, r, m, w, k, cov, &chi);
    double s2 = chi / (k - np), Ie, re, nn, I0, h;
    unpack(&s, p, &Ie, &re, &nn, &I0, &h);
    f->Ie = Ie; f->re = re; f->n = nn; f->I0 = I0; f->h = h;
    int q = 0;
    f->eIe = Ie * sqrt(cov[q++] * s2);
    f->ere = re * sqrt(cov[q++] * s2);
    f->en = nfix > 0 ? 0 : sqrt(cov[q++] * s2);
    if (bd) { f->eI0 = I0 * sqrt(cov[q++] * s2); f->eh = h * sqrt(cov[q++] * s2); }
    double rs = 0;
    for (int i = 0; i < k; i++) { double d = m[i] - model_mag(&s, p, r[i]); rs += d * d; }
    f->rms = sqrt(rs / k);
    if (bd) {
        double lb = pm_sersic_total(Ie, re, nn, 1), ld = 2 * M_PI * h * h * I0;
        f->bt = lb / (lb + ld);
    } else f->bt = 1;
    f->ok = isfinite(f->re) && isfinite(f->ere);
    if (!f->ok) { snprintf(msg, len, _("el ajuste de Sérsic no convergió")); return -1; }
    msg[0] = 0;
    return 0;
}

double pm_sersic_fit_eval(const PmSersicFit *f, double r)
{
    return pm_sersic_eval(r, f->Ie, f->re, f->n) + (f->bd ? f->I0 * exp(-r / f->h) : 0);
}
