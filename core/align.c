/* Photometria — detección de estrellas, alineado y combinación de imágenes.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "align.h"
#include "phot.h"
#include "profile.h"
#include "stats.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- detección ---------- */

static int cmp_star(const void *a, const void *b)
{
    double fa = ((const PmStar *)a)->flux, fb = ((const PmStar *)b)->flux;
    return (fa < fb) - (fa > fb);
}

int pm_detect_stars(const PmImage *img, int c, double nsigma, PmStar *out, int maxn)
{
    PmStats st;
    if (pm_stats_image(img, c, &st) != 0 || maxn <= 0) return 0;
    double bg = st.bg, sig = st.bg_sigma > 0 ? st.bg_sigma : 1;
    double thr = bg + nsigma * sig;
    const float *p = pm_plane(img, c);
    int w = img->w, h = img->h;
    int cap = 4000, n = 0;
    PmStar *cand = malloc(sizeof(PmStar) * (size_t)cap);
    if (!cand) return 0;

    for (int y = 2; y < h - 2; y++) {
        for (int x = 2; x < w - 2; x++) {
            float v = p[(size_t)y * w + x];
            if (!(v > thr)) continue;
            /* Máximo local (estricto hacia un lado para no repetir mesetas). */
            int ismax = 1, above = 0;
            for (int j = -1; j <= 1 && ismax; j++)
                for (int i = -1; i <= 1; i++) {
                    if (!i && !j) continue;
                    float u = p[(size_t)(y + j) * w + x + i];
                    if (u > v || (u == v && (j < 0 || (j == 0 && i < 0)))) { ismax = 0; break; }
                    if (u > thr) above++;
                }
            if (!ismax || above < 2) continue;    /* píxel caliente aislado */
            double cx = x + 0.5, cy = y + 0.5;
            pm_centroid(img, c, &cx, &cy, 3.0, 6.0, 10.0);
            double f = 0;
            for (int j = -3; j <= 3; j++)
                for (int i = -3; i <= 3; i++) {
                    if (i * i + j * j > 9) continue;
                    int xx = x + i, yy = y + j;
                    if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                    float u = p[(size_t)yy * w + xx];
                    if (!isnan(u)) f += u - bg;
                }
            if (n == cap) {
                /* Muchos candidatos (cúmulos globulares): se agranda la lista.
                 * Recortarla a las más brillantes sobre la marcha favorecía
                 * las filas leídas al final. */
                PmStar *nc = cap < 4000000 ? realloc(cand, sizeof(PmStar) * (size_t)cap * 2) : NULL;
                if (nc) { cand = nc; cap *= 2; }
                else { qsort(cand, (size_t)n, sizeof *cand, cmp_star); n = cap / 2; }
            }
            cand[n].x = cx; cand[n].y = cy; cand[n].flux = f; cand[n].peak = v;
            n++;
        }
    }
    qsort(cand, (size_t)n, sizeof *cand, cmp_star);
    /* Estrellas saturadas: la meseta y las columnas que se derraman dan
     * muchos máximos falsos y centros mal definidos, y como son las más
     * brillantes coparían el emparejado. Si hay una meseta (10 o más píxeles
     * al 97 % del máximo), lo que pasa del 90 % del máximo va al final de la
     * lista, una sola vez por estrella (20 px), y solo si faltan estrellas. */
    double sat = INFINITY;
    {
        size_t nt = 0, N = (size_t)w * h;
        for (size_t q = 0; q < N; q++) if (p[q] >= 0.97 * st.max) nt++;
        if (nt >= 10 && st.max > bg + 50 * sig) sat = 0.9 * st.max;
    }
    int nun = 0;
    for (int i = 0; i < n; i++) if (cand[i].peak < sat) nun++;
    int m = 0;
    for (int pass = 0; pass < 2 && m < maxn; pass++) {
        if (pass == 1 && nun >= 8) break;
        for (int i = 0; i < n && m < maxn; i++) {
            int satd = cand[i].peak >= sat;
            if (satd != pass) continue;
            int dup = 0;
            double r = satd ? 20 : 3;
            for (int k = 0; k < m; k++)
                if (fabs(out[k].x - cand[i].x) < r && fabs(out[k].y - cand[i].y) < r) { dup = 1; break; }
            if (!dup) out[m++] = cand[i];
        }
    }
    free(cand);
    return m;
}

/* ---------- transformaciones ---------- */

void pm_xform_identity(PmXform *t) { t->a = 1; t->b = 0; t->c = 0; t->d = 0; t->e = 1; t->f = 0; }

void pm_xform_translation(PmXform *t, double dx, double dy)
{
    pm_xform_identity(t);
    t->c = dx;
    t->f = dy;
}

void pm_xform_apply(const PmXform *t, double x, double y, double *xr, double *yr)
{
    *xr = t->a * x + t->b * y + t->c;
    *yr = t->d * x + t->e * y + t->f;
}

int pm_xform_invert(const PmXform *t, PmXform *inv)
{
    double det = t->a * t->e - t->b * t->d;
    if (fabs(det) < 1e-12) return -1;
    inv->a = t->e / det;
    inv->b = -t->b / det;
    inv->d = -t->d / det;
    inv->e = t->a / det;
    inv->c = -(inv->a * t->c + inv->b * t->f);
    inv->f = -(inv->d * t->c + inv->e * t->f);
    return 0;
}

void pm_xform_then_translate(PmXform *t, double dx, double dy)
{
    t->c += dx;
    t->f += dy;
}

double pm_xform_rotation_deg(const PmXform *t) { return atan2(t->d, t->a) * 180 / M_PI; }
double pm_xform_scale(const PmXform *t) { return sqrt(fabs(t->a * t->e - t->b * t->d)); }

/* ---------- emparejado por triángulos ---------- */

typedef struct { float u, v; short i[3]; } Tri;

static double dist(const PmStar *a, const PmStar *b) { return hypot(a->x - b->x, a->y - b->y); }

/* Triángulos con lados L1 ≤ L2 ≤ L3; los vértices se ordenan por el lado
 * opuesto (así quedan en el mismo orden en las dos imágenes). */
static int build_tris(const PmStar *s, int n, Tri *out, int cap)
{
    int k = 0;
    for (int a = 0; a < n; a++)
        for (int b = a + 1; b < n; b++)
            for (int c = b + 1; c < n && k < cap; c++) {
                int vtx[3] = { a, b, c };
                double side[3] = { dist(&s[b], &s[c]), dist(&s[a], &s[c]), dist(&s[a], &s[b]) };
                /* side[i] es el lado opuesto al vértice i. */
                int o[3] = { 0, 1, 2 };
                for (int i = 0; i < 2; i++)
                    for (int j = i + 1; j < 3; j++)
                        if (side[o[j]] < side[o[i]]) { int t = o[i]; o[i] = o[j]; o[j] = t; }
                double L1 = side[o[0]], L2 = side[o[1]], L3 = side[o[2]];
                if (L3 < 8 || L1 / L3 < 0.08) continue;      /* chicos o casi alineados */
                if (L2 - L1 < 0.02 * L3 || L3 - L2 < 0.02 * L3) continue;   /* ambiguos */
                out[k].u = (float)(L2 / L3);
                out[k].v = (float)(L1 / L3);
                for (int i = 0; i < 3; i++) out[k].i[i] = (short)vtx[o[i]];
                k++;
            }
    return k;
}

static int solve4(double A[4][4], double *b)
{
    for (int i = 0; i < 4; i++) {
        int piv = i;
        for (int k = i + 1; k < 4; k++) if (fabs(A[k][i]) > fabs(A[piv][i])) piv = k;
        if (fabs(A[piv][i]) < 1e-300) return -1;
        if (piv != i) {
            for (int k = 0; k < 4; k++) { double t = A[i][k]; A[i][k] = A[piv][k]; A[piv][k] = t; }
            double t = b[i]; b[i] = b[piv]; b[piv] = t;
        }
        for (int k = i + 1; k < 4; k++) {
            double f = A[k][i] / A[i][i];
            for (int j = i; j < 4; j++) A[k][j] -= f * A[i][j];
            b[k] -= f * b[i];
        }
    }
    for (int i = 3; i >= 0; i--) {
        for (int j = i + 1; j < 4; j++) b[i] -= A[i][j] * b[j];
        b[i] /= A[i][i];
    }
    return 0;
}

/* Semejanza x' = p·x − q·y + tx, y' = q·x + p·y + ty. */
static int fit_similarity(const PmStar *ref, const PmStar *img, const int *pr, const int *pi,
                          const int *use, int n, PmXform *t)
{
    double A[4][4] = { { 0 } }, b[4] = { 0 };
    int m = 0;
    for (int k = 0; k < n; k++) {
        if (!use[k]) continue;
        double x = img[pi[k]].x, y = img[pi[k]].y, X = ref[pr[k]].x, Y = ref[pr[k]].y;
        double r1[4] = { x, -y, 1, 0 }, r2[4] = { y, x, 0, 1 };
        for (int i = 0; i < 4; i++) {
            for (int j = 0; j < 4; j++) A[i][j] += r1[i] * r1[j] + r2[i] * r2[j];
            b[i] += r1[i] * X + r2[i] * Y;
        }
        m++;
    }
    if (m < 2 || solve4(A, b)) return -1;
    t->a = b[0]; t->b = -b[1]; t->c = b[2];
    t->d = b[1]; t->e = b[0]; t->f = b[3];
    return 0;
}

int pm_match_stars(const PmStar *ref, int nr, const PmStar *img, int ni,
                   PmXform *t, int *nmatch, double *rms)
{
    *nmatch = 0;
    *rms = NAN;
    int nr0 = nr, ni0 = ni;
    if (nr > 30) nr = 30;
    if (ni > 30) ni = 30;
    if (nr < 3 || ni < 3) return -1;
    int cap = 4060;    /* C(30,3) */
    Tri *tr = malloc(sizeof(Tri) * (size_t)cap), *ti = malloc(sizeof(Tri) * (size_t)cap);
    int *votes = calloc((size_t)ni * (size_t)nr, sizeof(int));
    if (!tr || !ti || !votes) { free(tr); free(ti); free(votes); return -1; }
    int ntr = build_tris(ref, nr, tr, cap), nti = build_tris(img, ni, ti, cap);

    const float eps = 0.004f;
    for (int a = 0; a < nti; a++)
        for (int b = 0; b < ntr; b++) {
            if (fabsf(ti[a].u - tr[b].u) > eps || fabsf(ti[a].v - tr[b].v) > eps) continue;
            for (int k = 0; k < 3; k++) votes[ti[a].i[k] * nr + tr[b].i[k]]++;
        }
    free(tr);
    free(ti);

    /* Para cada estrella de la imagen, la de referencia más votada. */
    int pr[30], pi[30], pv[30], np = 0, top = 0;
    for (int i = 0; i < ni; i++) {
        int best = -1, bv = 0, second = 0;
        for (int j = 0; j < nr; j++) {
            int v = votes[i * nr + j];
            if (v > bv) { second = bv; bv = v; best = j; }
            else if (v > second) second = v;
        }
        if (best >= 0 && bv >= 2 && bv > second) { pr[np] = best; pi[np] = i; pv[np] = bv; np++; if (bv > top) top = bv; }
    }
    free(votes);
    if (np < 2) return -1;

    int use[30];
    for (int k = 0; k < np; k++) use[k] = pv[k] * 4 >= top;     /* los votos fuertes primero */
    PmXform x;
    for (int it = 0; it < 6; it++) {
        if (fit_similarity(ref, img, pr, pi, use, np, &x)) return -1;
        double res[30], sorted[30];
        int m = 0;
        for (int k = 0; k < np; k++) {
            double X, Y;
            pm_xform_apply(&x, img[pi[k]].x, img[pi[k]].y, &X, &Y);
            res[k] = hypot(X - ref[pr[k]].x, Y - ref[pr[k]].y);
            if (use[k]) sorted[m++] = res[k];
        }
        /* Umbral: 3 veces la mediana de los residuos, al menos 1.5 px. */
        for (int i = 1; i < m; i++) for (int j = i; j > 0 && sorted[j] < sorted[j - 1]; j--) { double tt = sorted[j]; sorted[j] = sorted[j - 1]; sorted[j - 1] = tt; }
        double thr = m ? fmax(1.5, 3 * sorted[m / 2]) : 1.5;
        int changed = 0;
        for (int k = 0; k < np; k++) {
            int u = res[k] < thr;
            if (u != use[k]) { use[k] = u; changed = 1; }
        }
        if (!changed) break;
    }
    if (fit_similarity(ref, img, pr, pi, use, np, &x)) return -1;
    double s2 = 0;
    int m = 0;
    for (int k = 0; k < np; k++) {
        if (!use[k]) continue;
        double X, Y;
        pm_xform_apply(&x, img[pi[k]].x, img[pi[k]].y, &X, &Y);
        s2 += (X - ref[pr[k]].x) * (X - ref[pr[k]].x) + (Y - ref[pr[k]].y) * (Y - ref[pr[k]].y);
        m++;
    }
    double sc = pm_xform_scale(&x);
    if (m < 3 || sc < 0.9 || sc > 1.1) return -1;    /* misma cámara: escala ≈ 1 */
    /* Verificación y ajuste fino con todas las detecciones: con la
     * transformación de los triángulos, cada estrella de la imagen busca la
     * de referencia más cercana (a menos de 2 px, después 3 rms). Una
     * solución falsa (nebulosas, campos con pocas estrellas buenas) empareja
     * casi nada al azar; la buena, muchas, y el ajuste mejora. */
    int *qr = malloc(sizeof(int) * (size_t)ni0), *qi = malloc(sizeof(int) * (size_t)ni0), *qu = malloc(sizeof(int) * (size_t)ni0);
    char *taken = calloc((size_t)nr0, 1);
    if (!qr || !qi || !qu || !taken) { free(qr); free(qi); free(qu); free(taken); return -1; }
    double tol = 2.0, frms = sqrt(s2 / m);
    int nq = 0;
    for (int it = 0; it < 3; it++) {
        memset(taken, 0, (size_t)nr0);
        nq = 0;
        for (int i = 0; i < ni0; i++) {
            double X, Y, bd = tol;
            int bj = -1;
            pm_xform_apply(&x, img[i].x, img[i].y, &X, &Y);
            for (int j = 0; j < nr0; j++) {
                if (taken[j]) continue;
                double d = hypot(X - ref[j].x, Y - ref[j].y);
                if (d < bd) { bd = d; bj = j; }
            }
            if (bj >= 0) { taken[bj] = 1; qr[nq] = bj; qi[nq] = i; qu[nq] = 1; nq++; }
        }
        if (nq < 3) break;
        PmXform y2;
        if (fit_similarity(ref, img, qr, qi, qu, nq, &y2)) break;
        x = y2;
        double ss = 0;
        for (int k = 0; k < nq; k++) {
            double X, Y;
            pm_xform_apply(&x, img[qi[k]].x, img[qi[k]].y, &X, &Y);
            ss += (X - ref[qr[k]].x) * (X - ref[qr[k]].x) + (Y - ref[qr[k]].y) * (Y - ref[qr[k]].y);
        }
        frms = sqrt(ss / nq);
        tol = fmin(2.0, fmax(0.7, 3 * frms));
    }
    free(qr); free(qi); free(qu); free(taken);
    int need = (int)fmin(15, 0.1 * fmin(nr0, ni0));
    if (need < 3) need = 3;
    sc = pm_xform_scale(&x);
    if (nq < need || !(frms < 1.5) || sc < 0.9 || sc > 1.1) return -1;
    *t = x;
    *nmatch = nq;
    *rms = frms;
    return 0;
}

/* ---------- centro de brillo ---------- */

int pm_bright_centroid(const PmImage *img, int c, double *x, double *y)
{
    PmStats st;
    if (pm_stats_image(img, c, &st) != 0) return -1;
    double thr = st.bg + 0.15 * (st.max - st.bg);
    const float *p = pm_plane(img, c);
    double sw = 0, sx = 0, sy = 0;
    for (int j = 0; j < img->h; j++)
        for (int i = 0; i < img->w; i++) {
            float v = p[(size_t)j * img->w + i];
            if (!(v > thr)) continue;
            double w = v - thr;
            sw += w; sx += w * (i + 0.5); sy += w * (j + 0.5);
        }
    if (sw <= 0) return -1;
    *x = sx / sw;
    *y = sy / sw;
    return 0;
}

/* ---------- remuestreo ---------- */

static double cubic_w(double t)
{
    /* Keys, a = −0.5 (Catmull-Rom). */
    t = fabs(t);
    if (t < 1) return 1.5 * t * t * t - 2.5 * t * t + 1;
    if (t < 2) return -0.5 * t * t * t + 2.5 * t * t - 4 * t + 2;
    return 0;
}

static double sample_bicubic(const PmImage *img, int c, double x, double y)
{
    double fx = x - 0.5, fy = y - 0.5;
    int x0 = (int)floor(fx), y0 = (int)floor(fy);
    if (x0 < 0 || y0 < 0 || x0 >= img->w - 1 || y0 >= img->h - 1) return pm_sample_bilinear(img, c, x, y);
    double tx = fx - x0, ty = fy - y0, s = 0, sw = 0;
    const float *p = pm_plane(img, c);
    for (int j = -1; j <= 2; j++) {
        int yy = y0 + j;
        if (yy < 0 || yy >= img->h) continue;
        double wy = cubic_w(j - ty);
        for (int i = -1; i <= 2; i++) {
            int xx = x0 + i;
            if (xx < 0 || xx >= img->w) continue;
            float v = p[(size_t)yy * img->w + xx];
            if (isnan(v)) continue;
            double wgt = wy * cubic_w(i - tx);
            s += wgt * v;
            sw += wgt;
        }
    }
    return fabs(sw) > 1e-6 ? s / sw : NAN;
}

PmImage *pm_resample(const PmImage *src, const PmXform *t, int w, int h, int bicubic)
{
    PmXform inv;
    if (pm_xform_invert(t, &inv)) return NULL;
    PmImage *dst = pm_image_new(w, h, src->nchan);
    if (!dst) return NULL;
    pm_header_free(dst->hdr);
    dst->hdr = pm_header_copy(src->hdr);
    dst->src_bitpix = -32;
    /* Traslación entera: copia exacta, sin interpolar. */
    int integer = fabs(t->a - 1) < 1e-12 && fabs(t->e - 1) < 1e-12 && fabs(t->b) < 1e-12 && fabs(t->d) < 1e-12 &&
                  fabs(t->c - round(t->c)) < 1e-9 && fabs(t->f - round(t->f)) < 1e-9;
    for (int c = 0; c < src->nchan; c++) {
        float *o = pm_plane(dst, c);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                double sx, sy;
                pm_xform_apply(&inv, x + 0.5, y + 0.5, &sx, &sy);
                double v;
                if (integer) v = pm_image_get(src, c, (int)floor(sx), (int)floor(sy));
                else v = bicubic ? sample_bicubic(src, c, sx, sy) : pm_sample_bilinear(src, c, sx, sy);
                o[(size_t)y * w + x] = (float)v;
            }
    }
    return dst;
}

/* ---------- combinación ---------- */

const char *pm_combine_name(PmCombine m)
{
    static const char *const n[] = { N_("Media"), N_("Mediana"), N_("Suma"), N_("Sigma-clip (media con rechazo)") };
    return (m >= 0 && m < PM_COMB_COUNT) ? n[m] : "?";
}

PmImage *pm_combine(PmImage *const *imgs, int n, PmCombine m, double kappa, char *msg, size_t len)
{
    if (msg && len) msg[0] = '\0';
    if (n < 1) { snprintf(msg, len, _("no hay imágenes")); return NULL; }
    int w = imgs[0]->w, h = imgs[0]->h, nc = imgs[0]->nchan;
    for (int i = 1; i < n; i++)
        if (imgs[i]->w != w || imgs[i]->h != h || imgs[i]->nchan != nc) {
            snprintf(msg, len, _("las imágenes tienen que tener el mismo tamaño y canales (%s es distinta)"),
                     pm_image_name(imgs[i]));
            return NULL;
        }
    PmImage *out = pm_image_new(w, h, nc);
    float *buf = malloc(sizeof(float) * (size_t)n);
    if (!out || !buf) { pm_image_free(out); free(buf); snprintf(msg, len, _("sin memoria")); return NULL; }
    pm_header_free(out->hdr);
    out->hdr = pm_header_copy(imgs[0]->hdr);
    out->src_bitpix = -32;
    if (kappa <= 0) kappa = 3;
    size_t np = (size_t)w * h * nc;
    for (size_t p = 0; p < np; p++) {
        int k = 0;
        for (int i = 0; i < n; i++) { float v = imgs[i]->data[p]; if (!isnan(v)) buf[k++] = v; }
        double r = NAN;
        if (k > 0) {
            if (m == PM_COMB_MEDIAN) r = pm_median_inplace(buf, (size_t)k);
            else if (m == PM_COMB_SIGMA && k >= 3) {
                int kk = k;
                for (int it = 0; it < 5; it++) {
                    double med = pm_median_inplace(buf, (size_t)kk), s = 0, s2 = 0;
                    for (int i = 0; i < kk; i++) { s += buf[i]; s2 += (double)buf[i] * buf[i]; }
                    double mean = s / kk, sd = sqrt(fmax(0, s2 / kk - mean * mean));
                    if (sd == 0) break;
                    int q = 0;
                    for (int i = 0; i < kk; i++) if (fabs(buf[i] - med) <= kappa * sd) buf[q++] = buf[i];
                    if (q == kk || q < 2) break;
                    kk = q;
                }
                double s = 0;
                for (int i = 0; i < kk; i++) s += buf[i];
                r = s / kk;
            } else {
                double s = 0;
                for (int i = 0; i < k; i++) s += buf[i];
                /* La suma escala por las que faltan, para que un borde con
                 * menos imágenes no quede más oscuro. */
                r = m == PM_COMB_SUM ? s * n / k : s / k;
            }
        }
        out->data[p] = (float)r;
    }
    free(buf);

    double exp0;
    if (m == PM_COMB_SUM && (pm_header_get_double(out->hdr, "EXPTIME", &exp0) || pm_header_get_double(out->hdr, "EXPOSURE", &exp0))) {
        double tot = 0, e;
        for (int i = 0; i < n; i++)
            if (pm_header_get_double(imgs[i]->hdr, "EXPTIME", &e) || pm_header_get_double(imgs[i]->hdr, "EXPOSURE", &e)) tot += e;
        pm_header_set_double(out->hdr, "EXPTIME", tot, "exposicion total de la suma (s)");
    }
    pm_header_set_int(out->hdr, "NCOMBINE", n, "imagenes combinadas");
    char hist[160];
    snprintf(hist, sizeof hist, "Photometria: combinadas %d imagenes, %s", n, pm_combine_name(m));
    pm_header_add_history(out->hdr, hist);
    for (int i = 0; i < n && i < 50; i++) {
        snprintf(hist, sizeof hist, "  %s", pm_image_name(imgs[i]));
        pm_header_add_history(out->hdr, hist);
    }
    out->modified = 1;
    return out;
}
