/* Photometria — operaciones entre imágenes (ver pixmath.h).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "pixmath.h"
#include "stats.h"
#include "gettext.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHUNK 16384

enum { N_NUM, N_VAR, N_X, N_Y, N_W, N_H, N_NEG, N_NOT, N_BIN, N_FN, N_RED };
enum { B_ADD, B_SUB, B_MUL, B_DIV, B_MOD, B_POW, B_LT, B_GT, B_LE, B_GE, B_EQ, B_NE, B_AND, B_OR };
enum { F_ABS, F_SQRT, F_EXP, F_LOG, F_LOG10, F_SIN, F_COS, F_TAN, F_ASIN, F_ACOS, F_ATAN, F_SINH, F_COSH,
       F_TANH, F_FLOOR, F_CEIL, F_ROUND, F_SIGN, F_POW, F_ATAN2, F_HYPOT, F_MIN2, F_MAX2, F_CLIP, F_IIF };
enum { R_MEAN, R_MEDIAN, R_STD, R_SUM, R_MIN, R_MAX, R_BG, R_NOISE, R_NORM };

typedef struct Node {
    int kind, op, nargs;
    double val;
    struct Node *a[3];
    float *buf;              /* CHUNK valores */
    double red[3][2];        /* reducciones por canal: valor (y máximo para norm) */
} Node;

struct PmExpr {
    Node *root;
    unsigned used;
};

/* ---------- análisis ---------- */

typedef struct { const char *s, *p; char *err; size_t len; int bad; unsigned used; } P;

static Node *node(int kind)
{
    Node *n = calloc(1, sizeof *n);
    if (n) n->kind = kind;
    return n;
}

static void free_node(Node *n)
{
    if (!n) return;
    for (int i = 0; i < 3; i++) free_node(n->a[i]);
    free(n->buf);
    free(n);
}

static void fail(P *p, const char *msg)
{
    if (p->bad) return;
    p->bad = 1;
    snprintf(p->err, p->len, _("%s (posición %d)"), msg, (int)(p->p - p->s) + 1);
}

static void ws(P *p)
{
    for (;;) {
        while (isspace((unsigned char)*p->p)) p->p++;
        /* signos tipográficos que llegan al copiar y pegar */
        if (!strncmp(p->p, "\xe2\x88\x92", 3)) return;   /* − */
        return;
    }
}

static int eat(P *p, const char *t)
{
    ws(p);
    size_t n = strlen(t);
    if (strncmp(p->p, t, n)) return 0;
    p->p += n;
    return 1;
}

static Node *expr(P *p);

static Node *bin(int op, Node *l, Node *r)
{
    Node *n = node(N_BIN);
    if (!n) { free_node(l); free_node(r); return NULL; }
    n->op = op; n->a[0] = l; n->a[1] = r; n->nargs = 2;
    return n;
}

static const struct { const char *name; int kind, op, nargs; } fns[] = {
    { "abs", N_FN, F_ABS, 1 }, { "sqrt", N_FN, F_SQRT, 1 }, { "exp", N_FN, F_EXP, 1 }, { "log", N_FN, F_LOG, 1 },
    { "ln", N_FN, F_LOG, 1 }, { "log10", N_FN, F_LOG10, 1 }, { "sin", N_FN, F_SIN, 1 }, { "cos", N_FN, F_COS, 1 },
    { "tan", N_FN, F_TAN, 1 }, { "asin", N_FN, F_ASIN, 1 }, { "acos", N_FN, F_ACOS, 1 }, { "atan", N_FN, F_ATAN, 1 },
    { "sinh", N_FN, F_SINH, 1 }, { "cosh", N_FN, F_COSH, 1 }, { "tanh", N_FN, F_TANH, 1 }, { "floor", N_FN, F_FLOOR, 1 },
    { "ceil", N_FN, F_CEIL, 1 }, { "round", N_FN, F_ROUND, 1 }, { "sign", N_FN, F_SIGN, 1 },
    { "pow", N_FN, F_POW, 2 }, { "atan2", N_FN, F_ATAN2, 2 }, { "hypot", N_FN, F_HYPOT, 2 },
    { "min", N_FN, F_MIN2, 2 }, { "max", N_FN, F_MAX2, 2 }, { "clip", N_FN, F_CLIP, 3 }, { "iif", N_FN, F_IIF, 3 },
    { "mean", N_RED, R_MEAN, 1 }, { "median", N_RED, R_MEDIAN, 1 }, { "std", N_RED, R_STD, 1 }, { "sum", N_RED, R_SUM, 1 },
    { "min", N_RED, R_MIN, 1 }, { "max", N_RED, R_MAX, 1 }, { "bg", N_RED, R_BG, 1 }, { "noise", N_RED, R_NOISE, 1 },
    { "norm", N_RED, R_NORM, 1 },
};

static Node *primary(P *p)
{
    ws(p);
    const char *c = p->p;
    if (*c == '(') {
        p->p++;
        Node *n = expr(p);
        if (!eat(p, ")")) { fail(p, _("Falta cerrar un paréntesis")); free_node(n); return NULL; }
        return n;
    }
    if (isdigit((unsigned char)*c) || (*c == '.' && isdigit((unsigned char)c[1]))) {
        char *e;
        double v = strtod(c, &e);
        p->p = e;
        Node *n = node(N_NUM);
        if (n) n->val = v;
        return n;
    }
    if (isalpha((unsigned char)*c) || *c == '_') {
        char id[24];
        int k = 0;
        while ((isalnum((unsigned char)*p->p) || *p->p == '_') && k < 23) id[k++] = *p->p++;
        id[k] = '\0';
        ws(p);
        if (*p->p == '(') {
            p->p++;
            Node *args[3] = { 0 };
            int na = 0;
            ws(p);
            if (*p->p != ')')
                for (;;) {
                    if (na == 3) { fail(p, _("Demasiados argumentos")); break; }
                    args[na++] = expr(p);
                    if (p->bad) break;
                    if (eat(p, ",")) continue;
                    break;
                }
            if (!p->bad && !eat(p, ")")) fail(p, _("Falta cerrar el paréntesis de la función"));
            int found = -1, name_ok = 0;
            for (size_t i = 0; i < sizeof fns / sizeof *fns; i++)
                if (!strcmp(fns[i].name, id)) { name_ok = 1; if (fns[i].nargs == na) { found = (int)i; break; } }
            if (!p->bad && found < 0) {
                char m[120];
                if (name_ok) snprintf(m, sizeof m, _("«%s» con %d argumentos no existe"), id, na);
                else snprintf(m, sizeof m, _("Función desconocida «%s»"), id);
                fail(p, m);
            }
            if (p->bad) { for (int i = 0; i < na; i++) free_node(args[i]); return NULL; }
            Node *n = node(fns[found].kind);
            if (!n) { for (int i = 0; i < na; i++) free_node(args[i]); return NULL; }
            n->op = fns[found].op;
            n->nargs = na;
            for (int i = 0; i < na; i++) n->a[i] = args[i];
            return n;
        }
        if (k == 1 && id[0] >= 'A' && id[0] <= 'Z') {
            Node *n = node(N_VAR);
            if (n) n->op = id[0] - 'A';
            p->used |= 1u << (id[0] - 'A');
            return n;
        }
        Node *n = NULL;
        if (!strcmp(id, "pi")) { n = node(N_NUM); if (n) n->val = M_PI; }
        else if (!strcmp(id, "e")) { n = node(N_NUM); if (n) n->val = M_E; }
        else if (!strcmp(id, "x")) n = node(N_X);
        else if (!strcmp(id, "y")) n = node(N_Y);
        else if (!strcmp(id, "w")) n = node(N_W);
        else if (!strcmp(id, "h")) n = node(N_H);
        else {
            char m[120];
            snprintf(m, sizeof m, _("No sé qué es «%s» (las imágenes son letras mayúsculas: A, B, C…)"), id);
            fail(p, m);
        }
        return n;
    }
    if (*c) {
        char m[80];
        snprintf(m, sizeof m, _("Carácter inesperado «%c»"), *c);
        fail(p, m);
    } else fail(p, _("La expresión termina antes de tiempo"));
    return NULL;
}

static Node *unary(P *p);

static Node *power(P *p)
{
    Node *l = primary(p);
    if (!l || p->bad) return l;
    if (eat(p, "**") || eat(p, "^")) {
        Node *r = unary(p);   /* asociativa a derecha: 2^3^2 = 2^9 */
        return bin(B_POW, l, r);
    }
    return l;
}

static Node *unary(P *p)
{
    if (eat(p, "-") || eat(p, "\xe2\x88\x92")) {
        Node *n = node(N_NEG);
        if (n) { n->a[0] = unary(p); n->nargs = 1; }
        return n;
    }
    if (eat(p, "+")) return unary(p);
    if (ws(p), p->p[0] == '!' && p->p[1] != '=') {
        p->p++;
        Node *n = node(N_NOT);
        if (n) { n->a[0] = unary(p); n->nargs = 1; }
        return n;
    }
    return power(p);
}

static Node *mul(P *p)
{
    Node *l = unary(p);
    while (l && !p->bad) {
        ws(p);
        if (p->p[0] == '*' && p->p[1] != '*') { p->p++; l = bin(B_MUL, l, unary(p)); }
        else if (eat(p, "\xc3\x97")) l = bin(B_MUL, l, unary(p));          /* × */
        else if (eat(p, "/") || eat(p, "\xc3\xb7")) l = bin(B_DIV, l, unary(p));   /* ÷ */
        else if (eat(p, "%")) l = bin(B_MOD, l, unary(p));
        else break;
    }
    return l;
}

static Node *add(P *p)
{
    Node *l = mul(p);
    while (l && !p->bad) {
        if (eat(p, "+")) l = bin(B_ADD, l, mul(p));
        else if (eat(p, "-") || eat(p, "\xe2\x88\x92")) l = bin(B_SUB, l, mul(p));
        else break;
    }
    return l;
}

static Node *cmp(P *p)
{
    Node *l = add(p);
    if (!l || p->bad) return l;
    static const struct { const char *t; int op; } ops[] = {
        { "<=", B_LE }, { ">=", B_GE }, { "==", B_EQ }, { "!=", B_NE }, { "<", B_LT }, { ">", B_GT } };
    for (size_t i = 0; i < 6; i++) if (eat(p, ops[i].t)) return bin(ops[i].op, l, add(p));
    return l;
}

static Node *land(P *p)
{
    Node *l = cmp(p);
    while (l && !p->bad && eat(p, "&&")) l = bin(B_AND, l, cmp(p));
    return l;
}

static Node *expr(P *p)
{
    Node *l = land(p);
    while (l && !p->bad && eat(p, "||")) l = bin(B_OR, l, land(p));
    return l;
}

static int alloc_bufs(Node *n)
{
    if (!n) return 0;
    n->buf = malloc(sizeof(float) * CHUNK);
    if (!n->buf) return -1;
    for (int i = 0; i < 3; i++) if (n->a[i] && alloc_bufs(n->a[i])) return -1;
    return 0;
}

static int complete(Node *n)
{
    if (!n) return 0;
    for (int i = 0; i < n->nargs; i++) if (!complete(n->a[i])) return 0;
    return 1;
}

PmExpr *pm_expr_parse(const char *s, char *err, size_t len)
{
    P p = { s, s, err, len, 0, 0 };
    if (err && len) err[0] = '\0';
    Node *root = expr(&p);
    ws(&p);
    if (!p.bad && *p.p) fail(&p, _("Sobra texto al final"));
    if (!p.bad && (!root || !complete(root))) fail(&p, _("Expresión incompleta"));
    if (p.bad) { free_node(root); return NULL; }
    PmExpr *e = calloc(1, sizeof *e);
    if (!e || alloc_bufs(root)) {
        free(e);
        free_node(root);
        snprintf(err, len, "%s", _("Sin memoria."));
        return NULL;
    }
    e->root = root;
    e->used = p.used;
    return e;
}

void pm_expr_free(PmExpr *e)
{
    if (!e) return;
    free_node(e->root);
    free(e);
}

unsigned pm_expr_images(const PmExpr *e) { return e ? e->used : 0; }

/* ---------- evaluación ---------- */

typedef struct {
    PmImage *const *imgs;
    int w, h, c;
} Ctx;

static void eval(Node *n, const Ctx *k, size_t off, int cnt)
{
    float *o = n->buf;
    for (int i = 0; i < n->nargs; i++) if (n->kind != N_RED) eval(n->a[i], k, off, cnt);
    const float *a = n->a[0] ? n->a[0]->buf : NULL, *b = n->a[1] ? n->a[1]->buf : NULL, *c = n->a[2] ? n->a[2]->buf : NULL;
    switch (n->kind) {
    case N_NUM: for (int i = 0; i < cnt; i++) o[i] = (float)n->val; break;
    case N_VAR: {
        const PmImage *im = k->imgs[n->op];
        const float *src = pm_plane(im, im->nchan == 3 ? k->c : 0) + off;
        memcpy(o, src, sizeof(float) * (size_t)cnt);
        break; }
    case N_X: for (int i = 0; i < cnt; i++) o[i] = (float)((off + i) % (size_t)k->w + 1); break;
    case N_Y: for (int i = 0; i < cnt; i++) o[i] = (float)((off + i) / (size_t)k->w + 1); break;
    case N_W: for (int i = 0; i < cnt; i++) o[i] = (float)k->w; break;
    case N_H: for (int i = 0; i < cnt; i++) o[i] = (float)k->h; break;
    case N_NEG: for (int i = 0; i < cnt; i++) o[i] = -a[i]; break;
    case N_NOT: for (int i = 0; i < cnt; i++) o[i] = isnan(a[i]) ? NAN : (float)(a[i] == 0); break;
    case N_BIN:
        for (int i = 0; i < cnt; i++) {
            double x = a[i], y = b[i], r;
            switch (n->op) {
            case B_ADD: r = x + y; break;
            case B_SUB: r = x - y; break;
            case B_MUL: r = x * y; break;
            case B_DIV: r = y != 0 ? x / y : NAN; break;   /* dividir por cero: sin dato */
            case B_MOD: r = y != 0 ? fmod(x, y) : NAN; break;
            case B_POW: r = pow(x, y); break;
            case B_LT: r = x < y; break;
            case B_GT: r = x > y; break;
            case B_LE: r = x <= y; break;
            case B_GE: r = x >= y; break;
            case B_EQ: r = x == y; break;
            case B_NE: r = x != y; break;
            case B_AND: r = x != 0 && y != 0; break;
            default: r = x != 0 || y != 0; break;
            }
            if (n->op >= B_LT && (isnan(x) || isnan(y))) r = NAN;
            o[i] = (float)r;
        }
        break;
    case N_FN:
        for (int i = 0; i < cnt; i++) {
            double x = a[i], r;
            switch (n->op) {
            case F_ABS: r = fabs(x); break;
            case F_SQRT: r = x >= 0 ? sqrt(x) : NAN; break;
            case F_EXP: r = exp(x); break;
            case F_LOG: r = x > 0 ? log(x) : NAN; break;
            case F_LOG10: r = x > 0 ? log10(x) : NAN; break;
            case F_SIN: r = sin(x); break;
            case F_COS: r = cos(x); break;
            case F_TAN: r = tan(x); break;
            case F_ASIN: r = asin(x); break;
            case F_ACOS: r = acos(x); break;
            case F_ATAN: r = atan(x); break;
            case F_SINH: r = sinh(x); break;
            case F_COSH: r = cosh(x); break;
            case F_TANH: r = tanh(x); break;
            case F_FLOOR: r = floor(x); break;
            case F_CEIL: r = ceil(x); break;
            case F_ROUND: r = round(x); break;
            case F_SIGN: r = x > 0 ? 1 : x < 0 ? -1 : x; break;
            case F_POW: r = pow(x, b[i]); break;
            case F_ATAN2: r = atan2(x, b[i]); break;
            case F_HYPOT: r = hypot(x, b[i]); break;
            case F_MIN2: r = isnan(x) || isnan(b[i]) ? NAN : fmin(x, b[i]); break;
            case F_MAX2: r = isnan(x) || isnan(b[i]) ? NAN : fmax(x, b[i]); break;
            case F_CLIP: r = isnan(x) ? NAN : fmin(fmax(x, b[i]), c[i]); break;
            default: r = isnan(x) ? NAN : (x != 0 ? b[i] : c[i]); break;
            }
            o[i] = (float)r;
        }
        break;
    case N_RED:
        if (n->op == R_NORM) {
            eval(n->a[0], k, off, cnt);
            double lo = n->red[k->c][0], span = n->red[k->c][1] - lo;
            for (int i = 0; i < cnt; i++) o[i] = span > 0 ? (float)((a[i] - lo) / span) : NAN;
        } else for (int i = 0; i < cnt; i++) o[i] = (float)n->red[k->c][0];
        break;
    }
}

/* Las funciones de toda la imagen se calculan antes, de adentro hacia afuera. */
static int reduce(Node *n, const Ctx *k, char *err, size_t len)
{
    for (int i = 0; i < n->nargs; i++) if (reduce(n->a[i], k, err, len)) return -1;
    if (n->kind != N_RED) return 0;
    size_t np = (size_t)k->w * k->h;
    PmImage tmp = { k->w, k->h, 1, malloc(sizeof(float) * np), NULL, NULL, 0, 0 };
    if (!tmp.data) { snprintf(err, len, "%s", _("Sin memoria.")); return -1; }
    for (size_t off = 0; off < np; off += CHUNK) {
        int cnt = (int)(np - off < CHUNK ? np - off : CHUNK);
        eval(n->a[0], k, off, cnt);
        memcpy(tmp.data + off, n->a[0]->buf, sizeof(float) * (size_t)cnt);
    }
    PmStats st;
    double v = NAN, v2 = NAN;
    if (pm_stats_image(&tmp, 0, &st) == 0) {
        switch (n->op) {
        case R_MEAN: v = st.mean; break;
        case R_MEDIAN: v = st.median; break;
        case R_STD: v = st.sigma; break;
        case R_SUM: v = st.mean * (double)st.n; break;
        case R_MIN: v = st.min; break;
        case R_MAX: v = st.max; break;
        case R_BG: v = st.bg; break;
        case R_NOISE: v = st.bg_sigma; break;
        default: v = st.min; v2 = st.max; break;
        }
    }
    free(tmp.data);
    n->red[k->c][0] = v;
    n->red[k->c][1] = v2;
    return 0;
}

PmImage *pm_expr_eval(PmExpr *e, PmImage *const imgs[26], char *err, size_t len)
{
    if (err && len) err[0] = '\0';
    if (!e) return NULL;
    int w = 0, h = 0, nchan = 1, first = -1;
    for (int i = 0; i < 26; i++) {
        if (!(e->used >> i & 1)) continue;
        if (!imgs[i]) { snprintf(err, len, _("La letra %c no tiene imagen asignada."), 'A' + i); return NULL; }
        if (first < 0) { first = i; w = imgs[i]->w; h = imgs[i]->h; }
        else if (imgs[i]->w != w || imgs[i]->h != h) {
            snprintf(err, len, _("Las imágenes deben tener el mismo tamaño: %c es %d×%d y %c es %d×%d (alinealas o recortalas antes)."),
                     'A' + first, w, h, 'A' + i, imgs[i]->w, imgs[i]->h);
            return NULL;
        }
        if (imgs[i]->nchan == 3) nchan = 3;
    }
    if (first < 0) { snprintf(err, len, "%s", _("La cuenta no usa ninguna imagen (A, B, C…).")); return NULL; }
    PmImage *out = pm_image_new(w, h, nchan);
    if (!out) { snprintf(err, len, "%s", _("Sin memoria.")); return NULL; }
    pm_header_free(out->hdr);
    out->hdr = pm_header_copy(imgs[first]->hdr);
    size_t np = (size_t)w * h;
    for (int c = 0; c < nchan; c++) {
        Ctx k = { imgs, w, h, c };
        if (reduce(e->root, &k, err, len)) { pm_image_free(out); return NULL; }
        float *dst = pm_plane(out, c);
        for (size_t off = 0; off < np; off += CHUNK) {
            int cnt = (int)(np - off < CHUNK ? np - off : CHUNK);
            eval(e->root, &k, off, cnt);
            memcpy(dst + off, e->root->buf, sizeof(float) * (size_t)cnt);
        }
    }
    for (size_t i = 0; i < np * nchan; i++) if (isinf(out->data[i])) out->data[i] = NAN;
    return out;
}

PmImage *pm_pixmath(const char *s, PmImage *const imgs[26], char *err, size_t len)
{
    PmExpr *e = pm_expr_parse(s, err, len);
    if (!e) return NULL;
    PmImage *o = pm_expr_eval(e, imgs, err, len);
    pm_expr_free(e);
    return o;
}
