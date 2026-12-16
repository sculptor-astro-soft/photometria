/* Photometria — calibración de imágenes CCD: overscan, bias, dark y flat.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "calib.h"
#include "fits.h"
#include "stats.h"
#include "seeing.h"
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
    p->fringe_apply = 1;
    p->fringe_shift = 2;
    p->fringe_mask = 2.5;
    p->fringe_bg = 0;
}

/* Un master que difiere en pocos píxeles (algunos programas de captura
 * guardan los bias con una columna menos) se lleva al tamaño de las
 * imágenes: se recorta lo que sobra y lo que falta se completa repitiendo
 * la última columna o fila. Devuelve 0 si quedó del tamaño pedido. */
#define FIT_MAX 4
static int fit_master(PmImage **pm, int tw, int th, int nc, const char *name, char *msg, size_t len)
{
    PmImage *m = *pm;
    if (!m) return 0;
    if (m->w == tw && m->h == th && m->nchan == nc) return 0;
    if (m->nchan != nc || abs(m->w - tw) > FIT_MAX || abs(m->h - th) > FIT_MAX) return -1;
    PmImage *o = pm_image_new(tw, th, nc);
    if (!o) return -1;
    for (int c = 0; c < nc; c++) {
        const float *s = pm_plane(m, c);
        float *d = pm_plane(o, c);
        for (int y = 0; y < th; y++) {
            int sy = y < m->h ? y : m->h - 1;
            for (int x = 0; x < tw; x++) d[(size_t)y * tw + x] = s[(size_t)sy * m->w + (x < m->w ? x : m->w - 1)];
        }
    }
    pm_header_free(o->hdr);
    o->hdr = pm_header_copy(m->hdr);
    add_msg(msg, len, _("atención: el master %s medía %d×%d y las imágenes %d×%d; se ajustó repitiendo el borde"), name, m->w, m->h, tw, th);
    pm_image_free(m);
    *pm = o;
    return 0;
}

void pm_masters_free(PmMasters *m)
{
    pm_image_free(m->bias);
    pm_image_free(m->dark);
    pm_image_free(m->flat);
    pm_image_free(m->fringe);
    free(m->fringe_pairs);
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
    return kind == PM_MASTER_BIAS ? "bias" : kind == PM_MASTER_DARK ? "dark" : kind == PM_MASTER_FLAT ? "flat" : "fringing";
}

static int make_fringe(const PmCalSrc *src, int n, const PmCalibParams *p, PmMasters *m,
                       PmProgress cb, void *cbd, char *msg, size_t len);

int pm_make_master(int kind, const PmCalSrc *src, int n, const PmCalibParams *p, PmMasters *m,
                   PmProgress cb, void *cbd, char *msg, size_t len)
{
    if (msg && len) msg[0] = '\0';
    if (kind == PM_MASTER_FRINGE) return make_fringe(src, n, p, m, cb, cbd, msg, len);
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
    if (!err && kind != PM_MASTER_BIAS) fit_master(&m->bias, tw, th, nc, "bias", msg, len);
    if (!err && kind == PM_MASTER_FLAT) fit_master(&m->dark, tw, th, nc, "dark", msg, len);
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

/* ---------- patrón de franjas (fringing) ---------- */

/* Escala del dark para una exposición, como en pm_calibrate (0: no se resta). */
static double dark_factor(const PmMasters *m, const PmCalibParams *p, double exptime)
{
    if (!m->dark) return 0;
    if (m->dark_thermal && p->scale_dark && m->dark_exp > 0 && exptime > 0) return exptime / m->dark_exp;
    return 1;
}

/* Bias, dark y flat sobre ny filas desde y0 (en el marco recortado). */
static void apply_bdf(float *d, int c, int y0, int ny, int tw, const PmMasters *m, const PmCalibParams *p, double dk)
{
    const float *B = m->bias ? pm_plane(m->bias, c) : NULL;
    const float *D = m->dark ? pm_plane(m->dark, c) : NULL;
    const float *L = m->flat ? pm_plane(m->flat, c) : NULL;
    for (size_t q = 0; q < (size_t)ny * tw; q++) {
        size_t o = (size_t)y0 * tw + q;
        double v = d[q];
        if (B) v -= B[o];
        if (D) v -= dk * D[o];
        if (L) v = L[o] >= p->flat_min ? v / L[o] : NAN;
        d[q] = (float)v;
    }
}

typedef struct { PmStar *st; int n; double sky, sig, fwhm, dk; } FrInfo;

static int cmp_peak(const void *a, const void *b)
{
    double x = ((const PmStar *)a)->peak, y = ((const PmStar *)b)->peak;
    return (x < y) - (x > y);
}

/* Fondo de gran escala de un plano: mediana de celdas de lado g, interpolada
 * bilinealmente, que se resta. */
static void remove_large_scale(float *d, int w, int h, int g)
{
    int nx = (w + g - 1) / g, ny = (h + g - 1) / g;
    double *cell = malloc(sizeof(double) * (size_t)nx * ny);
    float *buf = malloc(sizeof(float) * (size_t)g * g);
    if (!cell || !buf) { free(cell); free(buf); return; }
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++) {
            size_t k = 0;
            for (int y = j * g; y < (j + 1) * g && y < h; y++)
                for (int x = i * g; x < (i + 1) * g && x < w; x++) {
                    float v = d[(size_t)y * w + x];
                    if (!isnan(v)) buf[k++] = v;
                }
            cell[(size_t)j * nx + i] = k > 8 ? pm_median_inplace(buf, k) : NAN;
        }
    /* celdas vacías: el promedio de las vecinas válidas (varias pasadas) */
    for (int it = 0; it < nx + ny; it++) {
        int left = 0;
        for (int j = 0; j < ny; j++)
            for (int i = 0; i < nx; i++) {
                if (!isnan(cell[(size_t)j * nx + i])) continue;
                double s = 0; int k = 0;
                for (int dj = -1; dj <= 1; dj++)
                    for (int di = -1; di <= 1; di++) {
                        int a = i + di, b = j + dj;
                        if (a < 0 || b < 0 || a >= nx || b >= ny) continue;
                        double v = cell[(size_t)b * nx + a];
                        if (!isnan(v)) { s += v; k++; }
                    }
                if (k) cell[(size_t)j * nx + i] = s / k; else left++;
            }
        if (!left) break;
    }
    for (int y = 0; y < h; y++) {
        double fy = (y + 0.5) / g - 0.5;
        int j0 = (int)floor(fy);
        double ty = fy - j0;
        int ja = j0 < 0 ? 0 : j0 >= ny ? ny - 1 : j0, jb = j0 + 1 < 0 ? 0 : j0 + 1 >= ny ? ny - 1 : j0 + 1;
        for (int x = 0; x < w; x++) {
            double fx = (x + 0.5) / g - 0.5;
            int i0 = (int)floor(fx);
            double tx = fx - i0;
            int ia = i0 < 0 ? 0 : i0 >= nx ? nx - 1 : i0, ib = i0 + 1 < 0 ? 0 : i0 + 1 >= nx ? nx - 1 : i0 + 1;
            double v = (1 - ty) * ((1 - tx) * cell[(size_t)ja * nx + ia] + tx * cell[(size_t)ja * nx + ib]) +
                       ty * ((1 - tx) * cell[(size_t)jb * nx + ia] + tx * cell[(size_t)jb * nx + ib]);
            if (isfinite(v)) d[(size_t)y * w + x] -= (float)v;
        }
    }
    free(cell);
    free(buf);
}

/* Agujeros (NaN): el promedio de los vecinos válidos, de afuera hacia adentro. */
static long fill_holes(float *d, int w, int h)
{
    long holes = 0;
    for (size_t q = 0; q < (size_t)w * h; q++) if (isnan(d[q])) holes++;
    float *t = malloc(sizeof(float) * (size_t)w * h);
    if (!t) return holes;
    for (int it = 0; it < 200; it++) {
        long left = 0;
        memcpy(t, d, sizeof(float) * (size_t)w * h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (!isnan(t[(size_t)y * w + x])) continue;
                double s = 0; int k = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int a = x + dx, b = y + dy;
                        if (a < 0 || b < 0 || a >= w || b >= h) continue;
                        float v = t[(size_t)b * w + a];
                        if (!isnan(v)) { s += v; k++; }
                    }
                if (k >= 2) d[(size_t)y * w + x] = (float)(s / k); else left++;
            }
        if (!left) break;
    }
    for (size_t q = 0; q < (size_t)w * h; q++) if (isnan(d[q])) d[q] = 0;
    free(t);
    return holes;
}

/* Promedio de 3×3 alrededor de (x, y), sin NaN. */
static double box3(const float *d, int w, int h, int x, int y)
{
    double s = 0; int k = 0;
    for (int j = -1; j <= 1; j++)
        for (int i = -1; i <= 1; i++) {
            int a = x + i, b = y + j;
            if (a < 0 || b < 0 || a >= w || b >= h) continue;
            float v = d[(size_t)b * w + a];
            if (!isnan(v)) { s += v; k++; }
        }
    return k ? s / k : NAN;
}

/* Pares de control (Snodgrass y Carry 2013): en cada celda, el máximo y el
 * mínimo del patrón suavizado; quedan los pares con más contraste. */
void pm_fringe_prepare(PmMasters *m)
{
    free(m->fringe_pairs);
    m->fringe_pairs = NULL;
    m->nfringe_pairs = 0;
    if (!m->fringe) return;
    const PmImage *F = m->fringe;
    int w = F->w, h = F->h, c = F->nchan == 3 ? 1 : 0;
    const float *d = pm_plane(F, c);
    int g = (w < h ? w : h) / 20;
    if (g < 12) g = 12;
    int nx = w / g, ny = h / g;
    if (nx < 1 || ny < 1) return;
    int *pr = malloc(sizeof(int) * 4 * (size_t)nx * ny);
    double *amp = malloc(sizeof(double) * (size_t)nx * ny);
    if (!pr || !amp) { free(pr); free(amp); return; }
    int np = 0;
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++) {
            double vmax = -1e30, vmin = 1e30;
            int ax = 0, ay = 0, bx = 0, by = 0;
            for (int y = j * g + 2; y < (j + 1) * g - 2; y += 2)
                for (int x = i * g + 2; x < (i + 1) * g - 2; x += 2) {
                    double v = box3(d, w, h, x, y);
                    if (isnan(v)) continue;
                    if (v > vmax) { vmax = v; ax = x; ay = y; }
                    if (v < vmin) { vmin = v; bx = x; by = y; }
                }
            if (vmax > vmin) {
                pr[4 * np] = ax; pr[4 * np + 1] = ay; pr[4 * np + 2] = bx; pr[4 * np + 3] = by;
                amp[np++] = vmax - vmin;
            }
        }
    /* los de contraste menor que la mitad de la mediana no ayudan */
    float *tmp = malloc(sizeof(float) * (size_t)(np ? np : 1));
    for (int q = 0; q < np; q++) tmp[q] = (float)amp[q];
    double med = np ? pm_median_inplace(tmp, (size_t)np) : 0;
    free(tmp);
    int k = 0;
    for (int q = 0; q < np; q++)
        if (amp[q] >= 0.5 * med) { memmove(&pr[4 * k], &pr[4 * q], 4 * sizeof(int)); k++; }
    free(amp);
    m->fringe_pairs = pr;
    m->nfringe_pairs = k;
}

double pm_fringe_scale(const PmImage *img, int c, const PmMasters *m, double *err, int *npairs)
{
    if (err) *err = NAN;
    if (npairs) *npairs = 0;
    if (!m->fringe || !m->nfringe_pairs || img->w != m->fringe->w || img->h != m->fringe->h) return NAN;
    PmStats st;
    if (pm_stats_image(img, c, &st)) return NAN;
    double lim = st.bg + 5 * (st.bg_sigma > 0 ? st.bg_sigma : 1);
    const float *d = pm_plane(img, c), *R = pm_plane(m->fringe, m->fringe->nchan == 3 ? c : 0);
    int w = img->w, h = img->h, n = m->nfringe_pairs, k = 0;
    float *r = malloc(sizeof(float) * (size_t)n);
    if (!r) return NAN;
    for (int q = 0; q < n; q++) {
        const int *p = &m->fringe_pairs[4 * q];
        double ia = box3(d, w, h, p[0], p[1]), ib = box3(d, w, h, p[2], p[3]);
        if (!(ia < lim) || !(ib < lim)) continue;       /* una estrella encima, o sin dato */
        double ra = box3(R, w, h, p[0], p[1]), rb = box3(R, w, h, p[2], p[3]);
        if (!(ra - rb > 0)) continue;
        r[k++] = (float)((ia - ib) / (ra - rb));
    }
    double s = NAN;
    if (k >= 5) {
        s = pm_median_inplace(r, (size_t)k);
        for (int q = 0; q < k; q++) r[q] = (float)fabs(r[q] - s);
        double mad = pm_median_inplace(r, (size_t)k);
        if (err) *err = 1.4826 * mad * 1.2533 / sqrt(k);
    }
    if (npairs) *npairs = k;
    free(r);
    return s;
}

static int make_fringe(const PmCalSrc *src, int n, const PmCalibParams *p, PmMasters *m,
                       PmProgress cb, void *cbd, char *msg, size_t len)
{
    if (n < 3) { add_msg(msg, len, _("hacen falta al menos 3 imágenes de la noche para el patrón de franjas (mejor 10 o más)")); return -1; }
    Frame *F = calloc((size_t)n, sizeof *F);
    FrInfo *I = calloc((size_t)n, sizeof *I);
    if (!F || !I) { free(F); free(I); return -1; }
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
    int tw = F[0].tw, th = F[0].th, nc = F[0].nchan, cg = nc == 3 ? 1 : 0;
    if (!err) { fit_master(&m->bias, tw, th, nc, "bias", msg, len); fit_master(&m->dark, tw, th, nc, "dark", msg, len); fit_master(&m->flat, tw, th, nc, "flat", msg, len); }
    const PmImage *ms[3] = { m->bias, m->dark, m->flat };
    static const char *const mn[3] = { "bias", "dark", "flat" };
    for (int k = 0; k < 3 && !err; k++)
        if (ms[k] && (ms[k]->w != tw || ms[k]->h != th || ms[k]->nchan != nc)) {
            add_msg(msg, len, _("el master %s mide %d×%d y las imágenes %d×%d"), mn[k], ms[k]->w, ms[k]->h, tw, th);
            err = 1;
        }
    if (!err && !m->flat) add_msg(msg, len, _("atención: sin flat, el patrón de franjas incluye las variaciones del flat"));
    for (int i = 1; i < n && !err; i++)
        if (strcmp(F[i].filter, F[0].filter)) { add_msg(msg, len, _("atención: hay imágenes de filtros distintos (%s y %s); las franjas dependen del filtro"), F[0].filter, F[i].filter); break; }

    /* 1. Cada imagen: cielo, FWHM y estrellas (con bias, dark y flat). */
    PmImage *tmp = err ? NULL : pm_image_new(tw, th, 1);
    if (!err && !tmp) { add_msg(msg, len, _("sin memoria")); err = 1; }
    for (int i = 0; i < n && !err; i++) {
        float *d = pm_plane(tmp, 0);
        if (frame_rows(&F[i], cg, 0, th, d)) { add_msg(msg, len, _("%s: error de lectura"), F[i].name); err = 1; break; }
        I[i].dk = dark_factor(m, p, F[i].exptime);
        apply_bdf(d, cg, 0, th, tw, m, p, I[i].dk);
        PmStats st;
        pm_stats_image(tmp, 0, &st);
        I[i].sky = st.bg;
        I[i].sig = st.bg_sigma > 0 ? st.bg_sigma : 1;
        PmSeeingParams sp;
        pm_seeing_defaults(&sp);
        sp.min_snr = 30;
        sp.max_stars = 15;
        sp.saturation = 1e30;
        PmSeeingResult sr;
        char m2[200];
        I[i].fwhm = NAN;
        if (pm_seeing_measure(tmp, 0, &sp, &sr, m2, sizeof m2) == 0) I[i].fwhm = isfinite(sr.fwhm_stack) ? sr.fwhm_stack : sr.fwhm_median;
        pm_seeing_free(&sr);
        if (!(I[i].fwhm > 0.5 && I[i].fwhm < 50)) I[i].fwhm = 3;
        I[i].st = malloc(sizeof(PmStar) * 3000);
        I[i].n = I[i].st ? pm_detect_stars(tmp, 0, 5, I[i].st, 3000) : 0;
        if (!(I[i].sky > 0)) { add_msg(msg, len, _("%s: el cielo es %g después de calibrar; las franjas se miden como fracción del cielo"), F[i].name, I[i].sky); err = 1; }
        if (cb && cb(0.4 * (i + 1) / n, F[i].name, cbd)) { add_msg(msg, len, "cancelado"); err = 1; }
    }
    pm_image_free(tmp);

    /* 2. Qué imágenes: las corridas al menos fringe_shift FWHM de las elegidas. */
    char *use = calloc((size_t)n, 1);
    double *sx = calloc((size_t)n, sizeof(double)), *sy = calloc((size_t)n, sizeof(double));
    int nuse = 0;
    if (!err) {
        for (int i = 0; i < n; i++) qsort(I[i].st, (size_t)I[i].n, sizeof(PmStar), cmp_peak);
        /* corrimiento de cada imagen respecto de la primera */
        for (int i = 1; i < n; i++) {
            PmXform t;
            int nm = 0;
            double rms;
            int a = I[0].n < 60 ? I[0].n : 60, b = I[i].n < 60 ? I[i].n : 60;
            if (a >= 4 && b >= 4 && pm_match_stars(I[0].st, a, I[i].st, b, &t, &nm, &rms) == 0) {
                /* t lleva de la imagen i a la primera: el corrimiento es el del centro */
                double cx = tw / 2.0, cy = th / 2.0, X, Y;
                pm_xform_apply(&t, cx, cy, &X, &Y);
                sx[i] = cx - X; sy[i] = cy - Y;
            } else { sx[i] = NAN; sy[i] = NAN; }
        }
        for (int i = 0; i < n; i++) {
            int ok = 1;
            if (p->fringe_shift > 0 && isfinite(sx[i]))
                for (int j = 0; j < i && ok; j++) {
                    if (!use[j] || !isfinite(sx[j])) continue;
                    double f = 0.5 * (I[i].fwhm + I[j].fwhm);
                    if (hypot(sx[i] - sx[j], sy[i] - sy[j]) < p->fringe_shift * f) ok = 0;
                }
            use[i] = (char)ok;
            nuse += ok;
        }
        if (nuse < 3) {
            add_msg(msg, len, _("solo %d imágenes están corridas %.1f FWHM entre sí: se usan las %d; las estrellas que caen siempre en el mismo lugar quedan como agujeros rellenados"),
                    nuse, p->fringe_shift, n);
            for (int i = 0; i < n; i++) use[i] = 1;
            nuse = n;
        } else if (nuse < n)
            add_msg(msg, len, _("se usan %d de %d imágenes: las demás están a menos de %.1f FWHM de otra ya elegida"), nuse, n, p->fringe_shift);
    }

    /* 3. Mediana de (I − cielo)/cielo con las estrellas enmascaradas, por franjas de filas. */
    PmImage *out = err ? NULL : pm_image_new(tw, th, nc);
    if (!err && !out) { add_msg(msg, len, _("sin memoria")); err = 1; }
    int strip = 1;
    if (!err) {
        size_t per_row = (size_t)nuse * tw * sizeof(float);
        strip = (int)(p->mem_budget / (per_row ? per_row : 1));
        if (strip < 1) strip = 1;
        if (strip > th) strip = th;
    }
    float **buf = calloc((size_t)n, sizeof(float *));
    float *pix = malloc(sizeof(float) * (size_t)n);
    for (int i = 0; !err && i < n; i++)
        if (use[i] && !(buf[i] = malloc(sizeof(float) * (size_t)strip * tw))) { add_msg(msg, len, _("sin memoria para las franjas")); err = 1; }
    int minvalid = nuse >= 6 ? 3 : 2;
    for (int c = 0; c < nc && !err; c++) {
        float *o = pm_plane(out, c);
        for (int y0 = 0; y0 < th && !err; y0 += strip) {
            int ny = y0 + strip > th ? th - y0 : strip;
            for (int i = 0; i < n && !err; i++) {
                if (!use[i]) continue;
                if (frame_rows(&F[i], c, y0, ny, buf[i])) { add_msg(msg, len, _("%s: error de lectura"), F[i].name); err = 1; break; }
                apply_bdf(buf[i], c, y0, ny, tw, m, p, I[i].dk);
                /* máscara: un círculo por estrella, más grande para las brillantes */
                for (int s = 0; s < I[i].n; s++) {
                    double pk = I[i].st[s].peak / I[i].sig;
                    double r = p->fringe_mask * I[i].fwhm * (1 + 0.5 * log10(pk > 10 ? pk / 10 : 1));
                    double x = I[i].st[s].x, y = I[i].st[s].y;
                    if (y + r < y0 || y - r > y0 + ny) continue;
                    int ya = (int)floor(y - r), yb = (int)ceil(y + r), xa = (int)floor(x - r), xb = (int)ceil(x + r);
                    for (int yy = ya; yy <= yb; yy++) {
                        if (yy < y0 || yy >= y0 + ny) continue;
                        for (int xx = xa; xx <= xb; xx++) {
                            if (xx < 0 || xx >= tw) continue;
                            if (hypot(xx + 0.5 - x, yy + 0.5 - y) <= r) buf[i][(size_t)(yy - y0) * tw + xx] = NAN;
                        }
                    }
                }
                double sky = I[i].sky;   /* (del canal de detección: en color, las franjas se ven en fracción de ese cielo) */
                for (size_t q = 0; q < (size_t)ny * tw; q++) {
                    float v = buf[i][q];
                    /* lo muy brillante que no se detectó (bordes de estrellas saturadas, trazas) */
                    if (v > sky + 8 * I[i].sig) v = NAN;
                    buf[i][q] = isnan(v) ? NAN : (float)((v - sky) / sky);
                }
            }
            for (size_t q = 0; !err && q < (size_t)ny * tw; q++) {
                int k = 0;
                for (int i = 0; i < n; i++) if (use[i]) { float v = buf[i][q]; if (!isnan(v)) pix[k++] = v; }
                o[(size_t)y0 * tw + q] = k >= minvalid ? (float)pm_median_inplace(pix, (size_t)k) : NAN;
            }
            double frac = 0.4 + 0.5 * ((double)c * th + y0 + ny) / ((double)nc * th);
            if (cb && cb(frac, "fringing", cbd)) { add_msg(msg, len, "cancelado"); err = 1; }
        }
    }

    /* 4. Agujeros, fondo de gran escala y media cero. */
    if (!err) {
        int g = p->fringe_bg > 0 ? p->fringe_bg : (tw < th ? tw : th) / 4;
        if (g < 64) g = 64;
        long holes = 0;
        for (int c = 0; c < nc; c++) {
            float *o = pm_plane(out, c);
            remove_large_scale(o, tw, th, g);
            holes += fill_holes(o, tw, th);
            double s = 0;
            for (size_t q = 0; q < (size_t)tw * th; q++) s += o[q];
            s /= (double)tw * th;
            for (size_t q = 0; q < (size_t)tw * th; q++) o[q] -= (float)s;
        }
        if (holes > 0.02 * (double)tw * th * nc)
            add_msg(msg, len, _("%.1f %% del patrón quedó sin dato (estrellas en el mismo lugar en todas) y se rellenó con los vecinos"),
                    100.0 * holes / ((double)tw * th * nc));
        PmStats st;
        pm_stats_image(out, cg, &st);
        double lo = pm_percentile(out, cg, 5), hi = pm_percentile(out, cg, 95);
        add_msg(msg, len, _("amplitud de las franjas (5 %%–95 %%): %.2f %% del cielo; fondo quitado en celdas de %d px"), 100 * (hi - lo), g);
    }

    if (!err) {
        pm_header_free(out->hdr);
        out->hdr = pm_header_copy(F[0].hdr);
        pm_header_set_str(out->hdr, "IMAGETYP", "Master Fringe", "patron de franjas (fraccion del cielo)");
        pm_header_set_int(out->hdr, "NCOMBINE", nuse, "imagenes combinadas");
        pm_header_set_double(out->hdr, "FRSHIFT", p->fringe_shift, "corrimiento minimo entre imagenes (FWHM)");
        pm_header_set_double(out->hdr, "FRMASK", p->fringe_mask, "radio de la mascara de estrellas (FWHM)");
        for (const char *const *k = (const char *const[]){ "BIASSEC", "TRIMSEC", "DATASEC", "EXPTIME", "EXPOSURE", NULL }; *k; k++) {
            int j = pm_header_find(out->hdr, *k);
            if (j >= 0) pm_header_delete(out->hdr, j);
        }
        char h[200];
        snprintf(h, sizeof h, "Photometria: patron de franjas de %d de %d imagenes, mediana de (I-cielo)/cielo", nuse, n);
        pm_header_add_history(out->hdr, h);
        pm_header_add_history(out->hdr, "  estrellas enmascaradas; sin el fondo de gran escala; media 0");
        for (int i = 0; i < n && i < 60; i++) {
            if (!use[i]) continue;
            snprintf(h, sizeof h, "  %s (cielo %.1f, FWHM %.2f)", F[i].name, I[i].sky, I[i].fwhm);
            pm_header_add_history(out->hdr, h);
        }
        out->src_bitpix = -32;
        out->modified = 1;
        pm_image_free(m->fringe);
        m->fringe = out;
        snprintf(m->fringe_filter, sizeof m->fringe_filter, "%s", F[0].filter);
        m->fringe_used = nuse;
        m->fringe_total = n;
        pm_fringe_prepare(m);
        out = NULL;
        if (m->nfringe_pairs < 10) add_msg(msg, len, _("atención: el patrón tiene pocos pares de control (%d); ¿hay franjas en estas imágenes?"), m->nfringe_pairs);
    }
    pm_image_free(out);
    for (int i = 0; i < n; i++) { free(buf ? buf[i] : NULL); free(I[i].st); }
    free(buf); free(pix); free(use); free(sx); free(sy); free(I);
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
    int fringe = m->fringe && p->fringe_apply;
    if (!m->bias && !m->dark && !m->flat && !fringe && p->os_mode == PM_OS_OFF) {
        add_msg(msg, len, _("no hay nada para aplicar: armá al menos un master o activá el overscan"));
        return -1;
    }
    Frame F;
    PmCalSrc s = { NULL, raw };
    if (frame_open(&F, &s, msg, len)) return -1;
    if (frame_prepare(&F, p, msg, len)) { frame_close(&F); return -1; }
    int tw = F.tw, th = F.th, nc = F.nchan;
    {
        /* los masters se comparten: se ajustan una vez (la primera imagen que los usa) */
        PmMasters *mm = (PmMasters *)m;
        fit_master(&mm->bias, tw, th, nc, "bias", msg, len);
        fit_master(&mm->dark, tw, th, nc, "dark", msg, len);
        fit_master(&mm->flat, tw, th, nc, "flat", msg, len);
    }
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

    /* Franjas: s·R, con s medida en esta imagen. */
    double fscale[PM_MAX_CHAN] = { 0 }, ferr = NAN;
    int fdone = 0, fnp = 0;
    if (fringe) {
        if (m->fringe->w != tw || m->fringe->h != th) {
            add_msg(msg, len, _("atención: el patrón de franjas mide %d×%d y la imagen %d×%d: no se restó"), m->fringe->w, m->fringe->h, tw, th);
        } else {
            if (m->fringe_filter[0] && F.filter[0] && strcmp(m->fringe_filter, F.filter))
                add_msg(msg, len, _("atención: la imagen es del filtro %s y el patrón de franjas del filtro %s"), F.filter, m->fringe_filter);
            PmMasters mm = *m;
            int own = 0;
            if (!mm.nfringe_pairs) { mm.fringe_pairs = NULL; pm_fringe_prepare(&mm); own = 1; }
            for (int c = 0; c < nc; c++) {
                double e;
                int np;
                double sc = pm_fringe_scale(o, c, &mm, &e, &np);
                if (!isfinite(sc)) continue;
                fscale[c] = sc;
                if (c == (nc == 3 ? 1 : 0)) { ferr = e; fnp = np; }
                float *d = pm_plane(o, c);
                const float *R = pm_plane(m->fringe, m->fringe->nchan == 3 ? c : 0);
                for (size_t q = 0; q < (size_t)tw * th; q++) d[q] -= (float)(sc * R[q]);
                fdone = 1;
            }
            if (own) free(mm.fringe_pairs);
            if (!fdone) add_msg(msg, len, _("atención: no se pudo medir la escala de las franjas (pocos pares de control libres de estrellas): no se restó"));
            else {
                int cg = nc == 3 ? 1 : 0;
                add_msg(msg, len, _("franjas: escala %.4g ± %.2g (%d pares)"), fscale[cg], ferr, fnp);
            }
        }
    }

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
    if (fdone) {
        int cg = nc == 3 ? 1 : 0;
        pm_header_set_double(o->hdr, "FRINGCOR", fscale[cg], "escala del patron de franjas restado");
        pm_header_set_double(o->hdr, "FRINGERR", ferr, "error de la escala");
    }
    snprintf(h, sizeof h, "Photometria: calibrada%s%s%s%s%s", p->os_mode ? " overscan" : "", m->bias ? " bias" : "",
             m->dark ? " dark" : "", m->flat ? " flat" : "", fdone ? " fringing" : "");
    pm_header_add_history(o->hdr, h);
    pm_header_add_history(o->hdr, "  (L - B - D*t/t_dark) / F, F normalizado a 1");
    if (fdone) pm_header_add_history(o->hdr, "  - s*R: patron de franjas R escalado (pares de control, Snodgrass y Carry 2013)");
    o->src_bitpix = -32;
    o->modified = 1;
    frame_close(&F);
    *out = o;
    return 0;
}
