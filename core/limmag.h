/* Photometria — análisis de magnitud límite.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Se detectan todas las fuentes del campo sobre la imagen filtrada con una
 * gaussiana del tamaño de la PSF (filtro adaptado), se mide cada una con
 * apertura sobre la imagen original y se arma la distribución de
 * magnitudes. La magnitud límite se estima de tres maneras:
 *
 *  1. Completitud: log₁₀ N(m) es casi recto en la parte brillante (cuentas
 *     de estrellas); se ajusta esa recta y se extrapola. Donde las cuentas
 *     observadas caen al 50 % del modelo está el límite de completitud al
 *     50 %. También se da el «codo» (máximo de la distribución diferencial).
 *  2. SNR: la magnitud a la que la SNR mediana de las estrellas medidas
 *     llega a k (5 por defecto).
 *  3. Ecuación CCD: con el fondo y su ruido medidos, la magnitud que daría
 *     SNR = k en esa apertura.
 *
 * Las magnitudes son instrumentales salvo que se calibren con una o varias
 * estrellas del campo de magnitud conocida (punto cero medido con la misma
 * apertura, así no hace falta corrección de apertura), o con el punto cero
 * de la mirilla trasladado a esta apertura con las estrellas brillantes. */
#ifndef PM_LIMMAG_H
#define PM_LIMMAG_H

#include "image.h"

enum { PM_LIM_OK = 0, PM_LIM_SAT, PM_LIM_LOWSNR };
enum { PM_ZP_NOMINAL = 0, PM_ZP_STARS, PM_ZP_REF };

typedef struct {
    double x, y;            /* píxeles en memoria */
    double flux, snr, m0;   /* m0 = −2.5·log10(F/t), instrumental */
    double mag;             /* m0 + ZP */
    double peak, sky, sky_sigma;
    double det;             /* altura en la imagen filtrada / umbral (≥ 1) */
    int    n_sky, status;
} PmLimStar;

typedef struct { double x, y, mag; } PmLimCal;      /* estrella de calibración (memoria) */

typedef struct {
    double x, y, cat, m0, resid, snr;
    int    matched, counted, used, rejected;   /* emparejada, contada en la distribución, usada para el ZP, descartada */
} PmLimCalRes;

typedef struct {
    double fwhm;            /* px; <= 0: se mide */
    double k_ap;            /* apertura = k_ap·FWHM (1.5) */
    double r_ap;            /* > 0: apertura fija en px */
    double nsigma;          /* umbral de detección en σ de la imagen filtrada (4) */
    double snr_min;         /* fuentes con menos SNR no se cuentan (3) */
    double snr_lim;         /* SNR que define la magnitud límite (5) */
    double bin;             /* ancho de los intervalos (0.25 mag) */
    double saturation;      /* ADU; <= 0: sin control */
    double gain, rdnoise;   /* e⁻/ADU (<= 0: desconocida), e⁻ */
    double scale;           /* ″/px para el brillo del cielo; <= 0: no */
    double slope_fixed;     /* pendiente de log N si no se puede ajustar (0.35) */
    const PmLimCal *cal;    /* estrellas de calibración */
    int    ncal;
    double zp_ref, r_ref;   /* ZP medido con otra apertura (la de la mirilla); NaN si no hay */
    int    no_second_pass;  /* 1: sin la búsqueda en el residuo */
} PmLimParams;

#define PM_LIM_MAXCAL 512

typedef struct {
    int        n, n_ok, n_sat, n_low, n_second;   /* n_second: halladas en el residuo */
    PmLimStar *s;
    double     fwhm, r_ap, r_in, r_out, exptime, saturation;
    /* Punto cero */
    int        zp_mode, ncal, ncal_used;
    double     zp_snr_cut;  /* SNR mínima de las estrellas usadas para el ZP */
    double     zp, zp_err;
    PmLimCalRes cal[PM_LIM_MAXCAL];
    double     dm_ref;      /* m0(r_ap) − m0(r_ref), mediana de estrellas brillantes */
    double     dm_big;      /* m0(r_ap) − m0(5 FWHM): pérdida de la apertura chica */
    /* Distribución (magnitudes calibradas) */
    int        nb;
    double     m_lo, bin;   /* el intervalo i va de m_lo + i·bin a m_lo + (i+1)·bin */
    int       *cnt;
    double    *cum, *model, *snr_med;
    double     slope, icept; /* log10 n = icept + slope·m (por intervalo) */
    int        slope_fixed, fit_lo, fit_hi;
    /* Límites */
    double     m_turn, m_50, m_snr_meas, m_snr_ccd, m_faint, m_bright_ok;
    double     sky, sky_sigma, mu_sky;
    double     snr_at_thr;  /* SNR mediana de las detecciones justo sobre el umbral */
    /* Con muchas estrellas de catálogo: completitud medida directamente. */
    double     m50_cat, m_cat_faint_det;
    int        cat_bins;
} PmLimResult;

void pm_limmag_defaults(PmLimParams *p);
int  pm_limmag_measure(const PmImage *img, int c, const PmLimParams *p, PmLimResult *r, char *msg, size_t len);
void pm_limmag_free(PmLimResult *r);

/* Vuelve a calcular la distribución y los límites con otro ZP o ancho de
 * intervalo, sin medir de nuevo. */
void pm_limmag_rebin(PmLimResult *r, const PmLimParams *p);

#endif
