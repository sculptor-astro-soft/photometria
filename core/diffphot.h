/* Photometria — fotometría diferencial por lote sobre una serie.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Las estrellas (variables, comparaciones, chequeo) se marcan una vez sobre
 * el cuadro de referencia. Cada cuadro se lee una sola vez: las posiciones
 * se llevan con la transformación del alineado (sin remuestrear), se
 * recentran y se mide con apertura sobre los píxeles originales. En memoria
 * quedan solo los números (unos 40 bytes por estrella y cuadro).
 *
 * Magnitud diferencial: para cada cuadro, el punto cero del ensamble es el
 * promedio pesado (1/σ²) de m_inst − m_ref de las comparaciones medidas en
 * ese cuadro, donde m_ref es la magnitud de catálogo (si todas la tienen) o
 * la mediana instrumental de esa comparación en la serie. Así una
 * comparación que falta en un cuadro no corre la curva. Con magnitudes de
 * catálogo el resultado queda en la escala del catálogo (sin transformar
 * por color ni corregir extinción diferencial). */
#ifndef PM_DIFFPHOT_H
#define PM_DIFFPHOT_H

#include <stddef.h>
#include "calib.h"
#include "series.h"

#define PM_DP_MAX 32

enum { PM_DP_VAR = 0, PM_DP_COMP, PM_DP_CHECK };

/* Banderas de cada medición. */
enum {
    PM_DPF_OK     = 1,    /* medida */
    PM_DPF_SAT    = 2,    /* algún píxel de la apertura sobre la saturación */
    PM_DPF_LOST   = 4,    /* el centroide no apareció cerca de lo esperado: se midió en la posición prevista */
    PM_DPF_EDGE   = 8,    /* la apertura o el anillo se salen de la imagen */
    PM_DPF_MANUAL = 16    /* posición puesta a mano en ese cuadro */
};

typedef struct {
    int    role;              /* PM_DP_* */
    char   name[32];
    double x, y;              /* en la referencia (memoria: centro del píxel en +0.5) */
    double cat;               /* magnitud de catálogo (NaN si no hay) */
} PmDpStar;

typedef struct {
    int    ap_fwhm;           /* 1: apertura = ap·FWHM del cuadro; 0: ap en píxeles */
    double ap;                /* 1.5 (×FWHM) o píxeles */
    double gap, width;        /* anillo: separación desde la apertura y espesor, px */
    double search;            /* radio de búsqueda del centroide, px */
    double saturation;        /* ADU (0: sin control) */
    double gain, rdnoise;     /* e⁻/ADU, e⁻ (≤ 0: de la cabecera o modelo empírico) */
} PmDpParams;

typedef struct {
    float x, y;               /* centro usado en el cuadro */
    float flux, err;          /* ADU, mag */
    float sky, peak;
    unsigned char flags;
} PmDpMeas;

typedef struct {
    PmDpStar   st[PM_DP_MAX];
    int        nst;
    PmDpParams p;
    int        nframes;       /* tamaño de las tablas (= frames de la serie) */
    PmDpMeas  *m;             /* nframes × PM_DP_MAX */
    float     *ovx, *ovy;     /* posición a mano por cuadro y estrella (NaN = ninguna) */
    unsigned char *done;      /* cuadro medido */
    float     *rap;           /* radio de apertura usado en cada cuadro */
} PmDiffPhot;

void pm_dp_init(PmDiffPhot *d);
void pm_dp_free(PmDiffPhot *d);
void pm_dp_defaults(PmDpParams *p);

/* Ajusta las tablas al número de cuadros de la serie (borra las mediciones
 * si cambió). */
void pm_dp_resize(PmDiffPhot *d, int nframes);

/* Agrega una estrella en la referencia; nombre automático (V1, C1, K…). */
int  pm_dp_add_star(PmDiffPhot *d, int role, double x, double y);
void pm_dp_remove_star(PmDiffPhot *d, int k);
void pm_dp_forget(PmDiffPhot *d);             /* borra las mediciones, conserva estrellas */

static inline PmDpMeas *pm_dp_meas(PmDiffPhot *d, int frame, int star)
{
    return &d->m[(size_t)frame * PM_DP_MAX + star];
}

/* Posición prevista de la estrella k en el cuadro i (a mano si la hay). */
int  pm_dp_predict(const PmDiffPhot *d, const PmSeries *s, int i, int k, double *x, double *y);

/* Mide todas las estrellas en un cuadro ya cargado (calibrado o no). */
void pm_dp_measure_frame(PmDiffPhot *d, const PmSeries *s, int i, const PmImage *img);

typedef int (*PmDpProgress)(int i, int n, const char *name, void *data);

/* Mide todos los cuadros alineados y no excluidos (o solo los pendientes).
 * Lee cada cuadro una vez. Devuelve los cuadros medidos, o −1 si se canceló. */
int  pm_dp_measure_all(PmDiffPhot *d, const PmSeries *s, const PmMasters *m, const PmCalibParams *cp,
                       int only_pending, PmDpProgress cb, void *cbd, char *msg, size_t len);

/* Curva de una estrella (variable o chequeo): magnitud diferencial y error
 * por cuadro (NaN si no hay). Con catálogo en todas las comparaciones, en la
 * escala del catálogo. zp_err (puede ser NULL): error del punto cero. Devuelve
 * cuántas comparaciones se usaron como máximo. */
int  pm_dp_curve(const PmDiffPhot *d, const PmSeries *s, int k, double *mag, double *err, int *ncomp);

/* Corrección heliocéntrica (días) para α, δ (grados) en JD (UT): HJD = JD + Δ. */
double pm_helio_correction(double jd, double ra_deg, double dec_deg);

/* Exporta: CSV con todos los cuadros, o formato extendido de la AAVSO para
 * la variable k (comparación = el ensamble o la única comparación; chequeo
 * = la primera estrella de chequeo). ra/dec (grados) para el HJD; NaN = sin
 * HJD. */
int  pm_dp_export_csv(const PmDiffPhot *d, const PmSeries *s, double ra, double dec, const char *path);
int  pm_dp_export_aavso(const PmDiffPhot *d, const PmSeries *s, int k, const char *obscode, const char *starname,
                        const char *filter, double ra, double dec, const char *path, char *msg, size_t len);

/* Guarda y lee las estrellas y los parámetros (texto). */
int  pm_dp_save(const PmDiffPhot *d, const char *path);

/* Curva de luz de una noche, para combinar noches sin volver a las imágenes.
 * Archivo de texto .pmcurve: «night AAAA-MM-DD», «scale catalog|ensemble»,
 * «comps C1,C2…», y una línea «pt NOMBRE HJD Δm σ X» por punto. */
typedef struct {
    char   night[16];         /* fecha de la noche (UT − 12 h) */
    char   star[32];
    char   comps[256];
    int    catalog;           /* 1 = magnitudes en la escala del catálogo */
    double *hjd, *y, *e, *x;
    int    n;
} PmCurve;

/* Fecha «de la noche» de un JD: el día civil de UT − 12 h (la noche del 1 sigue siéndolo pasada la 0 h UT). */
void pm_night_label(double jd, char *out, size_t len);
/* Escribe las variables y el chequeo de la serie medida. */
int  pm_dp_save_curve(const PmDiffPhot *d, const PmSeries *s, const char *path, char *msg, size_t len);
/* Lee la curva de la estrella star (o la primera variable si es NULL o no está). */
int  pm_curve_load(const char *path, const char *star, PmCurve *c, char *msg, size_t len);
void pm_curve_free(PmCurve *c);
int  pm_dp_load(PmDiffPhot *d, const char *path, char *msg, size_t len);

#endif
