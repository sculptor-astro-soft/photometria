/* Photometria — masa de aire.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "airmass.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define D2R (M_PI / 180.0)

double pm_airmass_hardie(double alt)
{
    if (!(alt > 1)) return NAN;
    double sz = 1 / sin(alt * D2R), s = sz - 1;
    return sz - 0.0018167 * s - 0.002875 * s * s - 0.0008083 * s * s * s;
}

double pm_altitude(double jd, double ra, double dec, double lat, double lon)
{
    double d = jd - 2451545.0;
    double gmst = fmod(280.46061837 + 360.98564736629 * d, 360);
    double ha = (gmst + lon - ra) * D2R;
    double s = sin(lat * D2R) * sin(dec * D2R) + cos(lat * D2R) * cos(dec * D2R) * cos(ha);
    if (s > 1) s = 1;
    if (s < -1) s = -1;
    return asin(s) / D2R;
}

int pm_parse_angle(const char *s, double *v, int *sexa)
{
    if (!s) return 0;
    while (*s == ' ' || *s == '\'') s++;
    int neg = 0;
    if (*s == '-' || (unsigned char)s[0] == 0xE2) {   /* − en UTF-8 empieza con 0xE2 */
        neg = 1;
        s += (*s == '-') ? 1 : 3;
    } else if (*s == '+') s++;
    double p[3] = { 0, 0, 0 };
    int n = 0;
    const char *c = s;
    while (*c && n < 3) {
        while (*c == ' ' || *c == ':' || *c == 'h' || *c == 'd' || *c == 'm' || *c == '\'') c++;
        if (!*c || *c == 's' || *c == '"') break;
        char *e;
        double x = strtod(c, &e);
        if (e == c) break;
        p[n++] = x;
        c = e;
    }
    if (!n) return 0;
    *v = p[0] + p[1] / 60 + p[2] / 3600;
    if (neg) *v = -*v;
    if (sexa) *sexa = n > 1;
    return 1;
}

static int get_angle(const PmHeader *h, const char *key, double *v, int *sexa)
{
    char s[80];
    if (pm_header_get_str(h, key, s, sizeof s) && pm_parse_angle(s, v, sexa)) return 1;
    if (pm_header_get_double(h, key, v)) { if (sexa) *sexa = 0; return 1; }
    return 0;
}

/* MaxIm DL escribe SITELAT = SITELONG = '00 00 00' cuando el sitio no está
 * configurado, y entonces su AIRMASS (y OBJCTALT) están calculados para el
 * ecuador en Greenwich: no sirven. Se reconoce y se ignoran. */
int pm_header_site_unset(const PmHeader *h)
{
    double la, lo;
    return get_angle(h, "SITELAT", &la, NULL) && get_angle(h, "SITELONG", &lo, NULL) &&
           fabs(la) < 1e-6 && fabs(lo) < 1e-6;
}

double pm_airmass_for(const PmHeader *h, double jd, double lat, double lon, int *src)
{
    double x;
    if (src) *src = 0;
    int bad_site = pm_header_site_unset(h);
    if (!bad_site && pm_header_get_double(h, "AIRMASS", &x) && x >= 1 && x < 40) { if (src) *src = 1; return x; }
    double ra, dec;
    int sx = 0;
    if (get_angle(h, "OBJCTRA", &ra, &sx)) ra *= 15;             /* horas → grados */
    else if (get_angle(h, "RA", &ra, &sx)) { if (sx) ra *= 15; }  /* RA decimal FITS: grados */
    else return NAN;
    if (!get_angle(h, "OBJCTDEC", &dec, NULL) && !get_angle(h, "DEC", &dec, NULL)) return NAN;
    double la = lat, lo = lon, t;
    if (!bad_site) {
        if (get_angle(h, "SITELAT", &t, NULL)) la = t;
        if (get_angle(h, "SITELONG", &t, NULL)) lo = t;
    }
    if (!isfinite(la) || !isfinite(lo) || !isfinite(jd)) return NAN;
    double X = pm_airmass_hardie(pm_altitude(jd, ra, dec, la, lo));
    if (isfinite(X) && src) *src = 2;
    return X;
}
