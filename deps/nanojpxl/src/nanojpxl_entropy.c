/*
 * nanojpxl - entropy decoding.
 *
 * Cut from jxldec (https://github.com/kjk/jxldec, commit 664a760), which is
 * MIT licensed and ports jxl-oxide; see LICENSE. Allocation goes to the
 * caller's workspace.
 *
 * Copyright (c) 2026 Krzysztof Kowalczyk (jxldec)
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: MIT
 */
#include "nanojpxl_internal.h"

NJ_ALLOC_FNS(pfx_entry, nj_pfx_entry)
NJ_ALLOC_FNS(ans_bucket, nj_ans_bucket)
NJ_ALLOC_FNS(int_config, nj_int_config)
NJ_ALLOC_FNS(pfx_hist, nj_pfx_hist)
NJ_ALLOC_FNS(ans_hist, nj_ans_hist)

uint32_t nj_bitlen(uint32_t x) {
    uint32_t n = 0;
    while (x) {
        n++;
        x >>= 1;
    }
    return n;
}

#define NJ_PFX_MAX_BITS 15
#define NJ_PFX_ROOT_BITS 8

static uint32_t pfx_entry(uint32_t sym, uint32_t len, uint32_t nested) {
    return sym | (len << 16) | (nested << 24);
}

static uint32_t reverse_bits(uint32_t v, int n) {
    uint32_t r = 0;
    int i;
    for (i = 0; i < n; i++) {
        r = (r << 1) | ((v >> i) & 1);
    }
    return r;
}

static void pfx_single_into(nj_pfx_hist *h, uint16_t sym) {
    h->root_bits = 0;
    h->root_mask = 0;
    h->single_symbol = (int)sym;
    nj_pfx_root(h)[0].bits = pfx_entry(sym, 0, 0);
    h->sub = NULL;
    h->sub_len = 0;
}

static int pfx_single(nj_ctx *ctx, nj_pfx_hist *h, uint16_t sym) {
    h->root = nj_alloc_pfx_entry(ctx, 1);
    if (!h->root) return -1;
    pfx_single_into(h, sym);
    return 0;
}

static int pfx_build(nj_ctx *ctx, nj_pfx_hist *h,
                     const uint8_t *__counted_by(n) lens, uint32_t n) {
    uint32_t count[NJ_PFX_MAX_BITS + 1];
    uint32_t next_code[NJ_PFX_MAX_BITS + 2];
    uint32_t sub_off[1 << NJ_PFX_ROOT_BITS];
    uint8_t sub_maxlen[1 << NJ_PFX_ROOT_BITS];
    uint32_t total = 0, sub_total = 0;
    uint32_t code, i, sym;
    int len, max_len = 0, root_bits;
    uint32_t root_size, root_mask;
    nj_pfx_entry *root, *sub;

    nj_zero_u32(count, NJ_PFX_MAX_BITS + 1);
    for (sym = 0; sym < n; sym++) {
        if (lens[sym] > NJ_PFX_MAX_BITS) return -1;
        if (lens[sym]) {
            count[lens[sym]]++;
            if (lens[sym] > max_len) max_len = lens[sym];
        }
    }
    if (max_len == 0) return -1;

    for (len = 1; len <= max_len; len++) total += count[len] << (NJ_PFX_MAX_BITS - len);
    if (total != (1u << NJ_PFX_MAX_BITS)) return -1;

    code = 0;
    for (len = 1; len <= max_len; len++) {
        next_code[len] = code;
        code = (code + count[len]) << 1;
    }

    root_bits = max_len < NJ_PFX_ROOT_BITS ? max_len : NJ_PFX_ROOT_BITS;
    root_size = 1u << root_bits;
    root_mask = root_size - 1;

    nj_zero_u8(sub_maxlen, 1 << NJ_PFX_ROOT_BITS);
    {
        uint32_t nc[NJ_PFX_MAX_BITS + 2];
        nj_copy_u32(nc, next_code, NJ_PFX_MAX_BITS + 2);
        for (len = 1; len <= max_len; len++) {
            for (sym = 0; sym < n; sym++) {
                uint32_t rev, prefix;
                if (lens[sym] != len) continue;
                rev = reverse_bits(nc[len]++, len);
                if (len <= root_bits) continue;
                prefix = rev & root_mask;
                if ((uint32_t)len > sub_maxlen[prefix]) sub_maxlen[prefix] = (uint8_t)len;
            }
        }
    }
    for (i = 0; i < root_size; i++) {
        sub_off[i] = sub_total;
        if (sub_maxlen[i]) sub_total += 1u << (sub_maxlen[i] - root_bits);
    }

    h->root = nj_alloc_pfx_entry(ctx, root_size);
    if (!h->root) return -1;
    if (sub_total) {
        h->sub = nj_alloc_pfx_entry(ctx, sub_total);
        if (!h->sub) return -1;
    }
    h->sub_len = sub_total;
    h->root_bits = root_bits;
    h->root_mask = root_mask;
    h->single_symbol = -1;
    root = nj_pfx_root(h);
    sub = nj_pfx_sub(h);

    for (i = 0; i < root_size; i++) {
        if (!sub_maxlen[i]) continue;
        root[i].bits = pfx_entry(
            sub_off[i], (1u << (sub_maxlen[i] - root_bits)) - 1, 1);
    }

    for (len = 1; len <= max_len; len++) {
        for (sym = 0; sym < n; sym++) {
            uint32_t rev, k, step;
            if (lens[sym] != len) continue;
            rev = reverse_bits(next_code[len]++, len);
            if (len <= root_bits) {
                step = 1u << len;
                for (k = rev; k < root_size; k += step) {
                    root[k].bits = pfx_entry(sym, (uint32_t)len, 0);
                }
            } else {
                uint32_t prefix = rev & root_mask;
                uint32_t hi = rev >> root_bits;
                uint32_t sub_size = 1u << (sub_maxlen[prefix] - root_bits);
                step = 1u << (len - root_bits);
                for (k = hi; k < sub_size; k += step) {
                    nj_pfx_entry *e = &sub[sub_off[prefix] + k];
                    e->bits = pfx_entry(sym, (uint32_t)len, 0);
                }
            }
        }
    }
    return 0;
}

static NJ_INLINE_HINT uint32_t pfx_read(const nj_pfx_hist *h, nj_br *br) {
    uint32_t peeked = nj_br_peek(br, NJ_PFX_MAX_BITS);
    uint32_t e = nj_pfx_root(h)[peeked & h->root_mask].bits;
    if (e >> 24) {
        uint32_t sym = e & 0xffff;
        uint32_t mask = (e >> 16) & 0xff;
        e = nj_pfx_sub(h)[sym + ((peeked >> h->root_bits) & mask)].bits;
    }
    nj_br_consume(br, (int)((e >> 16) & 0xff));
    return e & 0xffff;
}

static int pfx_parse_simple(nj_ctx *ctx, nj_br *br, nj_pfx_hist *h,
                            uint32_t alphabet_size) {
    int alphabet_bits = (int)nj_bitlen(alphabet_size - 1);
    uint32_t nsym = nj_br_read(br, 2) + 1;
    uint32_t syms[4];
    uint8_t code_len[4];
    nj_buf_u8 lb;
    uint8_t *lens;
    uint32_t i;

    if (nsym == 1) {
        uint32_t s = nj_br_read(br, alphabet_bits);
        if (s >= alphabet_size) return -1;
        return pfx_single(ctx, h, (uint16_t)s);
    }
    for (i = 0; i < nsym; i++) syms[i] = nj_br_read(br, alphabet_bits);
    if (nsym == 2) {
        code_len[0] = 1; code_len[1] = 1;
    } else if (nsym == 3) {
        code_len[0] = 1; code_len[1] = 2; code_len[2] = 2;
    } else {
        int tree_selector = nj_br_bool(br);
        if (tree_selector) {
            code_len[0] = 1; code_len[1] = 2; code_len[2] = 3; code_len[3] = 3;
        } else {
            code_len[0] = 2; code_len[1] = 2; code_len[2] = 2; code_len[3] = 2;
        }
    }
    if (nj_buf_alloc_u8(ctx, &lb, alphabet_size) != 0) return -1;
    lens = nj_u8s(&lb);
    for (i = 0; i < nsym; i++) {
        if (syms[i] >= alphabet_size) return -1;
        lens[syms[i]] = code_len[i];
    }
    return pfx_build(ctx, h, lens, alphabet_size);
}

static const uint8_t pfx_code_length_order[18] = {
    1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15
};

static int pfx_parse_complex(nj_ctx *ctx, nj_br *br, nj_pfx_hist *h,
                             uint32_t alphabet_size, uint32_t hskip) {
    uint8_t clcl[18];
    nj_pfx_entry cl_root[1 << NJ_PFX_ROOT_BITS];
    nj_pfx_hist clh;
    nj_buf_u8 lb;
    uint8_t *lens;
    uint32_t bitacc = 0;
    int nonzero_count = 0, nonzero_sym = 0;
    uint32_t i;
    uint32_t repeat_count = 0;
    uint8_t repeat_sym = 0, prev_sym = 8, last_nonzero_sym = 8;
    uint32_t last_repeat_count = 0;

    nj_zero_u8(clcl, 18);
    clh.sub = NULL;
    clh.root_bits = 0;
    clh.root_mask = 0;
    clh.sub_len = 0;
    clh.single_symbol = 0;
    clh.root = cl_root;

    for (i = hskip; i < 18; i++) {
        uint32_t idx = pfx_code_length_order[i];
        uint32_t base = nj_br_u32(br, 0, 0, 4, 0, 3, 0, 8, 0);
        uint32_t len;
        if (base == 8) {
            if (nj_br_bool(br)) {
                len = nj_br_bool(br) ? 5 : 1;
            } else {
                len = 2;
            }
        } else {
            len = base;
        }
        clcl[idx] = (uint8_t)len;
        if (len != 0) {
            nonzero_count++;
            nonzero_sym = (int)idx;
            bitacc += 32u >> len;
            if (bitacc == 32) break;
            if (bitacc > 32) return -1;
        }
    }

    if (nonzero_count == 1) {
        pfx_single_into(&clh, (uint16_t)nonzero_sym);
    } else if (bitacc != 32) {
        return -1;
    } else {

        uint32_t count[NJ_PFX_MAX_BITS + 1];
        int len, max_len = 0;
        uint32_t next_code[NJ_PFX_MAX_BITS + 2], code = 0, sym, k, step;
        nj_zero_u32(count, NJ_PFX_MAX_BITS + 1);
        for (sym = 0; sym < 18; sym++) {
            if (clcl[sym]) {
                count[clcl[sym]]++;
                if (clcl[sym] > max_len) max_len = clcl[sym];
            }
        }
        for (len = 1; len <= max_len; len++) {
            next_code[len] = code;
            code = (code + count[len]) << 1;
        }
        clh.root_bits = max_len;
        clh.root_mask = (1u << max_len) - 1;
        clh.single_symbol = -1;
        clh.sub = NULL;
        for (k = 0; k < (1u << max_len); k++) cl_root[k].bits = 0;
        for (len = 1; len <= max_len; len++) {
            for (sym = 0; sym < 18; sym++) {
                uint32_t rev;
                if (clcl[sym] != len) continue;
                rev = reverse_bits(next_code[len]++, len);
                step = 1u << len;
                for (k = rev; k < (1u << max_len); k += step) {
                    cl_root[k].bits = pfx_entry(sym, (uint32_t)len, 0);
                }
            }
        }
    }

    if (nj_buf_alloc_u8(ctx, &lb, alphabet_size) != 0) return -1;
    lens = nj_u8s(&lb);

    bitacc = 0;
    for (i = 0; i < alphabet_size; i++) {
        if (repeat_count > 0) {
            lens[i] = repeat_sym;
            repeat_count--;
        } else {
            uint32_t sym = pfx_read(&clh, br);
            if (br->err) return -1;
            if (sym == 0) {

            } else if (sym <= 15) {
                lens[i] = (uint8_t)sym;
                last_nonzero_sym = (uint8_t)sym;
            } else if (sym == 16) {
                repeat_count = nj_br_read(br, 2) + 3;
                if (prev_sym == 16) {
                    repeat_count += last_repeat_count * 3 - 8;
                    last_repeat_count += repeat_count;
                } else {
                    last_repeat_count = repeat_count;
                }
                repeat_sym = last_nonzero_sym;
                lens[i] = repeat_sym;
                repeat_count--;
            } else {
                repeat_count = nj_br_read(br, 3) + 3;
                if (prev_sym == 17) {
                    repeat_count += last_repeat_count * 7 - 16;
                    last_repeat_count += repeat_count;
                } else {
                    last_repeat_count = repeat_count;
                }
                repeat_sym = 0;
                lens[i] = repeat_sym;
                repeat_count--;
            }
            prev_sym = (uint8_t)sym;
        }
        if (lens[i] != 0) {
            uint32_t shift = lens[i] >= NJ_PFX_MAX_BITS ? 0 : (NJ_PFX_MAX_BITS - lens[i]);
            bitacc += 1u << shift;
            if (bitacc > (1u << NJ_PFX_MAX_BITS)) return -1;
            if (bitacc == (1u << NJ_PFX_MAX_BITS) && repeat_count == 0) break;
        }
    }
    if (bitacc != (1u << NJ_PFX_MAX_BITS) || repeat_count > 0) return -1;
    return pfx_build(ctx, h, lens, alphabet_size);
}

static int pfx_parse(nj_ctx *ctx, nj_br *br, nj_pfx_hist *h,
                     uint32_t alphabet_size) {
    uint32_t hskip;

    h->root = NULL;
    h->sub = NULL;
    h->sub_len = 0;
    h->single_symbol = -1;

    if (alphabet_size == 1) return pfx_single(ctx, h, 0);
    if (alphabet_size > (1u << NJ_PFX_MAX_BITS)) return -1;

    hskip = nj_br_read(br, 2);
    if (hskip == 1) return pfx_parse_simple(ctx, br, h, alphabet_size);
    return pfx_parse_complex(ctx, br, h, alphabet_size, hskip);
}

#define NJ_ANS_LOG_TAB_SIZE 12
#define NJ_ANS_TAB_SIZE (1 << NJ_ANS_LOG_TAB_SIZE)
#define NJ_ANS_SIGNATURE 0x130000
#define NJ_ANS_MAX_TABLE 256
#define NJ_ANS_MAX_REPEATS (NJ_ANS_MAX_TABLE / 4)

static uint32_t ans_read_u8(nj_br *br) {
    if (nj_br_bool(br)) {
        int n = (int)nj_br_read(br, 3);
        return (1u << n) + nj_br_read(br, n);
    }
    return 0;
}

static uint16_t ans_read_prefix(nj_br *br) {
    switch (nj_br_read(br, 3)) {
        case 0: return 10;
        case 1: {
            static const uint16_t vals[4] = {4, 0, 11, 13};
            int i;
            for (i = 0; i < 4; i++) {
                if (nj_br_bool(br)) return vals[i];
            }
            return 12;
        }
        case 2: return 7;
        case 3: return nj_br_bool(br) ? 1 : 3;
        case 4: return 6;
        case 5: return 8;
        case 6: return 9;
        default: return nj_br_bool(br) ? 2 : 5;
    }
}

static int ans_parse(nj_ctx *ctx, nj_br *br, nj_ans_hist *h,
                     uint32_t log_alphabet_size) {
    uint32_t table_size = 1u << log_alphabet_size;
    uint32_t log_bucket_size = NJ_ANS_LOG_TAB_SIZE - log_alphabet_size;
    uint32_t bucket_size = 1u << log_bucket_size;
    uint16_t dist[NJ_ANS_MAX_TABLE];
    uint32_t alphabet_size = 0;
    uint32_t i;
    int32_t single_sym = -1;

    uint16_t cutoff[NJ_ANS_MAX_TABLE], alias_sym[NJ_ANS_MAX_TABLE];
    uint16_t alias_off[NJ_ANS_MAX_TABLE];
    uint32_t underfull[NJ_ANS_MAX_TABLE], overfull[NJ_ANS_MAX_TABLE];
    uint32_t nunder = 0, nover = 0;

    nj_ans_bucket *buckets;

    h->buckets = NULL;
    h->nbuckets = 0;
    if (log_alphabet_size > 8) return -1;
    for (i = 0; i < table_size; i++) dist[i] = 0;

    if (nj_br_bool(br)) {
        if (nj_br_bool(br)) {

            uint32_t v0 = ans_read_u8(br);
            uint32_t v1 = ans_read_u8(br);
            uint32_t prob;
            if (v0 == v1) return -1;
            alphabet_size = (v0 > v1 ? v0 : v1) + 1;
            if (alphabet_size > table_size) return -1;
            prob = nj_br_read(br, 12);
            dist[v0] = (uint16_t)prob;
            dist[v1] = (uint16_t)(NJ_ANS_TAB_SIZE - prob);
        } else {

            uint32_t val = ans_read_u8(br);
            alphabet_size = val + 1;
            if (alphabet_size > table_size) return -1;
            dist[val] = NJ_ANS_TAB_SIZE;
        }
    } else if (nj_br_bool(br)) {

        uint32_t base, leftover;
        alphabet_size = ans_read_u8(br) + 1;
        if (alphabet_size > table_size) return -1;
        base = NJ_ANS_TAB_SIZE / alphabet_size;
        leftover = NJ_ANS_TAB_SIZE % alphabet_size;
        for (i = 0; i < leftover; i++) dist[i] = (uint16_t)(base + 1);
        for (; i < alphabet_size; i++) dist[i] = (uint16_t)base;
    } else {

        int len = 0;
        int16_t shift;
        uint32_t idx = 0, acc = 0;
        uint16_t prev_dist = 0;
        int32_t omit_log = -1, omit_pos = -1;
        uint32_t rep_start[NJ_ANS_MAX_REPEATS], rep_end[NJ_ANS_MAX_REPEATS];
        uint32_t nrep = 0, rep_idx = 0;

        while (len < 3 && nj_br_bool(br)) len++;
        shift = (int16_t)(nj_br_read(br, len) + (1u << len) - 1);
        if (shift > 13) return -1;
        alphabet_size = ans_read_u8(br) + 3;
        if (alphabet_size > table_size) return -1;

        while (idx < alphabet_size) {
            dist[idx] = ans_read_prefix(br);
            if (br->err) return -1;
            if (dist[idx] == 13) {
                uint32_t repeat_count = ans_read_u8(br) + 4;
                if (idx + repeat_count > alphabet_size) return -1;

                if (nrep == NJ_ANS_MAX_REPEATS) return -1;
                rep_start[nrep] = idx;
                rep_end[nrep] = idx + repeat_count;
                nrep++;
                idx += repeat_count;
                continue;
            }
            if (omit_pos < 0 || (int32_t)dist[idx] > omit_log) {
                omit_log = dist[idx];
                omit_pos = (int32_t)idx;
            }
            idx++;
        }
        if (omit_pos < 0 ||
            ((uint32_t)omit_pos + 1 < table_size && dist[omit_pos + 1] == 13))
            return -1;

        for (i = 0; i < table_size; i++) {
            uint16_t code = dist[i];
            if (rep_idx < nrep && rep_start[rep_idx] <= i) {
                if (rep_end[rep_idx] == i) {
                    rep_idx++;
                } else {
                    dist[i] = prev_dist;
                    acc += dist[i];
                    if (acc > NJ_ANS_TAB_SIZE) break;
                    continue;
                }
                code = dist[i];
            }
            if (code == 0) { prev_dist = 0; continue; }
            if ((int32_t)i == omit_pos) { prev_dist = 0; continue; }
            if (code > 1) {
                int16_t zeros = (int16_t)(code - 1);
                int16_t bitcount = (int16_t)(shift - ((12 - zeros) >> 1));
                if (bitcount < 0) bitcount = 0;
                if (bitcount > zeros) bitcount = zeros;
                code = (uint16_t)((1u << zeros) +
                                  (nj_br_read(br, bitcount) << (zeros - bitcount)));
                dist[i] = code;
            }
            prev_dist = code;
            acc += code;
            if (acc > NJ_ANS_TAB_SIZE) break;
        }
        if (acc > NJ_ANS_TAB_SIZE) return -1;
        dist[omit_pos] = (uint16_t)(NJ_ANS_TAB_SIZE - acc);
    }
    if (br->err) return -1;

    h->log_bucket_size = log_bucket_size;
    h->bucket_mask = bucket_size - 1;
    h->buckets = nj_alloc_ans_bucket(ctx, table_size);
    if (!h->buckets) return -1;
    h->nbuckets = table_size;
    buckets = nj_ans_buckets(h);

    for (i = 0; i < table_size; i++) {
        if (dist[i] == NJ_ANS_TAB_SIZE) { single_sym = (int32_t)i; break; }
    }
    if (single_sym >= 0) {

        for (i = 0; i < table_size; i++) {
            buckets[i].dist = dist[i];
            buckets[i].alias_symbol = (uint8_t)single_sym;
            buckets[i].alias_offset = (uint16_t)(bucket_size * i);
            buckets[i].alias_cutoff = 0;
            buckets[i].alias_dist_xor = (uint16_t)(dist[i] ^ NJ_ANS_TAB_SIZE);
        }
        return 0;
    }

    for (i = 0; i < table_size; i++) {
        cutoff[i] = dist[i];
        alias_sym[i] = (uint16_t)(i < alphabet_size ? i : 0);
        alias_off[i] = 0;
        if (dist[i] < bucket_size) underfull[nunder++] = i;
        else if (dist[i] > bucket_size) overfull[nover++] = i;
    }
    while (nover > 0 && nunder > 0) {
        uint32_t o = overfull[--nover];
        uint32_t u = underfull[--nunder];
        uint16_t by = (uint16_t)(bucket_size - cutoff[u]);
        cutoff[o] = (uint16_t)(cutoff[o] - by);
        alias_sym[u] = (uint16_t)o;
        alias_off[u] = cutoff[o];
        if (cutoff[o] < bucket_size) underfull[nunder++] = o;
        else if (cutoff[o] > bucket_size) overfull[nover++] = o;
    }

    for (i = 0; i < table_size; i++) {
        buckets[i].dist = dist[i];
        if (cutoff[i] == bucket_size) {
            buckets[i].alias_symbol = (uint8_t)i;
            buckets[i].alias_offset = 0;
            buckets[i].alias_cutoff = 0;
            buckets[i].alias_dist_xor = 0;
        } else {
            buckets[i].alias_symbol = (uint8_t)alias_sym[i];
            buckets[i].alias_offset = (uint16_t)(alias_off[i] - cutoff[i]);
            buckets[i].alias_cutoff = (uint8_t)cutoff[i];
            buckets[i].alias_dist_xor =
                (uint16_t)(dist[i] ^ dist[alias_sym[i]]);
        }
    }
    return 0;
}


static const int8_t lz77_special_distances[120][2] = {
    {0,1},{1,0},{1,1},{-1,1},{0,2},{2,0},{1,2},{-1,2},{2,1},{-2,1},
    {2,2},{-2,2},{0,3},{3,0},{1,3},{-1,3},{3,1},{-3,1},{2,3},{-2,3},
    {3,2},{-3,2},{0,4},{4,0},{1,4},{-1,4},{4,1},{-4,1},{3,3},{-3,3},
    {2,4},{-2,4},{4,2},{-4,2},{0,5},{3,4},{-3,4},{4,3},{-4,3},{5,0},
    {1,5},{-1,5},{5,1},{-5,1},{2,5},{-2,5},{5,2},{-5,2},{4,4},{-4,4},
    {3,5},{-3,5},{5,3},{-5,3},{0,6},{6,0},{1,6},{-1,6},{6,1},{-6,1},
    {2,6},{-2,6},{6,2},{-6,2},{4,5},{-4,5},{5,4},{-5,4},{3,6},{-3,6},
    {6,3},{-6,3},{0,7},{7,0},{1,7},{-1,7},{5,5},{-5,5},{7,1},{-7,1},
    {4,6},{-4,6},{6,4},{-6,4},{2,7},{-2,7},{7,2},{-7,2},{3,7},{-3,7},
    {7,3},{-7,3},{5,6},{-5,6},{6,5},{-6,5},{8,0},{4,7},{-4,7},{7,4},
    {-7,4},{8,1},{8,2},{6,6},{-6,6},{8,3},{5,7},{-5,7},{7,5},{-7,5},
    {8,4},{6,7},{-6,7},{7,6},{-7,6},{8,5},{7,7},{-7,7},{8,6},{8,7}
};

#define NJ_LZ77_WINDOW_SIZE (1u << 20)
#define NJ_LZ77_WINDOW_MASK (NJ_LZ77_WINDOW_SIZE - 1)

static int dec_parse_inner(nj_ctx *ctx, nj_dec *dec, nj_br *br, uint32_t num_dist);

static int int_config_parse(nj_br *br, nj_int_config *cfg,
                            uint32_t log_alphabet_size) {
    uint32_t split_exponent_bits = nj_bitlen(log_alphabet_size);
    uint32_t split_exponent = nj_br_read(br, (int)split_exponent_bits);
    uint32_t msb = 0, lsb = 0;

    if (split_exponent != log_alphabet_size) {
        uint32_t msb_bits = nj_bitlen(split_exponent);
        msb = nj_br_read(br, (int)msb_bits);
        if (msb > split_exponent) return -1;
        lsb = nj_br_read(br, (int)nj_bitlen(split_exponent - msb));
    }
    if (lsb + msb > split_exponent) return -1;
    cfg->split_exponent = split_exponent;
    cfg->split = 1u << split_exponent;
    cfg->msb_in_token = msb;
    cfg->lsb_in_token = lsb;
    return 0;
}


int nj_read_clusters(nj_ctx *ctx, nj_br *br, uint32_t num_dist,
                     uint8_t *__counted_by(num_dist) clusters,
                     uint32_t *num_clusters_out) {
    uint32_t i;
    uint32_t num_clusters = 0;
    uint8_t seen[256];

    if (num_dist == 1) {
        clusters[0] = 0;
        *num_clusters_out = 1;
        return 0;
    }
    if (nj_br_bool(br)) {
        int nbits = (int)nj_br_read(br, 2);
        for (i = 0; i < num_dist; i++) clusters[i] = (uint8_t)nj_br_read(br, nbits);
    } else {
        int use_mtf = nj_br_bool(br);
        nj_dec sub;
        nj_dec_zero(&sub);
        if (num_dist <= 2) {
            if (nj_br_bool(br)) {
                NJ_ERR(ctx, "context map: LZ77 not allowed");
                return -1;
            }
            if (dec_parse_inner(ctx, &sub, br, 1) != 0) {
                nj_dec_free(&sub);
                return -1;
            }
        } else {
            if (nj_dec_init(ctx, &sub, br, 1) != 0) return -1;
        }
        nj_dec_begin(&sub, br);
        for (i = 0; i < num_dist; i++) {
            uint32_t v = nj_dec_read(&sub, br, 0);
            if (v > 255 || br->err) {
                NJ_ERR(ctx, "context map: invalid cluster %u", (unsigned)v);
                nj_dec_free(&sub);
                return -1;
            }
            clusters[i] = (uint8_t)v;
        }
        if (nj_dec_finalize(&sub) != 0) {
            NJ_ERR(ctx, "context map: bad ANS final state");
            nj_dec_free(&sub);
            return -1;
        }
        nj_dec_free(&sub);
        if (use_mtf) {
            uint8_t mtf[256];
            for (i = 0; i < 256; i++) mtf[i] = (uint8_t)i;
            for (i = 0; i < num_dist; i++) {
                uint32_t idx = clusters[i];
                uint8_t v = mtf[idx];
                clusters[i] = v;
                nj_move_u8(mtf, 256, 1, 0, idx);
                mtf[0] = v;
            }
        }
    }

    nj_zero_u8(seen, 256);
    for (i = 0; i < num_dist; i++) {
        if (clusters[i] + 1u > num_clusters) num_clusters = clusters[i] + 1u;
        seen[clusters[i]] = 1;
    }
    for (i = 0; i < num_clusters; i++) {
        if (!seen[i]) {
            NJ_ERR(ctx, "context map has a hole at cluster %u", (unsigned)i);
            return -1;
        }
    }
    *num_clusters_out = num_clusters;
    return 0;
}

static int dec_parse_inner(nj_ctx *ctx, nj_dec *dec, nj_br *br,
                           uint32_t num_dist) {
    uint32_t log_alphabet_size;
    uint32_t i, num_clusters = 0;
    nj_int_config *configs;

    dec->ctx = ctx;
    dec->num_dist = num_dist;
    dec->clusters = nj_alloc_u8(ctx, num_dist);
    if (!dec->clusters) return -1;
    if (nj_read_clusters(ctx, br, num_dist, nj_dec_clusters(dec),
                         &num_clusters) != 0)
        return -1;
    dec->num_clusters = num_clusters;

    dec->use_prefix = nj_br_bool(br);
    log_alphabet_size = dec->use_prefix ? 15 : nj_br_read(br, 2) + 5;

    dec->configs = nj_alloc_int_config(ctx, dec->num_clusters);
    if (!dec->configs) return -1;
    configs = nj_dec_configs(dec);
    for (i = 0; i < dec->num_clusters; i++) {
        if (int_config_parse(br, &configs[i], log_alphabet_size) != 0) {
            NJ_ERR(ctx, "invalid hybrid uint config");
            return -1;
        }
    }

    if (dec->use_prefix) {
        nj_buf_u32 cb;
        uint32_t *counts;
        nj_pfx_hist *pfx;
        if (nj_buf_alloc_u32(ctx, &cb, dec->num_clusters) != 0) return -1;
        counts = nj_u32s(&cb);
        for (i = 0; i < dec->num_clusters; i++) {
            uint32_t count = 1;
            if (nj_br_bool(br)) {
                int n = (int)nj_br_read(br, 4);
                count = 1 + (1u << n) + nj_br_read(br, n);
            }
            if (count > (1u << 15)) {
                NJ_ERR(ctx, "prefix alphabet too large");
                return -1;
            }
            counts[i] = count;
        }
        dec->pfx = nj_alloc_pfx_hist(ctx, dec->num_clusters);
        if (!dec->pfx) return -1;
        pfx = nj_dec_pfx(dec);
        for (i = 0; i < dec->num_clusters; i++) {
            if (pfx_parse(ctx, br, &pfx[i], counts[i]) != 0) {
                NJ_ERR(ctx, "invalid prefix histogram");
                return -1;
            }
        }
    } else {
        nj_ans_hist *ans;
        dec->ans = nj_alloc_ans_hist(ctx, dec->num_clusters);
        if (!dec->ans) return -1;
        ans = nj_dec_ans(dec);
        for (i = 0; i < dec->num_clusters; i++) {
            if (ans_parse(ctx, br, &ans[i], log_alphabet_size) != 0) {
                NJ_ERR(ctx, "invalid ANS histogram");
                return -1;
            }
        }
    }
    return br->err ? -1 : 0;
}

void nj_dec_begin(nj_dec *dec, nj_br *br) {
    if (!dec->use_prefix) dec->state = nj_br_read(br, 32);
    dec->num_to_copy = 0;
    dec->copy_pos = 0;
    dec->num_decoded = 0;
    dec->err = 0;
}

int nj_dec_init(nj_ctx *ctx, nj_dec *dec, nj_br *br, uint32_t num_dist) {
    nj_dec_zero(dec);
    dec->ctx = ctx;
    dec->lz77_enabled = nj_br_bool(br);
    if (dec->lz77_enabled) {
        dec->min_symbol = nj_br_u32(br, 224, 0, 512, 0, 4096, 0, 8, 15);
        dec->min_length = nj_br_u32(br, 3, 0, 4, 0, 5, 2, 9, 8);
        if (int_config_parse(br, &dec->lz_len_conf, 8) != 0) {
            NJ_ERR(ctx, "invalid LZ77 length config");
            return -1;
        }
        num_dist += 1;
    }

    if (dec_parse_inner(ctx, dec, br, num_dist) != 0) {
        nj_dec_free(dec);
        return -1;
    }
    return 0;
}

static int lz77_ensure_window(nj_dec *dec) {
    if (dec->window) return 0;
    if (!dec->ctx) return -1;
    dec->window = nj_alloc_raw_u32(nj_dec_arena(dec), NJ_LZ77_WINDOW_SIZE);
    return dec->window ? 0 : -1;
}

static uint32_t dec_read_symbol(nj_dec *dec, nj_br *br, uint32_t cluster) {
    uint32_t state, sym;
    if (dec->use_prefix) return pfx_read(&nj_dec_pfx(dec)[cluster], br);
    state = dec->state;
    sym = nj_ans_read_symbol(&nj_dec_ans(dec)[cluster], br, &state);
    dec->state = state;
    return sym;
}

uint32_t nj_dec_read_clustered(nj_dec *dec, nj_br *br, uint32_t cluster,
                                uint32_t dist_multiplier) {
    uint32_t r;

    if (cluster >= dec->num_clusters) { dec->err = 1; return 0; }

    if (!dec->lz77_enabled) {
        uint32_t token = dec_read_symbol(dec, br, cluster);
        return nj_read_uint(br, &nj_dec_configs(dec)[cluster], token);
    }

    if (lz77_ensure_window(dec) != 0) { dec->err = 1; return 0; }

    if (dec->num_to_copy > 0) {
        r = nj_dec_window(dec)[dec->copy_pos & NJ_LZ77_WINDOW_MASK];
        dec->copy_pos++;
        dec->num_to_copy--;
    } else {
        uint32_t token = dec_read_symbol(dec, br, cluster);
        if (token >= dec->min_symbol) {
            uint32_t lz_cluster = nj_dec_clusters(dec)[dec->num_dist - 1];
            uint32_t num_to_copy, distance;
            if (dec->num_decoded == 0) {
                NJ_ERR(dec->ctx, "LZ77 repeat before any symbol");
                dec->err = 1;
                return 0;
            }
            num_to_copy = nj_read_uint(br, &dec->lz_len_conf, token - dec->min_symbol);
            if (num_to_copy > 0xffffffffu - dec->min_length) {
                dec->err = 1;
                return 0;
            }
            dec->num_to_copy = num_to_copy + dec->min_length;

            token = dec_read_symbol(dec, br, lz_cluster);
            distance = nj_read_uint(br, &nj_dec_configs(dec)[lz_cluster], token);
            if (dist_multiplier == 0) {

            } else if (distance < 120) {
                int32_t offset = lz77_special_distances[distance][0];
                int32_t d = lz77_special_distances[distance][1];
                int32_t v = offset + (int32_t)dist_multiplier * d - 1;
                distance = v < 0 ? 0 : (uint32_t)v;
            } else {
                distance -= 120;
            }
            if (distance > NJ_LZ77_WINDOW_MASK) distance = NJ_LZ77_WINDOW_MASK;
            distance += 1;
            if (distance > dec->num_decoded) distance = dec->num_decoded;
            dec->copy_pos = dec->num_decoded - distance;

            r = nj_dec_window(dec)[dec->copy_pos & NJ_LZ77_WINDOW_MASK];
            dec->copy_pos++;
            dec->num_to_copy--;
        } else {
            r = nj_read_uint(br, &nj_dec_configs(dec)[cluster], token);
        }
    }
    nj_dec_window(dec)[dec->num_decoded & NJ_LZ77_WINDOW_MASK] = r;
    dec->num_decoded++;
    return r;
}

static uint32_t nj_dec_read_mult(nj_dec *dec, nj_br *br, uint32_t ctx_idx,
                           uint32_t dist_multiplier) {
    if (ctx_idx >= dec->num_dist) { dec->err = 1; return 0; }
    return nj_dec_read_clustered(dec, br, nj_dec_clusters(dec)[ctx_idx],
                                  dist_multiplier);
}

uint32_t nj_dec_read(nj_dec *dec, nj_br *br, uint32_t ctx_idx) {
    return nj_dec_read_mult(dec, br, ctx_idx, 0);
}

int nj_dec_finalize(nj_dec *dec) {
    if (dec->err) return -1;
    if (dec->use_prefix) return 0;
    return dec->state == NJ_ANS_SIGNATURE ? 0 : -1;
}

static uint32_t perm_context(uint32_t x) {
    uint32_t b = nj_bitlen(x);
    return b < 7 ? b : 7;
}

int nj_read_permutation(nj_ctx *ctx, nj_dec *dec, nj_br *br, uint32_t size,
                        uint32_t skip, uint32_t *__counted_by(size) out) {
    nj_buf_u32 lb = {NULL, 0}, tb;
    nj_buf_u8 ub;
    uint32_t *lehmer, *tree;
    uint8_t *used;
    uint32_t end, i, n, padded, log2n, k;
    uint32_t prev = 0;

    end = nj_dec_read(dec, br, perm_context(size));
    if (end > size - skip || br->err) {
        NJ_ERR(ctx, "invalid permutation length");
        return -1;
    }
    if (end && nj_buf_alloc_u32(ctx, &lb, end) != 0) return -1;
    lehmer = nj_u32s(&lb);
    for (i = 0; i < end; i++) {
        lehmer[i] = nj_dec_read(dec, br, perm_context(prev));
        if (lehmer[i] >= size - skip - i || br->err) {
            NJ_ERR(ctx, "invalid permutation entry");
            return -1;
        }
        prev = lehmer[i];
    }

    for (i = 0; i < skip; i++) out[i] = i;
    n = size - skip;
    if (end == 0) {
        for (i = 0; i < n; i++) out[skip + i] = skip + i;
        return 0;
    }

    if (n > ((uint32_t)1 << 30)) {
        NJ_ERR(ctx, "invalid permutation length");
        return -1;
    }
    log2n = 0;
    while (((uint32_t)1 << log2n) < n) log2n++;
    padded = (uint32_t)1 << log2n;
    if (nj_buf_alloc_raw_u32(ctx, &tb, padded) != 0 ||
        nj_buf_alloc_u8(ctx, &ub, n) != 0)
        return -1;
    tree = nj_u32s(&tb);
    used = nj_u8s(&ub);
    for (i = 0; i < padded; i++) tree[i] = (i + 1) & (0u - (i + 1));

    for (i = 0; i < end; i++) {

        uint32_t rank = lehmer[i] + 1;
        uint32_t bit = padded, next = 0, b;
        for (b = 0; b <= log2n; b++) {
            uint32_t cand = next + bit;
            bit >>= 1;
            if (cand <= padded && tree[cand - 1] < rank) {
                next = cand;
                rank -= tree[cand - 1];
            }
        }
        if (next >= n) {
            NJ_ERR(ctx, "invalid permutation entry");
            return -1;
        }
        out[skip + i] = skip + next;
        used[next] = 1;
        for (k = next + 1; k <= padded; k += k & (0u - k)) tree[k - 1]--;
    }

    k = skip + end;
    for (i = 0; i < n; i++) {
        if (!used[i]) out[k++] = skip + i;
    }
    return 0;
}

/* Allocate the LZ77 window before any scoped allocation of the caller. */
int nj_dec_prepare(nj_dec *dec) { return lz77_ensure_window(dec); }

/* ---- gradient-only channels ---- */

int nj_dec_is_rle(const nj_dec *dec, uint32_t dist_multiplier) {
    uint32_t c;
    if (!dec->use_prefix) return 0;
    if (!dec->lz77_enabled) return 1;
    c = nj_dec_clusters(dec)[dec->num_dist - 1];
    /* special distance 1 is (1, 0): the previous value */
    return dist_multiplier != 0 && nj_dec_pfx(dec)[c].single_symbol == 1 &&
           nj_dec_configs(dec)[c].split > 1;
}

int nj_dec_gradient(nj_dec *dec, nj_br *br_in, uint32_t cluster,
                    uint32_t multiplier, nj_rle *state, nj_mchan *ch) {
    const nj_pfx_hist *hist;
    nj_int_config cfg;
    const uint32_t min_symbol =
        dec->lz77_enabled ? dec->min_symbol : 0xffffffffu;
    nj_br br = NJ_BR_COPY(br_in); /* a local copy stays in registers */
    nj_rle s = *state;
    const uint32_t w = ch->w;
    const size_t stride = ch->stride;
    int32_t *data = nj_chan_data(ch);
    uint32_t x, y;

    if (cluster >= dec->num_clusters) return -1;
    cfg = nj_dec_configs(dec)[cluster];
    hist = &nj_dec_pfx(dec)[cluster];
    for (y = 0; y < ch->h; ++y) {
        int32_t *row = data + (size_t)y * stride;
        /* the row above, when y > 0 */
        const int32_t *up = data + (size_t)(y ? y - 1 : 0) * stride;
        int32_t west = 0, nw = 0;
        for (x = 0; x < w; ++x) {
            int32_t n, pred;
            if (s.copy) {
                --s.copy;
            } else {
                const uint32_t token = pfx_read(hist, &br);
                if (token >= min_symbol) {
                    uint32_t len;
                    if (s.decoded == 0) return -1;
                    len = nj_read_uint(&br, &dec->lz_len_conf, token - min_symbol);
                    if (len > 0xffffffffu - dec->min_length) return -1;
                    len += dec->min_length;
                    if (len == 0) return -1;
                    s.copy = len - 1;
                } else {
                    s.last = nj_read_uint(&br, &cfg, token);
                }
            }
            ++s.decoded;
            if (y) {
                n = up[x];
                if (x == 0) west = nw = n;
            } else {
                n = x ? west : 0;
                nw = n;
            }
            pred = nj_gradient(n, west, nw);
            west = (int32_t)((uint32_t)nj_unpack_signed(s.last) * multiplier +
                             (uint32_t)pred);
            row[x] = west;
            nw = n;
        }
        if (br.err) return -1;
    }
    nj_br_store(br_in, &br);
    *state = s;
    return 0;
}
