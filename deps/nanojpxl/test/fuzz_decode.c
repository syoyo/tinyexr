/*
 * nanojpxl - libFuzzer target for the decoder and the EXR chunk layer.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdlib.h>
#include <string.h>

#include "nanojpxl_exr.h"

#define MAX_PIXELS (1u << 21)

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    uint32_t w = 0, h = 0;
    nanojpxl_sample_type type = NANOJPXL_UINT16;
    if (nanojpxl_info_type(data, size, &w, &h, &type) == NANOJPXL_OK &&
        (uint64_t)w * h <= MAX_PIXELS) {
        /* exact allocations, so ASan sees any overrun */
        const size_t wsz = nanojpxl_decode_workspace_size(w, h);
        void *px = malloc((size_t)w * h * (type == NANOJPXL_FLOAT32 ? 4 : 2));
        void *ws = malloc(wsz);
        if (px && ws) {
            if (type == NANOJPXL_FLOAT32)
                (void)nanojpxl_decode_float32(px, w, h, w, data, size, ws, wsz);
            else if (type == NANOJPXL_FLOAT16)
                (void)nanojpxl_decode_float16(px, w, h, w, data, size, ws, wsz);
            else
                (void)nanojpxl_decode_gray16(px, w, h, w, data, size, ws, wsz);
        }
        free(px);
        free(ws);
    }
    if (size >= 4 && memcmp(data, "TJXL", 4) == 0) {
        static const nanojpxl_exr_channel ch[] = {
            {1, 1, 1}, {0, 2, 2}, {0, 1, 1}};
        const nanojpxl_exr_block b = {ch, 3, 0, 0, 40, 16};
        const size_t n = 40 * 16 * 4 + 20 * 8 * 2 + 40 * 16 * 2;
        const size_t wsz = nanojpxl_exr_workspace_size(&b, n);
        uint8_t *dst = malloc(n);
        void *ws = malloc(wsz);
        if (dst && ws)
            (void)nanojpxl_exr_decompress(&b, data, size, dst, n, ws, wsz);
        free(dst);
        free(ws);
    }
    return 0;
}
