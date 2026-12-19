/*
 * JPEG XL VarDCT header/descriptor vectors for the Lean model
 * (lean/Exr/JxlVarDct.lean, lean/JxlVarDctCheck.lean).
 * Covers transform descriptor tables, natural coefficient orders, quantizer,
 * LF colour-correlation (including f16->f32 bits), and HF block-context
 * headers/cluster maps.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_vardct.c"
#include "nanojpxl_dct.c"
#include "nanojpxl_filter.c"
#include "nanojpxl_lossy.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t d[16384]; size_t nbits; } bw_t;
static void bw_init(bw_t *w) { memset(w, 0, sizeof *w); }
static void bw_put(bw_t *w, uint32_t v, int n) {
    for (int i = 0; i < n; ++i) {
        if ((v >> i) & 1u)
            w->d[w->nbits / 8] |= (uint8_t)(1u << (w->nbits % 8));
        w->nbits++;
    }
}
static size_t bw_bytes(const bw_t *w) { return (w->nbits + 7) / 8; }
static uint64_t rng_state = 0x9e3779b97f4a7c15ULL;
static uint32_t rnd32(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}
static int bitlen32(uint32_t x) { int n = 0; while (x) { n++; x >>= 1; } return n; }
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
static void put_u64(uint8_t *buf, size_t *p, uint64_t v) {
    put_u32(buf, p, (uint32_t)(v & 0xffffffffu));
    put_u32(buf, p, (uint32_t)(v >> 32));
}
static void put_i32(uint8_t *buf, size_t *p, int32_t v) { put_u32(buf, p, (uint32_t)v); }
static uint32_t f32_bits(float f) {
    uint32_t u = 0;
    memcpy(&u, &f, sizeof u);
    return u;
}


static void write_field(bw_t *w, uint32_t sel, uint32_t val,
                        const uint32_t c[4], const int n[4]) {
    (void)c;
    bw_put(w, sel, 2);
    if (n[sel] != 0) {
        uint32_t mask = (n[sel] == 32) ? 0xffffffffu : ((1u << n[sel]) - 1u);
        bw_put(w, val & mask, n[sel]);
    }
}

static uint32_t order_hash(const uint16_t *out, uint32_t n) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; ++i) {
        h = h * 16777619u + out[2 * i];
        h = h * 16777619u + out[2 * i + 1];
    }
    return h;
}

static void emit_transforms(void) {
    for (int tr = 0; tr < NJ_TR_COUNT; ++tr) {
        uint32_t bw, bh, mw, mh;
        nj_tr_select_size(tr, &bw, &bh);
        int midx = nj_tr_matrix_index(tr);
        int ord = nj_tr_order_id(tr);
        nj_tr_matrix_size(tr, &mw, &mh);
        int trans = nj_tr_need_transpose(tr);
        printf("T %d %u %u %d %d %u %u %d\n", tr, bw, bh, midx, ord, mw, mh,
               trans);
    }
}

static void emit_orders(void) {
    static const uint16_t lf_table[13][2] = {
        {8,8},{8,8},{16,16},{32,32},{16,8},{32,8},{32,16},{64,64},{64,32},
        {128,128},{128,64},{256,256},{256,128}
    };
    static uint16_t out[2 * 65536];
    for (int id = 0; id < 13; ++id) {
        uint32_t bw = lf_table[id][0], bh = lf_table[id][1];
        uint32_t n = bw * bh;
        memset(out, 0xff, sizeof(uint16_t) * 2 * n);
        fill_natural_order(bw, bh, out);
        uint32_t h = order_hash(out, n);
        printf("O %d %u %u", id, n, h);
        for (uint32_t i = 0; i < 4; ++i)
            printf(" %u %u", out[2 * i], out[2 * i + 1]);
        for (uint32_t i = n - 4; i < n; ++i)
            printf(" %u %u", out[2 * i], out[2 * i + 1]);
        putchar('\n');
    }
}

static void emit_quantizer(void) {
    uint8_t buf[8];
    for (int it = 0; it < 60; ++it) {
        for (int i = 0; i < 8; ++i) buf[i] = (uint8_t)rnd32();
        nj_br br = NJ_BR_INIT(buf, sizeof buf);
        nj_quantizer q;
        memset(&q, 0, sizeof q);
        nj_quantizer_read(&br, &q);
        printf("Q ");
        print_hex(buf, sizeof buf);
        printf(" %u %u %zu %d\n", q.global_scale, q.quant_lf,
               nj_br_bits_read(&br), br.err ? 1 : 0);
    }
}

static void emit_lf_corr(void) {
    static const uint16_t f16_pat[14] = {
        0x0000, 0x8000, 0x0001, 0x03ff, 0x8001, 0x7bff,
        0x3c00, 0xbc00, 0x0400, 0x7800, 0x0200, 0x0401,
        0x7c00, 0xfc00
    };
    static const uint32_t cf_sel[4] = {84, 0, 2, 258};
    static const uint32_t cf_c[4] = {84, 256, 2, 258};
    static const int cf_n[4] = {0, 0, 8, 16};
    (void)cf_sel;
    for (int it = 0; it < 60; ++it) {
        bw_t w;
        bw_init(&w);
        if (it < 12) {
            bw_put(&w, 1, 1);
            for (int k = 0; k < 3; ++k) bw_put(&w, rnd32() & 255u, 8);
        } else {
            bw_put(&w, 0, 1);
            uint32_t sel = rnd32() % 4u;
            uint32_t val = rnd32();
            write_field(&w, sel, val, cf_c, cf_n);
            uint16_t f0 = f16_pat[rnd32() % 14u];
            uint16_t f1 = f16_pat[rnd32() % 14u];
            bw_put(&w, f0, 16);
            bw_put(&w, f1, 16);
            bw_put(&w, rnd32() & 255u, 8);
            bw_put(&w, rnd32() & 255u, 8);
            for (int k = 0; k < 4; ++k) bw_put(&w, rnd32() & 255u, 8);
        }
        size_t len = bw_bytes(&w);
        if (len == 0) len = 1;
        nj_br br = NJ_BR_INIT(w.d, len);
        nj_lf_chan_corr c;
        memset(&c, 0, sizeof c);
        nj_lf_chan_corr_read(&br, &c);
        uint32_t bx = 0, bb = 0;
        memcpy(&bx, &c.base_correlation_x, sizeof bx);
        memcpy(&bb, &c.base_correlation_b, sizeof bb);
        printf("C ");
        print_hex(w.d, len);
        printf(" %u %u %u %u %u %zu %d\n", c.colour_factor, bx, bb,
               c.x_factor_lf, c.b_factor_lf, nj_br_bits_read(&br),
               br.err ? 1 : 0);
    }
}

static void emit_hf_ctx(const bw_t *w) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    size_t len = bw_bytes(w);
    if (len == 0) len = 1;
    nj_br br = NJ_BR_INIT(w->d, len);
    nj_hf_block_ctx bc;
    memset(&bc, 0, sizeof bc);
    int rc = nj_hf_block_ctx_read(&ctx, &br, &bc);
    printf("H ");
    print_hex(w->d, len);
    printf(" %d ", rc == 0 ? 0 : 1);
    if (rc == 0) {
        uint8_t meta[284];
        size_t mp = 0;
        put_u64(meta, &mp, (uint64_t)nj_br_bits_read(&br));
        put_u32(meta, &mp, bc.nlf[0]);
        put_u32(meta, &mp, bc.nlf[1]);
        put_u32(meta, &mp, bc.nlf[2]);
        put_u32(meta, &mp, bc.nqf);
        put_u32(meta, &mp, bc.num_block_clusters);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < 16; ++i)
                put_i32(meta, &mp, bc.lf_thresholds[c][i]);
        for (int i = 0; i < 16; ++i)
            put_u32(meta, &mp, bc.qf_thresholds[i]);
        print_hex(meta, mp);
        putchar(' ');
        print_hex(bc.map.data, bc.map.size);
    } else {
        printf("- -");
    }
    putchar('\n');
    nj_hf_block_ctx_free(&ctx, &bc);
}

static const uint32_t lf_c[4] = {0, 16, 272, 65808};
static const int lf_n[4] = {4, 8, 16, 32};
static const uint32_t qf_c[4] = {0, 4, 12, 44};
static const int qf_n[4] = {2, 3, 5, 8};

static void build_custom(bw_t *w, int it, const int nlf[3], int nqf,
                         int nbits, int hole, int trunc_bits) {
    bw_init(w);
    bw_put(w, 0, 1);
    for (int c = 0; c < 3; ++c) {
        bw_put(w, (uint32_t)nlf[c], 4);
        for (int i = 0; i < nlf[c]; ++i) {
            uint32_t sel = (uint32_t)((it + c + i) % 4);
            write_field(w, sel, rnd32(), lf_c, lf_n);
        }
    }
    bw_put(w, (uint32_t)nqf, 4);
    for (int i = 0; i < nqf; ++i) {
        uint32_t sel = (uint32_t)((it + i) % 4);
        write_field(w, sel, rnd32(), qf_c, qf_n);
    }
    int bsize = (nlf[0] + 1) * (nlf[1] + 1) * (nlf[2] + 1) * (nqf + 1);
    if (trunc_bits >= 0) {
        if ((int)w->nbits > trunc_bits) w->nbits = (size_t)trunc_bits;
        return;
    }
    bw_put(w, 1, 1); /* direct cluster map */
    bw_put(w, (uint32_t)nbits, 2);
    uint32_t n = (uint32_t)bsize * 39u;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t v;
        if (hole) v = (i % 2u == 0) ? 0u : 2u;
        else if (nbits == 0) v = 0;
        else v = i % (1u << nbits);
        bw_put(w, v, nbits);
    }
}

static void emit_hf_ctx_vectors(void) {
    /* default map branch */
    for (int it = 0; it < 12; ++it) {
        bw_t w;
        bw_init(&w);
        bw_put(&w, 1, 1);
        for (int k = 0; k < 3; ++k) bw_put(&w, rnd32() & 255u, 8);
        emit_hf_ctx(&w);
    }
    /* custom thresholds + direct cluster maps */
    for (int it = 0; it < 36; ++it) {
        int nlf[3] = {(it + 0) % 3, (it + 1) % 3, (it + 2) % 3};
        if (it == 10) { nlf[0] = 3; nlf[1] = 3; nlf[2] = 3; } /* bsize64 */
        else if (it == 11) { nlf[0] = 1; nlf[1] = 1; nlf[2] = 1; }
        int nqf = (it == 10) ? 0 : (it + 3) % 3;
        int nbits = it % 4;
        bw_t w;
        build_custom(&w, it, nlf, nqf, nbits, 0, -1);
        emit_hf_ctx(&w);
    }
    /* rejects: bsize > 64, cluster hole, header truncation */
    for (int it = 0; it < 6; ++it) {
        bw_t w;
        int nlf[3] = {15, 15, it % 2};
        build_custom(&w, 100 + it, nlf, 0, 0, 0, -1);
        emit_hf_ctx(&w);
    }
    for (int it = 0; it < 6; ++it) {
        bw_t w;
        int nlf[3] = {0, 0, 0};
        build_custom(&w, 200 + it, nlf, 0, 2, 1, -1);
        emit_hf_ctx(&w);
    }
    for (int it = 0; it < 8; ++it) {
        bw_t w;
        int nlf[3] = {1, 2, 0};
        int nqf = 1;
        build_custom(&w, 300 + it, nlf, nqf, 0, 0, -1);
        if (w.nbits > 1) w.nbits = (size_t)(1 + (it * 3) % (int)(w.nbits - 1));
        emit_hf_ctx(&w);
    }
}


static const uint32_t uo_c[4] = {0x5F, 0x13, 0x00, 0x00};
static const int uo_n[4] = {0, 0, 0, 13};

static void write_perm_dec_header(bw_t *w) {
    bw_put(w, 0, 1); /* lz77 off */
    bw_put(w, 1, 1); /* direct cluster map */
    bw_put(w, 0, 2); /* nbits = 0 -> all clusters 0 */
    bw_put(w, 1, 1); /* use_prefix */
    bw_put(w, 15, 4); /* config split_exponent = log_alpha = 15 */
    bw_put(w, 0, 1); /* prefix count = 1 (single symbol 0) */
}

static void write_dist_dec_header(bw_t *w, uint32_t num_dist, int nbits) {
    bw_put(w, 0, 1); /* lz77 off */
    bw_put(w, 1, 1); /* direct cluster map */
    bw_put(w, (uint32_t)nbits, 2);
    uint32_t nc = 1u << nbits;
    for (uint32_t i = 0; i < num_dist; ++i)
        bw_put(w, i % nc, nbits);
    bw_put(w, 1, 1); /* use_prefix */
    for (uint32_t c = 0; c < nc; ++c) bw_put(w, 15, 4);
    for (uint32_t c = 0; c < nc; ++c) bw_put(w, 0, 1);
}

static void emit_hf_pass(const bw_t *w, uint32_t presets, uint32_t bc_nc,
                         uint32_t used_orders) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    size_t len = bw_bytes(w);
    if (len == 0) len = 1;
    nj_br br = NJ_BR_INIT(w->d, len);
    nj_hf_block_ctx bc;
    memset(&bc, 0, sizeof bc);
    bc.num_block_clusters = bc_nc;
    nj_hf_pass hp;
    nj_natural_orders no;
    memset(&hp, 0, sizeof hp);
    memset(&no, 0, sizeof no);
    int rc = nj_hf_pass_read(&ctx, &br, &hp, &bc, presets, &no);
    printf("P ");
    print_hex(w->d, len);
    printf(" %u %u %u %d %zu", presets, bc_nc, used_orders, rc == 0 ? 0 : 1,
           nj_br_bits_read(&br));
    if (rc != 0) {
        printf(" -\n");
        return;
    }
    nj_dec *d = &hp.dist;
    uint32_t nact = 0;
    for (int idx = 0; idx < 13; ++idx)
        if ((used_orders >> idx) & 1u) nact += 3;
    printf(" %u %u %d %d %u %u %u %u %u %u %u %u", d->num_dist,
           d->num_clusters, d->use_prefix, d->lz77_enabled, d->min_symbol,
           d->min_length, nj_dec_configs(d)[0].split_exponent,
           nj_dec_configs(d)[0].split, nj_dec_configs(d)[0].msb_in_token,
           nj_dec_configs(d)[0].lsb_in_token, (unsigned)nj_dec_clusters(d)[0],
           nact);
    for (int idx = 0; idx < 13; ++idx) {
        if (!((used_orders >> idx) & 1u)) continue;
        const uint32_t bw = order_block_sizes[idx][0];
        const uint32_t bh = order_block_sizes[idx][1];
        const uint32_t size = bw * bh;
        for (int c = 0; c < 3; ++c) {
            const uint16_t *ord = nj_u16s(&hp.order[idx][c]);
            uint32_t h = order_hash(ord, size);
            printf(" %d %d %u %u %u %u %u %u", idx, c, size, h, ord[0],
                   ord[1], ord[2 * (size - 1)], ord[2 * (size - 1) + 1]);
        }
    }
    putchar('\n');
    nj_hf_pass_free(&ctx, &hp);
    nj_natural_orders_free(&ctx, &no);
}

static void emit_hf_pass_vectors(void) {
    for (int it = 0; it < 25; ++it) {
        uint32_t presets = 1u + (uint32_t)(it % 3);
        uint32_t bc_nc = 1u + (uint32_t)(it % 4);
        int nbits = it % 3;
        bw_t w;
        bw_init(&w);
        write_field(&w, 2, 0, uo_c, uo_n);
        write_dist_dec_header(&w, 495u * presets * bc_nc, nbits);
        emit_hf_pass(&w, presets, bc_nc, 0);
    }
    static const uint32_t masks[6] = {1u, 2u, 3u, 0x1Fu, 0x7Fu, 0x8Fu};
    for (int mi = 0; mi < 6; ++mi) {
        for (int rep = 0; rep < 2; ++rep) {
            uint32_t presets = 1u + (uint32_t)((mi + rep) % 2);
            uint32_t bc_nc = 1u + (uint32_t)((mi + rep) % 3);
            int nbits = (mi + rep) % 3;
            bw_t w;
            bw_init(&w);
            write_field(&w, 3, masks[mi], uo_c, uo_n);
            write_perm_dec_header(&w);
            write_dist_dec_header(&w, 495u * presets * bc_nc, nbits);
            emit_hf_pass(&w, presets, bc_nc, masks[mi]);
        }
    }
    /* rejects */
    for (int it = 0; it < 4; ++it) {
        bw_t w;
        bw_init(&w);
        write_field(&w, 3, 1u + (uint32_t)(it & 1), uo_c, uo_n);
        emit_hf_pass(&w, 1, 1, 1);
    }
    for (int it = 0; it < 4; ++it) {
        bw_t w;
        bw_init(&w);
        write_field(&w, 2, 0, uo_c, uo_n);
        emit_hf_pass(&w, 50000u + (uint32_t)it, 1000u, 0);
    }
    for (int it = 0; it < 4; ++it) {
        bw_t w;
        bw_init(&w);
        write_field(&w, 2, 0, uo_c, uo_n);
        for (int k = 0; k < it; ++k) bw_put(&w, 0, 1);
        emit_hf_pass(&w, 1, 1, 0);
    }
}


/* ---- modular-stream writers for nj_hf_meta_read vectors ---- */
static uint32_t rev2b(uint32_t v) {
    return ((v & 1u) << 1) | ((v >> 1) & 1u);
}
static void write_code_index2(bw_t *w, uint32_t idx) {
    bw_put(w, rev2b(idx & 3u), 2);
}
static int sym_index4(const uint32_t syms[4], uint32_t tok) {
    for (int i = 0; i < 4; ++i)
        if (syms[i] == tok) return i;
    fprintf(stderr, "missing sym %u\n", tok);
    exit(1);
}
static void wtok4(bw_t *w, const uint32_t syms[4], uint32_t tok) {
    write_code_index2(w, (uint32_t)sym_index4(syms, tok));
}
static void write_count_hdr(bw_t *w, uint32_t count) {
    if (count == 1) { bw_put(w, 0, 1); return; }
    uint32_t n = 0;
    while ((1u << (n + 1)) <= count - 1u && n < 15) n++;
    uint32_t v = count - 1u - (1u << n);
    bw_put(w, 1, 1);
    bw_put(w, n, 4);
    bw_put(w, v, (int)n);
}
static void write_int_cfg_hdr(bw_t *w, uint32_t log_alpha,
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
static void write_ma_tree_hdr(bw_t *w, const uint32_t syms[4]) {
    uint32_t alpha = syms[3] + 1u;
    bw_put(w, 0, 1);
    bw_put(w, 1, 1); bw_put(w, 0, 2);
    bw_put(w, 1, 1);
    write_int_cfg_hdr(w, 15, 15, 0, 0);
    write_count_hdr(w, alpha);
    bw_put(w, 1, 2);
    bw_put(w, 3, 2);
    int abits = bitlen32(alpha - 1);
    for (int i = 0; i < 4; ++i) bw_put(w, syms[i], abits);
    bw_put(w, 0, 1);
}
static void write_prefix_dec_hdr(bw_t *w, const uint32_t syms[4]) {
    uint32_t alpha = syms[3] + 1u;
    bw_put(w, 0, 1);
    bw_put(w, 1, 1);
    write_int_cfg_hdr(w, 15, 15, 0, 0);
    write_count_hdr(w, alpha);
    bw_put(w, 1, 2);
    bw_put(w, 3, 2);
    int abits = bitlen32(alpha - 1);
    for (int i = 0; i < 4; ++i) bw_put(w, syms[i], abits);
    bw_put(w, 0, 1);
}
static void write_leaf_toks(bw_t *w, const uint32_t syms[4],
                            uint32_t pred, uint32_t off,
                            uint32_t mlog, uint32_t mbits) {
    wtok4(w, syms, 0);
    wtok4(w, syms, pred);
    wtok4(w, syms, off);
    wtok4(w, syms, mlog);
    wtok4(w, syms, mbits);
}

static void build_hf_meta_stream(bw_t *w, uint32_t lf_width, uint32_t lf_height,
                                 const uint32_t up[3],
                                 const uint32_t syms[4],
                                 int32_t *c0, int32_t *c1,
                                 int32_t *c2, int32_t *c3,
                                 uint32_t bw, uint32_t bh, uint32_t nb_blocks,
                                 uint32_t cfl_w, uint32_t cfl_h) {
    bw_init(w);
    uint32_t nb_bits = (bw * bh > 1) ? (uint32_t)bitlen32(bw * bh - 1) : 0u;
    bw_put(w, nb_blocks - 1u, (int)nb_bits);
    /* stream header: local tree, default weighted predictor, no transforms */
    bw_put(w, 0, 1);
    bw_put(w, 1, 1);
    bw_put(w, 0, 2);
    uint32_t alpha = syms[3] + 1u;
    uint32_t abits = (uint32_t)bitlen32(alpha - 1);
    (void)up;
    /* local MA tree with one predictor-0 leaf */
    write_ma_tree_hdr(w, syms);
    write_leaf_toks(w, syms, 0, 0, 0, 0);
    /* channel decoder: 4-symbol prefix code with the same tokens */
    write_prefix_dec_hdr(w, syms);
    uint32_t widths[4] = {cfl_w, cfl_w, nb_blocks, bw};
    uint32_t heights[4] = {cfl_h, cfl_h, 2, bh};
    int32_t *vals[4] = {c0, c1, c2, c3};
    for (int ci = 0; ci < 4; ++ci) {
        for (uint32_t y = 0; y < heights[ci]; ++y)
            for (uint32_t x = 0; x < widths[ci]; ++x) {
                int32_t v = vals[ci][y * widths[ci] + x];
                uint32_t tok = v >= 0 ? (uint32_t)(2 * v)
                                      : (uint32_t)(-2 * v - 1);
                for (int k = 0; k < 4; ++k) if (syms[k] == tok) {
                    write_code_index2(w, (uint32_t)k);
                    goto tok_done;
                }
                fprintf(stderr, "bad tok %u for val %d\n", tok, v);
                exit(1);
            tok_done: ;
            }
    }
    (void)lf_width; (void)lf_height; (void)abits;
}

static void emit_hf_meta(const bw_t *w, uint32_t num_lf_groups,
                         uint32_t lf_group_idx, uint32_t lf_width,
                         uint32_t lf_height, const uint32_t up[3],
                         const nj_epf *epf, uint32_t gscale) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    size_t len = bw_bytes(w);
    if (len == 0) len = 1;
    nj_br br = NJ_BR_INIT(w->d, len);
    nj_hf_meta meta;
    memset(&meta, 0, sizeof meta);
    int rc = nj_hf_meta_read(&ctx, &br, &meta, num_lf_groups, lf_group_idx,
                             lf_width, lf_height, up, NULL, epf, gscale);
    printf(epf ? "M2 " : "M ");
    print_hex(w->d, len);
    printf(" %u %u %u %u %u %u %u", num_lf_groups, lf_group_idx, lf_width,
           lf_height, up[0], up[1], up[2]);
    if (epf) {
        uint32_t qm;
        memcpy(&qm, &epf->quant_mul, 4);
        printf(" %u %u", qm, gscale);
        for (int i = 0; i < 8; ++i) {
            uint32_t q;
            memcpy(&q, &epf->sharp_lut[i], 4);
            printf(" %u", q);
        }
    }
    printf(" %d", rc == 0 ? 0 : 1);
    if (rc != 0) {
        printf(" - -\n");
        return;
    }
    uint8_t mb[4096];
    size_t mp = 0;
    put_u64(mb, &mp, (uint64_t)nj_br_bits_read(&br));
    put_u32(mb, &mp, meta.cfl_w);
    put_u32(mb, &mp, meta.cfl_h);
    put_u32(mb, &mp, meta.bw);
    put_u32(mb, &mp, meta.bh);
    const int32_t *xfy = meta.x_from_y.data;
    const int32_t *bfy = meta.b_from_y.data;
    for (uint32_t i = 0; i < meta.cfl_w * meta.cfl_h; ++i)
        put_i32(mb, &mp, xfy[i]);
    for (uint32_t i = 0; i < meta.cfl_w * meta.cfl_h; ++i)
        put_i32(mb, &mp, bfy[i]);
    const nj_block_info *bi = meta.block_info.data;
    for (uint32_t i = 0; i < meta.bw * meta.bh; ++i) {
        put_u32(mb, &mp, (uint32_t)bi[i].dct_select);
        put_i32(mb, &mp, bi[i].dct_select == 0xfe ? 0 : bi[i].hf_mul);
    }
    if (epf) {
        const float *sig = nj_f32s(&meta.epf_sigma);
        for (uint32_t i = 0; i < meta.bw * meta.bh; ++i)
            put_u32(mb, &mp, f32_bits(sig[i]));
    }
    printf(" %zu ", nj_br_bits_read(&br));
    print_hex(mb, mp);
    putchar('\n');
    nj_hf_meta_free(&ctx, &meta);
}

static void emit_hf_meta_vectors(void) {
    static const uint32_t MOK[4] = {0, 2, 8, 12}; /* decoded values 0,1,4,6 */
    static const uint32_t MBADDS[4] = {0, 2, 8, 60}; /* decoded 0,1,4,30 */
    static const uint32_t MBADSH[4] = {0, 2, 8, 16}; /* decoded 0,1,4,8 */
    static const uint32_t MBADNEG[4] = {0, 1, 4, 6}; /* decoded 0,-1,2,3 */
    int32_t c0buf[256], c1buf[256], c2buf[512], c3buf[256];
    for (int it = 0; it < 36; ++it) {
        uint32_t bwx = (uint32_t)(1 + (it % 4));
        uint32_t bhx = (uint32_t)(1 + ((it / 4) % 3));
        uint32_t up[3] = {0, 0, 0};
        if (it % 5 == 1) up[0] = 1;
        else if (it % 5 == 2) up[1] = 1;
        else if (it % 5 == 3) { up[0] = 1; up[1] = 3; }
        if (up[0] || up[1]) { if (bwx & 1u) bwx++; if (bhx & 1u) bhx++; }
        if (bwx > 8) bwx = 8;
        if (bhx > 8) bhx = 8;
        uint32_t lf_width = bwx * 8u, lf_height = bhx * 8u;
        uint32_t cfl_w = (lf_width + 63u) / 64u;
        uint32_t cfl_h = (lf_height + 63u) / 64u;
        uint32_t bw = (lf_width + 7u) / 8u, bh = (lf_height + 7u) / 8u;
        /* tiling */
        uint8_t occ[64];
        memset(occ, 0, sizeof occ);
        uint32_t starts_ds[64], starts_hm[64];
        uint32_t nb = 0;
        for (uint32_t y = 0; y < bh; ++y) {
            uint32_t x = 0;
            while (x < bw) {
                uint32_t idx = y * bw + x;
                if (occ[idx]) { x++; continue; }
                uint32_t ds = (it % 3 == 0) ? 0u
                            : ((it % 3 == 1) ? ((x + y) % 2 ? 4u : 0u) : 4u);
                if (it % 4 == 3 && ds == 0u && x + 1 < bw) ds = 4u;
                if ((it % 7 == 0) && ds == 0u && x + 1 < bw && y + 1 < bh) ds = 4u;
                uint32_t dw = 1, dh = 1;
                if (ds == 4u) { dw = 2; dh = 2; }
                if (ds == 4u) {
                    if (x + dw > bw || y + dh > bh || up[0] || up[1]) ds = 0u;
                    else {
                        int clash = 0;
                        for (uint32_t dy = 0; dy < dh; ++dy)
                            for (uint32_t dx = 0; dx < dw; ++dx)
                                if (occ[(y + dy) * bw + (x + dx)]) clash = 1;
                        if (clash) ds = 0u;
                    }
                    if (ds == 0u) { dw = 1; dh = 1; }
                }
                for (uint32_t dy = 0; dy < dh; ++dy)
                    for (uint32_t dx = 0; dx < dw; ++dx)
                        occ[(y + dy) * bw + (x + dx)] = 1;
                starts_ds[nb] = ds;
                starts_hm[nb] = (uint32_t)((it + (int)nb) % 4);
                nb++;
                x += dw;
            }
        }
        if (nb > 64) continue;
        for (uint32_t i = 0; i < cfl_w * cfl_h; ++i) {
            c0buf[i] = (int32_t)MOK[(it + (int)i) % 4];
            c1buf[i] = (int32_t)MOK[(it + (int)i + 1) % 4];
        }
        for (uint32_t i = 0; i < bw * bh; ++i)
            c3buf[i] = (int32_t)((it + (int)i) % 4); /* index into MOK values */
        /* convert indices to actual values via helper map */
        static const int32_t mvals[4] = {0, 1, 4, 6};
        for (uint32_t i = 0; i < cfl_w * cfl_h; ++i) {
            c0buf[i] = mvals[(it + (int)i) % 4];
            c1buf[i] = mvals[(it + (int)i + 1) % 4];
        }
        for (uint32_t i = 0; i < bw * bh; ++i)
            c3buf[i] = mvals[(it + (int)i) % 4];
        for (uint32_t i = 0; i < nb; ++i) {
            c2buf[i] = (int32_t)mvals[starts_ds[i] == 4u ? 2 : (int)(starts_ds[i] % 2)];
            c2buf[nb + i] = (int32_t)mvals[starts_hm[i]];
        }
        bw_t w;
        build_hf_meta_stream(&w, lf_width, lf_height, up, MOK,
                             c0buf, c1buf, c2buf, c3buf, bw, bh, nb, cfl_w,
                             cfl_h);
        uint32_t num_lf_groups = 1u + (uint32_t)(it % 3);
        uint32_t lf_group_idx = (uint32_t)(it % (int)num_lf_groups);
        emit_hf_meta(&w, num_lf_groups, lf_group_idx, lf_width, lf_height, up, NULL, 1);
        if (it < 3) {
            nj_epf epf;
            memset(&epf, 0, sizeof epf);
            epf.enabled = 1;
            epf.quant_mul = (it == 0) ? 0.25f : ((it == 1) ? 1.5f : -0.75f);
            for (int k = 0; k < 8; ++k) epf.sharp_lut[k] = 0.5f + 0.25f * (float)k;
            emit_hf_meta(&w, num_lf_groups, lf_group_idx, lf_width, lf_height, up,
                         &epf, 64u + (uint32_t)it);
        }
    }
    /* rejects */
    /* nb_blocks > bw*bh */
    for (int it = 0; it < 4; ++it) {
        uint32_t bwx = 1, bhx = 1;
        uint32_t up[3] = {0, 0, 0};
        uint32_t lf_width = 8, lf_height = 8;
        bw_t w;
        bw_init(&w);
        bw_put(&w, 0, 1); bw_put(&w, 1, 1); bw_put(&w, 0, 2);
        /* nb_blocks bits = bitlen(0)=0, so nb_blocks always 1; use bw=2,bh=1 */
        bwx = 2; bhx = 1; lf_width = 16; lf_height = 8;
        uint32_t cfl_w = 1, cfl_h = 1;
        int32_t c0v = 0, c1v = 0, c2v[4] = {0, 0, 0, 0}, c3v[2] = {0, 0};
        static const uint32_t S[4] = {0, 2, 8, 12};
        bw_init(&w);
        bw_put(&w, 0, 1); bw_put(&w, 1, 1); bw_put(&w, 0, 2);
        /* nb_blocks field is 1 bit for bw*bh=2; encode 2 -> nb_blocks=3 >2 */
        bw_put(&w, 1, 1);
        /* no further bits needed: reject before decode */
        (void)bwx; (void)bhx; (void)cfl_w; (void)cfl_h; (void)c0v;
        (void)c1v; (void)c2v; (void)c3v; (void)S;
        emit_hf_meta(&w, 1, 0, lf_width, lf_height, up, NULL, 1);
    }
    /* multi-block transform with chroma upsampling -> reject */
    for (int it = 0; it < 4; ++it) {
        uint32_t up[3] = {1, 0, 0};
        uint32_t lf_width = 16, lf_height = 16;
        uint32_t cfl_w = 1, cfl_h = 1, bw = 2, bh = 2, nb = 1;
        int32_t c0v[4] = {0, 0, 0, 0}, c1v[4] = {0, 0, 0, 0};
        int32_t c2v[4] = {4, 0, 0, 0}, c3v[4] = {0, 0, 0, 0};
        static const uint32_t S[4] = {0, 2, 8, 12};
        bw_t w;
        build_hf_meta_stream(&w, lf_width, lf_height, up, S, c0v, c1v, c2v,
                             c3v, bw, bh, nb, cfl_w, cfl_h);
        emit_hf_meta(&w, 1, 0, lf_width, lf_height, up, NULL, 1);
    }
    /* invalid sharpness */
    for (int it = 0; it < 4; ++it) {
        uint32_t up[3] = {0, 0, 0};
        uint32_t lf_width = 8, lf_height = 8;
        uint32_t cfl_w = 1, cfl_h = 1, bw = 1, bh = 1, nb = 1;
        int32_t c0v[1] = {0}, c1v[1] = {0}, c2v[2] = {0, 0};
        int32_t c3v[1] = {8}; /* decoded via MBADSH token 16 -> value 8 */
        bw_t w;
        build_hf_meta_stream(&w, lf_width, lf_height, up, MBADSH, c0v, c1v,
                             c2v, c3v, bw, bh, nb, cfl_w, cfl_h);
        emit_hf_meta(&w, 1, 0, lf_width, lf_height, up, NULL, 1);
    }
    /* invalid dct_select >= 27 */
    for (int it = 0; it < 4; ++it) {
        uint32_t up[3] = {0, 0, 0};
        uint32_t lf_width = 8, lf_height = 8;
        uint32_t cfl_w = 1, cfl_h = 1, bw = 1, bh = 1, nb = 1;
        int32_t c0v[1] = {0}, c1v[1] = {0}, c2v[2] = {30, 0};
        int32_t c3v[1] = {0};
        bw_t w;
        build_hf_meta_stream(&w, lf_width, lf_height, up, MBADDS, c0v, c1v,
                             c2v, c3v, bw, bh, nb, cfl_w, cfl_h);
        emit_hf_meta(&w, 1, 0, lf_width, lf_height, up, NULL, 1);
    }
    /* negative dct_select */
    for (int it = 0; it < 4; ++it) {
        uint32_t up[3] = {0, 0, 0};
        uint32_t lf_width = 8, lf_height = 8;
        uint32_t cfl_w = 1, cfl_h = 1, bw = 1, bh = 1, nb = 1;
        int32_t c0v[1] = {0}, c1v[1] = {0}, c2v[2] = {-1, 0};
        int32_t c3v[1] = {0};
        bw_t w;
        build_hf_meta_stream(&w, lf_width, lf_height, up, MBADNEG, c0v, c1v,
                             c2v, c3v, bw, bh, nb, cfl_w, cfl_h);
        emit_hf_meta(&w, 1, 0, lf_width, lf_height, up, NULL, 1);
    }
    /* truncated stream */
    for (int it = 0; it < 4; ++it) {
        uint32_t up[3] = {0, 0, 0};
        uint32_t lf_width = 8, lf_height = 8;
        uint32_t cfl_w = 1, cfl_h = 1, bw = 1, bh = 1, nb = 1;
        int32_t c0v[1] = {0}, c1v[1] = {0}, c2v[2] = {0, 0}, c3v[1] = {0};
        static const uint32_t S[4] = {0, 2, 8, 12};
        bw_t w;
        build_hf_meta_stream(&w, lf_width, lf_height, up, S, c0v, c1v, c2v,
                             c3v, bw, bh, nb, cfl_w, cfl_h);
        w.nbits = (size_t)(it + 1); /* truncate to a few bits */
        emit_hf_meta(&w, 1, 0, lf_width, lf_height, up, NULL, 1);
    }
}


/* ---- dequantization-matrix header vectors (modes 1..6) ---- */
static void write_f16_safe(bw_t *w) {
    static const uint16_t pat[16] = {
        0x0000, 0x8000, 0x0001, 0x03ff, 0x8001, 0x7bff,
        0x3c00, 0xbc00, 0x0400, 0x7800, 0x0200, 0x0401,
        0x3555, 0xb555, 0x6a00, 0x1234
    };
    bw_put(w, pat[rnd32() % 16u], 16);
}
static void write_fixed_bits(bw_t *w, uint32_t n) {
    for (int c = 0; c < 3; ++c)
        for (uint32_t i = 0; i < n; ++i) write_f16_safe(w);
}
static void write_dct_params_bits(bw_t *w, uint32_t n) {
    bw_put(w, n - 1u, 4);
    for (int c = 0; c < 3; ++c)
        for (uint32_t i = 0; i < n; ++i) write_f16_safe(w);
}

static void emit_dq(const bw_t *w) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    size_t len = bw_bytes(w);
    if (len == 0) len = 1;
    nj_br br = NJ_BR_INIT(w->d, len);
    nj_dequant_matrices dm;
    memset(&dm, 0, sizeof dm);
    int rc = nj_dequant_matrices_read(&ctx, &br, &dm, 1, NULL);
    printf("D ");
    print_hex(w->d, len);
    printf(" %d", rc == 0 ? 0 : 1);
    if (rc != 0) {
        printf(" - -\n");
        return;
    }
    static uint8_t meta[65536];
    size_t mp = 0;
    nj_dq_encoding *es = nj_dq_encs(&dm.enc);
    for (uint32_t slot = 0; slot < 17; ++slot) {
        const nj_dq_encoding *e = &es[slot];
        put_u32(meta, &mp, (uint32_t)e->mode);
        for (int c = 0; c < 3; ++c) {
            put_u32(meta, &mp, e->dct[c].n);
            for (uint32_t i = 0; i < e->dct[c].n; ++i)
                put_u32(meta, &mp, f32_bits(e->dct[c].v[i]));
        }
        for (int c = 0; c < 3; ++c) {
            put_u32(meta, &mp, e->dct4x4[c].n);
            for (uint32_t i = 0; i < e->dct4x4[c].n; ++i)
                put_u32(meta, &mp, f32_bits(e->dct4x4[c].v[i]));
        }
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < 9; ++i)
                put_u32(meta, &mp, f32_bits(e->fixed[c][i]));
        put_u32(meta, &mp, f32_bits(e->denominator));
        for (int c = 0; c < 3; ++c) {
            put_u32(meta, &mp, (uint32_t)e->raw[c].size);
            const int32_t *rw = nj_i32s(&e->raw[c]);
            for (size_t i = 0; i < e->raw[c].size; ++i) put_i32(meta, &mp, rw[i]);
        }
    }
    printf(" %zu ", nj_br_bits_read(&br));
    print_hex(meta, mp);
    putchar('\n');
    nj_dequant_matrices_free(&ctx, &dm);
}

static int midx_allowed(int midx) {
    return midx == 0 || midx == 1 || midx == 2 || midx == 3 ||
           midx == 9 || midx == 10;
}

static void build_dq_valid(bw_t *w, int it) {
    bw_init(w);
    bw_put(w, 0, 1); /* all_default = 0 */
    for (uint32_t slot = 0; slot < 17; ++slot) {
        int tr = dq_slot_tr[slot];
        int midx = nj_tr_matrix_index(tr);
        uint32_t mode;
        if (midx_allowed(midx)) mode = (uint32_t)(1 + ((it + (int)slot) % 5));
        else mode = 6;
        bw_put(w, mode, 3);
        switch (mode) {
            case 1: write_fixed_bits(w, 3); break;
            case 2: write_fixed_bits(w, 6); break;
            case 3:
                write_fixed_bits(w, 2);
                write_dct_params_bits(w, 1u + (uint32_t)((it + (int)slot) % 5));
                break;
            case 4:
                write_fixed_bits(w, 1);
                write_dct_params_bits(w, 1u + (uint32_t)((it + (int)slot) % 4));
                break;
            case 5:
                write_fixed_bits(w, 9);
                write_dct_params_bits(w, 1u + (uint32_t)((it + (int)slot) % 3));
                write_dct_params_bits(w, 1u + (uint32_t)((it + (int)slot) % 4));
                break;
            case 6:
                write_dct_params_bits(w, 1u + (uint32_t)((it + (int)slot) % 6));
                break;
        }
    }
}


/* ---- minimal modular plain stream for mode-7 raw matrices ---- */
static void write_prefix_dec_header_min(bw_t *w) {
    bw_put(w, 0, 1);
    bw_put(w, 1, 1);
    /* write_int_config(log_alpha=15, split=5) */
    bw_put(w, 5, 4);
    bw_put(w, 0, 3);
    bw_put(w, 0, 3);
    /* write_count(4) : 1, n=1, v=1 */
    bw_put(w, 1, 1);
    bw_put(w, 1, 4);
    bw_put(w, 1, 1);
    bw_put(w, 1, 2);
    bw_put(w, 3, 2);
    for (int i = 0; i < 4; ++i) bw_put(w, (uint32_t)i, 2);
    bw_put(w, 0, 1);
}
static void write_tree_header_min(bw_t *w) {
    bw_put(w, 0, 1);
    bw_put(w, 1, 1); bw_put(w, 0, 2);
    bw_put(w, 1, 1);
    bw_put(w, 5, 4); bw_put(w, 0, 3); bw_put(w, 0, 3);
    /* count(alpha=6): 1, n=2, v=1 */
    bw_put(w, 1, 1); bw_put(w, 2, 4); bw_put(w, 1, 2);
    bw_put(w, 1, 2);
    bw_put(w, 3, 2);
    for (int i = 0; i < 4; ++i) bw_put(w, (uint32_t)i, 3);
    bw_put(w, 0, 1);
}
static void write_leaf_tokens_min(bw_t *w) {
    /* symbols {0,1,2,5}: S0 leaf, pred=2, off=0, mlog=0, mbits=0 */
    static const uint32_t codes[5] = {0, 1, 0, 0, 0};
    for (int i = 0; i < 5; ++i) bw_put(w, codes[i], 2);
}
static void write_plain_min(bw_t *w, uint32_t nsamples) {
    bw_put(w, 0, 1); /* use_global_tree = 0 */
    bw_put(w, 1, 1); /* default weighted predictor */
    bw_put(w, 0, 2); /* ntransforms = 0 */
    write_tree_header_min(w);
    write_leaf_tokens_min(w);
    write_prefix_dec_header_min(w);
    for (uint32_t i = 0; i < nsamples; ++i) bw_put(w, 2, 2); /* symbol 2 */
}

static void emit_dq_mode7(void) {
    bw_t w;
    bw_init(&w);
    bw_put(&w, 0, 1); /* all_default = 0 */
    for (uint32_t slot = 0; slot < 17; ++slot) {
        if (slot == 0) {
            bw_put(&w, 7, 3); /* mode 7 */
            bw_put(&w, 0xbc00, 16); /* denominator = -1.0f: raw values are negative */
            write_plain_min(&w, 3 * 8 * 8);
        } else {
            bw_put(&w, 6, 3);
            bw_put(&w, 0, 4); /* dct n = 1 */
            for (int c = 0; c < 3; ++c) bw_put(&w, 0x3c00, 16);
        }
    }
    emit_dq(&w);
}


/* ---- dequant materialization + transpose bits ---- */
static void emit_mat(const char *tag, uint32_t slot, uint32_t mode,
                     uint32_t p1, uint32_t p2, const uint16_t *fv, int nf) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    bw_t w;
    bw_init(&w);
    bw_put(&w, 0, 1); /* all_default = 0 */
    for (uint32_t sl = 0; sl < 17; ++sl) {
        if (sl == slot) {
            bw_put(&w, mode, 3);
            if (mode == 1 || mode == 2) {
                for (int c = 0; c < 3; ++c)
                    for (int i = 0; i < nf; ++i) bw_put(&w, fv[i], 16);
            } else if (mode == 7) {
                /* nothing */
            } else if (mode == 5) {
                for (int c = 0; c < 3; ++c)
                    for (uint32_t i = 0; i < 9; ++i) bw_put(&w, fv[i], 16);
                bw_put(&w, p1 - 1u, 4);
                for (int c = 0; c < 3; ++c)
                    for (uint32_t i = 0; i < p1; ++i) bw_put(&w, fv[9 + i], 16);
                bw_put(&w, p2 - 1u, 4);
                for (int c = 0; c < 3; ++c)
                    for (uint32_t i = 0; i < p2; ++i) bw_put(&w, fv[9 + p1 + i], 16);
            } else if (mode == 3 || mode == 4 || mode == 6) {
                uint32_t nfix = mode == 3 ? 2u : (mode == 4 ? 1u : 0u);
                for (int c = 0; c < 3; ++c)
                    for (uint32_t i = 0; i < nfix; ++i) bw_put(&w, fv[i], 16);
                bw_put(&w, p1 - 1u, 4);
                for (int c = 0; c < 3; ++c)
                    for (uint32_t i = 0; i < p1; ++i) bw_put(&w, fv[nfix + i], 16);
            }
        } else {
            bw_put(&w, 6, 3);
            bw_put(&w, 0, 4);
            for (int c = 0; c < 3; ++c) bw_put(&w, 0x3c00, 16);
        }
    }
    size_t len = bw_bytes(&w);
    if (len == 0) len = 1;
    nj_br br = NJ_BR_INIT(w.d, len);
    nj_dequant_matrices dm;
    memset(&dm, 0, sizeof dm);
    int rc = nj_dequant_matrices_read(&ctx, &br, &dm, 1, NULL);
    int tr = dq_slot_tr[slot];
    if (rc != 0 || nj_dequant_matrices_ensure(&ctx, &dm, tr) != 0) {
        printf("X %s %u %u - - -\n", tag, p1, p2);
        return;
    }
    const nj_buf_f32 *mat = &dm.matrix[slot][0];
    const nj_buf_f32 *trb = &dm.matrix_tr[slot][0];
    const float *mp = nj_f32s(mat), *tp = nj_f32s(trb);
    printf("X %s %u %u %d ", tag, p1, p2, nf);
    for (int i = 0; i < nf; ++i) printf("%u ", (unsigned)fv[i]);
    printf("%zu ", mat->size);
    for (size_t i = 0; i < mat->size; ++i) printf("%u ", f32_bits(mp[i]));
    for (size_t i = 0; i < trb->size; ++i) printf("%u ", f32_bits(tp[i]));
    putchar('\n');
    nj_dequant_matrices_free(&ctx, &dm);
}

static void emit_mat_vectors(void) {
    static const uint16_t m1[3] = {0x2400, 0x2800, 0x3000};
    static const uint16_t m2[6] = {0x2400, 0x2800, 0x2c00, 0x3000, 0x3400, 0x3800};
    emit_mat("1", 0, 1, 0, 0, m1, 3);
    emit_mat("2", 2, 2, 0, 0, m2, 6);
    emit_mat("0", 0, 0, 0, 0, NULL, 0);
    static const uint16_t m3[6] = {0x3c00, 0x4000, 0x3c00, 0x3800, 0xb800, 0x3400};
    emit_mat("3", 2, 3, 4, 0, m3, 6);
    static const uint16_t m4[5] = {0x3800, 0x3c00, 0x3800, 0xb800, 0x3400};
    emit_mat("4", 9, 4, 4, 0, m4, 5);
    static const uint16_t m5[17] = {
        0x2c00, 0x3c00, 0x4000, 0x3800, 0x3c00, 0x3400, 0x3000, 0x3800, 0x2c00,
        0x3c00, 0x3800, 0xb800, 0x3400,
        0x3800, 0x3400, 0xb400, 0x3000
    };
    emit_mat("5", 10, 5, 4, 4, m5, 17);
}

static void emit_mat_mode7(uint32_t denbits) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    bw_t w;
    bw_init(&w);
    bw_put(&w, 0, 1);
    for (uint32_t slot = 0; slot < 17; ++slot) {
        if (slot == 0) {
            bw_put(&w, 7, 3);
            bw_put(&w, denbits, 16);
            write_plain_min(&w, 3 * 8 * 8);
        } else {
            bw_put(&w, 6, 3);
            bw_put(&w, 0, 4);
            for (int c = 0; c < 3; ++c) bw_put(&w, 0x3c00, 16);
        }
    }
    size_t len = bw_bytes(&w);
    if (len == 0) len = 1;
    nj_br br = NJ_BR_INIT(w.d, len);
    nj_dequant_matrices dm;
    memset(&dm, 0, sizeof dm);
    if (nj_dequant_matrices_read(&ctx, &br, &dm, 1, NULL) != 0 ||
        nj_dequant_matrices_ensure(&ctx, &dm, 0) != 0) {
        printf("Y -\n");
        return;
    }
    const nj_dq_encoding *enc0 = &nj_dq_encs(&dm.enc)[0];
    const nj_buf_f32 *mat = &dm.matrix[0][0];
    const nj_buf_f32 *trb = &dm.matrix_tr[0][0];
    const float *mp = nj_f32s(mat);
    const float *tp = nj_f32s(trb);
    const int32_t *rw = nj_i32s(&enc0->raw[0]);
    printf("Y %u %zu", f32_bits(enc0->denominator), enc0->raw[0].size);
    for (size_t i = 0; i < enc0->raw[0].size; ++i) printf(" %d", rw[i]);
    printf(" %zu ", mat->size);
    for (size_t i = 0; i < mat->size; ++i) printf("%u ", f32_bits(mp[i]));
    for (size_t i = 0; i < trb->size; ++i) printf("%u ", f32_bits(tp[i]));
    putchar('\n');
    nj_dequant_matrices_free(&ctx, &dm);
}

static void emit_hf_preset_bits(void) {
    for (uint32_t p = 1; p <= 9; ++p) {
        uint32_t x = p > 1 ? p - 1 : 0;
        printf("B %u %u\n", p, (unsigned)nj_bitlen(x));
    }
}

static void emit_coeff_ctx(void) {
    printf("K");
    for (int i = 0; i < 63; ++i) printf(" %u", coeff_freq_context[i]);
    for (int i = 0; i < 63; ++i) printf(" %u", coeff_num_nonzero_context[i]);
    putchar('\n');
    for (int it = 0; it < 80; ++it) {
        uint32_t nzi = rnd32() % 63u, fi = rnd32() % 63u, prev = rnd32() % 2u;
        uint32_t ctx = (coeff_num_nonzero_context[nzi] + coeff_freq_context[fi]) * 2u + prev;
        printf("N %u %u %u %u\n", nzi, fi, prev, ctx);
    }
}

static void emit_unpack_signed(void) {
    uint32_t vals[80];
    int n = 0;
    for (uint32_t i = 0; i < 40; ++i) vals[n++] = i;
    for (int i = 0; i < 35; ++i) vals[n++] = rnd32();
    vals[n++] = 0xffffffffu;
    vals[n++] = 0x80000000u;
    vals[n++] = 0x7fffffffu;
    vals[n++] = 0xfffffffeu;
    vals[n++] = 0x80000001u;
    for (int i = 0; i < n; ++i) {
        uint32_t u = vals[i];
        int32_t a = nj_unpack_signed(u);
        int32_t b = (int32_t)((u >> 1) ^ (((~u) & 1u) - 1u));
        printf("U %u %d %d\n", u, a, b);
    }
}

static void emit_coeff_add(void) {
    static const int32_t edges[] = {2147483647, -2147483648, -1, 0, 1,
                                    1073741824, -1073741824};
    size_t ne = sizeof edges / sizeof edges[0];
    for (size_t i = 0; i < ne; ++i)
        for (size_t j = 0; j < ne; ++j) {
            int32_t r = edges[i];
            int32_t v = edges[j];
            NJ_COEFF_ADD(r, v);
            printf("A %d %d %d\n", edges[i], v, r);
        }
    for (int it = 0; it < 40; ++it) {
        int32_t a = (int32_t)rnd32();
        int32_t v = (int32_t)rnd32();
        int32_t r = a;
        NJ_COEFF_ADD(r, v);
        printf("A %d %d %d\n", a, v, r);
    }
}

/* ---- HF coefficient write vectors ---- */
static void write_dist_prefix_header(bw_t *w, uint32_t num_dist, uint32_t nsym) {
    bw_put(w, 0, 1); /* lz77 off */
    bw_put(w, 1, 1); /* direct cluster map */
    bw_put(w, 0, 2); /* nbits = 0: every context in cluster 0 */
    bw_put(w, 1, 1); /* use_prefix */
    bw_put(w, 15, 4); /* int config split exponent 15 */
    bw_put(w, 1, 1); /* count > 1 */
    int n = bitlen32(nsym - 1) - 1;
    bw_put(w, (uint32_t)n, 4);
    bw_put(w, nsym - 1u - (1u << n), (uint32_t)n);
    bw_put(w, 1, 2); /* simple prefix code */
    bw_put(w, nsym - 1u, 2);
    int abits = bitlen32(nsym - 1);
    for (uint32_t i = 0; i < nsym; ++i) bw_put(w, i, abits);
    if (nsym == 4) bw_put(w, 0, 1);
}

static uint32_t rev2u(uint32_t v) { return ((v & 1u) << 1) | ((v >> 1) & 1u); }

static void emit_hf_coeff(uint32_t dctSel, uint32_t shift, uint32_t discard) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    bw_t w;
    bw_init(&w);
    /* HF pass header: used_orders = 0, then the distribution. */
    bw_put(&w, 3, 2);
    bw_put(&w, 0, 13);
    write_dist_prefix_header(&w, 495, 4);
    /* Coefficient payload: preset index (0 bits, presets = 1), then symbols. */
    for (int i = 0; i < 200; ++i) bw_put(&w, rev2u(2), 2);
    size_t len = bw_bytes(&w);
    nj_br br = NJ_BR_INIT(w.d, len);
    nj_hf_block_ctx bc;
    memset(&bc, 0, sizeof bc);
    bc.num_block_clusters = 1;
    static uint8_t bcmap[39];
    memset(bcmap, 0, sizeof bcmap);
    bc.map.data = bcmap;
    bc.map.size = sizeof bcmap;
    nj_hf_pass hp;
    nj_natural_orders no;
    memset(&hp, 0, sizeof hp);
    memset(&no, 0, sizeof no);
    if (nj_hf_pass_read(&ctx, &br, &hp, &bc, 1, &no) != 0) {
        printf("Z -\n");
        return;
    }
    enum { OUTLEN = 4096, OUTSTRIDE = 64 };
    static int32_t obits[3][OUTLEN];
    memset(obits, 0, sizeof obits);
    nj_fplanes out;
    memset(&out, 0, sizeof out);
    for (int c = 0; c < 3; ++c) {
        out.p[c] = (float *)obits[c];
        out.len = OUTLEN;
        out.bias = 0;
    }
    nj_block_info bi;
    memset(&bi, 0, sizeof bi);
    bi.dct_select = (uint8_t)dctSel;
    bi.hf_mul = 1;
    nj_hf_coeff_params prm;
    memset(&prm, 0, sizeof prm);
    prm.num_hf_presets = 1;
    prm.bi_w = 1; prm.bi_h = 1;
    prm.bi_origin = 0; prm.bi_stride = 1;
    prm.out_origin = 0; prm.out_stride = OUTSTRIDE;
    prm.coeff_shift = shift;
    prm.discard_mask = (uint8_t)discard;
    int rc = nj_write_hf_coeff(&ctx, &br, &prm, &bc, &hp, &no, &bi, 1, NULL, &out);
    printf("Z ");
    print_hex(w.d, len);
    printf(" %d %zu %u %u %u %u", rc == 0 ? 0 : 1, nj_br_bits_read(&br),
           (unsigned)bi.hf_nonzero_mask, dctSel, shift, discard);
    if (rc == 0) {
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < OUTLEN; ++i) printf(" %d", obits[c][i]);
    } else {
        printf(" -");
    }
    putchar('\n');
    nj_hf_pass_free(&ctx, &hp);
    nj_natural_orders_free(&ctx, &no);
}

static void emit_dct2(void) {
    for (int it = 0; it < 12; ++it) {
        float b[64];
        int32_t in[64];
        for (int i = 0; i < 64; ++i) {
            in[i] = (int32_t)(rnd32() % 201u) - 100;
            b[i] = (float)in[i];
        }
        transform_dct2(b, 8);
        printf("G");
        for (int i = 0; i < 64; ++i) printf(" %d", in[i]);
        for (int i = 0; i < 64; ++i) {
            uint32_t u;
            memcpy(&u, &b[i], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
}

static void emit_hornuss(void) {
    for (int it = 0; it < 12; ++it) {
        float b[64];
        int32_t in[64];
        for (int i = 0; i < 64; ++i) {
            in[i] = 16 * ((int32_t)(rnd32() % 11u) - 5);
            b[i] = (float)in[i];
        }
        transform_hornuss(b, 8);
        printf("J");
        for (int i = 0; i < 64; ++i) printf(" %d", in[i]);
        for (int i = 0; i < 64; ++i) {
            uint32_t u;
            memcpy(&u, &b[i], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
}

static void emit_dct4(void) {
    for (int it = 0; it < 20; ++it) {
        float in[4], out[4];
        for (int i = 0; i < 4; ++i) {
            uint32_t u = rnd32();
            u = (u & 0x807fffffu) | (0x3f000000u + (rnd32() % 0x04000000u));
            memcpy(&in[i], &u, 4);
        }
        dct4(in, out, 1);
        printf("E");
        for (int i = 0; i < 4; ++i) { uint32_t u; memcpy(&u, &in[i], 4); printf(" %u", u); }
        for (int i = 0; i < 4; ++i) { uint32_t u; memcpy(&u, &out[i], 4); printf(" %u", u); }
        putchar('\n');
    }
}

static void emit_dct2d4(void) {
    for (int it = 0; it < 16; ++it) {
        float sc[16];
        uint32_t inbits[16];
        for (int i = 0; i < 16; ++i) {
            uint32_t u = rnd32();
            u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x04000000u));
            memcpy(&sc[i], &u, 4);
            inbits[i] = u;
        }
        nj_dct_2d(sc, 4, 4, 4, 1);
        printf("S");
        for (int i = 0; i < 16; ++i) printf(" %u", inbits[i]);
        for (int i = 0; i < 16; ++i) {
            uint32_t u;
            memcpy(&u, &sc[i], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
}

static void emit_dct2d8x4(void) {
    for (int it = 0; it < 12; ++it) {
        float sc[32];
        uint32_t inbits[32];
        for (int i = 0; i < 32; ++i) {
            uint32_t u = rnd32();
            u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x04000000u));
            memcpy(&sc[i], &u, 4);
            inbits[i] = u;
        }
        nj_dct_2d(sc, 8, 8, 4, 1);
        printf("L");
        for (int i = 0; i < 32; ++i) printf(" %u", inbits[i]);
        for (int i = 0; i < 32; ++i) {
            uint32_t u;
            memcpy(&u, &sc[i], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
}

static void emit_dct4x8(void) {
    for (int it = 0; it < 16; ++it) {
        int transposed = it & 1;
        float b[64];
        uint32_t inbits[64];
        for (int i = 0; i < 64; ++i) {
            uint32_t u = rnd32();
            u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x04000000u));
            memcpy(&b[i], &u, 4);
            inbits[i] = u;
        }
        transform_dct4x8(b, 8, transposed);
        printf("R %d", transposed);
        for (int i = 0; i < 64; ++i) printf(" %u", inbits[i]);
        for (int i = 0; i < 64; ++i) {
            uint32_t u;
            memcpy(&u, &b[i], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
}

static void emit_afv(void) {
    for (int it = 0; it < 16; ++it) {
        int n = it & 3;
        float b[64];
        uint32_t inbits[64];
        for (int i = 0; i < 64; ++i) {
            uint32_t u = rnd32();
            u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x04000000u));
            memcpy(&b[i], &u, 4);
            inbits[i] = u;
        }
        transform_afv(b, 8, n);
        printf("V %d", n);
        for (int i = 0; i < 64; ++i) printf(" %u", inbits[i]);
        for (int i = 0; i < 64; ++i) {
            uint32_t u;
            memcpy(&u, &b[i], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
}

static void emit_dct8(void) {
    for (int it = 0; it < 10; ++it) {
        float sc[64];
        uint32_t inbits[64];
        for (int i = 0; i < 64; ++i) {
            uint32_t u = rnd32();
            u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x04000000u));
            memcpy(&sc[i], &u, 4);
            inbits[i] = u;
        }
        nj_dct_2d(sc, 8, 8, 8, 1);
        printf("F");
        for (int i = 0; i < 64; ++i) printf(" %u", inbits[i]);
        for (int i = 0; i < 64; ++i) {
            uint32_t u;
            memcpy(&u, &sc[i], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
    for (int it = 0; it < 10; ++it) {
        float sc[64];
        uint32_t inbits[64];
        for (int i = 0; i < 64; ++i) {
            uint32_t u = rnd32();
            u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x04000000u));
            memcpy(&sc[i], &u, 4);
            inbits[i] = u;
        }
        nj_idct_2d_lf_only(sc, 8, 8, 8);
        printf("I");
        for (int i = 0; i < 64; ++i) printf(" %u", inbits[i]);
        for (int i = 0; i < 64; ++i) {
            uint32_t u;
            memcpy(&u, &sc[i], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
}

static void emit_dct16(void) {
    for (int lf = 0; lf < 2; ++lf) {
        for (int it = 0; it < 6; ++it) {
            float sc[256];
            uint32_t inbits[256];
            for (int i = 0; i < 256; ++i) {
                uint32_t u = rnd32();
                u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x04000000u));
                memcpy(&sc[i], &u, 4);
                inbits[i] = u;
            }
            if (lf) nj_idct_2d_lf_only(sc, 16, 16, 16);
            else nj_dct_2d(sc, 16, 16, 16, 1);
            printf(lf ? "I16" : "F16");
            for (int i = 0; i < 256; ++i) printf(" %u", inbits[i]);
            for (int i = 0; i < 256; ++i) {
                uint32_t u;
                memcpy(&u, &sc[i], 4);
                printf(" %u", u);
            }
            putchar('\n');
        }
    }
}

static void emit_dct32(void) {
    for (int lf = 0; lf < 2; ++lf) {
        for (int it = 0; it < 4; ++it) {
            float sc[1024];
            uint32_t inbits[1024];
            for (int i = 0; i < 1024; ++i) {
                uint32_t u = rnd32();
                u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x04000000u));
                memcpy(&sc[i], &u, 4);
                inbits[i] = u;
            }
            if (lf) nj_idct_2d_lf_only(sc, 32, 32, 32);
            else nj_dct_2d(sc, 32, 32, 32, 1);
            printf(lf ? "I32" : "F32");
            for (int i = 0; i < 1024; ++i) printf(" %u", inbits[i]);
            for (int i = 0; i < 1024; ++i) {
                uint32_t u;
                memcpy(&u, &sc[i], 4);
                printf(" %u", u);
            }
            putchar('\n');
        }
    }
}

static void emit_epf_pass(void) {
    enum { W = 8, H = 8, ST = 8 };
    for (int it = 0; it < 10; ++it) {
        static float inbuf[3][W * H], outbuf[3][W * H];
        static uint32_t inbits[3][W * H];
        float sigma[1];
        nj_fplanes in, out;
        nj_epf epf;
        memset(&in, 0, sizeof in);
        memset(&out, 0, sizeof out);
        memset(&epf, 0, sizeof epf);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < W * H; ++i) {
                uint32_t u = rnd32();
                u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x03000000u));
                memcpy(&inbuf[c][i], &u, 4);
                inbits[c][i] = u;
                outbuf[c][i] = 0.0f;
            }
        uint32_t su = 0x3f000000u + (rnd32() % 0x00800000u);
        if (it % 4 == 0) su = 0;
        memcpy(&sigma[0], &su, 4);
        for (int c = 0; c < 3; ++c) {
            in.p[c] = inbuf[c]; out.p[c] = outbuf[c];
        }
        in.len = W * H; out.len = W * H;
        epf.enabled = 1;
        epf.iters = 2;
        epf.channel_scale[0] = 40.0f;
        epf.channel_scale[1] = 5.0f;
        epf.channel_scale[2] = 3.5f;
        epf.pass0_sigma_scale = 0.9f;
        epf.pass2_sigma_scale = 6.5f;
        epf.border_sad_mul = 2.0f / 3.0f;
        int step = it % 3;
        uint8_t cmap[1] = {0};
        epf_pass_impl(&in, &out, W, H, ST, sigma, 1, &epf, step, cmap, 0, 0, H, 0);
        printf("E2 %d %u", step, su);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < W * H; ++i) printf(" %u", inbits[c][i]);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < W * H; ++i) {
                uint32_t u;
                memcpy(&u, &outbuf[c][i], 4);
                printf(" %u", u);
            }
        putchar('\n');
    }
}

static void emit_apply_epf(void) {
    enum { W = 8, H = 8, ST = 8 };
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    for (int it = 0; it < 12; ++it) {
        static float pbuf[3][W * H];
        static uint32_t inbits[3][W * H];
        float sigma[1];
        nj_fplanes plane;
        nj_epf epf;
        memset(&plane, 0, sizeof plane);
        memset(&epf, 0, sizeof epf);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < W * H; ++i) {
                uint32_t u = rnd32();
                u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x03000000u));
                memcpy(&pbuf[c][i], &u, 4);
                inbits[c][i] = u;
            }
        uint32_t su = 0x3f000000u + (rnd32() % 0x00800000u);
        if (it % 3 == 0) su = 0;
        memcpy(&sigma[0], &su, 4);
        for (int c = 0; c < 3; ++c) plane.p[c] = pbuf[c];
        plane.len = W * H;
        epf.enabled = 1;
        epf.iters = 1 + it % 3;
        epf.channel_scale[0] = 40.0f;
        epf.channel_scale[1] = 5.0f;
        epf.channel_scale[2] = 3.5f;
        epf.pass0_sigma_scale = 0.9f;
        epf.pass2_sigma_scale = 6.5f;
        epf.border_sad_mul = 2.0f / 3.0f;
        int gray = it >= 8 ? 1 : 0;
        int rc = nj_apply_epf(&ctx, &plane, gray, W, H, ST, sigma, 1, &epf);
        printf("E3 %d %d %u %d", epf.iters, rc == 0 ? 0 : 1, su, gray);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < W * H; ++i) printf(" %u", inbits[c][i]);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < W * H; ++i) {
                uint32_t u;
                memcpy(&u, &pbuf[c][i], 4);
                printf(" %u", u);
            }
        putchar('\n');
    }
}

static void emit_dequant_varblock(void) {
    static float coeff[4096], matbuf[4096], mattrbuf[4096];
    for (int it = 0; it < 9; ++it) {
        int tr = (int)(it % 3 == 0 ? 0 : (it % 3 == 1 ? 2 : 4));
        uint32_t bw, bh;
        nj_tr_select_size(tr, &bw, &bh);
        uint32_t w = bw * 8, h = bh * 8, stride = w;
        uint32_t n = w * h;
        int32_t inbits[4096];
        for (uint32_t i = 0; i < n; ++i) {
            int32_t v = (int32_t)(rnd32() % 21u) - 10;
            memcpy(&coeff[i], &v, 4);
            inbits[i] = v;
        }
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t u = rnd32();
            u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x04000000u));
            memcpy(&matbuf[i], &u, 4);
            u = rnd32();
            u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x04000000u));
            memcpy(&mattrbuf[i], &u, 4);
        }
        nj_dequant_matrices dm;
        memset(&dm, 0, sizeof dm);
        int slot = nj_tr_matrix_index(tr);
        dm.matrix[slot][0].data = matbuf;
        dm.matrix[slot][0].size = n;
        dm.matrix_tr[slot][0].data = mattrbuf;
        dm.matrix_tr[slot][0].size = n;
        nj_quantizer q;
        memset(&q, 0, sizeof q);
        q.global_scale = 1u + rnd32() % 1000u;
        q.quant_lf = 1;
        uint32_t hf_mul = 1u + rnd32() % 20u;
        uint32_t qmU = 0x3f000000u + (rnd32() % 0x00800000u);
        uint32_t qbU = 0x3f000000u + (rnd32() % 0x00800000u);
        uint32_t qbnU = 0x3f000000u + (rnd32() % 0x00800000u);
        float qm, qb, qbn;
        memcpy(&qm, &qmU, 4);
        memcpy(&qb, &qbU, 4);
        memcpy(&qbn, &qbnU, 4);
        nj_dequant_varblock(coeff, stride, tr, (int32_t)hf_mul, 0, &dm, &q, qm, qb, qbn);
        printf("E4 %d %u %u %u %u %u %zu %zu", tr, hf_mul, q.global_scale, qmU,
               qbU, qbnU, (size_t)w, (size_t)h);
        for (uint32_t i = 0; i < n; ++i) printf(" %d", inbits[i]);
        for (uint32_t i = 0; i < n; ++i) { uint32_t u; memcpy(&u, &matbuf[i], 4); printf(" %u", u); }
        for (uint32_t i = 0; i < n; ++i) { uint32_t u; memcpy(&u, &mattrbuf[i], 4); printf(" %u", u); }
        for (uint32_t i = 0; i < n; ++i) { uint32_t u; memcpy(&u, &coeff[i], 4); printf(" %u", u); }
        putchar('\n');
    }
}

static void emit_cfl(void) {
    static float pbuf[3][64];
    for (int it = 0; it < 8; ++it) {
        uint32_t inbits[3][64];
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < 64; ++i) {
                uint32_t u = rnd32();
                u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x03000000u));
                memcpy(&pbuf[c][i], &u, 4);
                inbits[c][i] = u;
            }
        nj_fplanes p;
        memset(&p, 0, sizeof p);
        for (int c = 0; c < 3; ++c) p.p[c] = pbuf[c];
        p.len = 64;
        nj_lf_chan_corr corr;
        memset(&corr, 0, sizeof corr);
        corr.colour_factor = 1u + rnd32() % 200u;
        uint32_t bx = 0x3e800000u + (rnd32() % 0x03000000u);
        uint32_t bb = 0x3e800000u + (rnd32() % 0x03000000u);
        memcpy(&corr.base_correlation_x, &bx, 4);
        memcpy(&corr.base_correlation_b, &bb, 4);
        corr.x_factor_lf = rnd32();
        corr.b_factor_lf = rnd32();
        nj_cfl_lf(&p, 8, 8, 8, &corr);
        printf("E5 %u %u %u %d %d", corr.colour_factor, bx, bb,
               (int32_t)corr.x_factor_lf, (int32_t)corr.b_factor_lf);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < 64; ++i) printf(" %u", inbits[c][i]);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < 64; ++i) {
                uint32_t u;
                memcpy(&u, &pbuf[c][i], 4);
                printf(" %u", u);
            }
        putchar('\n');
    }
    for (int it = 0; it < 8; ++it) {
        static float qbuf[3][64];
        uint32_t inbits[3][64];
        int32_t xfy[1], bfy[1];
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < 64; ++i) {
                uint32_t u = rnd32();
                u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x03000000u));
                memcpy(&qbuf[c][i], &u, 4);
                inbits[c][i] = u;
            }
        nj_fplanes p;
        memset(&p, 0, sizeof p);
        for (int c = 0; c < 3; ++c) p.p[c] = qbuf[c];
        p.len = 64;
        nj_lf_chan_corr corr;
        memset(&corr, 0, sizeof corr);
        corr.colour_factor = 1u + rnd32() % 200u;
        uint32_t bx = 0x3e800000u + (rnd32() % 0x03000000u);
        uint32_t bb = 0x3e800000u + (rnd32() % 0x03000000u);
        memcpy(&corr.base_correlation_x, &bx, 4);
        memcpy(&corr.base_correlation_b, &bb, 4);
        xfy[0] = (int32_t)rnd32();
        bfy[0] = (int32_t)rnd32();
        int skip = (int)(rnd32() & 1u);
        nj_cfl_hf(&p, 8, 8, 8, xfy, bfy, 1, &corr, skip);
        printf("E6 %u %u %u %d %d %d", corr.colour_factor, bx, bb, xfy[0], bfy[0], skip);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < 64; ++i) printf(" %u", inbits[c][i]);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < 64; ++i) {
                uint32_t u;
                memcpy(&u, &qbuf[c][i], 4);
                printf(" %u", u);
            }
        putchar('\n');
    }
}

static void emit_copy_lf_dequant(void) {
    static int32_t src[64];
    static float dst[64];
    for (int it = 0; it < 8; ++it) {
        int32_t inbits[64];
        for (int i = 0; i < 64; ++i) {
            src[i] = (int32_t)(rnd32() % 2001u) - 1000;
            inbits[i] = src[i];
            dst[i] = 0.0f;
        }
        nj_mchan ch;
        memset(&ch, 0, sizeof ch);
        ch.data = src;
        ch.len = 64;
        ch.stride = 8;
        ch.w = 8;
        ch.h = 8;
        nj_quantizer q;
        memset(&q, 0, sizeof q);
        q.global_scale = 1u + rnd32() % 1000u;
        q.quant_lf = 1u + rnd32() % 100u;
        uint32_t mlfU = 0x3f000000u + (rnd32() % 0x01000000u);
        float mlf;
        memcpy(&mlf, &mlfU, 4);
        int extra = (int)(rnd32() % 10u);
        nj_copy_lf_dequant(dst, 8, &ch, &q, mlf, extra);
        printf("K2 %u %u %u %d", q.global_scale, q.quant_lf, mlfU, extra);
        for (int i = 0; i < 64; ++i) printf(" %d", inbits[i]);
        for (int i = 0; i < 64; ++i) {
            uint32_t u;
            memcpy(&u, &dst[i], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
}

static void emit_fill_varblock_lf(void) {
    static const int trs[6] = {0, 4, 5, 6, 7, 12};
    static float coeff[8192], lfbuf[16 * 16];
    for (int it = 0; it < 6; ++it) {
        int tr = trs[it];
        uint32_t bw, bh;
        nj_tr_select_size(tr, &bw, &bh);
        uint32_t stride = bw * 8 + 3;
        uint32_t lfStride = 16;
        uint32_t lfX = rnd32() % 8u;
        uint32_t lfY = rnd32() % 8u;
        uint32_t ncoeff = (bh * 8) * stride;
        uint32_t inbits[8192], lfbits[256];
        for (uint32_t i = 0; i < ncoeff; ++i) {
            uint32_t u = rnd32();
            u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x03000000u));
            memcpy(&coeff[i], &u, 4);
            inbits[i] = u;
        }
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t u = rnd32();
            u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x03000000u));
            memcpy(&lfbuf[i], &u, 4);
            lfbits[i] = u;
        }
        nj_fill_varblock_lf(coeff, stride, tr, lfbuf, lfStride, lfX, lfY);
        printf("L3 %d %u %u %u %u %u", tr, stride, lfStride, lfX, lfY, ncoeff);
        for (uint32_t i = 0; i < ncoeff; ++i) printf(" %u", inbits[i]);
        for (uint32_t i = 0; i < 256; ++i) printf(" %u", lfbits[i]);
        for (uint32_t i = 0; i < ncoeff; ++i) {
            uint32_t u;
            memcpy(&u, &coeff[i], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
}

static void emit_transform_varblock(int lfOnly) {
    static float b[70000];
    for (int tr = 0; tr < 27; ++tr) {
        uint32_t bw, bh;
        nj_tr_select_size(tr, &bw, &bh);
        uint32_t w = bw * 8, h = bh * 8, stride = w + 5;
        for (uint32_t i = 0; i < h * stride; ++i) {
            uint32_t u = 0x3e800000u +
                ((i * 2654435761u + (uint32_t)tr * 97u) % 0x03000000u);
            if ((i * 40503u) & 1u) u |= 0x80000000u;
            memcpy(&b[i], &u, 4);
        }
        if (lfOnly) nj_transform_varblock_lf_only(b, stride, tr);
        else nj_transform_varblock(b, stride, tr);
        uint32_t hs = 2166136261u;
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x) {
                uint32_t u;
                memcpy(&u, &b[(size_t)y * stride + x], 4);
                hs = hs * 16777619u + u;
            }
        printf(lfOnly ? "H4 %d %u %u %u %u" : "H3 %d %u %u %u %u", tr, w, h, stride, hs);
        for (int k = 0; k < 6; ++k) {
            uint32_t idx = ((uint32_t)k * (h * w)) / 6u;
            uint32_t y = idx / w, x = idx % w, u;
            memcpy(&u, &b[(size_t)y * stride + x], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
}

static void emit_smooth(void) {
    static float pbuf[3][256];
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    for (int it = 0; it < 8; ++it) {
        uint32_t width = 5u + (uint32_t)(it % 4);
        uint32_t height = 5u + (uint32_t)((it / 4) % 3);
        size_t stride = width + 2;
        uint32_t inbits[3][256];
        for (int c = 0; c < 3; ++c)
            for (size_t i = 0; i < stride * height; ++i) {
                uint32_t u = rnd32();
                u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x03000000u));
                memcpy(&pbuf[c][i], &u, 4);
                inbits[c][i] = u;
            }
        nj_fplanes plane;
        memset(&plane, 0, sizeof plane);
        for (int c = 0; c < 3; ++c) plane.p[c] = pbuf[c];
        plane.len = stride * height;
        float mlf[3];
        uint32_t mlfU[3];
        for (int c = 0; c < 3; ++c) {
            mlfU[c] = 0x3e800000u + (rnd32() % 0x02000000u);
            memcpy(&mlf[c], &mlfU[c], 4);
        }
        nj_quantizer q;
        memset(&q, 0, sizeof q);
        q.global_scale = 1u + rnd32() % 1000u;
        q.quant_lf = 1u + rnd32() % 100u;
        int rc = nj_adaptive_lf_smoothing(&ctx, &plane, width, height, stride, mlf, &q);
        printf("S3 %u %u %zu %d %u %u %u %u %u", width, height, stride,
               rc == 0 ? 0 : 1, mlfU[0], mlfU[1], mlfU[2], q.global_scale, q.quant_lf);
        for (int c = 0; c < 3; ++c)
            for (size_t i = 0; i < stride * height; ++i) printf(" %u", inbits[c][i]);
        for (int c = 0; c < 3; ++c)
            for (size_t i = 0; i < stride * height; ++i) {
                uint32_t u;
                memcpy(&u, &pbuf[c][i], 4);
                printf(" %u", u);
            }
        putchar('\n');
    }
}

/* ---- finish_blocks (vardct orchestration) ---- */
static uint32_t fb_mix(uint32_t i, uint32_t c, uint32_t k1, uint32_t k2) {
    uint32_t u0 = i * k1 + c * k2;
    return u0;
}
static uint32_t fb_plane_bits(uint32_t i, uint32_t c) {
    uint32_t u = 0x3e800000u + (fb_mix(i, c, 2654435761u, 97u) % 0x03000000u);
    if ((i * 40503u) & 1u) u |= 0x80000000u;
    return u;
}
static uint32_t fb_lf_bits(uint32_t i, uint32_t c) {
    uint32_t u = 0x3e800000u + (fb_mix(i, c, 2246822519u, 131u) % 0x03000000u);
    if ((i * 3266489917u) & 1u) u |= 0x80000000u;
    return u;
}
static uint32_t fb_mat_bits(uint32_t i, uint32_t c) {
    uint32_t u = 0x3e800000u + (fb_mix(i, c, 668265263u, 53u) % 0x03000000u);
    if ((i * 374761393u) & 1u) u |= 0x80000000u;
    return u;
}
static uint32_t fb_matr_bits(uint32_t i, uint32_t c) {
    uint32_t u = 0x3e800000u + (fb_mix(i, c, 374761393u, 151u) % 0x03000000u);
    if ((i * 668265263u) & 1u) u |= 0x80000000u;
    return u;
}

static void emit_finish_blocks(void) {
    enum { BW = 2, BH = 2, PS = 20, CLEN = PS * BH * 8 };
    static float coeff[3][CLEN], lf[3][BW * BH], dmats[3][64], dmatsTr[3][64];
    static int32_t xfybuf[1], bfybuf[1];
    static nj_block_info bi[BW * BH];
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    vardct v;
    vardct_zero(&v);
    v.bw = BW; v.bh = BH; v.ps = PS;
    v.cfl_w = 1; v.cfl_h = 1;
    v.coeff.len = CLEN;
    v.lf.len = BW * BH;
    for (int c = 0; c < 3; ++c) {
        v.coeff.p[c] = coeff[c];
        v.lf.p[c] = lf[c];
        for (uint32_t i = 0; i < CLEN; ++i) {
            uint32_t u = fb_plane_bits(i, (uint32_t)c);
            memcpy(&coeff[c][i], &u, 4);
        }
        for (uint32_t i = 0; i < BW * BH; ++i) {
            uint32_t u = fb_lf_bits(i, (uint32_t)c);
            memcpy(&lf[c][i], &u, 4);
        }
        for (uint32_t i = 0; i < 64; ++i) {
            uint32_t u = fb_mat_bits(i, (uint32_t)c);
            memcpy(&dmats[c][i], &u, 4);
            u = fb_matr_bits(i, (uint32_t)c);
            memcpy(&dmatsTr[c][i], &u, 4);
        }
        v.dm.matrix[0][c].data = dmats[c];
        v.dm.matrix[0][c].size = 64;
        v.dm.matrix_tr[0][c].data = dmatsTr[c];
        v.dm.matrix_tr[0][c].size = 64;
    }
    xfybuf[0] = 3;
    bfybuf[0] = -2;
    v.x_from_y.data = xfybuf; v.x_from_y.size = 1;
    v.b_from_y.data = bfybuf; v.b_from_y.size = 1;
    v.block_info.data = bi; v.block_info.size = BW * BH;
    static const uint8_t masks[4] = {7, 0, 1, 3};
    for (int j = 0; j < BW * BH; ++j) {
        bi[j].dct_select = 0;
        bi[j].hf_nonzero_mask = masks[j];
        bi[j].hf_mul = 1 + j;
    }
    v.quantizer.global_scale = 1000;
    v.quantizer.quant_lf = 3;
    v.chan_corr.colour_factor = 84;
    v.chan_corr.base_correlation_x = 0.5f;
    v.chan_corr.base_correlation_b = -0.25f;
    image_info info;
    memset(&info, 0, sizeof info);
    info.quant_bias[0] = 0.5f;
    info.quant_bias[1] = 0.75f;
    info.quant_bias[2] = 1.25f;
    info.quant_bias_numerator = 0.125f;
    frame_info fh;
    memset(&fh, 0, sizeof fh);
    fh.x_qm_scale = 3;
    fh.b_qm_scale = 2;
    finish_blocks(&v, &info, &fh);
    uint32_t hs = 2166136261u;
    for (int c = 0; c < 3; ++c)
        for (uint32_t i = 0; i < CLEN; ++i) {
            uint32_t u;
            memcpy(&u, &coeff[c][i], 4);
            hs = hs * 16777619u + u;
        }
    printf("FB %u", hs);
    for (int k = 0; k < 8; ++k) {
        uint32_t u;
        memcpy(&u, &coeff[k % 3][(uint32_t)k * (CLEN / 8)], 4);
        printf(" %u", u);
    }
    putchar('\n');
}

static uint32_t fb_blk_ds(uint32_t i) { return (i * 7u) % 3u; }
static uint32_t fb_blk_mask(uint32_t i) { return (i * 5u) % 8u; }
static int32_t fb_blk_hm(uint32_t i) { return (int32_t)(i % 5u); }
static uint32_t fb_sig_bits(uint32_t i) {
    uint32_t u = 0x3e800000u + ((i * 2654435761u + 17u) % 0x03000000u);
    if ((i * 40503u) & 1u) u |= 0x80000000u;
    return u;
}
static int32_t fb_xval(uint32_t i) { return (int32_t)(i % 7u) - 3; }

static void emit_merge_hf_meta(void) {
    enum { VBW = 3, VBH = 2, VCFW = 1, VCFH = 1, MBW = 2, MBH = 2, MCFW = 1, MCFH = 1 };
    static nj_block_info vbi[VBW * VBH], mbi[MBW * MBH];
    static float vsig[VBW * VBH], msig[MBW * MBH];
    static int32_t vx[VCFW * VCFH], vb[VCFW * VCFH], mx[MCFW * MCFH], mb[MCFW * MCFH];
    vardct v;
    nj_hf_meta m;
    vardct_zero(&v);
    memset(&m, 0, sizeof m);
    v.bw = VBW; v.bh = VBH; v.cfl_w = VCFW; v.cfl_h = VCFH;
    v.block_info.data = vbi; v.block_info.size = VBW * VBH;
    v.epf_sigma.data = vsig; v.epf_sigma.size = VBW * VBH;
    v.x_from_y.data = vx; v.x_from_y.size = VCFW * VCFH;
    v.b_from_y.data = vb; v.b_from_y.size = VCFW * VCFH;
    m.bw = MBW; m.bh = MBH; m.cfl_w = MCFW; m.cfl_h = MCFH;
    m.block_info.data = mbi; m.block_info.size = MBW * MBH;
    m.epf_sigma.data = msig; m.epf_sigma.size = MBW * MBH;
    m.x_from_y.data = mx; m.x_from_y.size = MCFW * MCFH;
    m.b_from_y.data = mb; m.b_from_y.size = MCFW * MCFH;
    for (uint32_t i = 0; i < VBW * VBH; ++i) {
        vbi[i].dct_select = (uint8_t)fb_blk_ds(i + 10);
        vbi[i].hf_nonzero_mask = (uint8_t)fb_blk_mask(i + 20);
        vbi[i].hf_mul = fb_blk_hm(i + 30);
        vsig[i] = 0.0f;
    }
    for (uint32_t i = 0; i < MBW * MBH; ++i) {
        mbi[i].dct_select = (uint8_t)fb_blk_ds(i + 40);
        mbi[i].hf_nonzero_mask = (uint8_t)fb_blk_mask(i + 50);
        mbi[i].hf_mul = fb_blk_hm(i + 60);
        uint32_t u = fb_sig_bits(i);
        memcpy(&msig[i], &u, 4);
    }
    for (uint32_t i = 0; i < VCFW * VCFH; ++i) { vx[i] = 0; vb[i] = 0; }
    for (uint32_t i = 0; i < MCFW * MCFH; ++i) { mx[i] = fb_xval(i); mb[i] = fb_xval(i + 3); }
    merge_hf_meta(&v, &m, 1, 0);
    printf("MH");
    for (uint32_t i = 0; i < VBW * VBH; ++i)
        printf(" %u %u %u", (unsigned)vbi[i].dct_select,
               (unsigned)vbi[i].hf_nonzero_mask, (unsigned)vbi[i].hf_mul);
    for (uint32_t i = 0; i < VBW * VBH; ++i) {
        uint32_t u;
        memcpy(&u, &vsig[i], 4);
        printf(" %u", u);
    }
    for (uint32_t i = 0; i < VCFW * VCFH; ++i)
        printf(" %u %u", (unsigned)vx[i], (unsigned)vb[i]);
    putchar('\n');
}

static void emit_read_lf(void) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    bw_t w;
    bw_init(&w);
    bw_put(&w, 2, 2); /* extra_precision */
    write_plain_min(&w, 3 * 8 * 8);
    size_t len = bw_bytes(&w);
    nj_br br = NJ_BR_INIT(w.d, len);
    vardct v;
    vardct_zero(&v);
    v.bw = 8; v.bh = 8;
    v.lf.len = 64; v.lfq.len = 64;
    static float lf[3][64];
    static int32_t lfq[3][64];
    for (int c = 0; c < 3; ++c) {
        v.lf.p[c] = lf[c];
        v.lfq.p[c] = lfq[c];
        for (uint32_t i = 0; i < 64; ++i) {
            uint32_t u = fb_lf_bits(i, (uint32_t)c);
            memcpy(&lf[c][i], &u, 4);
            lfq[c][i] = fb_xval(i + (uint32_t)c);
        }
    }
    v.quantizer.global_scale = 777;
    v.quantizer.quant_lf = 5;
    float m_lf[3];
    uint32_t mlfU[3];
    for (int c = 0; c < 3; ++c) {
        mlfU[c] = 0x3e800000u + (uint32_t)c * 0x01000000u;
        memcpy(&m_lf[c], &mlfU[c], 4);
    }
    nanojpxl_result r = read_lf(&ctx, &br, &v, m_lf, 0, 8, 8, 0, 0, NULL);
    printf("RF ");
    print_hex(w.d, len);
    printf(" %d %zu %u %u %u %u %u", r == NANOJPXL_OK ? 0 : 1, nj_br_bits_read(&br),
           mlfU[0], mlfU[1], mlfU[2], v.quantizer.global_scale, v.quantizer.quant_lf);
    if (r == NANOJPXL_OK) {
        for (int c = 0; c < 3; ++c)
            for (uint32_t i = 0; i < 64; ++i) {
                uint32_t u;
                memcpy(&u, &lf[c][i], 4);
                printf(" %u", u);
            }
        for (int c = 0; c < 3; ++c)
            for (uint32_t i = 0; i < 64; ++i) printf(" %d", lfq[c][i]);
    } else {
        printf(" -");
    }
    putchar('\n');
}

static void emit_write_output(void) {
    for (int it = 0; it < 6; ++it) {
        int channels = (it % 3 == 2) ? 1 : 3;
        uint32_t w = 5, h = 4, ps = w + 3;
        static float pl[3][64];
        uint32_t pbits[3][64];
        for (int c = 0; c < 3; ++c)
            for (uint32_t i = 0; i < ps * h; ++i) {
                uint32_t u = fb_plane_bits(i, (uint32_t)c + 3u * (uint32_t)it);
                memcpy(&pl[c][i], &u, 4);
                pbits[c][i] = u;
            }
        image_info info;
        memset(&info, 0, sizeof info);
        uint32_t uo[9], ub[3];
        for (int k = 0; k < 9; ++k) {
            uo[k] = 0x3e800000u + ((uint32_t)(k * 37 + it * 11) % 0x03000000u);
            if (((uint32_t)k + (uint32_t)it) & 1u) uo[k] |= 0x80000000u;
            memcpy(&info.opsin_inv[k], &uo[k], 4);
        }
        for (int k = 0; k < 3; ++k) {
            ub[k] = 0x3e800000u + ((uint32_t)(k * 53 + it * 7) % 0x03000000u);
            memcpy(&info.opsin_bias[k], &ub[k], 4);
        }
        info.channels = (uint32_t)channels;
        uint32_t itu = 0x42c80000u + (rnd32() % 0x00800000u);
        memcpy(&info.intensity_target, &itu, 4);
        size_t stride = (channels == 1) ? (w + 2) : (3 * w + 2);
        static float dst[1024];
        memset(dst, 0, sizeof dst);
        vardct v;
        vardct_zero(&v);
        v.ps = ps;
        v.coeff.len = ps * h;
        for (int c = 0; c < 3; ++c) v.coeff.p[c] = pl[c];
        write_output(&v, &info, dst, w, h, stride);
        printf("WO %d %u %u %zu %u %u", channels, w, h, stride, ps, itu);
        for (int k = 0; k < 9; ++k) printf(" %u", uo[k]);
        for (int k = 0; k < 3; ++k) printf(" %u", ub[k]);
        for (int c = 0; c < 3; ++c)
            for (uint32_t i = 0; i < ps * h; ++i) printf(" %u", pbits[c][i]);
        for (size_t i = 0; i < stride * h; ++i) {
            uint32_t u;
            memcpy(&u, &dst[i], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
}

static void emit_read_colour(void) {
    for (int it = 0; it < 12; ++it) {
        uint8_t buf[8];
        for (int i = 0; i < 8; ++i) buf[i] = (uint8_t)rnd32();
        nj_br br = NJ_BR_INIT(buf, sizeof buf);
        image_info info;
        memset(&info, 0, sizeof info);
        nanojpxl_result r = read_colour(&br, &info);
        printf("CO ");
        print_hex(buf, sizeof buf);
        printf(" %d %u %zu %d\n", r == NANOJPXL_OK ? 0 : 1, info.channels,
               nj_br_bits_read(&br), br.err ? 1 : 0);
    }
}

static const uint8_t lossy_file[] = {
   0xff, 0x0a, 0x41, 0xc8, 0x25, 0x45, 0x8b, 0x00, 0x13, 0x88, 0x02, 0x00, 0x5c, 0x01, 0xb5,
   0x9f, 0x20, 0x00, 0x00, 0x15, 0x2a, 0xa3, 0x8c, 0x1b, 0xbc, 0x9c, 0xeb, 0xf9, 0xf2, 0x43,
   0x87, 0xc5, 0xb4, 0x8d, 0xeb, 0x0c, 0x6d, 0xb5, 0x6d, 0x61, 0x09, 0x63, 0x4d, 0x42, 0xcf,
   0xba, 0x48, 0x38, 0x4b, 0x98, 0x6d, 0x86, 0x92, 0x41, 0xaa, 0x24, 0x91, 0x4e, 0xb7, 0xe1,
   0x36, 0xcd, 0xd2, 0xee, 0x2d, 0x02, 0x4c, 0xc4, 0xe1, 0xe3, 0xc7, 0x18, 0x3f, 0x95, 0x41,
   0xcc, 0x7a, 0x7a, 0x79, 0xb5, 0x53, 0xc6, 0xf8, 0x1d, 0x1a, 0x80, 0x62, 0x0c, 0x80, 0x80,
   0x70, 0x38, 0xa1, 0x2b, 0x4e, 0xf7, 0xb4, 0x31, 0x0c, 0x78, 0x60, 0x8e, 0x66, 0x16, 0x00,
   0x18, 0x98, 0xaa, 0x2e, 0x18, 0xab, 0xfc, 0xf7, 0xaa, 0xc6, 0xbf, 0x2a, 0xf0, 0xb9, 0x2a,
   0x49, 0x55, 0x26, 0x00, 0xb3, 0xe3, 0xc0, 0x97, 0xd9, 0x85, 0x00, 0xb7, 0x28, 0x6f, 0x8f,
   0x8f, 0x49, 0x34, 0x03, 0x00,
};

static void emit_lossy_img_header(void) {
    nj_br br = NJ_BR_INIT(lossy_file, sizeof lossy_file);
    uint32_t w = 0, h = 0;
    image_info info;
    memset(&info, 0, sizeof info);
    int r = read_image_header(&br, &w, &h, &info);
    printf("IH ");
    print_hex(lossy_file, sizeof lossy_file);
    printf(" %d %u %u %u %zu", r == 0 ? 0 : 1, w, h, info.channels,
           nj_br_bits_read(&br));
    if (r == 0) {
        printf(" %u", f32_bits(info.intensity_target));
        for (int i = 0; i < 9; ++i) printf(" %u", f32_bits(info.opsin_inv[i]));
        for (int i = 0; i < 3; ++i) printf(" %u", f32_bits(info.opsin_bias[i]));
        for (int i = 0; i < 3; ++i) printf(" %u", f32_bits(info.quant_bias[i]));
        printf(" %u", f32_bits(info.quant_bias_numerator));
    } else {
        printf(" -");
    }
    putchar('\n');
}

static void emit_lossy_frame_header(void) {
    nj_br br = NJ_BR_INIT(lossy_file, sizeof lossy_file);
    uint32_t w = 0, h = 0;
    image_info info;
    memset(&info, 0, sizeof info);
    int r = read_image_header(&br, &w, &h, &info);
    if (r != 0) {
        printf("FH -\n");
        return;
    }
    nj_br_zero_pad_to_byte(&br);
    frame_info fh;
    memset(&fh, 0, sizeof fh);
    r = read_frame_header(&br, &fh);
    printf("FH ");
    print_hex(lossy_file, sizeof lossy_file);
    printf(" %d %zu %u %u %u %d %d", r == 0 ? 0 : 1, nj_br_bits_read(&br),
           fh.x_qm_scale, fh.b_qm_scale, fh.num_passes, (int)fh.skip_smoothing,
           (int)fh.gab.enabled);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 2; ++j)
            printf(" %u", f32_bits(fh.gab.weights[i][j]));
    printf(" %d %u", (int)fh.epf.enabled, fh.epf.iters);
    for (int i = 0; i < 8; ++i) printf(" %u", f32_bits(fh.epf.sharp_lut[i]));
    for (int i = 0; i < 3; ++i) printf(" %u", f32_bits(fh.epf.channel_scale[i]));
    printf(" %u %u %u %u", f32_bits(fh.epf.quant_mul),
           f32_bits(fh.epf.pass0_sigma_scale), f32_bits(fh.epf.pass2_sigma_scale),
           f32_bits(fh.epf.border_sad_mul));
    for (int i = 0; i < 16; ++i) printf(" %u", fh.shift[i]);
    putchar('\n');
}

static void emit_gabor(void) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    for (int it = 0; it < 6; ++it) {
        uint32_t w = 6u + (uint32_t)(it % 3), h = 5u + (uint32_t)(it % 4);
        uint32_t stride = w + 2;
        uint32_t nchan = 3;
        static float pbuf[3][256];
        uint32_t inbits[3][256];
        for (uint32_t c = 0; c < nchan; ++c)
            for (uint32_t i = 0; i < stride * h; ++i) {
                uint32_t u = rnd32();
                u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x03000000u));
                memcpy(&pbuf[c][i], &u, 4);
                inbits[c][i] = u;
            }
        nj_fplanes plane;
        memset(&plane, 0, sizeof plane);
        for (uint32_t c = 0; c < nchan; ++c) plane.p[c] = pbuf[c];
        plane.len = stride * h;
        nj_gabor gab;
        memset(&gab, 0, sizeof gab);
        gab.enabled = 1;
        uint32_t wbits[3][2];
        for (uint32_t c = 0; c < 3; ++c)
            for (int j = 0; j < 2; ++j) {
                wbits[c][j] = 0x3e800000u + (rnd32() % 0x02000000u);
                memcpy(&gab.weights[c][j], &wbits[c][j], 4);
            }
        int rc = nj_apply_gabor(&ctx, &plane, (int)nchan, w, h, stride, &gab);
        printf("GA %u %u %u %u %d", w, h, stride, nchan, rc == 0 ? 0 : 1);
        for (uint32_t c = 0; c < 3; ++c)
            for (int j = 0; j < 2; ++j) printf(" %u", wbits[c][j]);
        for (uint32_t c = 0; c < nchan; ++c)
            for (uint32_t i = 0; i < stride * h; ++i) printf(" %u", inbits[c][i]);
        for (uint32_t c = 0; c < nchan; ++c)
            for (uint32_t i = 0; i < stride * h; ++i) {
                uint32_t u;
                memcpy(&u, &pbuf[c][i], 4);
                printf(" %u", u);
            }
        putchar('\n');
    }
}

static const uint8_t px_file_8x8_3[] = {
   0xff, 0x0a, 0x41, 0xc8, 0x25, 0x14, 0x2d, 0x02, 0x00, 0x13, 0x08, 0x01, 0x00, 0x40, 0x01,
   0x67, 0x13, 0x28, 0x01, 0x00, 0x50, 0xa1, 0x32, 0xca, 0xb8, 0xc1, 0xcb, 0xb9, 0x9e, 0x2f,
   0x3f, 0x74, 0x58, 0x4c, 0xdb, 0xb8, 0xce, 0xd0, 0x56, 0xdb, 0x16, 0x96, 0x24, 0x8a, 0x8c,
   0x63, 0x93, 0x74, 0x02, 0x87, 0x24, 0x91, 0x1e, 0x36, 0xae, 0x60, 0x1b, 0x00, 0x00, 0x66,
   0x6e, 0xcd, 0x00, 0x6b, 0x25, 0x89, 0x14, 0x58, 0x5d, 0x98, 0x9d, 0x7b, 0x00, 0xb4, 0xff,
   0x7f, 0x5f, 0x7b, 0x47, 0xa3, 0x47, 0x41, 0xb6, 0xc9, 0x00, 0x2f, 0x1c, 0xff, 0x18, 0x4d,
   0x7b, 0x00, 0x00, 0x4c, 0xc6, 0xa1, 0x9d, 0x00, 0x02, 0x00, 0xd0, 0x35, 0x03,
};
static const uint8_t px_file_64x48_3[] = {
   0xff, 0x0a, 0xcb, 0xc8, 0x25, 0x14, 0x2d, 0x02, 0x00, 0x13, 0x08, 0x01, 0x00, 0x28, 0x01,
   0x67, 0x13, 0x28, 0x01, 0x00, 0x50, 0xa1, 0x32, 0xca, 0xb8, 0xc1, 0xcb, 0xb9, 0x9e, 0x2f,
   0x3f, 0x74, 0x58, 0x4c, 0xdb, 0xb8, 0xce, 0xd0, 0x56, 0xdb, 0x16, 0x96, 0x24, 0x8a, 0x8c,
   0x63, 0x93, 0x74, 0x02, 0x87, 0x90, 0x02, 0x4b, 0x18, 0x63, 0x30, 0x2e, 0x32, 0x06, 0x5d,
   0x8c, 0x31, 0xde, 0xc5, 0x18, 0xbc, 0x1c, 0x03, 0x4c, 0x1c, 0x00, 0xe0, 0xe2, 0x26, 0x10,
   0x0a, 0x05, 0x38, 0x0d, 0x7a, 0xc7, 0xae, 0x71, 0x40, 0x00, 0x06, 0xad, 0x92, 0x04,
};
static const uint8_t px_file_9x300_3[] = {
   0xff, 0x0a, 0x58, 0x09, 0x10, 0x90, 0x4b, 0x28, 0x5a, 0x04, 0x00, 0x14, 0x08, 0x02, 0x00,
   0xc0, 0x00, 0x05, 0x0c, 0x00, 0x00, 0x00, 0x00, 0xd3, 0x6b, 0x09, 0x00, 0x80, 0x0a, 0x95,
   0x51, 0xc6, 0x0d, 0x5e, 0xce, 0xf5, 0x7c, 0xf9, 0xa1, 0xc3, 0x62, 0xda, 0xc6, 0x75, 0x86,
   0xb6, 0xda, 0xb6, 0xb0, 0x24, 0x51, 0x64, 0x1c, 0x9b, 0xa4, 0x53, 0x38, 0x84, 0x14, 0x48,
   0xbf, 0x18, 0x63, 0xc6, 0x8c, 0x17, 0x83, 0xe3, 0x62, 0xf0, 0x94, 0x8c, 0x00, 0x29, 0x03,
   0xc0, 0x30, 0xb7, 0x3b, 0x31, 0x2c, 0x24, 0x2a, 0xcb, 0xf9, 0xc6, 0x4d, 0x0f, 0x00, 0x1c,
   0x00, 0x29, 0x49, 0x00,
};

static void emit_decode_pixels(const uint8_t *f, size_t fn, uint32_t w,
                               uint32_t h, uint32_t ch) {
    size_t ws = nanojpxl_decode_lossy_workspace_size(w, h);
    void *work = malloc(ws);
    float *dst = malloc(sizeof(float) * (size_t)w * h * ch);
    nanojpxl_result r = nanojpxl_decode_lossy(dst, w, h, ch, (size_t)ch * w,
                                             f, fn, work, ws);
    printf("PX ");
    print_hex(f, fn);
    printf(" %d %u %u %u", r == NANOJPXL_OK ? 0 : 1, w, h, ch);
    if (r == NANOJPXL_OK) {
        uint32_t hs = 2166136261u;
        for (uint32_t i = 0; i < w * h * ch; ++i) {
            uint32_t u;
            memcpy(&u, &dst[i], 4);
            hs = hs * 16777619u + u;
        }
        printf(" %u", hs);
        for (int k = 0; k < 6; ++k) {
            uint32_t idx = ((uint32_t)k * (w * h * ch)) / 6u;
            uint32_t u;
            memcpy(&u, &dst[idx], 4);
            printf(" %u", u);
        }
    } else {
        printf(" -");
    }
    putchar('\n');
    free(work);
    free(dst);
}

static void emit_dct64(void) {
    for (int lf = 0; lf < 2; ++lf) {
        float sc[4096];
        uint32_t inbits[4096];
        for (int i = 0; i < 4096; ++i) {
            uint32_t u = rnd32();
            u = (u & 0x807fffffu) | (0x3e800000u + (rnd32() % 0x04000000u));
            memcpy(&sc[i], &u, 4);
            inbits[i] = u;
        }
        if (lf) nj_idct_2d_lf_only(sc, 64, 64, 64);
        else nj_dct_2d(sc, 64, 64, 64, 1);
        printf(lf ? "I64" : "F64");
        for (int i = 0; i < 4096; ++i) printf(" %u", inbits[i]);
        for (int i = 0; i < 4096; ++i) {
            uint32_t u;
            memcpy(&u, &sc[i], 4);
            printf(" %u", u);
        }
        putchar('\n');
    }
}

static void emit_dq_vectors(void) {
    for (int it = 0; it < 24; ++it) {
        bw_t w;
        build_dq_valid(&w, it);
        emit_dq(&w);
    }
    emit_dq_mode7();
    emit_mat_vectors();
    emit_mat_mode7(0xbc00); /* -1.0f */
    emit_mat_mode7(0xc000); /* -2.0f */
    emit_mat_mode7(0xb800); /* -0.5f */
    emit_hf_preset_bits();
    emit_coeff_ctx();
    emit_unpack_signed();
    emit_coeff_add();
    emit_hf_coeff(0, 0, 0);
    emit_hf_coeff(0, 1, 0);
    emit_hf_coeff(0, 0, 1);
    emit_hf_coeff(2, 0, 0);
    emit_hf_coeff(3, 0, 0);
    emit_hf_coeff(4, 0, 0);
    emit_hf_coeff(5, 0, 0);
    emit_hf_coeff(9, 0, 0);
    emit_hf_coeff(11, 0, 0);
    emit_dct2();
    emit_hornuss();
    emit_dct4();
    emit_dct2d4();
    emit_dct2d8x4();
    emit_dct4x8();
    emit_afv();
    emit_dct8();
    emit_dct16();
    emit_dct32();
    emit_dct64();
    emit_copy_lf_dequant();
    emit_fill_varblock_lf();
    emit_transform_varblock(0);
    emit_transform_varblock(1);
    emit_smooth();
    emit_finish_blocks();
    emit_merge_hf_meta();
    emit_read_lf();
    emit_write_output();
    emit_read_colour();
    emit_lossy_img_header();
    emit_lossy_frame_header();
    emit_gabor();
    emit_decode_pixels(lossy_file, sizeof lossy_file, 8, 8, 1);
    emit_decode_pixels(px_file_8x8_3, sizeof px_file_8x8_3, 8, 8, 3);
    emit_decode_pixels(px_file_64x48_3, sizeof px_file_64x48_3, 64, 48, 3);
    emit_decode_pixels(px_file_9x300_3, sizeof px_file_9x300_3, 9, 300, 3);
    emit_epf_pass();
    emit_apply_epf();
    emit_dequant_varblock();
    emit_cfl();
    /* all_default = 1: every slot built from dq_default */
    {
        bw_t w;
        bw_init(&w);
        bw_put(&w, 1, 1);
        emit_dq(&w);
    }
    /* all_default = 0 with mode 0 (default table) in every slot */
    {
        bw_t w;
        bw_init(&w);
        bw_put(&w, 0, 1);
        for (uint32_t slot = 0; slot < 17; ++slot) bw_put(&w, 0, 3);
        emit_dq(&w);
    }
    /* mixed mode 0 with explicit modes */
    for (int it = 0; it < 6; ++it) {
        bw_t w;
        bw_init(&w);
        bw_put(&w, 0, 1);
        for (uint32_t slot = 0; slot < 17; ++slot) {
            int tr = dq_slot_tr[slot];
            int midx = nj_tr_matrix_index(tr);
            uint32_t mode = (uint32_t)((slot + (uint32_t)it) % 7);
            if (mode >= 1 && mode <= 5 && !midx_allowed(midx)) mode = 0;
            bw_put(&w, mode, 3);
            switch (mode) {
                case 1: write_fixed_bits(&w, 3); break;
                case 2: write_fixed_bits(&w, 6); break;
                case 3:
                    write_fixed_bits(&w, 2);
                    write_dct_params_bits(&w, 1u + (uint32_t)(slot % 4));
                    break;
                case 4:
                    write_fixed_bits(&w, 1);
                    write_dct_params_bits(&w, 1u + (uint32_t)(slot % 3));
                    break;
                case 5:
                    write_fixed_bits(&w, 9);
                    write_dct_params_bits(&w, 2);
                    write_dct_params_bits(&w, 3);
                    break;
                case 6:
                    write_dct_params_bits(&w, 2);
                    break;
            }
        }
        emit_dq(&w);
    }
    /* invalid mode 1..5 at disallowed matrix slots -> -1 */
    for (int it = 0; it < 4; ++it) {
        bw_t w;
        bw_init(&w);
        bw_put(&w, 0, 1);
        for (uint32_t slot = 0; slot < 17; ++slot) {
            int tr = dq_slot_tr[slot];
            int midx = nj_tr_matrix_index(tr);
            if (!midx_allowed(midx)) {
                bw_put(&w, (uint32_t)(1 + (it % 5)), 3);
                break;
            }
            bw_put(&w, 6, 3);
            write_dct_params_bits(&w, 1);
        }
        emit_dq(&w);
    }
}

int main(void) {
    emit_transforms();
    emit_orders();
    emit_quantizer();
    emit_lf_corr();
    emit_hf_ctx_vectors();
    emit_hf_pass_vectors();
    emit_hf_meta_vectors();
    emit_dq_vectors();
    return 0;
}
