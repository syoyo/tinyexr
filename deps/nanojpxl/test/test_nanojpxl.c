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
                /* 9 and up: noise with low zero bits, the leaf multiplier */
                case 9: v = (uint16_t)(rng() << 1); break;
                case 10: v = (uint16_t)((x * 3 + (rng() & 7)) << 4); break;
                case 11: v = (uint16_t)((x + y + (rng() & 3)) << 5); break;
                case 12: v = (uint16_t)(rng() << 6); break;
                case 13: v = (uint16_t)(rng() << 9); break;
                case 14: v = (uint16_t)(rng() << 15); break;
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

#ifdef NANOJPXL_WITH_LIBJXL
static int libjxl_decode_float(const uint8_t *data, size_t size, float *out,
                               size_t bytes) {
    JxlDecoder *d = JxlDecoderCreate(NULL);
    JxlPixelFormat f = {1, JXL_TYPE_FLOAT, JXL_NATIVE_ENDIAN, 0};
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
    /* buffers of exactly the stated capacity, so ASan sees any write past it */
    for (i = 0; i <= 12; ++i) {
        const size_t len = i == 0 ? size : i == 1 ? size - 1
                           : i < 6 ? (size_t)rng() % size
                           : size + (size_t)rng() % 64; /* room to spare */
        size_t got = 0;
        uint8_t *out = malloc(len ? len : 1);
        r = nanojpxl_encode_gray16(out, len, &got, src, w, h, w);
        if (len < size)
            CHECK(r == NANOJPXL_ERROR_DST_TOO_SMALL, "capacity too small");
        else
            CHECK(r == NANOJPXL_OK && got == size && !memcmp(out, enc, size),
                  "capacity enough");
        free(out);
    }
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

/* ---- half and float samples, held as bit patterns ---- */

/* The value of a finite half, as the bit pattern of a float. */
static uint32_t half_as_float(uint16_t h) {
    const uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
    uint32_t e = (h >> 10) & 31u, m = h & 1023u;
    if (e) return sign | ((e + 112u) << 23) | (m << 13);
    if (!m) return sign;
    for (e = 113; !(m & 1024u); --e) m <<= 1;
    return sign | (e << 23) | ((m & 1023u) << 13);
}

static uint32_t float_bits(int kind, uint32_t x, uint32_t y, int wide) {
    static const uint32_t half_special[] = {0,      0x8000, 0x0001, 0x8001,
                                            0x03ff, 0x0400, 0x7bff, 0xfbff,
                                            0x7c00, 0xfc00, 0x7e00, 0x7d01,
                                            0xffff, 0x3c00, 0xbc00, 0x7fff};
    static const uint32_t float_special[] = {
        0,          0x80000000u, 1,          0x80000001u,
        0x007fffff, 0x00800000,  0x7f7fffff, 0xff7fffffu,
        0x7f800000, 0xff800000u, 0x7fc00000, 0x7f800001,
        0xffffffffu, 0x3f800000, 0xbf800000u, 0x7fffffff};
    const uint32_t mask = wide ? 0xffffffffu : 0xffffu;
    switch (kind) {
        case 0: return (wide ? float_special : half_special)[rng() % 16];
        case 1: return (uint32_t)(rng() ^ (rng() << 16)) & mask; /* noise */
        case 2: /* a smooth ramp */
            return ((wide ? 0x3f800000u : 0x3c00u) + x * 3 + y * 5) & mask;
        case 3: /* crossing zero */
            return (x + y) & 1 ? (x & 63u) : ((wide ? 0x80000000u : 0x8000u) | y);
        case 4: return wide ? 0x3f800000u : 0x3c00u; /* flat */
        /* 6 and up: low zero bits, as quantised samples have */
        case 6: return (uint32_t)(rng() << 3) & mask;
        case 7: return (uint32_t)((rng() ^ (rng() << 16)) << 13) & mask;
        case 8: /* 1.0, 2.0 and the like: more than 15 zero bits */
            return (wide ? 0x3f800000u : 0x3c00u) +
                   (rng() % 3 << (wide ? 23 : 10));
        default: /* few values: the palette, for half */
            return (wide ? float_special : half_special)[(x / 9 + y / 7) % 5];
    }
}

static void float_round_trip(uint32_t w, uint32_t h, int kind, int wide) {
    const size_t n = (size_t)w * h, bytes = n * (wide ? 4 : 2);
    const size_t cap = wide ? nanojpxl_encode_bound_float32(w, h)
                            : nanojpxl_encode_bound(w, h);
    const size_t wsz = nanojpxl_decode_workspace_size(w, h);
    const nanojpxl_sample_type want =
        wide ? NANOJPXL_FLOAT32 : NANOJPXL_FLOAT16;
    void *src = malloc(bytes), *dst = malloc(bytes), *ws = malloc(wsz);
    uint8_t *enc = malloc(cap), *exact;
    nanojpxl_sample_type type = NANOJPXL_UINT16;
    uint32_t iw = 0, ih = 0, x, y;
    size_t size = 0, got = 0, i;
    nanojpxl_result r;
    gw = w;
    gh = h;
    gk = kind + (wide ? 200 : 100);
    for (y = 0; y < h; ++y)
        for (x = 0; x < w; ++x) {
            const uint32_t v = float_bits(kind, x, y, wide);
            if (wide)
                memcpy((float *)src + (size_t)y * w + x, &v, 4);
            else
                ((uint16_t *)src)[(size_t)y * w + x] = (uint16_t)v;
        }
    r = wide ? nanojpxl_encode_float32(enc, cap, &size, src, w, h, w)
             : nanojpxl_encode_float16(enc, cap, &size, src, w, h, w);
    CHECK(r == NANOJPXL_OK, "float encode");
    CHECK(nanojpxl_info_type(enc, size, &iw, &ih, &type) == NANOJPXL_OK &&
              iw == w && ih == h && type == want,
          "float info");
    memset(dst, 0x5a, bytes);
    r = wide ? nanojpxl_decode_float32(dst, w, h, w, enc, size, ws, wsz)
             : nanojpxl_decode_float16(dst, w, h, w, enc, size, ws, wsz);
    CHECK(r == NANOJPXL_OK && memcmp(src, dst, bytes) == 0, "float decode");
    /* every other entry point refuses the file */
    CHECK(nanojpxl_decode_gray16(dst, w, h, w, enc, size, ws, wsz) ==
              NANOJPXL_ERROR_UNSUPPORTED,
          "float file as integers");
    r = wide ? nanojpxl_decode_float16(dst, w, h, w, enc, size, ws, wsz)
             : nanojpxl_decode_float32(dst, w, h, w, enc, size, ws, wsz);
    CHECK(r == NANOJPXL_ERROR_UNSUPPORTED, "float file as the other width");
#ifdef NANOJPXL_WITH_LIBJXL
    {
        float *out = malloc(n * 4);
        int same = libjxl_decode_float(enc, size, out, n * 4);
        for (i = 0; same && i < n; ++i) {
            uint32_t got_bits, want_bits;
            memcpy(&got_bits, out + i, 4);
            if (wide) {
                memcpy(&want_bits, (float *)src + i, 4);
            } else {
                const uint16_t v = ((uint16_t *)src)[i];
                if ((v & 0x7c00) == 0x7c00) continue; /* libjxl: no inf/NaN */
                want_bits = half_as_float(v);
            }
            same = got_bits == want_bits;
        }
        CHECK(same, "libjxl float decode");
        free(out);
    }
#else
    (void)half_as_float;
#endif
    for (i = 0; i < 3; ++i) { /* exactly sized buffers, for ASan */
        const size_t len = i == 0 ? size : i == 1 ? size - 1
                                                  : (size_t)rng() % size;
        exact = malloc(len ? len : 1);
        r = wide ? nanojpxl_encode_float32(exact, len, &got, src, w, h, w)
                 : nanojpxl_encode_float16(exact, len, &got, src, w, h, w);
        CHECK(len == size ? r == NANOJPXL_OK && got == size &&
                                !memcmp(exact, enc, size)
                          : r == NANOJPXL_ERROR_DST_TOO_SMALL,
              "float capacity");
        free(exact);
    }
    for (i = 0; i < 100; ++i) { /* damage: any result, no crash */
        const size_t at = (size_t)rng() % size;
        const uint8_t bit = (uint8_t)(1u << (rng() % 8));
        enc[at] ^= bit;
        (void)(wide ? nanojpxl_decode_float32(dst, w, h, w, enc, size, ws, wsz)
                    : nanojpxl_decode_float16(dst, w, h, w, enc, size, ws,
                                              wsz));
        enc[at] ^= bit;
    }
    free(src);
    free(dst);
    free(ws);
    free(enc);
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
        for (k = 0; k < 15; ++k) round_trip(sizes[i][0], sizes[i][1], k);
    {
        static const uint32_t fsizes[][2] = {
            {1, 1}, {17, 5}, {1, 300}, {256, 256}, {257, 2}, {40, 513},
            {600, 600}};
        for (i = 0; i < sizeof(fsizes) / sizeof(fsizes[0]); ++i)
            for (k = 0; k < 9; ++k) {
                float_round_trip(fsizes[i][0], fsizes[i][1], k, 0);
                float_round_trip(fsizes[i][0], fsizes[i][1], k, 1);
            }
    }
    printf("%d checks, %d failures\n", g_checks, g_fail);
    return g_fail != 0;
}
