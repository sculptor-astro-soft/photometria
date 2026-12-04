/* Photometria — escalas de tiempo, BJD_TDB, centelleo y ruido rojo.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "timescale.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

double pm_tt_minus_utc(double jd)
{
    /* JD (UTC) desde el que vale cada TAI − UTC (IERS, Bulletin C). */
    static const double ls[][2] = {
        { 2441317.5, 10 }, { 2441499.5, 11 }, { 2441683.5, 12 }, { 2442048.5, 13 }, { 2442413.5, 14 },
        { 2442778.5, 15 }, { 2443144.5, 16 }, { 2443509.5, 17 }, { 2443874.5, 18 }, { 2444239.5, 19 },
        { 2444786.5, 20 }, { 2445151.5, 21 }, { 2445516.5, 22 }, { 2446247.5, 23 }, { 2447161.5, 24 },
        { 2447892.5, 25 }, { 2448257.5, 26 }, { 2448804.5, 27 }, { 2449169.5, 28 }, { 2449534.5, 29 },
        { 2450083.5, 30 }, { 2450630.5, 31 }, { 2451179.5, 32 }, { 2453736.5, 33 }, { 2454832.5, 34 },
        { 2456109.5, 35 }, { 2457204.5, 36 }, { 2457754.5, 37 },
    };
    double tai = 10;
    for (size_t i = 0; i < sizeof ls / sizeof ls[0]; i++) if (jd >= ls[i][0]) tai = ls[i][1];
    return tai + 32.184;
}

double pm_tdb_minus_tt(double jd)
{
    double g = (357.53 + 0.98560028 * (jd - 2451545.0)) * M_PI / 180;
    return 0.001657 * sin(g) + 0.000014 * sin(2 * g);
}

/* Elementos medios J2000 (Standish, «Keplerian elements for approximate
 * positions of the major planets», 1800–2050): a, e, I, L, ϖ, Ω y sus tasas
 * por siglo; masa en masas solares. */
static const struct { double el[6], rate[6], mass; } PL[5] = {
    { { 1.00000261, 0.01671123, -0.00001531, 100.46457166, 102.93768193, 0.0 },
      { 0.00000562, -0.00004392, -0.01294668, 35999.37244981, 0.32327364, 0.0 }, 3.0404e-6 },        /* Tierra-Luna */
    { { 5.20288700, 0.04838624, 1.30439695, 34.39644051, 14.72847983, 100.47390909 },
      { -0.00011607, -0.00013253, -0.00183714, 3034.74612775, 0.21252668, 0.20469106 }, 9.547919e-4 }, /* Júpiter */
    { { 9.53667594, 0.05386179, 2.48599187, 49.95424423, 92.59887831, 113.66242448 },
      { -0.00125060, -0.00050991, 0.00193609, 1222.49362201, -0.41897216, -0.28867794 }, 2.858860e-4 }, /* Saturno */
    { { 19.18916464, 0.04725744, 0.77263783, 313.23810451, 170.95427630, 74.01692503 },
      { -0.00196176, -0.00004397, -0.00242939, 428.48202785, 0.40805281, 0.04240589 }, 4.366244e-5 },   /* Urano */
    { { 30.06992276, 0.00859048, 1.77004347, -55.12002969, 44.96476227, 131.78422574 },
      { 0.00026291, 0.00005105, 0.00035372, 218.45945325, -0.32241464, -0.00508664 }, 5.151389e-5 },    /* Neptuno */
};

/* Heliocéntrica, eclíptica J2000, UA. */
static void planet_helio(int p, double T, double r[3])
{
    const double D = M_PI / 180;
    double a = PL[p].el[0] + PL[p].rate[0] * T, e = PL[p].el[1] + PL[p].rate[1] * T;
    double I = (PL[p].el[2] + PL[p].rate[2] * T) * D, L = PL[p].el[3] + PL[p].rate[3] * T;
    double w = PL[p].el[4] + PL[p].rate[4] * T, O = (PL[p].el[5] + PL[p].rate[5] * T) * D;
    double M = fmod(L - w, 360.0) * D, om = (w * D) - O;
    double E = M;
    for (int it = 0; it < 30; it++) {
        double dE = (E - e * sin(E) - M) / (1 - e * cos(E));
        E -= dE;
        if (fabs(dE) < 1e-14) break;
    }
    double xp = a * (cos(E) - e), yp = a * sqrt(1 - e * e) * sin(E);
    double co = cos(om), so = sin(om), cO = cos(O), sO = sin(O), cI = cos(I), sI = sin(I);
    r[0] = (co * cO - so * sO * cI) * xp + (-so * cO - co * sO * cI) * yp;
    r[1] = (co * sO + so * cO * cI) * xp + (-so * sO + co * cO * cI) * yp;
    r[2] = (so * sI) * xp + (co * sI) * yp;
}

void pm_earth_barycentric(double jd_tdb, double r[3])
{
    double T = (jd_tdb - 2451545.0) / 36525;
    double e[3], sun[3] = { 0, 0, 0 }, mt = 1;
    planet_helio(0, T, e);
    for (int p = 1; p < 5; p++) {
        double q[3];
        planet_helio(p, T, q);
        for (int c = 0; c < 3; c++) sun[c] -= PL[p].mass * q[c];
        mt += PL[p].mass;
    }
    for (int c = 0; c < 3; c++) sun[c] /= mt;
    double ec[3] = { e[0] + sun[0], e[1] + sun[1], e[2] + sun[2] };
    const double eps = 23.43928 * M_PI / 180;
    r[0] = ec[0];
    r[1] = ec[1] * cos(eps) - ec[2] * sin(eps);
    r[2] = ec[1] * sin(eps) + ec[2] * cos(eps);
}

double pm_bjd_tdb(double jd, double ra_deg, double dec_deg)
{
    if (!isfinite(jd) || !isfinite(ra_deg) || !isfinite(dec_deg)) return NAN;
    double tt = jd + pm_tt_minus_utc(jd) / 86400;
    double tdb = tt + pm_tdb_minus_tt(tt) / 86400;
    double r[3];
    pm_earth_barycentric(tdb, r);
    const double D = M_PI / 180;
    double a = ra_deg * D, d = dec_deg * D;
    double proj = r[0] * cos(d) * cos(a) + r[1] * cos(d) * sin(a) + r[2] * sin(d);
    return tdb + 499.004783836 * proj / 86400;
}

double pm_scintillation(double diam_mm, double t, double X, double h)
{
    if (!(diam_mm > 0) || !(t > 0)) return 0;
    if (!(X >= 1)) X = 1;
    if (!isfinite(h)) h = 0;
    double Dcm = diam_mm / 10;
    return 1.5 * 0.09 * pow(Dcm, -2.0 / 3) * pow(X, 1.75) * exp(-h / 8000) / sqrt(2 * t);
}

static int cmpd(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

double pm_red_noise_beta(const double *t, const double *res, int n, double tmin, double tmax, double *sigma1)
{
    if (sigma1) *sigma1 = NAN;
    double *v = malloc(sizeof(double) * (size_t)(n > 0 ? n : 1)), *tt = malloc(sizeof(double) * (size_t)(n > 0 ? n : 1));
    int m = 0;
    for (int i = 0; i < n; i++) if (isfinite(res[i]) && isfinite(t[i])) { v[m] = res[i]; tt[m] = t[i]; m++; }
    if (m < 8) { free(v); free(tt); return NAN; }
    double mu = 0, ss = 0;
    for (int i = 0; i < m; i++) mu += v[i] / m;
    for (int i = 0; i < m; i++) ss += (v[i] - mu) * (v[i] - mu);
    double s1 = sqrt(ss / (m - 1));
    if (sigma1) *sigma1 = s1;
    double cad = (tt[m - 1] - tt[0]) / (m - 1);
    double betas[256];
    int nb = 0;
    for (int N = 2; N <= m / 3 && nb < 256; N++) {
        if (cad > 0 && (N * cad < tmin || N * cad > tmax)) continue;
        int M = m / N;
        if (M < 3) break;
        double bm[4096], mean = 0;
        if (M > 4096) M = 4096;
        for (int b = 0; b < M; b++) {
            double s = 0;
            for (int j = 0; j < N; j++) s += v[b * N + j];
            bm[b] = s / N;
            mean += bm[b] / M;
        }
        double sb = 0;
        for (int b = 0; b < M; b++) sb += (bm[b] - mean) * (bm[b] - mean);
        double sN = sqrt(sb / M), exp = s1 / sqrt(N) * sqrt((double)M / (M - 1));
        if (exp > 0) betas[nb++] = sN / exp;
    }
    free(v); free(tt);
    if (!nb) return NAN;
    qsort(betas, (size_t)nb, sizeof(double), cmpd);
    return nb % 2 ? betas[nb / 2] : 0.5 * (betas[nb / 2 - 1] + betas[nb / 2]);
}
