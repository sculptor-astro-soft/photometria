/* Photometria — filtros digitales clásicos.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Todos devuelven una imagen nueva (el original no se toca), trabajan canal
 * por canal, respetan NaN (los píxeles sin dato no entran en la cuenta) y
 * en los bordes repiten el último píxel. */
#ifndef PM_FILTER_H
#define PM_FILTER_H

#include <stddef.h>
#include "image.h"

typedef enum {
    PM_F_GAUSS = 0,     /* paso bajo gaussiano, sigma */
    PM_F_BOX,           /* media móvil size×size */
    PM_F_MEDIAN,        /* mediana size×size */
    PM_F_MIN,           /* erosión size×size */
    PM_F_MAX,           /* dilatación size×size */
    PM_F_HIGHPASS,      /* original − gauss(sigma) */
    PM_F_UNSHARP,       /* original + amount·(original − gauss(sigma)) si |dif| > threshold */
    PM_F_LAPLACE,       /* laplaciano 3×3 */
    PM_F_SOBEL,         /* módulo del gradiente de Sobel */
    PM_F_KERNEL,        /* matriz del usuario */
    PM_F_COUNT
} PmFilter;

typedef struct {
    PmFilter type;
    double   sigma;       /* píxeles */
    int      size;        /* lado de la ventana (impar) */
    double   amount;
    double   threshold;   /* ADU */
    int      kw, kh;      /* kernel: ancho y alto (impares, hasta 31) */
    const double *kernel; /* kw·kh valores por filas, de arriba hacia abajo */
    int      normalize;   /* dividir por la suma del kernel */
} PmFilterParams;

const char *pm_filter_name(PmFilter f);
void        pm_filter_defaults(PmFilterParams *p, PmFilter f);

/* Texto corto con los parámetros, para el título, el registro y HISTORY. */
void        pm_filter_describe(const PmFilterParams *p, char *out, size_t len);

/* NULL si no hay memoria o los parámetros no sirven (msg explica). */
PmImage    *pm_filter_apply(const PmImage *src, const PmFilterParams *p, char *msg, size_t len);

/* Convolución gaussiana de un plano (usada también por el alineado). */
int         pm_gauss_plane(const float *in, float *out, int w, int h, double sigma);

#endif
