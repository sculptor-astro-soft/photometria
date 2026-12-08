/* Photometria — galaxias: isofotas elípticas (Jedrzejewski 1987), perfil de
 * brillo superficial, curva de crecimiento, radio efectivo, Petrosian,
 * concentración, ajuste de Sérsic y de bulbo + disco, y modelo de la galaxia.
 * Coordenadas internas: el píxel ix ocupa [ix, ix+1). Ángulos de la elipse en
 * el plano de la imagen (desde +x hacia +y).
 * C puro, sin GTK. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_GALAXY_H
#define PM_GALAXY_H

#include "image.h"
#include <stddef.h>

typedef struct {
    double sma;               /* semieje mayor (px) */
    double x0, y0, eps, pa;   /* centro, elipticidad 1 − b/a, ángulo (°, imagen) */
    double intens, int_err;   /* brillo medio sobre la elipse (cielo restado) y su error */
    double grad;              /* dI/da */
    double a3, b3, a4, b4;    /* armónicos de orden 3 y 4, normalizados (a4 > 0: disco; < 0: caja) */
    double eps_err, pa_err;
    double flux;              /* flujo dentro de la elipse (cielo restado) */
    int    npix;              /* píxeles dentro */
    int    nsample, niter;
    int    fixed;             /* geometría fija (el ajuste ya no convergía) */
    int    ok;
} PmIsophote;

typedef struct {
    double x0, y0, eps, pa;   /* geometría inicial */
    double sma0, sma_min, sma_max, step;   /* step: factor geométrico (1.1) */
    double sky;               /* cielo por píxel a restar */
    double maxgerr;           /* error relativo del gradiente para fijar la geometría (0.5) */
    int    fix_center;
    double nclip;             /* recorte de puntos de la elipse en σ (3); 0: sin recorte */
} PmIsoParams;

void   pm_iso_defaults(PmIsoParams *p);
/* Ajusta isofotas desde sma0 hacia afuera y hacia adentro. Devuelve la cantidad
 * (ordenadas por sma) o −1. */
int    pm_isophotes(const PmImage *img, int c, const PmIsoParams *p, PmIsophote *out, int maxn, char *msg, size_t len);

/* Imagen modelo hecha con las isofotas (cielo 0), del tamaño de img. */
PmImage *pm_iso_model(const PmImage *img, const PmIsophote *iso, int n);

typedef struct {
    double total;             /* flujo total (curva de crecimiento hasta 2 r_P, o el último) */
    double r_e, r20, r80;     /* radios (px, semieje mayor) con 50, 20 y 80 % del total */
    double r_pet;             /* radio de Petrosian (η = 0.2) */
    double conc;              /* C = 5 log(r80/r20) */
    double eps_e;             /* elipticidad en r_e */
} PmGalPhot;

void   pm_gal_photometry(const PmIsophote *iso, int n, PmGalPhot *g);

/* Sérsic: I(r) = Ie exp(−b_n ((r/re)^(1/n) − 1)); b_n de Ciotti y Bertin (1999). */
double pm_sersic_b(double n);
double pm_sersic_eval(double r, double Ie, double re, double n);
/* Luminosidad total de un Sérsic con cociente de ejes q. */
double pm_sersic_total(double Ie, double re, double n, double q);

typedef struct {
    int    bd;                /* 0: Sérsic solo; 1: bulbo de Sérsic + disco exponencial */
    double Ie, re, n;         /* Sérsic (o bulbo) */
    double I0, h;             /* disco */
    double eIe, ere, en, eI0, eh;
    double bt;                /* fracción del bulbo B/T */
    double rms;               /* rms en mag */
    int    fixn;              /* n fijo (4 = de Vaucouleurs) */
    int    ok;
} PmSersicFit;

/* Ajuste en magnitudes (−2.5 log I) entre rmin y rmax, sobre las isofotas. */
int    pm_sersic_fit(const PmIsophote *iso, int n, double rmin, double rmax, int bd, double nfix, PmSersicFit *f, char *msg, size_t len);
double pm_sersic_fit_eval(const PmSersicFit *f, double r);

#endif
