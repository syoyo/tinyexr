/* Differential fuzzer: the decoder against a build of itself without the fast
 * paths (NJ_NO_FAST_PATHS), which `make fuzz-diff` links in under the names
 * ref_decode_*. Both must accept the same streams and return the same
 * pixels.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../nanojpxl.h"

typedef nanojpxl_result (*decode_fn)(void *dst, uint32_t width,
                                     uint32_t height, size_t stride,
                                     const void *src, size_t size,
                                     void *workspace, size_t workspace_size);

#define DECLARE(name, type)                                                  \
    nanojpxl_result ref_decode_##name(type *, uint32_t, uint32_t, size_t,    \
                                      const void *, size_t, void *, size_t); \
    static nanojpxl_result new_##name(                                       \
        void *dst, uint32_t w, uint32_t h, size_t stride, const void *src,   \
        size_t size, void *ws, size_t wsz) {                                 \
        return nanojpxl_decode_##name((type *)dst, w, h, stride, src, size,  \
                                      ws, wsz);                              \
    }                                                                        \
    static nanojpxl_result old_##name(                                       \
        void *dst, uint32_t w, uint32_t h, size_t stride, const void *src,   \
        size_t size, void *ws, size_t wsz) {                                 \
        return ref_decode_##name((type *)dst, w, h, stride, src, size, ws,   \
                                 wsz);                                       \
    }
DECLARE(gray16, uint16_t)
DECLARE(float16, uint16_t)
DECLARE(float32, float)

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    uint32_t width, height;
    size_t pixels, bytes, ws;
    nanojpxl_sample_type type = NANOJPXL_UINT16;
    decode_fn decode, reference;
    void *a, *b;
    void *wsa, *wsb;
    nanojpxl_result ra, rb;

    if (nanojpxl_info_type(data, size, &width, &height, &type) != NANOJPXL_OK)
        return 0;
    decode = type == NANOJPXL_FLOAT32   ? new_float32
             : type == NANOJPXL_FLOAT16 ? new_float16
                                        : new_gray16;
    reference = type == NANOJPXL_FLOAT32   ? old_float32
                : type == NANOJPXL_FLOAT16 ? old_float16
                                           : old_gray16;
    if ((uint64_t)width * height > (1u << 18)) return 0;
    pixels = (size_t)width * height;
    ws = nanojpxl_decode_workspace_size(width, height);
    bytes = pixels * (type == NANOJPXL_FLOAT32 ? 4 : 2);
    a = calloc(bytes, 1);
    b = calloc(bytes, 1);
    wsa = malloc(ws);
    wsb = malloc(ws);
    if (a && b && wsa && wsb) {
        ra = decode(a, width, height, width, data, size, wsa, ws);
        rb = reference(b, width, height, width, data, size, wsb, ws);
        /* the workspace is used differently, so running out may differ */
        if (ra != NANOJPXL_ERROR_WORKSPACE &&
            rb != NANOJPXL_ERROR_WORKSPACE) {
            if ((ra == NANOJPXL_OK) != (rb == NANOJPXL_OK)) abort();
            if (ra == NANOJPXL_OK && memcmp(a, b, bytes) != 0)
                abort();
        }
    }
    free(a);
    free(b);
    free(wsa);
    free(wsb);
    return 0;
}
