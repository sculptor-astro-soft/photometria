/* Photometria — actividad de objetos móviles y Afρ. Ver activity.h.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "activity.h"
#include "profile.h"
#include "phot.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void pm_act_free(PmActStack *a)
{
    free(a->obj); free(a->star);
    memset(a, 0, sizeof *a);
}

static int cmp_d(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static double median(double *v, int n)
{
    if (n <= 0) return NAN;
    qsort(v, (size_t)n, sizeof(double), cmp_d);
    return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

static int usable_meas(const PmDpMeas *m)
{
    return (m->flags & PM_DPF_OK) && !(m->flags & (PM_DPF_SAT | PM_DPF_EDGE | PM_DPF_BLEND | PM_DPF_LOST)) && m->flux > 0;
}

/* Recorte (w×w) centrado en (cx, cy) del cuadro, cielo restado, por factor. */
static void add_cut(const PmImage *img, int c, double cx, double cy, double sky, double fac, int half, double *acc, int *cnt)
{
    int w = 2 * half + 1;
    for (int v = 0; v < w; v++)
        for (int u = 0; u < w; u++) {
            double val = pm_sample_bilinear(img, c, cx + (u - half), cy + (v - half));
            if (!isfinite(val)) continue;
            acc[v * w + u] += (val - sky) * fac;
            cnt[v * w + u]++;
        }
}

int pm_act_stack(const PmSeries *s, const PmDiffPhot *d, int k, const PmMasters *m, const PmCalibParams *cp,
                 int half, PmActStack *a, PmDpProgress cb, void *cbd, char *msg, size_t len)
{
    memset(a, 0, sizeof *a);
    if (k < 0 || k >= d->nst || d->nframes != s->n) { snprintf(msg, len, "%s", _("no hay objeto medido")); return -1; }
    if (half < 5) half = 5;
    int w = 2 * half + 1;
    double *ao = calloc((size_t)(w * w), sizeof(double)), *as = calloc((size_t)(w * w), sizeof(double));
    int *co = calloc((size_t)(w * w), sizeof(int)), *cs = calloc((size_t)(w * w), sizeof(int));
    double *zps = malloc(sizeof(double) * (size_t)(s->n + 1));
    if (!ao || !as || !co || !cs || !zps) { free(ao); free(as); free(co); free(cs); free(zps); snprintf(msg, len, "%s", _("sin memoria")); return -1; }
    /* Cuadro de referencia para la escala: el primero con el objeto usable. */
    int r0 = -1;
    for (int i = 0; i < s->n && r0 < 0; i++)
        if (d->done[i] && !s->f[i].excluded && usable_meas(pm_dp_meas((PmDiffPhot *)d, i, k))) r0 = i;
    if (r0 < 0) { free(ao); free(as); free(co); free(cs); free(zps); snprintf(msg, len, "%s", _("el objeto no está medido en ningún cuadro usable")); return -1; }
    int nz = 0, nused = 0, nst = 0, nsk = 0;
    double sfw = 0, sjd = 0, sap = 0;
    for (int i = 0; i < s->n; i++) {
        if (!d->done[i] || s->f[i].excluded) continue;
        const PmDpMeas *mo = pm_dp_meas((PmDiffPhot *)d, i, k);
        if (!usable_meas(mo)) continue;
        /* escala de transparencia respecto de r0 con las comparaciones; ZP con catálogo */
        double rat[PM_DP_MAX], zz[PM_DP_MAX];
        int nr = 0, nzz = 0;
        for (int c2 = 0; c2 < d->nst; c2++) {
            if (d->st[c2].role != PM_DP_COMP) continue;
            const PmDpMeas *mi = pm_dp_meas((PmDiffPhot *)d, i, c2), *m0 = pm_dp_meas((PmDiffPhot *)d, r0, c2);
            if (!usable_meas(mi)) continue;
            if (usable_meas(m0)) rat[nr++] = m0->flux / mi->flux;
            if (isfinite(d->st[c2].cat)) zz[nzz++] = d->st[c2].cat + 2.5 * log10(mi->flux);
        }
        if (nr == 0) continue;
        double scale = median(rat, nr);
        if (cb && cb(nused, s->n, s->f[i].name, cbd)) { free(ao); free(as); free(co); free(cs); free(zps); snprintf(msg, len, "%s", _("cancelado")); return -1; }
        char m2[512];
        PmImage *img = pm_series_load_frame(s, i, m, cp, m2, sizeof m2);
        if (!img) continue;
        int c = img->nchan == 3 ? 1 : 0;
        if (d->ner) {
            /* las estrellas borradas tampoco entran al apilado */
            PmPsfModel pm = d->psf[i];
            pm_dp_clean_image(d, s, i, img, &pm, NULL, NULL);
        }
        add_cut(img, c, mo->x, mo->y, mo->sky, scale, half, ao, co);
        for (int c2 = 0; c2 < d->nst; c2++) {
            if (c2 == k || d->st[c2].moving || d->st[c2].role == PM_DP_VAR) continue;
            const PmDpMeas *mi = pm_dp_meas((PmDiffPhot *)d, i, c2);
            if (!usable_meas(mi)) continue;
            add_cut(img, c, mi->x, mi->y, mi->sky, 1.0 / mi->flux, half, as, cs);
            nsk++;
        }
        if (nzz) zps[nz++] = median(zz, nzz) + 2.5 * log10(scale);
        pm_image_free(img);
        nused++;
        nst++;
        sfw += isfinite(s->f[i].fwhm) ? s->f[i].fwhm : 0;
        sjd += s->f[i].jd;
        sap += isfinite(d->rap[i]) ? d->rap[i] : 0;
    }
    if (!nused) { free(ao); free(as); free(co); free(cs); free(zps); snprintf(msg, len, "%s", _("ningún cuadro sirvió")); return -1; }
    a->half = half; a->w = w;
    a->obj = malloc(sizeof(float) * (size_t)(w * w));
    a->star = malloc(sizeof(float) * (size_t)(w * w));
    for (int q = 0; q < w * w; q++) {
        a->obj[q] = co[q] ? (float)(ao[q] / co[q]) : NAN;
        /* las estrellas: promedio por estrella (no por cuadro) */
        a->star[q] = cs[q] ? (float)(as[q] / cs[q]) : NAN;
    }
    a->nobj = nused;
    a->nstar = nsk;
    a->fwhm = sfw / nst;
    a->jd = sjd / nst;
    a->star_ap = d->p.method == PM_DP_PSF ? NAN : sap / nst;
    if (nz) {
        double mz = median(zps, nz), dv[512];
        int q = 0;
        for (int i = 0; i < nz && q < 512; i++) dv[q++] = fabs(zps[i] - mz);
        a->zp = mz;
        a->zp_err = 1.4826 * median(dv, q) / sqrt(nz);
    } else a->zp = a->zp_err = NAN;
    free(ao); free(as); free(co); free(cs); free(zps);
    snprintf(msg, len, _("%d cuadros, %d recortes de estrellas"), nused, nsk);
    return 0;
}

int pm_act_profile(const float *img, int w, double cx, double cy, double rmax, double dr,
                   double *r, double *v, double *e, int maxn)
{
    /* Mediana por anillo (no la media): las estrellas vecinas del apilado y las
     * trazas no la mueven. Error: 1.2533·σ/√n con σ = 1.4826·MAD. */
    int nb = (int)ceil(rmax / dr);
    if (nb > maxn) nb = maxn;
    int *cnt = calloc((size_t)nb, sizeof(int));
    if (!cnt) return 0;
    for (int y = 0; y < w; y++)
        for (int x = 0; x < w; x++) {
            double rr = hypot(x + 0.5 - cx, y + 0.5 - cy);
            int b = (int)(rr / dr);
            if (b < nb && isfinite(img[y * w + x])) cnt[b]++;
        }
    int k = 0;
    double *vals = malloc(sizeof(double) * (size_t)(w * w)), *rs = malloc(sizeof(double) * (size_t)(w * w));
    for (int b = 0; b < nb && vals; b++) {
        if (!cnt[b]) continue;
        int n = 0;
        double sr = 0;
        for (int y = (int)floor(cy - (b + 1) * dr - 1); y <= (int)ceil(cy + (b + 1) * dr + 1); y++)
            for (int x = (int)floor(cx - (b + 1) * dr - 1); x <= (int)ceil(cx + (b + 1) * dr + 1); x++) {
                if (x < 0 || y < 0 || x >= w || y >= w) continue;
                double rr = hypot(x + 0.5 - cx, y + 0.5 - cy);
                if ((int)(rr / dr) != b || !isfinite(img[y * w + x])) continue;
                vals[n] = img[y * w + x]; rs[n] = rr; sr += rr; n++;
            }
        if (!n) continue;
        double med = median(vals, n);
        for (int i = 0; i < n; i++) vals[i] = fabs(vals[i] - med);
        double mad = median(vals, n);
        r[k] = sr / n;
        v[k] = med;
        e[k] = n > 2 ? 1.2533 * 1.4826 * mad / sqrt(n) : fabs(med) * 0.5 + 1e-30;
        if (!(e[k] > 0)) e[k] = 1e-30;
        k++;
    }
    free(vals); free(rs); free(cnt);
    return k;
}

void pm_act_symmetric(const float *img, int w, double cx, double cy, double rmax, float *out)
{
    enum { MB = 1000 };
    double r[MB], v[MB], e[MB];
    int n = pm_act_profile(img, w, cx, cy, rmax, 0.5, r, v, e, MB);
    for (int y = 0; y < w; y++)
        for (int x = 0; x < w; x++) {
            double rr = hypot(x + 0.5 - cx, y + 0.5 - cy);
            float o = NAN;
            if (n > 1 && rr <= r[n - 1]) {
                int j = 1;
                while (j < n - 1 && r[j] < rr) j++;
                double u = (rr - r[j - 1]) / (r[j] - r[j - 1]);
                if (rr < r[0]) u = 0, j = 1;
                o = (float)(v[j - 1] + u * (v[j] - v[j - 1]));
            }
            out[y * w + x] = o;
        }
}

double pm_act_aperture(const float *img, int w, double cx, double cy, double rad, double sky)
{
    double sum = 0, area = 0;
    for (int y = (int)floor(cy - rad - 1); y <= (int)ceil(cy + rad + 1); y++)
        for (int x = (int)floor(cx - rad - 1); x <= (int)ceil(cx + rad + 1); x++) {
            if (x < 0 || y < 0 || x >= w || y >= w) continue;
            double f = pm_pixel_circle_fraction(x, y, cx, cy, rad);
            float val = img[y * w + x];
            if (f <= 0 || !isfinite(val)) continue;
            sum += f * val; area += f;
        }
    return sum - area * (isfinite(sky) ? sky : 0);
}

double pm_act_sky(const float *img, int w, double cx, double cy, double r1, double r2)
{
    int cap = w * w, n = 0;
    double *v = malloc(sizeof(double) * (size_t)cap);
    if (!v) return 0;
    for (int y = 0; y < w; y++)
        for (int x = 0; x < w; x++) {
            double rr = hypot(x + 0.5 - cx, y + 0.5 - cy);
            float val = img[y * w + x];
            if (rr >= r1 && rr <= r2 && isfinite(val)) v[n++] = val;
        }
    double med = 0;
    for (int it = 0; it < 3 && n > 5; it++) {
        med = median(v, n);
        double *d = malloc(sizeof(double) * (size_t)n);
        for (int i = 0; i < n; i++) d[i] = fabs(v[i] - med);
        double sig = 1.4826 * median(d, n);
        free(d);
        int k = 0;
        for (int i = 0; i < n; i++) if (fabs(v[i] - med) <= 3 * sig + 1e-30) v[k++] = v[i];
        if (k == n) break;
        n = k;
    }
    if (n > 0) med = median(v, n);
    free(v);
    return med;
}

void pm_act_centroid(const float *img, int w, double rad, double sky, double *cx, double *cy)
{
    for (int it = 0; it < 5; it++) {
        double sx = 0, sy = 0, sw = 0;
        for (int y = 0; y < w; y++)
            for (int x = 0; x < w; x++) {
                double px = x + 0.5, py = y + 0.5;
                if (hypot(px - *cx, py - *cy) > rad) continue;
                double val = img[y * w + x] - sky;
                if (!isfinite(val) || val <= 0) continue;
                sx += val * px; sy += val * py; sw += val;
            }
        if (sw <= 0) return;
        *cx = sx / sw; *cy = sy / sw;
    }
}

void pm_act_compare(const PmActStack *a, PmActResult *res)
{
    memset(res, 0, sizeof *res);
    res->fwhm_obj = res->fwhm_star = res->excess = res->excess_err = res->ext_frac = NAN;
    int w = a->w;
    double c0 = a->half + 0.5, fw = a->fwhm > 0.5 ? a->fwhm : 3;
    double rmax = a->half;
    enum { MB = 400 };
    double rs[MB], vs[MB], es[MB], ro[MB], vo[MB], eo[MB];
    double scx = c0, scy = c0, ocx = c0, ocy = c0;
    double ssky = pm_act_sky(a->star, w, c0, c0, 0.75 * rmax, rmax);
    double osky = pm_act_sky(a->obj, w, c0, c0, 0.75 * rmax, rmax);
    pm_act_centroid(a->star, w, 1.5 * fw, ssky, &scx, &scy);
    pm_act_centroid(a->obj, w, 1.5 * fw, osky, &ocx, &ocy);
    int ns = pm_act_profile(a->star, w, scx, scy, rmax, 0.5, rs, vs, es, MB);
    int no = pm_act_profile(a->obj, w, ocx, ocy, rmax, 0.5, ro, vo, eo, MB);
    for (int i = 0; i < ns; i++) vs[i] -= ssky;
    for (int i = 0; i < no; i++) vo[i] -= osky;
    PmPsfFit fs, fo;
    pm_fit_moffat(rs, vs, ns, 0, fw, &fs);
    pm_fit_moffat(ro, vo, no, 0, fw, &fo);
    if (fs.ok) res->fwhm_star = fs.fwhm;
    if (fo.ok) res->fwhm_obj = fo.fwhm;
    double F = fs.ok ? fs.fwhm : fw;
    /* Escala del perfil estelar al objeto con el núcleo (r < 0.75 FWHM). */
    double num = 0, den = 0;
    int nmin = ns < no ? ns : no;
    for (int i = 0; i < nmin; i++) if (ro[i] < 0.75 * F) { num += vo[i] * vs[i]; den += vs[i] * vs[i]; }
    double sc = den > 0 ? num / den : NAN;
    /* Exceso entre 1.5 y 3 FWHM (Martino 2022, §4.1), integrado: la luz del anillo
     * respecto de la del núcleo (r < 1 FWHM), del objeto contra la de las estrellas.
     * Con la fracción integrada el cielo y el ruido de cada anillo pesan menos que
     * con el cociente punto a punto, que en las alas divide por casi cero. */
    float *symm = malloc(sizeof(float) * (size_t)(w * w));
    if (symm) {
        pm_act_symmetric(a->star, w, scx, scy, rmax, symm);
        double fo_c = pm_act_aperture(a->obj, w, ocx, ocy, F, osky), fo_a = pm_act_aperture(a->obj, w, ocx, ocy, 3 * F, osky) - pm_act_aperture(a->obj, w, ocx, ocy, 1.5 * F, osky);
        double fs_c = pm_act_aperture(symm, w, scx, scy, F, ssky), fs_a = pm_act_aperture(symm, w, scx, scy, 3 * F, ssky) - pm_act_aperture(symm, w, scx, scy, 1.5 * F, ssky);
        /* ruido por píxel del apilado del objeto, del anillo de cielo */
        int cap = w * w, nn = 0;
        double *dv = malloc(sizeof(double) * (size_t)cap);
        for (int y = 0; y < w && dv; y++)
            for (int x = 0; x < w; x++) {
                double rr = hypot(x + 0.5 - ocx, y + 0.5 - ocy);
                if (rr >= 0.75 * rmax && rr <= rmax && isfinite(a->obj[y * w + x])) dv[nn++] = fabs(a->obj[y * w + x] - osky);
            }
        double sig = dv && nn > 5 ? 1.4826 * median(dv, nn) : NAN;
        free(dv);
        if (fo_c > 0 && fs_c > 0 && fs_a > 0) {
            /* exceso como fracción de la luz del núcleo: estable aunque las alas estelares sean casi nada */
            double ro_ = fo_a / fo_c, rs_ = fs_a / fs_c;
            res->excess = ro_ - rs_;
            double n_a = M_PI * (9 - 2.25) * F * F, n_c = M_PI * F * F;
            /* errores del anillo y del núcleo (ruido de fondo y Poisson del núcleo despreciado) y del cielo */
            double ea = sig * sqrt(n_a + n_a * n_a / fmax(M_PI * (rmax * rmax - 0.5625 * rmax * rmax), 1)), ec = sig * sqrt(n_c);
            double rel = sqrt((ea / fo_a) * (ea / fo_a) + (ec / fo_c) * (ec / fo_c));
            (void)rel;
            /* más un piso sistemático de 0.5 % (diferencias de PSF en el campo, interpolación al apilar) */
            res->excess_err = sqrt(pow(ea / fo_c, 2) + pow(ec * fabs(ro_) / fo_c, 2) + 0.005 * 0.005);
        }
        free(symm);
    }
    /* Fracción extendida: lo que queda del objeto restando la estrella escalada, dentro de 4 FWHM. */
    double R = 4 * F;
    if (R > rmax - 1) R = rmax - 1;
    double fo_tot = pm_act_aperture(a->obj, w, ocx, ocy, R, osky);
    float *sym = malloc(sizeof(float) * (size_t)(w * w));
    double fs_tot = NAN;
    if (sym) { pm_act_symmetric(a->star, w, scx, scy, rmax, sym); fs_tot = pm_act_aperture(sym, w, scx, scy, R, ssky); free(sym); }
    if (fo_tot > 0 && isfinite(sc)) res->ext_frac = (fo_tot - sc * fs_tot) / fo_tot;
    if (isfinite(res->excess) && res->excess > 3 * res->excess_err && res->excess > 0.03) res->verdict = 2;
    else if (isfinite(res->excess) && res->excess > 2 * res->excess_err && res->excess > 0.015) res->verdict = 1;
}

double pm_afrho(double m, double msun, double r_au, double delta_au, double rho_km)
{
    const double AU_CM = 1.495978707e13;
    double dcm = delta_au * AU_CM, rho_cm = rho_km * 1e5;
    if (!(rho_cm > 0) || !(r_au > 0) || !(delta_au > 0)) return NAN;
    return (2 * r_au * dcm) * (2 * r_au * dcm) / rho_cm * pow(10, 0.4 * (msun - m));
}

double pm_rho_km(double rho_px, double arcsec_per_px, double delta_au)
{
    return rho_px * arcsec_per_px * (M_PI / 648000.0) * delta_au * 1.495978707e8;
}
