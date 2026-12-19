/*
 * TinyEXR - DEFLATE fast lookup/loop vectors for the Lean model
 * (lean/Exr/DeflateFast.lean, lean/DeflateFastCheck.lean).
 *
 * T lines: explicit canonical code-length profiles; the C builder's
 * normalized effective table over all 32768 15-bit prefixes is hashed.
 * S lines: zlib streams large enough to enter the C fast decode loop
 * (>=16 input bytes and >=320 output bytes at the handoff check); the in-tree
 * decoder's output is checked against the Lean fast-loop model.
 * R lines: malformed fast-path streams that the in-tree decoder must reject
 * and the Lean fast-loop model must reject as a failed run.
 * B lines: one physical bit-buffer refill/consume transition per line after
 * 64 bits are prefetched; the C macro arithmetic is checked against the Lean
 * `bufRefill`/`bufConsume` window model.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exr_internal.h"

int exr_test_defl_build(const uint8_t *lens, size_t n, int kind,
                        uint32_t *out_hash, uint32_t *out_valid,
                        uint32_t *out_invalid);
void exr_test_defl_buf_refill(const uint8_t *src, size_t sn,
                              uint64_t *bits, uint32_t *cnt, size_t *pos);
void exr_test_defl_buf_consume(uint64_t *bits, uint32_t *cnt, uint32_t x);
uint32_t exr_test_defl_buf_cnt6(uint32_t cnt);

static uint64_t stream_bits64(const uint8_t *data, size_t off) {
    uint64_t v = 0;
    for (int i = 0; i < 64; ++i) {
        size_t p = off + (size_t)i;
        uint64_t b = (uint64_t)((data[p / 8] >> (p % 8)) & 1u);
        v |= b << i;
    }
    return v;
}

static void print_hex_bytes(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; ++i) printf("%02x", p[i]);
}

static void emit_buf_transition(const uint8_t *data, size_t dn,
                                size_t off, size_t w,
                                uint64_t bits, uint32_t cnt, size_t pos,
                                int op, uint32_t arg,
                                uint64_t nbits, uint32_t ncnt, size_t npos, size_t nw) {
    printf("B ");
    print_hex_bytes(data, dn);
    printf(" %zu %zu %llx %u %zu %d %u %llx %u %zu %zu\n",
           off, w, (unsigned long long)bits, (unsigned)(cnt & 63u), pos,
           op, (unsigned)arg, (unsigned long long)nbits,
           (unsigned)(ncnt & 63u), npos, nw);
}

static void emit_buf_vectors(void) {
    uint8_t data[128];
    for (size_t i = 0; i < sizeof(data); ++i) data[i] = (uint8_t)(i * 73u + 19u);
    static const uint32_t ops[8][2] = {
        {1, 13}, {1, 21}, {0, 0}, {1, 0x80000011u},
        {0, 0}, {1, 25}, {0, 0}, {1, 9}
    };
    for (size_t off0 = 0; off0 < 8; ++off0) {
        size_t off = off0;
        size_t cnt = 56 + ((8 - (off % 8)) % 8);
        size_t pos = (off + cnt) / 8;
        size_t w = 64;
        uint64_t bits = stream_bits64(data, off);
        uint32_t cnt32 = (uint32_t)cnt;
        for (int k = 0; k < 8; ++k) {
            int op = (int)ops[k][0];
            uint32_t arg = ops[k][1];
            uint64_t nbits = bits;
            uint32_t ncnt32 = cnt32;
            size_t npos = pos;
            size_t noff = off;
            size_t nw = w;
            if (op == 0) {
                exr_test_defl_buf_refill(data, sizeof(data), &nbits, &ncnt32, &npos);
                nw = 64;
            } else {
                uint32_t consumed = arg & 63u;
                exr_test_defl_buf_consume(&nbits, &ncnt32, arg);
                noff += consumed;
                nw -= consumed;
            }
            emit_buf_transition(data, sizeof(data), off, w, bits, cnt32, pos,
                                op, arg, nbits, ncnt32, npos, nw);
            bits = nbits; cnt32 = ncnt32; pos = npos; off = noff; w = nw;
        }
    }
}

static void emit_table(const uint8_t *lens, size_t n, int kind) {
    uint32_t h = 0, valid = 0, invalid = 0;
    if (!exr_test_defl_build(lens, n, kind, &h, &valid, &invalid)) {
        fprintf(stderr, "test table rejected unexpectedly\n");
        exit(1);
    }
    printf("T %d %zu", kind, n);
    for (size_t i = 0; i < n; ++i) printf(" %u", (unsigned)lens[i]);
    printf(" %08x %u %u\n", (unsigned)h, (unsigned)valid, (unsigned)invalid);
}

static uint8_t out[16384];
static size_t ofs, bits_used;
static uint64_t bitbuf;

static void putbits(uint32_t v, int n) {
    bitbuf |= (uint64_t)v << bits_used;
    bits_used += (size_t)n;
    while (bits_used >= 8) {
        if (ofs >= sizeof(out)) { fprintf(stderr, "vector overflow\n"); exit(1); }
        out[ofs++] = (uint8_t)bitbuf;
        bitbuf >>= 8;
        bits_used -= 8;
    }
}

static int revbits(int v, int n) {
    int r = 0;
    for (int i = 0; i < n; ++i) r = (r << 1) | ((v >> i) & 1);
    return r;
}

static void putcode(int code, int len) { putbits((uint32_t)revbits(code, len), len); }
static void align_bits(void) { while (bits_used) putbits(0, 1); }

static uint32_t adler32_ref(const uint8_t *p, size_t n) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; ++i) {
        a = (a + p[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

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

static void emit_stream(const uint8_t *raw, size_t n) {
    uint8_t dec[16384];
    size_t got = 0;
    uint32_t a = adler32_ref(raw, n);
    if (ofs + 4 > sizeof(out)) { fprintf(stderr, "stream overflow\n"); exit(1); }
    out[ofs++] = (uint8_t)(a >> 24);
    out[ofs++] = (uint8_t)(a >> 16);
    out[ofs++] = (uint8_t)(a >> 8);
    out[ofs++] = (uint8_t)a;
    if (exr_inflate_zlib(out, ofs, dec, sizeof(dec), &got) != EXR_SUCCESS ||
        got != n || memcmp(dec, raw, n) != 0) {
        fprintf(stderr, "in-tree fast-path decode mismatch\n");
        exit(1);
    }
    printf("S ");
    for (size_t i = 0; i < ofs; ++i) printf("%02x", out[i]);
    putchar(' ');
    for (size_t i = 0; i < n; ++i) printf("%02x", raw[i]);
    putchar('\n');
}

static void emit_reject_fast(void) {
    uint8_t dec[16384];
    size_t got = 0;
    if (exr_inflate_zlib(out, ofs, dec, sizeof(dec), &got) == EXR_SUCCESS) {
        fprintf(stderr, "in-tree decoder accepted malformed fast-path vector\n");
        exit(1);
    }
    printf("R ");
    for (size_t i = 0; i < ofs; ++i) printf("%02x", out[i]);
    putchar('\n');
}

static void append_dummy_trailer(void) {
    out[ofs++] = 0; out[ofs++] = 0; out[ofs++] = 0; out[ofs++] = 0;
}

static void begin_zlib(void) {
    ofs = 0; bits_used = 0; bitbuf = 0;
    out[ofs++] = 0x78; out[ofs++] = 0x01;
}

int main(void) {
    /* Fixed canonical literal/length and distance alphabets. */
    {
        uint8_t lit[288], dist[32];
        for (int i = 0; i < 288; ++i)
            lit[i] = (uint8_t)(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
        for (int i = 0; i < 32; ++i) dist[i] = 5;
        emit_table(lit, sizeof(lit), 1);
        emit_table(dist, sizeof(dist), 2);
    }
    /* Incomplete and sparse canonical profiles (invalid slots exercised). */
    {
        static const uint8_t inc[3] = {2, 3, 3};
        static const uint8_t sparse[8] = {2, 0, 2, 2, 0, 2, 0, 0};
        emit_table(inc, sizeof(inc), 1);
        emit_table(sparse, sizeof(sparse), 1);
        uint8_t prec[19];
        for (int i = 0; i < 19; ++i) prec[i] = 5;
        emit_table(prec, sizeof(prec), 0);
    }
    /* Long-code chain forcing main table + subtable lookup for both tables. */
    {
        uint8_t chain[16];
        for (int i = 0; i < 16; ++i) chain[i] = (uint8_t)(i < 15 ? i + 1 : 15);
        emit_table(chain, sizeof(chain), 1);
        emit_table(chain, sizeof(chain), 2);
    }
    /* Fixed-Huffman long literal-only stream: >16 input and >320 output. */
    {
        uint8_t raw[600];
        for (size_t i = 0; i < sizeof(raw); ++i)
            raw[i] = (uint8_t)((i * 37u + 11u) & 255u);
        begin_zlib();
        putbits(1, 1); putbits(1, 2);
        for (size_t i = 0; i < sizeof(raw); ++i)
            putcode(fixed_code(raw[i]), fixed_len(raw[i]));
        putcode(fixed_code(256), fixed_len(256));
        align_bits();
        emit_stream(raw, sizeof(raw));
    }
    /* Fixed-Huffman stream with repeated matches and literal runs. */
    {
        uint8_t raw[854];
        for (int i = 0; i < 40; ++i) raw[i] = (uint8_t)('A' + (i % 13));
        for (int i = 40; i < 814; ++i) raw[i] = (uint8_t)'A';
        for (int i = 0; i < 40; ++i) raw[814 + i] = (uint8_t)('A' + (i % 13));
        begin_zlib();
        putbits(1, 1); putbits(1, 2);
        for (int i = 0; i < 40; ++i)
            putcode(fixed_code(raw[i]), fixed_len(raw[i]));
        for (int k = 0; k < 3; ++k) {
            putcode(fixed_code(285), fixed_len(285)); /* len 258 */
            putcode(0, 5);                            /* dist 1 */
        }
        for (int i = 0; i < 40; ++i)
            putcode(fixed_code(raw[814 + i]), fixed_len(raw[814 + i]));
        putcode(fixed_code(256), fixed_len(256));
        align_bits();
        emit_stream(raw, sizeof(raw));
    }
    /* Real in-tree dynamic encoder output, large enough for the fast loop. */
    {
        uint8_t raw[1024];
        for (size_t i = 0; i < sizeof(raw); ++i)
            raw[i] = (uint8_t)("the quick brown fox jumps over 0123456789 "[i % 44] ^ (i / 17));
        const exr_allocator *a = exr_default_allocator();
        exr_out_buf compressed = {0};
        if (exr_deflate_zlib(a, raw, sizeof(raw), &compressed) != EXR_SUCCESS) {
            fprintf(stderr, "in-tree deflate failed\n");
            exit(1);
        }
        if (compressed.size < 16) { fprintf(stderr, "dynamic stream too short\n"); exit(1); }
        uint8_t dec[16384];
        size_t got = 0;
        if (exr_inflate_zlib(compressed.data, compressed.size, dec, sizeof(dec), &got) != EXR_SUCCESS ||
            got != sizeof(raw) || memcmp(dec, raw, sizeof(raw)) != 0) {
            fprintf(stderr, "dynamic vector decode mismatch\n");
            exit(1);
        }
        printf("S ");
        for (size_t i = 0; i < compressed.size; ++i) printf("%02x", compressed.data[i]);
        putchar(' ');
        for (size_t i = 0; i < sizeof(raw); ++i) printf("%02x", raw[i]);
        putchar('\n');
        free(compressed.data);
    }
    /* Fast-loop rejection: fixed code 286 is invalid after a literal run,
     * with trailing input bytes keeping the fast-loop input margin. */
    {
        begin_zlib();
        putbits(1, 1); putbits(1, 2);
        for (int i = 0; i < 50; ++i)
            putcode(fixed_code('A' + (i % 26)), fixed_len('A' + (i % 26)));
        putcode(0xc6, 8);
        for (int i = 0; i < 120; ++i) putbits((uint32_t)(i * 29), 8);
        align_bits();
        append_dummy_trailer();
        emit_reject_fast();
    }
    /* Fast-loop rejection: distance larger than the output history after
     * literal writes. */
    {
        begin_zlib();
        putbits(1, 1); putbits(1, 2);
        for (int i = 0; i < 5; ++i)
            putcode(fixed_code('A' + i), fixed_len('A' + i));
        putcode(fixed_code(257), fixed_len(257)); /* length 3 */
        putcode(6, 5);                            /* distance base 9 */
        putbits(0, 2);                            /* extra => distance 9 > 5 */
        for (int i = 0; i < 120; ++i) putbits((uint32_t)(i * 31), 8);
        align_bits();
        append_dummy_trailer();
        emit_reject_fast();
    }
    emit_buf_vectors();
    return 0;
}
