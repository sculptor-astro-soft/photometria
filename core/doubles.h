/* Photometria — estrellas dobles: interferometría speckle (Labeyrie 1970) con
 * el espectro de potencia promedio y la autocorrelación, deconvolución con una
 * estrella de referencia, imagen por desplazar y sumar para el cuadrante,
 * separación, ángulo y Δm con su error, y calibración de escala y orientación
 * por la deriva de una estrella con el motor apagado.
 * C puro, sin GTK. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_DOUBLES_H
#define PM_DOUBLES_H

#include <stddef.h>

#define PM_SPK_SUB 5           /* subconjuntos de cuadros para el error */

typedef struct {
    int     n;                 /* lado del recorte (potencia de 2) */
    double *ps;                /* espectro de potencia sumado (n·n, frecuencia 0 en el centro) */
    double *sub[PM_SPK_SUB];   /* el mismo, por subconjunto */
    int     nsub[PM_SPK_SUB];
    double *saa;               /* desplazar y sumar: cuadros centrados en su píxel más brillante */
    double *lucky;             /* lo mismo, solo los mejores cuadros (ver pm_speckle_lucky) */
    int     nlucky;
    int     nframes;
} PmSpeckle;

int  pm_speckle_init(PmSpeckle *s, int n);
void pm_speckle_free(PmSpeckle *s);
/* Agrega un cuadro (un plano float w·h): recorte n×n centrado en el brillo cerca de
 * (*cx, *cy), que se actualiza para seguir la estrella; fondo restado y borde suavizado. */
int  pm_speckle_add(PmSpeckle *s, const float *img, int w, int h, double *cx, double *cy);
/* Nitidez de un recorte: pico / flujo (para elegir los cuadros de la imagen afortunada). */
double pm_frame_sharpness(const float *img, int w, int h, double cx, double cy, int n);
/* Suma un cuadro a la imagen afortunada (centrado en su píxel más brillante). */
void pm_speckle_lucky(PmSpeckle *s, const float *img, int w, int h, double cx, double cy);

typedef struct {
    double fc;                 /* frecuencia de corte en píxeles de la FFT (n · escala_rad · D/λ); ≤ 0: n/2 */
    double rmin;               /* separación mínima buscada (px) */
    double eps;                /* regularización de la división por la referencia (fracción del máximo, 1e-3) */
} PmSpkParams;

typedef struct {
    int    ok;
    double rho, ang;           /* separación (px) y ángulo en la imagen (°, desde +x hacia +y) */
    double rho_err, ang_err;   /* de los subconjuntos */
    double snr;                /* pico secundario / rms de la autocorrelación fuera del centro */
    double q, dm;              /* cociente de flujos (≤ 1) y Δm; NaN si no se pudo */
    int    dm_from_ref;        /* Δm de las franjas con referencia (1), de las franjas sin referencia (2) o de la imagen afortunada (0) */
    double quad;               /* (F+ − F−)/(F+ + F−) en la imagen afortunada: > 0 confirma el lado */
    double *acf;               /* autocorrelación procesada (n·n, centro en n/2) */
} PmSpkResult;

void pm_spk_defaults(PmSpkParams *p);
/* ref puede ser NULL (sin referencia: se resta el halo radial de la autocorrelación). */
int  pm_speckle_solve(const PmSpeckle *obj, const PmSpeckle *ref, const PmSpkParams *p, PmSpkResult *r, char *msg, size_t len);
void pm_spk_result_free(PmSpkResult *r);

/* Medición directa en una imagen (pares abiertos): centroides de las dos estrellas más
 * brillantes del recorte. */
int  pm_double_direct(const double *img, int n, double rmin, double *rho, double *ang, double *dm);

/* Calibración por deriva: posiciones (x, y) contra el tiempo (s) de una estrella que
 * cruza con el motor apagado. Escala ″/px = 15.0411 cos δ / v, y el ángulo en la imagen
 * hacia el que se mueve (oeste). */
int  pm_drift_fit(const double *t, const double *x, const double *y, int n, double dec_deg,
                  double *scale, double *ang_west, double *rms);
/* Ángulo de posición (°, N hacia E) de un ángulo de la imagen, con la dirección oeste y
 * la paridad (espejada: con una diagonal o un número impar de espejos). */
double pm_pa_from_image(double ang_img, double ang_west, int mirrored);

/* Año besseliano de un día juliano. */
double pm_besselian_year(double jd);

#endif
