/*
 * nanojpxl - libFuzzer target for the lossy (VarDCT) decoder.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdlib.h>

#include "nanojpxl.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    uint32_t w, h, c;
    size_t ws;
    float *out;
    void *work;
    if (nanojpxl_info_lossy(data, size, &w, &h, &c) != NANOJPXL_OK) return 0;
    if ((uint64_t)w * h > (1u << 18)) return 0;
    ws = nanojpxl_decode_lossy_workspace_size(w, h);
    /* exactly the image, so that a sample too many is caught */
    out = malloc((size_t)w * h * c * sizeof(float));
    work = malloc(ws);
    if (out && work)
        (void)nanojpxl_decode_lossy(out, w, h, c, (size_t)w * c, data, size,
                                    work, ws);
    free(out);
    free(work);
    return 0;
}
