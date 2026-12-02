/* Photometria — curva de crecimiento y corrección de apertura.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "growth.h"
#include "phot.h"
#include "stats.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pm_growth_free(PmGrowth *g)
{
    free(g->curves);
    memset(g, 0, sizeof *g);
}

double pm_growth_frac(const PmGrowth *g, double r)
{
    if (g->nr < 2 || r < g->r[0] || r > g->r[g->nr - 1]) return NAN;
    for (int i = 1; i < g->nr; i++)
        if (r <= g->r[i]) {
            double t = (r - g->r[i - 1]) / (g->r[i] - g->r[i - 1]);
            return g->frac[i - 1] + t * (g->frac[i] - g->frac[i - 1]);
        }
    return g->frac[g->nr - 1];
}

/* Suma con fracción de píxel y área, en un círculo. */
static void aperture(const PmImage *img, int c, double cx, double cy, double R, double *sum, double *area)
{
    const float *pl = pm_plane(img, c);
    int x0 = (int)floor(cx - R - 1), x1 = (int)ceil(cx + R + 1), y0 = (int)floor(cy - R - 1), y1 = (int)ceil(cy + R + 1);
    double s = 0, a = 0;
    for (int y = y0; y < y1; y++) {
        if (y < 0 || y >= img->h) continue;
        for (int x = x0; x < x1; x++) {
            if (x < 0 || x >= img->w) continue;
            double f = pm_pixel_circle_fraction(x, y, cx, cy, R);
            if (f <= 0) continue;
            float v = pl[(size_t)y * img->w + x];
            if (isnan(v)) continue;
            s += f * v;
            a += f;
        }
    }
    *sum = s;
    *area = a;
}

static double median_d(double *v, int n)
{
    float *t = malloc(sizeof(float) * (size_t)(n > 0 ? n : 1));
    int k = 0;
    for (int i = 0; i < n; i++) if (isfinite(v[i])) t[k++] = (float)v[i];
    double m = k ? pm_median_inplace(t, (size_t)k) : NAN;
    free(t);
    return m;
}

int pm_growth_measure(const PmImage *img, int c, const PmSeeingParams *sp, double gain, double rdnoise,
                      PmGrowth *g, char *msg, size_t len)
{
    memset(g, 0, sizeof *g);
    if (msg && len) msg[0] = '\0';
    PmSeeingParams p = *sp;
    p.gain = gain;
    p.rdnoise = rdnoise;
    PmSeeingResult s;
    char m2[300];
    if (pm_seeing_measure(img, c, &p, &s, m2, sizeof m2)) {
        snprintf(msg, len, "%s", m2);
        pm_seeing_free(&s);
        return -1;
    }
    double F = isfinite(s.fwhm_stack) ? s.fwhm_stack : s.fwhm_median;
    g->fwhm = F;
    g->nr = PM_GROWTH_NR;
    for (int i = 0; i < g->nr; i++) g->r[i] = F * 0.25 * (i + 1);   /* 0.25 a 5 FWHM */
    g->r_ref = g->r[g->nr - 1];
    g->sky_in = 6 * F;
    g->sky_out = 9 * F;

    /* Aisladas: sin otra detección a menos del borde exterior del anillo. */
    int cap = s.nstars, n = 0;
    g->curves = malloc(sizeof(double) * (size_t)(cap > 0 ? cap : 1) * g->nr);
    double *tot = malloc(sizeof(double) * (size_t)(cap > 0 ? cap : 1));
    double sky_sig_sum = 0, sky_sum = 0;
    int nsky_typ = 0;
    for (int i = 0; i < s.nstars; i++) {
        PmSeeingStar *st = &s.stars[i];
        if (st->status != PM_SEE_USED) continue;
        int ok = 1;
        for (int k = 0; k < s.nstars && ok; k++)
            if (k != i && hypot(s.stars[k].x - st->x, s.stars[k].y - st->y) < g->sky_out) ok = 0;
        if (!ok) continue;
        if (st->x < g->sky_out || st->y < g->sky_out || st->x > img->w - g->sky_out || st->y > img->h - g->sky_out) continue;
        double sky, sig;
        int ns;
        if (!pm_sky_annulus(img, c, st->x, st->y, g->sky_in, g->sky_out, PM_SKY_MEDIAN, &sky, &sig, &ns)) continue;
        double sr, ar;
        aperture(img, c, st->x, st->y, g->r_ref, &sr, &ar);
        double fref = sr - ar * sky;
        if (!(fref > 0)) continue;
        for (int k = 0; k < g->nr; k++) {
            double sk, ak;
            aperture(img, c, st->x, st->y, g->r[k], &sk, &ak);
            g->curves[(size_t)n * g->nr + k] = (sk - ak * sky) / fref;
        }
        tot[n] = fref;
        sky_sum += sky;
        sky_sig_sum += sig;
        nsky_typ = ns;
        n++;
    }
    g->ncurves = n;
    g->n_stars = n;
    pm_seeing_free(&s);
    if (n < 3) {
        snprintf(msg, len, _("solo %d estrellas aisladas útiles (hacen falta 3): probá bajando la SNR mínima o la separación"), n);
        free(tot);
        return -1;
    }
    double *col = malloc(sizeof(double) * (size_t)n);
    for (int k = 0; k < g->nr; k++) {
        for (int i = 0; i < n; i++) col[i] = g->curves[(size_t)i * g->nr + k];
        g->frac[k] = median_d(col, n);
        for (int i = 0; i < n; i++) col[i] = fabs(col[i] - g->frac[k]);
        g->frac_sd[k] = 1.4826 * median_d(col, n);
    }
    free(col);

    /* SNR en función del radio (ecuación CCD o fondo empírico). */
    double ftyp = median_d(tot, n), sky = sky_sum / n, sig = sky_sig_sum / n;
    double nsky = nsky_typ > 0 ? nsky_typ : M_PI * (g->sky_out * g->sky_out - g->sky_in * g->sky_in);
    free(tot);
    for (int which = 0; which < 2; which++) {
        double f0 = which ? ftyp / 10 : ftyp, best = 0, rbest = NAN, *out = which ? g->snr_faint : g->snr_typ;
        for (int k = 0; k < g->nr; k++) {
            double A = M_PI * g->r[k] * g->r[k], S = g->frac[k] * f0, var;
            if (gain > 0) var = gain * S + A * (1 + A / nsky) * (gain * fmax(sky, 0) + rdnoise * rdnoise), S *= gain;
            else var = A * (1 + A / nsky) * sig * sig;
            out[k] = var > 0 ? S / sqrt(var) : 0;
            if (out[k] > best) { best = out[k]; rbest = g->r[k]; }
        }
        for (int k = 0; k < g->nr; k++) out[k] = best > 0 ? out[k] / best : 0;
        if (which) g->r_opt_faint = rbest; else g->r_opt_typ = rbest;
    }
    return 0;
}
