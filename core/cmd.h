/* Photometria — cúmulos estelares: fotometría de todas las estrellas en
 * varios filtros, calibración con un catálogo (punto cero y término de
 * color), diagrama color-magnitud, perfil radial con ajuste de King y
 * función de luminosidad; isocronas superpuestas con módulo de distancia
 * y enrojecimiento.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_CMD_H
#define PM_CMD_H

#include <stddef.h>
#include "image.h"
#include "align.h"

#define PM_CMD_NB 5          /* bandas B, V, R, I, L (una imagen por banda) */

/* Bandas reconocidas: B, V, R, I, L (clear) y las de la rueda RGB de SBIG
 * (Blue, Green, Red), que se tratan como B, V y R y se llevan al sistema de
 * Johnson-Cousins con el término de color de la calibración. */
int  pm_cmd_band_from_filter(const char *filter);   /* 0 B, 1 V, 2 R, 3 I, 4 L, −1 */
const char *pm_cmd_band_name(int band);

typedef struct {
    double x, y;                     /* en la imagen de referencia, píxel de memoria */
    double inst[PM_CMD_NB], err[PM_CMD_NB];   /* magnitud instrumental (−2.5 log N/t + 25) */
    double cal[PM_CMD_NB];           /* calibrada (NaN si no hay calibración) */
    double r;                        /* distancia al centro del cúmulo, px */
    int    crowded;                  /* una vecina con más del 10 % de su flujo a menos de crowd·FWHM */
    int    saturated;
    int    cat;                      /* índice en el catálogo (−1 si no está) */
} PmCmdStar;

typedef struct {
    double x, y, ra, dec;
    double mag[PM_CMD_NB];           /* NaN si falta */
} PmCmdCat;

typedef struct {
    double ap;              /* radio de apertura en FWHM (1.5) */
    double nsigma;          /* umbral de detección (5) */
    double crowd;           /* vecina (más del 10 % del flujo) a menos de crowd·FWHM: «amontonada» (3) */
    int    max_stars;       /* 20000 */
    double satlevel;        /* ADU (≤ 0: la meseta de cada imagen) */
} PmCmdParams;

typedef struct {
    int    band[PM_CMD_NB];          /* banda de cada imagen (−1 = no hay) */
    int    nimg;
    PmXform xf[PM_CMD_NB];           /* imagen → referencia */
    int    nmatch[PM_CMD_NB];
    double fwhm[PM_CMD_NB];
    PmCmdStar *st;
    int    n;
    /* calibración por banda: m_inst − M = zp + k·(color del catálogo) */
    int    calibrated[PM_CMD_NB];
    double zp[PM_CMD_NB], zp_err[PM_CMD_NB], kcol[PM_CMD_NB];
    int    ncal[PM_CMD_NB];
    int    color_a, color_b;         /* el color usado: banda a − banda b */
    /* centro del cúmulo y perfil */
    double cx, cy;
} PmCmd;

void pm_cmd_defaults(PmCmdParams *p);

/* imgs[k] con band[k]; ref es el índice de la imagen de referencia (la
 * más profunda, normalmente V). Detecta en la referencia, alinea las
 * demás por estrellas y mide con apertura ap·FWHM de cada imagen. */
int  pm_cmd_measure(PmImage *const *imgs, const int *band, int nimg, int ref, const PmCmdParams *p,
                    PmCmd *r, char *msg, size_t len);
void pm_cmd_free(PmCmd *r);

/* Calibración con catálogo: se empareja por posición (x, y en la
 * referencia; tolerancia en px) y se ajusta por banda zp y término de color
 * con el color (a − b) del catálogo, con rechazo a 3σ. Después se calcula
 * la magnitud calibrada de todas las estrellas resolviendo su color. */
int  pm_cmd_calibrate(PmCmd *r, const PmCmdCat *cat, int ncat, int color_a, int color_b, double tol,
                      int use_color_term, char *msg, size_t len);

/* Centro del cúmulo: máximo de la densidad suavizada de estrellas. */
void pm_cmd_center(PmCmd *r, int w, int h);

/* Perfil de densidad: estrellas por px² en anillos (corrigiendo el área
 * fuera de la imagen) y ajuste de King (1962):
 * f(r) = k·[1/√(1 + (r/rc)²) − 1/√(1 + (rt/rc)²)]² + fondo. */
typedef struct {
    int    nb;
    double r[64], dens[64], err[64];
    double k, rc, rt, bg;            /* NaN si no se pudo */
    double rc_err;
    int    rt_free;                  /* 0: rt = ∞; 1: ajustado; 2: ajustado pero fuera del campo (extrapolado) */
} PmKing;

/* maglim NaN: las 2500 más brillantes (las débiles faltan en el centro). */
int  pm_cmd_king(const PmCmd *r, int w, int h, double maglim, int band, int nbins, PmKing *k);
double pm_king_eval(const PmKing *k, double r);

#endif
