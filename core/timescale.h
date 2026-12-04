/* Photometria — escalas de tiempo y BJD_TDB para tránsitos y eclipses.
 *
 * BJD_TDB = JD_UTC + (TT − UTC) + (TDB − TT) + r·n̂/c (Eastman, Siverd y Gaudi
 * 2010): r es la Tierra respecto del baricentro del Sistema Solar y n̂ la
 * dirección a la estrella (J2000). La Tierra sale de los elementos medios del
 * baricentro Tierra-Luna y el Sol se corre del baricentro por Júpiter,
 * Saturno, Urano y Neptuno (elementos de Standish, válidos 1800–2050). El
 * error queda en ~0.1 s; no incluye el término del observatorio (≤ 21 ms).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_TIMESCALE_H
#define PM_TIMESCALE_H

/* TT − UTC en segundos (segundos intercalares desde 1972 + 32.184). */
double pm_tt_minus_utc(double jd_utc);
/* TDB − TT en segundos (término principal, ±1.7 ms). */
double pm_tdb_minus_tt(double jd_tt);
/* Posición de la Tierra respecto del baricentro, UA, ecuatoriales J2000. */
void   pm_earth_barycentric(double jd_tdb, double r[3]);
/* BJD_TDB de un JD en UTC, para una estrella en α, δ (J2000, grados). NaN si falta algo. */
double pm_bjd_tdb(double jd_utc, double ra_deg, double dec_deg);
/* Ruido de centelleo relativo (σ del flujo) por la fórmula de Young (1967)
 * multiplicada por 1.5 (Osborn et al. 2015): diámetro en mm, exposición en s,
 * masa de aire y altura del sitio en m. 0 si falta el diámetro o la exposición. */
double pm_scintillation(double diam_mm, double exptime_s, double airmass, double height_m);
/* Factor β de ruido rojo (Winn et al. 2008): residuos agrupados de a N
 * puntos consecutivos, para los N cuyo tiempo de grupo cae entre tmin y tmax
 * (días); β_N = σ_N / (σ₁/√N · √(M/(M−1))). Devuelve la mediana de los β_N
 * (≥ 1 no se fuerza) o NaN si hay pocos puntos; sigma1 (o NULL): el rms sin agrupar. */
double pm_red_noise_beta(const double *t, const double *res, int n, double tmin, double tmax, double *sigma1);

#endif
