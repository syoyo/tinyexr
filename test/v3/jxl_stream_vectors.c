/*
 * JPEG XL entropy decoder initialization-header vectors for the Lean model
 * (lean/Exr/JxlStream.lean, lean/JxlStreamCheck.lean).
 * Links nanojpxl_entropy.c/bits.c and calls nj_dec_init as the C oracle.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

typedef struct { uint8_t d[4096]; size_t nbits; } bw_t;
static void bw_init(bw_t *w) { memset(w, 0, sizeof *w); }
static void bw_put(bw_t *w, uint32_t v, int n) {
    for (int i = 0; i < n; ++i) {
        if ((v >> i) & 1u) w->d[w->nbits / 8] |= (uint8_t)(1u << (w->nbits % 8));
        w->nbits++;
    }
}
static size_t bw_bytes(const bw_t *w) { return (w->nbits + 7) / 8; }
static int bitlen32(uint32_t x) {
    int n = 0;
    while (x) { n++; x >>= 1; }
    return n;
}

static void put_u8(uint8_t *buf, size_t *p, uint32_t v) {
    buf[(*p)++] = (uint8_t)(v & 255u);
}
static void put_u16le(uint8_t *buf, size_t *p, uint32_t v) {
    buf[(*p)++] = (uint8_t)(v & 255u);
    buf[(*p)++] = (uint8_t)((v >> 8) & 255u);
}
static void put_u32le(uint8_t *buf, size_t *p, uint32_t v) {
    buf[(*p)++] = (uint8_t)(v & 255u);
    buf[(*p)++] = (uint8_t)((v >> 8) & 255u);
    buf[(*p)++] = (uint8_t)((v >> 16) & 255u);
    buf[(*p)++] = (uint8_t)((v >> 24) & 255u);
}

static void emit_dec(const uint8_t *data, size_t len, uint32_t num_dist_in) {
    static uint8_t ws[8 << 20];
    static uint8_t ser[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_br br = NJ_BR_INIT(data, len);
    nj_dec dec;
    memset(&dec, 0, sizeof dec);
    int rc = nj_dec_init(&ctx, &dec, &br, num_dist_in);
    printf("D %u ", num_dist_in);
    print_hex(data, len);
    if (rc != 0) {
        printf(" 1 -\n");
        return;
    }
    size_t sp = 0;
    put_u8(ser, &sp, dec.lz77_enabled ? 1u : 0u);
    if (dec.lz77_enabled) {
        put_u32le(ser, &sp, dec.min_symbol);
        put_u32le(ser, &sp, dec.min_length);
        put_u32le(ser, &sp, dec.lz_len_conf.split_exponent);
        put_u32le(ser, &sp, dec.lz_len_conf.split);
        put_u32le(ser, &sp, dec.lz_len_conf.msb_in_token);
        put_u32le(ser, &sp, dec.lz_len_conf.lsb_in_token);
    }
    put_u32le(ser, &sp, dec.num_dist);
    put_u32le(ser, &sp, dec.num_clusters);
    put_u8(ser, &sp, dec.use_prefix ? 1u : 0u);
    const uint8_t *cl = nj_dec_clusters(&dec);
    for (uint32_t i = 0; i < dec.num_dist; ++i) put_u8(ser, &sp, cl[i]);
    const nj_int_config *cfgs = nj_dec_configs(&dec);
    for (uint32_t i = 0; i < dec.num_clusters; ++i) {
        put_u32le(ser, &sp, cfgs[i].split_exponent);
        put_u32le(ser, &sp, cfgs[i].split);
        put_u32le(ser, &sp, cfgs[i].msb_in_token);
        put_u32le(ser, &sp, cfgs[i].lsb_in_token);
    }
    if (dec.use_prefix) {
        const nj_pfx_hist *pfx = nj_dec_pfx(&dec);
        for (uint32_t i = 0; i < dec.num_clusters; ++i) {
            const nj_pfx_hist *h = &pfx[i];
            put_u32le(ser, &sp, (uint32_t)h->root_bits);
            put_u32le(ser, &sp, h->root_mask);
            put_u32le(ser, &sp, h->sub_len);
            put_u32le(ser, &sp, (uint32_t)h->single_symbol);
            uint32_t root_n = h->root ? (1u << h->root_bits) : 0u;
            put_u32le(ser, &sp, root_n);
            if (root_n) {
                const nj_pfx_entry *root = nj_pfx_root(h);
                for (uint32_t j = 0; j < root_n; ++j)
                    put_u32le(ser, &sp, root[j].bits);
            }
            if (h->sub_len) {
                const nj_pfx_entry *sub = nj_pfx_sub(h);
                for (uint32_t j = 0; j < h->sub_len; ++j)
                    put_u32le(ser, &sp, sub[j].bits);
            }
        }
    } else {
        const nj_ans_hist *ans = nj_dec_ans(&dec);
        for (uint32_t i = 0; i < dec.num_clusters; ++i) {
            const nj_ans_hist *h = &ans[i];
            put_u32le(ser, &sp, h->log_bucket_size);
            put_u32le(ser, &sp, h->bucket_mask);
            put_u32le(ser, &sp, h->nbuckets);
            const nj_ans_bucket *bs = nj_ans_buckets(h);
            for (uint32_t j = 0; j < h->nbuckets; ++j) {
                put_u8(ser, &sp, bs[j].alias_symbol);
                put_u8(ser, &sp, bs[j].alias_cutoff);
                put_u16le(ser, &sp, bs[j].dist);
                put_u16le(ser, &sp, bs[j].alias_offset);
                put_u16le(ser, &sp, bs[j].alias_dist_xor);
            }
        }
    }
    printf(" 0 ");
    print_hex(ser, sp);
    putchar('\n');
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

static uint32_t write_clusters(bw_t *w, uint32_t num_dist, int bad) {
    if (num_dist == 1) return 1;
    bw_put(w, 1, 1); /* direct cluster map */
    if (bad) {
        uint32_t nbits = 2;
        bw_put(w, nbits, 2);
        for (uint32_t i = 0; i < num_dist; ++i) bw_put(w, 1, 2); /* hole at 0 */
        return 2;
    }
    uint32_t nbits = rnd32() % 4u;
    bw_put(w, nbits, 2);
    uint32_t maxVal = nbits ? ((1u << nbits) - 1u) : 0u;
    uint32_t maxClusters = maxVal + 1u;
    if (maxClusters > num_dist) maxClusters = num_dist;
    uint32_t nc = 1u + (rnd32() % maxClusters);
    uint32_t vals[8];
    for (uint32_t i = 0; i < nc; ++i) vals[i] = i;
    for (uint32_t i = nc; i < num_dist; ++i) vals[i] = rnd32() % nc;
    /* keep a permutation-ish order: random rotate first nc entries */
    for (uint32_t i = nc; i > 1; --i) {
        uint32_t j = rnd32() % i;
        uint32_t t = vals[i - 1]; vals[i - 1] = vals[j]; vals[j] = t;
    }
    for (uint32_t i = 0; i < num_dist; ++i) bw_put(w, vals[i], (int)nbits);
    return nc;
}

static void write_ans_u8(bw_t *w, uint32_t v) {
    if (v == 0) { bw_put(w, 0, 1); return; }
    int n = 0;
    while ((1u << (n + 1)) <= v && n < 7) n++;
    bw_put(w, 1, 1);
    bw_put(w, (uint32_t)n, 3);
    bw_put(w, v - (1u << n), n);
}

static void write_ans_header(bw_t *w, uint32_t log_alpha) {
    uint32_t ts = 1u << log_alpha;
    uint32_t kind = rnd32() % 3u;
    if (kind == 0) {
        bw_put(w, 0, 1); bw_put(w, 1, 1);
        write_ans_u8(w, rnd32() % ts);
    } else if (kind == 1) {
        bw_put(w, 1, 1); bw_put(w, 0, 1);
        write_ans_u8(w, rnd32() % ts);
    } else {
        uint32_t v0 = rnd32() % ts, v1 = rnd32() % ts;
        if (v0 == v1) v1 = (v1 + 1) % ts;
        bw_put(w, 1, 1); bw_put(w, 1, 1);
        write_ans_u8(w, v0); write_ans_u8(w, v1);
        bw_put(w, rnd32() & 0xfffu, 12);
    }
}

static void write_pfx_simple(bw_t *w, uint32_t alpha, int bad) {
    int abits = bitlen32(alpha - 1);
    uint32_t nsym = 1u + (rnd32() % (alpha < 4u ? alpha : 4u));
    bw_put(w, nsym - 1u, 2);
    uint32_t syms[4];
    for (uint32_t i = 0; i < nsym; ++i) {
        if (bad && i == 1) {
            syms[i] = syms[0]; /* duplicate symbol */
        } else {
            uint32_t tries = 0, s;
            do {
                s = rnd32() % alpha;
                tries++;
                if (alpha < nsym) s = i % alpha;
                int dup = 0;
                for (uint32_t j = 0; j < i; ++j) if (syms[j] == s) dup = 1;
                if (!dup) break;
            } while (tries < 16);
            syms[i] = s;
        }
        bw_put(w, syms[i], abits);
    }
    if (nsym == 4) bw_put(w, rnd32() & 1u, 1);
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

static void write_complex_single_pfx(bw_t *w) {
    bw_put(w, 0, 2); /* hskip = 0 => complex */
    /* order[0] = symbol 1 with code length 1; remaining 17 entries zero. */
    bw_put(w, 3, 2); bw_put(w, 1, 1); bw_put(w, 0, 1);
    for (int i = 1; i < 18; ++i) bw_put(w, 0, 2);
}

static uint32_t rev2s(uint32_t v) {
    return ((v & 1u) << 1) | ((v >> 1) & 1u);
}

/* Sub-decoder inner header (dec_parse_inner with num_dist=1, prefix mode):
   use_prefix=1, one config split=4, count=4, simple prefix code {0,1,2,3}. */
static void write_inner_nolz_prelude(bw_t *w) {
    bw_put(w, 1, 1); /* use_prefix */
    write_int_config(w, 15, 2, 0, 0);
    write_count(w, 4);
    bw_put(w, 1, 2); /* hskip=1 simple */
    bw_put(w, 3, 2); /* nsym=4 */
    for (uint32_t s = 0; s < 4; ++s) bw_put(w, s, 2);
    bw_put(w, 0, 1); /* lens 2,2,2,2 */
}

static void emit_compressed_cluster_case(uint32_t nd, int use_mtf, int bad) {
    bw_t w; bw_init(&w);
    bw_put(&w, 0, 1); /* top lz77 off */
    bw_put(&w, 0, 1); /* cluster map not direct => compressed */
    bw_put(&w, use_mtf ? 1u : 0u, 1);
    if (nd <= 2) {
        bw_put(&w, bad ? 1u : 0u, 1); /* lz77 not allowed in this branch */
    } else {
        bw_put(&w, 0, 1); /* sub lz77 off */
    }
    write_inner_nolz_prelude(&w);
    uint32_t raw[8] = {0};
    uint32_t num_clusters = 1;
    if (bad) {
        for (uint32_t i = 0; i < nd; ++i) raw[i] = 1; /* hole at 0 */
    } else if (use_mtf) {
        raw[0] = 1; if (nd > 1) raw[1] = 1; /* MTF => [1,0,0,...] */
        num_clusters = 2;
    } else {
        num_clusters = 1 + (rnd32() % (nd < 4u ? nd : 4u));
        for (uint32_t i = 0; i < nd; ++i)
            raw[i] = (i < num_clusters) ? i : (rnd32() % num_clusters);
    }
    for (uint32_t i = 0; i < nd; ++i) bw_put(&w, rev2s(raw[i]), 2);
    if (!bad) {
        bw_put(&w, 1, 1); /* top use_prefix */
        for (uint32_t c = 0; c < num_clusters; ++c)
            bw_put(&w, 15, 4); /* int config split_exp=15 (log) */
        for (uint32_t c = 0; c < num_clusters; ++c)
            bw_put(&w, 0, 1); /* count=1 */
    }
    size_t len = bw_bytes(&w); if (len < 1) len = 1;
    emit_dec(w.d, len, nd);
}


static void write_simple_tail_prefix(bw_t *w, uint32_t nc) {
    bw_put(w, 1, 1); /* use_prefix */
    for (uint32_t c = 0; c < nc; ++c)
        write_int_config(w, 15, 2, 0, 0);
    for (uint32_t c = 0; c < nc; ++c) write_count(w, 4);
    for (uint32_t c = 0; c < nc; ++c) {
        bw_put(w, 1, 2); /* hskip=1 simple */
        bw_put(w, 3, 2); /* nsym=4 */
        for (uint32_t s = 0; s < 4; ++s) bw_put(w, s, 2);
        bw_put(w, 0, 1);
    }
}

static void write_lz_header(bw_t *w, int bad_len_conf);

/* Nested compressed context map: top num_dist>2 compressed map driven by an
   LZ-enabled sub-decoder with effective num_dist=2, whose cluster map may
   itself be direct or compressed/MTF. */
static void emit_nested_cluster_case(uint32_t nd, int top_mtf,
                                     int sub_direct, int sub_mtf,
                                     int bad_kind) {
    bw_t w; bw_init(&w);
    bw_put(&w, 0, 1); /* top lz77 off */
    bw_put(&w, 0, 1); /* top cluster map compressed */
    bw_put(&w, top_mtf ? 1u : 0u, 1);
    /* sub-decoder: nj_dec_init(...,1) */
    bw_put(&w, 1, 1); /* sub lz77 enabled */
    write_lz_header(&w, 0);
    uint32_t sub_nc = (bad_kind == 2) ? 2u
                     : (bad_kind == 3 ? 2u : (1u + (rnd32() & 1u)));
    uint32_t sub_raw[2] = {0, 0};
    if (sub_nc == 2 && bad_kind != 2 && bad_kind != 3) { sub_raw[0] = 0; sub_raw[1] = 1; }
    if (bad_kind == 2) { sub_raw[0] = 1; sub_raw[1] = 1; /* direct hole */ }
    if (bad_kind == 3) { sub_raw[0] = 1; sub_raw[1] = 1; /* nested hole */ }
    if (sub_direct) {
        bw_put(&w, 1, 1); /* direct map */
        bw_put(&w, 1, 2); /* nbits=1 */
        bw_put(&w, sub_raw[0], 1);
        bw_put(&w, sub_raw[1], 1);
    } else {
        bw_put(&w, 0, 1); /* compressed map */
        bw_put(&w, sub_mtf ? 1u : 0u, 1);
        bw_put(&w, (bad_kind == 1) ? 1u : 0u, 1); /* forbidden LZ bit */
        if (bad_kind == 1) {
            size_t len = bw_bytes(&w);
            emit_dec(w.d, len, nd);
            return;
        }
        write_inner_nolz_prelude(&w); /* inner no-LZ sub-sub-decoder */
        bw_put(&w, rev2s(sub_raw[0]), 2);
        bw_put(&w, rev2s(sub_raw[1]), 2);
    }
    if (bad_kind == 2 || bad_kind == 3) {
        /* still write a plausible tail; oracle must reject hole */
        write_simple_tail_prefix(&w, 2);
        size_t len = bw_bytes(&w);
        emit_dec(w.d, len, nd);
        return;
    }
    write_simple_tail_prefix(&w, sub_nc);
    /* outer top cluster values read through sub-decoder (prefix, split4). */
    uint32_t top_nc = 3;
    uint32_t top_raw[5] = {0, 1, 2, 0, 0};
    for (uint32_t i = 0; i < nd; ++i) {
        /* top_mtf affects decode; [0,1,2,0,0] stays hole-free under MTF */
        bw_put(&w, rev2s(top_raw[i]), 2);
    }
    write_simple_tail_prefix(&w, top_nc);
    size_t len = bw_bytes(&w); if (len < 1) len = 1;
    emit_dec(w.d, len, nd);
}


static void write_lz_header(bw_t *w, int bad_len_conf) {
    /* min_symbol: u32(224,0, 512,0, 4096,0, 8,15) */
    bw_put(w, 0, 2); /* selector 0 => 224 */
    /* min_length: u32(3,0, 4,0, 5,2, 9,8) */
    uint32_t sel = rnd32() % 4u;
    bw_put(w, sel, 2);
    if (sel == 2) bw_put(w, rnd32() & 3u, 2);
    else if (sel == 3) bw_put(w, rnd32() & 255u, 8);
    if (bad_len_conf) {
        /* log 8: split=5, msb=3, lsb=3 => lsb+msb > split */
        write_int_config(w, 8, 5, 3, 3);
    } else {
        write_int_config(w, 8, 8, 0, 0);
    }
}

int main(void) {
    uint8_t stream[128];

    /* Valid prefix-code headers. */
    for (int it = 0; it < 120; ++it) {
        uint32_t nd = 1 + (rnd32() % 4u);
        int lz = (rnd32() & 1u) != 0;
        bw_t w; bw_init(&w);
        bw_put(&w, lz ? 1u : 0u, 1);
        if (lz) write_lz_header(&w, 0);
        uint32_t eff = nd + (lz ? 1u : 0u);
        uint32_t nc = write_clusters(&w, eff, 0);
        bw_put(&w, 1, 1); /* use_prefix */
        for (uint32_t c = 0; c < nc; ++c) {
            uint32_t split = (rnd32() % 5u == 0) ? (rnd32() % 16u) : 15u;
            uint32_t msb = 0, lsb = 0;
            if (split != 15u) {
                msb = rnd32() % (split + 1u);
                lsb = (split > msb) ? (rnd32() % (split - msb + 1u)) : 0;
            }
            write_int_config(&w, 15, split, msb, lsb);
        }
        uint32_t counts[8];
        for (uint32_t c = 0; c < nc; ++c) {
            static const uint32_t choices[] = {1, 2, 3, 4, 5, 8, 9, 16};
            counts[c] = choices[rnd32() % 8u];
            write_count(&w, counts[c]);
        }
        for (uint32_t c = 0; c < nc; ++c) {
            if (counts[c] == 1) continue;
            if ((rnd32() % 3u) == 0) {
                write_complex_single_pfx(&w);
            } else {
                bw_put(&w, 1, 2); /* hskip == 1 => simple */
                write_pfx_simple(&w, counts[c], 0);
            }
        }
        size_t len = bw_bytes(&w); if (len < 1) len = 1;
        emit_dec(w.d, len, nd);
    }

    /* Valid ANS headers. */
    static const uint32_t la_choices[] = {5, 5, 5, 6, 6, 7, 8};
    for (int it = 0; it < 80; ++it) {
        uint32_t nd = 1 + (rnd32() % 4u);
        int lz = (rnd32() & 1u) != 0;
        uint32_t log_alpha = la_choices[rnd32() % 7u];
        bw_t w; bw_init(&w);
        bw_put(&w, lz ? 1u : 0u, 1);
        if (lz) write_lz_header(&w, 0);
        uint32_t eff = nd + (lz ? 1u : 0u);
        uint32_t nc = write_clusters(&w, eff, 0);
        bw_put(&w, 0, 1); /* ANS */
        bw_put(&w, log_alpha - 5u, 2);
        for (uint32_t c = 0; c < nc; ++c)
            write_int_config(&w, log_alpha, log_alpha, 0, 0);
        for (uint32_t c = 0; c < nc; ++c) write_ans_header(&w, log_alpha);
        size_t len = bw_bytes(&w); if (len < 1) len = 1;
        emit_dec(w.d, len, nd);
    }

    /* Compressed/MTF context maps (sub-decoder driven clusters). */
    for (uint32_t nd = 2; nd <= 5; ++nd) {
        for (int use_mtf = 0; use_mtf <= 1; ++use_mtf) {
            for (int k = 0; k < 12; ++k)
                emit_compressed_cluster_case(nd, use_mtf, 0);
        }
    }
    /* Compressed map rejects: forbidden LZ77 in num_dist<=2 and holes. */
    for (int k = 0; k < 8; ++k) {
        emit_compressed_cluster_case(2, k & 1, 1);
        emit_compressed_cluster_case(3 + (uint32_t)(k % 2), k & 1, 1);
    }

    /* Crafted rejects. */
    for (int it = 0; it < 100; ++it) {
        int kind = it % 6;
        bw_t w; bw_init(&w);
        uint32_t nd = 1 + (rnd32() % 4u);
        if (kind == 0) {
            /* bad LZ77 length config */
            bw_put(&w, 1, 1);
            write_lz_header(&w, 1);
            emit_dec(w.d, bw_bytes(&w), nd);
        } else if (kind == 1) {
            /* hole in direct cluster map */
            bw_put(&w, 0, 1);
            write_clusters(&w, nd > 1 ? nd : 2, 1);
            emit_dec(w.d, bw_bytes(&w), nd > 1 ? nd : 2);
        } else if (kind == 2) {
            /* prefix count > 32768 */
            bw_put(&w, 0, 1);
            write_clusters(&w, 1, 0);
            bw_put(&w, 1, 1); /* use_prefix */
            bw_put(&w, 1, 1); /* count flag */
            bw_put(&w, 15, 4); /* n = 15 */
            /* count = 1 + 32768 > 32768 */
            emit_dec(w.d, bw_bytes(&w), 1);
        } else if (kind == 3) {
            /* invalid prefix histogram (duplicate symbols) */
            bw_put(&w, 0, 1);
            write_clusters(&w, 1, 0);
            bw_put(&w, 1, 1);
            write_count(&w, 4);
            bw_put(&w, 1, 2); /* hskip=1 simple */
            write_pfx_simple(&w, 4, 1);
            emit_dec(w.d, bw_bytes(&w), 1);
        } else if (kind == 4) {
            /* invalid ANS histogram: single-symbol kind then bad v0==v1 */
            bw_put(&w, 0, 1);
            write_clusters(&w, 1, 0);
            bw_put(&w, 0, 1);
            bw_put(&w, 0, 2); /* log 5 */
            write_int_config(&w, 5, 5, 0, 0);
            bw_put(&w, 1, 1); bw_put(&w, 1, 1); /* two-symbol */
            write_ans_u8(&w, 3); write_ans_u8(&w, 3); /* equal -> reject */
            emit_dec(w.d, bw_bytes(&w), 1);
        } else {
            /* invalid per-cluster int config */
            bw_put(&w, 0, 1);
            write_clusters(&w, 1, 0);
            bw_put(&w, 1, 1);
            write_int_config(&w, 15, 5, 3, 3);
            emit_dec(w.d, bw_bytes(&w), 1);
        }
    }
    /* Random malformed streams (emit only if the C oracle rejects them). */
    for (int it = 0; it < 300; ++it) {
        uint32_t nd = 1 + (rnd32() % 4u);
        size_t len = 1 + (rnd32() % 14u);
        for (size_t i = 0; i < len; ++i) stream[i] = (uint8_t)rnd32();
        static uint8_t ws[8 << 20];
        nj_ctx ctx = {ws, sizeof ws, 0, 0};
        nj_br br = NJ_BR_INIT(stream, len);
        nj_dec dec; memset(&dec, 0, sizeof dec);
        if (nj_dec_init(&ctx, &dec, &br, nd) != 0) emit_dec(stream, len, nd);
    }
    /* Truncations of a valid prefix header and a valid ANS header. */
    for (int kind = 0; kind < 2; ++kind) {
        bw_t w; bw_init(&w);
        bw_put(&w, 0, 1);
        write_clusters(&w, 2, 0);
        if (kind == 0) {
            bw_put(&w, 1, 1);
            write_int_config(&w, 15, 15, 0, 0);
            write_int_config(&w, 15, 15, 0, 0);
            write_count(&w, 4);
            write_count(&w, 2);
            bw_put(&w, 1, 2);
            write_pfx_simple(&w, 4, 0);
            bw_put(&w, 1, 2);
            write_pfx_simple(&w, 2, 0);
        } else {
            bw_put(&w, 0, 1);
            bw_put(&w, 0, 2);
            write_int_config(&w, 5, 5, 0, 0);
            write_int_config(&w, 5, 5, 0, 0);
            write_ans_header(&w, 5);
            write_ans_header(&w, 5);
        }
        size_t len = bw_bytes(&w);
        for (size_t cut = 1; cut < len; ++cut) emit_dec(w.d, cut, 2);
        emit_dec(w.d, len, 2);
    }
    /* Nested compressed context maps inside LZ-enabled >2 sub-decoders. */
    for (uint32_t nd = 3; nd <= 5; ++nd) {
        for (int top_mtf = 0; top_mtf <= 1; ++top_mtf) {
            for (int sub_direct = 0; sub_direct <= 1; ++sub_direct) {
                for (int sub_mtf = 0; sub_mtf <= 1; ++sub_mtf) {
                    for (int k = 0; k < 4; ++k)
                        emit_nested_cluster_case(nd, top_mtf, sub_direct,
                                                 sub_mtf, 0);
                }
            }
        }
    }
    /* Nested rejects: forbidden LZ bit, direct hole, nested compressed hole. */
    for (uint32_t nd = 3; nd <= 5; ++nd) {
        emit_nested_cluster_case(nd, 0, 0, 0, 1);
        emit_nested_cluster_case(nd, 0, 1, 0, 2);
        emit_nested_cluster_case(nd, 0, 0, 0, 3);
        emit_nested_cluster_case(nd, 1, 0, 1, 3);
    }
    return 0;
}
