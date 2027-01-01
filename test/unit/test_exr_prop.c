/*
 * TinyEXR v3 (pure C11) randomized round-trip property test.
 *
 * Run from the repository root:
 *     make test-prop
 *
 * Builds synthetic images with random (small, odd) dimensions, 1-4 channels
 * and mixed HALF/FLOAT/UINT pixel types, then round-trips each through every
 * lossless codec. Decoded pixels must be bit-identical to the source.
 * The RNG is deterministic so failures are reproducible.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        if (cond) {                                                            \
            g_pass++;                                                          \
        } else {                                                               \
            g_fail++;                                                          \
            printf("  FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);           \
        }                                                                      \
    } while (0)

static uint32_t g_rng = 0x1234ABCDu;
static uint32_t rnd(void) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return g_rng;
}

static size_t elem_size(exr_pixel_type t) {
    return t == EXR_PIXEL_HALF ? 2u : 4u;
}

static void prop_free(void *user, void *p) {
    (void)user;
    free(p);
}

static exr_image make_image(int w, int h, int nch, exr_compression comp) {
    exr_image img;
    exr_part *p;
    int c;
    static const char *names4[] = {"A", "B", "G", "R"};
    static const exr_pixel_type types[] = {EXR_PIXEL_HALF, EXR_PIXEL_FLOAT,
                                           EXR_PIXEL_UINT};

    memset(&img, 0, sizeof(img));
    img.alloc.free = prop_free;
    img.num_parts = 1;
    img.parts = (exr_part *)calloc(1, sizeof(exr_part));
    p = &img.parts[0];
    p->width = w;
    p->height = h;
    p->header.part_type = EXR_PART_SCANLINE;
    p->header.compression = comp;
    p->header.line_order = EXR_LINEORDER_INCREASING_Y;
    p->header.data_window.min_x = 0;
    p->header.data_window.min_y = 0;
    p->header.data_window.max_x = w - 1;
    p->header.data_window.max_y = h - 1;
    p->header.display_window = p->header.data_window;
    p->header.pixel_aspect_ratio = 1.0f;
    p->header.screen_window_width = 1.0f;
    p->header.num_channels = nch;
    p->header.channels = (exr_channel *)calloc((size_t)nch, sizeof(exr_channel));
    p->images = (void **)calloc((size_t)nch, sizeof(void *));
    for (c = 0; c < nch; ++c) {
        size_t nbytes = (size_t)w * (size_t)h * elem_size(types[c % 3]);
        unsigned char *px = (unsigned char *)malloc(nbytes ? nbytes : 1);
        size_t i;
        for (i = 0; i < nbytes; ++i) px[i] = (unsigned char)(rnd() >> 13);
        /* Keep HALF non-NaN-ish occasionally? No: all bit patterns must
         * round-trip bit-exactly through the lossless codecs. */
        memcpy(p->header.channels[c].name, names4[4 - nch + c],
               strlen(names4[4 - nch + c]) + 1);
        p->header.channels[c].pixel_type = types[c % 3];
        p->header.channels[c].x_sampling = 1;
        p->header.channels[c].y_sampling = 1;
        p->header.channels[c].p_linear = 0;
        p->images[c] = px;
    }
    return img;
}

static int images_identical(const exr_image *a, const exr_image *b) {
    int c;
    if (a->num_parts != b->num_parts) return 0;
    if (a->parts[0].width != b->parts[0].width ||
        a->parts[0].height != b->parts[0].height ||
        a->parts[0].header.num_channels != b->parts[0].header.num_channels)
        return 0;
    for (c = 0; c < a->parts[0].header.num_channels; ++c) {
        exr_channel *ca = &a->parts[0].header.channels[c];
        exr_channel *cb = &b->parts[0].header.channels[c];
        size_t n;
        if (ca->pixel_type != cb->pixel_type) return 0;
        n = (size_t)a->parts[0].width * (size_t)a->parts[0].height *
            elem_size(ca->pixel_type);
        if (memcmp(a->parts[0].images[c], b->parts[0].images[c], n) != 0)
            return 0;
    }
    return 1;
}

int main(void) {
    static const exr_compression codecs[] = {
        EXR_COMPRESSION_NONE,  EXR_COMPRESSION_RLE,  EXR_COMPRESSION_ZIP,
        EXR_COMPRESSION_ZIPS,  EXR_COMPRESSION_PIZ,  EXR_COMPRESSION_ZSTD,
        EXR_COMPRESSION_HTJ2K256, EXR_COMPRESSION_HTJ2K32,
    };
    static const char *cnames[] = {"NONE", "RLE", "ZIP",  "ZIPS",
                                   "PIZ",  "ZSTD", "HTJ2K256", "HTJ2K32"};
    int case_i;
    size_t ci;

    for (case_i = 0; case_i < 24; ++case_i) {
        int w = 1 + (int)(rnd() % 45);
        int h = 1 + (int)(rnd() % 29);
        int nch = 1 + (int)(rnd() % 4);
        for (ci = 0; ci < sizeof(codecs) / sizeof(codecs[0]); ++ci) {
            exr_image src = make_image(w, h, nch, codecs[ci]);
            exr_image back;
            void *buf = NULL;
            size_t sz = 0;
            exr_result rc;
            char msg[128];

            memset(&back, 0, sizeof(back));
            snprintf(msg, sizeof(msg), "%s %dx%d %dch", cnames[ci], w, h, nch);
            rc = exr_save_to_memory(&buf, &sz, NULL, &src, codecs[ci]);
            if (!EXR_OK(rc)) {
                /* A codec may legitimately refuse a pixel type it does not
                 * support (e.g. HTJ2K with UINT); an unsupported combination
                 * is not a failure, but other errors are. */
                CHECK(rc == EXR_ERROR_UNSUPPORTED, msg);
            } else {
                rc = exr_load_from_memory(buf, sz, NULL, &back);
                CHECK(EXR_OK(rc), msg);
                if (EXR_OK(rc)) {
                    CHECK(back.parts[0].header.compression == codecs[ci], msg);
                    CHECK(images_identical(&src, &back), msg);
                }
                free(buf);
            }
            exr_image_free(&src);
            exr_image_free(&back);
        }
    }

    printf("property tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
