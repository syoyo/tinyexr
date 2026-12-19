/*
 * JPEG XL modular top-level nj_decode_channels dispatch vectors for the Lean
 * model (lean/Exr/JxlDecodeChannels.lean, lean/JxlDecodeChannelsCheck.lean).
 * Includes nanojpxl_modular.c and exercises RLE, weighted LUT/tree-walk and
 * generic channel paths plus finalization failure.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_modular.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t d[2048]; size_t nbits; } bw_t;
static void bw_init(bw_t *w) { memset(w, 0, sizeof *w); }
static void bw_put(bw_t *w, uint32_t v, int n) {
    for (int i = 0; i < n; ++i) {
        if ((v >> i) & 1u) w->d[w->nbits / 8] |= (uint8_t)(1u << (w->nbits % 8));
        w->nbits++;
    }
}
static size_t bw_bytes(const bw_t *w) { return (w->nbits + 7) / 8; }
static int bitlen32(uint32_t x) { int n = 0; while (x) { n++; x >>= 1; } return n; }
static uint64_t rng_state = 0x3c6ef372fe94f82bULL;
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

static void write_int_config(bw_t *w, uint32_t log_alpha,
                             uint32_t split, uint32_t msb, uint32_t lsb) {
    int sb = bitlen32(log_alpha);
    bw_put(w, split, sb);
    if (split != log_alpha) {
        int mb = bitlen32(split);
        bw_put(w, msb, mb);
        int lb = bitlen32(split - msb);
        bw_put(w, lsb, lb);
    }
}
static void write_count(bw_t *w, uint32_t count) {
    if (count == 1) { bw_put(w, 0, 1); return; }
    uint32_t n = 0;
    while ((1u << (n + 1)) <= count - 1u && n < 15) n++;
    uint32_t v = count - 1u - (1u << n);
    bw_put(w, 1, 1);
    bw_put(w, n, 4);
    bw_put(w, v, (int)n);
}
static uint32_t rev2(uint32_t v) {
    return ((v & 1u) << 1) | ((v >> 1) & 1u);
}
static void write_code_index(bw_t *w, uint32_t idx) {
    bw_put(w, rev2(idx & 3u), 2);
}
static void write_ans_u8(bw_t *w, uint32_t v) {
    if (v == 0) { bw_put(w, 0, 1); return; }
    int n = 0;
    while ((1u << (n + 1)) <= v && n < 7) n++;
    bw_put(w, 1, 1);
    bw_put(w, (uint32_t)n, 3);
    bw_put(w, v - (1u << n), n);
}

static int sym_index(const uint32_t syms[4], uint32_t tok) {
    for (int i = 0; i < 4; ++i) if (syms[i] == tok) return i;
    fprintf(stderr, "missing token %u\n", tok);
    exit(1);
}
static void wtok(bw_t *w, const uint32_t syms[4], uint32_t tok) {
    write_code_index(w, (uint32_t)sym_index(syms, tok));
}
static void write_tree_header_custom(bw_t *w, const uint32_t syms[4]) {
    uint32_t alpha = syms[3] + 1u;
    bw_put(w, 0, 1); /* lz77 off */
    bw_put(w, 1, 1); bw_put(w, 0, 2); /* direct clusters nbits=0 */
    bw_put(w, 1, 1); /* use_prefix */
    write_int_config(w, 15, 5, 0, 0);
    write_count(w, alpha);
    bw_put(w, 1, 2);
    bw_put(w, 3, 2);
    int abits = bitlen32(alpha - 1);
    for (int i = 0; i < 4; ++i) bw_put(w, syms[i], abits);
    bw_put(w, 0, 1);
}
static void write_leaf_tokens(bw_t *w, const uint32_t syms[4], uint32_t pred,
                              uint32_t off, uint32_t mlog, uint32_t mbits) {
    wtok(w, syms, 0);
    wtok(w, syms, pred);
    wtok(w, syms, off);
    wtok(w, syms, mlog);
    wtok(w, syms, mbits);
}
static void write_prefix_dec_header(bw_t *w) {
    static const uint32_t S4[4] = {0, 1, 2, 3};
    bw_put(w, 0, 1); /* lz77 off */
    bw_put(w, 1, 1); /* use_prefix */
    write_int_config(w, 15, 5, 0, 0);
    write_count(w, 4);
    bw_put(w, 1, 2); /* hskip=1 simple */
    bw_put(w, 3, 2); /* nsym=4 */
    int abits = bitlen32(4 - 1);
    for (int i = 0; i < 4; ++i) bw_put(w, S4[i], abits);
    bw_put(w, 0, 1);
}
static void write_ans_dec_header(bw_t *w, uint32_t leaves,
                                 const uint32_t *clusters, uint32_t nc,
                                 const uint32_t *vals) {
    bw_put(w, 0, 1); /* lz77 off */
    if (leaves > 1) {
        bw_put(w, 1, 1);
        uint32_t nbits = (nc <= 1u) ? 0u : (nc <= 2u ? 1u : 2u);
        bw_put(w, nbits, 2);
        for (uint32_t i = 0; i < leaves; ++i)
            bw_put(w, clusters[i], (int)nbits);
    }
    bw_put(w, 0, 1); /* ANS */
    bw_put(w, 0, 2); /* log_alpha=5 */
    for (uint32_t c = 0; c < nc; ++c) write_int_config(w, 5, 5, 0, 0);
    for (uint32_t c = 0; c < nc; ++c) {
        bw_put(w, 1, 1); bw_put(w, 0, 1);
        write_ans_u8(w, vals[c]);
    }
}

static nj_wp_header random_wp(int it) {
    nj_wp_header wp;
    if (it % 4 == 0) {
        wp.p1 = 16; wp.p2 = 10; wp.p3a = 7; wp.p3b = 7; wp.p3c = 7;
        wp.p3d = 0; wp.p3e = 0;
        wp.w0 = 13; wp.w1 = 12; wp.w2 = 12; wp.w3 = 12;
    } else if (it % 13 == 0) {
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

/* kind 0 RLE, 1 weighted LUT, 2 weighted tree, 3 generic, 4 bad final state */
static void emit_case(int it, int kind) {
    static const uint32_t S_RLE[4] = {0, 1, 2, 5};
    static const uint32_t S_WP[4] = {0, 5, 6, 16};
    static const uint32_t S_GEN[4] = {0, 1, 2, 5};
    uint32_t nch = 1u + (rnd32() % 3u);
    uint32_t cw[6], chh[6], cstride[6];
    static int32_t data[6][128];
    nj_mchan chans[6];
    memset(chans, 0, sizeof chans);
    size_t totalPx = 0;
    for (uint32_t ci = 0; ci < nch; ++ci) {
        cw[ci] = 1u + (rnd32() % 4u);
        chh[ci] = 1u + (rnd32() % 3u);
        cstride[ci] = cw[ci] + (rnd32() % 3u);
        size_t len = (size_t)cstride[ci] * chh[ci];
        if (len > 64u) return;
        for (size_t j = 0; j < len; ++j)
            data[ci][j] = (int32_t)(rnd32() % 401u) - 200;
        chans[ci].data = data[ci];
        chans[ci].len = len;
        chans[ci].stride = cstride[ci];
        chans[ci].w = cw[ci];
        chans[ci].h = chh[ci];
        totalPx += (size_t)cw[ci] * chh[ci];
    }
    bw_t w;
    bw_init(&w);
    if (kind == 0) {
        write_tree_header_custom(&w, S_RLE);
        write_leaf_tokens(&w, S_RLE, 5, 0, 0, 0); /* leaf pred5 offset0 mult1 */
        write_prefix_dec_header(&w);
        for (size_t i = 0; i < totalPx; ++i)
            write_code_index(&w, rnd32() % 4u);
    } else if (kind == 1 || kind == 2) {
        write_tree_header_custom(&w, S_WP);
        if (kind == 1) {
            wtok(&w, S_WP, 16); wtok(&w, S_WP, 0); /* prop15 split0 */
        } else {
            wtok(&w, S_WP, 5); wtok(&w, S_WP, 0); /* prop4 split0 */
        }
        write_leaf_tokens(&w, S_WP, 5, 0, 0, 0);
        write_leaf_tokens(&w, S_WP, 6, 0, 0, 0);
        uint32_t leaves = 2;
        uint32_t nc = 1u + (rnd32() % 2u);
        uint32_t clusters[4] = {0, 0, 0, 0};
        for (uint32_t i = 0; i < leaves; ++i) clusters[i] = i % nc;
        uint32_t vals[4] = {0, 0, 0, 0};
        for (uint32_t c = 0; c < nc; ++c) vals[c] = rnd32() % 4u;
        write_ans_dec_header(&w, leaves, clusters, nc, vals);
        uint32_t initState = (kind == 1 || kind == 2) ? 0x130000u : 0x123456u;
        bw_put(&w, initState, 32);
    } else if (kind == 3) {
        write_tree_header_custom(&w, S_GEN);
        write_leaf_tokens(&w, S_GEN, 2, 0, 0, 0); /* generic predictor2 */
        write_prefix_dec_header(&w);
        for (size_t i = 0; i < totalPx; ++i)
            write_code_index(&w, rnd32() % 4u);
    } else {
        /* weighted tree that succeeds decoding but has bad final ANS state */
        write_tree_header_custom(&w, S_WP);
        wtok(&w, S_WP, 16); wtok(&w, S_WP, 0);
        write_leaf_tokens(&w, S_WP, 5, 0, 0, 0);
        write_leaf_tokens(&w, S_WP, 6, 0, 0, 0);
        uint32_t clusters[4] = {0, 0, 0, 0};
        uint32_t vals[4] = {rnd32() % 4u, 0, 0, 0};
        write_ans_dec_header(&w, 2, clusters, 1, vals);
        bw_put(&w, 0x123456u, 32);
    }
    size_t len = bw_bytes(&w);
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_br br = NJ_BR_INIT(w.d, len);
    nj_ma_config ma;
    memset(&ma, 0, sizeof ma);
    if (nj_ma_config_read(&ctx, &br, &ma, 1u << 20) != 0 || !ma.valid) return;
    uint8_t inbuf[8192], outbuf[8192], metabuf[128];
    size_t inlen = serialize_chans(inbuf, nch, chans);
    nj_wp_header wp = random_wp(it);
    uint32_t stream_idx = rnd32() % 4u;
    nanojpxl_result res = nj_decode_channels(&ctx, &br, &ma, &wp, stream_idx,
                                             chans, nch);
    int ok = (res == NANOJPXL_OK);
    size_t mp = 0;
    put_u32(metabuf, &mp, 1u << 20);
    put_u32(metabuf, &mp, wp.p1); put_u32(metabuf, &mp, wp.p2);
    put_u32(metabuf, &mp, wp.p3a); put_u32(metabuf, &mp, wp.p3b);
    put_u32(metabuf, &mp, wp.p3c); put_u32(metabuf, &mp, wp.p3d);
    put_u32(metabuf, &mp, wp.p3e);
    put_u32(metabuf, &mp, wp.w0); put_u32(metabuf, &mp, wp.w1);
    put_u32(metabuf, &mp, wp.w2); put_u32(metabuf, &mp, wp.w3);
    put_u32(metabuf, &mp, stream_idx);
    size_t outlen = 0;
    if (ok) outlen = serialize_chans(outbuf, nch, chans);
    printf("H ");
    print_hex(w.d, len);
    putchar(' ');
    print_hex(metabuf, mp);
    putchar(' ');
    print_hex(inbuf, inlen);
    printf(" %d ", ok ? 0 : 1);
    if (ok) {
        printf("%u %zu ", ma.dec.state, nj_br_bits_read(&br));
        print_hex(outbuf, outlen);
    } else {
        printf("- - -");
    }
    putchar('\n');
}

int main(void) {
    for (int it = 0; it < 40; ++it) emit_case(it, 0);
    for (int it = 0; it < 40; ++it) emit_case(40 + it, 1);
    for (int it = 0; it < 40; ++it) emit_case(80 + it, 2);
    for (int it = 0; it < 20; ++it) emit_case(120 + it, 4);
    for (int it = 0; it < 30; ++it) emit_case(140 + it, 3);
    return 0;
}
