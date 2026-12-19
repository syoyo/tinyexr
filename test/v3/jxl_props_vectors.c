/*
 * JPEG XL modular predictor property cache and extra-channel property
 * vectors for the Lean model (lean/Exr/JxlProps.lean,
 * lean/JxlPropsCheck.lean).
 * Includes nanojpxl_modular.c to call props_compute/props_get_extra and the
 * predictor loop.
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
static uint64_t rng_state = 0x94d049bb133111ebULL;
static uint32_t rnd32(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}
static void put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 255u);
    p[1] = (uint8_t)((v >> 8) & 255u);
    p[2] = (uint8_t)((v >> 16) & 255u);
    p[3] = (uint8_t)((v >> 24) & 255u);
}
static void put_i32(uint8_t *p, int32_t v) { put_u32(p, (uint32_t)v); }
static void put_i64(uint8_t *p, int64_t v) {
    uint64_t u = (uint64_t)v;
    for (int i = 0; i < 8; ++i) p[i] = (uint8_t)((u >> (8 * i)) & 255u);
}

static nj_wp_header random_wp(int force_default) {
    nj_wp_header wp;
    if (force_default) {
        wp.p1 = 16; wp.p2 = 10; wp.p3a = 7; wp.p3b = 7; wp.p3c = 7;
        wp.p3d = 0; wp.p3e = 0;
        wp.w0 = 13; wp.w1 = 12; wp.w2 = 12; wp.w3 = 12;
    } else {
        wp.p1 = rnd32() % 32u;
        wp.p2 = rnd32() % 32u;
        wp.p3a = rnd32() % 32u;
        wp.p3b = rnd32() % 32u;
        wp.p3c = rnd32() % 32u;
        wp.p3d = rnd32() % 32u;
        wp.p3e = rnd32() % 32u;
        wp.w0 = rnd32() % 16u;
        wp.w1 = rnd32() % 16u;
        wp.w2 = rnd32() % 16u;
        wp.w3 = rnd32() % 16u;
    }
    return wp;
}

static int32_t rand_sample(void) {
    uint32_t k = rnd32() % 14u;
    if (k == 0) return INT32_MIN;
    if (k == 1) return INT32_MAX;
    if (k == 2) return 0;
    if (k == 3) return -1;
    if (k == 4) return 1;
    int32_t r = (int32_t)(rnd32() % 2001u) - 1000;
    if ((rnd32() & 15u) == 0) r *= 1000;
    return r;
}

static void emit_props(uint8_t *p, const nj_props *pr) {
    for (int i = 0; i < 16; ++i) { put_i32(p + 4 * i, pr->cache[i]); }
    put_u32(p + 64, pr->has_sc ? 1u : 0u);
    put_u32(p + 68, 0u);
    put_i64(p + 72, pr->sc.prediction);
    put_i32(p + 80, pr->sc.max_error);
    put_u32(p + 84, 0u);
    for (int i = 0; i < 4; ++i) put_i64(p + 88 + 8 * i, pr->sc.subpred[i]);
}

static void emit_grid(int weighted, int it) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    uint32_t width = 1u + (rnd32() % 6u);
    uint32_t height = 1u + (rnd32() % 5u);
    uint32_t npx = width * height;
    nj_wp_header wp = random_wp((it % 4) == 0);
    nj_pred_state ps;
    nj_pred_state_zero(&ps);
    if (pred_state_reset(&ctx, &ps, width, weighted ? &wp : NULL,
                         NULL, 0, NULL, 0) != 0)
        return;
    int32_t samples[64];
    uint8_t sbuf[4 * 64], pbuf[120 * 64];
    for (uint32_t i = 0; i < npx; ++i) samples[i] = rand_sample();
    int32_t channel = (it % 13 == 0) ? rand_sample()
                      : (int32_t)(rnd32() % 7u) - 1;
    int32_t stream_idx = (it % 17 == 0) ? rand_sample()
                         : (int32_t)(rnd32() % 5u) - 1;
    for (uint32_t i = 0; i < npx; ++i) {
        nj_props pr;
        memset(&pr, 0, sizeof pr);
        props_compute(&ps, &pr, channel, stream_idx);
        emit_props(pbuf + 120u * i, &pr);
        put_i32(sbuf + 4u * i, samples[i]);
        pred_record(&ps, &pr, samples[i]);
    }
    printf("P %d %u %u %u %u %u %u %u %u %u %u %u %u %u %d %d ",
           weighted, width, height,
           wp.p1, wp.p2, wp.p3a, wp.p3b, wp.p3c, wp.p3d, wp.p3e,
           wp.w0, wp.w1, wp.w2, wp.w3,
           channel, stream_idx);
    print_hex(sbuf, 4u * npx);
    putchar(' ');
    print_hex(pbuf, 120u * npx);
    putchar('\n');
}

static void emit_extra(int it) {
    nj_pred_state ps;
    nj_pred_state_zero(&ps);
    uint32_t nchans = 1u + (rnd32() % 6u);
    uint32_t nprev = rnd32() % 6u;
    if (it % 11 == 0) nprev = 0;
    static nj_mchan chans[6];
    static int32_t data[6][128];
    memset(chans, 0, sizeof chans);
    for (uint32_t ci = 0; ci < nchans; ++ci) {
        uint32_t w = (it % 29 == 0 && ci == 0) ? 0u : (1u + (rnd32() % 5u));
        uint32_t h = 1u + (rnd32() % 4u);
        uint32_t stride = w + (rnd32() % 3u);
        if (stride == 0) stride = 1;
        uint32_t len = stride * h;
        if (len == 0) len = 1;
        if (len > 128) len = 128;
        for (uint32_t j = 0; j < len; ++j) {
            uint32_t k = rnd32() % 10u;
            if (k == 0) data[ci][j] = INT32_MIN;
            else if (k == 1) data[ci][j] = INT32_MAX;
            else if (k == 2) data[ci][j] = 0;
            else data[ci][j] = (int32_t)(rnd32() % 401u) - 200;
        }
        chans[ci].data = data[ci];
        chans[ci].len = len;
        chans[ci].stride = stride;
        chans[ci].w = w;
        chans[ci].h = h;
    }
    ps.chans = chans;
    ps.nchans = nchans;
    uint32_t prev[5] = {0, 0, 0, 0, 0};
    for (uint32_t i = 0; i < nprev && i < 5; ++i)
        prev[i] = rnd32() % nchans;
    ps.nprev = nprev;
    for (uint32_t i = 0; i < 5; ++i) ps.prev[i] = prev[i];
    uint32_t x = (rnd32() % 10u == 0) ? (rnd32() % 9u) : (rnd32() % 5u);
    uint32_t y = (rnd32() % 10u == 0) ? (rnd32() % 9u) : (rnd32() % 4u);
    if (it % 7 == 0) x = 0;
    if (it % 9 == 0) y = 0;
    if (it % 13 == 0) { x = 0; y = 0; }
    ps.x = x;
    ps.y = y;
    uint32_t prop_extra = rnd32() % (nprev * 4u + 9u);
    int32_t val = props_get_extra(&ps, prop_extra);

    uint8_t ctxbuf[4096];
    uint8_t *p = ctxbuf;
    put_u32(p, x); p += 4;
    put_u32(p, y); p += 4;
    put_u32(p, nprev); p += 4;
    for (int i = 0; i < 5; ++i) { put_u32(p, prev[i]); p += 4; }
    put_u32(p, nchans); p += 4;
    for (uint32_t ci = 0; ci < nchans; ++ci) {
        put_u32(p, chans[ci].w); p += 4;
        put_u32(p, chans[ci].h); p += 4;
        put_u32(p, (uint32_t)chans[ci].stride); p += 4;
        put_u32(p, (uint32_t)chans[ci].len); p += 4;
        for (uint32_t j = 0; j < chans[ci].len; ++j) {
            put_i32(p, data[ci][j]); p += 4;
        }
    }
    printf("E %u ", prop_extra);
    print_hex(ctxbuf, (size_t)(p - ctxbuf));
    printf(" %d\n", val);
}

int main(void) {
    for (int it = 0; it < 60; ++it) emit_grid(0, it);
    for (int it = 0; it < 80; ++it) emit_grid(1, it);
    for (int it = 0; it < 240; ++it) emit_extra(it);
    return 0;
}
