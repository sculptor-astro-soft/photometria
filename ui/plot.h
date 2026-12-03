/* Photometria — gráfico XY simple con Cairo (cortes, perfiles, curvas).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_PLOT_H
#define PM_PLOT_H

#include <gtk/gtk.h>

#define PM_PLOT_SERIES 4

typedef enum { PM_PLOT_LINE = 0, PM_PLOT_POINTS, PM_PLOT_STEPS } PmPlotStyle;

typedef struct {
    double *x, *y;
    int     n;
    PmPlotStyle style;
    double  r, g, b;
    char    label[64];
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
} PmPlot;

PmPlot *pm_plot_new(int w, int h);
void    pm_plot_clear(PmPlot *p);
void    pm_plot_set(PmPlot *p, int i, const double *x, const double *y, int n, PmPlotStyle st,
                    double r, double g, double b, const char *label);
void    pm_plot_labels(PmPlot *p, const char *xl, const char *yl);
void    pm_plot_redraw(PmPlot *p);
int     pm_plot_save_png(PmPlot *p, const char *path, int w, int h);
int     pm_plot_save_csv(PmPlot *p, const char *path);

/* Diálogo para elegir dónde guardar (PNG o CSV según la extensión). */
void    pm_plot_export_dialog(PmPlot *p, GtkWindow *parent, const char *defname);

#endif
