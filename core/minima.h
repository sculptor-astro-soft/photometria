/* Photometria — estrellas variables: tiempos de mínimo (Kwee y van Woerden
 * 1956), diagrama O−C con efemérides lineal o cuadrática, temperatura por el
 * color (Ballesteros 2012) y distancia por relaciones período-luminosidad.
 * C puro, sin GTK. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_MINIMA_H
#define PM_MINIMA_H

#include <stddef.h>

/* Tiempo de mínimo por Kwee y van Woerden con los puntos en |t − tc| ≤ half.
 * Las magnitudes crecen hacia lo débil: el mínimo de luz es el máximo de m.
 * Devuelve 0 si pudo; T y su error (mismas unidades que t), y los puntos usados. */
int    pm_kvw(const double *t, const double *m, int n, double tc, double half, double *T, double *err, int *used);

/* Busca el mínimo de luz de una curva: la magnitud más débil (con mediana
 * corrida de 5), y devuelve su tiempo. Con half ≤ 0 elige la ventana sola: el
 * tramo alrededor del mínimo más débil que la mitad de la profundidad. complete:
 * hay puntos a los dos lados. */
int    pm_find_minimum(const double *t, const double *m, int n, double *tc, double *half, int *complete);

typedef struct {
    double T, err;            /* tiempo del mínimo (HJD) */
    int    secondary;
    int    use;
    char   source[24];        /* noche o «literatura» */
} PmMinimum;

typedef struct {
    int    quadratic;
    double T0, P, Q;          /* T(E) = T0 + P·E + Q·E² */
    double eT0, eP, eQ;
    double rms;               /* d */
    double dPdt;              /* d por año (2Q/P · 365.25), NaN si lineal */
    int    n, ok;
} PmEphemFit;

/* Época (entera, o + 0.5 para los secundarios) con la efeméride T0, P. */
double pm_epoch(double T, double T0, double P, int secondary);
/* O − C de un mínimo con la efeméride (T0, P, Q). */
double pm_o_minus_c(double T, double E, double T0, double P, double Q);
/* Ajuste por mínimos cuadrados (pesos 1/σ² si todos tienen error) de las épocas
 * calculadas con T0, P iniciales. */
int    pm_ephem_fit(const PmMinimum *mn, int n, double T0, double P, int quadratic, PmEphemFit *f, char *msg, size_t len);

/* Temperatura efectiva desde (B−V)₀ (Ballesteros 2012, EPL 97, 34008). */
double pm_teff_bv(double bv0);

typedef enum { PM_PL_CEPHEID = 0, PM_PL_RRLYR, PM_PL_DSCUTI, PM_PL_N } PmPLKind;
const char *pm_pl_name(PmPLKind k);
/* Magnitud absoluta media en V: P en días, feh = [Fe/H]. */
double pm_pl_mv(PmPLKind k, double P, double feh);
/* Distancia (pc) desde la magnitud media en V, M_V y E(B−V) (A_V = 3.1 E). */
double pm_distance_pc(double v, double mv, double ebv);

/* Lee mínimos de una tabla: columnas T [, error [, p|s]]; líneas con # se saltean.
 * Devuelve cuántos o −1. */
int    pm_minima_load(const char *path, PmMinimum **out, char *msg, size_t len);

#endif
