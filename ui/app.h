/* Photometria — estado de la aplicación (interfaz GTK2).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_APP_H
#define PM_APP_H

#include <gtk/gtk.h>

#include "../core/image.h"
#include "../core/phot.h"
#include "../core/stats.h"
#include "../core/stretch.h"

#define PM_VERSION "0.1"

/* Una imagen cargada. Varias ventanas pueden mostrar la misma. */
typedef struct {
    PmImage *img;
    PmStats  stats;        /* del canal de referencia, al abrir */
    int      nviews;
    char    *kind;         /* Light, Dark, Flat, Bias, Master */
} PmDoc;

/* Una ventana interna de la mesa. */
typedef struct PmWin {
    PmDoc     *doc;
    GtkWidget *frame;      /* GtkEventBox con ventana propia (para elevarla) */
    GtkWidget *title;      /* barra de título */
    GtkWidget *title_lbl;
    GtkWidget *area;       /* lienzo */
    GtkWidget *body;       /* lo que se oculta al enrollar */
    PmView     view;
    PmDisplay  disp;
    PmLut      lut;
    int        lut_ok;
    int        x, y, w, h;           /* geometría en la mesa */
    int        rx, ry, rw, rh;       /* geometría antes de maximizar */
    int        maximized, shaded;
    double     cur_x, cur_y;         /* cursor en coordenadas de imagen */
    int        cur_in;
    int        has_mark;             /* medición fijada */
    PmPhotResult mark;
    int        fitted;               /* ya se ajustó el zoom al tamaño */
    int        user_zoom;            /* el usuario cambió zoom o encuadre */
    GtkWidget *info_lbl;             /* renglón de abajo: zoom y tamaño */
    unsigned char *buf;              /* imagen ya dibujada (RGB) */
    int        bw, bh, dirty;
    int        drag, drag_moved;     /* paneo con el mouse */
    double     drag_x, drag_y;
} PmWin;

typedef struct {
    GtkWidget *window, *menubar, *toolbar;
    GtkUIManager *ui;
    GtkActionGroup *actions;
    GtkWidget *mesa;               /* GtkLayout con las ventanas internas */
    GtkWidget *session;            /* lista de la izquierda */
    GtkTreeStore *session_store;
    GtkWidget *notebook;           /* pestañas de la derecha */
    GtkWidget *status[3];
    GtkWidget *log_view;
    GtkListStore *phot_store;
    GtkWidget *right_panel, *left_panel;

    GList  *docs;                  /* PmDoc* */
    GList  *wins;                  /* PmWin*, el último es el de arriba */
    PmWin  *active;

    PmPhotParams phot;             /* radios y modelo de ruido */
    int    night, theme, fullscreen;
    int    link_views;             /* mover y acercar todas juntas */
    int    apply_all;              /* histograma igual en todas */
    int    apply_relative;         /* en unidades de fondo y σ */
    int    next_cascade;

    char   datadir[512];
    char **rc_default;
    char   last_dir[1024];
} App;

extern App A;

/* app.c */
void pm_app_build(void);
void pm_status(int line, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
void pm_message(GtkMessageType type, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
void pm_open_file(const char *path);
void pm_session_refresh(void);
void pm_active_changed(void);
void pm_phot_add_row(PmWin *w, const PmPhotResult *r);
void pm_apply_theme(void);
int  pm_typing(void);

/* mdi.c */
PmWin *pm_win_new(PmDoc *doc);
void   pm_win_close(PmWin *w);
void   pm_win_activate(PmWin *w);
void   pm_win_set_title(PmWin *w);
void   pm_mdi_cascade(void);
void   pm_mdi_tile(int mode);      /* 0 grilla, 1 horizontal, 2 vertical */
void   pm_mdi_maximize(PmWin *w, int on);
void   pm_mdi_next(int dir);
void   pm_mdi_place(PmWin *w);

/* view.c */
GtkWidget *pm_view_area_new(PmWin *w);
void   pm_view_redraw(PmWin *w);
void   pm_view_fit(PmWin *w);
void   pm_view_zoom(PmWin *w, double factor, double sx, double sy);
void   pm_view_set_zoom(PmWin *w, double zoom);
void   pm_view_pan(PmWin *w, double dx, double dy);
void   pm_view_sync_from(PmWin *src);
void   pm_view_measure_at_cursor(PmWin *w);
void   pm_win_lut(PmWin *w);
void   pm_win_auto_stretch(PmWin *w, PmPreset p);

/* histo.c */
GtkWidget *pm_histo_new(void);
void   pm_histo_update(void);       /* cambió la ventana activa o su imagen */
void   pm_histo_reset(void);        /* además vuelve a centrar el rango del gráfico */
void   pm_histo_refresh_values(void);
void   pm_histo_apply_preset(int preset);
void   pm_histo_spread(PmWin *src); /* aplicar a todas si corresponde */

/* mirilla.c */
GtkWidget *pm_mirilla_new(void);
void   pm_mirilla_update(PmWin *w);
void   pm_mirilla_params_changed(void);

/* headedit.c */
GtkWidget *pm_headedit_new(void);
void   pm_headedit_load(PmWin *w);

/* export.c */
int    pm_export_view(PmWin *w, const char *path, char *msg, size_t len);

/* cli.c */
int    pm_cli_wants(int argc, char **argv);
int    pm_cli_run(int argc, char **argv);

#endif
