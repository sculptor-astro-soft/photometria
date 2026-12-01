/* Photometria — detección de estrellas, alineado y combinación de imágenes.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 * Coordenadas como en phot.h: el píxel ix cubre [ix, ix+1). */
#ifndef PM_ALIGN_H
#define PM_ALIGN_H

#include <stddef.h>
#include "image.h"

typedef struct { double x, y, flux, peak; } PmStar;

/* Estrellas sobre fondo + nsigma·σ, ordenadas de la más brillante a la más
 * débil (hasta maxn). Descarta píxeles calientes aislados. */
int  pm_detect_stars(const PmImage *img, int c, double nsigma, PmStar *out, int maxn);

/* Transformación de la imagen al marco de referencia:
 *   x_ref = a·x + b·y + c,   y_ref = d·x + e·y + f */
typedef struct { double a, b, c, d, e, f; } PmXform;

void pm_xform_identity(PmXform *t);
void pm_xform_translation(PmXform *t, double dx, double dy);
void pm_xform_apply(const PmXform *t, double x, double y, double *xr, double *yr);
int  pm_xform_invert(const PmXform *t, PmXform *inv);
void pm_xform_then_translate(PmXform *t, double dx, double dy);
double pm_xform_rotation_deg(const PmXform *t);
double pm_xform_scale(const PmXform *t);

/* Emparejado por triángulos (invariante ante rotación, escala y
 * traslación) y ajuste de semejanza por mínimos cuadrados con rechazo.
 * Devuelve 0 si encontró la transformación. */
int  pm_match_stars(const PmStar *ref, int nr, const PmStar *img, int ni,
                    PmXform *t, int *nmatch, double *rms);

/* Centro de brillo sobre el fondo (planetas, Luna). */
int  pm_bright_centroid(const PmImage *img, int c, double *x, double *y);

/* Remuestrea src en el marco de referencia (tamaño w×h). t va de src a la
 * referencia. Lo que cae fuera queda en NaN. */
PmImage *pm_resample(const PmImage *src, const PmXform *t, int w, int h, int bicubic);

typedef enum { PM_COMB_MEAN = 0, PM_COMB_MEDIAN, PM_COMB_SUM, PM_COMB_SIGMA, PM_COMB_COUNT } PmCombine;
const char *pm_combine_name(PmCombine m);

/* Combina n imágenes del mismo tamaño. Con PM_COMB_SIGMA rechaza los
 * valores a más de kappa·σ de la mediana (iterado). */
PmImage *pm_combine(PmImage *const *imgs, int n, PmCombine m, double kappa, char *msg, size_t len);

#endif
