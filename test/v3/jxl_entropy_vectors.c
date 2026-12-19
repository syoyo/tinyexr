/*
 * JPEG XL entropy primitive vectors for the Lean model
 * (lean/Exr/JxlEntropy.lean, lean/JxlEntropyCheck.lean).
 * Includes nanojpxl_entropy.c to call its internal parser/table routines as
 * the reference oracle; links nanojpxl_bits.c for nj_br_*.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_internal.h"
#include "nanojpxl_entropy.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t rng_state = 0x7f4a7c159e3779b9ULL;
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

typedef struct { uint8_t d[64]; size_t nbits; } bw_t;
static void bw_init(bw_t *w) { memset(w, 0, sizeof *w); }
static void bw_put(bw_t *w, uint64_t v, int n) {
    for (int i = 0; i < n; ++i) {
        if ((v >> i) & 1ULL) w->d[w->nbits / 8] |= (uint8_t)(1u << (w->nbits % 8));
        w->nbits++;
    }
}
static size_t bw_bytes(const bw_t *w) { return (w->nbits + 7) / 8; }

static void print_pfx_table(const nj_pfx_hist *h) {
    uint32_t root_n = 1u << h->root_bits;
    const nj_pfx_entry *root = nj_pfx_root(h);
    printf(" %d %u %u %d ", h->root_bits, h->root_mask, h->sub_len,
           h->single_symbol);
    for (uint32_t i = 0; i < root_n; ++i) printf("%08x", root[i].bits);
    putchar(' ');
    if (h->sub_len == 0) {
        putchar('-');
    } else {
        const nj_pfx_entry *sub = nj_pfx_sub(h);
        for (uint32_t i = 0; i < h->sub_len; ++i) printf("%08x", sub[i].bits);
    }
}

static int make_tree_lens(uint8_t *lens, int target) {
    uint8_t pool[64];
    int n = 2;
    pool[0] = pool[1] = 1;
    if (target < 2) return 0;
    while (n < target) {
        int cand[64], nc = 0;
        for (int i = 0; i < n; ++i) if (pool[i] < 15) cand[nc++] = i;
        if (nc == 0) break;
        int pick = cand[rnd32() % (unsigned)nc];
        uint8_t l = pool[pick];
        pool[pick] = (uint8_t)(l + 1);
        pool[n++] = (uint8_t)(l + 1);
    }
    for (int i = 0; i < n; ++i) lens[i] = pool[i];
    return n;
}

static void emit_build(const uint8_t *lens, size_t n) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_pfx_hist h;
    memset(&h, 0, sizeof h);
    int rc = pfx_build(&ctx, &h, lens, (uint32_t)n);
    printf("B ");
    print_hex(lens, n);
    if (rc != 0) {
        printf(" 0 0 0 0 -1 - -\n");
        return;
    }
    printf(" 1");
    print_pfx_table(&h);
    putchar('\n');
}

static void emit_read(const uint8_t *lens, size_t n, const uint8_t *stream) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_pfx_hist h;
    memset(&h, 0, sizeof h);
    if (pfx_build(&ctx, &h, lens, (uint32_t)n) != 0) return;
    nj_br br = NJ_BR_INIT(stream, 4);
    uint32_t sym = pfx_read(&h, &br);
    if (br.err) return;
    printf("R ");
    print_hex(lens, n);
    putchar(' ');
    print_hex(stream, 4);
    printf(" %u %zu\n", sym, nj_br_bits_read(&br));
}

static void emit_simple(uint32_t alphabet, const uint8_t *stream, size_t len) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_br br = NJ_BR_INIT(stream, len);
    nj_pfx_hist h;
    memset(&h, 0, sizeof h);
    int rc = pfx_parse_simple(&ctx, &br, &h, alphabet);
    if (br.err) return;
    printf("S %u ", alphabet);
    print_hex(stream, len);
    if (rc != 0) {
        printf(" 0 0 0 0 0 -1 - -\n");
        return;
    }
    printf(" 1 %zu", nj_br_bits_read(&br));
    print_pfx_table(&h);
    putchar('\n');
}

static void emit_config(const uint8_t *stream, size_t len, uint32_t log_alpha) {
    nj_br br = NJ_BR_INIT(stream, len);
    nj_int_config cfg;
    memset(&cfg, 0, sizeof cfg);
    int rc = int_config_parse(&br, &cfg, log_alpha);
    if (br.err) return;
    printf("I ");
    print_hex(stream, len);
    if (rc != 0) {
        printf(" %u 0 0 0 0 0 %zu\n", log_alpha, nj_br_bits_read(&br));
        return;
    }
    printf(" %u 1 %u %u %u %u %zu\n", log_alpha, cfg.split_exponent,
           cfg.split, cfg.msb_in_token, cfg.lsb_in_token,
           nj_br_bits_read(&br));
}

static void emit_uint(const uint8_t *stream, size_t len,
                      uint32_t split_exp, uint32_t msb, uint32_t lsb,
                      uint32_t token) {
    nj_br br = NJ_BR_INIT(stream, len);
    nj_int_config cfg;
    cfg.split_exponent = split_exp;
    cfg.split = 1u << split_exp;
    cfg.msb_in_token = msb;
    cfg.lsb_in_token = lsb;
    uint32_t v = nj_read_uint(&br, &cfg, token);
    if (br.err) return;
    printf("U ");
    print_hex(stream, len);
    printf(" %u %u %u %u %u %zu\n", split_exp, msb, lsb, token, v,
           nj_br_bits_read(&br));
}

static void bw_put_ans_u8(bw_t *w, uint32_t v) {
    if (v == 0) {
        bw_put(w, 0, 1);
        return;
    }
    int n = 0;
    while ((1u << (n + 1)) <= v && n < 7) n++;
    bw_put(w, 1, 1);
    bw_put(w, (uint32_t)n, 3);
    bw_put(w, v - (1u << n), n);
}

static void bw_put_ans_prefix(bw_t *w, uint32_t code) {
    switch (code) {
        case 10: bw_put(w, 0, 3); break;
        case 4:  bw_put(w, 1, 3); bw_put(w, 1, 1); break;
        case 0:  bw_put(w, 1, 3); bw_put(w, 0, 1); bw_put(w, 1, 1); break;
        case 11: bw_put(w, 1, 3); bw_put(w, 0, 1); bw_put(w, 0, 1); bw_put(w, 1, 1); break;
        case 13: bw_put(w, 1, 3); bw_put(w, 0, 1); bw_put(w, 0, 1); bw_put(w, 0, 1); bw_put(w, 1, 1); break;
        case 12: bw_put(w, 1, 3); bw_put(w, 0, 1); bw_put(w, 0, 1); bw_put(w, 0, 1); bw_put(w, 0, 1); break;
        case 7:  bw_put(w, 2, 3); break;
        case 1:  bw_put(w, 3, 3); bw_put(w, 1, 1); break;
        case 3:  bw_put(w, 3, 3); bw_put(w, 0, 1); break;
        case 6:  bw_put(w, 4, 3); break;
        case 8:  bw_put(w, 5, 3); break;
        case 9:  bw_put(w, 6, 3); break;
        case 2:  bw_put(w, 7, 3); bw_put(w, 1, 1); break;
        case 5:  bw_put(w, 7, 3); bw_put(w, 0, 1); break;
        default: break;
    }
}

static void print_ans_buckets(const nj_ans_hist *h) {
    if (h->nbuckets == 0) { putchar('-'); return; }
    const nj_ans_bucket *bs = nj_ans_buckets(h);
    static const char dig[] = "0123456789abcdef";
    for (uint32_t i = 0; i < h->nbuckets; ++i) {
        uint8_t b[8];
        b[0] = bs[i].alias_symbol;
        b[1] = bs[i].alias_cutoff;
        b[2] = (uint8_t)(bs[i].dist & 255u);
        b[3] = (uint8_t)(bs[i].dist >> 8);
        b[4] = (uint8_t)(bs[i].alias_offset & 255u);
        b[5] = (uint8_t)(bs[i].alias_offset >> 8);
        b[6] = (uint8_t)(bs[i].alias_dist_xor & 255u);
        b[7] = (uint8_t)(bs[i].alias_dist_xor >> 8);
        for (int k = 0; k < 8; ++k) {
            putchar(dig[b[k] >> 4]);
            putchar(dig[b[k] & 15]);
        }
    }
}

static void emit_ans_parse(const uint8_t *stream, size_t len, uint32_t log_alpha) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_br br = NJ_BR_INIT(stream, len);
    nj_ans_hist h;
    memset(&h, 0, sizeof h);
    int rc = ans_parse(&ctx, &br, &h, log_alpha);
    if (br.err) return;
    printf("N %u ", log_alpha);
    print_hex(stream, len);
    if (rc != 0) {
        printf(" 0 0 0 0 0 -\n");
        return;
    }
    printf(" 1 %zu %u %u %u ", nj_br_bits_read(&br),
           h.log_bucket_size, h.bucket_mask, h.nbuckets);
    print_ans_buckets(&h);
    putchar('\n');
    if (log_alpha <= 3) {
        for (int k = 0; k < 2; ++k) {
            uint8_t s[4];
            for (int i = 0; i < 4; ++i) s[i] = (uint8_t)rnd32();
            uint32_t state = rnd32();
            nj_br br2 = NJ_BR_INIT(s, 4);
            uint32_t st = state;
            uint32_t sym = nj_ans_read_symbol(&h, &br2, &st);
            if (br2.err) continue;
            printf("M %u %u %u ", h.log_bucket_size, h.bucket_mask, h.nbuckets);
            print_ans_buckets(&h);
            printf(" %u ", state);
            print_hex(s, 4);
            printf(" %u %u %zu\n", sym, st, nj_br_bits_read(&br2));
        }
    }
}

static void emit_ans_u8(const uint8_t *stream, size_t len) {
    nj_br br = NJ_BR_INIT(stream, len);
    uint32_t v = ans_read_u8(&br);
    if (br.err) return;
    printf("A ");
    print_hex(stream, len);
    printf(" %u %zu\n", v, nj_br_bits_read(&br));
}

static void emit_ans_prefix(const uint8_t *stream, size_t len) {
    nj_br br = NJ_BR_INIT(stream, len);
    uint32_t v = ans_read_prefix(&br);
    if (br.err) return;
    printf("P ");
    print_hex(stream, len);
    printf(" %u %zu\n", v, nj_br_bits_read(&br));
}

static uint32_t reverse_bits_c(uint32_t v, int n) {
    uint32_t r = 0;
    for (int i = 0; i < n; ++i) r = (r << 1) | ((v >> i) & 1u);
    return r;
}

typedef struct { uint32_t bits; int len; } clh_code_t;

static int build_clh_codes(const uint8_t clcl[18], clh_code_t c[18]) {
    int count[16] = {0}, max_len = 0, nz = 0, nz_sym = 0;
    for (int s = 0; s < 18; ++s) {
        if (clcl[s] > 15) return -1;
        if (clcl[s]) {
            count[clcl[s]]++;
            if (clcl[s] > max_len) max_len = clcl[s];
            nz++;
            nz_sym = s;
        }
    }
    if (nz == 0) return -1;
    for (int s = 0; s < 18; ++s) { c[s].bits = 0; c[s].len = 0; }
    if (nz == 1) {
        c[nz_sym].len = 0;
        return 0;
    }
    uint32_t next_code[17] = {0}, code = 0;
    for (int len = 1; len <= max_len; ++len) {
        next_code[len] = code;
        code = (code + (uint32_t)count[len]) << 1;
    }
    for (int s = 0; s < 18; ++s) {
        int l = clcl[s];
        if (!l) continue;
        uint32_t cv = next_code[l]++;
        c[s].bits = reverse_bits_c(cv, l);
        c[s].len = l;
    }
    return 0;
}

static void write_clcl_bits(bw_t *w, const uint8_t clcl[18], uint32_t hskip) {
    static const uint8_t order[18] = {
        1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15
    };
    uint32_t bitacc = 0;
    for (uint32_t i = hskip; i < 18; ++i) {
        uint8_t l = clcl[order[i]];
        if (l == 0) {
            bw_put(w, 0, 2);
        } else if (l == 4) {
            bw_put(w, 1, 2);
        } else if (l == 3) {
            bw_put(w, 2, 2);
        } else if (l == 2) {
            bw_put(w, 3, 2); bw_put(w, 0, 1);
        } else if (l == 1) {
            bw_put(w, 3, 2); bw_put(w, 1, 1); bw_put(w, 0, 1);
        } else if (l == 5) {
            bw_put(w, 3, 2); bw_put(w, 1, 1); bw_put(w, 1, 1);
        }
        if (l) {
            bitacc += 32u >> l;
            if (bitacc == 32) break;
        }
    }
}

typedef struct { uint8_t sym; uint8_t rv; } clh_event_t;

static int write_complex_header(bw_t *w, const uint8_t clcl[18], uint32_t hskip,
                                const clh_event_t *ev, int nev, uint32_t alpha) {
    bw_put(w, hskip, 2);
    clh_code_t codes[18];
    if (build_clh_codes(clcl, codes) != 0) return 0;
    write_clcl_bits(w, clcl, hskip);
    uint32_t bitacc = 0, repeat_count = 0, last_repeat_count = 0;
    uint32_t prev_sym = 8, last_nonzero_sym = 8, repeat_sym = 0;
    int ei = 0;
    for (uint32_t i = 0; i < alpha; ++i) {
        uint32_t li = 0;
        if (repeat_count > 0) {
            li = repeat_sym;
            repeat_count--;
        } else {
            if (ei >= nev) return 0;
            uint32_t sym = ev[ei].sym;
            if (sym > 17) return 0;
            if (codes[sym].len > 0) bw_put(w, codes[sym].bits, codes[sym].len);
            if (sym == 16) {
                repeat_count = ev[ei].rv + 3;
                if (prev_sym == 16) {
                    repeat_count += last_repeat_count * 3 - 8;
                    last_repeat_count += repeat_count;
                } else last_repeat_count = repeat_count;
                repeat_sym = last_nonzero_sym;
                li = repeat_sym;
                repeat_count--;
            } else if (sym == 17) {
                repeat_count = ev[ei].rv + 3;
                if (prev_sym == 17) {
                    repeat_count += last_repeat_count * 7 - 16;
                    last_repeat_count += repeat_count;
                } else last_repeat_count = repeat_count;
                repeat_sym = 0;
                li = 0;
                repeat_count--;
            } else {
                li = sym;
                if (sym <= 15 && sym != 0) last_nonzero_sym = sym;
            }
            prev_sym = sym;
            ei++;
        }
        if (li != 0) {
            uint32_t shift = li >= 15 ? 0 : (15 - li);
            bitacc += 1u << shift;
            if (bitacc > 32768) return 0;
            if (bitacc == 32768 && repeat_count == 0) return 1;
        }
    }
    return bitacc == 32768 && repeat_count == 0;
}

static void emit_q(uint32_t alpha, const uint8_t *stream, size_t len) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_br br = NJ_BR_INIT(stream, len);
    nj_pfx_hist h;
    memset(&h, 0, sizeof h);
    int rc = pfx_parse(&ctx, &br, &h, alpha);
    if (br.err) return;
    printf("Q %u ", alpha);
    print_hex(stream, len);
    if (rc != 0) {
        printf(" 0 0 0 0 0 -1 - -\n");
        return;
    }
    printf(" 1 %zu", nj_br_bits_read(&br));
    print_pfx_table(&h);
    putchar('\n');
}

int main(void) {
    uint8_t stream[64];

    /* Integer config parsing: valid bitstreams plus boundary encodings. */
    for (int it = 0; it < 180; ++it) {
        uint32_t log_alpha = 1 + (rnd32() % 15u);
        size_t len = 2 + (rnd32() % 4u);
        for (size_t i = 0; i < len; ++i) stream[i] = (uint8_t)rnd32();
        emit_config(stream, len, log_alpha);
    }
    for (uint32_t log_alpha = 0; log_alpha <= 15; ++log_alpha) {
        bw_t w;
        bw_init(&w);
        int sb = (int)nj_bitlen(log_alpha);
        bw_put(&w, log_alpha == 0 ? 0 : (rnd32() & ((1u << sb) - 1u)), sb);
        size_t len = bw_bytes(&w); if (len == 0) len = 1;
        emit_config(w.d, len, log_alpha);
    }
    /* Explicit configs with sub-token fields. */
    for (int it = 0; it < 120; ++it) {
        uint32_t log_alpha = 5 + (rnd32() % 11u);
        uint32_t split = rnd32() % (log_alpha + 1u);
        uint32_t msb = 0, lsb = 0;
        if (split != log_alpha) {
            msb = rnd32() % (split + 1u);
            uint32_t rem = split - msb;
            lsb = rem ? rnd32() % (rem + 1u) : 0;
        }
        bw_t w; bw_init(&w);
        int sb = (int)nj_bitlen(log_alpha);
        bw_put(&w, split, sb);
        if (split != log_alpha) {
            int mb = (int)nj_bitlen(split);
            bw_put(&w, msb, mb);
            int lb = (int)nj_bitlen(split - msb);
            bw_put(&w, lsb, lb);
        }
        size_t len = bw_bytes(&w); if (len == 0) len = 1;
        for (size_t i = len; i < 4; ++i) w.d[i] = (uint8_t)rnd32();
        emit_config(w.d, 4, log_alpha);
    }

    /* Clustered integer expansion. */
    for (int it = 0; it < 300; ++it) {
        uint32_t split_exp = rnd32() % 16u;
        uint32_t msb = 0, lsb = 0;
        uint32_t base = split_exp ? (rnd32() % (split_exp + 1u)) : 0;
        msb = base;
        lsb = split_exp > msb ? rnd32() % (split_exp - msb + 1u) : 0;
        /* occasionally exercise invalid-looking but C-accepted configs */
        if ((rnd32() % 8u) == 0) {
            msb = rnd32() % 8u;
            lsb = rnd32() % 8u;
        }
        for (size_t i = 0; i < 8; ++i) stream[i] = (uint8_t)rnd32();
        uint32_t token = rnd32() & 0x7fffu;
        if ((rnd32() % 4u) == 0) token = (1u << split_exp) + (rnd32() & ((1u << (split_exp + 1)) - 1u));
        emit_uint(stream, 8, split_exp, msb, lsb, token);
    }

    /* Prefix tables: handcrafted, random valid trees, sparse alphabets,
       invalid lengths. */
    {
        static const uint8_t t1[] = {1,1};
        static const uint8_t t2[] = {2,2,2,2};
        static const uint8_t t3[] = {1,2,3,3};
        static const uint8_t t4[] = {3,3,3,3,3,3,3,3};
        static const uint8_t t5[] = {1,2,4,4,4,4};
        static const uint8_t t6[] = {2,2,3,3,3,4,4};
        static const uint8_t t7[] = {0,3,1,4,4,2,5,5,5,5,0,0};
        emit_build(t1, sizeof t1);
        emit_build(t2, sizeof t2);
        emit_build(t3, sizeof t3);
        emit_build(t4, sizeof t4);
        emit_build(t5, sizeof t5);
        emit_build(t6, sizeof t6);
        emit_build(t7, sizeof t7);
    }
    for (int it = 0; it < 50; ++it) {
        uint8_t lens[40];
        memset(lens, 0, sizeof lens);
        int target = 2 + (int)(rnd32() % 24u);
        uint8_t pool[40];
        int m = make_tree_lens(pool, target);
        int alpha = m + (int)(rnd32() % 8u);
        for (int i = 0; i < m; ++i) {
            int at = (int)(rnd32() % (unsigned)alpha);
            while (lens[at] != 0) at = (at + 1) % alpha;
            lens[at] = pool[i];
        }
        emit_build(lens, (size_t)alpha);
        for (int k = 0; k < 3; ++k) {
            for (size_t i = 0; i < 4; ++i) stream[i] = (uint8_t)rnd32();
            emit_read(lens, (size_t)alpha, stream);
        }
    }
    for (int it = 0; it < 60; ++it) {
        uint8_t lens[16];
        size_t n = 1 + (rnd32() % 12u);
        for (size_t i = 0; i < n; ++i) lens[i] = (uint8_t)(rnd32() % 16u);
        emit_build(lens, n);
    }
    for (int it = 0; it < 8; ++it) {
        uint8_t lens[8];
        for (int i = 0; i < 8; ++i) lens[i] = (uint8_t)(8 + (rnd32() % 20u));
        emit_build(lens, 8);
    }

    /* Simple prefix-code header parsing: valid crafted headers and random
       streams with assorted alphabet sizes. */
    {
        static const uint32_t alphas[] = {2, 4, 8, 17, 32, 64};
        for (size_t ai = 0; ai < sizeof alphas / sizeof alphas[0]; ++ai) {
            uint32_t alpha = alphas[ai];
            int abits = (int)nj_bitlen(alpha - 1);
            for (int nsym = 1; nsym <= 4; ++nsym) {
                for (int it = 0; it < 4; ++it) {
                    bw_t w; bw_init(&w);
                    bw_put(&w, (uint32_t)(nsym - 1), 2);
                    uint32_t chosen[4];
                    for (int k = 0; k < nsym; ++k) {
                        uint32_t s = rnd32() % alpha;
                        int dup = 0;
                        for (int j = 0; j < k; ++j) if (chosen[j] == s) dup = 1;
                        if (!dup || (it & 1)) chosen[k] = s;
                        else {
                            s = (s + 1u) % alpha;
                            chosen[k] = s;
                        }
                        bw_put(&w, chosen[k], abits);
                    }
                    if (nsym == 4) bw_put(&w, rnd32() & 1u, 1);
                    size_t len = bw_bytes(&w);
                    for (size_t i = len; i < 8; ++i) w.d[i] = 0;
                    if (len < 1) len = 1;
                    emit_simple(alpha, w.d, 8);
                }
            }
        }
        for (int it = 0; it < 160; ++it) {
            uint32_t alpha = 2 + (rnd32() % 63u);
            for (size_t i = 0; i < 8; ++i) stream[i] = (uint8_t)rnd32();
            emit_simple(alpha, stream, 8);
        }
    }

    /* ANS primitive helpers: ans_read_u8 / ans_read_prefix. */
    for (int it = 0; it < 140; ++it) {
        for (size_t i = 0; i < 4; ++i) stream[i] = (uint8_t)rnd32();
        emit_ans_u8(stream, 4);
    }
    for (int v = 0; v < 256; ++v) {
        if (v > 32 && (v % 7) != 0) continue;
        bw_t w; bw_init(&w);
        bw_put_ans_u8(&w, (uint32_t)v);
        size_t len = bw_bytes(&w); if (len == 0) len = 1;
        int fit = (int)w.nbits <= 32;
        if (fit) emit_ans_u8(w.d, 4);
    }
    for (int it = 0; it < 160; ++it) {
        for (size_t i = 0; i < 4; ++i) stream[i] = (uint8_t)rnd32();
        emit_ans_prefix(stream, 4);
    }
    for (int code = 0; code <= 13; ++code) {
        bw_t w; bw_init(&w);
        bw_put_ans_prefix(&w, (uint32_t)code);
        int fit = (int)w.nbits <= 32;
        if (fit) emit_ans_prefix(w.d, 4);
    }

    /* ANS distribution headers: crafted valid branch cases plus random and
       complex-header vectors. */
    for (int it = 0; it < 40; ++it) {
        uint32_t log_alpha = 1 + (rnd32() % 8u);
        uint32_t ts = 1u << log_alpha;
        for (int kind = 0; kind < 3; ++kind) {
            bw_t w; bw_init(&w);
            if (kind == 0) {
                uint32_t v0 = rnd32() % ts;
                uint32_t v1 = rnd32() % ts;
                if (v0 == v1) v1 = (v1 + 1) % ts;
                bw_put(&w, 1, 1); bw_put(&w, 1, 1);
                bw_put_ans_u8(&w, v0); bw_put_ans_u8(&w, v1);
                bw_put(&w, rnd32() & 0xfffu, 12);
            } else if (kind == 1) {
                bw_put(&w, 1, 1); bw_put(&w, 0, 1);
                bw_put_ans_u8(&w, rnd32() % ts);
            } else {
                bw_put(&w, 0, 1); bw_put(&w, 1, 1);
                bw_put_ans_u8(&w, rnd32() % ts);
            }
            emit_ans_parse(w.d, 8, log_alpha);
        }
    }
    for (int it = 0; it < 140; ++it) {
        uint32_t log_alpha = rnd32() % 9u;
        size_t len = 2 + (rnd32() % 6u);
        for (size_t i = 0; i < len; ++i) stream[i] = (uint8_t)rnd32();
        emit_ans_parse(stream, len, log_alpha);
    }
    /* Crafted complex distribution headers (no repeat markers). */
    for (int it = 0; it < 160; ++it) {
        uint32_t log_alpha = 2 + (rnd32() % 5u);
        uint32_t ts = 1u << log_alpha;
        uint32_t alpha = 3 + (rnd32() % (ts - 2u));
        uint32_t lens[] = {0, 1, 2, 3};
        uint32_t len = lens[rnd32() % 4u];
        uint32_t shift = (len == 0) ? 0 : (len == 1 ? 1 : (len == 2 ? 3 : 7));
        uint8_t codes[40];
        for (uint32_t i = 0; i < alpha; ++i) {
            uint32_t r = rnd32() % 10u;
            codes[i] = (uint8_t)(r < 5 ? r : (r < 8 ? (uint32_t)(r - 3) : (uint32_t)(r - 5)));
            if (codes[i] > 8) codes[i] = 8;
        }
        /* choose omit position = first maximum code */
        uint32_t maxc = 0, op = 0;
        for (uint32_t i = 0; i < alpha; ++i) {
            if (codes[i] > maxc || i == 0) {
                if (i == 0 || codes[i] > maxc) { maxc = codes[i]; op = i; }
            }
        }
        uint8_t extra[40];
        uint8_t ebits[40];
        uint32_t acc = 0;
        int ok = 1;
        for (uint32_t i = 0; i < alpha; ++i) {
            uint32_t c = codes[i];
            extra[i] = 0; ebits[i] = 0;
            if (i == op) continue;
            if (c == 0) continue;
            if (c == 1) { acc += 1; continue; }
            uint32_t zeros = c - 1;
            uint32_t half = (12 - zeros) / 2u;
            int bc = (int)shift - (int)half;
            if (bc < 0) bc = 0;
            if (bc > (int)zeros) bc = (int)zeros;
            ebits[i] = (uint8_t)bc;
            uint32_t ex = (bc ? (rnd32() & ((1u << bc) - 1u)) : 0);
            extra[i] = (uint8_t)ex;
            uint32_t val = (1u << zeros) + (ex << (zeros - (uint32_t)bc));
            acc += val;
            if (acc > 4096) { ok = 0; break; }
        }
        if (!ok) continue;
        bw_t w; bw_init(&w);
        bw_put(&w, 0, 1); bw_put(&w, 0, 1);
        for (uint32_t i = 0; i < len; ++i) bw_put(&w, 1, 1);
        if (len < 3) bw_put(&w, 0, 1);
        if (len) {
            uint32_t base = (1u << len) - 1u;
            bw_put(&w, shift - base, (int)len);
        }
        bw_put_ans_u8(&w, alpha - 3);
        for (uint32_t i = 0; i < alpha; ++i) bw_put_ans_prefix(&w, codes[i]);
        for (uint32_t i = 0; i < alpha; ++i) {
            if (i == op) continue;
            if (codes[i] > 1 && ebits[i]) bw_put(&w, extra[i], ebits[i]);
        }
        size_t blen = bw_bytes(&w);
        if (blen < 1) blen = 1;
        if (blen > 48) continue;
        emit_ans_parse(w.d, blen, log_alpha);
    }
    /* Crafted complex headers with a repeat marker (code 13). */
    for (int it = 0; it < 40; ++it) {
        uint32_t log_alpha = 3 + (rnd32() % 2u); /* table 8 or 16 */
        uint32_t ts = 1u << log_alpha;
        uint32_t alpha = 8 + (rnd32() % (ts - 7u));
        if (alpha > ts) alpha = ts;
        uint32_t lens[] = {0, 1, 2, 3};
        uint32_t len = lens[rnd32() % 4u];
        uint32_t shift = (len == 0) ? 0 : (len == 1 ? 1 : (len == 2 ? 3 : 7));
        uint32_t rcVal = rnd32() % 3u;
        uint32_t repeat_count = rcVal + 4;
        if (1 + repeat_count + 2 >= alpha) continue;
        uint32_t after = 1 + repeat_count;
        uint8_t codes[40];
        for (uint32_t i = 0; i < alpha; ++i) codes[i] = 0;
        codes[0] = 1;
        codes[1] = 13; /* marker; positions 2..after-1 are skipped */
        uint32_t maxc = codes[0], op = 0;
        for (uint32_t i = after; i < alpha; ++i) {
            uint32_t r = rnd32() % 10u;
            uint32_t c = (r < 6 ? r : (r < 8 ? r - 4 : r - 6));
            if (c > 8) c = 8;
            codes[i] = (uint8_t)c;
            if (codes[i] > maxc) { maxc = codes[i]; op = i; }
        }
        if (op == 0) continue; /* avoid omit immediately before marker */
        uint8_t extra[40], ebits[40];
        for (uint32_t i = 0; i < alpha; ++i) { extra[i] = 0; ebits[i] = 0; }
        uint32_t acc = 0;
        for (uint32_t i = 0; i < after; ++i) acc += 1; /* prev_dist = 1 */
        int ok = 1;
        for (uint32_t i = after; i < alpha; ++i) {
            uint32_t c = codes[i];
            if (i == op) continue;
            if (c == 0) continue;
            if (c == 1) { acc += 1; continue; }
            uint32_t zeros = c - 1;
            uint32_t half = (12 - zeros) / 2u;
            int bc = (int)shift - (int)half;
            if (bc < 0) bc = 0;
            if (bc > (int)zeros) bc = (int)zeros;
            ebits[i] = (uint8_t)bc;
            uint32_t ex = (bc ? (rnd32() & ((1u << bc) - 1u)) : 0);
            extra[i] = (uint8_t)ex;
            uint32_t val = (1u << zeros) + (ex << (zeros - (uint32_t)bc));
            acc += val;
            if (acc > 4096) { ok = 0; break; }
        }
        if (!ok) continue;
        bw_t w; bw_init(&w);
        bw_put(&w, 0, 1); bw_put(&w, 0, 1);
        for (uint32_t i = 0; i < len; ++i) bw_put(&w, 1, 1);
        if (len < 3) bw_put(&w, 0, 1);
        if (len) bw_put(&w, shift - ((1u << len) - 1u), (int)len);
        bw_put_ans_u8(&w, alpha - 3);
        bw_put_ans_prefix(&w, 1);
        bw_put_ans_prefix(&w, 13);
        bw_put_ans_u8(&w, rcVal);
        for (uint32_t i = after; i < alpha; ++i) bw_put_ans_prefix(&w, codes[i]);
        for (uint32_t i = after; i < alpha; ++i) {
            if (i == op) continue;
            if (codes[i] > 1 && ebits[i]) bw_put(&w, extra[i], ebits[i]);
        }
        size_t blen = bw_bytes(&w);
        if (blen < 1) blen = 1;
        if (blen > 48) continue;
        emit_ans_parse(w.d, blen, log_alpha);
    }
    /* Full pfx_parse: complex prefix-code headers. */
    {
        /* Single-symbol clh: clcl[1] = 1, all other lengths 0. */
        uint8_t clcl[18]; memset(clcl, 0, sizeof clcl); clcl[1] = 1;
        static const uint32_t alphas[] = {2, 5, 17};
        for (size_t ai = 0; ai < 3; ++ai) {
            bw_t w; bw_init(&w);
            bw_put(&w, 0, 2); /* hskip */
            write_clcl_bits(&w, clcl, 0);
            size_t len = bw_bytes(&w); if (len < 1) len = 1;
            emit_q(alphas[ai], w.d, len);
        }
        /* Rich clh: symbols {0..5,16,17} all length 3. */
        uint8_t rich[18]; memset(rich, 0, sizeof rich);
        for (int s = 0; s <= 5; ++s) rich[s] = 3;
        rich[16] = 3; rich[17] = 3;
        {
            static const uint8_t t1[] = {2,2,2,2};
            static const uint8_t t2[] = {1,2,3,3};
            static const uint8_t t3[] = {1,2,4,4,4,4};
            static const uint8_t t4[] = {2,2,3,3,3,4,4};
            static const uint8_t t5[] = {3,3,3,3,3,3,3,3};
            static const uint8_t t6[] = {1,2,3,4,4};
            const uint8_t *ts[] = {t1,t2,t3,t4,t5,t6};
            static const int tn[] = {4,4,6,7,8,5};
            for (int k = 0; k < 6; ++k) {
                clh_event_t ev[16];
                for (int i = 0; i < tn[k]; ++i) { ev[i].sym = ts[k][i]; ev[i].rv = 0; }
                for (uint32_t extra = 0; extra < 3; ++extra) {
                    bw_t w; bw_init(&w);
                    int ok = write_complex_header(&w, rich, 0, ev, tn[k], (uint32_t)tn[k] + extra);
                    if (!ok) continue;
                    size_t len = bw_bytes(&w); if (len < 1) len = 1;
                    emit_q((uint32_t)tn[k] + extra, w.d, len);
                }
            }
        }
        /* Repeat token 17 (zero run). */
        {
            clh_event_t ev[8] = {{1,0},{17,0},{1,0}};
            bw_t w; bw_init(&w);
            int ok = write_complex_header(&w, rich, 0, ev, 3, 5);
            if (!ok) fprintf(stderr, "repeat17 craft failed\n");
            else emit_q(5, w.d, bw_bytes(&w));
        }
        /* Repeat token 16 (previous non-zero length). */
        {
            clh_event_t ev[8] = {{2,0},{16,0}};
            bw_t w; bw_init(&w);
            int ok = write_complex_header(&w, rich, 0, ev, 2, 4);
            if (!ok) fprintf(stderr, "repeat16 craft failed\n");
            else emit_q(4, w.d, bw_bytes(&w));
        }
        /* Random Q streams with mixed alphabet sizes. */
        for (int it = 0; it < 180; ++it) {
            uint32_t alpha = 1 + (rnd32() % 48u);
            size_t len = 2 + (rnd32() % 8u);
            for (size_t i = 0; i < len; ++i) stream[i] = (uint8_t)rnd32();
            emit_q(alpha, stream, len);
        }
        /* Truncations of a valid complex header. */
        {
            clh_event_t ev[8] = {{2,0},{2,0},{2,0},{2,0}};
            bw_t w; bw_init(&w);
            if (write_complex_header(&w, rich, 0, ev, 4, 4)) {
                size_t len = bw_bytes(&w);
                for (size_t cut = 2; cut < len; ++cut)
                    if (cut % 2 == 0) emit_q(4, w.d, cut);
            }
        }
    }
    return 0;
}
