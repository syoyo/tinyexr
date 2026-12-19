/*
 * JPEG XL modular plain-stream decode vectors for the Lean model
 * (lean/Exr/JxlPlain.lean, lean/JxlPlainCheck.lean).
 * Includes nanojpxl_modular.c; builds stream headers/local/global MA configs
 * and calls nj_decode_plain.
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
    fprintf(stderr, "missing token\n");
    exit(1);
}
static void wtok(bw_t *w, const uint32_t syms[4], uint32_t tok) {
    write_code_index(w, (uint32_t)sym_index(syms, tok));
}
static void write_tree_header_custom(bw_t *w, const uint32_t syms[4]) {
    uint32_t alpha = syms[3] + 1u;
    bw_put(w, 0, 1);
    bw_put(w, 1, 1); bw_put(w, 0, 2);
    bw_put(w, 1, 1);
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
    bw_put(w, 0, 1);
    bw_put(w, 1, 1);
    write_int_config(w, 15, 5, 0, 0);
    write_count(w, 4);
    bw_put(w, 1, 2);
    bw_put(w, 3, 2);
    for (int i = 0; i < 4; ++i) bw_put(w, (uint32_t)i, 2);
    bw_put(w, 0, 1);
}
static void write_ans_dec_header(bw_t *w, uint32_t leaves,
                                 const uint32_t *clusters, uint32_t nc,
                                 const uint32_t *vals) {
    bw_put(w, 0, 1);
    if (leaves > 1) {
        bw_put(w, 1, 1);
        uint32_t nbits = (nc <= 1u) ? 0u : (nc <= 2u ? 1u : 2u);
        bw_put(w, nbits, 2);
        for (uint32_t i = 0; i < leaves; ++i)
            bw_put(w, clusters[i], (int)nbits);
    }
    bw_put(w, 0, 1);
    bw_put(w, 0, 2);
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
static void write_plain_header(bw_t *w, int useGlobal, const nj_wp_header *wp,
                               uint32_t ntr, int forceDefault) {
    bw_put(w, useGlobal ? 1u : 0u, 1);
    if (forceDefault) bw_put(w, 1, 1);
    else {
        bw_put(w, 0, 1);
        bw_put(w, wp->p1, 5); bw_put(w, wp->p2, 5);
        bw_put(w, wp->p3a, 5); bw_put(w, wp->p3b, 5);
        bw_put(w, wp->p3c, 5); bw_put(w, wp->p3d, 5);
        bw_put(w, wp->p3e, 5);
        bw_put(w, wp->w0, 4); bw_put(w, wp->w1, 4);
        bw_put(w, wp->w2, 4); bw_put(w, wp->w3, 4);
    }
    if (ntr == 0) bw_put(w, 0, 2);
    else if (ntr == 1) bw_put(w, 1, 2);
    else if (ntr <= 17) { bw_put(w, 2, 2); bw_put(w, ntr - 2u, 4); }
    for (uint32_t i = 0; i < ntr; ++i) {
        bw_put(w, 1, 2); /* palette transform type */
        bw_put(w, 0, 2); /* u32(0,3,8,6,..) => selector0=0 */
        bw_put(w, 0, 2); /* u32(1,0,3,0,..) => selector0=1 */
        bw_put(w, 0, 2); bw_put(w, 1u + rnd32() % 5u, 8); /* colours */
        uint32_t d = rnd32() % 4u;
        if (d == 0) bw_put(w, 0, 2);
        else { bw_put(w, 1, 2); bw_put(w, d - 1u, 8); }
        bw_put(w, rnd32() % 14u, 4);
    }
}

static size_t serialize_chans(uint8_t *out, uint32_t n, const nj_mchan *chs) {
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

static void emit_plain_case(int it, int kind) {
    /* kind: 0 local generic prefix, 1 local RLE, 2 local weighted LUT,
       3 local weighted tree, 4 global prefix, 5 global weighted LUT,
       6 global prefix absent-global, 7 transforms unsupported,
       8 bad header field unsupported, 9 bad predictor corrupt,
       10 truncated header corrupt, 11 local tree corrupt,
       12 samples zero, 13 n>5 unsupported */
    static const uint32_t S_RLE[4] = {0, 1, 2, 5};
    static const uint32_t S_WP[4] = {0, 5, 6, 16};
    static const uint32_t S_GEN[4] = {0, 1, 2, 5};
    bw_t sw, gw;
    bw_init(&sw); bw_init(&gw);
    uint32_t nch = 1u + (rnd32() % 3u);
    if (kind == 13) nch = 6;
    uint32_t cw[8], chh[8], cstride[8];
    static int32_t data[8][256];
    nj_mchan chans[8];
    memset(chans, 0, sizeof chans);
    size_t totalPx = 0;
    for (uint32_t ci = 0; ci < nch; ++ci) {
        cw[ci] = 1u + (rnd32() % 4u);
        chh[ci] = 1u + (rnd32() % 3u);
        if (kind == 12) { cw[ci] = 0; chh[ci] = 1u + (rnd32() % 3u); }
        if (kind == 13) { cw[ci] = 1; chh[ci] = 1; }
        cstride[ci] = cw[ci] + (rnd32() % 3u);
        if (cstride[ci] == 0) cstride[ci] = 1;
        size_t len = (size_t)cstride[ci] * chh[ci];
        if (len == 0) len = 1;
        if (len > 128) return;
        for (size_t j = 0; j < len; ++j)
            data[ci][j] = (int32_t)(rnd32() % 401u) - 200;
        chans[ci].data = data[ci];
        chans[ci].len = len;
        chans[ci].stride = cstride[ci];
        chans[ci].w = cw[ci];
        chans[ci].h = chh[ci];
        totalPx += (size_t)cw[ci] * chh[ci];
    }
    nj_wp_header wp = random_wp(it);
    int forceDefault = (it % 5 == 0);
    uint32_t expectedState = 0;
    int hasGlobal = (kind == 4 || kind == 5 || kind == 6);
    if (kind >= 8 && kind <= 10) {
        /* header-only malformed cases; no local tree/payload */
    }
    if (kind == 13) {
        /* n>5 rejected before any read */
    } else if (kind == 12) {
        /* samples==0 rejected as OK before any read */
    } else if (kind == 0 || kind == 1 || kind == 2 || kind == 3) {
        write_plain_header(&sw, 0, &wp, 0, forceDefault);
        if (kind == 0) {
            write_tree_header_custom(&sw, S_GEN);
            write_leaf_tokens(&sw, S_GEN, 2, 0, 0, 0);
            write_prefix_dec_header(&sw);
            expectedState = 0;
            for (size_t i = 0; i < totalPx; ++i)
                write_code_index(&sw, rnd32() % 4u);
        } else if (kind == 1) {
            write_tree_header_custom(&sw, S_RLE);
            write_leaf_tokens(&sw, S_RLE, 5, 0, 0, 0);
            write_prefix_dec_header(&sw);
            expectedState = 0;
            for (size_t i = 0; i < totalPx; ++i)
                write_code_index(&sw, rnd32() % 4u);
        } else {
            write_tree_header_custom(&sw, S_WP);
            if (kind == 2) { wtok(&sw, S_WP, 16); wtok(&sw, S_WP, 0); }
            else { wtok(&sw, S_WP, 5); wtok(&sw, S_WP, 0); }
            write_leaf_tokens(&sw, S_WP, 5, 0, 0, 0);
            write_leaf_tokens(&sw, S_WP, 6, 0, 0, 0);
            uint32_t clusters[4] = {0, 0, 0, 0};
            uint32_t nc = 1u + (rnd32() % 2u);
            for (int i = 0; i < 2; ++i) clusters[i] = (uint32_t)i % nc;
            uint32_t vals[4] = {0, 0, 0, 0};
            for (uint32_t c = 0; c < nc; ++c) vals[c] = rnd32() % 4u;
            write_ans_dec_header(&sw, 2, clusters, nc, vals);
            bw_put(&sw, 0x130000u, 32);
            expectedState = 0x130000u;
        }
    } else if (kind == 4 || kind == 5 || kind == 6) {
        int weighted = (kind == 5);
        if (weighted) {
            write_tree_header_custom(&gw, S_WP);
            wtok(&gw, S_WP, 16); wtok(&gw, S_WP, 0);
            write_leaf_tokens(&gw, S_WP, 5, 0, 0, 0);
            write_leaf_tokens(&gw, S_WP, 6, 0, 0, 0);
            uint32_t clusters[4] = {0, 0, 0, 0};
            uint32_t nc = 1u + (rnd32() % 2u);
            for (int i = 0; i < 2; ++i) clusters[i] = (uint32_t)i % nc;
            uint32_t vals[4] = {0, 0, 0, 0};
            for (uint32_t c = 0; c < nc; ++c) vals[c] = rnd32() % 4u;
            write_ans_dec_header(&gw, 2, clusters, nc, vals);
            expectedState = 0x130000u;
        } else {
            write_tree_header_custom(&gw, S_GEN);
            write_leaf_tokens(&gw, S_GEN, 2, 0, 0, 0);
            write_prefix_dec_header(&gw);
            expectedState = 0;
        }
        write_plain_header(&sw, 1, &wp, 0, forceDefault);
        if (weighted) {
            bw_put(&sw, 0x130000u, 32);
        } else {
            for (size_t i = 0; i < totalPx; ++i)
                write_code_index(&sw, rnd32() % 4u);
        }
    } else if (kind == 7) {
        write_plain_header(&sw, 0, &wp, 1, forceDefault);
    } else if (kind == 8) {
        write_plain_header(&sw, 0, &wp, 0, forceDefault); /* overwrite? below */
        /* build custom invalid transform field stream directly */
        bw_init(&sw);
        write_plain_header(&sw, 0, &wp, 1, forceDefault);
    } else if (kind == 9) {
        write_plain_header(&sw, 0, &wp, 1, forceDefault);
    } else if (kind == 10) {
        write_plain_header(&sw, 1, &wp, 0, forceDefault);
    } else if (kind == 11) {
        write_plain_header(&sw, 0, &wp, 0, forceDefault);
        for (int i = 0; i < 8; ++i) bw_put(&sw, 0, 1); /* truncated local tree */
    } else if (kind == 12 || kind == 13) {
        /* empty stream */
    }
    /* Fix up special malformed header bit patterns where needed. */
    if (kind == 8) {
        /* clear after header up to transform; write invalid transform field */
        /* reconstruct cleanly */
        bw_init(&sw);
        bw_put(&sw, 0, 1);
        if (forceDefault) bw_put(&sw, 1, 1);
        else {
            bw_put(&sw, 0, 1);
            bw_put(&sw, wp.p1, 5); bw_put(&sw, wp.p2, 5);
            bw_put(&sw, wp.p3a, 5); bw_put(&sw, wp.p3b, 5);
            bw_put(&sw, wp.p3c, 5); bw_put(&sw, wp.p3d, 5);
            bw_put(&sw, wp.p3e, 5);
            bw_put(&sw, wp.w0, 4); bw_put(&sw, wp.w1, 4);
            bw_put(&sw, wp.w2, 4); bw_put(&sw, wp.w3, 4);
        }
        bw_put(&sw, 1, 2); /* nt=1 */
        bw_put(&sw, 1, 2); /* type1 */
        bw_put(&sw, 1, 2); bw_put(&sw, 0, 6); /* invalid first field => 8 */
        bw_put(&sw, 0, 2); /* second field selector0=1 */
    } else if (kind == 9) {
        bw_init(&sw);
        bw_put(&sw, 0, 1);
        if (forceDefault) bw_put(&sw, 1, 1);
        else {
            bw_put(&sw, 0, 1);
            bw_put(&sw, wp.p1, 5); bw_put(&sw, wp.p2, 5);
            bw_put(&sw, wp.p3a, 5); bw_put(&sw, wp.p3b, 5);
            bw_put(&sw, wp.p3c, 5); bw_put(&sw, wp.p3d, 5);
            bw_put(&sw, wp.p3e, 5);
            bw_put(&sw, wp.w0, 4); bw_put(&sw, wp.w1, 4);
            bw_put(&sw, wp.w2, 4); bw_put(&sw, wp.w3, 4);
        }
        bw_put(&sw, 1, 2); /* nt=1 */
        bw_put(&sw, 1, 2); /* type1 */
        bw_put(&sw, 0, 2); /* field A=0 */
        bw_put(&sw, 0, 2); /* field B=1 */
        bw_put(&sw, 0, 2); bw_put(&sw, 3, 8); /* colours */
        bw_put(&sw, 0, 2); /* deltas0 */
        bw_put(&sw, 15, 4); /* invalid predictor >13 -> corrupt */
    } else if (kind == 10) {
        bw_init(&sw);
        bw_put(&sw, 1, 1); /* use_global_tree true */
        bw_put(&sw, 1, 1); /* default wp */
        bw_put(&sw, 0, 2); /* nt=0 */
    }
    size_t glen = 0, slen = 0;
    uint8_t gcopy[1024], scopy[1024];
    if (hasGlobal) {
        glen = bw_bytes(&gw);
        memcpy(gcopy, gw.d, glen);
    }
    if (kind == 10) {
        slen = 1; /* one byte zero => truncated header */
        memset(scopy, 0, slen);
    } else if (kind == 12 || kind == 13) {
        slen = 0;
    } else if (kind == 11) {
        slen = bw_bytes(&sw);
        memcpy(scopy, sw.d, slen);
    } else {
        slen = bw_bytes(&sw);
        memcpy(scopy, sw.d, slen);
    }

    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_ma_config global;
    memset(&global, 0, sizeof global);
    int global_ok = 0;
    if (hasGlobal) {
        nj_br gbr = NJ_BR_INIT(gcopy, glen);
        if (nj_ma_config_read(&ctx, &gbr, &global, 1u << 20) != 0 ||
            !global.valid)
            return;
        global_ok = 1;
    }
    nj_br br = NJ_BR_INIT(scopy, slen);
    uint32_t stream_idx = rnd32() % 4u;
    uint8_t inbuf[8192], outbuf[8192];
    size_t inlen = serialize_chans(inbuf, nch, chans);
    nanojpxl_result res = nj_decode_plain(
        &ctx, &br, (kind == 6) ? NULL : (global_ok ? &global : NULL),
        stream_idx, chans, nch);
    int st = (res == NANOJPXL_OK) ? 0
           : (res == NANOJPXL_ERROR_UNSUPPORTED) ? 2 : 1;
    /* For local weighted success we know expected state; for local prefix 0.
       For global success use global.dec.state. */
    uint32_t state_out = 0;
    if (res == NANOJPXL_OK) {
        if (hasGlobal && global_ok) state_out = global.dec.state;
        else state_out = expectedState;
    } else if (st != 0) state_out = 0;
    size_t outlen = 0;
    if (res == NANOJPXL_OK) outlen = serialize_chans(outbuf, nch, chans);
    printf("P %u ", stream_idx);
    if (hasGlobal && kind != 6) print_hex(gcopy, glen); else putchar('-');
    putchar(' ');
    print_hex(scopy, slen);
    putchar(' ');
    print_hex(inbuf, inlen);
    printf(" %d ", st);
    if (st == 0) {
        printf("%u %zu ", state_out, nj_br_bits_read(&br));
        print_hex(outbuf, outlen);
    } else {
        printf("- - -");
    }
    putchar('\n');
}

int main(void) {
    for (int it = 0; it < 20; ++it) emit_plain_case(it, 0);
    for (int it = 0; it < 20; ++it) emit_plain_case(20 + it, 1);
    for (int it = 0; it < 20; ++it) emit_plain_case(40 + it, 2);
    for (int it = 0; it < 20; ++it) emit_plain_case(60 + it, 3);
    for (int it = 0; it < 20; ++it) emit_plain_case(80 + it, 4);
    for (int it = 0; it < 20; ++it) emit_plain_case(100 + it, 5);
    for (int it = 0; it < 10; ++it) emit_plain_case(120 + it, 6);
    for (int it = 0; it < 8; ++it) emit_plain_case(130 + it, 7);
    for (int it = 0; it < 8; ++it) emit_plain_case(140 + it, 8);
    for (int it = 0; it < 8; ++it) emit_plain_case(150 + it, 9);
    for (int it = 0; it < 8; ++it) emit_plain_case(160 + it, 10);
    for (int it = 0; it < 8; ++it) emit_plain_case(170 + it, 11);
    for (int it = 0; it < 8; ++it) emit_plain_case(180 + it, 12);
    for (int it = 0; it < 8; ++it) emit_plain_case(190 + it, 13);
    return 0;
}
