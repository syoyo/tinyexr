/*
 * nanojpxl - minimal lossless JPEG XL codec for grayscale images of 16-bit
 * integers, half floats or floats.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * The "TinyEXR profile": one grayscale image of 16-bit integers, 16-bit floats
 * or 32-bit floats, one Modular frame, no extra channels, no ICC profile.
 * Files using anything else are rejected with NANOJPXL_ERROR_UNSUPPORTED.
 *
 * Floats are coded as their bit patterns, so every value round-trips exactly,
 * including NaN payloads, infinities, subnormals and -0. Other decoders may
 * not preserve all of them: see the README.
 *
 * No allocation and no libc: every call works on caller-provided buffers.
 */
#ifndef NANOJPXL_H_
#define NANOJPXL_H_

#ifdef __SAFE_C__
/* The public API keeps plain C types; the strict definitions add the spans. */
#pragma clang safe_c legacy
#endif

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

typedef enum nanojpxl_sample_type {
    NANOJPXL_UINT16 = 0,
    NANOJPXL_FLOAT16 = 1, /* IEEE half */
    NANOJPXL_FLOAT32 = 2
} nanojpxl_sample_type;

/* Image size from the codestream header, after checking it is in the profile. */
nanojpxl_result nanojpxl_info(const void *src, size_t src_size,
                              uint32_t *width, uint32_t *height);

/* The same, with the sample type: it selects the decode function. */
nanojpxl_result nanojpxl_info_type(const void *src, size_t src_size,
                                   uint32_t *width, uint32_t *height,
                                   nanojpxl_sample_type *type);

/* Workspace for decoding a width x height image of any type. It covers
 * any file a libjxl encoder produces; hostile files that need more are
 * rejected with NANOJPXL_ERROR_WORKSPACE. Returns 0 on overflow. */
size_t nanojpxl_decode_workspace_size(uint32_t width, uint32_t height);

/* Decode into dst: width x height samples, row major, `stride` samples apart.
 * The image must have exactly this size. */
nanojpxl_result nanojpxl_decode_gray16(uint16_t *dst, uint32_t width,
                                       uint32_t height, size_t stride,
                                       const void *src, size_t src_size,
                                       void *workspace, size_t workspace_size);

/* nanojpxl_decode_gray16 for half-float files; dst receives the half bit
 * patterns. Each decode function accepts only files of its own sample type and
 * returns NANOJPXL_ERROR_UNSUPPORTED for the others. */
nanojpxl_result nanojpxl_decode_float16(uint16_t *dst, uint32_t width,
                                        uint32_t height, size_t stride,
                                        const void *src, size_t src_size,
                                        void *workspace,
                                        size_t workspace_size);

/* The same for float files. */
nanojpxl_result nanojpxl_decode_float32(float *dst, uint32_t width,
                                        uint32_t height, size_t stride,
                                        const void *src, size_t src_size,
                                        void *workspace,
                                        size_t workspace_size);

/* Worst-case output size of nanojpxl_encode_gray16 and _float16; 0 on
 * overflow. */
size_t nanojpxl_encode_bound(uint32_t width, uint32_t height);

/* Encode losslessly, reading `src` with `stride` samples per row. Width and
 * height must be 1 .. 1 << 18. Needs no workspace. */
nanojpxl_result nanojpxl_encode_gray16(void *dst, size_t dst_capacity,
                                       size_t *dst_size, const uint16_t *src,
                                       uint32_t width, uint32_t height,
                                       size_t stride);

/* nanojpxl_encode_gray16 for half floats given as bit patterns. */
nanojpxl_result nanojpxl_encode_float16(void *dst, size_t dst_capacity,
                                        size_t *dst_size, const uint16_t *src,
                                        uint32_t width, uint32_t height,
                                        size_t stride);

/* Worst-case output size of nanojpxl_encode_float32; 0 on overflow. */
size_t nanojpxl_encode_bound_float32(uint32_t width, uint32_t height);

nanojpxl_result nanojpxl_encode_float32(void *dst, size_t dst_capacity,
                                        size_t *dst_size, const float *src,
                                        uint32_t width, uint32_t height,
                                        size_t stride);

const char *nanojpxl_error_string(nanojpxl_result r);

/* ---- lossy (VarDCT) images ----
 *
 * The other half of JPEG XL: XYB-coded VarDCT images, such as libjxl writes
 * by default, decoded to linear light with sRGB primaries (BT.709, D65) as
 * float. One frame, gray or RGB, no extra channels; patches, splines, noise,
 * LF frames and upsampling return NANOJPXL_ERROR_UNSUPPORTED. The output is
 * close to libjxl's, not bit for bit the same. */

/* The size and channel count (1 or 3) of a lossy image; UNSUPPORTED for one
 * that is not XYB-coded. */
nanojpxl_result nanojpxl_info_lossy(const void *src, size_t src_size,
                                    uint32_t *width, uint32_t *height,
                                    uint32_t *channels);

/* A workspace that fits any lossy image of this size; 0 if too large. */
size_t nanojpxl_decode_lossy_workspace_size(uint32_t width, uint32_t height);

/* Decode to interleaved floats, `channels` per pixel; stride counts floats
 * between rows. width, height and channels must be the image's. */
nanojpxl_result nanojpxl_decode_lossy(float *dst, uint32_t width,
                                      uint32_t height, uint32_t channels,
                                      size_t stride, const void *src,
                                      size_t src_size, void *workspace,
                                      size_t workspace_size);

#ifdef __cplusplus
}
#endif

#endif /* NANOJPXL_H_ */
