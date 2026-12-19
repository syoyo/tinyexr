/*
 * Zstd Huffman single-stream literal decoding vectors for the Lean model
 * (lean/Exr/ZstdHuff.lean, lean/ZstdHuffStreamCheck.lean).
 * Includes nanozstd_decode.c directly for nz_huf_read_tree / nz_huf_run.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanozstd_decode.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t st = 0x55aa33cc7711ee99ULL;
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

static size_t gen_direct(int *w, size_t cap) {
    for (int attempt = 0; attempt < 1000; ++attempt) {
        int L = 2 + (int)(rnd() % 7); /* table_log 2..8 */
        int W = 2 + (int)(rnd() % (unsigned)(L - 1));
        int target = (1 << L) - (1 << (W - 1));
        if (target < 2) continue;
        int counts[16];
        memset(counts, 0, sizeof counts);
        counts[1] = 2;
        int rem = target - 2, total = 2;
        while (rem > 0) {
            int choices[16], nc = 0;
            for (int ww = 2; ww <= L; ++ww)
                if ((1 << (ww - 1)) <= rem) choices[nc++] = ww;
            if (nc == 0) break;
            int ww = choices[rnd() % (unsigned)nc];
            counts[ww]++; total++; rem -= 1 << (ww - 1);
            if (total > 60) break;
        }
        if (rem != 0 || total >= 64) continue;
        size_t n = 0;
        for (int ww = 1; ww <= L; ++ww)
            for (int k = 0; k < counts[ww]; ++k) w[n++] = ww;
        size_t zeros = rnd() % (unsigned)(63 - n < 3 ? (63 - n) : 3);
        for (size_t k = 0; k < zeros; ++k) w[n++] = 0;
        for (size_t i = n; i > 1; --i) {
            size_t j = rnd() % (unsigned)i;
            int t = w[i - 1]; w[i - 1] = w[j]; w[j] = t;
        }
        if (n > cap) continue;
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

static int gen_fse(uint8_t *desc, size_t *len_out) {
    for (int attempt = 0; attempt < 5000; ++attempt) {
        size_t len = 2 + (rnd() % 24u);
        for (size_t i = 0; i < len; ++i) desc[i] = (uint8_t)(rnd() & 255);
        unsigned fs = 1 + (rnd() % (unsigned)(len - 1));
        desc[0] = (uint8_t)fs;
        unsigned mb = 0;
        if (probe_tree(desc, len, &mb) && mb <= 8) {
            *len_out = len;
            return 1;
        }
    }
    return 0;
}

static void emit_stream(const uint8_t *desc, size_t dlen,
                        const uint8_t *stream, size_t slen, unsigned count) {
    static nanozstd_dctx c;
    size_t consumed = 0;
    memset(&c, 0, sizeof c);
    int rc = nz_huf_read_tree(&c, desc, dlen, &consumed);
    if (rc != 0) return;
    nz_rbits br = {stream, slen, 0, 0};
    uint8_t out[32];
    int rr = NZ_ERR_CORRUPT;
    if (nz_rbits_start(&br) == NZ_OK)
        rr = nz_huf_run(&br, c.huf, c.huf_max_bits, out, count);
    if (rr == NZ_OK) {
        printf("S ");
        print_hex(desc, dlen);
        putchar(' ');
        print_hex(stream, slen);
        printf(" %u %zu ", count, br.remaining);
        if (count == 0) putchar('-');
        else print_hex(out, count);
        putchar('\n');
    } else {
        printf("E ");
        print_hex(desc, dlen);
        putchar(' ');
        print_hex(stream, slen);
        printf(" %u\n", count);
    }
}

int main(void) {
    uint8_t desc[128], fdesc[128], stream[32], trail[2];
    int w[64];
    int records = 0;

    for (int treeno = 0; treeno < 90; ++treeno) {
        size_t dlen = 0;
        if (treeno % 3 == 0) {
            if (!gen_fse(fdesc, &dlen)) continue;
            memcpy(desc, fdesc, dlen);
        } else {
            size_t n = gen_direct(w, 64);
            if (n == 0) continue;
            trail[0] = 0;
            dlen = build_desc(desc, w, n, trail, 0);
        }
        for (int j = 0; j < 3; ++j) {
            size_t slen = 1 + (rnd() % 24u);
            for (size_t i = 0; i < slen; ++i) stream[i] = (uint8_t)(rnd() & 255);
            if (j == 2) slen = 1 + (rnd() % 3u);
            if (j == 2 && (rnd() % 4 == 0)) stream[slen - 1] = 0;
            unsigned count = rnd() % 9u;
            emit_stream(desc, dlen, stream, slen, count);
            records++;
            if (records >= 260) return 0;
        }
    }
    fprintf(stderr, "zstd_huf_stream_vectors: %d records\\n", records);
    return 0;
}
