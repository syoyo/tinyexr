/*
 * nanojpxl - round trips and negative cases. With -DNANOJPXL_WITH_LIBJXL the
 * encoder's output is also decoded by libjxl.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nanojpxl.h"
#ifdef NANOJPXL_WITH_LIBJXL
#include <jxl/decode.h>
#endif

static int g_fail, g_checks;
#define CHECK(c, what)                                  \
    do {                                                \
        ++g_checks;                                     \
        if (!(c)) {                                     \
            ++g_fail;                                   \
            printf("FAIL %s (%ux%u kind %d)\n", what,   \
                   (unsigned)gw, (unsigned)gh, gk);     \
        }                                               \
    } while (0)

static uint32_t gw, gh;
static int gk;
static uint32_t rng_state = 1;
static uint32_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static void fill(uint16_t *p, uint32_t w, uint32_t h, int kind) {
    uint32_t x, y;
    for (y = 0; y < h; ++y)
        for (x = 0; x < w; ++x) {
            uint16_t v;
            switch (kind) {
                case 0: v = 0; break;
                case 1: v = 65535; break;
                case 2: v = (uint16_t)rng(); break;
                case 3: v = (uint16_t)(x * 11 + y * 37); break;
                case 4: v = (uint16_t)((rng() & 3) * 9000); break;
                case 5: v = (uint16_t)((x + y) & 1 ? 65535 : 0); break;
                case 7: /* few values far apart: palette */
                    v = (uint16_t)((rng() % 300) * 211);
                    break;
                case 8: /* 9000 values: large table */
                    v = (uint16_t)((rng() % 9000) * 7);
                    break;
                default:
                    v = (uint16_t)(y % 7 ? 1000 : (rng() % 50 ? 1000 : rng()));
                    break;
            }
            p[(size_t)y * w + x] = v;
        }
}

#ifdef NANOJPXL_WITH_LIBJXL
static int libjxl_decode(const uint8_t *data, size_t size, uint16_t *out,
                         size_t bytes) {
    JxlDecoder *d = JxlDecoderCreate(NULL);
    JxlPixelFormat f = {1, JXL_TYPE_UINT16, JXL_NATIVE_ENDIAN, 0};
    int ok = 0;
    JxlDecoderSubscribeEvents(d, JXL_DEC_FULL_IMAGE);
    JxlDecoderSetInput(d, data, size);
    JxlDecoderCloseInput(d);
    for (;;) {
        const JxlDecoderStatus s = JxlDecoderProcessInput(d);
        if (s == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
            if (JxlDecoderSetImageOutBuffer(d, &f, out, bytes)) break;
        } else if (s == JXL_DEC_FULL_IMAGE) {
            ok = 1;
        } else {
            if (s != JXL_DEC_SUCCESS) ok = 0;
            break;
        }
    }
    JxlDecoderDestroy(d);
    return ok;
}
#endif

static void round_trip(uint32_t w, uint32_t h, int kind) {
    const size_t n = (size_t)w * h;
    const size_t cap = nanojpxl_encode_bound(w, h);
    const size_t wsz = nanojpxl_decode_workspace_size(w, h);
    uint16_t *src = malloc(n * 2), *dst = malloc(n * 2);
    uint8_t *enc = malloc(cap), *cut = NULL;
    void *ws = malloc(wsz);
    size_t size = 0, i;
    uint32_t iw = 0, ih = 0;
    nanojpxl_result r;
    gw = w;
    gh = h;
    gk = kind;
    fill(src, w, h, kind);
    r = nanojpxl_encode_gray16(enc, cap, &size, src, w, h, w);
    CHECK(r == NANOJPXL_OK, "encode");
    CHECK(nanojpxl_info(enc, size, &iw, &ih) == NANOJPXL_OK && iw == w &&
              ih == h,
          "info");
    memset(dst, 0x5a, n * 2);
    r = nanojpxl_decode_gray16(dst, w, h, w, enc, size, ws, wsz);
    CHECK(r == NANOJPXL_OK && memcmp(src, dst, n * 2) == 0, "decode");
#ifdef NANOJPXL_WITH_LIBJXL
    memset(dst, 0x5a, n * 2);
    CHECK(libjxl_decode(enc, size, dst, n * 2) &&
              memcmp(src, dst, n * 2) == 0,
          "libjxl decode");
#endif
    CHECK(nanojpxl_encode_gray16(enc, size - 1, &i, src, w, h, w) ==
              NANOJPXL_ERROR_DST_TOO_SMALL,
          "short destination");
    CHECK(nanojpxl_encode_gray16(enc, size, &i, src, w, h, w) == NANOJPXL_OK &&
              i == size,
          "exact destination");
    CHECK(nanojpxl_decode_gray16(dst, w, h, w, enc, size, ws, 64) ==
              NANOJPXL_ERROR_WORKSPACE,
          "small workspace");
    CHECK(nanojpxl_decode_gray16(dst, w + 1, h, w + 1, enc, size, ws, wsz) !=
              NANOJPXL_OK,
          "wrong size");
    /* truncations and bit flips: any result, no crash (run under ASan) */
    for (i = 0; i < 40; ++i) {
        const size_t len = (size_t)rng() % size;
        cut = malloc(len ? len : 1);
        memcpy(cut, enc, len);
        (void)nanojpxl_decode_gray16(dst, w, h, w, cut, len, ws, wsz);
        free(cut);
    }
    for (i = 0; i < 200; ++i) {
        const size_t at = (size_t)rng() % size;
        const uint8_t bit = (uint8_t)(1u << (rng() % 8));
        enc[at] ^= bit;
        (void)nanojpxl_decode_gray16(dst, w, h, w, enc, size, ws, wsz);
        enc[at] ^= bit;
    }
    free(src);
    free(dst);
    free(enc);
    free(ws);
}

int main(void) {
    static const uint32_t sizes[][2] = {
        {1, 1},    {2, 1},    {1, 2},    {17, 5},   {1, 300},  {300, 1},
        {255, 3},  {256, 256}, {257, 2}, {2, 257},  {513, 40}, {40, 513},
        {2100, 9}, {9, 2100},
        {128, 128}, {300, 257}, {16384, 1}};
    size_t i;
    int k;
    for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i)
        for (k = 0; k < 9; ++k) round_trip(sizes[i][0], sizes[i][1], k);
    printf("%d checks, %d failures\n", g_checks, g_fail);
    return g_fail != 0;
}
