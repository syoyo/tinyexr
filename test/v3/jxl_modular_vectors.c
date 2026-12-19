/*
 * JPEG XL modular stream-header vectors for the Lean model
 * (lean/Exr/JxlModular.lean, lean/JxlModularCheck.lean).
 * Includes nanojpxl_modular.c to call wp_header_read/read_header directly as
 * the reference oracle.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_internal.h"
#include "nanojpxl_modular.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t rng_state = 0x243f6a8885a308d3ULL;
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

typedef struct { uint8_t d[512]; size_t nbits; } bw_t;
static void bw_init(bw_t *w) { memset(w, 0, sizeof *w); }
static void bw_put(bw_t *w, uint32_t v, int n) {
    for (int i = 0; i < n; ++i) {
        if ((v >> i) & 1u) w->d[w->nbits / 8] |= (uint8_t)(1u << (w->nbits % 8));
        w->nbits++;
    }
}
static size_t bw_bytes(const bw_t *w) { return (w->nbits + 7) / 8; }

static void put_nt(bw_t *w, uint32_t nt) {
    if (nt == 0) {
        bw_put(w, 0, 2);
    } else if (nt == 1) {
        bw_put(w, 1, 2);
    } else if (nt >= 2 && nt <= 17) {
        bw_put(w, 2, 2);
        bw_put(w, nt - 2, 4);
    } else {
        bw_put(w, 3, 2);
        bw_put(w, (nt - 18) & 255u, 8);
    }
}

static void put_wp(bw_t *w, int use_default) {
    if (use_default) {
        bw_put(w, 1, 1);
        return;
    }
    bw_put(w, 0, 1);
    for (int i = 0; i < 7; ++i) bw_put(w, rnd32() & 31u, 5);
    for (int i = 0; i < 4; ++i) bw_put(w, rnd32() & 15u, 4);
}

static void emit_wp(const uint8_t *stream, size_t len) {
    nj_br br = NJ_BR_INIT(stream, len);
    nj_wp_header wp;
    memset(&wp, 0, sizeof wp);
    wp_header_read(&br, &wp);
    if (br.err) return;
    printf("W ");
    print_hex(stream, len);
    printf(" %u %u %u %u %u %u %u %u %u %u %u %zu\n",
           wp.p1, wp.p2, wp.p3a, wp.p3b, wp.p3c, wp.p3d, wp.p3e,
           wp.w0, wp.w1, wp.w2, wp.w3, nj_br_bits_read(&br));
}

static void emit_mod(const uint8_t *stream, size_t len) {
    nj_br br = NJ_BR_INIT(stream, len);
    nj_header h;
    memset(&h, 0, sizeof h);
    nanojpxl_result r = read_header(&br, &h);
    printf("M ");
    print_hex(stream, len);
    if (r != NANOJPXL_OK) {
        int st = (r == NANOJPXL_ERROR_UNSUPPORTED) ? 1 : 2;
        printf(" %d 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n", st);
        return;
    }
    printf(" 0 %d %zu %u %u %u %u %u %u %u %u %u %u %u %u",
           h.use_global_tree, nj_br_bits_read(&br),
           h.wp.p1, h.wp.p2, h.wp.p3a, h.wp.p3b, h.wp.p3c, h.wp.p3d,
           h.wp.p3e, h.wp.w0, h.wp.w1, h.wp.w2, h.wp.w3, h.ntransforms);
    for (uint32_t i = 0; i < h.ntransforms; ++i)
        printf(" %u %u %u", h.transforms[i].colours, h.transforms[i].deltas,
               h.transforms[i].predictor);
    putchar('\n');
}

static void put_u32_sel(bw_t *w, uint32_t sel, uint32_t payload, int n) {
    bw_put(w, sel, 2);
    if (n) bw_put(w, payload, n);
}

static void put_transform(bw_t *w, int bad_type, int bad_a, int bad_b,
                          int pred) {
    if (bad_type) bw_put(w, 0, 2);
    else bw_put(w, 1, 2);
    /* field A: u32(0,3, 8,6, 72,10, 1096,13) must be 0 */
    if (bad_a) {
        bw_put(w, 0, 2);
        bw_put(w, 1 + (rnd32() % 7u), 3);
    } else {
        bw_put(w, 0, 2);
        bw_put(w, 0, 3);
    }
    /* field B: u32(1,0, 3,0, 4,0, 1,13) must be 1 */
    if (bad_b) {
        bw_put(w, 1, 2); /* selector1 => constant 3 */
    } else {
        bw_put(w, 0, 2); /* selector0 => constant 1, zero bits */
    }
    /* colours: u32(0,8, 256,10, 1280,12, 5376,16) */
    {
        uint32_t sel = rnd32() % 4u;
        int n = (sel == 0) ? 8 : (sel == 1) ? 10 : (sel == 2) ? 12 : 16;
        put_u32_sel(w, sel, rnd32() & ((1u << n) - 1u), n);
    }
    /* deltas: u32(0,0, 1,8, 257,10, 1281,16) */
    {
        uint32_t sel = rnd32() % 4u;
        int n = (sel == 0) ? 0 : (sel == 1) ? 8 : (sel == 2) ? 10 : 16;
        put_u32_sel(w, sel, n ? (rnd32() & ((1u << n) - 1u)) : 0, n);
    }
    bw_put(w, (uint32_t)pred, 4);
}

int main(void) {
    uint8_t stream[128];

    /* Weighted predictor header: defaults, custom fields and random streams. */
    for (int it = 0; it < 60; ++it) {
        bw_t w; bw_init(&w);
        put_wp(&w, (it % 3) == 0);
        size_t len = bw_bytes(&w); if (len < 1) len = 1;
        for (size_t i = len; i < 8; ++i) w.d[len] = 0;
        emit_wp(w.d, len < 8 ? 8 : len);
    }
    for (int it = 0; it < 100; ++it) {
        for (size_t i = 0; i < 8; ++i) stream[i] = (uint8_t)rnd32();
        emit_wp(stream, 8);
    }

    /* Modular header: crafted valid headers with 0..4 palette transforms. */
    for (int it = 0; it < 180; ++it) {
        uint32_t nt = rnd32() % 5u;
        bw_t w; bw_init(&w);
        bw_put(&w, rnd32() & 1u, 1); /* use_global_tree */
        put_wp(&w, rnd32() & 1u);
        put_nt(&w, nt);
        for (uint32_t k = 0; k < nt; ++k) {
            uint32_t pred = (it % 13 == 0 && k == 0) ? 14u : (rnd32() % 14u);
            put_transform(&w, 0, 0, 0, (int)pred);
        }
        size_t len = bw_bytes(&w); if (len < 1) len = 1;
        emit_mod(w.d, len);
    }
    /* Crafted semantic rejects. */
    for (int it = 0; it < 80; ++it) {
        bw_t w; bw_init(&w);
        bw_put(&w, rnd32() & 1u, 1);
        put_wp(&w, rnd32() & 1u);
        int kind = it % 5;
        if (kind == 0) {
            static const uint32_t badnt[] = {5, 18, 19, 100, 273};
            put_nt(&w, badnt[rnd32() % 5u]);
        } else {
            put_nt(&w, 1 + (rnd32() % 4u));
            if (kind == 1) {
                /* first transform bad type, remaining transforms maybe */
                uint32_t nt = 1;
                bw_put(&w, 0, 2);
                (void)nt;
            } else if (kind == 2) {
                put_transform(&w, 0, 1, 0, 0);
            } else if (kind == 3) {
                put_transform(&w, 0, 0, 1, 0);
            } else {
                put_transform(&w, 0, 0, 0, 14 + (int)(rnd32() & 1u));
            }
        }
        size_t len = bw_bytes(&w); if (len < 1) len = 1;
        emit_mod(w.d, len);
    }
    /* Random streams (mostly rejects, varied statuses). */
    for (int it = 0; it < 220; ++it) {
        size_t len = 1 + (rnd32() % 20u);
        for (size_t i = 0; i < len; ++i) stream[i] = (uint8_t)rnd32();
        emit_mod(stream, len);
    }
    /* Truncations of a valid multi-transform header. */
    {
        bw_t w; bw_init(&w);
        bw_put(&w, 1, 1);
        put_wp(&w, 0);
        put_nt(&w, 4);
        for (int k = 0; k < 4; ++k) put_transform(&w, 0, 0, 0, k * 3);
        size_t len = bw_bytes(&w);
        for (size_t cut = 0; cut < len; ++cut) {
            if (cut % 2 == 0 || cut + 3 >= len) emit_mod(w.d, cut);
        }
        emit_mod(w.d, len);
    }
    return 0;
}
