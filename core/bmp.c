/* Photometria — lectura de BMP (secuencias planetarias).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "bmp.h"
#include "fits.h"
#include "gettext.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static uint32_t le32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t le16(const unsigned char *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

int pm_bmp_probe(const char *path)
{
    unsigned char b[2];
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t r = fread(b, 1, 2, f);
    fclose(f);
    return r == 2 && b[0] == 'B' && b[1] == 'M';
}

#define FAIL(code, text) do { if (msg && msglen) snprintf(msg, msglen, "%s", text); \
    free(buf); return code; } while (0)

int pm_bmp_read(const char *path, PmImage **out, char *msg, size_t msglen)
{
    unsigned char *buf = NULL;
    *out = NULL;
    if (msg && msglen) msg[0] = '\0';

    FILE *f = fopen(path, "rb");
    if (!f) {
        if (msg && msglen) snprintf(msg, msglen, _("no se pudo abrir: %s"), strerror(errno));
        return PM_ERR_IO;
    }
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || st.st_size < 26 || st.st_size > (off_t)1 << 31) {
        fclose(f);
        FAIL(PM_ERR_FMT, _("BMP vacío o demasiado grande"));
    }
    size_t fsize = (size_t)st.st_size;
    buf = malloc(fsize);
    if (!buf) { fclose(f); FAIL(PM_ERR_MEM, _("sin memoria")); }
    size_t got = fread(buf, 1, fsize, f);
    fclose(f);
    if (got != fsize) FAIL(PM_ERR_IO, _("no se pudo leer el archivo"));
    if (buf[0] != 'B' || buf[1] != 'M') FAIL(PM_ERR_FMT, _("no es un BMP"));

    uint32_t off = le32(buf + 10);
    uint32_t dib = le32(buf + 14);
    int32_t w, h;
    int bpp, comp = 0, ncolors = 0, palentry = 4;
    if (dib == 12) {
        w = le16(buf + 18); h = (int16_t)le16(buf + 20); bpp = le16(buf + 24);
        palentry = 3;
    } else if (dib >= 40 && 14 + dib <= fsize) {
        w = (int32_t)le32(buf + 18); h = (int32_t)le32(buf + 22);
        bpp = le16(buf + 28); comp = (int)le32(buf + 30); ncolors = (int)le32(buf + 46);
    } else FAIL(PM_ERR_FMT, _("cabecera BMP desconocida"));

    int topdown = h < 0;
    if (topdown) h = -h;
    if (w <= 0 || h <= 0 || w > PM_MAX_DIM || h > PM_MAX_DIM) FAIL(PM_ERR_FMT, _("dimensiones BMP inválidas"));
    if (!(bpp == 8 || bpp == 24 || bpp == 32)) FAIL(PM_ERR_UNSUP, _("BMP de esta profundidad todavía no soportado (se leen 8, 24 y 32 bits)"));
    if (!(comp == 0 || (comp == 3 && bpp == 32))) FAIL(PM_ERR_UNSUP, _("BMP comprimido no soportado"));

    uint64_t stride = (((uint64_t)bpp * (uint64_t)w + 31) / 32) * 4;
    if ((uint64_t)off + stride * (uint64_t)h > fsize) FAIL(PM_ERR_FMT, _("BMP truncado"));

    unsigned char pal[256][3];
    int gray = 1;
    if (bpp == 8) {
        if (ncolors <= 0 || ncolors > 256) ncolors = 256;
        size_t pstart = 14 + dib;
        if (pstart + (size_t)ncolors * (size_t)palentry > off) {
            /* Sin paleta: se asume escala de grises. */
            for (int i = 0; i < 256; i++) pal[i][0] = pal[i][1] = pal[i][2] = (unsigned char)i;
        } else {
            for (int i = 0; i < 256; i++) pal[i][0] = pal[i][1] = pal[i][2] = (unsigned char)i;
            for (int i = 0; i < ncolors; i++) {
                const unsigned char *p = buf + pstart + (size_t)i * (size_t)palentry;
                pal[i][0] = p[2]; pal[i][1] = p[1]; pal[i][2] = p[0];
            }
        }
        for (int i = 0; i < ncolors; i++)
            if (pal[i][0] != pal[i][1] || pal[i][1] != pal[i][2]) { gray = 0; break; }
    } else gray = 0;

    PmImage *img = pm_image_new(w, h, gray ? 1 : 3);
    if (!img) FAIL(PM_ERR_MEM, _("sin memoria"));
    size_t plane = (size_t)w * (size_t)h;

    for (int row = 0; row < h; row++) {
        /* En los BMP comunes la primera fila del archivo es la de abajo,
         * igual que en FITS: y = row. */
        int y = topdown ? h - 1 - row : row;
        const unsigned char *src = buf + off + (size_t)row * stride;
        float *d0 = img->data + (size_t)y * (size_t)w;
        for (int x = 0; x < w; x++) {
            unsigned r, g, b;
            if (bpp == 8) { const unsigned char *c = pal[src[x]]; r = c[0]; g = c[1]; b = c[2]; }
            else { const unsigned char *p = src + (size_t)x * (size_t)(bpp / 8); b = p[0]; g = p[1]; r = p[2]; }
            if (gray) d0[x] = (float)r;
            else { d0[x] = (float)r; d0[plane + (size_t)x] = (float)g; d0[2 * plane + (size_t)x] = (float)b; }
        }
    }
    free(buf);

    char card[PM_CARD_LEN + 1];
    pm_card_make(card, "COMMENT", NULL, 0, _("imagen leída de un BMP de 8 bits por canal"));
    pm_header_append_card(img->hdr, card);
    pm_image_set_path(img, path);
    img->src_bitpix = 8;
    *out = img;
    return PM_OK;
}
