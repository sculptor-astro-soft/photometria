/* Photometria — estado de la aplicación (interfaz GTK2).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef PM_APP_H
#define PM_APP_H

#include <gtk/gtk.h>

#include "../core/image.h"
#include "../core/phot.h"
#include "../core/stats.h"
#include "../core/stretch.h"
#include "../core/calib.h"

#define PM_VERSION "0.13"

/* Telescopio, cámara y punto cero (ui/config.c). */
typedef struct {
    double focal_mm, aperture_mm, pixel_um;
    double plate_scale;            /* ″/px escrita a mano (0 = calcular) */
    int    binning;
    double gain, rdnoise, saturation;
    int    prefer_header;          /* la cabecera manda sobre la configuración */
    double zp, zp_err;             /* punto cero calibrado */
    int    zp_n;
    char   zp_filter[24];
    double site_lat, site_lon;     /* sitio (grados, longitud este +), NaN si no se sabe */
    /* Observador (para los informes AAVSO y ALCDEF). */
    char   obs_name[81], obs_contact[121], obs_aavso[16], obs_mpc[11];
    /* Rayos cósmicos: el último ajuste de la detección. */
    double cr_sigclip, cr_objlim;
} PmConfig;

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
    /* Estrellas de la última medición de seeing (para marcarlas). */
    int        see_n;
    float     *see_xy;               /* x, y, estado */
    double     see_r;
    /* Línea de corte y rectángulo (coordenadas de imagen). */
    int        has_line;
    double     lx0, ly0, lx1, ly1;
    int        tool;                 /* PM_TOOL_* mientras se arrastra */
    double     tool_ix, tool_iy;     /* donde empezó */
    double     line_off[4];          /* línea al empezar a moverla */
    int        has_rect;
    double     rx0_, ry0_, rx1_, ry1_;
    /* Región de estadística (arrastrar con el botón izquierdo). */
    int        has_srect;
    double     sx0, sy0, sx1, sy1;
    /* Isofotas sobre la imagen. */
    struct PmContours *iso;
    int        iso_nl;
} PmWin;

enum { PM_TOOL_NONE = 0, PM_TOOL_LINE_NEW, PM_TOOL_LINE_P0, PM_TOOL_LINE_P1, PM_TOOL_LINE_MOVE,
       PM_TOOL_RECT, PM_TOOL_MENU, PM_TOOL_STATS };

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
    PmConfig cfg;
    int    image_only;             /* imagen a pantalla completa */
    int    night, theme, fullscreen;
    int    blink_ms, blink_speed;     /* intervalo a 1× y velocidad (índice) */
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
void   pm_icons_init(void);
int  pm_typing(void);
/* Funciones experimentales (Afρ, speckle, cúmulos, mínimos y O−C): apagadas en la versión alfa.
 * Se prenden compilando con «make EXPERIMENTAL=1» o, sin recompilar, con la variable de entorno
 * PHOTOMETRIA_EXPERIMENTAL=1. Ver ui/app.c. */
int  pm_experimental(void);

/* mdi.c */
PmWin *pm_win_new(PmDoc *doc);
void   pm_win_close(PmWin *w);
void   pm_doc_close(PmDoc *doc, int force);   /* todas sus ventanas; force: sin preguntar */
void   pm_win_activate(PmWin *w);
void   pm_win_set_title(PmWin *w);
void   pm_win_set_shaded(PmWin *w, int on);
void   pm_win_apply_geometry(PmWin *w);
#define PM_BLINK_NSPEEDS 4
void   pm_blink_start(void);
void   pm_blink_stop(void);
void   pm_blink_toggle(void);
int    pm_blink_running(void);
int    pm_blink_speed_factor(void);
void   pm_blink_set_speed(int i);
void   pm_blink_action(GtkToggleAction *t);
GtkToolItem *pm_blink_speed_item(void);
void   pm_blink_interval_dialog(void);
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
void   pm_histo_set_cmap(int k);     /* falso color de la activa */

/* mirilla.c */
GtkWidget *pm_mirilla_new(void);
GtkWidget *pm_region_new(void);
void       pm_region_show(PmWin *w);   /* NULL o sin región: limpia */
void   pm_mirilla_update(PmWin *w);
void   pm_mirilla_params_changed(void);
void   pm_mirilla_show_region(int on);   /* la región reemplaza a los valores de la apertura */

/* headedit.c */
GtkWidget *pm_headedit_new(void);
void   pm_headedit_load(PmWin *w);
void   pm_hdrfix_window(void);     /* sanear las cabeceras de las abiertas y de la serie */

/* export.c */
int    pm_export_view(PmWin *w, const char *path, char *msg, size_t len);

/* config.c */
void   pm_config_defaults(void);
void   pm_config_load(void);
void   pm_config_save(void);
void   pm_config_dialog(void);
double pm_arcsec_per_px(const PmImage *img, const char **source);
void   pm_phot_params_for(const PmImage *img, PmPhotParams *p);
void   pm_fmt_length(char *out, size_t len, double px, const PmImage *img);

/* plots.c: corte, perfil radial, gráfico 3D */
void   pm_cut_update(PmWin *w);       /* la línea cambió (abre el gráfico) */
int    pm_cut_visible(void);
void   pm_cut_forget(PmWin *w);       /* la ventana se cierra */
void   pm_radial_show(PmWin *w, double x, double y);
void   pm_surface_show(PmWin *w, double x0, double y0, double x1, double y1);
void   pm_context_menu(PmWin *w, GdkEventButton *ev);

/* process.c: filtros, alinear, combinar */
void   pm_filter_dialog(int type);
void   pm_align_dialog(void);
void   pm_combine_dialog(void);
void   pm_process_preselect(GList *docs);   /* marca estas en el próximo Alinear/Combinar */
PmWin *pm_open_image(PmImage *img, int preset);   /* imagen nueva en memoria */

/* seeing.c */
void   pm_seeing_dialog(void);
extern int pm_show_seeing_marks;

/* calibui.c */
void   pm_calib_window(void);
int    pm_calib_current(const PmMasters **m, PmCalibParams *p);
void   pm_calib_make_master(int kind, GList *docs);   /* 0 bias, 1 dark, 2 flat */
void   pm_calib_window_page(int page);               /* 3 = Light */
void   pm_growth_window(void);
double pm_growth_correction(const PmImage *img, double r);   /* Δm, o NaN si no hay curva de esa imagen */
void   pm_series_window(void);
void   pm_limmag_window(void);
void   pm_stdcal_window(void);
void   pm_solve_dialog(void);
void   pm_isophote_show(PmWin *w, double x, double y);
void   pm_isophote_overlay_dialog(void);
void   pm_isophote_draw(PmWin *w, cairo_t *cr);
void   pm_contourmap_window(void);
void   pm_pixmath_window(void);
void   pm_adjust_window(int page);
void   pm_rgb_window(int page);        /* 0 combinar, 1 alinear los canales de una color */
void   pm_rgb_split_active(void);
void   pm_equipo_window(int page);
void   pm_fase_window(const char *table);
void   pm_minimos_window(void);
void   pm_galaxia_window(void);
void   pm_dobles_window(void);          /* estrellas dobles: speckle y medición directa */         /* isofotas elípticas, perfil, Sérsic */
void   pm_cometa_window(int page);     /* 0 coma y polvo, 1 cola y chorros, 2 estallidos */         /* variables: mínimos (Kwee y van Woerden) y O−C */   /* curva de fase de asteroides; table: CSV a cargar o NULL */
void   pm_cumulo_window(void);     /* 0 cámara, 1 campo (FWHM), 2 viñeteo */   /* 0 escala, 1 curvas, 2 color y tono */
void   pm_contourmap_forget(PmWin *w);
/* cosmic.c: rayos cósmicos de una imagen */
void   pm_cosmic_window(void);
void   pm_cosmic_draw(PmWin *w, cairo_t *cr);
void   pm_cosmic_forget(PmDoc *doc);
void   pm_isophote_forget(PmWin *w);
void   pm_bands_dialog(void);
void   pm_comet_dialog(int kind);
void   pm_deconv_dialog(void);
void   pm_solve_cli(const char *csv);
void   pm_stdcal_load_args(char **a, int n);
void   pm_help_refs(void);
void   pm_config_save(void);
int    pm_phot_cal_stars(const PmImage *img, double *xym, int max);
void   pm_series_add_paths(char **paths, int n, int analyze_now);
/* La serie de la ventana Serie, compartida con la fotometría diferencial. */
#include "../core/series.h"
#include "../core/diffphot.h"
PmSeries *pm_series_shared(void);
void   pm_series_shared_changed(void);
int    pm_series_shared_add_dialog(GtkWindow *parent);
int    pm_series_shared_busy(void);
void   pm_diffphot_window(void);
void   pm_diffphot_cli(char **paths, int n, const char *stars, int measure);
void   pm_phot_window(void);
/* activity.c: actividad (perfil del objeto apilado contra las estrellas) y Afρ.
 * k: el móvil o la variable; r, Δ (UA) y α (°) de la noche; band: «V», «R»… para m☉. */
void   pm_activity_window(GtkWindow *parent, const PmSeries *s, const PmDiffPhot *d, int k, int calibrate,
                          double r, double delta, double alpha, const char *band);
/* period.c: periodograma (Lomb-Scargle, PDM, Fourier). t en días (HJD). Al elegir un
 * período se llama use(P, T0) con T0 = época del máximo de brillo del ajuste. */
typedef void (*PmUsePeriod)(double P, double T0, void *data);
/* night[i] en 0..nn−1 (NULL o nn = 1: una sola noche); labels: el nombre de cada noche. */
void   pm_period_window(GtkWindow *parent, const char *name, const double *t, const double *y, const double *e, int n,
                        const int *night, int nn, char (*labels)[24], PmUsePeriod use, void *data);

/* cli.c */
int    pm_cli_wants(int argc, char **argv);
int    pm_cli_run(int argc, char **argv);

#endif
