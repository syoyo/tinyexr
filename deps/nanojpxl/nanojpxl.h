/*
 * nanojpxl - minimal lossless JPEG XL codec for 16-bit grayscale images.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * The "TinyEXR profile": one 16-bit integer grayscale image, one Modular
 * frame, no extra channels, no ICC profile. Files using anything else are
 * rejected with NANOJPXL_ERROR_UNSUPPORTED.
 *
 * No allocation and no libc: every call works on caller-provided buffers.
 */
#ifndef NANOJPXL_H_
#define NANOJPXL_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum nanojpxl_result {
    NANOJPXL_OK = 0,
    NANOJPXL_ERROR_CORRUPT = -1,
    NANOJPXL_ERROR_UNSUPPORTED = -2,
    NANOJPXL_ERROR_WORKSPACE = -3, /* workspace too small */
    NANOJPXL_ERROR_DST_TOO_SMALL = -4,
    NANOJPXL_ERROR_INVALID_ARGUMENT = -5
} nanojpxl_result;

/* Image size from the codestream header, after checking it is in the profile. */
nanojpxl_result nanojpxl_info(const void *src, size_t src_size,
                              uint32_t *width, uint32_t *height);

/* Workspace for nanojpxl_decode_gray16 on a width x height image. It covers
 * any file a libjxl encoder produces; hostile files that need more are
 * rejected with NANOJPXL_ERROR_WORKSPACE. Returns 0 on overflow. */
size_t nanojpxl_decode_workspace_size(uint32_t width, uint32_t height);

/* Decode into dst: width x height samples, row major, `stride` samples apart.
 * The image must have exactly this size. */
nanojpxl_result nanojpxl_decode_gray16(uint16_t *dst, uint32_t width,
                                       uint32_t height, size_t stride,
                                       const void *src, size_t src_size,
                                       void *workspace, size_t workspace_size);

/* Worst-case output size of nanojpxl_encode_gray16; 0 on overflow. */
size_t nanojpxl_encode_bound(uint32_t width, uint32_t height);

/* Encode losslessly, reading `src` with `stride` samples per row. Width and
 * height must be 1 .. 1 << 18. Needs no workspace. */
nanojpxl_result nanojpxl_encode_gray16(void *dst, size_t dst_capacity,
                                       size_t *dst_size, const uint16_t *src,
                                       uint32_t width, uint32_t height,
                                       size_t stride);

const char *nanojpxl_error_string(nanojpxl_result r);

#ifdef __cplusplus
}
#endif

#endif /* NANOJPXL_H_ */
