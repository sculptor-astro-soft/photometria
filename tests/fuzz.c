/* Photometria — fuzzing simple de los lectores FITS y BMP.
 * Toma archivos válidos, les cambia bytes y largos al azar y verifica que
 * el lector nunca se cuelgue ni lea fuera de la memoria (correr con ASan).
 *   make fuzz */
#include "../core/fits.h"
#include "../core/load.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static uint64_t s = 0x9E3779B97F4A7C15ULL;
static uint32_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 32); }

static unsigned char *slurp(const char *p, size_t *n)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *n = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(*n);
    if (fread(b, 1, *n, f) != *n) { free(b); b = NULL; }
    fclose(f);
    return b;
}

int main(int argc, char **argv)
{
    int iters = argc > 1 ? atoi(argv[1]) : 3000;
    char seedf[] = "/tmp/pm_fuzz_seed.fits", case_[] = "/tmp/pm_fuzz_case";
    char msg[256];

    PmImage *img = pm_image_new(64, 48, 1);
    for (int i = 0; i < 64 * 48; i++) img->data[i] = (float)(i % 977);
    pm_header_set_str(img->hdr, "OBJECT", "fuzz", NULL);
    pm_fits_write(seedf, img, 16, msg, sizeof msg);
    pm_image_free(img);

    size_t n;
    unsigned char *seed = slurp(seedf, &n);
    if (!seed) return 2;
    unsigned char *buf = malloc(n + 12 * 5000);
    int ok = 0, bad = 0;
    for (int it = 0; it < iters; it++) {
        size_t len = n;
        memcpy(buf, seed, n);
        int muts = 1 + (int)(rnd() % 12);
        for (int k = 0; k < muts; k++) {
            size_t at = rnd() % (rnd() % 4 ? 2880 * 2 : len);   /* sobre todo la cabecera */
            if (at >= len) at = len - 1;
            switch (rnd() % 4) {
            case 0: buf[at] = (unsigned char)rnd(); break;
            case 1: buf[at] = "0123456789-+ .=ET"[rnd() % 17]; break;
            case 2: len = 1 + rnd() % len; break;                      /* truncar */
            case 3: { size_t extra = rnd() % 5000; memset(buf + len, rnd() & 0xff, extra); len += extra; } break;
            }
        }
        if (it % 7 == 0) { buf[0] = 'B'; buf[1] = 'M'; }              /* ejercitar el lector BMP */
        FILE *f = fopen(case_, "wb");
        fwrite(buf, 1, len, f);
        fclose(f);
        PmImage *r = NULL;
        if (pm_load(case_, &r, msg, sizeof msg) == PM_OK) { ok++; pm_image_free(r); }
        else bad++;
    }
    unlink(case_);
    unlink(seedf);
    free(seed);
    free(buf);
    printf("fuzz: %d casos, %d leídos, %d rechazados, sin fallas de memoria\n", iters, ok, bad);
    return 0;
}
