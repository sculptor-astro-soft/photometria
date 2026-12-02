/* Photometria — tarjetas de cabecera FITS.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "header.h"
#include "gettext.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n);
    if (!q) { fprintf(stderr, _("photometria: sin memoria\n")); abort(); }
    return q;
}

PmHeader *pm_header_new(void)
{
    PmHeader *h = calloc(1, sizeof *h);
    if (!h) abort();
    return h;
}

void pm_header_free(PmHeader *h)
{
    if (!h) return;
    free(h->cards);
    free(h);
}

PmHeader *pm_header_copy(const PmHeader *h)
{
    PmHeader *c = pm_header_new();
    if (!h || h->n == 0) return c;
    c->cards = xrealloc(NULL, sizeof(PmCard) * (size_t)h->n);
    memcpy(c->cards, h->cards, sizeof(PmCard) * (size_t)h->n);
    c->n = c->cap = h->n;
    return c;
}

/* Copia y rellena con espacios a 80 columnas. Las tarjetas FITS son ASCII
 * 32-126: las letras acentuadas en UTF-8 se pasan a su forma sin tilde
 * (á → a, ñ → n) y cualquier otro carácter queda como '?'. */
static void card_normalize(char out[PM_CARD_LEN + 1], const char *in)
{
    /* U+00C0 … U+00FF */
    static const char latin1[] =
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPs"
        "aaaaaaaceeeeiiiidnooooo/ouuuuypy";
    size_t o = 0;
    const unsigned char *p = (const unsigned char *)in;
    while (*p && o < PM_CARD_LEN) {
        unsigned char ch = *p;
        if (ch < 0x80) {
            out[o++] = (ch >= 32 && ch <= 126) ? (char)ch : ' ';
            p++;
        } else if (ch == 0xC3 && p[1] >= 0x80 && p[1] <= 0xBF) {
            out[o++] = latin1[p[1] - 0x80];
            p += 2;
        } else if (ch == 0xC2 && p[1] == 0xB0) {          /* ° */
            out[o++] = 'o';
            p += 2;
        } else {
            /* Otro carácter multibyte: se saltea entero. */
            int n = ch >= 0xF0 ? 4 : ch >= 0xE0 ? 3 : ch >= 0xC0 ? 2 : 1;
            for (int k = 0; k < n && *p; k++) p++;
            out[o++] = '?';
        }
    }
    for (; o < PM_CARD_LEN; o++) out[o] = ' ';
    out[PM_CARD_LEN] = '\0';
}

static void rtrim(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
}

int pm_card_parse(const char *card, char key[9], char *value, size_t vlen,
                  char *comment, size_t clen, int *is_string)
{
    char c[PM_CARD_LEN + 1];
    card_normalize(c, card);
    if (is_string) *is_string = 0;
    if (value && vlen) value[0] = '\0';
    if (comment && clen) comment[0] = '\0';

    memcpy(key, c, 8);
    key[8] = '\0';
    rtrim(key);

    if (!(c[8] == '=' && c[9] == ' ')) {
        /* COMMENT, HISTORY, tarjeta en blanco o sin valor: el texto va de
         * la columna 9 en adelante. */
        if (comment && clen) {
            snprintf(comment, clen, "%s", c + 8);
            rtrim(comment);
        }
        return 0;
    }

    const char *p = c + 10;
    while (*p == ' ') p++;
    if (*p == '\'') {
        /* Cadena: '' dentro es una comilla. Se respetan los espacios al
         * comienzo y se recortan los del final. */
        size_t o = 0;
        p++;
        while (*p) {
            if (*p == '\'') {
                if (p[1] == '\'') { if (value && o + 1 < vlen) value[o++] = '\''; p += 2; continue; }
                p++;
                break;
            }
            if (value && o + 1 < vlen) value[o++] = *p;
            p++;
        }
        if (value && vlen) { value[o] = '\0'; rtrim(value); }
        if (is_string) *is_string = 1;
    } else {
        const char *q = p;
        while (*q && *q != '/') q++;
        if (value && vlen) {
            size_t n = (size_t)(q - p);
            if (n >= vlen) n = vlen - 1;
            memcpy(value, p, n);
            value[n] = '\0';
            rtrim(value);
        }
        p = q;
    }
    while (*p && *p != '/') p++;
    if (*p == '/') {
        p++;
        if (*p == ' ') p++;
        if (comment && clen) {
            snprintf(comment, clen, "%s", p);
            rtrim(comment);
        }
    }
    return 1;
}

void pm_card_make(char out[PM_CARD_LEN + 1], const char *key, const char *value,
                  int is_string, const char *comment)
{
    char buf[PM_CARD_LEN * 3];
    char k[9];
    int i;

    for (i = 0; i < 8 && key && key[i]; i++) k[i] = (char)toupper((unsigned char)key[i]);
    for (; i < 8; i++) k[i] = ' ';
    k[8] = '\0';

    if (!value) {
        snprintf(buf, sizeof buf, "%s%s", k, comment ? comment : "");
        card_normalize(out, buf);
        return;
    }

    char v[PM_CARD_LEN * 2];
    if (is_string) {
        /* Las cadenas empiezan en la columna 11 y tienen al menos 8
         * caracteres entre comillas (convención del estándar). */
        size_t o = 0;
        v[o++] = '\'';
        for (const char *s = value; *s && o < 68; s++) {
            if (*s == '\'') v[o++] = '\'';
            v[o++] = *s;
        }
        while (o < 9) v[o++] = ' ';
        v[o++] = '\'';
        v[o] = '\0';
        snprintf(buf, sizeof buf, "%s= %-20s", k, v);
    } else {
        /* Números y lógicos: justificados a la derecha hasta la columna 30. */
        snprintf(buf, sizeof buf, "%s= %20s", k, value);
    }
    if (comment && comment[0]) {
        size_t n = strlen(buf);
        if (n < PM_CARD_LEN - 3)
            snprintf(buf + n, sizeof buf - n, " / %s", comment);
    }
    card_normalize(out, buf);
}

int pm_key_valid(const char *key)
{
    size_t n = strlen(key);
    if (n == 0 || n > 8) return 0;
    for (size_t i = 0; i < n; i++) {
        char ch = key[i];
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_'))
            return 0;
    }
    return 1;
}

int pm_key_structural(const char *key)
{
    static const char *const s[] = {
        "SIMPLE", "BITPIX", "NAXIS", "EXTEND", "BZERO", "BSCALE", "BLANK",
        "END", "XTENSION", "PCOUNT", "GCOUNT", "DATAMIN", "DATAMAX", NULL
    };
    for (int i = 0; s[i]; i++)
        if (strcmp(key, s[i]) == 0) return 1;
    if (strncmp(key, "NAXIS", 5) == 0) return 1;
    return 0;
}

int pm_header_find(const PmHeader *h, const char *key)
{
    char k[9];
    if (!h) return -1;
    for (int i = 0; i < h->n; i++) {
        memcpy(k, h->cards[i].card, 8);
        k[8] = '\0';
        rtrim(k);
        if (strcmp(k, key) == 0) return i;
    }
    return -1;
}

int pm_header_get_str(const PmHeader *h, const char *key, char *out, size_t len)
{
    char k[9];
    int i = pm_header_find(h, key);
    if (i < 0) return 0;
    return pm_card_parse(h->cards[i].card, k, out, len, NULL, 0, NULL);
}

int pm_header_get_double(const PmHeader *h, const char *key, double *out)
{
    char v[80], *end;
    if (!pm_header_get_str(h, key, v, sizeof v)) return 0;
    /* FITS admite exponente con D (Fortran). */
    for (char *p = v; *p; p++) if (*p == 'D' || *p == 'd') *p = 'E';
    const char *s = v;
    while (*s == ' ') s++;
    double d = strtod(s, &end);
    if (end == s || !isfinite(d)) return 0;
    *out = d;
    return 1;
}

int pm_header_get_int(const PmHeader *h, const char *key, long *out)
{
    double d;
    if (!pm_header_get_double(h, key, &d)) return 0;
    if (d > 9.2e18 || d < -9.2e18) return 0;
    *out = (long)llround(d);
    return 1;
}

static void ensure_cap(PmHeader *h, int n)
{
    if (n <= h->cap) return;
    int cap = h->cap ? h->cap * 2 : 64;
    while (cap < n) cap *= 2;
    h->cards = xrealloc(h->cards, sizeof(PmCard) * (size_t)cap);
    h->cap = cap;
}

void pm_header_append_card(PmHeader *h, const char *card)
{
    ensure_cap(h, h->n + 1);
    card_normalize(h->cards[h->n].card, card);
    h->n++;
}

void pm_header_insert_card(PmHeader *h, int index, const char *card)
{
    if (index < 0 || index > h->n) index = h->n;
    ensure_cap(h, h->n + 1);
    memmove(&h->cards[index + 1], &h->cards[index], sizeof(PmCard) * (size_t)(h->n - index));
    card_normalize(h->cards[index].card, card);
    h->n++;
}

void pm_header_replace_card(PmHeader *h, int index, const char *card)
{
    if (index < 0 || index >= h->n) return;
    card_normalize(h->cards[index].card, card);
}

void pm_header_delete(PmHeader *h, int index)
{
    if (index < 0 || index >= h->n) return;
    memmove(&h->cards[index], &h->cards[index + 1], sizeof(PmCard) * (size_t)(h->n - index - 1));
    h->n--;
}

static void set_value(PmHeader *h, const char *key, const char *val, int is_string,
                      const char *comment)
{
    char card[PM_CARD_LEN + 1];
    char oldc[PM_CARD_LEN + 1] = "";
    char k[9];
    int i = pm_header_find(h, key);
    if (i >= 0 && !comment) {
        pm_card_parse(h->cards[i].card, k, NULL, 0, oldc, sizeof oldc, NULL);
        comment = oldc;
    }
    pm_card_make(card, key, val, is_string, comment);
    if (i >= 0) pm_header_replace_card(h, i, card);
    else {
        /* Las tarjetas nuevas van antes del primer HISTORY, para que el
         * historial quede al final. */
        int at = pm_header_find(h, "HISTORY");
        pm_header_insert_card(h, at, card);
    }
}

void pm_header_set_str(PmHeader *h, const char *key, const char *val, const char *comment)
{
    set_value(h, key, val, 1, comment);
}

void pm_header_set_double(PmHeader *h, const char *key, double val, const char *comment)
{
    char v[40];
    if (!isfinite(val)) return;
    snprintf(v, sizeof v, "%.15G", val);
    if (!strpbrk(v, ".EN")) strcat(v, ".");
    set_value(h, key, v, 0, comment);
}

void pm_header_set_int(PmHeader *h, const char *key, long val, const char *comment)
{
    char v[32];
    snprintf(v, sizeof v, "%ld", val);
    set_value(h, key, v, 0, comment);
}

void pm_header_set_bool(PmHeader *h, const char *key, int val, const char *comment)
{
    set_value(h, key, val ? "T" : "F", 0, comment);
}

void pm_header_add_history(PmHeader *h, const char *text)
{
    char card[PM_CARD_LEN + 1];
    char chunk[73];
    size_t n = strlen(text);
    for (size_t off = 0; off < n || off == 0; off += 72) {
        snprintf(chunk, sizeof chunk, "%s", text + off);
        pm_card_make(card, "HISTORY", NULL, 0, chunk);
        pm_header_append_card(h, card);
        if (n == 0) break;
    }
}
