/* Spectral-Fourier validation/resource-guard vectors for the Lean model.
 *
 * Format:
 *   F <dcPixelType> <acBits> <acBitsLast> <subsample> <spectrumType>
 *     <n> <wavelengths...> <result>
 * result: ok | invalid | limit
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "exr.h"

static void emit(const char *dc, int ac, int last, int sub, int type,
                 const int *wl, int n) {
    exr_spectral_image src;
    exr_spectral_fourier_params p;
    exr_image img;
    float wlf[600], cube[4][600 * 4];
    int s, k, i;
    exr_result rc;
    if (n > 600) return;
    memset(cube, 0, sizeof(cube));
    for (k = 0; k < n; ++k) wlf[k] = (float)wl[k];
    memset(&src, 0, sizeof(src));
    src.width = 2; src.height = 2;
    src.type = (exr_spectrum_type)type;
    src.num_wavelengths = n;
    src.wavelengths = wlf;
    for (s = 0; s < 4; ++s) {
        src.stokes[s] = cube[s];
        for (i = 0; i < n * 4; ++i) cube[s][i] = (float)(s + 1) * 0.25f * (float)(i + 1);
    }
    exr_spectral_fourier_default_params(&p);
    p.dc_pixel_type = dc[0] == 'u' ? EXR_PIXEL_UINT
                     : dc[0] == 'h' ? EXR_PIXEL_HALF : EXR_PIXEL_FLOAT;
    p.ac_bits = ac;
    p.ac_bits_last = last;
    p.ac_subsample = sub;
    memset(&img, 0, sizeof(img));
    rc = exr_spectral_fourier_setup(NULL, &src, &p, &img);
    printf("F %s %d %d %d %d %d", dc, ac, last, sub, type, n);
    for (k = 0; k < n; ++k) printf(" %d", wl[k]);
    printf(" %s\n", EXR_OK(rc) ? "ok" :
           rc == EXR_ERROR_LIMIT_EXCEEDED ? "limit" : "invalid");
    if (EXR_OK(rc)) exr_image_free(&img);
}

static void wseq(const char *dc, int ac, int last, int sub, int type,
                 const int *wl, int n) {
    emit(dc, ac, last, sub, type, wl, n);
}

int main(void) {
    static const int good[3] = {450, 550, 650};
    static const int two[2] = {0, 10000000};
    static const int bad_order[3] = {450, 450, 650};
    static const int bad_desc[3] = {650, 550, 450};
    static const int bad_neg[3] = {-1, 550, 650};
    static const int bad_big[3] = {450, 550, 10000001};
    static const int one[1] = {450};
    static const int zero[1] = {0};
    int big[513], i;
    for (i = 0; i < 513; ++i) big[i] = 380 + i;
    /* parameter matrix */
    wseq("float", 12, 12, 1, EXR_SPECTRUM_EMISSIVE, good, 3);
    wseq("half", 0, 0, 1, EXR_SPECTRUM_REFLECTIVE, good, 3);
    wseq("half", 14, 1, 2, EXR_SPECTRUM_POLARISED, good, 3);
    wseq("float", 1, 14, 1, EXR_SPECTRUM_EMISSIVE, good, 3);
    wseq("uint", 12, 12, 1, EXR_SPECTRUM_EMISSIVE, good, 3);
    wseq("float", 15, 12, 1, EXR_SPECTRUM_EMISSIVE, good, 3);
    wseq("float", 12, 0, 1, EXR_SPECTRUM_EMISSIVE, good, 3);
    wseq("float", 12, 15, 1, EXR_SPECTRUM_EMISSIVE, good, 3);
    wseq("float", 0, 15, 1, EXR_SPECTRUM_EMISSIVE, good, 3);
    wseq("float", 12, 12, 0, EXR_SPECTRUM_EMISSIVE, good, 3);
    wseq("float", 12, 12, 3, EXR_SPECTRUM_EMISSIVE, good, 3);
    wseq("float", 12, 12, 1, EXR_SPECTRUM_NONE, good, 3);
    wseq("float", 12, 12, 1, (exr_spectrum_type)7, good, 3);
    /* wavelength/type/band guards */
    wseq("float", 12, 12, 1, EXR_SPECTRUM_REFLECTIVE, two, 2);
    wseq("float", 12, 12, 1, EXR_SPECTRUM_REFLECTIVE, one, 1);
    wseq("float", 12, 12, 1, EXR_SPECTRUM_REFLECTIVE, zero, 0);
    wseq("float", 12, 12, 1, EXR_SPECTRUM_REFLECTIVE, bad_order, 3);
    wseq("float", 12, 12, 1, EXR_SPECTRUM_REFLECTIVE, bad_desc, 3);
    wseq("float", 12, 12, 1, EXR_SPECTRUM_REFLECTIVE, bad_neg, 3);
    wseq("float", 12, 12, 1, EXR_SPECTRUM_REFLECTIVE, bad_big, 3);
    wseq("float", 12, 12, 1, EXR_SPECTRUM_POLARISED, good, 3);
    wseq("float", 12, 12, 1, EXR_SPECTRUM_REFLECTIVE, big, 513);
    return 0;
}
