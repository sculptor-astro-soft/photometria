/* Photometria — detección y limpieza de rayos cósmicos en una imagen.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Método L.A.Cosmic (van Dokkum 2001, PASP 113, 1420): los rayos cósmicos
 * tienen bordes mucho más abruptos que cualquier fuente que pasó por la
 * atmósfera y el telescopio. Se calcula el laplaciano de la imagen
 * sobremuestreada 2× (solo la parte positiva), dividido por el ruido
 * esperado en cada píxel; donde pasa el umbral y además el laplaciano es
 * mucho mayor que la «estructura fina» (lo que tienen las estrellas, aun
 * submuestreadas), hay un rayo cósmico. Después se agregan los vecinos que
 * pasan un umbral más bajo, y se repite sobre la imagen limpia para tomar
 * lo que quedó. Cada rayo es un grupo conexo de píxeles. */
#ifndef PM_COSMIC_H
#define PM_COSMIC_H

#include "image.h"

typedef struct {
    double sigclip;   /* umbral del laplaciano en σ (4.5) */
    double sigfrac;   /* fracción del umbral para los vecinos (0.3) */
    double objlim;    /* laplaciano / estructura fina mínimo, para no tomar estrellas (5) */
    int    niter;     /* pasadas (2) */
    double gain;      /* e⁻/ADU; ≤ 0: se estima con el cielo */
    double rdnoise;   /* e⁻ */
    double satlevel;  /* ADU; los píxeles saturados de estrellas no son rayos (≤ 0: se estima si hay una meseta) */
    double minsnr;    /* pico sobre el fondo local mínimo, en σ (5): descarta el ruido que pasa el laplaciano */
} PmCrParams;

enum { PM_CR_PENDING = 0, PM_CR_OK = 1, PM_CR_REJECTED = -1 };

typedef struct {
    double x, y;          /* centro (memoria, 0-based, centro del píxel en +0.5) */
    int    npix;
    int    x0, y0, x1, y1;   /* caja que lo contiene (incluida) */
    double peak;          /* píxel máximo, ADU */
    double bg, sigma;     /* fondo local y su dispersión */
    double snr;           /* (pico − fondo) / σ */
    double flux;          /* suma sobre el fondo, ADU */
    double sharp;         /* máximo de laplaciano / estructura fina */
    int    chan;          /* canal donde se detectó */
    int    state;         /* PM_CR_* */
} PmCr;

void pm_cr_defaults(PmCrParams *p);

/* Detecta en todos los canales. Devuelve 0 y, en *out (malloc) y *n, los
 * rayos; en *label (malloc, w·h·nchan enteros) el índice + 1 del rayo al
 * que pertenece cada píxel (0: ninguno). */
int  pm_cr_detect(const PmImage *img, const PmCrParams *p, PmCr **out, int *n, int **label,
                  char *msg, size_t len);

/* Reemplaza los píxeles de los rayos que no están descartados (y un píxel
 * alrededor) por la mediana de los vecinos que no son rayos. Devuelve
 * cuántos rayos limpió. */
int  pm_cr_clean(PmImage *img, const int *label, const PmCr *cr, int n);

#endif
