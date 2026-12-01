/* Photometria — imagen en memoria.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Los píxeles se guardan en float32, por planos (R, G, B separados).
 * data[c*w*h + y*w + x]; y = 0 es la primera fila del archivo FITS, que se
 * dibuja abajo (como DS9). Las coordenadas que ve el usuario siguen la
 * convención FITS: el centro del píxel (x, y) en memoria es (x+1, y+1).
 * NaN marca píxeles sin dato.
 */
#ifndef PM_IMAGE_H
#define PM_IMAGE_H

#include <stddef.h>
#include "header.h"

#define PM_MAX_DIM   65536      /* límite de seguridad por eje */
#define PM_MAX_CHAN  3

typedef struct {
    int       w, h, nchan;
    float    *data;
    PmHeader *hdr;
    char     *path;       /* archivo de origen (puede ser NULL) */
    int       modified;   /* datos o cabecera cambiados sin guardar */
    int       src_bitpix; /* BITPIX del archivo (0 si no vino de un FITS) */
} PmImage;

PmImage *pm_image_new(int w, int h, int nchan);   /* NULL si no hay memoria */
void     pm_image_free(PmImage *img);
PmImage *pm_image_copy(const PmImage *img);
void     pm_image_set_path(PmImage *img, const char *path);
const char *pm_image_name(const PmImage *img);    /* nombre sin directorio */

static inline float *pm_plane(const PmImage *img, int c)
{
    return img->data + (size_t)c * (size_t)img->w * (size_t)img->h;
}

/* Valor en (x, y) del canal c, o NaN fuera de la imagen. */
float pm_image_get(const PmImage *img, int c, int x, int y);

/* Bytes que ocuparía una imagen; 0 si desborda o supera los límites. */
size_t pm_image_bytes(int w, int h, int nchan);

#endif
