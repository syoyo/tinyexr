/*
 * JPEG XL modular weighted-predictor channel fast-path vectors for the Lean
 * model (lean/Exr/JxlWpFast.lean, lean/JxlWpFastCheck.lean).
 * Includes nanojpxl_modular.c; exercises wp_fast_range/wp_fill on manual
 * trees and wp_channel on parsed MA configs with single-symbol and
 * multi-symbol ANS streams (two-symbol and flat distributions).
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
static uint64_t rng_state = 0x13198a2e03707344ULL;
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

/* ---- manual tree range/fill vectors ---- */
static nj_ma_node rraw[256];
static nj_ma_leaf rleaves[256];
static uint32_t rnraw, rnleaves;

static void build_r_tree(int it, int mode) {
    memset(rraw, 0, sizeof rraw);
    memset(rleaves, 0, sizeof rleaves);
    rnraw = 0; rnleaves = 0;
    if (mode == 5) { rnraw = 0; return; }
    if (mode == 6) {
        rnraw = 1;
        rraw[0].property = -1;
        rraw[0].value = 0;
        rraw[0].child = 0;
        rleaves[0].offset = (int32_t)(rnd32() % 21u) - 10;
        rleaves[0].multiplier = 1u + rnd32() % 9u;
        rleaves[0].cluster = 0;
        rleaves[0].predictor = (rnd32() & 1u) ? 5 : 6;
        rnleaves = 1;
        return;
    }
    int maxDepth = (mode == 4) ? 2 : (int)(rnd32() % 3u) + 1;
    if (mode == 4) maxDepth = 2;
    uint32_t q[128]; int qd[128]; int qh = 0, qt = 0;
    rnraw = 1;
    rraw[0].property = 0; rraw[0].value = 0; rraw[0].child = 0;
    q[qt] = 0; qd[qt] = 0; qt++;
    while (qh < qt) {
        uint32_t idx = q[qh]; int d = qd[qh]; qh++;
        int branch;
        if (mode == 4) branch = (d < 2) && (idx == 0 || idx == 1);
        else if (mode == 7) branch = (idx == 0);
        else branch = (d < maxDepth) && (idx == 0 || (rnd32() & 1u));
        if (!branch) {
            rraw[idx].property = -1;
            rraw[idx].value = 0;
            rraw[idx].child = rnleaves;
            if (rnleaves >= 256) return;
            rleaves[rnleaves].offset = (int32_t)(rnd32() % 401u) - 200;
            rleaves[rnleaves].multiplier = 1u + rnd32() % 17u;
            rleaves[rnleaves].cluster = (uint32_t)(rnd32() % 4u);
            int pred = (rnd32() & 1u) ? 5 : 6;
            if (mode == 1) pred = (int)(rnd32() % 5u); /* not 5 or 6 */
            rleaves[rnleaves].predictor = (uint8_t)pred;
            rnleaves++;
            continue;
        }
        if (rnraw + 2 > 250) return;
        uint32_t c = rnraw;
        rnraw += 2;
        rraw[idx].child = c;
        int prop = 15;
        int val = (int)(rnd32() % 9u) - 4;
        if (mode == 2 && idx == 0) prop = 2 + (int)(rnd32() % 5u);
        else if (mode == 3 && idx == 0) {
            prop = 15;
            val = (it & 1) ? 32769 : -32769;
        } else if (mode == 4) {
            prop = 15;
            if (idx == 0) val = -16384;
            else if (idx == 1) val = 16384;
            else val = (int)(rnd32() % 9u) - 4;
        } else if (mode == 7 && idx == 0) {
            prop = 15;
            val = (it & 1) ? 32768 : -32768;
        } else {
            uint32_t k = rnd32() % 4u;
            prop = (k < 2) ? (int)k : 15;
            if (prop == 15) val = (int)(rnd32() % 9u) - 4;
            else val = (int)(rnd32() % 9u) - 4;
        }
        rraw[idx].property = prop;
        rraw[idx].value = val;
        q[qt] = c; qd[qt] = d + 1; qt++;
        q[qt] = c + 1; qd[qt] = d + 1; qt++;
    }
}

static void emit_r(int it, int mode) {
    build_r_tree(it, mode);
    nj_ma_config ma;
    memset(&ma, 0, sizeof ma);
    ma.raw = rraw;
    ma.nraw = rnraw;
    ma.root = 0;
    ma.leaves = rleaves;
    ma.nleaves = rnleaves;
    wp_range r = {0, 0};
    int ok = wp_fast_range(&ma, &r);
    uint8_t treebuf[8192]; size_t tp = 0;
    put_u32(treebuf, &tp, ma.root);
    put_u32(treebuf, &tp, ma.nraw);
    put_u32(treebuf, &tp, ma.nleaves);
    for (uint32_t i = 0; i < ma.nraw; ++i) {
        put_i32(treebuf, &tp, rraw[i].property);
        put_i32(treebuf, &tp, rraw[i].value);
        put_u32(treebuf, &tp, rraw[i].child);
    }
    for (uint32_t i = 0; i < ma.nleaves; ++i) {
        put_i32(treebuf, &tp, rleaves[i].offset);
        put_u32(treebuf, &tp, rleaves[i].multiplier);
        put_u32(treebuf, &tp, rleaves[i].cluster);
        put_u32(treebuf, &tp, rleaves[i].predictor);
    }
    int32_t channel = (rnd32() % 7u == 0) ? (int32_t)rnd32()
                                          : (int32_t)(rnd32() % 11u) - 5;
    int32_t stream = (rnd32() % 7u == 0) ? (int32_t)rnd32()
                                         : (int32_t)(rnd32() % 11u) - 5;
    size_t nlut = 0;
    if (ok) {
        if (r.hi < r.lo) return;
        nlut = (size_t)(r.hi - r.lo + 1);
        if (nlut == 0 || nlut > 512 || rnraw > 250) return;
    }
    uint8_t lutbuf[4096]; size_t lp = 0;
    if (ok) {
        wp_item stack[256];
        uint16_t lut[512];
        wp_fill(&ma, r, channel, stream, stack, 256, lut, nlut);
        for (size_t i = 0; i < nlut; ++i) put_u32(lutbuf, &lp, lut[i]);
    }
    printf("R ");
    print_hex(treebuf, tp);
    printf(" %d %d ", channel, stream);
    if (!ok) {
        printf("0 0 0 -\n");
        return;
    }
    printf("1 %d %d ", r.lo, r.hi);
    print_hex(lutbuf, lp);
    putchar('\n');
}

/* ---- wp_channel vectors ---- */
static void write_tree_header_custom(bw_t *w, const uint32_t syms[4]) {
    uint32_t alpha = syms[3] + 1u;
    bw_put(w, 0, 1); /* lz77 off */
    bw_put(w, 1, 1); bw_put(w, 0, 2); /* direct clusters nbits=0 */
    bw_put(w, 1, 1); /* use_prefix */
    write_int_config(w, 15, 5, 0, 0);
    write_count(w, alpha);
    bw_put(w, 1, 2); /* hskip=1 simple */
    bw_put(w, 3, 2); /* nsym=4 */
    int abits = bitlen32(alpha - 1);
    for (int i = 0; i < 4; ++i) bw_put(w, syms[i], abits);
    bw_put(w, 0, 1); /* lens 2,2,2,2 */
}
static int sym_index(const uint32_t syms[4], uint32_t tok) {
    for (int i = 0; i < 4; ++i) if (syms[i] == tok) return i;
    fprintf(stderr, "missing token %u\n", tok);
    exit(1);
}
static void wtok(bw_t *w, const uint32_t syms[4], uint32_t tok) {
    write_code_index(w, (uint32_t)sym_index(syms, tok));
}
static void write_leaf(bw_t *w, const uint32_t syms[4], uint32_t pred,
                       uint32_t off, uint32_t mlog, uint32_t mbits) {
    wtok(w, syms, 0);
    wtok(w, syms, pred);
    wtok(w, syms, off);
    wtok(w, syms, mlog);
    wtok(w, syms, mbits);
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
    bw_put(w, 0, 1); /* ANS, not prefix */
    bw_put(w, 0, 2); /* log_alpha = 5 */
    for (uint32_t c = 0; c < nc; ++c) write_int_config(w, 5, 5, 0, 0);
    for (uint32_t c = 0; c < nc; ++c) {
        bw_put(w, 1, 1); bw_put(w, 0, 1); /* single symbol distribution */
        write_ans_u8(w, vals[c]);
    }
}

static void write_ans_dec_header_multi(bw_t *w, uint32_t leaves,
                                       const uint32_t *clusters, uint32_t nc,
                                       int mode, int it,
                                       uint32_t split_exp, uint32_t msb,
                                       uint32_t lsb) {
    bw_put(w, 0, 1); /* lz77 off */
    if (leaves > 1) {
        bw_put(w, 1, 1);
        uint32_t nbits = (nc <= 1u) ? 0u : (nc <= 2u ? 1u : 2u);
        bw_put(w, nbits, 2);
        for (uint32_t i = 0; i < leaves; ++i)
            bw_put(w, clusters[i], (int)nbits);
    }
    bw_put(w, 0, 1); /* ANS, not prefix */
    bw_put(w, 0, 2); /* log_alpha = 5 */
    for (uint32_t c = 0; c < nc; ++c)
        write_int_config(w, 5, split_exp, msb, lsb);
    for (uint32_t c = 0; c < nc; ++c) {
        if (mode == 1) {
            /* Two-symbol distribution with non-power-of-two probability,
               forcing ANS alias buckets and state refills. */
            uint32_t v1 = 1u + (rnd32() % 31u);
            uint32_t prob = 1u + (rnd32() % 4094u);
            if ((it & 1) == 0) prob = 1024u + (rnd32() % 2048u);
            bw_put(w, 1, 1);
            bw_put(w, 1, 1);
            write_ans_u8(w, 0);
            write_ans_u8(w, v1);
            bw_put(w, prob, 12);
        } else {
            /* Flat multi-symbol distribution with assorted alphabet sizes
               including 2 and the full log_alpha=5 alphabet (32). */
            uint32_t alpha = 2u + (rnd32() % 31u);
            if ((it & 3) == 0) alpha = 5u + (uint32_t)(c % 3u);
            if (alpha > 32u) alpha = 32u;
            bw_put(w, 0, 1);
            bw_put(w, 1, 1);
            write_ans_u8(w, alpha - 1u);
        }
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

static size_t serialize_one_chan(uint8_t *out, const nj_mchan *ch) {
    size_t p = 0;
    put_u32(out, &p, ch->w);
    put_u32(out, &p, ch->h);
    put_u32(out, &p, (uint32_t)ch->stride);
    put_u32(out, &p, (uint32_t)ch->len);
    for (size_t i = 0; i < ch->len; ++i)
        put_i32(out, &p, ch->data[i]);
    return p;
}

static void emit_f_ex(int it, int choice, int reject, int dist_mode,
                      uint32_t split_exp, uint32_t msb, uint32_t lsb) {
    static const uint32_t S[4] = {0, 5, 6, 16};
    bw_t w;
    bw_init(&w);
    write_tree_header_custom(&w, S);
    uint32_t leaves = 0;
    if (choice == 0 || choice == 1 || choice == 4) {
        /* root property15 (choice0/4) or property4 (choice1) */
        wtok(&w, S, choice == 1 ? 5u : 16u);
        wtok(&w, S, 0u); /* split value 0 */
        write_leaf(&w, S, 5, 0, 0, 0);
        write_leaf(&w, S, 6, 0, 0, 0);
        leaves = 2;
    } else if (choice == 2) {
        /* nested property15: 3 leaves */
        wtok(&w, S, 16u); wtok(&w, S, 0u);
        write_leaf(&w, S, 5, 0, 0, 0);
        wtok(&w, S, 16u); wtok(&w, S, 5u);
        write_leaf(&w, S, 6, 0, 0, 0);
        write_leaf(&w, S, 5, 0, 0, 0);
        leaves = 3;
    } else {
        /* single leaf gradient/self with nontrivial offset/multiplier */
        write_leaf(&w, S, (rnd32() & 1u) ? 5u : 6u, 16u, 5u, 6u);
        leaves = 1;
    }
    uint32_t clusters[16] = {0};
    uint32_t vals[16] = {0};
    uint32_t nc = 1;
    if (leaves > 1) {
        nc = 1u + (rnd32() % leaves);
        for (uint32_t i = 0; i < leaves; ++i) clusters[i] = i % nc;
    }
    if (dist_mode == 0) {
        for (uint32_t c = 0; c < nc; ++c) vals[c] = rnd32() % 4u;
        write_ans_dec_header(&w, leaves, clusters, nc, vals);
    } else {
        write_ans_dec_header_multi(&w, leaves, clusters, nc, dist_mode, it,
                                   split_exp, msb, lsb);
    }
    size_t headerBits = w.nbits;
    if (!reject) {
        if (dist_mode == 0) {
            for (int i = 0; i < 8; ++i) bw_put(&w, 0, 8); /* trailing payload */
        } else {
            /* Enough trailing bits for ANS refills and clustered readUint. */
            for (int i = 0; i < 256; ++i) bw_put(&w, rnd32() & 255u, 8);
        }
    }
    size_t len = bw_bytes(&w);
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_br br = NJ_BR_INIT(w.d, len);
    nj_ma_config ma;
    memset(&ma, 0, sizeof ma);
    if (nj_ma_config_read(&ctx, &br, &ma, 1u << 20) != 0 || !ma.valid) return;
    (void)headerBits;

    uint32_t width = 1u + (rnd32() % 5u);
    uint32_t height = 1u + (rnd32() % 4u);
    uint32_t stride = width + (rnd32() % 3u);
    if ((size_t)stride * height > 64u) return;
    static int32_t data[128];
    memset(data, 0, sizeof data);
    size_t chlen = (size_t)stride * height;
    for (size_t i = 0; i < chlen; ++i)
        data[i] = (int32_t)(rnd32() % 201u) - 100;
    nj_mchan ch;
    memset(&ch, 0, sizeof ch);
    ch.data = data;
    ch.len = chlen;
    ch.stride = stride;
    ch.w = width;
    ch.h = height;
    nj_wp_header wp = random_wp(it);
    int32_t channel = (rnd32() % 9u == 0) ? (int32_t)rnd32()
                                          : (int32_t)(rnd32() % 9u) - 4;
    int32_t stream = (rnd32() % 9u == 0) ? (int32_t)rnd32()
                                         : (int32_t)(rnd32() % 7u) - 3;
    int sat = (rnd32() & 1u) != 0;
    int useLut = 0;
    wp_range r = {0, 0};
    wp_item stack[256];
    uint16_t lut[256];
    if (!reject && (choice == 0 || choice == 2 || choice == 3) &&
        (rnd32() & 1u)) {
        if (wp_fast_range(&ma, &r)) useLut = 1;
    }
    if (useLut) {
        size_t nlut = (size_t)(r.hi - r.lo + 1);
        if (nlut == 0 || nlut > 256) useLut = 0;
        else wp_fill(&ma, r, channel, stream, stack, 256, lut, nlut);
    }
    uint32_t initState;
    if (reject) initState = 1u + (rnd32() % 255u);
    else {
        uint32_t k = rnd32() % 6u;
        if (k == 0) initState = 0x130000u;
        else if (k == 1) initState = 0x10000u;
        else if (k == 2) initState = (rnd32() | 0x10000u);
        else if (k == 3) initState = 0xdeadbeefu;
        else if (k == 4) initState = 1u + (rnd32() % 65535u);
        else initState = 0x80000000u | (rnd32() & 0xffffu);
    }
    uint8_t inbuf[1024], outbuf[1024], metabuf[128];
    size_t inlen = serialize_one_chan(inbuf, &ch);
    ma.dec.state = initState;
    nj_pred_state ps;
    memset(&ps, 0, sizeof ps);
    if (pred_state_reset(&ctx, &ps, ch.w, &wp, NULL, 0, NULL, 0) != 0)
        return;
    const uint16_t *lutp = useLut ? lut : NULL;
    nanojpxl_result res = wp_channel(&br, &ma, &ps.sc, lutp, r,
                                     channel, stream, sat, &ch);
    int ok = (res == NANOJPXL_OK);
    if (reject && ok) return;
    size_t mp = 0;
    put_u32(metabuf, &mp, 1u << 20);
    put_u32(metabuf, &mp, wp.p1); put_u32(metabuf, &mp, wp.p2);
    put_u32(metabuf, &mp, wp.p3a); put_u32(metabuf, &mp, wp.p3b);
    put_u32(metabuf, &mp, wp.p3c); put_u32(metabuf, &mp, wp.p3d);
    put_u32(metabuf, &mp, wp.p3e);
    put_u32(metabuf, &mp, wp.w0); put_u32(metabuf, &mp, wp.w1);
    put_u32(metabuf, &mp, wp.w2); put_u32(metabuf, &mp, wp.w3);
    put_i32(metabuf, &mp, channel);
    put_i32(metabuf, &mp, stream);
    put_u32(metabuf, &mp, (uint32_t)sat);
    put_u32(metabuf, &mp, (uint32_t)useLut);
    put_u32(metabuf, &mp, initState);
    size_t outlen = 0;
    if (ok) outlen = serialize_one_chan(outbuf, &ch);
    printf("F ");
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

static void emit_f(int it, int choice, int reject) {
    emit_f_ex(it, choice, reject, 0, 5u, 0u, 0u);
}

int main(void) {
    for (int it = 0; it < 140; ++it) {
        int mode = it % 8;
        emit_r(it, mode);
    }
    for (int it = 0; it < 100; ++it) {
        int choice = it % 5;
        emit_f(it, choice, 0);
    }
    for (int it = 0; it < 16; ++it) {
        int choice = it % 5;
        emit_f(100 + it, choice, 1);
    }
    /* Multi-symbol ANS fast-path payloads: two-symbol (alias buckets) and
       flat distributions, with split/config variations incl. readUint bits. */
    for (int it = 0; it < 48; ++it) {
        int choice = it % 5;
        int mode = (it & 1) ? 2 : 1;
        uint32_t split_exp = 5u, msb = 0u, lsb = 0u;
        if ((it % 3) == 1) { split_exp = 3u; msb = 1u; lsb = 1u; }
        else if ((it % 3) == 2) { split_exp = 4u; msb = 1u; lsb = 0u; }
        emit_f_ex(200 + it, choice, 0, mode, split_exp, msb, lsb);
    }
    for (int it = 0; it < 12; ++it) {
        int choice = it % 5;
        int mode = (it & 1) ? 2 : 1;
        uint32_t split_exp = (it % 3 == 0) ? 3u : 5u;
        uint32_t msb = (it % 3 == 0) ? 1u : 0u;
        uint32_t lsb = (it % 3 == 0) ? 1u : 0u;
        emit_f_ex(300 + it, choice, 1, mode, split_exp, msb, lsb);
    }
    return 0;
}
