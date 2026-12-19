/*
 * JPEG XL modular stream setup and stream decode-chain vectors for the Lean
 * model (lean/Exr/JxlStreamSetup.lean, lean/JxlStreamSetupCheck.lean).
 * Includes nanojpxl_modular.c; calls nj_stream_setup, nj_decode_stream and
 * nj_invert_transforms.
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
static uint64_t rng_state = 0x082efa98ec4e6c89ULL;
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
static void write_u32_field(bw_t *w, uint32_t val,
                            uint32_t c0, int n0, uint32_t c1, int n1,
                            uint32_t c2, int n2, uint32_t c3, int n3) {
    if (val >= c0 && (int)(val - c0) < (1 << n0)) {
        bw_put(w, 0, 2); if (n0) bw_put(w, val - c0, n0);
    } else if (val >= c1 && (int)(val - c1) < (1 << n1)) {
        bw_put(w, 1, 2); if (n1) bw_put(w, val - c1, n1);
    } else if (val >= c2 && (int)(val - c2) < (1 << n2)) {
        bw_put(w, 2, 2); if (n2) bw_put(w, val - c2, n2);
    } else {
        bw_put(w, 3, 2); bw_put(w, val - c3, n3);
    }
}
static int sym_index(const uint32_t syms[4], uint32_t tok) {
    for (int i = 0; i < 4; ++i) if (syms[i] == tok) return i;
    fprintf(stderr, "missing token\n"); exit(1);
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
static void write_leaf(bw_t *w, const uint32_t syms[4], uint32_t pred,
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
                               uint32_t ntr, int forceDefault,
                               const nj_palette *trans) {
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
    write_u32_field(w, ntr, 0, 0, 1, 0, 2, 4, 18, 8);
    for (uint32_t i = 0; i < ntr; ++i) {
        bw_put(w, 1, 2); /* type palette */
        write_u32_field(w, 0, 0, 3, 8, 6, 72, 10, 1096, 13);
        write_u32_field(w, 1, 1, 0, 3, 0, 4, 0, 1, 13);
        write_u32_field(w, trans[i].colours, 0, 8, 256, 10, 1280, 12, 5376, 16);
        write_u32_field(w, trans[i].deltas, 0, 0, 1, 8, 257, 10, 1281, 16);
        bw_put(w, trans[i].predictor, 4);
    }
}

static void serialize_header(uint8_t *out, size_t *p, const nj_header *h) {
    put_u32(out, p, h->use_global_tree ? 1u : 0u);
    put_u32(out, p, h->wp.p1); put_u32(out, p, h->wp.p2);
    put_u32(out, p, h->wp.p3a); put_u32(out, p, h->wp.p3b);
    put_u32(out, p, h->wp.p3c); put_u32(out, p, h->wp.p3d);
    put_u32(out, p, h->wp.p3e);
    put_u32(out, p, h->wp.w0); put_u32(out, p, h->wp.w1);
    put_u32(out, p, h->wp.w2); put_u32(out, p, h->wp.w3);
    put_u32(out, p, h->ntransforms);
    for (uint32_t i = 0; i < 4; ++i) {
        put_u32(out, p, i < h->ntransforms ? h->transforms[i].colours : 0u);
        put_u32(out, p, i < h->ntransforms ? h->transforms[i].deltas : 0u);
        put_u32(out, p, i < h->ntransforms ? h->transforms[i].predictor : 0u);
    }
}
static void serialize_ma_blob(uint8_t *out, size_t *p, const nj_ma_config *ma) {
    put_u32(out, p, ma->nraw);
    put_u32(out, p, ma->root);
    put_u32(out, p, ma->nleaves);
    put_u32(out, p, ma->nflat);
    const nj_ma_node *raw = nj_ma_raw(ma);
    for (uint32_t i = 0; i < ma->nraw; ++i) {
        put_u32(out, p, (uint32_t)raw[i].property);
        put_u32(out, p, (uint32_t)raw[i].value);
        put_u32(out, p, raw[i].child);
    }
    const nj_ma_leaf *leaves = nj_ma_leaves(ma);
    for (uint32_t i = 0; i < ma->nleaves; ++i) {
        put_u32(out, p, leaves[i].predictor);
        put_u32(out, p, leaves[i].cluster);
        put_u32(out, p, leaves[i].multiplier);
        put_u32(out, p, (uint32_t)leaves[i].offset);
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

static void write_tree_begin(bw_t *w, uint32_t kind) {
    static const uint32_t S_GEN[4] = {0, 1, 2, 5};
    static const uint32_t S_WP[4] = {0, 5, 6, 16};
    if (kind == 0) { /* prefix generic predictor2 */
        write_tree_header_custom(w, S_GEN);
        write_leaf(w, S_GEN, 2, 0, 0, 0);
        write_prefix_dec_header(w);
    } else if (kind == 1) { /* weighted ANS tree */
        write_tree_header_custom(w, S_WP);
        wtok(w, S_WP, 16); wtok(w, S_WP, 0);
        write_leaf(w, S_WP, 5, 0, 0, 0);
        write_leaf(w, S_WP, 6, 0, 0, 0);
        uint32_t clusters[4] = {0, 0, 0, 0};
        uint32_t nc = 1u + (rnd32() % 2u);
        for (int i = 0; i < 2; ++i) clusters[i] = (uint32_t)i % nc;
        uint32_t vals[4] = {0, 0, 0, 0};
        for (uint32_t c = 0; c < nc; ++c) vals[c] = rnd32() % 4u;
        write_ans_dec_header(w, 2, clusters, nc, vals);
    } else { /* RLE prefix gradient */
        static const uint32_t S_RLE[4] = {0, 1, 2, 5};
        write_tree_header_custom(w, S_RLE);
        write_leaf(w, S_RLE, 5, 0, 0, 0);
        write_prefix_dec_header(w);
    }
}

static void emit_setup(int it, int mode) {
    /* mode: 0 local, 1 global, 2 missing global, 3 unsupported size */
    static int32_t data[5][128];
    nj_mchan chans[5];
    memset(chans, 0, sizeof chans);
    uint32_t T = rnd32() % 5u;
    if (T > 4u) T = 4u;
    uint32_t nch = 1u + (rnd32() % (5u - T));
    if (T + nch > 5u) nch = 5u - T;
    for (uint32_t ci = 0; ci < nch; ++ci) {
        uint32_t w = 1u + (rnd32() % 4u);
        uint32_t h = 1u + (rnd32() % 3u);
        uint32_t stride = w + (rnd32() % 3u);
        size_t len = (size_t)stride * h;
        if (len > 64u) return;
        for (size_t j = 0; j < len; ++j)
            data[ci][j] = (int32_t)(rnd32() % 401u) - 200;
        chans[ci].data = data[ci];
        chans[ci].len = len;
        chans[ci].stride = stride;
        chans[ci].w = w;
        chans[ci].h = h;
    }
    nj_wp_header wp = random_wp(it);
    nj_palette trans[4];
    memset(trans, 0, sizeof trans);
    if (mode == 3) {
        T = 1;
        trans[0].colours = 70911u;
        trans[0].deltas = 66816u;
        trans[0].predictor = 0;
    } else {
        for (uint32_t i = 0; i < T; ++i) {
            trans[i].colours = 1u + (rnd32() % 4u);
            trans[i].deltas = rnd32() % (trans[i].colours + 1u);
            trans[i].predictor = rnd32() % 14u;
        }
    }
    int useGlobal = (mode == 1 || mode == 2);
    bw_t sw, gw;
    bw_init(&sw); bw_init(&gw);
    write_plain_header(&sw, useGlobal, &wp, T, (it % 4 == 0), trans);
    if (!useGlobal && mode != 3) write_tree_begin(&sw, 0);
    if (mode == 1) write_tree_begin(&gw, 0);
    size_t slen = bw_bytes(&sw), glen = bw_bytes(&gw);
    uint8_t scopy[2048], gcopy[2048];
    memcpy(scopy, sw.d, slen);
    memcpy(gcopy, gw.d, glen);
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_ma_config global;
    memset(&global, 0, sizeof global);
    int hasGlobal = (mode == 1);
    if (hasGlobal) {
        nj_br gbr = NJ_BR_INIT(gcopy, glen);
        if (nj_ma_config_read(&ctx, &gbr, &global, 1u << 20) != 0 ||
            !global.valid) return;
    }
    nj_header h;
    memset(&h, 0, sizeof h);
    nj_ma_config loc;
    memset(&loc, 0, sizeof loc);
    nj_channels cl;
    memset(&cl, 0, sizeof cl);
    cl.n = nch;
    for (uint32_t i = 0; i < nch; ++i) cl.chans[i] = chans[i];
    nj_br br = NJ_BR_INIT(scopy, slen);
    uint8_t inbuf[4096], hbuf[512], outbuf[8192], mbuf[8192];
    size_t inlen = serialize_chans(inbuf, nch, chans);
    nanojpxl_result res = nj_stream_setup(
        &ctx, &br, hasGlobal ? &global : NULL, &loc, &h, &cl);
    int st = (res == NANOJPXL_OK) ? 0
           : (res == NANOJPXL_ERROR_UNSUPPORTED) ? 2 : 1;
    size_t hl = 0, ol = 0, ml = 0;
    if (st == 0) {
        serialize_header(hbuf, &hl, &h);
        ol = serialize_chans(outbuf, cl.n, cl.chans);
        if (!h.use_global_tree) serialize_ma_blob(mbuf, &ml, &loc);
    }
    printf("S ");
    print_hex(scopy, slen);
    putchar(' ');
    if (hasGlobal) print_hex(gcopy, glen); else putchar('-');
    putchar(' ');
    print_hex(inbuf, inlen);
    printf(" %d ", st);
    if (st == 0) {
        print_hex(hbuf, hl);
        putchar(' ');
        print_hex(outbuf, ol);
        putchar(' ');
        if (ml) print_hex(mbuf, ml); else putchar('-');
        printf(" %zu\n", nj_br_bits_read(&br));
    } else {
        printf("- - - -\n");
    }
}

static void emit_chain(int it, int mode) {
    /* mode: 0 local prefix, 1 global prefix, 2 local weighted ANS, 3 local RLE */
    uint32_t T = rnd32() % 5u;
    if (T > 4u) T = 4u;
    uint32_t nch = 1u + (rnd32() % (5u - T));
    if (T + nch > 5u) nch = 5u - T;
    static int32_t data[5][128];
    nj_mchan chans[5];
    memset(chans, 0, sizeof chans);
    size_t totalPx = 0;
    for (uint32_t ci = 0; ci < nch; ++ci) {
        uint32_t w = 1u + (rnd32() % 4u);
        uint32_t h = 1u + (rnd32() % 3u);
        uint32_t stride = w + (rnd32() % 3u);
        size_t len = (size_t)stride * h;
        if (len > 64u) return;
        for (size_t j = 0; j < len; ++j)
            data[ci][j] = (int32_t)(rnd32() % 401u) - 200;
        chans[ci].data = data[ci];
        chans[ci].len = len;
        chans[ci].stride = stride;
        chans[ci].w = w;
        chans[ci].h = h;
        totalPx += (size_t)w * h;
    }
    nj_wp_header wp = random_wp(it);
    nj_palette trans[4];
    memset(trans, 0, sizeof trans);
    for (uint32_t i = 0; i < T; ++i) {
        trans[i].colours = 1u + (rnd32() % 4u);
        trans[i].deltas = rnd32() % (trans[i].colours + 1u);
        trans[i].predictor = rnd32() % 14u;
        totalPx += (size_t)(trans[i].colours + trans[i].deltas);
    }
    int useGlobal = (mode == 1);
    bw_t sw, gw;
    bw_init(&sw); bw_init(&gw);
    write_plain_header(&sw, useGlobal, &wp, T, (it % 4 == 0), trans);
    if (useGlobal) {
        write_tree_begin(&gw, 0);
    } else if (mode == 0) {
        write_tree_begin(&sw, 0);
        for (size_t i = 0; i < totalPx; ++i)
            write_code_index(&sw, rnd32() % 4u);
    } else if (mode == 2) {
        write_tree_begin(&sw, 1);
        bw_put(&sw, 0x130000u, 32);
    } else {
        write_tree_begin(&sw, 2);
        for (size_t i = 0; i < totalPx; ++i)
            write_code_index(&sw, rnd32() % 4u);
    }
    if (useGlobal) {
        for (size_t i = 0; i < totalPx; ++i)
            write_code_index(&sw, rnd32() % 4u);
    }
    size_t slen = bw_bytes(&sw), glen = bw_bytes(&gw);
    uint8_t scopy[2048], gcopy[2048];
    memcpy(scopy, sw.d, slen);
    memcpy(gcopy, gw.d, glen);
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_ma_config global;
    memset(&global, 0, sizeof global);
    if (useGlobal) {
        nj_br gbr = NJ_BR_INIT(gcopy, glen);
        if (nj_ma_config_read(&ctx, &gbr, &global, 1u << 20) != 0 ||
            !global.valid) return;
    }
    nj_header h;
    memset(&h, 0, sizeof h);
    nj_ma_config loc;
    memset(&loc, 0, sizeof loc);
    nj_channels cl;
    memset(&cl, 0, sizeof cl);
    cl.n = nch;
    for (uint32_t i = 0; i < nch; ++i) cl.chans[i] = chans[i];
    nj_br br = NJ_BR_INIT(scopy, slen);
    uint8_t inbuf[4096], finalbuf[8192], onebuf[1024];
    size_t inlen = serialize_chans(inbuf, nch, chans);
    nanojpxl_result r1 = nj_stream_setup(
        &ctx, &br, useGlobal ? &global : NULL, &loc, &h, &cl);
    int ok = (r1 == NANOJPXL_OK);
    if (ok) {
        nanojpxl_result r2 = nj_decode_stream(
            &ctx, &br, useGlobal ? &global : NULL, &loc, &h, 0, cl.chans,
            cl.n);
        ok = (r2 == NANOJPXL_OK);
    }
    uint32_t depth = (rnd32() & 1u) ? 16u : 24u;
    nj_mchan out;
    memset(&out, 0, sizeof out);
    if (ok) {
        nanojpxl_result r3 = nj_invert_transforms(&ctx, &h, &cl, depth, &out);
        ok = (r3 == NANOJPXL_OK);
    }
    if (!ok) return;
    size_t fl = serialize_chans(finalbuf, cl.n, cl.chans);
    nj_mchan one = out;
    size_t ol = serialize_chans(onebuf, 1, &one);
    uint32_t state = useGlobal ? global.dec.state : loc.dec.state;
    printf("C ");
    print_hex(scopy, slen);
    putchar(' ');
    if (useGlobal) print_hex(gcopy, glen); else putchar('-');
    putchar(' ');
    print_hex(inbuf, inlen);
    printf(" %u %u %zu ", depth, state, nj_br_bits_read(&br));
    print_hex(finalbuf, fl);
    putchar(' ');
    print_hex(onebuf, ol);
    putchar('\n');
}

int main(void) {
    for (int it = 0; it < 18; ++it) emit_setup(it, 0);
    for (int it = 0; it < 14; ++it) emit_setup(20 + it, 1);
    for (int it = 0; it < 8; ++it) emit_setup(40 + it, 2);
    for (int it = 0; it < 8; ++it) emit_setup(50 + it, 3);
    for (int it = 0; it < 20; ++it) emit_chain(it, 0);
    for (int it = 0; it < 16; ++it) emit_chain(20 + it, 1);
    for (int it = 0; it < 12; ++it) emit_chain(40 + it, 2);
    for (int it = 0; it < 12; ++it) emit_chain(60 + it, 3);
    return 0;
}
