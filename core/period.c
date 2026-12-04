/* Photometria — búsqueda de períodos. Ver period.h.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "period.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

int pm_period_grid(double pmin, double pmax, double span, double ovs, double *f, int maxn)
{
    if (!(pmin > 0) || !(pmax > pmin) || !(span > 0)) return 0;
    if (!(ovs > 0)) ovs = 10;
    double f0 = 1 / pmax, f1 = 1 / pmin, df = 1 / (ovs * span);
    double nn = floor((f1 - f0) / df) + 1;
    if (nn > maxn) { nn = maxn; df = (f1 - f0) / (maxn - 1); }
    int n = (int)nn;
    if (f) for (int i = 0; i < n; i++) f[i] = f0 + i * df;
    return n;
}

static void weights(const double *err, int n, double *w)
{
    double sw = 0;
    for (int i = 0; i < n; i++) {
        double e = err ? err[i] : 1;
        w[i] = (isfinite(e) && e > 0) ? 1 / (e * e) : 0;
        sw += w[i];
    }
    if (sw <= 0) { for (int i = 0; i < n; i++) w[i] = 1.0 / n; return; }
    for (int i = 0; i < n; i++) w[i] /= sw;
}

int pm_lomb_scargle(const double *t, const double *y, const double *err, int n,
                    const double *f, int nf, double *power)
{
    if (n < 4 || nf < 1) return -1;
    double *w = malloc(sizeof(double) * (size_t)n);
    if (!w) return -1;
    weights(err, n, w);
    double Y = 0, YYh = 0;
    for (int i = 0; i < n; i++) { Y += w[i] * y[i]; YYh += w[i] * y[i] * y[i]; }
    double YY = YYh - Y * Y;
    for (int k = 0; k < nf; k++) {
        double om = 2 * M_PI * f[k];
        double C = 0, S = 0, YCh = 0, YSh = 0, CCh = 0, CSh = 0;
        for (int i = 0; i < n; i++) {
            double a = om * t[i], c = cos(a), s = sin(a), wi = w[i];
            C += wi * c; S += wi * s;
            YCh += wi * y[i] * c; YSh += wi * y[i] * s;
            CCh += wi * c * c; CSh += wi * c * s;
        }
        double SSh = 1 - CCh;
        double YC = YCh - Y * C, YS = YSh - Y * S;
        double CC = CCh - C * C, SS = SSh - S * S, CS = CSh - C * S;
        double D = CC * SS - CS * CS;
        power[k] = (YY > 0 && D > 0) ? (SS * YC * YC + CC * YS * YS - 2 * CS * YC * YS) / (YY * D) : 0;
    }
    free(w);
    return 0;
}

double pm_ls_fap(double p, int n, double m)
{
    if (n < 4 || !(p >= 0)) return NAN;
    if (p >= 1) return 0;
    double prob = pow(1 - p, (n - 3) / 2.0);          /* una sola frecuencia */
    if (m < 1) m = 1;
    double fap = 1 - pow(1 - prob, m);
    if (!(fap >= 0)) fap = m * prob;                   /* aproximación para prob muy chica */
    return fap > 1 ? 1 : fap;
}

double pm_phase(double t, double p, double t0)
{
    double x = (t - t0) / p;
    x -= floor(x);
    return x >= 1 ? 0 : x;
}

int pm_pdm(const double *t, const double *y, int n, const double *f, int nf, int nb, double *theta)
{
    if (n < 4 || nf < 1) return -1;
    if (nb < 3) nb = 10;
    double m = 0, v = 0;
    for (int i = 0; i < n; i++) m += y[i];
    m /= n;
    for (int i = 0; i < n; i++) v += (y[i] - m) * (y[i] - m);
    v /= (n - 1);
    int nbt = 2 * nb;
    double *s1 = malloc(sizeof(double) * (size_t)nbt), *s2 = malloc(sizeof(double) * (size_t)nbt);
    int *cnt = malloc(sizeof(int) * (size_t)nbt);
    if (!s1 || !s2 || !cnt) { free(s1); free(s2); free(cnt); return -1; }
    for (int k = 0; k < nf; k++) {
        memset(s1, 0, sizeof(double) * (size_t)nbt);
        memset(s2, 0, sizeof(double) * (size_t)nbt);
        memset(cnt, 0, sizeof(int) * (size_t)nbt);
        for (int i = 0; i < n; i++) {
            double ph = t[i] * f[k];
            ph -= floor(ph);
            int b0 = (int)(ph * nb);
            if (b0 >= nb) b0 = nb - 1;
            double ph2 = ph + 0.5 / nb;               /* segunda cubierta, corrida medio intervalo */
            ph2 -= floor(ph2);
            int b1 = (int)(ph2 * nb);
            if (b1 >= nb) b1 = nb - 1;
            b1 += nb;
            s1[b0] += y[i]; s2[b0] += y[i] * y[i]; cnt[b0]++;
            s1[b1] += y[i]; s2[b1] += y[i] * y[i]; cnt[b1]++;
        }
        double num = 0;
        int dof = 0, nbu = 0;
        for (int b = 0; b < nbt; b++) {
            if (cnt[b] < 2) continue;
            num += s2[b] - s1[b] * s1[b] / cnt[b];
            dof += cnt[b];
            nbu++;
        }
        dof -= nbu;
        theta[k] = (dof > 0 && v > 0) ? (num / dof) / v : 1;
    }
    free(s1); free(s2); free(cnt);
    return 0;
}

/* Resuelve A·x = b (A simétrica definida positiva, q×q) por Cholesky. */
static int chol_solve(double *A, double *b, int q)
{
    for (int j = 0; j < q; j++) {
        double d = A[j * q + j];
        for (int k = 0; k < j; k++) d -= A[j * q + k] * A[j * q + k];
        if (!(d > 1e-300)) return -1;
        d = sqrt(d);
        A[j * q + j] = d;
        for (int i = j + 1; i < q; i++) {
            double s = A[i * q + j];
            for (int k = 0; k < j; k++) s -= A[i * q + k] * A[j * q + k];
            A[i * q + j] = s / d;
        }
    }
    for (int i = 0; i < q; i++) {
        double s = b[i];
        for (int k = 0; k < i; k++) s -= A[i * q + k] * b[k];
        b[i] = s / A[i * q + i];
    }
    for (int i = q - 1; i >= 0; i--) {
        double s = b[i];
        for (int k = i + 1; k < q; k++) s -= A[k * q + i] * b[k];
        b[i] = s / A[i * q + i];
    }
    return 0;
}

#define QMAX (2 * PM_FOURIER_MAX + PM_NIGHTS_MAX)

/* Ajuste ponderado; devuelve χ² (Σ w r²) o NAN. Con noches (nn > 1), una
 * columna de cero por cada noche salvo la 0: c[2m+1 .. 2m+nn−1]. */
static double fit_gen(const double *t, const double *y, const double *w, const int *night, int nn, int n,
                      double f, int m, double t0, double *c)
{
    if (!night || nn < 1) nn = 1;
    if (nn > PM_NIGHTS_MAX) nn = PM_NIGHTS_MAX;
    int q0 = 2 * m + 1, q = q0 + nn - 1;
    double A[QMAX * QMAX], b[QMAX], row[QMAX];
    memset(A, 0, sizeof(double) * (size_t)(q * q));
    memset(b, 0, sizeof(double) * (size_t)q);
    double syy = 0;
    for (int i = 0; i < n; i++) {
        double a = 2 * M_PI * f * (t[i] - t0);
        row[0] = 1;
        double c1 = cos(a), s1 = sin(a), ck = c1, sk = s1;
        for (int k = 1; k <= m; k++) {
            row[2 * k - 1] = ck;
            row[2 * k] = sk;
            double cn = ck * c1 - sk * s1;       /* cos((k+1)a), sin((k+1)a) por recurrencia */
            sk = sk * c1 + ck * s1;
            ck = cn;
        }
        for (int j = 1; j < nn; j++) row[q0 + j - 1] = (night && night[i] == j) ? 1 : 0;
        for (int r = 0; r < q; r++) {
            if (row[r] == 0) continue;
            b[r] += w[i] * row[r] * y[i];
            for (int s = 0; s <= r; s++) A[r * q + s] += w[i] * row[r] * row[s];
        }
        syy += w[i] * y[i] * y[i];
    }
    /* Una noche sin puntos deja su columna en cero: se fija su cero en 0. */
    for (int r = q0; r < q; r++) if (A[r * q + r] == 0) { A[r * q + r] = 1; b[r] = 0; }
    for (int r = 0; r < q; r++) for (int s = r + 1; s < q; s++) A[r * q + s] = A[s * q + r];
    double bb[QMAX];
    memcpy(bb, b, sizeof(double) * (size_t)q);
    if (chol_solve(A, bb, q)) return NAN;
    double chi = syy;
    for (int r = 0; r < q; r++) chi -= bb[r] * b[r];
    if (c) memcpy(c, bb, sizeof(double) * (size_t)q);
    return chi < 0 ? 0 : chi;
}

static double fit_one(const double *t, const double *y, const double *w, int n, double f, int m,
                      double t0, double *c)
{
    return fit_gen(t, y, w, NULL, 1, n, f, m, t0, c);
}

int pm_fourier_scan_nights(const double *t, const double *y, const double *err, const int *night, int nn, int n,
                           const double *f, int nf, int m, double *out)
{
    if (m < 1) m = 1;
    if (m > PM_FOURIER_MAX) m = PM_FOURIER_MAX;
    if (n < 2 * m + 1 + nn || nf < 1) return -1;
    double *w = malloc(sizeof(double) * (size_t)n);
    if (!w) return -1;
    weights(err, n, w);
    /* χ²₀: solo los ceros de las noches (sin variación). */
    double chi0 = fit_gen(t, y, w, night, nn, n, 1.0, 0, t[0], NULL);
    for (int k = 0; k < nf; k++) {
        double chi = fit_gen(t, y, w, night, nn, n, f[k], m, t[0], NULL);
        out[k] = (isfinite(chi) && chi0 > 0) ? 1 - chi / chi0 : 0;
    }
    free(w);
    return 0;
}

int pm_fourier_fit_nights(const double *t, const double *y, const double *err, const int *night, int nn, int n,
                          double f, int m, double t0, double *c, double *off, double *rms)
{
    if (m < 1) m = 1;
    if (m > PM_FOURIER_MAX) m = PM_FOURIER_MAX;
    if (nn < 1 || !night) nn = 1;
    if (n < 2 * m + 1 + nn) return -1;
    double *w = malloc(sizeof(double) * (size_t)n), cc[QMAX];
    if (!w) return -1;
    weights(err, n, w);
    double chi = fit_gen(t, y, w, night, nn, n, f, m, t0, cc);
    free(w);
    if (!isfinite(chi)) return -1;
    memcpy(c, cc, sizeof(double) * (size_t)(2 * m + 1));
    if (off) { off[0] = 0; for (int j = 1; j < nn; j++) off[j] = cc[2 * m + j]; }
    if (rms) {
        double s = 0;
        for (int i = 0; i < n; i++) {
            double o = (nn > 1 && night[i] > 0) ? cc[2 * m + night[i]] : 0;
            double r = y[i] - o - pm_fourier_eval(c, m, f, t0, t[i]);
            s += r * r;
        }
        *rms = sqrt(s / n);
    }
    return 0;
}

int pm_fourier_scan(const double *t, const double *y, const double *err, int n,
                    const double *f, int nf, int m, double *out)
{
    if (m < 1) m = 1;
    if (m > PM_FOURIER_MAX) m = PM_FOURIER_MAX;
    if (n < 2 * m + 2 || nf < 1) return -1;
    double *w = malloc(sizeof(double) * (size_t)n);
    if (!w) return -1;
    weights(err, n, w);
    double ym = 0, chi0 = 0, t0 = t[0];
    for (int i = 0; i < n; i++) ym += w[i] * y[i];
    for (int i = 0; i < n; i++) chi0 += w[i] * (y[i] - ym) * (y[i] - ym);
    for (int k = 0; k < nf; k++) {
        double chi = fit_one(t, y, w, n, f[k], m, t0, NULL);
        out[k] = (isfinite(chi) && chi0 > 0) ? 1 - chi / chi0 : 0;
    }
    free(w);
    return 0;
}

int pm_fourier_fit(const double *t, const double *y, const double *err, int n, double f, int m,
                   double t0, double *c, double *rms)
{
    if (m < 1) m = 1;
    if (m > PM_FOURIER_MAX) m = PM_FOURIER_MAX;
    if (n < 2 * m + 2) return -1;
    double *w = malloc(sizeof(double) * (size_t)n);
    if (!w) return -1;
    weights(err, n, w);
    double chi = fit_one(t, y, w, n, f, m, t0, c);
    free(w);
    if (!isfinite(chi)) return -1;
    if (rms) {
        double s = 0;
        for (int i = 0; i < n; i++) { double r = y[i] - pm_fourier_eval(c, m, f, t0, t[i]); s += r * r; }
        *rms = sqrt(s / n);
    }
    return 0;
}

double pm_fourier_eval(const double *c, int m, double f, double t0, double t)
{
    double a = 2 * M_PI * f * (t - t0), v = c[0];
    for (int k = 1; k <= m; k++) v += c[2 * k - 1] * cos(k * a) + c[2 * k] * sin(k * a);
    return v;
}

typedef struct { double v; int i; } Pk;

static int cmp_pk_desc(const void *a, const void *b)
{
    double x = ((const Pk *)a)->v, y = ((const Pk *)b)->v;
    return x > y ? -1 : x < y;
}

int pm_period_peaks(const double *v, int nf, int larger, int k, int sep, int *idx)
{
    if (nf < 3 || k < 1) return 0;
    Pk *c = malloc(sizeof(Pk) * (size_t)nf);
    if (!c) return 0;
    int nc = 0;
    for (int i = 0; i < nf; i++) {
        double a = larger ? v[i] : -v[i];
        double l = i > 0 ? (larger ? v[i - 1] : -v[i - 1]) : -INFINITY;
        double r = i + 1 < nf ? (larger ? v[i + 1] : -v[i + 1]) : -INFINITY;
        if (isfinite(a) && a >= l && a >= r) { c[nc].v = a; c[nc].i = i; nc++; }
    }
    qsort(c, (size_t)nc, sizeof(Pk), cmp_pk_desc);
    int got = 0;
    for (int j = 0; j < nc && got < k; j++) {
        int ok = 1;
        for (int q = 0; q < got; q++) if (abs(idx[q] - c[j].i) < sep) { ok = 0; break; }
        if (ok) idx[got++] = c[j].i;
    }
    free(c);
    return got;
}

double pm_period_refine(PmPerMethod meth, const double *t, const double *y, const double *err, int n,
                        double f, double df, int m, double *val)
{
    enum { NS = 401 };
    double fs[NS], v[NS];
    for (int k = 0; k < NS; k++) fs[k] = f - df + 2 * df * k / (NS - 1);
    int r = meth == PM_PER_LS ? pm_lomb_scargle(t, y, err, n, fs, NS, v)
          : meth == PM_PER_PDM ? pm_pdm(t, y, n, fs, NS, 10, v)
          : pm_fourier_scan(t, y, err, n, fs, NS, m, v);
    if (r) { if (val) *val = NAN; return f; }
    int b = 0;
    for (int k = 1; k < NS; k++) if (fs[k] > 0 && (meth == PM_PER_PDM ? v[k] < v[b] : v[k] > v[b])) b = k;
    if (val) *val = v[b];
    return fs[b];
}
