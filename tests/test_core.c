/* Photometria — pruebas del núcleo con imágenes sintéticas.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * make test   (o make asan para correrlas con AddressSanitizer)
 */
#include "../core/align.h"
#include "../core/bmp.h"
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
    printf("%d comprobaciones, %d fallas\n", checks, fails);
    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf %s", tmpdir);
    if (system(cmd) != 0) {}
    return fails ? 1 : 0;
}
