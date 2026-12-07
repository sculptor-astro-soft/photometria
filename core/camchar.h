/* Photometria — caracterización del equipo: ganancia, ruido de lectura,
 * linealidad, pozo lleno y corriente oscura de la cámara (curva de
 * transferencia de fotones con pares de flats y de bias); mapa de FWHM y
 * elipticidad en el campo; mapa de viñeteo de un flat.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_CAMCHAR_H
#define PM_CAMCHAR_H

#include <stddef.h>
#include "image.h"

/* ---------- cámara ---------- */

/* Un par de imágenes iguales (dos flats o dos darks con la misma exposición
 * y temperatura): señal media sobre el bias y varianza de la diferencia / 2,
 * que no tiene el patrón fijo (Janesick 2007). */
typedef struct {
    double exptime, temp;     /* s, °C (NaN si no se sabe) */
    double signal;            /* ADU sobre el bias */
    double var;               /* ADU², de la diferencia / 2 */
    int    used;              /* entra en el ajuste de la ganancia */
} PmPtcPoint;

typedef struct {
    /* bias */
    double bias_level, read_var;      /* ADU y ADU² (diferencia de dos bias / 2) */
    int    have_bias_pair;
    /* curva de transferencia */
    PmPtcPoint pt[128];
    int    npt;
    double gain, gain_err;            /* e⁻/ADU */
    double read_noise_e, read_noise_adu;
    double full_well_adu, full_well_e; /* donde la varianza deja de crecer */
    double lin_max_dev;               /* % de desvío máximo de la recta señal-tiempo bajo el 80 % del pozo */
    double lin_slope;                 /* ADU/s */
    /* corriente oscura (darks): ADU/s por temperatura */
    double dark_t[64], dark_s[64], dark_temp[64];   /* tiempo, señal sobre el bias, temperatura */
    int    ndark;
    double dark_rate_adu, dark_rate_e;              /* a la temperatura más común */
    double dark_doubling;                           /* °C para duplicar (NaN si hay una sola temperatura) */
    double hot_frac;                                /* fracción de píxeles calientes en el dark más largo */
    char   region[64];
} PmCamResult;

/* Imágenes: flats (de varios niveles, mejor de a pares), bias (dos o más) y
 * darks opcionales. Se mide el canal c (G en color) en un recuadro central
 * de hasta 512×512 que no toca bordes ni esquinas viñeteadas. */
int pm_camchar(PmImage *const *flats, int nf, PmImage *const *bias, int nb, PmImage *const *darks, int nd,
               PmCamResult *r, char *msg, size_t len);

/* ---------- campo ---------- */

typedef struct { double x, y, fwhm, ellip, pa; } PmFieldStar;   /* pa: grados desde +x */

typedef struct {
    PmFieldStar *st;
    int    n;
    int    gx, gy;                   /* grilla de medianas */
    double *gfwhm, *gellip, *gpa;    /* gx·gy (NaN si la celda no tiene estrellas) */
    double fwhm_median;
    double plane[3];                 /* FWHM = a + b·(x − xc) + c·(y − yc), px */
    double tilt_pct;                 /* cuánto cambia el FWHM de un borde al otro por la inclinación, % */
    double tilt_dir;                 /* dirección en que aumenta, grados desde +x */
    double curv_pct;                 /* FWHM en las esquinas frente al centro, % (curvatura de campo) */
    double center_fwhm, corner_fwhm;
} PmFieldMap;

int  pm_field_map(const PmImage *img, int c, int gx, int gy, PmFieldMap *m, char *msg, size_t len);
void pm_field_map_free(PmFieldMap *m);

/* ---------- viñeteo ---------- */

typedef struct {
    int    gw, gh, k;              /* mapa agrupado en bloques de k×k */
    float *map;                    /* iluminación relativa (1 = alrededor del centro óptico) */
    double cx, cy;                 /* centro óptico estimado (máximo del ajuste cuadrático), px */
    int    center_ok;              /* 0: el flat no cae hacia los bordes; cx, cy es el centro de la imagen */
    double max;                    /* lo más iluminado (relativo al centro) */
    double corner[4];              /* iluminación en las esquinas: abajo izq., abajo der., arriba izq., arriba der. */
    double edge_min, mean;
    double r90, r80;               /* radio (px desde el centro óptico) donde baja al 90 % y al 80 % */
} PmVignette;

int  pm_vignette(const PmImage *flat, int c, PmVignette *v, char *msg, size_t len);
void pm_vignette_free(PmVignette *v);

#endif
