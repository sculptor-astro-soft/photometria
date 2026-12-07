/* Photometria — solución de placa con el código de Astrographia.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "platesolve.h"
#include "airmass.h"
#include "align.h"
#include "load.h"
#include "sac/catalog.h"
#include "sac/plate.h"
#include "sac/wcs.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pm_solve_defaults(PmSolveParams *p)
{
    memset(p, 0, sizeof *p);
    p->ra = p->dec = NAN;
    p->pointing = 10;
    p->order = 2;
    p->catalog = PM_CAT_GAIA_VIZIER;
    snprintf(p->vizier, sizeof p->vizier, "vizier.cds.unistra.fr");
    const char *home = getenv("HOME");
    const char *xd = getenv("XDG_DATA_HOME"), *xc = getenv("XDG_CACHE_HOME");
    if (xd && *xd) snprintf(p->uast_dir, sizeof p->uast_dir, "%s/uranographia/packs", xd);
    else snprintf(p->uast_dir, sizeof p->uast_dir, "%s/.local/share/uranographia/packs", home ? home : ".");
    if (xc && *xc) snprintf(p->cachedir, sizeof p->cachedir, "%s/photometria/vizier", xc);
    else snprintf(p->cachedir, sizeof p->cachedir, "%s/.cache/photometria/vizier", home ? home : ".");
    p->mag_bright = 8;
    p->mag_faint = 17;
    p->timeout = 60;
    p->maxstars = 300;
}

int pm_pix2sky(const PmImage *img, double x, double y, double *ra, double *dec)
{
    Wcs w;
    if (!img || !img->hdr || !wcs_from_header(img->hdr, &w)) return 0;
    wcs_pix2sky(&w, x - 0.5, y - 0.5, ra, dec);
    return 1;
}

int pm_sky2pix(const PmImage *img, double ra, double dec, double *x, double *y)
{
    Wcs w;
    if (!img || !img->hdr || !wcs_from_header(img->hdr, &w)) return 0;
    if (!wcs_sky2pix(&w, ra, dec, x, y)) return 0;
    *x += 0.5; *y += 0.5;
    return 1;
}

void pm_fmt_ra(double ra, char *o, int n) { fmt_ra(ra, o, n, 2); }
void pm_fmt_dec(double dec, char *o, int n) { fmt_dec(dec, o, n, 1); }

static int get_angle(const PmHeader *h, const char *key, double *v, int *sexa)
{
    char s[80];
    if (pm_header_get_str(h, key, s, sizeof s) && pm_parse_angle(s, v, sexa)) return 1;
    if (pm_header_get_double(h, key, v)) { if (sexa) *sexa = 0; return 1; }
    return 0;
}

int pm_header_center(const PmImage *img, double *ra, double *dec)
{
    Wcs w;
    if (wcs_from_header(img->hdr, &w)) {
        wcs_pix2sky(&w, (img->w - 1) / 2.0, (img->h - 1) / 2.0, ra, dec);
        return 2;
    }
    int sx = 0;
    if (get_angle(img->hdr, "OBJCTRA", ra, &sx)) *ra *= 15;
    else if (get_angle(img->hdr, "RA", ra, &sx)) { if (sx) *ra *= 15; }
    else return 0;
    if (!get_angle(img->hdr, "OBJCTDEC", dec, NULL) && !get_angle(img->hdr, "DEC", dec, NULL)) return 0;
    return 1;
}

void pm_solve_result_free(PmSolveResult *r)
{
    free(r->ref_xy);
    memset(r, 0, sizeof *r);
}

static int cmp_flux(const void *a, const void *b)
{
    double x = ((const Star *)a)->flux, y = ((const Star *)b)->flux;
    return x < y ? 1 : x > y ? -1 : 0;
}

int pm_plate_solve(PmImage *img, const PmSolveParams *p, PmSolveResult *r, char *msg, size_t len)
{
    memset(r, 0, sizeof *r);
    double ra = p->ra, dec = p->dec;
    if (!isfinite(ra) || !isfinite(dec)) {
        if (!pm_header_center(img, &ra, &dec)) {
            snprintf(msg, len, _("la cabecera no trae el centro (OBJCTRA/OBJCTDEC): escribilo a mano"));
            return -1;
        }
    }
    if (!(p->scale > 0)) { snprintf(msg, len, _("falta la escala aproximada (focal y píxel en Telescopio, cámara y escala)")); return -1; }
    /* Detección con la de Photometria; Astrographia usa coordenadas desde 0
     * con el centro del primer píxel en 0, Photometria en 0.5. */
    int c = img->nchan == 3 ? 1 : 0, maxn = p->maxstars > 20 ? p->maxstars : 300;
    PmStar *ps = malloc(sizeof(PmStar) * (size_t)maxn);
    Star *st = calloc((size_t)maxn, sizeof(Star));
    if (!ps || !st) { free(ps); free(st); snprintf(msg, len, _("sin memoria")); return -1; }
    int n = pm_detect_stars(img, c, 5, ps, maxn);
    for (int i = 0; i < n; i++) {
        st[i].x = ps[i].x - 0.5;
        st[i].y = ps[i].y - 0.5;
        st[i].flux = ps[i].flux;
        st[i].peak = ps[i].peak;
        st[i].fwhm = 3;
        st[i].snr = 100;
        if (p->saturation > 0 && ps[i].peak >= p->saturation) st[i].flags |= STAR_SATURATED;
    }
    free(ps);
    qsort(st, (size_t)n, sizeof(Star), cmp_flux);
    r->nstars = n;
    /* Catálogo. */
    Catalog cat;
    cat_init(&cat);
    double R = (0.5 * hypot(img->w, img->h) * p->scale / 3600 + p->pointing / 60) * 1.2;
    int nc;
    char err[1600] = "";
    if (p->catalog == PM_CAT_UAST) {
        nc = cat_load_uast(&cat, p->uast_dir, ra, dec, R, p->mag_bright, p->mag_faint);
        if (nc < 0) snprintf(err, sizeof err, _("no hay paquetes de estrellas de Uranographia en %s"), p->uast_dir);
    } else if (p->catalog == PM_CAT_CSV) {
        nc = cat_load_table(&cat, p->csv, ra, dec, R, p->mag_bright, p->mag_faint);
        if (nc < 0) snprintf(err, sizeof err, _("no se pudo leer %s"), p->csv);
    } else nc = cat_fetch_gaia(&cat, p->vizier, p->cachedir, ra, dec, R, p->mag_bright, p->mag_faint, p->timeout, err, sizeof err);
    if (nc < 5) {
        if (!err[0]) snprintf(err, sizeof err, _("el catálogo tiene solo %d estrellas en el campo (radio %.1f′)"), nc < 0 ? 0 : nc, R * 60);
        snprintf(msg, len, "%s", err);
        cat_free(&cat);
        free(st);
        return -1;
    }
    r->ncat = nc;
    double jd = pm_header_jd_mid(img->hdr, 0);
    if (isfinite(jd)) cat_propagate(&cat, jd);
    SolveParams sp;
    solve_defaults(&sp);
    sp.ra = ra;
    sp.dec = dec;
    sp.scale = p->scale;
    sp.pointing = p->pointing;
    sp.order = p->order >= 1 && p->order <= 3 ? p->order : 2;
    Plate pl;
    RefStar *refs = NULL;
    int nr = 0;
    char m2[512];
    int rc = plate_solve(st, n, img->w, img->h, &cat, &sp, &pl, &refs, &nr, m2, sizeof m2);
    free(st);
    if (rc) {
        snprintf(msg, len, "%s", m2);
        cat_free(&cat);
        free(refs);
        return -1;
    }
    Wcs w;
    if (plate_to_sip(&pl, img->w, img->h, &w) != 0) plate_to_wcs(&pl, &w);
    /* Borrar un WCS anterior que pueda contradecir al nuevo (SIP, PC, CDELT, PV). */
    static const char *old[] = { "CDELT1", "CDELT2", "CROTA1", "CROTA2", "PC1_1", "PC1_2", "PC2_1", "PC2_2", "A_ORDER", "B_ORDER",
                                 "AP_ORDER", "BP_ORDER", "PV1_1", "PV1_2", "PV2_1", "PV2_2", NULL };
    for (int i = 0; old[i]; i++) { int k = pm_header_find(img->hdr, old[i]); if (k >= 0) pm_header_delete(img->hdr, k); }
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < img->hdr->n; ) {
            const char *cd = img->hdr->cards[k].card;
            if ((cd[0] == 'A' || cd[0] == 'B') && (cd[1] == '_' || (cd[1] == 'P' && cd[2] == '_')) && cd[2 + (cd[1] == 'P')] >= '0' &&
                cd[2 + (cd[1] == 'P')] <= '9') pm_header_delete(img->hdr, k);
            else k++;
        }
    wcs_to_header(&w, img->hdr);
    char hist[160];
    snprintf(hist, sizeof hist, "Photometria: placa de orden %d con %d estrellas de %s, rms %.2f\" / %.2f\"", pl.order, pl.nused,
             cat.name, pl.rms_ra, pl.rms_dec);
    pm_header_add_history(img->hdr, hist);
    img->modified = 1;
    r->nref = pl.nref;
    r->nused = pl.nused;
    r->order = pl.order;
    r->rms_ra = pl.rms_ra;
    r->rms_dec = pl.rms_dec;
    r->scale = pl.scale;
    r->rotation = pl.rotation;
    r->flipped = pl.flipped;
    wcs_pix2sky(&w, (img->w - 1) / 2.0, (img->h - 1) / 2.0, &r->ra_c, &r->dec_c);
    r->ref_xy = malloc(sizeof(double) * 2 * (size_t)(nr ? nr : 1));
    for (int i = 0; i < nr && r->ref_xy; i++)
        if (refs[i].used) { r->ref_xy[2 * r->nref_xy] = refs[i].x + 0.5; r->ref_xy[2 * r->nref_xy + 1] = refs[i].y + 0.5; r->nref_xy++; }
    char a[32], d[32];
    pm_fmt_ra(r->ra_c, a, sizeof a);
    pm_fmt_dec(r->dec_c, d, sizeof d);
    snprintf(msg, len, _("centro %s %s · %.4f″/px · ángulo %.2f°%s · orden %d con %d de %d estrellas de %s · rms %.2f″ / %.2f″"),
             a, d, r->scale, r->rotation, r->flipped ? _(" (espejada)") : "", r->order, r->nused, r->nref, cat.name, r->rms_ra, r->rms_dec);
    free(refs);
    cat_free(&cat);
    return 0;
}
