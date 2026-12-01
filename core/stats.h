/* Photometria — estadística de imagen (respeta NaN).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_STATS_H
#define PM_STATS_H

#include <stddef.h>
#include "image.h"

typedef struct {
    size_t n;            /* píxeles válidos */
    double min, max, mean, sigma, median;
    double bg, bg_sigma; /* fondo y dispersión con sigma-clip (3σ) */
    int    sampled;      /* 1 si mediana y fondo salen de una muestra */
} PmStats;

/* Estadística del canal c en el rectángulo [x0,x1) × [y0,y1) (se recorta a
 * la imagen). Mínimo, máximo, media y σ son exactos; la mediana y el fondo
 * se calculan sobre una muestra de hasta 1 millón de píxeles. */
int pm_stats_region(const PmImage *img, int c, int x0, int y0, int x1, int y1, PmStats *st);
int pm_stats_image(const PmImage *img, int c, PmStats *st);

/* Percentil p (0-100) de una muestra del canal; NaN si no hay datos. */
double pm_percentile(const PmImage *img, int c, double p);

/* Varios percentiles con una sola muestra (p y out de largo n). */
void pm_percentiles(const PmImage *img, int c, const double *p, double *out, int n);

/* Mediana y σ con sigma-clip iterativo de un arreglo (se reordena). */
void pm_clipped_stats(float *v, size_t n, double kappa, int iters,
                      double *median, double *sigma, size_t *nused);

/* Mediana de un arreglo (lo reordena). NaN si n = 0. */
double pm_median_inplace(float *v, size_t n);

/* Histograma de n bins entre lo y hi (los valores fuera se descartan). */
void pm_histogram(const PmImage *img, int c, double lo, double hi, unsigned *bins, int n);

#endif
