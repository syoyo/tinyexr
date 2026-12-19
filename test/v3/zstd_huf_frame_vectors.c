/*
 * Zstd compressed-block vectors with single-stream / four-stream Huffman
 * literals + zero sequences, for the Lean ZstdPayload decoder
 * (lean/Exr/ZstdPayload.lean, lean/ZstdPayloadCheck.lean).
 * Includes nanozstd decoder+encoder directly to build and verify frames.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanozstd_decode.c"
#include "nanozstd_encode.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t st = 0xfedcba9876543210ULL;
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

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void make_lit(uint8_t *lit, size_t n, unsigned alpha) {
    for (size_t i = 0; i < n; ++i) {
        uint32_t r = rnd() % 1000u;
        if (r < 650u) lit[i] = 0;
        else if (alpha > 1) lit[i] = (uint8_t)(1 + (rnd() % (alpha - 1)));
        else lit[i] = 0;
    }
    if (alpha > 1 && n >= alpha) {
        for (unsigned k = 0; k < alpha && k < n; ++k) lit[k] = (uint8_t)k;
    }
}

static size_t frame_buf(uint8_t *frame, uint8_t *lits, size_t n, unsigned alpha,
                        uint8_t *out_sec) {
    uint32_t freq[256];
    memset(freq, 0, sizeof freq);
    for (size_t i = 0; i < n; ++i) freq[lits[i]]++;
    (void)alpha;
    uint8_t *sec = (uint8_t *)calloc(1, n * 2 + 1024);
    if (!sec) exit(1);
    size_t slen = nz_huf_section(sec, n * 2 + 1024, lits, n, freq);
    if (!slen) { free(sec); return 0; }
    size_t p = 0;
    frame[p++] = 0x28; frame[p++] = 0xb5; frame[p++] = 0x2f; frame[p++] = 0xfd;
    frame[p++] = 0x80; /* FCS flag 2, not single segment */
    frame[p++] = 0x38; /* 128 KiB window */
    put_le32(frame + p, (uint32_t)n); p += 4;
    uint32_t w = (uint32_t)((slen + 1u) << 3) | (2u << 1) | 1u;
    frame[p++] = (uint8_t)(w & 255);
    frame[p++] = (uint8_t)((w >> 8) & 255);
    frame[p++] = (uint8_t)((w >> 16) & 255);
    memcpy(frame + p, sec, slen); p += slen;
    frame[p++] = 0x00; /* zero sequences */
    memcpy(out_sec, sec, slen);
    free(sec);
    return p;
}

static int emit_valid(uint8_t *lit, size_t n, unsigned alpha) {
    uint8_t *frame = (uint8_t *)calloc(1, n * 3 + 2048);
    uint8_t *sec = (uint8_t *)calloc(1, n * 2 + 1024);
    uint8_t *got = (uint8_t *)calloc(1, n + 16);
    if (!frame || !sec || !got) exit(1);
    size_t flen = frame_buf(frame, lit, n, alpha, sec);
    if (!flen) { free(frame); free(sec); free(got); return 0; }
    size_t rc = nanozstd_decompress(got, n + 16, frame, flen);
    if (rc != n || memcmp(got, lit, n) != 0) {
        fprintf(stderr, "huf frame decode failed n=%zu rc=%zu\n", n, rc);
        exit(1);
    }
    printf("B ");
    print_hex(frame, flen);
    putchar(' ');
    print_hex(lit, n);
    putchar('\n');
    free(frame); free(sec); free(got);
    return 1;
}

static int emit_bad(uint8_t *frame, size_t flen) {
    uint8_t *got = (uint8_t *)calloc(1, 20000);
    if (!got) exit(1);
    size_t rc = nanozstd_decompress(got, 20000, frame, flen);
    free(got);
    if (rc != NANOZSTD_ERROR_CORRUPT && rc != NANOZSTD_ERROR_DST_TOO_SMALL) {
        fprintf(stderr, "bad huf frame unexpectedly decoded: %zu\n", rc);
        return 0;
    }
    printf("E ");
    print_hex(frame, flen);
    putchar('\n');
    return 1;
}

int main(void) {
    static const size_t single_n[] = {32, 64, 200, 500, 800, 1000};
    static const unsigned single_a[] = {2, 4, 8, 16, 24, 32};
    static const size_t four_n[] = {1024, 1025, 1026, 1027, 1028, 1500, 4096};
    static const unsigned four_a[] = {4, 8, 16, 24, 32, 48, 64};
    int count = 0;

    for (size_t k = 0; k < sizeof single_n / sizeof single_n[0]; ++k) {
        size_t n = single_n[k];
        uint8_t *lit = (uint8_t *)calloc(1, n);
        if (!lit) return 1;
        make_lit(lit, n, single_a[k]);
        if (emit_valid(lit, n, single_a[k])) count++;
        free(lit);
    }
    for (size_t k = 0; k < sizeof four_n / sizeof four_n[0]; ++k) {
        size_t n = four_n[k];
        uint8_t *lit = (uint8_t *)calloc(1, n);
        if (!lit) return 1;
        make_lit(lit, n, four_a[k]);
        if (emit_valid(lit, n, four_a[k])) count++;
        free(lit);
    }

    /* Malformed compressed-Huffman frames. */
    {
        size_t n = 1500;
        uint8_t *lit = (uint8_t *)calloc(1, n);
        uint8_t *frame = (uint8_t *)calloc(1, n * 3 + 2048);
        uint8_t *sec = (uint8_t *)calloc(1, n * 2 + 1024);
        if (!lit || !frame || !sec) return 1;
        make_lit(lit, n, 8);
        size_t flen = frame_buf(frame, lit, n, 8, sec);
        if (!flen) return 1;
        if (!emit_bad(frame, flen - 1)) return 1; /* truncated stream */
        count++;
        frame[flen - 1] = 0x01; /* nonzero sequences count */
        if (!emit_bad(frame, flen)) return 1;
        count++;
        frame[flen - 1] = 0x00;
        uint8_t t[8192];
        memcpy(t, frame, flen);
        t[13] ^= 0xff; /* corrupt literal header / payload */
        if (!emit_bad(t, flen)) return 1;
        count++;
        memcpy(t, frame, flen);
        t[12] |= 1u; /* treeless literal type 3 without a prior tree */
        if (!emit_bad(t, flen)) return 1;
        count++;
        memcpy(t, frame, flen);
        t[flen - 2] = 0x00; /* clear last stream end marker candidate */
        if (!emit_bad(t, flen)) return 1;
        count++;
        free(lit); free(frame); free(sec);
    }
    fprintf(stderr, "zstd_huf_frame_vectors: %d records\n", count);
    return 0;
}
