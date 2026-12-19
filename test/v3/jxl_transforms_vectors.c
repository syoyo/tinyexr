/*
 * JPEG XL modular palette-transform chain vectors for the Lean model
 * (lean/Exr/JxlTransforms.lean, lean/JxlTransformsCheck.lean).
 * Includes nanojpxl_modular.c and calls nj_invert_transforms directly.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_modular.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t rng_state = 0xa5a5a5a55a5a5a5aULL;
static uint32_t rnd32(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}
static void print_hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    if (n == 0) { putchar('-'); return; }
    for (size_t i = 0; i < n; ++i) {
        putchar(d[p[i] >> 4]);
        putchar(d[p[i] & 15]);
    }
}
static void put_u32(uint8_t *buf, size_t *p, uint32_t v) {
    buf[(*p)++] = (uint8_t)(v & 255u);
    buf[(*p)++] = (uint8_t)((v >> 8) & 255u);
    buf[(*p)++] = (uint8_t)((v >> 16) & 255u);
    buf[(*p)++] = (uint8_t)((v >> 24) & 255u);
}
static void put_i32(uint8_t *buf, size_t *p, int32_t v) { put_u32(buf, p, (uint32_t)v); }

static nj_wp_header random_wp(int it) {
    nj_wp_header wp;
    if (it % 4 == 0) {
        wp.p1 = 16; wp.p2 = 10; wp.p3a = 7; wp.p3b = 7; wp.p3c = 7;
        wp.p3d = 0; wp.p3e = 0;
        wp.w0 = 13; wp.w1 = 12; wp.w2 = 12; wp.w3 = 12;
    } else if (it % 11 == 0) {
        memset(&wp, 0, sizeof wp);
    } else {
        wp.p1 = rnd32() % 32u; wp.p2 = rnd32() % 32u;
        wp.p3a = rnd32() % 32u; wp.p3b = rnd32() % 32u;
        wp.p3c = rnd32() % 32u; wp.p3d = rnd32() % 32u;
        wp.p3e = rnd32() % 32u;
        wp.w0 = rnd32() % 16u; wp.w1 = rnd32() % 16u;
        wp.w2 = rnd32() % 16u; wp.w3 = rnd32() % 16u;
    }
    return wp;
}

static size_t serialize_chans(uint8_t *out, uint32_t n,
                              const nj_mchan *chs) {
    size_t p = 0;
    put_u32(out, &p, n);
    for (uint32_t i = 0; i < n; ++i) {
        put_u32(out, &p, chs[i].w);
        put_u32(out, &p, chs[i].h);
        put_u32(out, &p, (uint32_t)chs[i].stride);
        put_u32(out, &p, (uint32_t)chs[i].len);
        for (size_t j = 0; j < chs[i].len; ++j)
            put_i32(out, &p, chs[i].data[j]);
    }
    return p;
}

static void emit_case(int it, int valid) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    uint32_t depth = (rnd32() & 1u) ? 16u : 24u;
    uint32_t T = rnd32() % 5u;
    if (!valid) {
        T = 1u + (rnd32() % 4u);
    }
    nj_header h;
    memset(&h, 0, sizeof h);
    h.ntransforms = T;
    h.wp = random_wp(it);
    h.use_global_tree = 0;
    for (uint32_t i = 0; i < T; ++i) {
        h.transforms[i].colours = 1u + (rnd32() % 5u);
        h.transforms[i].deltas = rnd32() % (h.transforms[i].colours + 1u);
        h.transforms[i].predictor = rnd32() % 14u;
    }
    nj_channels cl;
    memset(&cl, 0, sizeof cl);
    uint32_t nch;
    if (valid) {
        uint32_t minn = T + 1u;
        uint32_t extra = (rnd32() % 3u);
        nch = minn + extra;
        if (nch > NJ_MAX_TRANSFORMS + 1u) nch = NJ_MAX_TRANSFORMS + 1u;
        if (nch < minn) nch = minn;
    } else {
        nch = rnd32() % (T + 1u); /* <= T: cannot supply table+index */
    }
    static int32_t data[NJ_MAX_TRANSFORMS + 1u][32];
    cl.n = nch;
    for (uint32_t i = 0; i < nch; ++i) {
        uint32_t w = 1u + (rnd32() % 6u);
        uint32_t hh = 1u + (rnd32() % 3u);
        uint32_t stride = w + (rnd32() % 3u);
        if ((size_t)stride * hh > 32u) return;
        for (int j = 0; j < 32; ++j) {
            uint32_t k = rnd32() % 17u;
            if (k == 0) data[i][j] = INT32_MIN;
            else if (k == 1) data[i][j] = INT32_MAX;
            else if (k == 2) data[i][j] = 0;
            else if (k == 3) data[i][j] = (int32_t)(rnd32() % 200001u) - 100000;
            else data[i][j] = (int32_t)(rnd32() % 21u) - 10;
        }
        cl.chans[i].data = data[i];
        cl.chans[i].len = 32;
        cl.chans[i].stride = stride;
        cl.chans[i].w = w;
        cl.chans[i].h = hh;
    }
    uint8_t inbuf[4096], finbuf[4096], outbuf[1024];
    size_t inlen = serialize_chans(inbuf, nch, cl.chans);
    nj_mchan out;
    memset(&out, 0, sizeof out);
    nanojpxl_result r = nj_invert_transforms(&ctx, &h, &cl, depth, &out);
    int ok = (r == NANOJPXL_OK);
    if (!valid && ok) return; /* only keep intended rejects */
    uint8_t cfg[256];
    size_t cp = 0;
    put_u32(cfg, &cp, depth);
    put_u32(cfg, &cp, T);
    for (uint32_t i = 0; i < NJ_MAX_TRANSFORMS; ++i) {
        put_u32(cfg, &cp, i < T ? h.transforms[i].colours : 0u);
        put_u32(cfg, &cp, i < T ? h.transforms[i].deltas : 0u);
        put_u32(cfg, &cp, i < T ? h.transforms[i].predictor : 0u);
    }
    put_u32(cfg, &cp, h.wp.p1); put_u32(cfg, &cp, h.wp.p2);
    put_u32(cfg, &cp, h.wp.p3a); put_u32(cfg, &cp, h.wp.p3b);
    put_u32(cfg, &cp, h.wp.p3c); put_u32(cfg, &cp, h.wp.p3d);
    put_u32(cfg, &cp, h.wp.p3e);
    put_u32(cfg, &cp, h.wp.w0); put_u32(cfg, &cp, h.wp.w1);
    put_u32(cfg, &cp, h.wp.w2); put_u32(cfg, &cp, h.wp.w3);
    size_t finlen = 0, outlen = 0;
    if (ok) {
        finlen = serialize_chans(finbuf, nch, cl.chans);
        outlen = serialize_chans(outbuf, 1, &out);
    }
    printf("T ");
    print_hex(cfg, cp);
    putchar(' ');
    print_hex(inbuf, inlen);
    printf(" %d ", ok ? 0 : 1);
    if (ok) {
        print_hex(finbuf, finlen);
        putchar(' ');
        print_hex(outbuf, outlen);
    } else {
        printf("- -");
    }
    putchar('\n');
}

int main(void) {
    for (int it = 0; it < 100; ++it) emit_case(it, 1);
    for (int it = 0; it < 24; ++it) emit_case(100 + it, 0);
    return 0;
}
