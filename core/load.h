/* Photometria — carga de imágenes por tipo de archivo, registro de sesión
 * y datos derivados de la cabecera.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_LOAD_H
#define PM_LOAD_H

#include <stddef.h>
#include "image.h"

/* Abre FITS o BMP según el contenido (no según la extensión). */
int pm_load(const char *path, PmImage **out, char *msg, size_t msglen);

/* Tipo de imagen normalizado desde IMAGETYP: "Light", "Dark", "Flat",
 * "Bias" o "Master" (si el OBJECT o el nombre lo indican), "Light" por
 * defecto. */
const char *pm_image_kind(const PmImage *img);

/* Fecha y hora a mitad de exposición en JD (UTC), desde DATE-OBS (+TIME-OBS)
 * y EXPTIME. mid_hint: 1 si DATE-OBS ya es la mitad. NaN si no se puede. */
double pm_header_jd_mid(const PmHeader *h, int mid_hint);

/* Registro de sesión: una línea por operación, con fecha UTC. Se escribe en
 * ~/.local/share/photometria/logs/AAAA-MM-DD.log y se avisa al oyente. */
typedef void (*PmLogListener)(const char *line, void *data);
void pm_log_set_listener(PmLogListener fn, void *data);
void pm_log(const char *op, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
const char *pm_log_path(void);

#endif
