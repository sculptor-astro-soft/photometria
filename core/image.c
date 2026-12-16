/* Photometria — imagen en memoria.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "image.h"
#include "gettext.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "sas_compat.h"

size_t pm_image_bytes(int w, int h, int nchan)
{
    if (w <= 0 || h <= 0 || nchan <= 0) return 0;
    if (w > PM_MAX_DIM || h > PM_MAX_DIM || nchan > PM_MAX_CHAN) return 0;
    uint64_t n = (uint64_t)w * (uint64_t)h * (uint64_t)nchan * sizeof(float);
    if (n > (uint64_t)SIZE_MAX / 2) return 0;
    return (size_t)n;
}

PmImage *pm_image_new(int w, int h, int nchan)
{
    size_t bytes = pm_image_bytes(w, h, nchan);
    if (!bytes) return NULL;
    PmImage *img = calloc(1, sizeof *img);
    if (!img) return NULL;
    img->data = malloc(bytes);
    if (!img->data) { free(img); return NULL; }
    img->w = w;
    img->h = h;
    img->nchan = nchan;
    img->hdr = pm_header_new();
    return img;
}

void pm_image_free(PmImage *img)
{
    if (!img) return;
    free(img->data);
    pm_header_free(img->hdr);
    free(img->path);
    free(img);
}

PmImage *pm_image_copy(const PmImage *src)
{
    PmImage *img = pm_image_new(src->w, src->h, src->nchan);
    if (!img) return NULL;
    memcpy(img->data, src->data, pm_image_bytes(src->w, src->h, src->nchan));
    pm_header_free(img->hdr);
    img->hdr = pm_header_copy(src->hdr);
    pm_image_set_path(img, src->path);
    img->src_bitpix = src->src_bitpix;
    img->modified = src->modified;
    return img;
}

void pm_image_set_path(PmImage *img, const char *path)
{
    free(img->path);
    img->path = path ? strdup(path) : NULL;
}

const char *pm_image_name(const PmImage *img)
{
    if (!img->path) return _("(sin nombre)");
    const char *s = sas_last_sep(img->path);
    return s ? s + 1 : img->path;
}

float pm_image_get(const PmImage *img, int c, int x, int y)
{
    if (c < 0 || c >= img->nchan || x < 0 || y < 0 || x >= img->w || y >= img->h)
        return NAN;
    return pm_plane(img, c)[(size_t)y * (size_t)img->w + (size_t)x];
}
