/*
 * JPEG XL entropy decoder symbol/LZ77 runtime vectors for the Lean model
 * (lean/Exr/JxlDecode.lean, lean/JxlDecodeCheck.lean).
 * Links nanojpxl_entropy.c/bits.c and uses nj_dec_init/nj_dec_begin/
 * nj_dec_read[_clustered] as the C oracle.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_internal.h"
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
typedef struct { uint8_t d[1024]; size_t nbits; } bw_t;
static void bw_init(bw_t *w) { memset(w, 0, sizeof *w); }
static void bw_put(bw_t *w, uint32_t v, int n) {
    for (int i = 0; i < n; ++i) {
        if ((v >> i) & 1u) w->d[w->nbits / 8] |= (uint8_t)(1u << (w->nbits % 8));
        w->nbits++;
    }
}
static size_t bw_bytes(const bw_t *w) { return (w->nbits + 7) / 8; }

static void write_lz_header(bw_t *w) {
    bw_put(w, 1, 1); /* lz77 enabled */
    /* min_symbol u32(224,0, 512,0, 4096,0, 8,15) => selector3, payload 0 => 8 */
    bw_put(w, 3, 2);
    bw_put(w, 0, 15);
    /* min_length u32(3,0, 4,0, 5,2, 9,8) => selector0 => 3 */
    bw_put(w, 0, 2);
    /* lz_len_conf int_config_parse(8): split_exp = 8 (log) */
    bw_put(w, 8, 4);
    /* effective num_dist = 2: direct clusters, nbits=1, values [0,0] */
    bw_put(w, 1, 1);
    bw_put(w, 1, 2);
    bw_put(w, 0, 1);
    bw_put(w, 0, 1);
    bw_put(w, 1, 1); /* use_prefix */
    /* one cluster int config log15: split_exp=1, msb=0, lsb=0 */
    bw_put(w, 1, 4);
    bw_put(w, 0, 1);
    bw_put(w, 0, 1);
    /* prefix count = 16 */
    bw_put(w, 1, 1);
    bw_put(w, 3, 4);
    bw_put(w, 7, 3);
    /* pfx_parse_simple alphabet 16: 4 symbols {0,1,2,8}, lens 2,2,2,2 */
    bw_put(w, 1, 2); /* hskip=1 simple */
    bw_put(w, 3, 2); /* nsym=4 */
    static const uint32_t syms[4] = {0, 1, 2, 8};
    for (int i = 0; i < 4; ++i) bw_put(w, syms[i], 4);
    bw_put(w, 0, 1); /* selector => lens 2,2,2,2 */
}

static uint32_t sym_rev(uint32_t sym) {
    /* canonical code for sorted {0,1,2,8} with len 2, reversed */
    uint32_t code = (sym == 0) ? 0u : (sym == 1) ? 1u : (sym == 2) ? 2u : 3u;
    return ((code & 1u) << 1) | ((code >> 1) & 1u);
}
static void write_sym(bw_t *w, uint32_t sym) {
    bw_put(w, sym_rev(sym), 2);
}

/* token stream: events are symbol values {0,1,2,8}; for an LZ trigger (8)
   the next token is the distance symbol; extra bits are supplied as arrays. */
static void write_tokens(bw_t *w, const uint32_t *toks, int nt,
                         const uint32_t *extra_bits) {
    int ei = 0;
    for (int i = 0; i < nt; ) {
        uint32_t t = toks[i++];
        write_sym(w, t);
        if (t == 8) {
            if (i >= nt) break;
            uint32_t d = toks[i++];
            write_sym(w, d);
            if (d == 2) {
                bw_put(w, extra_bits ? (extra_bits[ei++] & 1u) : 0u, 1);
            } else if (d == 8) {
                uint32_t ex = extra_bits ? (extra_bits[ei++] & 0x7fu) : 0u;
                bw_put(w, ex, 7);
            }
        } else if (t == 2) {
            bw_put(w, extra_bits ? (extra_bits[ei++] & 1u) : 0u, 1);
        }
    }
}

static void emit_decode(const uint8_t *stream, size_t len, uint32_t mode,
                        uint32_t mult, uint32_t nreads) {
    static uint8_t ws[8 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_br br = NJ_BR_INIT(stream, len);
    nj_dec dec;
    memset(&dec, 0, sizeof dec);
    int rc = nj_dec_init(&ctx, &dec, &br, 1);
    printf("D "); print_hex(stream, len);
    printf(" 1 %u %u %u", mode, mult, nreads);
    if (rc != 0) {
        printf(" 1 0\n");
        return;
    }
    nj_dec_begin(&dec, &br);
    uint32_t vals[32];
    uint32_t k = 0;
    for (; k < nreads; ++k) {
        if (mode == 0) vals[k] = nj_dec_read(&dec, &br, 0);
        else vals[k] = nj_dec_read_clustered(&dec, &br, 0, mult);
        if (br.err || dec.err) {
            k++;
            break;
        }
    }
    int ok = (k == nreads) && !br.err && !dec.err &&
             nj_dec_finalize(&dec) == 0;
    if (!ok) {
        printf(" 1 0\n");
        return;
    }
    printf(" 0 %zu", nj_br_bits_read(&br));
    for (uint32_t i = 0; i < nreads; ++i) printf(" %u", vals[i]);
    putchar('\n');
}

static uint64_t rng_state = 0x3c6ef372fe94f82bULL;
static uint32_t rnd32(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}

static void emit_case(const uint32_t *toks, int nt, const uint32_t *extra,
                      uint32_t mode, uint32_t mult, uint32_t nreads) {
    bw_t w; bw_init(&w);
    write_lz_header(&w);
    write_tokens(&w, toks, nt, extra);
    for (int i = 0; i < 256; ++i) bw_put(&w, 0, 1); /* zero padding tokens */
    emit_decode(w.d, bw_bytes(&w), mode, mult, nreads);
}

int main(void) {
    static const uint32_t e1[] = {1, 0, 1};
    static const uint32_t c1[] = {0, 1, 2, 0, 1};
    static const uint32_t c2[] = {0, 1, 8, 2};
    static const uint32_t c3[] = {0, 8, 0};
    static const uint32_t c4[] = {2, 8, 2};
    static const uint32_t c5[] = {0, 1, 8, 2, 8, 0};
    static const uint32_t c6[] = {0, 1, 8, 8};
    static const uint32_t e2[] = {1, 1, 0};
    emit_case(c1, 5, e1, 0, 0, 8);
    emit_case(c2, 4, e1, 0, 0, 8);
    emit_case(c3, 3, e1, 0, 0, 8);
    emit_case(c4, 3, e1, 0, 0, 8);
    emit_case(c5, 6, e1, 0, 0, 12);
    emit_case(c6, 4, e2, 0, 0, 10);
    /* Distance-multiplier paths using the special distance table. */
    emit_case(c2, 4, e1, 1, 1, 8);
    emit_case(c2, 4, e1, 1, 2, 8);
    emit_case(c2, 4, e1, 1, 3, 8);
    emit_case(c4, 3, e1, 1, 4, 8);
    emit_case(c5, 6, e1, 1, 5, 12);
    /* Random valid token streams with normal/LZ/distance combinations. */
    for (int it = 0; it < 140; ++it) {
        uint32_t toks[16];
        uint32_t extra[16];
        int nt = 2 + (int)(rnd32() % 11u);
        static const uint32_t normal[3] = {0, 1, 2};
        static const uint32_t all[4] = {0, 1, 2, 8};
        toks[0] = normal[rnd32() % 3u];
        toks[1] = normal[rnd32() % 3u];
        for (int i = 2; i < nt; ++i) toks[i] = all[rnd32() % 4u];
        for (int i = 0; i < 16; ++i) extra[i] = rnd32() & 0x7fu;
        uint32_t mode = rnd32() & 1u;
        uint32_t mult = mode ? (1u + (rnd32() % 7u)) : 0u;
        uint32_t nreads = 2u + (rnd32() % 14u);
        emit_case(toks, nt, extra, mode, mult, nreads);
    }
    /* Truncations of a valid LZ stream. */
    {
        bw_t w; bw_init(&w);
        write_lz_header(&w);
        write_tokens(&w, c2, 4, e1);
        for (int i = 0; i < 64; ++i) bw_put(&w, 0, 1);
        size_t len = bw_bytes(&w);
        for (size_t cut = 1; cut < len; ++cut)
            emit_decode(w.d, cut, 0, 0, 8);
    }
    return 0;
}
