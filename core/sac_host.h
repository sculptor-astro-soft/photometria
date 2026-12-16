/* Photometria — la cabecera para el núcleo común (core/sac, Sculptor Astro Core).
 * Se compila con -DSAC_HOST_HEADER='"sac_host.h"' (ver el Makefile): así wcs, hdrfix y la
 * reducción de placa del núcleo trabajan sobre el PmHeader de Photometria, sin copias.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_SAC_HOST_H
#define PM_SAC_HOST_H

#include "header.h"

typedef PmHeader Header;

#define hdr_find        pm_header_find
#define hdr_get_str     pm_header_get_str
#define hdr_get_double  pm_header_get_double
#define hdr_get_int     pm_header_get_int
static inline int hdr_set_str(Header *h, const char *k, const char *v, const char *c) { pm_header_set_str(h, k, v, c); return 0; }
static inline int hdr_set_double(Header *h, const char *k, double v, const char *c) { pm_header_set_double(h, k, v, c); return 0; }
static inline int hdr_set_int(Header *h, const char *k, long v, const char *c) { pm_header_set_int(h, k, v, c); return 0; }
static inline int hdr_add_history(Header *h, const char *t) { pm_header_add_history(h, t); return 0; }
static inline int hdr_append_raw(Header *h, const char *card80) { pm_header_append_card(h, card80); return 0; }
#define HDR_CARD(h, i) ((h)->cards[i].card)

#endif
