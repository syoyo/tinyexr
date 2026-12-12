/*
 * nanojpxl - the JPEG XL chunk layout of TinyEXR (EXR_COMPRESSION_JXL).
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Chunk payload (little-endian): u32 "TJXL", u32 version 1, then per stream
 * u32 length + a JPEG XL file. The streams hold one 16-bit image as wide as
 * the chunk whose rows are the channel planes (FLOAT/UINT as a high and a low
 * half), cut every max(1, 2^22 / width) rows. A chunk that would not shrink
 * is the raw block, recognised by its size.
 */
#ifndef NANOJPXL_EXR_H_
#define NANOJPXL_EXR_H_

#include "nanojpxl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nanojpxl_exr_channel {
    int wide; /* 0: HALF, 1: FLOAT or UINT */
    int32_t x_sampling, y_sampling;
} nanojpxl_exr_channel;

typedef struct nanojpxl_exr_block {
    const nanojpxl_exr_channel *channels; /* in file (name) order */
    int32_t num_channels;
    int32_t x, y; /* data-window position of the block */
    int32_t width, num_lines;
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
