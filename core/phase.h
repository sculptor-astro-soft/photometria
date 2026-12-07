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

/* ---------- tamaño y forma ---------- */

/* Diámetro (km) desde H en V y el albedo geométrico: D = 1329 / √p · 10^(−H/5)
 * (Fowler y Chillemi 1992; Harris y Lagerros 2002). */
double pm_ast_diameter(double hv, double pv);
/* Albedo desde H en V y el diámetro (km). */
double pm_ast_albedo(double hv, double d_km);

typedef struct {
    const char *name;         /* tipo taxonómico */
    double pv, pv_lo, pv_hi;  /* albedo típico y rango */
    double slope;             /* aumento de la amplitud con la fase (mag/°), Zappalà et al. 1990 */
    double vr;                /* V − R típico */
} PmAstType;
/* Tabla de tipos (C, S, M, E, V…), terminada en name == NULL. */
const PmAstType *pm_ast_types(void);

/* Amplitud llevada a fase 0: A(0) = A(α) / (1 + s·α) (Zappalà et al. 1990). */
double pm_amp_at_zero(double amp, double alpha, double slope);
/* Elongación mínima a/b ≥ 10^(0.4·A) para un elipsoide visto de canto. */
double pm_ast_elongation(double amp0);

/* Magnitud de una observación llevada a r = Δ = 1 UA y α = 0 con la curva
 * ajustada: m − 5 log(rΔ) − [Φ(α) − H]. */
double pm_phase_correct(const PmPhaseFit *f, double mag, double r, double delta, double alpha);

/* Amplitud pico a pico de una serie de Fourier de orden m (coeficientes de pm_fourier_fit). */
double pm_fourier_amplitude(const double *c, int m);

/* Cuantil de la t de Student con nu grados de libertad. */
double pm_student_t(double p, int nu);

#endif
