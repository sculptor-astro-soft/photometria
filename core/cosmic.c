/* Photometria — rayos cósmicos (L.A.Cosmic, van Dokkum 2001).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "cosmic.h"
#include "stats.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pm_cr_defaults(PmCrParams *p)
{
    p->sigclip = 4.5;
    p->sigfrac = 0.3;
    p->objlim = 5;
    p->niter = 2;
    p->gain = 0;
    p->rdnoise = 0;
    p->satlevel = 0;
    p->minsnr = 5;
}

/* Mediana de una ventana (2r+1)² con NaN afuera, para todo el plano. */
static void median_filter(const float *in, float *out, int w, int h, int r)
{
    int m = (2 * r + 1) * (2 * r + 1);
    float *buf = malloc(sizeof(float) * (size_t)m);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int k = 0;
            for (int j = -r; j <= r; j++) {
                int yy = y + j;
                if (yy < 0) yy = -yy; else if (yy >= h) yy = 2 * h - 2 - yy;
                if (yy < 0 || yy >= h) continue;
                const float *row = in + (size_t)yy * w;
                for (int i = -r; i <= r; i++) {
                    int xx = x + i;
                    if (xx < 0) xx = -xx; else if (xx >= w) xx = 2 * w - 2 - xx;
                    if (xx < 0 || xx >= w) continue;
                    float v = row[xx];
                    if (!isnan(v)) buf[k++] = v;
                }
            }
            out[(size_t)y * w + x] = k ? (float)pm_median_inplace(buf, (size_t)k) : NAN;
        }
    free(buf);
}

/* Laplaciano de la imagen sobremuestreada 2× (sin armarla), solo la parte
 * positiva, promediado en bloques de 2×2: queda del tamaño original. */
static void laplace_plus(const float *d, float *L, int w, int h)
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            double v = d[(size_t)y * w + x];
            double up = y > 0 ? d[(size_t)(y - 1) * w + x] : v, dn = y < h - 1 ? d[(size_t)(y + 1) * w + x] : v;
            double lf = x > 0 ? d[(size_t)y * w + x - 1] : v, rt = x < w - 1 ? d[(size_t)y * w + x + 1] : v;
            if (isnan(up)) up = v;
            if (isnan(dn)) dn = v;
            if (isnan(lf)) lf = v;
            if (isnan(rt)) rt = v;
            double a = 2 * v - up - lf, b = 2 * v - up - rt, c = 2 * v - dn - lf, e = 2 * v - dn - rt;
            double s = (a > 0 ? a : 0) + (b > 0 ? b : 0) + (c > 0 ? c : 0) + (e > 0 ? e : 0);
            L[(size_t)y * w + x] = isnan(v) ? 0 : (float)(s / 4);
        }
}

/* Máscara de rayos de un plano (1 = rayo). work: imagen que se va limpiando. */
static int detect_plane(float *work, int w, int h, const PmCrParams *p, unsigned char *mask, float *sharp_out)
{
    size_t N = (size_t)w * h;
    float *L = malloc(sizeof(float) * N), *M5 = malloc(sizeof(float) * N), *S = malloc(sizeof(float) * N);
    float *T = malloc(sizeof(float) * N), *F = malloc(sizeof(float) * N);
    if (!L || !M5 || !S || !T || !F) { free(L); free(M5); free(S); free(T); free(F); return -1; }
    /* cielo y σ robustos (muestra) */
    size_t cap = 200000, k = 0, step = N / cap + 1;
    float *smp = malloc(sizeof(float) * cap);
    for (size_t q = 0; q < N && k < cap; q += step) if (!isnan(work[q])) smp[k++] = work[q];
    double sky = 0, sig = 1;
    if (k > 10) {
        sky = pm_median_inplace(smp, k);
        for (size_t q = 0; q < k; q++) smp[q] = (float)fabs(smp[q] - sky);
        sig = 1.4826 * pm_median_inplace(smp, k);
        if (!(sig > 0)) sig = 1;
    }
    free(smp);
    /* ganancia efectiva: la de la cabecera, o la que hace que el cielo sea Poisson */
    double g = p->gain > 0 ? p->gain : (sky > sig * sig ? sky / (sig * sig) : 0);
    double rn2 = p->gain > 0 ? p->rdnoise * p->rdnoise : 0;
    /* Estrellas saturadas: su meseta y sus bordes son tan abruptos como un
     * rayo. Se marcan los píxeles saturados con al menos dos vecinos
     * saturados y se agranda la zona 4 px; ahí no se buscan rayos (como la
     * máscara de saturación de astroscrappy). Sin nivel de saturación, se
     * estima: si hay una meseta (10 o más píxeles al 97 % del máximo), el
     * 90 % del máximo. */
    double satl = p->satlevel;
    if (!(satl > 0)) {
        double mx = -INFINITY;
        for (size_t q = 0; q < N; q++) if (work[q] > mx) mx = work[q];
        size_t nt = 0;
        for (size_t q = 0; q < N; q++) if (work[q] >= 0.97 * mx) nt++;
        if (isfinite(mx) && mx > sky + 50 * sig && nt >= 10) satl = 0.9 * mx;
    }
    unsigned char *satm = calloc(N, 1);
    if (satm && satl > 0) {
        unsigned char *core_ = calloc(N, 1);
        for (int y = 1; y < h - 1; y++)
            for (int x = 1; x < w - 1; x++) {
                size_t q = (size_t)y * w + x;
                if (!(work[q] >= satl)) continue;
                int ns = 0;
                for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) if ((i || j) && work[q + (size_t)(j * w) + i] >= satl) ns++;
                if (ns >= 2 && core_) core_[q] = 1;
            }
        const int R = 4;
        for (int y = 0; y < h && core_; y++)
            for (int x = 0; x < w; x++) {
                if (!core_[(size_t)y * w + x]) continue;
                for (int j = -R; j <= R; j++) for (int i = -R; i <= R; i++) {
                    int xx = x + i, yy = y + j;
                    if (xx >= 0 && yy >= 0 && xx < w && yy < h && i * i + j * j <= R * R) satm[(size_t)yy * w + xx] = 1;
                }
            }
        free(core_);
    }
    int added = 0;
    for (int it = 0; it < (p->niter > 0 ? p->niter : 1); it++) {
        laplace_plus(work, L, w, h);
        median_filter(work, M5, w, h, 2);
        for (size_t q = 0; q < N; q++) {
            double m = M5[q];
            /* ruido esperado: con la ganancia de la cabecera, Poisson más lectura (imagen sin
             * bias); sin ella, la σ del cielo más el Poisson de lo que hay sobre el cielo */
            double nse;
            if (p->gain > 0) nse = sqrt(fmax(g * m, 1e-4) + rn2) / g;
            else if (g > 0) nse = sqrt(sig * sig + fmax(m - sky, 0) / g);
            else nse = sig;
            S[q] = (float)(L[q] / (2 * nse));
            T[q] = (float)nse;
        }
        median_filter(S, F, w, h, 2);                       /* F: mediana de S (fondo del laplaciano) */
        for (size_t q = 0; q < N; q++) S[q] -= F[q];        /* S' */
        /* estructura fina: M3 − M7(M3) */
        median_filter(work, F, w, h, 1);
        median_filter(F, M5, w, h, 3);
        for (size_t q = 0; q < N; q++) {
            double f = F[q] - M5[q];
            F[q] = (float)(f > 0.01 * T[q] ? f / T[q] : 0.01);
        }
        int newc = 0;
        unsigned char *cand = calloc(N, 1);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                size_t q = (size_t)y * w + x;
                if (!(S[q] > p->sigclip) || (satm && satm[q])) continue;
                double ratio = S[q] / F[q];                    /* laplaciano / estructura fina (los dos en σ) */
                if (ratio < p->objlim) continue;
                if (p->satlevel > 0 && work[q] >= p->satlevel) {
                    /* saturado: si tiene vecinos saturados es una estrella grande */
                    int ns = 0;
                    for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
                        int xx = x + i, yy = y + j;
                        if ((i || j) && xx >= 0 && yy >= 0 && xx < w && yy < h && work[(size_t)yy * w + xx] >= p->satlevel) ns++;
                    }
                    if (ns >= 2) continue;
                }
                cand[q] = 1;
                if (sharp_out && ratio > sharp_out[q]) sharp_out[q] = (float)ratio;
            }
        /* crecer: vecinos con S' > sigclip, después con S' > sigfrac·sigclip */
        for (int pass = 0; pass < 2; pass++) {
            double thr = pass == 0 ? p->sigclip : p->sigfrac * p->sigclip;
            unsigned char *g2 = malloc(N);
            memcpy(g2, cand, N);
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    size_t q = (size_t)y * w + x;
                    if (cand[q] || !(S[q] > thr) || (satm && satm[q])) continue;
                    int nb = 0;
                    for (int j = -1; j <= 1 && !nb; j++) for (int i = -1; i <= 1; i++) {
                        int xx = x + i, yy = y + j;
                        if (xx >= 0 && yy >= 0 && xx < w && yy < h && cand[(size_t)yy * w + xx]) { nb = 1; break; }
                    }
                    if (nb) g2[q] = 1;
                }
            free(cand);
            cand = g2;
        }
        for (size_t q = 0; q < N; q++) if (cand[q] && !mask[q]) { mask[q] = 1; newc++; }
        free(cand);
        added += newc;
        if (!newc) break;
        /* limpiar lo encontrado para la pasada siguiente: mediana de 5×5 sin rayos */
        for (size_t q = 0; q < N; q++) M5[q] = mask[q] ? NAN : work[q];
        median_filter(M5, L, w, h, 2);
        for (size_t q = 0; q < N; q++) if (mask[q] && !isnan(L[q])) work[q] = L[q];
    }
    free(L); free(M5); free(S); free(T); free(F); free(satm);
    return added;
}

static int cmp_peak_desc(const void *a, const void *b)
{
    double x = ((const PmCr *)a)->snr, y = ((const PmCr *)b)->snr;
    return (x < y) - (x > y);
}

int pm_cr_detect(const PmImage *img, const PmCrParams *p, PmCr **out, int *n, int **label, char *msg, size_t len)
{
    *out = NULL; *n = 0; *label = NULL;
    if (msg && len) msg[0] = 0;
    int w = img->w, h = img->h, nc = img->nchan;
    size_t N = (size_t)w * h;
    int *lab = calloc(N * nc, sizeof(int));
    unsigned char *mask = malloc(N);
    float *work = malloc(sizeof(float) * N), *sharp = malloc(sizeof(float) * N);
    int *stack = malloc(sizeof(int) * N);
    if (!lab || !mask || !work || !sharp || !stack) {
        free(lab); free(mask); free(work); free(sharp); free(stack);
        if (msg) snprintf(msg, len, _("sin memoria"));
        return -1;
    }
    int cap = 256, cnt = 0;
    PmCr *cr = malloc(sizeof(PmCr) * cap);
    for (int c = 0; c < nc; c++) {
        const float *d = pm_plane(img, c);
        memcpy(work, d, sizeof(float) * N);
        memset(mask, 0, N);
        for (size_t q = 0; q < N; q++) sharp[q] = 0;
        if (detect_plane(work, w, h, p, mask, sharp) < 0) { if (msg) snprintf(msg, len, _("sin memoria")); break; }
        /* grupos conexos (8 vecinos) */
        int *L = lab + N * c;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                size_t q0 = (size_t)y * w + x;
                if (!mask[q0] || L[q0]) continue;
                if (cnt == cap) { cap *= 2; cr = realloc(cr, sizeof(PmCr) * cap); }
                PmCr *r = &cr[cnt];
                memset(r, 0, sizeof *r);
                r->x0 = r->x1 = x; r->y0 = r->y1 = y;
                r->peak = -1e30;
                r->chan = c;
                int sp = 0;
                stack[sp++] = (int)q0;
                L[q0] = cnt + 1;
                while (sp) {
                    int q = stack[--sp], qx = q % w, qy = q / w;
                    r->npix++;
                    if (qx < r->x0) r->x0 = qx;
                    if (qx > r->x1) r->x1 = qx;
                    if (qy < r->y0) r->y0 = qy;
                    if (qy > r->y1) r->y1 = qy;
                    if (d[q] > r->peak) r->peak = d[q];
                    if (sharp[q] > r->sharp) r->sharp = sharp[q];
                    for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
                        int xx = qx + i, yy = qy + j;
                        if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                        size_t qq = (size_t)yy * w + xx;
                        if (mask[qq] && !L[qq]) { L[qq] = cnt + 1; stack[sp++] = (int)qq; }
                    }
                }
                /* fondo local: mediana del anillo de 3 px alrededor de la caja, sin rayos */
                float ring[2048];
                int k = 0;
                for (int yy = r->y0 - 4; yy <= r->y1 + 4 && k < 2048; yy++)
                    for (int xx = r->x0 - 4; xx <= r->x1 + 4 && k < 2048; xx++) {
                        if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                        if (xx >= r->x0 - 1 && xx <= r->x1 + 1 && yy >= r->y0 - 1 && yy <= r->y1 + 1) continue;
                        size_t qq = (size_t)yy * w + xx;
                        if (mask[qq] || isnan(d[qq])) continue;
                        ring[k++] = d[qq];
                    }
                r->bg = k ? pm_median_inplace(ring, (size_t)k) : 0;
                if (k > 3) {
                    for (int z = 0; z < k; z++) ring[z] = (float)fabs(ring[z] - r->bg);
                    r->sigma = 1.4826 * pm_median_inplace(ring, (size_t)k);
                }
                if (!(r->sigma > 0)) r->sigma = 1;
                double sw = 0, sx = 0, sy = 0;
                for (int yy = r->y0; yy <= r->y1; yy++)
                    for (int xx = r->x0; xx <= r->x1; xx++) {
                        size_t qq = (size_t)yy * w + xx;
                        if (L[qq] != cnt + 1) continue;
                        double v = d[qq] - r->bg;
                        r->flux += v;
                        if (v > 0) { sw += v; sx += v * (xx + 0.5); sy += v * (yy + 0.5); }
                    }
                r->x = sw > 0 ? sx / sw : (r->x0 + r->x1 + 1) / 2.0;
                r->y = sw > 0 ? sy / sw : (r->y0 + r->y1 + 1) / 2.0;
                r->snr = (r->peak - r->bg) / r->sigma;
                cnt++;
            }
    }
    free(mask); free(work); free(sharp); free(stack);
    /* ordenados por S/N, con las etiquetas renumeradas */
    int *inv = malloc(sizeof(int) * (cnt ? cnt : 1));
    PmCr *tmp = malloc(sizeof(PmCr) * (cnt ? cnt : 1));
    for (int i = 0; i < cnt; i++) { tmp[i] = cr[i]; tmp[i].state = i; }   /* state guarda el índice viejo */
    qsort(tmp, (size_t)cnt, sizeof(PmCr), cmp_peak_desc);
    /* los que apenas sobresalen del fondo local son ruido o píxeles tibios: afuera */
    int keep = cnt;
    while (keep > 0 && p->minsnr > 0 && tmp[keep - 1].snr < p->minsnr) keep--;
    for (int i = 0; i < cnt; i++) { inv[tmp[i].state] = i < keep ? i : -1; tmp[i].state = PM_CR_PENDING; }
    for (size_t q = 0; q < N * nc; q++) if (lab[q]) lab[q] = inv[lab[q] - 1] + 1;
    cnt = keep;
    free(cr); free(inv);
    *out = tmp;
    *n = cnt;
    *label = lab;
    return 0;
}

int pm_cr_clean(PmImage *img, const int *label, const PmCr *cr, int n)
{
    int w = img->w, h = img->h, nc = img->nchan, done = 0;
    size_t N = (size_t)w * h;
    char *use = calloc((size_t)(n > 0 ? n : 1), 1);
    for (int i = 0; i < n; i++) if (cr[i].state != PM_CR_REJECTED) { use[i] = 1; done++; }
    for (int c = 0; c < nc; c++) {
        const int *L = label + N * c;
        float *d = pm_plane(img, c);
        /* máscara: los píxeles de los rayos que se limpian y un píxel alrededor */
        unsigned char *m = calloc(N, 1);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int l = L[(size_t)y * w + x];
                if (!l || !use[l - 1]) continue;
                for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
                    int xx = x + i, yy = y + j;
                    if (xx >= 0 && yy >= 0 && xx < w && yy < h) m[(size_t)yy * w + xx] = 1;
                }
            }
        float buf[225];
        float *nd = malloc(sizeof(float) * N);
        memcpy(nd, d, sizeof(float) * N);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                size_t q = (size_t)y * w + x;
                if (!m[q]) continue;
                int k = 0;
                for (int r = 2; r <= 7 && k < 5; r++) {
                    k = 0;
                    for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) {
                        int xx = x + i, yy = y + j;
                        if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                        size_t qq = (size_t)yy * w + xx;
                        if (m[qq] || isnan(d[qq])) continue;
                        if (k < 225) buf[k++] = d[qq];
                    }
                }
                if (k) nd[q] = (float)pm_median_inplace(buf, (size_t)k);
            }
        memcpy(d, nd, sizeof(float) * N);
        free(nd);
        free(m);
    }
    free(use);
    img->modified = 1;
    return done;
}
