/* Photometria — curva de fase de asteroides (ver phase.h).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "phase.h"
#include "gettext.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define DEG (M_PI / 180.0)

double pm_reduced_mag(double m, double r, double delta)
{
    if (!(r > 0) || !(delta > 0)) return NAN;
    return m - 5.0 * log10(r * delta);
}

double pm_phase_angle(double r, double delta, double R)
{
    if (!(r > 0) || !(delta > 0) || !(R > 0)) return NAN;
    double c = (r * r + delta * delta - R * R) / (2 * r * delta);
    if (c > 1) c = 1;
    if (c < -1) c = -1;
    return acos(c) / DEG;
}

/* ---------- H,G (Bowell et al. 1989, forma de dos exponenciales) ---------- */

void pm_phase_hg_basis(double alpha, double hg[2])
{
    double t = tan(fabs(alpha) * DEG / 2);
    hg[0] = exp(-3.33 * pow(t, 0.63));
    hg[1] = exp(-1.87 * pow(t, 1.22));
}

/* ---------- H,G1,G2 (Muinonen et al. 2010): splines cúbicos sujetos ---------- */

typedef struct { int n; double x[9], y[9], m[9]; } Spline;   /* m: derivadas en los nodos */

/* Spline cúbico con derivadas dadas en los extremos (x en radianes). */
static void spline_init(Spline *s, int n, const double *xd, const double *y, double d0, double d1)
{
    s->n = n;
    for (int i = 0; i < n; i++) { s->x[i] = xd[i] * DEG; s->y[i] = y[i]; }
    /* Sistema tridiagonal para las pendientes m_i. */
    double a[9], b[9], c[9], r[9];
    b[0] = 1; c[0] = 0; a[0] = 0; r[0] = d0;
    b[n - 1] = 1; a[n - 1] = 0; c[n - 1] = 0; r[n - 1] = d1;
    for (int i = 1; i < n - 1; i++) {
        double h0 = s->x[i] - s->x[i - 1], h1 = s->x[i + 1] - s->x[i];
        a[i] = 1 / h0; c[i] = 1 / h1; b[i] = 2 / h0 + 2 / h1;
        r[i] = 3 * ((s->y[i] - s->y[i - 1]) / (h0 * h0) + (s->y[i + 1] - s->y[i]) / (h1 * h1));
    }
    for (int i = 1; i < n; i++) {       /* Thomas */
        double w = a[i] / b[i - 1];
        b[i] -= w * c[i - 1]; r[i] -= w * r[i - 1];
    }
    s->m[n - 1] = r[n - 1] / b[n - 1];
    for (int i = n - 2; i >= 0; i--) s->m[i] = (r[i] - c[i] * s->m[i + 1]) / b[i];
}

static double spline_eval(const Spline *s, double x)
{
    int i = 0;
    while (i < s->n - 2 && x > s->x[i + 1]) i++;
    double h = s->x[i + 1] - s->x[i], t = (x - s->x[i]) / h, t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * s->y[i] + (t3 - 2 * t2 + t) * h * s->m[i]
         + (-2 * t3 + 3 * t2) * s->y[i + 1] + (t3 - t2) * h * s->m[i + 1];
}

static Spline SP1, SP2, SP3;
static int sp_ready;

static void sp_init(void)
{
    if (sp_ready) return;
    static const double x12[6] = { 7.5, 30, 60, 90, 120, 150 };
    static const double y1[6] = { 7.5e-1, 3.3486016e-1, 1.3410560e-1, 5.1104756e-2, 2.1465687e-2, 3.6396989e-3 };
    static const double y2[6] = { 9.25e-1, 6.2884169e-1, 3.1755495e-1, 1.2716367e-1, 2.2373903e-2, 1.6505689e-4 };
    static const double x3[9] = { 0, 0.3, 1, 2, 4, 8, 12, 20, 30 };
    static const double y3[9] = { 1, 8.3381185e-1, 5.7735424e-1, 4.2144772e-1, 2.3174230e-1, 1.0348178e-1,
                                  6.1733473e-2, 1.6107006e-2, 0 };
    spline_init(&SP1, 6, x12, y1, -1.9098593, -9.1328612e-2);
    spline_init(&SP2, 6, x12, y2, -5.7295780e-1, -8.6573138e-8);
    spline_init(&SP3, 9, x3, y3, -1.0630097e-1, 0);
    sp_ready = 1;
}

void pm_phase_g1g2_basis(double alpha, double b[3])
{
    sp_init();
    double a = fabs(alpha) * DEG;
    if (a < 7.5 * DEG) {
        b[0] = 1 - 6 * a / M_PI;
        b[1] = 1 - 9 * a / (5 * M_PI);
    } else {
        b[0] = spline_eval(&SP1, a);
        b[1] = spline_eval(&SP2, a);
    }
    b[2] = a < 30 * DEG ? spline_eval(&SP3, a) : 0;
}

/* ---------- modelos ---------- */

const char *pm_phase_model_name(PmPhaseModel m)
{
    switch (m) {
    case PM_PHASE_HG:    return "H, G";
    case PM_PHASE_HG12:  return "H, G12*";
    case PM_PHASE_HG1G2: return "H, G1, G2";
    default:             return "?";
    }
}

const char *pm_phase_param_name(PmPhaseModel m, int j)
{
    if (j == 0) return "H";
    if (m == PM_PHASE_HG) return "G";
    if (m == PM_PHASE_HG12) return "G12*";
    return j == 1 ? "G1" : "G2";
}

double pm_phase_eval(PmPhaseModel m, const double *p, double alpha)
{
    double f;
    if (m == PM_PHASE_HG) {
        double b[2];
        pm_phase_hg_basis(alpha, b);
        f = (1 - p[1]) * b[0] + p[1] * b[1];
    } else {
        double b[3], g1, g2;
        pm_phase_g1g2_basis(alpha, b);
        if (m == PM_PHASE_HG12) { g1 = 0.84293649 * p[1]; g2 = 0.53513350 * (1 - p[1]); }
        else { g1 = p[1]; g2 = p[2]; }
        f = g1 * b[0] + g2 * b[1] + (1 - g1 - g2) * b[2];
    }
    if (!(f > 0)) return NAN;
    return p[0] - 2.5 * log10(f);
}

/* ---------- t de Student ---------- */

/* Fracción continua de la beta incompleta (Lentz). */
static double betacf(double a, double b, double x)
{
    const double tiny = 1e-300;
    double qab = a + b, qap = a + 1, qam = a - 1, c = 1, d = 1 - qab * x / qap;
    if (fabs(d) < tiny) d = tiny;
    d = 1 / d;
    double h = d;
    for (int m = 1; m <= 300; m++) {
        int m2 = 2 * m;
        double aa = m * (b - m) * x / ((qam + m2) * (a + m2));
        d = 1 + aa * d; if (fabs(d) < tiny) d = tiny;
        c = 1 + aa / c; if (fabs(c) < tiny) c = tiny;
        d = 1 / d; h *= d * c;
        aa = -(a + m) * (qab + m) * x / ((a + m2) * (qap + m2));
        d = 1 + aa * d; if (fabs(d) < tiny) d = tiny;
        c = 1 + aa / c; if (fabs(c) < tiny) c = tiny;
        d = 1 / d;
        double del = d * c;
        h *= del;
        if (fabs(del - 1) < 1e-14) break;
    }
    return h;
}

static double betai(double a, double b, double x)
{
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    double bt = exp(lgamma(a + b) - lgamma(a) - lgamma(b) + a * log(x) + b * log(1 - x));
    if (x < (a + 1) / (a + b + 2)) return bt * betacf(a, b, x) / a;
    return 1 - bt * betacf(b, a, 1 - x) / b;
}

static double t_cdf(double t, int nu)
{
    double x = nu / (nu + t * t), q = 0.5 * betai(nu / 2.0, 0.5, x);
    return t > 0 ? 1 - q : q;
}

double pm_student_t(double p, int nu)
{
    if (nu < 1 || !(p > 0 && p < 1)) return NAN;
    double lo = -1e3, hi = 1e3;
    for (int i = 0; i < 200; i++) {
        double mid = 0.5 * (lo + hi);
        if (t_cdf(mid, nu) < p) lo = mid; else hi = mid;
    }
    return 0.5 * (lo + hi);
}

/* ---------- ajuste (Levenberg-Marquardt) ---------- */

static int solve3(double A[3][3], double *b, int n)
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

static double chi2(PmPhaseModel m, const double *p, const double *a, const double *y, const double *w, int n)
{
    double s = 0;
    for (int i = 0; i < n; i++) {
        double r = y[i] - pm_phase_eval(m, p, a[i]);
        if (!isfinite(r)) return INFINITY;
        s += w[i] * r * r;
    }
    return s;
}

int pm_phase_fit(PmPhaseModel m, const double *alpha, const double *hr, const double *err, int n,
                 int weighted, PmPhaseFit *f, char *msg, size_t len)
{
    memset(f, 0, sizeof *f);
    f->model = m;
    int np = m == PM_PHASE_HG1G2 ? 3 : 2;
    f->np = np;
    double *a = malloc(sizeof(double) * (size_t)(n > 0 ? n : 1)), *y = malloc(sizeof(double) * (size_t)(n > 0 ? n : 1)),
           *w = malloc(sizeof(double) * (size_t)(n > 0 ? n : 1));
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (!isfinite(alpha[i]) || !isfinite(hr[i])) continue;
        double wi = 1;
        if (weighted) {
            if (!err || !(err[i] > 0)) continue;
            wi = 1 / (err[i] * err[i]);
        }
        a[k] = alpha[i]; y[k] = hr[i]; w[k] = wi; k++;
    }
    f->n = k;
    if (k <= np) {
        snprintf(msg, len, _("hacen falta al menos %d noches con ángulo de fase y magnitud para %s"), np + 1, pm_phase_model_name(m));
        free(a); free(y); free(w);
        return -1;
    }
    /* Valores iniciales: H de la noche de menor fase, pendientes típicas. */
    int i0 = 0;
    for (int i = 1; i < k; i++) if (a[i] < a[i0]) i0 = i;
    double p[3] = { y[i0] - 0.04 * a[i0], 0.15, 0.25 };
    if (m == PM_PHASE_HG12) p[1] = 0.5;
    if (m == PM_PHASE_HG1G2) { p[1] = 0.3; p[2] = 0.3; }
    double lam = 1e-3, c = chi2(m, p, a, y, w, k);
    if (!isfinite(c)) { p[1] = m == PM_PHASE_HG1G2 ? 0.3 : 0.5; c = chi2(m, p, a, y, w, k); }
    double JtJ[3][3];
    for (int it = 0; it < 500; it++) {
        double J[3][3] = { { 0 } }, g[3] = { 0 };
        for (int i = 0; i < k; i++) {
            double f0 = pm_phase_eval(m, p, a[i]), d[3];
            for (int j = 0; j < np; j++) {
                double q[3] = { p[0], p[1], p[2] }, h = 1e-6 * fmax(1, fabs(p[j]));
                q[j] += h;
                d[j] = (pm_phase_eval(m, q, a[i]) - f0) / h;
            }
            double r = y[i] - f0;
            for (int j = 0; j < np; j++) {
                g[j] += w[i] * d[j] * r;
                for (int l = 0; l < np; l++) J[j][l] += w[i] * d[j] * d[l];
            }
        }
        memcpy(JtJ, J, sizeof J);
        int better = 0;
        double step = 0;
        while (lam < 1e12) {
            double A[3][3], b[3];
            memcpy(A, J, sizeof A);
            for (int j = 0; j < np; j++) { A[j][j] *= 1 + lam; b[j] = g[j]; }
            if (solve3(A, b, np)) { lam *= 10; continue; }
            double q[3] = { p[0], p[1], p[2] };
            for (int j = 0; j < np; j++) q[j] += b[j];
            double cn = chi2(m, q, a, y, w, k);
            if (cn < c) {
                step = 0;
                for (int j = 0; j < np; j++) step = fmax(step, fabs(b[j]));
                memcpy(p, q, sizeof p);
                better = cn < c - 1e-15 * (1 + c);
                c = cn; lam = fmax(lam / 10, 1e-12);
                break;
            }
            lam *= 10;
        }
        if (!better || step < 1e-10) break;
    }
    /* Covarianza: (JᵀWJ)⁻¹ · χ²/(n − p). */
    int dof = k - np;
    double s2 = c / dof, cov[3];
    for (int j = 0; j < np; j++) {
        double A[3][3], b[3] = { 0, 0, 0 };
        memcpy(A, JtJ, sizeof A);
        b[j] = 1;
        cov[j] = solve3(A, b, np) ? NAN : b[j];
    }
    double tq = pm_student_t(0.975, dof);
    double rs = 0;
    for (int i = 0; i < k; i++) { double r = y[i] - pm_phase_eval(m, p, a[i]); rs += r * r; }
    for (int j = 0; j < np; j++) {
        f->p[j] = p[j];
        f->se[j] = sqrt(cov[j] * s2);
        f->lo[j] = p[j] - tq * f->se[j];
        f->hi[j] = p[j] + tq * f->se[j];
    }
    f->rms = sqrt(rs / k);
    f->dof = dof;
    f->ok = isfinite(c) && isfinite(f->se[0]);
    free(a); free(y); free(w);
    if (!f->ok) { snprintf(msg, len, _("el ajuste no convergió")); return -1; }
    msg[0] = 0;
    return 0;
}

/* ---------- una noche ---------- */

static int cmpd(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static double pct(const double *s, int n, double q)
{
    double x = q * (n - 1);
    int i = (int)floor(x);
    if (i >= n - 1) return s[n - 1];
    return s[i] + (x - i) * (s[i + 1] - s[i]);
}

void pm_phase_night_from(const double *mag, const double *err, int n, PmPhaseNight *o)
{
    double *s = malloc(sizeof(double) * (size_t)(n > 0 ? n : 1)), se = 0;
    int k = 0;
    for (int i = 0; i < n; i++) if (isfinite(mag[i])) {
        s[k++] = mag[i];
        if (err && isfinite(err[i])) se += err[i] * err[i];
    }
    o->n = k;
    if (!k) { o->mag = o->err = o->range = NAN; free(s); return; }
    qsort(s, (size_t)k, sizeof *s, cmpd);
    o->mag = pct(s, k, 0.5);
    o->err = err ? sqrt(se) / k : NAN;
    o->range = k >= 5 ? pct(s, k, 0.9) - pct(s, k, 0.1) : NAN;
    free(s);
}

/* ---------- tabla de noches ---------- */

int pm_phase_load(const char *path, PmPhaseNight **out, char *msg, size_t len)
{
    *out = NULL;
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(msg, len, _("no se pudo abrir «%s»"), path); return -1; }
    int cap = 32, n = 0;
    PmPhaseNight *v = calloc((size_t)cap, sizeof *v);
    char line[512];
    while (fgets(line, sizeof line, f)) {
        for (char *c = line; *c; c++) if (*c == ',' || *c == ';' || *c == '\t') *c = ' ';
        char *s = line;
        while (*s == ' ') s++;
        if (*s == '#' || *s == '\n' || *s == '\r' || !*s) continue;
        char nm[64];
        double x[6];
        int k = sscanf(s, "%63s %lf %lf %lf %lf %lf", nm, &x[0], &x[1], &x[2], &x[3], &x[4]);
        if (k < 5) continue;      /* encabezado u otra cosa */
        if (n == cap) { cap *= 2; v = realloc(v, sizeof *v * (size_t)cap); }
        PmPhaseNight *p = &v[n++];
        memset(p, 0, sizeof *p);
        snprintf(p->night, sizeof p->night, "%.15s", nm);
        p->r = x[0]; p->delta = x[1]; p->alpha = x[2]; p->mag = x[3];
        p->err = k >= 6 ? x[4] : NAN;
        p->range = NAN;
        p->use = 1;
    }
    fclose(f);
    if (!n) { free(v); snprintf(msg, len, _("«%s» no tiene noches (columnas: noche, r, Δ, α, mag, error)"), path); return -1; }
    *out = v;
    msg[0] = 0;
    return n;
}

int pm_phase_save(const char *path, const PmPhaseNight *nt, int n, const PmPhaseFit *f, char *msg, size_t len)
{
    FILE *o = fopen(path, "w");
    if (!o) { snprintf(msg, len, _("no se pudo escribir «%s»"), path); return -1; }
    if (f && f->ok) {
        fprintf(o, "# Photometria: ajuste %s con %d noches (rms %.3f mag); intervalos del 95 %%\n", pm_phase_model_name(f->model), f->n, f->rms);
        for (int j = 0; j < f->np; j++)
            fprintf(o, "# %s = %.4f [%.4f, %.4f]\n", pm_phase_param_name(f->model, j), f->p[j], f->lo[j], f->hi[j]);
    }
    fprintf(o, "noche,r_UA,delta_UA,alfa_grados,mag,error,mag_reducida,usada%s\n", f && f->ok ? ",modelo,residuo" : "");
    for (int i = 0; i < n; i++) {
        const PmPhaseNight *p = &nt[i];
        double h = pm_reduced_mag(p->mag, p->r, p->delta);
        fprintf(o, "%s,%.4f,%.4f,%.3f,%.4f,%.4f,%.4f,%d", p->night, p->r, p->delta, p->alpha, p->mag, p->err, h, p->use);
        if (f && f->ok) {
            double mo = pm_phase_eval(f->model, f->p, p->alpha);
            fprintf(o, ",%.4f,%.4f", mo, h - mo);
        }
        fputc('\n', o);
    }
    fclose(o);
    msg[0] = 0;
    return 0;
}

/* ---------- tamaño y forma ---------- */

double pm_ast_diameter(double hv, double pv)
{
    if (!(pv > 0) || !isfinite(hv)) return NAN;
    return 1329.0 / sqrt(pv) * pow(10, -hv / 5);
}

double pm_ast_albedo(double hv, double d_km)
{
    if (!(d_km > 0) || !isfinite(hv)) return NAN;
    double x = 1329.0 / d_km * pow(10, -hv / 5);
    return x * x;
}

const PmAstType *pm_ast_types(void)
{
    /* Albedos: Mainzer et al. (2011, ApJ 741, 90) y DeMeo y Carry (2013); pendientes de la
     * amplitud: Zappalà et al. (1990, A&A 231, 548); colores V − R: Dandy et al. (2003). */
    static const PmAstType t[] = {
        { "C", 0.06, 0.03, 0.10, 0.015, 0.38 },
        { "S", 0.25, 0.15, 0.35, 0.030, 0.46 },
        { "M / X", 0.15, 0.10, 0.25, 0.013, 0.40 },
        { "E", 0.45, 0.35, 0.60, 0.013, 0.40 },
        { "V", 0.35, 0.25, 0.50, 0.030, 0.47 },
        { "D / P", 0.05, 0.03, 0.08, 0.015, 0.45 },
        { NULL, 0, 0, 0, 0, 0 } };
    return t;
}

double pm_amp_at_zero(double amp, double alpha, double slope)
{
    if (!isfinite(amp) || !isfinite(alpha)) return NAN;
    return amp / (1 + slope * fabs(alpha));
}

double pm_ast_elongation(double amp0)
{
    return isfinite(amp0) ? pow(10, 0.4 * amp0) : NAN;
}

double pm_phase_correct(const PmPhaseFit *f, double mag, double r, double delta, double alpha)
{
    if (!f || !f->ok) return NAN;
    return pm_reduced_mag(mag, r, delta) - (pm_phase_eval(f->model, f->p, alpha) - f->p[0]);
}

double pm_fourier_amplitude(const double *c, int m)
{
    double lo = INFINITY, hi = -INFINITY;
    for (int i = 0; i < 2000; i++) {
        double ph = 2 * M_PI * i / 2000.0, v = c[0];
        for (int k = 1; k <= m; k++) v += c[2 * k - 1] * cos(k * ph) + c[2 * k] * sin(k * ph);
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    return hi - lo;
}
