/* Photometria — tiempos de mínimo, O−C, temperatura y distancia (ver minima.h).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "minima.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- Kwee y van Woerden ---------- */

typedef struct { double t, m; } TM;

static int cmp_tm(const void *a, const void *b)
{
    double x = ((const TM *)a)->t, y = ((const TM *)b)->t;
    return (x > y) - (x < y);
}

static double interp(const double *g, int n, double t0, double dt, double t)
{
    double x = (t - t0) / dt;
    int i = (int)floor(x);
    if (i < 0) return g[0];
    if (i >= n - 1) return g[n - 1];
    return g[i] + (x - i) * (g[i + 1] - g[i]);
}

/* Suma de cuadrados de las diferencias entre la rama y su reflejo en T,
 * normalizada a n/2 pares. */
static double kvw_s(const double *g, int n, double t0, double dt, double T)
{
    double s = 0;
    int k = 0;
    double t1 = t0 + (n - 1) * dt;
    for (int i = 0; i < n; i++) {
        double t = t0 + i * dt;
        if (t >= T) break;
        double tr = 2 * T - t;
        if (tr > t1) continue;
        double d = g[i] - interp(g, n, t0, dt, tr);
        s += d * d;
        k++;
    }
    return k >= 3 ? s / k * (n / 2.0) : NAN;
}

int pm_kvw(const double *t, const double *m, int n, double tc, double half, double *T, double *err, int *used)
{
    *T = *err = NAN;
    if (used) *used = 0;
    TM *p = malloc(sizeof *p * (size_t)(n > 0 ? n : 1));
    int k = 0;
    for (int i = 0; i < n; i++)
        if (isfinite(t[i]) && isfinite(m[i]) && fabs(t[i] - tc) <= half) { p[k].t = t[i]; p[k].m = m[i]; k++; }
    if (used) *used = k;
    if (k < 8) { free(p); return -1; }
    qsort(p, (size_t)k, sizeof *p, cmp_tm);
    /* Curva interpolada a pasos iguales, con tantos puntos como observaciones. */
    double t0 = p[0].t, span = p[k - 1].t - t0;
    if (!(span > 0)) { free(p); return -1; }
    int ng = k;
    double dt = span / (ng - 1);
    double *g = malloc(sizeof(double) * (size_t)ng);
    int j = 0;
    for (int i = 0; i < ng; i++) {
        double tt = t0 + i * dt;
        while (j < k - 2 && p[j + 1].t < tt) j++;
        double a = p[j].t, b = p[j + 1].t;
        g[i] = b > a ? p[j].m + (tt - a) / (b - a) * (p[j + 1].m - p[j].m) : p[j].m;
    }
    /* Barrido de T en la mitad central y parábola por el mejor y sus vecinos. */
    double best = NAN, sb = INFINITY;
    for (double tt = t0 + 0.25 * span; tt <= t0 + 0.75 * span; tt += dt / 4) {
        double s = kvw_s(g, ng, t0, dt, tt);
        if (s < sb) { sb = s; best = tt; }
    }
    int ok = -1;
    if (isfinite(best)) {
        double s1 = kvw_s(g, ng, t0, dt, best - dt), s2 = sb, s3 = kvw_s(g, ng, t0, dt, best + dt);
        /* S(x) = A x² + B x + C con x = (T − best)/dt en −1, 0, 1. */
        double A = 0.5 * (s1 + s3) - s2, B = 0.5 * (s3 - s1), C = s2;
        if (A > 0 && isfinite(A)) {
            double x0 = -B / (2 * A);
            if (fabs(x0) <= 1.5) {
                double Z = k / 4.0;
                if (Z < 2) Z = 2;
                double v = (4 * A * C - B * B) / (4 * A * A * (Z - 1));
                *T = best + x0 * dt;
                *err = v > 0 ? sqrt(v) * dt : 0;
                ok = 0;
            }
        }
    }
    free(g);
    free(p);
    return ok;
}

/* ---------- buscar el mínimo de una curva ---------- */

static int cmpd(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

int pm_find_minimum(const double *t, const double *m, int n, double *tc, double *half, int *complete)
{
    *complete = 0;
    TM *p = malloc(sizeof *p * (size_t)(n > 0 ? n : 1));
    int k = 0;
    for (int i = 0; i < n; i++) if (isfinite(t[i]) && isfinite(m[i])) { p[k].t = t[i]; p[k].m = m[i]; k++; }
    if (k < 8) { free(p); return -1; }
    qsort(p, (size_t)k, sizeof *p, cmp_tm);
    double *sm = malloc(sizeof(double) * (size_t)k), w[5];
    for (int i = 0; i < k; i++) {
        int q = 0;
        for (int d = -2; d <= 2; d++) if (i + d >= 0 && i + d < k) w[q++] = p[i + d].m;
        qsort(w, (size_t)q, sizeof *w, cmpd);
        sm[i] = w[q / 2];
    }
    int im = 0;
    for (int i = 1; i < k; i++) if (sm[i] > sm[im]) im = i;
    /* Lo brillante de la noche: percentil 10 de la curva suavizada. */
    double *s2 = malloc(sizeof(double) * (size_t)k);
    memcpy(s2, sm, sizeof(double) * (size_t)k);
    qsort(s2, (size_t)k, sizeof *s2, cmpd);
    double bright = s2[k / 10], lvl = sm[im] - 0.5 * (sm[im] - bright);
    free(s2);
    int a = im, b = im;
    while (a > 0 && sm[a - 1] >= lvl) a--;
    while (b < k - 1 && sm[b + 1] >= lvl) b++;
    *complete = a > 0 && b < k - 1;
    *tc = p[im].t;
    if (*half <= 0) {
        double h = fmax(p[im].t - p[a].t, p[b].t - p[im].t);
        if (!(h > 0)) h = (p[k - 1].t - p[0].t) / 4;
        *half = h;
    }
    free(sm);
    free(p);
    return 0;
}

/* ---------- O − C ---------- */

double pm_epoch(double T, double T0, double P, int secondary)
{
    double x = (T - T0) / P;
    return secondary ? round(x - 0.5) + 0.5 : round(x);
}

double pm_o_minus_c(double T, double E, double T0, double P, double Q)
{
    return T - (T0 + P * E + Q * E * E);
}

static int solve(double A[3][3], double *b, int n)
{
    for (int k = 0; k < n; k++) {
        int pv = k;
        for (int i = k + 1; i < n; i++) if (fabs(A[i][k]) > fabs(A[pv][k])) pv = i;
        if (fabs(A[pv][k]) < 1e-300) return -1;
        if (pv != k) {
            for (int j = 0; j < n; j++) { double x = A[k][j]; A[k][j] = A[pv][j]; A[pv][j] = x; }
            double x = b[k]; b[k] = b[pv]; b[pv] = x;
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

int pm_ephem_fit(const PmMinimum *mn, int n, double T0, double P, int quadratic, PmEphemFit *f, char *msg, size_t len)
{
    memset(f, 0, sizeof *f);
    f->quadratic = quadratic;
    f->dPdt = NAN;
    int np = quadratic ? 3 : 2, k = 0, allerr = 1;
    for (int i = 0; i < n; i++) if (mn[i].use && isfinite(mn[i].T)) { k++; if (!(mn[i].err > 0)) allerr = 0; }
    f->n = k;
    if (!(P > 0)) { snprintf(msg, len, _("falta el período")); return -1; }
    if (k <= np) { snprintf(msg, len, _("hacen falta al menos %d mínimos para la efeméride %s"), np + 1, quadratic ? _("cuadrática") : _("lineal")); return -1; }
    double N[3][3] = { { 0 } }, b[3] = { 0 };
    for (int i = 0; i < n; i++) {
        if (!mn[i].use || !isfinite(mn[i].T)) continue;
        double E = pm_epoch(mn[i].T, T0, P, mn[i].secondary), x[3] = { 1, E, E * E };
        double w = allerr ? 1 / (mn[i].err * mn[i].err) : 1;
        for (int a = 0; a < np; a++) {
            b[a] += w * x[a] * (mn[i].T - T0);
            for (int c = 0; c < np; c++) N[a][c] += w * x[a] * x[c];
        }
    }
    double A[3][3], s[3];
    memcpy(A, N, sizeof A);
    memcpy(s, b, sizeof s);
    if (solve(A, s, np)) { snprintf(msg, len, _("los mínimos no alcanzan para separar los parámetros")); return -1; }
    double c[3] = { s[0], s[1], np > 2 ? s[2] : 0 };
    double chi = 0, rs = 0;
    for (int i = 0; i < n; i++) {
        if (!mn[i].use || !isfinite(mn[i].T)) continue;
        double E = pm_epoch(mn[i].T, T0, P, mn[i].secondary);
        double r = (mn[i].T - T0) - (c[0] + c[1] * E + c[2] * E * E), w = allerr ? 1 / (mn[i].err * mn[i].err) : 1;
        chi += w * r * r;
        rs += r * r;
    }
    double s2 = chi / (k - np), var[3];
    for (int j = 0; j < np; j++) {
        double B[3][3], e[3] = { 0, 0, 0 };
        memcpy(B, N, sizeof B);
        e[j] = 1;
        var[j] = solve(B, e, np) ? NAN : e[j];
    }
    f->T0 = T0 + c[0];
    f->P = c[1];
    f->Q = c[2];
    f->eT0 = sqrt(var[0] * s2);
    f->eP = sqrt(var[1] * s2);
    f->eQ = np > 2 ? sqrt(var[2] * s2) : 0;
    f->rms = sqrt(rs / k);
    if (quadratic) f->dPdt = 2 * f->Q / f->P * 365.25;
    f->ok = isfinite(f->P) && isfinite(f->eP);
    if (!f->ok) { snprintf(msg, len, _("la efeméride no se pudo ajustar")); return -1; }
    msg[0] = 0;
    return 0;
}

/* ---------- temperatura y distancia ---------- */

double pm_teff_bv(double bv0)
{
    if (!isfinite(bv0)) return NAN;
    return 4600.0 * (1.0 / (0.92 * bv0 + 1.7) + 1.0 / (0.92 * bv0 + 0.62));
}

const char *pm_pl_name(PmPLKind k)
{
    switch (k) {
    case PM_PL_CEPHEID: return _("Cefeida clásica");
    case PM_PL_RRLYR:   return _("RR Lyrae");
    case PM_PL_DSCUTI:  return _("δ Scuti (modo fundamental)");
    default:            return "?";
    }
}

double pm_pl_mv(PmPLKind k, double P, double feh)
{
    if (k != PM_PL_RRLYR && !(P > 0)) return NAN;
    switch (k) {
    case PM_PL_CEPHEID: return -2.43 * (log10(P) - 1) - 4.05;           /* Benedict et al. 2007 */
    case PM_PL_RRLYR:   return 0.23 * feh + 0.984;                      /* Catelan y Cortés 2008 (ZW84) */
    case PM_PL_DSCUTI:  return -2.90 * log10(P) - 0.190 * feh - 1.27;   /* McNamara et al. 2004 */
    default:            return NAN;
    }
}

double pm_distance_pc(double v, double mv, double ebv)
{
    if (!isfinite(v) || !isfinite(mv)) return NAN;
    double av = isfinite(ebv) ? 3.1 * ebv : 0;
    return pow(10, (v - mv - av + 5) / 5);
}

/* ---------- tabla ---------- */

int pm_minima_load(const char *path, PmMinimum **out, char *msg, size_t len)
{
    *out = NULL;
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(msg, len, _("no se pudo abrir «%s»"), path); return -1; }
    int cap = 64, n = 0;
    PmMinimum *v = calloc((size_t)cap, sizeof *v);
    char line[512];
    while (fgets(line, sizeof line, f)) {
        for (char *c = line; *c; c++) if (*c == ',' || *c == ';' || *c == '\t') *c = ' ';
        char *s = line;
        while (*s == ' ') s++;
        if (*s == '#') continue;
        double T, e = NAN;
        char ty[16] = "";
        int k = sscanf(s, "%lf %lf %15s", &T, &e, ty);
        if (k < 1 || !(T > 1000)) continue;
        if (T > 10000 && T < 100000) T += 2400000;   /* HJD − 2400000 */
        if (n == cap) { cap *= 2; v = realloc(v, sizeof *v * (size_t)cap); }
        PmMinimum *m = &v[n++];
        memset(m, 0, sizeof *m);
        m->T = T;
        m->err = k >= 2 && e > 0 ? e : NAN;
        m->secondary = k >= 3 && (ty[0] == 's' || ty[0] == 'S' || ty[0] == 'I' || ty[0] == '2');
        m->use = 1;
        snprintf(m->source, sizeof m->source, "%s", _("tabla"));
    }
    fclose(f);
    if (!n) { free(v); snprintf(msg, len, _("«%s» no tiene mínimos (columnas: T, error, p o s)"), path); return -1; }
    *out = v;
    msg[0] = 0;
    return n;
}
