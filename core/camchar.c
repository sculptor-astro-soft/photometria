/* Photometria — caracterización del equipo (ver camchar.h).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "camchar.h"
#include "header.h"
#include "seeing.h"
#include "stats.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- recuadro central y estadística robusta ---------- */

typedef struct { int x0, y0, x1, y1; } Box;

static Box central(const PmImage *img)
{
    int L = img->w / 2 < img->h / 2 ? img->w / 2 : img->h / 2;
    if (L > 512) L = 512;
    if (L < 16) L = img->w < img->h ? img->w : img->h;
    Box b = { (img->w - L) / 2, (img->h - L) / 2, (img->w - L) / 2 + L, (img->h - L) / 2 + L };
    return b;
}

static int chan(const PmImage *img) { return img->nchan == 3 ? 1 : 0; }

/* media y varianza con recorte a 5σ (rayos cósmicos, píxeles calientes) */
static void clipped(const float *v, size_t n, double *mean, double *var)
{
    double m = 0, s = 0;
    size_t k = 0;
    for (size_t i = 0; i < n; i++) if (!isnan(v[i])) { m += v[i]; k++; }
    if (!k) { *mean = *var = NAN; return; }
    m /= k;
    for (size_t i = 0; i < n; i++) if (!isnan(v[i])) s += (v[i] - m) * (v[i] - m);
    s = k > 1 ? s / (k - 1) : 0;
    for (int it = 0; it < 4; it++) {
        double lim = 5 * sqrt(s), m2 = 0, s2 = 0;
        size_t k2 = 0;
        for (size_t i = 0; i < n; i++) if (!isnan(v[i]) && fabs(v[i] - m) <= lim) { m2 += v[i]; k2++; }
        if (k2 < 2) break;
        m2 /= k2;
        for (size_t i = 0; i < n; i++) if (!isnan(v[i]) && fabs(v[i] - m) <= lim) s2 += (v[i] - m2) * (v[i] - m2);
        m = m2;
        s = s2 / (k2 - 1);
    }
    *mean = m;
    *var = s;
}

static float *box_copy(const PmImage *img, Box b, size_t *n)
{
    *n = (size_t)(b.x1 - b.x0) * (b.y1 - b.y0);
    float *o = malloc(sizeof(float) * *n);
    if (!o) return NULL;
    const float *p = pm_plane(img, chan(img));
    size_t k = 0;
    for (int y = b.y0; y < b.y1; y++)
        for (int x = b.x0; x < b.x1; x++) o[k++] = p[(size_t)y * img->w + x];
    return o;
}

static double region_mean(const PmImage *img, Box b)
{
    size_t n;
    float *v = box_copy(img, b, &n);
    double m = NAN, s;
    if (v) clipped(v, n, &m, &s);
    free(v);
    return m;
}

static double region_median(const PmImage *img, Box b)
{
    size_t n;
    float *v = box_copy(img, b, &n);
    double m = v ? pm_median_inplace(v, n) : NAN;
    free(v);
    return m;
}

/* varianza de (A − bias)·kA − (B − bias)·kB, dividida por 2 */
static double pair_var(const PmImage *a, const PmImage *b, Box bx, double bias, double ka, double kb)
{
    size_t n;
    float *va = box_copy(a, bx, &n), *vb = box_copy(b, bx, &n);
    double m = NAN, s = NAN;
    if (va && vb) {
        for (size_t i = 0; i < n; i++) va[i] = (float)((va[i] - bias) * ka - (vb[i] - bias) * kb);
        clipped(va, n, &m, &s);
    }
    free(va);
    free(vb);
    return s / 2;
}

static double hdr(const PmImage *img, const char *k1, const char *k2)
{
    double v;
    if (pm_header_get_double(img->hdr, k1, &v)) return v;
    if (k2 && pm_header_get_double(img->hdr, k2, &v)) return v;
    return NAN;
}

static double exptime(const PmImage *img) { return hdr(img, "EXPTIME", "EXPOSURE"); }
static double temp(const PmImage *img) { return hdr(img, "CCD-TEMP", "CCDTEMP"); }

/* ---------- cámara ---------- */

int pm_camchar(PmImage *const *flats, int nf, PmImage *const *bias, int nb, PmImage *const *darks, int nd,
               PmCamResult *r, char *msg, size_t len)
{
    memset(r, 0, sizeof *r);
    r->gain = r->gain_err = r->read_noise_e = r->read_noise_adu = NAN;
    r->full_well_adu = r->full_well_e = r->lin_max_dev = r->lin_slope = NAN;
    r->dark_rate_adu = r->dark_rate_e = r->dark_doubling = r->hot_frac = NAN;
    if (msg && len) msg[0] = '\0';
    const PmImage *ref = nf ? flats[0] : nb ? bias[0] : nd ? darks[0] : NULL;
    if (!ref) { snprintf(msg, len, "%s", _("Faltan imágenes.")); return -1; }
    Box bx = central(ref);
    snprintf(r->region, sizeof r->region, "%d–%d × %d–%d", bx.x0 + 1, bx.x1, bx.y0 + 1, bx.y1);
    /* tamaños algo distintos (una columna de más o de menos) se aceptan: se mide el mismo recuadro central */
    #define SAME(im) ((im)->w >= bx.x1 && (im)->h >= bx.y1 && abs((im)->w - ref->w) <= 16 && abs((im)->h - ref->h) <= 16)

    /* bias: nivel y ruido de lectura (la diferencia de dos no tiene el patrón fijo) */
    if (nb >= 1 && SAME(bias[0])) {
        r->bias_level = region_mean(bias[0], bx);
        if (nb >= 2 && SAME(bias[1])) {
            r->read_var = pair_var(bias[0], bias[1], bx, 0, 1, 1);
            r->have_bias_pair = 1;
        } else {
            double m;
            size_t n;
            float *v = box_copy(bias[0], bx, &n);
            if (v) clipped(v, n, &m, &r->read_var);
            free(v);
        }
    } else if (nf < 2 && nd == 0) {
        snprintf(msg, len, "%s", _("Hacen falta bias (mejor dos) para el nivel y el ruido de lectura."));
        return -1;
    }
    /* sin bias: nivel 0 y ruido de lectura 0. Con flats bien expuestos la
     * ganancia sale igual (el ruido de fotones domina), con un error del
     * orden de bias/señal. */
    r->read_noise_adu = sqrt(r->read_var);

    /* flats: pares de la misma exposición */
    int *done = calloc((size_t)(nf > 0 ? nf : 1), sizeof(int));
    if (!done) { snprintf(msg, len, "%s", _("Sin memoria.")); return -1; }
    for (int i = 0; i < nf && r->npt < 128; i++) {
        if (done[i] || !SAME(flats[i])) continue;
        double ti = exptime(flats[i]);
        int j = -1;
        for (int k = i + 1; k < nf; k++)
            if (!done[k] && SAME(flats[k]) && (fabs(exptime(flats[k]) - ti) < 1e-3 * fmax(1, fabs(ti)) || (isnan(ti) && isnan(exptime(flats[k])))))
                { j = k; break; }
        double ma = region_mean(flats[i], bx) - r->bias_level;
        PmPtcPoint *p = &r->pt[r->npt];
        p->exptime = ti;
        p->temp = temp(flats[i]);
        if (j >= 0) {
            done[j] = 1;
            double mb = region_mean(flats[j], bx) - r->bias_level;
            /* si la lámpara cambió un poco entre las dos, se igualan antes de restar */
            double kb = mb > 0 ? ma / mb : 1;
            p->signal = ma;
            p->var = pair_var(flats[i], flats[j], bx, r->bias_level, 1, kb);
        } else {
            p->signal = ma;
            p->var = NAN;   /* sola: solo para la linealidad */
        }
        done[i] = 1;
        r->npt++;
    }
    free(done);
    /* orden por señal */
    for (int a = 1; a < r->npt; a++)
        for (int b = a; b > 0 && r->pt[b].signal < r->pt[b - 1].signal; b--) {
            PmPtcPoint t = r->pt[b]; r->pt[b] = r->pt[b - 1]; r->pt[b - 1] = t;
        }
    /* pozo lleno: donde la varianza deja de crecer (si la curva llega a bajar) */
    int ipk = -1;
    for (int i = 0; i < r->npt; i++) if (isfinite(r->pt[i].var) && (ipk < 0 || r->pt[i].var > r->pt[ipk].var)) ipk = i;
    int rolled = 0;
    if (ipk >= 0)
        for (int i = ipk + 1; i < r->npt; i++)
            if (isfinite(r->pt[i].var) && r->pt[i].var < 0.85 * r->pt[ipk].var) rolled = 1;
    /* con exposiciones espaciadas el pico de la varianza cae antes del pozo:
     * se toma la meseta, la señal más alta que se alcanza */
    if (rolled) for (int i = 0; i < r->npt; i++) r->full_well_adu = fmax(r->full_well_adu > 0 ? r->full_well_adu : 0, r->pt[i].signal);
    /* ganancia: var − var_lectura = S / g, por mínimos cuadrados por el origen
     * con los puntos por debajo del 80 % del pozo (o todos si no se llegó) */
    double lim = rolled ? 0.8 * r->full_well_adu : INFINITY, sxx = 0, sxy = 0;
    int nfit = 0;
    for (int i = 0; i < r->npt; i++) {
        PmPtcPoint *p = &r->pt[i];
        p->used = isfinite(p->var) && p->signal > 0 && p->signal < lim;
        if (!p->used) continue;
        double y = p->var - r->read_var;
        /* peso 1/S²: error relativo parejo */
        double w = 1 / (p->signal * p->signal);
        sxx += w * p->signal * p->signal;
        sxy += w * p->signal * y;
        nfit++;
    }
    if (nfit >= 1 && sxy > 0) {
        double slope = sxy / sxx;
        r->gain = 1 / slope;
        if (nfit >= 2) {
            double s2 = 0;
            for (int i = 0; i < r->npt; i++)
                if (r->pt[i].used) { double g = r->pt[i].signal / (r->pt[i].var - r->read_var); s2 += (g - r->gain) * (g - r->gain); }
            r->gain_err = sqrt(s2 / (nfit - 1) / nfit);
        }
        r->read_noise_e = r->gain * r->read_noise_adu;
        if (rolled) r->full_well_e = r->gain * r->full_well_adu;
    }
    /* linealidad: señal contra tiempo, recta por los puntos entre el 5 % y el 80 % del pozo */
    {
        double top = rolled ? 0.8 * r->full_well_adu : INFINITY, bot = rolled ? 0.05 * r->full_well_adu : 0;
        double s = 0, st = 0, ss = 0, stt = 0, sts = 0;
        int n = 0;
        for (int i = 0; i < r->npt; i++) {
            PmPtcPoint *p = &r->pt[i];
            if (!isfinite(p->exptime) || p->signal <= bot || p->signal >= top) continue;
            s += 1; st += p->exptime; ss += p->signal; stt += p->exptime * p->exptime; sts += p->exptime * p->signal;
            n++;
        }
        double det = s * stt - st * st;
        if (n >= 3 && det > 0) {
            double b = (s * sts - st * ss) / det, a = (ss - b * st) / s, dmax = 0;
            r->lin_slope = b;
            for (int i = 0; i < r->npt; i++) {
                PmPtcPoint *p = &r->pt[i];
                if (!isfinite(p->exptime) || p->signal <= bot || p->signal >= top) continue;
                double f = a + b * p->exptime;
                if (f > 0) dmax = fmax(dmax, fabs(p->signal - f) / f * 100);
            }
            r->lin_max_dev = dmax;
        }
    }

    /* darks: señal sobre el bias (mediana) contra el tiempo, por temperatura */
    double tlong = -1;
    int ilong = -1;
    for (int i = 0; i < nd && r->ndark < 64; i++) {
        if (!SAME(darks[i])) continue;
        r->dark_t[r->ndark] = exptime(darks[i]);
        r->dark_temp[r->ndark] = temp(darks[i]);
        r->dark_s[r->ndark] = region_median(darks[i], bx) - r->bias_level;
        if (isfinite(r->dark_t[r->ndark]) && r->dark_t[r->ndark] > tlong) { tlong = r->dark_t[r->ndark]; ilong = i; }
        r->ndark++;
    }
    if (r->ndark) {
        /* grupos de temperatura (1 °C) */
        double gT[16], gR[16] = { 0 };
        int ng = 0, gcount[16] = { 0 }, best = 0;
        for (int i = 0; i < r->ndark; i++) {
            double T = r->dark_temp[i];
            int g = -1;
            for (int k = 0; k < ng; k++) if ((isnan(T) && isnan(gT[k])) || fabs(gT[k] - T) < 1) g = k;
            if (g < 0 && ng < 16) { g = ng; gT[ng++] = T; }
            if (g >= 0) gcount[g]++;
        }
        int ngood = 0;
        double sx = 0, sy = 0, sxx2 = 0, sxy2 = 0;
        for (int g = 0; g < ng; g++) {
            double s = 0, st = 0, ss = 0, stt = 0, sts = 0;
            int n = 0;
            for (int i = 0; i < r->ndark; i++) {
                double T = r->dark_temp[i];
                if (!((isnan(T) && isnan(gT[g])) || fabs(gT[g] - T) < 1) || !isfinite(r->dark_t[i])) continue;
                s += 1; st += r->dark_t[i]; ss += r->dark_s[i]; stt += r->dark_t[i] * r->dark_t[i]; sts += r->dark_t[i] * r->dark_s[i];
                n++;
            }
            double det = s * stt - st * st;
            if (n >= 2 && det > 1e-12) gR[g] = (s * sts - st * ss) / det;           /* pendiente: sin depender del bias */
            else gR[g] = stt > 0 ? sts / stt : NAN;                                 /* un solo tiempo: por el origen */
            if (gcount[g] > gcount[best]) best = g;
            if (isfinite(gT[g]) && gR[g] > 0) { double y = log(gR[g]); sx += gT[g]; sy += y; sxx2 += gT[g] * gT[g]; sxy2 += gT[g] * y; ngood++; }
        }
        r->dark_rate_adu = gR[best];
        r->dark_rate_e = isfinite(r->gain) ? gR[best] * r->gain : NAN;
        if (ngood >= 2) {
            double det = ngood * sxx2 - sx * sx;
            double beta = det > 0 ? (ngood * sxy2 - sx * sy) / det : NAN;
            r->dark_doubling = beta > 0 ? log(2) / beta : NAN;
        }
        /* píxeles calientes en el dark más largo: más de 5σ (MAD) sobre la mediana */
        if (ilong >= 0) {
            size_t n;
            float *v = box_copy(darks[ilong], bx, &n);
            if (v) {
                float *c = malloc(sizeof(float) * n);
                if (c) {
                    memcpy(c, v, sizeof(float) * n);
                    double med = pm_median_inplace(c, n);
                    for (size_t i = 0; i < n; i++) c[i] = (float)fabs(v[i] - med);
                    double sig = 1.4826 * pm_median_inplace(c, n);
                    if (!(sig > 0)) sig = sqrt(r->read_var);
                    size_t hot = 0;
                    for (size_t i = 0; i < n; i++) if (v[i] > med + 5 * sig) hot++;
                    r->hot_frac = (double)hot / n;
                    free(c);
                }
                free(v);
            }
        }
    }
    if (!nfit && !r->ndark && !r->have_bias_pair) {
        snprintf(msg, len, "%s", _("Hacen falta pares de flats de la misma exposición (o darks) además de los bias."));
        return -1;
    }
    #undef SAME
    return 0;
}

/* ---------- campo ---------- */

static int cmp_d(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static double median_d(double *v, int n)
{
    if (n <= 0) return NAN;
    qsort(v, (size_t)n, sizeof *v, cmp_d);
    return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

/* elipticidad y ángulo por segundos momentos con el fondo local restado */
static void moments(const PmImage *img, int c, double x, double y, double fw, double *e, double *pa)
{
    const float *p = pm_plane(img, c);
    double r = 2.5 * fw, r1 = 3.5 * fw, r2 = 5 * fw;
    float ring[2000];
    int nr = 0;
    for (int j = (int)(y - r2); j <= (int)(y + r2); j++)
        for (int i = (int)(x - r2); i <= (int)(x + r2); i++) {
            if (i < 0 || j < 0 || i >= img->w || j >= img->h) continue;
            double d = hypot(i + 0.5 - x, j + 0.5 - y);
            if (d >= r1 && d <= r2 && nr < 2000) { float v = p[(size_t)j * img->w + i]; if (!isnan(v)) ring[nr++] = v; }
        }
    double bg = nr ? pm_median_inplace(ring, (size_t)nr) : 0;
    double s = 0, sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
    for (int j = (int)(y - r); j <= (int)(y + r); j++)
        for (int i = (int)(x - r); i <= (int)(x + r); i++) {
            if (i < 0 || j < 0 || i >= img->w || j >= img->h) continue;
            double dx = i + 0.5 - x, dy = j + 0.5 - y;
            if (hypot(dx, dy) > r) continue;
            double v = p[(size_t)j * img->w + i] - bg;
            if (!(v > 0)) continue;
            s += v; sx += v * dx; sy += v * dy; sxx += v * dx * dx; syy += v * dy * dy; sxy += v * dx * dy;
        }
    *e = NAN; *pa = NAN;
    if (!(s > 0)) return;
    double mx = sx / s, my = sy / s, cxx = sxx / s - mx * mx, cyy = syy / s - my * my, cxy = sxy / s - mx * my;
    double tr = cxx + cyy, dd = sqrt(fmax(0, tr * tr / 4 - (cxx * cyy - cxy * cxy)));
    double l1 = tr / 2 + dd, l2 = tr / 2 - dd;
    *e = l1 > 0 ? 1 - sqrt(fmax(l2, 0) / l1) : 0;
    *pa = fmod(0.5 * atan2(2 * cxy, cxx - cyy) * 180 / M_PI + 180, 180);
}

int pm_field_map(const PmImage *img, int c, int gx, int gy, PmFieldMap *m, char *msg, size_t len)
{
    memset(m, 0, sizeof *m);
    if (msg && len) msg[0] = '\0';
    PmSeeingParams sp;
    pm_seeing_defaults(&sp);
    sp.max_ellip = 0.7;          /* las alargadas son justamente lo que se busca */
    sp.max_stars = 3000;
    sp.min_snr = 20;
    double g;
    if (pm_header_get_double(img->hdr, "EGAIN", &g) || pm_header_get_double(img->hdr, "GAIN", &g)) sp.gain = g;
    PmSeeingResult sr;
    if (pm_seeing_measure(img, c, &sp, &sr, msg, len) != 0) return -1;
    m->st = malloc(sizeof(PmFieldStar) * (size_t)(sr.nstars > 0 ? sr.nstars : 1));
    if (!m->st) { pm_seeing_free(&sr); snprintf(msg, len, "%s", _("Sin memoria.")); return -1; }
    for (int i = 0; i < sr.nstars; i++) {
        PmSeeingStar *s = &sr.stars[i];
        if ((s->status != PM_SEE_USED && s->status != PM_SEE_EXTRA) || !isfinite(s->fwhm)) continue;
        PmFieldStar *f = &m->st[m->n++];
        f->x = s->x; f->y = s->y; f->fwhm = s->fwhm;
        moments(img, c, s->x, s->y, s->fwhm, &f->ellip, &f->pa);
    }
    pm_seeing_free(&sr);
    if (m->n < 10) {
        snprintf(msg, len, _("Muy pocas estrellas útiles (%d): hacen falta unas 30 repartidas en el campo."), m->n);
        return -1;
    }
    /* grilla de medianas */
    m->gx = gx < 1 ? 1 : gx; m->gy = gy < 1 ? 1 : gy;
    size_t nc = (size_t)m->gx * m->gy;
    m->gfwhm = malloc(sizeof(double) * nc); m->gellip = malloc(sizeof(double) * nc); m->gpa = malloc(sizeof(double) * nc);
    double *tmp = malloc(sizeof(double) * (size_t)m->n), *t2 = malloc(sizeof(double) * (size_t)m->n);
    double *t3 = malloc(sizeof(double) * (size_t)m->n), *t4 = malloc(sizeof(double) * (size_t)m->n);
    if (!m->gfwhm || !m->gellip || !m->gpa || !tmp || !t2 || !t3 || !t4) { free(tmp); free(t2); free(t3); free(t4); pm_field_map_free(m); return -1; }
    for (int j = 0; j < m->gy; j++)
        for (int i = 0; i < m->gx; i++) {
            int k = 0;
            for (int s = 0; s < m->n; s++) {
                int ci = (int)(m->st[s].x / img->w * m->gx), cj = (int)(m->st[s].y / img->h * m->gy);
                if (ci != i || cj != j) continue;
                tmp[k] = m->st[s].fwhm; t2[k] = m->st[s].ellip;
                /* ángulo medio de una dirección (sin sentido): promedio de 2θ */
                t3[k] = m->st[s].ellip * cos(2 * m->st[s].pa * M_PI / 180);
                t4[k] = m->st[s].ellip * sin(2 * m->st[s].pa * M_PI / 180);
                k++;
            }
            size_t q = (size_t)j * m->gx + i;
            if (k < 2) { m->gfwhm[q] = m->gellip[q] = m->gpa[q] = NAN; continue; }
            m->gfwhm[q] = median_d(tmp, k);
            m->gellip[q] = median_d(t2, k);
            double cs = 0, sn = 0;
            for (int s = 0; s < k; s++) { cs += t3[s]; sn += t4[s]; }
            m->gpa[q] = fmod(0.5 * atan2(sn, cs) * 180 / M_PI + 180, 180);
        }
    for (int s = 0; s < m->n; s++) tmp[s] = m->st[s].fwhm;
    m->fwhm_median = median_d(tmp, m->n);
    /* plano por mínimos cuadrados (con rechazo de lo que se va a más de 3 MAD) */
    double xc = img->w / 2.0, yc = img->h / 2.0;
    for (int s = 0; s < m->n; s++) t2[s] = fabs(m->st[s].fwhm - m->fwhm_median);
    double mad = 1.4826 * median_d(t2, m->n);
    double A[3][3] = { { 0 } }, B[3] = { 0 };
    for (int s = 0; s < m->n; s++) {
        if (fabs(m->st[s].fwhm - m->fwhm_median) > 3 * fmax(mad, 0.05)) continue;
        double v[3] = { 1, m->st[s].x - xc, m->st[s].y - yc };
        for (int a = 0; a < 3; a++) { B[a] += v[a] * m->st[s].fwhm; for (int b = 0; b < 3; b++) A[a][b] += v[a] * v[b]; }
    }
    /* Cramer 3×3 */
    double det = A[0][0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1]) - A[0][1] * (A[1][0] * A[2][2] - A[1][2] * A[2][0]) + A[0][2] * (A[1][0] * A[2][1] - A[1][1] * A[2][0]);
    if (fabs(det) > 1e-12) {
        for (int k = 0; k < 3; k++) {
            double M2[3][3];
            memcpy(M2, A, sizeof M2);
            for (int a = 0; a < 3; a++) M2[a][k] = B[a];
            m->plane[k] = (M2[0][0] * (M2[1][1] * M2[2][2] - M2[1][2] * M2[2][1]) - M2[0][1] * (M2[1][0] * M2[2][2] - M2[1][2] * M2[2][0]) +
                           M2[0][2] * (M2[1][0] * M2[2][1] - M2[1][1] * M2[2][0])) / det;
        }
        /* de un lado al otro de la imagen, en la dirección de la pendiente */
        double span = fabs(m->plane[1]) * img->w + fabs(m->plane[2]) * img->h;
        m->tilt_pct = m->plane[0] > 0 ? span / m->plane[0] * 100 : NAN;
        m->tilt_dir = atan2(m->plane[2], m->plane[1]) * 180 / M_PI;
    }
    /* curvatura: centro frente a esquinas */
    double rmax = hypot(xc, yc);
    int kc = 0, ke = 0;
    for (int s = 0; s < m->n; s++) {
        double r = hypot(m->st[s].x - xc, m->st[s].y - yc) / rmax;
        if (r < 0.3) tmp[kc++] = m->st[s].fwhm;
        else if (r > 0.7) t2[ke++] = m->st[s].fwhm;
    }
    m->center_fwhm = median_d(tmp, kc);
    m->corner_fwhm = median_d(t2, ke);
    m->curv_pct = kc >= 3 && ke >= 3 ? (m->corner_fwhm / m->center_fwhm - 1) * 100 : NAN;
    free(tmp); free(t2); free(t3); free(t4);
    return 0;
}

void pm_field_map_free(PmFieldMap *m)
{
    free(m->st); free(m->gfwhm); free(m->gellip); free(m->gpa);
    memset(m, 0, sizeof *m);
}

/* ---------- viñeteo ---------- */

int pm_vignette(const PmImage *flat, int c, PmVignette *v, char *msg, size_t len)
{
    memset(v, 0, sizeof *v);
    if (msg && len) msg[0] = '\0';
    int k = (flat->w > flat->h ? flat->w : flat->h) / 200;
    if (k < 1) k = 1;
    int gw = flat->w / k, gh = flat->h / k;
    if (gw < 4 || gh < 4) { snprintf(msg, len, "%s", _("La imagen es demasiado chica.")); return -1; }
    float *z = malloc(sizeof(float) * (size_t)gw * gh);
    if (!z) { snprintf(msg, len, "%s", _("Sin memoria.")); return -1; }
    const float *p = pm_plane(flat, c);
    float *blk = malloc(sizeof(float) * (size_t)k * k);
    for (int j = 0; j < gh; j++)
        for (int i = 0; i < gw; i++) {
            int n = 0;
            for (int y = j * k; y < (j + 1) * k; y++)
                for (int x = i * k; x < (i + 1) * k; x++) { float q = p[(size_t)y * flat->w + x]; if (!isnan(q)) blk[n++] = q; }
            z[(size_t)j * gw + i] = n ? (float)pm_median_inplace(blk, (size_t)n) : NAN;   /* mediana: sin motas ni píxeles malos */
        }
    free(blk);
    /* ajuste cuadrático 2D: el centro óptico es su máximo */
    double A[6][6] = { { 0 } }, B[6] = { 0 };
    for (int j = 0; j < gh; j++)
        for (int i = 0; i < gw; i++) {
            double val = z[(size_t)j * gw + i];
            if (isnan(val)) continue;
            double X = (i + 0.5) / gw - 0.5, Y = (j + 0.5) / gh - 0.5;
            double f[6] = { 1, X, Y, X * X, Y * Y, X * Y };
            for (int a = 0; a < 6; a++) { B[a] += f[a] * val; for (int b = 0; b < 6; b++) A[a][b] += f[a] * f[b]; }
        }
    /* Gauss con pivoteo */
    double sol[6] = { 0 };
    {
        double M[6][7];
        for (int a = 0; a < 6; a++) { for (int b = 0; b < 6; b++) M[a][b] = A[a][b]; M[a][6] = B[a]; }
        int ok = 1;
        for (int col = 0; col < 6 && ok; col++) {
            int pv = col;
            for (int r2 = col + 1; r2 < 6; r2++) if (fabs(M[r2][col]) > fabs(M[pv][col])) pv = r2;
            if (fabs(M[pv][col]) < 1e-14) { ok = 0; break; }
            if (pv != col) for (int q = 0; q < 7; q++) { double t = M[col][q]; M[col][q] = M[pv][q]; M[pv][q] = t; }
            for (int r2 = 0; r2 < 6; r2++) {
                if (r2 == col) continue;
                double f = M[r2][col] / M[col][col];
                for (int q = col; q < 7; q++) M[r2][q] -= f * M[col][q];
            }
        }
        if (ok) for (int a = 0; a < 6; a++) sol[a] = M[a][6] / M[a][a];
    }
    /* máximo: ∂/∂X = b + 2dX + fY = 0, ∂/∂Y = c + 2eY + fX = 0 */
    double det = 4 * sol[3] * sol[4] - sol[5] * sol[5], X0 = 0, Y0 = 0;
    if (fabs(det) > 1e-14) { X0 = (-2 * sol[4] * sol[1] + sol[5] * sol[2]) / det; Y0 = (-2 * sol[3] * sol[2] + sol[5] * sol[1]) / det; }
    v->center_ok = fabs(X0) < 0.5 && fabs(Y0) < 0.5 && sol[3] < 0 && sol[4] < 0 && det > 0;
    if (!v->center_ok) { X0 = 0; Y0 = 0; }
    v->cx = (X0 + 0.5) * flat->w;
    v->cy = (Y0 + 0.5) * flat->h;
    /* normalización: 1 = la mediana alrededor del centro óptico (5 % de la diagonal) */
    size_t n = (size_t)gw * gh, m = 0;
    float *cp = malloc(sizeof(float) * n);
    double rad = 0.05 * hypot(flat->w, flat->h);
    for (int j = 0; j < gh; j++)
        for (int i = 0; i < gw; i++) {
            float q = z[(size_t)j * gw + i];
            if (!isnan(q) && hypot((i + 0.5) * k - v->cx, (j + 0.5) * k - v->cy) <= fmax(rad, 1.5 * k)) cp[m++] = q;
        }
    double top = m ? pm_median_inplace(cp, m) : NAN;
    free(cp);
    if (!(top > 0)) { free(z); snprintf(msg, len, "%s", _("El flat no tiene señal (¿es un flat?).")); return -1; }
    double sum = 0;
    size_t cnt = 0;
    v->edge_min = INFINITY;
    for (size_t i = 0; i < n; i++)
        if (!isnan(z[i])) { z[i] = (float)(z[i] / top); sum += z[i]; cnt++; v->max = fmax(v->max, z[i]); }
    v->mean = cnt ? sum / cnt : NAN;
    for (int i = 0; i < gw; i++) {
        double a = z[i], b = z[(size_t)(gh - 1) * gw + i];
        if (!isnan(a)) v->edge_min = fmin(v->edge_min, a);
        if (!isnan(b)) v->edge_min = fmin(v->edge_min, b);
    }
    for (int j = 0; j < gh; j++) {
        double a = z[(size_t)j * gw], b = z[(size_t)j * gw + gw - 1];
        if (!isnan(a)) v->edge_min = fmin(v->edge_min, a);
        if (!isnan(b)) v->edge_min = fmin(v->edge_min, b);
    }
    /* esquinas: mediana de un recuadro del 5 % */
    int cw = gw / 20 > 1 ? gw / 20 : 1, ch = gh / 20 > 1 ? gh / 20 : 1;
    float *cb = malloc(sizeof(float) * (size_t)cw * ch);
    for (int q = 0; q < 4; q++) {
        int i0 = q % 2 ? gw - cw : 0, j0 = q / 2 ? gh - ch : 0, nn = 0;
        for (int j = j0; j < j0 + ch; j++) for (int i = i0; i < i0 + cw; i++) if (!isnan(z[(size_t)j * gw + i])) cb[nn++] = z[(size_t)j * gw + i];
        v->corner[q] = nn ? pm_median_inplace(cb, (size_t)nn) : NAN;
    }
    free(cb);
    /* perfil radial desde el centro óptico: dónde baja al 90 % y al 80 % */
    v->r90 = v->r80 = NAN;
    double rmax = 0;
    for (int q = 0; q < 4; q++) rmax = fmax(rmax, hypot((q % 2 ? flat->w : 0) - v->cx, (q / 2 ? flat->h : 0) - v->cy));
    int nbins = 40;
    for (int b = 0; b < nbins; b++) {
        double r0 = rmax * b / nbins, r1 = rmax * (b + 1) / nbins, s = 0;
        int nn = 0;
        for (int j = 0; j < gh; j++)
            for (int i = 0; i < gw; i++) {
                double r = hypot((i + 0.5) * k - v->cx, (j + 0.5) * k - v->cy);
                if (r >= r0 && r < r1 && !isnan(z[(size_t)j * gw + i])) { s += z[(size_t)j * gw + i]; nn++; }
            }
        if (!nn) continue;
        double val = s / nn;
        if (isnan(v->r90) && val < 0.9) v->r90 = 0.5 * (r0 + r1);
        if (isnan(v->r80) && val < 0.8) v->r80 = 0.5 * (r0 + r1);
    }
    v->gw = gw; v->gh = gh; v->k = k; v->map = z;
    return 0;
}

void pm_vignette_free(PmVignette *v)
{
    free(v->map);
    memset(v, 0, sizeof *v);
}
