/* Photometria — color: combinar imágenes monocromas en RGB o LRGB, estimar
 * el corrimiento entre canales (correlación de fase, estrellas o centro de
 * brillo), balance de blanco con las estrellas y separar canales.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_RGB_H
#define PM_RGB_H

#include <stddef.h>
#include "image.h"
#include "align.h"

typedef enum { PM_SHIFT_PHASE = 0, PM_SHIFT_STARS, PM_SHIFT_CENTROID, PM_SHIFT_COUNT } PmShiftMethod;

/* Transformación del canal c de img al marco del canal rc de ref
 * (x_ref = …, como PmXform). Con PM_SHIFT_PHASE y PM_SHIFT_CENTROID es una
 * traslación; con PM_SHIFT_STARS, además rotación y escala. q: calidad
 * (pico de correlación 0…1, o estrellas emparejadas). Devuelve 0 si pudo. */
int pm_rgb_estimate(const PmImage *ref, int rc, const PmImage *img, int c, PmShiftMethod m,
                    PmXform *t, double *q, char *msg, size_t len);

/* Un canal de entrada: el plano chan de img, llevado al marco común con t. */
typedef struct {
    const PmImage *img;      /* NULL = no hay */
    int     chan;
    PmXform t;
    double  weight;
} PmRgbIn;

/* in[0] L, in[1] R, in[2] G, in[3] B. Resultado de w×h y tres canales; el
 * canal que falta queda en cero. sub_bg resta el fondo de cada canal antes
 * de pesar. Con L, la luminancia del RGB se reemplaza por L (escalada para
 * que coincida en brillo), conservando el color. */
PmImage *pm_rgb_combine(const PmRgbIn in[4], int w, int h, int sub_bg, char *msg, size_t len);

/* Multiplicadores R, G, B para que las estrellas del campo salgan blancas en
 * promedio (mediana de los cocientes de flujo con G). Devuelve cuántas
 * estrellas usó (0 si no pudo). */
int pm_rgb_star_balance(const PmImage *rgb, double w[3]);

/* Los tres canales como imágenes de un canal (cabecera copiada). */
int pm_rgb_split(const PmImage *rgb, PmImage *out[3]);

#endif
