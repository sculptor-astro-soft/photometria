/* Photometria — filtros para cometas y estructura alrededor de un centro.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Larson & Sekanina (1984, AJ 89, 571): diferencia de la imagen con copias
 * giradas ±Δθ y corridas Δr alrededor del núcleo,
 *     B(r, θ) = 2·A(r, θ) − A(r − Δr, θ − Δθ) − A(r − Δr, θ + Δθ).
 * Con Δr = 0 es un gradiente rotacional puro (realza chorros y estructura
 * radial); con Δθ = 0, un gradiente radial (realza capas y arcos).
 * Normalización 1/ρ y división por el perfil azimutal: Samarasinha &
 * Larson (2014, Icarus 239, 168). */
#ifndef PM_COMET_H
#define PM_COMET_H

#include "image.h"

PmImage *pm_larson_sekanina(const PmImage *src, double cx, double cy, double dr, double dtheta_deg);
/* (A − fondo)·ρ: compensa la caída 1/ρ de una coma en estado estacionario. */
PmImage *pm_radial_rho(const PmImage *src, double cx, double cy, double bg);
/* (A − fondo) / perfil azimutal (mediana en anillos de 0.5 px). */
PmImage *pm_azimuthal_div(const PmImage *src, double cx, double cy, double bg);

/* Centro de brillo cerca de (x, y): máximo de la imagen suavizada en una caja y centroide. */
void pm_bright_center(const PmImage *img, int c, double *x, double *y, int box);

#endif
