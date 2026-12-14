/*
 * tocio - Safe C contracts of the per-pixel LUT / FixedFunction kernels (no
 * prototype, or only a legacy one, in toc_internal.h): px holds ch floats;
 * callers pass ch 3 or 4 (toc_lut3d_apply_pixel ignores a pixel with ch < 3).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_LUT_H_
#define TOCIO_LUT_H_

#include "../../../src/safec.h"
#include "toc_internal.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

/* toc_lut.c */
void toc_lut1d_apply_pixel(const toc_op *op, float *__counted_by(ch) px, int ch);
void toc_lut3d_apply_pixel(const toc_op *op, float *__counted_by(ch) px, int ch);
/* toc_builtins.c */
void toc_fixedfunc_apply_pixel(const toc_op *op, float *__counted_by(ch) px, int ch);

#endif /* TOCIO_LUT_H_ */
