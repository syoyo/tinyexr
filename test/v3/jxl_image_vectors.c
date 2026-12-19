/*
 * JPEG XL codestream image-header and frame-header vectors for the Lean model
 * (lean/Exr/JxlImageHeader.lean, lean/JxlImageHeaderCheck.lean).
 * Includes nanojpxl_decode.c to call read_image_header/read_frame_header.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_decode.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t rng_state = 0xa4093822299f31d0ULL;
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
static void put_u32_sel(bw_t *w, uint32_t sel, uint32_t payload, int n) {
    bw_put(w, sel, 2);
    if (n) bw_put(w, payload, n);
}
static void put_u64_zero(bw_t *w) { bw_put(w, 0, 2); }
static void put_u64_one(bw_t *w) { bw_put(w, 1, 2); bw_put(w, 0, 4); }
static void put_enum(bw_t *w, uint32_t v) {
    if (v == 0) put_u32_sel(w, 0, 0, 0);
    else if (v == 1) put_u32_sel(w, 1, 0, 0);
    else if (v < 18) put_u32_sel(w, 2, v - 2, 4);
    else put_u32_sel(w, 3, v - 18, 6);
}

static void emit_image(const uint8_t *stream, size_t len) {
    nj_br br = NJ_BR_INIT(stream, len);
    uint32_t w = 0, h = 0;
    nanojpxl_sample_type type = NANOJPXL_UINT16;
    nanojpxl_result r = read_image_header(&br, &w, &h, &type);
    int st = r == NANOJPXL_OK ? 0 :
             r == NANOJPXL_ERROR_UNSUPPORTED ? 1 : 2;
    printf("I "); print_hex(stream, len);
    if (st == 0)
        printf(" 0 %u %u %u %zu\n", w, h, (unsigned)type, nj_br_bits_read(&br));
    else
        printf(" %d 0 0 0 0\n", st);
}
static void emit_frame(const uint8_t *stream, size_t len) {
    nj_br br = NJ_BR_INIT(stream, len);
    uint32_t shift = 0;
    nanojpxl_result r = read_frame_header(&br, &shift);
    int st = r == NANOJPXL_OK ? 0 :
             r == NANOJPXL_ERROR_UNSUPPORTED ? 1 : 2;
    printf("F "); print_hex(stream, len);
    if (st == 0) printf(" 0 %u %zu\n", shift, nj_br_bits_read(&br));
    else printf(" %d 0 0\n", st);
}

static void put_size(bw_t *w, int *out_div8, uint32_t *out_ratio) {
    int div8 = rnd32() & 1u;
    bw_put(w, (uint32_t)div8, 1);
    if (div8) bw_put(w, rnd32() & 31u, 5);
    else {
        put_u32_sel(w, 0, rnd32() & 511u, 9);
    }
    uint32_t ratio = rnd32() & 7u;
    bw_put(w, ratio, 3);
    if (ratio == 0) {
        if (div8) bw_put(w, rnd32() & 31u, 5);
        else put_u32_sel(w, 0, rnd32() & 511u, 9);
    }
    if (out_div8) *out_div8 = div8;
    if (out_ratio) *out_ratio = ratio;
}

static void put_u64_huge(bw_t *w) {
    bw_put(w, 3, 2);      /* selector 3 */
    bw_put(w, 0, 12);     /* low 12 bits */
    for (int i = 0; i < 4; ++i) {
        bw_put(w, 1, 1);  /* continue */
        bw_put(w, (i == 3) ? 1u : 0u, 8);
    }
    bw_put(w, 0, 1);      /* terminate at shift 44 */
}

static void put_extensions_valid(bw_t *w, int variant) {
    if (variant == 0) { put_u64_zero(w); return; }
    /* mask bit0 set, one extension of n=1 bit */
    put_u64_one(w);
    put_u64_one(w);
    bw_put(w, 0, 1); /* skipped bit */
}

static void put_image_bits(bw_t *w, int variant) {
    bw_init(w);
    int div8 = 0; uint32_t ratio = 0;
    if (variant == 12) bw_put(w, 0x1234, 16);
    else bw_put(w, 0x0aff, 16);
    if (variant == 13) {
        /* truncated after signature: emit partial size bits only */
        bw_put(w, 0, 1); /* div8 */
        return;
    }
    put_size(w, &div8, &ratio);
    /* default metadata */
    bw_put(w, variant == 1 ? 1u : 0u, 1);
    if (variant == 1) return;
    /* extra fields */
    bw_put(w, variant == 2 ? 1u : 0u, 1);
    if (variant == 2) return;
    int is_float = (variant == 3 || variant == 4) ? 1 : (int)(rnd32() & 1u);
    bw_put(w, (uint32_t)is_float, 1);
    if (is_float) {
        if (variant == 3) {
            /* bits = 24 via selector 2 */
            put_u32_sel(w, 2, 0, 0);
            bw_put(w, 4, 4); /* exponent 5 */
        } else if (variant == 4) {
            put_u32_sel(w, 1, 0, 0); /* bits 16 */
            bw_put(w, 3, 4); /* exponent 4 (bad) */
        } else if (rnd32() & 1u) {
            put_u32_sel(w, 1, 0, 0); /* bits16 */
            bw_put(w, 4, 4); /* exponent 5 */
        } else {
            put_u32_sel(w, 0, 0, 0); /* bits32 */
            bw_put(w, 7, 4); /* exponent 8 */
        }
    } else {
        if (variant == 5) put_u32_sel(w, 0, 0, 0); /* bits8 bad */
        else put_u32_sel(w, 3, 15, 6); /* 1+15=16 */
    }
    bw_put(w, rnd32() & 1u, 1); /* 16-bit buffers ignored */
    if (variant == 6) put_u32_sel(w, 1, 0, 0); /* extra=1 bad */
    else put_u32_sel(w, 0, 0, 0);
    bw_put(w, variant == 7 ? 1u : 0u, 1); /* XYB */
    bw_put(w, variant == 8 ? 1u : 0u, 1); /* default colour */
    bw_put(w, variant == 9 ? 1u : 0u, 1); /* ICC */
    if (variant == 10) put_enum(w, 0); /* gray != 1 */
    else put_enum(w, 1);
    uint32_t white = rnd32() % 5u;
    put_enum(w, white);
    if (white == 2) {
        for (int i = 0; i < 2; ++i) {
            uint32_t sel = rnd32() % 4u;
            int n = (sel == 0) ? 19 : (sel == 1) ? 19 : (sel == 2) ? 20 : 21;
            put_u32_sel(w, sel, rnd32() & ((1u << n) - 1u), n);
        }
    }
    if (rnd32() & 1u) {
        bw_put(w, 1, 1);
        bw_put(w, rnd32() & 0xffffffu, 24);
    } else {
        bw_put(w, 0, 1);
        put_enum(w, rnd32() % 20u);
    }
    put_enum(w, rnd32() % 20u); /* rendering intent */
    if (variant == 16) {
        put_u64_one(w);
        put_u64_huge(w);
        return;
    }
    put_extensions_valid(w, (variant == 15) ? 1 : 0);
    if (variant == 11) {
        bw_put(w, 0, 1);
        bw_put(w, 1, 3); /* extra extra must be 0 */
    } else if (rnd32() & 1u) {
        bw_put(w, 1, 1);
    } else {
        bw_put(w, 0, 1);
        bw_put(w, 0, 3);
    }
}

static void put_frame_bits(bw_t *w, int variant) {
    bw_init(w);
    bw_put(w, variant == 1 ? 1u : 0u, 1); /* VarDCT default must 0 */
    if (variant == 1) return;
    bw_put(w, variant == 2 ? 1u : 0u, 2); /* regular frame == 0 */
    if (variant == 2) return;
    bw_put(w, variant == 3 ? 0u : 1u, 1); /* Modular == 1 */
    if (variant == 3) return;
    if (variant == 4) put_u64_one(w); else put_u64_zero(w);
    if (variant == 4) return;
    bw_put(w, variant == 5 ? 1u : 0u, 1); /* YCbCr */
    if (variant == 5) return;
    if (variant == 6) put_u32_sel(w, 1, 0, 0); /* 2 != 1 */
    else put_u32_sel(w, 0, 0, 0);
    if (variant == 6) return;
    bw_put(w, rnd32() & 3u, 2); /* group_shift */
    if (variant == 7) put_u32_sel(w, 1, 0, 0); /* passes 2 !=1 */
    else put_u32_sel(w, 0, 0, 0);
    if (variant == 7) return;
    bw_put(w, variant == 8 ? 1u : 0u, 1); /* crop */
    if (variant == 8) return;
    if (variant == 9) put_u32_sel(w, 1, 0, 0); /* replace 1 !=0 */
    else put_u32_sel(w, 0, 0, 0);
    if (variant == 9) return;
    bw_put(w, variant == 10 ? 0u : 1u, 1); /* only frame must 1 */
    if (variant == 10) return;
    uint32_t name = rnd32() % 9u;
    if (name < 16) { put_u32_sel(w, 1, name, 4); }
    else { put_u32_sel(w, 0, 0, 0); name = 0; }
    for (uint32_t i = 0; i < name * 8; ++i) bw_put(w, 0, 1);
    bw_put(w, variant == 11 ? 1u : 0u, 1); /* default filters */
    if (variant == 11) return;
    bw_put(w, variant == 12 ? 1u : 0u, 1); /* gaborish */
    if (variant == 12) return;
    bw_put(w, variant == 13 ? 1u : 0u, 2); /* epf must 0 */
    if (variant == 13) return;
    if (variant == 15) {
        put_u64_one(w);
        put_u64_huge(w);
        return;
    }
    put_extensions_valid(w, (variant == 14) ? 1 : 0);
    put_extensions_valid(w, 0);
}

int main(void) {
    uint8_t stream[128];
    /* Valid image headers, plus structured semantic/corrupt cases. */
    for (int it = 0; it < 120; ++it) {
        int variant = (it % 8 == 0) ? (1 + (int)(rnd32() % 12u)) : 0;
        bw_t w; put_image_bits(&w, variant);
        size_t len = bw_bytes(&w); if (len < 1) len = 1;
        emit_image(w.d, len);
    }
    for (int variant = 1; variant <= 16; ++variant) {
        for (int k = 0; k < 4; ++k) {
            bw_t w; put_image_bits(&w, variant);
            size_t len = bw_bytes(&w); if (len < 1) len = 1;
            emit_image(w.d, len);
        }
    }
    /* Valid/crafted image truncations. */
    {
        bw_t w; put_image_bits(&w, 0);
        size_t len = bw_bytes(&w);
        for (size_t cut = 0; cut < len; ++cut)
            if (cut % 2 == 0 || cut + 2 >= len) emit_image(w.d, cut);
        emit_image(w.d, len);
    }
    /* Random image streams. */
    for (int it = 0; it < 180; ++it) {
        size_t len = rnd32() % 18u;
        for (size_t i = 0; i < len; ++i) stream[i] = (uint8_t)rnd32();
        emit_image(stream, len);
    }

    /* Valid frame headers and structured semantic rejects. */
    for (int it = 0; it < 100; ++it) {
        int variant = (it % 7 == 0) ? (1 + (int)(rnd32() % 15u)) : 0;
        bw_t w; put_frame_bits(&w, variant);
        size_t len = bw_bytes(&w); if (len < 1) len = 1;
        emit_frame(w.d, len);
    }
    for (int variant = 1; variant <= 15; ++variant) {
        for (int k = 0; k < 3; ++k) {
            bw_t w; put_frame_bits(&w, variant);
            size_t len = bw_bytes(&w); if (len < 1) len = 1;
            emit_frame(w.d, len);
        }
    }
    /* Frame truncations. */
    {
        bw_t w; put_frame_bits(&w, 0);
        size_t len = bw_bytes(&w);
        for (size_t cut = 0; cut < len; ++cut)
            if (cut % 2 == 0 || cut + 2 >= len) emit_frame(w.d, cut);
        emit_frame(w.d, len);
    }
    /* Random frame streams. */
    for (int it = 0; it < 180; ++it) {
        size_t len = rnd32() % 18u;
        for (size_t i = 0; i < len; ++i) stream[i] = (uint8_t)rnd32();
        emit_frame(stream, len);
    }
    return 0;
}
