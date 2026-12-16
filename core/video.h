/* Photometria — videos y secuencias de cuadros, leídos de a un cuadro (copiado de Planetographia).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Un video planetario tiene miles de cuadros y nunca se carga entero: se abre, se lee la cabecera
 * y la tabla de dónde empieza cada cuadro, y después se pide el cuadro que haga falta.
 *
 *   SER   el formato de las cámaras planetarias (FireCapture, SharpCap, oaCapture…): mono, Bayer
 *         o RGB, 8 o 16 bits, también de más de 4 GB. Los tiempos de cada cuadro, si están.
 *   AVI   sin comprimir: 8 bits gris (con paleta, Y800, GREY) o 24 bits BGR; también los AVI de
 *         más de 1 GB (OpenDML, con segmentos AVIX).
 *   Secuencia  una lista de imágenes (BMP y FITS aquí; la ventana agrega PNG, TIFF y JPG).
 *
 * Los cuadros salen en float, por planos (como PmImage), con los valores del archivo
 * (0–255 u 0–65535). Un cuadro Bayer sale en color si se pide el debayer, o crudo si no.
 */
#ifndef PG_VIDEO_H
#define PG_VIDEO_H

#include <stddef.h>
#include <stdint.h>
#include "image.h"

typedef enum { PG_SRC_SER = 0, PG_SRC_AVI, PG_SRC_SEQ } PgSourceKind;

/* Disposición de los colores: mono, un mosaico de Bayer (cuál es el primer cuadrado de 2×2) o RGB. */
typedef enum {
    PG_CFA_MONO = 0,
    PG_CFA_RGGB, PG_CFA_GRBG, PG_CFA_GBRG, PG_CFA_BGGR,
    PG_CFA_RGB
} PgCfa;

/* Una imagen de una secuencia en un formato que no lee el núcleo (PNG, TIFF, JPG): la ventana
 * registra una función que la lee. Devuelve 0 o un código PM_ERR_*. */
typedef int (*PgImageLoader)(const char *path, PmImage **out, char *msg, size_t msglen);
void pg_video_set_loader(PgImageLoader fn);

typedef struct PgVideo PgVideo;

/* Abre un SER, un AVI, una imagen suelta (que arrastra a las de la misma carpeta con el mismo
 * nombre salvo el número) o un archivo .txt con una lista de imágenes. NULL y msg si no se puede. */
PgVideo *pg_video_open(const char *path, char *msg, size_t msglen);
/* Una secuencia con estas imágenes, en este orden. */
PgVideo *pg_video_open_list(char **paths, int n, char *msg, size_t msglen);
void     pg_video_close(PgVideo *v);

PgSourceKind pg_video_kind(const PgVideo *v);
const char  *pg_video_path(const PgVideo *v);
int    pg_video_frames(const PgVideo *v);
int    pg_video_width(const PgVideo *v);
int    pg_video_height(const PgVideo *v);
int    pg_video_bits(const PgVideo *v);        /* 8 o 16 (u otro para FITS) */
double pg_video_max(const PgVideo *v);         /* 255, 65535… el valor más alto posible */
PgCfa  pg_video_cfa(const PgVideo *v);
/* Cambia el mosaico (algunas cámaras graban mal el ColorID, o lo graban mono siendo color). */
void   pg_video_set_cfa(PgVideo *v, PgCfa cfa);
/* Debayer al leer (por defecto sí, si el video es Bayer). */
void   pg_video_set_debayer(PgVideo *v, int on);
int    pg_video_debayer(const PgVideo *v);
/* Canales de los cuadros que entrega pg_video_read: 1 o 3. */
int    pg_video_channels(const PgVideo *v);
/* Cuadros por segundo, si se conocen (0 si no). */
double pg_video_fps(const PgVideo *v);
/* Instante del cuadro (día juliano UTC), si el archivo lo trae; NAN si no. */
double pg_video_frame_jd(const PgVideo *v, int i);
/* Día juliano UTC del inicio de la captura según la cabecera (NAN si no). */
double pg_video_start_jd(const PgVideo *v);
/* Observador, instrumento y telescopio de la cabecera del SER ("" si no). */
const char *pg_video_observer(const PgVideo *v);
const char *pg_video_instrument(const PgVideo *v);
const char *pg_video_telescope(const PgVideo *v);
/* Descripción corta para la barra de estado: "SER 640×480 RGGB 8 bits, 4200 cuadros". */
void   pg_video_describe(const PgVideo *v, char *out, size_t n);

/* Lee el cuadro i en out (w·h·canales floats, por planos). 0 o un código PM_ERR_*. */
int pg_video_read(PgVideo *v, int i, float *out, char *msg, size_t msglen);
/* El cuadro i en un PmImage nuevo. */
PmImage *pg_video_read_image(PgVideo *v, int i, char *msg, size_t msglen);

/* Nombre del mosaico ("RGGB", "mono", "RGB"…) y su lectura desde texto (−1 si no se reconoce). */
const char *pg_cfa_name(PgCfa c);
int         pg_cfa_parse(const char *s);

/* Debayer bilineal: raw (w·h) → out (3 planos w·h). */
void pg_debayer_bilinear(const float *raw, int w, int h, PgCfa cfa, float *out);

/* Escritura de un SER (para las pruebas y para guardar un recorte del video).
 * cfa: MONO, Bayer o RGB; bits 8 o 16. Los cuadros se agregan uno por uno con pg_ser_add,
 * con planos float (1 o 3 según cfa) que se redondean y recortan al rango. */
typedef struct PgSerWriter PgSerWriter;
PgSerWriter *pg_ser_create(const char *path, int w, int h, PgCfa cfa, int bits, const char *observer,
                           const char *instrument, const char *telescope, char *msg, size_t msglen);
int  pg_ser_add(PgSerWriter *s, const float *frame, double jd);
int  pg_ser_finish(PgSerWriter *s);   /* escribe la cuenta y los tiempos; 0 si todo bien */

#endif
