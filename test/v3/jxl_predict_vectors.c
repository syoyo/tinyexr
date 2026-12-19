/*
 * JPEG XL modular predictor state/value vectors for the Lean model
 * (lean/Exr/JxlPredictor.lean, lean/JxlPredictorCheck.lean).
 * Includes nanojpxl_modular.c to call pred_state_reset/props_compute/
 * predict_sample/pred_record.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_modular.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    if (n == 0) { putchar('-'); return; }
    for (size_t i = 0; i < n; ++i) {
        putchar(d[p[i] >> 4]);
        putchar(d[p[i] & 15]);
    }
}
static uint64_t rng_state = 0xbe5466cf34e90c6cULL;
static uint32_t rnd32(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}
static void put_i32(uint8_t *p, int32_t v) {
    uint32_t u = (uint32_t)v;
    p[0] = (uint8_t)(u & 255u);
    p[1] = (uint8_t)((u >> 8) & 255u);
    p[2] = (uint8_t)((u >> 16) & 255u);
    p[3] = (uint8_t)((u >> 24) & 255u);
}

static void emit_pred(uint32_t width, uint32_t height, uint32_t predictor,
                      const int32_t *samples) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_pred_state ps;
    memset(&ps, 0, sizeof ps);
    if (pred_state_reset(&ctx, &ps, width, NULL, NULL, 0, NULL, 0) != 0) return;
    uint8_t sbuf[4 * 1024], pbuf[4 * 1024];
    size_t npx = (size_t)width * height;
    if (npx > 1024) return;
    for (size_t i = 0; i < npx; ++i) {
        nj_props pr;
        memset(&pr, 0, sizeof pr);
        props_compute(&ps, &pr, 0, 0);
        int32_t pred = predict_sample(&ps, &pr, (uint8_t)predictor);
        put_i32(pbuf + 4 * i, pred);
        put_i32(sbuf + 4 * i, samples[i]);
        pred_record(&ps, &pr, samples[i]);
    }
    printf("P %u %u %u ", width, height, predictor);
    print_hex(sbuf, 4 * npx);
    putchar(' ');
    print_hex(pbuf, 4 * npx);
    putchar('\n');
}

int main(void) {
    int32_t samples[1024];
    /* Deterministic small grid for every predictor 0..13. */
    for (uint32_t pred = 0; pred <= 13; ++pred) {
        for (size_t i = 0; i < 9; ++i) {
            static const int32_t v[9] = {1, -3, 7, 4, 0, -8, 15, -2, 6};
            samples[i] = v[i];
        }
        emit_pred(3, 3, pred, samples);
    }
    /* Random grids over all predictors and edge widths/heights. */
    for (int it = 0; it < 140; ++it) {
        uint32_t width = 1 + (rnd32() % 12u);
        uint32_t height = 1 + (rnd32() % 7u);
        size_t n = (size_t)width * height;
        if (n > 1024) n = 1024;
        for (size_t i = 0; i < n; ++i) {
            int32_t r = (int32_t)(rnd32() % 2001u) - 1000;
            if ((rnd32() & 15u) == 0) r *= 20;
            samples[i] = r;
        }
        emit_pred(width, height, rnd32() % 14u, samples);
    }
    return 0;
}
