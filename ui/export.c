/* Photometria — exportar lo que se ve a PNG, JPG o BMP (GdkPixbuf).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 *
 * La exportación es de 8 bits con el estiramiento del histograma aplicado:
 * sirve para mostrar, no para medir (para eso está el FITS). */
#include "app.h"
#include "../core/load.h"
#include "i18n.h"

#include <string.h>
#include <strings.h>

static const char *type_for(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot) return NULL;
    if (!strcasecmp(dot, ".png")) return "png";
    if (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg")) return "jpeg";
    if (!strcasecmp(dot, ".bmp")) return "bmp";
    return NULL;
}

int pm_export_image(const PmImage *img, const PmLut *lut, const char *path, char *msg, size_t len);
int pm_export_image(const PmImage *img, const PmLut *lut, const char *path, char *msg, size_t len)
{
    const char *type = type_for(path);
    if (!type) {
        snprintf(msg, len, _("extensión desconocida: usá .png, .jpg o .bmp"));
        return -1;
    }
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, img->w, img->h);
    if (!pb) { snprintf(msg, len, _("sin memoria para exportar")); return -1; }
    PmView v = { 0, 0, 1.0, 1, 0, 0 };
    pm_render_rgb(img, lut, &v, gdk_pixbuf_get_pixels(pb), img->w, img->h,
                  gdk_pixbuf_get_rowstride(pb), 0);
    GError *err = NULL;
    gboolean ok;
    if (!strcmp(type, "jpeg")) ok = gdk_pixbuf_save(pb, path, type, &err, "quality", "92", NULL);
    else if (!strcmp(type, "png")) ok = gdk_pixbuf_save(pb, path, type, &err, "compression", "6", NULL);
    else ok = gdk_pixbuf_save(pb, path, type, &err, NULL);
    g_object_unref(pb);
    if (!ok) {
        snprintf(msg, len, "%s", err ? err->message : _("no se pudo guardar"));
        if (err) g_error_free(err);
        return -1;
    }
    return 0;
}

int pm_export_view(PmWin *w, const char *path, char *msg, size_t len)
{
    if (!w->lut_ok) pm_win_lut(w);
    PmLut lut = w->lut;
    int r = pm_export_image(w->doc->img, &lut, path, msg, len);
    if (r == 0) {
        PmImage *img = w->doc->img;
        pm_log("export", "file=%s out=%s black=%.6g white=%.6g curve=%s gamma=%.3g",
               img->path ? img->path : "-", path, w->disp.black, w->disp.white,
               pm_transfer_name(w->disp.transfer), w->disp.gamma);
    }
    return r;
}
