/* Photometria — medición del seeing con todas las estrellas de una imagen.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Se detectan las estrellas, se descartan las saturadas, las débiles (SNR
 * baja), las de los bordes, las que tienen vecinas cerca y las alargadas
 * (dobles, galaxias, rayos cósmicos). Con las que quedan:
 *   - se ajusta una Moffat a cada perfil radial (FWHM por estrella);
 *   - se promedian los perfiles normalizados (fondo restado, pico 1) en
 *     anillos de 0.25 px y se ajusta una Moffat al perfil promedio.
 * El FWHM del perfil promedio es el valor principal; la mediana de las
 * estrellas y su dispersión sirven de control. */
#ifndef PM_SEEING_H
#define PM_SEEING_H

#include <stddef.h>
#include "image.h"
#include "profile.h"

typedef struct {
    double min_snr;       /* SNR mínima (ecuación CCD o empírica) */
    double saturation;    /* pico máximo en ADU (con fondo incluido) */
    double max_ellip;     /* elipticidad máxima (1 − b/a) */
    double min_sep;       /* separación mínima a otra estrella, px (0 = 4·FWHM) */
    double fit_radius;    /* radio del perfil, px (0 = 3·FWHM) */
    int    max_stars;     /* las más brillantes que pasan los filtros */
    double gain, rdnoise; /* para la SNR (0 = desconocidos: modelo empírico) */
} PmSeeingParams;

enum { PM_SEE_USED = 0, PM_SEE_SATURATED, PM_SEE_LOWSNR, PM_SEE_EDGE, PM_SEE_CROWDED,
       PM_SEE_ELONGATED, PM_SEE_BADFIT, PM_SEE_OUTLIER, PM_SEE_EXTRA };

typedef struct {
    double x, y, peak, snr, fwhm, beta, ellip;
    int    status;        /* PM_SEE_* */
} PmSeeingStar;

typedef struct {
    int     n_detected, n_used;
    double  fwhm_stack, beta_stack;     /* Moffat al perfil promedio, px */
    double  fwhm_gauss_stack;
    double  fwhm_median, fwhm_mean, fwhm_sd;   /* de las estrellas */
    double  ellip_median;
    double  fit_radius;
    PmPsfFit fit, gfit;                 /* ajustes del perfil promedio (normalizado) */
    double *pr, *pv;                    /* perfil promedio: radio y valor */
    int     np;
    PmSeeingStar *stars;
    int     nstars;
    int     count[PM_SEE_EXTRA + 1];    /* descartes por motivo */
} PmSeeingResult;

void pm_seeing_defaults(PmSeeingParams *p);
const char *pm_seeing_reason(int status);
int  pm_seeing_measure(const PmImage *img, int c, const PmSeeingParams *p, PmSeeingResult *r,
                       char *msg, size_t len);
void pm_seeing_free(PmSeeingResult *r);

#endif
