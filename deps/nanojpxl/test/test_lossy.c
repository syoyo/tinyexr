/*
 * nanojpxl - lossy (VarDCT) decoding against libjxl: the same files, decoded by
 * both to linear float, must agree to within a tolerance.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <jxl/decode.h>
#include <jxl/encode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nanojpxl.h"

static int g_fail, g_checks;

static float magnitude(float v) { return v < 0 ? -v : v; }

static size_t encode(const float *px, uint32_t w, uint32_t h, uint32_t nc,
                     float distance, int effort, int progressive, uint8_t *out,
                     size_t cap) {
    JxlEncoder *enc = JxlEncoderCreate(NULL);
    JxlEncoderFrameSettings *fs;
    JxlBasicInfo info;
    JxlColorEncoding colour;
    const JxlPixelFormat fmt = {nc, JXL_TYPE_FLOAT, JXL_NATIVE_ENDIAN, 0};
    uint8_t *next = out;
    size_t avail = cap;
    int ok;
    JxlEncoderInitBasicInfo(&info);
    info.xsize = w;
    info.ysize = h;
    info.bits_per_sample = 32;
    info.exponent_bits_per_sample = 8;
    info.num_color_channels = nc;
    info.uses_original_profile = JXL_FALSE;
    JxlColorEncodingSetToLinearSRGB(&colour, nc == 1);
    ok = JxlEncoderSetBasicInfo(enc, &info) == JXL_ENC_SUCCESS &&
         JxlEncoderSetColorEncoding(enc, &colour) == JXL_ENC_SUCCESS;
    fs = JxlEncoderFrameSettingsCreate(enc, NULL);
    ok = ok && JxlEncoderSetFrameDistance(fs, distance) == JXL_ENC_SUCCESS &&
         JxlEncoderFrameSettingsSetOption(
             fs, JXL_ENC_FRAME_SETTING_EFFORT, effort) == JXL_ENC_SUCCESS &&
         /* what the decoder leaves out */
         JxlEncoderFrameSettingsSetOption(
             fs, JXL_ENC_FRAME_SETTING_PATCHES, 0) == JXL_ENC_SUCCESS &&
         JxlEncoderFrameSettingsSetOption(
             fs, JXL_ENC_FRAME_SETTING_DOTS, 0) == JXL_ENC_SUCCESS;
    if (ok && progressive)
        ok = JxlEncoderFrameSettingsSetOption(
                 fs, JXL_ENC_FRAME_SETTING_PROGRESSIVE_AC, 1) ==
             JXL_ENC_SUCCESS;
    ok = ok && JxlEncoderAddImageFrame(fs, &fmt, px,
                                       (size_t)w * h * nc * 4) ==
                   JXL_ENC_SUCCESS;
    JxlEncoderCloseInput(enc);
    ok = ok && JxlEncoderProcessOutput(enc, &next, &avail) == JXL_ENC_SUCCESS;
    JxlEncoderDestroy(enc);
    return ok ? (size_t)(next - out) : 0;
}

static int reference(const uint8_t *data, size_t size, uint32_t nc, float *px,
                     size_t bytes) {
    JxlDecoder *dec = JxlDecoderCreate(NULL);
    const JxlPixelFormat fmt = {nc, JXL_TYPE_FLOAT, JXL_NATIVE_ENDIAN, 0};
    JxlColorEncoding colour;
    int ok = 0;
    JxlDecoderSubscribeEvents(dec, JXL_DEC_COLOR_ENCODING | JXL_DEC_FULL_IMAGE);
    JxlDecoderSetInput(dec, data, size);
    JxlDecoderCloseInput(dec);
    for (;;) {
        const JxlDecoderStatus s = JxlDecoderProcessInput(dec);
        if (s == JXL_DEC_COLOR_ENCODING) {
            JxlColorEncodingSetToLinearSRGB(&colour, nc == 1);
            JxlDecoderSetPreferredColorProfile(dec, &colour);
        } else if (s == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
            JxlDecoderSetImageOutBuffer(dec, &fmt, px, bytes);
        } else if (s == JXL_DEC_FULL_IMAGE) {
            ok = 1;
        } else {
            break;
        }
    }
    JxlDecoderDestroy(dec);
    return ok;
}

static uint32_t rng_state = 11;
static uint32_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

/* kind 0: smooth with noise, 1: edges, 2: flat, 3: HDR, 4: noise */
static void picture(float *px, uint32_t w, uint32_t h, uint32_t nc, int kind) {
    uint32_t x, y, c;
    for (y = 0; y < h; ++y)
        for (x = 0; x < w; ++x)
            for (c = 0; c < nc; ++c) {
                const float n = (float)(rng() % 1000) / 1000.0f;
                float v;
                switch (kind) {
                    case 0:
                        v = (float)((x * (c + 1) + y * 2) % 512) / 640.0f +
                            n * 0.03f;
                        break;
                    case 1:
                        v = ((x / 23 + y / 17 + c) & 1) ? 0.9f : 0.05f;
                        break;
                    case 2: v = 0.2f + 0.2f * (float)c; break;
                    case 3:
                        v = (x % 97 < 6 && y % 89 < 6)
                                ? 12.0f
                                : (float)((x + y) % 300) / 400.0f + n * 0.05f;
                        break;
                    default: v = n; break;
                }
                px[((size_t)y * w + x) * nc + c] = v;
            }
}

/* Differences are judged against the size of the values around them. */
static void compare(const char *what, const float *px, uint32_t w, uint32_t h,
                    uint32_t nc, float distance, int effort, int progressive) {
    static uint8_t data[1 << 24];
    const size_t n = (size_t)w * h * nc;
    const size_t size = encode(px, w, h, nc, distance, effort, progressive,
                               data, sizeof(data));
    float *ours = malloc(n * 4), *ref = malloc(n * 4);
    const size_t wsz = nanojpxl_decode_lossy_workspace_size(w, h);
    void *ws = malloc(wsz);
    uint32_t gw = 0, gh = 0, gc = 0;
    nanojpxl_result r;
    double sum = 0, worst = 0;
    size_t i;
    ++g_checks;
    if (!size || !reference(data, size, nc, ref, n * 4)) {
        printf("FAIL libjxl (%s %ux%u)\n", what, w, h);
        ++g_fail;
        goto done;
    }
    if (getenv("LOSSY_DUMP") && size < 65536) { /* fuzzer seeds */
        char path[4096];
        FILE *f;
        snprintf(path, sizeof(path), "%s/s%d", getenv("LOSSY_DUMP"), g_checks);
        f = fopen(path, "wb");
        if (f) {
            fwrite(data, 1, size, f);
            fclose(f);
        }
    }
    r = nanojpxl_info_lossy(data, size, &gw, &gh, &gc);
    if (r == NANOJPXL_OK && (gw != w || gh != h || gc != nc))
        r = NANOJPXL_ERROR_CORRUPT;
    if (r == NANOJPXL_OK)
        r = nanojpxl_decode_lossy(ours, w, h, nc, (size_t)w * nc, data, size,
                                  ws, wsz);
    if (r != NANOJPXL_OK) {
        printf("FAIL %s %ux%u nc %u d %g e %d%s: %s\n", what, w, h, nc,
               distance, effort, progressive ? " progressive" : "",
               nanojpxl_error_string(r));
        ++g_fail;
        goto done;
    }
    for (i = 0; i < n; ++i) {
        const double d = magnitude(ours[i] - ref[i]) /
                         (magnitude(ref[i]) + 1.0);
        sum += d;
        if (d > worst) worst = d;
    }
    if (getenv("LOSSY_VERBOSE") || !(sum / (double)n < 2e-3 && worst < 3e-2)) {
        const int bad = !(sum / (double)n < 2e-3 && worst < 3e-2);
        printf("%s %s %ux%u nc %u d %g e %d%s: mean %.2e max %.2e\n",
               bad ? "FAIL" : "ok", what, w, h, nc, distance, effort,
               progressive ? " progressive" : "", sum / (double)n, worst);
        g_fail += bad;
    }
done:
    free(ours);
    free(ref);
    free(ws);
}

/* "name_WxH.raw": 16-bit planes, used as linear values in [0, 1]. */
static void compare_file(const char *path) {
    const char *u = strrchr(path, '_');
    uint32_t w, h, nc;
    FILE *f = fopen(path, "rb");
    uint16_t *raw;
    float *px;
    size_t i, n, c;
    if (!f || !u || sscanf(u + 1, "%ux%u", &w, &h) != 2) return;
    n = (size_t)w * h;
    raw = malloc(n * 2);
    px = malloc(n * 3 * 4);
    if (fread(raw, 2, n, f) == n) {
        static const float distances[] = {0.3f, 1.0f, 4.0f};
        const char *name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
        int d, effort;
        for (nc = 1; nc <= 3; nc += 2) {
            for (i = 0; i < n; ++i)
                for (c = 0; c < nc; ++c)
                    px[i * nc + c] = (float)raw[(i + c * 3) % n] / 65535.0f;
            for (d = 0; d < 3; ++d)
                for (effort = 3; effort <= 7; effort += 4)
                    compare(name, px, w, h, nc, distances[d], effort, 0);
        }
    }
    fclose(f);
    free(raw);
    free(px);
}

int main(int argc, char **argv) {
    static const uint32_t sizes[][2] = {{1, 1},     {8, 8},    {13, 7},
                                        {64, 48},   {256, 256}, {257, 9},
                                        {9, 300},   {300, 270}, {600, 520},
                                        {2100, 40}};
    static const float distances[] = {0.1f, 1.0f, 3.0f, 15.0f};
    static const int efforts[] = {3, 5, 7, 8};
    size_t i;
    uint32_t nc;
    int k, d, e, a;
    for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        const uint32_t w = sizes[i][0], h = sizes[i][1];
        float *px = malloc((size_t)w * h * 3 * 4);
        for (nc = 1; nc <= 3; nc += 2)
            for (k = 0; k < 5; ++k) {
                picture(px, w, h, nc, k);
                d = (int)((i + k) % 4);
                e = (int)((i + k + nc) % 4);
                compare("synthetic", px, w, h, nc, distances[d], efforts[e], 0);
                compare("synthetic", px, w, h, nc, distances[(d + 2) % 4],
                        efforts[(e + 1) % 4], k == 0);
            }
        free(px);
    }
    for (a = 1; a < argc; ++a) compare_file(argv[a]);
    printf("%d files, %d failures\n", g_checks, g_fail);
    return g_fail != 0;
}
