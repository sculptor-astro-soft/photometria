/* Photometria — cortes de intensidad, perfiles radiales y ajustes de PSF.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 * Coordenadas como en phot.h: el píxel ix cubre [ix, ix+1). */
#ifndef PM_PROFILE_H
#define PM_PROFILE_H

#include "image.h"

/* Valor interpolado (bilineal) en coordenadas continuas; NaN afuera. */
double pm_sample_bilinear(const PmImage *img, int c, double x, double y);

/* Corte entre (x0,y0) y (x1,y1), una muestra por píxel de largo. width > 1
 * promedia en la dirección perpendicular (en píxeles). Devuelve la cantidad
 * de muestras (hasta maxn); dist en píxeles desde el primer extremo. */
int pm_line_profile(const PmImage *img, int c, double x0, double y0, double x1, double y1,
                    double width, double *dist, double *val, int maxn);

/* Perfil radial: cada píxel válido a menos de rmax del centro (r, valor).
 * Devuelve la cantidad de puntos (hasta maxn). */
int pm_radial_profile(const PmImage *img, int c, double cx, double cy, double rmax,
                      double *r, double *v, int maxn);

typedef struct {
    int    ok;
    double amp, sky;       /* A y B */
    double alpha, beta;    /* Moffat: I = B + A·(1 + (r/α)²)^−β */
    double sigma;          /* gauss:  I = B + A·exp(−r²/2σ²) */
    double fwhm;           /* en píxeles */
    double rms;            /* residuo cuadrático medio */
} PmPsfFit;

/* Ajustes por mínimos cuadrados (Levenberg-Marquardt). sky0 y fwhm0 son
 * valores iniciales (si no se conocen, NaN). */
void pm_fit_moffat(const double *r, const double *v, int n, double sky0, double fwhm0, PmPsfFit *f);
void pm_fit_gauss(const double *r, const double *v, int n, double sky0, double fwhm0, PmPsfFit *f);

double pm_moffat_eval(const PmPsfFit *f, double r);
double pm_gauss_eval(const PmPsfFit *f, double r);

#endif
