/*
 * JPEG XL modular MA-tree header/config vectors for the Lean model
 * (lean/Exr/JxlMaTree.lean, lean/JxlMaTreeCheck.lean).
 * Links nanojpxl bits/entropy/modular etc and calls nj_ma_config_read.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_modular.c"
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

static uint64_t rng_state = 0x452821e638d01377ULL;
static uint32_t rnd32(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}
static void put_u32(uint8_t *buf, size_t *p, uint32_t v) {
    buf[(*p)++] = (uint8_t)(v & 255u);
    buf[(*p)++] = (uint8_t)((v >> 8) & 255u);
    buf[(*p)++] = (uint8_t)((v >> 16) & 255u);
    buf[(*p)++] = (uint8_t)((v >> 24) & 255u);
}
static void emit_ma(const uint8_t *stream, size_t len, size_t limit) {
    static uint8_t ws[1 << 20];
    static uint8_t ser[1 << 16];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_br br = NJ_BR_INIT(stream, len);
    nj_ma_config ma;
    memset(&ma, 0, sizeof ma);
    int rc = nj_ma_config_read(&ctx, &br, &ma, limit);
    printf("M %zu ", limit);
    print_hex(stream, len);
    if (rc != 0 || !ma.valid) {
        printf(" 1 0 -\n");
        return;
    }
    size_t sp = 0;
    put_u32(ser, &sp, ma.nraw);
    put_u32(ser, &sp, ma.root);
    put_u32(ser, &sp, ma.nleaves);
    put_u32(ser, &sp, ma.nflat);
    const nj_ma_node *raw = nj_ma_raw(&ma);
    for (uint32_t i = 0; i < ma.nraw; ++i) {
        put_u32(ser, &sp, (uint32_t)raw[i].property);
        put_u32(ser, &sp, (uint32_t)raw[i].value);
        put_u32(ser, &sp, raw[i].child);
    }
    const nj_ma_leaf *leaves = nj_ma_leaves(&ma);
    for (uint32_t i = 0; i < ma.nleaves; ++i) {
        put_u32(ser, &sp, leaves[i].predictor);
        put_u32(ser, &sp, leaves[i].cluster);
        put_u32(ser, &sp, leaves[i].multiplier);
        put_u32(ser, &sp, (uint32_t)leaves[i].offset);
    }
    printf(" 0 %zu ", nj_br_bits_read(&br));
    print_hex(ser, sp);
    putchar('\n');
    /* Flat-tree table record. */
    {
        uint8_t fs[1 << 16];
        size_t fp = 0;
        const nj_ma_flat *flat = nj_ma_flat_of(&ma);
        put_u32(fs, &fp, ma.nflat);
        for (uint32_t i = 0; i < ma.nflat; ++i) {
            const nj_ma_flat *f = &flat[i];
            put_u32(fs, &fp, (uint32_t)f->property);
            if (f->property < 0) {
                put_u32(fs, &fp, (uint32_t)f->u.leaf.offset);
                put_u32(fs, &fp, f->u.leaf.multiplier);
                put_u32(fs, &fp, f->u.leaf.cluster);
                put_u32(fs, &fp, f->u.leaf.predictor);
            } else {
                put_u32(fs, &fp, (uint32_t)f->u.dec.split0);
                put_u32(fs, &fp, (uint32_t)f->u.dec.split1);
                put_u32(fs, &fp, (uint32_t)f->u.dec.split2);
                put_u32(fs, &fp, f->u.dec.child);
                put_u32(fs, &fp, (uint32_t)(int32_t)f->u.dec.prop1);
                put_u32(fs, &fp, (uint32_t)(int32_t)f->u.dec.prop2);
            }
        }
        printf("F %zu ", limit);
        print_hex(stream, len);
        putchar(' ');
        print_hex(fs, fp);
        putchar('\n');
    }
    /* Leaf-lookup records with random property caches. */
    for (int qi = 0; qi < 2; ++qi) {
        nj_props pr;
        memset(&pr, 0, sizeof pr);
        int32_t cachev[16];
        for (int k = 0; k < 16; ++k) {
            int r = (int)(rnd32() % 17u) - 4;
            if ((rnd32() & 7u) == 0) r += 20;
            cachev[k] = r;
            pr.cache[k] = r;
        }
        const nj_ma_leaf *lf = ma_get_leaf(&ma, NULL, &pr);
        if (!lf) continue;
        uint8_t lb[16]; size_t lp = 0;
        put_u32(lb, &lp, (uint32_t)lf->offset);
        put_u32(lb, &lp, lf->multiplier);
        put_u32(lb, &lp, lf->cluster);
        put_u32(lb, &lp, lf->predictor);
        printf("L %zu ", limit);
        print_hex(stream, len);
        putchar(' ');
        print_hex((const uint8_t *)cachev, 64);
        putchar(' ');
        print_hex(lb, 16);
        putchar('\n');
    }
}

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

/* Tree-decoder header with 4-symbol simple prefix code (symbols given),
   alpha alphabet size; config split=4 for standard syms {0,1,2,3}. */
static void write_tree_header_syms(bw_t *w, uint32_t alpha,
                                   const uint32_t syms[4]) {
    bw_put(w, 0, 1); /* lz77 off */
    bw_put(w, 1, 1); bw_put(w, 0, 2); /* direct clusters nbits=0 */
    bw_put(w, 1, 1); /* use_prefix */
    write_int_config(w, 15, 2, 0, 0); /* split=4, msb=lsb=0 */
    write_count(w, alpha);
    bw_put(w, 1, 2); /* hskip=1 simple */
    bw_put(w, 3, 2); /* nsym=4 */
    int abits = bitlen32(alpha - 1);
    for (int i = 0; i < 4; ++i) bw_put(w, syms[i], abits);
    bw_put(w, 0, 1); /* lens 2,2,2,2 */
}
static void write_tree_header(bw_t *w) {
    static const uint32_t syms[4] = {0, 1, 2, 3};
    write_tree_header_syms(w, 4, syms);
}
/* Emit code for one of the 4 sorted symbols by its code index 0..3. */
static void write_code_index(bw_t *w, uint32_t idx) {
    bw_put(w, rev2(idx & 3u), 2);
}

/* Second decoder header (ma.dec) with given number of abstractions
   contexts and cluster map values (0/1, no holes). */
static void write_ma_dec_header(bw_t *w, uint32_t nd, const uint32_t *clusters,
                                uint32_t num_clusters) {
    bw_put(w, 0, 1); /* lz77 off */
    if (nd > 1) {
        bw_put(w, 1, 1); /* direct cluster map */
        uint32_t nbits = (num_clusters > 1) ? 1u : 0u;
        bw_put(w, nbits, 2);
        for (uint32_t i = 0; i < nd; ++i) bw_put(w, clusters[i], (int)nbits);
    }
    bw_put(w, 1, 1); /* use_prefix */
    for (uint32_t c = 0; c < num_clusters; ++c) {
        bw_put(w, 15, 4); /* int config log15 split_exp=15 */
    }
    for (uint32_t c = 0; c < num_clusters; ++c) {
        bw_put(w, 0, 1); /* count=1 */
    }
}

static void write_leaf_standard(bw_t *w, uint32_t pred, uint32_t off,
                                uint32_t mlog, uint32_t mbits) {
    write_code_index(w, pred & 3u);
    write_code_index(w, off & 3u);
    write_code_index(w, mlog & 3u);
    write_code_index(w, mbits & 3u);
}

/* Recursively emit a full binary tree in preorder with max depth. */
static void write_random_tree(bw_t *w, int depth, int *leaves_out) {
    if (depth <= 0 || (rnd32() & 1u) == 0) {
        write_code_index(w, 0); /* property token 0 = leaf */
        write_leaf_standard(w, rnd32() % 4u, rnd32() % 4u,
                            rnd32() % 4u, rnd32() % 4u);
        (*leaves_out)++;
        return;
    }
    uint32_t prop = 1 + (rnd32() % 3u); /* property token 1..3 => prop 0..2 */
    write_code_index(w, prop);
    write_code_index(w, rnd32() % 4u); /* value token */
    write_random_tree(w, depth - 1, leaves_out);
    write_random_tree(w, depth - 1, leaves_out);
}

static void emit_tree_case(size_t limit, int mode, int bad_kind,
                           const uint32_t *clusters, uint32_t nc) {
    bw_t w; bw_init(&w);
    if (bad_kind == 1 || bad_kind == 2 || bad_kind == 3) {
        static const uint32_t syms[4] = {0, 1, 2, 300};
        write_tree_header_syms(&w, 512, syms);
        if (bad_kind == 1) {
            /* property token 300 (>256) */
            write_code_index(&w, 3);
        } else if (bad_kind == 2) {
            /* property 0 leaf, predictor token 300 (>13) */
            write_code_index(&w, 0);
            write_code_index(&w, 3);
            write_code_index(&w, 0);
            write_code_index(&w, 0);
            write_code_index(&w, 0);
        } else {
            /* leaf with mul_log token 300 (>30) */
            write_code_index(&w, 0); /* property */
            write_code_index(&w, 0); /* pred */
            write_code_index(&w, 0); /* offset */
            write_code_index(&w, 3); /* mul_log 300 >30 */
            write_code_index(&w, 0); /* mul_bits */
        }
        size_t len = bw_bytes(&w);
        emit_ma(w.d, len, limit);
        return;
    }
    write_tree_header(&w);
    int leaves = 0;
    if (mode == 0) {
        write_code_index(&w, 0);
        write_leaf_standard(&w, 0, 1, 2, 3);
        leaves = 1;
    } else if (mode == 1) {
        write_code_index(&w, 1);
        write_code_index(&w, 2);
        write_leaf_standard(&w, 0, 1, 2, 3);
        write_leaf_standard(&w, 1, 0, 3, 2);
        leaves = 2;
    } else {
        write_random_tree(&w, 3, &leaves);
    }
    uint32_t cl[16] = {0};
    for (uint32_t i = 0; i < (uint32_t)leaves; ++i) cl[i] = clusters ? clusters[i] : 0;
    write_ma_dec_header(&w, (uint32_t)leaves, cl, nc);
    size_t len = bw_bytes(&w);
    emit_ma(w.d, len, limit);
}


/* ---- extra-channel leaf-lookup vectors ---- */
static void write_extra_tree_header_syms(bw_t *w, uint32_t alpha,
                                        const uint32_t syms[4]) {
    bw_put(w, 0, 1); /* lz77 off */
    bw_put(w, 1, 1); bw_put(w, 0, 2); /* direct clusters nbits=0 */
    bw_put(w, 1, 1); /* use_prefix */
    write_int_config(w, 15, 5, 0, 0); /* split=32: tokens <32 direct */
    write_count(w, alpha);
    bw_put(w, 1, 2); /* hskip=1 simple */
    bw_put(w, 3, 2); /* nsym=4 */
    int abits = bitlen32(alpha - 1);
    for (int i = 0; i < 4; ++i) bw_put(w, syms[i], abits);
    bw_put(w, 0, 1); /* lens 2,2,2,2 */
}


static void write_extra_subtree(bw_t *w, int depth, int *leaves_out,
                                uint32_t extra_sym) {
    (void)extra_sym;
    if (depth <= 0 || (rnd32() % 3u) == 0) {
        write_code_index(w, 0); /* leaf */
        write_code_index(w, rnd32() & 1u); /* pred 0/1 */
        write_code_index(w, rnd32() & 1u); /* offset 0/-1 */
        write_code_index(w, rnd32() & 1u); /* mul_log 0/1 */
        write_code_index(w, rnd32() & 1u); /* mul_bits 0/1 */
        (*leaves_out)++;
        return;
    }
    /* 50% extra property (index 3), 50% cached property 0 (index 1). */
    write_code_index(w, (rnd32() & 1u) ? 3u : 1u);
    write_code_index(w, rnd32() % 3u); /* split value from symbols 0/1/2 */
    write_extra_subtree(w, depth - 1, leaves_out, extra_sym);
    write_extra_subtree(w, depth - 1, leaves_out, extra_sym);
}

static size_t emit_extra_context(uint8_t *out, const nj_pred_state *ps,
                                 const nj_mchan *chans, uint32_t nchans,
                                 const int32_t data[][128]) {
    size_t sp = 0;
    put_u32(out, &sp, ps->x);
    put_u32(out, &sp, ps->y);
    put_u32(out, &sp, ps->nprev);
    for (int i = 0; i < 5; ++i) put_u32(out, &sp, ps->prev[i]);
    put_u32(out, &sp, nchans);
    for (uint32_t ci = 0; ci < nchans; ++ci) {
        put_u32(out, &sp, chans[ci].w);
        put_u32(out, &sp, chans[ci].h);
        put_u32(out, &sp, (uint32_t)chans[ci].stride);
        put_u32(out, &sp, (uint32_t)chans[ci].len);
        for (size_t j = 0; j < chans[ci].len; ++j)
            put_u32(out, &sp, (uint32_t)data[ci][j]);
    }
    return sp;
}

static void emit_extra_lookups(const nj_ma_config *ma, size_t limit,
                               const uint8_t *stream, size_t len) {
    for (int q = 0; q < 6; ++q) {
        static uint8_t ws[1 << 20];
        nj_ctx ctx = {ws, sizeof ws, 0, 0};
        uint32_t nchans = 1u + (rnd32() % 4u);
        uint32_t nprev = (q == 0) ? 0u : (1u + (rnd32() % 5u));
        static nj_mchan chans[4];
        static int32_t data[4][128];
        memset(chans, 0, sizeof chans);
        for (uint32_t ci = 0; ci < nchans; ++ci) {
            uint32_t cw = 1u + (rnd32() % 5u);
            uint32_t ch = 1u + (rnd32() % 4u);
            uint32_t cstride = cw + (rnd32() % 3u);
            uint32_t clen = cstride * ch;
            if (clen > 128) clen = 128;
            for (uint32_t j = 0; j < clen; ++j) {
                uint32_t k = rnd32() % 13u;
                if (k == 0) data[ci][j] = INT32_MIN;
                else if (k == 1) data[ci][j] = INT32_MAX;
                else if (k == 2) data[ci][j] = 0;
                else data[ci][j] = (int32_t)(rnd32() % 9u) - 4;
            }
            chans[ci].data = data[ci];
            chans[ci].len = clen;
            chans[ci].stride = cstride;
            chans[ci].w = cw;
            chans[ci].h = ch;
        }
        uint32_t prev[5] = {0, 0, 0, 0, 0};
        for (uint32_t i = 0; i < nprev && i < 5; ++i)
            prev[i] = rnd32() % nchans;
        nj_pred_state ps;
        nj_pred_state_zero(&ps);
        if (pred_state_reset(&ctx, &ps, 6, NULL, chans, nchans,
                             prev, nprev) != 0)
            return;
        uint32_t x = rnd32() % 7u;
        uint32_t y = rnd32() % 5u;
        if (q % 4 == 1) x = 0;
        if (q % 4 == 2) y = 0;
        if (q % 4 == 3) { x = 0; y = 0; }
        ps.x = x;
        ps.y = y;
        nj_props pr;
        memset(&pr, 0, sizeof pr);
        for (int k = 0; k < 16; ++k) {
            int r = (int)(rnd32() % 11u) - 5;
            if ((rnd32() & 7u) == 0) r += 20;
            if ((rnd32() & 15u) == 0) r = -r;
            pr.cache[k] = r;
        }
        const nj_ma_leaf *lf = ma_get_leaf(ma, &ps, &pr);
        if (!lf) continue;
        uint8_t lb[16]; size_t lp = 0;
        put_u32(lb, &lp, (uint32_t)lf->offset);
        put_u32(lb, &lp, lf->multiplier);
        put_u32(lb, &lp, lf->cluster);
        put_u32(lb, &lp, lf->predictor);
        uint8_t ctxbuf[4096];
        size_t clen = emit_extra_context(ctxbuf, &ps, chans, nchans, data);
        printf("X %zu ", limit);
        print_hex(stream, len);
        putchar(' ');
        print_hex((const uint8_t *)pr.cache, 64);
        putchar(' ');
        print_hex(ctxbuf, clen);
        putchar(' ');
        print_hex(lb, 16);
        putchar('\n');
    }
}

int main(void) {
    /* Valid simple and random binary MA trees. */
    static const uint32_t cl0[16] = {0};
    static const uint32_t cl01[16] = {0,1,0,1,0,1,0,1};
    for (int it = 0; it < 40; ++it)
        emit_tree_case(1u << 20, 0, 0, cl0, 1);
    for (int it = 0; it < 80; ++it) {
        uint32_t nc = (rnd32() & 1u) ? 2u : 1u;
        emit_tree_case(1u << 20, 1 + (int)(rnd32() % 2u), 0,
                       nc == 2 ? cl01 : cl0, nc);
    }
    /* Node limit rejects on a minimal branch tree. */
    for (int lim = 0; lim <= 4; ++lim) {
        for (int k = 0; k < 4; ++k)
            emit_tree_case((size_t)lim, 1, 0, cl0, 1);
    }
    /* Semantic node/leaf rejects via symbol 300. */
    for (int k = 1; k <= 3; ++k)
        for (int it = 0; it < 5; ++it)
            emit_tree_case(1u << 20, 0, k, cl0, 1);
    /* Truncations of valid case. */
    {
        bw_t w; bw_init(&w);
        write_tree_header(&w);
        write_code_index(&w, 1);
        write_code_index(&w, 2);
        write_leaf_standard(&w, 0, 1, 2, 3);
        write_leaf_standard(&w, 1, 0, 3, 2);
        write_ma_dec_header(&w, 2, cl01, 2);
        size_t len = bw_bytes(&w);
        for (size_t cut = 1; cut < len; ++cut)
            emit_ma(w.d, cut, 1u << 20);
    }
    /* Extra-property trees (symbols 17/18 => node properties 16/17). */
    {
        static uint8_t ws2[1 << 20];
        for (int it = 0; it < 28; ++it) {
            uint32_t extra_sym = (it & 1) ? 18u : 17u;
            uint32_t syms[4] = {0, 1, 2, extra_sym};
            bw_t w; bw_init(&w);
            write_extra_tree_header_syms(&w, extra_sym + 1u, syms);
            /* root always reads an extra-channel property */
            write_code_index(&w, 3);
            write_code_index(&w, rnd32() % 3u);
            int leaves = 0;
            write_extra_subtree(&w, 1 + (int)(rnd32() % 2u), &leaves, extra_sym);
            write_extra_subtree(&w, 1 + (int)(rnd32() % 2u), &leaves, extra_sym);
            uint32_t cl[16] = {0};
            uint32_t nc = (leaves >= 2 && (rnd32() & 1u)) ? 2u : 1u;
            for (int i = 0; i < leaves; ++i)
                cl[i] = (nc == 2u) ? (uint32_t)(i & 1) : 0u;
            write_ma_dec_header(&w, (uint32_t)leaves, cl, nc);
            size_t len = bw_bytes(&w);
            nj_ctx ctx = {ws2, sizeof ws2, 0, 0};
            nj_br br = NJ_BR_INIT(w.d, len);
            nj_ma_config ma;
            memset(&ma, 0, sizeof ma);
            int rc = nj_ma_config_read(&ctx, &br, &ma, 1u << 20);
            if (rc == 0 && ma.valid)
                emit_extra_lookups(&ma, 1u << 20, w.d, len);
        }
    }
    return 0;
}
