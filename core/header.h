/* Photometria — tarjetas de cabecera FITS.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * La cabecera se guarda como una lista de tarjetas de 80 columnas, en el
 * mismo orden del archivo, incluidas las palabras clave desconocidas.
 * No incluye las tarjetas estructurales (SIMPLE, BITPIX, NAXISn, END...),
 * que el escritor FITS regenera.
 */
#ifndef PM_HEADER_H
#define PM_HEADER_H

#include <stddef.h>

#define PM_CARD_LEN 80

typedef struct {
    char card[PM_CARD_LEN + 1];
} PmCard;

typedef struct {
    PmCard *cards;
    int     n;
    int     cap;
} PmHeader;

PmHeader *pm_header_new(void);
void      pm_header_free(PmHeader *h);
PmHeader *pm_header_copy(const PmHeader *h);

/* Separa una tarjeta en palabra clave, valor (sin comillas) y comentario.
 * is_string queda en 1 si el valor era una cadena entre comillas.
 * Devuelve 1 si la tarjeta tiene valor ("= " en las columnas 9-10). */
int  pm_card_parse(const char *card, char key[9], char *value, size_t vlen,
                   char *comment, size_t clen, int *is_string);

/* Arma una tarjeta de 80 columnas. Si is_string, el valor va entre comillas
 * (las comillas internas se duplican). Valor NULL = tarjeta de comentario. */
void pm_card_make(char out[PM_CARD_LEN + 1], const char *key, const char *value,
                  int is_string, const char *comment);

/* 1 si la palabra clave es válida: hasta 8 caracteres A-Z 0-9 - _ */
int  pm_key_valid(const char *key);

int  pm_header_find(const PmHeader *h, const char *key);   /* índice o -1 */
int  pm_header_get_str(const PmHeader *h, const char *key, char *out, size_t len);
int  pm_header_get_double(const PmHeader *h, const char *key, double *out);
int  pm_header_get_int(const PmHeader *h, const char *key, long *out);

/* Agrega o reemplaza. Si la tarjeta existe, conserva su comentario cuando
 * comment es NULL. */
void pm_header_set_str(PmHeader *h, const char *key, const char *val, const char *comment);
void pm_header_set_double(PmHeader *h, const char *key, double val, const char *comment);
void pm_header_set_int(PmHeader *h, const char *key, long val, const char *comment);
void pm_header_set_bool(PmHeader *h, const char *key, int val, const char *comment);

void pm_header_append_card(PmHeader *h, const char *card);
void pm_header_insert_card(PmHeader *h, int index, const char *card);
void pm_header_replace_card(PmHeader *h, int index, const char *card);
void pm_header_delete(PmHeader *h, int index);

/* Agrega HISTORY partiendo el texto en tarjetas de 72 caracteres. */
void pm_header_add_history(PmHeader *h, const char *text);

/* 1 para las tarjetas que regenera el escritor (SIMPLE, BITPIX, NAXIS...). */
int  pm_key_structural(const char *key);

#endif
