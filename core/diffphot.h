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

#include <stdio.h>
#include <stddef.h>
#include "calib.h"
#include "series.h"
#include "align.h"
#include "psfphot.h"

#define PM_DP_MAX 32
#define PM_DP_MAXER 64       /* estrellas a borrar */

enum { PM_DP_VAR = 0, PM_DP_COMP, PM_DP_CHECK };

/* Banderas de cada medición. */
enum {
    PM_DPF_OK     = 1,    /* medida */
    PM_DPF_SAT    = 2,    /* algún píxel de la apertura sobre la saturación */
    PM_DPF_LOST   = 4,    /* el centroide no apareció cerca de lo esperado: se midió en la posición prevista */
    PM_DPF_EDGE   = 8,    /* la apertura o el anillo se salen de la imagen */
    PM_DPF_MANUAL = 16,   /* posición puesta a mano en ese cuadro */
    PM_DPF_BLEND  = 32    /* un objeto móvil pasa por la apertura o el anillo (o el móvil pasa junto a una estrella marcada) */
};

typedef struct {
    int    role;              /* PM_DP_* */
    char   name[32];
    double x, y;              /* en la referencia (memoria: centro del píxel en +0.5) */
    double cat;               /* magnitud de catálogo (NaN si no hay) */
    /* Objeto móvil (asteroide, cometa): (x, y) en t1 y (x2, y2) en t2, en la
     * referencia; en el cuadro de hora t, la interpolación lineal. Es una
     * «variable» para la curva. Con un solo punto (t2 NaN) se queda quieto. */
    int    moving;
    double t1, x2, y2, t2;    /* JD a mitad de exposición */
} PmDpStar;

/* Estrella a borrar por PSF antes de medir: en la referencia y, si la
 * referencia tiene WCS, también en el cielo (así se ubica en cuadros con WCS
 * aunque no estén alineados). */
typedef struct {
    char   name[16];
    double x, y;              /* en la referencia (memoria) */
    double ra, dec;           /* grados (NaN si la referencia no tiene WCS) */
} PmDpErase;

typedef struct {
    int    ap_fwhm;           /* 1: apertura = ap·FWHM del cuadro; 0: ap en píxeles */
    double ap;                /* 1.5 (×FWHM) o píxeles */
    double gap, width;        /* anillo: separación desde la apertura y espesor, px */
    double search;            /* radio de búsqueda del centroide, px */
    double saturation;        /* ADU (0: sin control) */
    double gain, rdnoise;     /* e⁻/ADU, e⁻ (≤ 0: de la cabecera o modelo empírico) */
    int    method;            /* PM_DP_APERTURE o PM_DP_PSF */
    double psf_r;             /* PSF: radio de ajuste en FWHM (1.5) */
    double diam;              /* diámetro del telescopio, mm (0: sin ruido de centelleo) */
    double height;            /* altura del sitio, m (para el centelleo) */
    int    weights;           /* PM_DP_W_ERR: 1/σ² de cada punto; PM_DP_W_BROEG: por la dispersión de cada comparación */
} PmDpParams;

enum { PM_DP_W_ERR = 0, PM_DP_W_BROEG = 1 };

enum { PM_DP_APERTURE = 0, PM_DP_PSF = 1 };

typedef struct {
    float x, y;               /* centro usado en el cuadro */
    float flux, err;          /* ADU, mag */
    float sky, peak;
    float qfit;               /* PSF: Σ|residuo|/flujo en el disco de ajuste (NaN con apertura) */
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
    /* Estrellas del campo (en la referencia) cerca de la traza de los móviles:
     * cuando el móvil pasa junto a una, esa medición se marca mezclada. */
    PmStar    *field;
    int        nfield;
    PmPsfModel *psf;          /* PSF medida en cada cuadro (con el método PSF o al borrar estrellas) */
    /* Estrellas a borrar: se ajustan con la PSF del cuadro (junto con las
     * marcadas cercanas) y se restan antes de medir. */
    PmDpErase  er[PM_DP_MAXER];
    int        ner;
    float     *erel;          /* nframes × PM_DP_MAXER: flujo / transparencia en los cuadros donde está aislada */
    unsigned char *eredo;     /* cuadro con una estrella a borrar tapada por un móvil, medido sin su flujo de referencia */
    double     eref[PM_DP_MAXER];   /* flujo de cada una en la escala de la referencia (mediana de erel; NaN = todavía no) */
} PmDiffPhot;

void pm_dp_init(PmDiffPhot *d);
void pm_dp_free(PmDiffPhot *d);
void pm_dp_defaults(PmDpParams *p);

/* Ajusta las tablas al número de cuadros de la serie (borra las mediciones
 * si cambió). */
void pm_dp_resize(PmDiffPhot *d, int nframes);

/* Agrega una estrella en la referencia; nombre automático (V1, C1, K…). */
int  pm_dp_add_star(PmDiffPhot *d, int role, double x, double y);
/* Objeto móvil: agrega una «variable» que se mueve, con su primer punto en t1. */
int  pm_dp_add_moving(PmDiffPhot *d, double x, double y, double t1);
/* Segundo punto del móvil k (en la referencia) en t2; las mediciones de k se borran. */
void pm_dp_set_motion(PmDiffPhot *d, int k, double x2, double y2, double t2);
/* Posición del móvil k en la referencia a la hora jd. */
void pm_dp_moving_pos(const PmDpStar *st, double jd, double *X, double *Y);
void pm_dp_remove_star(PmDiffPhot *d, int k);
void pm_dp_forget(PmDiffPhot *d);             /* borra las mediciones, conserva estrellas */

static inline PmDpMeas *pm_dp_meas(PmDiffPhot *d, int frame, int star)
{
    return &d->m[(size_t)frame * PM_DP_MAX + star];
}

typedef int (*PmDpProgress)(int i, int n, const char *name, void *data);

/* Estrellas a borrar. ra/dec NaN si no hay WCS. Agregar o quitar borra las mediciones. */
int  pm_dp_add_erase(PmDiffPhot *d, double x, double y, double ra, double dec);
void pm_dp_remove_erase(PmDiffPhot *d, int j);
/* Posición de la estrella a borrar j en el cuadro i: con el WCS de img si lo
 * tienen la estrella y el cuadro, si no con el alineado. 1 = WCS, 2 = alineado, 0 = no se puede. */
int  pm_dp_erase_pos(const PmDiffPhot *d, const PmSeries *s, int i, const PmImage *img, int j, double *x, double *y);
/* Resta de img (el cuadro i) las estrellas a borrar. psf: la PSF del cuadro
 * (si no está hecha, se mide y queda ahí). Las estrellas marcadas cercanas se
 * ajustan junto con ellas pero no se restan; si un móvil tapa una estrella a
 * borrar, su posición queda fija y, si se conoce, su flujo también (el de la
 * referencia por la transparencia del cuadro). rel (o NULL): flujo/transparencia
 * de cada una donde está aislada; blocked (o NULL): cuántas quedaron tapadas
 * sin flujo conocido. Devuelve cuántas se restaron. */
int  pm_dp_clean_image(const PmDiffPhot *d, const PmSeries *s, int i, PmImage *img, PmPsfModel *psf,
                       float *rel, int *blocked);
/* Escribe cada cuadro usable sin las estrellas a borrar, como FITS de 32 bits
 * flotantes «nombre_limpio.fits» en dir. Devuelve cuántos, o −1 si se canceló. */
int  pm_dp_write_clean(PmDiffPhot *d, const PmSeries *s, const PmMasters *m, const PmCalibParams *cp, const char *dir,
                       PmDpProgress cb, void *cbd, char *msg, size_t len);

/* Posición prevista de la estrella k en el cuadro i (a mano si la hay). */
int  pm_dp_predict(const PmDiffPhot *d, const PmSeries *s, int i, int k, double *x, double *y);

/* Mide todas las estrellas en un cuadro ya cargado (calibrado o no). */
void pm_dp_measure_frame(PmDiffPhot *d, const PmSeries *s, int i, const PmImage *img);

/* Mide todos los cuadros alineados y no excluidos (o solo los pendientes).
 * Lee cada cuadro una vez. Devuelve los cuadros medidos, o −1 si se canceló. */
int  pm_dp_measure_all(PmDiffPhot *d, const PmSeries *s, const PmMasters *m, const PmCalibParams *cp,
                       int only_pending, PmDpProgress cb, void *cbd, char *msg, size_t len);

/* Curva de una estrella (variable o chequeo): magnitud diferencial y error
 * por cuadro (NaN si no hay). Con catálogo en todas las comparaciones, en la
 * escala del catálogo. zp_err (puede ser NULL): error del punto cero. Devuelve
 * cuántas comparaciones se usaron como máximo. */
int  pm_dp_curve(const PmDiffPhot *d, const PmSeries *s, int k, double *mag, double *err, int *ncomp);

/* Pesos de las comparaciones para la curva de la estrella k (que no entra),
 * a la manera de Broeg, Fernández y Neuhäuser (2005): cada comparación pesa
 * 1/s², con s la dispersión de su curva contra el promedio pesado de las
 * demás, iterando hasta que los pesos se asientan. w y rms por estrella
 * (NaN las que no son comparaciones de esa curva); w suma 1. Devuelve cuántas. */
int  pm_dp_comp_weights(const PmDiffPhot *d, const PmSeries *s, int k, double *w, double *rms);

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
    double *hjd, *y, *e, *x, *jd;   /* jd: sin corrección heliocéntrica (para móviles y ALCDEF) */
    int    n;
    int    moving;            /* la estrella es un objeto móvil */
    double r, delta, alpha;   /* geometría de la noche (UA, UA, grados; NaN si no se dio) */
} PmCurve;

/* Fecha «de la noche» de un JD: el día civil de UT − 12 h (la noche del 1 sigue siéndolo pasada la 0 h UT). */
void pm_night_label(double jd, char *out, size_t len);
/* Escribe las variables y el chequeo de la serie medida. */
/* geom: r, Δ (UA) y ángulo de fase (°) de la noche para los móviles, o NULL. */
int  pm_dp_save_curve(const PmDiffPhot *d, const PmSeries *s, const double *geom, const char *path, char *msg, size_t len);
/* Lee la curva de la estrella star (o la primera variable si es NULL o no está). */
int  pm_curve_load(const char *path, const char *star, PmCurve *c, char *msg, size_t len);
void pm_curve_free(PmCurve *c);

/* Tiempo de luz (días) para una distancia Δ en UA. */
double pm_light_time(double delta_au);

/* ALCDEF (Warner et al.; v2.3): un bloque por sesión. */
typedef struct {
    int    number;            /* 0 si no está numerado */
    char   name[32], desig[32];
    char   contact[81], contactinfo[121], observers[256], mpccode[11], facility[81];
    char   filter[8], magband[8];
    int    differ;            /* magnitudes diferenciales (sin escala de catálogo) */
    double lat, lon;          /* sitio (NaN si no) */
    double phase;             /* ángulo de fase (NaN si no) */
    int    exposure;          /* s */
} PmAlcdefMeta;
/* Escribe un bloque STARTMETADATA … ENDDATA a f (abierto en modo texto). jd: JD a mitad de
 * exposición, sin corregir por tiempo de luz (lo que pide el estándar). */
int  pm_alcdef_block(FILE *f, const PmAlcdefMeta *m, const double *jd, const double *mag, const double *err, int n);
int  pm_dp_load(PmDiffPhot *d, const char *path, char *msg, size_t len);

#endif
