/*
 * nanojpxl - benchmark against libjxl and, when built with -DBENCH_JXLDEC,
 * jxldec. Everything is single threaded.
 *
 *   bench [-r reps] [-s nano,3,4,7] [-d|-e] name_WxH.raw ...
 *
 * -s picks the writers of the streams that are decoded (nano or a libjxl
 * effort), -d and -e run only decoding or encoding.
 *
 * Each case runs `reps` times, decoders interleaved, and the fastest run
 * counts. MB/s is thread CPU time. On a loaded machine that still moves (cache
 * and SMT sharing), so where Linux allows perf_event_open the user-space
 * instructions and cycles per pixel are shown too: instructions barely depend
 * on the load and are the number to compare builds with.
 *
 * libjxl effort 1 is never used to encode: 0.11.1 writes out of bounds there.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#define _GNU_SOURCE
#include <jxl/decode.h>
#include <jxl/encode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __linux__
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "nanojpxl.h"
#ifdef BENCH_JXLDEC
#include "jxl.h"
#endif

typedef struct {
    double sec, ins, cyc;
} cost;

static int fd_ins = -1, fd_cyc = -1;

static void counters_open(void) {
#ifdef __linux__
    struct perf_event_attr a;
    memset(&a, 0, sizeof(a));
    a.type = PERF_TYPE_HARDWARE;
    a.size = sizeof(a);
    a.exclude_kernel = 1;
    a.exclude_hv = 1;
    a.config = PERF_COUNT_HW_INSTRUCTIONS;
    fd_ins = (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
    a.config = PERF_COUNT_HW_CPU_CYCLES;
    fd_cyc = (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
#endif
}

static double counter(int fd) {
#ifdef __linux__
    long long v = 0;
    if (fd >= 0 && read(fd, &v, sizeof(v)) == sizeof(v)) return (double)v;
#else
    (void)fd;
#endif
    return 0;
}

static cost now(void) {
    struct timespec t;
    cost c;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    c.sec = (double)t.tv_sec + 1e-9 * (double)t.tv_nsec;
    c.ins = counter(fd_ins);
    c.cyc = counter(fd_cyc);
    return c;
}

/* Keep the fastest run of one case. */
static void best_of(cost *best, cost from) {
    const cost to = now();
    const double sec = to.sec - from.sec;
    if (best->sec == 0 || sec < best->sec) best->sec = sec;
    if (best->ins == 0 || to.ins - from.ins < best->ins)
        best->ins = to.ins - from.ins;
    if (best->cyc == 0 || to.cyc - from.cyc < best->cyc)
        best->cyc = to.cyc - from.cyc;
}

static void add(cost *sum, cost c) {
    sum->sec += c.sec;
    sum->ins += c.ins;
    sum->cyc += c.cyc;
}

/* ---- codecs ---- */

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

#ifdef BENCH_JXLDEC
static int jxldec_decode(const uint8_t *data, size_t size, uint16_t *out,
                         uint32_t w) {
    jxl_ctx *ctx = jxl_ctx_new(NULL, NULL, NULL, NULL);
    jxl_doc *doc = ctx ? jxl_doc_open(ctx, data, size) : NULL;
    const int ok = doc && jxl_frame_render_into(doc, 0, JXLDEC_FORMAT_GRAY16,
                                                (uint8_t *)out,
                                                (int)(w * 2u)) == 0;
    if (doc) jxl_doc_close(doc);
    if (ctx) jxl_ctx_free(ctx);
    return ok;
}
#define DECODERS 3
#else
#define DECODERS 2
#endif

static const char *const decoder_name[3] = {"nanojpxl", "libjxl", "jxldec"};

/* ---- corpus ---- */

typedef struct {
    uint16_t *px;
    uint32_t w, h;
} image;

static int load(const char *path, image *im) {
    const char *u = strrchr(path, '_');
    FILE *f;
    size_t n;
    if (!u || sscanf(u + 1, "%ux%u", &im->w, &im->h) != 2) return 0;
    n = (size_t)im->w * im->h;
    im->px = (uint16_t *)malloc(n * 2);
    f = fopen(path, "rb");
    if (!f || !im->px || fread(im->px, 2, n, f) != n) return 0;
    fclose(f);
    return 1;
}

/* writer 0: nanojpxl, otherwise a libjxl effort */
static size_t encode(int writer, const image *im, uint8_t *out, size_t cap) {
    size_t n = 0;
    if (writer) return libjxl_encode(im->px, im->w, im->h, writer, out, cap);
    if (nanojpxl_encode_gray16(out, cap, &n, im->px, im->w, im->h, im->w))
        return 0;
    return n;
}

static void row(const char *what, const char *who, double pixels, cost c) {
    printf("  %-12s %-9s %8.1f MB/s", what, who, pixels * 2e-6 / c.sec);
    if (c.ins > 0)
        printf("  %8.1f ins/px  %7.1f cyc/px", c.ins / pixels, c.cyc / pixels);
}

int main(int argc, char **argv) {
    int writers[8] = {0, 3, 4, 7}, nwriters = 4, reps = 5;
    int do_dec = 1, do_enc = 1, i, k, r, a, first, count;
    image *ims;
    double pixels = 0;
    for (first = 1; first < argc && argv[first][0] == '-'; ++first) {
        if (!strcmp(argv[first], "-d")) do_enc = 0;
        else if (!strcmp(argv[first], "-e")) do_dec = 0;
        else if (!strcmp(argv[first], "-r") && first + 1 < argc)
            reps = atoi(argv[++first]);
        else if (!strcmp(argv[first], "-s") && first + 1 < argc) {
            char *s = argv[++first];
            for (nwriters = 0; nwriters < 8 && *s; ++nwriters) {
                writers[nwriters] = !strncmp(s, "nano", 4) ? 0 : atoi(s);
                if (writers[nwriters] == 1) return 2;
                s += strcspn(s, ",");
                if (*s) ++s;
            }
        } else
            return 2;
    }
    count = argc - first;
    if (count <= 0 || reps <= 0) {
        fprintf(stderr, "usage: bench [-r reps] [-s nano,3,4,7] [-d|-e] "
                        "name_WxH.raw ...\n");
        return 2;
    }
    ims = (image *)calloc((size_t)count, sizeof(*ims));
    for (i = 0; i < count; ++i) {
        if (!load(argv[first + i], &ims[i])) {
            fprintf(stderr, "cannot read %s\n", argv[first + i]);
            return 1;
        }
        pixels += (double)ims[i].w * ims[i].h;
    }
    counters_open();
    printf("%d images, %.1f MB, best of %d\n", count, pixels * 2e-6, reps);

    for (a = 0; a < nwriters; ++a) {
        const int writer = writers[a];
        cost enc = {0, 0, 0}, dec[DECODERS] = {{0, 0, 0}};
        size_t bytes = 0;
        char what[32];
        if (writer) snprintf(what, sizeof(what), "libjxl e%d", writer);
        else snprintf(what, sizeof(what), "nanojpxl");
        for (i = 0; i < count; ++i) {
            const image *im = &ims[i];
            const size_t raw = (size_t)im->w * im->h * 2;
            const size_t cap = nanojpxl_encode_bound(im->w, im->h);
            const size_t wsz = nanojpxl_decode_workspace_size(im->w, im->h);
            uint8_t *file = (uint8_t *)malloc(cap);
            uint16_t *out = (uint16_t *)malloc(raw);
            void *ws = malloc(wsz);
            cost e = {0, 0, 0}, d[DECODERS] = {{0, 0, 0}};
            size_t n = 0;
            if (!file || !out || !ws) return 1;
            memset(ws, 0, wsz); /* fault the pages in once */
            for (r = 0; r < (do_enc ? reps : 1); ++r) {
                const cost t = now();
                n = encode(writer, im, file, cap);
                best_of(&e, t);
                if (!n) return 1;
            }
            for (r = 0; do_dec && r < reps; ++r) {
                for (k = 0; k < DECODERS; ++k) {
                    const cost t = now();
                    int ok = 0;
                    if (k == 0)
                        ok = nanojpxl_decode_gray16(out, im->w, im->h, im->w,
                                                    file, n, ws, wsz) ==
                             NANOJPXL_OK;
                    else if (k == 1)
                        ok = libjxl_decode(file, n, out, raw);
#ifdef BENCH_JXLDEC
                    else
                        ok = jxldec_decode(file, n, out, im->w);
#endif
                    best_of(&d[k], t);
                    if (!ok || memcmp(out, im->px, raw)) {
                        fprintf(stderr, "%s: %s failed on %s\n", what,
                                decoder_name[k], argv[first + i]);
                        return 1;
                    }
                }
            }
            add(&enc, e);
            for (k = 0; k < DECODERS; ++k) add(&dec[k], d[k]);
            bytes += n;
            free(file);
            free(out);
            free(ws);
        }
        if (do_enc) {
            row("encode", what, pixels, enc);
            printf("  %10zu bytes (%.2fx)\n", bytes, pixels * 2 / (double)bytes);
        }
        for (k = 0; do_dec && k < DECODERS; ++k) {
            char from[48];
            snprintf(from, sizeof(from), "dec %s", writer ? what + 7 : "own");
            row(from, decoder_name[k], pixels, dec[k]);
            printf("\n");
        }
    }
    return 0;
}
