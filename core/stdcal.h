/* Photometria — calibración fotométrica estándar: coeficientes de
 * extinción, de transformación y puntos cero.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Ecuación por filtro (reducción conjunta, como photcal de IRAF):
 *
 *     m_inst − M = Z + k′·X + ε·c + k″·X·c
 *
 * m_inst = −2.5·log10(F/t); M = magnitud estándar del catálogo en esa banda;
 * X = masa de aire; c = índice de color estándar elegido para esa banda
 * (por ejemplo B−V para B y V, V−R para R, V−I para I).
 *
 * Dos maneras de juntar datos, que se reducen igual:
 *   - un campo a varias alturas (Bouguer clásico): las mismas estrellas a
 *     distintas X;
 *   - varios campos a la vez a distintas alturas (por ejemplo tres o cuatro
 *     campos de Landolt): estrellas distintas, la X la da cada campo, y el
 *     término de color separa lo que depende del color de cada estrella.
 * Sin catálogo, con un solo campo, se mide k′ igual (Bouguer diferencial:
 * cada estrella tiene su propia constante y se ajusta la pendiente común). */
#ifndef PM_STDCAL_H
#define PM_STDCAL_H

#include <stddef.h>
#include "image.h"

#define PM_SC_MAXB 10

typedef struct {
    char   id[32];
    double x, y;                 /* píxeles en memoria, sobre la imagen de referencia del campo */
    double mag[PM_SC_MAXB];      /* NaN si no se conoce */
} PmScStar;

typedef struct {
    int       nb, n;
    char      band[PM_SC_MAXB][12];
    PmScStar *s;
} PmScCatalog;

/* CSV con encabezado: id (opcional), x, y (convención FITS) y columnas de
 * magnitudes ("V", "B", "R"…) o colores ("B-V", "V-R", "V-I"…). Las
 * magnitudes que faltan se completan con los colores. Se ignoran columnas
 * de error (e_V, err…). Separadores: coma, punto y coma, tabulador o espacios. */
int  pm_sc_catalog_load(const char *path, PmScCatalog *c, char *msg, size_t len);
void pm_sc_catalog_free(PmScCatalog *c);
int  pm_sc_band(const PmScCatalog *c, const char *name);   /* índice o −1 */

/* Banda probable a partir del FILTER de la cabecera ("Johnson V", "Rc", "I_c"…). */
void pm_sc_guess_band(const char *filter, char *band, size_t len);

typedef struct {
    char  *path, *name;
    char   filter[24], band[12];
    double jd, exptime, airmass;
    int    airmass_src;          /* 0 a mano o desconocida, 1 cabecera, 2 calculada */
} PmScImage;

typedef struct {
    char        name[32];
    PmScImage  *im;
    int         nim;
    PmScCatalog cat;
    int         has_cat;
} PmScField;

/* Una medición: una estrella en una imagen. */
typedef struct {
    int    field, image, star;
    char   band[12];
    double X, jd;
    double m, merr;              /* instrumental */
    double x, y;                 /* donde se midió */
    double fwhm;
    int    used;
    double resid;
} PmScObs;

typedef struct {
    double k_ap;                 /* apertura = k_ap·FWHM de cada imagen (2.5) */
    double r_ap;                 /* > 0: fija, px */
    double gain, rdnoise, saturation;
    double lat, lon;             /* sitio, para calcular X si falta (NaN) */
    int    nauto;                /* sin catálogo: estrellas por campo (30) */
} PmScParams;

typedef int (*PmScProgress)(int i, int n, const char *name, void *data);

void pm_sc_params_defaults(PmScParams *p);

/* Completa jd, exposición, filtro, banda y masa de aire desde la cabecera. */
int  pm_sc_image_init(PmScImage *im, const char *path, const PmScParams *p, char *msg, size_t len);
void pm_sc_field_free(PmScField *f);

/* Mide todas las estrellas del catálogo (o, sin catálogo, las brillantes
 * de la referencia) en cada imagen. El alineado es por triángulos contra la
 * primera imagen del campo y no remuestrea. */
int pm_sc_measure(PmScField *f, int nf, const PmScParams *p, PmScObs **obs, int *nobs,
                  PmScProgress cb, void *cbd, char *msg, size_t len);

/* Ajuste por banda. */
typedef struct {
    char   band[12];
    char   color[24];            /* "B-V" o "" sin término de color */
    int    fit_k, fit_eps, fit_k2;
    double k_fixed, eps_fixed, k2_fixed;
    double clip;                 /* recorte en σ (2.5) */
} PmScFitCfg;

typedef struct {
    int    ok, n, nused, nstars, nfields, bouguer;
    double Z, k, eps, k2;
    double eZ, ek, eeps, ek2;
    double rms, chi2;
    double Xmin, Xmax, cmin, cmax;
    char   msg[160];
} PmScFit;

/* Con catálogo: ajuste completo. Marca used y resid en las mediciones de esa banda. */
int pm_sc_fit(const PmScField *f, int nf, PmScObs *o, int n, const PmScFitCfg *cfg, PmScFit *r);

/* Sin catálogo (un campo, varias X): k′ por Bouguer diferencial. */
int pm_sc_bouguer(PmScObs *o, int n, const char *band, double clip, PmScFit *r);

/* Color c = M_a − M_b de un índice "A-B" con el catálogo; NaN si falta. */
double pm_sc_color(const PmScCatalog *c, const PmScStar *s, const char *color);

/* Inversión (como invertfit): magnitudes estándar de cada estrella de cada
 * campo a partir de sus instrumentales en todas las bandas, resolviendo el
 * sistema lineal que acoplan los términos de color. */
typedef struct {
    int    field, star;
    double M[PM_SC_MAXB];        /* calculadas; NaN si no hay datos */
    double cat[PM_SC_MAXB];      /* del catálogo */
} PmScStd;

int pm_sc_invert(const PmScField *f, int nf, const PmScObs *o, int n, const PmScFitCfg *cfg,
                 const PmScFit *fit, int nbands, PmScStd **out, int *nout);

/* Longitud de onda efectiva aproximada (Å) de una banda conocida, o NaN. */
double pm_sc_lambda(const char *band);

#endif
