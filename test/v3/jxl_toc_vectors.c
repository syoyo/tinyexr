/*
 * JPEG XL TOC layout vectors for the Lean model
 * (lean/Exr/JxlToc.lean, lean/JxlTocCheck.lean).
 * Includes nanojpxl_decode.c to call nj_read_toc.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_decode.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
typedef struct { uint8_t d[512]; size_t nbits; } bw_t;
static void bw_init(bw_t *w) { memset(w, 0, sizeof *w); }
static void bw_put(bw_t *w, uint32_t v, int n) {
    for (int i = 0; i < n; ++i) {
        if ((v >> i) & 1u) w->d[w->nbits / 8] |= (uint8_t)(1u << (w->nbits % 8));
        w->nbits++;
    }
}
static size_t bw_bytes(const bw_t *w) { return (w->nbits + 7) / 8; }

static void put_u32_sel(bw_t *w, uint32_t sel, uint32_t payload, int n) {
    bw_put(w, sel, 2);
    if (n) bw_put(w, payload, n);
}

static void pad_to_byte(bw_t *w) {
    while ((w->nbits & 7u) != 0) bw_put(w, 0, 1);
}

static void emit_toc(const uint8_t *stream, size_t len, uint32_t count) {
    static uint8_t ws[1 << 23]; /* room for the 4 MiB LZ77 window */
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_br br = NJ_BR_INIT(stream, len);
    nj_toc toc;
    memset(&toc, 0, sizeof toc);
    nanojpxl_result r = nj_read_toc(&ctx, &br, count, &toc);
    printf("T %u ", count);
    print_hex(stream, len);
    if (r != NANOJPXL_OK) {
        printf(" 1 0\n");
        return;
    }
    printf(" 0 %zu", nj_br_bits_read(&br));
    const size_t *off = nj_toc_off(&toc);
    const size_t *lens = nj_toc_len(&toc);
    for (uint32_t i = 0; i < count; ++i)
        printf(" %zu %zu", off[i], lens[i]);
    putchar('\n');
}

static void put_toc_bits(bw_t *w, uint32_t count, int bad_pad) {
    bw_init(w);
    bw_put(w, 0, 1); /* no permutation */
    if (bad_pad) {
        /* first alignment pad has 7 bits; write nonzero */
        bw_put(w, 1, 1);
        for (int i = 1; i < 7; ++i) bw_put(w, 0, 1);
    } else {
        pad_to_byte(w);
    }
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t sel = rnd32() % 4u;
        int n = (sel == 0) ? 10 : (sel == 1) ? 14 : (sel == 2) ? 22 : 30;
        put_u32_sel(w, sel, rnd32() & ((1u << n) - 1u), n);
    }
    pad_to_byte(w);
}

static uint32_t rev2(uint32_t v) {
    return ((v & 1u) << 1) | ((v >> 1) & 1u);
}
static void write_perm_header(bw_t *w) {
    bw_put(w, 0, 1); /* lz77 off */
    bw_put(w, 1, 1); bw_put(w, 0, 2); /* direct clusters, nbits=0 */
    bw_put(w, 1, 1); /* use_prefix */
    bw_put(w, 2, 4); /* int config log15: split_exp=2 */
    bw_put(w, 0, 2); /* msb=0 */
    bw_put(w, 0, 2); /* lsb=0 */
    bw_put(w, 1, 1); bw_put(w, 3, 4); bw_put(w, 7, 3); /* count=16 */
    bw_put(w, 1, 2); /* hskip=1 simple */
    bw_put(w, 3, 2); /* nsym=4 */
    static const uint32_t syms[4] = {0, 1, 2, 3};
    for (int i = 0; i < 4; ++i) bw_put(w, syms[i], 4);
    bw_put(w, 0, 1); /* selector => lens 2,2,2,2 */
}
static void write_perm_value(bw_t *w, uint32_t v) {
    bw_put(w, rev2(v), 2);
}
static void write_ans_perm_header(bw_t *w) {
    bw_put(w, 0, 1); /* lz77 off */
    bw_put(w, 1, 1); bw_put(w, 0, 2); /* direct clusters nbits=0 */
    bw_put(w, 0, 1); /* ANS */
    bw_put(w, 0, 2); /* log_alpha = 5 */
    /* int config log5: split_exp=2, msb=0, lsb=0 */
    bw_put(w, 2, 3);
    bw_put(w, 0, 2);
    bw_put(w, 0, 2);
    /* ans_parse single-symbol dist for symbol 1 */
    bw_put(w, 1, 1); bw_put(w, 0, 1);
    bw_put(w, 1, 1); bw_put(w, 0, 3); /* ans_read_u8 == 1 */
}

static void emit_ans_perm(uint32_t count, uint32_t state0, uint32_t bits16) {
    bw_t w; bw_init(&w);
    bw_put(&w, 1, 1); /* TOC permutation flag */
    write_ans_perm_header(&w);
    bw_put(&w, state0, 32);
    bw_put(&w, bits16, 16);
    pad_to_byte(&w);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t sel = rnd32() % 4u;
        int n = (sel == 0) ? 10 : (sel == 1) ? 14 : (sel == 2) ? 22 : 30;
        put_u32_sel(&w, sel, rnd32() & ((1u << n) - 1u), n);
    }
    pad_to_byte(&w);
    emit_toc(w.d, bw_bytes(&w), count);
}

static void emit_perm_valid(uint32_t count, uint32_t endVal, const uint32_t *lehmer) {
    bw_t w; bw_init(&w);
    bw_put(&w, 1, 1); /* TOC permutation flag */
    write_perm_header(&w);
    write_perm_value(&w, endVal);
    for (uint32_t i = 0; i < endVal; ++i) write_perm_value(&w, lehmer[i]);
    pad_to_byte(&w);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t sel = rnd32() % 4u;
        int n = (sel == 0) ? 10 : (sel == 1) ? 14 : (sel == 2) ? 22 : 30;
        put_u32_sel(&w, sel, rnd32() & ((1u << n) - 1u), n);
    }
    pad_to_byte(&w);
    emit_toc(w.d, bw_bytes(&w), count);
}

/* ---- LZ77-enabled prefix permutation streams ----
   Header: lz77 on, min_symbol 16 (selector 3, 8 + 8), min_length 3 or 4,
   length config split_exponent 8 (tokens are lengths), 9 contexts in one
   cluster, prefix code over a 32-symbol alphabet with four 2-bit codes
   {a < b < c < 16}; token 16 is the LZ77 copy token. */
static void write_lz_perm_header(bw_t *w, const uint32_t sym[4], uint32_t minlen_sel) {
    bw_put(w, 1, 1);               /* lz77 on */
    bw_put(w, 3, 2); bw_put(w, 8, 15); /* min_symbol = 8 + 8 = 16 */
    bw_put(w, minlen_sel, 2);      /* min_length = 3 (sel 0) or 4 (sel 1) */
    bw_put(w, 8, 4);               /* lz length config: split_exp = 8 */
    bw_put(w, 1, 1); bw_put(w, 0, 2); /* direct clusters, nbits=0 */
    bw_put(w, 1, 1);               /* use_prefix */
    bw_put(w, 15, 4);              /* int config log15: split_exp = 15 */
    bw_put(w, 1, 1); bw_put(w, 4, 4); bw_put(w, 15, 4); /* count = 32 */
    bw_put(w, 1, 2);               /* hskip=1 simple */
    bw_put(w, 3, 2);               /* nsym=4 */
    for (int i = 0; i < 4; ++i) bw_put(w, sym[i], 5);
    bw_put(w, 0, 1);               /* lens 2,2,2,2 */
}

/* Writes the permutation symbols for a TOC of `count` sections, simulating
   the LZ77 runtime so exactly the needed reads are coded.  `lz_pct` is the
   chance of starting a copy; `lz_first` forces a copy token as the very
   first symbol (rejected: no history). */
static void write_lz_perm_body(bw_t *w, const uint32_t sym[4], uint32_t minlen,
                               uint32_t count, uint32_t lz_pct, int lz_first) {
    uint32_t hist[256];
    uint32_t nd = 0, to_copy = 0, cpos = 0, end = 0, reads = 0, need = 1;
    while (reads < need && nd < 256) {
        uint32_t v;
        uint32_t lim = reads == 0 ? count + 1u : count - (reads - 1u);
        if (to_copy > 0) {
            v = hist[cpos++];
            to_copy--;
        } else if ((lz_first && reads == 0) || (nd > 0 && rnd32() % 100u < lz_pct)) {
            uint32_t dj = rnd32() % 3u, d;
            write_perm_value(w, 3);
            write_perm_value(w, dj);
            if (lz_first && reads == 0) return;
            d = sym[dj] + 1u;
            if (d > nd) d = nd;
            cpos = nd - d;
            to_copy = minlen;
            v = hist[cpos++];
            to_copy--;
        } else {
            uint32_t j = rnd32() % 3u;
            /* prefer a literal that keeps the permutation valid */
            for (int t = 0; t < 3 && !(sym[j] < lim); ++t) j = (j + 1u) % 3u;
            write_perm_value(w, j);
            v = sym[j];
        }
        hist[nd++] = v;
        if (reads == 0) { end = v; need = 1u + (end < count ? end : count); }
        reads++;
    }
}

static void emit_lz_perm(uint32_t count, uint32_t lz_pct, int lz_first,
                         size_t cut) {
    uint32_t sym[4];
    uint32_t minlen_sel = rnd32() % 2u;
    /* three distinct literal symbols in 0..5, sorted, then the copy token */
    uint32_t pool[6] = {0, 1, 2, 3, 4, 5};
    for (int i = 5; i > 0; --i) {
        uint32_t j = rnd32() % (uint32_t)(i + 1), t = pool[i];
        pool[i] = pool[j]; pool[j] = t;
    }
    sym[0] = pool[0]; sym[1] = pool[1]; sym[2] = pool[2];
    for (int i = 0; i < 3; ++i)
        for (int k = i + 1; k < 3; ++k)
            if (sym[k] < sym[i]) { uint32_t t = sym[i]; sym[i] = sym[k]; sym[k] = t; }
    sym[3] = 16;
    bw_t w; bw_init(&w);
    bw_put(&w, 1, 1); /* TOC permutation flag */
    write_lz_perm_header(&w, sym, minlen_sel);
    write_lz_perm_body(&w, sym, 3u + minlen_sel, count, lz_pct, lz_first);
    pad_to_byte(&w);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t sel = rnd32() % 4u;
        int n = (sel == 0) ? 10 : (sel == 1) ? 14 : (sel == 2) ? 22 : 30;
        put_u32_sel(&w, sel, rnd32() & ((1u << n) - 1u), n);
    }
    pad_to_byte(&w);
    size_t len = bw_bytes(&w);
    emit_toc(w.d, cut < len ? cut : len, count);
}

static void emit_enter(uint32_t count, size_t size, uint32_t idx,
                       const size_t *offs, const size_t *lens) {
    uint8_t buf[64] = {0};
    nj_toc toc;
    toc.off = (size_t *)offs;
    toc.len = (size_t *)lens;
    toc.count = count;
    nj_br br = NJ_BR_INIT(buf, size <= sizeof buf ? size : sizeof buf);
    nanojpxl_result r = nj_enter_section(&br, &toc, idx);
    int st = r != NANOJPXL_OK ? 2 :
             (count <= 1 ? 0 : 1);
    printf("E %u %zu %u", count, size, idx);
    for (uint32_t i = 0; i < count; ++i)
        printf(" %zu %zu", offs[i], lens[i]);
    printf(" %d %zu %zu\n", st, br.byte_pos, br.end - br.byte_pos);
}

int main(void) {
    uint8_t stream[128];
    /* Valid TOCs with counts 0..12, all size selectors. */
    for (int it = 0; it < 180; ++it) {
        uint32_t count = rnd32() % 13u;
        bw_t w; put_toc_bits(&w, count, 0);
        size_t len = bw_bytes(&w); if (len < 1) len = 1;
        emit_toc(w.d, len, count);
    }
    /* Deterministic counts around powers/small values. */
    static const uint32_t counts[] = {0,1,2,3,4,5,8,16,32};
    for (size_t i = 0; i < sizeof counts / sizeof counts[0]; ++i) {
        for (int k = 0; k < 4; ++k) {
            bw_t w; put_toc_bits(&w, counts[i], 0);
            emit_toc(w.d, bw_bytes(&w), counts[i]);
        }
    }
    /* Bad alignment padding and truncated TOCs. */
    for (int it = 0; it < 60; ++it) {
        uint32_t count = rnd32() % 6u;
        bw_t w; put_toc_bits(&w, count, 1);
        emit_toc(w.d, bw_bytes(&w), count);
    }
    {
        bw_t w; put_toc_bits(&w, 6, 0);
        size_t len = bw_bytes(&w);
        for (size_t cut = 0; cut < len; ++cut)
            emit_toc(w.d, cut, 6);
    }
    /* Count over 65536 rejected immediately. */
    {
        uint8_t z[2] = {0, 0};
        emit_toc(z, 2, 65537);
        emit_toc(z, 0, 70000);
    }
    /* Valid entropy-coded TOC permutations (prefix decoder, no LZ77). */
    for (int it = 0; it < 160; ++it) {
        uint32_t count = 1 + (rnd32() % 8u);
        uint32_t maxEnd = count < 3u ? count : 3u;
        uint32_t endVal = rnd32() % (maxEnd + 1u);
        uint32_t lehmer[8] = {0};
        for (uint32_t i = 0; i < endVal; ++i) {
            uint32_t lim = count - i; /* v < lim and v <= 3 */
            uint32_t maxv = lim - 1u;
            if (maxv > 3u) maxv = 3u;
            lehmer[i] = rnd32() % (maxv + 1u);
        }
        emit_perm_valid(count, endVal, lehmer);
    }
    /* Valid ANS-state TOC permutations (single-symbol ANS, state 0x13). */
    for (int it = 0; it < 30; ++it) {
        uint32_t count = 2 + (rnd32() % 7u);
        emit_ans_perm(count, 0x13u, 0u);
    }
    /* ANS permutation with wrong final state (bits16 != 0 => 0x130001). */
    for (int it = 0; it < 12; ++it) {
        uint32_t count = 2 + (rnd32() % 7u);
        emit_ans_perm(count, 0x13u, 1u);
    }
    /* Truncations of a valid ANS permutation TOC. */
    {
        bw_t w; bw_init(&w);
        bw_put(&w, 1, 1);
        write_ans_perm_header(&w);
        bw_put(&w, 0x13u, 32);
        bw_put(&w, 0, 16);
        pad_to_byte(&w);
        for (uint32_t i = 0; i < 3; ++i) put_u32_sel(&w, 0, rnd32() & 1023u, 10);
        pad_to_byte(&w);
        size_t len = bw_bytes(&w);
        for (size_t cut = 0; cut < len; ++cut)
            if (cut % 2 == 0 || cut + 2 >= len) emit_toc(w.d, cut, 3);
    }
    /* Invalid permutation TOCs (end too large, lehmer out of range). */
    for (int it = 0; it < 40; ++it) {
        if (it & 1) {
            uint32_t l[1] = {2};
            emit_perm_valid(2, 1, l); /* lehmer 2 >= 2 */
        } else {
            uint32_t l[1] = {0};
            emit_perm_valid(1, 2, l); /* end 2 > 1 */
        }
    }
    /* Truncations of a valid permutation TOC. */
    {
        uint32_t l[2] = {1, 0};
        bw_t w; bw_init(&w);
        bw_put(&w, 1, 1);
        write_perm_header(&w);
        write_perm_value(&w, 2);
        write_perm_value(&w, l[0]);
        write_perm_value(&w, l[1]);
        pad_to_byte(&w);
        for (uint32_t i = 0; i < 5; ++i) put_u32_sel(&w, 0, rnd32() & 1023u, 10);
        pad_to_byte(&w);
        size_t len = bw_bytes(&w);
        for (size_t cut = 0; cut < len; ++cut) emit_toc(w.d, cut, 5);
    }
    /* LZ77-enabled permutation TOCs: copies whose history spans the end
       value and the Lehmer code, copies running past the last read (left
       pending at finalize), copied out-of-range entries (rejects), a copy
       token before any symbol (reject) and truncations. */
    for (int it = 0; it < 120; ++it) {
        uint32_t count = 4 + (rnd32() % 13u);
        emit_lz_perm(count, 20u + (uint32_t)(it % 4) * 20u, 0, (size_t)-1);
    }
    for (int it = 0; it < 10; ++it) emit_lz_perm(3 + (uint32_t)it, 30u, 1, (size_t)-1);
    for (int it = 0; it < 24; ++it)
        emit_lz_perm(8, 50u, 0, 2u + (size_t)it);
    /* Section-entry bounds and state transitions (nj_enter_section). */
    for (int it = 0; it < 160; ++it) {
        uint32_t count = rnd32() % 5u;
        size_t size = rnd32() % 65u;
        uint32_t idx = rnd32() % (count + 2u);
        size_t offs[4] = {0}, lens[4] = {0};
        for (uint32_t i = 0; i < count; ++i) {
            offs[i] = rnd32() % (size + 4u);
            lens[i] = rnd32() % (size + 4u);
        }
        emit_enter(count, size, idx, offs, lens);
    }
    {
        size_t offs[3] = {0, 5, 10};
        size_t lens[3] = {5, 0, 1};
        emit_enter(3, 10, 0, offs, lens);
        emit_enter(3, 10, 1, offs, lens);
        emit_enter(3, 10, 2, offs, lens); /* out of bounds 10+1>10 */
        emit_enter(3, 10, 3, offs, lens); /* index out of range */
        emit_enter(1, 0, 7, offs, lens);  /* count<=1 unchanged */
        emit_enter(0, 5, 0, offs, lens);  /* empty unchanged */
        emit_enter(2, 10, 0, offs, lens); /* off0 len5 valid */
    }
    /* Flag=1 (permutation) streams that fail in the entropy header. */
    for (int it = 0; it < 40; ++it) {
        size_t len = rnd32() % 6u;
        for (size_t i = 0; i < len; ++i) stream[i] = (uint8_t)rnd32();
        if (len > 0) stream[0] |= 1u;
        uint32_t count = 1 + (rnd32() % 5u);
        static uint8_t ws[1 << 23]; /* room for the 4 MiB LZ77 window */
        nj_ctx ctx = {ws, sizeof ws, 0, 0};
        nj_br br = NJ_BR_INIT(stream, len);
        nj_toc toc; memset(&toc, 0, sizeof toc);
        if (nj_read_toc(&ctx, &br, count, &toc) != NANOJPXL_OK)
            emit_toc(stream, len, count);
    }
    /* Random flag=0 streams. */
    for (int it = 0; it < 200; ++it) {
        size_t len = rnd32() % 14u;
        for (size_t i = 0; i < len; ++i) stream[i] = (uint8_t)rnd32();
        if (len > 0) stream[0] &= 0xfeu;
        uint32_t count = rnd32() % 8u;
        emit_toc(stream, len, count);
    }
    return 0;
}
