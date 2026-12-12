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
                if (x % ch->x_sampling == 0) n += ch->wide ? 4u : 2u;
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

int main(void) {
    static const nanojpxl_exr_channel half3[] = {
        {0, 1, 1}, {0, 1, 1}, {0, 1, 1}};
    static const nanojpxl_exr_channel mixed[] = {
        {1, 1, 1}, {0, 2, 2}, {1, 2, 1}, {0, 1, 1}};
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
    printf("%d checks, %d failures\n", g_checks, g_fail);
    return g_fail != 0;
}
