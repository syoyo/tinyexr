/*
 * tocio - Safe C contracts of the interpreter batch kernels (their
 * toc_internal.h prototypes are legacy) and a scratch-op helper, shared by
 * the strict interpreter files. m holds 16 floats, the scale/offset/min/max
 * and off vectors 4, rgba npix*ch interleaved floats.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_INTERP_H_
#define TOCIO_INTERP_H_

#include "../../../src/safec.h"
#include "toc_internal.h"
#include <string.h>

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

void toc_matrix_batch_scalar(const float *__counted_by(16) m,
                             const float *__counted_by(4) off,
                             float *__counted_by(npix * (size_t)ch) rgba,
                             size_t npix, int ch);
void toc_range_batch_scalar(const float *__counted_by(4) scale,
                            const float *__counted_by(4) offset,
                            const float *__counted_by(4) vmin,
                            const float *__counted_by(4) vmax, int clamp_lo,
                            int clamp_hi,
                            float *__counted_by(npix * (size_t)ch) rgba,
                            size_t npix, int ch);

/* Scalar batch references for the transcendental ops (op-major; the SIMD
 * tiers fall back to them for ch != 4). */
void toc_exponent_batch_scalar(const toc_op *op,
                               float *__counted_by(npix * (size_t)ch) rgba,
                               size_t npix, int ch);
void toc_log_batch_scalar(const toc_op *op,
                          float *__counted_by(npix * (size_t)ch) rgba,
                          size_t npix, int ch);
void toc_logcam_batch_scalar(const toc_op *op,
                             float *__counted_by(npix * (size_t)ch) rgba,
                             size_t npix, int ch);
void toc_explin_batch_scalar(const toc_op *op,
                             float *__counted_by(npix * (size_t)ch) rgba,
                             size_t npix, int ch);
void toc_cdl_batch_scalar(const toc_op *op,
                          float *__counted_by(npix * (size_t)ch) rgba,
                          size_t npix, int ch);

/* Zero a scratch op (toc_op holds pointers in its union, so no `= {0}`). */
__unsafe static inline void toc_interp_op_zero(toc_op *op) { memset(op, 0, sizeof(*op)); }
static inline void toc_interp_op_init(toc_op *op) { toc_interp_op_zero(op); }

#endif /* TOCIO_INTERP_H_ */
