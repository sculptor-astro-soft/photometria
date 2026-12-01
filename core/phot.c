/* Photometria — fotometría de apertura, centroide y FWHM.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "phot.h"
#include "stats.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define HALF_DIAG 0.70710678118654752

void pm_phot_defaults(PmPhotParams *p)
{
    memset(p, 0, sizeof *p);
    p->r_ap = 5;
    p->r_in = 9;
    p->r_out = 14;
    p->gain = 0;
    p->rdnoise = 0;
    p->dark = 0;
    p->exptime = 0;
    p->zp = 25;
    p->saturation = 0;
    p->sky = PM_SKY_MEDIAN;
    p->recenter = 1;
}

void pm_phot_from_header(PmPhotParams *p, const PmHeader *h)
{
    double v;
    if ((pm_header_get_double(h, "EGAIN", &v) || pm_header_get_double(h, "GAIN", &v)) && v > 0)
        p->gain = v;
    if ((pm_header_get_double(h, "RDNOISE", &v) || pm_header_get_double(h, "READNOIS", &v)) && v >= 0)
        p->rdnoise = v;
    if ((pm_header_get_double(h, "EXPTIME", &v) || pm_header_get_double(h, "EXPOSURE", &v)) && v > 0)
        p->exptime = v;
    if (pm_header_get_double(h, "SATURATE", &v) && v > 0)
        p->saturation = v;
}

double pm_pixel_circle_fraction(int ix, int iy, double cx, double cy, double r)
{
    double dx = ix + 0.5 - cx, dy = iy + 0.5 - cy;
    double d = sqrt(dx * dx + dy * dy);
    if (d <= r - HALF_DIAG) return 1.0;
    if (d >= r + HALF_DIAG) return 0.0;
    /* Píxel en el borde: submuestreo de 16×16 (error < 0.4 % del píxel). */
    int in = 0;
    double r2 = r * r;
    for (int j = 0; j < 16; j++) {
        double yy = iy + (j + 0.5) / 16.0 - cy;
        for (int i = 0; i < 16; i++) {
            double xx = ix + (i + 0.5) / 16.0 - cx;
            if (xx * xx + yy * yy <= r2) in++;
        }
    }
    return in / 256.0;
}

int pm_sky_annulus(const PmImage *img, int c, double x, double y, double r_in, double r_out,
                   PmSkyMethod m, double *sky, double *sigma, int *n)
{
    *sky = NAN; *sigma = NAN; *n = 0;
    if (!(r_out > r_in) || r_in < 0) return 0;
    int x0 = (int)floor(x - r_out), x1 = (int)ceil(x + r_out);
    int y0 = (int)floor(y - r_out), y1 = (int)ceil(y + r_out);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > img->w) x1 = img->w;
    if (y1 > img->h) y1 = img->h;
    if (x1 <= x0 || y1 <= y0) return 0;

    size_t cap = (size_t)(x1 - x0) * (size_t)(y1 - y0);
    float *v = malloc(cap * sizeof *v);
    if (!v) return 0;
    size_t k = 0;
    const float *pl = pm_plane(img, c);
    double ri2 = r_in * r_in, ro2 = r_out * r_out;
    for (int iy = y0; iy < y1; iy++) {
        double dy = iy + 0.5 - y;
        for (int ix = x0; ix < x1; ix++) {
            double dx = ix + 0.5 - x, d2 = dx * dx + dy * dy;
            if (d2 < ri2 || d2 > ro2) continue;
            float f = pl[(size_t)iy * (size_t)img->w + (size_t)ix];
            if (!isnan(f)) v[k++] = f;
        }
    }
    if (k < 3) { free(v); return 0; }
    double med, sig;
    size_t used;
    pm_clipped_stats(v, k, 3.0, 5, &med, &sig, &used);
    if (m == PM_SKY_MODE && used > 0) {
        double s = 0;
        for (size_t i = 0; i < used; i++) s += v[i];
        double mean = s / (double)used;
        /* Estimador de modo de Pearson; si la distribución está muy
         * sesgada se queda con la mediana (criterio de SExtractor). */
        if (sig > 0 && fabs(mean - med) / sig < 0.3) med = 3 * med - 2 * mean;
    }
    free(v);
    *sky = med;
    *sigma = sig;
    *n = (int)used;
    return 1;
}

int pm_centroid(const PmImage *img, int c, double *x, double *y, double radius,
                double r_in, double r_out)
{
    double cx = *x, cy = *y, x_start = cx, y_start = cy;
    const float *pl = pm_plane(img, c);
    if (radius < 1) radius = 1;

    for (int it = 0; it < 15; it++) {
        double sky, sig;
        int ns;
        if (!pm_sky_annulus(img, c, cx, cy, r_in, r_out, PM_SKY_MEDIAN, &sky, &sig, &ns)) {
            /* Sin anillo útil: el mínimo de la caja como fondo. */
            sky = INFINITY;
            sig = 0;
        }
        int x0 = (int)floor(cx - radius), x1 = (int)ceil(cx + radius);
        int y0 = (int)floor(cy - radius), y1 = (int)ceil(cy + radius);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > img->w) x1 = img->w;
        if (y1 > img->h) y1 = img->h;
        if (x1 <= x0 || y1 <= y0) return 0;
        if (!isfinite(sky)) {
            for (int iy = y0; iy < y1; iy++)
                for (int ix = x0; ix < x1; ix++) {
                    float f = pl[(size_t)iy * (size_t)img->w + (size_t)ix];
                    if (f < sky) sky = f;
                }
            if (!isfinite(sky)) return 0;
        }
        /* Solo cuentan los píxeles claramente sobre el fondo. */
        double thr = sky + (sig > 0 ? 1.0 * sig : 0);
        double sw = 0, sx = 0, sy = 0, r2 = radius * radius;
        for (int iy = y0; iy < y1; iy++) {
            double py = iy + 0.5;
            for (int ix = x0; ix < x1; ix++) {
                double px = ix + 0.5;
                if ((px - cx) * (px - cx) + (py - cy) * (py - cy) > r2) continue;
                float f = pl[(size_t)iy * (size_t)img->w + (size_t)ix];
                if (isnan(f) || f <= thr) continue;
                double w = f - sky;
                sw += w; sx += w * px; sy += w * py;
            }
        }
        if (sw <= 0) return 0;
        double nx = sx / sw, ny = sy / sw;
        /* No se permite que se vaya a otra estrella. */
        if (hypot(nx - x_start, ny - y_start) > radius) return 0;
        double shift = hypot(nx - cx, ny - cy);
        cx = nx; cy = ny;
        if (shift < 0.005) break;
    }
    *x = cx;
    *y = cy;
    return 1;
}

void pm_phot_measure(const PmImage *img, int c, double x, double y,
                     const PmPhotParams *p, PmPhotResult *r)
{
    memset(r, 0, sizeof *r);
    r->mag = r->mag_err = r->snr = r->fwhm = r->ellipticity = NAN;
    r->x = x;
    r->y = y;
    if (c < 0 || c >= img->nchan || p->r_ap <= 0) return;

    if (p->recenter) {
        double cx = x, cy = y;
        if (pm_centroid(img, c, &cx, &cy, p->r_ap, p->r_in, p->r_out)) {
            r->x = cx; r->y = cy; r->centroid_ok = 1;
        }
    }

    if (!pm_sky_annulus(img, c, r->x, r->y, p->r_in, p->r_out, p->sky,
                        &r->sky, &r->sky_sigma, &r->n_sky)) {
        r->sky = 0; r->sky_sigma = 0; r->n_sky = 0;
    }

    const float *pl = pm_plane(img, c);
    double R = p->r_ap;
    int x0 = (int)floor(r->x - R - 1), x1 = (int)ceil(r->x + R + 1);
    int y0 = (int)floor(r->y - R - 1), y1 = (int)ceil(r->y + R + 1);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > img->w) x1 = img->w;
    if (y1 > img->h) y1 = img->h;
    if (x1 <= x0 || y1 <= y0) return;

    double sum = 0, area = 0, peak = -INFINITY;
    double mw = 0, mxx = 0, myy = 0, mxy = 0;
    for (int iy = y0; iy < y1; iy++) {
        for (int ix = x0; ix < x1; ix++) {
            double fr = pm_pixel_circle_fraction(ix, iy, r->x, r->y, R);
            if (fr <= 0) continue;
            float f = pl[(size_t)iy * (size_t)img->w + (size_t)ix];
            if (isnan(f)) continue;   /* el píxel malo no suma ni cuenta área */
            sum += fr * f;
            area += fr;
            if (f > peak) peak = f;
            if (p->saturation > 0 && f >= p->saturation) r->n_saturated++;
            double w = (f - r->sky) * fr;
            if (w > 0) {
                double dx = ix + 0.5 - r->x, dy = iy + 0.5 - r->y;
                mw += w; mxx += w * dx * dx; myy += w * dy * dy; mxy += w * dx * dy;
            }
        }
    }
    if (area <= 0) return;

    r->ok = 1;
    r->sum = sum;
    r->area = area;
    r->peak = peak;
    r->flux = sum - area * r->sky;
    double t = p->exptime > 0 ? p->exptime : 1.0;
    r->flux_rate = r->flux / t;

    if (mw > 0) {
        mxx /= mw; myy /= mw; mxy /= mw;
        double tr = mxx + myy, det = mxx * myy - mxy * mxy;
        double disc = sqrt(fmax(0, tr * tr / 4 - det));
        double l1 = tr / 2 + disc, l2 = tr / 2 - disc;
        r->fwhm = 2.3548200450309493 * sqrt(fmax(0, tr / 2));
        if (l1 > 0 && l2 > 0) r->ellipticity = 1 - sqrt(l2 / l1);
    }

    double nsky = r->n_sky > 0 ? r->n_sky : area;
    double var;
    if (p->gain > 0) {
        double g = p->gain;
        double sky_e = g * r->sky;
        if (sky_e < 0) sky_e = 0;
        double star_e = g * r->flux;
        if (star_e < 0) star_e = 0;
        double dark_e = p->dark * t;
        var = star_e + area * (1 + area / nsky) * (sky_e + dark_e + p->rdnoise * p->rdnoise);
        r->noise_ccd = 1;
        if (var > 0) r->snr = g * r->flux / sqrt(var);
    } else {
        /* Empírico: σ del anillo por píxel, sin ruido de Poisson de la
         * estrella (se desconoce la ganancia). */
        var = area * (1 + area / nsky) * r->sky_sigma * r->sky_sigma;
        if (var > 0) r->snr = r->flux / sqrt(var);
    }
    if (r->flux > 0) {
        r->mag = -2.5 * log10(r->flux / t) + p->zp;
        if (r->snr > 0) r->mag_err = 1.0857362047581294 / r->snr;
    }
}
