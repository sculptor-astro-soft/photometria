/* Photometria — gráfico XY simple con Cairo (cortes, perfiles, curvas).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_PLOT_H
#define PM_PLOT_H

#include <gtk/gtk.h>

#define PM_PLOT_SERIES 32

typedef enum { PM_PLOT_LINE = 0, PM_PLOT_POINTS, PM_PLOT_STEPS, PM_PLOT_CROSSES, PM_PLOT_LINEPOINTS } PmPlotStyle;

typedef struct {
    double *x, *y;
    int     n;
    PmPlotStyle style;
    double  r, g, b;
    char    label[64];
    double *e;        /* barras de error en y (NULL = sin barras) */
    int    *id;       /* identificador de cada punto (NULL = el índice) */
    double  size;     /* lado del punto en px (0 = 3) */
    char    tag[32];  /* nombre escrito junto a la serie, a la derecha (en vez de la leyenda) */
    double  tag_y;
} PmPlotSeries;

typedef struct {
    GtkWidget *area;
    PmPlotSeries   s[PM_PLOT_SERIES];
    char       xlabel[64], ylabel[64];
    double     xmin, xmax, ymin, ymax;   /* NaN = automático */
    double     cursor_x;                 /* línea vertical (NaN = ninguna) */
    int        yinvert;                  /* magnitudes: más brillante arriba */
    /* Clic sobre el gráfico: coordenadas de datos. */
    void     (*on_click)(double x, double y, void *data);
    void      *click_data;
    double     map[8];                   /* x0, x1, y0, y1, L, T, pw, ph del último dibujo */
    /* Opcional (todo en cero = el gráfico simple de siempre). */
    int        interactive;              /* arrastrar = zoom de caja, doble clic = ajustar, lectura del punto bajo el cursor */
    int        show_err;                 /* dibujar las barras de error */
    int        no_legend;
    char       title[96];
    char       note[400];                /* texto chico arriba a la izquierda (estadística) */
    /* Clic sobre un punto: serie e identificador del punto más cercano (con interactive). */
    void     (*on_pick)(int series, int id, void *data);
    /* Texto de la lectura del punto bajo el cursor; si es NULL, «etiqueta  x  y». */
    void     (*hover_text)(int series, int id, double x, double y, char *buf, size_t n, void *data);
    int        hs, hi;                   /* punto bajo el cursor (−1 = ninguno) */
    int        drag;
    double     dx0, dy0, dx1, dy1;
    double     cur_mark_x, cur_mark_y;   /* punto destacado (el cuadro mostrado); NaN = ninguno */
    void     (*on_zoom)(void *data);     /* el usuario cambió el zoom (para enlazar ejes x) */
    /* Botón derecho (con interactive): coordenadas de datos y el evento (para un menú). */
    void     (*on_rclick)(double x, double y, GdkEventButton *ev, void *data);
} PmPlot;

PmPlot *pm_plot_new(int w, int h);
void    pm_plot_clear(PmPlot *p);
void    pm_plot_set(PmPlot *p, int i, const double *x, const double *y, int n, PmPlotStyle st,
                    double r, double g, double b, const char *label);
void    pm_plot_labels(PmPlot *p, const char *xl, const char *yl);
void    pm_plot_redraw(PmPlot *p);
void    pm_plot_set_err(PmPlot *p, int i, const double *e);
void    pm_plot_set_ids(PmPlot *p, int i, const int *id);
void    pm_plot_reset_zoom(PmPlot *p);
/* Dibuja el gráfico en cualquier cairo (para componer PNG de varios gráficos). */
void    pm_plot_render(PmPlot *p, cairo_t *cr, int w, int h);
int     pm_plot_save_png(PmPlot *p, const char *path, int w, int h);
int     pm_plot_save_csv(PmPlot *p, const char *path);

/* Diálogo para elegir dónde guardar (PNG o CSV según la extensión). */
void    pm_plot_export_dialog(PmPlot *p, GtkWindow *parent, const char *defname);

#endif
