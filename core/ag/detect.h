/* Photometria — adaptador: la estructura Star de Astrographia (detect.h),
 * que es lo único que usa la reducción de placa. Coordenadas desde 0, con
 * el centro del primer píxel en (0, 0), como en Astrographia.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef AG_DETECT_H
#define AG_DETECT_H

#include "fits.h"

enum {
    STAR_SATURATED = 1,
    STAR_EDGE      = 2,
    STAR_NOFIT     = 4,
    STAR_ELONGATED = 8,
};

typedef struct {
    double x, y;
    double ex, ey;
    double fwhm;
    double fwhm_x, fwhm_y;
    double peak;
    double flux;
    double bg, bgsig;
    double snr;
    double rap;
    int    npix;
    int    flags;
} Star;

#endif
