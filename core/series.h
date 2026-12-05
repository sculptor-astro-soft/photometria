/* Photometria — series de imágenes (cientos de cuadros) sin cargarlas.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Una serie es una lista de archivos FITS ordenada por la hora a mitad de
 * exposición. Al agregarlos se leen solo las cabeceras. El análisis lee cada
 * cuadro una vez (opcionalmente lo calibra), guarda una miniatura de 8 bits
 * y calcula la transformación a la referencia — sin remuestrear: para la
 * fotometría las posiciones se llevan a cada cuadro y se mide sobre los
 * píxeles originales —, el FWHM, el fondo y la transparencia relativa
 * (flujo de las estrellas de la referencia en ese cuadro). */
#ifndef PM_SERIES_H
#define PM_SERIES_H

#include <stddef.h>
#include "align.h"
#include "calib.h"
#include "image.h"

enum { PM_FR_PENDING = 0, PM_FR_OK, PM_FR_FAILED };

typedef struct {
    char    *path;
    char    *name;
    double   jd, exptime, airmass;
    double   ra, dec;        /* centro nominal (OBJCTRA/OBJCTDEC o RA/DEC), grados; NaN si no hay */
    char     filter[24];
    char     date[32];
    int      w, h, nchan;
    int      excluded;
    /* Resultado del análisis. */
    int      state;          /* PM_FR_* */
    char     why[96];        /* motivo de la falla */
    PmXform  xf;             /* del cuadro a la referencia */
    int      nmatch;
    double   rms;            /* residuo del alineado, px */
    double   fwhm;           /* px */
    double   bg, bg_sigma;   /* ADU */
    double   transp;         /* flujo de las estrellas de referencia / el de la referencia */
    int      nstars;
    unsigned char *thumb;    /* miniatura de 8 bits */
    int      tw, th;
} PmFrame;

typedef struct {
    PmFrame *f;
    int      n, cap;
    int      ref;            /* índice del cuadro de referencia */
    int      thumb_factor;   /* reducción de las miniaturas */
    /* Estrellas de la referencia (para alinear y medir la transparencia). */
    PmStar   rs[40];
    int      nrs;
    double   ref_flux[20];
    int      analyzed;
    double   site_lat, site_lon;  /* sitio para la masa de aire si la cabecera no sirve (NaN) */
} PmSeries;

void pm_series_init(PmSeries *s);
void pm_series_free(PmSeries *s);

/* Agrega un archivo (solo lee la cabecera). Devuelve 0, o −1 con msg. */
int  pm_series_add(PmSeries *s, const char *path, char *msg, size_t len);
void pm_series_remove(PmSeries *s, int i);
/* Vuelve a leer la cabecera del cuadro i (después de sanearla): hora, exposición, masa de aire, centro, filtro. */
int  pm_series_reread(PmSeries *s, int i);
void pm_series_sort(PmSeries *s);           /* por hora; mantiene la referencia */

/* Archivo de serie: texto, un cuadro por línea. */
int  pm_series_save(const PmSeries *s, const char *path);
int  pm_series_load(PmSeries *s, const char *path, char *msg, size_t len);

typedef int (*PmSeriesProgress)(int i, int n, const char *name, void *data);

/* Analiza todos los cuadros (o solo los pendientes si only_pending). Con
 * masters (puede ser NULL) calibra al vuelo. */
int  pm_series_analyze(PmSeries *s, const PmMasters *m, const PmCalibParams *cp, int only_pending,
                       PmSeriesProgress cb, void *cbd, char *msg, size_t len);

/* Lee un cuadro completo, calibrado si hay masters. */
PmImage *pm_series_load_frame(const PmSeries *s, int i, const PmMasters *m, const PmCalibParams *cp,
                              char *msg, size_t len);

#endif
