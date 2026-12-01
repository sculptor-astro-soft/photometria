/* Photometria — fotometría de apertura, centroide y FWHM.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Coordenadas: continuas en píxeles de memoria, con el píxel ix cubriendo
 * [ix, ix+1) (centro en ix+0.5). En la convención FITS: x_fits = x + 0.5.
 *
 * Ruido (Merline y Howell 1995; Howell, Handbook of CCD Astronomy):
 *   N   = S − n_pix·B                                    [ADU]
 *   σ²  = g·N + n_pix·(1 + n_pix/n_cielo)·(g·B + D·t + R²)  [e⁻²]
 *   SNR = g·N / σ,  m = −2.5·log10(N/t) + ZP,  σ_m = 1.0857 / SNR
 * Si no se conoce la ganancia se usa el modelo empírico: el ruido de cielo
 * es la σ medida en el anillo.
 */
#ifndef PM_PHOT_H
#define PM_PHOT_H

#include "image.h"
#include "header.h"

typedef enum { PM_SKY_MEDIAN = 0, PM_SKY_MODE } PmSkyMethod;

typedef struct {
    double r_ap, r_in, r_out;  /* radios en píxeles */
    double gain;               /* e⁻/ADU; <= 0: desconocida */
    double rdnoise;            /* e⁻ */
    double dark;               /* e⁻/píxel/s; 0 si la imagen ya tiene restado el dark */
    double exptime;            /* s; <= 0: se toma 1 s */
    double zp;                 /* punto cero instrumental (25 por defecto) */
    double saturation;         /* ADU; <= 0: sin control */
    PmSkyMethod sky;
    int    recenter;           /* 1: buscar el centroide antes de medir */
} PmPhotParams;

typedef struct {
    int    ok;                 /* 1 si hay medición */
    double x, y;               /* centro usado */
    int    centroid_ok;
    double peak;               /* máximo en la apertura (ADU) */
    double sum;                /* S */
    double area;               /* n_pix (con fracciones) */
    double sky, sky_sigma;     /* B y su σ por píxel */
    int    n_sky;
    double flux;               /* N (ADU) */
    double flux_rate;          /* N/t (ADU/s) */
    double snr;
    double mag, mag_err;       /* NaN si N <= 0 */
    double fwhm;               /* por segundos momentos */
    double ellipticity;        /* 1 − b/a */
    int    n_saturated;
    int    noise_ccd;          /* 1: ecuación CCD; 0: modelo empírico */
} PmPhotResult;

void pm_phot_defaults(PmPhotParams *p);

/* Completa ganancia, ruido de lectura y exposición desde la cabecera
 * (EGAIN/GAIN, RDNOISE, EXPTIME/EXPOSURE) cuando están. */
void pm_phot_from_header(PmPhotParams *p, const PmHeader *h);

/* Centroide por primeros momentos sobre el fondo, iterado. Devuelve 1 si
 * convergió; x, y entran con la posición inicial y salen con el centro. */
int  pm_centroid(const PmImage *img, int c, double *x, double *y, double radius,
                 double r_in, double r_out);

/* Fondo del anillo [r_in, r_out] con sigma-clip a 3σ. */
int  pm_sky_annulus(const PmImage *img, int c, double x, double y, double r_in, double r_out,
                    PmSkyMethod m, double *sky, double *sigma, int *n);

/* Medición completa en (x, y). */
void pm_phot_measure(const PmImage *img, int c, double x, double y,
                     const PmPhotParams *p, PmPhotResult *r);

/* Fracción del píxel (ix, iy) dentro del círculo de centro (cx, cy) y
 * radio r (exacta en el interior, submuestreo 16×16 en el borde). */
double pm_pixel_circle_fraction(int ix, int iy, double cx, double cy, double r);

#endif
