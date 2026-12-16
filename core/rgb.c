/* Photometria — color (ver rgb.h).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "rgb.h"
#include "deconv.h"
#include "stats.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static PmImage *plane_copy(const PmImage *img, int c)
{
    PmImage *o = pm_image_new(img->w, img->h, 1);
    if (!o) return NULL;
    memcpy(o->data, pm_plane(img, c < img->nchan ? c : 0), sizeof(float) * (size_t)img->w * img->h);
    pm_header_free(o->hdr);
    o->hdr = pm_header_copy(img->hdr);
    return o;
}

/* ---------- corrimiento por correlación de fase ---------- */

/* Correlación de fase (Kuglin y Hines 1975) en un recuadro de N×N (potencia
 * de 2, hasta 512) centrado en el brillo de la referencia, con ventana de
 * Hann; el pico se refina con una parábola en cada eje. */
static int phase_shift(const PmImage *ref, int rc, const PmImage *img, int c, double *dx, double *dy, double *peak)
{
    if (ref->w != img->w || ref->h != img->h) return -1;
    int w = ref->w, h = ref->h, N = 32;
    while (N * 2 <= w && N * 2 <= h && N < 512) N *= 2;
    if (N > w || N > h) return -1;
    double cx = w / 2.0, cy = h / 2.0;
    double bx, by;
    if (pm_bright_centroid(ref, rc < ref->nchan ? rc : 0, &bx, &by) == 0) { cx = bx; cy = by; }
    int x0 = (int)(cx - N / 2), y0 = (int)(cy - N / 2);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x0 + N > w) x0 = w - N;
    if (y0 + N > h) y0 = h - N;
    float *A = calloc(2 * (size_t)N * N, sizeof(float)), *B = calloc(2 * (size_t)N * N, sizeof(float));
    if (!A || !B) { free(A); free(B); return -1; }
    const float *pa = pm_plane(ref, rc < ref->nchan ? rc : 0), *pb = pm_plane(img, c < img->nchan ? c : 0);
    double ma = 0, mb = 0;
    size_t n = 0;
    for (int j = 0; j < N; j++)
        for (int i = 0; i < N; i++) {
            float a = pa[(size_t)(y0 + j) * w + x0 + i], b = pb[(size_t)(y0 + j) * w + x0 + i];
            if (!isnan(a) && !isnan(b)) { ma += a; mb += b; n++; }
        }
    if (!n) { free(A); free(B); return -1; }
    ma /= n; mb /= n;
    for (int j = 0; j < N; j++) {
        double wy = 0.5 - 0.5 * cos(2 * M_PI * (j + 0.5) / N);
        for (int i = 0; i < N; i++) {
            double wx = 0.5 - 0.5 * cos(2 * M_PI * (i + 0.5) / N);
            float a = pa[(size_t)(y0 + j) * w + x0 + i], b = pb[(size_t)(y0 + j) * w + x0 + i];
            size_t q = 2 * ((size_t)j * N + i);
            A[q] = isnan(a) ? 0 : (float)((a - ma) * wx * wy);
            B[q] = isnan(b) ? 0 : (float)((b - mb) * wx * wy);
        }
    }
    pm_fft2d(A, N, N, 0);
    pm_fft2d(B, N, N, 0);
    for (size_t q = 0; q < (size_t)N * N; q++) {
        /* B · conj(A) / |…|: el pico queda en el corrimiento de img respecto de ref */
        double ar = A[2 * q], ai = A[2 * q + 1], br = B[2 * q], bi = B[2 * q + 1];
        double re = br * ar + bi * ai, im = bi * ar - br * ai, m = hypot(re, im);
        A[2 * q] = m > 1e-20 ? (float)(re / m) : 0;
        A[2 * q + 1] = m > 1e-20 ? (float)(im / m) : 0;
    }
    pm_fft2d(A, N, N, 1);
    int bi_ = 0;
    float best = -1e30f;
    for (size_t q = 0; q < (size_t)N * N; q++) if (A[2 * q] > best) { best = A[2 * q]; bi_ = (int)q; }
    int px = bi_ % N, py = bi_ / N;
#define AT(x, y) A[2 * ((size_t)(((y) + N) % N) * N + (size_t)(((x) + N) % N))]
    double l = AT(px - 1, py), r = AT(px + 1, py), d = AT(px, py - 1), u = AT(px, py + 1), c0 = AT(px, py);
#undef AT
    double sx = (l - 2 * c0 + r) != 0 ? 0.5 * (l - r) / (l - 2 * c0 + r) : 0;
    double sy = (d - 2 * c0 + u) != 0 ? 0.5 * (d - u) / (d - 2 * c0 + u) : 0;
    if (fabs(sx) > 0.5) sx = 0;
    if (fabs(sy) > 0.5) sy = 0;
    double fx = px + sx, fy = py + sy;
    if (fx > N / 2.0) fx -= N;
    if (fy > N / 2.0) fy -= N;
    *dx = fx;
    *dy = fy;
    *peak = best;
    free(A);
    free(B);
    return 0;
}

int pm_rgb_estimate(const PmImage *ref, int rc, const PmImage *img, int c, PmShiftMethod m,
                    PmXform *t, double *q, char *msg, size_t len)
{
    if (msg && len) msg[0] = '\0';
    pm_xform_identity(t);
    *q = 0;
    if (m == PM_SHIFT_PHASE) {
        double dx, dy, pk;
        if (phase_shift(ref, rc, img, c, &dx, &dy, &pk)) {
            snprintf(msg, len, "%s", _("La correlación necesita imágenes del mismo tamaño, de al menos 32×32."));
            return -1;
        }
        *q = pk;
        /* el pico con una parábola está sesgado hacia el píxel entero: se
         * corre la imagen con lo estimado y se mide lo que falta (dos vueltas) */
        PmImage *p = plane_copy(img, c);
        for (int it = 0; p && it < 3; it++) {
            PmXform tt;
            pm_xform_translation(&tt, -dx, -dy);
            PmImage *r = pm_resample(p, &tt, p->w, p->h, 1);
            double ex, ey, pk2;
            int bad = !r || phase_shift(ref, rc, r, 0, &ex, &ey, &pk2);
            pm_image_free(r);
            if (bad) break;
            dx += ex;
            dy += ey;
            *q = pk2;
            if (fabs(ex) < 0.005 && fabs(ey) < 0.005) break;
        }
        pm_image_free(p);
        pm_xform_translation(t, -dx, -dy);
        return 0;
    }
    if (m == PM_SHIFT_CENTROID) {
        double ax, ay, bx, by;
        if (pm_bright_centroid(ref, rc < ref->nchan ? rc : 0, &ax, &ay) || pm_bright_centroid(img, c < img->nchan ? c : 0, &bx, &by)) {
            snprintf(msg, len, "%s", _("No se encontró un objeto brillante."));
            return -1;
        }
        pm_xform_translation(t, ax - bx, ay - by);
        *q = 1;
        return 0;
    }
    PmImage *a = plane_copy(ref, rc), *b = plane_copy(img, c);
    PmStar *sa = malloc(sizeof(PmStar) * 200), *sb = malloc(sizeof(PmStar) * 200);
    int r = -1;
    if (a && b && sa && sb) {
        int na = pm_detect_stars(a, 0, 5, sa, 200), nb = pm_detect_stars(b, 0, 5, sb, 200), nm = 0;
        double rms;
        if (na >= 3 && nb >= 3 && pm_match_stars(sa, na, sb, nb, t, &nm, &rms) == 0) { *q = nm; r = 0; }
        else snprintf(msg, len, _("No se pudieron emparejar las estrellas (%d y %d detectadas)."), na, nb);
    }
    pm_image_free(a); pm_image_free(b); free(sa); free(sb);
    return r;
}

/* ---------- combinación ---------- */

static int is_identity(const PmXform *t)
{
    return fabs(t->a - 1) < 1e-12 && fabs(t->b) < 1e-12 && fabs(t->c) < 1e-9 &&
           fabs(t->d) < 1e-12 && fabs(t->e - 1) < 1e-12 && fabs(t->f) < 1e-9;
}

/* Canal llevado al marco común, con el fondo restado y el peso aplicado. */
static PmImage *prepare(const PmRgbIn *in, int w, int h, int sub_bg)
{
    PmImage *p = plane_copy(in->img, in->chan);
    if (!p) return NULL;
    if (!is_identity(&in->t) || p->w != w || p->h != h) {
        PmImage *r = pm_resample(p, &in->t, w, h, 1);
        pm_image_free(p);
        p = r;
        if (!p) return NULL;
    }
    double bg = 0;
    if (sub_bg) {
        PmStats st;
        if (pm_stats_image(p, 0, &st) == 0) bg = st.bg;
    }
    size_t n = (size_t)w * h;
    for (size_t i = 0; i < n; i++) if (!isnan(p->data[i])) p->data[i] = (float)((p->data[i] - bg) * in->weight);
    return p;
}

PmImage *pm_rgb_combine(const PmRgbIn in[4], int w, int h, int sub_bg, char *msg, size_t len)
{
    if (msg && len) msg[0] = '\0';
    if (!in[1].img && !in[2].img && !in[3].img) { snprintf(msg, len, "%s", _("Falta al menos un canal de color.")); return NULL; }
    PmImage *out = pm_image_new(w, h, 3);
    if (!out) { snprintf(msg, len, "%s", _("Sin memoria.")); return NULL; }
    size_t n = (size_t)w * h;
    const PmImage *first = NULL;
    for (int k = 1; k <= 3; k++) {
        float *d = pm_plane(out, k - 1);
        if (!in[k].img) { memset(d, 0, sizeof(float) * n); continue; }
        if (!first) first = in[k].img;
        PmImage *p = prepare(&in[k], w, h, sub_bg);
        if (!p) { pm_image_free(out); snprintf(msg, len, "%s", _("Sin memoria.")); return NULL; }
        memcpy(d, p->data, sizeof(float) * n);
        pm_image_free(p);
    }
    pm_header_free(out->hdr);
    out->hdr = pm_header_copy(first->hdr);
    if (in[0].img) {
        /* LRGB: la luminancia del RGB se cambia por L, escalada por mínimos
         * cuadrados para que tengan el mismo brillo */
        PmImage *L = prepare(&in[0], w, h, sub_bg);
        if (!L) { pm_image_free(out); snprintf(msg, len, "%s", _("Sin memoria.")); return NULL; }
        float *R = pm_plane(out, 0), *G = pm_plane(out, 1), *B = pm_plane(out, 2);
        double sll = 0, sly = 0;
        for (size_t i = 0; i < n; i++) {
            double l = L->data[i], y = 0.2126 * R[i] + 0.7152 * G[i] + 0.0722 * B[i];
            if (isnan(l) || isnan(y)) continue;
            sll += l * l; sly += l * y;
        }
        double s = sll > 0 ? sly / sll : 1;
        PmStats st;
        pm_stats_image(L, 0, &st);
        double floor_ = fabs(s) * 3 * (st.bg_sigma > 0 ? st.bg_sigma : 0);   /* bajo esto el color es ruido */
        for (size_t i = 0; i < n; i++) {
            double l = L->data[i] * s, y = 0.2126 * R[i] + 0.7152 * G[i] + 0.0722 * B[i];
            if (isnan(l)) { R[i] = G[i] = B[i] = NAN; continue; }
            if (y > floor_ && y > 0) { double k = l / y; R[i] *= (float)k; G[i] *= (float)k; B[i] *= (float)k; }
            else R[i] = G[i] = B[i] = (float)l;   /* fondo: gris con el brillo de L */
        }
        pm_image_free(L);
    }
    out->modified = 1;
    return out;
}

/* ---------- balance con las estrellas ---------- */

static int cmp_d(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

int pm_rgb_star_balance(const PmImage *rgb, double wt[3])
{
    wt[0] = wt[1] = wt[2] = 1;
    if (rgb->nchan != 3) return 0;
    PmImage *g = plane_copy(rgb, 1);
    PmStar *st = malloc(sizeof(PmStar) * 300);
    double *qr = malloc(sizeof(double) * 300), *qb = malloc(sizeof(double) * 300);
    int used = 0;
    if (g && st && qr && qb) {
        int ns = pm_detect_stars(g, 0, 10, st, 300);
        PmStats sg;
        pm_stats_image(g, 0, &sg);
        for (int s = 0; s < ns; s++) {
            int cx = (int)st[s].x, cy = (int)st[s].y;
            if (cx < 10 || cy < 10 || cx >= rgb->w - 10 || cy >= rgb->h - 10) continue;
            if (st[s].peak > sg.bg + 0.85 * (sg.max - sg.bg)) continue;   /* saturadas no */
            double f[3];
            int ok = 1;
            for (int c = 0; c < 3 && ok; c++) {
                const float *p = pm_plane(rgb, c);
                double sum = 0, sky = 0;
                int na = 0, nk = 0;
                for (int y = cy - 9; y <= cy + 9; y++)
                    for (int x = cx - 9; x <= cx + 9; x++) {
                        double r = hypot(x + 0.5 - st[s].x, y + 0.5 - st[s].y);
                        float v = p[(size_t)y * rgb->w + x];
                        if (isnan(v)) { ok = r > 6; continue; }
                        if (r <= 4) { sum += v; na++; }
                        else if (r >= 6 && r <= 9) { sky += v; nk++; }
                    }
                if (!na || !nk) { ok = 0; break; }
                f[c] = sum - na * sky / nk;
                if (!(f[c] > 0)) ok = 0;
            }
            if (!ok) continue;
            qr[used] = f[1] / f[0];
            qb[used] = f[1] / f[2];
            used++;
        }
        if (used >= 3) {
            qsort(qr, (size_t)used, sizeof(double), cmp_d);
            qsort(qb, (size_t)used, sizeof(double), cmp_d);
            wt[0] = qr[used / 2];
            wt[2] = qb[used / 2];
        } else used = 0;
    }
    pm_image_free(g);
    free(st); free(qr); free(qb);
    return used;
}

int pm_rgb_split(const PmImage *rgb, PmImage *out[3])
{
    out[0] = out[1] = out[2] = NULL;
    if (rgb->nchan != 3) return -1;
    for (int c = 0; c < 3; c++)
        if (!(out[c] = plane_copy(rgb, c))) {
            for (int k = 0; k < c; k++) { pm_image_free(out[k]); out[k] = NULL; }
            return -1;
        }
    return 0;
}
