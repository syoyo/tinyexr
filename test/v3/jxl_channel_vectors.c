/*
 * JPEG XL modular generic channel-decode vectors for the Lean model
 * (lean/Exr/JxlChannel.lean, lean/JxlChannelCheck.lean).
 * Includes nanojpxl_modular.c; parses MA configs and calls nj_decode_channels.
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
static uint64_t rng_state = 0x9e3779b97f4a7c15ULL;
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
static int sym_index(const uint32_t syms[4], uint32_t tok) {
    for (int i = 0; i < 4; ++i) if (syms[i] == tok) return i;
    fprintf(stderr, "missing token %u in syms\n", tok);
    exit(1);
}
static void wtok(bw_t *w, const uint32_t syms[4], uint32_t tok) {
    write_code_index(w, (uint32_t)sym_index(syms, tok));
}

/* Tree decoder header with simple prefix code over four sorted symbols and
   direct tokens (<32): split_exponent=5 => split=32. */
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

/* Payload decoder header: per-cluster simple prefix code with alphabet 16
   and symbols {0,1,2,3}, direct tokens via split=32. */
static void write_payload_dec_header(bw_t *w, uint32_t leaves,
                                     const uint32_t *clusters, uint32_t nc) {
    bw_put(w, 0, 1); /* lz77 off */
    if (leaves > 1) {
        bw_put(w, 1, 1); /* direct cluster map */
        uint32_t nbits = (nc <= 1u) ? 0u : (nc <= 2u ? 1u : 2u);
        bw_put(w, nbits, 2);
        for (uint32_t i = 0; i < leaves; ++i)
            bw_put(w, clusters[i], (int)nbits);
    }
    bw_put(w, 1, 1); /* use_prefix */
    for (uint32_t c = 0; c < nc; ++c) write_int_config(w, 15, 5, 0, 0);
    for (uint32_t c = 0; c < nc; ++c) write_count(w, 16);
    for (uint32_t c = 0; c < nc; ++c) {
        bw_put(w, 1, 2); /* hskip=1 simple */
        bw_put(w, 3, 2); /* nsym=4 */
        for (int i = 0; i < 4; ++i) bw_put(w, (uint32_t)i, 4);
        bw_put(w, 0, 1); /* lens 2,2,2,2 */
    }
}

static void write_leaf(bw_t *w, const uint32_t syms[4], uint32_t pred,
                       uint32_t off, uint32_t mlog, uint32_t mbits) {
    wtok(w, syms, 0); /* leaf marker */
    wtok(w, syms, pred);
    wtok(w, syms, off);
    wtok(w, syms, mlog);
    wtok(w, syms, mbits);
}

static nj_wp_header make_wp(int it) {
    nj_wp_header wp;
    if (it % 3 == 0) {
        wp.p1 = 16; wp.p2 = 10; wp.p3a = 7; wp.p3b = 7; wp.p3c = 7;
        wp.p3d = 0; wp.p3e = 0;
        wp.w0 = 13; wp.w1 = 12; wp.w2 = 12; wp.w3 = 12;
    } else if (it % 7 == 0) {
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

static size_t serialize_channels(uint8_t *out, uint32_t nch,
                                 const nj_mchan *chans,
                                 const int32_t data[][512]) {
    size_t p = 0;
    put_u32(out, &p, nch);
    for (uint32_t ci = 0; ci < nch; ++ci) {
        put_u32(out, &p, chans[ci].w);
        put_u32(out, &p, chans[ci].h);
        put_u32(out, &p, (uint32_t)chans[ci].stride);
        put_u32(out, &p, (uint32_t)chans[ci].len);
        for (size_t j = 0; j < chans[ci].len; ++j)
            put_i32(out, &p, data[ci][j]);
    }
    return p;
}

static void emit_vector(bw_t *w, size_t headerBits, uint32_t limit,
                        uint32_t nch, const uint32_t *cw, const uint32_t *chh,
                        const uint32_t *cstride, const nj_wp_header *wp,
                        uint32_t stream_idx, int truncate) {
    size_t totalPx = 0;
    for (uint32_t ci = 0; ci < nch; ++ci)
        totalPx += (size_t)cw[ci] * chh[ci];
    if (!truncate) {
        for (size_t i = 0; i < totalPx; ++i)
            write_code_index(w, rnd32() % 4u);
    } else {
        /* keep only the header bits: no payload tokens */
        w->nbits = headerBits;
    }
    size_t len = bw_bytes(w);
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_br br = NJ_BR_INIT(w->d, len);
    nj_ma_config ma;
    memset(&ma, 0, sizeof ma);
    int rc = nj_ma_config_read(&ctx, &br, &ma, limit);
    if (rc != 0 || !ma.valid) return;
    static int32_t data[6][512];
    nj_mchan chans[6];
    memset(chans, 0, sizeof chans);
    if (nch > 6) return;
    for (uint32_t ci = 0; ci < nch; ++ci) {
        size_t clen = (size_t)cstride[ci] * chh[ci];
        if (clen > 512) return;
        for (size_t j = 0; j < clen; ++j)
            data[ci][j] = (int32_t)(rnd32() % 201u) - 100;
        chans[ci].data = data[ci];
        chans[ci].len = clen;
        chans[ci].stride = cstride[ci];
        chans[ci].w = cw[ci];
        chans[ci].h = chh[ci];
    }
    uint8_t inbuf[8192], outbuf[8192];
    size_t inlen = serialize_channels(inbuf, nch, chans, data);
    nanojpxl_result res = nj_decode_channels(&ctx, &br, &ma, wp, stream_idx,
                                             chans, nch);
    int ok = (res == NANOJPXL_OK);
    size_t outlen = 0;
    if (ok) outlen = serialize_channels(outbuf, nch, chans, data);
    printf("D %u ", limit);
    print_hex(w->d, len);
    printf(" %u %u %u %u %u %u %u %u %u %u %u %u ",
           wp->p1, wp->p2, wp->p3a, wp->p3b, wp->p3c, wp->p3d, wp->p3e,
           wp->w0, wp->w1, wp->w2, wp->w3, stream_idx);
    print_hex(inbuf, inlen);
    printf(" %d ", ok ? 0 : 1);
    if (ok) print_hex(outbuf, outlen); else putchar('-');
    putchar('\n');
}

static void setup_case(int c, bw_t *w, uint32_t *leaves_out) {
    static const uint32_t S0123[4] = {0, 1, 2, 3};
    static const uint32_t S02616[4] = {0, 2, 6, 16};
    static const uint32_t S05910[4] = {0, 5, 10, 12};
    static const uint32_t S0126[4] = {0, 1, 2, 6};
    static const uint32_t S01217[4] = {0, 1, 2, 17};
    if (c == 0) {
        /* property 0 (channel), leaves predicates zero/west, varied mult */
        write_tree_header_custom(w, S0123);
        wtok(w, S0123, 1); wtok(w, S0123, 2);
        write_leaf(w, S0123, 0, 2, 1, 1);
        write_leaf(w, S0123, 1, 1, 2, 0);
        *leaves_out = 2;
    } else if (c == 1) {
        /* property 1 (stream) */
        write_tree_header_custom(w, S0123);
        wtok(w, S0123, 2); wtok(w, S0123, 2);
        write_leaf(w, S0123, 2, 0, 0, 0);
        write_leaf(w, S0123, 3, 0, 0, 1);
        *leaves_out = 2;
    } else if (c == 2) {
        /* property 2 (y coordinate), full neighbour properties */
        write_tree_header_custom(w, S0123);
        wtok(w, S0123, 3); wtok(w, S0123, 2);
        write_leaf(w, S0123, 1, 1, 1, 0);
        write_leaf(w, S0123, 2, 2, 1, 1);
        *leaves_out = 2;
    } else if (c == 3) {
        /* property 9 gradient lookup + saturated gradient path */
        write_tree_header_custom(w, S05910);
        wtok(w, S05910, 10); wtok(w, S05910, 0);
        write_leaf(w, S05910, 5, 0, 0, 0);
        write_leaf(w, S05910, 5, 0, 0, 0);
        *leaves_out = 2;
    } else if (c == 4) {
        /* weighted: property 15 split + self-correcting / north leaves */
        write_tree_header_custom(w, S02616);
        wtok(w, S02616, 16); wtok(w, S02616, 2);
        write_leaf(w, S02616, 6, 0, 0, 0);
        write_leaf(w, S02616, 2, 0, 0, 0);
        *leaves_out = 2;
    } else if (c == 5) {
        /* weighted but neighbour properties unused: property 0 only */
        write_tree_header_custom(w, S0126);
        wtok(w, S0126, 1); wtok(w, S0126, 2);
        write_leaf(w, S0126, 6, 0, 0, 0);
        write_leaf(w, S0126, 2, 0, 0, 0);
        *leaves_out = 2;
    } else if (c == 6) {
        /* extra-channel property 16 */
        write_tree_header_custom(w, S01217);
        wtok(w, S01217, 17); wtok(w, S01217, 2);
        write_leaf(w, S01217, 1, 0, 0, 0);
        write_leaf(w, S01217, 2, 0, 0, 0);
        *leaves_out = 2;
    } else if (c == 7) {
        /* single leaf */
        write_tree_header_custom(w, S0123);
        write_leaf(w, S0123, 2, 1, 1, 1);
        *leaves_out = 1;
    } else {
        /* 3-leaf nested tree */
        write_tree_header_custom(w, S0123);
        wtok(w, S0123, 1); wtok(w, S0123, 2);
        write_leaf(w, S0123, 0, 0, 0, 0);
        wtok(w, S0123, 3); wtok(w, S0123, 2);
        write_leaf(w, S0123, 2, 1, 1, 0);
        write_leaf(w, S0123, 3, 0, 0, 1);
        *leaves_out = 3;
    }
}

int main(void) {
    /* 90 valid cases cycling all tree shapes. */
    for (int it = 0; it < 90; ++it) {
        int c = it % 9;
        bw_t w;
        bw_init(&w);
        uint32_t leaves = 0;
        setup_case(c, &w, &leaves);
        uint32_t clusters[16] = {0};
        uint32_t nc = 1u;
        if (leaves > 1 && (rnd32() & 3u) != 0) {
            uint32_t maxnc = leaves < 3 ? leaves : 3;
            nc = 1u + (rnd32() % maxnc);
            if (nc > leaves) nc = leaves;
            for (uint32_t i = 0; i < leaves; ++i) clusters[i] = i % nc;
        }
        write_payload_dec_header(&w, leaves, clusters, nc);
        size_t hb = w.nbits;

        uint32_t nch = 1u + (rnd32() % 3u);
        uint32_t cw[6], chh[6], cstride[6];
        for (uint32_t ci = 0; ci < nch; ++ci) {
            cw[ci] = 1u + (rnd32() % 4u);
            chh[ci] = 1u + (rnd32() % 3u);
            if (c == 6 && ci == 1) {
                cw[ci] = cw[0];
                chh[ci] = chh[0];
            }
            cstride[ci] = cw[ci] + (rnd32() % 3u);
        }
        if (c == 6 && nch < 2) {
            nch = 2;
            cw[1] = cw[0]; chh[1] = chh[0];
            cstride[1] = cstride[0] + (rnd32() % 2u);
        }
        nj_wp_header wp = make_wp(it);
        uint32_t stream_idx = rnd32() % 4u;
        emit_vector(&w, hb, 1u << 20, nch, cw, chh, cstride, &wp,
                    stream_idx, 0);
    }
    /* Truncated-payload rejects: valid headers/channels, no payload bits. */
    for (int it = 0; it < 12; ++it) {
        bw_t w;
        bw_init(&w);
        uint32_t leaves = 0;
        setup_case(2, &w, &leaves);
        uint32_t clusters[16] = {0};
        write_payload_dec_header(&w, leaves, clusters, 1);
        size_t hb = w.nbits;
        uint32_t nch = 1;
        uint32_t cw[1] = {4};
        uint32_t chh[1] = {3};
        uint32_t cstride[1] = {5};
        nj_wp_header wp = make_wp(it);
        emit_vector(&w, hb, 1u << 20, nch, cw, chh, cstride, &wp,
                    (uint32_t)(it % 3), 1);
    }
    return 0;
}
