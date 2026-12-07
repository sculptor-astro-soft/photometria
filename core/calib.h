/* Photometria — calibración de imágenes CCD: overscan, bias, dark y flat.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Secuencia estándar (IRAF ccdproc; astropy ccdproc; Howell, Handbook of CCD
 * Astronomy):
 *
 *   1. Overscan: se resta el nivel medido en la región de overscan (BIASSEC),
 *      constante, línea por línea o ajustado por un polinomio, y se recorta
 *      la imagen a la zona útil (TRIMSEC o DATASEC).
 *   2. Master bias  B = combinación de los bias.
 *   3. Master dark  D = combinación de (dark − B): solo corriente oscura
 *      (térmica), que se puede escalar por el tiempo de exposición. Si no hay
 *      bias ni overscan, el dark incluye el bias y no se puede escalar: hay
 *      que usarlo con la misma exposición que las imágenes.
 *   4. Master flat  F = combinación de (flat − B − D·t_flat/t_dark), cada uno
 *      normalizado por su mediana, y el resultado normalizado a 1.
 *   5. Imagen calibrada = (L − B − D·t_L/t_dark) / F
 *   6. Franjas (opcional, cámaras de iluminación trasera en R, I, z): se
 *      resta s·R, con R el patrón de franjas en fracción del cielo y s la
 *      escala de cada imagen (Gullixson 1992; Snodgrass y Carry 2013).
 *
 * Todas las cuentas son píxel a píxel: las imágenes tienen que tener el mismo
 * tamaño después del recorte. Los masters se combinan por franjas de filas,
 * leyendo los archivos sin cargarlos enteros. */
#ifndef PM_CALIB_H
#define PM_CALIB_H

#include <stddef.h>
#include "align.h"
#include "image.h"

/* Sección de imagen, 0-based y semiabierta: [x0, x1) × [y0, y1). */
typedef struct { int x0, x1, y0, y1; } PmSection;

/* "[x1:x2,y1:y2]" en convención FITS/IRAF (desde 1, extremos incluidos). */
int  pm_section_parse(const char *s, PmSection *sec);
void pm_section_format(const PmSection *s, char *out, size_t len);

typedef enum {
    PM_OS_OFF = 0,     /* sin overscan */
    PM_OS_CONST,       /* una constante: mediana de toda la región */
    PM_OS_LINE,        /* línea por línea: mediana de cada fila (o columna) */
    PM_OS_POLY         /* polinomio ajustado a lo largo de las filas, con rechazo a 3σ */
} PmOverscan;

typedef struct {
    PmOverscan os_mode;
    int        os_degree;        /* grado del polinomio (0 a 6) */
    int        os_from_header;   /* BIASSEC de la cabecera; si no, os_sec */
    PmSection  os_sec;
    int        trim;
    int        trim_from_header; /* TRIMSEC o DATASEC; si no, trim_sec */
    PmSection  trim_sec;
    PmCombine  comb;             /* para los masters */
    double     kappa;
    int        scale_dark;       /* escalar el dark térmico por la exposición */
    int        flat_norm_mean;   /* 0: normalizar por la mediana; 1: por la media */
    double     flat_min;         /* flat normalizado menor que esto → NaN */
    size_t     mem_budget;       /* bytes para las franjas de filas */
    /* Patrón de franjas (fringing) */
    int        fringe_apply;     /* restarlo al calibrar si hay master */
    double     fringe_shift;     /* corrimiento mínimo entre imágenes para armarlo, en FWHM (0: todas) */
    double     fringe_mask;      /* radio de la máscara de cada estrella, en FWHM */
    int        fringe_bg;        /* lado de las celdas del fondo de gran escala que se quita, px (0: automático) */
} PmCalibParams;

typedef struct {
    PmImage *bias, *dark, *flat;
    double   dark_exp;           /* s */
    int      dark_thermal;       /* 1: dark sin bias (se puede escalar) */
    char     flat_filter[32];
    PmImage *fringe;             /* patrón de franjas, en fracción del cielo, media 0 */
    char     fringe_filter[32];
    int     *fringe_pairs;       /* pares de control (xa, ya, xb, yb): máximo y mínimo cercanos del patrón */
    int      nfringe_pairs;
    int      fringe_used, fringe_total;   /* imágenes usadas para armarlo */
} PmMasters;

enum { PM_MASTER_BIAS = 0, PM_MASTER_DARK, PM_MASTER_FLAT, PM_MASTER_FRINGE };

/* Una imagen de calibración: un archivo (se lee por filas) o una imagen ya
 * cargada. */
typedef struct { const char *path; const PmImage *img; } PmCalSrc;

/* Avance: devuelve distinto de 0 para cancelar. */
typedef int (*PmProgress)(double frac, const char *what, void *data);

void pm_calib_defaults(PmCalibParams *p);
void pm_masters_free(PmMasters *m);

/* Arma el master del tipo pedido y lo guarda en m (reemplaza el que hubiera).
 * El dark usa m->bias; el flat usa m->bias y m->dark. En msg quedan el error
 * o los avisos. */
int pm_make_master(int kind, const PmCalSrc *src, int n, const PmCalibParams *p, PmMasters *m,
                   PmProgress cb, void *cbd, char *msg, size_t len);

/* El patrón de franjas se arma con imágenes de la noche (con bias, dark y
 * flat de m aplicados): a cada una se le enmascaran las estrellas, se la pasa
 * a fracción de su cielo y se toma la mediana de cada píxel. Si
 * fringe_shift > 0, se usan solo imágenes cuyas estrellas estén corridas al
 * menos esa cantidad de FWHM de las ya elegidas, para que el patrón no
 * quede con agujeros donde caen siempre las mismas estrellas. Al final se
 * quita el fondo de gran escala (lo que no son franjas) y se buscan los
 * pares de control. Se arma con pm_make_master(PM_MASTER_FRINGE, …).
 *
 * Pares de control de un patrón cargado de un archivo. */
void pm_fringe_prepare(PmMasters *m);

/* Escala de las franjas en una imagen ya calibrada con bias, dark y flat:
 * mediana de (I(máx) − I(mín)) / (R(máx) − R(mín)) en los pares de
 * control, sin los que caen en una estrella. Devuelve la escala (NaN si no
 * se pudo) y en err su error y en npairs los pares usados. */
double pm_fringe_scale(const PmImage *img, int c, const PmMasters *m, double *err, int *npairs);

/* Calibra una imagen. Devuelve 0 y la imagen nueva en *out; en msg quedan
 * los avisos (filtro distinto, exposición distinta…) o el error. */
int pm_calibrate(const PmImage *raw, const PmCalibParams *p, const PmMasters *m,
                 PmImage **out, char *msg, size_t len);

#endif
