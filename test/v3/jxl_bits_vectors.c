/*
 * JPEG XL codestream bit-reader/U32/U64/size-header vectors for the Lean
 * model (lean/Exr/JxlBits.lean, lean/JxlBitsCheck.lean).  Uses nanojpxl's
 * internal nj_br_* and nj_read_size as the C oracle.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_internal.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t rng_state = 0x123456789abcdef0ULL;
static uint32_t rnd32(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}

static void print_hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        putchar(d[p[i] >> 4]);
        putchar(d[p[i] & 15]);
    }
}

typedef struct {
    uint8_t d[32];
    size_t nbits;
} bw_t;

static void bw_init(bw_t *w) { memset(w, 0, sizeof *w); }
static void bw_put(bw_t *w, uint64_t v, int n) {
    for (int i = 0; i < n; ++i) {
        if ((v >> i) & 1ULL) w->d[w->nbits / 8] |= (uint8_t)(1u << (w->nbits % 8));
        w->nbits++;
    }
}
static size_t bw_size(const bw_t *w) { return (w->nbits + 7) / 8; }
static void emit_u32(const uint8_t *data, size_t len,
                     uint32_t c0, int n0, uint32_t c1, int n1,
                     uint32_t c2, int n2, uint32_t c3, int n3) {
    nj_br br = NJ_BR_INIT(data, len);
    uint32_t v = nj_br_u32(&br, c0, n0, c1, n1, c2, n2, c3, n3);
    if (br.err) return;
    printf("U ");
    print_hex(data, len);
    printf(" %u %d %u %d %u %d %u %d %u %zu\n",
           c0, n0, c1, n1, c2, n2, c3, n3, v, nj_br_bits_read(&br));
}

static void emit_u64(const uint8_t *data, size_t len) {
    nj_br br = NJ_BR_INIT(data, len);
    uint64_t v = nj_br_u64(&br);
    if (br.err) return;
    printf("W ");
    print_hex(data, len);
    printf(" %llu %zu\n", (unsigned long long)v, nj_br_bits_read(&br));
}

static void emit_size(const uint8_t *data, size_t len) {
    nj_br br = NJ_BR_INIT(data, len);
    uint32_t w = 0, h = 0;
    nj_read_size(&br, &w, &h);
    if (br.err) return;
    printf("S ");
    print_hex(data, len);
    printf(" %u %u %zu\n", w, h, nj_br_bits_read(&br));
}

int main(void) {
    uint8_t data[32];
    bw_t bw;

    /* U32 selectors/widths: crafted selector choices plus random streams. */
    for (int sel = 0; sel < 4; ++sel)
    for (int it = 0; it < 24; ++it) {
        uint32_t c[4];
        int n[4];
        for (int i = 0; i < 4; ++i) {
            n[i] = (int)(rnd32() % 31); /* 0..30 */
            c[i] = rnd32() & ((n[i] == 0) ? 0u : ((1u << n[i]) - 1u));
            if (n[i] == 0) c[i] = rnd32();
        }
        for (size_t i = 0; i < sizeof data; ++i) data[i] = (uint8_t)(rnd32() & 255);
        data[0] = (uint8_t)((data[0] & ~3u) | (unsigned)sel);
        emit_u32(data, 16, c[0], n[0], c[1], n[1], c[2], n[2], c[3], n[3]);
    }
    for (int it = 0; it < 48; ++it) {
        uint32_t c[4]; int n[4];
        for (int i = 0; i < 4; ++i) {
            n[i] = (int)(rnd32() % 31);
            c[i] = rnd32() & ((n[i] == 0) ? 0u : ((1u << n[i]) - 1u));
        }
        for (size_t i = 0; i < sizeof data; ++i) data[i] = (uint8_t)(rnd32() & 255);
        emit_u32(data, 16, c[0], n[0], c[1], n[1], c[2], n[2], c[3], n[3]);
    }

    /* U64: selectors 0,1,2, and selector 3 with controlled loop lengths. */
    for (int sel = 0; sel < 3; ++sel) {
        for (int it = 0; it < 24; ++it) {
            for (size_t i = 0; i < sizeof data; ++i) data[i] = (uint8_t)(rnd32() & 255);
            data[0] = (uint8_t)((data[0] & ~3u) | (unsigned)sel);
            emit_u64(data, 16);
        }
    }
    for (int ones = 0; ones <= 7; ++ones) {
        for (int it = 0; it < 12; ++it) {
            bw_init(&bw);
            bw_put(&bw, 3, 2);             /* selector 3 */
            bw_put(&bw, rnd32() & 0xfffu, 12);
            if (ones < 7) {
                for (int k = 0; k < ones; ++k) {
                    bw_put(&bw, 1, 1);
                    bw_put(&bw, rnd32() & 0xffu, 8);
                }
                bw_put(&bw, 0, 1);
            } else {
                for (int k = 0; k < 6; ++k) {
                    bw_put(&bw, 1, 1);
                    bw_put(&bw, rnd32() & 0xffu, 8);
                }
                bw_put(&bw, 1, 1);
                bw_put(&bw, rnd32() & 0xfu, 4);
            }
            size_t len = bw_size(&bw);
            if (len < 1) len = 1;
            emit_u64(bw.d, len);
        }
    }
    for (int it = 0; it < 48; ++it) {
        for (size_t i = 0; i < sizeof data; ++i) data[i] = (uint8_t)(rnd32() & 255);
        emit_u64(data, 16);
    }

    /* Size header: all ratio values, div8 both ways, U32 selectors. */
    for (int div8 = 0; div8 <= 1; ++div8)
    for (int ratio = 0; ratio < 8; ++ratio)
    for (int selH = 0; selH < 4; ++selH) {
        for (int it = 0; it < 2; ++it) {
            bw_init(&bw);
            bw_put(&bw, (unsigned)div8, 1);
            if (div8) {
                bw_put(&bw, rnd32() & 31u, 5);
            } else {
                int nH = (selH == 0) ? 9 : (selH == 1) ? 13 : (selH == 2) ? 18 : 30;
                bw_put(&bw, (unsigned)selH, 2);
                bw_put(&bw, rnd32() & ((nH == 30) ? 0x3fffffffu : ((1u << nH) - 1u)), nH);
            }
            bw_put(&bw, (unsigned)ratio, 3);
            if (ratio == 0) {
                if (div8) {
                    bw_put(&bw, rnd32() & 31u, 5);
                } else {
                    int selW = (int)(rnd32() % 4u);
                    int nW = (selW == 0) ? 9 : (selW == 1) ? 13 : (selW == 2) ? 18 : 30;
                    bw_put(&bw, (unsigned)selW, 2);
                    bw_put(&bw, rnd32() & ((nW == 30) ? 0x3fffffffu : ((1u << nW) - 1u)), nW);
                }
            }
            size_t len = bw_size(&bw);
            emit_size(bw.d, len);
        }
    }
    for (int it = 0; it < 64; ++it) {
        for (size_t i = 0; i < sizeof data; ++i) data[i] = (uint8_t)(rnd32() & 255);
        emit_size(data, 16);
    }
    return 0;
}
