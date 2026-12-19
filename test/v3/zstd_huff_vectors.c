/*
 * Zstd Huffman tree-description (direct 4-bit weights) vectors for the Lean
 * model (lean/Exr/ZstdHuff.lean, lean/ZstdHuffCheck.lean).
 * Includes nanozstd_decode.c directly to use its static nz_huf_read_tree /
 * nz_huf_build reference implementation.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanozstd_decode.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t st = 0x9e3779b97f4a7c15ULL;
static uint32_t rnd(void) {
    uint64_t z = (st += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}

static void print_hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        putchar(d[p[i] >> 4]);
        putchar(d[p[i] & 15]);
    }
}

static void emit_tree(const uint8_t *desc, size_t len) {
    static nanozstd_dctx c;
    size_t consumed = 0;
    memset(&c, 0, sizeof c);
    int rc = nz_huf_read_tree(&c, desc, len, &consumed);
    if (rc == NZ_OK) {
        printf("T ");
        print_hex(desc, len);
        printf(" %zu %u", consumed, c.huf_max_bits);
        unsigned ntab = 1u << c.huf_max_bits;
        for (unsigned i = 0; i < ntab; ++i)
            printf(" %u", (unsigned)c.huf[i]);
        putchar('\n');
    } else {
        printf("X ");
        print_hex(desc, len);
        putchar('\n');
    }
}

static size_t build_desc(uint8_t *out, const int *w, size_t n,
                         const uint8_t *trail, size_t tlen) {
    out[0] = (uint8_t)(127 + n);
    size_t p = 1;
    for (size_t i = 0; i < n; i += 2) {
        uint8_t hi = (uint8_t)(w[i] & 15);
        uint8_t lo = (i + 1 < n) ? (uint8_t)(w[i + 1] & 15) : 0;
        out[p++] = (uint8_t)((hi << 4) | lo);
    }
    if (tlen) memcpy(out + p, trail, tlen);
    return p + tlen;
}

static size_t gen_valid(int *w, size_t cap, size_t *n_out) {
    for (int attempt = 0; attempt < 1000; ++attempt) {
        int L = 2 + (int)(rnd() % 9); /* table_log 2..10 */
        int W = 2 + (int)(rnd() % (unsigned)(L - 1)); /* 2..L */
        int target = (1 << L) - (1 << (W - 1));
        if (target < 2) continue;
        int counts[16];
        memset(counts, 0, sizeof counts);
        counts[1] = 2;
        int rem = target - 2;
        int total = 2;
        while (rem > 0) {
            int choices[16], nc = 0;
            for (int ww = 2; ww <= L; ++ww)
                if ((1 << (ww - 1)) <= rem) choices[nc++] = ww;
            if (nc == 0) break;
            int ww = choices[rnd() % (unsigned)nc];
            counts[ww]++;
            total++;
            rem -= 1 << (ww - 1);
            if (total > 120) break;
        }
        if (rem != 0 || total > 124) continue;
        size_t n = 0;
        for (int ww = 1; ww <= L; ++ww)
            for (int k = 0; k < counts[ww]; ++k) w[n++] = ww;
        size_t zeros = rnd() % (unsigned)(127 - n < 4 ? (127 - n) : 4);
        for (size_t k = 0; k < zeros; ++k) w[n++] = 0;
        for (size_t i = n; i > 1; --i) {
            size_t j = rnd() % (unsigned)i;
            int t = w[i - 1]; w[i - 1] = w[j]; w[j] = t;
        }
        if (n > cap) continue;
        *n_out = n;
        return n;
    }
    return 0;
}

static int probe_tree(const uint8_t *desc, size_t len, unsigned *mb) {
    static nanozstd_dctx c;
    size_t consumed = 0;
    memset(&c, 0, sizeof c);
    int rc = nz_huf_read_tree(&c, desc, len, &consumed);
    if (rc == 0 && mb) *mb = c.huf_max_bits;
    return rc == 0;
}

int main(void) {
    uint8_t desc[256], trail[4];
    int w[128];
    int count = 0;

    /* Valid direct-weight descriptors across table_log 2..10. */
    for (int it = 0; it < 90; ++it) {
        size_t n = 0;
        (void)gen_valid(w, 128, &n);
        if (n == 0 || n > 128) continue;
        size_t tlen = rnd() % 4u;
        for (size_t i = 0; i < tlen; ++i) trail[i] = (uint8_t)(rnd() & 255);
        size_t len = build_desc(desc, w, n, trail, tlen);
        emit_tree(desc, len);
        count++;
        if (count >= 90) break;
    }

    /* Structured small valid trees. */
    {
        int w2[] = {1, 1};
        int w3[] = {1, 1, 2};
        int w4[] = {1, 1, 2, 2};
        int w5[] = {1, 1, 1, 1};
        int w6[] = {1, 1, 2, 2, 2, 2};
        int w7[] = {0, 1, 1, 0, 2, 0, 2};
        int w8[] = {1, 1, 3, 3, 3, 3, 3, 3};
        const int *ps[] = {w2, w3, w4, w5, w6, w7, w8};
        static const size_t ns[] = {2, 3, 4, 4, 6, 7, 8};
        for (size_t k = 0; k < sizeof ns / sizeof ns[0]; ++k) {
            trail[0] = (uint8_t)(rnd() & 255);
            size_t len = build_desc(desc, ps[k], ns[k], trail, (k & 1) ? 1 : 0);
            emit_tree(desc, len);
            count++;
        }
    }

    /* Random direct / short / invalid descriptors. */
    for (int it = 0; it < 50; ++it) {
        size_t len = 1 + (rnd() % 24u);
        for (size_t i = 0; i < len; ++i) desc[i] = (uint8_t)(rnd() & 255);
        if (it % 3 != 0) desc[0] = (uint8_t)(127 + 1 + (rnd() % 16u));
        if (it % 5 == 0 && len > 1) len -= (rnd() % (unsigned)len);
        emit_tree(desc, len);
        count++;
    }
    /* Explicit invalid cases: truncated, weight > 11, FSE first byte < 128. */
    {
        uint8_t bad1[] = {129, 0xC1}; /* weight 12 + weight 1 */
        emit_tree(bad1, sizeof bad1); count++;
        uint8_t bad2[] = {131, 0x11}; /* claims 4 weights, only 1 byte */
        emit_tree(bad2, sizeof bad2); count++;
        uint8_t bad3[] = {129, 0x00}; /* weight_total 0 */
        emit_tree(bad3, sizeof bad3); count++;
        uint8_t bad4[] = {131, 0x12}; /* [1,2,?] invalid complete set */
        emit_tree(bad4, sizeof bad4); count++;
        uint8_t bad5[] = {0x00};      /* FSE-compressed branch, not direct */
        emit_tree(bad5, sizeof bad5); count++;
    }

    /* FSE-compressed Huffman weight tree descriptions (first byte < 128). */
    {
        int fse_ok = 0, fse_bad = 0, tries = 0;
        while (fse_ok < 60 && tries < 300000) {
            tries++;
            size_t len = 2 + (rnd() % 30u);
            for (size_t i = 0; i < len; ++i) desc[i] = (uint8_t)(rnd() & 255);
            unsigned fs = 1 + (rnd() % (unsigned)(len - 1));
            desc[0] = (uint8_t)fs;
            unsigned mb = 0;
            if (probe_tree(desc, len, &mb) && mb <= 8) {
                emit_tree(desc, len);
                count++;
                fse_ok++;
            }
        }
        tries = 0;
        while (fse_bad < 30 && tries < 50000) {
            tries++;
            size_t len = 2 + (rnd() % 20u);
            for (size_t i = 0; i < len; ++i) desc[i] = (uint8_t)(rnd() & 255);
            desc[0] = (uint8_t)(rnd() % 128u);
            if (!probe_tree(desc, len, NULL)) {
                emit_tree(desc, len);
                count++;
                fse_bad++;
            }
        }
        static const uint8_t badf0[] = {0, 0};
        static const uint8_t badf1[] = {3, 0, 0};
        static const uint8_t badf2[] = {1, 0x80}; /* end-marker only, no states */
        emit_tree(badf0, sizeof badf0); count++;
        emit_tree(badf1, sizeof badf1); count++;
        emit_tree(badf2, sizeof badf2); count++;
    }

    fprintf(stderr, "zstd_huff_vectors: %d records\n", count);
    return 0;
}
