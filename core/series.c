/* Photometria — series de imágenes sin cargarlas.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "series.h"
#include "fits.h"
#include "load.h"
#include "phot.h"
#include "seeing.h"
#include "stats.h"
#include "stretch.h"
#include "gettext.h"
#include "airmass.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sas_compat.h"

void pm_series_init(PmSeries *s)
{
    memset(s, 0, sizeof *s);
    s->ref = -1;
    s->site_lat = s->site_lon = NAN;
}

static void frame_free(PmFrame *f)
{
    free(f->path);
    free(f->name);
    free(f->thumb);
}

void pm_series_free(PmSeries *s)
{
    for (int i = 0; i < s->n; i++) frame_free(&s->f[i]);
    free(s->f);
    double la = s->site_lat, lo = s->site_lon;   /* el sitio sobrevive a vaciar la serie */
    pm_series_init(s);
    s->site_lat = la; s->site_lon = lo;
}

/* Hora, exposición, masa de aire, centro, filtro y fecha, de la cabecera. */
static void frame_meta(const PmSeries *s, PmFrame *f, const PmHeader *h)
{
    f->jd = pm_header_jd_mid(h, 0);
    f->exptime = NAN;
    if (!pm_header_get_double(h, "EXPTIME", &f->exptime)) pm_header_get_double(h, "EXPOSURE", &f->exptime);
    /* AIRMASS de la cabecera salvo que el sitio venga en 0,0 (ver airmass.h). */
    f->airmass = pm_airmass_for(h, f->jd, s->site_lat, s->site_lon, NULL);
    f->ra = f->dec = NAN;
    {
        char t[80];
        double v;
        if (pm_header_get_str(h, "OBJCTRA", t, sizeof t) && pm_parse_angle(t, &v, NULL)) f->ra = v * 15;
        else if (pm_header_get_double(h, "RA", &v)) f->ra = v;
        if (pm_header_get_str(h, "OBJCTDEC", t, sizeof t) && pm_parse_angle(t, &v, NULL)) f->dec = v;
        else if (pm_header_get_double(h, "DEC", &v)) f->dec = v;
    }
    pm_header_get_str(h, "FILTER", f->filter, sizeof f->filter);
    pm_header_get_str(h, "DATE-OBS", f->date, sizeof f->date);
}

int pm_series_reread(PmSeries *s, int i)
{
    if (i < 0 || i >= s->n) return -1;
    PmHeader *h = NULL;
    int w, hh, nc;
    char m[256];
    if (pm_fits_read_header(s->f[i].path, &h, &w, &hh, &nc, m, sizeof m) != PM_OK) return -1;
    frame_meta(s, &s->f[i], h);
    pm_header_free(h);
    return 0;
}

int pm_series_add(PmSeries *s, const char *path, char *msg, size_t len)
{
    for (int i = 0; i < s->n; i++) if (!strcmp(s->f[i].path, path)) return 0;   /* ya está */
    PmHeader *h = NULL;
    int w, hh, nc;
    char m[256];
    if (pm_fits_read_header(path, &h, &w, &hh, &nc, m, sizeof m) != PM_OK) {
        if (msg && len) snprintf(msg, len, "%s: %s", path, m);
        return -1;
    }
    if (s->n == s->cap) {
        int cap = s->cap ? s->cap * 2 : 64;
        PmFrame *nf = realloc(s->f, sizeof(PmFrame) * (size_t)cap);
        if (!nf) { pm_header_free(h); return -1; }
        s->f = nf;
        s->cap = cap;
    }
    PmFrame *f = &s->f[s->n];
    memset(f, 0, sizeof *f);
    f->path = strdup(path);
    const char *b = sas_last_sep(path);
    f->name = strdup(b ? b + 1 : path);
    f->w = w; f->h = hh; f->nchan = nc;
    frame_meta(s, f, h);
    f->fwhm = f->bg = f->bg_sigma = f->transp = f->rms = NAN;
    pm_header_free(h);
    s->n++;
    if (s->ref < 0) s->ref = 0;
    return 0;
}

void pm_series_remove(PmSeries *s, int i)
{
    if (i < 0 || i >= s->n) return;
    frame_free(&s->f[i]);
    memmove(&s->f[i], &s->f[i + 1], sizeof(PmFrame) * (size_t)(s->n - i - 1));
    s->n--;
    if (s->ref == i) { s->ref = s->n ? 0 : -1; s->analyzed = 0; for (int k = 0; k < s->n; k++) s->f[k].state = PM_FR_PENDING; }
    else if (s->ref > i) s->ref--;
}

static int cmp_frame(const void *a, const void *b)
{
    const PmFrame *x = a, *y = b;
    if (isfinite(x->jd) && isfinite(y->jd) && x->jd != y->jd) return x->jd < y->jd ? -1 : 1;
    return strcmp(x->name, y->name);
}

void pm_series_sort(PmSeries *s)
{
    char *refpath = s->ref >= 0 && s->ref < s->n ? s->f[s->ref].path : NULL;
    qsort(s->f, (size_t)s->n, sizeof(PmFrame), cmp_frame);
    for (int i = 0; i < s->n && refpath; i++) if (s->f[i].path == refpath) s->ref = i;
}

int pm_series_save(const PmSeries *s, const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    fprintf(f, "# Photometria: serie de imágenes\n# referencia, luego un cuadro por línea: 1 = excluido\nversion=1\n");
    if (s->ref >= 0 && s->ref < s->n) fprintf(f, "ref=%s\n", s->f[s->ref].path);
    for (int i = 0; i < s->n; i++) fprintf(f, "frame=%d|%s\n", s->f[i].excluded, s->f[i].path);
    int bad = ferror(f);
    if (fclose(f)) bad = 1;
    return bad ? -1 : 0;
}

int pm_series_load(PmSeries *s, const char *path, char *msg, size_t len)
{
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(msg, len, _("no se pudo abrir %s"), path); return -1; }
    pm_series_free(s);
    char line[4200], ref[4200] = "";
    int bad = 0;
    if (msg && len) msg[0] = '\0';
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!strncmp(line, "ref=", 4)) snprintf(ref, sizeof ref, "%s", line + 4);
        else if (!strncmp(line, "frame=", 6)) {
            char *bar = strchr(line + 6, '|');
            if (!bar) continue;
            int ex = atoi(line + 6);
            char m[300];
            if (pm_series_add(s, bar + 1, m, sizeof m) == 0) s->f[s->n - 1].excluded = ex;
            else if (!bad++ && msg && len) snprintf(msg, len, "%s", m);
        }
    }
    fclose(f);
    pm_series_sort(s);
    for (int i = 0; i < s->n; i++) if (!strcmp(s->f[i].path, ref)) s->ref = i;
    if (bad && msg && len) {
        size_t n = strlen(msg);
        snprintf(msg + n, len - n, _(" (%d archivos no se encontraron)"), bad);
    }
    return 0;
}

PmImage *pm_series_load_frame(const PmSeries *s, int i, const PmMasters *m, const PmCalibParams *cp,
                              char *msg, size_t len)
{
    if (i < 0 || i >= s->n) return NULL;
    PmImage *img = NULL;
    if (pm_fits_read(s->f[i].path, -1, &img, msg, len) != PM_OK) return NULL;
    if (m && cp && (m->bias || m->dark || m->flat || cp->os_mode != PM_OS_OFF)) {
        PmImage *c = NULL;
        char w[1024];
        if (pm_calibrate(img, cp, m, &c, w, sizeof w) != 0) {
            snprintf(msg, len, "%s", w);
            pm_image_free(img);
            return NULL;
        }
        pm_image_set_path(c, s->f[i].path);
        c->modified = 0;
        pm_image_free(img);
        img = c;
    }
    return img;
}

/* Miniatura: promedio de bloques f×f, estirada con el fondo y la σ del cuadro. */
static void make_thumb(PmFrame *fr, const PmImage *img, int c, int f, double bg, double sig)
{
    free(fr->thumb);
    fr->tw = img->w / f;
    fr->th = img->h / f;
    if (fr->tw < 1 || fr->th < 1) { fr->thumb = NULL; return; }
    fr->thumb = malloc((size_t)fr->tw * fr->th);
    if (!fr->thumb) return;
    double lo = bg - 2 * sig, hi = bg + 12 * sig;
    if (!(hi > lo)) hi = lo + 1;
    const float *p = pm_plane(img, c);
    for (int y = 0; y < fr->th; y++)
        for (int x = 0; x < fr->tw; x++) {
            double s = 0;
            int n = 0;
            for (int j = 0; j < f; j++)
                for (int i = 0; i < f; i++) {
                    float v = p[(size_t)(y * f + j) * img->w + x * f + i];
                    if (!isnan(v)) { s += v; n++; }
                }
            double t = n ? (s / n - lo) / (hi - lo) : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : sqrt(t);   /* raíz: se ven las débiles */
            /* La fila 0 de la miniatura es la de arriba (y alta, como la vista). */
            fr->thumb[(size_t)(fr->th - 1 - y) * fr->tw + x] = (unsigned char)(t * 255 + 0.5);
        }
}

/* Flujo de las estrellas de la referencia, llevadas a este cuadro. */
static void ref_fluxes(const PmSeries *s, const PmImage *img, int c, const PmXform *xf, double fwhm, double *out, int n)
{
    PmXform inv;
    if (pm_xform_invert(xf, &inv)) { for (int k = 0; k < n; k++) out[k] = NAN; return; }
    PmPhotParams p;
    pm_phot_defaults(&p);
    p.r_ap = fmax(3, 2.5 * fwhm);
    p.r_in = p.r_ap + 3;
    p.r_out = p.r_in + fmax(5, 2 * fwhm);
    p.recenter = 1;
    for (int k = 0; k < n; k++) {
        double x, y;
        pm_xform_apply(&inv, s->rs[k].x, s->rs[k].y, &x, &y);
        PmPhotResult r;
        pm_phot_measure(img, c, x, y, &p, &r);
        out[k] = r.ok ? r.flux : NAN;
    }
}

static double quick_fwhm(const PmImage *img, int c)
{
    PmSeeingParams sp;
    pm_seeing_defaults(&sp);
    sp.min_snr = 30;
    sp.max_stars = 15;   /* para la tabla alcanza; el seeing fino está en su propia tarea */
    sp.saturation = 1e30;
    PmSeeingResult r;
    char m[200];
    double f = NAN;
    if (pm_seeing_measure(img, c, &sp, &r, m, sizeof m) == 0) f = isfinite(r.fwhm_stack) ? r.fwhm_stack : r.fwhm_median;
    pm_seeing_free(&r);
    return f;
}

int pm_series_analyze(PmSeries *s, const PmMasters *m, const PmCalibParams *cp, int only_pending,
                      PmSeriesProgress cb, void *cbd, char *msg, size_t len)
{
    if (msg && len) msg[0] = '\0';
    if (s->n == 0 || s->ref < 0) { snprintf(msg, len, _("la serie está vacía")); return -1; }
    if (!s->thumb_factor) {
        int big = s->f[s->ref].w > s->f[s->ref].h ? s->f[s->ref].w : s->f[s->ref].h;
        s->thumb_factor = big > 400 ? (big + 399) / 400 : 1;
    }
    /* La referencia primero: sus estrellas y sus flujos. */
    if (!s->analyzed || !only_pending) {
        char m2[1024];
        PmImage *ri = pm_series_load_frame(s, s->ref, m, cp, m2, sizeof m2);
        if (!ri) { snprintf(msg, len, _("referencia %s: %s"), s->f[s->ref].name, m2); return -1; }
        int c = ri->nchan == 3 ? 1 : 0;
        s->nrs = pm_detect_stars(ri, c, 5, s->rs, 40);
        if (s->nrs < 3) {
            snprintf(msg, len, _("en la referencia %s se detectaron solo %d estrellas"), s->f[s->ref].name, s->nrs);
            pm_image_free(ri);
            return -1;
        }
        PmFrame *fr = &s->f[s->ref];
        pm_xform_identity(&fr->xf);
        fr->fwhm = quick_fwhm(ri, c);
        int nf = s->nrs < 20 ? s->nrs : 20;
        ref_fluxes(s, ri, c, &fr->xf, isfinite(fr->fwhm) ? fr->fwhm : 3, s->ref_flux, nf);
        PmStats st;
        pm_stats_image(ri, c, &st);
        fr->bg = st.bg; fr->bg_sigma = st.bg_sigma;
        fr->nmatch = s->nrs; fr->nstars = s->nrs; fr->rms = 0; fr->transp = 1;
        make_thumb(fr, ri, c, s->thumb_factor, st.bg, st.bg_sigma);
        fr->state = PM_FR_OK;
        pm_image_free(ri);
        for (int i = 0; i < s->n; i++) if (i != s->ref) s->f[i].state = PM_FR_PENDING;
        s->analyzed = 1;
    }
    int nf = s->nrs < 20 ? s->nrs : 20, fails = 0;
    for (int i = 0; i < s->n; i++) {
        PmFrame *fr = &s->f[i];
        if (i == s->ref || (only_pending && fr->state != PM_FR_PENDING)) continue;
        if (cb && cb(i, s->n, fr->name, cbd)) { snprintf(msg, len, "cancelado"); return -1; }
        char m2[1024];
        PmImage *img = pm_series_load_frame(s, i, m, cp, m2, sizeof m2);
        if (!img) { fr->state = PM_FR_FAILED; snprintf(fr->why, sizeof fr->why, "%.90s", m2); fails++; continue; }
        int c = img->nchan == 3 ? 1 : 0;
        PmStats st;
        pm_stats_image(img, c, &st);
        fr->bg = st.bg; fr->bg_sigma = st.bg_sigma;
        make_thumb(fr, img, c, s->thumb_factor, st.bg, st.bg_sigma);
        PmStar stars[40];
        int n = pm_detect_stars(img, c, 5, stars, 40);
        fr->nstars = n;
        if (n < 3 || pm_match_stars(s->rs, s->nrs, stars, n, &fr->xf, &fr->nmatch, &fr->rms) != 0) {
            fr->state = PM_FR_FAILED;
            snprintf(fr->why, sizeof fr->why, n < 3 ? _("solo %d estrellas (¿nubes?)") : _("no se pudo alinear"), n);
            fr->transp = NAN;
            fails++;
            pm_image_free(img);
            continue;
        }
        fr->fwhm = quick_fwhm(img, c);
        double fl[20];
        ref_fluxes(s, img, c, &fr->xf, isfinite(fr->fwhm) ? fr->fwhm : 3, fl, nf);
        /* Transparencia: mediana de los cocientes de flujo (por segundo). */
        double rat[20];
        int k = 0;
        double e0 = s->f[s->ref].exptime, e1 = fr->exptime;
        double tscale = (e0 > 0 && e1 > 0) ? e0 / e1 : 1;
        for (int q = 0; q < nf; q++)
            if (isfinite(fl[q]) && s->ref_flux[q] > 0 && fl[q] > 0) rat[k++] = fl[q] / s->ref_flux[q] * tscale;
        if (k) {
            float tmp[20];
            for (int q = 0; q < k; q++) tmp[q] = (float)rat[q];
            fr->transp = pm_median_inplace(tmp, (size_t)k);
        } else fr->transp = NAN;
        fr->state = PM_FR_OK;
        pm_image_free(img);
    }
    if (fails) snprintf(msg, len, _("%d cuadros no se pudieron analizar"), fails);
    return 0;
}
