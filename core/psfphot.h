/* Photometria — fotometría por ajuste de PSF.
 *
 * Modelo: Moffat elíptico integrado en cada píxel (PRF, submuestreo 5×5):
 *   I(x, y) = F · (β − 1)/(π a b) · [1 + (u/a)² + (v/b)²]^−β
 * con (u, v) los ejes rotados en θ. La forma (a, b, θ, β) se mide en cada
 * cuadro con estrellas brillantes y aisladas (mediana de ajustes
 * individuales); después cada estrella, o cada grupo de estrellas cercanas,
 * se ajusta con flujo y posición libres y un fondo local común, por
 * Levenberg-Marquardt pesado con el ruido de cada píxel. El flujo es la
 * integral del modelo, sin corrección de apertura.
 *
 * Referencias: Stetson (1987, DAOPHOT); photutils.psf (PSFPhotometry,
 * agrupamiento y fondo local); Moffat (1969).
 * Coordenadas como en phot.h: el píxel ix cubre [ix, ix+1).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_PSFPHOT_H
#define PM_PSFPHOT_H

#include "image.h"

typedef struct {
    int    ok;
    double a, b;          /* semiejes de escala (px), a ≥ b */
    double theta;         /* ángulo de a desde +x (rad) */
    double beta;
    double fwhm;          /* √(FWHM_a·FWHM_b) */
    double ell;           /* 1 − b/a */
    int    nstars;        /* estrellas usadas */
    double scatter;       /* dispersión relativa del FWHM entre estrellas */
} PmPsfModel;

/* Moffat circular de FWHM y β dados (para empezar o cuando no hay estrellas). */
void   pm_psf_circular(PmPsfModel *m, double fwhm, double beta);

/* Fracción del flujo de una estrella de flujo 1 en (x0, y0) que cae en el píxel (ix, iy). */
double pm_psf_pixel(const PmPsfModel *m, double x0, double y0, int ix, int iy);

/* Mide la forma con estrellas en (x[i], y[i]) (brillantes, aisladas, sin
 * saturar: el que llama las elige o pasa n = 0 para que se busquen solas).
 * fwhm0: valor de partida; sat: ADU (0 = sin control). 0 si pudo. */
int    pm_psf_build(const PmImage *img, int c, const double *x, const double *y, int n,
                    double fwhm0, double sat, PmPsfModel *m);

typedef struct {
    double x, y;          /* entrada: posición inicial; salida: ajustada */
    int    fixed;         /* 1: posición fija (fotometría forzada) */
    int    fixflux;       /* 1: flujo fijo en el valor de entrada (solo se ajusta la posición si no es fija) */
    double flux, flux_err;/* ADU */
    double bg;            /* fondo local del grupo (ADU/px) */
    double qfit;          /* Σ|residuo| / flujo, en el disco de ajuste de esta estrella */
    double chi2;          /* χ² reducido del grupo */
    int    npix;
    int    ok;
} PmPsfStar;

/* Ajusta juntas las n estrellas (hasta 16): flujos y posiciones libres (las
 * no fijas, con un corrimiento máximo de maxshift px), y un fondo común.
 * radius: radio de ajuste alrededor de cada estrella (px). gain en e⁻/ADU y
 * rdnoise en e⁻ para los pesos (0 = ruido estimado del anillo). 0 si pudo. */
int    pm_psf_fit_group(const PmImage *img, int c, const PmPsfModel *m, PmPsfStar *s, int n,
                        double radius, double maxshift, double gain, double rdnoise, double sat);

/* Imagen de residuos de un grupo ya ajustado (data − modelo), en una caja
 * de (2·half+1)² centrada en (cx, cy); out tiene que tener ese tamaño. */
void   pm_psf_residual_box(const PmImage *img, int c, const PmPsfModel *m, const PmPsfStar *s, int n,
                           double cx, double cy, int half, float *out);

/* Resta de la imagen las estrellas ya ajustadas (ok) hasta reach px de su
 * centro (≤ 0: 8 FWHM). El fondo del grupo no se toca. */
void   pm_psf_subtract(PmImage *img, int c, const PmPsfModel *m, const PmPsfStar *s, int n, double reach);

#endif
