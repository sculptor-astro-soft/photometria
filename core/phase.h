/* Photometria — curva de fase de asteroides: magnitud reducida H(α) y ajuste
 * de los sistemas H,G (Bowell et al. 1989), H,G12* (Penttilä et al. 2016) y
 * H,G1,G2 (Muinonen et al. 2010), con intervalos de confianza del 95 %.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_PHASE_H
#define PM_PHASE_H

#include <stddef.h>

typedef enum { PM_PHASE_HG = 0, PM_PHASE_HG12, PM_PHASE_HG1G2, PM_PHASE_NMODELS } PmPhaseModel;

/* Una noche: geometría, magnitud de la noche y su error. */
typedef struct {
    char   night[16];
    double r, delta, alpha;   /* UA, UA, grados */
    double mag, err;          /* magnitud aparente de la noche y su error */
    double range;             /* amplitud en la noche (percentil 90 − 10), NaN si no */
    int    n;                 /* puntos de la noche */
    int    use;
} PmPhaseNight;

typedef struct {
    PmPhaseModel model;
    int    np;                /* parámetros: 2 o 3 */
    double p[3], lo[3], hi[3], se[3];   /* valor, intervalo 95 %, error estándar */
    double rms;               /* residuo cuadrático medio (mag) */
    int    n, dof;
    int    ok;
} PmPhaseFit;

/* Magnitud reducida m − 5 log10(r Δ). */
double pm_reduced_mag(double m, double r, double delta);
/* Ángulo de fase (°) a partir de r, Δ y la distancia Tierra–Sol R (UA). */
double pm_phase_angle(double r, double delta, double R);

/* Funciones base: φ1, φ2 (H,G) en hg[0..1]; φ1, φ2, φ3 (H,G1,G2) en b[0..2]. α en grados. */
void   pm_phase_hg_basis(double alpha, double hg[2]);
void   pm_phase_g1g2_basis(double alpha, double b[3]);
/* Magnitud reducida del modelo con los parámetros p (H y los de pendiente). */
double pm_phase_eval(PmPhaseModel m, const double *p, double alpha);
const char *pm_phase_model_name(PmPhaseModel m);
/* Nombre del parámetro j del modelo («H», «G», «G12*», «G1», «G2»). */
const char *pm_phase_param_name(PmPhaseModel m, int j);

/* Ajuste no lineal por mínimos cuadrados de la magnitud reducida H(α). weighted:
 * pesos 1/σ²; si no, todos iguales. Los errores se escalan con el χ² reducido
 * (como nlinfit/nlparci de Matlab) y el intervalo usa la t de Student. */
int    pm_phase_fit(PmPhaseModel m, const double *alpha, const double *hr, const double *err, int n,
                    int weighted, PmPhaseFit *f, char *msg, size_t len);

/* Una noche a partir de una curva: mediana, error √(Σσ²)/N y amplitud 90−10 %. */
void   pm_phase_night_from(const double *mag, const double *err, int n, PmPhaseNight *o);

/* Tabla de noches en texto: columnas noche, r, Δ, α, mag [, error] separadas por
 * comas, punto y coma, tabulador o espacios; líneas con # o encabezado se saltean.
 * Devuelve el número de noches o −1. */
int    pm_phase_load(const char *path, PmPhaseNight **out, char *msg, size_t len);
int    pm_phase_save(const char *path, const PmPhaseNight *nt, int n, const PmPhaseFit *f, char *msg, size_t len);

/* Cuantil de la t de Student con nu grados de libertad. */
double pm_student_t(double p, int nu);

#endif
