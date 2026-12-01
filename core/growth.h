/* Photometria — curva de crecimiento y corrección de apertura.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Con estrellas brillantes, aisladas y no saturadas se mide el flujo en
 * aperturas crecientes (0.25 a 5 FWHM) con el fondo de un anillo fijo lejos
 * de la estrella, y se normaliza por el flujo en la apertura mayor. La
 * mediana de esas curvas es la fracción de flujo encerrada f(r); medir con
 * una apertura r pierde 1 − f(r) del flujo y la corrección de apertura es
 * Δm = 2.5·log10 f(r) (lo que hay que restarle a la magnitud medida con r
 * para llevarla a la apertura grande). Referencias: Howell (1989, PASP 101,
 * 616); Stetson (1990, PASP 102, 932). También se calcula la SNR en función
 * del radio para una estrella típica y una débil: el máximo es el radio
 * óptimo. */
#ifndef PM_GROWTH_H
#define PM_GROWTH_H

#include <stddef.h>
#include "image.h"
#include "seeing.h"

#define PM_GROWTH_NR 20

typedef struct {
    int    n_stars;
    double fwhm;                       /* px (perfil promedio del seeing) */
    int    nr;
    double r[PM_GROWTH_NR];            /* px */
    double frac[PM_GROWTH_NR];         /* mediana de f(r) */
    double frac_sd[PM_GROWTH_NR];      /* dispersión (1.4826·MAD) */
    double snr_typ[PM_GROWTH_NR];      /* SNR relativa (máx = 1) de una estrella típica */
    double snr_faint[PM_GROWTH_NR];    /* ídem, 10 veces más débil */
    double r_opt_typ, r_opt_faint;     /* radios de SNR máxima */
    double r_ref, sky_in, sky_out;
    int    ncurves;
    double *curves;                    /* ncurves × nr, para graficar */
} PmGrowth;

int    pm_growth_measure(const PmImage *img, int c, const PmSeeingParams *sp, double gain, double rdnoise,
                         PmGrowth *g, char *msg, size_t len);
void   pm_growth_free(PmGrowth *g);
double pm_growth_frac(const PmGrowth *g, double r);   /* interpolada; NaN fuera de rango */

#endif
