/* Photometria — solución de placa para agregar el WCS a la imagen, con la
 * reducción de placa del núcleo común (core/sac/: plate, catalog, wcs, match).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_PLATESOLVE_H
#define PM_PLATESOLVE_H

#include <stddef.h>
#include "image.h"

enum { PM_CAT_GAIA_VIZIER = 0, PM_CAT_UAST = 1, PM_CAT_CSV = 2 };

typedef struct {
    double ra, dec;          /* centro aproximado (grados); NaN: de la cabecera */
    double scale;            /* ″/px aproximada; <= 0: falta */
    double pointing;         /* error del centro, ′ (10) */
    int    order;            /* 1 a 3 (2) */
    int    catalog;          /* PM_CAT_* */
    char   vizier[64];       /* servidor */
    char   uast_dir[1024];   /* paquetes Gaia de Uranographia */
    char   csv[1024];        /* tabla con ra, dec, mag */
    char   cachedir[1024];
    double mag_bright, mag_faint;
    double saturation;
    int    timeout;          /* s */
    int    maxstars;         /* detecciones a usar (300) */
} PmSolveParams;

typedef struct {
    int    nref, nused, order, flipped;
    double rms_ra, rms_dec, scale, rotation;
    double ra_c, dec_c;      /* centro de la imagen */
    int    nstars, ncat;
    double *ref_xy;          /* x, y (memoria) de las de referencia usadas, de a 2 */
    int    nref_xy;
} PmSolveResult;

void pm_solve_defaults(PmSolveParams *p);

/* Centro aproximado de la cabecera: WCS si hay, si no OBJCTRA/OBJCTDEC o RA/DEC. */
int  pm_header_center(const PmImage *img, double *ra, double *dec);

/* Resuelve la placa y escribe el WCS (TAN, o TAN-SIP con orden 2 o 3) en la
 * cabecera de img. msg resume o explica la falla. */
int  pm_plate_solve(PmImage *img, const PmSolveParams *p, PmSolveResult *r, char *msg, size_t len);
void pm_solve_result_free(PmSolveResult *r);

/* Píxel (memoria) → cielo con el WCS de la cabecera; 0 si no hay WCS. */
int  pm_pix2sky(const PmImage *img, double x, double y, double *ra, double *dec);

/* Cielo → píxel (memoria) con el WCS de la cabecera; 0 si no hay WCS. */
int  pm_sky2pix(const PmImage *img, double ra, double dec, double *x, double *y);

void pm_fmt_ra(double ra, char *out, int len);
void pm_fmt_dec(double dec, char *out, int len);

#endif
