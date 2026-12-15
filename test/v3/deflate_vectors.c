/*
 * texcomp - emit stored / fixed-Huffman DEFLATE vectors for the Lean gate.
 * The streams are built independently here and decoded with the real
 * `exr_inflate_zlib`; the Lean model must reproduce those bytes.
 * Format: <stream-hex> <expected-output-hex>
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "exr_internal.h"

static uint8_t out[4096];
static int ofs, bits, buf;

static void putbits(int v, int n) {
    buf |= v << bits;
    bits += n;
    while (bits >= 8) { out[ofs++] = (uint8_t)buf; buf >>= 8; bits -= 8; }
}
static int revbits(int v, int n) {
    int r = 0;
    for (int i = 0; i < n; ++i) r = (r << 1) | ((v >> i) & 1);
    return r;
}
static void putcode(int code, int len) { putbits(revbits(code, len), len); }
static void align(void) { while (bits) putbits(0, 1); }

static int fixed_len(int s) {
    if (s < 144) return 8;
    if (s < 256) return 9;
    if (s < 280) return 7;
    return 8;
}
static int fixed_code(int s) {
    if (s < 144) return 0x30 + s;
    if (s < 256) return 0x190 + (s - 144);
    if (s < 280) return s - 256;
    return 0xc0 + (s - 280);
}
static uint32_t adler(const uint8_t *p, size_t n) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; ++i) { a = (a + p[i]) % 65521; b = (b + a) % 65521; }
    return (b << 16) | a;
}
/* Rejections are compared with the Lean bounded decoder. */
static void emit_reject(const uint8_t *src, size_t size, size_t cap) {
    uint8_t dec[4096];
    size_t got = 0;
    if (exr_inflate_zlib(src, size, dec, cap, &got) == EXR_SUCCESS) {
        fprintf(stderr, "in-tree inflate accepted invalid input or capacity\n");
        exit(1);
    }
    printf("R %zu ", cap);
    for (size_t i = 0; i < size; ++i) printf("%02x", src[i]);
    putchar('\n');
}
static void emit(const uint8_t *src, const uint8_t *raw, size_t n) {
    uint8_t dec[4096];
    size_t decsz = sizeof(dec);
    uint32_t a = adler(raw, n);
    if (ofs + 4 > (int)sizeof(out)) return;
    out[ofs++] = (uint8_t)(a >> 24); out[ofs++] = (uint8_t)(a >> 16);
    out[ofs++] = (uint8_t)(a >> 8); out[ofs++] = (uint8_t)a;
    if (exr_inflate_zlib(src, (size_t)ofs, dec, n, &decsz) != EXR_SUCCESS ||
        decsz != n || memcmp(dec, raw, n) != 0) {
        fprintf(stderr, "in-tree inflate mismatch at exact capacity %zu\n", n);
        exit(1);
    }
    if (n && exr_inflate_zlib(src, (size_t)ofs, dec, n - 1, &decsz) == EXR_SUCCESS) {
        fprintf(stderr, "in-tree inflate accepted undersized output %zu\n", n - 1);
        exit(1);
    }
    decsz = n;
    for (int i = 0; i < ofs; ++i) printf("%02x", src[i]);
    putchar(' ');
    for (size_t i = 0; i < decsz; ++i) printf("%02x", dec[i]);
    putchar('\n');
    if (n) emit_reject(src, (size_t)ofs, n - 1);
    out[ofs - 1] ^= 1;
    emit_reject(src, (size_t)ofs, sizeof(dec));
    out[ofs - 1] ^= 1;
    emit_reject(src, (size_t)ofs - 1, sizeof(dec));
}
static void begin(void) {
    ofs = 0; bits = 0; buf = 0;
    out[ofs++] = 0x78; out[ofs++] = 0x01;
}

int main(void) {
    /* stored blocks */
    {
        const uint8_t r1[] = "hello stored block";
        const uint8_t r2[] = {0, 1, 2, 3, 255, 128, 64, 0};
        const uint8_t *cases[2] = {r1, r2};
        size_t ns[2] = {sizeof(r1) - 1, sizeof(r2)};
        for (int k = 0; k < 2; ++k) {
            begin();
            putbits(1, 1); putbits(0, 2); /* BFINAL=1, BTYPE=00 */
            align();
            putbits((int)ns[k], 16);
            putbits((int)(~ns[k] & 0xffff), 16);
            for (size_t i = 0; i < ns[k]; ++i) putbits(cases[k][i], 8);
            align();
            emit(out, cases[k], ns[k]);
        }
    }
    /* fixed-Huffman literal-only block */
    {
        const uint8_t raw[] = "The quick brown fox jumps over the lazy dog";
        begin();
        putbits(1, 1); putbits(1, 2); /* BFINAL=1, BTYPE=01 */
        for (size_t i = 0; i < sizeof(raw) - 1; ++i) {
            int s = raw[i];
            putcode(fixed_code(s), fixed_len(s));
        }
        putcode(fixed_code(256), fixed_len(256));
        align();
        emit(out, raw, sizeof(raw) - 1);
    }
    /* fixed literals exercising the 9-bit symbol range (144..255) */
    {
        uint8_t raw[48];
        begin();
        putbits(1, 1); putbits(1, 2);
        for (int i = 0; i < 48; ++i) {
            raw[i] = (uint8_t)(144 + (i * 7) % 112);
            int sym = raw[i];
            putcode(fixed_code(sym), fixed_len(sym));
        }
        putcode(fixed_code(256), fixed_len(256));
        align();
        emit(out, raw, sizeof(raw));
    }
    /* two blocks: non-final stored, then final fixed */
    {
        const uint8_t r1[] = "PART1:";
        const uint8_t r2[] = "PART2!";
        uint8_t raw[12];
        memcpy(raw, r1, 6); memcpy(raw + 6, r2, 6);
        begin();
        putbits(0, 1); putbits(0, 2); /* BFINAL=0, stored */
        align();
        putbits(6, 16); putbits((int)(~6 & 0xffff), 16);
        for (int i = 0; i < 6; ++i) putbits(r1[i], 8);
        /* next block starts at current bit position (byte aligned after 6 bytes) */
        putbits(1, 1); putbits(1, 2);
        for (int i = 0; i < 6; ++i) {
            int sym = r2[i];
            putcode(fixed_code(sym), fixed_len(sym));
        }
        putcode(fixed_code(256), fixed_len(256));
        align();
        emit(out, raw, sizeof(raw));
    }
    /* fixed-Huffman block with an LZ77 match (length 21, distance 3) */
    {
        uint8_t raw[24];
        for (int i = 0; i < 24; ++i) raw[i] = (uint8_t)("abc"[i % 3]);
        begin();
        putbits(1, 1); putbits(1, 2);
        for (int i = 0; i < 3; ++i) putcode(fixed_code(raw[i]), fixed_len(raw[i]));
        putcode(fixed_code(269), fixed_len(269)); /* base 19 + 2 extra bits */
        putbits(2, 2);
        putcode(2, 5); /* distance code 2: base 3 */
        putcode(fixed_code(256), fixed_len(256));
        align();
        emit(out, raw, sizeof(raw));
    }
    /* Long fixed stream with 258-byte matches and trailing literals. Exact
     * and short destination capacities exercise the fast-to-exact boundary. */
    {
        uint8_t raw[782];
        memset(raw, 'A', sizeof(raw));
        begin();
        putbits(1, 1); putbits(1, 2);
        putcode(fixed_code('A'), fixed_len('A'));
        for (int i = 0; i < 3; ++i) {
            putcode(fixed_code(285), fixed_len(285));
            putcode(0, 5); /* distance 1 */
        }
        for (int i = 0; i < 7; ++i) putcode(fixed_code('A'), fixed_len('A'));
        putcode(fixed_code(256), fixed_len(256));
        align();
        emit(out, raw, sizeof(raw));
    }
    /* Streams produced by the real in-tree encoder. */
    {
        static const char *texts[] = {
            "The quick brown fox jumps over the lazy dog, again and again",
            "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaabcdefghijk",
            "0123456789012345678901234567890123456789abcdefghijklmnopqrstuvwxyz"
        };
        const exr_allocator *a = exr_default_allocator();
        for (int k = 0; k < 3; ++k) {
            const uint8_t *raw = (const uint8_t *)texts[k];
            size_t n = strlen(texts[k]);
            exr_out_buf compressed = {0};
            if (exr_deflate_zlib(a, raw, n, &compressed) != EXR_SUCCESS) continue;
            uint8_t *comp = compressed.data;
            size_t cs = compressed.size;
            if (cs < 3) { free(comp); continue; }
            uint8_t dec[4096];
            size_t got = 0;
            if (exr_inflate_zlib(comp, cs, dec, n, &got) != EXR_SUCCESS ||
                got != n || memcmp(dec, raw, n) != 0) {
                fprintf(stderr, "in-tree inflate mismatch on dynamic block\n");
                free(comp);
                return 1;
            }
            for (size_t i = 0; i < cs; ++i) printf("%02x", comp[i]);
            putchar(' ');
            for (size_t i = 0; i < n; ++i) printf("%02x", raw[i]);
            putchar('\n');
            free(comp);
        }
    }
    return 0;
}
