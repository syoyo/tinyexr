/*
 * libFuzzer target for the JPEG XL chunk decoder (deps/nanojpxl
 * behind exr_jxl_decode_gray16). Input: width, height, then a JPEG XL stream.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdlib.h>
#include "exr_out_buf.h"
#include "exr_internal.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    uint32_t w, h;
    uint16_t *px;
    if (size < 2) return 0;
    w = 1u + data[0];
    h = 1u + data[1];
    px = (uint16_t *)malloc((size_t)w * h * 2u);
    if (!px) return 0;
    (void)exr_jxl_decode_gray16(exr_default_allocator(), data + 2, size - 2, px,
                                w, h);
    free(px);
    return 0;
}
