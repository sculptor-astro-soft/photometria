/* Photometria — física de cometas (ver cometphys.h).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "cometphys.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define DEG (M_PI / 180.0)

/* ---------- Sol y ángulos de posición ---------- */

void pm_sun_radec(double jd, double *ra, double *dec, double *R)
{
    double T = (jd - 2451545.0) / 36525.0;
    double L0 = fmod(280.46646 + 36000.76983 * T + 0.0003032 * T * T, 360);
    double M = fmod(357.52911 + 35999.05029 * T - 0.0001537 * T * T, 360) * DEG;
    double e = 0.016708634 - 0.000042037 * T;
    double C = (1.914602 - 0.004817 * T - 0.000014 * T * T) * sin(M) + (0.019993 - 0.000101 * T) * sin(2 * M) + 0.000289 * sin(3 * M);
    /* Longitud referida al equinoccio J2000 (Meeus 25: λ − 0.01397° por año), como el WCS. */
    double lon = (L0 + C - 1.397 * T) * DEG, nu = M + C * DEG;
    double eps = 23.4392911 * DEG;
    *ra = fmod(atan2(cos(eps) * sin(lon), cos(lon)) / DEG + 360, 360);
    *dec = asin(sin(eps) * sin(lon)) / DEG;
    if (R) *R = 1.000001018 * (1 - e * e) / (1 + e * cos(nu));
}

double pm_position_angle(double ra1, double dec1, double ra2, double dec2)
{
    double da = (ra2 - ra1) * DEG, d1 = dec1 * DEG, d2 = dec2 * DEG;
    double pa = atan2(sin(da) * cos(d2), cos(d1) * sin(d2) - sin(d1) * cos(d2) * cos(da)) / DEG;
    return fmod(pa + 360, 360);
}

double pm_antisolar_pa(double jd, double ra, double dec)
{
    double sr, sd;
    pm_sun_radec(jd, &sr, &sd, NULL);
    return fmod(pm_position_angle(ra, dec, sr, sd) + 180, 360);
}

/* ---------- perfil de la coma ---------- */

static int cmpd(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static double median(double *v, int n)
{
    if (n <= 0) return NAN;
    qsort(v, (size_t)n, sizeof *v, cmpd);
    return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

double pm_coma_sky(const PmImage *img, int c, double cx, double cy, double r1, double r2)
{
    const float *p = pm_plane(img, c);
    int x0 = (int)floor(cx - r2), x1 = (int)ceil(cx + r2), y0 = (int)floor(cy - r2), y1 = (int)ceil(cy + r2);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > img->w - 1) x1 = img->w - 1;
    if (y1 > img->h - 1) y1 = img->h - 1;
    size_t cap = (size_t)(x1 - x0 + 1) * (size_t)(y1 - y0 + 1), k = 0;
    if (x1 < x0 || y1 < y0) return NAN;
    double *v = malloc(sizeof(double) * cap);
    for (int j = y0; j <= y1; j++)
        for (int i = x0; i <= x1; i++) {
            double d = hypot(i + 0.5 - cx, j + 0.5 - cy);
            float f = p[(size_t)j * img->w + i];
            if (d >= r1 && d <= r2 && isfinite(f)) v[k++] = f;
        }
    double m = NAN;
    for (int it = 0; it < 5 && k > 5; it++) {
        double *t = malloc(sizeof(double) * k);
        memcpy(t, v, sizeof(double) * k);
        m = median(t, (int)k);
        for (size_t i = 0; i < k; i++) t[i] = fabs(v[i] - m);
        double s = 1.4826 * median(t, (int)k);
        free(t);
        size_t q = 0;
        for (size_t i = 0; i < k; i++) if (fabs(v[i] - m) <= 3 * s || s == 0) v[q++] = v[i];
        if (q == k) break;
        k = q;
    }
    if (k > 0 && k <= 5) m = median(v, (int)k);
    free(v);
    return m;
}

int pm_coma_profile(const PmImage *img, int c, double cx, double cy, double r0, double r1, double dr, double sky,
                    double *r, double *v, double *e, int maxn)
{
    const float *p = pm_plane(img, c);
    int nb = (int)ceil((r1 - r0) / dr);
    if (nb > maxn) nb = maxn;
    if (nb <= 0) return 0;
    double **bv = calloc((size_t)nb, sizeof *bv), *sr = calloc((size_t)nb, sizeof *sr);
    int *bn = calloc((size_t)nb, sizeof *bn), *bc = calloc((size_t)nb, sizeof *bc);
    int x0 = (int)floor(cx - r1), x1 = (int)ceil(cx + r1), y0 = (int)floor(cy - r1), y1 = (int)ceil(cy + r1);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > img->w - 1) x1 = img->w - 1;
    if (y1 > img->h - 1) y1 = img->h - 1;
    for (int j = y0; j <= y1; j++)
        for (int i = x0; i <= x1; i++) {
            double d = hypot(i + 0.5 - cx, j + 0.5 - cy);
            int b = (int)floor((d - r0) / dr);
            float f = p[(size_t)j * img->w + i];
            if (b < 0 || b >= nb || !isfinite(f)) continue;
            if (bn[b] == bc[b]) { bc[b] = bc[b] ? 2 * bc[b] : 64; bv[b] = realloc(bv[b], sizeof(double) * (size_t)bc[b]); }
            bv[b][bn[b]++] = f - sky;
            sr[b] += d;
        }
    int k = 0;
    for (int b = 0; b < nb; b++) {
        if (bn[b] >= 3) {
            r[k] = sr[b] / bn[b];
            double *t = malloc(sizeof(double) * (size_t)bn[b]);
            memcpy(t, bv[b], sizeof(double) * (size_t)bn[b]);
            double m = median(t, bn[b]);
            for (int i = 0; i < bn[b]; i++) t[i] = fabs(bv[b][i] - m);
            double s = 1.4826 * median(t, bn[b]);
            free(t);
            v[k] = m;
            e[k] = 1.2533 * s / sqrt(bn[b]);
            k++;
        }
        free(bv[b]);
    }
    free(bv); free(sr); free(bn); free(bc);
    return k;
}

int pm_coma_slope(const double *r, const double *v, const double *e, int n, double rmin, double rmax,
                  double *slope, double *err, double *icpt)
{
    double sw = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (r[i] < rmin || r[i] > rmax || !(v[i] > 0) || !(r[i] > 0)) continue;
        double x = log10(r[i]), y = log10(v[i]);
        double sy_ = e && e[i] > 0 ? e[i] / (v[i] * M_LN10) : 0.01;
        double w = 1 / (sy_ * sy_);
        sw += w; sx += w * x; sy += w * y; sxx += w * x * x; sxy += w * x * y;
        k++;
    }
    *slope = *err = NAN;
    if (k < 3) return -1;
    double D = sw * sxx - sx * sx;
    if (!(D > 0)) return -1;
    *slope = (sw * sxy - sx * sy) / D;
    if (icpt) *icpt = (sxx * sy - sx * sxy) / D;
    /* Error escalado por la dispersión de los puntos (los anillos vecinos están correlacionados). */
    double a = (sxx * sy - sx * sxy) / D, chi = 0;
    for (int i = 0; i < n; i++) {
        if (r[i] < rmin || r[i] > rmax || !(v[i] > 0) || !(r[i] > 0)) continue;
        double x = log10(r[i]), y = log10(v[i]), sy_ = e && e[i] > 0 ? e[i] / (v[i] * M_LN10) : 0.01;
        double d = (y - a - *slope * x) / sy_;
        chi += d * d;
    }
    double s2 = chi / (k - 2);
    *err = sqrt(sw / D * (s2 > 1 ? s2 : 1));
    return 0;
}

static int solve3(double A[3][3], double *b)
{
    for (int k = 0; k < 3; k++) {
        int pv = k;
        for (int i = k + 1; i < 3; i++) if (fabs(A[i][k]) > fabs(A[pv][k])) pv = i;
        if (fabs(A[pv][k]) < 1e-300) return -1;
        if (pv != k) {
            for (int j = 0; j < 3; j++) { double t = A[k][j]; A[k][j] = A[pv][j]; A[pv][j] = t; }
            double t = b[k]; b[k] = b[pv]; b[pv] = t;
        }
        for (int i = k + 1; i < 3; i++) {
            double f = A[i][k] / A[k][k];
            for (int j = k; j < 3; j++) A[i][j] -= f * A[k][j];
            b[i] -= f * b[k];
        }
    }
    for (int k = 2; k >= 0; k--) {
        for (int j = k + 1; j < 3; j++) b[k] -= A[k][j] * b[j];
        b[k] /= A[k][k];
    }
    return 0;
}

int pm_coma_slope_sky(const double *r, const double *v, const double *e, int n, double rmin, double rmax,
                      double *slope, double *err, double *amp, double *c)
{
    double sl, er, a0;
    *slope = *err = NAN;
    if (pm_coma_slope(r, v, e, n, rmin, rmax, &sl, &er, &a0)) return -1;
    double p[3] = { a0 * M_LN10, sl, 0 };      /* ln A, k, c */
    int k = 0;
    for (int i = 0; i < n; i++) if (r[i] >= rmin && r[i] <= rmax && r[i] > 0 && isfinite(v[i])) k++;
    if (k < 5) return -1;
    double lam = 1e-3, chi = INFINITY, JtJ[3][3];
    for (int it = 0; it < 200; it++) {
        double J[3][3] = { { 0 } }, g[3] = { 0 }, c0 = 0;
        for (int i = 0; i < n; i++) {
            if (r[i] < rmin || r[i] > rmax || !(r[i] > 0) || !isfinite(v[i])) continue;
            double w = e && e[i] > 0 ? 1 / (e[i] * e[i]) : 1, pw = exp(p[0] + p[1] * log(r[i]));
            double res = v[i] - (pw + p[2]), d[3] = { pw, pw * log(r[i]), 1 };
            c0 += w * res * res;
            for (int a = 0; a < 3; a++) { g[a] += w * d[a] * res; for (int b = 0; b < 3; b++) J[a][b] += w * d[a] * d[b]; }
        }
        chi = c0;
        memcpy(JtJ, J, sizeof J);
        int better = 0;
        double step = 0;
        while (lam < 1e12) {
            double A[3][3], b[3] = { g[0], g[1], g[2] };
            memcpy(A, J, sizeof A);
            for (int a = 0; a < 3; a++) A[a][a] *= 1 + lam;
            if (solve3(A, b)) { lam *= 10; continue; }
            double q[3] = { p[0] + b[0], p[1] + b[1], p[2] + b[2] }, cn = 0;
            for (int i = 0; i < n; i++) {
                if (r[i] < rmin || r[i] > rmax || !(r[i] > 0) || !isfinite(v[i])) continue;
                double w = e && e[i] > 0 ? 1 / (e[i] * e[i]) : 1, res = v[i] - (exp(q[0] + q[1] * log(r[i])) + q[2]);
                cn += w * res * res;
            }
            if (cn < chi) {
                step = fmax(fabs(b[0]), fmax(fabs(b[1]), fabs(b[2]) / (1 + fabs(p[2]))));
                memcpy(p, q, sizeof p);
                chi = cn; lam = fmax(lam / 10, 1e-12); better = 1;
                break;
            }
            lam *= 10;
        }
        if (!better || step < 1e-9) break;
    }
    double A[3][3], b[3] = { 0, 1, 0 };
    memcpy(A, JtJ, sizeof A);
    if (solve3(A, b)) return -1;
    double s2 = chi / (k - 3);
    *slope = p[1];
    *err = sqrt(b[1] * (s2 > 1 ? s2 : 1));
    if (amp) *amp = exp(p[0]);
    if (c) *c = p[2];
    return isfinite(*slope) ? 0 : -1;
}

/* ---------- polvo ---------- */

double pm_dust_production(double afrho_cm, double a_m, double rho_kgm3, double v_ms, double p)
{
    if (!(afrho_cm > 0) || !(p > 0)) return NAN;
    return 2.0 / 3.0 * a_m * rho_kgm3 * v_ms * (afrho_cm * 0.01) / p;
}

double pm_dust_velocity(double r_au) { return r_au > 0 ? 465.0 / sqrt(r_au) : NAN; }

/* ---------- perfil azimutal ---------- */

int pm_azimuthal_profile(const PmImage *img, int c, double cx, double cy, double r1, double r2, int nb, double *ang, double *v)
{
    const float *p = pm_plane(img, c);
    double **bv = calloc((size_t)nb, sizeof *bv);
    int *bn = calloc((size_t)nb, sizeof *bn), *bc = calloc((size_t)nb, sizeof *bc);
    int x0 = (int)floor(cx - r2), x1 = (int)ceil(cx + r2), y0 = (int)floor(cy - r2), y1 = (int)ceil(cy + r2);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > img->w - 1) x1 = img->w - 1;
    if (y1 > img->h - 1) y1 = img->h - 1;
    size_t tot = 0;
    for (int j = y0; j <= y1; j++)
        for (int i = x0; i <= x1; i++) {
            double dx = i + 0.5 - cx, dy = j + 0.5 - cy, d = hypot(dx, dy);
            float f = p[(size_t)j * img->w + i];
            if (d < r1 || d > r2 || !isfinite(f)) continue;
            double a = atan2(dy, dx);
            if (a < 0) a += 2 * M_PI;
            int b = (int)(a / (2 * M_PI) * nb) % nb;
            if (bn[b] == bc[b]) { bc[b] = bc[b] ? 2 * bc[b] : 32; bv[b] = realloc(bv[b], sizeof(double) * (size_t)bc[b]); }
            bv[b][bn[b]++] = f;
            tot++;
        }
    double *all = malloc(sizeof(double) * (tot ? tot : 1));
    size_t q = 0;
    for (int b = 0; b < nb; b++) for (int i = 0; i < bn[b]; i++) all[q++] = bv[b][i];
    double m0 = median(all, (int)q);
    free(all);
    int ok = 0;
    for (int b = 0; b < nb; b++) {
        ang[b] = (b + 0.5) * 360.0 / nb;
        v[b] = bn[b] >= 2 ? median(bv[b], bn[b]) - m0 : NAN;
        if (bn[b] >= 2) ok++;
        free(bv[b]);
    }
    free(bv); free(bn); free(bc);
    return ok;
}

double pm_circular_peak(const double *v, int nb)
{
    int im = -1;
    for (int i = 0; i < nb; i++) if (isfinite(v[i]) && (im < 0 || v[i] > v[im])) im = i;
    if (im < 0) return NAN;
    double a = v[(im + nb - 1) % nb], b = v[im], c = v[(im + 1) % nb];
    double den = a - 2 * b + c, x = 0;
    if (isfinite(a) && isfinite(c) && den < 0) x = 0.5 * (a - c) / den;
    if (x > 0.5) x = 0.5;
    if (x < -0.5) x = -0.5;
    return im + x;
}

/* ---------- estallidos ---------- */

typedef struct { double t, m, e; int i; } Pt;

static int cmp_pt(const void *a, const void *b)
{
    double x = ((const Pt *)a)->t, y = ((const Pt *)b)->t;
    return (x > y) - (x < y);
}

int pm_find_outbursts(const double *t, const double *m, const double *e, int n, double window, double dmin, double nsig,
                      PmOutburst *out, int maxo, double *base)
{
    Pt *p = malloc(sizeof *p * (size_t)(n > 0 ? n : 1));
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (base) base[i] = NAN;
        if (isfinite(t[i]) && isfinite(m[i])) { p[k].t = t[i]; p[k].m = m[i]; p[k].e = e ? e[i] : NAN; p[k].i = i; k++; }
    }
    qsort(p, (size_t)k, sizeof *p, cmp_pt);
    double *bl = malloc(sizeof(double) * (size_t)(k ? k : 1)), *sg = malloc(sizeof(double) * (size_t)(k ? k : 1));
    int *flag = calloc((size_t)(k ? k : 1), sizeof(int));
    double *tmp = malloc(sizeof(double) * (size_t)(k ? k : 1));
    /* Base: solo puntos normales anteriores, para que un estallido no se tape a sí mismo. */
    for (int i = 0; i < k; i++) {
        int q = 0;
        for (int j = i - 1; j >= 0 && p[i].t - p[j].t <= window; j--) if (!flag[j]) tmp[q++] = p[j].m;
        bl[i] = sg[i] = NAN;
        if (q >= 3) {
            double md = median(tmp, q);
            for (int j = 0; j < q; j++) tmp[j] = fabs(tmp[j] - md);
            double s = 1.4826 * median(tmp, q);
            double ei = isfinite(p[i].e) ? p[i].e : 0;
            s = sqrt(s * s + ei * ei);
            if (s < 1e-4) s = 1e-4;
            bl[i] = md;
            sg[i] = s;
            double dm = md - p[i].m;
            if (dm > dmin && dm > nsig * s) flag[i] = 1;
        }
        if (base) base[p[i].i] = bl[i];
    }
    int no = 0;
    for (int i = 0; i < k && no < maxo;) {
        if (!flag[i]) { i++; continue; }
        int j = i;
        while (j + 1 < k && flag[j + 1]) j++;
        PmOutburst o;
        memset(&o, 0, sizeof o);
        o.t_before = i > 0 ? p[i - 1].t : NAN;
        o.t_onset = p[i].t;
        o.npts = j - i + 1;
        o.dm_peak = -INFINITY;
        for (int q = i; q <= j; q++) {
            double dm = bl[q] - p[q].m;
            if (dm > o.dm_peak) { o.dm_peak = dm; o.t_peak = p[q].t; o.sig = dm / sg[q]; }
        }
        if (o.npts >= 2 || o.sig >= 2 * nsig) out[no++] = o;
        i = j + 1;
    }
    free(p); free(bl); free(sg); free(flag); free(tmp);
    return no;
}
