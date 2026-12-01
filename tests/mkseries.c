/* Photometria — genera una serie sintética larga para probar la ventana de
 * serie y la fotometría diferencial: deriva y rotación lenta del campo,
 * nubes que pasan, seeing que empeora, una variable (P = 0.21 d, ±0.3 mag)
 * y un asteroide que cruza el campo (rotación P = 4.8 h, 2 máximos).
 * Uso: mkseries DIR [N]   (N = 120 por defecto)
 * GPL v3 o posterior. */
#include "../core/fits.h"
#include "../core/image.h"
#include "../core/header.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static uint64_t rng = 88172645463325252ULL;
static double urand(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (rng >> 11) * (1.0 / 9007199254740992.0); }
static double gauss(void) { double u = urand() + 1e-300, v = urand(); return sqrt(-2 * log(u)) * cos(2 * M_PI * v); }

static void star(PmImage *img, double x, double y, double flux, double sig)
{
    int R = (int)ceil(5 * sig);
    for (int j = (int)y - R; j <= (int)y + R; j++)
        for (int i = (int)x - R; i <= (int)x + R; i++) {
            if (i < 0 || j < 0 || i >= img->w || j >= img->h) continue;
            /* integrado en el píxel (aprox. con 3×3 submuestras) */
            double s = 0;
            for (int b = 0; b < 3; b++)
                for (int a = 0; a < 3; a++) {
                    double dx = i + (a + 0.5) / 3 - x, dy = j + (b + 0.5) / 3 - y;
                    s += exp(-(dx * dx + dy * dy) / (2 * sig * sig));
                }
            img->data[(size_t)j * img->w + i] += (float)(flux * s / 9 / (2 * M_PI * sig * sig));
        }
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "uso: mkseries DIR [N]\n"); return 1; }
    int N = argc > 2 ? atoi(argv[2]) : 120, W = 800, H = 600;
    double xs[150], ys[150], fl[150];
    for (int k = 0; k < 150; k++) { xs[k] = 30 + (W - 60) * urand(); ys[k] = 30 + (H - 60) * urand(); fl[k] = 2000 * pow(10, 2 * urand()); }
    /* la variable es la estrella 0, en el centro */
    xs[0] = 400; ys[0] = 300; fl[0] = 40000;
    double jd0 = 2461375.5 + 1.0 / 24;   /* 2026-12-01 01:00 UT */
    for (int i = 0; i < N; i++) {
        double t = i * 120.0 / 86400;    /* un cuadro cada 2 min */
        double jd = jd0 + t;
        double rot = 0.004 * i * M_PI / 180, c = cos(rot), s = sin(rot);
        double dx = 0.35 * i + 3 * sin(i / 7.0), dy = -0.2 * i + 2 * cos(i / 5.0);
        double seeing = 1.2 + 0.5 * i / N + 0.15 * sin(i / 3.0);
        double cloud = 1 - 0.7 * exp(-pow((i - 0.6 * N) / 4.0, 2));
        double airm = 1.05 + 0.6 * pow((double)i / N, 2);
        double ext = pow(10, -0.4 * 0.25 * (airm - 1));
        PmImage *img = pm_image_new(W, H, 1);
        double sky = 800 + 300 * (double)i / N;
        for (size_t q = 0; q < (size_t)W * H; q++) img->data[q] = (float)sky;
        for (int k = 0; k < 150; k++) {
            double f = fl[k];
            if (k == 0) f *= pow(10, -0.4 * 0.3 * sin(2 * M_PI * t / 0.21));
            double x = 400 + c * (xs[k] - 400) - s * (ys[k] - 300) + dx;
            double y = 300 + s * (xs[k] - 400) + c * (ys[k] - 300) + dy;
            star(img, x, y, f * cloud * ext, seeing);
        }
        /* asteroide: se mueve 0.9 px por cuadro respecto de las estrellas */
        {
            double ax = 150 + 0.9 * i, ay = 450 - 0.5 * i;
            double x = 400 + c * (ax - 400) - s * (ay - 300) + dx, y = 300 + s * (ax - 400) + c * (ay - 300) + dy;
            double ph = 2 * M_PI * t / (4.8 / 24);
            double amp = 0.25 * cos(2 * ph) + 0.05 * cos(ph);
            star(img, x, y, 15000 * pow(10, -0.4 * amp) * cloud * ext, seeing);
        }
        for (size_t q = 0; q < (size_t)W * H; q++) {
            double v = img->data[q];
            v += sqrt(v / 1.5) * gauss() + 3 * gauss();
            img->data[q] = (float)(v < 0 ? 0 : v > 65000 ? 65000 : v);
        }
        long secs = lround((jd - 2461375.5) * 86400);
        char date[40], path[1024], msg[256];
        snprintf(date, sizeof date, "2026-12-01T%02ld:%02ld:%02ld", secs / 3600, secs / 60 % 60, secs % 60);
        pm_header_set_str(img->hdr, "DATE-OBS", date, "inicio de la exposición");
        pm_header_set_double(img->hdr, "EXPTIME", 60, "s");
        pm_header_set_double(img->hdr, "AIRMASS", airm, NULL);
        pm_header_set_str(img->hdr, "FILTER", "V", NULL);
        pm_header_set_str(img->hdr, "IMAGETYP", "Light Frame", NULL);
        pm_header_set_double(img->hdr, "GAIN", 1.5, "e-/ADU");
        snprintf(path, sizeof path, "%s/serie_%03d.fits", argv[1], i + 1);
        if (pm_fits_write(path, img, 16, msg, sizeof msg)) { fprintf(stderr, "%s: %s\n", path, msg); return 1; }
        pm_image_free(img);
    }
    printf("%d cuadros en %s\n", N, argv[1]);
    return 0;
}
