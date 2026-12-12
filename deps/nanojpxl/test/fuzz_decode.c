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
    if (nanojpxl_info(data, size, &w, &h) == NANOJPXL_OK &&
        (uint64_t)w * h <= MAX_PIXELS) {
        /* exact allocations, so ASan sees any overrun */
        const size_t wsz = nanojpxl_decode_workspace_size(w, h);
        uint16_t *px = malloc((size_t)w * h * 2);
        void *ws = malloc(wsz);
        if (px && ws)
            (void)nanojpxl_decode_gray16(px, w, h, w, data, size, ws, wsz);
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
