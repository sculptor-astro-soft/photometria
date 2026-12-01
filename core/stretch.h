/* Photometria — estiramiento para la vista (no toca los datos).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_STRETCH_H
#define PM_STRETCH_H

#include "image.h"

typedef enum {
    PM_TF_LINEAR = 0,
    PM_TF_SQRT,
    PM_TF_LOG,
    PM_TF_ASINH,
    PM_TF_HISTEQ,
    PM_TF_COUNT
} PmTransfer;

typedef enum {
    PM_PRESET_MINMAX = 0,
    PM_PRESET_AUTO,      /* fondo − 2σ … fondo + 10σ */
    PM_PRESET_FAINT,     /* fondo − 1σ … fondo + 3σ  */
    PM_PRESET_BRIGHT,    /* percentiles 0.5 … 99.95  */
    PM_PRESET_PLANET,    /* percentiles 1 … 99.9     */
    PM_PRESET_MOON,      /* percentiles 0.1 … 99.99  */
    PM_PRESET_COUNT
} PmPreset;

typedef struct {
    double     black, white;   /* en unidades de la imagen (ADU) */
    double     gamma;          /* medios tonos: salida = t^(1/gamma) */
    PmTransfer transfer;
    int        invert;
} PmDisplay;

#define PM_LUT_SIZE 4096

typedef struct {
    unsigned char v[PM_LUT_SIZE];
    double black, white;
} PmLut;

const char *pm_transfer_name(PmTransfer t);
const char *pm_preset_name(PmPreset p);

void pm_display_default(PmDisplay *d);

/* Rango de negro y blanco según el preset. Devuelve 0 si pudo calcularlo. */
int  pm_preset_range(const PmImage *img, PmPreset p, double *black, double *white);

/* Arma la tabla de 8 bits. Para PM_TF_HISTEQ usa la imagen (puede ser NULL
 * para las demás funciones). */
void pm_lut_build(PmLut *lut, const PmDisplay *d, const PmImage *img);

static inline unsigned char pm_lut_apply(const PmLut *lut, float v)
{
    if (!(v == v)) return 0;      /* NaN */
    double t = (v - lut->black) / (lut->white - lut->black);
    if (t <= 0) return lut->v[0];
    if (t >= 1) return lut->v[PM_LUT_SIZE - 1];
    return lut->v[(int)(t * (PM_LUT_SIZE - 1) + 0.5)];
}

/* Vista: x0, y0 son las coordenadas (en píxeles de imagen, con y hacia
 * abajo como en la pantalla) del borde superior izquierdo de la salida. */
typedef struct {
    double x0, y0;
    double zoom;           /* píxeles de pantalla por píxel de imagen */
    int    flip_y;         /* 1: fila 1 abajo (convención FITS/DS9) */
    int    flip_x;
    int    night;          /* 1: todo en rojo */
} PmView;

/* Dibuja en un búfer RGB de 3 bytes por píxel (stride en bytes). Lo que
 * cae fuera de la imagen queda del color bg (0xRRGGBB). */
void pm_render_rgb(const PmImage *img, const PmLut *lut, const PmView *v,
                   unsigned char *out, int ow, int oh, int stride, unsigned bg);

/* Conversión entre pantalla e imagen (coordenadas de memoria, 0-based,
 * centro del píxel en +0.5). */
void pm_view_to_image(const PmImage *img, const PmView *v, double sx, double sy,
                      double *ix, double *iy);
void pm_image_to_view(const PmImage *img, const PmView *v, double ix, double iy,
                      double *sx, double *sy);

#endif
