/* Photometria — lectura y escritura FITS (imágenes).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Lector propio, sin cfitsio: BITPIX 8/16/32/64/-32/-64 con BZERO, BSCALE y
 * BLANK; HDU primaria y extensiones IMAGE; NAXIS3 = 3 se lee como RGB.
 * Es defensivo: verifica tamaños contra el archivo, tolera cabeceras con
 * pequeñas faltas al estándar y, si el archivo está truncado, lee lo que hay
 * y completa con NaN (avisando).
 */
#ifndef PM_FITS_H
#define PM_FITS_H

#include <stddef.h>
#include "image.h"

enum {
    PM_OK        = 0,
    PM_ERR_IO    = -1,   /* no se pudo abrir, leer o escribir */
    PM_ERR_FMT   = -2,   /* no es FITS o la cabecera es inservible */
    PM_ERR_NOIMG = -3,   /* no hay una imagen 2D en el archivo */
    PM_ERR_MEM   = -4,   /* sin memoria o imagen demasiado grande */
    PM_ERR_UNSUP = -5    /* variante no soportada (p. ej. fpack) */
};

/* Lee la imagen de la HDU indicada (hdu < 0: la primera que tenga una
 * imagen de 2 o más ejes). En msg queda el error, o los avisos si la
 * lectura salió bien pero con observaciones. */
int pm_fits_read(const char *path, int hdu, PmImage **out, char *msg, size_t msglen);

/* Solo la cabecera y las dimensiones, sin leer los datos (para listas y
 * lotes). */
int pm_fits_read_header(const char *path, PmHeader **hdr, int *w, int *h, int *nchan,
                        char *msg, size_t msglen);

/* Escribe la imagen. bitpix: -32 (float, por defecto), 16 (entero sin
 * signo con BZERO = 32768) o 32. Escribe primero a un temporal y lo
 * renombra, así nunca queda un archivo a medias. */
int pm_fits_write(const char *path, const PmImage *img, int bitpix, char *msg, size_t msglen);

/* 1 si el archivo empieza con "SIMPLE  =". */
int pm_fits_probe(const char *path);

#endif
