/*
 * Experiment: lossless JPEG (ITU T.81 Annex H, "LJ92"; codec vendored from
 * tinydng) as the entropy coder for spectral images, against HTJ2K and ZIP.
 *
 *   lj92_spectral_bench [spectral.exr]   (no argument: synthetic 256x256x64)
 *
 * A. Fourier + LJ92: the quantised coefficient planes of
 *    exr_spectral_fourier_setup() (raw 16-bit HALF patterns = integer levels;
 *    float DC split into two 16-bit halves), each one LJ92 frame, best of
 *    predictors 1/4/7. Same levels as the HTJ2K/ZIP files, so the spectral
 *    error is identical; only the entropy coder differs.
 * B. Band-direct LJ92: each band quantised to 16 bits (per-band scale),
 *    coded directly and as band-to-band differences.
 * C. Baselines: the same Fourier image saved with HTJ2K256 and ZIP, and the
 *    bands as a ZIP spectral EXR.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#define _POSIX_C_SOURCE 199309L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "exr.h"
#include "tiny_dng_ljpeg92_v2.h"

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static int g_fail = 0;
#define EXPECT(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); g_fail = 1; } } while (0)

/* LJ92-encode one w*h plane with the best of predictors 1/4/7; verify the
 * decode is bit-identical. Returns encoded bytes (0 on failure). */
static size_t lj_plane(const uint16_t *pl, int w, int h, int bits, double *tenc, double *tdec) {
    static const int preds[3] = {1, 4, 7};
    size_t best = 0;
    int i, bd = bits < 2 ? 2 : bits;
    for (i = 0; i < 3; ++i) {
        uint8_t *enc = NULL;
        int len = 0, ow, oh, ob, oc;
        double t0 = now();
        if (tdng_lj92_encode_ex((uint16_t *)pl, w, h, bd, 1, preds[i], w, 0, NULL, 0, &enc,
                                &len) != TDNG_LJ92_ERROR_NONE) {
            EXPECT(0, "lj92 encode");
            continue;
        }
        *tenc += now() - t0;
        if (!best || (size_t)len < best) best = (size_t)len;
        /* verify */
        {
            tdng_lj92 lj;
            uint16_t *out = malloc((size_t)w * h * 2);
            double t1 = now();
            int ok = tdng_lj92_open(&lj, enc, len, &ow, &oh, &ob, &oc) == TDNG_LJ92_ERROR_NONE &&
                     ow == w && oh == h && oc == 1 &&
                     tdng_lj92_decode(lj, out, w, 0, NULL, 0) == TDNG_LJ92_ERROR_NONE;
            *tdec += now() - t1;
            if (ok) tdng_lj92_close(lj);
            EXPECT(ok && memcmp(out, pl, (size_t)w * h * 2) == 0, "lj92 bit-exact decode");
            free(out);
        }
        free(enc);
    }
    return best;
}

static size_t save_size(const exr_image *img, exr_compression c, double *t) {
    void *d = NULL;
    size_t n = 0;
    double t0 = now();
    if (exr_save_to_memory(&d, &n, NULL, img, c) != EXR_SUCCESS) return 0;
    *t = now() - t0;
    free(d);
    return n;
}

static void err_stats(const float *a, const float *b, size_t n, double *rmse, double *mx) {
    double se = 0, m = 0;
    size_t i;
    for (i = 0; i < n; ++i) {
        double e = fabs((double)a[i] - b[i]);
        se += e * e;
        if (e > m) m = e;
    }
    *rmse = sqrt(se / n);
    *mx = m;
}

/* Smooth spatially varying mixture of three Gaussian spectra plus 0.5% noise. */
static void synth(exr_spectral_image *s, int w, int h, int nw) {
    static float wl[256];
    float *cube = malloc(sizeof(float) * w * h * nw);
    unsigned rng = 12345u;
    int x, y, k;
    for (k = 0; k < nw; ++k) wl[k] = 400.0f + 5.0f * k;
    for (y = 0; y < h; ++y)
        for (x = 0; x < w; ++x) {
            double u = (double)x / w, v = (double)y / h;
            double a = 0.5 + 0.5 * sin(6.0 * u + 2.0 * v), b = 0.5 + 0.5 * cos(5.0 * v - 3.0 * u);
            double c = 0.3 + 0.3 * sin(9.0 * u * v), lum = 0.2 + 2.0 * u * (1.0 - v) + 0.5 * v;
            for (k = 0; k < nw; ++k) {
                double L = wl[k];
                double sp = a * exp(-pow((L - 450) / 30, 2)) + b * exp(-pow((L - 550) / 45, 2)) +
                            c * exp(-pow((L - 640) / 35, 2)) + 0.05;
                double n;
                rng = rng * 1664525u + 1013904223u;
                n = ((double)(rng >> 8) / 16777216.0 - 0.5) * 0.01;
                cube[(size_t)k * w * h + (size_t)y * w + x] = (float)(lum * sp * (1.0 + n));
            }
        }
    memset(s, 0, sizeof(*s));
    s->width = w;
    s->height = h;
    s->type = EXR_SPECTRUM_REFLECTIVE;
    s->num_wavelengths = nw;
    s->wavelengths = wl;
    s->stokes[0] = cube;
}

static void fourier_case(const exr_spectral_image *in, int bits, int last, size_t ref_zip) {
    exr_spectral_fourier_params p;
    exr_image img;
    exr_part *pt;
    exr_attribute at;
    size_t w, h, npix, lj = 0, sz_ht, sz_zip;
    double tenc = 0, tdec = 0, tht = 0, tzip = 0, t0;
    int c, nc;

    exr_spectral_fourier_default_params(&p);
    p.ac_bits = bits;
    p.ac_bits_last = last;
    t0 = now();
    if (exr_spectral_fourier_setup(NULL, in, &p, &img) != EXR_SUCCESS) {
        EXPECT(0, "fourier setup");
        return;
    }
    t0 = now() - t0;
    pt = &img.parts[0];
    w = (size_t)pt->width;
    h = (size_t)pt->height;
    npix = w * h;
    nc = pt->header.num_channels;
    EXPECT(exr_header_find_attribute(&pt->header, "spectralFourierACBits", &at) == EXR_SUCCESS,
           "bits attribute");
    for (c = 0; c < nc; ++c) {
        exr_channel *ch = &pt->header.channels[c];
        if (ch->pixel_type == EXR_PIXEL_FLOAT) {
            /* DC: split float bits into high/low 16-bit planes. */
            uint16_t *hi = malloc(npix * 2), *lo = malloc(npix * 2);
            const uint32_t *f = pt->images[c];
            size_t i;
            for (i = 0; i < npix; ++i) {
                hi[i] = (uint16_t)(f[i] >> 16);
                lo[i] = (uint16_t)f[i];
            }
            lj += lj_plane(hi, (int)w, (int)h, 16, &tenc, &tdec);
            lj += lj_plane(lo, (int)w, (int)h, 16, &tenc, &tdec);
            free(hi);
            free(lo);
        } else {
            float fb;
            int idx = c % in->num_wavelengths;
            memcpy(&fb, (const uint8_t *)at.data + 4 * (idx - 1), 4);
            lj += lj_plane(pt->images[c], (int)w, (int)h, (int)fb, &tenc, &tdec);
        }
    }
    lj += 1024; /* header/attribute allowance (wavelengths, ranges, bits) */
    sz_ht = save_size(&img, EXR_COMPRESSION_HTJ2K256, &tht);
    sz_zip = save_size(&img, EXR_COMPRESSION_ZIP, &tzip);
    printf("  Fourier %2d->%-2d  LJ92 %9zu (%5.1fx, enc %.2fs/3 preds, dec %.2fs)  "
           "HTJ2K %9zu (%5.1fx, %.2fs)  ZIP %9zu (%5.1fx, %.2fs)  [transform %.2fs]\n",
           bits, last, lj, (double)ref_zip / lj, tenc, tdec / 3, sz_ht, (double)ref_zip / sz_ht,
           tht, sz_zip, (double)ref_zip / sz_zip, tzip, t0);
    exr_image_free(&img);
}

static void band_case(const exr_spectral_image *in, size_t ref_zip) {
    size_t w = in->width, h = in->height, npix = w * h, k, i;
    int nw = in->num_wavelengths;
    uint16_t *q = malloc(npix * nw * 2), *d = malloc(npix * 2);
    float *rec = malloc(sizeof(float) * npix * nw);
    size_t direct = 0, diff = 0;
    double tenc = 0, tdec = 0, rmse, mx;
    for (k = 0; k < (size_t)nw; ++k) {
        const float *b = in->stokes[0] + k * npix;
        float m = 0;
        for (i = 0; i < npix; ++i) if (b[i] > m) m = b[i];
        if (m <= 0) m = 1;
        for (i = 0; i < npix; ++i) {
            double v = b[i] / m;
            if (v < 0) v = 0;
            q[k * npix + i] = (uint16_t)(v * 65535.0 + 0.5);
            rec[k * npix + i] = (float)(q[k * npix + i] / 65535.0 * m);
        }
        direct += lj_plane(q + k * npix, (int)w, (int)h, 16, &tenc, &tdec);
        if (k == 0) {
            diff += lj_plane(q, (int)w, (int)h, 16, &tenc, &tdec);
        } else {
            for (i = 0; i < npix; ++i)
                d[i] = (uint16_t)(q[k * npix + i] - q[(k - 1) * npix + i]);
            diff += lj_plane(d, (int)w, (int)h, 16, &tenc, &tdec);
        }
    }
    err_stats(in->stokes[0], rec, npix * nw, &rmse, &mx);
    printf("  Band 16-bit      LJ92 %9zu (%5.1fx)  band-diff LJ92 %9zu (%5.1fx)  RMSE %.3g max %.3g\n",
           direct, (double)ref_zip / direct, diff, (double)ref_zip / diff, rmse, mx);
    free(q);
    free(d);
    free(rec);
}

static void fourier_error(const exr_spectral_image *in, int bits, int last) {
    exr_spectral_fourier_params p;
    exr_image img;
    void *d = NULL;
    size_t n = 0;
    exr_spectral_image back;
    double rmse, mx;
    exr_spectral_fourier_default_params(&p);
    p.ac_bits = bits;
    p.ac_bits_last = last;
    if (exr_spectral_fourier_setup(NULL, in, &p, &img) != EXR_SUCCESS) return;
    exr_save_to_memory(&d, &n, NULL, &img, EXR_COMPRESSION_ZIP);
    exr_image_free(&img);
    if (exr_spectral_load_from_memory(d, n, NULL, &back) == EXR_SUCCESS) {
        err_stats(in->stokes[0], back.stokes[0],
                  (size_t)in->width * in->height * in->num_wavelengths, &rmse, &mx);
        printf("  Fourier %2d->%-2d  spectral RMSE %.3g max %.3g (same for every entropy coder)\n",
               bits, last, rmse, mx);
        exr_spectral_image_free(&back);
    }
    free(d);
}

int main(int argc, char **argv) {
    exr_spectral_image in;
    exr_image bands;
    size_t ref_zip;
    double t;
    int synthetic = argc < 2;
    if (synthetic) {
        synth(&in, 256, 256, 64);
    } else if (exr_spectral_load_from_file(argv[1], NULL, &in) != EXR_SUCCESS) {
        fprintf(stderr, "cannot load %s\n", argv[1]);
        return 1;
    }
    if (exr_spectral_setup_reflective(NULL, in.width, in.height, in.num_wavelengths,
                                      in.wavelengths, in.stokes[0], NULL, &bands) != EXR_SUCCESS)
        return 1;
    ref_zip = save_size(&bands, EXR_COMPRESSION_ZIP, &t);
    exr_image_free(&bands);
    printf("%s: %dx%d, %d bands; ZIP spectral EXR %zu bytes (reference = 1.0x)\n",
           synthetic ? "synthetic" : argv[1], in.width, in.height, in.num_wavelengths, ref_zip);
    fourier_case(&in, 12, 12, ref_zip);
    fourier_case(&in, 10, 3, ref_zip);
    fourier_case(&in, 8, 2, ref_zip);
    fourier_error(&in, 12, 12);
    fourier_error(&in, 10, 3);
    fourier_error(&in, 8, 2);
    band_case(&in, ref_zip);
    if (synthetic) free(in.stokes[0]);
    else exr_spectral_image_free(&in);
    printf(g_fail ? "RESULT: FAIL\n" : "RESULT: all LJ92 streams decode bit-exact\n");
    return g_fail;
}
