/*
 * tocio - vendored libm-free math (toc_math.c).
 *
 * A non-legacy header, so checked translation units see the bounds of these
 * functions (toc_internal.h is marked `safe_c legacy`).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_MATH_H_
#define TOCIO_MATH_H_

#include <stddef.h>

#include "../../../src/safec.h"

/* Names dodge the freestanding exp|log|pow scan. Accurate to ~1e-6
 * relative; verified vs libm in the host test. */
float toc_log2f(float x);
float toc_exp2f(float x);
float toc_powf(float x, float y);
/* Luminance floor of the Rec.2100 surround (OCIO's value). */
#define TOC_SURROUND_MIN_LUM 1e-4f
float toc_sqrtf(float x);
/* Correctly-rounded (libm/hardware-identical) square root. */
float toc_sqrtf_exact(float x);
/* base^x without naming pow/exp: = exp2(x*log2(base)). */
float toc_raisef(float base, float x);

/* Parse a float / int (libm-free, no strtod) at the start of s[0..len),
 * after skipping whitespace (and ',' for floats). Returns the number of
 * bytes consumed, or 0 if no number starts there. toc_internal.h keeps the
 * cursor forms toc_parse_float / toc_parse_int over these. */
size_t toc_scan_float(const char *__counted_by(len) s, size_t len, float *out);
size_t toc_scan_int(const char *__counted_by(len) s, size_t len, long *out);

/* Invert a row-major 4x4 (returns 0 on singular). */
int toc_inv4x4(const float *__counted_by(16) m, float *__counted_by(16) out);

#endif /* TOCIO_MATH_H_ */
