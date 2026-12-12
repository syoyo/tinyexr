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

#include "nanojpxl.h"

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
        case 5: /* 700 values far apart */
            return (uint16_t)((rng() % 700) * 93);
        default:
            return (uint16_t)((x / 16 + y / 8) % 2 ? 65535 : rng() % 16);
    }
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
    };
    static const int efforts[] = {2, 3, 4, 7, 9};
    static uint8_t buf[1 << 20];
    static uint16_t px[1 << 16];
    FILE *f;
    size_t i, k;
    if (argc != 2 || !(f = fopen(argv[1], "w"))) return 2;
    fputs("/-\n  nanojpxl - test vectors, written by test/gen_vectors.c.\n\n"
          "  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors\n"
          "  SPDX-License-Identifier: BSD-3-Clause\n-/\n\n"
          "namespace NanoJpxl\n\n"
          "structure Vector where\n  name : String\n  width : Nat\n"
          "  height : Nat\n  pixels : String\n  libjxl : List (Nat × String)\n"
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
    fputs("def vectors : List Vector :=\n  [", f);
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
        fprintf(f, "%svector%zu", i ? ", " : "", i);
    fputs("]\n\nend NanoJpxl\n", f);
    return fclose(f) != 0;
}
