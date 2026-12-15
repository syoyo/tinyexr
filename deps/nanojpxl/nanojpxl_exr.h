/*
 * nanojpxl - the JPEG XL chunk layout of TinyEXR (EXR_COMPRESSION_JXL).
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Chunk payload (little-endian): u32 "TJXL", u32 version, then per stream
 * u32 length + a JPEG XL file. The streams hold images as wide as the chunk
 * whose rows are channel planes in channel order, each image cut every
 * max(1, 2^22 / width) rows. A chunk that would not shrink is the raw block,
 * recognised by its size.
 *
 * Version 2, which nanojpxl_exr_compress writes, has up to three images in
 * this order: the UINT channels as 16-bit integers (a high and a low plane
 * each), the HALF channels as float16 and the FLOAT channels as float32.
 * Version 1, still read, has one 16-bit integer image: a HALF channel is one
 * plane of bit patterns, FLOAT and UINT are a high and a low plane.
 */
#ifndef NANOJPXL_EXR_H_
#define NANOJPXL_EXR_H_

#ifdef __SAFE_C__
/* The public API keeps plain C types; the strict definitions add the spans. */
#pragma clang safe_c legacy
#endif

#include "nanojpxl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The values of EXR's pixel types. */
#define NANOJPXL_EXR_UINT 0
#define NANOJPXL_EXR_HALF 1
#define NANOJPXL_EXR_FLOAT 2

typedef struct nanojpxl_exr_channel {
    int type; /* NANOJPXL_EXR_UINT, _HALF or _FLOAT */
    int32_t x_sampling, y_sampling;
} nanojpxl_exr_channel;

typedef struct nanojpxl_exr_block {
    const nanojpxl_exr_channel *channels; /* in file (name) order */
    int32_t num_channels;
    int32_t x, y; /* data-window position of the block */
    int32_t width, num_lines;
    /* Compression only. 0: lossless. n > 0: keep n mantissa bits of HALF and
     * FLOAT samples, rounding to nearest (ties away from zero), so that a
     * normal value moves by at most 2^-(n+1) of its magnitude. Values never
     * round to infinity; infinities, NaN and UINT are kept. A block stored
     * raw is left as it was. */
    int32_t mantissa_bits;
} nanojpxl_exr_block;

/* Workspace for a block whose packed size is n; 0 if the geometry does not
 * match n. */
size_t nanojpxl_exr_workspace_size(const nanojpxl_exr_block *b, size_t n);

/* Compress the packed block src[n] into dst, which needs n bytes. A result of
 * *dst_size == n is the raw block. */
nanojpxl_result nanojpxl_exr_compress(const nanojpxl_exr_block *b,
                                      const void *src, size_t n, void *dst,
                                      size_t dst_capacity, size_t *dst_size,
                                      void *workspace, size_t workspace_size);

/* Decompress a "TJXL" payload into the packed block of dst_size bytes. Raw
 * chunks are the caller's business. */
nanojpxl_result nanojpxl_exr_decompress(const nanojpxl_exr_block *b,
                                        const void *src, size_t src_size,
                                        void *dst, size_t dst_size,
                                        void *workspace,
                                        size_t workspace_size);

#ifdef __cplusplus
}
#endif

#endif /* NANOJPXL_EXR_H_ */
