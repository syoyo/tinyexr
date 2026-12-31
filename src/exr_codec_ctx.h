/*
 * TinyEXR - the codec context: what one chunk's codec call borrows from the
 * part (allocator, context, sorted channel list) plus the block's geometry.
 * Checked by Safe C: a _View, made in a local by the caller and passed down.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_CODEC_CTX_H_
#define TINYEXR_EXR_CODEC_CTX_H_

#include <stddef.h>
#include <stdint.h>
#include "safec.h"
#include "exr.h"

/* Unannotated pointers are non-null (stock clang wants that said, once one
 * field is _Nullable). */
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef struct _View exr_codec_ctx {
    const exr_allocator *_Nullable alloc; /* NULL: the default (exr_codec_alloc) */
    exr_context *_Nullable context; /* the writer may have none */
    exr_compression compression;
    const exr_channel *_Nullable __counted_by_or_null(num_channels) channels;
    int32_t num_channels;
    int32_t x; /* data window x origin (for sampling alignment) */
    int32_t y; /* first scanline of this block (data window coords) */
    int32_t width;
    int32_t num_lines; /* scanlines in this block */
    int32_t jxl_mantissa_bits; /* JPEG XL compression only; 0: lossless */
    float jxl_distance;        /* JPEG XL compression only; > 0: lossy */
    float eb1_epsilon;         /* EB1 compression only; 0: reversible */
    int32_t eb1_mode;          /* EB1 compression only; 0/1/2 */
    int32_t threads; /* workers this block may use inside the codec; 0, 1: none */
} exr_codec_ctx;

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif
