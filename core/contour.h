/* Photometria — isofotas: curvas de nivel por cuadrados marchantes.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_CONTOUR_H
#define PM_CONTOUR_H

#include "image.h"

typedef struct PmContours {
    float *xy;            /* segmentos: x0, y0, x1, y1 (memoria: centro del píxel en +0.5) */
    unsigned char *lev;   /* nivel de cada segmento */
    int    n, cap;
} PmContours;

/* Niveles por encima del fondo: de bg + kmin·σ hasta el máximo, en escala
 * logarítmica (log = 1, como las isofotas en magnitudes) o lineal. */
int  pm_contour_levels(double bg, double sigma, double peak, double kmin, int n, int log, double *out);

/* Curvas del canal c en el rectángulo [x0,x1) × [y0,y1) para cada nivel. */
int  pm_contours(const PmImage *img, int c, int x0, int y0, int x1, int y1, const double *lev, int nlev, PmContours *out);

/* Lo mismo sobre una grilla cualquiera (z[j*w + i]); coordenadas en celdas + 0.5 + (ox, oy). */
int  pm_contours_grid(const float *z, int w, int h, double ox, double oy, const double *lev, int nlev, PmContours *out);
void pm_contours_free(PmContours *c);

/* Imagen de bandas de isofotas: cada píxel vale el nivel más alto que supera (o el fondo). */
PmImage *pm_isophote_bands(const PmImage *src, const double *lev, int nlev);

#endif
