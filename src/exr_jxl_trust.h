/*
 * TinyEXR - JPEG XL chunk image state shared with the plain-C trust module.
 *
 * The packed image buffers are raw (_Unchecked) pointers owned by jx_image;
 * checked code reaches them only through the audited accessors declared here
 * and defined in exr_trust_api.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_JXL_TRUST_H_
#define TINYEXR_EXR_JXL_TRUST_H_

#include "exr_out_buf.h"
#include "safec.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

#define JX_GROUPS 3

typedef struct {
    uint8_t *_Owned _Nullable _Unchecked px; /* the images */
    size_t *_Owned _Nullable _Unchecked planes; /* per channel: first row,
                                                   row count, filled */
    size_t width;
    size_t rows[JX_GROUPS];   /* of each image */
    size_t offset[JX_GROUPS]; /* of each image in px, in bytes */
    uint32_t version;
} jx_image;

float *__counted_by(n) jx_float_span(float *px, size_t n);
size_t *__counted_by(n) jx_planes_span(jx_image *im, size_t n);
size_t jx_plane_at(const jx_image *im, size_t idx);
size_t jx_plane_next(jx_image *im, size_t idx);
uint16_t *__counted_by(n) jx_px_u16(const jx_image *im, size_t off, size_t n);
uint32_t *__counted_by(n) jx_px_u32(const jx_image *im, size_t off, size_t n);
const uint8_t *__counted_by(n) jx_ob_span(const exr_out_buf *ob, size_t n);
const void *jx_px_at(const jx_image *im, size_t off);
void *jx_px_at_mut(const jx_image *im, size_t off);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_EXR_JXL_TRUST_H_ */
