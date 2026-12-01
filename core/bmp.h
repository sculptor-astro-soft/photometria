/* Photometria — lectura de BMP (secuencias planetarias).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * BMP de 8 bits con paleta (gris o color), 24 y 32 bits sin comprimir.
 * Una paleta de grises da una imagen de un canal. */
#ifndef PM_BMP_H
#define PM_BMP_H

#include <stddef.h>
#include "image.h"

int pm_bmp_read(const char *path, PmImage **out, char *msg, size_t msglen);
int pm_bmp_probe(const char *path);

#endif
