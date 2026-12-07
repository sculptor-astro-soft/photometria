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

/* Niveles entre lo y hi (incluidos). Espaciado 0 lineal, 1 logarítmico
 * (más juntos cerca de lo, como la escala log de la vista), 2 raíz. */
int  pm_contour_levels_range(double lo, double hi, int n, int spacing, double *out);

/* Lista escrita a mano («100, 200, 400» o con espacios o punto y coma):
 * ordenada y sin repetidos. Devuelve cuántos leyó (hasta max). */
int  pm_contour_levels_parse(const char *s, double *out, int max);

/* Promedio en bloques de k×k del canal c dentro de [x0,x1) × [y0,y1) (NaN
 * se ignoran): para trazar isofotas de imágenes grandes. Devuelve la
 * grilla (free) y su tamaño; la celda (i, j) cubre x0 + i·k … */
float *pm_contour_bin(const PmImage *img, int c, int x0, int y0, int x1, int y1, int k, int *bw, int *bh);

/* Curvas del canal c en el rectángulo [x0,x1) × [y0,y1) para cada nivel. */
int  pm_contours(const PmImage *img, int c, int x0, int y0, int x1, int y1, const double *lev, int nlev, PmContours *out);

/* Lo mismo sobre una grilla cualquiera (z[j*w + i]); coordenadas en celdas + 0.5 + (ox, oy). */
int  pm_contours_grid(const float *z, int w, int h, double ox, double oy, const double *lev, int nlev, PmContours *out);
void pm_contours_free(PmContours *c);

/* Imagen de bandas de isofotas: cada píxel vale el nivel más alto que supera (o el fondo). */
PmImage *pm_isophote_bands(const PmImage *src, const double *lev, int nlev);

#endif
