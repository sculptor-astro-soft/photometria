/* Photometria — actividad de objetos móviles (asteroides en órbitas
 * cometarias, asteroides activados, cometas débiles) y Afρ.
 *
 * 1) Perfil comparado (Luu 1992; Martino 2022, tesis de maestría, UdelaR):
 *    se apilan recortes centrados en el objeto (siguiéndolo) y, aparte,
 *    recortes de las estrellas de comparación normalizados por su flujo; si
 *    el perfil radial del objeto queda por encima del estelar entre 1.5 y
 *    3 FWHM, hay una coma. La PSF ajustada al apilado de estrellas también
 *    se resta del objeto: lo que sobra es luz extendida.
 * 2) Afρ (A'Hearn et al. 1984): con el objeto calibrado en magnitudes de
 *    catálogo, Afρ = (2 r Δ)² / ρ · 10^(0.4 (m_sol − m)), r en UA, Δ y ρ en
 *    cm, en función del radio de la apertura ρ. Para una coma estacionaria
 *    (1/ρ) queda constante.
 *
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_ACTIVITY_H
#define PM_ACTIVITY_H

#include "diffphot.h"
#include "calib.h"

typedef struct {
    int    half, w;            /* recortes de w = 2·half + 1 píxeles de lado */
    float *obj;                /* objeto: promedio de los recortes, cielo restado, en «ADU del cuadro 0» */
    float *star;               /* estrellas: promedio de recortes normalizados a flujo 1 */
    int    nobj, nstar;        /* recortes sumados */
    double zp;                 /* m = zp − 2.5 log10(F) para el apilado del objeto (NaN sin catálogo) */
    double zp_err;
    double star_ap;            /* radio con el que se midieron las estrellas (px, para la corrección de apertura) */
    double fwhm;               /* FWHM medio de los cuadros usados */
    double jd;                 /* JD medio de los cuadros usados */
} PmActStack;

void pm_act_free(PmActStack *a);

/* Apila el móvil (o variable) k y las comparaciones/chequeo sobre los cuadros
 * ya medidos, leyendo cada cuadro una vez. Solo cuadros con el objeto medido,
 * sin mezclar ni saturar. */
int  pm_act_stack(const PmSeries *s, const PmDiffPhot *d, int k, const PmMasters *m, const PmCalibParams *cp,
                  int half, PmActStack *a, PmDpProgress cb, void *cbd, char *msg, size_t len);

/* Perfil radial en anillos de ancho dr (px) alrededor de (cx, cy) del recorte:
 * mediana de cada anillo (robusta frente a estrellas vecinas y trazas), su
 * error y el radio medio. Devuelve la cantidad de anillos. */
int  pm_act_profile(const float *img, int w, double cx, double cy, double rmax, double dr,
                    double *r, double *v, double *e, int maxn);

/* Imagen simétrica (w×w) hecha con el perfil mediano: la PSF de las estrellas sin vecinas. */
void pm_act_symmetric(const float *img, int w, double cx, double cy, double rmax, float *out);

/* Suma con fracción exacta de píxel dentro del radio, menos el cielo por
 * píxel sky (área exacta). */
double pm_act_aperture(const float *img, int w, double cx, double cy, double rad, double sky);

/* Cielo del recorte: mediana con recorte a 3σ entre r1 y r2. */
double pm_act_sky(const float *img, int w, double cx, double cy, double r1, double r2);

/* Centroide del recorte por momentos (cielo restado) dentro de rad. */
void pm_act_centroid(const float *img, int w, double rad, double sky, double *cx, double *cy);

typedef struct {
    double fwhm_obj, fwhm_star;   /* de un Moffat circular ajustado a cada perfil */
    double excess, excess_err;    /* luz entre 1.5 y 3 FWHM sobre la del núcleo (r < 1 FWHM), objeto menos estrellas */
    double ext_frac;              /* fracción del flujo del objeto que no explica la PSF (dentro de 4 FWHM) */
    int    verdict;               /* 0 puntual, 1 dudoso, 2 extendido */
} PmActResult;

/* Compara los perfiles del objeto y de las estrellas. */
void pm_act_compare(const PmActStack *a, PmActResult *r);

/* Afρ en cm. r_au y delta_au en UA; rho_km en km; m: magnitud en la apertura; msun en la misma banda. */
double pm_afrho(double m, double msun, double r_au, double delta_au, double rho_km);
/* Radio proyectado (km) de rho_px a la distancia delta_au, con escala en ″/px. */
double pm_rho_km(double rho_px, double arcsec_per_px, double delta_au);

#endif
