/*
 * nanojpxl - EXR chunk round trips and negative cases.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nanojpxl_exr.h"

static int g_fail, g_checks;
#define CHECK(c, what)                        \
    do {                                      \
        ++g_checks;                           \
        if (!(c)) {                           \
            ++g_fail;                         \
            printf("FAIL %s (case %d)\n", what, id); \
        }                                     \
    } while (0)

static uint32_t rng_state = 7;
static uint32_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static size_t block_size(const nanojpxl_exr_block *b) {
    size_t n = 0;
    int32_t line, c, x;
    for (line = 0; line < b->num_lines; ++line)
        for (c = 0; c < b->num_channels; ++c) {
            const nanojpxl_exr_channel *ch = &b->channels[c];
            if ((b->y + line) % ch->y_sampling) continue;
            for (x = b->x; x < b->x + b->width; ++x)
                if (x % ch->x_sampling == 0) n += ch->type == NANOJPXL_EXR_HALF ? 2u : 4u;
        }
    return n;
}

static void run(int id, const nanojpxl_exr_block *b, int noise) {
    const size_t n = block_size(b);
    const size_t wsz = nanojpxl_exr_workspace_size(b, n);
    uint8_t *src = malloc(n), *enc = malloc(n), *dst = malloc(n);
    void *ws = malloc(wsz ? wsz : 1);
    size_t size = 0, i;
    nanojpxl_result r;
    CHECK(wsz != 0, "workspace size");
    for (i = 0; i < n; ++i)
        src[i] = noise ? (uint8_t)rng() : (uint8_t)(i / 97);
    r = nanojpxl_exr_compress(b, src, n, enc, n, &size, ws, wsz);
    CHECK(r == NANOJPXL_OK && size <= n, "compress");
    /* a tiny block cannot pay for the headers and stays raw */
    CHECK(noise ? size == n : size < n || n < 512, "raw fallback or ratio");
    if (size == n) {
        CHECK(memcmp(src, enc, n) == 0, "raw copy");
    } else {
        r = nanojpxl_exr_decompress(b, enc, size, dst, n, ws, wsz);
        CHECK(r == NANOJPXL_OK && memcmp(src, dst, n) == 0, "decompress");
        CHECK(nanojpxl_exr_decompress(b, enc, size - 1, dst, n, ws, wsz) !=
                  NANOJPXL_OK,
              "truncated chunk");
        CHECK(nanojpxl_exr_decompress(b, enc, size, dst, n - 1, ws, wsz) !=
                  NANOJPXL_OK,
              "wrong block size");
        for (i = 0; i < 100; ++i) {
            const size_t at = (size_t)rng() % size;
            const uint8_t bit = (uint8_t)(1u << (rng() % 8));
            enc[at] ^= bit;
            (void)nanojpxl_exr_decompress(b, enc, size, dst, n, ws, wsz);
            enc[at] ^= bit;
        }
    }
    free(src);
    free(enc);
    free(dst);
    free(ws);
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
           (uint32_t)p[3] << 24;
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* A version 1 chunk, built here as the old writer laid it out, still reads. */
static void version1(int id, const nanojpxl_exr_block *b) {
    const size_t n = block_size(b);
    const size_t wsz = nanojpxl_exr_workspace_size(b, n);
    const size_t width = (size_t)b->width;
    const size_t per = ((size_t)1 << 22) / width ? ((size_t)1 << 22) / width : 1;
    uint8_t *src = malloc(n), *dst = malloc(n), *enc;
    uint16_t *img = calloc(n + 1, 8 * 2); /* ample for these blocks */
    void *ws = malloc(wsz);
    size_t rows = 0, off = 0, pos = 8, i, row, cap;
    size_t first[8], filled[8], lines[8];
    int32_t line, c, x;
    for (i = 0; i < n; ++i) src[i] = (uint8_t)(i / 97);
    for (c = 0; c < b->num_channels; ++c) {
        const nanojpxl_exr_channel *ch = &b->channels[c];
        lines[c] = 0;
        for (line = 0; line < b->num_lines; ++line)
            if (!((b->y + line) % ch->y_sampling)) ++lines[c];
        first[c] = rows;
        filled[c] = 0;
        rows += lines[c] * (ch->type == NANOJPXL_EXR_HALF ? 1u : 2u);
    }
    for (line = 0; line < b->num_lines; ++line)
        for (c = 0; c < b->num_channels; ++c) {
            const nanojpxl_exr_channel *ch = &b->channels[c];
            const int wide = ch->type != NANOJPXL_EXR_HALF;
            uint16_t *hi, *lo;
            size_t count = 0;
            if ((b->y + line) % ch->y_sampling) continue;
            hi = img + (first[c] + filled[c]) * width;
            lo = hi + lines[c] * width;
            ++filled[c];
            for (x = b->x; x < b->x + b->width; ++x) {
                if (x % ch->x_sampling) continue;
                if (wide) {
                    lo[count] = (uint16_t)(src[off] | src[off + 1] << 8);
                    off += 2;
                }
                hi[count++] = (uint16_t)(src[off] | src[off + 1] << 8);
                off += 2;
            }
            for (i = count; i < width; ++i) {
                hi[i] = hi[count - 1];
                if (wide) lo[i] = lo[count - 1];
            }
        }
    cap = 8 + 8 * nanojpxl_encode_bound(b->width, rows < per ? rows : per);
    enc = malloc(cap);
    put32(enc, 0x4C584A54u);
    put32(enc + 4, 1);
    for (row = 0; row < rows; row += per) {
        const size_t h = rows - row < per ? rows - row : per;
        size_t len = 0;
        CHECK(nanojpxl_encode_gray16(enc + pos + 4, cap - pos - 4, &len,
                                     img + row * width, (uint32_t)width,
                                     (uint32_t)h, width) == NANOJPXL_OK,
              "v1 stream");
        put32(enc + pos, (uint32_t)len);
        pos += 4 + len;
    }
    CHECK(nanojpxl_exr_decompress(b, enc, pos, dst, n, ws, wsz) ==
                  NANOJPXL_OK &&
              memcmp(src, dst, n) == 0,
          "version 1 chunk");
    free(src);
    free(dst);
    free(enc);
    free(img);
    free(ws);
}

/* The error bound of mantissa_bits, on random bit patterns. */
static void quantised(int id, const nanojpxl_exr_block *b, int bits) {
    const size_t n = block_size(b);
    const size_t wsz = nanojpxl_exr_workspace_size(b, n);
    uint8_t *src = malloc(n), *enc = malloc(n), *dst = malloc(n);
    void *ws = malloc(wsz);
    nanojpxl_exr_block q = *b;
    size_t size = 0, off = 0, i;
    int32_t line, c, x;
    int ok = 1;
    q.mantissa_bits = bits;
    /* smooth enough to shrink, with every exponent, inf and NaN */
    for (i = 0; i + 4 <= n; i += 4)
        put32(src + i, (rng() % 8 ? 0x3c003c00u : rng()) ^ (rng() & 0x007f007fu));
    for (; i < n; ++i) src[i] = 0;
    CHECK(nanojpxl_exr_compress(&q, src, n, enc, n, &size, ws, wsz) ==
              NANOJPXL_OK,
          "quantised compress");
    if (size < n) {
        CHECK(nanojpxl_exr_decompress(&q, enc, size, dst, n, ws, wsz) ==
                  NANOJPXL_OK,
              "quantised decompress");
        for (line = 0; line < b->num_lines; ++line)
            for (c = 0; c < b->num_channels; ++c) {
                const nanojpxl_exr_channel *ch = &b->channels[c];
                const int half = ch->type == NANOJPXL_EXR_HALF;
                const int mant = half ? 10 : 23;
                const uint32_t inf = half ? 0x7c00u : 0x7f800000u;
                const uint32_t sign = half ? 0x8000u : 0x80000000u;
                if ((b->y + line) % ch->y_sampling) continue;
                for (x = b->x; x < b->x + b->width; ++x) {
                    uint32_t a, z, am, zm, step;
                    if (x % ch->x_sampling) continue;
                    a = half ? (uint32_t)(src[off] | src[off + 1] << 8)
                             : get32(src + off);
                    z = half ? (uint32_t)(dst[off] | dst[off + 1] << 8)
                             : get32(dst + off);
                    off += half ? 2 : 4;
                    am = a & ~sign;
                    zm = z & ~sign;
                    if (ch->type == NANOJPXL_EXR_UINT || bits >= mant ||
                        am >= inf) {
                        ok &= a == z;
                        continue;
                    }
                    step = 1u << (mant - bits);
                    /* same sign, finite, a multiple of the step, and within
                     * half a step (a whole one below infinity) */
                    ok &= (a & sign) == (z & sign) && zm < inf &&
                          !(zm & (step - 1));
                    ok &= am > zm ? am - zm <= (zm + step >= inf ? step - 1
                                                                 : step / 2)
                                  : zm - am <= step / 2;
                }
            }
        CHECK(ok, "quantisation bound");
    }
    free(src);
    free(enc);
    free(dst);
    free(ws);
}

int main(void) {
    static const nanojpxl_exr_channel half3[] = {
        {1, 1, 1}, {1, 1, 1}, {1, 1, 1}};
    static const nanojpxl_exr_channel mixed[] = {
        {0, 1, 1}, {1, 2, 2}, {2, 2, 1}, {1, 1, 1}};
    const nanojpxl_exr_block blocks[] = {
        {half3, 3, 0, 0, 320, 224},  {mixed, 4, 0, 0, 33, 17},
        {mixed, 4, -6, -4, 300, 40}, {half3, 1, 0, 0, 1, 64},
        /* more rows than one stream holds */
        {half3, 2, 0, 0, 40000, 64},
    };
    size_t i;
    int k;
    for (i = 0; i < sizeof(blocks) / sizeof(blocks[0]); ++i)
        for (k = 0; k < 2; ++k) run((int)(i * 2) + k, &blocks[i], k);
    for (i = 0; i < sizeof(blocks) / sizeof(blocks[0]); ++i) {
        version1((int)i, &blocks[i]);
        for (k = 1; k <= 23; k += 3) quantised((int)i, &blocks[i], k);
    }
    printf("%d checks, %d failures\n", g_checks, g_fail);
    return g_fail != 0;
}
