/* Spectral-EXR layout vectors for the Lean model (lean/Exr/Spectral.lean).
 *
 * Usage: spectral_vectors OUTDIR [FILE.exr ...]
 * Writes OUTDIR/spectral_emissive.exr and OUTDIR/spectral_reflective.exr with
 * the tinyexr writer, then prints (one record per line):
 *   E <kind> <whole> <frac> <name>     writer: kind 0 = T, 1..4 = S0..S3
 *   N <name> <wavelength|-1> <stokes>  reader on canonical + hostile names
 *   F <path> <type> <num_wavelengths>  spectral loader on each file
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "exr.h"

static void name_line(const char *n) {
    printf("N %s %.6f %d\n", n, (double)exr_spectral_channel_wavelength(n),
           exr_spectral_channel_stokes(n));
}

static void file_line(const char *path) {
    FILE *fp = fopen(path, "rb");
    long sz;
    void *buf;
    exr_spectral_image cube;
    exr_result rc;
    if (!fp) { fprintf(stderr, "cannot open %s\n", path); exit(1); }
    fseek(fp, 0, SEEK_END);
    sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    buf = malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, fp) != (size_t)sz) exit(1);
    fclose(fp);
    memset(&cube, 0, sizeof(cube));
    rc = exr_spectral_load_from_memory(buf, (size_t)sz, NULL, &cube);
    if (rc == EXR_SUCCESS) {
        printf("F %s %d %d\n", path, (int)cube.type, (int)cube.num_wavelengths);
        exr_spectral_image_free(&cube);
    } else {
        printf("F %s 0 0\n", path);
    }
    free(buf);
}

static void write_sample(const char *dir, int emissive) {
    static const float wl[5] = {380.0f, 450.5f, 550.25f, 700.125f, 1000.0f};
    float px[5 * 6];
    char path[1024];
    exr_image img;
    int i;
    for (i = 0; i < 5 * 6; ++i) px[i] = (float)i * 0.01f;
    snprintf(path, sizeof(path), "%s/spectral_%s.exr", dir,
             emissive ? "emissive" : "reflective");
    if ((emissive ? exr_spectral_setup_emissive(NULL, 3, 2, 5, wl, px, "W.m^-2.sr^-1", &img)
                  : exr_spectral_setup_reflective(NULL, 3, 2, 5, wl, px, "unitless", &img)) !=
            EXR_SUCCESS ||
        exr_save_to_file(path, &img, EXR_COMPRESSION_ZIP) != EXR_SUCCESS) {
        fprintf(stderr, "cannot write %s\n", path);
        exit(1);
    }
    exr_image_free(&img);
    file_line(path);
}

int main(int argc, char **argv) {
    static const unsigned fracs[] = {0, 1, 125000, 250000, 500000, 750000, 999999};
    static const unsigned wholes[] = {0, 1, 9, 10, 99, 380, 555, 780, 1000, 12345};
    static const char *hostile[] = {
        "T.400nm", "T.400,5nm", "T.,5nm", "T.400,nm", "S0.400nm", "S3.0,000001nm",
        "T.nm", "S0.nm", "T.,nm", "T.400.5nm", "T.400nmX", "T.400nm_", "T.+400nm",
        "T.-400nm", "T.4e2nm", "T.400um", "T.400Hz", "T.400,5,5nm", "S4.400nm",
        "S.400nm", "S0400nm", "T400nm", "t.400nm", "s0.400nm", "T.400NM", "T.400n",
        "R", "", "T.", "S0.", "T.0nm", "T.00000000000000000400nm",
        "T.400,000000000000000001nm", "T.9999999nm", "T.10000000nm", "T.10000001nm",
        "T.99999999999999999999999999999999999999999999nm", "A.T.400nm"};
    unsigned i, j;
    int k;
    char nm[64];
    if (argc < 2) { fprintf(stderr, "usage: %s OUTDIR [files]\n", argv[0]); return 2; }
    for (k = 0; k < 5; ++k)
        for (i = 0; i < sizeof(wholes) / sizeof(wholes[0]); ++i)
            for (j = 0; j < sizeof(fracs) / sizeof(fracs[0]); ++j) {
                /* Fractions that float32 represents exactly at this magnitude. */
                double v = (double)wholes[i] + fracs[j] / 1e6;
                if ((double)(float)v != v) continue;
                exr_spectral_channel_name(nm, sizeof(nm),
                    k == 0 ? EXR_SPECTRUM_REFLECTIVE : EXR_SPECTRUM_POLARISED, k - 1,
                    (float)v);
                printf("E %d %u %u %s\n", k, wholes[i], fracs[j], nm);
                name_line(nm);
            }
    for (i = 0; i < sizeof(hostile) / sizeof(hostile[0]); ++i)
        if (hostile[i][0]) name_line(hostile[i]);
    write_sample(argv[1], 1);
    write_sample(argv[1], 0);
    for (k = 2; k < argc; ++k) file_line(argv[k]);
    return 0;
}
