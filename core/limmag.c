/* Photometria — análisis de magnitud límite.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "limmag.h"
#include "filter.h"
#include "phot.h"
#include "seeing.h"
#include "stats.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pm_limmag_defaults(PmLimParams *p)
{
    memset(p, 0, sizeof *p);
    p->k_ap = 1.5;
    p->nsigma = 4;
    p->snr_min = 3;
    p->snr_lim = 5;
    p->bin = 0.25;
    p->slope_fixed = 0.35;
    p->zp_ref = p->r_ref = NAN;
}

void pm_limmag_free(PmLimResult *r)
{
    free(r->s);
    free(r->cnt);
    free(r->cum);
    free(r->model);
    free(r->snr_med);
    memset(r, 0, sizeof *r);
}

static double median_d(double *v, int n)
{
    if (n <= 0) return NAN;
    float *t = malloc(sizeof(float) * (size_t)n);
    if (!t) return NAN;
    for (int i = 0; i < n; i++) t[i] = (float)v[i];
    double m = pm_median_inplace(t, (size_t)n);
    free(t);
    return m;
}

typedef struct { double x, y, v; } Peak;

static int cmp_peak(const void *a, const void *b)
{
    double x = ((const Peak *)a)->v, y = ((const Peak *)b)->v;
    return x > y ? -1 : x < y;
}

/* Máximos locales de la imagen filtrada por encima del umbral, con posición
 * subpíxel por parábola y fusión de los que están a menos de 0.8 FWHM. */
static Peak *find_peaks(const float *s, int w, int h, double thr, double fwhm, int border, int *np)
{
    int cap = 1024, n = 0;
    Peak *pk = malloc(sizeof(Peak) * (size_t)cap);
    if (!pk) { *np = 0; return NULL; }
    for (int y = border; y < h - border; y++)
        for (int x = border; x < w - border; x++) {
            float v = s[(size_t)y * w + x];
            if (!(v > thr)) continue;
            int ismax = 1;
            for (int j = -1; j <= 1 && ismax; j++)
                for (int i = -1; i <= 1; i++) {
                    if (!i && !j) continue;
                    float u = s[(size_t)(y + j) * w + x + i];
                    if (u > v || (u == v && (j < 0 || (j == 0 && i < 0)))) { ismax = 0; break; }
                }
            if (!ismax) continue;
            double l = s[(size_t)y * w + x - 1], r = s[(size_t)y * w + x + 1];
            double d = s[(size_t)(y - 1) * w + x], u = s[(size_t)(y + 1) * w + x];
            double dx = (l - 2 * v + r) < 0 ? 0.5 * (l - r) / (l - 2 * v + r) : 0;
            double dy = (d - 2 * v + u) < 0 ? 0.5 * (d - u) / (d - 2 * v + u) : 0;
            if (fabs(dx) > 0.5) dx = 0;
            if (fabs(dy) > 0.5) dy = 0;
            if (n == cap) {
                if (cap >= 200000) continue;   /* no tiene sentido seguir: es ruido */
                cap *= 2;
                Peak *q = realloc(pk, sizeof(Peak) * (size_t)cap);
                if (!q) break;
                pk = q;
            }
            pk[n].x = x + 0.5 + dx;
            pk[n].y = y + 0.5 + dy;
            pk[n].v = v;
            n++;
        }
    qsort(pk, (size_t)n, sizeof *pk, cmp_peak);
    /* Fusión: se queda la más brillante. Grilla para que sea O(n). */
    double md = fmax(1.5, 0.8 * fwhm), md2 = md * md;
    int gs = (int)ceil(md), gw = w / gs + 1, gh = h / gs + 1;
    int *head = malloc(sizeof(int) * (size_t)gw * gh), *next = malloc(sizeof(int) * (size_t)(n ? n : 1));
    int m = 0;
    if (head && next) {
        for (int i = 0; i < gw * gh; i++) head[i] = -1;
        for (int i = 0; i < n; i++) {
            int gx = (int)(pk[i].x / gs), gy = (int)(pk[i].y / gs), dup = 0;
            for (int j = gy - 1; j <= gy + 1 && !dup; j++)
                for (int k = gx - 1; k <= gx + 1 && !dup; k++) {
                    if (j < 0 || k < 0 || j >= gh || k >= gw) continue;
                    for (int q = head[j * gw + k]; q >= 0; q = next[q]) {
                        double ex = pk[q].x - pk[i].x, ey = pk[q].y - pk[i].y;
                        if (ex * ex + ey * ey < md2) { dup = 1; break; }
                    }
                }
            if (dup) continue;
            pk[m] = pk[i];
            next[m] = head[gy * gw + gx];
            head[gy * gw + gx] = m;
            m++;
        }
    } else m = n;
    free(head);
    free(next);
    *np = m;
    return pk;
}

static double quick_fwhm(const PmImage *img, int c, double sat)
{
    PmSeeingParams sp;
    pm_seeing_defaults(&sp);
    sp.min_snr = 30;
    sp.max_stars = 30;
    if (sat > 0) sp.saturation = sat;
    PmSeeingResult r;
    char m[200];
    double f = NAN;
    if (pm_seeing_measure(img, c, &sp, &r, m, sizeof m) == 0) f = isfinite(r.fwhm_stack) ? r.fwhm_stack : r.fwhm_median;
    pm_seeing_free(&r);
    return f;
}

/* Magnitud a la que la curva y(m) (creciente o decreciente) cruza y0,
 * interpolando entre centros de intervalo; NaN si no cruza. */
static double crossing(const double *y, int nb, double m_lo, double bin, double y0, int from)
{
    for (int i = from; i + 1 < nb; i++) {
        double a = y[i], b = y[i + 1];
        if (!isfinite(a) || !isfinite(b)) continue;
        if ((a - y0) * (b - y0) <= 0 && a != b) {
            double t = (a - y0) / (a - b);
            return m_lo + (i + 0.5 + t) * bin;
        }
    }
    return NAN;
}

void pm_limmag_rebin(PmLimResult *r, const PmLimParams *p)
{
    free(r->cnt); free(r->cum); free(r->model); free(r->snr_med);
    r->cnt = NULL; r->cum = r->model = r->snr_med = NULL;
    r->nb = 0;
    r->m_turn = r->m_50 = r->m_snr_meas = r->m_faint = r->m_bright_ok = NAN;
    r->slope = r->icept = NAN;
    r->slope_fixed = 0;
    r->fit_lo = r->fit_hi = -1;
    double lo = INFINITY, hi = -INFINITY;
    for (int i = 0; i < r->n; i++) {
        PmLimStar *s = &r->s[i];
        s->mag = s->m0 + r->zp;
        if (s->status != PM_LIM_OK) continue;
        if (s->mag < lo) lo = s->mag;
        if (s->mag > hi) hi = s->mag;
    }
    if (!(hi >= lo)) return;
    r->m_bright_ok = lo;
    r->m_faint = hi;
    double bin = p->bin > 0.02 ? p->bin : 0.25;
    r->bin = bin;
    r->m_lo = floor(lo / bin) * bin;
    r->nb = (int)floor((hi - r->m_lo) / bin) + 1;
    if (r->nb > 2000) r->nb = 2000;
    int nb = r->nb;
    r->cnt = calloc((size_t)nb, sizeof(int));
    r->cum = calloc((size_t)nb, sizeof(double));
    r->model = calloc((size_t)nb, sizeof(double));
    r->snr_med = calloc((size_t)nb, sizeof(double));
    if (!r->cnt || !r->cum || !r->model || !r->snr_med) { r->nb = 0; return; }
    for (int i = 0; i < r->n; i++) {
        if (r->s[i].status != PM_LIM_OK) continue;
        int b = (int)floor((r->s[i].mag - r->m_lo) / bin);
        if (b >= 0 && b < nb) r->cnt[b]++;
    }
    double acc = 0;
    for (int b = 0; b < nb; b++) { acc += r->cnt[b]; r->cum[b] = acc; }

    /* SNR mediana por intervalo (log10, para interpolar). */
    float *tmp = malloc(sizeof(float) * (size_t)(r->n ? r->n : 1));
    for (int b = 0; b < nb; b++) {
        int k = 0;
        double a = r->m_lo + b * bin, z = a + bin;
        for (int i = 0; i < r->n && tmp; i++)
            if (r->s[i].status == PM_LIM_OK && r->s[i].mag >= a && r->s[i].mag < z && r->s[i].snr > 0) tmp[k++] = (float)log10(r->s[i].snr);
        r->snr_med[b] = (k >= 3 && tmp) ? pm_median_inplace(tmp, (size_t)k) : NAN;
    }
    free(tmp);
    /* Primer cruce por debajo de log10 k, de la parte brillante a la débil. */
    r->m_snr_meas = crossing(r->snr_med, nb, r->m_lo, bin, log10(p->snr_lim > 0 ? p->snr_lim : 5), 0);

    /* Codo: el máximo de la suma de tres intervalos seguidos (más estable que un solo intervalo). */
    int w3 = bin < 0.2 ? (int)ceil(0.5 / bin) : 1, best = 0;
    double bs = -1;
    for (int b = 0; b < nb; b++) {
        double s = 0;
        for (int k = b - w3; k <= b + w3; k++) if (k >= 0 && k < nb) s += r->cnt[k];
        if (s > bs) { bs = s; best = b; }
    }
    r->m_turn = r->m_lo + (best + 0.5) * bin;

    /* Recta log10 n = a + b·m en la parte brillante, hasta 0.75 mag antes del codo.
     * Pesos n (la varianza de log10 n es ≈ 0.189/n). Se omiten los intervalos vacíos
     * del principio (estrellas brillantes sueltas). */
    int hiB = best - (int)ceil(0.75 / bin), loB = 0;
    while (loB < hiB && r->cnt[loB] < 2) loB++;
    double sw = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
    int nbins = 0;
    for (int b = loB; b <= hiB; b++) {
        if (r->cnt[b] <= 0) continue;
        double x = r->m_lo + (b + 0.5) * bin, y = log10(r->cnt[b]), wt = r->cnt[b];
        sw += wt; sx += wt * x; sy += wt * y; sxx += wt * x * x; sxy += wt * x * y;
        nbins++;
    }
    double det = sw * sxx - sx * sx;
    if (nbins >= 3 && det > 0) {
        r->slope = (sw * sxy - sx * sy) / det;
        r->icept = (sy - r->slope * sx) / sw;
    }
    if (!(nbins >= 3 && det > 0) || !(r->slope > 0.1 && r->slope < 0.9)) {
        /* Pocas estrellas brillantes: pendiente fija, solo se ajusta el nivel. */
        double sl = p->slope_fixed > 0 ? p->slope_fixed : 0.35, s1 = 0, s0 = 0;
        if (hiB < loB) { loB = 0; hiB = best; }
        for (int b = loB; b <= hiB; b++) {
            if (r->cnt[b] <= 0) continue;
            double x = r->m_lo + (b + 0.5) * bin;
            s1 += r->cnt[b] * (log10(r->cnt[b]) - sl * x);
            s0 += r->cnt[b];
        }
        if (s0 > 0) { r->slope = sl; r->icept = s1 / s0; r->slope_fixed = 1; }
    }
    r->fit_lo = loB;
    r->fit_hi = hiB;
    if (isfinite(r->slope)) {
        double *comp = malloc(sizeof(double) * (size_t)nb);
        for (int b = 0; b < nb; b++) {
            double x = r->m_lo + (b + 0.5) * bin;
            r->model[b] = pow(10, r->icept + r->slope * x);
            if (comp) comp[b] = r->cnt[b] / r->model[b];
        }
        /* 50 % de completitud: después del codo, la primera vez que baja de 0.5. */
        if (comp) {
            /* suavizado de 3 intervalos para que una fluctuación no lo adelante */
            /* Un intervalo más allá de la fuente más débil, con cero cuentas: ahí la
             * completitud es nula, así el cruce existe aunque las cuentas caigan de golpe. */
            double *cs = malloc(sizeof(double) * (size_t)(nb + 1));
            if (cs) {
                for (int b = 0; b <= nb; b++) {
                    double s = 0, m = 0;
                    for (int k = b - 1; k <= b + 1; k++) {
                        if (k < 0 || k > nb) continue;
                        double mk = pow(10, r->icept + r->slope * (r->m_lo + (k + 0.5) * bin));
                        s += k < nb ? r->cnt[k] : 0;
                        m += mk;
                    }
                    cs[b] = m > 0 ? s / m : NAN;
                }
                cs[nb] = 0;
                int from = best > 0 ? best - 1 : 0;
                r->m_50 = crossing(cs, nb + 1, r->m_lo, bin, 0.5, from);
                free(cs);
            }
            free(comp);
        }
    }
}

int pm_limmag_measure(const PmImage *img, int c, const PmLimParams *p, PmLimResult *r, char *msg, size_t len)
{
    memset(r, 0, sizeof *r);
    if (msg && len) msg[0] = '\0';
    int w = img->w, h = img->h;
    if (w < 32 || h < 32) { snprintf(msg, len, _("imagen demasiado chica")); return -1; }
    double fwhm = p->fwhm > 0 ? p->fwhm : quick_fwhm(img, c, p->saturation);
    if (!isfinite(fwhm) || fwhm < 1 || fwhm > 50) {
        snprintf(msg, len, _("no se pudo medir el FWHM (pocas estrellas medibles); escribilo a mano"));
        return -1;
    }
    r->fwhm = fwhm;
    r->r_ap = p->r_ap > 0 ? p->r_ap : fmax(1.5, (p->k_ap > 0 ? p->k_ap : 1.5) * fwhm);
    r->r_in = r->r_ap + fmax(3, 2 * fwhm);
    r->r_out = r->r_in + fmax(5, 3 * fwhm);

    /* Filtro adaptado: gaussiana de σ = FWHM/2.355. */
    const float *src = pm_plane(img, c);
    size_t np = (size_t)w * h;
    float *sm = malloc(sizeof(float) * np);
    if (!sm) { snprintf(msg, len, _("sin memoria")); return -1; }
    /* NaN → mediana, para que no se propaguen. */
    PmStats st;
    pm_stats_image(img, c, &st);
    float *tmpin = malloc(sizeof(float) * np);
    if (!tmpin) { free(sm); snprintf(msg, len, _("sin memoria")); return -1; }
    for (size_t i = 0; i < np; i++) tmpin[i] = isnan(src[i]) ? (float)st.bg : src[i];
    pm_gauss_plane(tmpin, sm, w, h, fwhm / 2.35482);
    /* Fondo y σ de la imagen filtrada, por muestreo con sigma-clip. */
    size_t ns = np > 400000 ? 400000 : np, step = np / ns;
    float *samp = malloc(sizeof(float) * ns);
    double sbg = 0, ssig = 0;
    size_t used = 0;
    if (samp) {
        size_t k = 0;
        for (size_t i = 0; i < np && k < ns; i += step) samp[k++] = sm[i];
        pm_clipped_stats(samp, k, 3, 5, &sbg, &ssig, &used);
        free(samp);
    }
    if (!(ssig > 0)) { free(sm); free(tmpin); snprintf(msg, len, _("la imagen no tiene ruido medible")); return -1; }
    int border = (int)ceil(r->r_out) + 1;
    if (2 * border >= w || 2 * border >= h) { free(sm); free(tmpin); snprintf(msg, len, _("la imagen es chica para esta apertura")); return -1; }
    int npk;
    Peak *pk = find_peaks(sm, w, h, sbg + p->nsigma * ssig, fwhm, border, &npk);
    if (!pk || npk == 0) { free(pk); free(sm); free(tmpin); snprintf(msg, len, _("no se detectaron fuentes")); return -1; }

    PmPhotParams pp;
    pm_phot_defaults(&pp);
    pm_phot_from_header(&pp, img->hdr);
    if (p->gain > 0) pp.gain = p->gain;
    if (p->rdnoise > 0) pp.rdnoise = p->rdnoise;
    pp.r_ap = r->r_ap;
    pp.r_in = r->r_in;
    pp.r_out = r->r_out;
    pp.zp = 0;
    pp.saturation = p->saturation;
    if (!(pp.saturation > 0)) {
        /* Sin límite configurado: si el máximo de la imagen se repite (estrellas
         * «planas» arriba), ese es el nivel de saturación. */
        float mx = -INFINITY;
        for (size_t i = 0; i < np; i++) if (src[i] > mx) mx = src[i];
        size_t nmx = 0;
        for (size_t i = 0; i < np && nmx < 5; i++) if (src[i] >= 0.999f * mx) nmx++;
        if (nmx >= 5) pp.saturation = 0.98 * mx;
    }
    r->saturation = pp.saturation;
    pp.recenter = 0;
    r->exptime = pp.exptime > 0 ? pp.exptime : 1;
    r->s = malloc(sizeof(PmLimStar) * (size_t)npk);
    if (!r->s) { free(pk); free(sm); free(tmpin); snprintf(msg, len, _("sin memoria")); return -1; }
    for (int i = 0; i < npk; i++) {
        PmPhotResult q;
        pm_phot_measure(img, c, pk[i].x, pk[i].y, &pp, &q);
        if (!q.ok || !(q.flux > 0)) continue;
        PmLimStar *s = &r->s[r->n++];
        s->x = pk[i].x; s->y = pk[i].y;
        s->flux = q.flux; s->snr = q.snr;
        s->m0 = -2.5 * log10(q.flux / r->exptime);
        s->peak = q.peak; s->sky = q.sky; s->sky_sigma = q.sky_sigma; s->n_sky = q.n_sky;
        s->det = (pk[i].v - sbg) / (p->nsigma * ssig);
        s->status = (pp.saturation > 0 && q.n_saturated > 0) ? PM_LIM_SAT : (q.snr < p->snr_min ? PM_LIM_LOWSNR : PM_LIM_OK);
        if (s->status == PM_LIM_OK) r->n_ok++;
        else if (s->status == PM_LIM_SAT) r->n_sat++;
        else r->n_low++;
    }
    free(pk);

    /* Segunda pasada (como DAOPHOT): se restan modelos gaussianos de las fuentes
     * medidas y se vuelve a buscar en el residuo. Aparecen las débiles que
     * quedaban como «hombros» de una brillante vecina; se miden en el residuo,
     * sin la luz de las vecinas. */
    if (!p->no_second_pass && r->n > 0) {
        double sg = fwhm / 2.35482, R = 4 * fwhm, encl = 1 - exp(-r->r_ap * r->r_ap / (2 * sg * sg));
        for (int i = 0; i < r->n; i++) {
            PmLimStar *s = &r->s[i];
            if (s->status == PM_LIM_SAT || s->snr < 5) continue;
            double F = s->flux / encl, norm = F / (2 * M_PI * sg * sg);
            int x0 = (int)floor(s->x - R), x1 = (int)ceil(s->x + R), y0 = (int)floor(s->y - R), y1 = (int)ceil(s->y + R);
            for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < h; y++)
                for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < w; x++) {
                    double dx = x + 0.5 - s->x, dy = y + 0.5 - s->y;
                    tmpin[(size_t)y * w + x] -= (float)(norm * exp(-(dx * dx + dy * dy) / (2 * sg * sg)));
                }
        }
        pm_gauss_plane(tmpin, sm, w, h, sg);
        int n2;
        Peak *p2 = find_peaks(sm, w, h, sbg + p->nsigma * ssig, fwhm, border, &n2);
        PmImage *res = n2 > 0 ? pm_image_new(w, h, 1) : NULL;
        if (res) memcpy(res->data, tmpin, sizeof(float) * np);
        int add = 0;
        for (int k = 0; k < n2 && res; k++) {
            int dup = 0;
            for (int i = 0; i < r->n && !dup; i++)
                if (fabs(r->s[i].x - p2[k].x) < fwhm && fabs(r->s[i].y - p2[k].y) < fwhm &&
                    hypot(r->s[i].x - p2[k].x, r->s[i].y - p2[k].y) < fwhm) dup = 1;
            if (dup) continue;
            PmPhotResult q;
            pm_phot_measure(res, 0, p2[k].x, p2[k].y, &pp, &q);
            if (!q.ok || !(q.flux > 0)) continue;
            PmLimStar *ns = realloc(r->s, sizeof(PmLimStar) * (size_t)(r->n + 1));
            if (!ns) break;
            r->s = ns;
            PmLimStar *s = &r->s[r->n++];
            s->x = p2[k].x; s->y = p2[k].y;
            s->flux = q.flux; s->snr = q.snr;
            s->m0 = -2.5 * log10(q.flux / r->exptime);
            s->peak = q.peak; s->sky = q.sky; s->sky_sigma = q.sky_sigma; s->n_sky = q.n_sky;
            s->det = (p2[k].v - sbg) / (p->nsigma * ssig);
            s->status = q.snr < p->snr_min ? PM_LIM_LOWSNR : PM_LIM_OK;
            if (s->status == PM_LIM_OK) r->n_ok++; else r->n_low++;
            add++;
        }
        r->n_second = add;
        pm_image_free(res);
        free(p2);
    }
    free(sm);
    free(tmpin);
    if (r->n_ok < 10) {
        snprintf(msg, len, _("solo %d fuentes medibles: el campo está poco poblado para este análisis"), r->n_ok);
        pm_limmag_free(r);
        return -1;
    }

    /* SNR de lo que apenas pasa el umbral: relaciona el umbral con la SNR. */
    {
        double *a = malloc(sizeof(double) * (size_t)r->n);
        int k = 0;
        for (int i = 0; i < r->n && a; i++)
            if (r->s[i].status != PM_LIM_SAT && r->s[i].det < 1.25) a[k++] = r->s[i].snr;
        r->snr_at_thr = k >= 5 ? median_d(a, k) : NAN;
        free(a);
    }

    /* Fondo típico (mediana de los anillos). */
    {
        double *a = malloc(sizeof(double) * (size_t)r->n), *b = malloc(sizeof(double) * (size_t)r->n);
        int k = 0;
        for (int i = 0; i < r->n && a && b; i++)
            if (r->s[i].status == PM_LIM_OK) { a[k] = r->s[i].sky; b[k++] = r->s[i].sky_sigma; }
        r->sky = median_d(a, k);
        r->sky_sigma = median_d(b, k);
        free(a);
        free(b);
    }

    /* Diferencias de apertura con las estrellas brillantes no saturadas. */
    {
        double big = 5 * fwhm, *dr = malloc(sizeof(double) * 200), *db = malloc(sizeof(double) * 200);
        int kr = 0, kb = 0;
        PmPhotParams q2 = pp;
        for (int i = 0; i < r->n && dr && db && (kr < 200 || kb < 200); i++) {   /* ya están de más brillante a más débil */
            PmLimStar *s = &r->s[i];
            if (s->status != PM_LIM_OK || s->snr < 50) continue;
            if (s->x < big + 8 || s->y < big + 8 || s->x > w - big - 8 || s->y > h - big - 8) continue;
            /* Aislada: nada dentro de la apertura grande, nada brillante dentro de su
             * anillo, y ninguna saturada cerca (sus alas llegan lejos). */
            double rout = big + 3 + fmax(5, 3 * fwhm);
            int crowd = 0;
            for (int j = 0; j < r->n && !crowd; j++) {
                if (j == i) continue;
                double d = hypot(r->s[j].x - s->x, r->s[j].y - s->y);
                if ((d < big && r->s[j].flux > 0.01 * s->flux) || (d < rout + 2 * fwhm && r->s[j].flux > 0.3 * s->flux) ||
                    (r->s[j].status == PM_LIM_SAT && d < rout + 15 * fwhm)) crowd = 1;
            }
            if (crowd) continue;
            PmPhotResult q;
            q2.r_ap = big; q2.r_in = big + 3; q2.r_out = big + 3 + fmax(5, 3 * fwhm);
            pm_phot_measure(img, c, s->x, s->y, &q2, &q);
            if (q.ok && q.flux > 0 && kb < 200) db[kb++] = s->m0 + 2.5 * log10(q.flux / r->exptime);
            if (isfinite(p->r_ref) && p->r_ref > 0 && kr < 200) {
                q2.r_ap = p->r_ref; q2.r_in = fmax(p->r_ref + 2, r->r_in); q2.r_out = q2.r_in + fmax(5, 3 * fwhm);
                pm_phot_measure(img, c, s->x, s->y, &q2, &q);
                if (q.ok && q.flux > 0) dr[kr++] = s->m0 + 2.5 * log10(q.flux / r->exptime);
            }
        }
        r->dm_big = kb >= 3 ? median_d(db, kb) : NAN;
        r->dm_ref = kr >= 3 ? median_d(dr, kr) : NAN;
        free(dr);
        free(db);
    }

    /* Punto cero. */
    r->zp = 25;
    r->zp_err = NAN;
    r->zp_mode = PM_ZP_NOMINAL;
    r->ncal = p->ncal < PM_LIM_MAXCAL ? p->ncal : PM_LIM_MAXCAL;
    double tol = fmax(1.5, 0.5 * fwhm);
    double dv[PM_LIM_MAXCAL];
    int ndv = 0;
    for (int k = 0; k < r->ncal; k++) {
        PmLimCalRes *cr = &r->cal[k];
        memset(cr, 0, sizeof *cr);
        cr->x = p->cal[k].x; cr->y = p->cal[k].y; cr->cat = p->cal[k].mag;
        cr->m0 = cr->resid = NAN;
        double bd = tol;
        int bi = -1;
        for (int i = 0; i < r->n; i++) {
            double d = hypot(r->s[i].x - cr->x, r->s[i].y - cr->y);
            if (d < bd) { bd = d; bi = i; }
        }
        if (bi >= 0 && r->s[bi].status != PM_LIM_SAT) {
            cr->matched = 1;
            cr->counted = r->s[bi].status == PM_LIM_OK;
            cr->snr = r->s[bi].snr;
            cr->m0 = r->s[bi].m0;
            dv[ndv++] = cr->cat - cr->m0;
        }
    }
    /* Para el ZP, solo las de buena SNR (las débiles detectadas salen más brillantes
     * de lo que son: sesgo de detección); si no hay, todas. */
    double snr_cut = 0;
    {
        int n50 = 0, n20 = 0;
        for (int k = 0; k < r->ncal; k++) if (r->cal[k].matched) { n50 += r->cal[k].snr >= 50; n20 += r->cal[k].snr >= 20; }
        snr_cut = n50 >= 3 ? 50 : n20 >= 1 ? 20 : 0;
    }
    int ngood = 0;
    for (int k = 0; k < r->ncal; k++) if (r->cal[k].matched && r->cal[k].snr >= snr_cut) { r->cal[k].used = 1; ngood++; }
    r->zp_snr_cut = snr_cut;
    /* Rechazo robusto previo (mediana y MAD): una estrella del catálogo que se
     * emparejó con una vecina más brillante da un ZP muy distinto y, con buena
     * SNR, arrastraría el promedio pesado. */
    if (ngood >= 3) {
        double *dd = malloc(sizeof(double) * (size_t)ngood), *ad = malloc(sizeof(double) * (size_t)ngood);
        int q = 0;
        for (int k = 0, j = 0; k < r->ncal && dd; k++) {
            if (!r->cal[k].matched) continue;
            double d = dv[j++];
            if (r->cal[k].used) dd[q++] = d;
        }
        if (dd && ad && q >= 3) {
            double med = median_d(dd, q);
            for (int i = 0; i < q; i++) ad[i] = fabs(dd[i] - med);
            double mad = 1.4826 * median_d(ad, q), lim = fmax(0.15, 5 * mad);
            for (int k = 0, j = 0; k < r->ncal; k++) {
                if (!r->cal[k].matched) continue;
                double d = dv[j++];
                if (r->cal[k].used && fabs(d - med) > lim) { r->cal[k].used = 0; r->cal[k].rejected = 1; }
            }
        }
        free(dd);
        free(ad);
    }
    if (ndv > 0) {
        /* Promedio pesado por 1/σ² (σ de la ecuación CCD más 0.02 mag de piso por el
         * catálogo), con rechazo de las que se apartan más de 3σ. */
        double zp = 0, sd = NAN;
        for (int it = 0; it < 6; it++) {
            double sw = 0, swd = 0;
            int m = 0;
            for (int k = 0, j = 0; k < r->ncal; k++) {
                if (!r->cal[k].matched) continue;
                double d = dv[j++], e = 1.0857 / fmax(r->cal[k].snr, 1), wt = 1 / (e * e + 0.0004);
                if (r->cal[k].used) { sw += wt; swd += wt * d; m++; }
            }
            if (!m) break;
            zp = swd / sw;
            double chi = 0;
            for (int k = 0, j = 0; k < r->ncal; k++) {
                if (!r->cal[k].matched) continue;
                double d = dv[j++], e = 1.0857 / fmax(r->cal[k].snr, 1), wt = 1 / (e * e + 0.0004);
                if (r->cal[k].used) chi += wt * (d - zp) * (d - zp);
            }
            double red = m > 1 ? chi / (m - 1) : 1;
            sd = sqrt(fmax(red, 1) / sw);   /* error del ZP: interno o por la dispersión, el mayor */
            r->ncal_used = m;
            if (m <= 2) break;
            int changed = 0;
            for (int k = 0, j = 0; k < r->ncal; k++) {
                if (!r->cal[k].matched) continue;
                double dd = dv[j++], e = 1.0857 / fmax(r->cal[k].snr, 1), sig = sqrt((e * e + 0.0004) * fmax(red, 1));
                if (!r->cal[k].used && (r->cal[k].snr < snr_cut || r->cal[k].rejected)) continue;
                int u = fabs(dd - zp) <= 3 * sig;
                if (u != r->cal[k].used) { r->cal[k].used = u; changed = 1; }
            }
            if (!changed) break;
        }
        r->zp = zp;
        r->zp_err = sd;
        r->zp_mode = PM_ZP_STARS;
        for (int k = 0; k < r->ncal; k++) if (r->cal[k].matched) r->cal[k].resid = r->cal[k].cat - (r->cal[k].m0 + zp);
    } else if (isfinite(p->zp_ref)) {
        /* ZP de otra apertura: m_cat = m0(r_ref) + ZP_ref = m0(r_ap) − dm_ref + ZP_ref. */
        r->zp = p->zp_ref - (isfinite(r->dm_ref) ? r->dm_ref : 0);
        r->zp_mode = PM_ZP_REF;
    }
    /* Completitud con las estrellas de catálogo (detectada = emparejada y contada). */
    r->m50_cat = r->m_cat_faint_det = NAN;
    r->cat_bins = 0;
    if (r->ncal >= 8) {
        double lo = INFINITY, hi = -INFINITY;
        for (int k = 0; k < r->ncal; k++) {
            if (r->cal[k].cat < lo) lo = r->cal[k].cat;
            if (r->cal[k].cat > hi) hi = r->cal[k].cat;
            if (r->cal[k].counted && !(r->cal[k].cat <= r->m_cat_faint_det)) r->m_cat_faint_det = r->cal[k].cat;
        }
        double bw = 0.5, fr[64];
        int nbc = (int)ceil((hi - lo) / bw) + 1;
        if (nbc > 64) nbc = 64;
        for (int b = 0; b < nbc; b++) {
            int ni = 0, nd = 0;
            for (int k = 0; k < r->ncal; k++)
                if (r->cal[k].cat >= lo + b * bw && r->cal[k].cat < lo + (b + 1) * bw) { ni++; nd += r->cal[k].counted; }
            fr[b] = ni ? (double)nd / ni : NAN;
        }
        r->cat_bins = nbc;
        r->m50_cat = crossing(fr, nbc, lo, bw, 0.5, 0);
    }

    /* Brillo del cielo, con el ZP de flujo total. */
    r->mu_sky = NAN;
    if (r->zp_mode != PM_ZP_NOMINAL && p->scale > 0 && r->sky > 0)
        r->mu_sky = -2.5 * log10(r->sky / r->exptime / (p->scale * p->scale)) + r->zp + (isfinite(r->dm_big) ? r->dm_big : 0);

    /* Límite por la ecuación CCD: SNR = k en esta apertura con el fondo medido. */
    {
        double k = p->snr_lim > 0 ? p->snr_lim : 5;
        double area = M_PI * r->r_ap * r->r_ap, nsky = M_PI * (r->r_out * r->r_out - r->r_in * r->r_in);
        double g = pp.gain > 0 ? pp.gain : 1;
        double A = area * (1 + area / nsky) * pow(g * r->sky_sigma, 2);     /* e⁻² (σ medido: cielo + lectura) */
        double gF = pp.gain > 0 ? 0.5 * (k * k + sqrt(k * k * k * k + 4 * k * k * A)) : k * sqrt(A);
        double F = gF / g;
        r->m_snr_ccd = F > 0 ? -2.5 * log10(F / r->exptime) + r->zp : NAN;
    }
    pm_limmag_rebin(r, p);
    return 0;
}
