/* Photometria — línea de comandos, sin ventana.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/pixmath.h"
#include "../core/fits.h"
#include "../core/load.h"
#include "i18n.h"
#include "hdrfixui.h"

void pm_hdrfix_config(HfConfig *h);
int  pm_hdrfix_write(const char *path, const HfList *l, const char *software, char *err, size_t errlen);

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "../core/phase.h"
#include "../core/minima.h"
#include "../core/diffphot.h"
#include <strings.h>

int pm_export_image(const PmImage *img, const PmLut *lut, const char *path, char *msg, size_t len);

static const char *const cmds[] = { "--help", "-h", "--version", "--info", "--header",
                                    "--stats", "--phot", "--export", "--tofits", "--fix-header", "--calc", "--phase", "--minimum", NULL };

int pm_cli_wants(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        for (int k = 0; cmds[k]; k++)
            if (!strcmp(argv[i], cmds[k])) return 1;
    return 0;
}

static void usage(void)
{
    printf(
_("Photometria %s — procesamiento y fotometría de imágenes astronómicas\n"
"Sculptor Astro Soft · GPL v3 o posterior\n\n"
"Uso:\n"
"  photometria [ARCHIVO...]                abre la ventana con esas imágenes\n"
"  photometria --info ARCHIVO...           tamaño, tipo, exposición, filtro, fecha\n"
"  photometria --header ARCHIVO            imprime la cabecera FITS\n"
"  photometria --stats ARCHIVO...          estadística (mín, máx, media, mediana, fondo, σ)\n"
"  photometria --phot ARCHIVO X Y [--ap R] [--in R] [--out R] [--zp ZP]\n"
"                                          fotometría de apertura en X, Y (convención FITS)\n"
"  photometria --export ENTRADA SALIDA [--preset NOMBRE] [--curve NOMBRE]\n"
"                                          PNG, JPG o BMP con el estiramiento elegido\n"
"  photometria --tofits ENTRADA SALIDA [--bitpix -32|16|32]\n"
"                                          convierte BMP (o FITS) a FITS\n"
"  photometria --fix-header [--apply] [--backup] ARCHIVO...\n"
"                                          lo que se puede completar o corregir en la cabecera\n"
"                                          (sitio y equipo de la configuración); --apply lo escribe\n"
"  photometria --calc CUENTA SALIDA A.fits [B.fits ...]\n"
"                                          operación entre imágenes: A, B, C… son los archivos\n"
"                                          en orden; p. ej. --calc \"(A-B)/median(A-B)\" r.fits a.fits b.fits\n"
"  photometria --phase TABLA [--model hg|hg12|hg1g2] [--weighted]\n"
"                                          curva de fase de un asteroide: TABLA con noche, r, Δ, α,\n"
"                                          magnitud y error; imprime H y la pendiente con el intervalo del 95 %%\n"
"  photometria --minimum CURVA.pmcurve... [--half HORAS]\n"
"                                          tiempo del mínimo de cada curva (Kwee y van Woerden), en HJD\n\n"
"Presets: minmax, auto, debil, brillante, planetario, luna. Curvas: lineal, raiz, log, asinh, ecualizacion,\n"
"cuadratica, potencia, sinh. Color (--cmap): grises, calor, arcoiris, viridis, cubehelix, frio, divergente, bandas.\n"),
           PM_VERSION);
}

static PmImage *load_or_die(const char *path)
{
    char msg[512];
    PmImage *img = NULL;
    int r = pm_load(path, &img, msg, sizeof msg);
    if (r != 0) { fprintf(stderr, "photometria: %s: %s\n", path, msg); return NULL; }
    if (msg[0]) fprintf(stderr, _("photometria: %s: aviso: %s\n"), path, msg);
    return img;
}

static const char *opt(int argc, char **argv, const char *name, const char *def)
{
    for (int i = 1; i + 1 < argc; i++) if (!strcmp(argv[i], name)) return argv[i + 1];
    return def;
}

static int is_optarg(int argc, char **argv, int i)
{
    return i > 1 && argv[i - 1][0] == '-' && argv[i - 1][1] == '-' &&
           strcmp(argv[i - 1], "--info") && strcmp(argv[i - 1], "--stats") &&
           strcmp(argv[i - 1], "--header") && strcmp(argv[i - 1], "--phot") &&
           strcmp(argv[i - 1], "--export") && strcmp(argv[i - 1], "--tofits") &&
           strcmp(argv[i - 1], "--fix-header") && strcmp(argv[i - 1], "--apply") && strcmp(argv[i - 1], "--backup") &&
           strcmp(argv[i - 1], "--calc") && strcmp(argv[i - 1], "--phase") && strcmp(argv[i - 1], "--weighted") && strcmp(argv[i - 1], "--minimum");
}

/* Argumentos posicionales después del comando. */
static int positionals(int argc, char **argv, int from, char **out, int max)
{
    int n = 0;
    for (int i = from; i < argc && n < max; i++) {
        if (argv[i][0] == '-' && argv[i][1] == '-') continue;
        if (is_optarg(argc, argv, i)) continue;
        out[n++] = argv[i];
    }
    return n;
}

static int cmd_info(int argc, char **argv, int from, int stats)
{
    char *files[4096];
    int n = positionals(argc, argv, from, files, 4096), bad = 0;
    for (int i = 0; i < n; i++) {
        PmImage *img = load_or_die(files[i]);
        if (!img) { bad++; continue; }
        char filt[32] = "-", date[40] = "-";
        double exp = NAN;
        pm_header_get_str(img->hdr, "FILTER", filt, sizeof filt);
        pm_header_get_str(img->hdr, "DATE-OBS", date, sizeof date);
        if (!pm_header_get_double(img->hdr, "EXPTIME", &exp)) pm_header_get_double(img->hdr, "EXPOSURE", &exp);
        double jd = pm_header_jd_mid(img->hdr, 0);
        printf(_("%s\n  %d×%d %s  BITPIX %d  tipo %s  exp %g s  filtro %s\n  DATE-OBS %s  JD(mitad) %.6f\n"),
               files[i], img->w, img->h, img->nchan == 3 ? "RGB" : "mono", img->src_bitpix,
               pm_image_kind(img), exp, filt, date, jd);
        if (stats) {
            for (int c = 0; c < img->nchan; c++) {
                PmStats st;
                if (pm_stats_image(img, c, &st) != 0) continue;
                printf(_("  %s mín %.6g  máx %.6g  media %.6g  mediana %.6g  σ %.5g  fondo %.6g ± %.5g%s\n"),
                       img->nchan == 3 ? (c == 0 ? "R" : c == 1 ? "G" : "B") : " ",
                       st.min, st.max, st.mean, st.median, st.sigma, st.bg, st.bg_sigma,
                       st.sampled ? _("  (mediana y fondo de una muestra)") : "");
            }
        }
        pm_image_free(img);
    }
    return bad ? 1 : 0;
}

static int cmd_header(int argc, char **argv, int from)
{
    char *files[1];
    if (positionals(argc, argv, from, files, 1) < 1) { usage(); return 2; }
    PmHeader *h = NULL;
    int w, hh, nc;
    char msg[256];
    if (pm_fits_read_header(files[0], &h, &w, &hh, &nc, msg, sizeof msg) != 0) {
        fprintf(stderr, "photometria: %s: %s\n", files[0], msg);
        return 1;
    }
    printf("%-80s\n", _("(BITPIX, NAXIS y demás tarjetas estructurales no se muestran)"));
    for (int i = 0; i < h->n; i++) printf("%s\n", h->cards[i].card);
    pm_header_free(h);
    return 0;
}

static int cmd_phot(int argc, char **argv, int from)
{
    char *pos[3];
    if (positionals(argc, argv, from, pos, 3) < 3) { usage(); return 2; }
    PmImage *img = load_or_die(pos[0]);
    if (!img) return 1;
    PmPhotParams p;
    pm_phot_defaults(&p);
    pm_phot_from_header(&p, img->hdr);
    p.r_ap = atof(opt(argc, argv, "--ap", "5"));
    p.r_in = atof(opt(argc, argv, "--in", "9"));
    p.r_out = atof(opt(argc, argv, "--out", "14"));
    p.zp = atof(opt(argc, argv, "--zp", "25"));
    double x = atof(pos[1]) - 0.5, y = atof(pos[2]) - 0.5;   /* FITS → memoria */
    PmPhotResult r;
    pm_phot_measure(img, img->nchan == 3 ? 1 : 0, x, y, &p, &r);
    if (!r.ok) { fprintf(stderr, _("photometria: no se pudo medir en %s %s\n"), pos[1], pos[2]); pm_image_free(img); return 1; }
    printf(_("archivo   %s\n"), pos[0]);
    printf(_("centro    %.3f %.3f%s\n"), r.x + 0.5, r.y + 0.5, r.centroid_ok ? "" : _("  (sin centrar)"));
    printf(_("radios    %.2f / %.2f – %.2f px\n"), p.r_ap, p.r_in, p.r_out);
    printf(_("fondo     %.4f ± %.4f ADU/px (%d px)\n"), r.sky, r.sky_sigma, r.n_sky);
    printf(_("flujo     %.3f ADU (%.4f ADU/s, t = %g s)\n"), r.flux, r.flux_rate, p.exptime > 0 ? p.exptime : 1);
    printf("SNR       %.2f (%s)\n", r.snr, r.noise_ccd ? _("ecuación CCD") : _("σ del anillo"));
    printf(_("magnitud  %.4f ± %.4f (ZP %.2f)\n"), r.mag, r.mag_err, p.zp);
    printf(_("FWHM      %.3f px  elipticidad %.3f\n"), r.fwhm, r.ellipticity);
    printf(_("pico      %.3f ADU\n"), r.peak);
    pm_image_free(img);
    return 0;
}

static int parse_preset(const char *s)
{
    static const char *const names[] = { "minmax", "auto", "debil", "brillante", "planetario", "luna" };
    for (int i = 0; i < PM_PRESET_COUNT; i++) if (!strcasecmp(s, names[i])) return i;
    return -1;
}

static int parse_curve(const char *s)
{
    static const char *const names[] = { "lineal", "raiz", "log", "asinh", "ecualizacion", "cuadratica", "potencia", "sinh" };
    for (int i = 0; i < PM_TF_COUNT; i++) if (!strcasecmp(s, names[i])) return i;
    return -1;
}

static int parse_cmap(const char *s)
{
    static const char *const names[] = { "grises", "calor", "arcoiris", "viridis", "cubehelix", "frio", "divergente", "bandas" };
    for (int i = 0; i < PM_CMAP_COUNT; i++) if (!strcasecmp(s, names[i])) return i;
    return -1;
}

static int cmd_export(int argc, char **argv, int from)
{
    char *pos[2];
    if (positionals(argc, argv, from, pos, 2) < 2) { usage(); return 2; }
    PmImage *img = load_or_die(pos[0]);
    if (!img) return 1;
    int preset = parse_preset(opt(argc, argv, "--preset", img->src_bitpix == 8 ? "minmax" : "auto"));
    int curve = parse_curve(opt(argc, argv, "--curve", "lineal"));
    int cmap = parse_cmap(opt(argc, argv, "--cmap", "grises"));
    if (preset < 0 || curve < 0 || cmap < 0) { fprintf(stderr, _("photometria: preset o curva desconocidos\n")); pm_image_free(img); return 2; }
    PmDisplay d;
    pm_display_default(&d);
    d.transfer = (PmTransfer)curve;
    d.cmap = cmap;
    if (pm_preset_range(img, (PmPreset)preset, &d.black, &d.white) != 0) { d.black = 0; d.white = 1; }
    PmLut lut;
    pm_lut_build(&lut, &d, img);
    char msg[256];
    int r = pm_export_image(img, &lut, pos[1], msg, sizeof msg);
    if (r != 0) fprintf(stderr, "photometria: %s\n", msg);
    else pm_log("export", "file=%s out=%s preset=%s curve=%s", pos[0], pos[1],
                _(pm_preset_name((PmPreset)preset)), _(pm_transfer_name((PmTransfer)curve)));
    pm_image_free(img);
    return r ? 1 : 0;
}

static int cmd_tofits(int argc, char **argv, int from)
{
    char *pos[2];
    if (positionals(argc, argv, from, pos, 2) < 2) { usage(); return 2; }
    PmImage *img = load_or_die(pos[0]);
    if (!img) return 1;
    int bitpix = atoi(opt(argc, argv, "--bitpix", img->src_bitpix == 8 ? "16" : "-32"));
    char msg[256], hist[600];
    snprintf(hist, sizeof hist, "Photometria %s: convertido desde %s", PM_VERSION, pos[0]);
    pm_header_add_history(img->hdr, hist);
    int r = pm_fits_write(pos[1], img, bitpix, msg, sizeof msg);
    if (r != 0) fprintf(stderr, "photometria: %s\n", msg);
    else pm_log("tofits", "file=%s out=%s bitpix=%d", pos[0], pos[1], bitpix);
    pm_image_free(img);
    return r ? 1 : 0;
}

static int cmd_fix_header(int argc, char **argv, int from)
{
    char *files[4096];
    int n = positionals(argc, argv, from, files, 4096), bad = 0, apply = 0, backup = 0;
    for (int i = from; i < argc; i++) {
        if (!strcmp(argv[i], "--apply")) apply = 1;
        if (!strcmp(argv[i], "--backup")) backup = 1;
    }
    pm_config_load();
    HfConfig hc;
    pm_hdrfix_config(&hc);
    for (int i = 0; i < n; i++) {
        PmHeader *h = NULL;
        int w, hh, nc;
        char msg[512];
        if (pm_fits_read_header(files[i], &h, &w, &hh, &nc, msg, sizeof msg) != PM_OK) {
            fprintf(stderr, "photometria: %s: %s\n", files[i], msg); bad++; continue;
        }
        HfList l = {0};
        hf_analyze(h, w, hh, &hc, &l);
        int nchg = 0;
        printf("%s\n", files[i]);
        for (int j = 0; j < l.n; j++) {
            const HfItem *it = &l.it[j];
            if (it->kind == HF_NOTE) { printf("  !  %s\n", it->reason); continue; }
            char card[81]; hf_card(it, hc.software, card);
            for (int c = 79; c > 0 && card[c] == ' '; c--) card[c] = 0;
            printf("  %s  %s\n       %s\n", it->kind == HF_ADD ? "+" : "~", card, it->reason);
            nchg++;
        }
        if (!nchg) printf(_("  nada que agregar ni corregir\n"));
        else if (apply) {
            if (backup && hdrfix_backup(files[i], msg, sizeof msg)) { fprintf(stderr, "photometria: %s: %s\n", files[i], msg); bad++; }
            else if (pm_hdrfix_write(files[i], &l, hc.software, msg, sizeof msg)) { fprintf(stderr, "photometria: %s: %s\n", files[i], msg); bad++; }
            else printf(_("  escritos %d cambios\n"), nchg);
        }
        hf_list_free(&l);
        pm_header_free(h);
    }
    if (!apply) printf(_("\n(con --apply se escriben)\n"));
    return bad ? 1 : 0;
}

static int cmd_calc(int argc, char **argv, int from)
{
    char *pos[28];
    int n = positionals(argc, argv, from, pos, 28);
    if (n < 3) { usage(); return 2; }
    if (n - 2 > 26) { fprintf(stderr, _("photometria: hasta 26 imágenes (A … Z)\n")); return 2; }
    PmImage *imgs[26] = { 0 };
    int bad = 0;
    for (int i = 2; i < n; i++) if (!(imgs[i - 2] = load_or_die(pos[i]))) bad = 1;
    PmImage *out = NULL;
    char err[400];
    if (!bad) {
        out = pm_pixmath(pos[0], imgs, err, sizeof err);
        if (!out) { fprintf(stderr, "photometria: %s\n", err); bad = 1; }
    }
    if (out) {
        char h[600];
        snprintf(h, sizeof h, "Photometria %s, operacion entre imagenes: %s", PM_VERSION, pos[0]);
        pm_header_add_history(out->hdr, h);
        for (int i = 2; i < n; i++) {
            snprintf(h, sizeof h, "  %c = %s", 'A' + i - 2, pos[i]);
            pm_header_add_history(out->hdr, h);
        }
        if (pm_fits_write(pos[1], out, -32, err, sizeof err) != 0) { fprintf(stderr, "photometria: %s\n", err); bad = 1; }
        else pm_log("pixmath", "expr=\"%s\" out=%s", pos[0], pos[1]);
        pm_image_free(out);
    }
    for (int i = 0; i < 26; i++) pm_image_free(imgs[i]);
    return bad ? 1 : 0;
}

static int cmd_phase(int argc, char **argv, int from)
{
    char *pos[2];
    if (positionals(argc, argv, from, pos, 2) < 1) { usage(); return 2; }
    const char *mo = opt(argc, argv, "--model", "hg");
    PmPhaseModel m = !strcasecmp(mo, "hg12") ? PM_PHASE_HG12 : !strcasecmp(mo, "hg1g2") ? PM_PHASE_HG1G2 : PM_PHASE_HG;
    int w = 0;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--weighted")) w = 1;
    char msg[400];
    PmPhaseNight *v = NULL;
    int n = pm_phase_load(pos[0], &v, msg, sizeof msg);
    if (n < 0) { fprintf(stderr, "photometria: %s\n", msg); return 1; }
    double *a = malloc(sizeof(double) * (size_t)n), *h = malloc(sizeof(double) * (size_t)n), *e = malloc(sizeof(double) * (size_t)n);
    printf(_("# noche  α(°)  m  m_reducida\n"));
    for (int i = 0; i < n; i++) {
        a[i] = v[i].alpha; h[i] = pm_reduced_mag(v[i].mag, v[i].r, v[i].delta); e[i] = v[i].err;
        printf("%-12s %6.2f %7.3f %7.3f\n", v[i].night, a[i], v[i].mag, h[i]);
    }
    PmPhaseFit f;
    int r = pm_phase_fit(m, a, h, e, n, w, &f, msg, sizeof msg);
    if (r) fprintf(stderr, "photometria: %s\n", msg);
    else {
        printf(_("%s con %d noches (rms %.3f mag), intervalos del 95 %%:\n"), pm_phase_model_name(m), f.n, f.rms);
        for (int j = 0; j < f.np; j++) printf("  %-5s %8.4f  [%.4f, %.4f]\n", pm_phase_param_name(m, j), f.p[j], f.lo[j], f.hi[j]);
    }
    free(a); free(h); free(e); free(v);
    return r ? 1 : 0;
}

static int cmd_minimum(int argc, char **argv, int from)
{
    char *pos[256];
    int n = positionals(argc, argv, from, pos, 256), bad = 0;
    if (n < 1) { usage(); return 2; }
    double h = atof(opt(argc, argv, "--half", "0")) / 24;
    printf(_("# curva  HJD_minimo  error_s  puntos\n"));
    for (int i = 0; i < n; i++) {
        PmCurve c;
        char msg[400];
        if (pm_curve_load(pos[i], NULL, &c, msg, sizeof msg)) { fprintf(stderr, "photometria: %s\n", msg); bad = 1; continue; }
        double tc, half = h, T, e;
        int comp, used;
        if (pm_find_minimum(c.hjd, c.y, c.n, &tc, &half, &comp) || !comp || pm_kvw(c.hjd, c.y, c.n, tc, half, &T, &e, &used))
            { fprintf(stderr, _("photometria: %s: no hay un mínimo completo\n"), pos[i]); bad = 1; }
        else printf("%s  %.6f  %.0f  %d\n", pos[i], T, e * 86400, used);
        pm_curve_free(&c);
    }
    return bad;
}

int pm_cli_run(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { usage(); return 0; }
        if (!strcmp(a, "--version")) { printf(_("Photometria %s\n"), PM_VERSION); return 0; }
        if (!strcmp(a, "--info")) return cmd_info(argc, argv, i + 1, 0);
        if (!strcmp(a, "--stats")) return cmd_info(argc, argv, i + 1, 1);
        if (!strcmp(a, "--header")) return cmd_header(argc, argv, i + 1);
        if (!strcmp(a, "--phot")) return cmd_phot(argc, argv, i + 1);
        if (!strcmp(a, "--export")) return cmd_export(argc, argv, i + 1);
        if (!strcmp(a, "--tofits")) return cmd_tofits(argc, argv, i + 1);
        if (!strcmp(a, "--fix-header")) return cmd_fix_header(argc, argv, i + 1);
        if (!strcmp(a, "--calc")) return cmd_calc(argc, argv, i + 1);
        if (!strcmp(a, "--phase")) return cmd_phase(argc, argv, i + 1);
        if (!strcmp(a, "--minimum")) return cmd_minimum(argc, argv, i + 1);
    }
    usage();
    return 2;
}
