/* Photometria — calibración fotométrica estándar.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "stdcal.h"
#include "airmass.h"
#include "align.h"
#include "fits.h"
#include "load.h"
#include "phot.h"
#include "seeing.h"
#include "stats.h"
#include "gettext.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sas_compat.h"

/* ---------- catálogo ---------- */

void pm_sc_catalog_free(PmScCatalog *c)
{
    free(c->s);
    memset(c, 0, sizeof *c);
}

static int band_idx(const PmScCatalog *c, const char *name)
{
    for (int i = 0; i < c->nb; i++) if (!strcasecmp(c->band[i], name)) return i;
    return -1;
}

int pm_sc_band(const PmScCatalog *c, const char *name) { return name && *name ? band_idx(c, name) : -1; }

static int add_band(PmScCatalog *c, const char *name)
{
    int i = band_idx(c, name);
    if (i >= 0) return i;
    if (c->nb >= PM_SC_MAXB) return -1;
    snprintf(c->band[c->nb], sizeof c->band[0], "%s", name);
    return c->nb++;
}

static int split(char *line, char **tok, int max)
{
    int n = 0;
    for (char *p = line; *p; p++) if (*p == ',' || *p == ';' || *p == '\t' || *p == '\r' || *p == '\n') *p = ' ';
    char *s = line;
    while (*s && n < max) {
        while (*s == ' ') s++;
        if (!*s) break;
        tok[n++] = s;
        while (*s && *s != ' ') s++;
        if (*s) *s++ = '\0';
    }
    return n;
}

static int is_number(const char *s)
{
    char *e;
    strtod(s, &e);
    return e != s && *e == '\0';
}

enum { COL_SKIP = 0, COL_ID, COL_X, COL_Y, COL_BAND, COL_COLOR };

int pm_sc_catalog_load(const char *path, PmScCatalog *c, char *msg, size_t len)
{
    memset(c, 0, sizeof *c);
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(msg, len, _("no se pudo abrir %s"), path); return -1; }
    char line[2048], *tok[40];
    int ncol = 0, kind[40], bi[40], ca[40], cb[40], have_hdr = 0, cap = 0, bad = 0;
    while (fgets(line, sizeof line, f)) {
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '#' || *s == '\n' || *s == '\r' || !*s) continue;
        int n = split(s, tok, 40);
        if (!n) continue;
        if (!have_hdr) {
            int any_text = 0;
            for (int i = 0; i < n; i++) if (!is_number(tok[i])) any_text = 1;
            if (!any_text) { snprintf(msg, len, _("falta la línea de encabezado (id, x, y, V, B-V…)")); fclose(f); return -1; }
            ncol = n;
            for (int i = 0; i < n; i++) {
                char low[64];
                snprintf(low, sizeof low, "%s", tok[i]);
                for (char *p = low; *p; p++) *p = (char)tolower((unsigned char)*p);
                kind[i] = COL_SKIP;
                if (!strcmp(low, "id") || !strcmp(low, "name") || !strcmp(low, "star") || !strcmp(low, "nombre") || !strcmp(low, "estrella"))
                    kind[i] = COL_ID;
                else if (!strcmp(low, "x") || !strcmp(low, "xfits") || !strcmp(low, "x_fits") || !strcmp(low, "xcenter")) kind[i] = COL_X;
                else if (!strcmp(low, "y") || !strcmp(low, "yfits") || !strcmp(low, "y_fits") || !strcmp(low, "ycenter")) kind[i] = COL_Y;
                else if (!strncmp(low, "e_", 2) || !strncmp(low, "err", 3) || !strncmp(low, "sig", 3) || !strncmp(low, "ra", 2) ||
                         !strncmp(low, "de", 2) || !strcmp(low, "n") || !strcmp(low, "m")) kind[i] = COL_SKIP;
                else {
                    char *d = strchr(tok[i] + 1, '-');
                    if (d && d[1]) {
                        *d = '\0';
                        ca[i] = add_band(c, tok[i]);
                        cb[i] = add_band(c, d + 1);
                        *d = '-';
                        if (ca[i] >= 0 && cb[i] >= 0) kind[i] = COL_COLOR;
                    } else if (strlen(tok[i]) < sizeof c->band[0]) {
                        bi[i] = add_band(c, tok[i]);
                        if (bi[i] >= 0) kind[i] = COL_BAND;
                    }
                }
            }
            int hx = 0, hy = 0;
            for (int i = 0; i < n; i++) { hx |= kind[i] == COL_X; hy |= kind[i] == COL_Y; }
            if (!hx || !hy) { snprintf(msg, len, _("el encabezado no tiene columnas x e y")); fclose(f); pm_sc_catalog_free(c); return -1; }
            have_hdr = 1;
            continue;
        }
        if (n < ncol) { bad++; continue; }
        if (c->n == cap) {
            cap = cap ? 2 * cap : 64;
            PmScStar *ns = realloc(c->s, sizeof(PmScStar) * (size_t)cap);
            if (!ns) break;
            c->s = ns;
        }
        PmScStar *st = &c->s[c->n];
        memset(st, 0, sizeof *st);
        for (int b = 0; b < PM_SC_MAXB; b++) st->mag[b] = NAN;
        st->x = st->y = NAN;
        double col[40];
        for (int i = 0; i < ncol; i++) col[i] = NAN;
        for (int i = 0; i < ncol; i++) {
            if (kind[i] == COL_ID) snprintf(st->id, sizeof st->id, "%s", tok[i]);
            else if (kind[i] != COL_SKIP && is_number(tok[i])) {
                double v = atof(tok[i]);
                if (kind[i] == COL_X) st->x = v - 0.5;
                else if (kind[i] == COL_Y) st->y = v - 0.5;
                else if (kind[i] == COL_BAND && fabs(v) < 50) st->mag[bi[i]] = v;
                else if (kind[i] == COL_COLOR && fabs(v) < 20) col[i] = v;
            }
        }
        /* Completar magnitudes con los colores (varias pasadas por si se encadenan). */
        for (int pass = 0; pass < 4; pass++)
            for (int i = 0; i < ncol; i++) {
                if (kind[i] != COL_COLOR || isnan(col[i])) continue;
                double *A = &st->mag[ca[i]], *B = &st->mag[cb[i]];
                if (isfinite(*A) && isnan(*B)) *B = *A - col[i];
                else if (isnan(*A) && isfinite(*B)) *A = *B + col[i];
            }
        if (!isfinite(st->x) || !isfinite(st->y)) { bad++; continue; }
        if (!st->id[0]) snprintf(st->id, sizeof st->id, "%d", c->n + 1);
        c->n++;
    }
    fclose(f);
    if (!c->n) { snprintf(msg, len, _("no hay estrellas con x, y en %s"), path); pm_sc_catalog_free(c); return -1; }
    if (msg && len) {
        if (bad) snprintf(msg, len, _("%d renglones salteados"), bad);
        else msg[0] = '\0';
    }
    return 0;
}

double pm_sc_color(const PmScCatalog *c, const PmScStar *s, const char *color)
{
    if (!color || !*color) return NAN;
    char a[16], b[16];
    const char *d = strchr(color + 1, '-');
    if (!d) return NAN;
    snprintf(a, sizeof a, "%.*s", (int)(d - color), color);
    snprintf(b, sizeof b, "%s", d + 1);
    int ia = band_idx(c, a), ib = band_idx(c, b);
    if (ia < 0 || ib < 0) return NAN;
    return s->mag[ia] - s->mag[ib];
}

void pm_sc_guess_band(const char *filter, char *band, size_t len)
{
    char f[64];
    snprintf(f, sizeof f, "%s", filter ? filter : "");
    char *p = f + strlen(f);
    while (p > f && (p[-1] == ' ' || p[-1] == '\'')) *--p = '\0';
    /* Última palabra: "Johnson V" → V, "Bessell R" → R. */
    char *w = strrchr(f, ' ');
    w = w ? w + 1 : f;
    char t[16];
    snprintf(t, sizeof t, "%s", w);
    size_t n = strlen(t);
    /* Rc, Ic, R_c, I_C → R, I; "r'" → r; "SDSS-g" → g */
    if (n == 2 && (t[1] == 'c' || t[1] == 'C') && strchr("RIri", t[0])) t[1] = '\0';
    else if (n == 3 && t[1] == '_' && (t[2] == 'c' || t[2] == 'C')) t[1] = '\0';
    char *dash = strrchr(t, '-');
    if (dash && dash[1]) memmove(t, dash + 1, strlen(dash));
    if (strlen(t) == 1 && strchr("ubvri", t[0]) && !(filter && (strstr(filter, "SDSS") || strstr(filter, "sdss") || strstr(filter, "'"))))
        t[0] = (char)toupper((unsigned char)t[0]);
    snprintf(band, len, "%s", t[0] ? t : "?");
}

double pm_sc_lambda(const char *b)
{
    static const struct { const char *n; double l; } t[] = {
        { "U", 3600 }, { "B", 4400 }, { "V", 5500 }, { "R", 6500 }, { "I", 8000 },
        { "u", 3550 }, { "g", 4770 }, { "r", 6230 }, { "i", 7620 }, { "z", 9130 },
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) if (!strcmp(t[i].n, b)) return t[i].l;
    return NAN;
}

/* ---------- imágenes y medición ---------- */

void pm_sc_params_defaults(PmScParams *p)
{
    memset(p, 0, sizeof *p);
    p->k_ap = 2.5;
    p->lat = p->lon = NAN;
    p->nauto = 30;
}

int pm_sc_image_init(PmScImage *im, const char *path, const PmScParams *p, char *msg, size_t len)
{
    memset(im, 0, sizeof *im);
    PmHeader *h = NULL;
    int w, hh, nc;
    char m[256];
    if (pm_fits_read_header(path, &h, &w, &hh, &nc, m, sizeof m) != PM_OK) { snprintf(msg, len, "%s: %s", path, m); return -1; }
    im->path = strdup(path);
    const char *b = sas_last_sep(path);
    im->name = strdup(b ? b + 1 : path);
    im->jd = pm_header_jd_mid(h, 0);
    im->exptime = NAN;
    if (!pm_header_get_double(h, "EXPTIME", &im->exptime)) pm_header_get_double(h, "EXPOSURE", &im->exptime);
    pm_header_get_str(h, "FILTER", im->filter, sizeof im->filter);
    pm_sc_guess_band(im->filter, im->band, sizeof im->band);
    im->airmass = pm_airmass_for(h, im->jd, p ? p->lat : NAN, p ? p->lon : NAN, &im->airmass_src);
    pm_header_free(h);
    return 0;
}

void pm_sc_field_free(PmScField *f)
{
    for (int i = 0; i < f->nim; i++) { free(f->im[i].path); free(f->im[i].name); }
    free(f->im);
    pm_sc_catalog_free(&f->cat);
    memset(f, 0, sizeof *f);
}

static double quick_fwhm(const PmImage *img, int c, double sat)
{
    PmSeeingParams sp;
    pm_seeing_defaults(&sp);
    sp.min_snr = 30;
    sp.max_stars = 15;
    if (sat > 0) sp.saturation = sat;
    PmSeeingResult r;
    char m[200];
    double f = NAN;
    if (pm_seeing_measure(img, c, &sp, &r, m, sizeof m) == 0) f = isfinite(r.fwhm_stack) ? r.fwhm_stack : r.fwhm_median;
    pm_seeing_free(&r);
    return f;
}

int pm_sc_measure(PmScField *f, int nf, const PmScParams *p, PmScObs **obs, int *nobs,
                  PmScProgress cb, void *cbd, char *msg, size_t len)
{
    *obs = NULL;
    *nobs = 0;
    int cap = 0, tot = 0, k = 0, fails = 0;
    for (int i = 0; i < nf; i++) tot += f[i].nim;
    char first[700] = "";
    for (int fi = 0; fi < nf; fi++) {
        PmScField *F = &f[fi];
        if (F->nim == 0) continue;
        PmStar rs[60];
        int nrs = 0;
        for (int j = 0; j < F->nim; j++, k++) {
            PmScImage *im = &F->im[j];
            if (cb && cb(k, tot, im->name, cbd)) { snprintf(msg, len, "cancelado"); return -1; }
            PmImage *img = NULL;
            char m[400];
            if (pm_fits_read(im->path, -1, &img, m, sizeof m) != PM_OK) {
                if (!fails++) snprintf(first, sizeof first, "%s: %s", im->name, m);
                if (j == 0) break;   /* sin referencia no hay campo */
                continue;
            }
            int c = img->nchan == 3 ? 1 : 0;
            PmPhotParams pp;
            pm_phot_defaults(&pp);
            pm_phot_from_header(&pp, img->hdr);
            if (p->gain > 0) pp.gain = p->gain;
            if (p->rdnoise > 0) pp.rdnoise = p->rdnoise;
            pp.saturation = p->saturation;
            pp.zp = 0;
            pp.recenter = 1;
            double t = pp.exptime > 0 ? pp.exptime : (im->exptime > 0 ? im->exptime : 1);
            PmStar st[60];
            int ns = pm_detect_stars(img, c, 5, st, 60);
            PmXform inv;
            pm_xform_identity(&inv);
            if (j == 0) {
                memcpy(rs, st, sizeof(PmStar) * (size_t)ns);
                nrs = ns;
                if (!F->has_cat) {
                    /* Sin catálogo: las brillantes no saturadas, para Bouguer diferencial. */
                    pm_sc_catalog_free(&F->cat);
                    int want = p->nauto > 0 ? p->nauto : 30;
                    F->cat.s = calloc((size_t)want, sizeof(PmScStar));
                    for (int q = 0; q < ns && F->cat.n < want && F->cat.s; q++) {
                        if (p->saturation > 0 && st[q].peak >= p->saturation) continue;
                        PmScStar *s = &F->cat.s[F->cat.n];
                        snprintf(s->id, sizeof s->id, "%s-%02d", F->name, F->cat.n + 1);
                        s->x = st[q].x; s->y = st[q].y;
                        for (int b = 0; b < PM_SC_MAXB; b++) s->mag[b] = NAN;
                        F->cat.n++;
                    }
                }
            } else {
                PmXform xf;
                int nm;
                double rms;
                if (ns < 3 || nrs < 3 || pm_match_stars(rs, nrs, st, ns, &xf, &nm, &rms) || pm_xform_invert(&xf, &inv)) {
                    if (!fails++) snprintf(first, sizeof first, _("%s: no se pudo alinear con %s"), im->name, F->im[0].name);
                    pm_image_free(img);
                    continue;
                }
            }
            double fw = quick_fwhm(img, c, p->saturation);
            if (!isfinite(fw)) fw = 3;
            pp.r_ap = p->r_ap > 0 ? p->r_ap : fmax(2, p->k_ap * fw);
            pp.r_in = pp.r_ap + fmax(3, 1.5 * fw);
            pp.r_out = pp.r_in + fmax(5, 2.5 * fw);
            for (int s = 0; s < F->cat.n; s++) {
                double x, y;
                pm_xform_apply(&inv, F->cat.s[s].x, F->cat.s[s].y, &x, &y);
                if (x < pp.r_out || y < pp.r_out || x > img->w - pp.r_out || y > img->h - pp.r_out) continue;
                PmPhotResult r;
                pm_phot_measure(img, c, x, y, &pp, &r);
                if (!r.ok || !(r.flux > 0) || r.n_saturated > 0) continue;
                if (hypot(r.x - x, r.y - y) > fmax(2, fw)) continue;   /* se fue a una vecina */
                if (*nobs == cap) {
                    cap = cap ? 2 * cap : 256;
                    PmScObs *no = realloc(*obs, sizeof(PmScObs) * (size_t)cap);
                    if (!no) { pm_image_free(img); snprintf(msg, len, _("sin memoria")); return -1; }
                    *obs = no;
                }
                PmScObs *o = &(*obs)[(*nobs)++];
                memset(o, 0, sizeof *o);
                o->field = fi; o->image = j; o->star = s;
                snprintf(o->band, sizeof o->band, "%s", im->band);
                o->X = im->airmass;
                o->jd = im->jd;
                o->m = -2.5 * log10(r.flux / t);
                o->merr = r.snr > 0 ? 1.0857 / r.snr : NAN;
                o->x = r.x; o->y = r.y;
                o->fwhm = fw;
                o->used = 1;
                o->resid = NAN;
            }
            pm_image_free(img);
        }
    }
    if (msg && len) {
        if (fails) snprintf(msg, len, _("%d imágenes con problemas; la primera: %s"), fails, first);
        else msg[0] = '\0';
    }
    return *nobs ? 0 : -1;
}

/* ---------- ajustes ---------- */

/* Resuelve A·x = b (n ≤ 6) y deja la inversa en A (para la covarianza). */
static int solve(double A[6][6], double *b, int n)
{
    double I[6][6] = { { 0 } };
    for (int i = 0; i < n; i++) I[i][i] = 1;
    for (int c = 0; c < n; c++) {
        int pv = c;
        for (int r = c + 1; r < n; r++) if (fabs(A[r][c]) > fabs(A[pv][c])) pv = r;
        if (fabs(A[pv][c]) < 1e-12) return -1;
        if (pv != c) {
            for (int j = 0; j < n; j++) {
                double t = A[c][j]; A[c][j] = A[pv][j]; A[pv][j] = t;
                t = I[c][j]; I[c][j] = I[pv][j]; I[pv][j] = t;
            }
            double t = b[c]; b[c] = b[pv]; b[pv] = t;
        }
        double d = A[c][c];
        for (int j = 0; j < n; j++) { A[c][j] /= d; I[c][j] /= d; }
        b[c] /= d;
        for (int r = 0; r < n; r++) {
            if (r == c) continue;
            double q = A[r][c];
            if (q == 0) continue;
            for (int j = 0; j < n; j++) { A[r][j] -= q * A[c][j]; I[r][j] -= q * I[c][j]; }
            b[r] -= q * b[c];
        }
    }
    memcpy(A, I, sizeof I);
    return 0;
}

static double robust_sigma(const double *r, const int *use, int n)
{
    float *t = malloc(sizeof(float) * (size_t)(n ? n : 1));
    int k = 0;
    for (int i = 0; i < n && t; i++) if (use[i]) t[k++] = (float)r[i];
    if (k < 2) { free(t); return NAN; }
    double med = pm_median_inplace(t, (size_t)k);
    for (int i = 0; i < k; i++) t[i] = (float)fabs(t[i] - med);
    double mad = 1.4826 * pm_median_inplace(t, (size_t)k);
    free(t);
    return mad;
}

int pm_sc_fit(const PmScField *f, int nf, PmScObs *o, int n, const PmScFitCfg *cfg, PmScFit *r)
{
    memset(r, 0, sizeof *r);
    r->Z = r->k = r->eps = r->k2 = r->eZ = r->ek = r->eeps = r->ek2 = r->rms = NAN;
    int use_color = cfg->color[0] != '\0';
    int fk = cfg->fit_k, fe = use_color && cfg->fit_eps, f2 = use_color && cfg->fit_k2;
    int np = 1 + fk + fe + f2;
    int *idx = malloc(sizeof(int) * (size_t)(n ? n : 1)), *use = malloc(sizeof(int) * (size_t)(n ? n : 1));
    double *y = malloc(sizeof(double) * (size_t)(n ? n : 1)), *X = malloc(sizeof(double) * (size_t)(n ? n : 1));
    double *C = malloc(sizeof(double) * (size_t)(n ? n : 1)), *w = malloc(sizeof(double) * (size_t)(n ? n : 1));
    double *res = malloc(sizeof(double) * (size_t)(n ? n : 1));
    if (!idx || !use || !y || !X || !C || !w || !res) { free(idx); free(use); free(y); free(X); free(C); free(w); free(res); return -1; }
    int m = 0;
    r->Xmin = r->cmin = INFINITY;
    r->Xmax = r->cmax = -INFINITY;
    int fields_seen = 0;
    unsigned char seenf[64] = { 0 };
    for (int i = 0; i < n; i++) {
        PmScObs *q = &o[i];
        if (strcmp(q->band, cfg->band)) continue;
        q->used = 0;
        q->resid = NAN;
        if (q->field < 0 || q->field >= nf || !f[q->field].has_cat) continue;
        const PmScCatalog *cat = &f[q->field].cat;
        int b = band_idx(cat, cfg->band);
        if (b < 0 || q->star >= cat->n) continue;
        double M = cat->s[q->star].mag[b];
        double col = use_color ? pm_sc_color(cat, &cat->s[q->star], cfg->color) : 0;
        if (!isfinite(M) || !isfinite(col) || !isfinite(q->X) || !isfinite(q->m)) continue;
        idx[m] = i;
        X[m] = q->X;
        C[m] = col;
        double e = isfinite(q->merr) ? q->merr : 0.05;
        w[m] = 1 / (e * e + 1e-4);
        /* Lo fijo pasa al lado izquierdo. */
        y[m] = q->m - M - (fk ? 0 : cfg->k_fixed * X[m]) - (use_color && !fe ? cfg->eps_fixed * col : 0)
             - (use_color && !f2 ? cfg->k2_fixed * X[m] * col : 0);
        use[m] = 1;
        if (X[m] < r->Xmin) r->Xmin = X[m];
        if (X[m] > r->Xmax) r->Xmax = X[m];
        if (col < r->cmin) r->cmin = col;
        if (col > r->cmax) r->cmax = col;
        if (q->field < 64 && !seenf[q->field]) { seenf[q->field] = 1; fields_seen++; }
        m++;
    }
    r->n = m;
    r->nfields = fields_seen;
    int ret = -1;
    if (m < np + 2) { snprintf(r->msg, sizeof r->msg, _("%s: %d mediciones con catálogo (hacen falta %d)"), cfg->band, m, np + 2); goto out; }
    if (fk && r->Xmax - r->Xmin < 0.1) {
        snprintf(r->msg, sizeof r->msg, _("%s: la masa de aire varía solo %.3f; fijá k′ o sumá observaciones más bajas"), cfg->band, r->Xmax - r->Xmin);
        goto out;
    }
    if (fe && r->cmax - r->cmin < 0.2) {
        snprintf(r->msg, sizeof r->msg, _("%s: los colores varían solo %.2f mag; fijá el término de color"), cfg->band, r->cmax - r->cmin);
        goto out;
    }
    double beta[6] = { 0 }, Cov[6][6];
    double clip = cfg->clip > 0 ? cfg->clip : 2.5;
    for (int it = 0; it < 8; it++) {
        double A[6][6] = { { 0 } }, bb[6] = { 0 };
        int nu = 0;
        for (int i = 0; i < m; i++) {
            if (!use[i]) continue;
            double row[4];
            int c = 0;
            row[c++] = 1;
            if (fk) row[c++] = X[i];
            if (fe) row[c++] = C[i];
            if (f2) row[c++] = X[i] * C[i];
            for (int a = 0; a < np; a++) {
                bb[a] += w[i] * row[a] * y[i];
                for (int b2 = 0; b2 < np; b2++) A[a][b2] += w[i] * row[a] * row[b2];
            }
            nu++;
        }
        if (nu < np + 1 || solve(A, bb, np)) { snprintf(r->msg, sizeof r->msg, _("%s: sistema degenerado"), cfg->band); goto out; }
        memcpy(beta, bb, sizeof beta);
        memcpy(Cov, A, sizeof Cov);
        for (int i = 0; i < m; i++) {
            int c = 0;
            double mod = beta[c++];
            if (fk) mod += beta[c++] * X[i];
            if (fe) mod += beta[c++] * C[i];
            if (f2) mod += beta[c++] * X[i] * C[i];
            res[i] = y[i] - mod;
        }
        double s = robust_sigma(res, use, m);
        if (!(s > 0.005)) s = 0.005;
        int changed = 0, nkeep = 0;
        for (int i = 0; i < m; i++) nkeep += use[i];
        for (int i = 0; i < m; i++) {
            double e = 1 / sqrt(w[i]);
            int u = fabs(res[i]) <= clip * sqrt(s * s + e * e * 0.25);
            if (u != use[i] && (u || nkeep > np + 2)) { use[i] = u; changed = 1; nkeep += u ? 1 : -1; }
        }
        if (!changed) break;
    }
    /* Estadística final. */
    double chi = 0, sr = 0;
    int nu = 0;
    for (int i = 0; i < m; i++) {
        o[idx[i]].resid = res[i];
        o[idx[i]].used = use[i];
        if (!use[i]) continue;
        chi += w[i] * res[i] * res[i];
        sr += res[i] * res[i];
        nu++;
    }
    r->nused = nu;
    r->rms = sqrt(sr / (nu > np ? nu - np : 1));
    r->chi2 = nu > np ? chi / (nu - np) : NAN;
    double sc = isfinite(r->chi2) && r->chi2 > 1 ? sqrt(r->chi2) : 1;
    int c = 0;
    r->Z = beta[c]; r->eZ = sqrt(Cov[c][c]) * sc; c++;
    if (fk) { r->k = beta[c]; r->ek = sqrt(Cov[c][c]) * sc; c++; } else { r->k = cfg->k_fixed; r->ek = 0; }
    if (fe) { r->eps = beta[c]; r->eeps = sqrt(Cov[c][c]) * sc; c++; } else { r->eps = use_color ? cfg->eps_fixed : 0; r->eeps = 0; }
    if (f2) { r->k2 = beta[c]; r->ek2 = sqrt(Cov[c][c]) * sc; c++; } else { r->k2 = use_color ? cfg->k2_fixed : 0; r->ek2 = 0; }
    {
        /* estrellas distintas */
        int ns = 0;
        for (int i = 0; i < m; i++) {
            int dup = 0;
            for (int j = 0; j < i && !dup; j++)
                if (o[idx[j]].field == o[idx[i]].field && o[idx[j]].star == o[idx[i]].star) dup = 1;
            ns += !dup;
        }
        r->nstars = ns;
    }
    r->ok = 1;
    ret = 0;
out:
    free(idx); free(use); free(y); free(X); free(C); free(w); free(res);
    return ret;
}

int pm_sc_bouguer(PmScObs *o, int n, const char *band, double clip, PmScFit *r)
{
    memset(r, 0, sizeof *r);
    r->Z = r->eps = r->k2 = NAN;
    r->bouguer = 1;
    r->k = r->ek = r->rms = NAN;
    int *sel = malloc(sizeof(int) * (size_t)(n ? n : 1));
    if (!sel) return -1;
    int m = 0;
    r->Xmin = INFINITY; r->Xmax = -INFINITY;
    for (int i = 0; i < n; i++)
        if (!strcmp(o[i].band, band) && isfinite(o[i].X) && isfinite(o[i].m)) {
            sel[m++] = i;
            o[i].used = 1;
            if (o[i].X < r->Xmin) r->Xmin = o[i].X;
            if (o[i].X > r->Xmax) r->Xmax = o[i].X;
        }
    r->n = m;
    if (m < 4 || r->Xmax - r->Xmin < 0.1) {
        snprintf(r->msg, sizeof r->msg, "%s: %s", band, m < 4 ? _("pocas mediciones") : _("la masa de aire casi no varía"));
        free(sel);
        return -1;
    }
    double k = 0;
    double *res = malloc(sizeof(double) * (size_t)m);
    int *use = malloc(sizeof(int) * (size_t)m);
    for (int i = 0; i < m; i++) use[i] = 1;
    double sw2 = 0;
    for (int it = 0; it < 8; it++) {
        /* Medias pesadas por estrella (campo + estrella). */
        double num = 0, den = 0;
        for (int i = 0; i < m; i++) {
            if (!use[i]) continue;
            PmScObs *a = &o[sel[i]];
            double sw = 0, sx = 0, sm = 0;
            for (int j = 0; j < m; j++) {
                if (!use[j]) continue;
                PmScObs *b = &o[sel[j]];
                if (b->field != a->field || b->star != a->star) continue;
                double e = isfinite(b->merr) ? b->merr : 0.05, wt = 1 / (e * e + 1e-4);
                sw += wt; sx += wt * b->X; sm += wt * b->m;
            }
            double e = isfinite(a->merr) ? a->merr : 0.05, wt = 1 / (e * e + 1e-4);
            double dx = a->X - sx / sw, dm = a->m - sm / sw;
            num += wt * dx * dm;
            den += wt * dx * dx;
        }
        if (!(den > 0)) { snprintf(r->msg, sizeof r->msg, _("%s: ninguna estrella a dos alturas distintas"), band); goto fail; }
        k = num / den;
        sw2 = den;
        /* Residuos. */
        for (int i = 0; i < m; i++) {
            PmScObs *a = &o[sel[i]];
            double sw = 0, sr = 0;
            for (int j = 0; j < m; j++) {
                PmScObs *b = &o[sel[j]];
                if (!use[j] || b->field != a->field || b->star != a->star) continue;
                double e = isfinite(b->merr) ? b->merr : 0.05, wt = 1 / (e * e + 1e-4);
                sw += wt;
                sr += wt * (b->m - k * b->X);
            }
            res[i] = sw > 0 ? (a->m - k * a->X) - sr / sw : NAN;
        }
        double s = robust_sigma(res, use, m);
        if (!(s > 0.003)) s = 0.003;
        int changed = 0;
        for (int i = 0; i < m; i++) {
            int u = isfinite(res[i]) && fabs(res[i]) <= (clip > 0 ? clip : 2.5) * s;
            if (u != use[i]) { use[i] = u; changed = 1; }
        }
        if (!changed) break;
    }
    {
        double sr = 0;
        int nu = 0, nst = 0;
        for (int i = 0; i < m; i++) {
            o[sel[i]].used = use[i];
            o[sel[i]].resid = res[i];
            if (use[i] && isfinite(res[i])) { sr += res[i] * res[i]; nu++; }
        }
        for (int i = 0; i < m; i++) {
            int dup = 0;
            for (int j = 0; j < i && !dup; j++)
                if (o[sel[j]].field == o[sel[i]].field && o[sel[j]].star == o[sel[i]].star) dup = 1;
            nst += !dup;
        }
        int dof = nu - nst - 1;
        r->nused = nu;
        r->nstars = nst;
        r->rms = dof > 0 ? sqrt(sr / dof) : NAN;
        r->k = k;
        r->ek = isfinite(r->rms) ? r->rms / sqrt(sw2) * sqrt(sw2 / (sw2 > 0 ? sw2 : 1)) : NAN;
        /* σ_k = σ / sqrt(Σ (X − X̄)²) con el σ medido (los pesos ya están en sw2). */
        {
            double sxx = 0;
            for (int i = 0; i < m; i++) {
                if (!use[i]) continue;
                PmScObs *a = &o[sel[i]];
                double sx = 0;
                int c = 0;
                for (int j = 0; j < m; j++) {
                    PmScObs *bq = &o[sel[j]];
                    if (use[j] && bq->field == a->field && bq->star == a->star) { sx += bq->X; c++; }
                }
                double dx = a->X - sx / c;
                sxx += dx * dx;
            }
            r->ek = sxx > 0 && isfinite(r->rms) ? r->rms / sqrt(sxx) : NAN;
        }
        r->ok = 1;
    }
    free(res); free(use); free(sel);
    return 0;
fail:
    free(res); free(use); free(sel);
    return -1;
}

/* ---------- inversión ---------- */

int pm_sc_invert(const PmScField *f, int nf, const PmScObs *o, int n, const PmScFitCfg *cfg,
                 const PmScFit *fit, int nb, PmScStd **out, int *nout)
{
    *out = NULL;
    *nout = 0;
    int cap = 0;
    for (int fi = 0; fi < nf; fi++) {
        const PmScCatalog *cat = &f[fi].cat;
        for (int s = 0; s < cat->n; s++) {
            /* Promedio de (m − Z − k·X) y de X por banda. */
            double yb[PM_SC_MAXB], Xb[PM_SC_MAXB];
            int have[PM_SC_MAXB] = { 0 }, any = 0;
            for (int b = 0; b < nb; b++) {
                double sw = 0, sy = 0, sx = 0;
                if (!fit[b].ok || isnan(fit[b].Z)) { yb[b] = NAN; continue; }
                for (int i = 0; i < n; i++) {
                    const PmScObs *q = &o[i];
                    if (q->field != fi || q->star != s || strcmp(q->band, cfg[b].band) || !isfinite(q->X)) continue;
                    double e = isfinite(q->merr) ? q->merr : 0.05, wt = 1 / (e * e + 1e-4);
                    sw += wt;
                    sy += wt * (q->m - fit[b].Z - fit[b].k * q->X);
                    sx += wt * q->X;
                }
                if (sw > 0) { yb[b] = sy / sw; Xb[b] = sx / sw; have[b] = 1; any = 1; }
                else yb[b] = NAN;
            }
            if (!any) continue;
            /* M_b + (ε_b + k″_b·X_b)·(M_A − M_B) = y_b; si A o B no se observó, se usa el color del catálogo. */
            int map[PM_SC_MAXB], nu = 0;
            for (int b = 0; b < nb; b++) map[b] = have[b] ? nu++ : -1;
            double A[6][6] = { { 0 } }, rhs[6] = { 0 };
            if (nu > 6) continue;
            for (int b = 0; b < nb; b++) {
                if (!have[b]) continue;
                int r = map[b];
                A[r][r] = 1;
                rhs[r] = yb[b];
                if (!cfg[b].color[0]) continue;
                double e = fit[b].eps + fit[b].k2 * Xb[b];
                char a[16], bn[16];
                const char *d = strchr(cfg[b].color + 1, '-');
                if (!d) continue;
                snprintf(a, sizeof a, "%.*s", (int)(d - cfg[b].color), cfg[b].color);
                snprintf(bn, sizeof bn, "%s", d + 1);
                int ia = -1, ib = -1;
                for (int q = 0; q < nb; q++) {
                    if (!strcasecmp(cfg[q].band, a)) ia = q;
                    if (!strcasecmp(cfg[q].band, bn)) ib = q;
                }
                if (ia >= 0 && ib >= 0 && have[ia] && have[ib]) {
                    A[r][map[ia]] += e;
                    A[r][map[ib]] -= e;
                } else {
                    double cc = f[fi].has_cat ? pm_sc_color(cat, &cat->s[s], cfg[b].color) : NAN;
                    if (!isfinite(cc)) { rhs[r] = NAN; continue; }
                    rhs[r] -= e * cc;
                }
            }
            if (solve(A, rhs, nu)) continue;
            if (*nout == cap) {
                cap = cap ? 2 * cap : 64;
                PmScStd *ns = realloc(*out, sizeof(PmScStd) * (size_t)cap);
                if (!ns) return -1;
                *out = ns;
            }
            PmScStd *R = &(*out)[(*nout)++];
            R->field = fi;
            R->star = s;
            for (int b = 0; b < PM_SC_MAXB; b++) { R->M[b] = NAN; R->cat[b] = NAN; }
            for (int b = 0; b < nb; b++) {
                if (have[b]) R->M[b] = rhs[map[b]];
                int ci = f[fi].has_cat ? band_idx(cat, cfg[b].band) : -1;
                if (ci >= 0) R->cat[b] = cat->s[s].mag[ci];
            }
        }
    }
    return 0;
}
