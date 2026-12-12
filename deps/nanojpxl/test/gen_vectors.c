/*
 * nanojpxl - write lean/NanoJpxl/Vectors.lean: small images, libjxl files of
 * them and the bytes the C encoder produces.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <jxl/encode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nanojpxl.h"
#include "nanojpxl_exr.h"

static uint32_t rng_state = 1;
static uint32_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static void hex(FILE *f, const uint8_t *p, size_t n) {
    size_t i;
    fputc('"', f);
    for (i = 0; i < n; ++i) fprintf(f, "%02x", p[i]);
    fputc('"', f);
}

/* The same settings TinyEXR uses with libjxl. */
static size_t libjxl_encode(const uint16_t *px, uint32_t w, uint32_t h,
                            int effort, uint8_t *out, size_t cap) {
    JxlEncoder *enc = JxlEncoderCreate(NULL);
    JxlEncoderFrameSettings *fs;
    JxlBasicInfo info;
    JxlColorEncoding color;
    JxlPixelFormat fmt = {1, JXL_TYPE_UINT16, JXL_NATIVE_ENDIAN, 0};
    uint8_t *next = out;
    size_t avail = cap, n = 0;
    JxlEncoderInitBasicInfo(&info);
    info.xsize = w;
    info.ysize = h;
    info.bits_per_sample = 16;
    info.num_color_channels = 1;
    info.uses_original_profile = JXL_TRUE;
    JxlColorEncodingSetToLinearSRGB(&color, JXL_TRUE);
    JxlEncoderSetCodestreamLevel(enc, 10);
    JxlEncoderSetBasicInfo(enc, &info);
    JxlEncoderSetColorEncoding(enc, &color);
    fs = JxlEncoderFrameSettingsCreate(enc, NULL);
    JxlEncoderSetFrameLossless(fs, JXL_TRUE);
    JxlEncoderFrameSettingsSetOption(fs, JXL_ENC_FRAME_SETTING_EFFORT, effort);
    if (JxlEncoderAddImageFrame(fs, &fmt, px, (size_t)w * h * 2u) ==
        JXL_ENC_SUCCESS) {
        JxlEncoderCloseInput(enc);
        if (JxlEncoderProcessOutput(enc, &next, &avail) == JXL_ENC_SUCCESS)
            n = (size_t)(next - out);
    }
    JxlEncoderDestroy(enc);
    return n;
}

static uint16_t sample(int kind, uint32_t x, uint32_t y) {
    switch (kind) {
        case 0: return (uint16_t)(1000 + x * 7 + y * 13);
        case 1: return (uint16_t)rng();
        case 2: return (uint16_t)((rng() % 5) * 12345);
        case 3: return (uint16_t)(y % 3 ? 500 : 500 + (x % 40) * (x % 40));
        case 6: return (uint16_t)(rng() << 2);  /* leaf multiplier 4 */
        case 7: return (uint16_t)((x + y * 3 + (rng() & 3)) << 5);
        case 8: return (uint16_t)(rng() << 11); /* 2048 */
        case 5: /* 700 values far apart */
            return (uint16_t)((rng() % 700) * 93);
        default:
            return (uint16_t)((x / 16 + y / 8) % 2 ? 65535 : rng() % 16);
    }
}

/* ---- float vectors ---- */

static size_t libjxl_encode_float(const float *px, uint32_t w, uint32_t h,
                                  int bits, int effort, uint8_t *out,
                                  size_t cap) {
    JxlEncoder *enc = JxlEncoderCreate(NULL);
    JxlEncoderFrameSettings *fs;
    JxlBasicInfo info;
    JxlColorEncoding color;
    JxlPixelFormat fmt = {1, JXL_TYPE_FLOAT, JXL_NATIVE_ENDIAN, 0};
    uint8_t *next = out;
    size_t avail = cap, n = 0;
    JxlEncoderInitBasicInfo(&info);
    info.xsize = w;
    info.ysize = h;
    info.bits_per_sample = (uint32_t)bits;
    info.exponent_bits_per_sample = bits == 32 ? 8 : 5;
    info.num_color_channels = 1;
    info.uses_original_profile = JXL_TRUE;
    JxlColorEncodingSetToLinearSRGB(&color, JXL_TRUE);
    JxlEncoderSetCodestreamLevel(enc, 10);
    JxlEncoderSetBasicInfo(enc, &info);
    JxlEncoderSetColorEncoding(enc, &color);
    fs = JxlEncoderFrameSettingsCreate(enc, NULL);
    JxlEncoderSetFrameLossless(fs, JXL_TRUE);
    JxlEncoderFrameSettingsSetOption(fs, JXL_ENC_FRAME_SETTING_EFFORT, effort);
    if (JxlEncoderAddImageFrame(fs, &fmt, px, (size_t)w * h * 4u) ==
        JXL_ENC_SUCCESS) {
        JxlEncoderCloseInput(enc);
        if (JxlEncoderProcessOutput(enc, &next, &avail) == JXL_ENC_SUCCESS)
            n = (size_t)(next - out);
    }
    JxlEncoderDestroy(enc);
    return n;
}

/* A normal or zero half as a float, the values libjxl stores exactly. */
static uint32_t half_as_float(uint16_t v) {
    const uint32_t sign = (uint32_t)(v & 0x8000u) << 16;
    const uint32_t e = (v >> 10) & 31u, m = v & 1023u;
    return e ? sign | ((e + 112u) << 23) | (m << 13) : sign;
}

/* kind 0: finite values that libjxl keeps; 1: special values, ours only;
 * 2: noise around +-1; 3: seven values around 0, on which libjxl builds a
 * gradient tree whose property overflows 32 bits */
static uint32_t float_sample(int bits, int kind, uint32_t x, uint32_t y) {
    if (kind == 0) {
        const uint32_t v = 0x3c00u + x * 9u + y * 31u + (rng() & 7u);
        return bits == 16 ? (x % 7 == 6 ? v | 0x8000u : v)
                          : 0x3f800000u + x * 40000u + y * 9000u +
                                (rng() & 255u) + (x % 7 == 6 ? 0x80000000u : 0);
    }
    if (kind == 1) {
        static const uint32_t h[] = {0,      0x8000, 0x0001, 0x8001, 0x03ff,
                                     0x7bff, 0x7c00, 0xfc00, 0x7e00, 0x7d01,
                                     0xffff, 0x3c00};
        static const uint32_t f[] = {
            0,          0x80000000u, 1,          0x80000001u, 0x007fffff,
            0x7f7fffff, 0x7f800000,  0xff800000u, 0x7fc00000,  0x7f800001,
            0xffffffffu, 0x3f800000};
        return (bits == 16 ? h : f)[rng() % 12];
    }
    {
        const float v = kind == 2
                            ? (float)((int)(rng() % 2001) - 1000) / 64.0f
                            : (float)(int)(rng() % 7) * 0.5f - 1.0f;
        uint32_t u;
        memcpy(&u, &v, 4);
        return u;
    }
}

/* Append vector `id` to f. */
static int float_vector(FILE *f, size_t id, int bits, int kind, uint32_t w,
                        uint32_t h) {
    static const int efforts[] = {2, 3, 7};
    static uint8_t buf[1 << 20];
    static uint32_t px[1 << 14];
    static uint16_t half[1 << 14];
    static float in[1 << 14];
    const size_t n_px = (size_t)w * h;
    size_t i, n = 0, k;
    uint32_t x, y;
    nanojpxl_result r;
    for (y = 0; y < h; ++y)
        for (x = 0; x < w; ++x)
            px[(size_t)y * w + x] = float_sample(bits, kind, x, y);
    for (i = 0; i < n_px; ++i) {
        const uint32_t u =
            bits == 16 ? half_as_float((uint16_t)px[i]) : px[i];
        half[i] = (uint16_t)px[i];
        memcpy(&in[i], &u, 4);
    }
    fprintf(f, "def vector%zu : Vector :=\n  { name := \"%ux%u float%d kind %d\", "
               "width := %u, height := %u, kind := %d,\n    pixels := ",
            id, w, h, bits, kind, w, h, bits == 16 ? 1 : 2);
    if (bits == 16)
        hex(f, (const uint8_t *)half, n_px * 2);
    else
        hex(f, (const uint8_t *)px, n_px * 4);
    fputs(",\n    libjxl := [", f);
    for (k = 0; kind != 1 && k < sizeof(efforts) / sizeof(efforts[0]); ++k) {
        n = libjxl_encode_float(in, w, h, bits, efforts[k], buf, sizeof(buf));
        if (!n) return 1;
        fprintf(f, "%s(%d, ", k ? ",\n      " : "", efforts[k]);
        hex(f, buf, n);
        fputc(')', f);
    }
    fputs("],\n    ours := ", f);
    if (bits == 16)
        r = nanojpxl_encode_float16(buf, sizeof(buf), &n, half, w, h, w);
    else {
        static float raw[1 << 14];
        memcpy(raw, px, n_px * 4);
        r = nanojpxl_encode_float32(buf, sizeof(buf), &n, raw, w, h, w);
    }
    if (r != NANOJPXL_OK) return 1;
    hex(f, buf, n);
    fputs(" }\n\n", f);
    return 0;
}

/* Sample pairs (HALF?, bits kept, in, out) taken from a quantised chunk, for
 * the model of nanojpxl_exr.c's rounding. */
static int quantise_vectors(FILE *f) {
    static const uint32_t halves[] = {
        0x0000, 0x8000, 0x0001, 0x0200, 0x03ff, 0x0400, 0x3bff, 0x3c01,
        0x3dff, 0x3fff, 0xbfff, 0x7bfe, 0x7bff, 0xfbff, 0x7c00, 0xfc00,
        0x7c01, 0x7dff, 0xffff, 0x1234, 0x5678, 0x9abc};
    static const uint32_t wides[] = {
        0x00000000u, 0x80000000u, 0x00000001u, 0x007fffffu, 0x00800000u,
        0x3f7fffffu, 0x3f800001u, 0x3fbfffffu, 0x3fffffffu, 0xbfffffffu,
        0x7f7ffffeu, 0x7f7fffffu, 0xff7fffffu, 0x7f800000u, 0xff800000u,
        0x7f800001u, 0x7fbfffffu, 0xffffffffu, 0x12345678u, 0x56789abcu,
        0x9abcdef0u, 0x40490fdbu};
    static const int keep[2][4] = {{1, 8, 16, 22}, {1, 4, 7, 9}};
    enum { W = 64, H = 16, N = W * H, EDGE = 22 };
    static uint8_t src[N * 4], enc[N * 4], dst[N * 4];
    static uint8_t ws[1 << 22];
    int half, k, i, count = 0;
    fputs("/-- (HALF?, mantissa bits kept, sample, what C reads back). -/\n"
          "def quantiseVectors : List (Bool × Nat × Nat × Nat) :=\n  [",
          f);
    for (half = 0; half < 2; ++half)
        for (k = 0; k < 4; ++k) {
            const nanojpxl_exr_channel ch = {
                half ? NANOJPXL_EXR_HALF : NANOJPXL_EXR_FLOAT, 1, 1};
            const nanojpxl_exr_block b = {&ch, 1, 0, 0, W, H, keep[half][k]};
            const size_t step = half ? 2 : 4, n = N * step;
            size_t size = 0;
            for (i = 0; i < N; ++i) { /* mostly flat, so that it is coded */
                const uint32_t v = i < EDGE ? (half ? halves : wides)[i]
                                   : half  ? 0x3c00u
                                           : 0x3f800000u;
                memcpy(src + (size_t)i * step, &v, step);
            }
            if (nanojpxl_exr_compress(&b, src, n, enc, n, &size, ws,
                                      sizeof(ws)) != NANOJPXL_OK ||
                size >= n ||
                nanojpxl_exr_decompress(&b, enc, size, dst, n, ws,
                                        sizeof(ws)) != NANOJPXL_OK)
                return 1;
            for (i = 0; i < EDGE; ++i) {
                uint32_t in = 0, out = 0;
                memcpy(&in, src + (size_t)i * step, step);
                memcpy(&out, dst + (size_t)i * step, step);
                fprintf(f, "%s(%s, %d, %u, %u)", count++ ? ",\n   " : "",
                        half ? "true" : "false", keep[half][k], in, out);
            }
        }
    fputs("]\n\n", f);
    return 0;
}

int main(int argc, char **argv) {
    /* width, height, kind; effort 1 is left out, see sandbox/jxl/README.md */
    static const uint32_t cases[][3] = {
        {1, 1, 1},    {17, 5, 0},  {17, 5, 1},  {33, 17, 2},  {64, 48, 0},
        {64, 48, 3},  {48, 32, 4}, {1, 300, 0}, {300, 1, 1},  {300, 7, 3},
        {260, 9, 2},  {9, 270, 4}, {513, 5, 0}, {100, 60, 1}, {128, 64, 2},
        {257, 17, 4},
        /* palette: one group and several, both table size codes */
        {64, 64, 2},  {300, 40, 2}, {90, 80, 5},
        {33, 17, 6},  {40, 24, 7},  {24, 16, 8},
    };
    static const int efforts[] = {2, 3, 4, 7, 9};
    static uint8_t buf[1 << 20];
    static uint16_t px[1 << 16];
    FILE *f;
    size_t i, k, count;
    if (argc != 2 || !(f = fopen(argv[1], "w"))) return 2;
    fputs("/-\n  nanojpxl - test vectors, written by test/gen_vectors.c.\n\n"
          "  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors\n"
          "  SPDX-License-Identifier: BSD-3-Clause\n-/\n\n"
          "namespace NanoJpxl\n\n"
          "structure Vector where\n  name : String\n  width : Nat\n"
          "  height : Nat\n  kind : Nat := 0 -- 1: half, 2: float patterns\n"
          "  pixels : String\n  libjxl : List (Nat × String)\n"
          "  ours : String\n\n", f);
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const uint32_t w = cases[i][0], h = cases[i][1];
        const int kind = (int)cases[i][2];
        uint32_t x, y;
        size_t n = 0;
        for (y = 0; y < h; ++y)
            for (x = 0; x < w; ++x) px[y * w + x] = sample(kind, x, y);
        fprintf(f, "def vector%zu : Vector :=\n  { name := \"%ux%u kind %d\", "
                   "width := %u, height := %u,\n    pixels := ",
                i, w, h, kind, w, h);
        hex(f, (const uint8_t *)px, (size_t)w * h * 2);
        fputs(",\n    libjxl := [", f);
        for (k = 0; k < sizeof(efforts) / sizeof(efforts[0]); ++k) {
            n = libjxl_encode(px, w, h, efforts[k], buf, sizeof(buf));
            if (!n) return 1;
            fprintf(f, "%s(%d, ", k ? ",\n      " : "", efforts[k]);
            hex(f, buf, n);
            fputc(')', f);
        }
        fputs("],\n    ours := ", f);
        if (nanojpxl_encode_gray16(buf, sizeof(buf), &n, px, w, h, w) !=
            NANOJPXL_OK)
            return 1;
        hex(f, buf, n);
        fputs(" }\n\n", f);
    }
    {
        /* bits, kind, width, height */
        static const uint32_t floats[][4] = {
            {16, 0, 33, 17}, {16, 0, 300, 9},  {16, 1, 24, 16}, {16, 2, 64, 48},
            {32, 0, 33, 17}, {32, 0, 300, 9},  {32, 1, 24, 16}, {32, 2, 48, 32},
            {32, 2, 1, 1},   {32, 1, 270, 3},  {32, 3, 64, 64},
        };
        const size_t first = sizeof(cases) / sizeof(cases[0]);
        for (k = 0; k < sizeof(floats) / sizeof(floats[0]); ++k)
            if (float_vector(f, first + k, (int)floats[k][0], (int)floats[k][1],
                             floats[k][2], floats[k][3]))
                return 1;
        count = first + k;
    }
    if (quantise_vectors(f)) return 1;
    fputs("def vectors : List Vector :=\n  [", f);
    for (i = 0; i < count; ++i)
        fprintf(f, "%svector%zu", i ? ", " : "", i);
    fputs("]\n\nend NanoJpxl\n", f);
    return fclose(f) != 0;
}
