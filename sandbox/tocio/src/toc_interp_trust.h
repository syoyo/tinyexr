/*
 * tocio - interpreter SIMD dispatch declarations.
 *
 * The dispatch-table updates and calls live in the plain-C toc_platform.c.
 * Included only by toc_interp.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_INTERP_TRUST_H
#define TOCIO_INTERP_TRUST_H

#include "../../../src/safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

void simd_set_scalar(void);
void simd_set_level(int level);
void simd_matrix(const toc_op *op,
                 float *__counted_by(npix * (size_t)ch) rgba,
                 size_t npix, int ch);
void simd_range(const toc_op *op,
                float *__counted_by(npix * (size_t)ch) rgba,
                size_t npix, int ch);
void simd_op(const toc_op *op,
             float *__counted_by(npix * (size_t)ch) rgba,
             size_t npix, int ch);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_INTERP_TRUST_H */
