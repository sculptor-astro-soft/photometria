/* Photometria — fotometría diferencial por lote sobre una serie.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "diffphot.h"
#include "phot.h"
#include "fits.h"
#include "platesolve.h"
#include "stats.h"
#include "timescale.h"
#include "gettext.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pm_dp_defaults(PmDpParams *p)
{
    memset(p, 0, sizeof *p);
    p->ap_fwhm = 1;
    p->ap = 1.5;      /* ×FWHM: buena SNR también en campos poblados (Howell 1989) */
    p->gap = 4;
    p->width = 6;
    p->search = 5;
    p->method = PM_DP_APERTURE;
    p->psf_r = 3.0;
    p->diam = 0;
    p->height = 0;
    p->weights = PM_DP_W_ERR;
}

void pm_dp_init(PmDiffPhot *d)
{
    memset(d, 0, sizeof *d);
    pm_dp_defaults(&d->p);
    for (int j = 0; j < PM_DP_MAXER; j++) d->eref[j] = NAN;
}

void pm_dp_free(PmDiffPhot *d)
{
    free(d->m); free(d->ovx); free(d->ovy); free(d->done); free(d->rap); free(d->field); free(d->psf); free(d->erel); free(d->eredo);
    pm_dp_init(d);
}

void pm_dp_forget(PmDiffPhot *d)
{
    if (!d->nframes) return;
    memset(d->m, 0, sizeof(PmDpMeas) * (size_t)d->nframes * PM_DP_MAX);
    if (d->psf) memset(d->psf, 0, sizeof(PmPsfModel) * (size_t)d->nframes);
    memset(d->done, 0, (size_t)d->nframes);
    memset(d->eredo, 0, (size_t)d->nframes);
    for (size_t q = 0; q < (size_t)d->nframes * PM_DP_MAXER; q++) d->erel[q] = NAN;
    for (int j = 0; j < PM_DP_MAXER; j++) d->eref[j] = NAN;
    for (int i = 0; i < d->nframes; i++) d->rap[i] = NAN;
}

void pm_dp_resize(PmDiffPhot *d, int n)
{
    if (n == d->nframes && d->m) return;
    free(d->m); free(d->ovx); free(d->ovy); free(d->done); free(d->rap); free(d->psf); free(d->erel); free(d->eredo);
    d->m = NULL; d->ovx = d->ovy = d->rap = NULL; d->done = NULL; d->psf = NULL; d->erel = NULL; d->eredo = NULL;
    for (int j = 0; j < PM_DP_MAXER; j++) d->eref[j] = NAN;
    d->nframes = n > 0 ? n : 0;
    if (!d->nframes) return;
    size_t nn = (size_t)d->nframes * PM_DP_MAX;
    d->m = calloc(nn, sizeof(PmDpMeas));
    d->ovx = malloc(nn * sizeof(float));
    d->ovy = malloc(nn * sizeof(float));
    d->done = calloc((size_t)d->nframes, 1);
    d->rap = malloc((size_t)d->nframes * sizeof(float));
    d->psf = calloc((size_t)d->nframes, sizeof(PmPsfModel));
    d->erel = malloc((size_t)d->nframes * PM_DP_MAXER * sizeof(float));
    d->eredo = calloc((size_t)d->nframes, 1);
    if (!d->m || !d->ovx || !d->ovy || !d->done || !d->rap || !d->psf || !d->erel || !d->eredo) { pm_dp_resize(d, 0); return; }
    for (size_t i = 0; i < nn; i++) d->ovx[i] = d->ovy[i] = NAN;
    for (size_t q = 0; q < (size_t)d->nframes * PM_DP_MAXER; q++) d->erel[q] = NAN;
    for (int i = 0; i < d->nframes; i++) d->rap[i] = NAN;
}

static void auto_name(const PmDiffPhot *d, int role, char *out, size_t n)
{
    const char *pre = role == PM_DP_VAR ? "V" : role == PM_DP_COMP ? "C" : "K";
    for (int k = 1; k < 100; k++) {
        char t[32];
        snprintf(t, sizeof t, "%s%d", pre, k);
        int used = 0;
        for (int j = 0; j < d->nst; j++) if (!strcmp(d->st[j].name, t)) used = 1;
        if (!used) { snprintf(out, n, "%s", t); return; }
    }
    snprintf(out, n, "%s", pre);
}

int pm_dp_add_star(PmDiffPhot *d, int role, double x, double y)
{
    if (d->nst >= PM_DP_MAX) return -1;
    PmDpStar *s = &d->st[d->nst];
    memset(s, 0, sizeof *s);
    s->role = role;
    s->x = x; s->y = y;
    s->cat = NAN;
    s->t1 = s->x2 = s->y2 = s->t2 = NAN;
    auto_name(d, role, s->name, sizeof s->name);
    /* Esa columna queda vacía y los cuadros, pendientes («Medir pendientes» mide
     * de nuevo); las curvas de las demás estrellas siguen valiendo. */
    for (int i = 0; i < d->nframes; i++) {
        memset(pm_dp_meas(d, i, d->nst), 0, sizeof(PmDpMeas));
        d->ovx[(size_t)i * PM_DP_MAX + d->nst] = d->ovy[(size_t)i * PM_DP_MAX + d->nst] = NAN;
        d->done[i] = 0;
    }
    return d->nst++;
}

int pm_dp_add_moving(PmDiffPhot *d, double x, double y, double t1)
{
    int k = pm_dp_add_star(d, PM_DP_VAR, x, y);
    if (k < 0) return k;
    d->st[k].moving = 1;
    d->st[k].t1 = t1;
    int n = 0;
    for (int j = 0; j < d->nst; j++) if (d->st[j].moving) n++;
    snprintf(d->st[k].name, sizeof d->st[k].name, "A%d", n);
    return k;
}

void pm_dp_set_motion(PmDiffPhot *d, int k, double x2, double y2, double t2)
{
    if (k < 0 || k >= d->nst) return;
    PmDpStar *s = &d->st[k];
    s->moving = 1;
    s->x2 = x2; s->y2 = y2; s->t2 = t2;
    for (int i = 0; i < d->nframes; i++) {
        memset(pm_dp_meas(d, i, k), 0, sizeof(PmDpMeas));
        d->ovx[(size_t)i * PM_DP_MAX + k] = d->ovy[(size_t)i * PM_DP_MAX + k] = NAN;
        d->done[i] = 0;
    }
}

void pm_dp_moving_pos(const PmDpStar *st, double jd, double *X, double *Y)
{
    *X = st->x; *Y = st->y;
    if (!st->moving || !isfinite(st->t1) || !isfinite(st->t2) || !isfinite(jd) || st->t2 == st->t1) return;
    double u = (jd - st->t1) / (st->t2 - st->t1);
    *X = st->x + u * (st->x2 - st->x);
    *Y = st->y + u * (st->y2 - st->y);
}

void pm_dp_remove_star(PmDiffPhot *d, int k)
{
    if (k < 0 || k >= d->nst) return;
    memmove(&d->st[k], &d->st[k + 1], sizeof(PmDpStar) * (size_t)(d->nst - k - 1));
    for (int i = 0; i < d->nframes; i++) {
        PmDpMeas *row = pm_dp_meas(d, i, 0);
        memmove(&row[k], &row[k + 1], sizeof(PmDpMeas) * (size_t)(PM_DP_MAX - k - 1));
        memset(&row[PM_DP_MAX - 1], 0, sizeof(PmDpMeas));
        float *ox = d->ovx + (size_t)i * PM_DP_MAX, *oy = d->ovy + (size_t)i * PM_DP_MAX;
        memmove(&ox[k], &ox[k + 1], sizeof(float) * (size_t)(PM_DP_MAX - k - 1));
        memmove(&oy[k], &oy[k + 1], sizeof(float) * (size_t)(PM_DP_MAX - k - 1));
        ox[PM_DP_MAX - 1] = oy[PM_DP_MAX - 1] = NAN;
    }
    d->nst--;
}

int pm_dp_add_erase(PmDiffPhot *d, double x, double y, double ra, double dec)
{
    if (d->ner >= PM_DP_MAXER) return -1;
    int n = 1;
    for (int ok = 0; !ok; n++) {
        char nm[16];
        snprintf(nm, sizeof nm, "B%d", n);
        ok = 1;
        for (int j = 0; j < d->ner; j++) if (!strcmp(d->er[j].name, nm)) ok = 0;
        if (ok) snprintf(d->er[d->ner].name, sizeof d->er[d->ner].name, "%s", nm);
    }
    PmDpErase *e = &d->er[d->ner];
    e->x = x; e->y = y; e->ra = ra; e->dec = dec;
    d->ner++;
    pm_dp_forget(d);
    return d->ner - 1;
}

void pm_dp_remove_erase(PmDiffPhot *d, int j)
{
    if (j < 0 || j >= d->ner) return;
    memmove(&d->er[j], &d->er[j + 1], sizeof(PmDpErase) * (size_t)(d->ner - j - 1));
    d->ner--;
    pm_dp_forget(d);
}

int pm_dp_erase_pos(const PmDiffPhot *d, const PmSeries *s, int i, const PmImage *img, int j, double *x, double *y)
{
    if (j < 0 || j >= d->ner || i < 0 || i >= s->n) return 0;
    const PmDpErase *e = &d->er[j];
    if (i == s->ref) { *x = e->x; *y = e->y; return 2; }
    if (isfinite(e->ra) && isfinite(e->dec) && img && pm_sky2pix(img, e->ra, e->dec, x, y)) return 1;
    const PmFrame *f = &s->f[i];
    if (f->state != PM_FR_OK) return 0;
    PmXform inv;
    if (pm_xform_invert(&f->xf, &inv)) return 0;
    pm_xform_apply(&inv, e->x, e->y, x, y);
    return 2;
}

int pm_dp_predict(const PmDiffPhot *d, const PmSeries *s, int i, int k, double *x, double *y)
{
    if (i < 0 || i >= s->n || k < 0 || k >= d->nst) return 0;
    if (i < d->nframes && isfinite(d->ovx[(size_t)i * PM_DP_MAX + k])) {
        *x = d->ovx[(size_t)i * PM_DP_MAX + k];
        *y = d->ovy[(size_t)i * PM_DP_MAX + k];
        return 1;
    }
    const PmFrame *f = &s->f[i];
    if (i != s->ref && f->state != PM_FR_OK) return 0;
    double X, Y;
    pm_dp_moving_pos(&d->st[k], f->jd, &X, &Y);
    if (i == s->ref) { *x = X; *y = Y; return 1; }
    PmXform inv;
    if (pm_xform_invert(&f->xf, &inv)) return 0;
    pm_xform_apply(&inv, X, Y, x, y);
    return 1;
}

/* PSF: forma del cuadro con las comparaciones y el chequeo (o con estrellas
 * buscadas solas si hay menos de tres), y después cada grupo de estrellas
 * cercanas ajustado junto; con móviles, las estrellas del campo cercanas
 * entran al grupo para que su luz no se cuente en el móvil. */
static void build_psf(const PmDiffPhot *d, int i, const PmImage *img, int c, double fwhm, double sat, PmPsfModel *pm)
{
    double bx[PM_DP_MAX], by[PM_DP_MAX];
    int nb = 0;
    for (int k = 0; k < d->nst && i < d->nframes; k++) {
        const PmDpMeas *m = &d->m[(size_t)i * PM_DP_MAX + k];
        if (d->st[k].role == PM_DP_VAR || d->st[k].moving) continue;
        if ((m->flags & PM_DPF_OK) && !(m->flags & (PM_DPF_SAT | PM_DPF_LOST | PM_DPF_EDGE))) { bx[nb] = m->x; by[nb] = m->y; nb++; }
    }
    int built = nb >= 3 && pm_psf_build(img, c, bx, by, nb, fwhm, sat, pm) == 0;
    if (!built) built = pm_psf_build(img, c, NULL, NULL, 0, fwhm, sat, pm) == 0;
    if (!built) {
        /* sin forma medida: Moffat circular con el FWHM del cuadro */
        pm_psf_circular(pm, fwhm, 3);
        pm->nstars = 0;
    }
}

static void psf_stage(PmDiffPhot *d, const PmSeries *s, int i, const PmImage *img, int c, double fwhm, const PmPhotParams *pp)
{
    PmPsfModel *pm = &d->psf[i];
    if (!pm->ok) build_psf(d, i, img, c, fwhm, pp->saturation, pm);
    double R = d->p.psf_r * pm->fwhm;
    if (R < 4) R = 4;   /* con estrellas muy chicas (FWHM ~ 2 px) hacen falta píxeles */
    /* Objetos a ajustar: las estrellas marcadas y las del campo junto a los móviles. */
    enum { MAXO = PM_DP_MAX + 64 };
    PmPsfStar o[MAXO];
    int owner[MAXO], no = 0;
    for (int k = 0; k < d->nst; k++) {
        PmDpMeas *m = pm_dp_meas(d, i, k);
        if (!m->flags || (m->flags & PM_DPF_EDGE)) continue;
        memset(&o[no], 0, sizeof o[no]);
        o[no].x = m->x; o[no].y = m->y;
        o[no].fixed = (m->flags & PM_DPF_MANUAL) != 0;
        owner[no++] = k;
    }
    int nmarked = no;
    if (d->nfield && i >= 0 && i < s->n) {
        PmXform inv;
        int ok = i == s->ref || !pm_xform_invert(&s->f[i].xf, &inv);
        for (int q = 0; q < d->nfield && ok && no < MAXO; q++) {
            double fx = d->field[q].x, fy = d->field[q].y;
            if (i != s->ref) pm_xform_apply(&inv, d->field[q].x, d->field[q].y, &fx, &fy);
            int near = 0;
            for (int j = 0; j < nmarked && !near; j++) if (hypot(o[j].x - fx, o[j].y - fy) < 2 * R + 2 * pm->fwhm) near = 1;
            if (!near) continue;
            memset(&o[no], 0, sizeof o[no]);
            o[no].x = fx; o[no].y = fy;
            owner[no++] = -1;
        }
    }
    /* Grupos: vecinos a menos de 2R + 1 (unión simple). */
    int grp[MAXO];
    for (int a = 0; a < no; a++) grp[a] = a;
    for (int a = 0; a < no; a++)
        for (int b = a + 1; b < no; b++)
            if (hypot(o[a].x - o[b].x, o[a].y - o[b].y) < 2 * R + 1) {
                int ga = grp[a], gb = grp[b];
                for (int z = 0; z < no; z++) if (grp[z] == gb) grp[z] = ga;
            }
    char done[MAXO] = { 0 };
    for (int a = 0; a < no; a++) {
        if (done[a]) continue;
        PmPsfStar g[16];
        int gi[16], ng = 0;
        for (int b = a; b < no; b++) if (grp[b] == grp[a] && !done[b] && ng < 16) { g[ng] = o[b]; gi[ng++] = b; done[b] = 1; }
        for (int b = a; b < no; b++) if (grp[b] == grp[a]) done[b] = 1;   /* grupos de más de 16: el resto queda sin ajustar */
        int r = pm_psf_fit_group(img, c, pm, g, ng, R, 1.5, pp->gain, pp->rdnoise, pp->saturation);
        for (int z = 0; z < ng; z++) {
            int k = owner[gi[z]];
            if (k < 0) continue;
            PmDpMeas *m = pm_dp_meas(d, i, k);
            if (r == 0 && g[z].ok && g[z].flux > 0) {
                m->flux = (float)g[z].flux;
                m->err = (float)(1.0857 * g[z].flux_err / g[z].flux);
                m->x = (float)g[z].x; m->y = (float)g[z].y;
                m->sky = (float)g[z].bg;
                m->qfit = (float)g[z].qfit;
                m->flags |= PM_DPF_OK;
            } else m->flags &= (unsigned char)~PM_DPF_OK;
        }
    }
}

static int cmpf(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/* Transparencia del cuadro i relativa a la referencia: mediana del cociente
 * de flujos de las comparaciones medidas en los dos (NaN si no se puede). */
static double transp(const PmDiffPhot *d, const PmSeries *s, int i)
{
    int r = s->ref;
    if (i == r) return 1;
    if (r < 0 || r >= d->nframes || i < 0 || i >= d->nframes || !d->done[r]) return NAN;
    double v[PM_DP_MAX];
    int n = 0;
    for (int k = 0; k < d->nst; k++) {
        if (d->st[k].role != PM_DP_COMP) continue;
        const PmDpMeas *a = &d->m[(size_t)i * PM_DP_MAX + k], *b = &d->m[(size_t)r * PM_DP_MAX + k];
        unsigned char bad = PM_DPF_SAT | PM_DPF_EDGE | PM_DPF_BLEND;
        if ((a->flags & PM_DPF_OK) && (b->flags & PM_DPF_OK) && !(a->flags & bad) && !(b->flags & bad) && a->flux > 0 && b->flux > 0)
            v[n++] = a->flux / b->flux;
    }
    if (!n) return NAN;
    qsort(v, (size_t)n, sizeof *v, cmpf);
    return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

int pm_dp_clean_image(const PmDiffPhot *d, const PmSeries *s, int i, PmImage *img, PmPsfModel *pm, float *rel, int *blocked)
{
    if (blocked) *blocked = 0;
    if (rel) for (int j = 0; j < PM_DP_MAXER; j++) rel[j] = NAN;
    if (!d->ner || !img || i < 0 || i >= s->n) return 0;
    int c = img->nchan == 3 ? 1 : 0;
    double fwhm = s->f[i].fwhm;
    if (!(fwhm > 0.5 && fwhm < 50)) fwhm = 3;
    if (!pm->ok) build_psf(d, i, img, c, fwhm, d->p.saturation, pm);
    double R = d->p.psf_r * pm->fwhm;
    if (R < 4) R = 4;
    double tr = transp(d, s, i);
    PmPhotParams pp;
    pm_phot_defaults(&pp);
    pm_phot_from_header(&pp, img->hdr);
    if (d->p.gain > 0) pp.gain = d->p.gain;
    if (d->p.rdnoise > 0) pp.rdnoise = d->p.rdnoise;
    /* Objetos: las estrellas a borrar (owner = −1 − j) y las marcadas cerca de ellas (owner = k). */
    enum { MAXO = PM_DP_MAXER + PM_DP_MAX };
    PmPsfStar o[MAXO];
    int owner[MAXO], hidden[MAXO], no = 0;
    for (int j = 0; j < d->ner; j++) {
        double x, y;
        if (!pm_dp_erase_pos(d, s, i, img, j, &x, &y)) continue;
        if (x < -R || y < -R || x > img->w + R || y > img->h + R) continue;
        memset(&o[no], 0, sizeof o[no]);
        o[no].x = x; o[no].y = y;
        hidden[no] = 0;
        owner[no++] = -1 - j;
    }
    int ne = no;
    if (!ne) return 0;
    for (int k = 0; k < d->nst; k++) {
        double x, y;
        const PmDpMeas *m = i < d->nframes ? &d->m[(size_t)i * PM_DP_MAX + k] : NULL;
        if (m && m->flags) { x = m->x; y = m->y; }
        else if (!pm_dp_predict(d, s, i, k, &x, &y)) continue;
        int near = 0;
        for (int a = 0; a < ne; a++) {
            double dd = hypot(o[a].x - x, o[a].y - y);
            if (dd < 2 * R + 2 * pm->fwhm) near = 1;
            if (dd < 1.5 * pm->fwhm) hidden[a] = 1;   /* demasiado cerca para separarlas solo con la forma */
        }
        if (!near) continue;
        memset(&o[no], 0, sizeof o[no]);
        o[no].x = x; o[no].y = y;
        hidden[no] = 0;
        owner[no++] = k;
    }
    /* Una estrella tapada: posición fija (la del alineado o el WCS) y, si se
     * conoce, el flujo de la referencia por la transparencia del cuadro. */
    for (int a = 0; a < ne; a++) {
        if (!hidden[a]) continue;
        int j = -1 - owner[a];
        o[a].fixed = 1;
        if (isfinite(d->eref[j]) && isfinite(tr)) { o[a].fixflux = 1; o[a].flux = d->eref[j] * tr; }
        else if (blocked) (*blocked)++;
    }
    int grp[MAXO];
    for (int a = 0; a < no; a++) grp[a] = a;
    for (int a = 0; a < no; a++)
        for (int b = a + 1; b < no; b++)
            if (hypot(o[a].x - o[b].x, o[a].y - o[b].y) < 2 * R + 1) {
                int ga = grp[a], gb = grp[b];
                for (int z = 0; z < no; z++) if (grp[z] == gb) grp[z] = ga;
            }
    PmPsfStar sub[PM_DP_MAXER];
    int nsub = 0;
    char done[MAXO] = { 0 };
    for (int a = 0; a < no; a++) {
        if (done[a]) continue;
        PmPsfStar g[16];
        int gi[16], ng = 0, has = 0;
        /* primero las estrellas a borrar del grupo, para que no queden afuera si son más de 16 */
        for (int pass = 0; pass < 2; pass++)
            for (int b = a; b < no; b++)
                if (grp[b] == grp[a] && !done[b] && ng < 16 && ((owner[b] < 0) == (pass == 0))) {
                    g[ng] = o[b]; gi[ng++] = b; done[b] = 1; has |= owner[b] < 0;
                }
        for (int b = a; b < no; b++) if (grp[b] == grp[a]) done[b] = 1;
        if (!has) continue;
        int r = pm_psf_fit_group(img, c, pm, g, ng, R, 1.0, pp.gain, pp.rdnoise, d->p.saturation);
        if (r) continue;
        for (int z = 0; z < ng; z++) {
            int ow = owner[gi[z]];
            if (ow >= 0 || !g[z].ok || !(g[z].flux > 0)) continue;
            sub[nsub++] = g[z];
            int j = -1 - ow;
            if (rel && !hidden[gi[z]] && isfinite(tr) && tr > 0) rel[j] = (float)(g[z].flux / tr);
        }
    }
    pm_psf_subtract(img, c, pm, sub, nsub, fmax(8 * pm->fwhm, R + 2 * pm->fwhm));
    return nsub;
}

static void aperture_pass(PmDiffPhot *d, const PmSeries *s, int i, const PmImage *img, int c, const PmPhotParams *pp, double rap, double search)
{
    for (int k = 0; k < d->nst; k++) {
        PmDpMeas *m = pm_dp_meas(d, i, k);
        memset(m, 0, sizeof *m);
        double x0, y0;
        if (!pm_dp_predict(d, s, i, k, &x0, &y0)) continue;
        int manual = isfinite(d->ovx[(size_t)i * PM_DP_MAX + k]);
        double cx = x0, cy = y0;
        unsigned char fl = manual ? PM_DPF_MANUAL : 0;
        if (x0 - pp->r_out < 0 || y0 - pp->r_out < 0 || x0 + pp->r_out > img->w || y0 + pp->r_out > img->h) fl |= PM_DPF_EDGE;
        if (!manual) {
            int ok = pm_centroid(img, c, &cx, &cy, fmax(rap, search), pp->r_in, pp->r_out);
            if (!ok || !isfinite(cx) || hypot(cx - x0, cy - y0) > search) { cx = x0; cy = y0; fl |= PM_DPF_LOST; }
        }
        PmPhotResult r;
        pm_phot_measure(img, c, cx, cy, pp, &r);
        m->x = (float)cx; m->y = (float)cy;
        m->sky = (float)r.sky;
        m->peak = (float)r.peak;
        if (r.ok && r.flux > 0 && isfinite(r.mag_err)) {
            m->flux = (float)r.flux;
            m->err = (float)r.mag_err;
            fl |= PM_DPF_OK;
        }
        if (r.n_saturated > 0) fl |= PM_DPF_SAT;
        m->flags = fl;
    }
}

void pm_dp_measure_frame(PmDiffPhot *d, const PmSeries *s, int i, const PmImage *img)
{
    if (i < 0 || i >= d->nframes) return;
    int c = img->nchan == 3 ? 1 : 0;
    double fwhm = s->f[i].fwhm;
    if (!(fwhm > 0.5 && fwhm < 50)) fwhm = 3;
    double rap = d->p.ap_fwhm ? d->p.ap * fwhm : d->p.ap;
    if (rap < 1.5) rap = 1.5;
    d->rap[i] = (float)rap;
    PmPhotParams p;
    pm_phot_defaults(&p);
    pm_phot_from_header(&p, img->hdr);
    if (d->p.gain > 0) p.gain = d->p.gain;
    if (d->p.rdnoise > 0) p.rdnoise = d->p.rdnoise;
    p.dark = 0;
    p.saturation = d->p.saturation;
    p.r_ap = rap;
    p.r_in = rap + (d->p.gap > 0 ? d->p.gap : 0);
    p.r_out = p.r_in + (d->p.width >= 1 ? d->p.width : 1);
    p.recenter = 0;
    double search = d->p.search > 0 ? d->p.search : 5;
    memset(&d->psf[i], 0, sizeof d->psf[i]);
    d->eredo[i] = 0;
    for (int j = 0; j < PM_DP_MAXER; j++) d->erel[(size_t)i * PM_DP_MAXER + j] = NAN;
    aperture_pass(d, s, i, img, c, &p, rap, search);
    /* Estrellas a borrar: se restan de una copia y se vuelve a medir sobre ella. */
    PmImage *work = NULL;
    if (d->ner && (work = pm_image_copy(img))) {
        float rel[PM_DP_MAXER];
        int blocked = 0;
        pm_dp_clean_image(d, s, i, work, &d->psf[i], rel, &blocked);
        memcpy(&d->erel[(size_t)i * PM_DP_MAXER], rel, sizeof rel);
        d->eredo[i] = blocked > 0;
        img = work;
        aperture_pass(d, s, i, img, c, &p, rap, search);
    }
    int psf = d->p.method == PM_DP_PSF;
    for (int k = 0; k < d->nst; k++) pm_dp_meas(d, i, k)->qfit = NAN;
    if (psf) psf_stage(d, s, i, img, c, fwhm, &p);
    /* Un móvil que pasa junto a otra estrella marcada, o a una del campo, arruina
     * la fotometría de apertura de las dos. Con PSF se ajustan juntas y solo
     * queda marcado si se acercan a menos de 1 FWHM (no se pueden separar). */
    double lim_marked = psf ? fwhm : p.r_out + rap, lim_field = psf ? fwhm : rap + 2 * fwhm;
    for (int a = 0; a < d->nst; a++) {
        if (!d->st[a].moving) continue;
        PmDpMeas *ma = pm_dp_meas(d, i, a);
        if (!ma->flags) continue;
        for (int k = 0; k < d->nst; k++) {
            if (k == a) continue;
            PmDpMeas *mk = pm_dp_meas(d, i, k);
            if (!mk->flags) continue;
            if (hypot(ma->x - mk->x, ma->y - mk->y) < lim_marked) { mk->flags |= PM_DPF_BLEND; ma->flags |= PM_DPF_BLEND; }
        }
        /* Estrellas del campo sin marcar: en la referencia, contra la posición del móvil a esta hora. */
        if (d->nfield) {
            double ax, ay;
            pm_dp_moving_pos(&d->st[a], s->f[i].jd, &ax, &ay);
            for (int q = 0; q < d->nfield; q++)
                if (hypot(d->field[q].x - ax, d->field[q].y - ay) < lim_field) { ma->flags |= PM_DPF_BLEND; break; }
        }
    }
    d->done[i] = 1;
    if (work) pm_image_free(work);
}

static double seg_dist(double px, double py, double ax, double ay, double bx, double by)
{
    double vx = bx - ax, vy = by - ay, L2 = vx * vx + vy * vy;
    double u = L2 > 0 ? ((px - ax) * vx + (py - ay) * vy) / L2 : 0;
    if (u < 0) u = 0;
    if (u > 1) u = 1;
    return hypot(px - (ax + u * vx), py - (ay + u * vy));
}

/* Estrellas de la referencia junto a la traza de cada móvil (sin el propio
 * móvil ni las estrellas ya marcadas), con al menos el 2 % de su flujo. */
static void find_field(PmDiffPhot *d, const PmSeries *s, const PmImage *ref)
{
    free(d->field);
    d->field = NULL;
    d->nfield = 0;
    int any = 0;
    for (int k = 0; k < d->nst; k++) any |= d->st[k].moving && isfinite(d->st[k].t2);
    if (!any || !ref) return;
    enum { MAXD = 3000 };
    PmStar *det = malloc(sizeof(PmStar) * MAXD);
    if (!det) return;
    int c = ref->nchan == 3 ? 1 : 0;
    int nd = pm_detect_stars(ref, c, 5, det, MAXD);
    d->field = malloc(sizeof(PmStar) * (size_t)(nd > 0 ? nd : 1));
    double jr = s->f[s->ref].jd;
    for (int k = 0; k < d->nst; k++) {
        PmDpStar *a = &d->st[k];
        if (!a->moving || !isfinite(a->t2)) continue;
        double ax, ay, aflux = 0;
        pm_dp_moving_pos(a, jr, &ax, &ay);
        for (int q = 0; q < nd; q++) if (hypot(det[q].x - ax, det[q].y - ay) < 4) aflux = fmax(aflux, det[q].flux);
        for (int q = 0; q < nd; q++) {
            if (hypot(det[q].x - ax, det[q].y - ay) < 4) continue;           /* el móvil mismo */
            if (seg_dist(det[q].x, det[q].y, a->x, a->y, a->x2, a->y2) > 40) continue;
            if (aflux > 0 && det[q].flux < 0.02 * aflux) continue;             /* aporta menos de 0.02 mag */
            int marked = 0;
            for (int j = 0; j < d->nst; j++) if (!d->st[j].moving && hypot(det[q].x - d->st[j].x, det[q].y - d->st[j].y) < 3) marked = 1;
            for (int j = 0; j < d->ner; j++) if (hypot(det[q].x - d->er[j].x, det[q].y - d->er[j].y) < 3) marked = 1;   /* se borra */
            if (marked) continue;
            int dup = 0;
            for (int j = 0; j < d->nfield; j++) if (hypot(det[q].x - d->field[j].x, det[q].y - d->field[j].y) < 1) dup = 1;
            if (!dup) d->field[d->nfield++] = det[q];
        }
    }
    free(det);
}

int pm_dp_measure_all(PmDiffPhot *d, const PmSeries *s, const PmMasters *m, const PmCalibParams *cp,
                      int only_pending, PmDpProgress cb, void *cbd, char *msg, size_t len)
{
    if (msg && len) msg[0] = '\0';
    pm_dp_resize(d, s->n);
    if (!d->nframes || !d->nst) { if (msg) snprintf(msg, len, _("no hay estrellas marcadas")); return 0; }
    int n = 0, fails = 0;
    /* Con móviles: las estrellas del campo junto a su traza, de la referencia (una lectura más). */
    {
        int any = 0;
        for (int k = 0; k < d->nst; k++) any |= d->st[k].moving && isfinite(d->st[k].t2);
        if (any && s->ref >= 0 && s->ref < s->n) {
            char m2[512];
            PmImage *ri = pm_series_load_frame(s, s->ref, m, cp, m2, sizeof m2);
            find_field(d, s, ri);
            if (ri) pm_image_free(ri);
        }
    }
    /* La referencia primero: la transparencia de cada cuadro se mide contra ella
     * (para el flujo de las estrellas a borrar tapadas por un móvil). */
    int nredo = 0;
    for (int o = -1; o < s->n; o++) {
        int i = o < 0 ? s->ref : o;
        if (i < 0 || i >= s->n || (o >= 0 && i == s->ref)) continue;
        const PmFrame *f = &s->f[i];
        if (f->excluded && !(o < 0 && d->ner)) continue;
        if (i != s->ref && f->state != PM_FR_OK) continue;
        if (only_pending && d->done[i]) continue;
        if (cb && cb(i, s->n, f->name, cbd)) { if (msg) snprintf(msg, len, _("cancelado")); return -1; }
        char m2[512];
        PmImage *img = pm_series_load_frame(s, i, m, cp, m2, sizeof m2);
        if (!img) { fails++; continue; }
        pm_dp_measure_frame(d, s, i, img);
        pm_image_free(img);
        if (!f->excluded) n++;
        nredo += d->eredo[i];
    }
    /* Flujo de cada estrella a borrar (mediana donde está aislada) y otra
     * pasada por los cuadros donde un móvil la tapaba. */
    if (d->ner) {
        float *v = malloc(sizeof(float) * (size_t)d->nframes);
        for (int j = 0; j < d->ner && v; j++) {
            int nv = 0;
            for (int i = 0; i < d->nframes; i++) {
                float r = d->erel[(size_t)i * PM_DP_MAXER + j];
                if (d->done[i] && isfinite(r) && r > 0) v[nv++] = r;
            }
            d->eref[j] = nv ? pm_median_inplace(v, (size_t)nv) : NAN;
        }
        free(v);
        for (int i = 0; i < s->n && nredo; i++) {
            if (!d->eredo[i] || !d->done[i]) continue;
            if (cb && cb(i, s->n, s->f[i].name, cbd)) { if (msg) snprintf(msg, len, _("cancelado")); return -1; }
            char m2[512];
            PmImage *img = pm_series_load_frame(s, i, m, cp, m2, sizeof m2);
            if (!img) continue;
            pm_dp_measure_frame(d, s, i, img);
            pm_image_free(img);
        }
    }
    if (fails && msg) snprintf(msg, len, _("%d cuadros no se pudieron leer"), fails);
    return n;
}

int pm_dp_write_clean(PmDiffPhot *d, const PmSeries *s, const PmMasters *m, const PmCalibParams *cp, const char *dir,
                      PmDpProgress cb, void *cbd, char *msg, size_t len)
{
    if (msg && len) msg[0] = '\0';
    if (!d->ner) { if (msg) snprintf(msg, len, _("no hay estrellas para borrar")); return 0; }
    pm_dp_resize(d, s->n);
    int n = 0, fails = 0;
    for (int i = 0; i < s->n; i++) {
        const PmFrame *f = &s->f[i];
        if (f->excluded || (i != s->ref && f->state != PM_FR_OK)) continue;
        if (cb && cb(i, s->n, f->name, cbd)) { if (msg) snprintf(msg, len, _("cancelado")); return -1; }
        char m2[512];
        PmImage *img = pm_series_load_frame(s, i, m, cp, m2, sizeof m2);
        if (!img) { fails++; continue; }
        /* Con la serie medida, la PSF y las posiciones de ese cuadro ya están. */
        PmPsfModel pm = d->done[i] ? d->psf[i] : (PmPsfModel){ 0 };
        int nb = 0, ns = pm_dp_clean_image(d, s, i, img, &pm, NULL, &nb);
        char base[256], path[1024], hist[160];
        snprintf(base, sizeof base, "%s", f->name);
        char *dot = strrchr(base, '.');
        if (dot && dot != base) *dot = 0;
        if (dot && !strcmp(dot + 1, "gz")) { char *d2 = strrchr(base, '.'); if (d2 && d2 != base) *d2 = 0; }
        snprintf(path, sizeof path, "%s/%s_limpio.fits", dir, base);
        snprintf(hist, sizeof hist, "Photometria: %d estrellas restadas con la PSF (Moffat, FWHM %.2f px)", ns, pm.fwhm);
        if (img->hdr) pm_header_add_history(img->hdr, hist);
        char m3[512];
        if (pm_fits_write(path, img, -32, m3, sizeof m3)) fails++;
        else n++;
        (void)nb;
        pm_image_free(img);
    }
    if (fails && msg) snprintf(msg, len, _("%d cuadros no se pudieron leer o escribir"), fails);
    return n;
}

static int usable(const PmDpMeas *m)
{
    return (m->flags & PM_DPF_OK) && !(m->flags & (PM_DPF_SAT | PM_DPF_EDGE | PM_DPF_BLEND)) && m->flux > 0;
}

static int cmpd(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

/* Referencia de cada comparación de la curva de k: catálogo o mediana instrumental. */
static int comp_refs(const PmDiffPhot *d, const PmSeries *s, int k, int *comps, double *ref, int *allcat)
{
    int nf = s->n < d->nframes ? s->n : d->nframes, nc = 0;
    *allcat = 1;
    for (int j = 0; j < d->nst; j++)
        if (d->st[j].role == PM_DP_COMP && j != k) { comps[nc++] = j; if (!isfinite(d->st[j].cat)) *allcat = 0; }
    double *tmp = malloc(sizeof(double) * (size_t)(nf > 0 ? nf : 1));
    for (int q = 0; q < nc; q++) {
        int j = comps[q], t = 0;
        if (*allcat) { ref[q] = d->st[j].cat; continue; }
        for (int i = 0; i < nf; i++) {
            const PmDpMeas *m = &d->m[(size_t)i * PM_DP_MAX + j];
            if (!s->f[i].excluded && usable(m)) tmp[t++] = -2.5 * log10(m->flux);
        }
        if (t) { qsort(tmp, (size_t)t, sizeof(double), cmpd); ref[q] = t % 2 ? tmp[t / 2] : 0.5 * (tmp[t / 2 - 1] + tmp[t / 2]); }
        else ref[q] = NAN;
    }
    free(tmp);
    return nc;
}

/* Pesos constantes por comparación (Broeg et al. 2005). wq y sq por índice en comps. */
static void broeg(const PmDiffPhot *d, const PmSeries *s, const int *comps, const double *ref, int nc, double *wq, double *sq)
{
    int nf = s->n < d->nframes ? s->n : d->nframes;
    for (int q = 0; q < nc; q++) { wq[q] = isfinite(ref[q]) ? 1 : 0; sq[q] = NAN; }
    if (nc < 2) return;
    double *r = malloc(sizeof(double) * (size_t)(nf > 0 ? nf : 1));
    for (int it = 0; it < 8; it++) {
        double nw[PM_DP_MAX], change = 0;
        for (int q = 0; q < nc; q++) {
            nw[q] = 0;
            if (!isfinite(ref[q])) continue;
            int m = 0;
            for (int i = 0; i < nf; i++) {
                if (s->f[i].excluded) continue;
                const PmDpMeas *mq = &d->m[(size_t)i * PM_DP_MAX + comps[q]];
                if (!usable(mq)) continue;
                double sw = 0, swz = 0;
                for (int p = 0; p < nc; p++) {
                    if (p == q || !(wq[p] > 0)) continue;
                    const PmDpMeas *mp = &d->m[(size_t)i * PM_DP_MAX + comps[p]];
                    if (!usable(mp)) continue;
                    sw += wq[p];
                    swz += wq[p] * (-2.5 * log10(mp->flux) - ref[p]);
                }
                if (sw > 0) r[m++] = -2.5 * log10(mq->flux) - ref[q] - swz / sw;
            }
            if (m < 3) continue;
            double mu = 0, ss = 0;
            for (int z = 0; z < m; z++) mu += r[z] / m;
            for (int z = 0; z < m; z++) ss += (r[z] - mu) * (r[z] - mu);
            sq[q] = sqrt(ss / (m - 1));
            nw[q] = 1 / (sq[q] * sq[q] + 1e-8);
        }
        for (int q = 0; q < nc; q++) { change = fmax(change, fabs(nw[q] - wq[q]) / fmax(nw[q], 1e-30)); wq[q] = nw[q]; }
        if (change < 1e-4) break;
    }
    free(r);
}

int pm_dp_comp_weights(const PmDiffPhot *d, const PmSeries *s, int k, double *w, double *rms)
{
    for (int j = 0; j < PM_DP_MAX; j++) { w[j] = NAN; if (rms) rms[j] = NAN; }
    int comps[PM_DP_MAX], allcat;
    double ref[PM_DP_MAX], wq[PM_DP_MAX], sq[PM_DP_MAX];
    int nc = comp_refs(d, s, k, comps, ref, &allcat);
    if (!nc) return 0;
    broeg(d, s, comps, ref, nc, wq, sq);
    double t = 0;
    for (int q = 0; q < nc; q++) t += wq[q];
    for (int q = 0; q < nc; q++) { w[comps[q]] = t > 0 ? wq[q] / t : NAN; if (rms) rms[comps[q]] = sq[q]; }
    return nc;
}

int pm_dp_curve(const PmDiffPhot *d, const PmSeries *s, int k, double *mag, double *err, int *ncomp)
{
    int nf = s->n < d->nframes ? s->n : d->nframes;
    for (int i = 0; i < s->n; i++) { mag[i] = err[i] = NAN; if (ncomp) ncomp[i] = 0; }
    if (k < 0 || k >= d->nst) return 0;
    int comps[PM_DP_MAX], allcat;
    double ref[PM_DP_MAX], wq[PM_DP_MAX], sq[PM_DP_MAX];
    int nc = comp_refs(d, s, k, comps, ref, &allcat);
    if (!nc) return 0;
    int bw = d->p.weights == PM_DP_W_BROEG && nc >= 2;
    if (bw) broeg(d, s, comps, ref, nc, wq, sq);
    /* Sin catálogo: relativo al ensamble (−2.5·log de la suma de los flujos medianos). */
    double ens = 0;
    if (!allcat) {
        double sf = 0;
        for (int q = 0; q < nc; q++) if (isfinite(ref[q])) sf += pow(10, -0.4 * ref[q]);
        ens = sf > 0 ? -2.5 * log10(sf) : NAN;
    }
    int maxc = 0;
    for (int i = 0; i < nf; i++) {
        if (s->f[i].excluded) continue;   /* las estrellas sin medir no son «usables» */
        const PmDpMeas *mv = pm_dp_meas((PmDiffPhot *)d, i, k);
        if (!usable(mv)) continue;
        /* Centelleo: independiente para cada estrella (separadas más que el
         * tamaño de la turbulencia), se suma al error de todas. */
        double sc = 1.0857 * pm_scintillation(d->p.diam, s->f[i].exptime, s->f[i].airmass, d->p.height), sc2 = sc * sc;
        double sw = 0, swz = 0;
        int used = 0;
        for (int q = 0; q < nc; q++) {
            const PmDpMeas *mc = pm_dp_meas((PmDiffPhot *)d, i, comps[q]);
            if (!usable(mc) || !isfinite(ref[q])) continue;
            double e2 = (double)mc->err * mc->err + sc2, w = bw ? wq[q] : 1 / (e2 + 1e-6);
            if (!(w > 0)) continue;
            sw += w;
            swz += w * (-2.5 * log10(mc->flux) - ref[q]);
            used++;
        }
        if (!used) continue;
        double zp = swz / sw;
        mag[i] = -2.5 * log10(mv->flux) - zp - (allcat ? 0 : ens);
        err[i] = sqrt((double)mv->err * mv->err + sc2 + 1 / sw);
        if (ncomp) ncomp[i] = used;
        if (used > maxc) maxc = used;
    }
    return maxc;
}

/* Posición geocéntrica del Sol (Meeus, cap. 25, precisión ~0.01°), en UA,
 * ecuatoriales de la fecha. Alcanza para el HJD a ~1 s. */
double pm_helio_correction(double jd, double ra_deg, double dec_deg)
{
    if (!isfinite(jd) || !isfinite(ra_deg) || !isfinite(dec_deg)) return NAN;
    const double D = M_PI / 180;
    double T = (jd - 2451545.0) / 36525;
    double L0 = 280.46646 + 36000.76983 * T + 0.0003032 * T * T;
    double M = 357.52911 + 35999.05029 * T - 0.0001537 * T * T;
    double e = 0.016708634 - 0.000042037 * T;
    double C = (1.914602 - 0.004817 * T - 0.000014 * T * T) * sin(M * D) + (0.019993 - 0.000101 * T) * sin(2 * M * D) +
               0.000289 * sin(3 * M * D);
    double lam = (L0 + C) * D, nu = (M + C) * D;
    double R = 1.000001018 * (1 - e * e) / (1 + e * cos(nu));
    double eps = (23.439291 - 0.0130042 * T) * D;
    double X = R * cos(lam), Y = R * cos(eps) * sin(lam), Z = R * sin(eps) * sin(lam);
    double a = ra_deg * D, dd = dec_deg * D;
    double proj = X * cos(dd) * cos(a) + Y * cos(dd) * sin(a) + Z * sin(dd);
    return -499.004784 * proj / 86400.0;
}

static void csv_name(FILE *f, const char *s)
{
    for (; *s; s++) fputc(*s == ',' || *s == '"' ? '_' : *s, f);
}

int pm_dp_export_csv(const PmDiffPhot *d, const PmSeries *s, double ra, double dec, const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    int n = s->n;
    double *mag[PM_DP_MAX] = { 0 }, *err[PM_DP_MAX] = { 0 };
    int *nc = calloc((size_t)(n > 0 ? n : 1), sizeof(int));
    for (int k = 0; k < d->nst; k++) {
            mag[k] = malloc(sizeof(double) * (size_t)(n > 0 ? n : 1));
            err[k] = malloc(sizeof(double) * (size_t)(n > 0 ? n : 1));
            pm_dp_curve(d, s, k, mag[k], err[k], d->st[k].role == PM_DP_VAR ? nc : NULL);
        }
    fprintf(f, "n,archivo,jd_utc_mitad,hjd_utc,bjd_tdb,masa_aire,excluido,fwhm_px,apertura_px,comparaciones");
    for (int k = 0; k < d->nst; k++) { fputc(',', f); csv_name(f, d->st[k].name); fputs("_dm,", f); csv_name(f, d->st[k].name); fputs("_err", f); }
    for (int k = 0; k < d->nst; k++) {
        const char *cols[] = { "_x", "_y", "_flujo", "_err_inst", "_cielo", "_pico", "_banderas" };
        for (int c = 0; c < 7; c++) { fputc(',', f); csv_name(f, d->st[k].name); fputs(cols[c], f); }
    }
    fputc('\n', f);
    for (int i = 0; i < n && i < d->nframes; i++) {
        const PmFrame *fr = &s->f[i];
        int any = 0;
        for (int k = 0; k < d->nst; k++) any |= pm_dp_meas((PmDiffPhot *)d, i, k)->flags != 0;
        if (!any) continue;
        double hc = pm_helio_correction(fr->jd, ra, dec);
        fprintf(f, "%d,\"%s\",%.6f,", i + 1, fr->name, fr->jd);
        if (isfinite(hc)) fprintf(f, "%.6f", fr->jd + hc);
        fputc(',', f);
        double bjd = pm_bjd_tdb(fr->jd, ra, dec);
        if (isfinite(bjd)) fprintf(f, "%.6f", bjd);
        fprintf(f, ",%.4f,%d,%.3f,%.2f,%d", fr->airmass, fr->excluded, fr->fwhm, d->rap[i], nc[i]);
        for (int k = 0; k < d->nst; k++) {
            if (isfinite(mag[k][i])) fprintf(f, ",%.4f,%.4f", mag[k][i], err[k][i]);
            else fputs(",,", f);
        }
        for (int k = 0; k < d->nst; k++) {
            const PmDpMeas *m = pm_dp_meas((PmDiffPhot *)d, i, k);
            /* Posiciones en la convención FITS (centro del primer píxel en 1). */
            fprintf(f, ",%.2f,%.2f,%.1f,%.4f,%.1f,%.0f,%d", m->x + 0.5, m->y + 0.5, m->flux, m->err, m->sky, m->peak, m->flags);
        }
        fputc('\n', f);
    }
    for (int k = 0; k < d->nst; k++) { free(mag[k]); free(err[k]); }
    free(nc);
    return fclose(f) == 0 ? 0 : -1;
}

int pm_dp_export_aavso(const PmDiffPhot *d, const PmSeries *s, int k, const char *obscode, const char *starname,
                       const char *filter, double ra, double dec, const char *path, char *msg, size_t len)
{
    if (msg && len) msg[0] = '\0';
    if (k < 0 || k >= d->nst) return -1;
    int comps[PM_DP_MAX], nc = 0, allcat = 1, chk = -1;
    for (int j = 0; j < d->nst; j++) {
        if (d->st[j].role == PM_DP_COMP) { comps[nc++] = j; if (!isfinite(d->st[j].cat)) allcat = 0; }
        if (d->st[j].role == PM_DP_CHECK && chk < 0) chk = j;
    }
    if (!nc) { snprintf(msg, len, _("no hay comparaciones")); return -1; }
    if (!allcat && nc > 1) {
        snprintf(msg, len, _("el formato de la AAVSO pide la magnitud de catálogo de cada comparación del ensamble "
                             "(o una sola comparación, como DIF)"));
        return -1;
    }
    int n = s->n;
    double *mv = malloc(sizeof(double) * (size_t)n), *ev = malloc(sizeof(double) * (size_t)n);
    double *mk = malloc(sizeof(double) * (size_t)n), *ek = malloc(sizeof(double) * (size_t)n);
    pm_dp_curve(d, s, k, mv, ev, NULL);
    if (chk >= 0) pm_dp_curve(d, s, chk, mk, ek, NULL);
    FILE *f = fopen(path, "w");
    if (!f) { free(mv); free(ev); free(mk); free(ek); snprintf(msg, len, _("no se pudo escribir «%s»"), path); return -1; }
    int hjd = isfinite(ra) && isfinite(dec);
    fprintf(f, "#TYPE=EXTENDED\n#OBSCODE=%s\n#SOFTWARE=Sculptor Photometria\n#DELIM=,\n#DATE=%s\n#OBSTYPE=CCD\n",
            obscode && obscode[0] ? obscode : "XXX", hjd ? "HJD" : "JD");
    fprintf(f, "#NAME,DATE,MAG,MERR,FILT,TRANS,MTYPE,CNAME,CMAG,KNAME,KMAG,AMASS,GROUP,CHART,NOTES\n");
    int rows = 0;
    for (int i = 0; i < n && i < d->nframes; i++) {
        if (!isfinite(mv[i])) continue;
        const PmFrame *fr = &s->f[i];
        double t = fr->jd + (hjd ? pm_helio_correction(fr->jd, ra, dec) : 0);
        char cname[40], cmag[24], kname[40] = "na", kmag[24] = "na", am[24] = "na";
        if (allcat) {
            if (nc == 1) { snprintf(cname, sizeof cname, "%s", d->st[comps[0]].name); snprintf(cmag, sizeof cmag, "%.3f", d->st[comps[0]].cat); }
            else { snprintf(cname, sizeof cname, "ENSEMBLE"); snprintf(cmag, sizeof cmag, "na"); }
        } else {
            const PmDpMeas *mc = pm_dp_meas((PmDiffPhot *)d, i, comps[0]);
            snprintf(cname, sizeof cname, "%s", d->st[comps[0]].name);
            snprintf(cmag, sizeof cmag, "%.4f", mc->flux > 0 ? -2.5 * log10(mc->flux) : NAN);
        }
        if (chk >= 0 && isfinite(mk[i])) { snprintf(kname, sizeof kname, "%s", d->st[chk].name); snprintf(kmag, sizeof kmag, "%.4f", mk[i]); }
        if (isfinite(fr->airmass)) snprintf(am, sizeof am, "%.4f", fr->airmass);
        double mag = mv[i];
        if (!allcat) {   /* DIF: la magnitud instrumental de la variable, como pide el formato */
            const PmDpMeas *m = pm_dp_meas((PmDiffPhot *)d, i, k);
            mag = -2.5 * log10(m->flux);
        }
        fprintf(f, "%s,%.6f,%.4f,%.4f,%s,NO,%s,%s,%s,%s,%s,%s,na,na,%s\n", starname && starname[0] ? starname : d->st[k].name, t, mag,
                ev[i], filter && filter[0] ? filter : "CV", allcat ? "STD" : "DIF", cname, cmag, kname, kmag, am, fr->name);
        rows++;
    }
    fclose(f);
    free(mv); free(ev); free(mk); free(ek);
    if (msg) snprintf(msg, len, _("%d observaciones"), rows);
    return 0;
}

int pm_dp_save(const PmDiffPhot *d, const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    fprintf(f, "# Photometria — fotometría diferencial (estrellas en la referencia, coordenadas FITS)\n");
    fprintf(f, "param ap_fwhm=%d ap=%g gap=%g width=%g search=%g saturation=%g gain=%g rdnoise=%g method=%d psf_r=%g diam=%g height=%g weights=%d\n", d->p.ap_fwhm, d->p.ap,
            d->p.gap, d->p.width, d->p.search, d->p.saturation, d->p.gain, d->p.rdnoise, d->p.method, d->p.psf_r, d->p.diam, d->p.height, d->p.weights);
    static const char *rn[] = { "V", "C", "K" };
    for (int k = 0; k < d->nst; k++)
        fprintf(f, "star %s %.3f %.3f %s\n", rn[d->st[k].role], d->st[k].x + 0.5, d->st[k].y + 0.5, d->st[k].name);
    /* La magnitud de catálogo va aparte para no ambiguar el formato. */
    for (int k = 0; k < d->nst; k++)
        if (isfinite(d->st[k].cat)) fprintf(f, "cat %s %.4f\n", d->st[k].name, d->st[k].cat);
    /* Móviles: hora del primer punto, y segundo punto con su hora (JD). */
    for (int k = 0; k < d->nst; k++)
        if (d->st[k].moving) fprintf(f, "move %s %.6f %.3f %.3f %.6f\n", d->st[k].name, d->st[k].t1,
                                     d->st[k].x2 + 0.5, d->st[k].y2 + 0.5, d->st[k].t2);
    /* Estrellas a borrar: posición en la referencia y en el cielo (nan si no hay WCS). */
    for (int j = 0; j < d->ner; j++)
        fprintf(f, "erase %s %.3f %.3f %.7f %.7f\n", d->er[j].name, d->er[j].x + 0.5, d->er[j].y + 0.5, d->er[j].ra, d->er[j].dec);
    return fclose(f) == 0 ? 0 : -1;
}

int pm_dp_load(PmDiffPhot *d, const char *path, char *msg, size_t len)
{
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(msg, len, _("no se pudo abrir «%s»"), path); return -1; }
    PmDiffPhot nd;
    pm_dp_init(&nd);
    char line[512];
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "param ", 6)) {
            char *p = line + 6, *tok;
            while ((tok = strtok(p, " \t\n"))) {
                p = NULL;
                char *eq = strchr(tok, '=');
                if (!eq) continue;
                *eq = 0;
                double v = atof(eq + 1);
                if (!strcmp(tok, "ap_fwhm")) nd.p.ap_fwhm = (int)v;
                else if (!strcmp(tok, "ap")) nd.p.ap = v;
                else if (!strcmp(tok, "gap")) nd.p.gap = v;
                else if (!strcmp(tok, "width")) nd.p.width = v;
                else if (!strcmp(tok, "search")) nd.p.search = v;
                else if (!strcmp(tok, "method")) nd.p.method = (int)v == PM_DP_PSF ? PM_DP_PSF : PM_DP_APERTURE;
                else if (!strcmp(tok, "psf_r")) nd.p.psf_r = v > 0.5 ? v : 3.0;
                else if (!strcmp(tok, "diam")) nd.p.diam = v > 0 ? v : 0;
                else if (!strcmp(tok, "height")) nd.p.height = v;
                else if (!strcmp(tok, "weights")) nd.p.weights = (int)v == PM_DP_W_BROEG ? PM_DP_W_BROEG : PM_DP_W_ERR;
                else if (!strcmp(tok, "saturation")) nd.p.saturation = v;
                else if (!strcmp(tok, "gain")) nd.p.gain = v;
                else if (!strcmp(tok, "rdnoise")) nd.p.rdnoise = v;
            }
        } else if (!strncmp(line, "star ", 5)) {
            char role[8], name[64] = "";
            double x, y;
            int n = sscanf(line + 5, "%7s %lf %lf %31s", role, &x, &y, name);
            if (n < 3 || nd.nst >= PM_DP_MAX) continue;
            int r = role[0] == 'V' ? PM_DP_VAR : role[0] == 'C' ? PM_DP_COMP : PM_DP_CHECK;
            int k = pm_dp_add_star(&nd, r, x - 0.5, y - 0.5);
            if (k >= 0 && n >= 4 && name[0]) snprintf(nd.st[k].name, sizeof nd.st[k].name, "%s", name);
        } else if (!strncmp(line, "move ", 5)) {
            char name[64];
            double t1 = NAN, x2 = NAN, y2 = NAN, t2 = NAN;
            if (sscanf(line + 5, "%63s %lf %lf %lf %lf", name, &t1, &x2, &y2, &t2) >= 2)
                for (int k = 0; k < nd.nst; k++) if (!strcmp(nd.st[k].name, name)) {
                    nd.st[k].moving = 1; nd.st[k].t1 = t1; nd.st[k].x2 = x2 - 0.5; nd.st[k].y2 = y2 - 0.5; nd.st[k].t2 = t2;
                }
        } else if (!strncmp(line, "erase ", 6)) {
            char name[64], sra[32] = "nan", sdec[32] = "nan";
            double x, y;
            if (sscanf(line + 6, "%63s %lf %lf %31s %31s", name, &x, &y, sra, sdec) >= 3 && nd.ner < PM_DP_MAXER) {
                double ra = strtod(sra, NULL), dec = strtod(sdec, NULL);
                PmDpErase *e = &nd.er[nd.ner++];
                snprintf(e->name, sizeof e->name, "%.15s", name);
                e->x = x - 0.5; e->y = y - 0.5;
                e->ra = isfinite(ra) && isfinite(dec) ? ra : NAN;
                e->dec = isfinite(ra) && isfinite(dec) ? dec : NAN;
            }
        } else if (!strncmp(line, "cat ", 4)) {
            char name[64];
            double v;
            if (sscanf(line + 4, "%63s %lf", name, &v) == 2)
                for (int k = 0; k < nd.nst; k++) if (!strcmp(nd.st[k].name, name)) nd.st[k].cat = v;
        }
    }
    fclose(f);
    int nf = d->nframes;
    pm_dp_free(d);
    *d = nd;
    pm_dp_resize(d, nf);
    if (msg && len) snprintf(msg, len, _("%d estrellas"), d->nst);
    return 0;
}

void pm_night_label(double jd, char *out, size_t len)
{
    if (!isfinite(jd)) { snprintf(out, len, "?"); return; }
    /* Fecha civil de JD − 0.5 (Meeus, cap. 7). */
    double z = floor(jd - 0.5 + 0.5), a = z;
    if (z >= 2299161) { double al = floor((z - 1867216.25) / 36524.25); a = z + 1 + al - floor(al / 4); }
    double b = a + 1524, c = floor((b - 122.1) / 365.25), d = floor(365.25 * c), e = floor((b - d) / 30.6001);
    int day = (int)(b - d - floor(30.6001 * e)), mon = (int)(e < 14 ? e - 1 : e - 13), yr = (int)(mon > 2 ? c - 4716 : c - 4715);
    snprintf(out, len, "%04d-%02d-%02d", yr, mon, day);
}

int pm_dp_save_curve(const PmDiffPhot *d, const PmSeries *s, const double *geom, const char *path, char *msg, size_t len)
{
    int n = s->n < d->nframes ? s->n : d->nframes, allcat = 1, nc = 0;
    double *mag = malloc(sizeof(double) * (size_t)(s->n > 0 ? s->n : 1)), *err = malloc(sizeof(double) * (size_t)(s->n > 0 ? s->n : 1));
    FILE *f = fopen(path, "w");
    if (!f || !mag || !err) { if (f) fclose(f); free(mag); free(err); snprintf(msg, len, _("no se pudo escribir «%s»"), path); return -1; }
    char night[16] = "?";
    for (int i = 0; i < s->n; i++) if (isfinite(s->f[i].jd)) { pm_night_label(s->f[i].jd, night, sizeof night); break; }
    fprintf(f, "# Photometria — curva de luz de una noche (HJD, Δm, σ, masa de aire)\nnight %s\n", night);
    fprintf(f, "comps ");
    for (int k = 0; k < d->nst; k++) if (d->st[k].role == PM_DP_COMP) { fprintf(f, "%s%s", nc ? "," : "", d->st[k].name); nc++; if (!isfinite(d->st[k].cat)) allcat = 0; }
    fprintf(f, "\nscale %s\n", allcat && nc ? "catalog" : "ensemble");
    for (int k = 0; k < d->nst; k++) if (d->st[k].moving) fprintf(f, "moving %s\n", d->st[k].name);
    if (geom) fprintf(f, "geom %.6f %.6f %.3f\n", geom[0], geom[1], geom[2]);
    int pts = 0;
    PmFrame *r = s->ref >= 0 && s->ref < s->n ? &s->f[s->ref] : (s->n ? &s->f[0] : NULL);
    for (int k = 0; k < d->nst; k++) {
        if (d->st[k].role == PM_DP_COMP) continue;
        pm_dp_curve(d, s, k, mag, err, NULL);
        for (int i = 0; i < n; i++) {
            if (!isfinite(mag[i]) || !isfinite(s->f[i].jd)) continue;
            double hc = r ? pm_helio_correction(s->f[i].jd, r->ra, r->dec) : NAN;
            fprintf(f, "pt %s %.6f %.5f %.5f %.4f %.6f\n", d->st[k].name, s->f[i].jd + (isfinite(hc) ? hc : 0), mag[i], err[i],
                    s->f[i].airmass, s->f[i].jd);
            pts++;
        }
    }
    free(mag); free(err);
    if (fclose(f)) { snprintf(msg, len, _("no se pudo escribir «%s»"), path); return -1; }
    snprintf(msg, len, _("%d puntos"), pts);
    return 0;
}

void pm_curve_free(PmCurve *c)
{
    free(c->hjd); free(c->y); free(c->e); free(c->x); free(c->jd);
    memset(c, 0, sizeof *c);
}

int pm_curve_load(const char *path, const char *star, PmCurve *c, char *msg, size_t len)
{
    memset(c, 0, sizeof *c);
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(msg, len, _("no se pudo abrir «%s»"), path); return -1; }
    char line[512], first[32] = "", want[32] = "", mov[32] = "";
    /* Primera pasada: qué estrella leer (la pedida; si no, el móvil; si no, la primera variable). */
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        char nm[32];
        if (sscanf(line, "moving %31s", nm) == 1 && !mov[0]) snprintf(mov, sizeof mov, "%s", nm);
        if (sscanf(line, "pt %31s", nm) == 1) {
            if (!first[0] && toupper((unsigned char)nm[0]) == 'V') snprintf(first, sizeof first, "%s", nm);
            if (!first[0]) snprintf(first, sizeof first, "%s", nm);
            if (star && !strcmp(nm, star)) found = 1;
        }
    }
    snprintf(want, sizeof want, "%s", found ? star : mov[0] ? mov : first);
    rewind(f);
    int cap = 256;
    c->hjd = malloc(sizeof(double) * (size_t)cap); c->y = malloc(sizeof(double) * (size_t)cap);
    c->e = malloc(sizeof(double) * (size_t)cap); c->x = malloc(sizeof(double) * (size_t)cap);
    c->jd = malloc(sizeof(double) * (size_t)cap);
    c->r = c->delta = c->alpha = NAN;
    snprintf(c->star, sizeof c->star, "%s", want);
    while (fgets(line, sizeof line, f)) {
        char nm[32];
        double t, y, e, x = NAN, jd = NAN;
        if (!strncmp(line, "night ", 6)) sscanf(line + 6, "%15s", c->night);
        else if (sscanf(line, "moving %31s", nm) == 1) { if (!strcmp(nm, want)) c->moving = 1; }
        else if (!strncmp(line, "geom ", 5)) sscanf(line + 5, "%lf %lf %lf", &c->r, &c->delta, &c->alpha);
        else if (!strncmp(line, "scale ", 6)) c->catalog = !strncmp(line + 6, "catalog", 7);
        else if (!strncmp(line, "comps ", 6)) { snprintf(c->comps, sizeof c->comps, "%.255s", line + 6); c->comps[strcspn(c->comps, "\r\n")] = 0; }
        else if (sscanf(line, "pt %31s %lf %lf %lf %lf %lf", nm, &t, &y, &e, &x, &jd) >= 4 && !strcmp(nm, want)) {
            if (c->n == cap) {
                cap *= 2;
                c->hjd = realloc(c->hjd, sizeof(double) * (size_t)cap); c->y = realloc(c->y, sizeof(double) * (size_t)cap);
                c->e = realloc(c->e, sizeof(double) * (size_t)cap); c->x = realloc(c->x, sizeof(double) * (size_t)cap);
                c->jd = realloc(c->jd, sizeof(double) * (size_t)cap);
            }
            c->hjd[c->n] = t; c->y[c->n] = y; c->e[c->n] = e; c->x[c->n] = x; c->jd[c->n] = isfinite(jd) ? jd : t; c->n++;
        }
    }
    fclose(f);
    if (!c->n) { snprintf(msg, len, _("«%s» no tiene puntos"), path); pm_curve_free(c); return -1; }
    if (!c->night[0]) pm_night_label(c->hjd[0], c->night, sizeof c->night);
    snprintf(msg, len, _("%s: %d puntos de %s"), c->night, c->n, c->star);
    return 0;
}

double pm_light_time(double delta_au) { return isfinite(delta_au) ? 0.0057755183 * delta_au : 0; }

static void jd_to_ut(double jd, char *date, size_t dl, char *time, size_t tl)
{
    double z = floor(jd + 0.5), fr = jd + 0.5 - z, a = z;
    if (z >= 2299161) { double al = floor((z - 1867216.25) / 36524.25); a = z + 1 + al - floor(al / 4); }
    double b = a + 1524, c = floor((b - 122.1) / 365.25), d = floor(365.25 * c), e = floor((b - d) / 30.6001);
    int day = (int)(b - d - floor(30.6001 * e)), mon = (int)(e < 14 ? e - 1 : e - 13), yr = (int)(mon > 2 ? c - 4716 : c - 4715);
    long sec = lround(fr * 86400);
    if (sec >= 86400) sec = 86399;
    snprintf(date, dl, "%04d-%02d-%02d", yr, mon, day);
    snprintf(time, tl, "%02d:%02d:%02d", (int)(sec / 3600), (int)((sec / 60) % 60), (int)(sec % 60));
}

int pm_alcdef_block(FILE *f, const PmAlcdefMeta *m, const double *jd, const double *mag, const double *err, int n)
{
    int good = 0;
    double t0 = INFINITY, t1 = -INFINITY;
    for (int i = 0; i < n; i++) if (isfinite(jd[i]) && isfinite(mag[i])) { good++; t0 = fmin(t0, jd[i]); t1 = fmax(t1, jd[i]); }
    if (good < 2) return -1;
    char date[16], time[16];
    jd_to_ut(0.5 * (t0 + t1), date, sizeof date, time, sizeof time);
    fprintf(f, "STARTMETADATA\nREVISEDDATA=FALSE\nSUBMITPDS=FALSE\n");
    fprintf(f, "OBJECTNUMBER=%d\nOBJECTNAME=%.30s\n", m->number > 0 ? m->number : 0, m->name[0] ? m->name : "?");
    if (m->desig[0]) fprintf(f, "MPCDESIG=%.30s\n", m->desig);
    fprintf(f, "SESSIONDATE=%s\nSESSIONTIME=%s\n", date, time);
    fprintf(f, "CONTACTNAME=%.80s\nCONTACTINFO=%.120s\nOBSERVERS=%.1024s\n", m->contact, m->contactinfo, m->observers[0] ? m->observers : m->contact);
    if (m->mpccode[0]) fprintf(f, "MPCCODE=%.10s\n", m->mpccode);
    if (m->facility[0]) fprintf(f, "FACILITY=%.80s\n", m->facility);
    fprintf(f, "FILTER=%s\nMAGBAND=%s\n", m->filter[0] ? m->filter : "C", m->magband[0] ? m->magband : "V");
    fprintf(f, "LTCAPP=NONE\nLTCTYPE=NONE\nREDUCEDMAGS=NONE\n");
    fprintf(f, "DIFFERMAGS=%s\nSTANDARD=%s\n", m->differ ? "TRUE" : "FALSE", m->differ ? "NONE" : "INTERNAL");
    if (isfinite(m->phase) && m->phase >= 0 && m->phase <= 180) fprintf(f, "PHASE=%+.2f\n", m->phase);
    if (isfinite(m->lat) && isfinite(m->lon)) {
        double lon = m->lon > 180 ? m->lon - 360 : m->lon;
        fprintf(f, "OBSLATITUDE=%+.4f\nOBSLONGITUDE=%+.4f\n", m->lat, lon);
    }
    fprintf(f, "EXPJD=MID\n");
    if (m->exposure > 0) fprintf(f, "EXPOSURE=%d\n", m->exposure);
    fprintf(f, "DELIMITER=PIPE\nENDMETADATA\n");
    for (int i = 0; i < n; i++) {
        if (!isfinite(jd[i]) || !isfinite(mag[i])) continue;
        if (err && isfinite(err[i])) fprintf(f, "DATA=%.6f|%+.3f|%+.3f\n", jd[i], mag[i], err[i]);
        else fprintf(f, "DATA=%.6f|%+.3f\n", jd[i], mag[i]);
    }
    fprintf(f, "ENDDATA\n");
    return 0;
}
