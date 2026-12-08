/* Photometria — lectura y escritura FITS (imágenes).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#define _GNU_SOURCE
#include "fits.h"
#include "gettext.h"

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define BLOCK 2880
#define MAX_HEADER_BLOCKS 4000      /* 144000 tarjetas: más que suficiente */
#define MAX_HDUS 256

typedef struct {
    int      is_primary;
    char     xtension[80];
    long     bitpix;
    int      naxis;
    long     naxisn[9];
    long     pcount, gcount;
    double   bzero, bscale;
    int      has_blank;
    int64_t  blank;
    int      zimage;              /* extensión comprimida (fpack) */
    uint64_t data_offset;         /* desde el comienzo del archivo */
    uint64_t data_bytes;          /* sin relleno */
    PmHeader *hdr;                /* tarjetas no estructurales */
} Hdu;

/* Conversión segura a entero: fuera de rango o NaN da 'bad'. */
static long to_long(double d, long bad)
{
    if (!(d > -9.0e15 && d < 9.0e15)) return bad;
    return (long)d;
}

static void msgf(char *msg, size_t len, const char *fmt, const char *a)
{
    if (msg && len) snprintf(msg, len, fmt, a);
}

static void msg_append(char *msg, size_t len, const char *text)
{
    if (!msg || !len) return;
    size_t n = strlen(msg);
    if (n && n + 2 < len) { msg[n++] = ';'; msg[n++] = ' '; msg[n] = '\0'; }
    snprintf(msg + n, len - n, "%s", text);
}

/* Lee una cabecera a partir de la posición actual. Devuelve 1 si leyó una
 * cabecera, 0 si llegó al final del archivo, <0 si hubo un error. */
static int read_hdu_header(FILE *f, uint64_t fsize, Hdu *u, int want_cards,
                           char *msg, size_t msglen)
{
    char block[BLOCK];
    int got_end = 0, nblocks = 0, first = 1;
    uint64_t start = (uint64_t)ftello(f);

    memset(u, 0, sizeof *u);
    u->bscale = 1.0;
    u->gcount = 1;
    if (want_cards) u->hdr = pm_header_new();

    while (!got_end) {
        size_t r = fread(block, 1, BLOCK, f);
        if (r == 0 && first) return 0;
        if (r < BLOCK) {
            /* Bloque incompleto: se acepta si ya está el END. */
            if (r == 0) break;
            memset(block + r, ' ', BLOCK - r);
        }
        if (++nblocks > MAX_HEADER_BLOCKS) {
            msgf(msg, msglen, _("cabecera demasiado larga%s"), "");
            return PM_ERR_FMT;
        }
        for (int i = 0; i < 36 && !got_end; i++) {
            char card[PM_CARD_LEN + 1], key[9], val[80], com[80];
            int is_str;
            memcpy(card, block + i * 80, 80);
            card[80] = '\0';
            int hasv = pm_card_parse(card, key, val, sizeof val, com, sizeof com, &is_str);

            if (first) {
                first = 0;
                if (strcmp(key, "SIMPLE") == 0) u->is_primary = 1;
                else if (strcmp(key, "XTENSION") == 0) {
                    snprintf(u->xtension, sizeof u->xtension, "%s", val);
                } else {
                    if (start == 0) msgf(msg, msglen, _("no es un archivo FITS%s"), "");
                    return start == 0 ? PM_ERR_FMT : 0;   /* basura al final: se ignora */
                }
                continue;
            }
            if (strcmp(key, "END") == 0) { got_end = 1; break; }

            if (hasv) {
                char *end;
                double d;
                for (char *p = val; *p; p++) if (*p == 'D') *p = 'E';
                d = strtod(val, &end);
                int num = (end != val);
                if (strcmp(key, "BITPIX") == 0 && num) u->bitpix = to_long(d, 0);
                else if (strcmp(key, "NAXIS") == 0 && num) u->naxis = (d >= 0 && d <= 9) ? (int)d : 99;
                else if (strncmp(key, "NAXIS", 5) == 0 && num) {
                    int k = atoi(key + 5);
                    if (k >= 1 && k <= 9) u->naxisn[k - 1] = to_long(d, -1);
                }
                else if (strcmp(key, "PCOUNT") == 0 && num) u->pcount = to_long(d, -1);
                else if (strcmp(key, "GCOUNT") == 0 && num) u->gcount = to_long(d, -1);
                else if (strcmp(key, "BZERO") == 0 && num) u->bzero = d;
                else if (strcmp(key, "BSCALE") == 0 && num) u->bscale = d;
                else if (strcmp(key, "BLANK") == 0 && num) { u->has_blank = 1; u->blank = (int64_t)llround(d); }
                else if (strcmp(key, "ZIMAGE") == 0 && val[0] == 'T') u->zimage = 1;
            }
            if (want_cards && !pm_key_structural(key)) {
                /* Tarjetas en blanco al final de la cabecera: se descartan. */
                if (key[0] || com[0] || hasv) pm_header_append_card(u->hdr, card);
            }
        }
        if (r < BLOCK) break;
    }
    if (!got_end) {
        msg_append(msg, msglen, _("cabecera sin END"));
        if (nblocks == 0) return PM_ERR_FMT;
    }

    /* Validación de la estructura. */
    long ab = (u->bitpix < 0 && u->bitpix > -1000) ? -u->bitpix : u->bitpix;
    if (ab != 8 && ab != 16 && ab != 32 && ab != 64) {
        msgf(msg, msglen, _("BITPIX inválido%s"), "");
        return PM_ERR_FMT;
    }
    if (u->naxis < 0 || u->naxis > 9) {
        msgf(msg, msglen, _("NAXIS inválido%s"), "");
        return PM_ERR_FMT;
    }
    if (u->gcount < 0 || u->pcount < 0) {
        msgf(msg, msglen, _("PCOUNT o GCOUNT inválidos%s"), "");
        return PM_ERR_FMT;
    }
    if (u->bscale == 0.0) u->bscale = 1.0;

    uint64_t n = 0;
    if (u->naxis > 0) {
        n = 1;
        /* En los grupos aleatorios NAXIS1 = 0 no cuenta. */
        for (int k = 0; k < u->naxis; k++) {
            long v = u->naxisn[k];
            if (v < 0) { msgf(msg, msglen, _("NAXISn negativo%s"), ""); return PM_ERR_FMT; }
            if (v == 0 && k == 0 && u->is_primary) continue;
            if (v > 0 && n > UINT64_MAX / (uint64_t)v) { msgf(msg, msglen, _("tamaño desbordado%s"), ""); return PM_ERR_FMT; }
            n *= (uint64_t)v;
        }
        n = (uint64_t)u->gcount * (n + (uint64_t)u->pcount);
        if (n > UINT64_MAX / 8) { msgf(msg, msglen, _("tamaño desbordado%s"), ""); return PM_ERR_FMT; }
        n *= (uint64_t)(ab / 8);
    }
    u->data_offset = (uint64_t)ftello(f);
    u->data_bytes = n;
    (void)fsize;
    return 1;
}

static uint64_t padded(uint64_t n)
{
    return (n + BLOCK - 1) / BLOCK * BLOCK;
}

static int is_image_hdu(const Hdu *u)
{
    if (u->zimage) return 0;
    if (!u->is_primary && strcmp(u->xtension, "IMAGE") != 0) return 0;
    return u->naxis >= 2 && u->naxisn[0] > 0 && u->naxisn[1] > 0;
}

/* Recorre las HDU hasta la pedida. Deja el archivo y u listos. */
static int locate(FILE *f, uint64_t fsize, int hdu, int want_cards, Hdu *u,
                  char *msg, size_t msglen)
{
    int saw_fpack = 0;
    for (int i = 0; i < MAX_HDUS; i++) {
        int r = read_hdu_header(f, fsize, u, want_cards, msg, msglen);
        if (r < 0) { pm_header_free(u->hdr); u->hdr = NULL; return r; }
        if (r == 0) { pm_header_free(u->hdr); u->hdr = NULL; break; }
        if (u->zimage) saw_fpack = 1;
        if ((hdu < 0 && is_image_hdu(u)) || hdu == i) {
            if (!is_image_hdu(u)) {
                pm_header_free(u->hdr); u->hdr = NULL;
                if (u->zimage) { msgf(msg, msglen, _("imagen comprimida (fpack): todavía no soportada%s"), ""); return PM_ERR_UNSUP; }
                msgf(msg, msglen, _("la HDU pedida no es una imagen%s"), "");
                return PM_ERR_NOIMG;
            }
            return PM_OK;
        }
        pm_header_free(u->hdr); u->hdr = NULL;
        uint64_t next = u->data_offset + padded(u->data_bytes);
        if (next >= fsize) break;
        if (fseeko(f, (off_t)next, SEEK_SET) != 0) break;
    }
    if (saw_fpack) {
        msgf(msg, msglen, _("imagen comprimida (fpack): todavía no soportada%s"), "");
        return PM_ERR_UNSUP;
    }
    msgf(msg, msglen, _("el archivo no tiene una imagen de 2 ejes%s"), "");
    return PM_ERR_NOIMG;
}

static void hdu_dims(const Hdu *u, int *w, int *h, int *nchan, char *msg, size_t msglen)
{
    *w = (int)u->naxisn[0];
    *h = (int)u->naxisn[1];
    long n3 = u->naxis >= 3 ? u->naxisn[2] : 1;
    if (n3 == 3) *nchan = 3;
    else {
        *nchan = 1;
        if (n3 > 1) msg_append(msg, msglen, _("cubo de datos: se lee solo el primer plano"));
    }
}

int pm_fits_probe(const char *path)
{
    char buf[10];
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t r = fread(buf, 1, 9, f);
    fclose(f);
    return r == 9 && memcmp(buf, "SIMPLE  =", 9) == 0;
}

static FILE *open_sized(const char *path, uint64_t *fsize, char *msg, size_t msglen)
{
    struct stat st;
    FILE *f = fopen(path, "rb");
    if (!f) { msgf(msg, msglen, _("no se pudo abrir: %s"), strerror(errno)); return NULL; }
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode)) {
        fclose(f);
        msgf(msg, msglen, _("no es un archivo común%s"), "");
        return NULL;
    }
    *fsize = (uint64_t)st.st_size;
    return f;
}

int pm_fits_read_header(const char *path, PmHeader **hdr, int *w, int *h, int *nchan,
                        char *msg, size_t msglen)
{
    uint64_t fsize;
    Hdu u;
    if (msg && msglen) msg[0] = '\0';
    FILE *f = open_sized(path, &fsize, msg, msglen);
    if (!f) return PM_ERR_IO;
    int r = locate(f, fsize, -1, hdr != NULL, &u, msg, msglen);
    fclose(f);
    if (r != PM_OK) return r;
    hdu_dims(&u, w, h, nchan, msg, msglen);
    if (hdr) *hdr = u.hdr;
    return PM_OK;
}

static inline uint64_t be_u64(const unsigned char *p)
{
    return ((uint64_t)p[0] << 56) | ((uint64_t)p[1] << 48) | ((uint64_t)p[2] << 40) |
           ((uint64_t)p[3] << 32) | ((uint64_t)p[4] << 24) | ((uint64_t)p[5] << 16) |
           ((uint64_t)p[6] << 8) | (uint64_t)p[7];
}

static inline uint32_t be_u32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

int pm_fits_read(const char *path, int hdu, PmImage **out, char *msg, size_t msglen)
{
    uint64_t fsize;
    Hdu u;
    int w, h, nchan;

    *out = NULL;
    if (msg && msglen) msg[0] = '\0';
    FILE *f = open_sized(path, &fsize, msg, msglen);
    if (!f) return PM_ERR_IO;

    int r = locate(f, fsize, hdu, 1, &u, msg, msglen);
    if (r != PM_OK) { fclose(f); return r; }
    hdu_dims(&u, &w, &h, &nchan, msg, msglen);

    PmImage *img = pm_image_new(w, h, nchan);
    if (!img) {
        fclose(f);
        pm_header_free(u.hdr);
        msgf(msg, msglen, _("imagen demasiado grande o sin memoria%s"), "");
        return PM_ERR_MEM;
    }
    pm_header_free(img->hdr);
    img->hdr = u.hdr;
    img->src_bitpix = (int)u.bitpix;
    pm_image_set_path(img, path);

    int bpp = (int)(u.bitpix < 0 ? -u.bitpix : u.bitpix) / 8;
    uint64_t npix = (uint64_t)w * (uint64_t)h * (uint64_t)nchan;
    uint64_t avail = fsize > u.data_offset ? fsize - u.data_offset : 0;
    uint64_t can = avail / (uint64_t)bpp;
    if (can < npix) msg_append(msg, msglen, _("archivo truncado: faltan datos, completados con NaN"));
    /* Un FITS copiado como texto (correo, chat, algunas nubes) cambia cada
     * byte que no es ASCII por el carácter de reemplazo UTF-8 (EF BF BD): el
     * archivo crece y los datos quedan perdidos. Se detecta y se rechaza. */
    if (avail > npix * (uint64_t)bpp + 2 * 2880 && npix > 1000) {
        unsigned char probe[65536];
        fseeko(f, (off_t)u.data_offset, SEEK_SET);
        size_t got = fread(probe, 1, sizeof probe, f);
        size_t rep = 0;
        for (size_t k = 0; k + 2 < got; k++) if (probe[k] == 0xEF && probe[k + 1] == 0xBF && probe[k + 2] == 0xBD) rep++;
        if (rep > got / 30) {
            fclose(f);
            pm_image_free(img);
            if (msg && msglen)
                snprintf(msg, msglen, _("archivo dañado: fue copiado como texto y los datos se perdieron (pesa %.1f MB y debería pesar unos %.1f MB); hay que copiarlo de nuevo, por ejemplo dentro de un .zip"),
                         fsize / 1e6, (u.data_offset + npix * (uint64_t)bpp) / 1e6);
            return PM_ERR_FMT;
        }
    }

    /* Conversión por trozos de ~1 MB, para no duplicar la imagen en RAM. */
    enum { CHUNK = 1 << 20 };
    unsigned char *buf = malloc(CHUNK);
    if (!buf) { fclose(f); pm_image_free(img); msgf(msg, msglen, _("sin memoria%s"), ""); return PM_ERR_MEM; }
    fseeko(f, (off_t)u.data_offset, SEEK_SET);

    const double bz = u.bzero, bs = u.bscale;
    const int intdata = u.bitpix > 0;
    uint64_t i = 0;
    while (i < npix) {
        uint64_t want = npix - i;
        if (want > CHUNK / (uint64_t)bpp) want = CHUNK / (uint64_t)bpp;
        size_t got = fread(buf, (size_t)bpp, (size_t)want, f);
        for (size_t k = 0; k < got; k++, i++) {
            const unsigned char *p = buf + k * (size_t)bpp;
            double v;
            int64_t raw = 0;   /* long es de 32 bits en sistemas de 32 bits */
            switch (u.bitpix) {
            case 8:   raw = p[0]; break;
            case 16:  raw = (int16_t)(((unsigned)p[0] << 8) | p[1]); break;
            case 32:  raw = (int32_t)be_u32(p); break;
            case 64:  raw = (int64_t)be_u64(p); break;
            case -32: { uint32_t t = be_u32(p); float fl; memcpy(&fl, &t, 4); v = fl; goto have; }
            case -64: { uint64_t t = be_u64(p); double d; memcpy(&d, &t, 8); v = d; goto have; }
            }
            if (intdata && u.has_blank && raw == u.blank) { img->data[i] = NAN; continue; }
            v = (double)raw;
        have:
            v = bz + bs * v;
            img->data[i] = isfinite(v) ? (float)v : NAN;
        }
        if (got < want) break;
    }
    for (; i < npix; i++) img->data[i] = NAN;
    free(buf);
    fclose(f);
    *out = img;
    return PM_OK;
}

/* ---------- lectura por filas ---------- */

int pm_fits_reader_open(PmFitsReader *r, const char *path, char *msg, size_t msglen)
{
    uint64_t fsize;
    Hdu u;
    memset(r, 0, sizeof *r);
    if (msg && msglen) msg[0] = '\0';
    FILE *f = open_sized(path, &fsize, msg, msglen);
    if (!f) return PM_ERR_IO;
    int e = locate(f, fsize, -1, 1, &u, msg, msglen);
    if (e != PM_OK) { fclose(f); return e; }
    hdu_dims(&u, &r->w, &r->h, &r->nchan, msg, msglen);
    if (!pm_image_bytes(r->w, r->h, r->nchan)) {
        fclose(f);
        pm_header_free(u.hdr);
        msgf(msg, msglen, _("imagen demasiado grande%s"), "");
        return PM_ERR_MEM;
    }
    r->f = f;
    r->data_offset = u.data_offset;
    r->fsize = fsize;
    r->bitpix = (int)u.bitpix;
    r->has_blank = u.has_blank;
    r->blank = u.blank;
    r->bzero = u.bzero;
    r->bscale = u.bscale;
    r->hdr = u.hdr;
    return PM_OK;
}

int pm_fits_reader_rows(PmFitsReader *r, int c, int y0, int ny, float *out)
{
    if (!r->f || c < 0 || c >= r->nchan || y0 < 0 || ny <= 0 || y0 + ny > r->h) return PM_ERR_IO;
    FILE *f = r->f;
    int bpp = (r->bitpix < 0 ? -r->bitpix : r->bitpix) / 8;
    size_t n = (size_t)ny * (size_t)r->w;
    uint64_t start = r->data_offset + ((uint64_t)c * r->h * r->w + (uint64_t)y0 * r->w) * (uint64_t)bpp;
    unsigned char *buf = malloc(n * (size_t)bpp);
    if (!buf) return PM_ERR_MEM;
    size_t got = 0;
    if (start < r->fsize && fseeko(f, (off_t)start, SEEK_SET) == 0)
        got = fread(buf, (size_t)bpp, n, f);
    for (size_t i = 0; i < n; i++) {
        if (i >= got) { out[i] = NAN; continue; }
        const unsigned char *p = buf + i * (size_t)bpp;
        double v;
        int64_t raw = 0;
        switch (r->bitpix) {
        case 8:   raw = p[0]; break;
        case 16:  raw = (int16_t)(((unsigned)p[0] << 8) | p[1]); break;
        case 32:  raw = (int32_t)be_u32(p); break;
        case 64:  raw = (int64_t)be_u64(p); break;
        case -32: { uint32_t t = be_u32(p); float fl; memcpy(&fl, &t, 4); v = fl; goto have; }
        default:  { uint64_t t = be_u64(p); double d; memcpy(&d, &t, 8); v = d; goto have; }
        }
        if (r->has_blank && raw == r->blank) { out[i] = NAN; continue; }
        v = (double)raw;
    have:
        v = r->bzero + r->bscale * v;
        out[i] = isfinite(v) ? (float)v : NAN;
    }
    free(buf);
    return PM_OK;
}

void pm_fits_reader_close(PmFitsReader *r)
{
    if (r->f) fclose(r->f);
    pm_header_free(r->hdr);
    memset(r, 0, sizeof *r);
}

/* ---------- escritura ---------- */

static void put_card(FILE *f, const char *card, int *ncards)
{
    char c[PM_CARD_LEN + 1];
    snprintf(c, sizeof c, "%-80s", card);
    fwrite(c, 1, 80, f);
    (*ncards)++;
}

static void put_value(FILE *f, int *ncards, const char *key, const char *val, int is_str,
                      const char *comment)
{
    char c[PM_CARD_LEN + 1];
    pm_card_make(c, key, val, is_str, comment);
    put_card(f, c, ncards);
}

static void put_long(FILE *f, int *ncards, const char *key, long v, const char *comment)
{
    char s[32];
    snprintf(s, sizeof s, "%ld", v);
    put_value(f, ncards, key, s, 0, comment);
}

static void put_double(FILE *f, int *ncards, const char *key, double v, const char *comment)
{
    char s[40];
    snprintf(s, sizeof s, "%.10G", v);
    if (!strpbrk(s, ".EN")) strcat(s, ".");
    put_value(f, ncards, key, s, 0, comment);
}

static void pad_block(FILE *f, long written, char fill)
{
    long rem = written % BLOCK;
    if (rem == 0) return;
    for (long k = rem; k < BLOCK; k++) fputc(fill, f);
}

int pm_fits_write(const char *path, const PmImage *img, int bitpix, char *msg, size_t msglen)
{
    if (msg && msglen) msg[0] = '\0';
    if (bitpix != -32 && bitpix != 16 && bitpix != 32) bitpix = -32;

    size_t tlen = strlen(path) + 16;
    char *tmp = malloc(tlen);
    if (!tmp) return PM_ERR_MEM;
    snprintf(tmp, tlen, "%s.tmp%ld", path, (long)getpid());
    FILE *f = fopen(tmp, "wb");
    if (!f) { msgf(msg, msglen, _("no se pudo escribir: %s"), strerror(errno)); free(tmp); return PM_ERR_IO; }

    size_t npix = (size_t)img->w * (size_t)img->h * (size_t)img->nchan;
    double mn = INFINITY, mx = -INFINITY;
    for (size_t i = 0; i < npix; i++) {
        float v = img->data[i];
        if (v < mn) mn = v;
        if (v > mx) mx = v;
    }

    int nc = 0;
    put_value(f, &nc, "SIMPLE", "T", 0, "archivo conforme al estándar FITS");
    put_long(f, &nc, "BITPIX", bitpix, bitpix < 0 ? "punto flotante IEEE de 32 bits" : "enteros con signo");
    put_long(f, &nc, "NAXIS", img->nchan > 1 ? 3 : 2, "número de ejes");
    put_long(f, &nc, "NAXIS1", img->w, "ancho en píxeles");
    put_long(f, &nc, "NAXIS2", img->h, "alto en píxeles");
    if (img->nchan > 1) put_long(f, &nc, "NAXIS3", img->nchan, "planos de color R, G, B");
    if (bitpix == 16) {
        put_double(f, &nc, "BZERO", 32768.0, "enteros sin signo de 16 bits");
        put_double(f, &nc, "BSCALE", 1.0, "");
    }
    if (isfinite(mn)) {
        put_double(f, &nc, "DATAMIN", mn, "valor mínimo");
        put_double(f, &nc, "DATAMAX", mx, "valor máximo");
    }
    {
        char d[32];
        time_t t = time(NULL);
        strftime(d, sizeof d, "%Y-%m-%dT%H:%M:%S", gmtime(&t));
        put_value(f, &nc, "DATE", d, 1, "fecha de escritura del archivo (UTC)");
    }
    for (int i = 0; img->hdr && i < img->hdr->n; i++) {
        char key[9];
        pm_card_parse(img->hdr->cards[i].card, key, NULL, 0, NULL, 0, NULL);
        if (pm_key_structural(key) || strcmp(key, "DATE") == 0) continue;
        put_card(f, img->hdr->cards[i].card, &nc);
    }
    put_card(f, "END", &nc);
    pad_block(f, (long)nc * 80, ' ');

    /* Datos big-endian. */
    unsigned char out[8];
    int bpp = (bitpix < 0 ? -bitpix : bitpix) / 8;
    for (size_t i = 0; i < npix; i++) {
        float v = img->data[i];
        if (bitpix == -32) {
            uint32_t t;
            memcpy(&t, &v, 4);
            out[0] = (unsigned char)(t >> 24); out[1] = (unsigned char)(t >> 16);
            out[2] = (unsigned char)(t >> 8);  out[3] = (unsigned char)t;
        } else if (bitpix == 16) {
            double d = isfinite(v) ? floor(v - 32768.0 + 0.5) : -32768.0;
            if (d < -32768) d = -32768;
            if (d > 32767) d = 32767;
            int16_t s = (int16_t)d;
            out[0] = (unsigned char)((uint16_t)s >> 8); out[1] = (unsigned char)s;
        } else {
            double d = isfinite(v) ? floor(v + 0.5) : 0.0;
            if (d < -2147483648.0) d = -2147483648.0;
            if (d > 2147483647.0) d = 2147483647.0;
            uint32_t t = (uint32_t)(int32_t)d;
            out[0] = (unsigned char)(t >> 24); out[1] = (unsigned char)(t >> 16);
            out[2] = (unsigned char)(t >> 8);  out[3] = (unsigned char)t;
        }
        fwrite(out, 1, (size_t)bpp, f);
    }
    long datalen = (long)((npix * (size_t)bpp) % BLOCK);
    pad_block(f, datalen, '\0');

    int bad = ferror(f);
    if (fflush(f) != 0) bad = 1;
    if (fsync(fileno(f)) != 0 && errno != EINVAL) bad = 1;
    if (fclose(f) != 0) bad = 1;
    if (bad || rename(tmp, path) != 0) {
        msgf(msg, msglen, _("error al escribir: %s"), strerror(errno));
        unlink(tmp);
        free(tmp);
        return PM_ERR_IO;
    }
    free(tmp);
    return PM_OK;
}

static int copy_bytes(FILE *in, FILE *out, uint64_t n)
{
    char buf[65536];
    while (n > 0) {
        size_t k = n > sizeof buf ? sizeof buf : (size_t)n;
        if (fread(buf, 1, k, in) != k || fwrite(buf, 1, k, out) != k) return -1;
        n -= k;
    }
    return 0;
}

int pm_fits_update_header(const char *path, const char *const *drop, const PmHeader *add, char *msg, size_t msglen)
{
    if (msg && msglen) msg[0] = '\0';
    uint64_t fsize;
    FILE *f = open_sized(path, &fsize, msg, msglen);
    if (!f) return PM_ERR_IO;
    /* the image HDU: where its header starts and where its data start */
    Hdu u;
    uint64_t hstart = 0;
    int found = 0;
    for (int i = 0; i < MAX_HDUS; i++) {
        hstart = (uint64_t)ftello(f);
        int r = read_hdu_header(f, fsize, &u, 0, msg, msglen);
        if (r <= 0) break;
        if (is_image_hdu(&u)) { found = 1; break; }
        uint64_t next = u.data_offset + padded(u.data_bytes);
        if (next >= fsize || fseeko(f, (off_t)next, SEEK_SET) != 0) break;
    }
    if (!found) { fclose(f); if (msg && !msg[0]) msgf(msg, msglen, _("el archivo no tiene una imagen de 2 ejes%s"), ""); return PM_ERR_NOIMG; }
    uint64_t hlen = u.data_offset - hstart;
    char *old = malloc(hlen ? hlen : 1);
    if (!old || fseeko(f, (off_t)hstart, SEEK_SET) != 0 || fread(old, 1, hlen, f) != hlen) {
        free(old); fclose(f); msgf(msg, msglen, _("no se pudo leer: %s"), strerror(errno)); return PM_ERR_IO;
    }
    size_t tlen = strlen(path) + 16;
    char *tmp = malloc(tlen);
    if (!tmp) { free(old); fclose(f); return PM_ERR_MEM; }
    snprintf(tmp, tlen, "%s.tmp%ld", path, (long)getpid());
    FILE *o = fopen(tmp, "wb");
    if (!o) { msgf(msg, msglen, _("no se pudo escribir: %s"), strerror(errno)); free(tmp); free(old); fclose(f); return PM_ERR_IO; }
    struct stat st;
    if (stat(path, &st) == 0) fchmod(fileno(o), st.st_mode & 07777);   /* the same permissions */
    int bad = 0;
    /* what comes before the HDU, as it was */
    if (fseeko(f, 0, SEEK_SET) != 0 || copy_bytes(f, o, hstart)) bad = 1;
    /* the cards: the old ones but those dropped and END, then the new ones, END and blanks */
    long ncards = 0;
    for (uint64_t k = 0; !bad && k + 80 <= hlen; k += 80) {
        const char *c = old + k;
        char key[9];
        memcpy(key, c, 8); key[8] = '\0';
        for (int j = 7; j >= 0 && key[j] == ' '; j--) key[j] = '\0';
        if (!strcmp(key, "END")) break;
        int skip = 0;
        if (c[8] == '=')
            for (int j = 0; drop && drop[j]; j++) {
                size_t l = strlen(drop[j]);
                if (l && drop[j][l - 1] == '*' ? !strncmp(key, drop[j], l - 1) : !strcmp(key, drop[j])) { skip = 1; break; }
            }
        if (skip) continue;
        if (fwrite(c, 1, 80, o) != 80) bad = 1;
        ncards++;
    }
    for (int k = 0; !bad && add && k < add->n; k++) {
        char c[81];
        snprintf(c, sizeof c, "%-80s", add->cards[k].card);
        if (fwrite(c, 1, 80, o) != 80) bad = 1;
        ncards++;
    }
    if (!bad) {
        char c[81];
        snprintf(c, sizeof c, "%-80s", "END");
        if (fwrite(c, 1, 80, o) != 80) bad = 1;
        ncards++;
        for (; !bad && ncards % 36; ncards++) if (fwrite("                                                                                ", 1, 80, o) != 80) bad = 1;
    }
    /* the data and whatever follows, byte for byte */
    if (!bad && (fseeko(f, (off_t)u.data_offset, SEEK_SET) != 0 || copy_bytes(f, o, fsize - u.data_offset))) bad = 1;
    fclose(f);
    free(old);
    if (fflush(o) != 0 || fsync(fileno(o)) != 0) bad = 1;
    if (fclose(o) != 0) bad = 1;
    if (bad || rename(tmp, path) != 0) {
        msgf(msg, msglen, _("no se pudo escribir: %s"), strerror(errno));
        unlink(tmp);
        free(tmp);
        return PM_ERR_IO;
    }
    free(tmp);
    return PM_OK;
}
