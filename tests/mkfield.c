/* Photometria — genera imágenes sintéticas para probar el programa.
 *   tests/mkfield DIR
 * Escribe tres campos estelares FITS (16 bits, con cabecera completa, con
 * un "asteroide" que se mueve; el tercero girado 1.8° y corrido), un dark, un flat y un BMP planetario. */
#include "../core/fits.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t s = 1234567;
static double ur(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (double)(s >> 11) / 9007199254740992.0; }
static double gs(void) { double u = ur(), v = ur(); return sqrt(-2 * log(u + 1e-300)) * cos(2 * M_PI * v); }

static void star(PmImage *img, double cx, double cy, double flux, double sig)
{
    int r = (int)(6 * sig) + 2;
    for (int y = (int)cy - r; y <= (int)cy + r; y++)
        for (int x = (int)cx - r; x <= (int)cx + r; x++) {
            if (x < 0 || y < 0 || x >= img->w || y >= img->h) continue;
            double ax = 0.5 * (erf((x + 1 - cx) / (sig * M_SQRT2)) - erf((x - cx) / (sig * M_SQRT2)));
            double ay = 0.5 * (erf((y + 1 - cy) / (sig * M_SQRT2)) - erf((y - cy) / (sig * M_SQRT2)));
            img->data[(size_t)y * img->w + x] += (float)(flux * ax * ay);
        }
}

static void noise(PmImage *img, double gain, double rn)
{
    for (size_t i = 0; i < (size_t)img->w * img->h; i++) {
        double e = img->data[i] * gain;
        e += sqrt(e > 0 ? e : 0) * gs() + rn * gs();
        double v = e / gain;
        img->data[i] = (float)(v < 0 ? 0 : v > 65535 ? 65535 : floor(v + 0.5));
    }
}

static void header(PmImage *img, const char *type, const char *date, double exp)
{
    pm_header_set_str(img->hdr, "IMAGETYP", type, "tipo de imagen");
    pm_header_set_str(img->hdr, "OBJECT", "Campo sintético", NULL);
    pm_header_set_str(img->hdr, "DATE-OBS", date, "inicio de la exposición (UTC)");
    pm_header_set_double(img->hdr, "EXPTIME", exp, "segundos");
    pm_header_set_str(img->hdr, "FILTER", "V", NULL);
    pm_header_set_double(img->hdr, "EGAIN", 1.6, "electrones por ADU");
    pm_header_set_double(img->hdr, "RDNOISE", 8.5, "ruido de lectura (e-)");
    pm_header_set_double(img->hdr, "CCD-TEMP", -15.0, "grados C");
    pm_header_set_double(img->hdr, "XPIXSZ", 3.76, "micrones");
    pm_header_set_double(img->hdr, "FOCALLEN", 1200.0, "mm");
    pm_header_set_double(img->hdr, "AIRMASS", 1.183, NULL);
    pm_header_set_str(img->hdr, "TELESCOP", "Refractor 80 mm f/15", NULL);
    pm_header_set_double(img->hdr, "SITELAT", -34.78, NULL);
    pm_header_set_double(img->hdr, "SITELONG", -55.95, NULL);
}

/* rot (grados), dx, dy: el campo girado alrededor del centro y corrido,
 * como si la montura se hubiera movido entre tomas. */
static void field(const char *path, double ast_x, const char *date, double rot, double dx, double dy)
{
    double cr = cos(rot * M_PI / 180), sr = sin(rot * M_PI / 180);
#define TX(x, y) (400 + cr * ((x) - 400) - sr * ((y) - 300) + dx)
#define TY(x, y) (300 + sr * ((x) - 400) + cr * ((y) - 300) + dy)
    PmImage *img = pm_image_new(800, 600, 1);
    for (int y = 0; y < img->h; y++)
        for (int x = 0; x < img->w; x++)
            img->data[(size_t)y * img->w + x] = (float)(600 + 0.08 * x + 0.05 * y);   /* fondo con gradiente */
    uint64_t keep = s;
    s = 99991;
    for (int k = 0; k < 160; k++) {
        double f = 300 * pow(10, 2.6 * ur());
        double x = 10 + 780 * ur(), y = 10 + 580 * ur(), sg = 1.3 + 0.15 * ur();
        star(img, TX(x, y), TY(x, y), f, sg);
    }
    star(img, TX(400.3, 300.7), TY(400.3, 300.7), 900000, 1.4);   /* una brillante, saturada */
    s = keep;
    star(img, TX(ast_x, 222.4), TY(ast_x, 222.4), 12000, 1.35);   /* el asteroide */
#undef TX
#undef TY
    noise(img, 1.6, 8.5);
    header(img, "Light Frame", date, 60);
    pm_header_set_double(img->hdr, "SATURATE", 60000, "ADU");
    char msg[256];
    if (pm_fits_write(path, img, 16, msg, sizeof msg)) fprintf(stderr, "%s\n", msg);
    pm_image_free(img);
}

static void flat_dark(const char *dir)
{
    char p[512], msg[256];
    PmImage *d = pm_image_new(800, 600, 1);
    for (size_t i = 0; i < 800 * 600; i++) d->data[i] = 100;
    for (int k = 0; k < 300; k++) d->data[(size_t)(ur() * 599) * 800 + (size_t)(ur() * 799)] = 3000;
    noise(d, 1.6, 8.5);
    header(d, "Dark Frame", "2026-11-30T23:40:00", 60);
    snprintf(p, sizeof p, "%s/dark_60s.fits", dir);
    pm_fits_write(p, d, 16, msg, sizeof msg);
    for (int y = 0; y < 600; y++)
        for (int x = 0; x < 800; x++) {
            double r2 = ((x - 400.0) * (x - 400.0) + (y - 300.0) * (y - 300.0)) / (500.0 * 500.0);
            d->data[(size_t)y * 800 + x] = (float)(30000 * (1 - 0.35 * r2));
        }
    noise(d, 1.6, 8.5);
    pm_header_free(d->hdr);
    d->hdr = pm_header_new();
    header(d, "Flat Field", "2026-11-30T22:10:00", 2);
    snprintf(p, sizeof p, "%s/flat_V.fits", dir);
    pm_fits_write(p, d, 16, msg, sizeof msg);
    pm_image_free(d);
}

static void planet_bmp(const char *path)
{
    int w = 320, h = 240, stride = (w * 3 + 3) & ~3;
    FILE *f = fopen(path, "wb");
    unsigned char hd[54] = { 'B', 'M' };
    int size = 54 + stride * h;
    hd[2] = size & 255; hd[3] = (size >> 8) & 255; hd[4] = (size >> 16) & 255;
    hd[10] = 54; hd[14] = 40; hd[18] = w & 255; hd[19] = w >> 8; hd[22] = h & 255; hd[23] = h >> 8;
    hd[26] = 1; hd[28] = 24;
    fwrite(hd, 1, 54, f);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            double dx = (x - 160) / 90.0, dy = (y - 120) / 84.0, r2 = dx * dx + dy * dy;
            double v = 0;
            if (r2 < 1) {
                double limb = pow(1 - r2, 0.25);
                double band = 0.82 + 0.18 * cos(dy * 11) + (fabs(dy + 0.35) < 0.08 ? -0.25 : 0);
                v = 225 * limb * band;
            }
            v += 6 + 3 * gs();
            int g = v < 0 ? 0 : v > 255 ? 255 : (int)v;
            int r = g * 255 / 235 > 255 ? 255 : g * 255 / 235, b = g * 200 / 255;
            fputc(b, f); fputc(g, f); fputc(r, f);
        }
        for (int k = w * 3; k < stride; k++) fputc(0, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    char p[512];
    snprintf(p, sizeof p, "%s/campo_V_001.fits", dir); field(p, 250.2, "2026-12-01T01:12:00", 0, 0, 0);
    snprintf(p, sizeof p, "%s/campo_V_002.fits", dir); field(p, 262.8, "2026-12-01T01:42:00", 0, 0, 0);
    snprintf(p, sizeof p, "%s/campo_V_003.fits", dir); field(p, 275.4, "2026-12-01T02:12:00", 1.8, 14.3, -9.6);
    flat_dark(dir);
    snprintf(p, sizeof p, "%s/jupiter_0001.bmp", dir); planet_bmp(p);
    return 0;
}
