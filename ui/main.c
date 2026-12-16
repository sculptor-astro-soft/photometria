/* Photometria — procesamiento y fotometría de imágenes astronómicas.
 * Sculptor Astro Soft. GPL v3 o posterior.
 *
 * Copyright (C) 2026 Sculptor Astro Soft
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version. This program is distributed in the hope that it will be
 * useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General
 * Public License for more details. */
#include "app.h"
#include "splash.h"
#include "app_icon.h"
#include "splash_img.h"
#include "../core/load.h"
#include "i18n.h"

#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../core/sas_compat.h"

#ifndef DATADIR
#define DATADIR "/usr/local/share/photometria"
#endif

static int has_data(const char *dir)
{
    char p[1024];
    struct stat st;
    snprintf(p, sizeof p, "%s/themes/night.gtkrc", dir);
    return stat(p, &st) == 0;
}

static void find_datadir(void)
{
    const char *env = getenv("PHOTOMETRIA_DATA");
    if (env && has_data(env)) { snprintf(A.datadir, sizeof A.datadir, "%s", env); return; }
    /* Ejecutable: /proc/self/exe en Linux, /proc/curproc/exe en NetBSD y
     * FreeBSD (si /proc está montado). Si no, PREFIX/share/photometria. */
    char exe[1024];
#ifdef _WIN32
    ssize_t n = -1;                     /* Windows: share\photometria junto a bin\, abajo */
#else
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n <= 0) n = readlink("/proc/curproc/exe", exe, sizeof exe - 1);
#endif
    if (n > 0) {
        exe[n] = 0;
        char *dir = g_path_get_dirname(exe);
        const char *rel[] = { "data", "../data", "../share/photometria" };
        for (int i = 0; i < 3; i++) {
            char *c = g_build_filename(dir, rel[i], NULL);
            if (has_data(c)) {
                char *r = realpath(c, NULL);
                snprintf(A.datadir, sizeof A.datadir, "%s", r ? r : c);
                free(r);
                g_free(c);
                g_free(dir);
                return;
            }
            g_free(c);
        }
        g_free(dir);
    }
    char top[400];                      /* Windows: …\share\photometria, junto a bin\ */
    if (sas_prog_dir(top, sizeof top)) snprintf(A.datadir, sizeof A.datadir, "%s\\share\\photometria", top);
    else snprintf(A.datadir, sizeof A.datadir, "%s", DATADIR);
}

int main(int argc, char **argv)
{
    /* El idioma (ver i18n.h); los números se escriben siempre con punto decimal (FITS, CSV). */
    sas_crash_handler("photometria");    /* Windows: si se cae, dice dónde */
    sas_args_utf8(&argc, &argv);         /* Windows: los nombres de archivo con tildes, en UTF-8 */
    i18n_init(LOCALEDIR);

    if (pm_cli_wants(argc, argv)) { sas_attach_console(); return pm_cli_run(argc, argv); }

    gtk_init(&argc, &argv);
    setlocale(LC_NUMERIC, "C");
    app_icon_init();

    /* the presentation window, while the window is built */
    const SplashText st = { "Photometria", "CCD image processing, photometry, light curves and digital filters", PM_VERSION };
    splash_show(splash_png, sizeof splash_png, &st);
    splash_step(0.2, _("Leyendo la configuración…"));

    memset(&A, 0, sizeof A);
    pm_phot_defaults(&A.phot);
    pm_config_load();
    find_datadir();
    splash_step(0.6, _("Armando la ventana…"));
    pm_app_build();
    splash_close();
    pm_log("start", "Photometria %s datadir=%s", PM_VERSION, A.datadir);

    /* photometria --serie a.fits b.fits …  → ventana de serie, analizada. */
    int n = 0, serie = 0, ns = 0, dif = 0, medir = 0;
    const char *estrellas = NULL;
    const char *solve_csv = NULL;
    char **sp = g_new0(char *, argc + 1);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--serie")) { serie = 1; continue; }
        /* photometria --diferencial [--estrellas e.pmdiff] [--medir] a.fits b.fits … */
        if (!strcmp(argv[i], "--diferencial")) { dif = 1; continue; }
        if (!strcmp(argv[i], "--estrellas") && i + 1 < argc) { estrellas = argv[++i]; continue; }
        if (!strcmp(argv[i], "--medir")) { medir = 1; continue; }
        if (!strcmp(argv[i], "--resolver") && i + 1 < argc) { solve_csv = argv[++i]; continue; }
        if (!strcmp(argv[i], "--estandar")) {   /* resto: catálogo.csv imágenes… [-- catálogo.csv imágenes…] */
            pm_stdcal_load_args(argv + i + 1, argc - i - 1);
            break;
        }
        if (argv[i][0] == '-') continue;
        if (serie || dif) { sp[ns++] = argv[i]; continue; }
        pm_open_file(argv[i]);
        n++;
    }
    if (n > 1) pm_mdi_tile(0);
    if (dif) pm_diffphot_cli(sp, ns, estrellas, medir);
    else if (serie) pm_series_add_paths(sp, ns, ns > 0);
    if (solve_csv && A.active) pm_solve_cli(solve_csv);
    g_free(sp);
    gtk_main();
    return 0;
}
