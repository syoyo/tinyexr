/* Spectral Fourier numerical transform vectors (float32 bit patterns).
 *
 * Format:
 *   T <w> <h> <n> <nstokes> <acBits> <bitsLast> <sub> <dcHalf>
 *     <wavelengths_f32_hex> <source_f32_hex> <decoded_f32_hex>
 * Source layout is [stokes][wavelength][y*w+x]; decoded is the same order.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "exr.h"

static void putbits(const void *p, size_t nf) {
    const float *f = (const float *)p;
    for (size_t i = 0; i < nf; ++i) {
        uint32_t u;
        memcpy(&u, &f[i], 4);
        printf("%08x", u);
    }
}

static void one(int w, int h, int n, int nstokes, int bits, int last,
                int sub, int dcHalf, exr_spectrum_type type) {
    float wl[8], *src[4] = {0}, *dec[4] = {0};
    exr_spectral_image in, out;
    exr_spectral_fourier_params p;
    exr_image img = {0};
    void *buf = NULL;
    size_t sz = 0;
    int s, k, x, y;
    exr_result rc;
    for (k = 0; k < n; ++k) wl[k] = 400.0f + 23.5f * k + (k % 2) * 0.75f;
    for (s = 0; s < nstokes; ++s) {
        src[s] = (float *)calloc((size_t)n * w * h, sizeof(float));
        dec[s] = (float *)calloc((size_t)n * w * h, sizeof(float));
        if (!src[s] || !dec[s]) exit(1);
        for (y = 0; y < h; ++y)
            for (x = 0; x < w; ++x)
                for (k = 0; k < n; ++k) {
                    double t = n > 1 ? (double)k / (n - 1) : 0.0;
                    double base = 0.3 + 0.11 * x + 0.07 * y + 0.4 * t +
                                  0.05 * ((x + 2 * y + k) % 3);
                    if (s == 0 && x == w - 1 && y == h - 1 && k == 0) base = 0.0;
                    if (s > 0) base = (base - 0.45) * (0.5 + 0.2 * s);
                    src[s][(size_t)k * w * h + (size_t)y * w + x] = (float)base;
                }
    }
    memset(&in, 0, sizeof(in));
    in.width = w; in.height = h;
    in.type = type;
    in.num_wavelengths = n;
    in.wavelengths = wl;
    for (s = 0; s < 4; ++s) in.stokes[s] = s < nstokes ? src[s] : NULL;
    exr_spectral_fourier_default_params(&p);
    p.dc_pixel_type = dcHalf ? EXR_PIXEL_HALF : EXR_PIXEL_FLOAT;
    p.ac_bits = bits;
    p.ac_bits_last = last;
    p.ac_subsample = sub;
    rc = exr_spectral_fourier_setup(NULL, &in, &p, &img);
    if (!EXR_OK(rc)) {
        fprintf(stderr, "setup failed case n=%d bits=%d sub=%d: %s\n", n, bits, sub,
                exr_result_string(rc));
        exit(1);
    }
    rc = exr_save_to_memory(&buf, &sz, NULL, &img, EXR_COMPRESSION_ZIP);
    exr_image_free(&img);
    if (!EXR_OK(rc)) { fprintf(stderr, "save failed\n"); exit(1); }
    memset(&out, 0, sizeof(out));
    rc = exr_spectral_load_from_memory(buf, sz, NULL, &out);
    free(buf);
    if (!EXR_OK(rc) || out.num_wavelengths != n || out.width != w || out.height != h) {
        fprintf(stderr, "load failed: %s\n", exr_result_string(rc));
        exit(1);
    }
    for (s = 0; s < nstokes; ++s) memcpy(dec[s], out.stokes[s],
        (size_t)n * w * h * sizeof(float));
    printf("T %d %d %d %d %d %d %d %d ", w, h, n, nstokes, bits, last, sub, dcHalf);
    putbits(wl, (size_t)n); putchar(' ');
    for (s = 0; s < nstokes; ++s) putbits(src[s], (size_t)n * w * h);
    putchar(' ');
    for (s = 0; s < nstokes; ++s) putbits(dec[s], (size_t)n * w * h);
    putchar('\n');
    exr_spectral_image_free(&out);
    for (s = 0; s < 4; ++s) { free(src[s]); free(dec[s]); }
}

int main(void) {
    one(2, 2, 5, 1, 0, 0, 1, 0, EXR_SPECTRUM_EMISSIVE);
    one(4, 2, 4, 4, 0, 0, 1, 0, EXR_SPECTRUM_POLARISED);
    one(4, 4, 5, 1, 14, 14, 1, 0, EXR_SPECTRUM_EMISSIVE);
    one(4, 4, 5, 1, 8, 5, 2, 0, EXR_SPECTRUM_REFLECTIVE);
    one(3, 3, 5, 1, 0, 0, 2, 0, EXR_SPECTRUM_EMISSIVE);
    one(4, 2, 5, 1, 12, 12, 1, 0, EXR_SPECTRUM_EMISSIVE);
    one(4, 4, 6, 1, 10, 4, 2, 0, EXR_SPECTRUM_EMISSIVE);
    one(4, 4, 4, 4, 12, 12, 1, 0, EXR_SPECTRUM_POLARISED);
    one(2, 2, 2, 1, 0, 0, 1, 0, EXR_SPECTRUM_EMISSIVE);
    one(4, 4, 5, 1, 0, 0, 1, 1, EXR_SPECTRUM_EMISSIVE);
    one(4, 4, 5, 1, 10, 5, 2, 1, EXR_SPECTRUM_EMISSIVE);
    return 0;
}
