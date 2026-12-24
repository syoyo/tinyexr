/*
 * tocio - the grading curves: TOC_OP_CURVE and the transforms lowered to it
 * (GradingTone, GradingRGBCurve, GradingHueCurve).
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_GRADING_H_
#define TOCIO_GRADING_H_

#include "../../../src/safec.h"
#include "toc_internal.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* Lower a grading transform, or its inverse, onto the list. */
toc_result toc_lower_grading_tone(toc_op_list *list, const toc_node *node, int invert);
toc_result toc_lower_grading_rgb(toc_op_list *list, const toc_node *node, int invert);
toc_result toc_lower_grading_hue(toc_op_list *list, const toc_node *node, int invert);

/* Apply a TOC_OP_CURVE op to one pixel. */
void toc_curve_apply_pixel(const toc_op *op, float *__counted_by(ch) px, int ch);

/* Node readers of toc_processor.c. */
int toc_read_vec(const toc_node *parent, const char *__null_terminated key,
                 float *__counted_by(maxn) out, int maxn);
int toc_read_scalar(const toc_node *parent, const char *__null_terminated key, float *out);
int toc_style_is(const char *__null_terminated s, const char *__null_terminated word);
int toc_is_null_node(const toc_node *n);
/* Clamp RGB to the bounds given. */
toc_result toc_push_clamp(toc_op_list *list, int has_lo, float lo, int has_hi, float hi);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_GRADING_H_ */
