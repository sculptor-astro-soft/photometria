/* Photometria — física de cometas además de Afρ: pendiente del perfil de la
 * coma, producción de polvo, ángulo de posición de la cola y de los chorros
 * frente a la dirección antisolar, y búsqueda de estallidos en una curva.
 * Coordenadas de imagen internas: el píxel ix ocupa [ix, ix+1).
 * C puro, sin GTK. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_COMETPHYS_H
#define PM_COMETPHYS_H

#include "image.h"
#include <stddef.h>

/* Sol aparente de baja precisión (Meeus, cap. 25; ~0.01°): AR, Dec (°, referidas
 * al equinoccio J2000, como el WCS) y distancia (UA). */
void   pm_sun_radec(double jd, double *ra, double *dec, double *R);
/* Ángulo de posición (°, de N hacia E) de (ra2, dec2) visto desde (ra1, dec1). */
double pm_position_angle(double ra1, double dec1, double ra2, double dec2);
/* Ángulo de posición de la dirección antisolar desde (ra, dec) en la fecha jd. */
double pm_antisolar_pa(double jd, double ra, double dec);

/* Perfil radial de brillo superficial (cielo restado): mediana por anillo de ancho dr
 * entre r0 y r1 (px). Devuelve los anillos. */
int    pm_coma_profile(const PmImage *img, int c, double cx, double cy, double r0, double r1, double dr, double sky,
                       double *r, double *v, double *e, int maxn);
/* Cielo: mediana con recorte a 3σ en el anillo r1–r2. */
double pm_coma_sky(const PmImage *img, int c, double cx, double cy, double r1, double r2);
/* Pendiente de log(brillo) contra log(ρ) entre rmin y rmax, con su error. −1:
 * coma estacionaria; −1.5: con presión de radiación (Jewitt y Meech 1987). */
int    pm_coma_slope(const double *r, const double *v, const double *e, int n, double rmin, double rmax,
                     double *slope, double *err, double *icpt);

/* Igual pero con un resto de cielo libre: v = A ρ^k + c (Levenberg-Marquardt). Corrige
 * un cielo mal estimado, que curva el perfil en log-log. */
int    pm_coma_slope_sky(const double *r, const double *v, const double *e, int n, double rmin, double rmax,
                         double *slope, double *err, double *amp, double *c);

/* Producción de polvo (kg/s) desde Afρ (cm) con granos de un solo tamaño:
 * Q = (2/3) a ρ_d v Afρ / p (Jorda 1995; Lorin y Rousselot 2007). a en m, ρ_d en
 * kg/m³, v en m/s, p albedo geométrico. */
double pm_dust_production(double afrho_cm, double a_m, double rho_kgm3, double v_ms, double p);
/* Velocidad típica del polvo fino: 465 r^−0.5 m/s (r en UA). */
double pm_dust_velocity(double r_au);

/* Perfil azimutal en el anillo r1–r2: mediana de cada sector (nb sectores, ángulo en
 * el plano de la imagen, 0 = +x, creciendo hacia +y) menos la mediana del anillo. */
int    pm_azimuthal_profile(const PmImage *img, int c, double cx, double cy, double r1, double r2, int nb, double *ang, double *v);
/* Máximo de un perfil circular (refinado con una parábola): índice fraccionario. */
double pm_circular_peak(const double *v, int nb);

/* Estallidos: puntos más brillantes que la mediana de los window días anteriores
 * en más de max(dmin, nsig·σ), con σ de la dispersión robusta de esos puntos;
 * dos o más seguidos forman un evento. */
typedef struct {
    double t_before;          /* último punto normal antes del estallido */
    double t_onset;           /* primer punto del estallido */
    double t_peak, dm_peak;   /* el más brillante respecto de la base (mag, positivo) */
    double sig;               /* significancia del pico (σ) */
    int    npts;
} PmOutburst;
int    pm_find_outbursts(const double *t, const double *m, const double *e, int n, double window, double dmin, double nsig,
                         PmOutburst *out, int maxo, double *base);

#endif
