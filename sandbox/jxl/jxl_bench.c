/*
 * JPEG XL (lossless) versus the EXR codecs, on 256-line blocks.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Usage: jxl_bench [-e effort,...] in.exr ...
 *
 * Samples are coded as 16-bit integer bit patterns: HALF as is, FLOAT/UINT
 * split into high and low halves. "gray" stacks every channel plane of a block
 * into one single-channel image; "color" (3 or 4 half channels) codes them as
 * RGB(A), which lets the encoder apply a colour transform. All timings are
 * single-threaded. Level-0, single-part, unsubsampled images only.
 * Build with JXLDEC_DIR=<jxldec/dist> to decode every stream with jxldec too.
 */
#define _POSIX_C_SOURCE 200809L
#include <jxl/decode.h>
#include <jxl/encode.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "exr.h"
#ifdef BENCH_JXLDEC
#include "jxl.h" /* kjk/jxldec: plain-C decoder, cross-checked and timed */
#endif

#define BLOCK_LINES 256
#define MAX_STREAM_PIXELS (1u << 22)

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec;
}

static void die(const char *what) {
    fprintf(stderr, "jxl_bench: %s failed\n", what);
    exit(1);
}

typedef struct {
    size_t bytes;
    double enc, dec, dec_c; /* dec_c: jxldec */
} result;

/* Encode one w x h image of `nc` interleaved 16-bit channels (1, 3 or 4). */
static size_t jxl_encode(const uint16_t *px, uint32_t w, uint32_t h, uint32_t nc,
                         int effort, uint8_t **out) {
    JxlEncoder *enc = JxlEncoderCreate(NULL);
    JxlBasicInfo info;
    JxlColorEncoding color;
    JxlEncoderFrameSettings *fs;
    JxlPixelFormat fmt = {0, JXL_TYPE_UINT16, JXL_NATIVE_ENDIAN, 0};
    size_t cap = 1u << 16, len;
    uint8_t *buf = malloc(cap), *next;
    size_t avail;
    JxlEncoderStatus st;
    if (!enc || !buf) die("encoder setup");
    fmt.num_channels = nc;
    JxlEncoderInitBasicInfo(&info);
    info.xsize = w;
    info.ysize = h;
    info.bits_per_sample = 16;
    info.uses_original_profile = JXL_TRUE;
    info.num_color_channels = nc == 1 ? 1 : 3;
    if (nc == 4) {
        info.num_extra_channels = 1;
        info.alpha_bits = 16;
    }
    if (JxlEncoderSetCodestreamLevel(enc, 10) != JXL_ENC_SUCCESS ||
        JxlEncoderSetBasicInfo(enc, &info) != JXL_ENC_SUCCESS)
        die("basic info");
    JxlColorEncodingSetToLinearSRGB(&color, nc == 1);
    if (JxlEncoderSetColorEncoding(enc, &color) != JXL_ENC_SUCCESS)
        die("color encoding");
    fs = JxlEncoderFrameSettingsCreate(enc, NULL);
    if (JxlEncoderSetFrameLossless(fs, JXL_TRUE) != JXL_ENC_SUCCESS ||
        JxlEncoderFrameSettingsSetOption(fs, JXL_ENC_FRAME_SETTING_EFFORT,
                                         effort) != JXL_ENC_SUCCESS)
        die("frame settings");
    if (nc == 4 && /* keep colour of fully transparent pixels */
        JxlEncoderFrameSettingsSetOption(
            fs, JXL_ENC_FRAME_SETTING_KEEP_INVISIBLE, 1) != JXL_ENC_SUCCESS)
        die("keep invisible");
    if (JxlEncoderAddImageFrame(fs, &fmt, px,
                                (size_t)w * h * nc * 2) != JXL_ENC_SUCCESS)
        die("add frame");
    JxlEncoderCloseInput(enc);
    next = buf;
    avail = cap;
    while ((st = JxlEncoderProcessOutput(enc, &next, &avail)) ==
           JXL_ENC_NEED_MORE_OUTPUT) {
        len = (size_t)(next - buf);
        cap *= 2;
        buf = realloc(buf, cap);
        if (!buf) die("realloc");
        next = buf + len;
        avail = cap - len;
    }
    if (st != JXL_ENC_SUCCESS) die("encode");
    len = (size_t)(next - buf);
    JxlEncoderDestroy(enc);
    *out = buf;
    return len;
}

static void jxl_decode_libjxl(const uint8_t *data, size_t size, uint16_t *px,
                              size_t bytes, uint32_t nc) {
    JxlDecoder *dec = JxlDecoderCreate(NULL);
    JxlPixelFormat fmt = {0, JXL_TYPE_UINT16, JXL_NATIVE_ENDIAN, 0};
    fmt.num_channels = nc;
    if (!dec ||
        JxlDecoderSubscribeEvents(dec, JXL_DEC_FULL_IMAGE) != JXL_DEC_SUCCESS ||
        JxlDecoderSetInput(dec, data, size) != JXL_DEC_SUCCESS)
        die("decoder setup");
    JxlDecoderCloseInput(dec);
    for (;;) {
        JxlDecoderStatus st = JxlDecoderProcessInput(dec);
        if (st == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
            if (JxlDecoderSetImageOutBuffer(dec, &fmt, px, bytes) !=
                JXL_DEC_SUCCESS)
                die("output buffer");
        } else if (st == JXL_DEC_FULL_IMAGE) {
            continue;
        } else if (st == JXL_DEC_SUCCESS) {
            break;
        } else {
            die("decode");
        }
    }
    JxlDecoderDestroy(dec);
}

#ifdef BENCH_JXLDEC
static void jxl_decode_c(const uint8_t *data, size_t size, uint16_t *px,
                         uint32_t w, uint32_t h, uint32_t nc) {
    jxl_format fmt = nc == 1   ? JXLDEC_FORMAT_GRAY16
                     : nc == 3 ? JXLDEC_FORMAT_RGB48
                               : JXLDEC_FORMAT_RGBA64;
    jxl_ctx *ctx = jxl_ctx_new(NULL, NULL, NULL, NULL);
    jxl_doc *doc = ctx ? jxl_doc_open(ctx, data, size) : NULL;
    jxl_render_info info;
    if (!doc || jxl_frame_render_info(doc, 0, fmt, &info) != 0 ||
        info.width != (int)w || info.height != (int)h)
        die("jxldec open");
    if (jxl_frame_render_into(doc, 0, fmt, (uint8_t *)px,
                              (int)(w * nc * 2)) != 0)
        die("jxldec decode");
    jxl_doc_close(doc);
    jxl_ctx_free(ctx);
}
#endif

/* Encode, decode and verify one image; accumulate into `r`. */
static void code(const uint16_t *px, uint32_t w, uint32_t h, uint32_t nc,
                 int effort, result *r) {
    size_t bytes = (size_t)w * h * nc * 2, len;
    uint16_t *back = malloc(bytes);
    uint8_t *stream = NULL;
    double t0 = now(), t1, t2;
    if (!back) die("malloc");
    len = jxl_encode(px, w, h, nc, effort, &stream);
    t1 = now();
    jxl_decode_libjxl(stream, len, back, bytes, nc);
    t2 = now();
    if (memcmp(px, back, bytes) != 0) die("libjxl round trip");
    r->bytes += len;
    r->enc += t1 - t0;
    r->dec += t2 - t1;
#ifdef BENCH_JXLDEC
    memset(back, 0, bytes);
    t1 = now();
    jxl_decode_c(stream, len, back, w, h, nc);
    r->dec_c += now() - t1;
    if (memcmp(px, back, bytes) != 0) die("jxldec is not bit-exact");
#endif
    free(stream);
    free(back);
}

/* Sample (x, y) of channel c as its 32-bit pattern. */
static uint32_t sample(const exr_part *p, int c, size_t i) {
    if (p->header.channels[c].pixel_type == EXR_PIXEL_HALF)
        return ((const uint16_t *)p->images[c])[i];
    return ((const uint32_t *)p->images[c])[i];
}

static void run_gray(const exr_part *p, int effort, result *r) {
    uint32_t w = (uint32_t)p->width, h = (uint32_t)p->height, y0;
    size_t planes = 0, k;
    int c;
    for (c = 0; c < p->header.num_channels; ++c)
        planes += p->header.channels[c].pixel_type == EXR_PIXEL_HALF ? 1 : 2;
    for (y0 = 0; y0 < h; y0 += BLOCK_LINES) {
        uint32_t nl = h - y0 < BLOCK_LINES ? h - y0 : BLOCK_LINES;
        size_t rows = planes * nl, row = 0;
        size_t per = MAX_STREAM_PIXELS / w;
        uint16_t *img = malloc(rows * w * 2);
        if (!img) die("malloc");
        if (per < 1) per = 1;
        for (c = 0; c < p->header.num_channels; ++c) {
            int halves =
                p->header.channels[c].pixel_type == EXR_PIXEL_HALF ? 1 : 2;
            int part;
            for (part = halves - 1; part >= 0; --part) { /* high half first */
                uint32_t y;
                for (y = 0; y < nl; ++y, ++row) {
                    size_t x;
                    for (x = 0; x < w; ++x)
                        img[row * w + x] = (uint16_t)(
                            sample(p, c, (size_t)(y0 + y) * w + x) >> (16 * part));
                }
            }
        }
        for (k = 0; k < rows; k += per)
            code(img + k * w, w, (uint32_t)(rows - k < per ? rows - k : per), 1,
                 effort, r);
        free(img);
    }
}

/* 3 or 4 half channels as RGB(A); channel list order is A,B,G,R. */
static int run_color(const exr_part *p, int effort, result *r) {
    uint32_t w = (uint32_t)p->width, h = (uint32_t)p->height, y0;
    int nc = p->header.num_channels, c;
    if (nc != 3 && nc != 4) return 0;
    for (c = 0; c < nc; ++c)
        if (p->header.channels[c].pixel_type != EXR_PIXEL_HALF) return 0;
    for (y0 = 0; y0 < h; y0 += BLOCK_LINES) {
        uint32_t nl = h - y0 < BLOCK_LINES ? h - y0 : BLOCK_LINES;
        uint16_t *img = malloc((size_t)w * nl * (size_t)nc * 2);
        size_t i;
        if (!img) die("malloc");
        for (i = 0; i < (size_t)w * nl; ++i)
            for (c = 0; c < nc; ++c) { /* reverse: R,G,B[,A] */
                int src = nc - 1 - c;
                img[i * (size_t)nc + (size_t)c] =
                    (uint16_t)sample(p, src, (size_t)y0 * w + i);
            }
        code(img, w, nl, (uint32_t)nc, effort, r);
        free(img);
    }
    return 1;
}

static void report(const char *name, size_t raw, const result *r) {
    printf("  %-16s %10zu  %5.2fx  enc %7.1f MB/s  dec %7.1f MB/s", name,
           r->bytes, (double)raw / (double)r->bytes, 1e-6 * (double)raw / r->enc,
           1e-6 * (double)raw / r->dec);
    if (r->dec_c > 0) printf("  jxldec %7.1f MB/s", 1e-6 * (double)raw / r->dec_c);
    printf("\n");
}

static void run_exr(const exr_image *img, size_t raw, const char *name,
                    exr_compression comp) {
    result r = {0, 0, 0, 0};
    void *buf = NULL;
    size_t size = 0;
    exr_image back;
    double t0 = now(), t1, t2;
    if (!EXR_OK(exr_save_to_memory(&buf, &size, NULL, img, comp))) die("save");
    t1 = now();
    if (!EXR_OK(exr_load_from_memory(buf, size, NULL, &back))) die("load");
    t2 = now();
    r.bytes = size;
    r.enc = t1 - t0;
    r.dec = t2 - t1;
    report(name, raw, &r);
    exr_image_free(&back);
    free(buf);
}

int main(int argc, char **argv) {
    int efforts[4] = {1, 3, 7, 0}, ne = 3, a = 1;
    if (argc > 2 && !strcmp(argv[1], "-e")) {
        char *s = argv[2];
        for (ne = 0; ne < 4 && *s; ++ne) {
            efforts[ne] = (int)strtol(s, &s, 10);
            if (*s == ',') ++s;
        }
        a = 3;
    }
    exr_set_num_threads(1);
    for (; a < argc; ++a) {
        exr_image img;
        const exr_part *p;
        size_t raw = 0;
        int c, e;
        if (!EXR_OK(exr_load_from_file(argv[a], NULL, &img))) {
            printf("%s: cannot load, skipped\n", argv[a]);
            continue;
        }
        p = &img.parts[0];
        for (c = 0; c < p->header.num_channels; ++c) {
            if (p->header.channels[c].x_sampling != 1 ||
                p->header.channels[c].y_sampling != 1)
                break;
            raw += (size_t)p->width * (size_t)p->height *
                   (p->header.channels[c].pixel_type == EXR_PIXEL_HALF ? 2 : 4);
        }
        if (img.num_parts != 1 || p->is_deep || c < p->header.num_channels) {
            printf("%s: unsupported layout, skipped\n", argv[a]);
            exr_image_free(&img);
            continue;
        }
        printf("%s  %dx%d, %d channels, %zu bytes raw\n", argv[a], p->width,
               p->height, p->header.num_channels, raw);
        run_exr(&img, raw, "ZIP", EXR_COMPRESSION_ZIP);
        run_exr(&img, raw, "ZSTD", EXR_COMPRESSION_ZSTD);
        run_exr(&img, raw, "PIZ", EXR_COMPRESSION_PIZ);
        run_exr(&img, raw, "HTJ2K256", EXR_COMPRESSION_HTJ2K256);
        for (e = 0; e < ne; ++e) {
            result g = {0, 0, 0, 0}, col = {0, 0, 0, 0};
            char name[32];
            run_gray(p, efforts[e], &g);
            snprintf(name, sizeof(name), "JXL gray e%d", efforts[e]);
            report(name, raw, &g);
            if (run_color(p, efforts[e], &col)) {
                snprintf(name, sizeof(name), "JXL color e%d", efforts[e]);
                report(name, raw, &col);
            }
        }
        exr_image_free(&img);
        fflush(stdout);
    }
    return 0;
}
