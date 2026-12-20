/*
 * TinyEXR - DEFLATE (zlib streams) for ZIP/ZIPS/PXR24: inflate and deflate.
 *
 * The inflate tables and fast loop follow libdeflate (MIT); see the Inflate
 * section and NOTICE.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_out_buf.h"
#include "exr_contracts.h"
#include "exr_safec_part.h"

#if defined(__GNUC__) || defined(__clang__)
#define DFL_LIKELY(x) __builtin_expect(!!(x), 1)
#define DFL_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define DFL_INLINE __attribute__((always_inline)) static inline
#if defined(__SAFE_C__) /* no ownership rule for prefetch */
#define DFL_PREFETCHW(p) ((void)0)
#else
#define DFL_PREFETCHW(p) __builtin_prefetch((p), 1)
#endif
#else
#define DFL_PREFETCHW(p) ((void)0)
#define DFL_LIKELY(x) (x)
#define DFL_UNLIKELY(x) (x)
#define DFL_INLINE static inline
#endif

#define DFL_MAX_BITS 15
#define DFL_LITLEN_CODES 288
#define DFL_DIST_CODES 32
#define DFL_CODELEN_CODES 19

static const uint8_t dfl_codelen_order[DFL_CODELEN_CODES] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

static const uint16_t dfl_length_base[29] = {
    3,  4,  5,  6,   7,   8,   9,   10,  11,  13,  15,  17, 19, 23, 27,
    31, 35, 43, 51,  59,  67,  83,  99,  115, 131, 163, 195, 227, 258};
static const uint8_t dfl_length_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
    2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};

static const uint16_t dfl_dist_base[30] = {
    1,    2,    3,    4,    5,    7,     9,     13,    17,   25,
    33,   49,   65,   97,   129,  193,   257,   385,   513,  769,
    1025, 1537, 2049, 3073, 4097, 6145,  8193,  12289, 16385, 24577};
static const uint8_t dfl_dist_extra[30] = {
    0, 0, 0,  0,  1,  1,  2,  2,  3,  3,  4,  4,  5,  5,  6,
    6, 7, 7,  8,  8,  9,  9, 10, 10, 11, 11, 12, 12, 13, 13};

/* ---- Inflate -------------------------------------------------------------
 *
 * The decode-table layout and the fast loop follow libdeflate's decompressor
 * (Eric Biggers, MIT license; see NOTICE): one table entry carries everything
 * needed for a symbol (the literal, or the length/distance base and the number
 * of extra bits) together with the number of bits to consume, so a literal is
 * a lookup, a shift and a store. Codes longer than the main table index go
 * through a subtable. The bit buffer is refilled without branches, and the
 * bytes it holds beyond the bit count are always the true next input bytes,
 * so refilling them again is harmless.
 *
 * Bounds: the fast loop runs only while at least DFL_FAST_IN input bytes and
 * DFL_FAST_OUT output bytes remain, which covers every read and write of one
 * iteration; the exact loop checks each write and reads past the end of the
 * input as zero bits, failing once more than eight such bytes are needed. A
 * stream is rejected if it ends having consumed any of them.
 *
 * Positions are size_t indices into spans passed to each call (Safe C: no
 * borrowed cursors are stored). */

#define DFL_LITLEN_TABLEBITS 11
#define DFL_DIST_TABLEBITS 8
#define DFL_PRECODE_TABLEBITS 7
/* Main table plus one subtable of the largest size for every symbol that can
 * have a long code: an upper bound the builder still checks. */
#define DFL_LITLEN_ENOUGH \
    ((1 << DFL_LITLEN_TABLEBITS) + \
     DFL_LITLEN_CODES * (1 << (DFL_MAX_BITS - DFL_LITLEN_TABLEBITS)))
#define DFL_DIST_ENOUGH \
    ((1 << DFL_DIST_TABLEBITS) + \
     DFL_DIST_CODES * (1 << (DFL_MAX_BITS - DFL_DIST_TABLEBITS)))
#define DFL_PRECODE_ENOUGH (1 << DFL_PRECODE_TABLEBITS)

/* Entry: bits 0-7 bits to consume (code + extra bits), 8-11 code length,
 * 16-30 value (literal byte, length or distance base, precode symbol, or the
 * subtable's first index), and flags. A subtable pointer keeps the main index
 * width in bits 0-7 and the subtable index width in bits 8-11. */
#define DE_LITERAL UINT32_C(0x80000000)
#define DE_EXC UINT32_C(0x8000) /* not a literal, length or distance */
#define DE_SUB UINT32_C(0x4000)
#define DE_EOB UINT32_C(0x2000)
#define DE_INVALID DE_EXC

/* One iteration of the fast loop reads at most two 8-byte refills (15 bytes)
 * and writes up to three literals and one match rounded up to whole words. */
#define DFL_FAST_IN 16u
#define DFL_FAST_OUT 320u

typedef struct {
    uint32_t litlen[DFL_LITLEN_ENOUGH];
    uint32_t dist[DFL_DIST_ENOUGH];
} dfl_tables;

DFL_INLINE uint64_t dfl_load64(const uint8_t *__counted_by(sn) src, size_t sn,
                               size_t pos) {
    uint64_t v;
    (void)sn; /* bound only under Safe C */
    memcpy(&v, src + pos, 8);
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    v = __builtin_bswap64(v);
#endif
    return v;
}

/* Bit reader state. cnt <= 63 counts valid bits; ovr counts zero bytes
 * supplied past the end of the input. */
typedef struct {
    uint64_t bits;
    uint32_t cnt;
    uint32_t ovr;
    size_t pos;
} dfl_br;

/* Fill to at least 57 bits, past the end with zero bytes (at most eight). */
DFL_INLINE int br_fill(uint64_t *bits, uint32_t *cnt, size_t *pos,
                       uint32_t *ovr, const uint8_t *__counted_by(sn) src,
                       size_t sn) {
    while (*cnt <= 56) {
        if (*pos < sn)
            *bits |= (uint64_t)src[(*pos)++] << *cnt;
        else if (++*ovr > 8)
            return 0;
        *cnt += 8;
    }
    return 1;
}

static uint32_t dfl_symbol_result(int kind, int sym) {
    if (kind == 0) return (uint32_t)sym << 16;
    if (kind == 1) {
        if (sym < 256) return DE_LITERAL | ((uint32_t)sym << 16);
        if (sym == 256) return DE_EXC | DE_EOB;
        if (sym <= 285)
            return ((uint32_t)dfl_length_base[sym - 257] << 16) |
                   dfl_length_extra[sym - 257];
        return DE_INVALID;
    }
    if (sym < 30)
        return ((uint32_t)dfl_dist_base[sym] << 16) | dfl_dist_extra[sym];
    return DE_INVALID;
}

/* Entry for a symbol whose (sub)code is cw bits long. */
static uint32_t dfl_entry(uint32_t res, uint32_t cw) {
    if (res == DE_INVALID) return DE_INVALID;
    return (res & ~UINT32_C(0xFF)) | (cw << 8) | (cw + (res & 0x1F));
}

static const uint8_t dfl_rev8[256] = {
    0x00, 0x80, 0x40, 0xc0, 0x20, 0xa0, 0x60, 0xe0, 0x10, 0x90, 0x50, 0xd0,
    0x30, 0xb0, 0x70, 0xf0, 0x08, 0x88, 0x48, 0xc8, 0x28, 0xa8, 0x68, 0xe8,
    0x18, 0x98, 0x58, 0xd8, 0x38, 0xb8, 0x78, 0xf8, 0x04, 0x84, 0x44, 0xc4,
    0x24, 0xa4, 0x64, 0xe4, 0x14, 0x94, 0x54, 0xd4, 0x34, 0xb4, 0x74, 0xf4,
    0x0c, 0x8c, 0x4c, 0xcc, 0x2c, 0xac, 0x6c, 0xec, 0x1c, 0x9c, 0x5c, 0xdc,
    0x3c, 0xbc, 0x7c, 0xfc, 0x02, 0x82, 0x42, 0xc2, 0x22, 0xa2, 0x62, 0xe2,
    0x12, 0x92, 0x52, 0xd2, 0x32, 0xb2, 0x72, 0xf2, 0x0a, 0x8a, 0x4a, 0xca,
    0x2a, 0xaa, 0x6a, 0xea, 0x1a, 0x9a, 0x5a, 0xda, 0x3a, 0xba, 0x7a, 0xfa,
    0x06, 0x86, 0x46, 0xc6, 0x26, 0xa6, 0x66, 0xe6, 0x16, 0x96, 0x56, 0xd6,
    0x36, 0xb6, 0x76, 0xf6, 0x0e, 0x8e, 0x4e, 0xce, 0x2e, 0xae, 0x6e, 0xee,
    0x1e, 0x9e, 0x5e, 0xde, 0x3e, 0xbe, 0x7e, 0xfe, 0x01, 0x81, 0x41, 0xc1,
    0x21, 0xa1, 0x61, 0xe1, 0x11, 0x91, 0x51, 0xd1, 0x31, 0xb1, 0x71, 0xf1,
    0x09, 0x89, 0x49, 0xc9, 0x29, 0xa9, 0x69, 0xe9, 0x19, 0x99, 0x59, 0xd9,
    0x39, 0xb9, 0x79, 0xf9, 0x05, 0x85, 0x45, 0xc5, 0x25, 0xa5, 0x65, 0xe5,
    0x15, 0x95, 0x55, 0xd5, 0x35, 0xb5, 0x75, 0xf5, 0x0d, 0x8d, 0x4d, 0xcd,
    0x2d, 0xad, 0x6d, 0xed, 0x1d, 0x9d, 0x5d, 0xdd, 0x3d, 0xbd, 0x7d, 0xfd,
    0x03, 0x83, 0x43, 0xc3, 0x23, 0xa3, 0x63, 0xe3, 0x13, 0x93, 0x53, 0xd3,
    0x33, 0xb3, 0x73, 0xf3, 0x0b, 0x8b, 0x4b, 0xcb, 0x2b, 0xab, 0x6b, 0xeb,
    0x1b, 0x9b, 0x5b, 0xdb, 0x3b, 0xbb, 0x7b, 0xfb, 0x07, 0x87, 0x47, 0xc7,
    0x27, 0xa7, 0x67, 0xe7, 0x17, 0x97, 0x57, 0xd7, 0x37, 0xb7, 0x77, 0xf7,
    0x0f, 0x8f, 0x4f, 0xcf, 0x2f, 0xaf, 0x6f, 0xef, 0x1f, 0x9f, 0x5f, 0xdf,
    0x3f, 0xbf, 0x7f, 0xff};

/* Build a decode table for code lengths lens[0..n). kind: 0 precode, 1
 * literal/length, 2 distance (passed explicitly: a distance alphabet may have
 * 19 codes like the precode). Over-subscribed codes are rejected; unused slots
 * of an incomplete code decode as invalid. */
static int dfl_build(uint32_t *__counted_by(cap) table, size_t cap,
                     unsigned tablebits,
                     const uint8_t *__counted_by(n) lens, int n, int kind) {
    uint16_t count[DFL_MAX_BITS + 1] = {0};
    uint16_t offs[DFL_MAX_BITS + 2] = {0};
    uint16_t sorted[DFL_LITLEN_CODES];
    size_t main_size = (size_t)1 << tablebits, sub_next = main_size;
    size_t sub_start = 0, sub_size = 1;
    unsigned sub_bits = 0;
    size_t cur;
    uint32_t code = 0, prefix = UINT32_MAX;
    int i, len, left = 1, maxlen = 0, nsym = 0, prev_len = 0;

    if (n > DFL_LITLEN_CODES || main_size > cap) return 0;
    for (i = 0; i < n; ++i) {
        if (lens[i] > DFL_MAX_BITS) return 0;
        count[lens[i]]++;
    }
    for (len = 1; len <= DFL_MAX_BITS; ++len) {
        left = (left << 1) - count[len];
        if (left < 0) return 0;
        if (count[len]) maxlen = len;
    }
    if (maxlen == 0) {
        for (i = 0; i < (int)main_size; ++i) table[i] = DE_INVALID;
        return 1;
    }
    if ((unsigned)maxlen > tablebits) {
        sub_bits = (unsigned)maxlen - tablebits;
        sub_size = (size_t)1 << sub_bits;
    }
    for (len = 1; len <= DFL_MAX_BITS; ++len)
        offs[len + 1] = (uint16_t)(offs[len] + count[len]);
    for (i = 0; i < n; ++i)
        if (lens[i]) sorted[offs[lens[i]]++] = (uint16_t)i;
    nsym = 0;
    for (len = 1; len <= DFL_MAX_BITS; ++len) nsym += count[len];

    /* Main table by doubling (as libdeflate does): codes of length L are
     * stored once in the first 2^L entries, which are then copied up to the
     * next length in use. The first 2^1 entries start invalid, so slots no
     * code reaches stay invalid. Canonical codes in (length, symbol) order
     * are in lexicographic order of their bit strings, so codes sharing a
     * main-table prefix are adjacent and each subtable is filled in one
     * run. */
    table[0] = DE_INVALID;
    table[1] = DE_INVALID;
    cur = 2;
    for (i = 0; i < nsym; ++i) {
        int sym = sorted[i];
        uint32_t rev, res;
        len = lens[sym];
        code <<= (len - prev_len);
        prev_len = len;
        rev = ((uint32_t)dfl_rev8[code & 0xFF] << 8 | dfl_rev8[(code >> 8) & 0xFF]) >>
              (16 - len);
        res = dfl_symbol_result(kind, sym);
        if ((unsigned)len <= tablebits) {
            while (cur < ((size_t)1 << len)) {
                memcpy(table + cur, table, cur * sizeof(uint32_t));
                cur <<= 1;
            }
            table[rev] = dfl_entry(res, (uint32_t)len);
        } else {
            uint32_t p = rev & (uint32_t)(main_size - 1);
            unsigned sub_len = (unsigned)len - tablebits;
            uint32_t e = dfl_entry(res, sub_len);
            size_t k;
            while (cur < main_size) {
                memcpy(table + cur, table, cur * sizeof(uint32_t));
                cur <<= 1;
            }
            if (p != prefix) {
                if (sub_next > cap || cap - sub_next < sub_size) return 0;
                prefix = p;
                sub_start = sub_next;
                sub_next += sub_size;
                for (k = 0; k < sub_size; ++k) table[sub_start + k] = DE_INVALID;
                table[p] = DE_EXC | DE_SUB | ((uint32_t)sub_start << 16) |
                           ((uint32_t)sub_bits << 8) | tablebits;
            }
            for (k = rev >> tablebits; k < sub_size; k += (size_t)1 << sub_len)
                table[sub_start + k] = e;
        }
        code++;
    }
    while (cur < main_size) {
        memcpy(table + cur, table, cur * sizeof(uint32_t));
        cur <<= 1;
    }
    return 1;
}

#ifdef EXR_TEST_DEFLATE_FAST
#include <stdlib.h>

/* Test-only oracle for the Lean DEFLATE fast-table model
 * (test/v3/deflate_fast_vectors.c); never compiled into the library. */
static uint32_t dfl_test_norm(const uint32_t *table, size_t main_size,
                              unsigned tablebits, int kind, uint32_t idx) {
    uint32_t e = table[idx & (uint32_t)(main_size - 1)];
    unsigned total_code, low, cw, extra, tag;
    uint32_t val;
    if (e & DE_EXC) {
        if (e & DE_SUB) {
            unsigned subbits = (e >> 8) & 0xF;
            uint32_t subidx = (idx >> tablebits) & ((UINT32_C(1) << subbits) - 1);
            e = table[((e >> 16) & 0x7FFF) + subidx];
            if ((e & DE_EXC) && !(e & DE_EOB)) return 0;
            total_code = tablebits + ((e >> 8) & 0xF);
            low = e & 0xFF;
            cw = (e >> 8) & 0xF;
            extra = low - cw;
        } else if (e & DE_EOB) {
            total_code = (e >> 8) & 0xF;
            extra = 0;
        } else {
            return 0;
        }
    } else {
        cw = (e >> 8) & 0xF;
        total_code = cw;
        low = e & 0xFF;
        extra = low - cw;
    }
    val = (e >> 16) & 0x7FFF;
    if (e & DE_LITERAL) { tag = 1; extra = 0; }
    else if (e & DE_EOB) { tag = 2; val = 0; extra = 0; }
    else if (kind == 0) tag = 5;
    else if (kind == 1) tag = 3;
    else tag = 4;
    return (extra & 31u) | ((total_code & 15u) << 5) | (tag << 9) | (val << 13);
}

/* Build a decode table from explicit code lengths and hash the normalized
 * effective lookup over every 15-bit prefix. Returns 0 if the table is
 * rejected, 1 on success. */
int exr_test_defl_build(const uint8_t *lens, size_t n, int kind,
                        uint32_t *out_hash, uint32_t *out_valid,
                        uint32_t *out_invalid) {
    size_t cap;
    unsigned bits;
    uint32_t *table;
    uint8_t *lens_copy;
    int ok;
    uint32_t h = UINT32_C(2166136261), valid = 0, invalid = 0;
    size_t i;
    if (!out_hash || !out_valid || !out_invalid || !lens) return 0;
    if (kind == 0) { cap = DFL_PRECODE_ENOUGH; bits = DFL_PRECODE_TABLEBITS; }
    else if (kind == 1) { cap = DFL_LITLEN_ENOUGH; bits = DFL_LITLEN_TABLEBITS; }
    else if (kind == 2) { cap = DFL_DIST_ENOUGH; bits = DFL_DIST_TABLEBITS; }
    else return 0;
    if (n > DFL_LITLEN_CODES) return 0;
    table = (uint32_t *)calloc(cap, sizeof(uint32_t));
    lens_copy = (uint8_t *)calloc(n ? n : 1, 1);
    if (!table || !lens_copy) { free(table); free(lens_copy); return 0; }
    for (i = 0; i < n; ++i) lens_copy[i] = lens[i];
    ok = dfl_build(table, cap, bits, lens_copy, (int)n, kind);
    if (ok) {
        for (i = 0; i < (size_t)1 << 15; ++i) {
            uint32_t w = dfl_test_norm(table, (size_t)1 << bits, bits, kind, (uint32_t)i);
            if (w) valid++; else invalid++;
            h ^= w;
            h *= UINT32_C(16777619);
        }
        *out_hash = h; *out_valid = valid; *out_invalid = invalid;
    }
    free(table); free(lens_copy);
    return ok;
}

/* Test-only bit-buffer transitions for the Lean fast-bitbuf model. */
void exr_test_defl_buf_refill(const uint8_t *src, size_t sn,
                              uint64_t *bits, uint32_t *cnt, size_t *pos) {
    *bits |= dfl_load64(src, sn, *pos) << (*cnt & 63u);
    *pos += 7u - ((*cnt >> 3) & 7u);
    *cnt |= 56u;
}

void exr_test_defl_buf_consume(uint64_t *bits, uint32_t *cnt, uint32_t x) {
    *bits >>= (x & 63u);
    *cnt -= x;
}

uint32_t exr_test_defl_buf_cnt6(uint32_t cnt) { return cnt & 63u; }
#endif

/* LZ77 back-reference copy inside the output span: write length bytes at
 * index o from index o - distance (callers check o >= distance and
 * o + length <= cap). */
DFL_INLINE void copy_match(uint8_t *__counted_by(cap) dst, size_t cap, size_t o,
                           size_t length, size_t distance) {
    size_t s = o - distance, k;
    (void)cap; /* bound only under Safe C */
    if (distance == 1) {
        memset(dst + o, dst[s], length);
        return;
    }
    if (distance >= length) {
        memcpy(dst + o, dst + s, length);
        return;
    }
    k = 0;
    if (distance >= 8)
        for (; k + 8 <= length; k += 8) memcpy(dst + o + k, dst + s + k, 8);
    for (; k < length; ++k) dst[o + k] = dst[s + k];
}

/* The fast loop, compiled once for the baseline ISA and, on x86 with
 * GCC/Clang, once more for BMI2 (shift and mask without the CL register),
 * chosen at run time. */
#define DFL_FAST_FN dfl_fast_generic
#include "exr_inflate_fast.h"
#undef DFL_FAST_FN
#if defined(EXR_X86) && (defined(__GNUC__) || defined(__clang__))
#define DFL_HAVE_BMI2 1
#include "exr_inflate_targets.h"
#define DFL_FAST_FN dfl_fast_bmi2
#include "exr_inflate_fast.h"
#undef DFL_FAST_FN
#else
#define DFL_HAVE_BMI2 0
#endif

/* Decode one Huffman block into dst[*outp..out_end). Returns 1 at its end of
 * block, 0 on corrupt input. */
static int dfl_huffman_block(dfl_br *br, const uint8_t *__counted_by(sn) src,
                             size_t sn, const dfl_tables *t,
                             uint8_t *__counted_by(out_end) dst, size_t out_end,
                             size_t *outp, int bmi2) {
    const uint32_t litmask = (1u << DFL_LITLEN_TABLEBITS) - 1;
    const uint32_t distmask = (1u << DFL_DIST_TABLEBITS) - 1;
    uint64_t bits, saved;
    uint32_t cnt, ovr, e;
    size_t pos, op, length, dist;

    if (sn - br->pos >= DFL_FAST_IN && out_end - *outp >= DFL_FAST_OUT) {
        int r;
#if DFL_HAVE_BMI2
        if (bmi2)
            r = dfl_fast_bmi2(br, src, sn, t, dst, out_end, outp);
        else
#endif
            r = dfl_fast_generic(br, src, sn, t, dst, out_end, outp);
        if (r != 0) return r > 0;
    }
    (void)bmi2;
    bits = br->bits;
    cnt = br->cnt;
    ovr = br->ovr;
    pos = br->pos;
    op = *outp;
#define DFL_SUB(table, x) \
    (table)[(((x) >> 16) & 0x7FFF) + \
            (uint32_t)(bits & ((1u << (((x) >> 8) & 0xF)) - 1))]
    /* Exact loop: the input tail and the last DFL_FAST_OUT bytes of output. */
    for (;;) {
        if (!br_fill(&bits, &cnt, &pos, &ovr, src, sn)) return 0;
        e = t->litlen[bits & litmask];
        if (e & DE_EXC) {
            if (!(e & DE_SUB)) goto exceptional;
            bits >>= (e & 0xFF);
            cnt -= e & 0xFF;
            e = DFL_SUB(t->litlen, e);
            if (e & DE_EXC) goto exceptional;
        }
        saved = bits;
        bits >>= (e & 0xFF);
        cnt -= e & 0xFF;
        if (e & DE_LITERAL) {
            if (op >= out_end) return 0;
            dst[op++] = (uint8_t)(e >> 16);
            continue;
        }
        length = (e >> 16) + (size_t)((saved & ((UINT64_C(1) << (e & 0xFF)) - 1)) >>
                                      ((e >> 8) & 0xF));
        if (!br_fill(&bits, &cnt, &pos, &ovr, src, sn)) return 0;
        e = t->dist[bits & distmask];
        if (e & DE_EXC) {
            if (!(e & DE_SUB)) return 0;
            bits >>= (e & 0xFF);
            cnt -= e & 0xFF;
            e = t->dist[((e >> 16) & 0x7FFF) +
                        (uint32_t)(bits & ((1u << ((e >> 8) & 0xF)) - 1))];
            if (e & DE_EXC) return 0;
        }
        saved = bits;
        bits >>= (e & 0xFF);
        cnt -= e & 0xFF;
        dist = (e >> 16) + (size_t)((saved & ((UINT64_C(1) << (e & 0xFF)) - 1)) >>
                                    ((e >> 8) & 0xF));
        if (dist > op || length > out_end - op) return 0;
        copy_match(dst, out_end, op, length, dist);
        op += length;
    }

#undef DFL_SUB
exceptional: /* e is a literal/length entry that is neither */
    if (!(e & DE_EOB)) return 0;
    bits >>= (e & 0xFF);
    cnt -= e & 0xFF;
    br->bits = bits;
    br->cnt = cnt;
    br->ovr = ovr;
    br->pos = pos;
    *outp = op;
    return 1;
}

/* Take n (<= 32) bits; the caller has filled the buffer. */
DFL_INLINE uint32_t br_take(dfl_br *br, unsigned n) {
    uint32_t v = (uint32_t)(br->bits & ((UINT64_C(1) << n) - 1));
    br->bits >>= n;
    br->cnt -= n;
    return v;
}

static int dfl_dynamic_tables(dfl_br *br, const uint8_t *__counted_by(sn) src,
                              size_t sn, dfl_tables *t) {
    uint32_t pre[DFL_PRECODE_ENOUGH];
    uint8_t pre_lens[DFL_CODELEN_CODES] = {0};
    uint8_t lens[DFL_LITLEN_CODES + DFL_DIST_CODES] = {0};
    int hlit, hdist, hclen, total, i;

    if (!br_fill(&br->bits, &br->cnt, &br->pos, &br->ovr, src, sn)) return 0;
    hlit = (int)br_take(br, 5) + 257;
    hdist = (int)br_take(br, 5) + 1;
    hclen = (int)br_take(br, 4) + 4;
    for (i = 0; i < hclen; ++i) {
        if (!br_fill(&br->bits, &br->cnt, &br->pos, &br->ovr, src, sn)) return 0;
        pre_lens[dfl_codelen_order[i]] = (uint8_t)br_take(br, 3);
    }
    if (!dfl_build(pre, DFL_PRECODE_ENOUGH, DFL_PRECODE_TABLEBITS, pre_lens,
                   DFL_CODELEN_CODES, 0))
        return 0;

    total = hlit + hdist;
    i = 0;
    while (i < total) {
        uint32_t e;
        int sym, repeat;
        uint8_t value;
        if (!br_fill(&br->bits, &br->cnt, &br->pos, &br->ovr, src, sn)) return 0;
        e = pre[br->bits & (DFL_PRECODE_ENOUGH - 1)];
        if (e & DE_EXC) return 0;
        br_take(br, e & 0xFF);
        sym = (int)(e >> 16);
        if (sym < 16) {
            lens[i++] = (uint8_t)sym;
            continue;
        }
        if (sym == 16) {
            if (i == 0) return 0;
            value = lens[i - 1];
            repeat = (int)br_take(br, 2) + 3;
        } else if (sym == 17) {
            value = 0;
            repeat = (int)br_take(br, 3) + 3;
        } else {
            value = 0;
            repeat = (int)br_take(br, 7) + 11;
        }
        while (repeat-- > 0 && i < total) lens[i++] = value;
    }
    return dfl_build(t->litlen, DFL_LITLEN_ENOUGH, DFL_LITLEN_TABLEBITS, lens,
                     hlit, 1) &&
           dfl_build(t->dist, DFL_DIST_ENOUGH, DFL_DIST_TABLEBITS, lens + hlit,
                     hdist, 2);
}

static int dfl_fixed_tables(dfl_tables *t) {
    uint8_t lens[DFL_LITLEN_CODES + DFL_DIST_CODES];
    int i;
    for (i = 0; i < 144; ++i) lens[i] = 8;
    for (; i < 256; ++i) lens[i] = 9;
    for (; i < 280; ++i) lens[i] = 7;
    for (; i < DFL_LITLEN_CODES; ++i) lens[i] = 8;
    for (i = 0; i < DFL_DIST_CODES; ++i) lens[DFL_LITLEN_CODES + i] = 5;
    return dfl_build(t->litlen, DFL_LITLEN_ENOUGH, DFL_LITLEN_TABLEBITS, lens,
                     DFL_LITLEN_CODES, 1) &&
           dfl_build(t->dist, DFL_DIST_ENOUGH, DFL_DIST_TABLEBITS,
                     lens + DFL_LITLEN_CODES, DFL_DIST_CODES, 2);
}

/* Stored block: hand the whole bytes left in the bit buffer back to the
 * input, then copy. */
static int dfl_stored_block(dfl_br *br, const uint8_t *__counted_by(sn) src,
                            size_t sn, uint8_t *__counted_by(out_end) dst,
                            size_t out_end, size_t *outp) {
    size_t len, nlen, real;
    br_take(br, br->cnt & 7);
    if (br->ovr > br->cnt / 8) return 0; /* the header used bytes past the end */
    real = br->cnt / 8 - br->ovr;
    br->pos -= real;
    br->bits = 0;
    br->cnt = 0;
    br->ovr = 0;
    if (sn - br->pos < 4) return 0;
    len = (size_t)src[br->pos] | ((size_t)src[br->pos + 1] << 8);
    nlen = (size_t)src[br->pos + 2] | ((size_t)src[br->pos + 3] << 8);
    br->pos += 4;
    if ((len ^ nlen) != 0xFFFF) return 0;
    if (sn - br->pos < len || out_end - *outp < len) return 0;
    if (len) memcpy(dst + *outp, src + br->pos, len);
    br->pos += len;
    *outp += len;
    return 1;
}

static int inflate_raw(const uint8_t *__counted_by(sn) src, size_t sn,
                       uint8_t *__counted_by(out_end) dst, size_t out_end,
                       size_t *dst_len) {
    dfl_br br;
    dfl_tables t;
    size_t out = 0;
    int final_block = 0;
    int bmi2 = (exr_cpu_caps() & EXR_CAP_BMI2) != 0;

    br.bits = 0;
    br.cnt = 0;
    br.ovr = 0;
    br.pos = 0;
    while (!final_block) {
        uint32_t type;
        if (!br_fill(&br.bits, &br.cnt, &br.pos, &br.ovr, src, sn)) return 0;
        final_block = (int)br_take(&br, 1);
        type = br_take(&br, 2);
        if (type == 0) {
            if (!dfl_stored_block(&br, src, sn, dst, out_end, &out)) return 0;
            continue;
        }
        if (type == 1) {
            if (!dfl_fixed_tables(&t)) return 0;
        } else if (type == 2) {
            if (!dfl_dynamic_tables(&br, src, sn, &t)) return 0;
        } else {
            return 0;
        }
        if (!dfl_huffman_block(&br, src, sn, &t, dst, out_end, &out, bmi2))
            return 0;
    }
    /* Every bit used must have come from the input. */
    if (br.ovr > br.cnt / 8) return 0;
    *dst_len = out;
    return 1;
}

exr_result exr_inflate_zlib(const uint8_t *__counted_by(src_size) src, size_t src_size,
                            uint8_t *__counted_by(dst_cap) dst, size_t dst_cap,
                            size_t *out_size) {
    uint8_t cmf, flg;
    size_t len;
    uint32_t expected;
    if (out_size) *out_size = 0;
    if (src_size < 6) return EXR_ERROR_CORRUPT;
    cmf = src[0];
    flg = src[1];
    if ((cmf & 0x0F) != 8 || (cmf >> 4) > 7) return EXR_ERROR_CORRUPT;
    if ((((uint32_t)cmf << 8) | flg) % 31 != 0) return EXR_ERROR_CORRUPT;
    /* No dictionary is supplied by the EXR codecs. */
    if (flg & 0x20) return EXR_ERROR_CORRUPT;
    len = 0;
    if (!inflate_raw(src + 2, src_size - 6, dst, dst_cap, &len))
        return EXR_ERROR_CORRUPT;
    expected = ((uint32_t)src[src_size - 4] << 24) |
               ((uint32_t)src[src_size - 3] << 16) |
               ((uint32_t)src[src_size - 2] << 8) |
               (uint32_t)src[src_size - 1];
    if (exr_adler32(dst, len, 1) != expected) return EXR_ERROR_CORRUPT;
    if (out_size) *out_size = len;
    return EXR_SUCCESS;
}

/* ===========================================================================
 * DEFLATE encoder
 *
 * The Huffman table construction and dynamic-block header emission are ported
 * from fpng (Richard Geldreich, Jr.) - public domain / Unlicense; those routines
 * in turn derive from the 2011 public-domain miniz and the minimum-redundancy
 * code-length function by Alistair Moffat & Jyrki Katajainen (1996, public
 * domain). The LZ77 match finder and the generic (non-PNG) token emitter are
 * original to TinyEXR. See the top-level NOTICE file.
 * ========================================================================= */


uint32_t exr_adler32(const uint8_t *__counted_by(n) data, size_t n,
                              uint32_t adler) {
    /* Nothing to add; and an empty span may point one past its buffer, which
     * Safe C refuses to pass as the table's single-object pointer. */
    if (n == 0) return adler;
    exr_simd_init();
    return exr_simd_call_adler32(data, n, adler);
}

uint32_t exr_adler32_scalar(const uint8_t *__counted_by(n) data, size_t n,
                            uint32_t adler) {
    uint32_t s1 = adler & 0xffff, s2 = (adler >> 16) & 0xffff;
    size_t i = 0;
    while (i < n) {
        size_t block = n - i > 5552 ? 5552 : n - i, end = i + block;
        for (; i < end; ++i) {
            s1 += data[i];
            s2 += s1;
        }
        s1 %= 65521;
        s2 %= 65521;
    }
    return (s2 << 16) | s1;
}

/* --- bit writer (LSB-first) --- */
/* The destination span travels with each call (a struct field cannot hold a
 * borrowed buffer under Safe C); cap is its length. */
typedef struct {
    size_t cap, ofs;
    uint64_t buf;
    int bits;
    int err;
} bitw;

/* Store the whole bytes of the buffer: one 8-byte store when there is room,
 * byte by byte near the end of the output. */
static void bw_drain(bitw *w, uint8_t *__counted_by(cap) dst, size_t cap) {
    (void)cap; /* bound only under Safe C: cap == w->cap */
    if (w->cap - w->ofs >= 8) {
        uint64_t v = w->buf;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
        v = __builtin_bswap64(v);
#endif
        memcpy(dst + w->ofs, &v, 8);
        w->ofs += (size_t)(w->bits >> 3);
        w->buf = (w->bits & ~7) == 64 ? 0 : w->buf >> (w->bits & ~7);
        w->bits &= 7;
        return;
    }
    while (w->bits >= 8) {
        if (w->ofs >= w->cap) { w->err = 1; w->bits = 0; return; }
        dst[w->ofs++] = (uint8_t)w->buf;
        w->buf >>= 8;
        w->bits -= 8;
    }
}

/* Append n <= 32 bits; the buffer holds fewer than 32 between calls. */
DFL_INLINE void bw_put(bitw *w, uint8_t *__counted_by(cap) dst, size_t cap,
                       uint32_t val, int n) {
    w->buf |= ((uint64_t)val) << w->bits;
    w->bits += n;
    if (w->bits >= 32) bw_drain(w, dst, cap);
}
static void bw_flush(bitw *w, uint8_t *__counted_by(cap) dst, size_t cap) {
    (void)cap; /* bound only under Safe C: cap == w->cap */
    while (w->bits > 0) {
        if (w->ofs >= w->cap) { w->err = 1; return; }
        dst[w->ofs++] = (uint8_t)w->buf;
        w->buf >>= 8;
        w->bits -= 8;
    }
    w->bits = 0;
    w->buf = 0;
}

/* --- fpng Huffman table construction --- */
#define DEFL_MAX_HUFF_TABLES 3
#define DEFL_MAX_HUFF_SYMBOLS 288
#define DEFL_MAX_HUFF_SYMBOLS_0 288
#define DEFL_MAX_HUFF_SYMBOLS_1 32
#define DEFL_MAX_HUFF_SYMBOLS_2 19
#define DEFL_MAX_SUPPORTED_HUFF_CODESIZE 32

/* Counts are 32-bit: a 16-bit count wraps to 0 after 65536 uses, which would
 * leave a used symbol without a code. */
typedef struct {
    uint32_t count[DEFL_MAX_HUFF_TABLES][DEFL_MAX_HUFF_SYMBOLS];
    uint16_t codes[DEFL_MAX_HUFF_TABLES][DEFL_MAX_HUFF_SYMBOLS];
    uint8_t sizes[DEFL_MAX_HUFF_TABLES][DEFL_MAX_HUFF_SYMBOLS];
} defl_huff;

#include "exr_deflate_trust.h"

typedef struct {
    uint32_t key;
    uint32_t sym;
} sym_freq;

static void radix_pass(uint32_t num, uint32_t shift,
                       const uint32_t *__counted_by(256) ph,
                       const sym_freq *__counted_by(DEFL_MAX_HUFF_SYMBOLS) from,
                       sym_freq *__counted_by(DEFL_MAX_HUFF_SYMBOLS) to) {
    uint32_t ofs[256], cofs = 0, i;
    for (i = 0; i < 256; ++i) { ofs[i] = cofs; cofs += ph[i]; }
    for (i = 0; i < num; ++i) to[ofs[(from[i].key >> shift) & 0xff]++] = from[i];
}

/* Sorts a[0..num) by key (stable LSD radix, 8 bits per pass, skipping the
 * passes whose digit is the same for every key); b is scratch. The result is
 * always left in a. */
static void radix_sort_syms(uint32_t num, sym_freq *__counted_by(DEFL_MAX_HUFF_SYMBOLS) a,
                            sym_freq *__counted_by(DEFL_MAX_HUFF_SYMBOLS) b) {
    uint32_t hist[256], i, pass, passes = 1, maxkey = 0;
    int in_a = 1;
    for (i = 0; i < num; ++i) maxkey |= a[i].key;
    while (passes < 4 && (maxkey >> (8 * passes))) ++passes;
    for (pass = 0; pass < passes; ++pass) {
        uint32_t shift = pass * 8;
        memset(hist, 0, sizeof(hist));
        if (in_a)
            for (i = 0; i < num; ++i) hist[(a[i].key >> shift) & 0xff]++;
        else
            for (i = 0; i < num; ++i) hist[(b[i].key >> shift) & 0xff]++;
        if (num && hist[((in_a ? a[0].key : b[0].key) >> shift) & 0xff] == num)
            continue;
        if (in_a)
            radix_pass(num, shift, hist, a, b);
        else
            radix_pass(num, shift, hist, b, a);
        in_a = !in_a;
    }
    if (!in_a) memcpy(a, b, sizeof(sym_freq) * num);
}

static void calc_min_redundancy(sym_freq *__counted_by(DEFL_MAX_HUFF_SYMBOLS) A, int n) {
    int root, leaf, next, avbl, used, dpth;
    if (n == 0) return;
    if (n == 1) { A[0].key = 1; return; }
    A[0].key = A[0].key + A[1].key;
    root = 0; leaf = 2;
    for (next = 1; next < n - 1; ++next) {
        if (leaf >= n || A[root].key < A[leaf].key) {
            A[next].key = A[root].key;
            A[root++].key = (uint32_t)next;
        } else
            A[next].key = A[leaf++].key;
        if (leaf >= n || (root < next && A[root].key < A[leaf].key)) {
            A[next].key = A[next].key + A[root].key;
            A[root++].key = (uint32_t)next;
        } else
            A[next].key = A[next].key + A[leaf++].key;
    }
    A[n - 2].key = 0;
    for (next = n - 3; next >= 0; --next) A[next].key = A[A[next].key].key + 1;
    avbl = 1; used = dpth = 0; root = n - 2; next = n - 1;
    while (avbl > 0) {
        while (root >= 0 && (int)A[root].key == dpth) { used++; root--; }
        while (avbl > used) { A[next--].key = (uint32_t)dpth; avbl--; }
        avbl = 2 * used; dpth++; used = 0;
    }
}

static void enforce_max_code_size(int *__counted_by(1 + DEFL_MAX_SUPPORTED_HUFF_CODESIZE) num_codes,
                                  int len, int max_size) {
    int i;
    uint32_t total = 0;
    if (len <= 1) return;
    for (i = max_size + 1; i <= DEFL_MAX_SUPPORTED_HUFF_CODESIZE; ++i)
        num_codes[max_size] += num_codes[i];
    for (i = max_size; i > 0; --i) total += ((uint32_t)num_codes[i]) << (max_size - i);
    while (total != (1UL << max_size)) {
        num_codes[max_size]--;
        for (i = max_size - 1; i > 0; --i)
            if (num_codes[i]) { num_codes[i]--; num_codes[i + 1] += 2; break; }
        total--;
    }
}

static void optimize_huffman_table(defl_huff *d, int tab, int tlen, int limit,
                                   int static_table) {
    int i, j, l, num_codes[1 + DEFL_MAX_SUPPORTED_HUFF_CODESIZE];
    uint32_t next_code[DEFL_MAX_SUPPORTED_HUFF_CODESIZE + 1];
    memset(num_codes, 0, sizeof(num_codes));
    if (static_table) {
        for (i = 0; i < tlen; ++i) num_codes[d->sizes[tab][i]]++;
    } else {
        sym_freq syms0[DEFL_MAX_HUFF_SYMBOLS], syms1[DEFL_MAX_HUFF_SYMBOLS];
        int used = 0;
        for (i = 0; i < tlen; ++i)
            if (d->count[tab][i]) {
                syms0[used].key = d->count[tab][i];
                syms0[used++].sym = (uint32_t)i;
            }
        radix_sort_syms((uint32_t)used, syms0, syms1);
        calc_min_redundancy(syms0, used);
        /* With 32-bit counts a depth can exceed the array; depths past the
         * limit are folded into it by enforce_max_code_size anyway. */
        for (i = 0; i < used; ++i)
            num_codes[syms0[i].key > DEFL_MAX_SUPPORTED_HUFF_CODESIZE
                          ? DEFL_MAX_SUPPORTED_HUFF_CODESIZE
                          : syms0[i].key]++;
        enforce_max_code_size(num_codes, used, limit);
        memset(d->sizes[tab], 0, sizeof(d->sizes[tab]));
        memset(d->codes[tab], 0, sizeof(d->codes[tab]));
        for (i = 1, j = used; i <= limit; ++i)
            for (l = num_codes[i]; l > 0; --l) d->sizes[tab][syms0[--j].sym] = (uint8_t)i;
    }
    next_code[1] = 0;
    for (j = 0, i = 2; i <= limit; ++i) next_code[i] = j = ((j + num_codes[i - 1]) << 1);
    for (i = 0; i < tlen; ++i) {
        uint32_t rev = 0, code, cs;
        if ((cs = d->sizes[tab][i]) == 0) continue;
        code = next_code[cs]++;
        for (l = cs; l > 0; --l, code >>= 1) rev = (rev << 1) | (code & 1);
        d->codes[tab][i] = (uint16_t)rev;
    }
}

static const uint8_t g_swizzle[19] = {16, 17, 18, 0, 8, 7, 9,  6, 10, 5,
                                      11, 4, 12, 3, 13, 2, 14, 1, 15};

/* Emit BTYPE=dynamic header + packed code lengths. Returns 1 on success. */
static int start_dynamic_block(defl_huff *d, bitw *w, uint8_t *__counted_by(cap) dst,
                               size_t cap) {
    int num_lit, num_dist, num_bl, i;
    uint8_t cstp[DEFL_MAX_HUFF_SYMBOLS_0 + DEFL_MAX_HUFF_SYMBOLS_1];
    uint8_t packed[DEFL_MAX_HUFF_SYMBOLS_0 + DEFL_MAX_HUFF_SYMBOLS_1];
    int total, npacked = 0, rle_z = 0, rle_r = 0, prev = 0xff, idx;

    d->count[0][256] = 1;
    optimize_huffman_table(d, 0, DEFL_MAX_HUFF_SYMBOLS_0, DFL_MAX_BITS, 0);
    optimize_huffman_table(d, 1, DEFL_MAX_HUFF_SYMBOLS_1, DFL_MAX_BITS, 0);

    for (num_lit = 286; num_lit > 257; --num_lit) if (d->sizes[0][num_lit - 1]) break;
    for (num_dist = 30; num_dist > 1; --num_dist) if (d->sizes[1][num_dist - 1]) break;

    memcpy(cstp, &d->sizes[0][0], (size_t)num_lit);
    memcpy(cstp + num_lit, &d->sizes[1][0], (size_t)num_dist);
    total = num_lit + num_dist;
    memset(&d->count[2][0], 0, sizeof(uint32_t) * DEFL_MAX_HUFF_SYMBOLS_2);

#define RLE_PREV()                                                            \
    do {                                                                      \
        if (rle_r) {                                                          \
            if (rle_r < 3) {                                                  \
                d->count[2][prev] += (uint32_t)rle_r;                         \
                while (rle_r--) packed[npacked++] = (uint8_t)prev;            \
            } else {                                                          \
                d->count[2][16]++;                                            \
                packed[npacked++] = 16;                                       \
                packed[npacked++] = (uint8_t)(rle_r - 3);                     \
            }                                                                 \
            rle_r = 0;                                                        \
        }                                                                     \
    } while (0)
#define RLE_ZERO()                                                            \
    do {                                                                      \
        if (rle_z) {                                                          \
            if (rle_z < 3) {                                                  \
                d->count[2][0] += (uint32_t)rle_z;                            \
                while (rle_z--) packed[npacked++] = 0;                        \
            } else if (rle_z <= 10) {                                         \
                d->count[2][17]++;                                            \
                packed[npacked++] = 17;                                       \
                packed[npacked++] = (uint8_t)(rle_z - 3);                     \
            } else {                                                          \
                d->count[2][18]++;                                            \
                packed[npacked++] = 18;                                       \
                packed[npacked++] = (uint8_t)(rle_z - 11);                    \
            }                                                                 \
            rle_z = 0;                                                        \
        }                                                                     \
    } while (0)

    for (i = 0; i < total; ++i) {
        uint8_t cs = cstp[i];
        if (!cs) {
            RLE_PREV();
            if (++rle_z == 138) RLE_ZERO();
        } else {
            RLE_ZERO();
            if (cs != prev) {
                RLE_PREV();
                d->count[2][cs]++;
                packed[npacked++] = cs;
            } else if (++rle_r == 6) {
                RLE_PREV();
            }
        }
        prev = cs;
    }
    if (rle_r) RLE_PREV(); else RLE_ZERO();
#undef RLE_PREV
#undef RLE_ZERO

    optimize_huffman_table(d, 2, DEFL_MAX_HUFF_SYMBOLS_2, 7, 0);

    bw_put(w, dst, cap, 2, 2); /* BTYPE = 2 (dynamic); BFINAL emitted by caller */
    bw_put(w, dst, cap, (uint32_t)(num_lit - 257), 5);
    bw_put(w, dst, cap, (uint32_t)(num_dist - 1), 5);

    for (num_bl = 18; num_bl >= 0; --num_bl)
        if (d->sizes[2][g_swizzle[num_bl]]) break;
    num_bl = (num_bl + 1 < 4) ? 4 : (num_bl + 1);
    bw_put(w, dst, cap, (uint32_t)(num_bl - 4), 4);
    for (i = 0; i < num_bl; ++i) bw_put(w, dst, cap, d->sizes[2][g_swizzle[i]], 3);

    for (idx = 0; idx < npacked;) {
        uint32_t code = packed[idx++];
        bw_put(w, dst, cap, d->codes[2][code], d->sizes[2][code]);
        if (code >= 16) {
            static const int ex[3] = {2, 3, 7};
            bw_put(w, dst, cap, packed[idx++], ex[code - 16]);
        }
    }
    return !w->err;
}

/* --- LZ77 (greedy hash-chain) --- */
#define ENC_MIN_MATCH 3
#define ENC_MAX_MATCH 258
#define ENC_WIN 32768
#define ENC_HASH_SIZE (1 << 15)
/* Hash-chain probe depth and "good enough" match length. These trade ratio for
 * speed; the values below target libdeflate level-4-ish throughput (the codec
 * still emits valid DEFLATE, so correctness is unaffected). */
#define ENC_MAX_CHAIN 16
#define ENC_NICE_LEN 30
/* Blocks end by ENC_BLOCK_SOFT_MAX bytes and are at least ENC_BLOCK_MIN
 * bytes (unless the input is shorter), as in libdeflate. */
#define ENC_BLOCK_SOFT_MAX 300000

#define ENC_BLOCK_MIN 5000

/* Length of the common prefix of s1[0..maxlen) and s2[0..maxlen), compared a
 * machine word at a time (the dominant cost of the LZ parse). */
DFL_INLINE size_t enc_match_len(const uint8_t *__counted_by(maxlen) s1,
                                const uint8_t *__counted_by(maxlen) s2,
                                size_t maxlen) {
    size_t l = 0;
#if defined(__GNUC__) || defined(__clang__)
    while (l + 8 <= maxlen) {
        uint64_t a, b, z;
        memcpy(&a, s1 + l, 8);
        memcpy(&b, s2 + l, 8);
        z = a ^ b;
        if (z) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
            return l + (size_t)(__builtin_clzll(z) >> 3);
#else
            return l + (size_t)(__builtin_ctzll(z) >> 3);
#endif
        }
        l += 8;
    }
#endif
    while (l < maxlen && s1[l] == s2[l]) ++l;
    return l;
}

/* Length slot (0..28) of match lengths 3..258. */
static const uint8_t enc_len_slot[259] = {
    0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12,
    12, 12, 12, 13, 13, 13, 13, 14, 14, 14, 14, 15, 15, 15, 15, 16, 16, 16, 16, 16,
    16, 16, 16, 17, 17, 17, 17, 17, 17, 17, 17, 18, 18, 18, 18, 18, 18, 18, 18, 19,
    19, 19, 19, 19, 19, 19, 19, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
    20, 20, 20, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 22,
    22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 23, 23, 23, 23, 23,
    23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 24, 24, 24, 24, 24, 24, 24, 24, 24,
    24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24,
    24, 24, 24, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25,
    25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 25, 26, 26, 26, 26, 26,
    26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26,
    26, 26, 26, 26, 26, 26, 26, 27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 27,
    27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 27, 28};
DFL_INLINE int len_code(int L) { return enc_len_slot[L]; }
DFL_INLINE int dist_code(int D) {
    int msb;
    if (D < 5) return D - 1;
#if defined(__GNUC__) || defined(__clang__)
    msb = 31 - __builtin_clz((unsigned int)D);
#else
    msb = 0;
    while ((1u << (msb + 1)) <= (unsigned int)D) ++msb;
#endif
    {
        int base = 1 << msb;
        if (D == base) return (msb << 1) - 1;
        return (msb << 1) + (D > base + (base >> 1));
    }
}

/* Parse output, as libdeflate's sequences: a run of literals (read back from
 * the input) followed by one match; the last sequence has len 0 and ends the
 * input. There are at most n / 3 + 1. */
typedef struct {
    uint32_t litrun;
    uint16_t len;
    uint16_t dist;
} tok;

DFL_INLINE size_t enc_seq_cap(size_t n) { return n / 3 + 2; }

/* 4-byte multiplicative hash -> top `hbits` bits (Fibonacci hashing). Higher
 * quality than the old 3-byte xor, so fewer chain probes are wasted. */
DFL_INLINE uint32_t enc_hash(const uint8_t *__counted_by(4) p, int shift) {
    uint32_t v;
    memcpy(&v, p, 4);
    return (v * 2654435761u) >> shift;
}

/* Produce token list for src[0..n). Returns token count, or (size_t)-1. */
/* Owned typed scratch (sizes checked by the caller). */
static int16_t *_Owned _Nullable __counted_by(n)
enc_alloc_i16(const exr_allocator *a, size_t n) {
    __unsafe { return __unsafe_forge_bidi_indexable(int16_t *,
        exr_malloc(a, sizeof(int16_t) * (n ? n : 1)), sizeof(int16_t) * n); }
}

/* Positions are stored as int16 relative to a base that moves by the window
 * every 32 KiB (libdeflate's matchfinder_rebase): entries still inside the
 * window shift down, older ones saturate to the empty value INT16_MIN. */
static void enc_rebase(int16_t *__counted_by(m) t, size_t m) {
    size_t k;
    for (k = 0; k < m; ++k)
        t[k] = t[k] >= 0 ? (int16_t)(t[k] - ENC_WIN) : (int16_t)INT16_MIN;
}

static tok *_Owned _Nullable __counted_by(n)
enc_alloc_tok(const exr_allocator *a, size_t n) {
    __unsafe { return __unsafe_forge_bidi_indexable(tok *,
        exr_malloc(a, sizeof(tok) * (n ? n : 1)), sizeof(tok) * n); }
}

DFL_INLINE uint32_t enc_load32(const uint8_t *__counted_by(4) p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

/* Greedy parse with hash chains on 4-byte sequences plus a one-entry table of
 * 3-byte sequences, after libdeflate's hc_matchfinder (MIT; see NOTICE). A
 * length-3 match is taken only within 4096 bytes. (libdeflate's minimum
 * length from the count of distinct literals made EXR data larger.) The parse
 * does not depend on block boundaries. Modelled in lean/Exr/DeflateLzParse.lean
 * (make deflate-enc-diff). */
static size_t lz_parse(const exr_allocator *a, const uint8_t *__counted_by(n) src,
                       size_t n, tok *__counted_by(ncap) toks, size_t ncap) {
    int16_t *_Owned _Nullable head = NULL;
    int16_t *_Owned _Nullable head3 = NULL;
    int16_t *_Owned _Nullable prev = NULL;
    size_t i = 0, ntok = 0, base = 0, k;
    uint32_t litrun = 0;
    uint32_t nh4 = 0, nh3 = 0; /* hashes of position i, computed ahead */
    size_t pmask = 0;
    int hbits = 10, h3bits;
    size_t hsize, h3size;
    int shift, shift3;
    while (hbits < 16 && ((size_t)2 << hbits) < n) ++hbits;
    h3bits = hbits > 15 ? 15 : hbits;
    hsize = (size_t)1 << hbits;
    h3size = (size_t)1 << h3bits;
    shift = 32 - hbits;
    shift3 = 32 - h3bits;

    head = enc_alloc_i16(a, hsize);
    head3 = enc_alloc_i16(a, h3size);
    /* Chain links live in a ring of at least min(n, window) entries: no
     * candidate is that far back. */
    while (pmask + 1 < ENC_WIN && pmask + 1 < n) pmask = pmask * 2 + 1;
    prev = enc_alloc_i16(a, pmask + 1);
    if (!head || !head3 || !prev) {
        exr_safec_free(a, head);
        exr_safec_free(a, head3);
        exr_safec_free(a, prev);
        return (size_t)-1;
    }
    /* Empty is INT16_MIN: never above the cutoff, cur - ENC_WIN >= INT16_MIN. */
    for (k = 0; k < hsize; ++k) head[k] = INT16_MIN;
    for (k = 0; k < h3size; ++k) head3[k] = INT16_MIN;
    if (n >= 5) {
        uint32_t sq = enc_load32(src);
        nh4 = (sq * 2654435761u) >> shift;
        nh3 = ((sq & 0xFFFFFF) * 2654435761u) >> shift3;
    }

    while (i < n) {
        size_t best_len = 0, best_dist = 0;
        if (n - i >= 5) {
            size_t maxlen = n - i;
            uint32_t seq4 = enc_load32(src + i);
            uint32_t h4 = nh4, h3 = nh3;
            int32_t cur, cutoff, c3, c4;
            int depth = ENC_MAX_CHAIN;
            if (i - base == ENC_WIN) {
                enc_rebase(head, hsize);
                enc_rebase(head3, h3size);
                enc_rebase(prev, pmask + 1);
                base += ENC_WIN;
            }
            cur = (int32_t)(i - base);
            cutoff = cur - ENC_WIN;
            c3 = head3[h3];
            c4 = head[h4];
            if (maxlen > ENC_MAX_MATCH) maxlen = ENC_MAX_MATCH;
            head3[h3] = (int16_t)cur;
            prev[i & pmask] = (int16_t)c4;
            head[h4] = (int16_t)cur;
            if (n - i >= 6) { /* the next position's buckets */
                uint32_t sq = enc_load32(src + i + 1);
                nh4 = (sq * 2654435761u) >> shift;
                nh3 = ((sq & 0xFFFFFF) * 2654435761u) >> shift3;
                DFL_PREFETCHW(&head[nh4]);
                DFL_PREFETCHW(&head3[nh3]);
            }
            /* As hc_matchfinder_longest_match: no 3-byte candidate in the
             * window means no search; find a 4-byte match, then only
             * candidates that agree at both ends of a longer one. */
            if (c3 > cutoff) {
                size_t cand;
                size_t p3 = (size_t)((int64_t)base + c3);
                if ((enc_load32(src + p3) & 0xFFFFFF) == (seq4 & 0xFFFFFF)) {
                    best_len = 3;
                    best_dist = i - p3;
                }
                for (;;) {
                    if (c4 <= cutoff) goto done;
                    cand = (size_t)((int64_t)base + c4);
                    if (enc_load32(src + cand) == seq4) break;
                    c4 = prev[cand & pmask];
                    if (--depth == 0) goto done;
                }
                best_len = 4 + enc_match_len(src + cand + 4, src + i + 4, maxlen - 4);
                best_dist = i - cand;
                if (best_len >= ENC_NICE_LEN) goto done;
                c4 = prev[cand & pmask];
                if (--depth == 0) goto done;
                for (;;) {
                    size_t l;
                    for (;;) {
                        if (c4 <= cutoff) goto done;
                        cand = (size_t)((int64_t)base + c4);
                        if (best_len < maxlen &&
                            enc_load32(src + cand + best_len - 3) ==
                                enc_load32(src + i + best_len - 3) &&
                            enc_load32(src + cand) == seq4)
                            break;
                        c4 = prev[cand & pmask];
                        if (--depth == 0) goto done;
                    }
                    l = 4 + enc_match_len(src + cand + 4, src + i + 4, maxlen - 4);
                    if (l > best_len) {
                        best_len = l;
                        best_dist = i - cand;
                        if (best_len >= ENC_NICE_LEN) goto done;
                    }
                    c4 = prev[cand & pmask];
                    if (--depth == 0) goto done;
                }
            }
        done:
            if (best_len > maxlen) best_len = maxlen;
        }

        if (best_len >= ENC_MIN_MATCH && (best_len > 3 || best_dist <= 4096)) {
            size_t j, end;
            if (ntok + 1 >= ncap) break; /* cannot happen: ncap > n / 3 + 1 */
            toks[ntok].litrun = litrun;
            toks[ntok].len = (uint16_t)best_len;
            toks[ntok].dist = (uint16_t)best_dist;
            ntok++;
            litrun = 0;
            /* insert the covered positions (the first is already in) */
            end = i + best_len;
            if (end + 5 > n) end = n >= 5 ? n - 4 : 0;
            /* nh4/nh3 hold the hashes of i + 1 */
            j = i + 1;
            while (j < end) {
                /* up to the next rebase point without checking each step */
                size_t lim = end < base + ENC_WIN ? end : base + ENC_WIN;
                int16_t rel = (int16_t)(j - base);
                if (j == base + ENC_WIN) {
                    enc_rebase(head, hsize);
                    enc_rebase(head3, h3size);
                    enc_rebase(prev, pmask + 1);
                    base += ENC_WIN;
                    continue;
                }
                for (; j < lim; ++j, ++rel) {
                    uint32_t sq;
                    head3[nh3] = rel;
                    prev[j & pmask] = head[nh4];
                    head[nh4] = rel;
                    sq = enc_load32(src + j + 1);
                    nh4 = (sq * 2654435761u) >> shift;
                    nh3 = ((sq & 0xFFFFFF) * 2654435761u) >> shift3;
                }
            }
            DFL_PREFETCHW(&head[nh4]);
            DFL_PREFETCHW(&head3[nh3]);
            i += best_len;
        } else {
            litrun++;
            i++;
        }
    }
    if (i < n || ntok >= ncap) { /* unreachable, see above */
        exr_safec_free(a, head);
        exr_safec_free(a, head3);
        exr_safec_free(a, prev);
        return (size_t)-1;
    }
    toks[ntok].litrun = litrun;
    toks[ntok].len = 0;
    toks[ntok].dist = 0;
    ntok++;
    exr_safec_free(a, head);
    exr_safec_free(a, head3);
    exr_safec_free(a, prev);
    return ntok;
}

uint32_t exr_deflate_debug_hash(const uint8_t *__counted_by(4) p, int shift) {
    return enc_hash(p, shift);
}

size_t exr_deflate_debug_match_len(const uint8_t *__counted_by(maxlen) a,
                                   const uint8_t *__counted_by(maxlen) b, size_t maxlen) {
    return enc_match_len(a, b, maxlen);
}

size_t exr_deflate_debug_tokens(const exr_allocator *a, const uint8_t *__counted_by(n) src,
                                size_t n, uint16_t *__counted_by(cap) lens,
                                uint16_t *__counted_by(cap) dists, size_t cap) {
    size_t ncap = enc_seq_cap(n);
    tok *_Owned _Nullable toks = enc_alloc_tok(a, ncap);
    size_t nseq, i, k, b = 0, nt = 0;
    if (!toks) return (size_t)-1;
    nseq = lz_parse(a, src, n, toks, ncap);
    if (nseq == (size_t)-1) {
        exr_safec_free(a, toks);
        return (size_t)-1;
    }
    /* expand to one token per literal or match */
    for (i = 0; i < nseq; ++i) {
        for (k = 0; k < toks[i].litrun; ++k, ++nt, ++b) {
            if (nt < cap) {
                lens[nt] = 0;
                dists[nt] = src[b];
            }
        }
        if (toks[i].len) {
            if (nt < cap) {
                lens[nt] = toks[i].len;
                dists[nt] = toks[i].dist;
            }
            nt++;
            b += toks[i].len;
        }
    }
    exr_safec_free(a, toks);
    return nt;
}

/* Block splitting after libdeflate (MIT; see NOTICE): literals are observed
 * by their top two and lowest bits, matches as short or long; every 512
 * observations past ENC_BLOCK_MIN bytes the new distribution is compared with
 * the block's so far, and the block ends when they differ enough. */
#define ENC_OBS_TYPES 10
typedef struct {
    uint32_t obs[ENC_OBS_TYPES], new_obs[ENC_OBS_TYPES];
    uint32_t num_obs, num_new;
} enc_split;

static int enc_split_check(enc_split *st, size_t block_len) {
    int i;
    if (st->num_obs > 0) {
        uint32_t total = 0, items = st->num_obs + st->num_new, cutoff;
        for (i = 0; i < ENC_OBS_TYPES; ++i) {
            uint32_t expected = st->obs[i] * st->num_new;
            uint32_t actual = st->new_obs[i] * st->num_obs;
            total += actual > expected ? actual - expected : expected - actual;
        }
        cutoff = st->num_new * 200 / 512 * st->num_obs;
        if (block_len < 10000 && items < 8192)
            cutoff += (uint32_t)((uint64_t)cutoff * (8192 - items) / 8192);
        if (total + (uint32_t)(block_len / 4096) * st->num_obs >= cutoff) return 1;
    }
    for (i = 0; i < ENC_OBS_TYPES; ++i) {
        st->obs[i] += st->new_obs[i];
        st->new_obs[i] = 0;
    }
    st->num_obs += st->num_new;
    st->num_new = 0;
    return 0;
}

/* Find the end of the block that starts at sequence t0 / byte b0: returns
 * the sequence index one past it, sets *bend to its byte end and counts its
 * symbols into d (zeroed by the caller). Blocks end between sequences. */
static size_t enc_block_end(const tok *__counted_by(ntok) toks, size_t ntok,
                            const uint8_t *__counted_by(n) src, size_t n,
                            size_t t0, size_t b0, size_t *bend, defl_huff *d) {
    enc_split st;
    size_t t = t0, b = b0, max_end;
    memset(&st, 0, sizeof(st));
    max_end = (n - b0 < ENC_BLOCK_SOFT_MAX + ENC_BLOCK_MIN) ? n : b0 + ENC_BLOCK_SOFT_MAX;
    while (t < ntok) {
        size_t r = toks[t].litrun, k;
        if (r > n - b) break; /* cannot happen: runs cover the input */
        for (k = 0; k < r; ++k) {
            uint32_t lit = src[b + k];
            st.new_obs[((lit >> 5) & 0x6) | (lit & 1)]++;
            d->count[0][lit]++;
        }
        st.num_new += (uint32_t)r;
        b += r;
        if (toks[t].len) {
            st.new_obs[8 + (toks[t].len >= 9)]++;
            st.num_new++;
            d->count[0][257 + len_code(toks[t].len)]++;
            d->count[1][dist_code(toks[t].dist)]++;
            b += toks[t].len;
        }
        ++t;
        if (b >= max_end) break;
        if (st.num_new >= 512 && b - b0 >= ENC_BLOCK_MIN && n - b >= ENC_BLOCK_MIN &&
            enc_split_check(&st, b - b0))
            break;
    }
    *bend = b;
    return t;
}

static void enc_put_tokens(bitw *w, uint8_t *__counted_by(cap) dst, size_t cap,
                           const defl_huff *h, const tok *__counted_by(ntok) toks,
                           size_t ntok, const uint8_t *__counted_by(n) src,
                           size_t n, size_t t0, size_t t1, size_t b) {
    size_t t;
    (void)ntok; /* bound only under Safe C */
    (void)n;
    for (t = t0; t < t1; ++t) {
        size_t r = toks[t].litrun, k = 0;
        /* two literals per put: at most 30 bits */
        for (; k + 2 <= r; k += 2) {
            int s0 = src[b + k], s1 = src[b + k + 1];
            bw_put(w, dst, cap,
                   h->codes[0][s0] | ((uint32_t)h->codes[0][s1] << h->sizes[0][s0]),
                   h->sizes[0][s0] + h->sizes[0][s1]);
        }
        if (k < r) {
            int s0 = src[b + k];
            bw_put(w, dst, cap, h->codes[0][s0], h->sizes[0][s0]);
        }
        b += r;
        if (toks[t].len) {
            int L = toks[t].len, D = toks[t].dist;
            int lc = len_code(L), dc = dist_code(D);
            int s = 257 + lc;
            /* code then extra bits, each pair in one put (<= 28 bits) */
            bw_put(w, dst, cap,
                   h->codes[0][s] |
                       ((uint32_t)(L - dfl_length_base[lc]) << h->sizes[0][s]),
                   h->sizes[0][s] + dfl_length_extra[lc]);
            bw_put(w, dst, cap,
                   h->codes[1][dc] |
                       ((uint32_t)(D - dfl_dist_base[dc]) << h->sizes[1][dc]),
                   h->sizes[1][dc] + dfl_dist_extra[dc]);
            b += (size_t)L;
        }
    }
    bw_put(w, dst, cap, h->codes[0][256], h->sizes[0][256]); /* EOB */
}

/* Bits of the block's symbols under the code lengths in h (EOB included). */
static uint64_t enc_payload_bits(const defl_huff *cnt, const defl_huff *h) {
    uint64_t bits = 0;
    int s;
    for (s = 0; s < 286; ++s) {
        uint64_t f = cnt->count[0][s];
        if (!f) continue;
        bits += f * h->sizes[0][s];
        if (s >= 257) bits += f * dfl_length_extra[s - 257];
    }
    for (s = 0; s < 30; ++s) {
        uint64_t f = cnt->count[1][s];
        if (f) bits += f * ((uint64_t)h->sizes[1][s] + dfl_dist_extra[s]);
    }
    return bits;
}

/* Write src[b0..b1) as stored blocks; the last one carries BFINAL if final. */
static void enc_put_stored(bitw *w, uint8_t *__counted_by(cap) dst, size_t cap,
                           const uint8_t *__counted_by(n) src, size_t n,
                           size_t b0, size_t b1, int final) {
    (void)n; /* bound only under Safe C */
    do {
        size_t len = b1 - b0 > 65535 ? 65535 : b1 - b0;
        int last = b0 + len == b1;
        bw_put(w, dst, cap, (uint32_t)(final && last), 1);
        bw_put(w, dst, cap, 0, 2);
        bw_flush(w, dst, cap);
        if (w->err || w->cap - w->ofs < 4 + len) {
            w->err = 1;
            return;
        }
        dst[w->ofs] = (uint8_t)len;
        dst[w->ofs + 1] = (uint8_t)(len >> 8);
        dst[w->ofs + 2] = (uint8_t)~len;
        dst[w->ofs + 3] = (uint8_t)(~len >> 8);
        if (len) memcpy(dst + w->ofs + 4, src + b0, len);
        w->ofs += 4 + len;
        b0 += len;
    } while (b0 < b1);
}

exr_result exr_deflate_zlib(const exr_allocator *a, const uint8_t *__counted_by(n) src,
                            size_t n, exr_out_buf *result) {
    tok *_Owned _Nullable toks = NULL;
    size_t ntok, t, cap, token_bytes, ncap = enc_seq_cap(n);
    defl_huff *_Owned _Nullable d = NULL;
    defl_huff *_Owned _Nullable st = NULL; /* fixed codes */
    bitw w;
    uint8_t *_Owned _Nullable out = NULL;
    uint32_t adler;

    result->size = 0;
    result->status = EXR_SUCCESS;
    /* Worst case: literals + headers + zlib framing. */
    if (exr_sc_add_ovf(n, n / 2, &cap) || exr_sc_add_ovf(cap, 512, &cap) ||
        exr_sc_mul_ovf(sizeof(tok), ncap, &token_bytes))
        return result->status = EXR_ERROR_OUT_OF_MEMORY;
    out = exr_safec_malloc_u8(a, cap);
    toks = enc_alloc_tok(a, ncap);
    d = enc_alloc_huff(a);
    st = enc_alloc_huff(a);
    if (!out || !toks || !d || !st) {
        exr_safec_free(a, out);
        exr_safec_free(a, toks);
        exr_safec_free(a, d);
        exr_safec_free(a, st);
        return result->status = EXR_ERROR_OUT_OF_MEMORY;
    }

    ntok = lz_parse(a, src, n, toks, ncap);
    if (ntok == (size_t)-1) {
        exr_safec_free(a, out);
        exr_safec_free(a, toks);
        exr_safec_free(a, d);
        exr_safec_free(a, st);
        return result->status = EXR_ERROR_OUT_OF_MEMORY;
    }

    /* zlib header */
    out[0] = 0x78;
    out[1] = 0x01;
    w.cap = cap;
    w.ofs = 2;
    w.buf = 0;
    w.bits = 0;
    w.err = 0;

    /* Fixed-code lengths (RFC 1951 3.2.6); the codes themselves are built
     * only if a fixed block is written. */
    for (t = 0; t < 288; ++t)
        st->sizes[0][t] = (uint8_t)(t < 144 ? 8 : t < 256 ? 9 : t < 280 ? 7 : 8);
    for (t = 0; t < 32; ++t) st->sizes[1][t] = 5;

    {
        size_t t0 = 0, b0 = 0;
        int st_codes = 0;
        do {
            size_t b1, t1;
            int final;
            bitw saved = w;
            uint64_t dyn_bits, fix_bits, stored_bits;
            size_t pieces;

            memset(d->count, 0, sizeof(d->count));
            t1 = enc_block_end(toks, ntok, src, n, t0, b0, &b1, d);
            final = t1 == ntok;
            pieces = (b1 - b0 + 65534) / 65535;
            /* at least one distance code so the header is always valid */
            {
                int any = 0, c;
                for (c = 0; c < 30; ++c) if (d->count[1][c]) { any = 1; break; }
                if (!any) d->count[1][0] = 1;
            }

            /* Dynamic: write the header, then compare the whole block's
             * cost with the fixed code and with stored blocks. */
            bw_put(&w, out, cap, (uint32_t)final, 1);
            if (!start_dynamic_block(d, &w, out, cap)) goto fail;
            dyn_bits = (uint64_t)(w.ofs - saved.ofs) * 8 + (uint64_t)w.bits -
                       (uint64_t)saved.bits + enc_payload_bits(d, d);
            fix_bits = 3 + enc_payload_bits(d, st);
            if (pieces == 0) pieces = 1;
            stored_bits = (uint64_t)pieces * 40 + 7 + (uint64_t)(b1 - b0) * 8;
            if (stored_bits < dyn_bits && stored_bits <= fix_bits) {
                w = saved;
                enc_put_stored(&w, out, cap, src, n, b0, b1, final);
            } else if (fix_bits < dyn_bits) {
                if (!st_codes) {
                    optimize_huffman_table(st, 0, DEFL_MAX_HUFF_SYMBOLS_0, DFL_MAX_BITS, 1);
                    optimize_huffman_table(st, 1, DEFL_MAX_HUFF_SYMBOLS_1, DFL_MAX_BITS, 1);
                    st_codes = 1;
                }
                w = saved;
                bw_put(&w, out, cap, (uint32_t)final, 1);
                bw_put(&w, out, cap, 1, 2);
                enc_put_tokens(&w, out, cap, st, toks, ntok, src, n, t0, t1, b0);
            } else {
                enc_put_tokens(&w, out, cap, d, toks, ntok, src, n, t0, t1, b0);
            }
            if (w.err) goto fail;
            t0 = t1;
            b0 = b1;
        } while (t0 < ntok);
    }
    bw_flush(&w, out, cap);
    if (w.err) goto fail;

    adler = exr_adler32(src, n, 1);
    if (w.ofs + 4 > cap) goto fail;
    out[w.ofs++] = (uint8_t)(adler >> 24);
    out[w.ofs++] = (uint8_t)(adler >> 16);
    out[w.ofs++] = (uint8_t)(adler >> 8);
    out[w.ofs++] = (uint8_t)(adler);

    exr_safec_free(a, toks);
    exr_safec_free(a, d);
    exr_safec_free(a, st);
    (void)_Take(result->data); /* documented zero-initialized */
    result->data = out;
    result->size = w.ofs;
    return EXR_SUCCESS;

fail:
    exr_safec_free(a, out);
    exr_safec_free(a, toks);
    exr_safec_free(a, d);
    exr_safec_free(a, st);
    return result->status = EXR_ERROR_CORRUPT;
}
