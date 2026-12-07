/* Photometria — cúmulos estelares (ver cmd.h).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "cmd.h"
#include "header.h"
#include "phot.h"
#include "seeing.h"
#include "stats.h"
#include "gettext.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

int pm_cmd_band_from_filter(const char *f)
{
    if (!f) return -1;
    char t[32];
    int k = 0;
    for (; *f && k < 31; f++) if (!isspace((unsigned char)*f)) t[k++] = (char)tolower((unsigned char)*f);
    t[k] = '\0';
    if (!strcmp(t, "b") || !strncmp(t, "blue", 4) || !strncmp(t, "azul", 4) || !strcmp(t, "johnsonb") || !strcmp(t, "bj")) return 0;
    if (!strcmp(t, "v") || !strncmp(t, "green", 5) || !strncmp(t, "verde", 5) || !strcmp(t, "g") || !strcmp(t, "johnsonv")) return 1;
    if (!strcmp(t, "r") || !strncmp(t, "red", 3) || !strncmp(t, "rojo", 4) || !strcmp(t, "rc") || !strcmp(t, "cousinsr")) return 2;
    if (!strcmp(t, "i") || !strcmp(t, "ic") || !strcmp(t, "cousinsi")) return 3;
    if (!strcmp(t, "l") || !strncmp(t, "clear", 5) || !strncmp(t, "lum", 3) || !strcmp(t, "c")) return 4;
    return -1;
}

const char *pm_cmd_band_name(int b)
{
    static const char *const n[] = { "B", "V", "R", "I", "L" };
    return b >= 0 && b < 5 ? n[b] : "?";
}

void pm_cmd_defaults(PmCmdParams *p)
{
    p->ap = 1.5;
    p->nsigma = 5;
    p->crowd = 3;
    p->max_stars = 20000;
    p->satlevel = 0;
}

void pm_cmd_free(PmCmd *r)
{
    free(r->st);
    memset(r, 0, sizeof *r);
}

static double img_fwhm(const PmImage *img)
{
    PmSeeingParams sp;
    pm_seeing_defaults(&sp);
    sp.max_stars = 60;
    PmSeeingResult sr;
    char msg[200];
    double f = NAN;
    if (pm_seeing_measure(img, 0, &sp, &sr, msg, sizeof msg) == 0) {
        f = isfinite(sr.fwhm_stack) ? sr.fwhm_stack : sr.fwhm_median;
        pm_seeing_free(&sr);
    }
    return isfinite(f) && f > 0.8 ? f : 3;
}

static double sat_level(const PmImage *img, double given)
{
    if (given > 0) return given;
    PmStats st;
    pm_stats_image(img, 0, &st);
    size_t nt = 0, N = (size_t)img->w * img->h;
    for (size_t q = 0; q < N; q++) if (img->data[q] >= 0.97 * st.max) nt++;
    return nt >= 10 ? 0.9 * st.max : INFINITY;
}

static int cmp_flux(const void *a, const void *b)
{
    double x = ((const PmStar *)a)->flux, y = ((const PmStar *)b)->flux;
    return (x < y) - (x > y);
}

int pm_cmd_measure(PmImage *const *imgs, const int *band, int nimg, int ref, const PmCmdParams *p,
                   PmCmd *r, char *msg, size_t len)
{
    memset(r, 0, sizeof *r);
    if (msg && len) msg[0] = '\0';
    if (nimg < 1 || nimg > PM_CMD_NB || ref < 0 || ref >= nimg) { snprintf(msg, len, "%s", _("Faltan imágenes.")); return -1; }
    for (int k = 0; k < PM_CMD_NB; k++) { r->band[k] = -1; pm_xform_identity(&r->xf[k]); }
    r->nimg = nimg;
    for (int k = 0; k < nimg; k++) r->band[k] = band[k];
    const PmImage *R = imgs[ref];
    int cap = p->max_stars > 0 ? p->max_stars : 20000;
    PmStar *det = malloc(sizeof(PmStar) * (size_t)cap);
    if (!det) { snprintf(msg, len, "%s", _("Sin memoria.")); return -1; }
    int nd = pm_detect_stars(R, 0, p->nsigma, det, cap);
    if (nd < 10) { free(det); snprintf(msg, len, _("Muy pocas estrellas en la referencia (%d)."), nd); return -1; }
    /* alinear cada imagen con la referencia (transformación imagen → referencia) */
    PmStar *tmp = malloc(sizeof(PmStar) * 400);
    for (int k = 0; k < nimg; k++) {
        r->fwhm[k] = img_fwhm(imgs[k]);
        if (k == ref) { r->nmatch[k] = nd; continue; }
        int ns = pm_detect_stars(imgs[k], 0, p->nsigma, tmp, 400);
        double rms;
        if (pm_match_stars(det, nd < 400 ? nd : 400, tmp, ns, &r->xf[k], &r->nmatch[k], &rms) != 0) {
            snprintf(msg, len, _("No se pudo alinear la imagen %s con la referencia."), pm_cmd_band_name(band[k]));
            free(tmp); free(det);
            return -1;
        }
    }
    free(tmp);
    qsort(det, (size_t)nd, sizeof *det, cmp_flux);
    r->st = calloc((size_t)nd, sizeof(PmCmdStar));
    if (!r->st) { free(det); snprintf(msg, len, "%s", _("Sin memoria.")); return -1; }
    double satl[PM_CMD_NB], inv[PM_CMD_NB][6];
    for (int k = 0; k < nimg; k++) {
        satl[k] = sat_level(imgs[k], p->satlevel);
        PmXform iv;
        pm_xform_invert(&r->xf[k], &iv);
        inv[k][0] = iv.a; inv[k][1] = iv.b; inv[k][2] = iv.c; inv[k][3] = iv.d; inv[k][4] = iv.e; inv[k][5] = iv.f;
    }
    double fref = r->fwhm[ref];
    for (int i = 0; i < nd; i++) {
        PmCmdStar *s = &r->st[r->n];
        s->x = det[i].x; s->y = det[i].y; s->cat = -1;
        /* amontonada: una vecina que aporte más del 10 % de su luz a menos de crowd·FWHM */
        for (int j = 0; j < nd; j++)
            if (j != i && det[j].flux > 0.1 * det[i].flux && hypot(det[j].x - s->x, det[j].y - s->y) < p->crowd * fref) { s->crowded = 1; break; }
        int any = 0;
        for (int k = 0; k < PM_CMD_NB; k++) { s->inst[k] = s->err[k] = s->cal[k] = NAN; }
        for (int k = 0; k < nimg; k++) {
            const PmImage *im = imgs[k];
            double x = s->x, y = s->y;
            if (k != ref) {
                PmXform iv = { inv[k][0], inv[k][1], inv[k][2], inv[k][3], inv[k][4], inv[k][5] };
                pm_xform_apply(&iv, s->x, s->y, &x, &y);
            }
            double f = r->fwhm[k];
            if (x < 3 * f || y < 3 * f || x > im->w - 3 * f || y > im->h - 3 * f) continue;
            PmPhotParams pp;
            pm_phot_defaults(&pp);
            pm_phot_from_header(&pp, im->hdr);
            pp.r_ap = p->ap * f;
            pp.r_in = fmax(3 * f, pp.r_ap + 2);
            pp.r_out = pp.r_in + fmax(2 * f, 4);
            pp.recenter = 0;
            pp.saturation = satl[k];
            PmPhotResult pr;
            pm_phot_measure(im, 0, x, y, &pp, &pr);
            if (!pr.ok || !isfinite(pr.mag)) continue;
            s->inst[band[k]] = pr.mag;
            s->err[band[k]] = pr.mag_err;
            if (pr.n_saturated > 0) s->saturated = 1;
            any = 1;
        }
        if (any) r->n++;
    }
    free(det);
    r->color_a = 0;
    r->color_b = 1;
    pm_cmd_center(r, R->w, R->h);
    return 0;
}

/* ---------- calibración ---------- */

/* Resuelve el color calibrado de una estrella con su color instrumental:
 * a_inst − b_inst = c + (zpA − zpB) + (kA − kB)·c. */
static void apply_cal(PmCmd *r)
{
    int a = r->color_a, b = r->color_b;
    for (int i = 0; i < r->n; i++) {
        PmCmdStar *s = &r->st[i];
        double c = NAN;
        if (r->calibrated[a] && r->calibrated[b] && isfinite(s->inst[a]) && isfinite(s->inst[b]))
            c = (s->inst[a] - s->inst[b] - (r->zp[a] - r->zp[b])) / (1 + r->kcol[a] - r->kcol[b]);
        for (int k = 0; k < PM_CMD_NB; k++) {
            s->cal[k] = NAN;
            if (!r->calibrated[k] || !isfinite(s->inst[k])) continue;
            if (isfinite(c)) s->cal[k] = s->inst[k] - r->zp[k] - r->kcol[k] * c;
            else if (r->kcol[k] == 0) s->cal[k] = s->inst[k] - r->zp[k];
        }
    }
}

int pm_cmd_calibrate(PmCmd *r, const PmCmdCat *cat, int ncat, int ca, int cb, double tol, int use_color_term,
                     char *msg, size_t len)
{
    if (msg && len) msg[0] = '\0';
    r->color_a = ca;
    r->color_b = cb;
    for (int i = 0; i < r->n; i++) r->st[i].cat = -1;
    /* emparejado: la estrella más cercana a cada una del catálogo */
    for (int j = 0; j < ncat; j++) {
        int best = -1;
        double bd = tol;
        for (int i = 0; i < r->n; i++) {
            double d = hypot(r->st[i].x - cat[j].x, r->st[i].y - cat[j].y);
            if (d < bd) { bd = d; best = i; }
        }
        if (best >= 0 && r->st[best].cat < 0) r->st[best].cat = j;
    }
    int any = 0;
    char report[600] = "";
    for (int k = 0; k < PM_CMD_NB; k++) {
        r->calibrated[k] = 0;
        r->zp[k] = r->zp_err[k] = r->kcol[k] = 0;
        r->ncal[k] = 0;
        double *x = malloc(sizeof(double) * (size_t)(r->n + 1)), *y = malloc(sizeof(double) * (size_t)(r->n + 1));
        int *use = malloc(sizeof(int) * (size_t)(r->n + 1));
        int n = 0;
        for (int i = 0; i < r->n; i++) {
            const PmCmdStar *s = &r->st[i];
            /* solo las que miden bien: sin vecinas, sin saturar y con error < 0.05 mag */
            if (s->cat < 0 || s->saturated || s->crowded || !isfinite(s->inst[k]) || !(s->err[k] < 0.05)) continue;
            const PmCmdCat *c = &cat[s->cat];
            double col = c->mag[ca] - c->mag[cb];
            if (!isfinite(c->mag[k]) || (use_color_term && !isfinite(col))) continue;
            x[n] = use_color_term ? col : 0;
            y[n] = s->inst[k] - c->mag[k];
            use[n] = 1;
            n++;
        }
        if (n >= (use_color_term ? 4 : 2)) {
            double zp = 0, kk = 0, sig = 0;
            /* arranque robusto: mediana y MAD, así las mezclas con vecinas no tiran del ajuste */
            {
                float *t = malloc(sizeof(float) * (size_t)n);
                for (int i = 0; i < n; i++) t[i] = (float)y[i];
                double med = pm_median_inplace(t, (size_t)n);
                for (int i = 0; i < n; i++) t[i] = (float)fabs(y[i] - med);
                double mad = 1.4826 * pm_median_inplace(t, (size_t)n);
                free(t);
                for (int i = 0; i < n; i++) use[i] = fabs(y[i] - med) < fmax(3 * mad, 0.1);
            }
            for (int it = 0; it < 5; it++) {
                double S = 0, Sx = 0, Sy = 0, Sxx = 0, Sxy = 0;
                for (int i = 0; i < n; i++) if (use[i]) { S++; Sx += x[i]; Sy += y[i]; Sxx += x[i] * x[i]; Sxy += x[i] * y[i]; }
                double det = S * Sxx - Sx * Sx;
                if (use_color_term && det > 1e-9 && S >= 4) { kk = (S * Sxy - Sx * Sy) / det; zp = (Sy - kk * Sx) / S; }
                else { kk = 0; zp = S > 0 ? Sy / S : NAN; }
                double s2 = 0;
                int m = 0;
                for (int i = 0; i < n; i++) if (use[i]) { double e = y[i] - zp - kk * x[i]; s2 += e * e; m++; }
                sig = m > 2 ? sqrt(s2 / (m - 2)) : 0.05;
                int ch = 0;
                for (int i = 0; i < n; i++) {
                    int u = fabs(y[i] - zp - kk * x[i]) < fmax(2.5 * sig, 0.03);
                    if (u != use[i]) { use[i] = u; ch = 1; }
                }
                if (!ch) break;
            }
            int m = 0;
            for (int i = 0; i < n; i++) m += use[i];
            r->zp[k] = zp;
            r->kcol[k] = kk;
            r->zp_err[k] = m > 0 ? sig / sqrt(m) : NAN;
            r->ncal[k] = m;
            r->calibrated[k] = isfinite(zp);
            any |= r->calibrated[k];
            size_t L = strlen(report);
            snprintf(report + L, sizeof report - L, "%s%s: zp %.3f ± %.3f, k %+.3f (%d, σ %.3f)", L ? "; " : "",
                     pm_cmd_band_name(k), zp, r->zp_err[k], kk, m, sig);
        }
        free(x); free(y); free(use);
    }
    if (!any) { snprintf(msg, len, "%s", _("Ninguna estrella del catálogo coincide con las medidas (¿el catálogo está en x, y de la referencia?).")); return -1; }
    apply_cal(r);
    snprintf(msg, len, "%s", report);
    return 0;
}

/* ---------- centro y perfil de King ---------- */

/* Las estrellas débiles se pierden en el centro (encimadas): para el centro
 * y el perfil se usan las más brillantes (la lista está ordenada por flujo
 * al detectar). */
#define BRIGHT_N 2500

void pm_cmd_center(PmCmd *r, int w, int h)
{
    int nuse = r->n < BRIGHT_N ? r->n : BRIGHT_N;
    /* densidad en una grilla de 32 px suavizada; centro = máximo refinado
     * con el promedio de las posiciones a menos de 1/8 del campo */
    int g = 32, gw = w / g + 1, gh = h / g + 1;
    double *d = calloc((size_t)gw * gh, sizeof(double));
    if (!d || r->n == 0) { free(d); r->cx = w / 2.0; r->cy = h / 2.0; return; }
    for (int i = 0; i < nuse; i++) {
        int gx = (int)(r->st[i].x / g), gy = (int)(r->st[i].y / g);
        if (gx >= 0 && gy >= 0 && gx < gw && gy < gh) d[(size_t)gy * gw + gx] += 1;
    }
    double best = -1;
    int bx = gw / 2, by = gh / 2;
    for (int y = 1; y < gh - 1; y++)
        for (int x = 1; x < gw - 1; x++) {
            double s = 0;
            for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) s += d[(size_t)(y + j) * gw + x + i];
            if (s > best) { best = s; bx = x; by = y; }
        }
    free(d);
    double cx = (bx + 0.5) * g, cy = (by + 0.5) * g, rad = 0.125 * hypot(w, h);
    for (int it = 0; it < 10; it++) {
        double sx = 0, sy = 0;
        int n = 0;
        for (int i = 0; i < nuse; i++)
            if (hypot(r->st[i].x - cx, r->st[i].y - cy) < rad) { sx += r->st[i].x; sy += r->st[i].y; n++; }
        if (!n) break;
        double nx = sx / n, ny = sy / n;
        if (hypot(nx - cx, ny - cy) < 0.5) { cx = nx; cy = ny; break; }
        cx = nx; cy = ny;
    }
    r->cx = cx;
    r->cy = cy;
    for (int i = 0; i < r->n; i++) r->st[i].r = hypot(r->st[i].x - cx, r->st[i].y - cy);
}

double pm_king_eval(const PmKing *k, double r)
{
    double a = 1 / sqrt(1 + (r / k->rc) * (r / k->rc));
    double b = isfinite(k->rt) ? 1 / sqrt(1 + (k->rt / k->rc) * (k->rt / k->rc)) : 0;
    double v = r < (isfinite(k->rt) ? k->rt : INFINITY) ? a - b : 0;
    return k->k * v * v + k->bg;
}

/* fracción del anillo [r0, r1) que cae dentro de la imagen (muestreo) */
static double ring_area(double cx, double cy, double r0, double r1, int w, int h)
{
    int n = 0, in = 0;
    for (int a = 0; a < 360; a += 2)
        for (int q = 0; q < 8; q++) {
            double r = r0 + (r1 - r0) * (q + 0.5) / 8, t = a * M_PI / 180;
            double x = cx + r * cos(t), y = cy + r * sin(t);
            n++;
            if (x >= 0 && y >= 0 && x < w && y < h) in++;
        }
    return M_PI * (r1 * r1 - r0 * r0) * in / n;
}

static double king_chi2(const PmKing *k, const double *p)
{
    PmKing t = *k;
    t.k = p[0]; t.rc = p[1]; t.bg = p[2]; t.rt = p[3];
    if (!(t.rc > 0) || !(t.k > 0)) return INFINITY;
    double s = 0;
    for (int i = 0; i < k->nb; i++) {
        if (!(k->err[i] > 0)) continue;
        double e = (k->dens[i] - pm_king_eval(&t, k->r[i])) / k->err[i];
        s += e * e;
    }
    return s;
}

/* Nelder-Mead chico (3 o 4 parámetros) */
static void simplex(PmKing *k, double *p, int np)
{
    double v[5][4], f[5];
    for (int i = 0; i <= np; i++) {
        for (int j = 0; j < 4; j++) v[i][j] = p[j];
        if (i) v[i][i - 1] *= 1.3;
        if (i && v[i][i - 1] == 0) v[i][i - 1] = 0.1;
        f[i] = king_chi2(k, v[i]);
    }
    for (int it = 0; it < 3000; it++) {
        int hi = 0, lo = 0;
        for (int i = 1; i <= np; i++) { if (f[i] > f[hi]) hi = i; if (f[i] < f[lo]) lo = i; }
        int sh = lo;
        for (int i = 0; i <= np; i++) if (i != hi && f[i] > f[sh]) sh = i;
        if (fabs(f[hi] - f[lo]) < 1e-9 * (fabs(f[lo]) + 1e-9)) break;
        /* los parámetros que no se ajustan (j ≥ np) quedan fijos: rt puede ser ∞ */
        double c[4] = { 0 }, xr[4], xe[4];
        for (int j = np; j < 4; j++) c[j] = xr[j] = xe[j] = v[0][j];
        for (int i = 0; i <= np; i++) if (i != hi) for (int j = 0; j < np; j++) c[j] += v[i][j] / np;
        for (int j = 0; j < np; j++) xr[j] = c[j] + (c[j] - v[hi][j]);
        double fr = king_chi2(k, xr);
        if (fr < f[lo]) {
            for (int j = 0; j < np; j++) xe[j] = c[j] + 2 * (c[j] - v[hi][j]);
            double fe = king_chi2(k, xe);
            if (fe < fr) { memcpy(v[hi], xe, sizeof xe); f[hi] = fe; } else { memcpy(v[hi], xr, sizeof xr); f[hi] = fr; }
        } else if (fr < f[sh]) { memcpy(v[hi], xr, sizeof xr); f[hi] = fr; }
        else {
            for (int j = 0; j < np; j++) xe[j] = c[j] + 0.5 * (v[hi][j] - c[j]);
            double fc = king_chi2(k, xe);
            if (fc < f[hi]) { memcpy(v[hi], xe, sizeof xe); f[hi] = fc; }
            else for (int i = 0; i <= np; i++) if (i != lo) { for (int j = 0; j < np; j++) v[i][j] = v[lo][j] + 0.5 * (v[i][j] - v[lo][j]); f[i] = king_chi2(k, v[i]); }
        }
    }
    int lo = 0;
    for (int i = 1; i <= np; i++) if (f[i] < f[lo]) lo = i;
    memcpy(p, v[lo], sizeof(double) * 4);
}

int pm_cmd_king(const PmCmd *r, int w, int h, double maglim, int band, int nbins, PmKing *k)
{
    memset(k, 0, sizeof *k);
    k->k = k->rc = k->rt = k->bg = k->rc_err = NAN;
    if (nbins < 4) nbins = 4;
    if (nbins > 64) nbins = 64;
    double rmax = 0;
    for (int q = 0; q < 4; q++) rmax = fmax(rmax, hypot((q % 2 ? w : 0) - r->cx, (q / 2 ? h : 0) - r->cy));
    /* anillos de ancho que crece (más puntos en el centro) */
    for (int b = 0; b < nbins; b++) {
        double r0 = rmax * pow((double)b / nbins, 1.5), r1 = rmax * pow((double)(b + 1) / nbins, 1.5);
        double area = ring_area(r->cx, r->cy, r0, r1, w, h);
        int n = 0;
        for (int i = 0; i < r->n; i++) {
            const PmCmdStar *s = &r->st[i];
            double m = isfinite(s->cal[band]) ? s->cal[band] : s->inst[band];
            if (isfinite(maglim) && !(m <= maglim)) continue;
            if (!isfinite(maglim) && (i >= BRIGHT_N || !isfinite(m))) continue;
            if (s->r >= r0 && s->r < r1) n++;
        }
        if (area < 20) continue;
        k->r[k->nb] = 0.5 * (r0 + r1);
        k->dens[k->nb] = n / area;
        k->err[k->nb] = sqrt(n > 0 ? n : 1) / area;
        k->nb++;
    }
    if (k->nb < 5) return -1;
    /* arranque: fondo = lo más bajo afuera, k = centro − fondo, rc donde baja a la mitad */
    double bg = k->dens[k->nb - 1], top = k->dens[0], rc = k->r[k->nb - 1] / 4;
    for (int i = 0; i < k->nb; i++) if (k->dens[i] - bg < 0.5 * (top - bg)) { rc = k->r[i]; break; }
    double p[4] = { fmax(top - bg, 1e-9), rc, bg, INFINITY };
    simplex(k, p, 3);
    /* con rt libre, si el campo lo permite */
    double chi3 = king_chi2(k, p);
    double q[4] = { p[0], p[1], p[2], 3 * rmax };
    simplex(k, q, 4);
    double chi4 = king_chi2(k, q);
    /* rt libre si mejora el ajuste; más allá de la mitad del campo es una extrapolación (rt_free = 2) */
    if (isfinite(q[3]) && q[3] > q[1] && chi4 < chi3 - 4) { memcpy(p, q, sizeof q); k->rt_free = q[3] < 0.5 * rmax ? 1 : 2; }
    k->k = p[0]; k->rc = p[1]; k->bg = p[2]; k->rt = p[3];
    /* error de rc por la curvatura de χ² */
    double c0 = king_chi2(k, p), dr = 0.05 * p[1], pp[4], pm_[4];
    memcpy(pp, p, sizeof pp); memcpy(pm_, p, sizeof pm_);
    pp[1] += dr; pm_[1] -= dr;
    double curv = (king_chi2(k, pp) - 2 * c0 + king_chi2(k, pm_)) / (dr * dr);
    k->rc_err = curv > 0 ? sqrt(2 / curv) : NAN;
    return 0;
}
