/* Photometria — pruebas del núcleo con imágenes sintéticas.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * make test   (o make asan para correrlas con AddressSanitizer)
 */
#include "../core/align.h"
#include "../core/bmp.h"
#include "../core/calib.h"
#include "../core/seeing.h"
#include "../core/growth.h"
#include "../core/series.h"
#include "../core/diffphot.h"
#include "../core/period.h"
#include "../core/psfphot.h"
#include "../core/activity.h"
#include "../core/limmag.h"
#include "../core/stdcal.h"
#include "../core/airmass.h"
#include "../core/platesolve.h"
#include "../core/timescale.h"
#include "../core/cosmic.h"
#include "../core/pixmath.h"
#include "../core/adjust.h"
#include "../core/rgb.h"
#include "../core/camchar.h"
#include "../core/cmd.h"
#include "../core/phase.h"
#include "../core/minima.h"
#include "../core/cometphys.h"
#include "../core/galaxy.h"
#include "../core/doubles.h"
#include "../core/deconv.h"
#include "../core/contour.h"
#include "../core/comet.h"
#include "../core/deconv.h"
#include "../core/ag/wcs.h"
#include "../core/ag/hdrfix.h"
#include "../core/filter.h"
#include "../core/profile.h"
#include "../core/fits.h"
#include "../core/header.h"
#include "../core/load.h"
#include "../core/phot.h"
#include "../core/stats.h"
#include "../core/stretch.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; \
    printf("FALLA %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char tmpdir[256];

static const char *tmp(const char *name)
{
    static char p[512];
    snprintf(p, sizeof p, "%s/%s", tmpdir, name);
    return p;
}

/* Generador reproducible: xorshift + Box-Muller. */
static uint64_t rng = 88172645463325252ULL;
static double urand(void)
{
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
    return (double)(rng >> 11) / 9007199254740992.0;
}
static double gauss(void)
{
    double u = urand(), v = urand();
    if (u < 1e-300) u = 1e-300;
    return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}
static double poisson_approx(double lam)
{
    return lam + sqrt(lam > 0 ? lam : 0) * gauss();
}

static void test_cards(void)
{
    char card[81], key[9], val[80], com[80];
    int is_str;
    pm_card_make(card, "OBJECT", "M 42 l'Orion", 1, "objeto");
    CHECK(strlen(card) == 80, "tarjeta de 80 columnas");
    CHECK(pm_card_parse(card, key, val, sizeof val, com, sizeof com, &is_str) == 1, "tiene valor");
    CHECK(strcmp(key, "OBJECT") == 0 && is_str, "clave y cadena");
    CHECK(strcmp(val, "M 42 l'Orion") == 0, "comilla interna: [%s]", val);
    CHECK(strcmp(com, "objeto") == 0, "comentario: [%s]", com);

    PmHeader *h = pm_header_new();
    pm_header_set_double(h, "EXPTIME", 60, "segundos");
    pm_header_set_str(h, "FILTER", "V", NULL);
    pm_header_add_history(h, "prueba");
    pm_header_set_int(h, "XBINNING", 2, NULL);
    double d; long l; char s[72];
    CHECK(pm_header_get_double(h, "EXPTIME", &d) && d == 60, "EXPTIME");
    CHECK(pm_header_get_int(h, "XBINNING", &l) && l == 2, "XBINNING");
    CHECK(pm_header_get_str(h, "FILTER", s, sizeof s) && strcmp(s, "V") == 0, "FILTER");
    CHECK(pm_header_find(h, "XBINNING") < pm_header_find(h, "HISTORY"), "HISTORY queda al final");
    pm_header_set_double(h, "EXPTIME", 30, NULL);
    pm_card_parse(h->cards[pm_header_find(h, "EXPTIME")].card, key, val, sizeof val, com, sizeof com, NULL);
    CHECK(strcmp(com, "segundos") == 0, "conserva el comentario al reemplazar");
    CHECK(pm_key_valid("DATE-OBS") && !pm_key_valid("date") && !pm_key_valid("TOOLONGKEY"), "validación de claves");
    pm_header_free(h);
}

static void test_fits_roundtrip(void)
{
    PmImage *img = pm_image_new(37, 23, 1);
    for (int i = 0; i < 37 * 23; i++) img->data[i] = (float)(i * 3 % 4000) + 0.25f;
    img->data[5] = NAN;
    pm_header_set_str(img->hdr, "IMAGETYP", "Light Frame", NULL);
    pm_header_set_double(img->hdr, "EXPTIME", 12.5, "s");
    char msg[256];

    CHECK(pm_fits_write(tmp("a.fits"), img, -32, msg, sizeof msg) == PM_OK, "escribe -32: %s", msg);
    PmImage *r = NULL;
    CHECK(pm_fits_read(tmp("a.fits"), -1, &r, msg, sizeof msg) == PM_OK, "lee -32: %s", msg);
    if (r) {
        int same = r->w == 37 && r->h == 23 && r->nchan == 1;
        for (int i = 0; same && i < 37 * 23; i++)
            if (!(r->data[i] == img->data[i] || (isnan(r->data[i]) && isnan(img->data[i])))) same = 0;
        CHECK(same, "datos idénticos en -32");
        CHECK(strcmp(pm_image_kind(r), "Light") == 0, "tipo Light");
        double e;
        CHECK(pm_header_get_double(r->hdr, "EXPTIME", &e) && e == 12.5, "EXPTIME conservado");
        CHECK(pm_header_find(r->hdr, "BITPIX") < 0, "las tarjetas estructurales no quedan en la cabecera");
        pm_image_free(r);
    }

    CHECK(pm_fits_write(tmp("b.fits"), img, 16, msg, sizeof msg) == PM_OK, "escribe 16");
    CHECK(pm_fits_read(tmp("b.fits"), -1, &r, msg, sizeof msg) == PM_OK, "lee 16");
    if (r) {
        CHECK(r->src_bitpix == 16, "BITPIX 16");
        CHECK(fabsf(r->data[100] - roundf(img->data[100])) < 1e-3, "16 bits sin signo con BZERO: %g", r->data[100]);
        pm_image_free(r);
    }

    /* Color. */
    PmImage *c = pm_image_new(8, 6, 3);
    for (int i = 0; i < 8 * 6 * 3; i++) c->data[i] = (float)i;
    CHECK(pm_fits_write(tmp("c.fits"), c, -32, msg, sizeof msg) == PM_OK, "escribe RGB");
    CHECK(pm_fits_read(tmp("c.fits"), -1, &r, msg, sizeof msg) == PM_OK && r && r->nchan == 3 &&
          r->data[8 * 6 * 2 + 3] == c->data[8 * 6 * 2 + 3], "lee RGB");
    pm_image_free(r);
    pm_image_free(c);

    /* Truncado: se lee lo que hay. */
    FILE *f = fopen(tmp("a.fits"), "rb");
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fclose(f);
    CHECK(truncate(tmp("a.fits"), sz - 2880 + 100) == 0, "truncar");
    CHECK(pm_fits_read(tmp("a.fits"), -1, &r, msg, sizeof msg) == PM_OK && strstr(msg, "truncado"),
          "archivo truncado se lee con aviso: %s", msg);
    if (r) { CHECK(isnan(r->data[37 * 23 - 1]), "lo que falta queda en NaN"); pm_image_free(r); }

    /* Basura. */
    f = fopen(tmp("basura.fits"), "wb");
    for (int i = 0; i < 9000; i++) fputc((i * 7919) & 0xff, f);
    fclose(f);
    CHECK(pm_load(tmp("basura.fits"), &r, msg, sizeof msg) != PM_OK && r == NULL, "basura rechazada: %s", msg);
    f = fopen(tmp("mal.fits"), "wb");
    fprintf(f, "%-80s%-80s%-80s%-80s", "SIMPLE  =                    T", "BITPIX  =                   16",
            "NAXIS   =                    2", "NAXIS1  =           2000000000");
    fclose(f);
    CHECK(pm_load(tmp("mal.fits"), &r, msg, sizeof msg) != PM_OK, "cabecera sin END ni NAXIS2: %s", msg);
    pm_image_free(img);
}

static void make_star_field(PmImage *img, double sky, double gain, double rn,
                            double cx, double cy, double flux, double sigma)
{
    for (int y = 0; y < img->h; y++)
        for (int x = 0; x < img->w; x++) {
            /* Integral exacta de la gaussiana en el píxel. */
            double ax = 0.5 * (erf((x + 1 - cx) / (sigma * M_SQRT2)) - erf((x - cx) / (sigma * M_SQRT2)));
            double ay = 0.5 * (erf((y + 1 - cy) / (sigma * M_SQRT2)) - erf((y - cy) / (sigma * M_SQRT2)));
            double v = sky + flux * ax * ay;                   /* ADU */
            double e = poisson_approx(v * gain) + rn * gauss(); /* e⁻ */
            img->data[(size_t)y * img->w + x] = (float)(e / gain);
        }
}

static void test_photometry(void)
{
    const double sky = 800, gain = 1.5, rn = 9, flux = 200000, sigma = 1.6;
    const double cx = 50.37, cy = 47.81;
    PmImage *img = pm_image_new(100, 100, 1);
    make_star_field(img, sky, gain, rn, cx, cy, flux, sigma);
    pm_header_set_double(img->hdr, "EGAIN", gain, NULL);
    pm_header_set_double(img->hdr, "RDNOISE", rn, NULL);
    pm_header_set_double(img->hdr, "EXPTIME", 30, NULL);

    PmPhotParams p;
    pm_phot_defaults(&p);
    pm_phot_from_header(&p, img->hdr);
    p.r_ap = 7; p.r_in = 12; p.r_out = 20;
    CHECK(p.gain == gain && p.exptime == 30, "parámetros desde la cabecera");

    PmPhotResult r;
    pm_phot_measure(img, 0, 49.0, 49.5, &p, &r);
    CHECK(r.ok && r.centroid_ok, "medición hecha");
    CHECK(fabs(r.x - cx) < 0.05 && fabs(r.y - cy) < 0.05, "centroide %.3f %.3f (real %.3f %.3f)", r.x, r.y, cx, cy);
    CHECK(fabs(r.sky - sky) < 2, "fondo %.2f (real %.0f)", r.sky, sky);
    double enclosed = 1 - exp(-p.r_ap * p.r_ap / (2 * sigma * sigma));
    CHECK(fabs(r.flux / (flux * enclosed) - 1) < 0.01, "flujo %.0f (esperado %.0f)", r.flux, flux * enclosed);
    double fwhm = 2.35482 * sigma;
    CHECK(fabs(r.fwhm / fwhm - 1) < 0.12, "FWHM %.2f (real %.2f)", r.fwhm, fwhm);
    double area = M_PI * p.r_ap * p.r_ap;
    double snr_th = gain * flux * enclosed /
        sqrt(gain * flux * enclosed + area * (1 + area / r.n_sky) * (gain * sky + rn * rn));
    CHECK(fabs(r.snr / snr_th - 1) < 0.02, "SNR %.1f (teórico %.1f)", r.snr, snr_th);
    CHECK(fabs(r.area - area) < 0.05, "área con fracciones %.3f (π r² = %.3f)", r.area, area);
    double m_th = -2.5 * log10(flux * enclosed / 30) + 25;
    CHECK(fabs(r.mag - m_th) < 0.01, "magnitud %.4f (esperada %.4f)", r.mag, m_th);

    /* Fracción exacta: la suma sobre una grilla debe dar π r². */
    double s = 0;
    for (int y = 0; y < 40; y++) for (int x = 0; x < 40; x++) s += pm_pixel_circle_fraction(x, y, 20.3, 19.7, 9.4);
    CHECK(fabs(s - M_PI * 9.4 * 9.4) < 0.05, "suma de fracciones %.4f", s);

    /* Cerca del borde no debe romperse. */
    pm_phot_measure(img, 0, 1.0, 1.0, &p, &r);
    pm_phot_measure(img, 0, -50, 300, &p, &r);
    CHECK(!r.ok, "fuera de la imagen no mide");

    /* Estadística. */
    PmStats st;
    pm_stats_region(img, 0, 0, 0, 30, 30, &st);
    CHECK(fabs(st.bg - sky) < 2 && fabs(st.bg_sigma - sqrt(sky * gain + rn * rn) / gain) < 1,
          "fondo y σ de una región: %.1f ± %.2f", st.bg, st.bg_sigma);
    double b, w;
    CHECK(pm_preset_range(img, PM_PRESET_AUTO, &b, &w) == 0 && b < sky && w > sky, "preset Auto %.0f..%.0f", b, w);
    pm_image_free(img);
}

static void write_bmp24(const char *path, int w, int h)
{
    int stride = (w * 3 + 3) & ~3;
    FILE *f = fopen(path, "wb");
    unsigned char hd[54] = { 'B', 'M' };
    int size = 54 + stride * h;
    hd[2] = size; hd[3] = size >> 8; hd[4] = size >> 16;
    hd[10] = 54; hd[14] = 40;
    hd[18] = w; hd[19] = w >> 8; hd[22] = h; hd[23] = h >> 8;
    hd[26] = 1; hd[28] = 24;
    fwrite(hd, 1, 54, f);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) { fputc(10, f); fputc(20 + y, f); fputc(x, f); }  /* B G R */
        for (int k = w * 3; k < stride; k++) fputc(0, f);
    }
    fclose(f);
}

static void test_bmp(void)
{
    char msg[256];
    PmImage *r;
    write_bmp24(tmp("x.bmp"), 5, 3);
    CHECK(pm_load(tmp("x.bmp"), &r, msg, sizeof msg) == PM_OK, "lee BMP: %s", msg);
    if (r) {
        CHECK(r->nchan == 3 && r->w == 5 && r->h == 3, "BMP RGB 5×3");
        CHECK(pm_image_get(r, 0, 4, 0) == 4 && pm_image_get(r, 1, 0, 2) == 22 && pm_image_get(r, 2, 1, 1) == 10,
              "canales y orientación del BMP");
        pm_image_free(r);
    }
    /* BMP truncado. */
    FILE *f = fopen(tmp("x.bmp"), "r+b");
    CHECK(f && ftruncate(fileno(f), 60) == 0, "truncar BMP");
    fclose(f);
    CHECK(pm_load(tmp("x.bmp"), &r, msg, sizeof msg) != PM_OK, "BMP truncado rechazado: %s", msg);
}

static void test_misc(void)
{
    float v[] = { 5, 1, 4, 2, 3, NAN };
    CHECK(pm_median_inplace(v, 5) == 3, "mediana impar");
    float u[] = { 4, 1, 3, 2 };
    CHECK(pm_median_inplace(u, 4) == 2.5, "mediana par");
    float big[1001];
    for (int i = 0; i < 1001; i++) big[i] = (float)((i * 389) % 1001);
    CHECK(pm_median_inplace(big, 1001) == 500, "mediana grande");

    PmHeader *h = pm_header_new();
    pm_header_set_str(h, "DATE-OBS", "2000-01-01T12:00:00", NULL);
    pm_header_set_double(h, "EXPTIME", 120, NULL);
    double jd = pm_header_jd_mid(h, 0);
    CHECK(fabs(jd - (2451545.0 + 60.0 / 86400)) < 1e-7, "JD a mitad de exposición %.6f", jd);
    pm_header_free(h);
}

static void add_gauss_star(PmImage *img, double cx, double cy, double flux, double sigma)
{
    int r = (int)(6 * sigma) + 2;
    for (int y = (int)cy - r; y <= (int)cy + r; y++)
        for (int x = (int)cx - r; x <= (int)cx + r; x++) {
            if (x < 0 || y < 0 || x >= img->w || y >= img->h) continue;
            double ax = 0.5 * (erf((x + 1 - cx) / (sigma * M_SQRT2)) - erf((x - cx) / (sigma * M_SQRT2)));
            double ay = 0.5 * (erf((y + 1 - cy) / (sigma * M_SQRT2)) - erf((y - cy) / (sigma * M_SQRT2)));
            img->data[(size_t)y * img->w + x] += (float)(flux * ax * ay);
        }
}

static void test_filters(void)
{
    char msg[200];
    PmImage *img = pm_image_new(61, 61, 1);
    for (int i = 0; i < 61 * 61; i++) img->data[i] = 100;
    img->data[30 * 61 + 30] = 1100;              /* delta */
    PmFilterParams p;
    pm_filter_defaults(&p, PM_F_GAUSS);
    p.sigma = 2;
    PmImage *g = pm_filter_apply(img, &p, msg, sizeof msg);
    CHECK(g != NULL, "gauss: %s", msg);
    if (g) {
        double s = 0;
        for (int i = 0; i < 61 * 61; i++) s += g->data[i] - 100;
        CHECK(fabs(s - 1000) < 1, "el gaussiano conserva el flujo: %.3f", s);
        double peak = g->data[30 * 61 + 30] - 100;
        CHECK(fabs(peak - 1000 / (2 * M_PI * 4)) < 1.5, "pico del gaussiano %.2f", peak);
        pm_image_free(g);
    }
    pm_filter_defaults(&p, PM_F_MEDIAN);
    p.size = 3;
    PmImage *m = pm_filter_apply(img, &p, msg, sizeof msg);
    CHECK(m && m->data[30 * 61 + 30] == 100, "la mediana borra un píxel caliente");
    pm_image_free(m);
    pm_filter_defaults(&p, PM_F_LAPLACE);
    PmImage *l = pm_filter_apply(img, &p, msg, sizeof msg);
    CHECK(l && l->data[5 * 61 + 5] == 0 && l->data[30 * 61 + 30] == -4000, "laplaciano");
    pm_image_free(l);
    double k[9] = { 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    pm_filter_defaults(&p, PM_F_KERNEL);
    p.kernel = k; p.kw = 3; p.kh = 3; p.normalize = 1;
    PmImage *kb = pm_filter_apply(img, &p, msg, sizeof msg);
    CHECK(kb && fabsf(kb->data[30 * 61 + 30] - (100 + 1000 / 9.0f)) < 1e-3, "kernel normalizado");
    pm_image_free(kb);
    pm_filter_defaults(&p, PM_F_MEDIAN);
    p.size = 2000;
    CHECK(pm_filter_apply(img, &p, msg, sizeof msg) == NULL, "tamaño inválido rechazado: %s", msg);
    pm_image_free(img);
}

static void test_psf_fit(void)
{
    /* Estrella de Moffat con α = 2.4, β = 3.2 y ruido. */
    PmImage *img = pm_image_new(64, 64, 1);
    double alpha = 2.4, beta = 3.2, cx = 32.3, cy = 31.6;
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            double r = hypot(x + 0.5 - cx, y + 0.5 - cy);
            img->data[y * 64 + x] = (float)(500 + 20000 * pow(1 + (r / alpha) * (r / alpha), -beta) + 8 * gauss());
        }
    double r[4000], v[4000];
    int n = pm_radial_profile(img, 0, cx, cy, 15, r, v, 4000);
    PmPsfFit f, g;
    pm_fit_moffat(r, v, n, NAN, NAN, &f);
    double fw = 2 * alpha * sqrt(pow(2, 1 / beta) - 1);
    CHECK(f.ok && fabs(f.fwhm / fw - 1) < 0.02, "FWHM de Moffat %.3f (real %.3f)", f.fwhm, fw);
    CHECK(fabs(f.beta - beta) < 0.3 && fabs(f.sky - 500) < 5, "β %.2f y fondo %.1f", f.beta, f.sky);
    pm_fit_gauss(r, v, n, NAN, NAN, &g);
    CHECK(g.ok && g.rms > f.rms, "Moffat ajusta mejor que gauss a una Moffat (%.2f < %.2f)", f.rms, g.rms);

    double d[200], val[200];
    int m = pm_line_profile(img, 0, 2, 31.6, 62, 31.6, 3, d, val, 200);
    int imax = 0;
    for (int i = 1; i < m; i++) if (val[i] > val[imax]) imax = i;
    CHECK(m == 61 && fabs(d[imax] + 2 - cx) <= 1, "corte: %d muestras, máximo en %.1f", m, d[imax] + 2);
    pm_image_free(img);
}

static void test_align(void)
{
    /* Un campo y el mismo campo rotado 1.7° y desplazado. */
    const int W = 500, H = 400;
    PmImage *a = pm_image_new(W, H, 1), *b = pm_image_new(W, H, 1);
    for (int i = 0; i < W * H; i++) { a->data[i] = 300 + 5 * gauss(); b->data[i] = 300 + 5 * gauss(); }
    double th = 1.7 * M_PI / 180, dx = 12.4, dy = -7.3;
    PmXform truth = { cos(th), -sin(th), dx, sin(th), cos(th), dy };   /* b → a */
    PmXform inv;
    pm_xform_invert(&truth, &inv);
    uint64_t keep = rng;
    for (int k = 0; k < 60; k++) {
        double x = 20 + (W - 40) * urand(), y = 20 + (H - 40) * urand(), f = 2000 * pow(10, 1.5 * urand());
        add_gauss_star(a, x, y, f, 1.5);
        double xb, yb;
        pm_xform_apply(&inv, x, y, &xb, &yb);
        add_gauss_star(b, xb, yb, f, 1.5);
    }
    rng = keep;
    PmStar sa[40], sb[40];
    int na = pm_detect_stars(a, 0, 5, sa, 40), nb = pm_detect_stars(b, 0, 5, sb, 40);
    CHECK(na >= 25 && nb >= 25, "detección: %d y %d estrellas", na, nb);
    PmXform t;
    int nm;
    double rms;
    CHECK(pm_match_stars(sa, na, sb, nb, &t, &nm, &rms) == 0, "emparejado por triángulos");
    CHECK(nm >= 10 && rms < 0.1, "%d pares, rms %.3f px", nm, rms);
    CHECK(fabs(pm_xform_rotation_deg(&t) - 1.7) < 0.02, "rotación %.3f°", pm_xform_rotation_deg(&t));
    double X, Y, Xt, Yt;
    pm_xform_apply(&t, 250, 200, &X, &Y);
    pm_xform_apply(&truth, 250, 200, &Xt, &Yt);
    CHECK(hypot(X - Xt, Y - Yt) < 0.05, "transformación: error %.3f px en el centro", hypot(X - Xt, Y - Yt));

    PmImage *r = pm_resample(b, &t, W, H, 1);
    CHECK(r != NULL, "remuestreo");
    if (r) {
        PmImage *set[3] = { a, r, a };
        char msg[200];
        PmImage *c = pm_combine(set, 3, PM_COMB_MEDIAN, 3, msg, sizeof msg);
        CHECK(c != NULL, "combinar: %s", msg);
        if (c) {
            PmStar sc[5];
            int nc = pm_detect_stars(c, 0, 5, sc, 5);
            CHECK(nc == 5 && hypot(sc[0].x - sa[0].x, sc[0].y - sa[0].y) < 0.1,
                  "la combinada conserva las posiciones (%.3f px)", nc ? hypot(sc[0].x - sa[0].x, sc[0].y - sa[0].y) : -1);
            pm_image_free(c);
        }
        pm_image_free(r);
    }
    PmImage *small = pm_image_new(10, 10, 1);
    char msg[200];
    PmImage *set2[2] = { a, small };
    CHECK(pm_combine(set2, 2, PM_COMB_MEAN, 3, msg, sizeof msg) == NULL, "tamaños distintos rechazados");
    pm_image_free(small);

    /* Centro de brillo: un disco. */
    PmImage *p = pm_image_new(200, 150, 1);
    for (int y = 0; y < 150; y++) for (int x = 0; x < 200; x++)
        p->data[y * 200 + x] = (hypot(x + 0.5 - 87.3, y + 0.5 - 70.6) < 30) ? 200 : 5;
    double bx, by;
    CHECK(pm_bright_centroid(p, 0, &bx, &by) == 0 && fabs(bx - 87.3) < 0.1 && fabs(by - 70.6) < 0.1,
          "centro de brillo %.2f %.2f", bx, by);
    pm_image_free(p);
    pm_image_free(a);
    pm_image_free(b);
}

/* Calibración: cuadros sintéticos sin ruido con overscan, patrón de bias,
 * corriente oscura con píxeles calientes y viñeteo. */
#define CW 70
#define CH 40
static double c_level(int y, double drift) { return 1000 + 0.5 * y + drift; }
static double c_bpat(int x, int y) { return 5 * sin(x * 0.7) + 3 * cos(y * 0.3); }
static double c_dark(int x, int y) { return (x == 20 && y == 10) ? 50 : 2 + 0.01 * x; }
static double c_flat(int x, int y) { double r2 = ((x - 30.0) * (x - 30.0) + (y - 20.0) * (y - 20.0)) / 900.0; return 1 - 0.3 * r2; }
static double c_sig(int x, int y) { return 500 + ((x - 40) * (x - 40) + (y - 25) * (y - 25) < 9 ? 3000 : 0); }

static void c_write(const char *name, const char *type, double t, double drift, double flat_amp, double sig_on,
                    int overscan_cols)
{
    int w = 60 + overscan_cols;
    PmImage *img = pm_image_new(w, CH, 1);
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < w; x++) {
            double v = c_level(y, drift);
            if (x < 60) v += c_bpat(x, y) + c_dark(x, y) * t + (flat_amp + sig_on * c_sig(x, y)) * c_flat(x, y);
            img->data[y * w + x] = (float)v;
        }
    pm_header_set_str(img->hdr, "IMAGETYP", type, NULL);
    pm_header_set_double(img->hdr, "EXPTIME", t, NULL);
    pm_header_set_str(img->hdr, "FILTER", "V", NULL);
    if (overscan_cols) {
        char b[40];
        snprintf(b, sizeof b, "[61:%d,1:%d]", w, CH);
        pm_header_set_str(img->hdr, "BIASSEC", b, NULL);
        pm_header_set_str(img->hdr, "TRIMSEC", "[1:60,1:40]", NULL);
    }
    char msg[200];
    pm_fits_write(tmp(name), img, -32, msg, sizeof msg);
    pm_image_free(img);
}

static double c_check(const PmImage *o, double *worst)
{
    /* Esperado: S·mediana(f) (el flat se normaliza por su mediana). */
    float fv[60 * CH];
    for (int y = 0; y < CH; y++) for (int x = 0; x < 60; x++) fv[y * 60 + x] = (float)c_flat(x, y);
    double med = pm_median_inplace(fv, 60 * CH);
    double w = 0;
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < 60; x++) {
            double e = c_sig(x, y) * med, v = pm_image_get(o, 0, x, y);
            if (fabs(v - e) / e > w) w = fabs(v - e) / e;
        }
    *worst = w;
    return med;
}


/* Franjas (fringing): un patrón curvo aditivo, de amplitud distinta en cada
 * imagen, sobre un cielo de 1000 ADU, con estrellas corridas entre imágenes. */
static double fringe_model(int x, int y)
{
    double u = (x - 40) * 0.8 + 0.004 * (y - 150) * (y - 150) + 0.0015 * (x - 200) * (x - 200);
    return sin(2 * M_PI * u / 23.0) * (0.6 + 0.4 * cos(y / 60.0));
}

static void test_fringe(void)
{
    const int W = 400, H = 300, N = 12;
    uint64_t rng0 = rng;
    double amp[N];
    double sx0[25], sy0[25], sf[25];
    for (int k = 0; k < 25; k++) { sx0[k] = 30 + 340 * urand(); sy0[k] = 30 + 240 * urand(); sf[k] = 5e3 * pow(10, 2 * urand()); }
    PmCalSrc src[N];
    PmImage *im[N];
    for (int i = 0; i < N; i++) {
        amp[i] = 30 + 25 * sin(i);                        /* el OH cambia durante la noche: 5 a 55 ADU */
        PmImage *img = pm_image_new(W, H, 1);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) img->data[(size_t)y * W + x] = (float)(1000 + amp[i] * fringe_model(x, y) + 8 * gauss());
        double dx = 13.0 * (i % 4) - 20, dy = 11.0 * (i / 4) - 11;   /* dithering */
        for (int k = 0; k < 25; k++) add_gauss_star(img, sx0[k] + dx, sy0[k] + dy, sf[k], 1.5);
        pm_header_set_double(img->hdr, "EXPTIME", 60, NULL);
        pm_header_set_str(img->hdr, "FILTER", "I", NULL);
        im[i] = img;
        src[i].path = NULL;
        src[i].img = img;
    }
    PmCalibParams p;
    pm_calib_defaults(&p);
    PmMasters m;
    memset(&m, 0, sizeof m);
    char msg[2048];
    int r = pm_make_master(PM_MASTER_FRINGE, src, N, &p, &m, NULL, NULL, msg, sizeof msg);
    CHECK(r == 0 && m.fringe && m.fringe_used >= 8, "fringing: patrón armado con %d de %d imágenes (%s)", m.fringe_used, N, msg);
    CHECK(m.nfringe_pairs >= 50, "fringing: %d pares de control", m.nfringe_pairs);
    /* El patrón se parece al modelo (correlación) */
    double sab = 0, saa = 0, sbb = 0;
    for (int y = 10; y < H - 10; y++)
        for (int x = 10; x < W - 10; x++) {
            double a = m.fringe->data[(size_t)y * W + x], b = fringe_model(x, y);
            sab += a * b; saa += a * a; sbb += b * b;
        }
    double corr = sab / sqrt(saa * sbb);
    CHECK(corr > 0.95, "fringing: el patrón sigue al modelo (correlación %.3f)", corr);
    /* Calibrar: el cielo queda plano, y la estrella igual. */
    double worst = 0, before = 0;
    for (int i = 0; i < N; i += 3) {
        PmImage *out = NULL;
        r = pm_calibrate(im[i], &p, &m, &out, msg, sizeof msg);
        CHECK(r == 0 && out && pm_header_find(out->hdr, "FRINGCOR") >= 0, "fringing: imagen %d calibrada (%s)", i, msg);
        if (!out) continue;
        /* rms del cielo lejos de las estrellas, antes y después */
        double s0 = 0, s1 = 0;
        int k = 0;
        for (int y = 5; y < H - 5; y += 3)
            for (int x = 5; x < W - 5; x += 3) {
                double dx = 13.0 * (i % 4) - 20, dy = 11.0 * (i / 4) - 11;
                int near = 0;
                for (int q = 0; q < 25 && !near; q++) if (hypot(x - sx0[q] - dx, y - sy0[q] - dy) < 15) near = 1;
                if (near) continue;
                double v0 = im[i]->data[(size_t)y * W + x] - 1000, v1 = out->data[(size_t)y * W + x] - 1000;
                s0 += v0 * v0; s1 += v1 * v1; k++;
            }
        s0 = sqrt(s0 / k); s1 = sqrt(s1 / k);
        worst = fmax(worst, s1); before = fmax(before, s0);
        pm_image_free(out);
    }
    CHECK(worst < 10, "fringing: rms del cielo %.1f ADU después (ruido 8; antes hasta %.1f)", worst, before);
    /* Sin dithering: todas en el mismo lugar → se usan todas y se avisa. */
    PmImage *same[6];
    PmCalSrc s2[6];
    for (int i = 0; i < 6; i++) {
        same[i] = pm_image_copy(im[0]);
        for (size_t q = 0; q < (size_t)W * H; q++) same[i]->data[q] += (float)(8 * gauss());
        s2[i].path = NULL; s2[i].img = same[i];
    }
    PmMasters m2;
    memset(&m2, 0, sizeof m2);
    r = pm_make_master(PM_MASTER_FRINGE, s2, 6, &p, &m2, NULL, NULL, msg, sizeof msg);
    CHECK(r == 0 && m2.fringe_used == 6 && strstr(msg, "agujeros"), "fringing sin dithering: usa las 6 y avisa (%s)", msg);
    pm_masters_free(&m2);
    for (int i = 0; i < 6; i++) pm_image_free(same[i]);
    /* Guardado como «Master Fringe» y vuelto a preparar: mismos pares. */
    PmMasters m3;
    memset(&m3, 0, sizeof m3);
    m3.fringe = pm_image_copy(m.fringe);
    pm_fringe_prepare(&m3);
    CHECK(m3.nfringe_pairs == m.nfringe_pairs, "fringing: los pares se recalculan igual de un patrón cargado");
    pm_masters_free(&m3);
    pm_masters_free(&m);
    for (int i = 0; i < N; i++) pm_image_free(im[i]);
    rng = rng0;
}

/* Rayos cósmicos: estrellas de FWHM 2.8 px (bastante submuestreadas) y 40
 * rayos de 1 a 8 píxeles, sobre 500 ADU de cielo con ruido de Poisson. */
static void test_cosmic(void)
{
    const int W = 300, H = 300, NS = 40, NR = 40;
    uint64_t rng0 = rng;
    PmImage *img = pm_image_new(W, H, 1);
    for (size_t q = 0; q < (size_t)W * H; q++) img->data[q] = (float)(500 + sqrt(500 / 1.5) * gauss());
    double sx[NS], sy[NS], sf[NS];
    for (int k = 0; k < NS; k++) {
        sx[k] = 15 + 270 * urand(); sy[k] = 15 + 270 * urand(); sf[k] = 2e3 * pow(10, 2.3 * urand());
        add_gauss_star(img, sx[k], sy[k], sf[k], 1.2);
    }
    PmImage *clean0 = pm_image_copy(img);     /* sin rayos, para comparar */
    double rx[NR], ry[NR];
    for (int k = 0; k < NR; k++) {
        int x, y, ok;
        do {
            x = 5 + (int)(290 * urand()); y = 5 + (int)(290 * urand()); ok = 1;
            for (int s = 0; s < NS; s++) if (hypot(x - sx[s], y - sy[s]) < 6) ok = 0;
        } while (!ok);
        rx[k] = x; ry[k] = y;
        int len = 1 + k % 8;
        double amp = 150 + 3000 * urand();
        int dx = k % 3 == 0 ? 1 : 0, dy = k % 3 == 1 ? 1 : (k % 3 == 2 ? 1 : 0);
        for (int t = 0; t < len; t++) {
            int xx = x + t * dx, yy = y + t * dy;
            if (xx < W && yy < H) img->data[(size_t)yy * W + xx] += (float)(amp * (0.6 + 0.4 * urand()));
        }
    }
    pm_header_set_double(img->hdr, "EGAIN", 1.5, NULL);
    PmCrParams p;
    pm_cr_defaults(&p);
    p.gain = 1.5;
    p.rdnoise = 5;
    PmCr *cr;
    int n, *lab;
    char msg[256];
    CHECK(pm_cr_detect(img, &p, &cr, &n, &lab, msg, sizeof msg) == 0, "rayos: detección (%s)", msg);
    int found = 0, onstar = 0;
    for (int k = 0; k < NR; k++) {
        int hit = 0;
        for (int i = 0; i < n && !hit; i++) if (cr[i].x0 - 1 <= rx[k] && rx[k] <= cr[i].x1 + 1 && cr[i].y0 - 1 <= ry[k] && ry[k] <= cr[i].y1 + 1) hit = 1;
        found += hit;
    }
    for (int i = 0; i < n; i++)
        for (int s = 0; s < NS; s++) if (hypot(cr[i].x - sx[s], cr[i].y - sy[s]) < 3) { onstar++; break; }
    CHECK(found >= 36, "rayos: %d de %d encontrados", found, NR);
    CHECK(onstar <= 1, "rayos: %d detecciones sobre estrellas (de %d), %d en total", onstar, NS, n);
    CHECK(n > 0 && cr[0].snr >= cr[n - 1].snr && cr[0].npix >= 1, "rayos: ordenados por S/N");
    /* limpiar: donde había rayos queda el cielo, y las estrellas no cambian */
    int nc = pm_cr_clean(img, lab, cr, n);
    double worst = 0;
    for (int k = 0; k < NR; k++) {
        int len = 1 + k % 8, dx = k % 3 == 0 ? 1 : 0, dy = k % 3 ? 1 : 0;
        for (int t = 0; t < len; t++) {
            int xx = (int)rx[k] + t * dx, yy = (int)ry[k] + t * dy;
            if (xx >= W || yy >= H) continue;
            worst = fmax(worst, fabs(img->data[(size_t)yy * W + xx] - clean0->data[(size_t)yy * W + xx]));
        }
    }
    CHECK(nc == n && worst < 120, "rayos: limpieza de %d; diferencia máxima con la imagen sin rayos %.0f ADU (ruido 18)", nc, worst);
    double dstar = 0;
    for (int s = 0; s < NS; s++) {
        double a = 0, b = 0;
        for (int j = -4; j <= 4; j++) for (int i = -4; i <= 4; i++) {
            int xx = (int)sx[s] + i, yy = (int)sy[s] + j;
            a += img->data[(size_t)yy * W + xx]; b += clean0->data[(size_t)yy * W + xx];
        }
        dstar = fmax(dstar, fabs(a - b) / (b - 81 * 500));
    }
    CHECK(dstar < 0.01, "rayos: el flujo de las estrellas cambia %.4f como máximo", dstar);
    /* un rayo descartado no se limpia */
    free(cr); free(lab);
    pm_image_free(clean0);
    pm_image_free(img);
    rng = rng0;
}

static void test_pixmath(void)
{
    PmImage *a = pm_image_new(40, 30, 1), *b = pm_image_new(40, 30, 1), *c = pm_image_new(40, 30, 3);
    for (int i = 0; i < 40 * 30; i++) {
        a->data[i] = (float)(100 + i % 40);
        b->data[i] = (float)(10 + i / 40);
    }
    for (int i = 0; i < 40 * 30 * 3; i++) c->data[i] = (float)(i / (40 * 30) + 1);
    PmImage *im[26] = { 0 };
    im[0] = a; im[1] = b; im[2] = c;
    char err[200];
    PmImage *o = pm_pixmath("(A - B) * 2 + 1", im, err, sizeof err);
    CHECK(o && o->nchan == 1 && fabs(o->data[0] - ((100 - 10) * 2 + 1)) < 1e-4 && fabs(o->data[40 * 29 + 39] - ((139 - 39) * 2 + 1)) < 1e-4,
          "pixmath: aritmética básica (%s)", err);
    pm_image_free(o);
    o = pm_pixmath("2^3^2 - -1", im, err, sizeof err);
    CHECK(!o && strstr(err, "ninguna imagen"), "pixmath: sin imágenes da error");
    o = pm_pixmath("A*0 + 2^3^2 - -1 + x/w", im, err, sizeof err);
    CHECK(o && fabs(o->data[0] - (513 + 1.0 / 40)) < 1e-3, "pixmath: potencia asociativa a derecha, unario y x/w (%g)", o ? o->data[0] : -1);
    pm_image_free(o);
    o = pm_pixmath("norm(A)", im, err, sizeof err);
    CHECK(o && fabs(o->data[0]) < 1e-6 && fabs(o->data[39] - 1) < 1e-6, "pixmath: norm entre 0 y 1");
    pm_image_free(o);
    o = pm_pixmath("A / median(A) + iif(B > 20, 1, 0) + clip(B, 12, 15) + min(A, B) - max(A)", im, err, sizeof err);
    double want = 100 / 119.5 + 0 + 12 + 10 - 139;
    CHECK(o && fabs(o->data[0] - want) < 0.02, "pixmath: funciones y reducciones (%g, quería %g; %s)", o ? o->data[0] : -1, want, err);
    pm_image_free(o);
    o = pm_pixmath("A + C", im, err, sizeof err);
    CHECK(o && o->nchan == 3 && fabs(o->data[0] - 101) < 1e-4 && fabs(o->data[2 * 1200] - 103) < 1e-4, "pixmath: mono + color da color");
    pm_image_free(o);
    o = pm_pixmath("A / (B - B)", im, err, sizeof err);
    CHECK(o && isnan(o->data[5]), "pixmath: dividir por cero queda sin dato");
    pm_image_free(o);
    o = pm_pixmath("A + (B", im, err, sizeof err);
    CHECK(!o && strstr(err, "paréntesis"), "pixmath: error de sintaxis (%s)", err);
    o = pm_pixmath("A + D", im, err, sizeof err);
    CHECK(!o && strstr(err, "D"), "pixmath: letra sin imagen (%s)", err);
    o = pm_pixmath("foo(A)", im, err, sizeof err);
    CHECK(!o && strstr(err, "foo"), "pixmath: función desconocida");
    PmImage *d = pm_image_new(20, 30, 1);
    im[3] = d;
    o = pm_pixmath("A - D", im, err, sizeof err);
    CHECK(!o && strstr(err, "tamaño"), "pixmath: tamaños distintos");
    pm_image_free(a); pm_image_free(b); pm_image_free(c); pm_image_free(d);
}

static void test_adjust(void)
{
    CHECK(fabs(pm_scale_eval(PM_SCALE_MTF, 0.2, 0.2) - 0.5) < 1e-12, "ajuste: MTF lleva m a 0.5");
    CHECK(fabs(pm_scale_eval(PM_SCALE_LOG, 100, 1) - 1) < 1e-12 && pm_scale_eval(PM_SCALE_LOG, 100, 0.1) > 0.5, "ajuste: log levanta lo débil");
    CHECK(fabs(pm_scale_eval(PM_SCALE_POWER, 2, 0.25) - 0.5) < 1e-12, "ajuste: potencia 2 = raíz");
    CHECK(pm_scale_eval(PM_SCALE_EXP, 3, 0.5) < 0.5, "ajuste: exponencial baja los medios");
    PmToneCurve c = { 4, { 0, 0.3, 0.6, 1 }, { 0, 0.1, 0.95, 1 } };
    int mono = 1;
    double prev = -1;
    for (int i = 0; i <= 1000; i++) { double v = pm_tone_eval(&c, 0, i / 1000.0); if (v < prev - 1e-12) mono = 0; prev = v; }
    CHECK(mono && fabs(pm_tone_eval(&c, 0, 0.3) - 0.1) < 1e-12, "ajuste: curva suave monótona que pasa por los puntos");
    CHECK(fabs(pm_tone_eval(&c, 1, 0.45) - 0.525) < 1e-12, "ajuste: curva a trazos");
    PmImage *img = pm_image_new(64, 64, 3);
    size_t n = 64 * 64;
    for (size_t i = 0; i < n; i++) {
        double v = 100 + 900.0 * (i % 64) / 63;
        img->data[i] = (float)v; img->data[n + i] = (float)(0.5 * v); img->data[2 * n + i] = (float)(0.25 * v);
    }
    PmAdjust a;
    pm_adjust_defaults(&a);
    a.lo = 0; a.hi = 1000; a.scale = PM_SCALE_ASINH; a.sparam = 10; a.out_units = 1;
    char msg[100];
    PmImage *o = pm_adjust_apply(img, &a, msg, sizeof msg);
    size_t q = 20;
    double r0 = img->data[q] / img->data[n + q], r1 = o ? o->data[q] / o->data[n + q] : 0;
    CHECK(o && fabs(r0 - r1) < 1e-4 && o->data[q] > img->data[q] / 1000, "ajuste: asinh conserva el color y levanta (%g %g)", r0, r1);
    pm_image_free(o);
    a.preserve_color = 0; a.scale = PM_SCALE_CLAHE; a.sparam = 2.5; a.clahe_tiles = 4;
    o = pm_adjust_apply(img, &a, msg, sizeof msg);
    float mn = 1, mx = 0;
    for (size_t i = 0; o && i < 3 * n; i++) { mn = fminf(mn, o->data[i]); mx = fmaxf(mx, o->data[i]); }
    CHECK(o && mn >= 0 && mx <= 1 && mx - mn > 0.5, "ajuste: CLAHE queda en 0…1 y estira (%g…%g)", mn, mx);
    pm_image_free(o);
    pm_adjust_defaults(&a);
    a.lo = 0; a.hi = 1000; a.saturation = 0; a.out_units = 2;
    o = pm_adjust_apply(img, &a, msg, sizeof msg);
    CHECK(o && fabs(o->data[q] - o->data[n + q]) < 1e-2 && fabs(o->data[q] - o->data[2 * n + q]) < 1e-2, "ajuste: saturación 0 da gris");
    pm_image_free(o);
    pm_image_free(img);
}

static void test_rgb(void)
{
    const int W = 200, H = 160;
    uint64_t rng0 = rng;
    /* planeta con bandas en G; R y B corridos (dispersión atmosférica) */
    PmImage *ch[3];
    double sh[3][2] = { { 2.3, -1.7 }, { 0, 0 }, { -1.1, 0.6 } };
    for (int c = 0; c < 3; c++) {
        ch[c] = pm_image_new(W, H, 1);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                double X = x + 0.5 - sh[c][0] - 100, Y = y + 0.5 - sh[c][1] - 80, r = hypot(X / 1.07, Y);
                double v = r < 50 ? 1000 * (0.5 + 0.5 * sqrt(1 - r * r / 2500)) * (1 + 0.2 * sin(Y / 4.0)) : 0;
                v += 1000 * exp(-((X - 30) * (X - 30) + (Y + 20) * (Y + 20)) / 8.0);
                ch[c]->data[(size_t)y * W + x] = (float)(v + 5 * gauss());
            }
    }
    PmXform t;
    double q;
    char msg[200];
    int ok = 1;
    for (int c = 0; c < 3; c += 2) {
        int r = pm_rgb_estimate(ch[1], 0, ch[c], 0, PM_SHIFT_PHASE, &t, &q, msg, sizeof msg);
        if (r || fabs(t.c + sh[c][0]) > 0.15 || fabs(t.f + sh[c][1]) > 0.15) {
            ok = 0;
            printf("  canal %d: %g %g (quería %g %g) q %g\n", c, t.c, t.f, -sh[c][0], -sh[c][1], q);
        }
    }
    CHECK(ok, "rgb: correlación de fase encuentra el corrimiento con 0.15 px");
    PmRgbIn in[4] = { { 0 } };
    for (int k = 1; k <= 3; k++) {
        in[k].img = ch[k - 1];
        in[k].weight = 1;
        pm_rgb_estimate(ch[1], 0, ch[k - 1], 0, PM_SHIFT_PHASE, &in[k].t, &q, msg, sizeof msg);
    }
    PmImage *rgb = pm_rgb_combine(in, W, H, 1, msg, sizeof msg);
    double dmax = 0;
    for (int y = 40; y < 120; y++)
        for (int x = 60; x < 140; x++) {
            size_t i = (size_t)y * W + x;
            if (hypot(x + 0.5 - 100, y + 0.5 - 80) > 42) continue;   /* el borde del disco está muestreado sin integrar */
            dmax = fmax(dmax, fabs(rgb->data[i] - rgb->data[W * H + i]));
        }
    CHECK(rgb && rgb->nchan == 3 && dmax < 40, "rgb: combinado y alineado (dif. máx R−G %g)", dmax);
    PmImage *sp[3];
    CHECK(pm_rgb_split(rgb, sp) == 0 && sp[2]->nchan == 1 && sp[2]->data[5] == rgb->data[2 * W * H + 5], "rgb: separar canales");
    for (int c = 0; c < 3; c++) pm_image_free(sp[c]);
    pm_image_free(rgb);
    for (int c = 0; c < 3; c++) pm_image_free(ch[c]);

    /* campo estelar con estrellas rojizas en promedio: R = 0.5 G, B = 0.8 G */
    PmImage *f = pm_image_new(300, 300, 3);
    for (size_t i = 0; i < 3 * 300 * 300; i++) f->data[i] = (float)(100 + 3 * gauss());
    PmImage *tmp = pm_image_new(300, 300, 1);
    for (int s = 0; s < 40; s++) {
        double x = 20 + 260 * urand(), y = 20 + 260 * urand(), fl = 3000 + 20000 * urand();
        memset(tmp->data, 0, sizeof(float) * 300 * 300);
        add_gauss_star(tmp, x, y, fl, 1.5);
        for (size_t i = 0; i < 300 * 300; i++) {
            f->data[i] += 0.5f * tmp->data[i];
            f->data[90000 + i] += tmp->data[i];
            f->data[180000 + i] += 0.8f * tmp->data[i];
        }
    }
    double wt[3];
    int ns = pm_rgb_star_balance(f, wt);
    CHECK(ns >= 10 && fabs(wt[0] - 2) < 0.1 && fabs(wt[2] - 1.25) < 0.08, "rgb: balance con %d estrellas: %g %g %g", ns, wt[0], wt[1], wt[2]);
    pm_image_free(f);
    pm_image_free(tmp);
    rng = rng0;
}

static void test_camchar(void)
{
    uint64_t rng0 = rng;
    const int W = 160, H = 160;
    const double g = 1.5, rn = 6, bias = 300, fw = 40000, prnu = 0.01;
    float *pr = malloc(sizeof(float) * W * H);
    for (int i = 0; i < W * H; i++) pr[i] = (float)(1 + prnu * gauss());   /* patrón fijo del flat */
    PmImage *fl[16], *bi[2], *dk[6];
    int nf = 0;
    double ts[] = { 0.5, 1, 2, 4, 8, 12, 16, 24 };
    for (int k = 0; k < 8; k++)
        for (int pair = 0; pair < 2; pair++) {
            PmImage *im = pm_image_new(W, H, 1);
            for (int i = 0; i < W * H; i++) {
                double e = 2500 * ts[k] * pr[i];
                e = e + sqrt(e) * gauss() + rn * gauss();
                if (e > fw) e = fw;
                im->data[i] = (float)(bias + e / g);
            }
            pm_header_set_double(im->hdr, "EXPTIME", ts[k], NULL);
            fl[nf++] = im;
        }
    for (int b = 0; b < 2; b++) {
        bi[b] = pm_image_new(W, H, 1);
        for (int i = 0; i < W * H; i++) bi[b]->data[i] = (float)(bias + rn / g * gauss() + 0.5 * (i % 7));   /* con patrón fijo */
    }
    double dts[3] = { 60, 120, 300 }, temps[2] = { 10, 4 }, rate[2] = { 0.5, 0.25 };   /* e⁻/s: se duplica cada 6 °C */
    int nd = 0;
    for (int tt = 0; tt < 2; tt++)
        for (int k = 0; k < 3; k++) {
            PmImage *im = pm_image_new(W, H, 1);
            for (int i = 0; i < W * H; i++) {
                double e = rate[tt] * dts[k];
                im->data[i] = (float)(bias + (e + sqrt(e) * gauss() + rn * gauss()) / g + 0.5 * (i % 7));
            }
            pm_header_set_double(im->hdr, "EXPTIME", dts[k], NULL);
            pm_header_set_double(im->hdr, "CCD-TEMP", temps[tt], NULL);
            dk[nd++] = im;
        }
    PmCamResult r;
    char msg[200];
    int ok = pm_camchar(fl, nf, bi, 2, dk, nd, &r, msg, sizeof msg) == 0;
    CHECK(ok && fabs(r.gain - g) / g < 0.03, "cámara: ganancia %.3f e⁻/ADU (verdadera %.2f)", r.gain, g);
    CHECK(ok && fabs(r.read_noise_e - rn) / rn < 0.06, "cámara: ruido de lectura %.2f e⁻ (verdadero %.1f)", r.read_noise_e, rn);
    CHECK(ok && fabs(r.full_well_e - fw) / fw < 0.2, "cámara: pozo lleno %.0f e⁻ (verdadero %.0f)", r.full_well_e, fw);
    CHECK(ok && r.lin_max_dev < 1, "cámara: lineal hasta el 80 %% del pozo (desvío %.2f %%)", r.lin_max_dev);
    CHECK(ok && fabs(r.dark_rate_e - 0.5) < 0.05 && fabs(r.dark_doubling - 6) < 1.5,
          "cámara: corriente oscura %.3f e⁻/s, se duplica cada %.1f °C", r.dark_rate_e, r.dark_doubling);
    for (int i = 0; i < nf; i++) pm_image_free(fl[i]);
    for (int i = 0; i < nd; i++) pm_image_free(dk[i]);
    pm_image_free(bi[0]); pm_image_free(bi[1]);
    free(pr);

    /* estrellas saturadas con derrame: una sola detección, al final */
    {
        PmImage *im = pm_image_new(300, 200, 1);
        for (int i = 0; i < 300 * 200; i++) im->data[i] = (float)(100 + 5 * gauss());
        for (int s = 0; s < 25; s++) add_gauss_star(im, 20 + 260 * urand(), 20 + 160 * urand(), 3000 + 8000 * urand(), 1.3);
        for (int y = 60; y < 140; y++)
            for (int x = 148; x < 153; x++) im->data[(size_t)y * 300 + x] = 50000;   /* meseta y columna derramada */
        PmStar st[100];
        int ns = pm_detect_stars(im, 0, 5, st, 100), nsat = 0, first_sat = -1;
        for (int i = 0; i < ns; i++) if (st[i].peak >= 45000) { nsat++; if (first_sat < 0) first_sat = i; }
        CHECK(nsat == 0 && ns >= 15, "estrellas: la saturada con derrame no entra si hay estrellas buenas (%d detecciones, %d saturadas)", ns, nsat);
        pm_image_free(im);
    }

    /* campo con el sensor inclinado: el FWHM crece hacia +x */
    PmImage *f = pm_image_new(600, 400, 1);
    for (int i = 0; i < 600 * 400; i++) f->data[i] = (float)(100 + 4 * gauss());
    for (int s = 0; s < 220; s++) {
        double x = 15 + 570 * urand(), y = 15 + 370 * urand(), sig = (2.2 + 1.6 * x / 600) / 2.3548;
        add_gauss_star(f, x, y, 30000 + 60000 * urand(), sig);
    }
    PmFieldMap fm;
    ok = pm_field_map(f, 0, 5, 4, &fm, msg, sizeof msg) == 0;
    CHECK(ok && fm.n > 100 && fabs(fm.tilt_dir) < 15 && fm.tilt_pct > 40 && fm.tilt_pct < 75,
          "campo: inclinación hacia +x (%.0f°, %.0f %% de lado a lado, %d estrellas; %s)", fm.tilt_dir, fm.tilt_pct, fm.n, msg);
    if (ok) pm_field_map_free(&fm);
    pm_image_free(f);

    /* viñeteo con el centro óptico corrido */
    PmImage *v = pm_image_new(400, 300, 1);
    for (int y = 0; y < 300; y++)
        for (int x = 0; x < 400; x++) {
            double r = hypot(x + 0.5 - 220, y + 0.5 - 140) / 300, c4 = pow(cos(atan(r)), 4);
            v->data[(size_t)y * 400 + x] = (float)(20000 * c4 + 30 * gauss());
        }
    PmVignette vg;
    ok = pm_vignette(v, 0, &vg, msg, sizeof msg) == 0;
    CHECK(ok && fabs(vg.cx - 220) < 6 && fabs(vg.cy - 140) < 6 && vg.corner[0] < 0.40 && vg.corner[0] > 0.30,
          "viñeteo: centro óptico (%.1f, %.1f), esquina %.2f, 90 %% a %.0f px", vg.cx, vg.cy, vg.corner[0], vg.r90);
    if (ok) pm_vignette_free(&vg);
    pm_image_free(v);
    rng = rng0;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static void test_phase(void)
{
    printf("curva de fase H, G\n");
    /* Tabla I de Tancredi et al. (2012, MPB 39, 14): 5088 Tancredi, 15 noches. La
     * columna «R(1,1,α)» es la mediana aparente; la reducida es m − 5 log(rΔ). */
    static const double d[15][5] = {
        { 2.655, 1.672, 0.33, 15.71, .004 }, { 2.656, 1.673, 0.60, 15.83, .024 }, { 2.657, 1.674, 1.01, 15.79, .008 },
        { 2.658, 1.678, 2.34, 15.89, .008 }, { 2.659, 1.680, 2.79, 15.91, .018 }, { 2.660, 1.683, 3.23, 15.90, .006 },
        { 2.660, 1.686, 3.68, 16.01, .007 }, { 2.664, 1.703, 5.86, 16.06, .081 }, { 2.666, 1.722, 7.54, 16.30, .012 },
        { 2.667, 1.728, 7.95, 16.29, .010 }, { 2.669, 1.746, 9.15, 16.34, .015 }, { 2.675, 1.796, 11.75, 16.48, .020 },
        { 2.675, 1.804, 12.10, 16.67, .027 }, { 2.678, 1.829, 13.11, 16.68, .035 }, { 2.686, 1.926, 16.04, 16.99, .027 } };
    double a[15], h[15], e[15];
    for (int i = 0; i < 15; i++) { a[i] = d[i][2]; h[i] = pm_reduced_mag(d[i][3], d[i][0], d[i][1]); e[i] = d[i][4]; }
    CHECK(fabs(h[0] - 12.473) < 0.002, "magnitud reducida de la primera noche %.3f", h[0]);
    PmPhaseFit f;
    char msg[256];
    CHECK(pm_phase_fit(PM_PHASE_HG, a, h, e, 15, 0, &f, msg, sizeof msg) == 0, "ajuste H, G: %s", msg);
    /* El paper da H = 12.36 [12.30, 12.43], G = 0.058 [−0.036, 0.153] (Matlab, sin pesos). */
    CHECK(fabs(f.p[0] - 12.36) < 0.01, "H = %.3f (paper 12.36)", f.p[0]);
    CHECK(fabs(f.p[1] - 0.058) < 0.012, "G = %.3f (paper 0.058)", f.p[1]);
    CHECK(fabs(f.lo[0] - 12.30) < 0.015 && fabs(f.hi[0] - 12.43) < 0.01, "intervalo de H [%.3f, %.3f]", f.lo[0], f.hi[0]);
    CHECK(fabs(f.lo[1] + 0.036) < 0.01 && fabs(f.hi[1] - 0.153) < 0.015, "intervalo de G [%.3f, %.3f]", f.lo[1], f.hi[1]);
    CHECK(fabs(pm_student_t(0.975, 13) - 2.1604) < 1e-3, "t de Student 0.975, 13 gl = %.4f", pm_student_t(0.975, 13));

    /* Datos sintéticos de cada modelo: el ajuste recupera los parámetros. */
    double aa[24], hh[24];
    for (int m = 0; m < PM_PHASE_NMODELS; m++) {
        double p0[3] = { 15.2, m == PM_PHASE_HG ? 0.25 : m == PM_PHASE_HG12 ? 0.4 : 0.55, 0.2 };
        for (int i = 0; i < 24; i++) {
            aa[i] = 0.5 + i * 1.4;
            hh[i] = pm_phase_eval(m, p0, aa[i]) + 0.01 * sin(7.3 * i);
        }
        CHECK(pm_phase_fit(m, aa, hh, NULL, 24, 0, &f, msg, sizeof msg) == 0, "%s sintético: %s", pm_phase_model_name(m), msg);
        int ok = 1;
        for (int j = 0; j < f.np; j++) if (!(f.lo[j] <= p0[j] && p0[j] <= f.hi[j])) ok = 0;
        CHECK(ok && fabs(f.p[0] - p0[0]) < 0.03, "%s: H %.3f, %s %.3f dentro del intervalo", pm_phase_model_name(m), f.p[0],
              pm_phase_param_name(m, 1), f.p[1]);
    }
    double b[3];
    pm_phase_g1g2_basis(7.5, b);
    CHECK(fabs(b[0] - 0.75) < 1e-6 && fabs(b[1] - 0.925) < 1e-6, "φ1, φ2 continuas en 7.5°");
    pm_phase_g1g2_basis(30, b);
    CHECK(fabs(b[2]) < 1e-9, "φ3 se anula en 30°");
    CHECK(fabs(pm_phase_angle(2.655, 1.672, 0.984) - 0.4) < 1.0, "ángulo de fase desde r, Δ, R");

    /* Noche a partir de puntos. */
    double mg[10], er[10];
    for (int i = 0; i < 10; i++) { mg[i] = 15 + 0.1 * i; er[i] = 0.02; }
    PmPhaseNight nt;
    pm_phase_night_from(mg, er, 10, &nt);
    CHECK(fabs(nt.mag - 15.45) < 1e-9 && fabs(nt.err - 0.02 / sqrt(10)) < 1e-9 && fabs(nt.range - 0.72) < 1e-9,
          "noche: mediana %.3f, error %.4f, amplitud %.3f", nt.mag, nt.err, nt.range);

    /* Tabla de texto ida y vuelta. */
    PmPhaseNight w[2] = { { "2009-01-15", 2.655, 1.672, 0.33, 15.71, 0.004, NAN, 257, 1 },
                          { "2009-01-16", 2.656, 1.673, 0.60, 15.83, 0.024, NAN, 34, 1 } };
    CHECK(pm_phase_save(tmp("fase.csv"), w, 2, NULL, msg, sizeof msg) == 0, "guarda la tabla");
    PmPhaseNight *rd = NULL;
    int n = pm_phase_load(tmp("fase.csv"), &rd, msg, sizeof msg);
    CHECK(n == 2 && rd && !strcmp(rd[1].night, "2009-01-16") && fabs(rd[1].alpha - 0.6) < 1e-9 && fabs(rd[1].err - 0.024) < 1e-9,
          "lee la tabla (%d noches): %s", n, msg);
    free(rd);

    /* Tamaño y forma. 1 Ceres: H = 3.34, p = 0.090 → D ≈ 950 km; ida y vuelta con el albedo. */
    double D = pm_ast_diameter(3.34, 0.090);
    CHECK(fabs(D - 950) < 15, "diámetro de Ceres %.0f km", D);
    CHECK(fabs(pm_ast_albedo(3.34, D) - 0.090) < 1e-9, "albedo desde el diámetro");
    /* 5088 Tancredi: A = 0.31 mag a α ≈ 7°, tipo C → a/b ≥ 1.29. */
    double a0 = pm_amp_at_zero(0.31, 7, 0.015);
    CHECK(fabs(a0 - 0.2813) < 1e-3 && fabs(pm_ast_elongation(a0) - 1.296) < 2e-3, "A(0) %.3f, a/b ≥ %.3f", a0, pm_ast_elongation(a0));
    CHECK(pm_ast_types()[0].name && pm_ast_types()[0].pv > 0, "tabla de tipos");
    /* Corrección de fase: en una noche sobre la curva da exactamente H. */
    pm_phase_fit(PM_PHASE_HG, a, h, NULL, 15, 0, &f, msg, sizeof msg);
    double m5 = pm_phase_eval(PM_PHASE_HG, f.p, 5.0) + 5 * log10(2.66 * 1.7);
    CHECK(fabs(pm_phase_correct(&f, m5, 2.66, 1.7, 5.0) - f.p[0]) < 1e-9, "corrección a fase 0");
    double c4[9] = { 12, 0.1, 0, 0.15, 0, 0, 0, 0, 0 };
    CHECK(fabs(pm_fourier_amplitude(c4, 4) - 0.4) < 0.01, "amplitud de la serie %.3f", pm_fourier_amplitude(c4, 4));
}

static double gauss_rnd(unsigned *st)
{
    double u = 0;
    for (int i = 0; i < 12; i++) { *st = *st * 1103515245u + 12345u; u += ((*st >> 8) & 0xffff) / 65536.0; }
    return u - 6;
}

static void test_minima(void)
{
    printf("tiempos de mínimo y O−C\n");
    /* Eclipse gaussiano de 0.5 mag y σ 0.02 d, cadencia de 2 min, ruido 0.01 mag. */
    const double Tt = 2459000.5432;
    unsigned st = 7;
    double t[400], m[400], est[40], sum = 0, sum2 = 0, esum = 0;
    int nr = 40, bad = 0;
    for (int r = 0; r < nr; r++) {
        int n = 0;
        double sh = 0.013 * (r % 7) / 7.0;        /* el mínimo no siempre en el centro de la noche */
        for (double tt = Tt - 0.12 + sh; tt < Tt + 0.10 + sh && n < 400; tt += 2.0 / 1440)
            { t[n] = tt; m[n] = 12 + 0.5 * exp(-0.5 * pow((tt - Tt) / 0.02, 2)) + 0.01 * gauss_rnd(&st); n++; }
        double tc, half = 0, T, e;
        int comp, used;
        if (pm_find_minimum(t, m, n, &tc, &half, &comp) || !comp) { bad++; continue; }
        if (pm_kvw(t, m, n, tc, half, &T, &e, &used)) { bad++; continue; }
        est[r] = T; sum += T - Tt; sum2 += (T - Tt) * (T - Tt); esum += e;
    }
    CHECK(bad == 0, "mínimo encontrado y medido en todas las curvas (%d fallaron)", bad);
    double mean = sum / nr, sd = sqrt(sum2 / nr - mean * mean), em = esum / nr;
    CHECK(fabs(mean) < 3 * sd / sqrt(nr) + 1e-5, "KvW sin sesgo: %.1f s", mean * 86400);
    printf("    KvW: error medio %.1f s, dispersión %.1f s, sesgo %.1f s\n", em * 86400, sd * 86400, mean * 86400);
    CHECK(sd < 25.0 / 86400 && em > sd / 3 && em < sd * 3, "error de KvW %.1f s contra la dispersión %.1f s", em * 86400, sd * 86400);
    (void)est;

    /* O − C: período que crece, con mínimos primarios y secundarios. */
    const double T0 = 2450000.3, P = 0.3712345, Q = 2e-10;
    PmMinimum mn[60];
    for (int i = 0; i < 60; i++) {
        double E = i * 300 + (i % 3 == 0 ? 0.5 : 0);
        mn[i].T = T0 + P * E + Q * E * E + 0.0002 * gauss_rnd(&st);
        mn[i].err = 0.0002;
        mn[i].secondary = i % 3 == 0;
        mn[i].use = 1;

    }
    CHECK(fabs(pm_epoch(mn[30].T, T0, P, 1) - 9000.5) < 1e-9, "época de un secundario %.1f", pm_epoch(mn[30].T, T0, P, 1));
    PmEphemFit f;
    char msg[256];
    CHECK(pm_ephem_fit(mn, 60, T0, P, 0, &f, msg, sizeof msg) == 0, "efeméride lineal: %s", msg);
    CHECK(pm_ephem_fit(mn, 60, T0, P + 2e-7, 1, &f, msg, sizeof msg) == 0, "efeméride cuadrática: %s", msg);
    CHECK(fabs(f.Q - Q) < 3 * f.eQ && fabs(f.P - P) < 3 * f.eP + 1e-9 && fabs(f.T0 - T0) < 3 * f.eT0 + 1e-6,
          "Q = %.3g ± %.1g (simulado %.1g), P = %.8f", f.Q, f.eQ, Q, f.P);
    printf("    O−C: Q = %.3g ± %.1g (simulado %.1g), dP/dt = %.3g d/año\n", f.Q, f.eQ, Q, f.dPdt);
    CHECK(fabs(f.dPdt - 2 * Q / P * 365.25) < 3 * 2 * f.eQ / P * 365.25, "dP/dt %.3g d/año", f.dPdt);

    /* Temperatura y distancia. */
    CHECK(fabs(pm_teff_bv(0.65) - 5778) < 15, "Teff del Sol por B−V %.0f K", pm_teff_bv(0.65));
    double mv = pm_pl_mv(PM_PL_CEPHEID, 5.366, 0), d = pm_distance_pc(3.95, mv, 0.075);
    CHECK(fabs(mv + 3.39) < 0.01 && fabs(d - 264) < 5, "δ Cep: M_V %.2f, %.0f pc (HST: 272)", mv, d);
    CHECK(fabs(pm_pl_mv(PM_PL_RRLYR, 0.5668, -1.39) - 0.664) < 0.001, "RR Lyrae M_V %.3f", pm_pl_mv(PM_PL_RRLYR, 0.5668, -1.39));
}

static void test_cometphys(void)
{
    printf("cometas: coma, polvo, cola y estallidos\n");
    double ra, dec, R;
    pm_sun_radec(2448908.5, &ra, &dec, &R);   /* Meeus, ejemplo 25.a: 198.38083°, −7.78507°, 0.99766 UA (de la fecha) */
    /* Llevado a J2000 por la precesión de 7.2 años: unos +0.10° en AR y −0.04° en Dec. */
    CHECK(fabs(ra - 198.38083 - 0.10) < 0.02 && fabs(dec + 7.78507 + 0.04) < 0.02 && fabs(R - 0.99766) < 1e-4, "Sol %.4f %.4f %.5f (J2000)", ra, dec, R);
    pm_sun_radec(2461381.62535, &ra, &dec, &R);   /* astropy get_sun (GCRS): 253.3186°, −22.5501° */
    CHECK(fabs(ra - 253.3186) < 0.02 && fabs(dec + 22.5501) < 0.02, "Sol en 2026 %.4f %.4f", ra, dec);
    CHECK(fabs(pm_position_angle(10, 0, 11, 0) - 90) < 1e-6 && fabs(pm_position_angle(10, 0, 10, 1)) < 1e-6, "ángulo de posición");
    double pa = pm_antisolar_pa(2448908.5, 198.476, -6.82);
    CHECK(fmin(pa, 360 - pa) < 1, "cometa al norte del Sol: cola hacia el norte (%.1f°)", pa);

    /* Coma 1/ρ y 1/ρ^1.5 sobre cielo 100 con ruido. */
    unsigned st = 11;
    for (int q = 0; q < 2; q++) {
        double k = q ? 1.5 : 1.0;
        PmImage *im = pm_image_new(301, 301, 1);
        for (int j = 0; j < 301; j++)
            for (int i = 0; i < 301; i++) {
                double d = hypot(i + 0.5 - 150.5, j + 0.5 - 150.5);
                im->data[(size_t)j * 301 + i] = (float)(100 + 5000 * pow(fmax(d, 0.5), -k) + 2 * gauss_rnd(&st));
            }
        /* Una coma 1/ρ no tiene cielo dentro de la imagen: el anillo de cielo lo sobreestima. Aquí, el real. */
        double sky0 = pm_coma_sky(im, 0, 150.5, 150.5, 120, 148), sky = 100, r[100], v[100], e[100], sl, er;
        int n = pm_coma_profile(im, 0, 150.5, 150.5, 0, 100, 2, sky, r, v, e, 100);
        CHECK(pm_coma_slope(r, v, e, n, 4, 40, &sl, &er, NULL) == 0 && fabs(sl + k) < 0.05 + 3 * er, "pendiente %.3f ± %.3f (simulada −%.1f)", sl, er, k);
        CHECK(sky0 > 100, "el anillo de cielo queda dentro de la coma: %.1f", sky0);
        /* Con el cielo del anillo (sobreestimado), el resto libre recupera la pendiente. */
        n = pm_coma_profile(im, 0, 150.5, 150.5, 0, 100, 2, sky0, r, v, e, 100);
        double cr;
        CHECK(pm_coma_slope_sky(r, v, e, n, 4, 80, &sl, &er, NULL, &cr) == 0 && fabs(sl + k) < 0.05 + 3 * er,
              "con resto de cielo libre: %.3f ± %.3f (resto %.1f, debería ser %.1f)", sl, er, cr, 100 - sky0);
        pm_image_free(im);
    }
    /* 174P/Echeclus (Rousselot 2008): Afρ = 100 m, a = 0.5 µm, 1000 kg/m³, p = 0.05 a 13 UA: unos 86 kg/s. */
    double Q = pm_dust_production(10000, 0.5e-6, 1000, pm_dust_velocity(13), 0.05);
    CHECK(fabs(Q - 86) < 1.5, "producción de polvo %.1f kg/s", Q);

    /* Cola hacia el ángulo 30° del plano de la imagen. */
    PmImage *im = pm_image_new(201, 201, 1);
    for (int j = 0; j < 201; j++)
        for (int i = 0; i < 201; i++) {
            double dx = i + 0.5 - 100.5, dy = j + 0.5 - 100.5, d = hypot(dx, dy), a = atan2(dy, dx) - 30 * M_PI / 180;
            double along = d * cos(a), across = d * sin(a);
            im->data[(size_t)j * 201 + i] = (float)(50 + (along > 0 ? 200 * exp(-0.5 * across * across / 16) : 0) + gauss_rnd(&st));
        }
    double ang[72], av[72];
    pm_azimuthal_profile(im, 0, 100.5, 100.5, 30, 60, 72, ang, av);
    double pk = pm_circular_peak(av, 72) * 5 + 2.5;
    CHECK(fabs(pk - 30) < 2, "dirección de la cola %.1f°", pk);
    pm_image_free(im);

    /* Estallido de 0.6 mag en t = 30 d sobre un cometa que se apaga despacio. */
    double t[80], m[80], er2[80], base[80];
    for (int i = 0; i < 80; i++) {
        t[i] = i * 0.5;
        m[i] = 14 + 0.01 * t[i] + 0.03 * gauss_rnd(&st);
        if (t[i] >= 30) m[i] -= 0.6 * exp(-(t[i] - 30) / 4);
        er2[i] = 0.03;
    }
    PmOutburst ob[4];
    int no = pm_find_outbursts(t, m, er2, 80, 10, 0.15, 4, ob, 4, base);
    CHECK(no == 1 && ob[0].t_onset == 30 && ob[0].t_before == 29.5 && fabs(ob[0].dm_peak - 0.6) < 0.15,
          "%d estallido(s): entre %.1f y %.1f d, %.2f mag", no, no ? ob[0].t_before : 0, no ? ob[0].t_onset : 0, no ? ob[0].dm_peak : 0);
}

static PmImage *fake_galaxy(int W, double x0, double y0, double eps, double pa, int bd, unsigned *st)
{
    PmImage *im = pm_image_new(W, W, 1);
    double c = cos(pa * M_PI / 180), s = sin(pa * M_PI / 180), q = 1 - eps;
    for (int j = 0; j < W; j++)
        for (int i = 0; i < W; i++) {
            double dx = i + 0.5 - x0, dy = j + 0.5 - y0, u = dx * c + dy * s, v = (-dx * s + dy * c) / q, r = hypot(u, v);
            double val = bd ? pm_sersic_eval(r, 300, 6, 4) + 150 * exp(-r / 25) : pm_sersic_eval(r, 200, 25, 2);
            im->data[(size_t)j * W + i] = (float)(100 + val + 2 * gauss_rnd(st));
        }
    return im;
}

static void test_galaxy(void)
{
    printf("galaxias: isofotas, Sérsic y bulbo + disco\n");
    unsigned st = 21;
    PmImage *im = fake_galaxy(320, 150.3, 160.7, 0.4, 30, 0, &st);
    PmIsoParams p;
    pm_iso_defaults(&p);
    p.x0 = 152; p.y0 = 159; p.eps = 0.15; p.pa = 0;
    p.sma0 = 15; p.sma_max = 110; p.sky = 100;
    PmIsophote iso[200];
    char msg[256];
    int n = pm_isophotes(im, 0, &p, iso, 200, msg, sizeof msg);
    CHECK(n > 20, "%d isofotas: %s", n, msg);
    int bad = 0;
    double me = 0, mp = 0, mx = 0, my = 0;
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (iso[i].sma < 4 || iso[i].sma > 80 || iso[i].fixed) continue;
        if (fabs(iso[i].eps - 0.4) > 0.03 || fabs(iso[i].pa - 30) > 3 || hypot(iso[i].x0 - 150.3, iso[i].y0 - 160.7) > 0.2 + 0.01 * iso[i].sma) { bad++; printf("    fuera: a %.1f ε %.3f PA %.1f (%.2f, %.2f)\n", iso[i].sma, iso[i].eps, iso[i].pa, iso[i].x0, iso[i].y0); }
        me += iso[i].eps; mp += iso[i].pa; mx += iso[i].x0; my += iso[i].y0; k++;
    }
    CHECK(k > 10 && bad == 0, "geometría recuperada en %d isofotas (%d fuera): ε %.3f, PA %.1f°, centro %.2f %.2f", k, bad, me / k, mp / k, mx / k, my / k);
    PmSersicFit f;
    CHECK(pm_sersic_fit(iso, n, 3, 100, 0, 0, &f, msg, sizeof msg) == 0, "Sérsic: %s", msg);
    CHECK(fabs(f.n - 2) < 0.1 && fabs(f.re - 25) < 1, "Sérsic n = %.2f ± %.2f (2), re = %.1f ± %.1f px (25)", f.n, f.en, f.re, f.ere);
    PmGalPhot g;
    pm_gal_photometry(iso, n, &g);
    printf("    r_e %.1f, r_P %.1f, C %.2f, total %.0f\n", g.r_e, g.r_pet, g.conc, g.total);
    CHECK(fabs(g.r_e - 25) < 2.5, "radio efectivo de la curva de crecimiento %.1f px (25)", g.r_e);
    PmImage *mod = pm_iso_model(im, iso, n);
    double rs = 0;
    long kk = 0;
    /* Fuera del centro (la cúspide de Sérsic no se muestrea bien con píxeles). */
    for (int j = 60; j < 260; j++) for (int i = 50; i < 250; i++) {
        if (hypot(i + 0.5 - 150.3, j + 0.5 - 160.7) < 8) continue;
        double d = im->data[j * 320 + i] - 100 - mod->data[j * 320 + i]; rs += d * d; kk++;
    }
    CHECK(sqrt(rs / kk) < 3, "residuo del modelo %.2f ADU (ruido 2)", sqrt(rs / kk));
    pm_image_free(mod);
    pm_image_free(im);

    /* Bulbo de Vaucouleurs (re 6) + disco (h 25). */
    im = fake_galaxy(320, 160.5, 160.5, 0.3, 120, 1, &st);
    pm_iso_defaults(&p);
    p.x0 = 160; p.y0 = 161; p.eps = 0.2; p.pa = 100; p.sma0 = 12; p.sma_max = 130; p.sky = 100;
    n = pm_isophotes(im, 0, &p, iso, 200, msg, sizeof msg);
    CHECK(pm_sersic_fit(iso, n, 1.5, 120, 1, 4, &f, msg, sizeof msg) == 0, "bulbo + disco: %s", msg);
    double lb = pm_sersic_total(300, 6, 4, 1), ld = 2 * M_PI * 25 * 25 * 150;
    CHECK(fabs(f.re - 6) < 1 && fabs(f.h - 25) < 2 && fabs(f.bt - lb / (lb + ld)) < 0.05,
          "bulbo re %.2f (6), disco h %.1f (25), B/T %.3f (%.3f)", f.re, f.h, f.bt, lb / (lb + ld));
    pm_image_free(im);
}

/* Cuadro speckle simulado: pantalla de fase con espectro de Kolmogorov (f^(−11/3)) sobre una
 * pupila de radio 12 px en 128 (λ/D = 5.3 px), con un giro de imagen al azar. */
static void speckle_psf(float *psf, unsigned *st, double sig)
{
    const int N = 128;
    float *g = calloc(2 * N * N, sizeof(float));
    for (int j = 0; j < N; j++)
        for (int i = 0; i < N; i++) {
            int u = i < N / 2 ? i : i - N, v = j < N / 2 ? j : j - N;
            double f = hypot(u, v), a = f > 0 ? pow(f, -11.0 / 6) : 0;
            g[2 * (j * N + i)] = (float)(a * gauss_rnd(st));
            g[2 * (j * N + i) + 1] = (float)(a * gauss_rnd(st));
        }
    pm_fft2d(g, N, N, 0);
    double s2 = 0;
    int k = 0;
    for (int j = 0; j < N; j++) for (int i = 0; i < N; i++) if (hypot(i - N / 2, j - N / 2) < 12) { s2 += g[2 * (j * N + i)] * g[2 * (j * N + i)]; k++; }
    double sc = sig / sqrt(s2 / k);
    float *e = calloc(2 * N * N, sizeof(float));
    for (int j = 0; j < N; j++)
        for (int i = 0; i < N; i++)
            if (hypot(i - N / 2, j - N / 2) < 12) {
                double ph = sc * g[2 * (j * N + i)];
                e[2 * (j * N + i)] = (float)cos(ph); e[2 * (j * N + i) + 1] = (float)sin(ph);
            }
    pm_fft2d(e, N, N, 0);
    for (int j = 0; j < N; j++)
        for (int i = 0; i < N; i++) {
            float re = e[2 * (j * N + i)], im = e[2 * (j * N + i) + 1];
            psf[((j + N / 2) % N) * N + (i + N / 2) % N] = re * re + im * im;
        }
    free(g); free(e);
}

static double psf_at(const float *psf, double x, double y)
{
    int i = (int)floor(x), j = (int)floor(y);
    if (i < 0 || j < 0 || i >= 127 || j >= 127) return 0;
    double fx = x - i, fy = y - j;
    return (1 - fy) * ((1 - fx) * psf[j * 128 + i] + fx * psf[j * 128 + i + 1]) + fy * ((1 - fx) * psf[(j + 1) * 128 + i] + fx * psf[(j + 1) * 128 + i + 1]);
}

static void speckle_frame(float *img, int W, double q, double rx, double ry, unsigned *st)
{
    float psf[128 * 128];
    speckle_psf(psf, st, 2.5);
    double tx = 3 * gauss_rnd(st) / 2.5, ty = 3 * gauss_rnd(st) / 2.5, mx = 0;
    for (int k = 0; k < 128 * 128; k++) mx = fmax(mx, psf[k]);
    for (int j = 0; j < W; j++)
        for (int i = 0; i < W; i++) {
            double x = i - W / 2 + 64 - tx, y = j - W / 2 + 64 - ty;
            double v = psf_at(psf, x, y) + q * psf_at(psf, x - rx, y - ry);
            img[j * W + i] = (float)(100 + 2000 * v / mx + 3 * gauss_rnd(st));
        }
}

static void test_doubles(void)
{
    printf("estrellas dobles: speckle, cuadrante, Δm y deriva\n");
    unsigned st = 77;
    const int W = 160;
    const double rx = 9.3, ry = -4.6, q = 0.5;
    float *img = malloc(sizeof(float) * W * W);
    PmSpeckle obj, ref;
    pm_speckle_init(&obj, 64);
    pm_speckle_init(&ref, 64);
    double cx = W / 2, cy = W / 2, rcx = W / 2, rcy = W / 2;
    for (int f = 0; f < 300; f++) {
        speckle_frame(img, W, q, rx, ry, &st);
        pm_speckle_add(&obj, img, W, W, &cx, &cy);
        if (f % 4 == 0) pm_speckle_lucky(&obj, img, W, W, cx, cy);
        speckle_frame(img, W, 0, 0, 0, &st);
        pm_speckle_add(&ref, img, W, W, &rcx, &rcy);
    }
    PmSpkParams p;
    pm_spk_defaults(&p);
    p.fc = 64 / 5.33;    /* D/λ en píxeles de la FFT */
    p.rmin = 4;
    PmSpkResult r;
    char msg[256];
    double rho0 = hypot(rx, ry), ang0 = atan2(ry, rx) * 180 / M_PI + 360;
    CHECK(pm_speckle_solve(&obj, &ref, &p, &r, msg, sizeof msg) == 0, "speckle con referencia: %s", msg);
    printf("    con referencia: ρ %.2f ± %.2f px (%.2f), θ %.1f ± %.1f° (%.1f), Δm %.2f (%.2f), cuadrante %.2f, S/R %.0f\n",
           r.rho, r.rho_err, rho0, r.ang, r.ang_err, ang0, r.dm, -2.5 * log10(q), r.quad, r.snr);
    CHECK(fabs(r.rho - rho0) < 0.3 && fabs(remainder(r.ang - ang0, 360)) < 2 && r.quad > 0.1 && fabs(r.dm + 2.5 * log10(q)) < 0.3,
          "ρ, θ con el cuadrante correcto y Δm");
    pm_spk_result_free(&r);
    CHECK(pm_speckle_solve(&obj, NULL, &p, &r, msg, sizeof msg) == 0, "speckle sin referencia: %s", msg);
    printf("    sin referencia: ρ %.2f px, θ %.1f°, Δm %.2f, cuadrante %.2f\n", r.rho, r.ang, r.dm, r.quad);
    CHECK(fabs(r.rho - rho0) < 0.5 && fabs(remainder(r.ang - ang0, 360)) < 3, "ρ y θ sin referencia");
    pm_spk_result_free(&r);
    pm_speckle_free(&obj);
    pm_speckle_free(&ref);
    free(img);

    /* Par abierto: medición directa con centroides. */
    double *op = malloc(sizeof(double) * 64 * 64), orho, oang, odm;
    for (int j = 0; j < 64; j++)
        for (int i = 0; i < 64; i++)
            op[j * 64 + i] = 10 + 1000 * exp(-0.5 * (pow(i - 30.2, 2) + pow(j - 31.7, 2)) / 2.0) +
                             250 * exp(-0.5 * (pow(i - 30.2 - 14.0, 2) + pow(j - 31.7 - 9.0, 2)) / 2.0);
    CHECK(pm_double_direct(op, 64, 4, &orho, &oang, &odm) == 0 && fabs(orho - hypot(14, 9)) < 0.05 &&
          fabs(oang - atan2(9, 14) * 180 / M_PI) < 0.3 && fabs(odm - 1.505) < 0.05, "par abierto: ρ %.2f, θ %.1f, Δm %.2f", orho, oang, odm);
    free(op);

    /* Deriva a δ = −30°: 15.041 cos δ ″/s con 0.25 ″/px hacia 200° en la imagen. */
    double t[60], x[60], y[60], sc, aw, rms;
    double v = 15.0410686 * cos(-30 * M_PI / 180) / 0.25;
    for (int i = 0; i < 60; i++) {
        t[i] = i * 0.1;
        x[i] = 300 + v * t[i] * cos(200 * M_PI / 180) + 0.2 * gauss_rnd(&st);
        y[i] = 200 + v * t[i] * sin(200 * M_PI / 180) + 0.2 * gauss_rnd(&st);
    }
    CHECK(pm_drift_fit(t, x, y, 60, -30, &sc, &aw, &rms) == 0 && fabs(sc - 0.25) < 0.002 && fabs(aw - 200) < 0.3,
          "deriva: %.4f ″/px, oeste a %.2f°, rms %.2f px", sc, aw, rms);
    /* Oeste a 0° (derecha) y norte a 90°: una compañera al norte tiene PA 0, al este PA 90. */
    CHECK(fabs(pm_pa_from_image(90, 0, 0)) < 1e-9 && fabs(pm_pa_from_image(180, 0, 0) - 90) < 1e-9, "ángulo de posición desde la imagen");
    CHECK(fabs(pm_pa_from_image(270, 0, 1)) < 1e-9 && fabs(pm_pa_from_image(180, 0, 1) - 90) < 1e-9, "ángulo de posición espejado");
    CHECK(fabs(pm_besselian_year(2451544.5333981) - 2000.0) < 1e-4, "año besseliano B2000 %.5f", pm_besselian_year(2451544.5333981));
}

static void test_cmd(void)
{
    uint64_t rng0 = rng;
    const int W = 500, H = 400, NS = 900;
    /* cúmulo de King (rc = 40 px) con una secuencia: B − V = 0.3 + 0.12·(V − 12) y unas gigantes rojas */
    double *X = malloc(sizeof(double) * NS), *Y = malloc(sizeof(double) * NS), *Vm = malloc(sizeof(double) * NS), *BV = malloc(sizeof(double) * NS);
    int n = 0;
    while (n < NS) {
        double x, y;
        if (n < 700) {
            double r;
            /* King con rt muy grande: Σ ∝ 1/(1 + (r/rc)²), rc = 40, hasta 500 px */
            double u = urand(), X2 = 500.0 / 40;
            r = 40 * sqrt(exp(u * log(1 + X2 * X2)) - 1);
            double t = 2 * M_PI * urand();
            x = 260 + r * cos(t); y = 190 + r * sin(t);
        } else { x = W * urand(); y = H * urand(); }   /* campo */
        if (x < 15 || y < 15 || x > W - 15 || y > H - 15) continue;
        X[n] = x; Y[n] = y;
        Vm[n] = 11 + 6 * pow(urand(), 0.6);
        BV[n] = n % 9 == 0 ? 1.1 + 0.1 * urand() : 0.3 + 0.12 * (Vm[n] - 12);
        n++;
    }
    /* sistema instrumental: b = B + 1.2 + 0.08·(B − V), v = V + 0.9 − 0.03·(B − V) */
    PmImage *im[2];
    for (int k = 0; k < 2; k++) {
        im[k] = pm_image_new(W, H, 1);
        for (int i = 0; i < W * H; i++) im[k]->data[i] = (float)(200 + 6 * gauss());
        double dx = k ? 0 : 3.3, dy = k ? 0 : -2.1;
        for (int i = 0; i < NS; i++) {
            double B = Vm[i] + BV[i], m = k ? Vm[i] + 0.9 - 0.03 * BV[i] : B + 1.2 + 0.08 * BV[i];
            add_gauss_star(im[k], X[i] + dx, Y[i] + dy, pow(10, -0.4 * (m - 25)), 1.3);
        }
        pm_header_set_double(im[k]->hdr, "EXPTIME", 1, NULL);
    }
    int band[2] = { 0, 1 };
    PmCmdParams p;
    pm_cmd_defaults(&p);
    PmCmd c;
    char msg[400];
    int ok = pm_cmd_measure(im, band, 2, 1, &p, &c, msg, sizeof msg) == 0;
    CHECK(ok && c.n > 500 && fabs(c.xf[0].c + 3.3) < 0.1 && fabs(c.xf[0].f - 2.1) < 0.1,
          "cúmulo: %d estrellas medidas, B alineada (%.2f, %.2f) (%s)", c.n, c.xf[0].c, c.xf[0].f, msg);
    CHECK(ok && fabs(c.cx - 260) < 8 && fabs(c.cy - 190) < 8, "cúmulo: centro (%.1f, %.1f)", c.cx, c.cy);
    /* catálogo: 120 estrellas sueltas del campo con B y V */
    PmCmdCat *cat = calloc(150, sizeof *cat);
    int nc = 0;
    for (int i = 0; i < NS && nc < 150; i += 3) {
        cat[nc].x = X[i]; cat[nc].y = Y[i];
        for (int b = 0; b < PM_CMD_NB; b++) cat[nc].mag[b] = NAN;
        cat[nc].mag[0] = Vm[i] + BV[i]; cat[nc].mag[1] = Vm[i];
        nc++;
    }
    ok = ok && pm_cmd_calibrate(&c, cat, nc, 0, 1, 1.5, 1, msg, sizeof msg) == 0;
    if (getenv("PM_DEBUG_CMD"))
        for (int i = 0; i < c.n; i++) if (c.st[i].cat >= 0 && !c.st[i].crowded) {
            const PmCmdCat *q = &cat[c.st[i].cat];
            printf("DBG\t%.1f\t%.1f\t%.3f\t%.3f\t%.3f\t%.3f\n", c.st[i].x, c.st[i].y, q->mag[0] - q->mag[1],
                   c.st[i].inst[0] - q->mag[0] - 1.2 - 0.08 * (q->mag[0] - q->mag[1]), c.st[i].inst[1] - q->mag[1] - 0.9 + 0.03 * (q->mag[0] - q->mag[1]), q->mag[1]);
        }
    CHECK(ok && fabs(c.zp[0] + 0.08 * 0.6 - 1.2 - 0.08 * 0.6) < 0.04 && fabs(c.kcol[0] - 0.08) < 0.06 && fabs(c.zp[1] - 0.9) < 0.04 && fabs(c.kcol[1] + 0.03) < 0.06,
          "cúmulo: calibración B zp %.3f k %.3f, V zp %.3f k %.3f (%s)", c.zp[0], c.kcol[0], c.zp[1], c.kcol[1], msg);
    /* color calibrado de una estrella suelta brillante */
    double dev[400];
    int nchk = 0;
    for (int i = 0; ok && i < c.n; i++) {
        PmCmdStar *s = &c.st[i];
        if (s->crowded || s->saturated || !isfinite(s->cal[0]) || !isfinite(s->cal[1]) || s->cal[1] > 14) continue;
        for (int j = 0; j < NS; j++)
            if (hypot(X[j] - s->x, Y[j] - s->y) < 0.7 && nchk < 400) { dev[nchk++] = fabs(s->cal[0] - s->cal[1] - BV[j]); break; }
    }
    qsort(dev, (size_t)nchk, sizeof(double), cmp_double);
    double medd = nchk ? dev[nchk / 2] : 9;
    CHECK(nchk > 20 && medd < 0.03, "cúmulo: B − V calibrado de las brillantes (error mediano %.3f en %d)", medd, nchk);
    PmKing kg;
    {
        /* el ajuste solo, con las posiciones verdaderas */
        PmCmd t;
        memset(&t, 0, sizeof t);
        t.st = calloc(NS, sizeof(PmCmdStar));
        for (int i = 0; i < NS; i++) { t.st[i].x = X[i]; t.st[i].y = Y[i]; for (int b = 0; b < PM_CMD_NB; b++) t.st[i].inst[b] = t.st[i].cal[b] = NAN; t.st[i].inst[1] = Vm[i]; }
        t.n = NS;
        pm_cmd_center(&t, W, H);
        int r0 = pm_cmd_king(&t, W, H, NAN, 1, 16, &kg);
        if (getenv("PM_DEBUG_CMD")) for (int i = 0; i < kg.nb; i++) printf("KG %.1f %.6f %.6f model %.6f\n", kg.r[i], kg.dens[i], kg.err[i], pm_king_eval(&kg, kg.r[i]));
        CHECK(r0 == 0 && kg.rc > 30 && kg.rc < 52, "King: con las posiciones verdaderas rc %.1f ± %.1f px (verdadero 40), fondo %.2g", kg.rc, kg.rc_err, kg.bg);
        free(t.st);
    }
    ok = ok && pm_cmd_king(&c, W, H, 15.5, 1, 16, &kg) == 0;
    /* con las detecciones el centro queda incompleto (estrellas encimadas) y rc sale más grande */
    CHECK(ok && kg.rc > 30 && kg.rc < 100, "cúmulo: King con las detecciones rc %.1f ± %.1f px (verdadero 40, el centro incompleto lo agranda)", kg.rc, kg.rc_err);
    pm_cmd_free(&c);
    free(cat); free(X); free(Y); free(Vm); free(BV);
    pm_image_free(im[0]); pm_image_free(im[1]);
    rng = rng0;
}

static void test_calib(void)
{
    PmSection s;
    char sec[64];
    CHECK(pm_section_parse("[61:70,1:40]", &s) == 0 && s.x0 == 60 && s.x1 == 70 && s.y0 == 0 && s.y1 == 40, "sección IRAF");
    pm_section_format(&s, sec, sizeof sec);
    CHECK(strcmp(sec, "[61:70,1:40]") == 0, "formato de sección %s", sec);

    /* Con overscan (10 columnas) y bias que deriva entre cuadros. */
    const char *bn[3] = { "cb1.fits", "cb2.fits", "cb3.fits" }, *dn[3] = { "cd1.fits", "cd2.fits", "cd3.fits" };
    const char *fn[2] = { "cf1.fits", "cf2.fits" };
    for (int i = 0; i < 3; i++) c_write(bn[i], "Bias Frame", 0, 7.0 * i, 0, 0, 10);
    for (int i = 0; i < 3; i++) c_write(dn[i], "Dark Frame", 60, -4.0 * i, 0, 0, 10);
    c_write(fn[0], "Flat Field", 2, 3, 20000, 0, 10);
    c_write(fn[1], "Flat Field", 2, 9, 26000, 0, 10);
    c_write("cl.fits", "Light Frame", 120, 12, 0, 1, 10);

    PmCalibParams p;
    pm_calib_defaults(&p);
    p.os_mode = PM_OS_LINE;
    p.mem_budget = 3000;     /* franjas chiquitas para ejercitar el corte */
    PmMasters m = { 0 };
    char msg[1024];
    PmCalSrc src[3];
    char paths[3][512];
    for (int i = 0; i < 3; i++) { snprintf(paths[i], 512, "%s", tmp(bn[i])); src[i].path = paths[i]; src[i].img = NULL; }
    CHECK(pm_make_master(PM_MASTER_BIAS, src, 3, &p, &m, NULL, NULL, msg, sizeof msg) == 0, "master bias: %s", msg);
    CHECK(m.bias && m.bias->w == 60 && m.bias->h == CH, "master bias recortado a 60×40");
    if (m.bias) CHECK(fabs(pm_image_get(m.bias, 0, 5, 5) - c_bpat(5, 5)) < 1e-3, "el overscan quita el nivel y la deriva: %.4f vs %.4f",
                      pm_image_get(m.bias, 0, 5, 5), c_bpat(5, 5));
    for (int i = 0; i < 3; i++) { snprintf(paths[i], 512, "%s", tmp(dn[i])); }
    CHECK(pm_make_master(PM_MASTER_DARK, src, 3, &p, &m, NULL, NULL, msg, sizeof msg) == 0, "master dark: %s", msg);
    CHECK(m.dark_thermal && fabs(m.dark_exp - 60) < 1e-9, "dark térmico de 60 s");
    if (m.dark) CHECK(fabs(pm_image_get(m.dark, 0, 20, 10) - 50 * 60) < 0.01, "píxel caliente en el dark %.3f", pm_image_get(m.dark, 0, 20, 10));
    for (int i = 0; i < 2; i++) { snprintf(paths[i], 512, "%s", tmp(fn[i])); }
    CHECK(pm_make_master(PM_MASTER_FLAT, src, 2, &p, &m, NULL, NULL, msg, sizeof msg) == 0, "master flat: %s", msg);
    PmStats st;
    if (m.flat) { pm_stats_image(m.flat, 0, &st); CHECK(fabs(st.median - 1) < 1e-4, "flat normalizado: mediana %.5f", st.median); }

    PmImage *light = NULL, *out = NULL;
    pm_load(tmp("cl.fits"), &light, msg, sizeof msg);
    CHECK(light && pm_calibrate(light, &p, &m, &out, msg, sizeof msg) == 0, "calibrar: %s", msg);
    if (out) {
        double worst;
        c_check(out, &worst);
        CHECK(worst < 1e-4, "(L − B − D·t/t_d)/F recupera la señal: error relativo máximo %.2e", worst);
        char v[80];
        CHECK(pm_header_get_str(out->hdr, "DARKCOR", v, sizeof v) && strstr(v, "2.0000"), "dark escalado ×2 (%s)", v);
        CHECK(pm_header_find(out->hdr, "BIASSEC") < 0 && pm_header_find(out->hdr, "TRIM") >= 0, "cabecera actualizada");
        pm_image_free(out);
    }

    /* Polinomio de grado 1 sigue a la rampa del nivel. */
    p.os_mode = PM_OS_POLY;
    p.os_degree = 1;
    out = NULL;
    CHECK(pm_calibrate(light, &p, &m, &out, msg, sizeof msg) == 0, "calibrar con polinomio");
    if (out) { double worst; c_check(out, &worst); CHECK(worst < 1e-3, "overscan por polinomio: error %.2e", worst); pm_image_free(out); }

    /* Tamaños distintos: se rechaza. */
    PmImage *small = pm_image_new(30, 20, 1);
    p.os_mode = PM_OS_OFF;
    p.trim = 0;
    CHECK(pm_calibrate(small, &p, &m, &out, msg, sizeof msg) != 0 && strstr(msg, "iguales"), "tamaño distinto rechazado");
    pm_image_free(small);
    pm_image_free(light);
    pm_masters_free(&m);

    /* Sin overscan ni bias: el dark incluye el bias, misma exposición. */
    c_write("nd1.fits", "Dark Frame", 120, 0, 0, 0, 0);
    c_write("nd2.fits", "Dark Frame", 120, 0, 0, 0, 0);
    c_write("nl.fits", "Light Frame", 120, 0, 0, 1, 0);
    pm_calib_defaults(&p);
    snprintf(paths[0], 512, "%s", tmp("nd1.fits"));
    snprintf(paths[1], 512, "%s", tmp("nd2.fits"));
    CHECK(pm_make_master(PM_MASTER_DARK, src, 2, &p, &m, NULL, NULL, msg, sizeof msg) == 0 && !m.dark_thermal,
          "dark con bias incluido: %s", msg);
    pm_load(tmp("nl.fits"), &light, msg, sizeof msg);
    CHECK(pm_calibrate(light, &p, &m, &out, msg, sizeof msg) == 0, "calibrar solo con dark");
    if (out) {
        double e = c_sig(40, 25) * c_flat(40, 25);
        CHECK(fabs(pm_image_get(out, 0, 40, 25) - e) < 1e-2, "L − D: %.3f (esperado %.3f)", pm_image_get(out, 0, 40, 25), e);
        pm_image_free(out);
    }
    pm_image_free(light);
    pm_masters_free(&m);
}

static void add_moffat_star(PmImage *img, double cx, double cy, double amp, double alpha, double beta)
{
    int R = (int)(8 * alpha) + 3;
    for (int y = (int)cy - R; y <= (int)cy + R; y++)
        for (int x = (int)cx - R; x <= (int)cx + R; x++) {
            if (x < 0 || y < 0 || x >= img->w || y >= img->h) continue;
            double r = hypot(x + 0.5 - cx, y + 0.5 - cy);
            img->data[(size_t)y * img->w + x] += (float)(amp * pow(1 + (r / alpha) * (r / alpha), -beta));
        }
}

static void test_seeing(void)
{
    const int W = 600, H = 450;
    double alpha = 2.2, beta = 3.0, fw = 2 * alpha * sqrt(pow(2, 1 / beta) - 1);
    PmImage *img = pm_image_new(W, H, 1);
    for (int i = 0; i < W * H; i++) img->data[i] = 800;
    uint64_t keep = rng;
    for (int k = 0; k < 90; k++)
        add_moffat_star(img, 20 + (W - 40) * urand(), 20 + (H - 40) * urand(), 500 * pow(10, 1.6 * urand()), alpha, beta);
    add_moffat_star(img, 300.2, 220.7, 90000, alpha, beta);          /* saturada */
    add_moffat_star(img, 100.3, 100.2, 8000, alpha, beta);           /* doble cerrada */
    add_moffat_star(img, 104.1, 101.0, 6000, alpha, beta);
    rng = keep;
    for (int i = 0; i < W * H; i++) {
        double v = img->data[i];
        v = (v * 1.5 + sqrt(v * 1.5) * gauss() + 7 * gauss()) / 1.5;
        img->data[i] = (float)(v > 65535 ? 65535 : v);
    }
    PmSeeingParams p;
    pm_seeing_defaults(&p);
    p.gain = 1.5; p.rdnoise = 7;
    PmSeeingResult r;
    char msg[300];
    CHECK(pm_seeing_measure(img, 0, &p, &r, msg, sizeof msg) == 0, "seeing: %s", msg);
    CHECK(r.n_used >= 15, "%d estrellas usadas de %d", r.n_used, r.n_detected);
    CHECK(fabs(r.fwhm_stack / fw - 1) < 0.03, "FWHM del perfil promedio %.3f (real %.3f)", r.fwhm_stack, fw);
    CHECK(fabs(r.fwhm_median / fw - 1) < 0.04, "mediana de las estrellas %.3f ± %.3f", r.fwhm_median, r.fwhm_sd);
    CHECK(r.count[PM_SEE_SATURATED] >= 1, "la saturada se descarta (%d)", r.count[PM_SEE_SATURATED]);
    int dbl = 0;
    for (int i = 0; i < r.nstars; i++)
        if (hypot(r.stars[i].x - 100.3, r.stars[i].y - 100.2) < 2 && r.stars[i].status != PM_SEE_USED) dbl = 1;
    CHECK(dbl, "la doble cerrada se descarta");
    pm_seeing_free(&r);
    pm_image_free(img);
}

static void test_growth(void)
{
    const int W = 500, H = 400;
    double sig = 1.4;
    PmImage *img = pm_image_new(W, H, 1);
    for (int i = 0; i < W * H; i++) img->data[i] = 500;
    uint64_t keep = rng;
    for (int k = 0; k < 40; k++)
        add_gauss_star(img, 30 + (W - 60) * urand(), 30 + (H - 60) * urand(), 20000 + 200000 * urand(), sig);
    rng = keep;
    for (int i = 0; i < W * H; i++) img->data[i] += (float)(sqrt(img->data[i] / 1.5) * gauss());
    PmSeeingParams sp;
    pm_seeing_defaults(&sp);
    sp.min_snr = 30;
    sp.saturation = 1e9;
    PmGrowth g;
    char msg[300];
    CHECK(pm_growth_measure(img, 0, &sp, 1.5, 5, &g, msg, sizeof msg) == 0, "curva de crecimiento: %s", msg);
    if (g.nr) {
        /* Las estrellas están integradas en el píxel: σ² efectiva = σ² + 1/12. */
        double se2 = sig * sig + 1.0 / 12, F = 2.35482 * sqrt(se2), R = g.r_ref;
        double norm = 1 - exp(-R * R / (2 * se2));
        double worst = 0;
        for (int k = 0; k < g.nr; k++) {
            double e = (1 - exp(-g.r[k] * g.r[k] / (2 * se2))) / norm;
            if (g.r[k] >= 0.75 * F && fabs(g.frac[k] - e) > worst) worst = fabs(g.frac[k] - e);
        }

        CHECK(worst < 0.02, "f(r) gaussiana: error máximo %.4f con %d estrellas", worst, g.n_stars);
        double f1 = pm_growth_frac(&g, F);
        CHECK(fabs(f1 - (1 - exp(-F * F / (2 * se2))) / norm) < 0.015, "a 1 FWHM encierra %.3f", f1);
        CHECK(g.r_opt_faint <= g.r_opt_typ && g.r_opt_faint > 0.5 * F && g.r_opt_faint < 2 * F,
              "radio óptimo débil %.2f px ≤ típico %.2f px", g.r_opt_faint, g.r_opt_typ);
    }
    pm_growth_free(&g);
    pm_image_free(img);
}

static void test_diffphot(void)
{
    /* 12 cuadros con deriva y algo de rotación; una variable senoidal de
     * 0.25 mag, tres comparaciones, un chequeo y nubes en un cuadro. */
    const int W = 400, H = 300, N = 12;
    double xs[40], ys[40], fl[40];
    uint64_t keep = rng;
    for (int k = 0; k < 40; k++) { xs[k] = 20 + (W - 40) * urand(); ys[k] = 20 + (H - 40) * urand(); fl[k] = 3000 * pow(10, urand()); }
    rng = keep;
    const double px[5] = { 120.3, 250.6, 300.2, 80.7, 200.4 }, py[5] = { 100.2, 80.5, 200.8, 220.3, 150.6 };
    const double pf[5] = { 200000, 150000, 250000, 180000, 120000 };   /* brillantes: el ruido no tapa la prueba */
    uint64_t rng0 = rng;
    double truth[N];
    PmSeries s;
    pm_series_init(&s);
    char name[64], msg[300];
    for (int i = 0; i < N; i++) {
        truth[i] = 0.25 * sin(2 * M_PI * i / N);
        PmImage *img = pm_image_new(W, H, 1);
        for (int q = 0; q < W * H; q++) img->data[q] = 50 + 5 * gauss();
        double th = 0.1 * i * M_PI / 180, c = cos(th), sn = sin(th), dx = 1.7 * i, dy = 0.9 * i;
        double trans = i == 6 ? 0.6 : 1.0;
#define TX(X, Y) (200 + c * ((X) - 200) - sn * ((Y) - 150) + dx)
#define TY(X, Y) (150 + sn * ((X) - 200) + c * ((Y) - 150) + dy)
        for (int k = 0; k < 40; k++) add_gauss_star(img, TX(xs[k], ys[k]), TY(xs[k], ys[k]), fl[k] * trans, 1.4);
        for (int k = 0; k < 5; k++) {
            double f = pf[k] * trans * (k == 0 ? pow(10, -0.4 * truth[i]) : 1);
            add_gauss_star(img, TX(px[k], py[k]), TY(px[k], py[k]), f, 1.4);
        }
#undef TX
#undef TY
        char date[40];
        snprintf(date, sizeof date, "2026-12-01T02:%02d:00", i * 4);
        pm_header_set_str(img->hdr, "DATE-OBS", date, NULL);
        pm_header_set_double(img->hdr, "EXPTIME", 20, NULL);
        pm_header_set_double(img->hdr, "EGAIN", 2, NULL);
        snprintf(name, sizeof name, "dp_%02d.fits", i);
        pm_fits_write(tmp(name), img, -32, msg, sizeof msg);
        pm_image_free(img);
        pm_series_add(&s, tmp(name), msg, sizeof msg);
    }
    pm_series_sort(&s);
    s.ref = 0;
    CHECK(pm_series_analyze(&s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg) == 0, "diferencial: serie alineada (%s)", msg);
    PmDiffPhot d;
    pm_dp_init(&d);
    pm_dp_resize(&d, s.n);
    int v = pm_dp_add_star(&d, PM_DP_VAR, px[0] + 0.4, py[0] - 0.3);   /* un clic algo corrido: se recentra */
    for (int k = 1; k <= 3; k++) pm_dp_add_star(&d, PM_DP_COMP, px[k], py[k]);
    int kc = pm_dp_add_star(&d, PM_DP_CHECK, px[4], py[4]);
    CHECK(!strcmp(d.st[v].name, "V1") && !strcmp(d.st[1].name, "C1") && !strcmp(d.st[kc].name, "K1"), "nombres V1, C1, K1");
    int nm = pm_dp_measure_all(&d, &s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
    CHECK(nm == N, "diferencial: %d cuadros medidos (cada uno leído una vez)", nm);
    double mag[N], err[N], mk[N], ek[N];
    int nc[N];
    pm_dp_curve(&d, &s, v, mag, err, nc);
    pm_dp_curve(&d, &s, kc, mk, ek, NULL);
    double off = mag[0] - truth[0], worst = 0, kmean = 0, kdev = 0;
    for (int i = 0; i < N; i++) { double e = fabs(mag[i] - truth[i] - off); if (e > worst) worst = e; kmean += mk[i] / N; }
    for (int i = 0; i < N; i++) kdev = fmax(kdev, fabs(mk[i] - kmean));
    CHECK(worst < 0.006, "diferencial: la curva sigue a la variable (error máximo %.4f mag, nubes incluidas)", worst);
    CHECK(kdev < 0.006, "diferencial: el chequeo queda plano (desvío máximo %.4f mag)", kdev);
    CHECK(fabs(off - (-2.5 * log10(200000.0 / (150000 + 250000 + 180000)))) < 0.01, "diferencial: Δm respecto del ensamble (%.3f)", off);
    CHECK(nc[3] == 3 && err[3] > 0 && err[3] < 0.01, "diferencial: 3 comparaciones, error %.4f", err[3]);
    /* El mismo análisis con PSF. */
    {
        PmDiffPhot dq;
        pm_dp_init(&dq);
        pm_dp_resize(&dq, s.n);
        for (int k = 0; k < d.nst; k++) dq.st[k] = d.st[k];
        dq.nst = d.nst;
        dq.p = d.p;
        dq.p.method = PM_DP_PSF;
        pm_dp_measure_all(&dq, &s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
        double qm[N], qe[N], qk[N], qke[N];
        pm_dp_curve(&dq, &s, v, qm, qe, NULL);
        pm_dp_curve(&dq, &s, kc, qk, qke, NULL);
        double qo = NAN, qw = 0, km = 0, kd = 0;
        int qn = 0;
        for (int i = 0; i < N; i++) {
            if (!isfinite(qm[i])) continue;
            if (!isfinite(qo)) qo = qm[i] - truth[i];
            qw = fmax(qw, fabs(qm[i] - truth[i] - qo));
            km += qk[i]; qn++;
        }
        km /= qn ? qn : 1;
        for (int i = 0; i < N; i++) if (isfinite(qk[i])) kd = fmax(kd, fabs(qk[i] - km));
        CHECK(qn == N && qw < 0.003 && kd < 0.003, "diferencial con PSF: error máximo %.4f, chequeo %.4f (%d cuadros)", qw, kd, qn);
        CHECK(dq.psf[3].nstars >= 3 && isfinite(pm_dp_meas(&dq, 3, v)->qfit), "diferencial con PSF: forma con %d estrellas y qfit", dq.psf[3].nstars);
        pm_dp_free(&dq);
    }
    /* Una comparación tapada en un cuadro: la curva no se corre. */
    pm_dp_meas(&d, 4, 2)->flags = 0;
    double mag2[N], err2[N];
    pm_dp_curve(&d, &s, v, mag2, err2, nc);
    CHECK(nc[4] == 2 && fabs(mag2[4] - mag[4]) < 0.004, "diferencial: sin una comparación en un cuadro se usan las otras (%.4f)", mag2[4] - mag[4]);
    /* Con magnitudes de catálogo: en la escala del catálogo. */
    for (int k = 1; k <= 3; k++) d.st[k].cat = 12 - 2.5 * log10(pf[k] / 100000);
    pm_dp_curve(&d, &s, v, mag, err, NULL);
    CHECK(fabs(mag[0] - (12 - 2.5 * log10(200000.0 / 100000))) < 0.01, "diferencial: con catálogo V1 = %.3f", mag[0]);
    /* HJD (BQ Ind, comparado con astropy: +0.004123 d). */
    double hc = pm_helio_correction(2456888.518108, 313.890, -56.742);
    CHECK(fabs(hc - 0.004123) < 2e-5, "corrección heliocéntrica %.6f d", hc);
    CHECK(pm_dp_export_csv(&d, &s, 313.89, -56.74, tmp("dp.csv")) == 0, "exportar CSV");
    CHECK(pm_dp_export_aavso(&d, &s, v, "XYZ", "TEST VAR", "CV", 313.89, -56.74, tmp("dp_aavso.txt"), msg, sizeof msg) == 0,
          "exportar AAVSO (%s)", msg);
    CHECK(pm_dp_save(&d, tmp("dp.pmdiff")) == 0, "guardar las estrellas");
    PmDiffPhot d2;
    pm_dp_init(&d2);
    CHECK(pm_dp_load(&d2, tmp("dp.pmdiff"), msg, sizeof msg) == 0 && d2.nst == 5 && fabs(d2.st[0].x - d.st[0].x) < 1e-3 &&
          fabs(d2.st[1].cat - d.st[1].cat) < 1e-3 && d2.st[4].role == PM_DP_CHECK, "abrir las estrellas");
    pm_dp_free(&d2);
    /* Curva de la noche: guardar y volver a leer. */
    CHECK(pm_dp_save_curve(&d, &s, NULL, tmp("dp.pmcurve"), msg, sizeof msg) == 0, "guardar la curva (%s)", msg);
    PmCurve cv;
    CHECK(pm_curve_load(tmp("dp.pmcurve"), d.st[v].name, &cv, msg, sizeof msg) == 0 && cv.catalog && !strcmp(cv.star, d.st[v].name),
          "abrir la curva (%s)", msg);
    {
        int q = 0;
        for (int i = 0; i < s.n; i++) if (isfinite(mag[i])) q++;
        CHECK(cv.n == q && fabs(cv.y[0] - mag[0]) < 1e-4, "la curva guardada tiene los %d puntos (%d)", q, cv.n);
        pm_curve_free(&cv);
    }
    char nl[16];
    pm_night_label(2461375.54, nl, sizeof nl);
    CHECK(!strcmp(nl, "2026-11-30"), "la noche del 30 sigue pasada la 0 h UT (%s)", nl);
    pm_night_label(2461375.4, nl, sizeof nl);
    CHECK(!strcmp(nl, "2026-11-30"), "la noche del 30 a las 21:36 UT (%s)", nl);
    pm_dp_free(&d);
    pm_series_free(&s);
    rng = rng0;   /* que las pruebas siguientes vean los mismos números de siempre */
}

/* Montura altacimutal: el campo gira decenas de grados durante la serie.
 * Las aperturas se llevan girando las posiciones; las imágenes no se
 * remuestrean. */
static void test_field_rotation(void)
{
    const int W = 400, H = 300, N = 10;
    uint64_t rng0 = rng;
    double xs[50], ys[50], fl[50];
    for (int k = 0; k < 50; k++) { xs[k] = 20 + (W - 40) * urand(); ys[k] = 20 + (H - 40) * urand(); fl[k] = 3000 * pow(10, urand()); }
    const double px[4] = { 170.3, 240.6, 150.2, 230.7 }, py[4] = { 120.2, 110.5, 180.8, 190.3 };
    const double pf[4] = { 200000, 150000, 250000, 180000 };
    PmSeries s;
    pm_series_init(&s);
    char name[64], msg[300];
    double truth[N];
    for (int i = 0; i < N; i++) {
        truth[i] = 0.3 * sin(2 * M_PI * i / N);
        PmImage *img = pm_image_new(W, H, 1);
        for (int q = 0; q < W * H; q++) img->data[q] = 50 + 5 * gauss();
        double th = 6.0 * i * M_PI / 180, c = cos(th), sn = sin(th);   /* hasta 54° */
#define TX(X, Y) (205 + c * ((X) - 200) - sn * ((Y) - 150))
#define TY(X, Y) (148 + sn * ((X) - 200) + c * ((Y) - 150))
        for (int k = 0; k < 50; k++) add_gauss_star(img, TX(xs[k], ys[k]), TY(xs[k], ys[k]), fl[k], 1.4);
        for (int k = 0; k < 4; k++) add_gauss_star(img, TX(px[k], py[k]), TY(px[k], py[k]), pf[k] * (k == 0 ? pow(10, -0.4 * truth[i]) : 1), 1.4);
#undef TX
#undef TY
        char date[40];
        snprintf(date, sizeof date, "2026-12-01T03:%02d:00", i * 5);
        pm_header_set_str(img->hdr, "DATE-OBS", date, NULL);
        pm_header_set_double(img->hdr, "EXPTIME", 20, NULL);
        pm_header_set_double(img->hdr, "EGAIN", 2, NULL);
        snprintf(name, sizeof name, "rot_%02d.fits", i);
        pm_fits_write(tmp(name), img, -32, msg, sizeof msg);
        pm_image_free(img);
        pm_series_add(&s, tmp(name), msg, sizeof msg);
    }
    pm_series_sort(&s);
    s.ref = 0;
    pm_series_analyze(&s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
    int ok = 1;
    for (int i = 0; i < N; i++)
        if (s.f[i].state != PM_FR_OK || fabs(-pm_xform_rotation_deg(&s.f[i].xf) - 6.0 * i) > 0.05) ok = 0;
    CHECK(ok, "giro de campo: la serie mide el giro de cada cuadro (hasta 54°)");
    PmDiffPhot d;
    pm_dp_init(&d);
    pm_dp_resize(&d, s.n);
    int v = pm_dp_add_star(&d, PM_DP_VAR, px[0], py[0]);
    for (int k = 1; k < 4; k++) pm_dp_add_star(&d, PM_DP_COMP, px[k], py[k]);
    pm_dp_measure_all(&d, &s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
    double mag[N], err[N];
    pm_dp_curve(&d, &s, v, mag, err, NULL);
    double off = 0, worst = 0, emax = 0;
    for (int i = 0; i < N; i++) off += (mag[i] - truth[i]) / N;
    for (int i = 0; i < N; i++) { worst = fmax(worst, isfinite(mag[i]) ? fabs(mag[i] - truth[i] - off) : 9); emax = fmax(emax, err[i]); }
    /* dentro de 3 veces el error de cada punto (unos 0.004 mag) */
    CHECK(worst < 3 * emax, "giro de campo: la curva de la variable sin remuestrear (error máximo %.4f mag)", worst);
    pm_dp_free(&d);
    pm_series_free(&s);
    rng = rng0;
}

static void test_series(void)
{
    /* 8 cuadros: deriva y rotación, uno con nubes (flujo × 0.5). */
    const int W = 400, H = 300, N = 8;
    double xs[60], ys[60], fl[60];
    uint64_t keep = rng;
    for (int k = 0; k < 60; k++) { xs[k] = 20 + (W - 40) * urand(); ys[k] = 20 + (H - 40) * urand(); fl[k] = 3000 * pow(10, 1.5 * urand()); }
    rng = keep;
    PmSeries s;
    pm_series_init(&s);
    char name[64], msg[300];
    double rot[N], dx[N], dy[N];
    for (int i = 0; i < N; i++) {
        rot[i] = 0.15 * i; dx[i] = 2.3 * i; dy[i] = -1.1 * i;
        PmImage *img = pm_image_new(W, H, 1);
        for (int q = 0; q < W * H; q++) img->data[q] = 400 + 4 * gauss();
        double th = rot[i] * M_PI / 180, c = cos(th), sn = sin(th);
        double trans = i == 5 ? 0.5 : 1.0;
        for (int k = 0; k < 60; k++) {
            /* posición en el cuadro i = R·(p − centro) + centro + d */
            double x = 200 + c * (xs[k] - 200) - sn * (ys[k] - 150) + dx[i];
            double y = 150 + sn * (xs[k] - 200) + c * (ys[k] - 150) + dy[i];
            add_gauss_star(img, x, y, fl[k] * trans, 1.3 + 0.05 * i);
        }
        char date[40];
        snprintf(date, sizeof date, "2026-12-01T0%d:%02d:00", 1 + i / 6, (i * 10) % 60);
        pm_header_set_str(img->hdr, "DATE-OBS", date, NULL);
        pm_header_set_double(img->hdr, "EXPTIME", 30, NULL);
        snprintf(name, sizeof name, "serie_%02d.fits", N - 1 - i);   /* nombres al revés: se ordena por hora */
        pm_fits_write(tmp(name), img, -32, msg, sizeof msg);
        pm_image_free(img);
        CHECK(pm_series_add(&s, tmp(name), msg, sizeof msg) == 0, "agregar %s", name);
    }
    pm_series_sort(&s);
    CHECK(s.n == N && s.f[0].jd < s.f[N - 1].jd, "ordenada por hora");
    s.ref = 0;
    CHECK(pm_series_analyze(&s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg) == 0, "análisis: %s", msg);
    double worst = 0;
    for (int i = 0; i < N; i++) {
        PmFrame *f = &s.f[i];
        CHECK(f->state == PM_FR_OK, "cuadro %d analizado (%s)", i, f->why);
        /* La transformación del cuadro i a la referencia debe llevar la
         * estrella 0 a su lugar en la referencia. */
        double th = rot[i] * M_PI / 180, c = cos(th), sn = sin(th);
        double x = 200 + c * (xs[0] - 200) - sn * (ys[0] - 150) + dx[i];
        double y = 150 + sn * (xs[0] - 200) + c * (ys[0] - 150) + dy[i];
        double X, Y;
        pm_xform_apply(&f->xf, x, y, &X, &Y);
        double e = hypot(X - xs[0], Y - ys[0]);
        if (e > worst) worst = e;
    }
    CHECK(worst < 0.1, "transformaciones sin remuestrear: error máximo %.3f px", worst);
    CHECK(fabs(s.f[5].transp - 0.5) < 0.05 && fabs(s.f[3].transp - 1) < 0.05, "transparencia: nubes %.2f, despejado %.2f",
          s.f[5].transp, s.f[3].transp);
    CHECK(s.f[N - 1].fwhm > s.f[0].fwhm, "el FWHM sigue el seeing (%.2f → %.2f)", s.f[0].fwhm, s.f[N - 1].fwhm);
    CHECK(s.f[0].thumb && s.f[0].tw == W && s.f[0].th == H, "miniaturas");
    CHECK(pm_series_save(&s, tmp("serie.pmseries")) == 0, "guardar la serie");
    PmSeries s2;
    pm_series_init(&s2);
    CHECK(pm_series_load(&s2, tmp("serie.pmseries"), msg, sizeof msg) == 0 && s2.n == N && s2.ref == 0, "abrir la serie");
    pm_series_free(&s2);
    pm_series_free(&s);
}

static void test_limmag(void)
{
    /* Campo con función de luminosidad N(m) ∝ 10^(0.35 m) entre m = 9 y 19,
     * ZP verdadero 21.3 (F/t = 10^(−0.4 (m − ZP))), t = 60 s, ruido de Poisson
     * y de lectura. Se calibra con tres estrellas y se compara con la
     * completitud verdadera (fracción de las inyectadas que se recuperan). */
    const int W = 900, H = 700, NS = 3000;
    const double ZP = 21.3, T = 60, sig = 1.3, sl = 0.35;
    PmImage *img = pm_image_new(W, H, 1);
    pm_header_set_double(img->hdr, "EXPTIME", T, NULL);
    pm_header_set_double(img->hdr, "GAIN", 1.5, NULL);
    pm_header_set_double(img->hdr, "RDNOISE", 6, NULL);
    for (int i = 0; i < W * H; i++) img->data[i] = 600;
    double *mx = malloc(sizeof(double) * NS), *my = malloc(sizeof(double) * NS), *mm = malloc(sizeof(double) * NS);
    double a = pow(10, sl * 9), b = pow(10, sl * 19);
    for (int k = 0; k < NS; k++) {
        mx[k] = 15 + (W - 30) * urand();
        my[k] = 15 + (H - 30) * urand();
        mm[k] = log10(a + (b - a) * urand()) / sl;      /* muestreo de la ley de potencias */
        add_gauss_star(img, mx[k], my[k], T * pow(10, -0.4 * (mm[k] - ZP)), sig);
    }
    for (int i = 0; i < W * H; i++) {
        double v = img->data[i];
        img->data[i] = (float)(v + sqrt(v / 1.5) * gauss() + 6 / 1.5 * gauss());
    }
    /* Dos estrellas saturadas (cima plana en 60000 ADU), sin límite configurado. */
    add_gauss_star(img, 300.3, 200.6, 4e7, sig);
    add_gauss_star(img, 640.8, 480.1, 2e7, sig);
    for (int i = 0; i < W * H; i++) if (img->data[i] > 60000) img->data[i] = 60000;
    /* Tres estrellas de calibración: las más brillantes que no saturan (no hay saturación acá). */
    PmLimCal cal[80];
    int nc = 0;
    for (int k = 0; k < NS && nc < 3; k++)
        if (mm[k] > 11 && mm[k] < 12.5 && mx[k] > 60 && my[k] > 60 && mx[k] < W - 60 && my[k] < H - 60) {
            cal[nc].x = mx[k]; cal[nc].y = my[k]; cal[nc].mag = mm[k]; nc++;
        }
    PmLimParams p;
    pm_limmag_defaults(&p);
    p.cal = cal;
    p.ncal = nc;
    /* Además, un «catálogo» de 70 estrellas débiles (16 a 19.5) para la
     * completitud directa, como en la práctica con SExtractor. */
    PmLimCal cal2[80];
    int nc2 = 0;
    for (int k = 0; k < nc; k++) cal2[nc2++] = cal[k];
    for (int k = 0; k < NS && nc2 < 73; k++)
        if (mm[k] > 16 && mm[k] < 19.5 && mx[k] > 40 && my[k] > 40 && mx[k] < W - 40 && my[k] < H - 40) {
            cal2[nc2].x = mx[k]; cal2[nc2].y = my[k]; cal2[nc2].mag = mm[k]; nc2++;
        }
    PmLimResult r;
    char msg[300];
    CHECK(pm_limmag_measure(img, 0, &p, &r, msg, sizeof msg) == 0, "magnitud límite: %s", msg);
    if (r.n) {
        CHECK(r.zp_mode == PM_ZP_STARS && fabs(r.zp + r.dm_big - ZP) < 0.03, "ZP con %d estrellas: %.3f + pérdida %.3f (verdadero %.3f)",
              r.ncal_used, r.zp, r.dm_big, ZP);
        CHECK(r.n_sat >= 2 && fabs(r.saturation - 58800) < 1, "saturación detectada sola: %d estrellas, nivel %.0f", r.n_sat, r.saturation);
        CHECK(fabs(r.slope - sl) < 0.06 && !r.slope_fixed, "pendiente de log N: %.3f (verdadera %.2f)", r.slope, sl);
        /* Completitud verdadera por intervalos de 0.25 mag. */
        double comp[60], m50 = NAN;
        for (int q = 0; q < 60; q++) {
            double lo = 14 + q * 0.125, hi = lo + 0.25;
            int ni = 0, nd = 0;
            for (int k = 0; k < NS; k++) {
                if (mm[k] < lo || mm[k] >= hi) continue;
                ni++;
                for (int i = 0; i < r.n; i++)
                    if (r.s[i].status == PM_LIM_OK && fabs(r.s[i].x - mx[k]) < 1.5 && fabs(r.s[i].y - my[k]) < 1.5) { nd++; break; }
            }
            comp[q] = ni ? (double)nd / ni : NAN;
            if (isnan(m50) && q > 0 && comp[q] < 0.5 && comp[q - 1] >= 0.5)
                m50 = lo + 0.125 - 0.125 * (0.5 - comp[q]) / (comp[q - 1] - comp[q]) + 0.125;
        }
        CHECK(isfinite(r.m_50) && fabs(r.m_50 - m50) < 0.3, "50 %% de completitud: %.2f (verdadero %.2f), codo %.2f",
              r.m_50, m50, r.m_turn);
        CHECK(fabs(r.m_snr_meas - r.m_snr_ccd) < 0.25, "m(SNR=5): medida %.2f, ecuación CCD %.2f", r.m_snr_meas, r.m_snr_ccd);
        printf("    %d fuentes (%d útiles); FWHM %.2f px, apertura %.2f px; m_lim: codo %.2f, 50%% %.2f, SNR5 %.2f / %.2f\n",
               r.n, r.n_ok, r.fwhm, r.r_ap, r.m_turn, r.m_50, r.m_snr_meas, r.m_snr_ccd);
        CHECK(r.snr_at_thr > 1.5 && r.snr_at_thr < 8, "SNR en apertura de lo que apenas pasa el umbral de 4σ filtrado: %.1f", r.snr_at_thr);
        p.bin = 0.5;
        pm_limmag_rebin(&r, &p);
        CHECK(r.nb > 0 && fabs(r.bin - 0.5) < 1e-9, "reagrupar sin medir de nuevo");
        PmLimResult r2;
        p.bin = 0.25;
        p.cal = cal2;
        p.ncal = nc2;
        CHECK(pm_limmag_measure(img, 0, &p, &r2, msg, sizeof msg) == 0 && fabs(r2.zp - r.zp) < 0.02,
              "con %d estrellas de catálogo: ZP %.3f (con las de SNR ≥ %.0f)", nc2, r2.zp, r2.zp_snr_cut);
        CHECK(isfinite(r2.m50_cat) && fabs(r2.m50_cat - m50) < 0.4, "completitud con el catálogo: 50 %% en %.2f (verdadero %.2f), "
              "la más débil detectada %.2f", r2.m50_cat, m50, r2.m_cat_faint_det);
        pm_limmag_free(&r2);
    }
    pm_limmag_free(&r);
    free(mx); free(my); free(mm);
    pm_image_free(img);
}

/* Campos de estándares sintéticos: m_inst − M = Z + k·X + ε·c. */
static void sc_make_image(const char *path, double dx, double dy, const double *xs, const double *ys, const double *minst, int n,
                          double X, const char *filt, double t, const char *date)
{
    const int W = 420, H = 320;
    PmImage *img = pm_image_new(W, H, 1);
    for (int i = 0; i < W * H; i++) img->data[i] = 300;
    for (int k = 0; k < n; k++) add_gauss_star(img, xs[k] + dx, ys[k] + dy, t * pow(10, -0.4 * minst[k]), 1.4);
    for (int i = 0; i < W * H; i++) { double v = img->data[i]; img->data[i] = (float)(v + sqrt(v / 2.0) * gauss() + 3 * gauss()); }
    pm_header_set_double(img->hdr, "AIRMASS", X, NULL);
    pm_header_set_str(img->hdr, "FILTER", filt, NULL);
    pm_header_set_double(img->hdr, "EXPTIME", t, NULL);
    pm_header_set_double(img->hdr, "GAIN", 2.0, NULL);
    pm_header_set_str(img->hdr, "DATE-OBS", date, NULL);
    char msg[200];
    pm_fits_write(path, img, -32, msg, sizeof msg);
    pm_image_free(img);
}

static void test_stdcal(void)
{
    /* Airmass: Hardie a 30° de altura ≈ 1.995; altitud de un objeto en el cenit. */
    {   /* MaxIm DL sin sitio: SITELAT = SITELONG = '00 00 00' y AIRMASS para el ecuador (BQ Ind, OALM, 2014-08-19). */
        PmHeader *h = pm_header_new();
        pm_header_set_str(h, "OBJCTRA", "20 55 34", NULL);
        pm_header_set_str(h, "OBJCTDEC", "-56 44 31", NULL);
        pm_header_set_str(h, "SITELAT", "00 00 00", NULL);
        pm_header_set_str(h, "SITELONG", "00 00 00", NULL);
        pm_header_set_double(h, "AIRMASS", 1.918, NULL);
        double jd = 2456888.51811;   /* 2014-08-19 00:26 UT */
        int src = -1;
        double X0 = pm_airmass_for(h, jd, NAN, NAN, &src);
        CHECK(pm_header_site_unset(h) && isnan(X0), "sitio 0,0 sin sitio configurado: X = %g (no la AIRMASS falsa)", X0);
        double X = pm_airmass_for(h, jd, -34.755, -56.19, &src);
        CHECK(src == 2 && fabs(X - 1.19) < 0.02, "sitio 0,0: X recalculada con Los Molinos = %.3f (la cabecera decía 1.918)", X);
        pm_header_set_str(h, "SITELAT", "-34 45 18", NULL);
        X = pm_airmass_for(h, jd, NAN, NAN, &src);
        CHECK(src == 1 && fabs(X - 1.918) < 1e-6, "con sitio en la cabecera se respeta AIRMASS");
        pm_header_free(h);
    }
    CHECK(fabs(pm_airmass_hardie(30) - 1.9949) < 0.002 && fabs(pm_airmass_hardie(90) - 1) < 1e-9, "Hardie: X(30°) = %.4f", pm_airmass_hardie(30));
    double v; int sx;
    CHECK(pm_parse_angle("-34 52 30", &v, &sx) && fabs(v + 34.875) < 1e-9 && sx, "ángulo sexagesimal %.4f", v);
    {
        /* Una estrella en el meridiano, dec = lat → altura 90°. */
        double jd = 2461375.6, lon = -56.0, lat = -34.9;
        double gmst = fmod(280.46061837 + 360.98564736629 * (jd - 2451545.0), 360);
        double ra = fmod(gmst + lon + 720, 360);
        CHECK(fabs(pm_altitude(jd, ra, lat, lat, lon) - 90) < 1e-6, "altura en el cenit %.6f", pm_altitude(jd, ra, lat, lat, lon));
    }
    const char *bands[3] = { "B", "V", "R" };
    const double Zt[3] = { -21.90, -22.20, -22.35 }, kt[3] = { 0.25, 0.15, 0.10 }, et[3] = { 0.06, -0.04, 0.03 };
    /* color para cada banda: B y V con B−V, R con V−R */
    const int NF = 3, NS = 14;
    const double Xf[3] = { 1.08, 1.45, 1.95 };
    PmScField F[3];
    memset(F, 0, sizeof F);
    PmScParams sp;
    pm_sc_params_defaults(&sp);
    char path[600], msg[400];
    for (int fi = 0; fi < NF; fi++) {
        double xs[NS + 20], ys[NS + 20], V[NS + 20], BV[NS + 20], VR[NS + 20];
        snprintf(F[fi].name, sizeof F[fi].name, "L%d", fi + 1);
        {
            char cn[32];
            snprintf(cn, sizeof cn, "cat_%d.csv", fi + 1);
            snprintf(path, sizeof path, "%s", tmp(cn));
        }
        FILE *f = fopen(path, "w");
        fprintf(f, "# catálogo sintético\nid, x, y, V, B-V, V-R\n");
        for (int k = 0; k < NS + 20; k++) {
            xs[k] = 30 + 360 * urand(); ys[k] = 30 + 260 * urand();
            V[k] = 11 + 3 * urand(); BV[k] = 0.1 + 1.4 * urand(); VR[k] = 0.05 + 0.55 * BV[k] + 0.03 * gauss();
            if (k < NS) fprintf(f, "S%d-%02d, %.3f, %.3f, %.3f, %.3f, %.3f\n", fi + 1, k + 1, xs[k] + 0.5, ys[k] + 0.5, V[k], BV[k], VR[k]);
        }
        fclose(f);
        CHECK(pm_sc_catalog_load(path, &F[fi].cat, msg, sizeof msg) == 0 && F[fi].cat.n == NS && F[fi].cat.nb == 3,
              "catálogo del campo %d: %d estrellas, %d bandas", fi + 1, F[fi].cat.n, F[fi].cat.nb);
        F[fi].has_cat = 1;
        for (int b = 0; b < 3; b++) {
            double mi[NS + 20];
            for (int k = 0; k < NS + 20; k++) {
                double M = b == 0 ? V[k] + BV[k] : b == 1 ? V[k] : V[k] - VR[k];
                double c = b == 2 ? VR[k] : BV[k];
                mi[k] = M + Zt[b] + kt[b] * Xf[fi] + et[b] * c;
            }
            char fname[64], date[40];
            snprintf(fname, sizeof fname, "sc_%d_%s.fits", fi + 1, bands[b]);
            snprintf(date, sizeof date, "2026-12-01T03:%02d:00", 10 * fi + 3 * b);
            const char *filt = b == 0 ? "Johnson B" : b == 1 ? "V" : "Rc";
            sc_make_image(tmp(fname), b * 3.3, -b * 2.1, xs, ys, mi, NS + 20, Xf[fi], filt, 20, date);
            F[fi].im = realloc(F[fi].im, sizeof(PmScImage) * (size_t)(F[fi].nim + 1));
            CHECK(pm_sc_image_init(&F[fi].im[F[fi].nim], tmp(fname), &sp, msg, sizeof msg) == 0, "imagen %s", fname);
            F[fi].nim++;
        }
    }
    CHECK(!strcmp(F[0].im[0].band, "B") && !strcmp(F[0].im[2].band, "R") && F[0].im[0].airmass_src == 1, "bandas «Johnson B» → %s, «Rc» → %s",
          F[0].im[0].band, F[0].im[2].band);
    PmScObs *o;
    int no;
    CHECK(pm_sc_measure(F, NF, &sp, &o, &no, NULL, NULL, msg, sizeof msg) == 0 && no >= 0.9 * NF * 3 * NS, "mediciones: %d (%s)", no, msg);
    PmScFitCfg cfg[3];
    PmScFit fit[3];
    for (int b = 0; b < 3; b++) {
        memset(&cfg[b], 0, sizeof cfg[b]);
        snprintf(cfg[b].band, sizeof cfg[b].band, "%s", bands[b]);
        snprintf(cfg[b].color, sizeof cfg[b].color, "%s", b == 2 ? "V-R" : "B-V");
        cfg[b].fit_k = cfg[b].fit_eps = 1;
        cfg[b].clip = 2.5;
        int rc = pm_sc_fit(F, NF, o, no, &cfg[b], &fit[b]);
        CHECK(rc == 0 && fabs(fit[b].k - kt[b]) < 0.02 && fabs(fit[b].eps - et[b]) < 0.015 && fabs(fit[b].Z - Zt[b]) < 0.03 && fit[b].rms < 0.02,
              "%s: Z %.3f±%.3f k′ %.3f±%.3f ε %.3f±%.3f rms %.3f (%d/%d) %s", bands[b], fit[b].Z, fit[b].eZ, fit[b].k, fit[b].ek,
              fit[b].eps, fit[b].eeps, fit[b].rms, fit[b].nused, fit[b].n, fit[b].msg);
    }
    PmScStd *sd;
    int nsd;
    CHECK(pm_sc_invert(F, NF, o, no, cfg, fit, 3, &sd, &nsd) == 0 && nsd > 30, "inversión: %d estrellas", nsd);
    /* Las que no tienen vecinas dentro de la apertura deben salir al centésimo. */
    int good = 0, tot = 0;
    for (int i = 0; i < nsd; i++)
        for (int b = 0; b < 3; b++) {
            int ci = pm_sc_band(&F[sd[i].field].cat, bands[b]);
            double d = sd[i].M[b] - F[sd[i].field].cat.s[sd[i].star].mag[ci];
            if (!isfinite(d)) continue;
            tot++;
            good += fabs(d) < 0.03;
        }
    CHECK(good >= 0.9 * tot, "magnitudes estándar recuperadas: %d de %d con error < 0.03", good, tot);
    free(sd);
    /* Mismo campo a varias alturas, sin catálogo: Bouguer. */
    {
        PmScField B;
        memset(&B, 0, sizeof B);
        snprintf(B.name, sizeof B.name, "M");
        double xs[40], ys[40], mi[40], mv[40];
        for (int k = 0; k < 40; k++) { xs[k] = 30 + 360 * urand(); ys[k] = 30 + 260 * urand(); mv[k] = 10.5 + 3 * urand(); }
        const double Xs[5] = { 1.05, 1.25, 1.55, 1.9, 2.4 };
        for (int j = 0; j < 5; j++) {
            for (int k = 0; k < 40; k++) mi[k] = mv[k] - 22.2 + 0.18 * Xs[j];
            char fname[64], date[40];
            snprintf(fname, sizeof fname, "bg_%d.fits", j);
            snprintf(date, sizeof date, "2026-12-01T0%d:00:00", j + 1);
            sc_make_image(tmp(fname), 1.5 * j, 0.7 * j, xs, ys, mi, 40, Xs[j], "V", 20, date);
            B.im = realloc(B.im, sizeof(PmScImage) * (size_t)(B.nim + 1));
            pm_sc_image_init(&B.im[B.nim++], tmp(fname), &sp, msg, sizeof msg);
        }
        PmScObs *ob;
        int nob;
        CHECK(pm_sc_measure(&B, 1, &sp, &ob, &nob, NULL, NULL, msg, sizeof msg) == 0, "Bouguer: mediciones %d", nob);
        PmScFit bf;
        CHECK(pm_sc_bouguer(ob, nob, "V", 2.5, &bf) == 0 && fabs(bf.k - 0.18) < 0.01, "Bouguer sin catálogo: k′ = %.4f ± %.4f con %d estrellas (verdadero 0.18)",
              bf.k, bf.ek, bf.nstars);
        free(ob);
        pm_sc_field_free(&B);
    }
    free(o);
    for (int i = 0; i < NF; i++) pm_sc_field_free(&F[i]);
}

static void test_platesolve(void)
{
    /* Campo de 0.5° con estrellas en un catálogo CSV (ra, dec, mag); imagen con
     * 1.25″/px, girada 12°, y el centro de la cabecera corrido 3′. */
    const int W = 800, H = 600, NS = 400;
    const double ra0 = 150.25, dec0 = -34.6, sc = 1.25, rot = 12 * M_PI / 180;
    PmImage *img = pm_image_new(W, H, 1);
    for (int i = 0; i < W * H; i++) img->data[i] = 500;
    FILE *f = fopen(tmp("gaia.csv"), "w");
    fprintf(f, "ra,dec,mag\n");
    for (int k = 0; k < NS; k++) {
        double xi = (urand() - 0.5) * 0.45 * M_PI / 180, eta = (urand() - 0.5) * 0.4 * M_PI / 180, ra, dec;
        tan_deproject(ra0, dec0, xi, eta, &ra, &dec);
        double m = 10 + 6 * pow(urand(), 0.5);
        fprintf(f, "%.7f,%.7f,%.2f\n", ra, dec, m);
        /* píxel (memoria, centro del primer píxel en 0.5): u = R(−rot)·(xi, eta)/sc */
        double u = (cos(rot) * xi + sin(rot) * eta) * 206264.806 / sc, v = (-sin(rot) * xi + cos(rot) * eta) * 206264.806 / sc;
        double x = W / 2.0 + u, y = H / 2.0 + v;
        if (x > 3 && y > 3 && x < W - 3 && y < H - 3) add_gauss_star(img, x, y, 2e6 * pow(10, -0.4 * (m - 10)), 1.3);
    }
    fclose(f);
    for (int i = 0; i < W * H; i++) img->data[i] += (float)(sqrt(img->data[i]) * gauss());
    char ra_s[32], de_s[32];
    pm_fmt_ra(ra0 + 3.0 / 60 / cos(dec0 * M_PI / 180), ra_s, sizeof ra_s);
    pm_fmt_dec(dec0 - 1.0 / 60, de_s, sizeof de_s);
    pm_header_set_str(img->hdr, "OBJCTRA", ra_s, NULL);
    pm_header_set_str(img->hdr, "OBJCTDEC", de_s, NULL);
    pm_header_set_str(img->hdr, "DATE-OBS", "2026-12-01T03:00:00", NULL);
    {
        char m0[200];
        pm_header_set_double(img->hdr, "FOCALLEN", 620, NULL);
        pm_header_set_double(img->hdr, "XPIXSZ", 3.75, NULL);
        pm_fits_write(tmp("ps.fits"), img, -32, m0, sizeof m0);
    }
    PmSolveParams sp;
    pm_solve_defaults(&sp);
    sp.catalog = PM_CAT_CSV;
    snprintf(sp.csv, sizeof sp.csv, "%s", tmp("gaia.csv"));
    sp.scale = 1.3;
    sp.mag_bright = 5;
    sp.mag_faint = 20;
    PmSolveResult r;
    char msg[600];
    int rc = pm_plate_solve(img, &sp, &r, msg, sizeof msg);
    CHECK(rc == 0, "solución de placa: %s", msg);
    if (!rc) {
        Wcs w;
        CHECK(wcs_from_header(img->hdr, &w) == 1, "el WCS quedó en la cabecera");
        double a, d;
        wcs_pix2sky(&w, W / 2.0 - 0.5, H / 2.0 - 0.5, &a, &d);   /* centro de la imagen = (ra0, dec0) */
        double err = hypot((a - ra0) * cos(dec0 * M_PI / 180), d - dec0) * 3600;
        CHECK(err < 0.3 && fabs(r.scale - sc) < 0.002 && fmin(fabs(r.rotation - 12), fabs(r.rotation - 348)) < 0.1, "centro a %.2f″, escala %.4f″/px, ángulo %.2f°, %d estrellas, rms %.2f″",
              err, r.scale, r.rotation, r.nused, r.rms_ra);
        double s2 = 0;
        CHECK(pm_header_get_double(img->hdr, "CD1_1", &s2), "CD1_1 en la cabecera");
    }
    pm_solve_result_free(&r);
    pm_image_free(img);
}

static void test_contour_comet_deconv(void)
{
    /* Isofotas de una gaussiana: círculos de radio σ·sqrt(2·ln(A/L)). */
    const int W = 120, H = 100;
    PmImage *img = pm_image_new(W, H, 1);
    double A = 10000, sg = 6, cx = 60.3, cy = 49.7;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
            img->data[y * W + x] = (float)(100 + A * exp(-(dx * dx + dy * dy) / (2 * sg * sg)));
        }
    double lev[3] = { 100 + 1000, 100 + 3000, 100 + 8000 };
    PmContours ct = { 0 };
    CHECK(pm_contours(img, 0, 0, 0, W, H, lev, 3, &ct) == 0 && ct.n > 30, "isofotas: %d segmentos", ct.n);
    double worst = 0;
    for (int i = 0; i < ct.n; i++) {
        double mx = 0.5 * (ct.xy[4 * i] + ct.xy[4 * i + 2]), my = 0.5 * (ct.xy[4 * i + 1] + ct.xy[4 * i + 3]);
        double r = hypot(mx - cx, my - cy), rt = sg * sqrt(2 * log(A / (lev[ct.lev[i]] - 100)));
        if (fabs(r - rt) > worst) worst = fabs(r - rt);
    }
    CHECK(worst < 0.15, "radio de las isofotas: error máximo %.3f px", worst);
    pm_contours_free(&ct);
    double lv[8];
    CHECK(pm_contour_levels(100, 10, 10100, 3, 8, 1, lv) == 8 && fabs(lv[0] - 130) < 1e-9 && fabs(lv[7] - (100 + 9500)) < 1e-6 &&
          fabs((lv[2] - 100) / (lv[1] - 100) - (lv[1] - 100) / (lv[0] - 100)) < 1e-9, "niveles logarítmicos");
    PmImage *bands = pm_isophote_bands(img, lev, 3);
    CHECK(bands && bands->data[(int)cy * W + (int)cx] == (float)lev[2] && bands->data[0] < lev[0], "bandas de isofotas");
    pm_image_free(bands);
    pm_image_free(img);

    /* Coma 1/ρ con un chorro radial hacia +x: la división azimutal da ≈ 1
     * fuera del chorro, y Larson-Sekanina realza el chorro y casi anula lo redondo. */
    const int N = 160;
    PmImage *cm = pm_image_new(N, N, 1);
    double ox = 80.0, oy = 80.0;
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            double dx = x + 0.5 - ox, dy = y + 0.5 - oy, r = hypot(dx, dy), th = atan2(dy, dx);
            double v = 200 + 5000 / fmax(r, 1);
            v += 2000 / fmax(r, 1) * exp(-th * th / (2 * 0.08 * 0.08));     /* chorro de ~5° hacia +x */
            cm->data[y * N + x] = (float)v;
        }
    double bx = 78, by = 83;
    pm_bright_center(cm, 0, &bx, &by, 8);
    CHECK(hypot(bx - ox, by - oy) < 1.0, "centro de brillo (%.2f, %.2f)", bx, by);
    PmImage *az = pm_azimuthal_div(cm, ox, oy, 200);
    PmImage *rh = pm_radial_rho(cm, ox, oy, 200);
    PmImage *ls = pm_larson_sekanina(cm, ox, oy, 0, 15);
    CHECK(az && rh && ls, "filtros de cometas");
    if (az && rh && ls) {
        int pj = (int)oy, pjet = (int)(ox + 40), pback = (int)(ox - 40);   /* a 40 px: en el chorro y del lado opuesto */
        double a_back = az->data[pj * N + pback], a_side = az->data[(int)(oy + 40) * N + (int)ox];
        CHECK(fabs(a_back - 1) < 0.03 && fabs(a_side - 1) < 0.03 && az->data[pj * N + pjet] > 1.2,
              "perfil azimutal: lejos del chorro %.3f y %.3f, en el chorro %.2f", a_back, a_side, az->data[pj * N + pjet]);
        double r_a = rh->data[pj * N + pback], r_b = rh->data[(int)(oy + 25) * N + (int)ox];
        CHECK(fabs(r_a - r_b) / r_b < 0.03, "1/ρ: coma uniforme (%.1f y %.1f)", r_a, r_b);
        double l_jet = ls->data[pj * N + pjet], l_back = ls->data[pj * N + pback];
        CHECK(l_jet > 20 * fabs(l_back) && l_jet > 50, "Larson-Sekanina: chorro %.1f, coma redonda %.2f", l_jet, l_back);
    }
    pm_image_free(az); pm_image_free(rh); pm_image_free(ls);
    pm_image_free(cm);

    /* FFT de ida y vuelta. */
    float f[2 * 16 * 8], g[2 * 16 * 8];
    for (int i = 0; i < 16 * 8; i++) { f[2 * i] = (float)gauss(); f[2 * i + 1] = 0; }
    memcpy(g, f, sizeof f);
    pm_fft2d(g, 16, 8, 0);
    double dc = 0;
    for (int i = 0; i < 16 * 8; i++) dc += f[2 * i];
    pm_fft2d(g, 16, 8, 1);
    double e = 0;
    for (int i = 0; i < 2 * 16 * 8; i++) e = fmax(e, fabs(g[i] - f[i]));
    CHECK(e < 1e-5, "FFT ida y vuelta: error %.2g", e);

    /* Richardson-Lucy: una doble de 4 px borroneada con σ = 2 se separa, y el flujo se conserva. */
    const int M = 64;
    PmImage *db = pm_image_new(M, M, 1);
    for (int i = 0; i < M * M; i++) db->data[i] = 100;
    add_gauss_star(db, 30.0, 32.0, 50000, 2.0);
    add_gauss_star(db, 34.0, 32.0, 50000, 2.0);
    for (int i = 0; i < M * M; i++) db->data[i] += (float)(sqrt(db->data[i]) * 0.3 * gauss());
    PmDeconvParams dp;
    pm_deconv_defaults(&dp);
    dp.fwhm = 2.0 * 2.35482;
    dp.iterations = 60;
    dp.bg = 100;
    char msg[200];
    PmImage *dc2 = pm_richardson_lucy(db, &dp, NULL, NULL, msg, sizeof msg);
    CHECK(dc2 != NULL, "Richardson-Lucy: %s", dc2 ? "ok" : msg);
    if (dc2) {
        double mid0 = db->data[31 * M + 31] + db->data[31 * M + 32], pk0 = db->data[31 * M + 29] + db->data[31 * M + 30];
        double mid1 = dc2->data[31 * M + 31] + dc2->data[31 * M + 32], pk1 = dc2->data[31 * M + 29] + dc2->data[31 * M + 30];
        double f0 = 0, f1 = 0;
        /* En una apertura de 12 px (en el fondo, la positividad rectifica el ruido y suma un poco). */
        for (int y = 0; y < M; y++)
            for (int x = 0; x < M; x++)
                if (hypot(x + 0.5 - 32, y + 0.5 - 32) < 12) { f0 += db->data[y * M + x] - 100; f1 += dc2->data[y * M + x] - 100; }
        CHECK(pk1 / mid1 > 1.3 * pk0 / mid0 && pk1 / mid1 > 1.2, "la doble se separa: pico/valle %.2f → %.2f", pk0 / mid0, pk1 / mid1);
        CHECK(fabs(f1 - f0) / f0 < 0.02, "flujo de la doble conservado: %.0f → %.0f", f0, f1);
    }
    pm_image_free(dc2);
    pm_image_free(db);
}


static void test_period(void)
{
    /* Variable de P = 0.3127 d con armónico, 3 noches de 5 h, ruido 0.01 mag. */
    const double P = 0.3127;
    double t[300], y[300], e[300];
    int n = 0;
    for (int night = 0; night < 3; night++)
        for (int k = 0; k < 100; k++) {
            double tt = 2460000.6 + night * 1.0 + 0.003 * k;
            double ph = 2 * M_PI * (tt - 2460000.0) / P;
            t[n] = tt;
            y[n] = 0.15 * sin(ph) + 0.05 * sin(2 * ph + 1) + 0.01 * gauss();
            e[n] = 0.01;
            n++;
        }
    double span = t[n - 1] - t[0];
    int nf = pm_period_grid(0.05, 2.0, span, 10, NULL, 1000000);
    CHECK(nf > 100, "grilla de frecuencias: %d", nf);
    double *f = malloc(sizeof(double) * (size_t)nf), *pw = malloc(sizeof(double) * (size_t)nf);
    pm_period_grid(0.05, 2.0, span, 10, f, nf);
    int idx[5];
    CHECK(pm_lomb_scargle(t, y, e, n, f, nf, pw) == 0, "Lomb-Scargle corre");
    pm_period_peaks(pw, nf, 1, 3, 5, idx);
    {
        /* Con una grilla gruesa (sobremuestreo 1) el afinado tiene que llegar a 0.05 %. */
        int nc = pm_period_grid(0.05, 2.0, span, 1, NULL, 1000000);
        double *fc = malloc(sizeof(double) * (size_t)nc), *pc = malloc(sizeof(double) * (size_t)nc);
        pm_period_grid(0.05, 2.0, span, 1, fc, nc);
        pm_lomb_scargle(t, y, e, n, fc, nc, pc);
        int b;
        pm_period_peaks(pc, nc, 1, 1, 1, &b);
        double v, fr = pm_period_refine(PM_PER_LS, t, y, e, n, fc[b], fc[1] - fc[0], 2, &v);
        CHECK(fabs(1 / fr - P) / P < 5e-4, "afinado: %.6f (grueso %.6f)", 1 / fr, 1 / fc[b]);
        free(fc); free(pc);
    }
    CHECK(fabs(1 / f[idx[0]] - P) / P < 0.005, "LS: período %.5f (esperado %.4f)", 1 / f[idx[0]], P);
    CHECK(pw[idx[0]] > 0.8, "LS: potencia %.3f", pw[idx[0]]);
    double fap = pm_ls_fap(pw[idx[0]], n, (f[nf - 1] - f[0]) * span);
    CHECK(fap < 1e-10, "LS: FAP %.3g", fap);
    CHECK(pm_pdm(t, y, n, f, nf, 10, pw) == 0, "PDM corre");
    pm_period_peaks(pw, nf, 0, 3, 5, idx);
    double pp = 1 / f[idx[0]];
    /* PDM puede elegir 2P; aceptar P o 2P */
    CHECK(fabs(pp - P) / P < 0.005 || fabs(pp - 2 * P) / (2 * P) < 0.005, "PDM: período %.5f", pp);
    CHECK(pw[idx[0]] < 0.2, "PDM: θ %.3f", pw[idx[0]]);
    CHECK(pm_fourier_scan(t, y, e, n, f, nf, 2, pw) == 0, "Fourier corre");
    pm_period_peaks(pw, nf, 1, 3, 5, idx);
    CHECK(fabs(1 / f[idx[0]] - P) / P < 0.005, "Fourier: período %.5f", 1 / f[idx[0]]);
    double c[2 * PM_FOURIER_MAX + 1], rms;
    CHECK(pm_fourier_fit(t, y, e, n, 1 / P, 2, 2460000.0, c, &rms) == 0, "ajuste de Fourier");
    CHECK(fabs(hypot(c[1], c[2]) - 0.15) < 0.005 && fabs(hypot(c[3], c[4]) - 0.05) < 0.005, "amplitudes %.4f %.4f", hypot(c[1], c[2]), hypot(c[3], c[4]));
    CHECK(rms < 0.012, "rms del ajuste %.4f", rms);
    {
        /* Tres noches con ceros distintos (+0.05 y −0.08 en la 1 y la 2). */
        int night[300];
        double yo[300];
        for (int i = 0; i < n; i++) { night[i] = i / 100; yo[i] = y[i] + (night[i] == 1 ? 0.05 : night[i] == 2 ? -0.08 : 0); }
        double off[3], rr;
        CHECK(pm_fourier_fit_nights(t, yo, e, night, 3, n, 1 / P, 2, 2460000.0, c, off, &rr) == 0, "ajuste con ceros por noche");
        CHECK(fabs(off[1] - 0.05) < 0.004 && fabs(off[2] + 0.08) < 0.004, "ceros por noche %.4f %.4f", off[1], off[2]);
        CHECK(rr < 0.012, "rms con ceros por noche %.4f", rr);
        pm_fourier_scan_nights(t, yo, e, night, 3, n, f, nf, 2, pw);
        pm_period_peaks(pw, nf, 1, 1, 5, idx);
        CHECK(fabs(1 / f[idx[0]] - P) / P < 0.005, "Fourier con ceros por noche: %.5f", 1 / f[idx[0]]);
    }
    CHECK(fabs(pm_phase(2460000.0 + 2.5 * P, P, 2460000.0) - 0.5) < 1e-9, "fase");
    CHECK(pm_phase(2460000.0 - 0.25 * P, P, 2460000.0) > 0.74, "fase de un tiempo anterior a la época");
    free(f); free(pw);
}

static void test_moving(void)
{
    /* 10 cuadros con deriva; un asteroide que cruza el campo con una curva de
     * 0.2 mag y pasa justo por una comparación en un cuadro. */
    const int W = 400, H = 300, N = 10;
    uint64_t rng0 = rng;
    const double px[4] = { 300.3, 90.6, 200.2, 320.7 }, py[4] = { 220.2, 230.5, 60.8, 80.3 };
    const double pf[4] = { 200000, 150000, 250000, 180000 };
    double ax0 = 60.4, ay0 = 50.2, ax1 = 340.6, ay1 = 260.3;   /* en la referencia, cuadros 0 y N−1 */
    double truth[N];
    PmSeries s;
    pm_series_init(&s);
    char name[64], msg[300];
    for (int i = 0; i < N; i++) {
        truth[i] = 0.2 * sin(2 * M_PI * i / 7.0);
        PmImage *img = pm_image_new(W, H, 1);
        for (int q = 0; q < W * H; q++) img->data[q] = 50 + 5 * gauss();
        double dx = 1.3 * i, dy = -0.7 * i;
        for (int k = 0; k < 4; k++) add_gauss_star(img, px[k] + dx, py[k] + dy, pf[k], 1.4);
        add_gauss_star(img, 131.0 + dx, 100.0 + dy, 60000, 1.4);   /* estrella del campo junto a la traza */
        double u = (double)i / (N - 1), axr = ax0 + u * (ax1 - ax0), ayr = ay0 + u * (ay1 - ay0);
        add_gauss_star(img, axr + dx, ayr + dy, 150000 * pow(10, -0.4 * truth[i]), 1.4);
        char date[40];
        snprintf(date, sizeof date, "2026-12-01T03:%02d:00", i * 5);
        pm_header_set_str(img->hdr, "DATE-OBS", date, NULL);
        pm_header_set_double(img->hdr, "EXPTIME", 20, NULL);
        pm_header_set_double(img->hdr, "EGAIN", 2, NULL);
        snprintf(name, sizeof name, "mv_%02d.fits", i);
        pm_fits_write(tmp(name), img, -32, msg, sizeof msg);
        pm_image_free(img);
        pm_series_add(&s, tmp(name), msg, sizeof msg);
    }
    pm_series_sort(&s);
    s.ref = 0;
    CHECK(pm_series_analyze(&s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg) == 0, "móvil: serie alineada (%s)", msg);
    PmDiffPhot d;
    pm_dp_init(&d);
    pm_dp_resize(&d, s.n);
    int a = pm_dp_add_moving(&d, ax0 + 0.3, ay0 - 0.2, s.f[0].jd);
    for (int k = 0; k < 3; k++) pm_dp_add_star(&d, PM_DP_COMP, px[k], py[k]);
    pm_dp_set_motion(&d, a, ax1, ay1, s.f[N - 1].jd);
    CHECK(!strcmp(d.st[a].name, "A1") && d.st[a].moving, "móvil: nombre A1");
    double X, Y;
    pm_dp_moving_pos(&d.st[a], 0.5 * (s.f[0].jd + s.f[N - 1].jd), &X, &Y);
    CHECK(fabs(X - 0.5 * (ax0 + 0.3 + ax1)) < 1e-6 && fabs(Y - 0.5 * (ay0 - 0.2 + ay1)) < 1e-6, "móvil: interpolación por la hora");
    int nm = pm_dp_measure_all(&d, &s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
    CHECK(nm == N, "móvil: %d cuadros medidos", nm);
    double mag[N], err[N];
    pm_dp_curve(&d, &s, a, mag, err, NULL);
    /* ¿Dónde pasa cerca de la comparación C2 (90.6, 230.5)? No pasa; C3 (200.2, 60.8) tampoco: buscar el cuadro más cercano a alguna. */
    int nb = 0, nlost = 0;
    double off = NAN, worst = 0;
    for (int i = 0; i < N; i++) {
        unsigned char fa = pm_dp_meas(&d, i, a)->flags;
        if (fa & PM_DPF_BLEND) nb++;
        if (fa & PM_DPF_LOST) nlost++;
        if (!isfinite(mag[i])) continue;
        if (!isfinite(off)) off = mag[i] - truth[i];
        worst = fmax(worst, fabs(mag[i] - truth[i] - off));
    }
    CHECK(nlost <= 1, "móvil: el centroide lo sigue (%d perdidos)", nlost);
    CHECK(d.nfield >= 1 && nb >= 1 && nb <= 3, "móvil: la estrella del campo junto a la traza marca %d cuadros (%d estrellas en la traza)", nb, d.nfield);
    CHECK(!isfinite(mag[2]) || !(pm_dp_meas(&d, 2, a)->flags & PM_DPF_BLEND), "móvil: los cuadros mezclados no entran en la curva");
    CHECK(worst < 0.01, "móvil: la curva sigue al asteroide (error máximo %.4f mag)", worst);
    /* Con PSF, la estrella del campo se ajusta junto con el móvil: se recuperan esos cuadros. */
    {
        d.p.method = PM_DP_PSF;
        pm_dp_forget(&d);
        pm_dp_measure_all(&d, &s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
        double pmag[N], perr[N];
        pm_dp_curve(&d, &s, a, pmag, perr, NULL);
        int nbp = 0, good = 0;
        double po = NAN, pw = 0;
        for (int i = 0; i < N; i++) {
            if (pm_dp_meas(&d, i, a)->flags & PM_DPF_BLEND) nbp++;
            if (!isfinite(pmag[i])) continue;
            good++;
            if (!isfinite(po)) po = pmag[i] - truth[i];
            pw = fmax(pw, fabs(pmag[i] - truth[i] - po));
        }
        CHECK(nbp < nb || nb == 0, "móvil con PSF: menos cuadros mezclados (%d contra %d con apertura)", nbp, nb);
        CHECK(good >= N - 1 && pw < 0.012, "móvil con PSF: %d cuadros en la curva, error máximo %.4f mag", good, pw);
        CHECK(d.psf[0].ok && fabs(d.psf[0].fwhm - 2.3548 * 1.4) < 0.3, "móvil con PSF: FWHM del cuadro %.2f (gaussiana de 3.30)", d.psf[0].fwhm);
        d.p.method = PM_DP_APERTURE;
        pm_dp_forget(&d);
        pm_dp_measure_all(&d, &s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
    }
    /* Una comparación puesta en el camino: tiene que quedar marcada en ese cuadro. */
    int cb = pm_dp_add_star(&d, PM_DP_COMP, ax0 + 0.5 * (ax1 - ax0) + 1.0, ay0 + 0.5 * (ay1 - ay0) + 1.0);
    pm_dp_measure_all(&d, &s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
    int bl = 0;
    for (int i = 0; i < N; i++) if (pm_dp_meas(&d, i, cb)->flags & PM_DPF_BLEND) bl++;
    CHECK(bl >= 1 && bl <= 4, "móvil: la comparación en el camino queda marcada en %d cuadros", bl);
    /* Guardar y abrir: el movimiento sobrevive. */
    CHECK(pm_dp_save(&d, tmp("mv.pmdiff")) == 0, "móvil: guardar");
    PmDiffPhot d2;
    pm_dp_init(&d2);
    CHECK(pm_dp_load(&d2, tmp("mv.pmdiff"), msg, sizeof msg) == 0 && d2.st[a].moving && fabs(d2.st[a].t2 - d.st[a].t2) < 1e-5 &&
          fabs(d2.st[a].x2 - d.st[a].x2) < 1e-3, "móvil: abrir el .pmdiff con el movimiento");
    pm_dp_free(&d2);
    /* Curva de la noche con geometría, y ALCDEF. */
    double geom[3] = { 2.31, 1.42, 12.5 };
    CHECK(pm_dp_save_curve(&d, &s, geom, tmp("mv.pmcurve"), msg, sizeof msg) == 0, "móvil: guardar la curva");
    PmCurve cv;
    CHECK(pm_curve_load(tmp("mv.pmcurve"), NULL, &cv, msg, sizeof msg) == 0 && cv.moving && !strcmp(cv.star, "A1") &&
          fabs(cv.delta - 1.42) < 1e-6 && fabs(cv.jd[0] - s.f[0].jd) < 1e-5, "móvil: la curva sabe que es un móvil, con su geometría y JD");
    CHECK(fabs(pm_light_time(1.42) - 0.0082012) < 1e-6, "tiempo de luz de 1.42 UA");
    PmAlcdefMeta am;
    memset(&am, 0, sizeof am);
    am.number = 4179; snprintf(am.name, sizeof am.name, "Toutatis");
    snprintf(am.contact, sizeof am.contact, "J. Observador"); snprintf(am.contactinfo, sizeof am.contactinfo, "[j@example.org]");
    snprintf(am.filter, sizeof am.filter, "C"); snprintf(am.magband, sizeof am.magband, "V");
    am.differ = 1; am.lat = -34.75; am.lon = -56.19; am.phase = 12.5; am.exposure = 20;
    FILE *f = fopen(tmp("mv.alcdef"), "w");
    CHECK(pm_alcdef_block(f, &am, cv.jd, cv.y, cv.e, cv.n) == 0, "ALCDEF: bloque escrito");
    fclose(f);
    f = fopen(tmp("mv.alcdef"), "r");
    char line[256];
    int ndata = 0, okdate = 0, okend = 0, okdiff = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "DATA=", 5)) ndata++;
        if (!strncmp(line, "SESSIONDATE=2026-12-01", 22)) okdate = 1;
        if (!strncmp(line, "ENDDATA", 7)) okend = 1;
        if (!strncmp(line, "DIFFERMAGS=TRUE", 15)) okdiff = 1;
    }
    fclose(f);
    CHECK(ndata == cv.n && okdate && okend && okdiff, "ALCDEF: %d líneas DATA, fecha, diferencial y ENDDATA", ndata);
    pm_curve_free(&cv);
    pm_dp_free(&d);
    pm_series_free(&s);
    rng = rng0;
}


/* Borrar estrellas con la PSF: un asteroide pasa justo por encima de una
 * estrella más brillante que él. Sin borrarla, esos cuadros quedan mezclados;
 * borrándola (con su flujo de los cuadros donde está aislada), el asteroide
 * se mide bien también encima. Los cuadros tienen WCS, así que la estrella a
 * borrar se ubica también por el cielo. */
static void test_erase(void)
{
    const int W = 360, H = 260, N = 12;
    uint64_t rng0 = rng;
    const double px[3] = { 290.3, 70.6, 200.2 }, py[3] = { 210.2, 200.5, 50.8 };
    const double pf[3] = { 200000, 150000, 250000 };
    const double ax0 = 80.4, ay0 = 60.2, ax1 = 280.6, ay1 = 170.3;
    const int ic = 6;                                     /* cuadro del cruce */
    double uc = (double)ic / (N - 1);
    double sx = ax0 + uc * (ax1 - ax0) + 0.4, sy = ay0 + uc * (ay1 - ay0) - 0.3;   /* la estrella, a 0.5 px del cruce */
    double truth[N];
    PmSeries s;
    pm_series_init(&s);
    char name[64], msg[300];
    for (int i = 0; i < N; i++) {
        truth[i] = 0.15 * sin(2 * M_PI * i / 5.0);
        PmImage *img = pm_image_new(W, H, 1);
        for (int q = 0; q < W * H; q++) img->data[q] = 60 + 5 * gauss();
        double dx = 0.9 * i, dy = 0.6 * i;
        for (int k = 0; k < 3; k++) add_gauss_star(img, px[k] + dx, py[k] + dy, pf[k], 1.4);
        add_gauss_star(img, sx + dx, sy + dy, 240000, 1.4);
        double u = (double)i / (N - 1);
        add_gauss_star(img, ax0 + u * (ax1 - ax0) + dx, ay0 + u * (ay1 - ay0) + dy, 80000 * pow(10, -0.4 * truth[i]), 1.4);
        char date[40];
        snprintf(date, sizeof date, "2026-12-01T04:%02d:00", i * 4);
        pm_header_set_str(img->hdr, "DATE-OBS", date, NULL);
        pm_header_set_double(img->hdr, "EXPTIME", 30, NULL);
        pm_header_set_double(img->hdr, "EGAIN", 2, NULL);
        /* WCS TAN de 1.5″/px, norte arriba; CRPIX sigue a la deriva (FITS: memoria + 0.5) */
        pm_header_set_str(img->hdr, "CTYPE1", "RA---TAN", NULL);
        pm_header_set_str(img->hdr, "CTYPE2", "DEC--TAN", NULL);
        pm_header_set_double(img->hdr, "CRVAL1", 45.0, NULL);
        pm_header_set_double(img->hdr, "CRVAL2", -30.0, NULL);
        pm_header_set_double(img->hdr, "CRPIX1", 180.5 + dx, NULL);
        pm_header_set_double(img->hdr, "CRPIX2", 130.5 + dy, NULL);
        pm_header_set_double(img->hdr, "CD1_1", -1.5 / 3600, NULL);
        pm_header_set_double(img->hdr, "CD1_2", 0, NULL);
        pm_header_set_double(img->hdr, "CD2_1", 0, NULL);
        pm_header_set_double(img->hdr, "CD2_2", 1.5 / 3600, NULL);
        snprintf(name, sizeof name, "er_%02d.fits", i);
        pm_fits_write(tmp(name), img, -32, msg, sizeof msg);
        pm_image_free(img);
        pm_series_add(&s, tmp(name), msg, sizeof msg);
    }
    pm_series_sort(&s);
    s.ref = 0;
    CHECK(pm_series_analyze(&s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg) == 0, "borrar: serie alineada (%s)", msg);
    PmDiffPhot d;
    pm_dp_init(&d);
    pm_dp_resize(&d, s.n);
    int a = pm_dp_add_moving(&d, ax0, ay0, s.f[0].jd);
    for (int k = 0; k < 3; k++) pm_dp_add_star(&d, PM_DP_COMP, px[k], py[k]);
    pm_dp_set_motion(&d, a, ax1, ay1, s.f[N - 1].jd);
    /* Sin borrar: la estrella del campo marca el cruce. */
    pm_dp_measure_all(&d, &s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
    double mag[N], err[N];
    pm_dp_curve(&d, &s, a, mag, err, NULL);
    CHECK(!isfinite(mag[ic]) && (pm_dp_meas(&d, ic, a)->flags & PM_DPF_BLEND), "borrar: sin borrar, el cuadro del cruce queda mezclado");
    /* La estrella a borrar, con su posición en el cielo desde la referencia. */
    PmImage *ref = NULL;
    pm_fits_read(tmp("er_00.fits"), 0, &ref, msg, sizeof msg);
    double ra = NAN, dec = NAN;
    CHECK(ref && pm_pix2sky(ref, sx, sy, &ra, &dec), "borrar: la referencia tiene WCS");
    int e = pm_dp_add_erase(&d, sx + 0.2, sy - 0.1, ra, dec);
    CHECK(e == 0 && !strcmp(d.er[0].name, "B1") && !d.done[0], "borrar: B1 agregada y las mediciones borradas");
    PmImage *f9 = NULL;
    pm_fits_read(tmp("er_09.fits"), 0, &f9, msg, sizeof msg);
    double ex, ey, ex2, ey2;
    int how = pm_dp_erase_pos(&d, &s, 9, f9, 0, &ex, &ey);
    int how2 = pm_dp_erase_pos(&d, &s, 9, NULL, 0, &ex2, &ey2);
    CHECK(how == 1 && hypot(ex - (sx + 8.1), ey - (sy + 5.4)) < 0.02, "borrar: posición por el WCS (%.2f, %.2f)", ex - sx, ey - sy);
    CHECK(how2 == 2 && hypot(ex2 - (sx + 0.2 + 8.1), ey2 - (sy - 0.1 + 5.4)) < 0.2, "borrar: posición por el alineado");
    pm_image_free(f9);
    pm_dp_measure_all(&d, &s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
    CHECK(isfinite(d.eref[0]) && fabs(d.eref[0] / 240000 - 1) < 0.03, "borrar: flujo de B1 donde está aislada %.0f (240000)", d.eref[0]);
    pm_dp_curve(&d, &s, a, mag, err, NULL);
    int good = 0;
    double off = NAN, worst = 0;
    for (int i = 0; i < N; i++) {
        if (!isfinite(mag[i])) continue;
        good++;
        if (!isfinite(off)) off = mag[i] - truth[i];
        worst = fmax(worst, fabs(mag[i] - truth[i] - off));
    }
    double dc = isfinite(mag[ic]) ? mag[ic] - truth[ic] - off : NAN;
    CHECK(good == N && !(pm_dp_meas(&d, ic, a)->flags & PM_DPF_BLEND), "borrar: todos los cuadros en la curva (%d de %d)", good, N);
    CHECK(fabs(dc) < 0.03, "borrar: encima de la estrella (3 veces más brillante) el asteroide da %+.4f mag", dc);
    CHECK(worst < 0.03, "borrar: error máximo de la curva %.4f mag", worst);
    /* Lo mismo con PSF. */
    d.p.method = PM_DP_PSF;
    pm_dp_forget(&d);
    pm_dp_measure_all(&d, &s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
    pm_dp_curve(&d, &s, a, mag, err, NULL);
    good = 0; off = NAN; worst = 0;
    for (int i = 0; i < N; i++) {
        if (!isfinite(mag[i])) continue;
        good++;
        if (!isfinite(off)) off = mag[i] - truth[i];
        worst = fmax(worst, fabs(mag[i] - truth[i] - off));
    }
    CHECK(good == N && worst < 0.03, "borrar con PSF: %d cuadros, error máximo %.4f mag", good, worst);
    d.p.method = PM_DP_APERTURE;
    /* Cuadros limpios: en el lugar de la estrella queda el fondo. */
    int nw = pm_dp_write_clean(&d, &s, NULL, NULL, tmpdir, NULL, NULL, msg, sizeof msg);
    CHECK(nw == N, "borrar: %d cuadros limpios escritos (%s)", nw, msg);
    PmImage *cl = NULL;
    pm_fits_read(tmp("er_00_limpio.fits"), 0, &cl, msg, sizeof msg);
    double sum = 0;
    if (cl) for (int y = (int)sy - 6; y <= (int)sy + 6; y++) for (int x = (int)sx - 6; x <= (int)sx + 6; x++) sum += cl->data[y * W + x] - 60;
    CHECK(cl && fabs(sum) < 0.01 * 240000, "borrar: queda %.0f ADU de 240000 donde estaba la estrella", sum);
    if (cl) pm_image_free(cl);
    /* Guardar y abrir. */
    pm_dp_save(&d, tmp("er.pmdiff"));
    PmDiffPhot d2;
    pm_dp_init(&d2);
    CHECK(pm_dp_load(&d2, tmp("er.pmdiff"), msg, sizeof msg) == 0 && d2.ner == 1 && fabs(d2.er[0].x - d.er[0].x) < 1e-3 &&
          fabs(d2.er[0].ra - ra) < 1e-6, "borrar: el .pmdiff guarda la estrella a borrar con su posición en el cielo");
    pm_dp_free(&d2);
    pm_dp_remove_erase(&d, 0);
    CHECK(d.ner == 0, "borrar: quitar");
    pm_image_free(ref);
    pm_dp_free(&d);
    pm_series_free(&s);
    rng = rng0;
}


/* Escalas de tiempo y BJD_TDB (contra astropy/ERFA con efemérides «builtin»),
 * centelleo, factor β de ruido rojo y pesos de Broeg. */
static void test_transit_base(void)
{
    CHECK(fabs(pm_tt_minus_utc(2460650.5) - 69.184) < 1e-9 && fabs(pm_tt_minus_utc(2457000.5) - 67.184) < 1e-9 &&
          fabs(pm_tt_minus_utc(2441000.0) - 42.184) < 1e-9, "TT − UTC con los segundos intercalares");
    const double ref[3][4] = { { 2460650.75, 330.79488, 18.88431, 2460650.75044070 },
                               { 2458107.71, 98.0, -30.0, 2458107.71413928 },
                               { 2461378.6, 45.0, -30.0, 2461378.60385002 } };
    double worst = 0;
    for (int q = 0; q < 3; q++) worst = fmax(worst, fabs(pm_bjd_tdb(ref[q][0], ref[q][1], ref[q][2]) - ref[q][3]) * 86400);
    CHECK(worst < 0.2, "BJD_TDB contra ERFA: %.3f s de diferencia máxima", worst);
    double sc = pm_scintillation(80, 30, 1.2, 0);
    CHECK(fabs(sc - 0.00599) < 0.0001, "centelleo de Young ×1.5 para 80 mm, 30 s, X = 1.2: %.5f", sc);
    CHECK(pm_scintillation(0, 30, 1.2, 0) == 0 && pm_scintillation(160, 30, 1.2, 0) < sc, "centelleo: sin diámetro, nada; más diámetro, menos");
    /* β: ruido blanco ≈ 1; con una ondulación de 40 min, bastante más. */
    enum { NT = 400 };
    double t[NT], wn[NT], rn[NT];
    uint64_t rng0 = rng;
    for (int i = 0; i < NT; i++) {
        t[i] = 2460000.5 + i / 1440.0;
        wn[i] = 0.002 * gauss();
        rn[i] = wn[i] + 0.0015 * sin(2 * M_PI * i / 40.0);
    }
    double s1, bw = pm_red_noise_beta(t, wn, NT, 10 / 1440.0, 30 / 1440.0, &s1), br = pm_red_noise_beta(t, rn, NT, 10 / 1440.0, 30 / 1440.0, NULL);
    CHECK(bw > 0.75 && bw < 1.3 && fabs(s1 - 0.002) < 0.0003, "β de ruido blanco %.2f (σ₁ %.4f)", bw, s1);
    CHECK(br > 1.3, "β con ruido rojo %.2f", br);
    /* Broeg: una comparación que varía 10 mmag pero dice tener 1 mmag de error. */
    enum { NF = 200 };
    PmSeries s;
    pm_series_init(&s);
    s.f = calloc(NF, sizeof(PmFrame));
    s.n = s.cap = NF;
    s.ref = 0;
    PmDiffPhot d;
    pm_dp_init(&d);
    int v = pm_dp_add_star(&d, PM_DP_VAR, 10, 10);
    int c[4];
    for (int q = 0; q < 4; q++) c[q] = pm_dp_add_star(&d, PM_DP_COMP, 50 + 30 * q, 50);
    pm_dp_resize(&d, NF);
    for (int i = 0; i < NF; i++) {
        s.f[i].jd = 2460000.5 + i / 1440.0;
        s.f[i].state = PM_FR_OK;
        double tr = 1 + 0.05 * sin(i / 20.0);   /* transparencia común */
        double dip = (i > 80 && i < 120) ? 0.99 : 1;
        PmDpMeas *m = pm_dp_meas(&d, i, v);
        m->flags = PM_DPF_OK; m->flux = (float)(1e5 * tr * dip * (1 + 0.002 * gauss())); m->err = 0.002f;
        for (int q = 0; q < 4; q++) {
            m = pm_dp_meas(&d, i, c[q]);
            double noise = q == 3 ? 0.010 * sin(i / 7.0) + 0.004 * gauss() : 0.002 * gauss();
            m->flags = PM_DPF_OK; m->flux = (float)(2e5 * tr * (1 + noise)); m->err = q == 3 ? 0.001f : 0.002f;
        }
        d.done[i] = 1;
    }
    double w[PM_DP_MAX], rr[PM_DP_MAX];
    pm_dp_comp_weights(&d, &s, v, w, rr);
    CHECK(w[c[3]] < 0.05 && fabs(w[c[0]] - w[c[1]]) < 0.1, "Broeg: la comparación que varía pesa %.3f (las buenas ~%.2f)", w[c[3]], w[c[0]]);
    double mag[NF], err[NF], rms[2];
    for (int mode = 0; mode < 2; mode++) {
        d.p.weights = mode ? PM_DP_W_BROEG : PM_DP_W_ERR;
        pm_dp_curve(&d, &s, v, mag, err, NULL);
        double ss = 0, mu = 0;
        int m = 0;
        for (int i = 0; i < NF; i++) if (i <= 75 || i >= 125) { mu += mag[i]; m++; }
        mu /= m;
        for (int i = 0; i < NF; i++) if (i <= 75 || i >= 125) ss += (mag[i] - mu) * (mag[i] - mu);
        rms[mode] = sqrt(ss / m);
    }
    CHECK(rms[1] < 0.6 * rms[0] && rms[1] < 0.003, "Broeg: rms fuera del tránsito %.4f contra %.4f pesando por los errores", rms[1], rms[0]);
    double ed = 0;
    for (int i = 81; i < 120; i++) ed += mag[i] / 39;
    double eo = 0;
    for (int i = 0; i < 60; i++) eo += mag[i] / 60;
    CHECK(fabs(ed - eo - 0.0109) < 0.002, "Broeg: profundidad del tránsito %.4f mag (0.0109)", ed - eo);
    pm_dp_free(&d);
    free(s.f);
    rng = rng0;
}

/* Moffat elíptico integrado con 11×11 submuestras (independiente del de psfphot.c). */
static void add_moffat_ell(PmImage *img, double cx, double cy, double flux, double a, double b, double th, double beta)
{
    int r = (int)(8 * a) + 6;
    double ct = cos(th), st = sin(th), norm = (beta - 1) / (M_PI * a * b);
    for (int y = (int)cy - r; y <= (int)cy + r; y++)
        for (int x = (int)cx - r; x <= (int)cx + r; x++) {
            if (x < 0 || y < 0 || x >= img->w || y >= img->h) continue;
            double s = 0;
            for (int j = 0; j < 11; j++)
                for (int i = 0; i < 11; i++) {
                    double dx = x + (i + 0.5) / 11 - cx, dy = y + (j + 0.5) / 11 - cy;
                    double u = dx * ct + dy * st, v = -dx * st + dy * ct;
                    s += norm * pow(1 + u * u / (a * a) + v * v / (b * b), -beta);
                }
            img->data[(size_t)y * img->w + x] += (float)(flux * s / 121);
        }
}

static void test_psfphot(void)
{
    uint64_t rng0 = rng;
    const double A = 2.4, B = 1.9, TH = 0.6, BETA = 3.2;
    PmImage *img = pm_image_new(300, 220, 1);
    for (int i = 0; i < 300 * 220; i++) img->data[i] = 100;
    /* 8 estrellas brillantes aisladas para la forma */
    double bx[8] = { 40.3, 100.7, 160.2, 220.6, 40.8, 100.1, 160.5, 260.4 }, by[8] = { 40.2, 50.6, 40.9, 45.3, 120.4, 130.8, 125.1, 120.7 };
    for (int k = 0; k < 8; k++) add_moffat_ell(img, bx[k], by[k], 80000 + 5000 * k, A, B, TH, BETA);
    /* una estrella débil sola, un par a 1.2 FWHM y una saturada */
    double fw = sqrt(2 * A * sqrt(pow(2, 1 / BETA) - 1) * 2 * B * sqrt(pow(2, 1 / BETA) - 1));
    add_moffat_ell(img, 60.4, 190.3, 6000, A, B, TH, BETA);
    add_moffat_ell(img, 150.2, 185.6, 30000, A, B, TH, BETA);
    add_moffat_ell(img, 150.2 + 1.2 * fw, 185.6 + 0.3, 15000, A, B, TH, BETA);
    add_moffat_ell(img, 250.6, 185.2, 400000, A, B, TH, BETA);
    for (int i = 0; i < 300 * 220; i++) {
        double v = img->data[i];
        img->data[i] = (float)(v + sqrt(v) * gauss());     /* ganancia 1 */
    }
    for (int i = 0; i < 300 * 220; i++) if (img->data[i] > 20000) img->data[i] = 20000;   /* saturación */
    PmPsfModel m;
    CHECK(pm_psf_build(img, 0, bx, by, 8, 3.0, 19000, &m) == 0, "PSF: forma medida con %d estrellas", m.nstars);
    CHECK(fabs(m.fwhm - fw) / fw < 0.03, "PSF: FWHM %.3f (verdadero %.3f)", m.fwhm, fw);
    CHECK(fabs(m.beta - BETA) < 0.5, "PSF: β %.2f (verdadero %.2f)", m.beta, BETA);
    CHECK(fabs(m.ell - (1 - B / A)) < 0.04, "PSF: elipticidad %.3f (verdadera %.3f)", m.ell, 1 - B / A);
    double dth = fmod(fabs(m.theta - TH), M_PI);
    if (dth > M_PI / 2) dth = M_PI - dth;
    CHECK(dth < 0.1, "PSF: ángulo %.2f (verdadero %.2f)", m.theta, TH);
    PmPsfStar s1 = { .x = 60.9, .y = 189.8 };
    CHECK(pm_psf_fit_group(img, 0, &m, &s1, 1, 1.5 * m.fwhm, 2, 1, 0, 19000) == 0 && s1.ok, "PSF: estrella débil ajustada");
    CHECK(fabs(s1.flux - 6000) < 3 * s1.flux_err && s1.flux_err < 300, "PSF: flujo %.0f ± %.0f (verdadero 6000)", s1.flux, s1.flux_err);
    CHECK(hypot(s1.x - 60.4, s1.y - 190.3) < 0.1, "PSF: posición (%.2f, %.2f)", s1.x, s1.y);
    PmPsfStar pr[2] = { { .x = 150.5, .y = 185.4 }, { .x = 150.2 + 1.2 * fw - 0.3, .y = 186.1 } };
    CHECK(pm_psf_fit_group(img, 0, &m, pr, 2, 1.5 * m.fwhm, 2, 1, 0, 19000) == 0, "PSF: par ajustado junto");
    CHECK(fabs(pr[0].flux - 30000) / 30000 < 0.02 && fabs(pr[1].flux - 15000) / 15000 < 0.03,
          "PSF: par a 1.2 FWHM: %.0f y %.0f (verdaderos 30000 y 15000)", pr[0].flux, pr[1].flux);
    PmPsfStar sat = { .x = 250.6, .y = 185.2 };
    pm_psf_fit_group(img, 0, &m, &sat, 1, 3 * m.fwhm, 1, 1, 0, 19000);
    CHECK(fabs(sat.flux - 400000) / 400000 < 0.05, "PSF: saturada, con las alas: %.0f (verdadero 400000)", sat.flux);
    /* Un objeto extendido (estrella + halo) da un qfit mucho mayor que una estrella. */
    PmImage *ext = pm_image_new(80, 80, 1);
    for (int i = 0; i < 80 * 80; i++) ext->data[i] = 100;
    add_moffat_ell(ext, 25.3, 40.2, 30000, A, B, TH, BETA);
    add_moffat_ell(ext, 55.3, 40.2, 20000, A, B, TH, BETA);
    add_gauss_star(ext, 55.3, 40.2, 10000, 3.5);
    for (int i = 0; i < 80 * 80; i++) ext->data[i] += (float)(sqrt(ext->data[i]) * gauss());
    PmPsfStar e1 = { .x = 25.3, .y = 40.2 }, e2 = { .x = 55.3, .y = 40.2 };
    pm_psf_fit_group(ext, 0, &m, &e1, 1, 2 * m.fwhm, 1, 1, 0, 0);
    pm_psf_fit_group(ext, 0, &m, &e2, 1, 2 * m.fwhm, 1, 1, 0, 0);
    CHECK(e2.qfit > 1.6 * e1.qfit && e2.chi2 > 1.6 * e1.chi2, "PSF: el objeto con halo se nota (qfit %.3f contra %.3f, χ² %.1f contra %.1f)",
          e2.qfit, e1.qfit, e2.chi2, e1.chi2);
    pm_image_free(ext);
    pm_image_free(img);
    rng = rng0;
}

/* Serie de N cuadros con un móvil (con o sin coma gaussiana) y 4 comparaciones con catálogo. */
static int make_act_series(PmSeries *s, const char *pre, double halo)
{
    const int W = 300, H = 240, N = 8;
    const double px[5] = { 60.3, 230.6, 120.2, 250.7, 40.4 }, py[5] = { 60.2, 70.5, 190.8, 190.3, 150.6 };
    const double pf[5] = { 120000, 90000, 150000, 110000, 80000 };
    char name[64], msg[300];
    pm_series_init(s);
    for (int i = 0; i < N; i++) {
        PmImage *img = pm_image_new(W, H, 1);
        for (int q = 0; q < W * H; q++) img->data[q] = 100 + 4 * gauss();
        double dx = 0.9 * i, dy = 0.4 * i;
        for (int k = 0; k < 5; k++) add_gauss_star(img, px[k] + dx, py[k] + dy, pf[k], 1.3);
        double ax = 100.3 + 12 * i + dx, ay = 110.6 + 3 * i + dy;
        add_gauss_star(img, ax, ay, halo > 0 ? 60000 : 80000, 1.3);
        if (halo > 0) add_gauss_star(img, ax, ay, halo, 3.5);
        char date[40];
        snprintf(date, sizeof date, "2026-12-01T04:%02d:00", i * 3);
        pm_header_set_str(img->hdr, "DATE-OBS", date, NULL);
        pm_header_set_double(img->hdr, "EXPTIME", 30, NULL);
        pm_header_set_double(img->hdr, "EGAIN", 2, NULL);
        snprintf(name, sizeof name, "%s_%02d.fits", pre, i);
        pm_fits_write(tmp(name), img, -32, msg, sizeof msg);
        pm_image_free(img);
        pm_series_add(s, tmp(name), msg, sizeof msg);
    }
    pm_series_sort(s);
    s->ref = 0;
    return pm_series_analyze(s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
}

static void test_activity(void)
{
    uint64_t rng0 = rng;
    /* Afρ a mano: m = 15, m☉ = −26.74, r = 2 UA, Δ = 1.5 UA, ρ = 10⁴ km → 162 cm. */
    double af = pm_afrho(15, -26.74, 2, 1.5, 1e4);
    CHECK(fabs(af - 162.2) / 162.2 < 0.01, "Afρ: %.1f cm (a mano 162.2)", af);
    CHECK(fabs(pm_rho_km(10, 1.0, 1.0) - 7252.7) < 1, "ρ: 10 px de 1″ a 1 UA = %.1f km", pm_rho_km(10, 1.0, 1.0));
    /* Una coma 1/ρ ideal da Afρ constante con la apertura. */
    {
        PmActStack a;
        memset(&a, 0, sizeof a);
        a.half = 60; a.w = 121;
        a.obj = malloc(sizeof(float) * 121 * 121);
        for (int y = 0; y < 121; y++)
            for (int x = 0; x < 121; x++) {
                double rr = 0, n = 0;
                for (int j = 0; j < 5; j++) for (int i = 0; i < 5; i++) { rr += 1.0 / fmax(hypot(x + (i + 0.5) / 5 - 60.5, y + (j + 0.5) / 5 - 60.5), 0.05); n++; }
                a.obj[y * 121 + x] = (float)(1000 * rr / n);
            }
        double f1 = pm_act_aperture(a.obj, 121, 60.5, 60.5, 8, 0), f2 = pm_act_aperture(a.obj, 121, 60.5, 60.5, 32, 0);
        double a1 = pm_afrho(20 - 2.5 * log10(f1), -26.74, 2, 1.5, pm_rho_km(8, 1, 1.5));
        double a2 = pm_afrho(20 - 2.5 * log10(f2), -26.74, 2, 1.5, pm_rho_km(32, 1, 1.5));
        CHECK(fabs(a1 / a2 - 1) < 0.03, "Afρ: coma 1/ρ, constante con la apertura (%.1f y %.1f)", a1, a2);
        free(a.obj);
    }
    /* Objeto puntual y objeto con coma, por el apilado sobre el objeto y las estrellas. */
    for (int act = 0; act < 2; act++) {
        PmSeries s;
        char msg[300];
        CHECK(make_act_series(&s, act ? "ac" : "in", act ? 40000 : 0) == 0, "actividad: serie %d alineada", act);
        PmDiffPhot d;
        pm_dp_init(&d);
        pm_dp_resize(&d, s.n);
        int a = pm_dp_add_moving(&d, 100.3, 110.6, s.f[0].jd);
        const double px[5] = { 60.3, 230.6, 120.2, 250.7, 40.4 }, py[5] = { 60.2, 70.5, 190.8, 190.3, 150.6 };
        const double pf[5] = { 120000, 90000, 150000, 110000, 80000 };
        for (int k = 0; k < 4; k++) { int c = pm_dp_add_star(&d, PM_DP_COMP, px[k], py[k]); d.st[c].cat = 12 - 2.5 * log10(pf[k] / 100000); }
        pm_dp_add_star(&d, PM_DP_CHECK, px[4], py[4]);
        pm_dp_set_motion(&d, a, 100.3 + 12 * 7, 110.6 + 3 * 7, s.f[7].jd);
        pm_dp_measure_all(&d, &s, NULL, NULL, 0, NULL, NULL, msg, sizeof msg);
        PmActStack st;
        CHECK(pm_act_stack(&s, &d, a, NULL, NULL, 25, &st, NULL, NULL, msg, sizeof msg) == 0 && st.nobj >= 7, "actividad: apilado (%s)", msg);
        PmActResult r;
        pm_act_compare(&st, &r);
        if (!act) {
            CHECK(r.verdict == 0 && fabs(r.excess) < 3 * r.excess_err + 0.03, "actividad: el puntual da exceso %.3f ± %.3f (veredicto %d)", r.excess, r.excess_err, r.verdict);
            CHECK(fabs(r.fwhm_obj - r.fwhm_star) < 0.15, "actividad: FWHM del objeto %.2f y de las estrellas %.2f", r.fwhm_obj, r.fwhm_star);
            /* Magnitud del objeto: 12 − 2.5 log(80000/100000) = 12.242, con la corrección de apertura de las estrellas. */
            double g = pm_act_aperture(st.star, st.w, st.half + 0.5, st.half + 0.5, 12, 0);
            double fo = pm_act_aperture(st.obj, st.w, st.half + 0.5, st.half + 0.5, 12, pm_act_sky(st.obj, st.w, st.half + 0.5, st.half + 0.5, 18, 25));
            double mo = st.zp + 2.5 * log10(g) - 2.5 * log10(fo);
            CHECK(fabs(mo - 12.242) < 0.02, "actividad: magnitud calibrada del objeto %.3f (verdadera 12.242)", mo);
        } else {
            CHECK(r.verdict == 2 && r.excess > 0.1, "actividad: con coma, exceso %.3f ± %.3f (veredicto %d)", r.excess, r.excess_err, r.verdict);
            CHECK(r.ext_frac > 0.2, "actividad: fracción extendida %.2f", r.ext_frac);
        }
        pm_act_free(&st);
        pm_dp_free(&d);
        pm_series_free(&s);
    }
    rng = rng0;
}

/* Saneamiento de cabeceras (núcleo de Astrographia sobre PmHeader) y reescritura de la cabecera sola. */
static void test_hdrfix(void)
{
    PmImage *img = pm_image_new(64, 48, 1);
    for (int i = 0; i < 64 * 48; i++) img->data[i] = (float)(1000 + (i * 7919) % 30000);
    pm_header_set_str(img->hdr, "DATE-OBS", "14/12/10", NULL);
    pm_header_set_str(img->hdr, "TIME-OBS", "07:01:58", NULL);
    pm_header_set_str(img->hdr, "EXPOSURE", "60", NULL);
    pm_header_set_str(img->hdr, "OBJCTRA", "09 58 53", NULL);
    pm_header_set_str(img->hdr, "OBJCTDEC", "+28 21 35", NULL);
    pm_header_set_str(img->hdr, "SITELAT", "-34 45 20", NULL);
    pm_header_set_str(img->hdr, "SITELONG", "-56 11 23", NULL);
    char msg[256];
    CHECK(pm_fits_write(tmp("h.fits"), img, 16, msg, sizeof msg) == PM_OK, "escribe la imagen de 16 bits: %s", msg);
    PmHeader *h = NULL; int w, hh, nc;
    CHECK(pm_fits_read_header(tmp("h.fits"), &h, &w, &hh, &nc, msg, sizeof msg) == PM_OK, "lee la cabecera");
    HfConfig cf; hf_config_init(&cf);
    snprintf(cf.software, sizeof cf.software, "Photometria test");
    HfList L = {0};
    hf_analyze(h, w, hh, &cf, &L);
    const HfItem *d = NULL, *x = NULL, *e = NULL;
    for (int i = 0; i < L.n; i++) {
        if (L.it[i].kind == HF_FIX && !strcmp(L.it[i].key, "DATE-OBS")) d = &L.it[i];
        if (L.it[i].kind == HF_ADD && !strcmp(L.it[i].key, "AIRMASS")) x = &L.it[i];
        if (!strcmp(L.it[i].key, "EXPOSURE") || !strcmp(L.it[i].key, "EXPTIME")) e = &L.it[i];
    }
    CHECK(d && !strcmp(d->value, "2010-12-14T07:01:58"), "DATE-OBS DD/MM/AA + TIME-OBS → %s", d ? d->value : "-");
    CHECK(x && fabs(atof(x->value) - 2.37) < 0.02, "AIRMASS calculada %s", x ? x->value : "-");
    CHECK(e != NULL, "EXPOSURE '60' entre comillas → número / EXPTIME");
    const char *keys[64];
    hf_keys(L.it, L.n, keys, 64);
    PmHeader *add = pm_header_new();
    for (int i = 0; i < L.n; i++) {
        if (L.it[i].kind == HF_NOTE) continue;
        char card[81]; hf_card(&L.it[i], cf.software, card); pm_header_append_card(add, card);
    }
    for (int i = 0; i < L.n; i++) {
        if (L.it[i].kind == HF_NOTE) continue;
        char t[200]; hf_history(&L.it[i], cf.software, t, sizeof t); hf_add_history(add, t);
    }
    CHECK(pm_fits_update_header(tmp("h.fits"), keys, add, msg, sizeof msg) == PM_OK, "reescribe solo la cabecera: %s", msg);
    PmImage *r = NULL;
    CHECK(pm_fits_read(tmp("h.fits"), -1, &r, msg, sizeof msg) == PM_OK, "lee la imagen saneada: %s", msg);
    if (r) {
        int same = r->src_bitpix == 16 && r->w == 64 && r->h == 48;
        for (int i = 0; same && i < 64 * 48; i++) if (r->data[i] != img->data[i]) same = 0;
        CHECK(same, "píxeles y BITPIX iguales después de sanear");
        char v[80];
        CHECK(pm_header_get_str(r->hdr, "DATE-OBS", v, sizeof v) && !strcmp(v, "2010-12-14T07:01:58"), "DATE-OBS escrita: %s", v);
        struct stat st;
        CHECK(stat(tmp("h.fits"), &st) == 0 && st.st_size % 2880 == 0, "tamaño múltiplo de 2880");
        HfList L2 = {0};
        hf_analyze(r->hdr, r->w, r->h, &cf, &L2);
        int left = 0;
        for (int i = 0; i < L2.n; i++) if (L2.it[i].kind != HF_NOTE) left++;
        CHECK(left == 0, "la segunda pasada no propone nada (%d)", left);
        hf_list_free(&L2);
        pm_image_free(r);
    }
    hf_list_free(&L);
    pm_header_free(add);
    pm_header_free(h);
    pm_image_free(img);
}

int main(void)
{
    snprintf(tmpdir, sizeof tmpdir, "/tmp/pm_test_%ld", (long)getpid());
    if (mkdir(tmpdir, 0700) != 0) return 2;
    setenv("XDG_DATA_HOME", tmpdir, 1);
    test_cards();
    test_fits_roundtrip();
    test_photometry();
    test_bmp();
    test_misc();
    test_filters();
    test_psf_fit();
    test_align();
    test_calib();
    test_fringe();
    test_cosmic();
    test_pixmath();
    test_adjust();
    test_rgb();
    test_camchar();
    test_cmd();
    test_phase();
    test_minima();
    test_cometphys();
    test_galaxy();
    test_doubles();
    test_seeing();
    test_growth();
    test_series();
    test_field_rotation();
    test_diffphot();
    test_moving();
    test_erase();
    test_transit_base();
    test_psfphot();
    test_activity();
    test_period();
    test_limmag();
    test_stdcal();
    test_platesolve();
    test_contour_comet_deconv();
    test_hdrfix();
    if (getenv("PM_KEEP")) printf("dir %s\n", tmpdir);
    printf("%d comprobaciones, %d fallas\n", checks, fails);
    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf %s", tmpdir);
    if (!getenv("PM_KEEP") && system(cmd) != 0) {}
    return fails ? 1 : 0;
}
