/* Photometria — carga de imágenes, registro de sesión, tiempos.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#define _GNU_SOURCE
#include "load.h"
#include "bmp.h"
#include "fits.h"
#include "gettext.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

int pm_load(const char *path, PmImage **out, char *msg, size_t msglen)
{
    if (pm_fits_probe(path)) return pm_fits_read(path, -1, out, msg, msglen);
    if (pm_bmp_probe(path))  return pm_bmp_read(path, out, msg, msglen);
    if (msg && msglen) snprintf(msg, msglen, _("formato no reconocido (se leen FITS y BMP)"));
    *out = NULL;
    return PM_ERR_FMT;
}

static int contains_ci(const char *s, const char *needle)
{
    return s && strcasestr(s, needle) != NULL;
}

const char *pm_image_kind(const PmImage *img)
{
    char t[72] = "", obj[72] = "";
    pm_header_get_str(img->hdr, "IMAGETYP", t, sizeof t);
    if (!t[0]) pm_header_get_str(img->hdr, "FRAME", t, sizeof t);
    pm_header_get_str(img->hdr, "OBJECT", obj, sizeof obj);
    const char *name = pm_image_name(img);
    if (contains_ci(obj, "master") || contains_ci(name, "master")) return "Master";
    if (contains_ci(t, "bias") || contains_ci(t, "zero") || contains_ci(t, "offset")) return "Bias";
    if (contains_ci(t, "dark")) return "Dark";
    if (contains_ci(t, "flat")) return "Flat";
    if (t[0]) return "Light";
    /* Sin IMAGETYP: se mira el nombre del archivo. */
    if (contains_ci(name, "bias") || contains_ci(name, "offset")) return "Bias";
    if (contains_ci(name, "dark")) return "Dark";
    if (contains_ci(name, "flat")) return "Flat";
    return "Light";
}

/* Día juliano de una fecha del calendario gregoriano (Meeus, cap. 7). */
static double jd_from_civil(int y, int m, double d)
{
    if (m <= 2) { y--; m += 12; }
    int a = y / 100, b = 2 - a + a / 4;
    return floor(365.25 * (y + 4716)) + floor(30.6001 * (m + 1)) + d + b - 1524.5;
}

double pm_header_jd_mid(const PmHeader *h, int mid_hint)
{
    char s[72], t[72];
    int Y, M, D, hh = 0, mm = 0;
    double ss = 0;
    if (!pm_header_get_str(h, "DATE-OBS", s, sizeof s)) return NAN;
    int n = sscanf(s, "%d-%d-%dT%d:%d:%lf", &Y, &M, &D, &hh, &mm, &ss);
    if (n < 3) {
        /* Formato viejo dd/mm/aa. */
        if (sscanf(s, "%d/%d/%d", &D, &M, &Y) != 3) return NAN;
        Y += Y < 50 ? 2000 : (Y < 100 ? 1900 : 0);
        n = 3;
    }
    if (n == 3 && pm_header_get_str(h, "TIME-OBS", t, sizeof t))
        sscanf(t, "%d:%d:%lf", &hh, &mm, &ss);
    if (M < 1 || M > 12 || D < 1 || D > 31) return NAN;
    double jd = jd_from_civil(Y, M, D + (hh + mm / 60.0 + ss / 3600.0) / 24.0);
    double exp;
    if (!mid_hint && (pm_header_get_double(h, "EXPTIME", &exp) || pm_header_get_double(h, "EXPOSURE", &exp)) && exp > 0)
        jd += exp / 2.0 / 86400.0;
    return jd;
}

/* ---------- registro de sesión ---------- */

static PmLogListener g_listener;
static void *g_listener_data;
static char g_log_path[1024];

void pm_log_set_listener(PmLogListener fn, void *data)
{
    g_listener = fn;
    g_listener_data = data;
}

static void mkdirs(const char *path)
{
    char tmp[1024];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = '\0'; mkdir(tmp, 0755); *p = '/'; }
    }
    mkdir(tmp, 0755);
}

const char *pm_log_path(void)
{
    if (g_log_path[0]) return g_log_path;
    const char *home = getenv("HOME");
    const char *xdg = getenv("XDG_DATA_HOME");
    char dir[900];
    if (xdg && xdg[0]) snprintf(dir, sizeof dir, "%s/photometria/logs", xdg);
    else snprintf(dir, sizeof dir, "%s/.local/share/photometria/logs", home ? home : "/tmp");
    mkdirs(dir);
    char day[16];
    time_t t = time(NULL);
    strftime(day, sizeof day, "%Y-%m-%d", gmtime(&t));
    snprintf(g_log_path, sizeof g_log_path, "%s/%s.log", dir, day);
    return g_log_path;
}

void pm_log(const char *op, const char *fmt, ...)
{
    char line[2048], ts[32];
    time_t t = time(NULL);
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", gmtime(&t));
    int n = snprintf(line, sizeof line, "%s  %-14s ", ts, op);
    if (n < 0 || (size_t)n >= sizeof line) n = (int)sizeof line - 1;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + n, sizeof line - (size_t)n, fmt, ap);
    va_end(ap);
    for (char *p = line; *p; p++) if (*p == '\n') *p = ' ';

    FILE *f = fopen(pm_log_path(), "a");
    if (f) {
        fprintf(f, "%s\n", line);
        fclose(f);
    }
    if (g_listener) g_listener(line, g_listener_data);
}
