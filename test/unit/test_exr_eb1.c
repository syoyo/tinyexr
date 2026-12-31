/*
 * Unit test for src/exr_eb1.c (portable C11 error-bounded codec).
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "exr_eb1.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); g_fail = 1; } } while (0)

static unsigned fbits(float f) { unsigned u; memcpy(&u, &f, 4); return u; }

static unsigned rng_state = 0x12345678u;
static unsigned rng(void) { rng_state = rng_state * 1664525u + 1013904223u; return rng_state; }

int main(void) {
    const size_t nx = 37, ny = 19, n = nx * ny;
    float *in = (float *)malloc(n * sizeof(float));
    float *out = (float *)malloc(n * sizeof(float));
    float *scratch = (float *)malloc(exr_eb1_scratch_f32(n) * sizeof(float));
    unsigned char *buf = (unsigned char *)malloc(exr_eb1_bound_f32(n));
    size_t out_len = 0, got_nx = 0, got_ny = 0;
    size_t cap = exr_eb1_bound_f32(n);
    size_t i;

    CHECK(in && out && scratch && buf, "alloc");
    if (!in || !out || !scratch || !buf) return 1;

    /* smooth HDR-ish field + noise */
    for (i = 0; i < n; ++i) {
        float x = (float)(i % nx) / (float)nx;
        float y = (float)(i / nx) / (float)ny;
        float v = 1000.0f * x * x + 0.01f * y + (float)(rng() % 1000) / 1e6f;
        in[i] = v;
    }
    /* inject specials */
    in[0] = 0.0f; in[1] = -0.0f; in[2] = INFINITY; in[3] = -INFINITY;
    in[4] = NAN; in[5] = 1e-42f; in[6] = 1e38f; in[7] = -1e38f;

    /* ---- REVERSIBLE bit-exact ---- */
    CHECK(exr_eb1_compress_f32(in, nx, ny, EXR_EB1_REVERSIBLE, 0.0f, buf, cap, &out_len, scratch) == EXR_EB1_OK, "reversible compress");
    CHECK(out_len > 0, "reversible out_len");
    memset(out, 0, n * sizeof(float));
    CHECK(exr_eb1_decompress_f32(buf, out_len, out, n, &got_nx, &got_ny, scratch) == EXR_EB1_OK, "reversible decompress");
    CHECK(got_nx == nx && got_ny == ny, "reversible dims");
    /* strict per-element bit check (portable, no GNU ext) */
    { int ok = 1; for (i = 0; i < n; ++i) ok &= fbits(in[i]) == fbits(out[i]); CHECK(ok, "reversible bit-exact incl NaN/Inf/±0/subnormal"); }

    /* ---- ABS error bound ---- */
    {
        float eps = 0.05f;
        CHECK(exr_eb1_compress_f32(in, nx, ny, EXR_EB1_ABS, eps, buf, cap, &out_len, scratch) == EXR_EB1_OK, "abs compress");
        CHECK(out_len > 0, "abs out_len");
        memset(out, 0, n * sizeof(float));
        CHECK(exr_eb1_decompress_f32(buf, out_len, out, n, &got_nx, &got_ny, scratch) == EXR_EB1_OK, "abs decompress");
        CHECK(got_nx == nx && got_ny == ny, "abs dims");
        for (i = 0; i < n; ++i) {
            if (isfinite(in[i])) {
                double err = (double)in[i] - (double)out[i];
                if (err < 0) err = -err;
                if (!(err <= (double)eps + 1e-9)) { printf("FAIL: bound at %zu in=%g out=%g err=%g eps=%g\n", i, in[i], out[i], err, eps); g_fail = 1; break; }
            } else {
                CHECK(fbits(in[i]) == fbits(out[i]), "non-finite preserved (abs)");
            }
        }
    }

    /* ---- small eps → high accuracy ---- */
    {
        float eps = 1e-3f;
        size_t k;
        /* pure smooth finite input */
        for (k = 0; k < n; ++k) in[k] = sinf((float)k * 0.1f) + 2.0f;
        CHECK(exr_eb1_compress_f32(in, nx, ny, EXR_EB1_ABS, eps, buf, cap, &out_len, scratch) == EXR_EB1_OK, "small-eps compress");
        memset(out, 0, n * sizeof(float));
        CHECK(exr_eb1_decompress_f32(buf, out_len, out, n, NULL, NULL, scratch) == EXR_EB1_OK, "small-eps decompress");
        for (k = 0; k < n; ++k) {
            double err = (double)in[k] - (double)out[k]; if (err < 0) err = -err;
            if (!(err <= (double)eps + 1e-9)) { printf("FAIL: small-eps at %zu err=%g\n", k, err); g_fail = 1; break; }
        }
    }

    /* ---- ABS with eps=0 → reversible ---- */
    CHECK(exr_eb1_compress_f32(in, nx, ny, EXR_EB1_ABS, 0.0f, buf, cap, &out_len, scratch) == EXR_EB1_OK, "eps0 compress");
    memset(out, 0, n * sizeof(float));
    CHECK(exr_eb1_decompress_f32(buf, out_len, out, n, NULL, NULL, scratch) == EXR_EB1_OK, "eps0 decompress");
    { int ok = 1; for (i = 0; i < n; ++i) ok &= fbits(in[i]) == fbits(out[i]); CHECK(ok, "eps0 bit-exact"); }

    /* ---- bad args / capacity / corrupt ---- */
    CHECK(exr_eb1_compress_f32(NULL, nx, ny, EXR_EB1_ABS, 1.0f, buf, cap, &out_len, scratch) == EXR_EB1_ERR_ARG, "null in");
    CHECK(exr_eb1_compress_f32(in, 0, ny, EXR_EB1_ABS, 1.0f, buf, cap, &out_len, scratch) == EXR_EB1_ERR_ARG, "nx=0");
    CHECK(exr_eb1_compress_f32(in, nx, ny, EXR_EB1_ABS, NAN, buf, cap, &out_len, scratch) == EXR_EB1_ERR_ARG, "eps NaN");
    CHECK(exr_eb1_compress_f32(in, nx, ny, EXR_EB1_ABS, -1.0f, buf, cap, &out_len, scratch) == EXR_EB1_ERR_ARG, "eps<0");
    CHECK(exr_eb1_compress_f32(in, nx, ny, EXR_EB1_ABS, 1.0f, buf, 8, &out_len, scratch) == EXR_EB1_ERR_CAPACITY, "tiny out_cap");
    CHECK(exr_eb1_decompress_f32(buf, 4, out, n, NULL, NULL, scratch) == EXR_EB1_ERR_CORRUPT, "short input");
    { unsigned char bad[64]; memset(bad, 0xAB, sizeof(bad)); CHECK(exr_eb1_decompress_f32(bad, sizeof(bad), out, n, NULL, NULL, scratch) == EXR_EB1_ERR_CORRUPT, "garbage"); }
    CHECK(exr_eb1_decompress_f32(buf, out_len, out, 1, NULL, NULL, scratch) == EXR_EB1_ERR_CAPACITY ||
          exr_eb1_decompress_f32(buf, out_len, out, 1, NULL, NULL, scratch) == EXR_EB1_ERR_CORRUPT, "out cap");

    CHECK(exr_eb1_bound_f32(n) >= n * 4u, "bound >= raw");
    CHECK(exr_eb1_scratch_f32(n) == n, "scratch n");


    /* ---- maxerr_achieved ---- */
    {
        float eps = 0.05f, maxerr = -1.0f; size_t k; size_t l = 0;
        float *sc = (float *)malloc(n * sizeof(float));
        for (k = 0; k < n; ++k) in[k] = sinf((float)k * 0.13f) * 3.0f + 1.5f;
        CHECK(sc != NULL, "scratch");
        if (sc) {
            CHECK(exr_eb1_compress_f32_ex(in, nx, ny, EXR_EB1_ABS, eps, buf, cap, &l, sc, &maxerr) == EXR_EB1_OK, "ex compress");
            CHECK(maxerr >= 0.0f, "maxerr set");
            CHECK(maxerr <= eps + 1e-9f, "maxerr <= eps");
        }
        free(sc);
    }


    /* ---- REL pointwise relative bound ---- */
    {
        float er = 0.02f; size_t k; size_t l = 0;
        float *sc = (float *)malloc(n * sizeof(float));
        for (k = 0; k < n; ++k) in[k] = 1.0f + 10.0f * sinf((float)k * 0.07f) + (float)(k % 5);
        CHECK(sc != NULL, "rel scratch");
        if (sc) {
            memset(out, 0, n * sizeof(float));
            CHECK(exr_eb1_compress_f32(in, nx, ny, EXR_EB1_REL, er, buf, cap, &l, sc) == EXR_EB1_OK, "rel compress");
            CHECK(exr_eb1_decompress_f32(buf, l, out, n, NULL, NULL, sc) == EXR_EB1_OK, "rel decompress");
            for (k = 0; k < n; ++k) {
                double err = (double)in[k] - (double)out[k]; if (err < 0) err = -err;
                double lim = (double)er * ((double)in[k] < 0 ? -(double)in[k] : (double)in[k]);
                if (!(err <= lim + 1e-6)) { printf("FAIL rel k=%zu in=%g out=%g err=%g lim=%g\n", k, in[k], out[k], err, lim); g_fail = 1; break; }
            }
        }
        free(sc);
    }

    free(in); free(out); free(scratch); free(buf);
    if (g_fail) { printf("test_exr_eb1: FAILED\n"); return 1; }
    printf("test_exr_eb1: OK\n");
    return 0;
}
