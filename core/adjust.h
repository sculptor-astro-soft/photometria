/* Photometria — ajustes que cambian los datos: transformación de escala,
 * niveles, curvas, brillo, contraste, balance y saturación, ecualización
 * global y adaptativa (CLAHE). El resultado es una imagen nueva.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Cada píxel se lleva a t = (v − lo)/(hi − lo), recortado a [0, 1], se le
 * aplican los pasos en el orden de PmAdjust y se vuelve a las unidades
 * pedidas. */
#ifndef PM_ADJUST_H
#define PM_ADJUST_H

#include <stddef.h>
#include "image.h"

typedef enum {
    PM_SCALE_LINEAR = 0,
    PM_SCALE_LOG,        /* log(1 + a·t)/log(1 + a) */
    PM_SCALE_POWER,      /* t^(1/p): p > 1 levanta lo débil (p = 2: raíz) */
    PM_SCALE_EXP,        /* (e^(k·t) − 1)/(e^k − 1): realza lo brillante */
    PM_SCALE_ASINH,      /* asinh(β·t)/asinh(β) (Lupton y otros 1999, 2004) */
    PM_SCALE_MTF,        /* función de tonos medios: el gris m va a 0.5 */
    PM_SCALE_HISTEQ,     /* ecualización del histograma */
    PM_SCALE_CLAHE,      /* ecualización adaptativa limitada (Zuiderveld 1994) */
    PM_SCALE_COUNT
} PmScale;

#define PM_CURVE_MAX 24

typedef struct {
    int    n;                         /* puntos, ordenados por x; n < 2 = identidad */
    double x[PM_CURVE_MAX], y[PM_CURVE_MAX];
} PmToneCurve;

typedef struct {
    double lo, hi;              /* rango de entrada (unidades de la imagen) */
    int    scale;               /* PmScale */
    double sparam;              /* a, p, k, β, m según la escala */
    int    clahe_tiles;         /* celdas por lado */
    double clahe_clip;          /* límite de contraste (× el promedio por casillero) */
    double gamma;               /* t^(1/γ) */
    double out_black, out_white;/* niveles de salida (0 … 1) */
    PmToneCurve curve[4];           /* 0 los tres canales, 1 R, 2 G, 3 B */
    int    curve_linear;        /* 1: a trazos (rectas); 0: suave (cúbica monótona) */
    double brightness;          /* se suma (−1 … 1) */
    double contrast;            /* × alrededor de 0.5 */
    double balance[3];          /* multiplicadores R, G, B */
    double saturation;          /* 1 = igual, 0 = gris, > 1 más color */
    int    preserve_color;      /* color: escala sobre la luminancia, el color se conserva */
    int    out_units;           /* 0 lo … hi, 1 0 … 1, 2 0 … 65535 */
} PmAdjust;

const char *pm_scale_name(PmScale s);
/* Valor por omisión del parámetro de cada escala y su nombre corto. */
double pm_scale_default_param(PmScale s);
const char *pm_scale_param_name(PmScale s);

void   pm_adjust_defaults(PmAdjust *a);
void   pm_tone_identity(PmToneCurve *c);
int    pm_tone_is_identity(const PmToneCurve *c);
double pm_tone_eval(const PmToneCurve *c, int linear, double x);
/* Curva de escala sola (sin ecualizaciones). */
double pm_scale_eval(PmScale s, double p, double t);

PmImage *pm_adjust_apply(const PmImage *src, const PmAdjust *a, char *msg, size_t len);

/* Texto para HISTORY y el registro. */
void pm_adjust_describe(const PmAdjust *a, char *out, size_t len);

#endif
