/* Photometria — calibración de imágenes CCD: overscan, bias, dark y flat.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "calib.h"
#include "fits.h"
#include "stats.h"
#include "gettext.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sas_compat.h"

static void add_msg(char *msg, size_t len, const char *fmt, ...)
{
    if (!msg || !len) return;
    size_t n = strlen(msg);
    if (n && n + 2 < len) { msg[n++] = '\n'; msg[n] = '\0'; }
    if (n >= len) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg + n, len - n, fmt, ap);
    va_end(ap);
}

/* ---------- secciones ---------- */

int pm_section_parse(const char *s, PmSection *sec)
{
    int a, b, c, d;
    if (!s) return -1;
    while (*s == ' ' || *s == '\'') s++;
    if (sscanf(s, "[%d:%d,%d:%d]", &a, &b, &c, &d) != 4) return -1;
    if (a > b) { int t = a; a = b; b = t; }
    if (c > d) { int t = c; c = d; d = t; }
    if (a < 1 || c < 1) return -1;
    sec->x0 = a - 1; sec->x1 = b;
    sec->y0 = c - 1; sec->y1 = d;
    return 0;
}

void pm_section_format(const PmSection *s, char *out, size_t len)
{
    snprintf(out, len, "[%d:%d,%d:%d]", s->x0 + 1, s->x1, s->y0 + 1, s->y1);
}

static int section_inside(const PmSection *s, int w, int h)
{
    return s->x0 >= 0 && s->y0 >= 0 && s->x1 <= w && s->y1 <= h && s->x1 > s->x0 && s->y1 > s->y0;
}

void pm_calib_defaults(PmCalibParams *p)
{
    memset(p, 0, sizeof *p);
    p->os_mode = PM_OS_OFF;
    p->os_degree = 1;
    p->os_from_header = 1;
    p->trim = 1;
    p->trim_from_header = 1;
    p->comb = PM_COMB_MEDIAN;
    p->kappa = 3;
    p->scale_dark = 1;
    p->flat_norm_mean = 0;
    p->flat_min = 0.1;
    p->mem_budget = (size_t)256 << 20;
}

void pm_masters_free(PmMasters *m)
{
    pm_image_free(m->bias);
    pm_image_free(m->dark);
    pm_image_free(m->flat);
    memset(m, 0, sizeof *m);
}

/* ---------- cuadros (archivo o memoria) ---------- */

typedef struct {
    const PmImage *img;
    PmFitsReader   R;
    int            is_file;
    const char    *name;
    int            w, h, nchan;
    const PmHeader *hdr;
    double        *ov[PM_MAX_CHAN];   /* vector de overscan por canal */
    int            ov_vertical;       /* 1: un valor por fila; 0: por columna */
    PmSection      trim;
    int            tw, th;
    double         exptime;
    char           filter[32];
    float         *row;               /* una fila cruda */
} Frame;

static const char *base_name(const char *p)
{
    const char *s = sas_last_sep(p);
    return s ? s + 1 : p;
}

static int frame_open(Frame *f, const PmCalSrc *s, char *msg, size_t len)
{
    memset(f, 0, sizeof *f);
    if (s->img) {
        f->img = s->img;
        f->w = s->img->w; f->h = s->img->h; f->nchan = s->img->nchan;
        f->hdr = s->img->hdr;
        f->name = pm_image_name(s->img);
    } else {
        char m[256];
        if (pm_fits_reader_open(&f->R, s->path, m, sizeof m) != PM_OK) {
            add_msg(msg, len, "%s: %s", base_name(s->path), m);
            return -1;
        }
        f->is_file = 1;
        f->w = f->R.w; f->h = f->R.h; f->nchan = f->R.nchan;
        f->hdr = f->R.hdr;
        f->name = base_name(s->path);
    }
    double e = 0;
    if (!pm_header_get_double(f->hdr, "EXPTIME", &e)) pm_header_get_double(f->hdr, "EXPOSURE", &e);
    f->exptime = e;
    pm_header_get_str(f->hdr, "FILTER", f->filter, sizeof f->filter);
    f->trim.x0 = 0; f->trim.x1 = f->w; f->trim.y0 = 0; f->trim.y1 = f->h;
    f->tw = f->w; f->th = f->h;
    f->row = malloc(sizeof(float) * (size_t)f->w);
    return f->row ? 0 : -1;
}

static void frame_close(Frame *f)
{
    if (f->is_file) pm_fits_reader_close(&f->R);
    for (int c = 0; c < PM_MAX_CHAN; c++) free(f->ov[c]);
    free(f->row);
    memset(f, 0, sizeof *f);
}

static int frame_raw_rows(Frame *f, int c, int y0, int ny, float *out)
{
    if (f->is_file) return pm_fits_reader_rows(&f->R, c, y0, ny, out);
    memcpy(out, pm_plane(f->img, c) + (size_t)y0 * f->w, sizeof(float) * (size_t)ny * f->w);
    return 0;
}

/* Mediana de un arreglo de double (lo reordena). */
static double median_d(double *v, int n)
{
    float *t = malloc(sizeof(float) * (size_t)(n > 0 ? n : 1));
    if (!t || n <= 0) { free(t); return NAN; }
    int k = 0;
    for (int i = 0; i < n; i++) if (isfinite(v[i])) t[k++] = (float)v[i];
    double m = pm_median_inplace(t, (size_t)k);
    free(t);
    return m;
}

/* Ajuste polinómico por mínimos cuadrados de grado deg (en t ∈ [−1, 1]),
 * con una iteración de rechazo a 3σ. */
static void poly_fit_eval(const double *v, int n, int deg, double *out)
{
    double A[8][8], b[8], c[8];
    int m = deg + 1, *use = malloc(sizeof(int) * (size_t)n);
    if (!use) return;
    for (int i = 0; i < n; i++) use[i] = isfinite(v[i]);
    for (int iter = 0; iter < 2; iter++) {
        memset(A, 0, sizeof A);
        memset(b, 0, sizeof b);
        for (int i = 0; i < n; i++) {
            if (!use[i]) continue;
            double t = n > 1 ? 2.0 * i / (n - 1) - 1 : 0, pw[8];
            pw[0] = 1;
            for (int k = 1; k < m; k++) pw[k] = pw[k - 1] * t;
            for (int r = 0; r < m; r++) {
                b[r] += pw[r] * v[i];
                for (int s = 0; s < m; s++) A[r][s] += pw[r] * pw[s];
            }
        }
        /* Gauss con pivoteo. */
        for (int i = 0; i < m; i++) {
            int piv = i;
            for (int k = i + 1; k < m; k++) if (fabs(A[k][i]) > fabs(A[piv][i])) piv = k;
            if (fabs(A[piv][i]) < 1e-300) { m = i > 0 ? i : 1; break; }
            if (piv != i) { for (int k = 0; k < 8; k++) { double t = A[i][k]; A[i][k] = A[piv][k]; A[piv][k] = t; } double t = b[i]; b[i] = b[piv]; b[piv] = t; }
            for (int k = i + 1; k < m; k++) {
                double f = A[k][i] / A[i][i];
                for (int j = i; j < m; j++) A[k][j] -= f * A[i][j];
                b[k] -= f * b[i];
            }
        }
        for (int i = m - 1; i >= 0; i--) {
            c[i] = b[i];
            for (int j = i + 1; j < m; j++) c[i] -= A[i][j] * c[j];
            c[i] = A[i][i] != 0 ? c[i] / A[i][i] : 0;
        }
        double s2 = 0;
        int cnt = 0;
        for (int i = 0; i < n; i++) {
            double t = n > 1 ? 2.0 * i / (n - 1) - 1 : 0, y = 0, pw = 1;
            for (int k = 0; k < m; k++) { y += c[k] * pw; pw *= t; }
            out[i] = y;
            if (use[i]) { s2 += (v[i] - y) * (v[i] - y); cnt++; }
        }
        double sd = cnt > 1 ? sqrt(s2 / (cnt - 1)) : 0;
        if (iter == 0 && sd > 0)
            for (int i = 0; i < n; i++) if (use[i] && fabs(v[i] - out[i]) > 3 * sd) use[i] = 0;
    }
    free(use);
}

/* Overscan y recorte de un cuadro. */
static int frame_prepare(Frame *f, const PmCalibParams *p, char *msg, size_t len)
{
    PmSection os = p->os_sec;
    int have_os = 0;
    char s[80];
    if (p->os_mode != PM_OS_OFF) {
        if (p->os_from_header) {
            if (!pm_header_get_str(f->hdr, "BIASSEC", s, sizeof s) || pm_section_parse(s, &os)) {
                add_msg(msg, len, _("%s: no tiene BIASSEC en la cabecera (poné la región de overscan a mano)"), f->name);
                return -1;
            }
        }
        if (!section_inside(&os, f->w, f->h)) {
            char t[64];
            pm_section_format(&os, t, sizeof t);
            add_msg(msg, len, _("%s: la región de overscan %s cae fuera de la imagen de %d×%d"), f->name, t, f->w, f->h);
            return -1;
        }
        have_os = 1;
    }
    if (p->trim) {
        PmSection t = p->trim_sec;
        int ok = 1;
        if (p->trim_from_header) {
            if (!((pm_header_get_str(f->hdr, "TRIMSEC", s, sizeof s) && !pm_section_parse(s, &t)) ||
                  (pm_header_get_str(f->hdr, "DATASEC", s, sizeof s) && !pm_section_parse(s, &t)))) {
                ok = 0;
                /* Sin TRIMSEC ni DATASEC: se saca la franja de overscan si
                 * está pegada a un borde. */
                if (have_os) {
                    t.x0 = 0; t.x1 = f->w; t.y0 = 0; t.y1 = f->h;
                    int vert = (os.x1 - os.x0) <= (os.y1 - os.y0);
                    if (vert && os.x1 == f->w) { t.x1 = os.x0; ok = 1; }
                    else if (vert && os.x0 == 0) { t.x0 = os.x1; ok = 1; }
                    else if (!vert && os.y1 == f->h) { t.y1 = os.y0; ok = 1; }
                    else if (!vert && os.y0 == 0) { t.y0 = os.y1; ok = 1; }
                }
            }
        }
        if (ok) {
            if (!section_inside(&t, f->w, f->h)) {
                char q[64];
                pm_section_format(&t, q, sizeof q);
                add_msg(msg, len, _("%s: la sección de recorte %s cae fuera de la imagen de %d×%d"), f->name, q, f->w, f->h);
                return -1;
            }
            f->trim = t;
            f->tw = t.x1 - t.x0;
            f->th = t.y1 - t.y0;
        }
    }
    if (!have_os) return 0;

    /* Vector de overscan por canal. */
    f->ov_vertical = (os.x1 - os.x0) <= (os.y1 - os.y0);
    int L = f->ov_vertical ? f->h : f->w;
    for (int c = 0; c < f->nchan; c++) {
        double *line = malloc(sizeof(double) * (size_t)L);
        f->ov[c] = malloc(sizeof(double) * (size_t)L);
        if (!line || !f->ov[c]) { free(line); return -1; }
        for (int i = 0; i < L; i++) line[i] = NAN;
        if (f->ov_vertical) {
            int nw = os.x1 - os.x0;
            float *tmp = malloc(sizeof(float) * (size_t)nw);
            for (int y = os.y0; y < os.y1 && tmp; y++) {
                if (frame_raw_rows(f, c, y, 1, f->row)) break;
                int k = 0;
                for (int x = os.x0; x < os.x1; x++) if (!isnan(f->row[x])) tmp[k++] = f->row[x];
                line[y] = k ? pm_median_inplace(tmp, (size_t)k) : NAN;
            }
            free(tmp);
        } else {
            int nh = os.y1 - os.y0;
            float *blk = malloc(sizeof(float) * (size_t)nh * f->w), *tmp = malloc(sizeof(float) * (size_t)nh);
            if (blk && tmp && frame_raw_rows(f, c, os.y0, nh, blk) == 0)
                for (int x = os.x0; x < os.x1; x++) {
                    int k = 0;
                    for (int y = 0; y < nh; y++) { float v = blk[(size_t)y * f->w + x]; if (!isnan(v)) tmp[k++] = v; }
                    line[x] = k ? pm_median_inplace(tmp, (size_t)k) : NAN;
                }
            free(blk);
            free(tmp);
        }
        /* Rango con datos. */
        int a = f->ov_vertical ? os.y0 : os.x0, b = f->ov_vertical ? os.y1 : os.x1;
        if (p->os_mode == PM_OS_CONST) {
            double m = median_d(line + a, b - a);
            for (int i = 0; i < L; i++) f->ov[c][i] = m;
        } else if (p->os_mode == PM_OS_LINE) {
            for (int i = 0; i < L; i++) {
                int j = i < a ? a : i >= b ? b - 1 : i;
                f->ov[c][i] = line[j];
            }
        } else {
            int deg = p->os_degree < 0 ? 0 : p->os_degree > 6 ? 6 : p->os_degree;
            double *fit = malloc(sizeof(double) * (size_t)(b - a));
            if (fit) {
                poly_fit_eval(line + a, b - a, deg, fit);
                for (int i = 0; i < L; i++) {
                    int j = i < a ? a : i >= b ? b - 1 : i;
                    f->ov[c][i] = fit[j - a];
                }
                free(fit);
            }
        }
        free(line);
    }
    return 0;
}

/* Filas ya corregidas por overscan y recortadas: [ty0, ty0+tny) del área útil. */
static int frame_rows(Frame *f, int c, int ty0, int tny, float *out)
{
    for (int k = 0; k < tny; k++) {
        int y = f->trim.y0 + ty0 + k;
        if (frame_raw_rows(f, c, y, 1, f->row)) return -1;
        float *o = out + (size_t)k * f->tw;
        const double *ov = f->ov[c];
        for (int x = 0; x < f->tw; x++) {
            int xr = f->trim.x0 + x;
            double v = f->row[xr];
            if (ov) v -= f->ov_vertical ? ov[y] : ov[xr];
            o[x] = (float)v;
        }
    }
    return 0;
}

/* ---------- combinación de un píxel ---------- */

static double combine_px(float *buf, int k, int n, PmCombine m, double kappa)
{
    if (k <= 0) return NAN;
    if (m == PM_COMB_MEDIAN) return pm_median_inplace(buf, (size_t)k);
    if (m == PM_COMB_SIGMA && k >= 3) {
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
        k = kk;
    }
    double s = 0;
    for (int i = 0; i < k; i++) s += buf[i];
    return m == PM_COMB_SUM ? s * n / k : s / k;
}

/* ---------- masters ---------- */

static const char *kind_name(int kind)
{
    return kind == PM_MASTER_BIAS ? "bias" : kind == PM_MASTER_DARK ? "dark" : "flat";
}

int pm_make_master(int kind, const PmCalSrc *src, int n, const PmCalibParams *p, PmMasters *m,
                   PmProgress cb, void *cbd, char *msg, size_t len)
{
    if (msg && len) msg[0] = '\0';
    if (n < 1) { add_msg(msg, len, _("no hay imágenes de %s"), kind_name(kind)); return -1; }
    Frame *F = calloc((size_t)n, sizeof *F);
    if (!F) return -1;
    int err = 0, nopen = 0;
    for (int i = 0; i < n && !err; i++) {
        if (frame_open(&F[i], &src[i], msg, len)) { err = 1; break; }
        nopen++;
        if (frame_prepare(&F[i], p, msg, len)) err = 1;
        else if (i > 0 && (F[i].tw != F[0].tw || F[i].th != F[0].th || F[i].nchan != F[0].nchan)) {
            add_msg(msg, len, _("%s mide %d×%d y %s mide %d×%d: todas tienen que tener el mismo tamaño"),
                    F[i].name, F[i].tw, F[i].th, F[0].name, F[0].tw, F[0].th);
            err = 1;
        }
    }
    int tw = F[0].tw, th = F[0].th, nc = F[0].nchan;
    const PmImage *mb = kind != PM_MASTER_BIAS ? m->bias : NULL;
    const PmImage *md = kind == PM_MASTER_FLAT ? m->dark : NULL;
    if (!err && mb && (mb->w != tw || mb->h != th || mb->nchan != nc)) {
        add_msg(msg, len, _("el master bias mide %d×%d y los %s %d×%d"), mb->w, mb->h, kind_name(kind), tw, th);
        err = 1;
    }
    if (!err && md && (md->w != tw || md->h != th || md->nchan != nc)) {
        add_msg(msg, len, _("el master dark mide %d×%d y los flats %d×%d"), md->w, md->h, tw, th);
        err = 1;
    }
    if (err) {
        for (int i = 0; i < nopen; i++) frame_close(&F[i]);
        free(F);
        return -1;
    }

    /* Dark térmico: si se le restó bias u overscan. */
    int thermal = (mb != NULL) || p->os_mode != PM_OS_OFF;
    double *exps = malloc(sizeof(double) * (size_t)n);
    for (int i = 0; i < n; i++) exps[i] = F[i].exptime;
    double exp_med = median_d(exps, n);
    free(exps);
    double *scale = malloc(sizeof(double) * (size_t)n);   /* multiplicador del dark o normalización del flat */
    for (int i = 0; i < n; i++) scale[i] = 1;

    if (kind == PM_MASTER_DARK) {
        int differ = 0;
        for (int i = 0; i < n; i++) if (fabs(F[i].exptime - exp_med) > 0.01 * exp_med + 1e-3) differ = 1;
        if (differ) {
            if (thermal && p->scale_dark && exp_med > 0) {
                for (int i = 0; i < n; i++) if (F[i].exptime > 0) scale[i] = exp_med / F[i].exptime;
                add_msg(msg, len, _("los darks tienen exposiciones distintas: se llevaron a %g s"), exp_med);
            } else add_msg(msg, len, _("atención: los darks tienen exposiciones distintas y no se pueden escalar (sin bias ni overscan)"));
        }
        if (!thermal) add_msg(msg, len, _("sin bias ni overscan: el master dark incluye el bias y solo sirve para imágenes de %g s"), exp_med);
    }
    /* Flat: cuánto dark restar a cada uno. */
    double *dk = calloc((size_t)n, sizeof(double));
    if (kind == PM_MASTER_FLAT && md) {
        for (int i = 0; i < n; i++) {
            if (m->dark_thermal) dk[i] = (p->scale_dark && m->dark_exp > 0) ? F[i].exptime / m->dark_exp : 1;
            else if (fabs(F[i].exptime - m->dark_exp) <= 0.01 * m->dark_exp + 1e-3) dk[i] = 1;
            else { dk[i] = 0; if (i == 0) add_msg(msg, len, _("el dark incluye el bias y su exposición no coincide con la de los flats: no se restó")); }
        }
    }
    if (kind == PM_MASTER_FLAT && !mb && !md && p->os_mode == PM_OS_OFF)
        add_msg(msg, len, _("atención: los flats no tienen bias, dark ni overscan restados; la normalización queda afectada por el offset"));
    if (kind == PM_MASTER_FLAT)
        for (int i = 1; i < n; i++)
            if (strcmp(F[i].filter, F[0].filter)) { add_msg(msg, len, _("atención: hay flats de filtros distintos (%s y %s)"), F[0].filter, F[i].filter); break; }

    PmImage *out = pm_image_new(tw, th, nc);
    if (!out) { add_msg(msg, len, _("sin memoria")); err = 1; }
    int strip = 1;
    if (!err) {
        size_t per_row = (size_t)n * tw * sizeof(float);
        strip = (int)(p->mem_budget / (per_row ? per_row : 1));
        if (strip < 1) strip = 1;
        if (strip > th) strip = th;
    }
    float **buf = calloc((size_t)n, sizeof(float *));
    float *pix = malloc(sizeof(float) * (size_t)n);
    for (int i = 0; !err && i < n; i++) if (!(buf[i] = malloc(sizeof(float) * (size_t)strip * tw))) { add_msg(msg, len, _("sin memoria para las franjas")); err = 1; }

    /* Preproceso común de una franja de un cuadro: bias y dark. */
#define PREPROC(i, c, y0, ny) do { \
        float *b_ = buf[i]; \
        for (int k_ = 0; k_ < (ny); k_++) for (int x_ = 0; x_ < tw; x_++) { \
            size_t o_ = (size_t)((y0) + k_) * tw + x_; float v_ = b_[(size_t)k_ * tw + x_]; \
            if (mb) v_ -= pm_plane(mb, c)[o_]; \
            if (md && dk[i] != 0) v_ -= (float)(dk[i] * pm_plane(md, c)[o_]); \
            if (kind == PM_MASTER_DARK && scale[i] != 1) v_ *= (float)scale[i]; \
            b_[(size_t)k_ * tw + x_] = v_; } } while (0)

    /* Flat: nivel de cada cuadro (mediana o media de una muestra). */
    if (!err && kind == PM_MASTER_FLAT) {
        for (int i = 0; i < n && !err; i++) {
            size_t cap = 200000, k = 0;
            float *smp = malloc(sizeof(float) * cap);
            int c = nc == 3 ? 1 : 0;
            int step = (int)((size_t)tw * th / cap) + 1;
            for (int y0 = 0; y0 < th && smp; y0 += strip) {
                int ny = y0 + strip > th ? th - y0 : strip;
                if (frame_rows(&F[i], c, y0, ny, buf[i])) { err = 1; break; }
                PREPROC(i, c, y0, ny);
                for (size_t q = 0; q < (size_t)ny * tw && k < cap; q += (size_t)step)
                    if (!isnan(buf[i][q])) smp[k++] = buf[i][q];
            }
            double lvl = NAN;
            if (smp && k) {
                if (p->flat_norm_mean) { double s = 0; for (size_t q = 0; q < k; q++) s += smp[q]; lvl = s / k; }
                else lvl = pm_median_inplace(smp, k);
            }
            free(smp);
            if (!(lvl > 0)) { add_msg(msg, len, _("%s: el nivel del flat es %g (tiene que ser positivo)"), F[i].name, lvl); err = 1; }
            else scale[i] = 1.0 / lvl;
            if (cb && cb(0.3 * (i + 1) / n, F[i].name, cbd)) { add_msg(msg, len, "cancelado"); err = 1; }
        }
    }

    double base = kind == PM_MASTER_FLAT ? 0.3 : 0;
    for (int c = 0; c < nc && !err; c++) {
        float *o = pm_plane(out, c);
        for (int y0 = 0; y0 < th && !err; y0 += strip) {
            int ny = y0 + strip > th ? th - y0 : strip;
            for (int i = 0; i < n; i++) {
                if (frame_rows(&F[i], c, y0, ny, buf[i])) { add_msg(msg, len, _("%s: error de lectura"), F[i].name); err = 1; break; }
                PREPROC(i, c, y0, ny);
                if (kind == PM_MASTER_FLAT) for (size_t q = 0; q < (size_t)ny * tw; q++) buf[i][q] *= (float)scale[i];
            }
            for (size_t q = 0; !err && q < (size_t)ny * tw; q++) {
                int k = 0;
                for (int i = 0; i < n; i++) { float v = buf[i][q]; if (!isnan(v)) pix[k++] = v; }
                o[(size_t)y0 * tw + q] = (float)combine_px(pix, k, n, p->comb, p->kappa);
            }
            double frac = base + (1 - base) * ((double)c * th + y0 + ny) / ((double)nc * th);
            if (cb && cb(frac, kind_name(kind), cbd)) { add_msg(msg, len, "cancelado"); err = 1; }
        }
    }
#undef PREPROC

    if (!err && kind == PM_MASTER_FLAT) {
        /* Master normalizado a 1. */
        PmStats st;
        int c = nc == 3 ? 1 : 0;
        if (pm_stats_image(out, c, &st) == 0) {
            double lvl = p->flat_norm_mean ? st.mean : st.median;
            if (lvl > 0) for (size_t q = 0; q < (size_t)tw * th * nc; q++) out->data[q] /= (float)lvl;
        }
    }

    if (!err) {
        pm_header_free(out->hdr);
        out->hdr = pm_header_copy(F[0].hdr);
        static const char *const typ[] = { "Master Bias", "Master Dark", "Master Flat" };
        pm_header_set_str(out->hdr, "IMAGETYP", typ[kind], "imagen de calibracion combinada");
        pm_header_set_int(out->hdr, "NCOMBINE", n, "imagenes combinadas");
        if (kind == PM_MASTER_DARK) pm_header_set_double(out->hdr, "EXPTIME", exp_med, "exposicion del master dark (s)");
        if (kind == PM_MASTER_FLAT) pm_header_set_double(out->hdr, "EXPTIME", exp_med, "exposicion mediana de los flats (s)");
        char h[200], sec[64];
        if (p->os_mode != PM_OS_OFF) {
            int k = pm_header_find(out->hdr, "BIASSEC");
            if (k >= 0) pm_header_delete(out->hdr, k);
            static const char *const om[] = { "", "constante", "por linea", "polinomio" };
            snprintf(h, sizeof h, "%s grado %d", om[p->os_mode], p->os_degree);
            pm_header_set_str(out->hdr, "OVERSCAN", h, "overscan restado");
        }
        if (F[0].tw != F[0].w || F[0].th != F[0].h) {
            pm_section_format(&F[0].trim, sec, sizeof sec);
            pm_header_set_str(out->hdr, "TRIM", sec, "seccion recortada");
            for (const char *const *k = (const char *const[]){ "TRIMSEC", "DATASEC", NULL }; *k; k++) {
                int j = pm_header_find(out->hdr, *k);
                if (j >= 0) pm_header_delete(out->hdr, j);
            }
        }
        if (mb) pm_header_set_str(out->hdr, "ZEROCOR", "master bias restado", NULL);
        if (md) pm_header_set_str(out->hdr, "DARKCOR", "master dark restado (escalado por exposicion)", NULL);
        if (kind == PM_MASTER_DARK) pm_header_set_bool(out->hdr, "DARKTERM", thermal, "T: sin bias (solo corriente oscura)");
        snprintf(h, sizeof h, "Photometria: master %s de %d imagenes, %s kappa=%.1f", kind_name(kind), n,
                 pm_combine_name(p->comb), p->kappa);
        pm_header_add_history(out->hdr, h);
        for (int i = 0; i < n && i < 60; i++) {
            snprintf(h, sizeof h, "  %s (%g s)", F[i].name, F[i].exptime);
            pm_header_add_history(out->hdr, h);
        }
        out->src_bitpix = -32;
        out->modified = 1;
        if (kind == PM_MASTER_BIAS) { pm_image_free(m->bias); m->bias = out; }
        else if (kind == PM_MASTER_DARK) { pm_image_free(m->dark); m->dark = out; m->dark_exp = exp_med; m->dark_thermal = thermal; }
        else { pm_image_free(m->flat); m->flat = out; snprintf(m->flat_filter, sizeof m->flat_filter, "%s", F[0].filter); }
        out = NULL;
    }
    pm_image_free(out);
    for (int i = 0; i < n; i++) free(buf ? buf[i] : NULL);
    free(buf);
    free(pix);
    free(scale);
    free(dk);
    for (int i = 0; i < nopen; i++) frame_close(&F[i]);
    free(F);
    return err ? -1 : 0;
}

/* ---------- calibrar una imagen ---------- */

int pm_calibrate(const PmImage *raw, const PmCalibParams *p, const PmMasters *m,
                 PmImage **out, char *msg, size_t len)
{
    *out = NULL;
    if (msg && len) msg[0] = '\0';
    if (!m->bias && !m->dark && !m->flat && p->os_mode == PM_OS_OFF) {
        add_msg(msg, len, _("no hay nada para aplicar: armá al menos un master o activá el overscan"));
        return -1;
    }
    Frame F;
    PmCalSrc s = { NULL, raw };
    if (frame_open(&F, &s, msg, len)) return -1;
    if (frame_prepare(&F, p, msg, len)) { frame_close(&F); return -1; }
    int tw = F.tw, th = F.th, nc = F.nchan;
    const PmImage *ms[3] = { m->bias, m->dark, m->flat };
    static const char *const mn[3] = { "bias", "dark", "flat" };
    for (int k = 0; k < 3; k++)
        if (ms[k] && (ms[k]->w != tw || ms[k]->h != th || ms[k]->nchan != nc)) {
            add_msg(msg, len, _("%s mide %d×%d%s (después del recorte) y el master %s %d×%d%s: tienen que ser iguales"),
                    F.name, tw, th, nc == 3 ? " RGB" : "", mn[k], ms[k]->w, ms[k]->h, ms[k]->nchan == 3 ? " RGB" : "");
            frame_close(&F);
            return -1;
        }
    /* Binning y filtro. */
    double b1, b2;
    for (int k = 0; k < 3; k++)
        if (ms[k] && pm_header_get_double(raw->hdr, "XBINNING", &b1) && pm_header_get_double(ms[k]->hdr, "XBINNING", &b2) && b1 != b2)
            add_msg(msg, len, _("atención: binning %gx en la imagen y %gx en el master %s"), b1, b2, mn[k]);
    if (m->flat && m->flat_filter[0] && F.filter[0] && strcmp(m->flat_filter, F.filter))
        add_msg(msg, len, _("atención: la imagen es del filtro %s y el flat del filtro %s"), F.filter, m->flat_filter);

    double dscale = 0;
    if (m->dark) {
        if (m->dark_thermal) {
            if (p->scale_dark && m->dark_exp > 0 && F.exptime > 0) dscale = F.exptime / m->dark_exp;
            else {
                dscale = 1;
                if (fabs(F.exptime - m->dark_exp) > 0.01 * m->dark_exp + 1e-3)
                    add_msg(msg, len, _("atención: exposición %g s y dark de %g s sin escalar"), F.exptime, m->dark_exp);
            }
        } else {
            dscale = 1;
            if (fabs(F.exptime - m->dark_exp) > 0.01 * m->dark_exp + 1e-3)
                add_msg(msg, len, _("atención: el dark incluye el bias y es de %g s; la imagen es de %g s (no se puede escalar)"),
                        m->dark_exp, F.exptime);
            if (m->bias) add_msg(msg, len, _("atención: el dark incluye el bias y además se resta el master bias"));
        }
    }
    if (m->flat && !m->bias && !m->dark && p->os_mode == PM_OS_OFF)
        add_msg(msg, len, _("atención: se divide por el flat sin restar bias ni dark"));

    PmImage *o = pm_image_new(tw, th, nc);
    if (!o) { frame_close(&F); add_msg(msg, len, _("sin memoria")); return -1; }
    long nbad = 0;
    for (int c = 0; c < nc; c++) {
        float *d = pm_plane(o, c);
        frame_rows(&F, c, 0, th, d);
        const float *B = m->bias ? pm_plane(m->bias, c) : NULL;
        const float *D = m->dark ? pm_plane(m->dark, c) : NULL;
        const float *L = m->flat ? pm_plane(m->flat, c) : NULL;
        for (size_t q = 0; q < (size_t)tw * th; q++) {
            double v = d[q];
            if (B) v -= B[q];
            if (D) v -= dscale * D[q];
            if (L) {
                if (!(L[q] >= p->flat_min)) { v = NAN; nbad++; }
                else v /= L[q];
            }
            d[q] = (float)v;
        }
    }
    if (nbad) add_msg(msg, len, _("%ld píxeles con flat menor que %.2f quedaron sin dato (NaN)"), nbad, p->flat_min);

    pm_header_free(o->hdr);
    o->hdr = pm_header_copy(raw->hdr);
    char h[200], sec[64];
    if (p->os_mode != PM_OS_OFF) {
        int k = pm_header_find(o->hdr, "BIASSEC");
        if (k >= 0) pm_header_delete(o->hdr, k);
        static const char *const om[] = { "", "constante", "por linea", "polinomio" };
        snprintf(h, sizeof h, "%s grado %d", om[p->os_mode], p->os_degree);
        pm_header_set_str(o->hdr, "OVERSCAN", h, "overscan restado");
    }
    if (tw != F.w || th != F.h) {
        pm_section_format(&F.trim, sec, sizeof sec);
        pm_header_set_str(o->hdr, "TRIM", sec, "seccion recortada");
        for (const char *const *k = (const char *const[]){ "TRIMSEC", "DATASEC", NULL }; *k; k++) {
            int j = pm_header_find(o->hdr, *k);
            if (j >= 0) pm_header_delete(o->hdr, j);
        }
    }
    if (m->bias) pm_header_set_str(o->hdr, "ZEROCOR", "master bias restado", NULL);
    if (m->dark) {
        snprintf(h, sizeof h, "master dark x %.4f", dscale);
        pm_header_set_str(o->hdr, "DARKCOR", h, "dark restado (escala t/t_dark)");
    }
    if (m->flat) pm_header_set_str(o->hdr, "FLATCOR", "dividido por el master flat", NULL);
    snprintf(h, sizeof h, "Photometria: calibrada%s%s%s%s", p->os_mode ? " overscan" : "", m->bias ? " bias" : "",
             m->dark ? " dark" : "", m->flat ? " flat" : "");
    pm_header_add_history(o->hdr, h);
    pm_header_add_history(o->hdr, "  (L - B - D*t/t_dark) / F, F normalizado a 1");
    o->src_bitpix = -32;
    o->modified = 1;
    frame_close(&F);
    *out = o;
    return 0;
}
