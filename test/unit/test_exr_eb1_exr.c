/*
 * End-to-end test: EXR_COMPRESSION_EB1 through exr_writer + exr_reader.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "exr.h"
#include "exr_internal.h"
#include "exr_eb1.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); g_fail = 1; } } while (0)


static int test_stream_info(void) {
    exr_channel ch; exr_codec_ctx cx; uint8_t *out = NULL; size_t olen = 0, i;
    size_t gx = 0, gy = 0; int gm = -1; float ge = -1.0f, me = -1.0f;
    float *plane = (float *)malloc(64u * 4u * sizeof(float));
    exr_eb1_result er;
    if (!plane) return 1;
    for (i = 0; i < 64u * 4u; ++i) plane[i] = 1.0f + (float)(i % 8) * 0.001f;
    memset(&ch, 0, sizeof(ch)); strcpy(ch.name, "R");
    ch.pixel_type = EXR_PIXEL_FLOAT; ch.x_sampling = ch.y_sampling = 1;
    memset(&cx, 0, sizeof(cx));
    cx.alloc = exr_default_allocator(); cx.channels = &ch; cx.num_channels = 1;
    cx.width = 64; cx.num_lines = 4; cx.compression = EXR_COMPRESSION_EB1;
    cx.eb1_epsilon = 0.05f; cx.eb1_mode = EXR_EB1_ABS;
    {
        exr_out_buf ob = {0};
        if (exr_eb1_compress(&cx, (const uint8_t *)plane, 64u * 4u * 4u,
                             &ob) != EXR_SUCCESS || !ob.data) { free(plane); return 1; }
        out = ob.data;
        olen = ob.size;
    }
    er = exr_eb1_stream_info(out, olen, &gx, &gy, &gm, &ge, &me);
    CHECK(er == EXR_EB1_OK, "stream_info OK");
    CHECK(gx == 64u && gy == 4u, "stream_info dims");
    CHECK(gm == EXR_EB1_ABS, "stream_info mode");
    CHECK(me >= 0.0f && me <= 0.05f, "stream_info maxerr <= eps");
    exr_free(cx.alloc, out); free(plane);
    return 0;
}

int main(void) {
    const int32_t W = 17, H = 13;
    size_t n = (size_t)W * (size_t)H, i;
    float *src = (float *)malloc(n * sizeof(float));
    exr_header h; exr_channel ch; exr_writer *w = NULL;
    void *enc = NULL; size_t enc_size = 0;
    exr_reader *r = NULL; exr_part part;
    float eps = 0.01f;

    CHECK(src != NULL, "alloc");
    if (!src) return 1;
    for (i = 0; i < n; ++i) {
        float x = (float)(i % W) / W, y = (float)(i / W) / H;
        src[i] = 5.0f + 100.0f * x * x + 3.0f * y;
    }
    src[0] = 0.0f; src[1] = -0.0f; src[2] = INFINITY; src[3] = -INFINITY; src[4] = NAN; src[5] = 1e-42f;

    memset(&h, 0, sizeof(h)); memset(&ch, 0, sizeof(ch)); memset(&part, 0, sizeof(part));
    strcpy(ch.name, "R"); ch.pixel_type = EXR_PIXEL_FLOAT; ch.x_sampling = ch.y_sampling = 1;
    h.part_type = EXR_PART_SCANLINE; h.compression = EXR_COMPRESSION_EB1;
    h.line_order = EXR_LINEORDER_INCREASING_Y; h.pixel_aspect_ratio = 1.0f; h.screen_window_width = 1.0f;
    h.data_window.max_x = W - 1; h.data_window.max_y = H - 1; h.display_window = h.data_window;
    h.num_channels = 1; h.channels = &ch;

    CHECK(EXR_OK(exr_writer_create(NULL, &w)), "writer_create");
    CHECK(EXR_OK(exr_header_set_float_attribute(NULL, &h, "eb1_epsilon", eps)), "set eb1_epsilon");
    CHECK(EXR_OK(exr_header_set_int_attribute(NULL, &h, "eb1_mode", 2)), "set eb1_mode=REL");
    CHECK(EXR_OK(exr_writer_add_part(w, &h, NULL)), "add_part");
    CHECK(EXR_OK(exr_writer_set_channel(w, 0, "R", src)), "set_channel");
    CHECK(EXR_OK(exr_writer_finalize_to_memory(w, &enc, &enc_size)), "finalize");
    CHECK(enc != NULL && enc_size > 0, "encoded nonempty");
    printf("EXR EB1: raw=%zu encoded=%zu ratio=%.3f\n", n * 4u, enc_size,
           enc_size ? (double)(n * 4u) / (double)enc_size : 0.0);
    exr_writer_destroy(w);
    /* The header owns its attributes; h.channels points at the stack. */
    h.channels = NULL;
    exr_header_free(exr_default_allocator(), &h);

    CHECK(EXR_OK(exr_reader_open_memory(enc, enc_size, NULL, &r)), "open_memory");
    CHECK(EXR_OK(exr_reader_read_part(r, 0, &part)), "read_part");
    CHECK(part.header.compression == EXR_COMPRESSION_EB1, "compression id");
    {
        int32_t em = -1;
        CHECK(EXR_OK(exr_header_get_int_attribute(&part.header, "eb1_mode", &em)) && em == 2, "eb1_mode attr roundtrip");
    }
    CHECK(part.header.num_channels == 1, "nch");
    CHECK(part.images != NULL && part.images[0] != NULL, "images");
    if (part.images && part.images[0]) {
        const float *out = (const float *)part.images[0];
        int nfin_checked = 0;
        for (i = 0; i < n; ++i) {
            if (isfinite(src[i])) {
                double err = (double)src[i] - (double)out[i]; if (err < 0) err = -err;
                if (!(err <= (double)eps * ((double)src[i] < 0 ? -(double)src[i] : (double)src[i]) + 1e-6)) { printf("FAIL REL bound i=%zu in=%g out=%g err=%g\n", i, src[i], out[i], err); g_fail = 1; break; }
                nfin_checked++;
            } else {
                unsigned a, b; memcpy(&a, &src[i], 4); memcpy(&b, &out[i], 4);
                CHECK(a == b, "non-finite preserved");
            }
        }
        CHECK(nfin_checked > 0, "checked finite");
    }
    /* lossless mode (eps=0 / no attr) should reproduce bit-exactly for finite+specials */
    exr_part_free(NULL, &part);
    exr_reader_close(r);

    g_fail |= test_stream_info();
    free(src); free(enc);
    if (g_fail) { printf("test_exr_eb1_exr: FAILED\n"); return 1; }
    printf("test_exr_eb1_exr: OK\n");
    return 0;
}
