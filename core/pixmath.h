/* Photometria — operaciones entre imágenes: una cuenta escrita como
 * expresión («(A - B) / norm(C)») que se evalúa píxel a píxel.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Imágenes: letras mayúsculas A … Z. Constantes: números, pi, e.
 * Coordenadas: x, y (píxel FITS, desde 1), w, h (tamaño).
 * Operadores: + − * / % ^ (o **), comparaciones < > <= >= == != (dan 1 o 0),
 * && || ! y paréntesis.
 * Funciones de cada píxel: abs sqrt exp log (natural) log10 sin cos tan
 * asin acos atan sinh cosh tanh floor ceil round sign; pow atan2 hypot;
 * min(a, b) max(a, b); clip(v, lo, hi); iif(cond, a, b).
 * Funciones de toda la imagen (dan un número por canal): mean median std
 * sum min(X) max(X) bg (fondo del cielo) noise (σ del fondo);
 * norm(X) = (X − min)/(max − min).
 *
 * Una imagen de un canal en una cuenta con imágenes color se usa igual en
 * los tres canales. Se evalúa por tramos: la memoria extra es chica salvo
 * en median, bg y noise (un plano por función). */
#ifndef PM_PIXMATH_H
#define PM_PIXMATH_H

#include <stddef.h>
#include "image.h"

typedef struct PmExpr PmExpr;

/* NULL si no se entiende (el mensaje dice dónde). */
PmExpr *pm_expr_parse(const char *s, char *err, size_t len);
void    pm_expr_free(PmExpr *e);

/* Letras usadas: bit k = letra 'A' + k. */
unsigned pm_expr_images(const PmExpr *e);

/* imgs[k] es la imagen de la letra 'A' + k (NULL si no hay). Todas las
 * usadas deben tener el mismo tamaño. Devuelve una imagen nueva o NULL. */
PmImage *pm_expr_eval(PmExpr *e, PmImage *const imgs[26], char *err, size_t len);

/* Atajo: parsear y evaluar. */
PmImage *pm_pixmath(const char *expr, PmImage *const imgs[26], char *err, size_t len);

#endif
