/* Photometria — fotometría por ajuste de PSF. Ver psfphot.h.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "psfphot.h"
#include "align.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SUB 5                 /* submuestreo por lado para integrar en el píxel */
#define MAXG 16               /* estrellas por grupo */

static double moffat_fwhm(double alpha, double beta) { return 2 * alpha * sqrt(pow(2, 1 / beta) - 1); }

static void finish_model(PmPsfModel *m)
{
    if (m->b > m->a) { double t = m->a; m->a = m->b; m->b = t; m->theta += M_PI / 2; }
    m->theta = fmod(m->theta, M_PI);
    if (m->theta < 0) m->theta += M_PI;
    m->fwhm = sqrt(moffat_fwhm(m->a, m->beta) * moffat_fwhm(m->b, m->beta));
    m->ell = m->a > 0 ? 1 - m->b / m->a : 0;
}

void pm_psf_circular(PmPsfModel *m, double fwhm, double beta)
{
    memset(m, 0, sizeof *m);
    if (!(beta > 1.05)) beta = 3;
    if (!(fwhm > 0.3)) fwhm = 3;
    m->beta = beta;
    m->a = m->b = fwhm / (2 * sqrt(pow(2, 1 / beta) - 1));
    m->ok = 1;
    finish_model(m);
}

/* Valor del perfil (flujo 1) en el punto (dx, dy) relativo al centro. */
static inline double moffat_at(double a, double b, double ct, double st, double beta, double norm, double dx, double dy)
{
    double u = dx * ct + dy * st, v = -dx * st + dy * ct;
    double q = (u * u) / (a * a) + (v * v) / (b * b);
    return norm * pow(1 + q, -beta);
}

static double pixel_value(double a, double b, double th, double beta, double x0, double y0, int ix, int iy)
{
    double ct = cos(th), st = sin(th), norm = (beta - 1) / (M_PI * a * b), s = 0;
    for (int j = 0; j < SUB; j++)
        for (int i = 0; i < SUB; i++) {
            double px = ix + (i + 0.5) / SUB, py = iy + (j + 0.5) / SUB;
            s += moffat_at(a, b, ct, st, beta, norm, px - x0, py - y0);
        }
    return s / (SUB * SUB);
}

/* Valor integrado en el píxel y sus derivadas respecto de
 * (x0, y0, ln a, ln b, θ, ln(β − 1)), analíticas en cada submuestra. */
static double pixel_grad(double a, double b, double th, double beta, double x0, double y0, int ix, int iy, double g[6])
{
    double ct = cos(th), st = sin(th), norm = (beta - 1) / (M_PI * a * b), s = 0;
    double ia2 = 1 / (a * a), ib2 = 1 / (b * b);
    for (int k = 0; k < 6; k++) g[k] = 0;
    for (int j = 0; j < SUB; j++)
        for (int i = 0; i < SUB; i++) {
            double dx = ix + (i + 0.5) / SUB - x0, dy = iy + (j + 0.5) / SUB - y0;
            double u = dx * ct + dy * st, v = -dx * st + dy * ct;
            double q = u * u * ia2 + v * v * ib2, base = pow(1 + q, -beta), f = norm * base;
            double dfdq = -beta * f / (1 + q);
            s += f;
            g[0] += dfdq * (-2 * u * ct * ia2 + 2 * v * st * ib2);
            g[1] += dfdq * (-2 * u * st * ia2 - 2 * v * ct * ib2);
            g[2] += -f + dfdq * (-2 * u * u * ia2);
            g[3] += -f + dfdq * (-2 * v * v * ib2);
            g[4] += dfdq * (2 * u * v * ia2 - 2 * u * v * ib2);
            g[5] += f * (1 - (beta - 1) * log(1 + q));
        }
    double inv = 1.0 / (SUB * SUB);
    for (int k = 0; k < 6; k++) g[k] *= inv;
    return s * inv;
}

double pm_psf_pixel(const PmPsfModel *m, double x0, double y0, int ix, int iy)
{
    return pixel_value(m->a, m->b, m->theta, m->beta, x0, y0, ix, iy);
}

/* ---------- álgebra ---------- */

static int chol_solve(double *A, double *b, int q)
{
    for (int j = 0; j < q; j++) {
        double d = A[j * q + j];
        for (int k = 0; k < j; k++) d -= A[j * q + k] * A[j * q + k];
        if (!(d > 1e-300)) return -1;
        d = sqrt(d);
        A[j * q + j] = d;
        for (int i = j + 1; i < q; i++) {
            double s = A[i * q + j];
            for (int k = 0; k < j; k++) s -= A[i * q + k] * A[j * q + k];
            A[i * q + j] = s / d;
        }
    }
    for (int i = 0; i < q; i++) {
        double s = b[i];
        for (int k = 0; k < i; k++) s -= A[i * q + k] * b[k];
        b[i] = s / A[i * q + i];
    }
    for (int i = q - 1; i >= 0; i--) {
        double s = b[i];
        for (int k = i + 1; k < q; k++) s -= A[k * q + i] * b[k];
        b[i] = s / A[i * q + i];
    }
    return 0;
}

/* Inversa de una matriz simétrica definida positiva (para las varianzas). */
static int sym_inverse_diag(const double *A, int q, double *diag)
{
    double *L = malloc(sizeof(double) * (size_t)(q * q)), *e = malloc(sizeof(double) * (size_t)q);
    if (!L || !e) { free(L); free(e); return -1; }
    for (int k = 0; k < q; k++) {
        memcpy(L, A, sizeof(double) * (size_t)(q * q));
        for (int i = 0; i < q; i++) e[i] = i == k;
        if (chol_solve(L, e, q)) { free(L); free(e); return -1; }
        diag[k] = e[k];
    }
    free(L); free(e);
    return 0;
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

/* Fondo y su σ en un anillo (mediana y 1.4826·MAD). */
static void ring_bg(const PmImage *img, int c, double x, double y, double r1, double r2, double *bg, double *sig)
{
    const float *p = pm_plane(img, c);
    int n = 0, cap = (int)(M_PI * r2 * r2 + 4 * r2 + 8);
    double *v = malloc(sizeof(double) * (size_t)cap);
    *bg = NAN; *sig = NAN;
    if (!v) return;
    for (int iy = (int)floor(y - r2); iy <= (int)ceil(y + r2); iy++) {
        if (iy < 0 || iy >= img->h) continue;
        for (int ix = (int)floor(x - r2); ix <= (int)ceil(x + r2); ix++) {
            if (ix < 0 || ix >= img->w || n >= cap) continue;
            double r = hypot(ix + 0.5 - x, iy + 0.5 - y);
            float val = p[(size_t)iy * img->w + ix];
            if (r >= r1 && r <= r2 && isfinite(val)) v[n++] = val;
        }
    }
    if (n >= 5) {
        double med = median(v, n);
        for (int i = 0; i < n; i++) v[i] = fabs(v[i] - med);
        double mad = median(v, n);
        *bg = med;
        *sig = 1.4826 * mad;
    }
    free(v);
}

/* ---------- forma de la PSF ---------- */

/* Ajuste individual con los 8 parámetros (F, x, y, B, ln a, ln b, θ, ln(β−1)),
 * derivadas numéricas. Devuelve 0 si convergió. */
static int fit_single_shape(const PmImage *img, int c, double x, double y, double fwhm0, double sat,
                            PmPsfModel *out, double *flux)
{
    const float *pd = pm_plane(img, c);
    double R = fmax(3 * fwhm0, 6);
    int x0 = (int)floor(x - R), x1 = (int)ceil(x + R), y0 = (int)floor(y - R), y1 = (int)ceil(y + R);
    if (x0 < 0 || y0 < 0 || x1 >= img->w || y1 >= img->h) return -1;
    int npx = 0, cap = (x1 - x0 + 1) * (y1 - y0 + 1);
    int *px = malloc(sizeof(int) * (size_t)cap * 2);
    double *dv = malloc(sizeof(double) * (size_t)cap), *wv = malloc(sizeof(double) * (size_t)cap);
    if (!px || !dv || !wv) { free(px); free(dv); free(wv); return -1; }
    double bg, sig;
    ring_bg(img, c, x, y, R, R + 5, &bg, &sig);
    if (!isfinite(bg) || !(sig > 0)) sig = 1;
    if (!isfinite(bg)) bg = 0;
    double sum = 0;
    for (int iy = y0; iy <= y1; iy++)
        for (int ix = x0; ix <= x1; ix++) {
            double r = hypot(ix + 0.5 - x, iy + 0.5 - y);
            float v = pd[(size_t)iy * img->w + ix];
            if (r > R || !isfinite(v) || (sat > 0 && v >= sat)) continue;
            px[2 * npx] = ix; px[2 * npx + 1] = iy;
            dv[npx] = v;
            wv[npx] = 1 / (sig * sig + fmax(v - bg, 0) / 1.0);
            sum += v - bg;
            npx++;
        }
    if (npx < 20 || !(sum > 0)) { free(px); free(dv); free(wv); return -1; }
    /* Parámetros: F, x, y, B, ln FWHM_a, ln FWHM_b, θ, γ = 1/β. Con el FWHM y γ
     * la gaussiana (γ → 0) es un borde suave y el FWHM no se pierde si γ toca el tope. */
    double p[8] = { sum, x, y, bg, log(fwhm0), log(fwhm0) - 0.05, 0.3, 1 / 3.0 };
    double lam = 1e-3, chi = INFINITY;
    double J[8], A[64], g[8], h[8];
    int it, ok = 0, rejected = 0;
    for (it = 0; it < 150; it++) {
        double ch = 0;
        memset(A, 0, sizeof A); memset(g, 0, sizeof g);
        double ga = p[7], be = 1 / ga, k2 = pow(2, ga), ksq = sqrt(k2 - 1);
        double a = exp(p[4]) / (2 * ksq), b = exp(p[5]) / (2 * ksq);
        double dlna_dg = -0.5 * k2 * log(2.0) / (k2 - 1);
        for (int k = 0; k < npx; k++) {
            int ix = px[2 * k], iy = px[2 * k + 1];
            double gg[6];
            double base = pixel_grad(a, b, p[6], be, p[1], p[2], ix, iy, gg);
            double mdl = p[3] + p[0] * base, r = dv[k] - mdl;
            ch += wv[k] * r * r;
            double dfdbeta = gg[5] / (be - 1);
            J[0] = base;
            J[1] = p[0] * gg[0]; J[2] = p[0] * gg[1];
            J[3] = 1;
            J[4] = p[0] * gg[2]; J[5] = p[0] * gg[3]; J[6] = p[0] * gg[4];
            J[7] = p[0] * ((gg[2] + gg[3]) * dlna_dg - dfdbeta / (ga * ga));
            for (int u = 0; u < 8; u++) {
                g[u] += wv[k] * J[u] * r;
                for (int v = 0; v <= u; v++) A[u * 8 + v] += wv[k] * J[u] * J[v];
            }
        }
        if (it == 0 || rejected) { chi = ch; rejected = 0; }
        else if (ch > chi) {   /* el paso anterior empeoró: deshacer y amortiguar más */
            for (int q = 0; q < 8; q++) p[q] -= h[q];
            lam *= 10;
            rejected = 1;
            if (lam > 1e6) { ok = 1; break; }
            continue;
        } else {
            if ((chi - ch) / chi < 1e-7) { ok = 1; chi = ch; break; }
            chi = ch;
            lam = fmax(lam / 10, 1e-7);
        }
        for (int u = 0; u < 8; u++) for (int v = u + 1; v < 8; v++) A[u * 8 + v] = A[v * 8 + u];
        double M[64];
        memcpy(M, A, sizeof M);
        double dmax = 0;
        for (int u = 0; u < 8; u++) dmax = fmax(dmax, A[u * 8 + u]);
        for (int u = 0; u < 8; u++) M[u * 8 + u] = A[u * 8 + u] * (1 + lam) + 1e-9 * dmax + 1e-300;
        memcpy(h, g, sizeof h);
        if (chol_solve(M, h, 8)) { lam *= 10; memset(h, 0, sizeof h); continue; }
        if (fabs(h[1]) > 1) h[1] = copysign(1, h[1]);
        if (fabs(h[2]) > 1) h[2] = copysign(1, h[2]);
        for (int q = 4; q < 7; q++) if (fabs(h[q]) > 0.3) h[q] = copysign(0.3, h[q]);
        /* γ dentro de [0.01, 0.9] (β entre 1.1 y 100): el paso se recorta para no salirse */
        if (p[7] + h[7] < 0.01) h[7] = 0.01 - p[7];
        if (p[7] + h[7] > 0.9) h[7] = 0.9 - p[7];
        for (int q = 0; q < 8; q++) p[q] += h[q];
    }
    if (it >= 150) ok = 1;   /* sin convergencia fina, pero con un mínimo razonable */
    free(px); free(dv); free(wv);
    double be = 1 / p[7], ksq = sqrt(pow(2, p[7]) - 1);
    if (!ok || !(p[0] > 0) || hypot(p[1] - x, p[2] - y) > fwhm0) return -1;
    memset(out, 0, sizeof *out);
    out->a = exp(p[4]) / (2 * ksq); out->b = exp(p[5]) / (2 * ksq); out->theta = p[6]; out->beta = be; out->ok = 1;
    finish_model(out);
    if (out->fwhm < 0.5 || out->fwhm > 5 * fwhm0 + 5) return -1;
    if (flux) *flux = p[0];
    return 0;
}

int pm_psf_build(const PmImage *img, int c, const double *x, const double *y, int n,
                 double fwhm0, double sat, PmPsfModel *m)
{
    if (!(fwhm0 > 0.5)) fwhm0 = 3;
    pm_psf_circular(m, fwhm0, 3);
    m->ok = 0;
    enum { MAXS = 25 };
    double sx[60], sy[60];
    int ns = 0;
    if (n > 0) {
        for (int i = 0; i < n && ns < 60; i++) { sx[ns] = x[i]; sy[ns] = y[i]; ns++; }
    } else {
        /* Las más brillantes sin saturar y sin vecinas a menos de 4 FWHM. */
        PmStar det[400];
        int nd = pm_detect_stars(img, c, 10, det, 400);
        for (int i = 0; i < nd && ns < 60; i++) {
            if (sat > 0 && det[i].peak >= 0.9 * sat) continue;
            if (det[i].x < 4 * fwhm0 || det[i].y < 4 * fwhm0 || det[i].x > img->w - 4 * fwhm0 || det[i].y > img->h - 4 * fwhm0) continue;
            int iso = 1;
            for (int j = 0; j < nd && iso; j++) if (j != i && hypot(det[j].x - det[i].x, det[j].y - det[i].y) < 4 * fwhm0) iso = 0;
            if (iso) { sx[ns] = det[i].x; sy[ns] = det[i].y; ns++; }
        }
    }
    double la[MAXS], lb[MAXS], lt[MAXS], lbe[MAXS], lf[MAXS];
    PmPsfModel one[MAXS];
    int k = 0;
    for (int i = 0; i < ns && k < MAXS; i++) {
        if (fit_single_shape(img, c, sx[i], sy[i], fwhm0, sat, &one[k], NULL) == 0) k++;
    }
    if (k == 0) return -1;
    /* Mediana de cada parámetro; el ángulo, como mediana de 2θ en vectores (es un eje). */
    double cx = 0, cy = 0;
    for (int i = 0; i < k; i++) {
        la[i] = one[i].a; lb[i] = one[i].b; lbe[i] = one[i].beta; lf[i] = one[i].fwhm;
        double w = one[i].ell;
        cx += w * cos(2 * one[i].theta); cy += w * sin(2 * one[i].theta);
        lt[i] = one[i].theta;
    }
    (void)lt;
    double fw[MAXS];
    memcpy(fw, lf, sizeof(double) * (size_t)k);
    m->a = median(la, k);
    m->b = median(lb, k);
    m->beta = median(lbe, k);
    m->theta = 0.5 * atan2(cy, cx);
    m->ok = 1;
    m->nstars = k;
    finish_model(m);
    double medf = median(fw, k), s = 0;
    for (int i = 0; i < k; i++) s += fabs(lf[i] - medf);
    m->scatter = k > 1 ? 1.2533 * s / k / medf : 0;
    return 0;
}

/* ---------- ajuste de grupos ---------- */

int pm_psf_fit_group(const PmImage *img, int c, const PmPsfModel *m, PmPsfStar *s, int n,
                     double radius, double maxshift, double gain, double rdnoise, double sat)
{
    if (n < 1 || n > MAXG || !m->ok) return -1;
    if (!(radius > 1)) radius = 1.5 * m->fwhm;
    const float *pd = pm_plane(img, c);
    /* Píxeles: la unión de los discos de ajuste. */
    double gx0 = INFINITY, gy0 = INFINITY, gx1 = -INFINITY, gy1 = -INFINITY, cxm = 0, cym = 0;
    for (int j = 0; j < n; j++) {
        gx0 = fmin(gx0, s[j].x); gx1 = fmax(gx1, s[j].x); gy0 = fmin(gy0, s[j].y); gy1 = fmax(gy1, s[j].y);
        cxm += s[j].x / n; cym += s[j].y / n;
        s[j].ok = 0;
    }
    int x0 = (int)floor(gx0 - radius), x1 = (int)ceil(gx1 + radius), y0 = (int)floor(gy0 - radius), y1 = (int)ceil(gy1 + radius);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= img->w) x1 = img->w - 1;
    if (y1 >= img->h) y1 = img->h - 1;
    if (x1 <= x0 || y1 <= y0) return -1;
    int cap = (x1 - x0 + 1) * (y1 - y0 + 1), npx = 0;
    int *px = malloc(sizeof(int) * (size_t)cap * 2);
    double *dv = malloc(sizeof(double) * (size_t)cap), *wv = malloc(sizeof(double) * (size_t)cap);
    if (!px || !dv || !wv) { free(px); free(dv); free(wv); return -1; }
    /* Fondo inicial y ruido: anillo alrededor del grupo. */
    double span = hypot(gx1 - gx0, gy1 - gy0) / 2;
    double bg, sig;
    ring_bg(img, c, cxm, cym, span + radius + 3 * m->fwhm, span + radius + 3 * m->fwhm + 6, &bg, &sig);
    if (!isfinite(bg)) bg = 0;
    if (!(sig > 0)) sig = 1;
    double g = gain > 0 ? gain : 1;
    double ron2 = gain > 0 && rdnoise > 0 ? (rdnoise / gain) * (rdnoise / gain) : 0;
    for (int iy = y0; iy <= y1; iy++)
        for (int ix = x0; ix <= x1; ix++) {
            int in = 0;
            for (int j = 0; j < n && !in; j++) if (hypot(ix + 0.5 - s[j].x, iy + 0.5 - s[j].y) <= radius) in = 1;
            float v = pd[(size_t)iy * img->w + ix];
            if (!in || !isfinite(v) || (sat > 0 && v >= sat)) continue;
            px[2 * npx] = ix; px[2 * npx + 1] = iy;
            dv[npx] = v;
            /* varianza: la del cielo (medida) más Poisson de la estrella */
            wv[npx] = 1 / (sig * sig + ron2 * 0 + fmax(v - bg, 0) / g);
            npx++;
        }
    /* Parámetros: por estrella F (y x, y si es libre), más el fondo. */
    int q = 1, idx[MAXG][3];
    for (int j = 0; j < n; j++) {
        idx[j][0] = s[j].fixflux ? -1 : q++;
        if (s[j].fixed) idx[j][1] = idx[j][2] = -1; else { idx[j][1] = q++; idx[j][2] = q++; }
    }
    if (npx < q + 3) { free(px); free(dv); free(wv); return -1; }
    double *P = calloc((size_t)q, sizeof(double)), *best = calloc((size_t)q, sizeof(double));
    double *A = malloc(sizeof(double) * (size_t)(q * q)), *G = malloc(sizeof(double) * (size_t)q), *J = malloc(sizeof(double) * (size_t)q);
    double *M = malloc(sizeof(double) * (size_t)(q * q)), *H = malloc(sizeof(double) * (size_t)q);
    double xs0[MAXG], ys0[MAXG];
    if (!P || !best || !A || !G || !J || !M || !H) { free(px); free(dv); free(wv); free(P); free(best); free(A); free(G); free(J); free(M); free(H); return -1; }
    P[0] = bg;
    for (int j = 0; j < n; j++) {
        xs0[j] = s[j].x; ys0[j] = s[j].y;
        /* flujo inicial: mínimos cuadrados lineales con la PSF en su lugar */
        double num = 0, den = 0;
        for (int k = 0; k < npx; k++) {
            double f = pm_psf_pixel(m, s[j].x, s[j].y, px[2 * k], px[2 * k + 1]);
            num += f * (dv[k] - bg); den += f * f;
        }
        if (idx[j][0] >= 0) P[idx[j][0]] = den > 0 && num > 0 ? num / den : 1;
        if (idx[j][1] >= 0) { P[idx[j][1]] = s[j].x; P[idx[j][2]] = s[j].y; }
    }
    double reach = radius + 4 * m->fwhm;
    double lam = 1e-3, chi = INFINITY;
    int it, conv = 0, rejected = 0;
    for (it = 0; it < 50; it++) {
        memset(A, 0, sizeof(double) * (size_t)(q * q));
        memset(G, 0, sizeof(double) * (size_t)q);
        double ch = 0;
        for (int k = 0; k < npx; k++) {
            int ix = px[2 * k], iy = px[2 * k + 1];
            double mdl = P[0];
            memset(J, 0, sizeof(double) * (size_t)q);
            J[0] = 1;
            for (int j = 0; j < n; j++) {
                double xj = idx[j][1] >= 0 ? P[idx[j][1]] : s[j].x, yj = idx[j][2] >= 0 ? P[idx[j][2]] : s[j].y;
                if (fabs(ix + 0.5 - xj) > reach || fabs(iy + 0.5 - yj) > reach) continue;
                double F = idx[j][0] >= 0 ? P[idx[j][0]] : s[j].flux, f = pm_psf_pixel(m, xj, yj, ix, iy);
                mdl += F * f;
                if (idx[j][0] >= 0) J[idx[j][0]] = f;
                if (idx[j][1] >= 0) {
                    double gg[6];
                    pixel_grad(m->a, m->b, m->theta, m->beta, xj, yj, ix, iy, gg);
                    J[idx[j][1]] = F * gg[0];
                    J[idx[j][2]] = F * gg[1];
                }
            }
            double r = dv[k] - mdl;
            ch += wv[k] * r * r;
            for (int u = 0; u < q; u++) {
                if (J[u] == 0) continue;
                G[u] += wv[k] * J[u] * r;
                for (int v = 0; v <= u; v++) A[u * q + v] += wv[k] * J[u] * J[v];
            }
        }
        if (it > 0 && !rejected && ch > chi) {
            memcpy(P, best, sizeof(double) * (size_t)q);
            lam *= 10;
            rejected = 1;
            if (lam > 1e6) { conv = 1; break; }
            /* recalcular A y G en el mejor punto en la próxima vuelta */
            continue;
        }
        if (it > 0 && !rejected && (chi - ch) / fmax(chi, 1e-30) < 1e-7) { conv = 1; chi = ch; memcpy(best, P, sizeof(double) * (size_t)q); break; }
        if (!rejected) lam = fmax(lam / 10, 1e-7);
        rejected = 0;
        chi = ch;
        memcpy(best, P, sizeof(double) * (size_t)q);
        for (int u = 0; u < q; u++) for (int v = u + 1; v < q; v++) A[u * q + v] = A[v * q + u];
        memcpy(M, A, sizeof(double) * (size_t)(q * q));
        for (int u = 0; u < q; u++) M[u * q + u] = M[u * q + u] * (1 + lam) + 1e-12;
        memcpy(H, G, sizeof(double) * (size_t)q);
        if (chol_solve(M, H, q)) { lam *= 10; continue; }
        for (int j = 0; j < n; j++)
            if (idx[j][1] >= 0) {
                for (int z = 1; z <= 2; z++) if (fabs(H[idx[j][z]]) > 0.5) H[idx[j][z]] = copysign(0.5, H[idx[j][z]]);
            }
        for (int u = 0; u < q; u++) P[u] += H[u];
        for (int j = 0; j < n; j++) {
            if (idx[j][1] < 0) continue;
            /* corrimiento máximo desde la posición inicial */
            double dx = P[idx[j][1]] - xs0[j], dy = P[idx[j][2]] - ys0[j], d = hypot(dx, dy);
            if (maxshift > 0 && d > maxshift) { P[idx[j][1]] = xs0[j] + dx * maxshift / d; P[idx[j][2]] = ys0[j] + dy * maxshift / d; }
        }
    }
    if (it >= 50) conv = 1;
    memcpy(P, best, sizeof(double) * (size_t)q);
    /* Matriz en el mejor punto para los errores (recalculada). */
    memset(A, 0, sizeof(double) * (size_t)(q * q));
    double ch = 0;
    double *qsum = calloc((size_t)n, sizeof(double));
    for (int k = 0; k < npx; k++) {
        int ix = px[2 * k], iy = px[2 * k + 1];
        double mdl = P[0];
        memset(J, 0, sizeof(double) * (size_t)q);
        J[0] = 1;
        for (int j = 0; j < n; j++) {
            double xj = idx[j][1] >= 0 ? P[idx[j][1]] : s[j].x, yj = idx[j][2] >= 0 ? P[idx[j][2]] : s[j].y;
            if (fabs(ix + 0.5 - xj) > reach || fabs(iy + 0.5 - yj) > reach) continue;
            double F = idx[j][0] >= 0 ? P[idx[j][0]] : s[j].flux, f = pm_psf_pixel(m, xj, yj, ix, iy);
            mdl += F * f;
            if (idx[j][0] >= 0) J[idx[j][0]] = f;
            if (idx[j][1] >= 0) {
                double gg[6];
                pixel_grad(m->a, m->b, m->theta, m->beta, xj, yj, ix, iy, gg);
                J[idx[j][1]] = F * gg[0];
                J[idx[j][2]] = F * gg[1];
            }
        }
        double r = dv[k] - mdl;
        ch += wv[k] * r * r;
        for (int j = 0; j < n && qsum; j++) {
            double xj = idx[j][1] >= 0 ? P[idx[j][1]] : s[j].x, yj = idx[j][2] >= 0 ? P[idx[j][2]] : s[j].y;
            if (hypot(ix + 0.5 - xj, iy + 0.5 - yj) <= radius) qsum[j] += fabs(r);
        }
        for (int u = 0; u < q; u++) for (int v = 0; v <= u; v++) A[u * q + v] += wv[k] * J[u] * J[v];
    }
    for (int u = 0; u < q; u++) for (int v = u + 1; v < q; v++) A[u * q + v] = A[v * q + u];
    double *dg = malloc(sizeof(double) * (size_t)q);
    int dof = npx - q;
    double red = dof > 0 ? ch / dof : 1;
    int inv = dg ? sym_inverse_diag(A, q, dg) : -1;
    for (int j = 0; j < n; j++) {
        if (idx[j][0] >= 0) s[j].flux = P[idx[j][0]];
        if (idx[j][1] >= 0) { s[j].x = P[idx[j][1]]; s[j].y = P[idx[j][2]]; }
        s[j].bg = P[0];
        s[j].chi2 = red;
        s[j].npix = npx;
        s[j].flux_err = idx[j][0] < 0 ? 0 : inv == 0 ? sqrt(fmax(dg[idx[j][0]], 0) * fmax(red, 1)) : NAN;
        s[j].qfit = qsum && s[j].flux > 0 ? qsum[j] / s[j].flux : NAN;
        s[j].ok = conv && isfinite(s[j].flux) && isfinite(s[j].flux_err);
    }
    free(dg); free(qsum);
    free(px); free(dv); free(wv); free(P); free(best); free(A); free(G); free(J); free(M); free(H);
    return conv ? 0 : -1;
}

void pm_psf_residual_box(const PmImage *img, int c, const PmPsfModel *m, const PmPsfStar *s, int n,
                         double cx, double cy, int half, float *out)
{
    const float *pd = pm_plane(img, c);
    int W = 2 * half + 1, ix0 = (int)floor(cx) - half, iy0 = (int)floor(cy) - half;
    for (int v = 0; v < W; v++)
        for (int u = 0; u < W; u++) {
            int ix = ix0 + u, iy = iy0 + v;
            float o = NAN;
            if (ix >= 0 && iy >= 0 && ix < img->w && iy < img->h) {
                double mdl = n > 0 ? s[0].bg : 0;
                for (int j = 0; j < n; j++) if (s[j].ok) mdl += s[j].flux * pm_psf_pixel(m, s[j].x, s[j].y, ix, iy);
                o = (float)(pd[(size_t)iy * img->w + ix] - mdl);
            }
            out[v * W + u] = o;
        }
}

void pm_psf_subtract(PmImage *img, int c, const PmPsfModel *m, const PmPsfStar *s, int n, double reach)
{
    if (!m->ok) return;
    float *pd = (float *)pm_plane(img, c);
    if (!(reach > 0)) reach = 8 * m->fwhm;
    for (int j = 0; j < n; j++) {
        if (!s[j].ok || !(s[j].flux > 0) || !isfinite(s[j].x) || !isfinite(s[j].y)) continue;
        int x0 = (int)floor(s[j].x - reach), x1 = (int)ceil(s[j].x + reach);
        int y0 = (int)floor(s[j].y - reach), y1 = (int)ceil(s[j].y + reach);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 >= img->w) x1 = img->w - 1;
        if (y1 >= img->h) y1 = img->h - 1;
        for (int iy = y0; iy <= y1; iy++)
            for (int ix = x0; ix <= x1; ix++) {
                if (hypot(ix + 0.5 - s[j].x, iy + 0.5 - s[j].y) > reach) continue;
                float *v = &pd[(size_t)iy * img->w + ix];
                if (isfinite(*v)) *v -= (float)(s[j].flux * pm_psf_pixel(m, s[j].x, s[j].y, ix, iy));
            }
    }
}
