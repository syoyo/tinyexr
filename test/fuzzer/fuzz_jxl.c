/*
 * libFuzzer target for the JPEG XL chunk decoder (deps/nanojpxl
 * behind exr_jxl_decode_image). Input: width, height, then a JPEG XL stream,
 * tried as each sample type.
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
    void *px;
    int type;
    if (size < 2) return 0;
    w = 1u + data[0];
    h = 1u + data[1];
    for (type = EXR_JXL_UINT16; type <= EXR_JXL_FLOAT32; ++type) {
        /* exactly the image, so that a sample too many is caught */
        px = malloc((size_t)w * h * (type == EXR_JXL_FLOAT32 ? 4u : 2u));
        if (!px) return 0;
        (void)exr_jxl_decode_image(exr_default_allocator(), type, data + 2,
                                   size - 2, px, w, h);
        free(px);
    }
    return 0;
}
