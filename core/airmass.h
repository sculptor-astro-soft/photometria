/* Photometria — masa de aire.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_AIRMASS_H
#define PM_AIRMASS_H

#include "header.h"

/* Hardie (1962): X en función de la secante de la distancia cenital. */
double pm_airmass_hardie(double alt_deg);

/* Altura (grados) de (ra, dec) en grados, desde latitud y longitud
 * (este positivo, grados) en la fecha juliana jd (UT). Sin precesión ni
 * refracción: para la masa de aire alcanza (error < 0.002 sobre 30°). */
double pm_altitude(double jd, double ra_deg, double dec_deg, double lat_deg, double lon_east_deg);

/* Ángulo sexagesimal o decimal de un texto ("−34 52 30", "21:30:05", "-34.875").
 * Devuelve 1 si lo pudo leer; *sexa = 1 si venía en sexagesimal. */
int pm_parse_angle(const char *s, double *v, int *sexa);

/* Masa de aire de la imagen a mitad de exposición: la de AIRMASS si está
 * (src = 1), o calculada con OBJCTRA/OBJCTDEC (o RA/DEC) y SITELAT/SITELONG
 * de la cabecera o, si faltan, lat/lon dados (src = 2). NaN si no se puede. */
/* 1 si la cabecera trae SITELAT y SITELONG en 0 (sitio sin configurar en MaxIm DL):
 * su AIRMASS no es confiable. */
int    pm_header_site_unset(const PmHeader *h);
double pm_airmass_for(const PmHeader *h, double jd_mid, double lat, double lon_east, int *src);

#endif
