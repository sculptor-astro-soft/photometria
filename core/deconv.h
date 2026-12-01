/* Photometria — deconvolución de Richardson-Lucy (Richardson 1972, JOSA 62,
 * 55; Lucy 1974, AJ 79, 745) con FFT.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Iteración con fondo b:  u ← u · Pᵀ ⊛ [ d / (P ⊛ u + b) ]
 * Conserva el flujo total; mejora la resolución aparente (planetas, dobles
 * cerradas, núcleos), pero amplifica el ruido y deja anillos alrededor de
 * lo brillante si se itera de más. No sirve para fotometría. */
#ifndef PM_DECONV_H
#define PM_DECONV_H

#include <stddef.h>
#include "image.h"

enum { PM_PSF_GAUSS = 0, PM_PSF_MOFFAT, PM_PSF_STAR };

typedef struct {
    int    psf;            /* PM_PSF_* */
    double fwhm, beta;     /* px; β de Moffat */
    double sx, sy;         /* estrella (memoria) para PM_PSF_STAR */
    int    star_box;       /* lado de la caja de la PSF de la estrella (impar) */
    int    iterations;
    double bg;             /* fondo; NaN = se mide */
} PmDeconvParams;

void pm_deconv_defaults(PmDeconvParams *p);

typedef int (*PmDeconvProgress)(int it, int n, void *data);
PmImage *pm_richardson_lucy(const PmImage *src, const PmDeconvParams *p, PmDeconvProgress cb, void *cbd, char *msg, size_t len);

/* FFT 2D compleja en el lugar (datos intercalados re, im; nx y ny potencias de 2).
 * La inversa divide por nx·ny. */
int pm_fft2d(float *d, int nx, int ny, int inverse);

#endif
