/* Photometria (copiado de Planetographia) — videos y secuencias de cuadros, leídos de a un cuadro.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#define _GNU_SOURCE
#include "video.h"
#include "fits.h"
#include "load.h"
#include "bmp.h"
#include "gettext.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

struct PgVideo {
    PgSourceKind kind;
    char   *path;
    FILE   *f;
    int     w, h;
    int     bits;            /* bits por muestra declarados */
    int     bytes;           /* 1 o 2 por muestra en el archivo */
    double  maxval;
    PgCfa   native;          /* lo que dice el archivo */
    PgCfa   cfa;             /* lo que se usa (el usuario puede cambiar MONO ↔ Bayer) */
    int     debayer;
    int     nframes;
    double  fps;
    double  start_jd;
    char    observer[41], instrument[41], telescope[41];
    /* SER */
    int     ser_bgr;         /* ColorID 101: BGR en vez de RGB */
    int     big_endian;      /* −1 todavía sin decidir (se mira el primer cuadro de 16 bits) */
    double *jd;              /* tiempo de cada cuadro (o NULL) */
    /* AVI */
    long long *offset;       /* comienzo de los datos de cada cuadro */
    int     avi_bpp;         /* 8, 16, 24 o 32 */
    int     avi_bottom_up;
    int     avi_stride;
    unsigned char pal[256][3];
    int     avi_pal_gray;
    /* SER y AVI: el cuadro crudo */
    unsigned char *buf;
    size_t  frame_bytes;
    long long data_start;    /* SER: después de la cabecera */
    /* secuencia */
    char  **files;
    float  *raw;             /* un plano para el debayer */
};

static PgImageLoader extra_loader;
void pg_video_set_loader(PgImageLoader fn) { extra_loader = fn; }

static void seterr(char *msg, size_t n, const char *fmt, const char *a)
{
    if (msg && n) snprintf(msg, n, fmt, a ? a : "");
}

/* ------------------------------------------------------------------ mosaicos */

const char *pg_cfa_name(PgCfa c)
{
    static const char *N[] = { "mono", "RGGB", "GRBG", "GBRG", "BGGR", "RGB" };
    return (unsigned)c <= PG_CFA_RGB ? N[c] : "?";
}

int pg_cfa_parse(const char *s)
{
    for (int c = 0; c <= PG_CFA_RGB; c++)
        if (!strcasecmp(s, pg_cfa_name((PgCfa)c))) return c;
    return -1;
}

/* Color (0 R, 1 G, 2 B) del píxel (x, y) en el mosaico. */
static inline int cfa_color(PgCfa cfa, int x, int y)
{
    static const char *P[] = { NULL, "RGGB", "GRBG", "GBRG", "BGGR" };
    char ch = P[cfa][(y & 1) * 2 + (x & 1)];
    return ch == 'R' ? 0 : ch == 'G' ? 1 : 2;
}

/* Bilineal: cada color que falta es el promedio de los vecinos de ese color en el 3×3 (dos o
 * cuatro, según el lugar del mosaico), que es exactamente la interpolación bilineal. */
void pg_debayer_bilinear(const float *raw, int w, int h, PgCfa cfa, float *out)
{
    size_t np = (size_t)w * h;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int own = cfa_color(cfa, x, y);
            double s[3] = { 0, 0, 0 };
            int n[3] = { 0, 0, 0 };
            for (int dy = -1; dy <= 1; dy++) {
                int yy = y + dy;
                if (yy < 0 || yy >= h) continue;
                for (int dx = -1; dx <= 1; dx++) {
                    int xx = x + dx;
                    if (xx < 0 || xx >= w) continue;
                    int c = cfa_color(cfa, xx, yy);
                    s[c] += raw[(size_t)yy * w + xx];
                    n[c]++;
                }
            }
            size_t i = (size_t)y * w + x;
            for (int c = 0; c < 3; c++)
                out[c * np + i] = c == own ? raw[i] : n[c] ? (float)(s[c] / n[c]) : 0.0f;
        }
}

/* ------------------------------------------------------------------ utilidades */

static uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const unsigned char *p) { return (uint16_t)(p[0] | p[1] << 8); }
static int64_t le64(const unsigned char *p)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = v << 8 | p[i];
    return (int64_t)v;
}

/* Ticks de .NET (100 ns desde el 1 de enero del año 1) → día juliano. */
static double ticks_jd(int64_t t)
{
    if (t <= 0) return NAN;
    return (double)t / 864e9 + 1721425.5;
}

static int64_t jd_ticks(double jd)
{
    if (!(jd == jd)) return 0;
    return (int64_t)llround((jd - 1721425.5) * 864e9);
}

static void trim_copy(char *dst, const unsigned char *src, int n)
{
    memcpy(dst, src, (size_t)n);
    dst[n] = 0;
    for (int i = 0; i < n; i++)
        if ((unsigned char)dst[i] < 32 && dst[i]) dst[i] = ' ';
    for (int i = n - 1; i >= 0 && (dst[i] == ' ' || !dst[i]); i--) dst[i] = 0;
}

/* ------------------------------------------------------------------ SER */

static PgVideo *open_ser(FILE *f, const char *path, char *msg, size_t msglen)
{
    unsigned char hd[178];
    if (fread(hd, 1, 178, f) != 178 || memcmp(hd, "LUCAM-RECORDER", 14)) {
        seterr(msg, msglen, _("no es un SER (falta «LUCAM-RECORDER»)"), NULL);
        return NULL;
    }
    int color = (int)le32(hd + 18), little = (int)le32(hd + 22);
    int w = (int)le32(hd + 26), h = (int)le32(hd + 30), depth = (int)le32(hd + 34), n = (int)le32(hd + 38);
    (void)little;
    if (w <= 0 || h <= 0 || w > PM_MAX_DIM || h > PM_MAX_DIM || depth < 1 || depth > 16 || n < 0) {
        seterr(msg, msglen, _("cabecera del SER inservible"), NULL);
        return NULL;
    }
    PgVideo *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->kind = PG_SRC_SER;
    v->w = w;
    v->h = h;
    v->bits = depth;
    v->bytes = depth > 8 ? 2 : 1;
    v->maxval = (double)((1 << depth) - 1);
    switch (color) {
    case 0: v->native = PG_CFA_MONO; break;
    case 8: v->native = PG_CFA_RGGB; break;
    case 9: v->native = PG_CFA_GRBG; break;
    case 10: v->native = PG_CFA_GBRG; break;
    case 11: v->native = PG_CFA_BGGR; break;
    case 100: v->native = PG_CFA_RGB; break;
    case 101: v->native = PG_CFA_RGB; v->ser_bgr = 1; break;
    default:
        /* CYYM y otros mosaicos raros: se leen como mono; el usuario puede elegir otro. */
        v->native = PG_CFA_MONO;
        break;
    }
    v->cfa = v->native;
    v->debayer = 1;
    /* El campo LittleEndian lo escriben al revés muchos programas de captura: se decide mirando
     * los datos (ver decide_endian). */
    v->big_endian = v->bytes == 2 ? -1 : 0;
    trim_copy(v->observer, hd + 42, 40);
    trim_copy(v->instrument, hd + 82, 40);
    trim_copy(v->telescope, hd + 122, 40);
    v->start_jd = ticks_jd(le64(hd + 170));
    if (!(v->start_jd == v->start_jd)) v->start_jd = ticks_jd(le64(hd + 162));
    int planes = v->native == PG_CFA_RGB ? 3 : 1;
    v->frame_bytes = (size_t)w * h * planes * v->bytes;
    v->data_start = 178;
    /* Cuántos cuadros hay de verdad (un SER cortado a medio grabar dice más de los que tiene). */
    if (fseeko(f, 0, SEEK_END) == 0) {
        long long size = ftello(f);
        long long have = (size - 178) / (long long)v->frame_bytes;
        if (have < n) n = (int)have;
        /* Tiempos de cada cuadro, al final del archivo. */
        long long tstart = 178 + (long long)n * (long long)v->frame_bytes;
        if (n > 0 && size >= tstart + 8LL * n) {
            v->jd = malloc(sizeof(double) * (size_t)n);
            unsigned char *tb = malloc(8 * (size_t)n);
            if (v->jd && tb && fseeko(f, tstart, SEEK_SET) == 0 && fread(tb, 8, (size_t)n, f) == (size_t)n) {
                int good = 0;
                for (int i = 0; i < n; i++) {
                    v->jd[i] = ticks_jd(le64(tb + 8 * i));
                    if (v->jd[i] == v->jd[i]) good++;
                }
                if (!good) { free(v->jd); v->jd = NULL; }
            } else { free(v->jd); v->jd = NULL; }
            free(tb);
            if (v->jd && n > 1 && v->jd[n - 1] > v->jd[0])
                v->fps = (n - 1) / ((v->jd[n - 1] - v->jd[0]) * 86400.0);
            if (v->jd && !(v->start_jd == v->start_jd)) v->start_jd = v->jd[0];
        }
    }
    v->nframes = n;
    v->f = f;
    v->path = strdup(path);
    v->buf = malloc(v->frame_bytes);
    v->raw = malloc(sizeof(float) * (size_t)w * h);
    if (!v->buf || !v->raw || !v->path) { pg_video_close(v); seterr(msg, msglen, _("sin memoria"), NULL); return NULL; }
    if (n == 0) seterr(msg, msglen, _("el SER no tiene cuadros"), NULL);
    return v;
}

/* Rugosidad de un cuadro de 16 bits leído en un orden de bytes: suma de saltos entre vecinos.
 * Con el orden equivocado, el byte bajo pasa a ser el alto y la imagen se vuelve ruido. */
static double roughness(const unsigned char *b, size_t nsamp, int big)
{
    double s = 0;
    unsigned prev = 0;
    size_t step = nsamp > 200000 ? nsamp / 200000 : 1;
    for (size_t i = 0; i + 1 < nsamp; i += step) {
        unsigned a = big ? (unsigned)(b[2 * i] << 8 | b[2 * i + 1]) : (unsigned)(b[2 * i] | b[2 * i + 1] << 8);
        unsigned c = big ? (unsigned)(b[2 * i + 2] << 8 | b[2 * i + 3]) : (unsigned)(b[2 * i + 2] | b[2 * i + 3] << 8);
        s += fabs((double)a - (double)c);
        (void)prev;
    }
    return s;
}

static void decide_endian(PgVideo *v)
{
    if (v->big_endian >= 0) return;
    size_t ns = v->frame_bytes / 2;
    double le = roughness(v->buf, ns, 0), be = roughness(v->buf, ns, 1);
    v->big_endian = be < le * 0.8 ? 1 : 0;
}

static int read_ser(PgVideo *v, int i, float *planes_out, char *msg, size_t msglen)
{
    long long off = v->data_start + (long long)i * (long long)v->frame_bytes;
    if (fseeko(v->f, off, SEEK_SET) || fread(v->buf, 1, v->frame_bytes, v->f) != v->frame_bytes) {
        seterr(msg, msglen, _("no se pudo leer el cuadro"), NULL);
        return PM_ERR_IO;
    }
    if (v->bytes == 2) decide_endian(v);
    size_t np = (size_t)v->w * v->h;
    int planes = v->native == PG_CFA_RGB ? 3 : 1;
    const unsigned char *b = v->buf;
    for (size_t k = 0; k < np; k++)
        for (int c = 0; c < planes; c++) {
            size_t s = k * planes + c;
            float val = v->bytes == 1 ? b[s]
                      : v->big_endian ? (float)(b[2 * s] << 8 | b[2 * s + 1]) : (float)(b[2 * s] | b[2 * s + 1] << 8);
            int dc = planes == 3 && v->ser_bgr ? 2 - c : c;
            planes_out[dc * np + k] = val;
        }
    return 0;
}

/* ------------------------------------------------------------------ AVI */

typedef struct {
    long long *off;
    int n, cap;
    size_t need;
} OffList;

static int offlist_add(OffList *l, long long o)
{
    if (l->n == l->cap) {
        int nc = l->cap ? l->cap * 2 : 1024;
        long long *p = realloc(l->off, sizeof(long long) * (size_t)nc);
        if (!p) return -1;
        l->off = p;
        l->cap = nc;
    }
    l->off[l->n++] = o;
    return 0;
}

/* Recorre los trozos entre start y end: entra en RIFF y LIST, anota los cuadros del flujo 00. */
static int avi_scan(FILE *f, long long start, long long end, PgVideo *v, OffList *l, int depth)
{
    long long p = start;
    unsigned char ck[12];
    while (p + 8 <= end) {
        if (fseeko(f, p, SEEK_SET) || fread(ck, 1, 8, f) != 8) break;
        uint32_t size = le32(ck + 4);
        long long body = p + 8, next = body + size + (size & 1);
        if (!memcmp(ck, "RIFF", 4) || !memcmp(ck, "LIST", 4)) {
            if (fread(ck + 8, 1, 4, f) != 4) break;
            if (depth < 6) avi_scan(f, body + 4, next > end ? end : next, v, l, depth + 1);
        } else if (!memcmp(ck, "avih", 4) && size >= 40) {
            unsigned char a[40];
            if (fread(a, 1, 40, f) == 40) {
                uint32_t us = le32(a);
                if (us) v->fps = 1e6 / us;
            }
        } else if (!memcmp(ck, "strf", 4) && size >= 40 && !v->avi_bpp) {
            unsigned char b[40 + 1024];
            size_t rd = size < sizeof b ? size : sizeof b;
            if (fread(b, 1, rd, f) == rd) {
                int bw = (int)le32(b + 4), bh = (int)le32(b + 8);
                int bpp = le16(b + 14);
                uint32_t comp = le32(b + 16), clr = le32(b + 32);
                v->w = bw;
                v->avi_bottom_up = bh > 0;
                v->h = bh < 0 ? -bh : bh;
                v->avi_bpp = bpp;
                int ok = comp == 0 || !memcmp(b + 16, "Y800", 4) || !memcmp(b + 16, "Y8  ", 4) || !memcmp(b + 16, "GREY", 4)
                      || !memcmp(b + 16, "Y16 ", 4) || !memcmp(b + 16, "DIB ", 4) || !memcmp(b + 16, "RAW ", 4);
                if (!ok) v->avi_bpp = -1;   /* comprimido */
                if (comp != 0) v->avi_bottom_up = 0;    /* los FourCC de gris van de arriba abajo */
                v->avi_pal_gray = 1;
                if (bpp == 8) {
                    int nc = clr ? (int)clr : 256;
                    size_t have = (rd - 40) / 4;
                    for (int k = 0; k < 256; k++) v->pal[k][0] = v->pal[k][1] = v->pal[k][2] = (unsigned char)k;
                    for (int k = 0; k < nc && (size_t)k < have && k < 256; k++) {
                        v->pal[k][2] = b[40 + 4 * k];
                        v->pal[k][1] = b[40 + 4 * k + 1];
                        v->pal[k][0] = b[40 + 4 * k + 2];
                        if (v->pal[k][0] != v->pal[k][1] || v->pal[k][1] != v->pal[k][2]) v->avi_pal_gray = 0;
                    }
                }
            }
        } else if (isdigit(ck[0]) && isdigit(ck[1]) && ck[0] == '0' && ck[1] == '0' && (ck[3] == 'b' || ck[3] == 'c')
                   && (ck[2] == 'd') && size > 0) {
            if (!l->need || size >= l->need) {
                if (offlist_add(l, body)) return -1;
            }
        }
        if (next <= p) break;
        p = next;
    }
    return 0;
}

static PgVideo *open_avi(FILE *f, const char *path, char *msg, size_t msglen)
{
    PgVideo *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->kind = PG_SRC_AVI;
    fseeko(f, 0, SEEK_END);
    long long size = ftello(f);
    /* Primera pasada: solo las cabeceras (hasta el primer «movi» alcanza, pero recorrer todo es barato). */
    OffList l = { 0 };
    l.need = (size_t)-1;   /* en la primera pasada no se anotan cuadros */
    avi_scan(f, 0, size, v, &l, 0);
    if (v->avi_bpp == -1) {
        seterr(msg, msglen, _("el AVI está comprimido: se leen solo AVI sin comprimir (para los comprimidos hace falta ffmpeg)"), NULL);
        free(v);
        return NULL;
    }
    if (v->w <= 0 || v->h <= 0 || v->w > PM_MAX_DIM || v->h > PM_MAX_DIM ||
        (v->avi_bpp != 8 && v->avi_bpp != 16 && v->avi_bpp != 24 && v->avi_bpp != 32)) {
        seterr(msg, msglen, _("AVI no soportado (se leen 8 bits gris, 16 bits gris y 24 o 32 bits color sin comprimir)"), NULL);
        free(v);
        return NULL;
    }
    v->avi_stride = ((v->w * v->avi_bpp + 31) / 32) * 4;
    if (v->avi_bpp == 16) v->avi_stride = v->w * 2;   /* Y16: sin relleno */
    v->frame_bytes = (size_t)v->avi_stride * v->h;
    l.n = 0;
    l.need = v->frame_bytes;
    avi_scan(f, 0, size, v, &l, 0);
    v->offset = l.off;
    v->nframes = l.n;
    v->bits = v->avi_bpp == 16 ? 16 : 8;
    v->bytes = v->avi_bpp == 16 ? 2 : 1;
    v->maxval = v->avi_bpp == 16 ? 65535 : 255;
    v->native = (v->avi_bpp == 8 && v->avi_pal_gray) || v->avi_bpp == 16 ? PG_CFA_MONO : PG_CFA_RGB;
    v->cfa = v->native;
    v->debayer = 1;
    v->start_jd = NAN;
    v->f = f;
    v->path = strdup(path);
    v->buf = malloc(v->frame_bytes);
    v->raw = malloc(sizeof(float) * (size_t)v->w * v->h);
    if (!v->buf || !v->raw || !v->path) { pg_video_close(v); seterr(msg, msglen, _("sin memoria"), NULL); return NULL; }
    if (!v->nframes) seterr(msg, msglen, _("no se encontraron cuadros en el AVI"), NULL);
    return v;
}

static int read_avi(PgVideo *v, int i, float *out, char *msg, size_t msglen)
{
    if (fseeko(v->f, v->offset[i], SEEK_SET) || fread(v->buf, 1, v->frame_bytes, v->f) != v->frame_bytes) {
        seterr(msg, msglen, _("no se pudo leer el cuadro"), NULL);
        return PM_ERR_IO;
    }
    int w = v->w, h = v->h;
    size_t np = (size_t)w * h;
    for (int y = 0; y < h; y++) {
        const unsigned char *row = v->buf + (size_t)(v->avi_bottom_up ? h - 1 - y : y) * v->avi_stride;
        for (int x = 0; x < w; x++) {
            size_t k = (size_t)y * w + x;
            switch (v->avi_bpp) {
            case 8:
                if (v->native == PG_CFA_MONO) out[k] = row[x];
                else for (int c = 0; c < 3; c++) out[c * np + k] = v->pal[row[x]][c];
                break;
            case 16: out[k] = (float)le16(row + 2 * x); break;
            case 24: out[k] = row[3 * x + 2]; out[np + k] = row[3 * x + 1]; out[2 * np + k] = row[3 * x]; break;
            default: out[k] = row[4 * x + 2]; out[np + k] = row[4 * x + 1]; out[2 * np + k] = row[4 * x]; break;
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ secuencias */

static int load_any(const char *p, PmImage **img, char *msg, size_t msglen)
{
    if (pm_fits_probe(p) || pm_bmp_probe(p)) return pm_load(p, img, msg, msglen);
    if (extra_loader) return extra_loader(p, img, msg, msglen);
    return pm_load(p, img, msg, msglen);
}

PgVideo *pg_video_open_list(char **paths, int n, char *msg, size_t msglen)
{
    if (n <= 0) { seterr(msg, msglen, _("no hay imágenes"), NULL); return NULL; }
    PmImage *img = NULL;
    if (load_any(paths[0], &img, msg, msglen) || !img) return NULL;
    PgVideo *v = calloc(1, sizeof *v);
    if (!v) { pm_image_free(img); return NULL; }
    v->kind = PG_SRC_SEQ;
    v->w = img->w;
    v->h = img->h;
    v->native = img->nchan >= 3 ? PG_CFA_RGB : PG_CFA_MONO;
    v->cfa = v->native;
    v->debayer = 1;
    v->nframes = n;
    v->start_jd = pm_header_jd_mid(img->hdr, 0);
    /* El rango: BMP y PNG de 8 bits, FITS según sus datos. */
    double mx = 0;
    size_t np = (size_t)img->w * img->h * img->nchan;
    for (size_t k = 0; k < np; k++)
        if (img->data[k] > mx) mx = img->data[k];
    v->bits = img->src_bitpix ? abs(img->src_bitpix) : 8;
    v->maxval = mx <= 1.0 ? 1.0 : mx <= 255 ? 255 : mx <= 4095 ? 4095 : 65535;
    if (img->src_bitpix == 8 || !img->src_bitpix) v->maxval = mx <= 255 ? 255 : v->maxval;
    pm_image_free(img);
    v->files = calloc((size_t)n, sizeof(char *));
    v->raw = malloc(sizeof(float) * (size_t)v->w * v->h);
    v->path = strdup(paths[0]);
    if (!v->files || !v->raw || !v->path) { pg_video_close(v); return NULL; }
    for (int i = 0; i < n; i++) v->files[i] = strdup(paths[i]);
    return v;
}

static int read_seq(PgVideo *v, int i, float *out, int planes, char *msg, size_t msglen)
{
    PmImage *img = NULL;
    int r = load_any(v->files[i], &img, msg, msglen);
    if (r || !img) return r ? r : PM_ERR_IO;
    if (img->w != v->w || img->h != v->h) {
        seterr(msg, msglen, _("%s tiene otro tamaño que la primera imagen"), v->files[i]);
        pm_image_free(img);
        return PM_ERR_FMT;
    }
    size_t np = (size_t)v->w * v->h;
    for (int c = 0; c < planes; c++)
        memcpy(out + c * np, pm_plane(img, c < img->nchan ? c : 0), sizeof(float) * np);
    pm_image_free(img);
    return 0;
}

/* Parte de un nombre: prefijo, número y extensión ("jup_0012.bmp" → "jup_", 12, ".bmp"). */
static int split_numbered(const char *name, char *pre, size_t npre, long *num, char *ext, size_t next)
{
    const char *dot = strrchr(name, '.');
    if (!dot) dot = name + strlen(name);
    const char *d = dot;
    while (d > name && isdigit((unsigned char)d[-1])) d--;
    if (d == dot) return 0;
    snprintf(pre, npre, "%.*s", (int)(d - name), name);
    *num = strtol(d, NULL, 10);
    snprintf(ext, next, "%s", dot);
    return 1;
}

typedef struct { long num; char *path; } NumPath;
static int cmp_num(const void *a, const void *b)
{
    const NumPath *p = a, *q = b;
    return p->num < q->num ? -1 : p->num > q->num;
}

static PgVideo *open_numbered(const char *path, char *msg, size_t msglen)
{
    char dir[1024], pre[512], ext[32], pre2[512], ext2[32];
    const char *slash = strrchr(path, '/');
    const char *name = slash ? slash + 1 : path;
    if (slash) snprintf(dir, sizeof dir, "%.*s", (int)(slash - path), path);
    else snprintf(dir, sizeof dir, ".");
    long num;
    NumPath *list = NULL;
    int n = 0, cap = 0;
    if (split_numbered(name, pre, sizeof pre, &num, ext, sizeof ext)) {
        DIR *d = opendir(dir);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            long k;
            if (!split_numbered(e->d_name, pre2, sizeof pre2, &k, ext2, sizeof ext2)) continue;
            if (strcmp(pre, pre2) || strcasecmp(ext, ext2)) continue;
            if (n == cap) {
                cap = cap ? cap * 2 : 256;
                NumPath *p = realloc(list, sizeof *list * (size_t)cap);
                if (!p) break;
                list = p;
            }
            list[n].num = k;
            size_t len = strlen(dir) + strlen(e->d_name) + 2;
            list[n].path = malloc(len);
            snprintf(list[n].path, len, "%s/%s", dir, e->d_name);
            n++;
        }
        if (d) closedir(d);
    }
    PgVideo *v;
    if (n > 1) {
        qsort(list, (size_t)n, sizeof *list, cmp_num);
        char **paths = malloc(sizeof(char *) * (size_t)n);
        for (int i = 0; i < n; i++) paths[i] = list[i].path;
        v = pg_video_open_list(paths, n, msg, msglen);
        free(paths);
    } else {
        char *p = (char *)path;
        v = pg_video_open_list(&p, 1, msg, msglen);
    }
    for (int i = 0; i < n; i++) free(list[i].path);
    free(list);
    return v;
}

static PgVideo *open_txt(FILE *f, const char *path, char *msg, size_t msglen)
{
    char line[2048], dir[1024];
    const char *slash = strrchr(path, '/');
    if (slash) snprintf(dir, sizeof dir, "%.*s", (int)(slash - path), path);
    else snprintf(dir, sizeof dir, ".");
    char **paths = NULL;
    int n = 0, cap = 0;
    while (fgets(line, sizeof line, f)) {
        char *s = line;
        while (isspace((unsigned char)*s)) s++;
        size_t L = strlen(s);
        while (L && isspace((unsigned char)s[L - 1])) s[--L] = 0;
        if (!L || *s == '#') continue;
        if (n == cap) { cap = cap ? cap * 2 : 256; paths = realloc(paths, sizeof(char *) * (size_t)cap); }
        size_t len = strlen(dir) + L + 2;
        paths[n] = malloc(len);
        if (*s == '/') snprintf(paths[n], len, "%s", s);
        else snprintf(paths[n], len, "%s/%s", dir, s);
        n++;
    }
    fclose(f);
    PgVideo *v = pg_video_open_list(paths, n, msg, msglen);
    for (int i = 0; i < n; i++) free(paths[i]);
    free(paths);
    return v;
}

/* ------------------------------------------------------------------ general */

PgVideo *pg_video_open(const char *path, char *msg, size_t msglen)
{
    if (msg && msglen) msg[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) { seterr(msg, msglen, _("no se pudo abrir %s"), path); return NULL; }
    unsigned char m[16] = { 0 };
    size_t got = fread(m, 1, 16, f);
    rewind(f);
    if (got >= 14 && !memcmp(m, "LUCAM-RECORDER", 14)) {
        PgVideo *v = open_ser(f, path, msg, msglen);
        if (!v) fclose(f);
        return v;
    }
    if (got >= 12 && !memcmp(m, "RIFF", 4) && !memcmp(m + 8, "AVI ", 4)) {
        PgVideo *v = open_avi(f, path, msg, msglen);
        if (!v) fclose(f);
        return v;
    }
    const char *dot = strrchr(path, '.');
    if (dot && (!strcasecmp(dot, ".txt") || !strcasecmp(dot, ".lst"))) return open_txt(f, path, msg, msglen);
    fclose(f);
    return open_numbered(path, msg, msglen);
}

void pg_video_close(PgVideo *v)
{
    if (!v) return;
    if (v->f) fclose(v->f);
    if (v->files)
        for (int i = 0; i < v->nframes; i++) free(v->files[i]);
    free(v->files);
    free(v->path);
    free(v->jd);
    free(v->offset);
    free(v->buf);
    free(v->raw);
    free(v);
}

PgSourceKind pg_video_kind(const PgVideo *v) { return v->kind; }
const char *pg_video_path(const PgVideo *v) { return v->path; }
int pg_video_frames(const PgVideo *v) { return v->nframes; }
int pg_video_width(const PgVideo *v) { return v->w; }
int pg_video_height(const PgVideo *v) { return v->h; }
int pg_video_bits(const PgVideo *v) { return v->bits; }
double pg_video_max(const PgVideo *v) { return v->maxval; }
PgCfa pg_video_cfa(const PgVideo *v) { return v->cfa; }
int pg_video_debayer(const PgVideo *v) { return v->debayer; }
double pg_video_fps(const PgVideo *v) { return v->fps; }
double pg_video_start_jd(const PgVideo *v) { return v->start_jd; }
const char *pg_video_observer(const PgVideo *v) { return v->observer; }
const char *pg_video_instrument(const PgVideo *v) { return v->instrument; }
const char *pg_video_telescope(const PgVideo *v) { return v->telescope; }
void pg_video_set_debayer(PgVideo *v, int on) { v->debayer = on ? 1 : 0; }

void pg_video_set_cfa(PgVideo *v, PgCfa cfa)
{
    if (v->native == PG_CFA_RGB) return;          /* un video en color ya no tiene mosaico */
    if (cfa == PG_CFA_RGB) return;
    v->cfa = cfa;
}

int pg_video_channels(const PgVideo *v)
{
    if (v->native == PG_CFA_RGB) return 3;
    return v->cfa != PG_CFA_MONO && v->debayer ? 3 : 1;
}

double pg_video_frame_jd(const PgVideo *v, int i)
{
    if (v->jd && i >= 0 && i < v->nframes) return v->jd[i];
    if (v->start_jd == v->start_jd && v->fps > 0) return v->start_jd + i / v->fps / 86400.0;
    return NAN;
}

void pg_video_describe(const PgVideo *v, char *out, size_t n)
{
    static const char *K[] = { "SER", "AVI", N_("secuencia") };
    snprintf(out, n, _("%s %d×%d %s %d bits, %d cuadros"), _(K[v->kind]), v->w, v->h, pg_cfa_name(v->cfa), v->bits,
             v->nframes);
}

int pg_video_read(PgVideo *v, int i, float *out, char *msg, size_t msglen)
{
    if (i < 0 || i >= v->nframes) { seterr(msg, msglen, _("cuadro fuera del video"), NULL); return PM_ERR_IO; }
    int bayer = v->native != PG_CFA_RGB && v->cfa != PG_CFA_MONO && v->debayer;
    float *dst = bayer ? v->raw : out;
    int r;
    if (v->kind == PG_SRC_SER) r = read_ser(v, i, dst, msg, msglen);
    else if (v->kind == PG_SRC_AVI) r = read_avi(v, i, dst, msg, msglen);
    else r = read_seq(v, i, dst, v->native == PG_CFA_RGB ? 3 : 1, msg, msglen);
    if (r) return r;
    if (bayer) pg_debayer_bilinear(v->raw, v->w, v->h, v->cfa, out);
    return 0;
}

PmImage *pg_video_read_image(PgVideo *v, int i, char *msg, size_t msglen)
{
    PmImage *img = pm_image_new(v->w, v->h, pg_video_channels(v));
    if (!img) { seterr(msg, msglen, _("sin memoria"), NULL); return NULL; }
    if (pg_video_read(v, i, img->data, msg, msglen)) { pm_image_free(img); return NULL; }
    return img;
}

/* ------------------------------------------------------------------ escritura de SER */

struct PgSerWriter {
    FILE *f;
    int w, h, planes, bytes, n, cap;
    double maxv;
    int64_t *ticks;
    unsigned char *buf;
};

static void put32(unsigned char *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (unsigned char)(v >> 8 * i); }
static void put64(unsigned char *p, int64_t v) { for (int i = 0; i < 8; i++) p[i] = (unsigned char)((uint64_t)v >> 8 * i); }

PgSerWriter *pg_ser_create(const char *path, int w, int h, PgCfa cfa, int bits, const char *observer,
                           const char *instrument, const char *telescope, char *msg, size_t msglen)
{
    FILE *f = fopen(path, "wb");
    if (!f) { seterr(msg, msglen, _("no se pudo crear %s"), path); return NULL; }
    PgSerWriter *s = calloc(1, sizeof *s);
    s->f = f;
    s->w = w;
    s->h = h;
    s->planes = cfa == PG_CFA_RGB ? 3 : 1;
    s->bytes = bits > 8 ? 2 : 1;
    s->maxv = (double)((1 << bits) - 1);
    s->buf = malloc((size_t)w * h * s->planes * s->bytes);
    unsigned char hd[178];
    memset(hd, 0, sizeof hd);
    memcpy(hd, "LUCAM-RECORDER", 14);
    static const int ID[] = { 0, 8, 9, 10, 11, 100 };
    put32(hd + 18, (uint32_t)ID[cfa]);
    put32(hd + 22, 0);   /* lo que escriben casi todos los programas de captura, con datos little-endian */
    put32(hd + 26, (uint32_t)w);
    put32(hd + 30, (uint32_t)h);
    put32(hd + 34, (uint32_t)bits);
    snprintf((char *)hd + 42, 40, "%s", observer ? observer : "");
    snprintf((char *)hd + 82, 40, "%s", instrument ? instrument : "");
    snprintf((char *)hd + 122, 40, "%s", telescope ? telescope : "");
    if (fwrite(hd, 1, 178, f) != 178 || !s->buf) { fclose(f); free(s->buf); free(s); return NULL; }
    return s;
}

int pg_ser_add(PgSerWriter *s, const float *frame, double jd)
{
    size_t np = (size_t)s->w * s->h;
    for (size_t k = 0; k < np; k++)
        for (int c = 0; c < s->planes; c++) {
            double v = floor(frame[c * np + k] + 0.5);
            if (v < 0) v = 0;
            if (v > s->maxv) v = s->maxv;
            size_t i = k * s->planes + c;
            if (s->bytes == 1) s->buf[i] = (unsigned char)v;
            else { s->buf[2 * i] = (unsigned char)((unsigned)v & 255); s->buf[2 * i + 1] = (unsigned char)((unsigned)v >> 8); }
        }
    size_t nb = np * s->planes * s->bytes;
    if (fwrite(s->buf, 1, nb, s->f) != nb) return -1;
    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 256;
        s->ticks = realloc(s->ticks, sizeof(int64_t) * (size_t)s->cap);
    }
    s->ticks[s->n++] = jd_ticks(jd);
    return 0;
}

int pg_ser_finish(PgSerWriter *s)
{
    int r = 0;
    unsigned char b[8];
    for (int i = 0; i < s->n; i++) {
        put64(b, s->ticks[i]);
        if (fwrite(b, 1, 8, s->f) != 8) r = -1;
    }
    unsigned char c[4];
    put32(c, (uint32_t)s->n);
    if (fseeko(s->f, 38, SEEK_SET) || fwrite(c, 1, 4, s->f) != 4) r = -1;
    if (s->n) {
        put64(b, s->ticks[0]);
        fseeko(s->f, 162, SEEK_SET);
        fwrite(b, 1, 8, s->f);
        fwrite(b, 1, 8, s->f);
    }
    if (fclose(s->f)) r = -1;
    free(s->ticks);
    free(s->buf);
    free(s);
    return r;
}
