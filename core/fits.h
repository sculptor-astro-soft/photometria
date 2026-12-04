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
#include <stdint.h>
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

/* Lectura por filas, sin cargar la imagen entera (lotes, masters por
 * franjas). Los valores salen ya con BZERO/BSCALE y BLANK → NaN. */
typedef struct {
    void    *f;              /* FILE* */
    unsigned long long data_offset, fsize;
    int      bitpix, has_blank;
    int64_t  blank;
    double   bzero, bscale;
    int      w, h, nchan;
    PmHeader *hdr;           /* tarjetas no estructurales */
} PmFitsReader;

int  pm_fits_reader_open(PmFitsReader *r, const char *path, char *msg, size_t msglen);
/* Filas [y0, y0+ny) del canal c, en out (ny·w floats). Lo que falta del
 * archivo queda en NaN. */
int  pm_fits_reader_rows(PmFitsReader *r, int c, int y0, int ny, float *out);
void pm_fits_reader_close(PmFitsReader *r);

/* Reescribe solo la cabecera de la imagen del archivo: quita las tarjetas cuyas palabras están en drop
 * (terminado en NULL) y agrega al final las de add. Los datos se copian byte por byte (BITPIX, BZERO y los
 * píxeles quedan exactamente igual), igual que las demás HDU. Por un temporal y rename(). */
int pm_fits_update_header(const char *path, const char *const *drop, const PmHeader *add, char *msg, size_t msglen);

/* 1 si el archivo empieza con "SIMPLE  =". */
int pm_fits_probe(const char *path);

#endif
