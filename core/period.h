/* Photometria — búsqueda de períodos: Lomb-Scargle generalizado, PDM y
 * barrido de series de Fourier; plegado en fase y ajuste de Fourier.
 * C puro, sin GTK. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_PERIOD_H
#define PM_PERIOD_H

#include <stddef.h>

typedef enum { PM_PER_LS = 0, PM_PER_PDM, PM_PER_FOURIER } PmPerMethod;

#define PM_FOURIER_MAX 8
#define PM_NIGHTS_MAX 16

/* Grilla de frecuencias (1/día) entre 1/pmax y 1/pmin, con paso 1/(ovs·span).
 * Devuelve la cantidad (≤ maxn) y llena f (puede ser NULL para contar). */
int    pm_period_grid(double pmin, double pmax, double span, double ovs, double *f, int maxn);

/* Lomb-Scargle generalizado con media flotante y pesos 1/σ² (Zechmeister y
 * Kürster 2009). power en [0, 1]; mayor = mejor. err puede ser NULL. */
int    pm_lomb_scargle(const double *t, const double *y, const double *err, int n,
                       const double *f, int nf, double *power);

/* Probabilidad de falsa alarma de una potencia GLS p con n puntos y m
 * frecuencias independientes (≈ (fmax − fmin)·span). */
double pm_ls_fap(double p, int n, double m);

/* PDM de Stellingwerf (1978): θ = s²_bins / s²_total, con nb intervalos de
 * fase y 2 cubiertas (intervalos corridos medio ancho). Menor = mejor. */
int    pm_pdm(const double *t, const double *y, int n, const double *f, int nf, int nb, double *theta);

/* Serie de Fourier de orden m ajustada por mínimos cuadrados pesados en cada
 * frecuencia (Harris et al. 1989). out = 1 − χ²/χ²₀ (fracción de la varianza
 * explicada); mayor = mejor. */
int    pm_fourier_scan(const double *t, const double *y, const double *err, int n,
                       const double *f, int nf, int m, double *out);

/* Ajuste a una frecuencia: c[0] + Σ c[2k−1]·cos(2πk·f·t) + c[2k]·sin(2πk·f·t),
 * k = 1..m (t relativo a t0). Devuelve 0 si pudo; rms de los residuos. */
int    pm_fourier_fit(const double *t, const double *y, const double *err, int n, double f, int m,
                      double t0, double *c, double *rms);
double pm_fourier_eval(const double *c, int m, double f, double t0, double t);

/* Varias noches: night[i] en 0..nn−1; se ajusta además un cero por noche
 * (el de la noche 0 vale 0), como los «zero point shifts» de Harris. off[j] es
 * lo que hay que restarle a la noche j para llevarla a la escala de la 0. */
int    pm_fourier_scan_nights(const double *t, const double *y, const double *err, const int *night, int nn, int n,
                              const double *f, int nf, int m, double *out);
int    pm_fourier_fit_nights(const double *t, const double *y, const double *err, const int *night, int nn, int n,
                             double f, int m, double t0, double *c, double *off, double *rms);

/* Picos: índices de los k mejores extremos locales (máximos si larger, si no
 * mínimos), separados al menos sep muestras. Devuelve cuántos. */
int    pm_period_peaks(const double *v, int nf, int larger, int k, int sep, int *idx);

/* Afina un pico: busca en f ± df con 400 pasos y devuelve la mejor frecuencia
 * (val = el valor del método ahí). m = orden (Fourier), 10 intervalos (PDM). */
double pm_period_refine(PmPerMethod meth, const double *t, const double *y, const double *err, int n,
                        double f, double df, int m, double *val);

/* Fase en [0, 1) de t con período p y época t0. */
double pm_phase(double t, double p, double t0);

#endif
