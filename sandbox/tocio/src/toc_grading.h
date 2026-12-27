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

/* One curve's input: control-point pairs and optional slopes, shared by the
 * YAML transforms and the CLF GradingRGBCurve / GradingHueCurve nodes. */
#define TOC_CURVE_KNOTS 120
typedef struct {
    float pts[2 * TOC_CURVE_KNOTS + 1];
    int npts;
    float slopes[TOC_CURVE_KNOTS + 1];
    int nslopes;
} toc_curve_input;

/* One GradingTone control: red, green, blue, master, start/center, width/pivot. */
typedef struct { float v[6]; } toc_tone_ctl;

/* Lower a grading transform, or its inverse, onto the list. */
toc_result toc_lower_grading_tone(toc_op_list *list, const toc_node *node, int invert);
/* Value-based lowering shared with the CLF GradingTone node.
 * style: 0=log, 1=linear, 2=video; t[0..4] = blacks, shadows, midtones,
 * highlights, whites; con = s_contrast. */
toc_result toc_lower_grading_tone_values(toc_op_list *list, int style, int invert,
                                         const toc_tone_ctl *__counted_by(5) t, float con);
/* Bounds OCIO validates on one GradingTone control, and the style defaults. */
int toc_tone_ctl_valid(int which, const toc_tone_ctl *t);
void toc_tone_defaults(int style, toc_tone_ctl *__counted_by(5) t);
toc_result toc_lower_grading_rgb(toc_op_list *list, const toc_node *node, int invert);
toc_result toc_lower_grading_hue(toc_op_list *list, const toc_node *node, int invert);
/* Value-based lowering shared with the CLF nodes. style: 0=log, 1=linear, 2=video. */
toc_result toc_lower_grading_rgb_values(toc_op_list *list, int style, int bypass_l2l,
                                        const toc_curve_input *__counted_by(4) c,
                                        int invert);
toc_result toc_lower_grading_hue_values(toc_op_list *list, int style, int no_hsy,
                                        const toc_curve_input *__counted_by(8) c,
                                        int invert);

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
