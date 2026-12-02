/* Photometria — medición del seeing con todas las estrellas de una imagen.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "seeing.h"
#include "align.h"
#include "phot.h"
#include "stats.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pm_seeing_defaults(PmSeeingParams *p)
{
    memset(p, 0, sizeof *p);
    p->min_snr = 50;
    p->saturation = 42000;
    p->max_ellip = 0.25;
    p->min_sep = 0;
    p->fit_radius = 0;
    p->max_stars = 300;
}

const char *pm_seeing_reason(int s)
{
    static const char *const n[] = { N_("usada"), N_("saturada"), N_("SNR baja"), N_("borde"), N_("vecina cerca"),
                                     N_("alargada"), N_("ajuste malo"), N_("FWHM atípico"), N_("sobrante") };
    return (s >= 0 && s <= PM_SEE_EXTRA) ? _(n[s]) : "?";
}

void pm_seeing_free(PmSeeingResult *r)
{
    free(r->pr);
    free(r->pv);
    free(r->stars);
    memset(r, 0, sizeof *r);
}

static double median_of(double *v, int n)
{
    if (n <= 0) return NAN;
    float *t = malloc(sizeof(float) * (size_t)n);
    if (!t) return NAN;
    for (int i = 0; i < n; i++) t[i] = (float)v[i];
    double m = pm_median_inplace(t, (size_t)n);
    free(t);
    return m;
}

int pm_seeing_measure(const PmImage *img, int c, const PmSeeingParams *p, PmSeeingResult *r,
                      char *msg, size_t len)
{
    memset(r, 0, sizeof *r);
    if (msg && len) msg[0] = '\0';
    int maxdet = 3000;
    PmStar *det = malloc(sizeof(PmStar) * (size_t)maxdet);
    if (!det) return -1;
    int nd = pm_detect_stars(img, c, 5, det, maxdet);
    r->n_detected = nd;
    if (nd < 1) {
        snprintf(msg, len, _("no se detectaron estrellas"));
        free(det);
        return -1;
    }

    /* Primera estimación del FWHM: momentos de las 30 más brillantes que
     * no estén saturadas. */
    double fw[30];
    int nf = 0;
    PmPhotParams pp;
    pm_phot_defaults(&pp);
    pp.r_ap = 4; pp.r_in = 8; pp.r_out = 12;
    pp.gain = p->gain; pp.rdnoise = p->rdnoise;
    for (int i = 0; i < nd && nf < 30; i++) {
        if (det[i].peak >= p->saturation) continue;
        PmPhotResult pr;
        pm_phot_measure(img, c, det[i].x, det[i].y, &pp, &pr);
        if (pr.ok && isfinite(pr.fwhm) && pr.fwhm > 0.5) fw[nf++] = pr.fwhm;
    }
    double fw0 = nf ? median_of(fw, nf) : 3;
    if (!(fw0 > 0.8)) fw0 = 0.8;

    /* Radios según el FWHM. */
    double rfit = p->fit_radius > 0 ? p->fit_radius : fmax(4, 3 * fw0);
    double sep = p->min_sep > 0 ? p->min_sep : fmax(6, 4 * fw0);
    pp.r_ap = fmax(2, 1.5 * fw0);
    pp.r_in = rfit + 1;
    pp.r_out = rfit + 1 + fmax(4, 2 * fw0);
    r->fit_radius = rfit;

    r->stars = calloc((size_t)nd, sizeof(PmSeeingStar));
    if (!r->stars) { free(det); return -1; }
    r->nstars = nd;
    int maxpts = (int)(M_PI * (rfit + 2) * (rfit + 2)) + 16;
    double *rr = malloc(sizeof(double) * (size_t)maxpts), *vv = malloc(sizeof(double) * (size_t)maxpts);
    double *fws = malloc(sizeof(double) * (size_t)nd);
    int used = 0;
    /* Perfil promedio en anillos de 0.25 px. */
    int nb = (int)ceil(rfit / 0.25) + 1;
    double *bs = calloc((size_t)nb, sizeof(double)), *bn = calloc((size_t)nb, sizeof(double));

    for (int i = 0; i < nd; i++) {
        PmSeeingStar *s = &r->stars[i];
        s->x = det[i].x; s->y = det[i].y; s->peak = det[i].peak;
        s->fwhm = s->beta = s->ellip = s->snr = NAN;
        if (det[i].peak >= p->saturation) { s->status = PM_SEE_SATURATED; continue; }
        if (s->x < rfit + 2 || s->y < rfit + 2 || s->x > img->w - rfit - 2 || s->y > img->h - rfit - 2) { s->status = PM_SEE_EDGE; continue; }
        int crowded = 0;
        for (int k = 0; k < nd && !crowded; k++)
            if (k != i && hypot(det[k].x - s->x, det[k].y - s->y) < sep) crowded = 1;
        if (crowded) { s->status = PM_SEE_CROWDED; continue; }
        PmPhotResult ph;
        pm_phot_measure(img, c, s->x, s->y, &pp, &ph);
        if (!ph.ok) { s->status = PM_SEE_BADFIT; continue; }
        s->x = ph.x; s->y = ph.y;
        s->snr = ph.snr;
        s->ellip = ph.ellipticity;
        if (!(ph.snr >= p->min_snr)) { s->status = PM_SEE_LOWSNR; continue; }
        if (isfinite(ph.ellipticity) && ph.ellipticity > p->max_ellip) { s->status = PM_SEE_ELONGATED; continue; }
        if (used >= p->max_stars) { s->status = PM_SEE_EXTRA; continue; }
        int n = pm_radial_profile(img, c, s->x, s->y, rfit, rr, vv, maxpts);
        PmPsfFit f;
        pm_fit_moffat(rr, vv, n, ph.sky, ph.fwhm, &f);
        if (!f.ok || !(f.amp > 0) || f.fwhm < 0.5 || f.fwhm > 4 * rfit) { s->status = PM_SEE_BADFIT; continue; }
        s->fwhm = f.fwhm;
        s->beta = f.beta;
        s->status = PM_SEE_USED;
        fws[used++] = f.fwhm;
    }

    /* Atípicos: más de 3 desviaciones (MAD) de la mediana. */
    double med = used ? median_of(fws, used) : NAN;
    if (used >= 5) {
        double *dv = malloc(sizeof(double) * (size_t)used);
        for (int k = 0; k < used; k++) dv[k] = fabs(fws[k] - med);
        double mad = 1.4826 * median_of(dv, used);
        free(dv);
        if (mad > 0)
            for (int i = 0; i < nd; i++) {
                PmSeeingStar *s = &r->stars[i];
                if (s->status == PM_SEE_USED && fabs(s->fwhm - med) > 3 * mad) s->status = PM_SEE_OUTLIER;
            }
    }
    used = 0;
    double sum = 0, sum2 = 0;
    double *el = malloc(sizeof(double) * (size_t)nd);
    int ne = 0;
    for (int i = 0; i < nd; i++) {
        PmSeeingStar *s = &r->stars[i];
        r->count[s->status]++;
        if (s->status != PM_SEE_USED) continue;
        fws[used++] = s->fwhm;
        sum += s->fwhm;
        sum2 += s->fwhm * s->fwhm;
        if (isfinite(s->ellip)) el[ne++] = s->ellip;
        /* Perfil normalizado de esta estrella al promedio. */
        int n = pm_radial_profile(img, c, s->x, s->y, rfit, rr, vv, maxpts);
        PmPsfFit f;
        pm_fit_moffat(rr, vv, n, NAN, s->fwhm, &f);
        if (!f.ok || !(f.amp > 0)) continue;
        for (int k = 0; k < n; k++) {
            int b = (int)(rr[k] / 0.25);
            if (b < 0 || b >= nb) continue;
            bs[b] += (vv[k] - f.sky) / f.amp;
            bn[b] += 1;
        }
    }
    r->n_used = used;
    if (used > 0) {
        r->fwhm_median = median_of(fws, used);
        r->fwhm_mean = sum / used;
        r->fwhm_sd = used > 1 ? sqrt(fmax(0, (sum2 - used * r->fwhm_mean * r->fwhm_mean) / (used - 1))) : NAN;
        r->ellip_median = ne ? median_of(el, ne) : NAN;
        r->pr = malloc(sizeof(double) * (size_t)nb);
        r->pv = malloc(sizeof(double) * (size_t)nb);
        int np = 0;
        for (int b = 0; b < nb; b++)
            if (bn[b] > 0) { r->pr[np] = (b + 0.5) * 0.25; r->pv[np] = bs[b] / bn[b]; np++; }
        r->np = np;
        pm_fit_moffat(r->pr, r->pv, np, 0, r->fwhm_median, &r->fit);
        pm_fit_gauss(r->pr, r->pv, np, 0, r->fwhm_median, &r->gfit);
        r->fwhm_stack = r->fit.ok ? r->fit.fwhm : NAN;
        r->beta_stack = r->fit.ok ? r->fit.beta : NAN;
        r->fwhm_gauss_stack = r->gfit.ok ? r->gfit.fwhm : NAN;
    } else {
        r->fwhm_stack = r->fwhm_median = r->fwhm_mean = r->fwhm_sd = NAN;
        snprintf(msg, len, _("ninguna estrella pasó los filtros (detectadas %d: %d saturadas, %d con SNR baja, "
                 "%d con vecinas cerca, %d alargadas, %d en el borde)"), nd, r->count[PM_SEE_SATURATED],
                 r->count[PM_SEE_LOWSNR], r->count[PM_SEE_CROWDED], r->count[PM_SEE_ELONGATED], r->count[PM_SEE_EDGE]);
    }
    free(el);
    free(bs); free(bn);
    free(rr); free(vv); free(fws);
    free(det);
    return used > 0 ? 0 : -1;
}
