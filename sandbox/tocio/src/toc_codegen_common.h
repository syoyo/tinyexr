/*
 * tocio - code shared by the C, GLSL and Metal emitters: the ACES output
 * transforms, and the log curves of the two shader languages.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_CODEGEN_COMMON_H_
#define TOCIO_CODEGEN_COMMON_H_

#include "../../../src/safec.h"
#include "toc_internal.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef enum { TOC_DIALECT_C, TOC_DIALECT_GLSL, TOC_DIALECT_METAL } toc_dialect;

/* Helpers, tables and per-op functions for the TOC_FF_ACES_TONECURVE10,
 * TOC_FF_ACES_ROLLWHITE10, ACEScc, HSY, gamma-log, double-log, TOC_OP_CURVE and
 * TOC_OP_ACES_OUTPUT ops in ops[0..n). The C needs the emitter's log2/exp2 helpers first. */
void toc_emit_aces_prelude(toc_sb *sb, toc_dialect d,
                           const toc_op *__counted_by(n) ops, size_t n);
/* 1 if op is one of those. */
int toc_is_aces_emit_op(const toc_op *op);
/* The statement applying ops[k] to the emitter's current pixel; ops is the array the
 * prelude was given. */
void toc_emit_aces_op(toc_sb *sb, toc_dialect d, const toc_op *__counted_by(k + 1) ops,
                      size_t k);
/* A TOC_OP_LOG or TOC_OP_LOG_CAMERA op as a GLSL or Metal statement. */
void toc_emit_shader_log(toc_sb *sb, toc_dialect d, const toc_op *op);
/* The HSV, xyY, uvY and Luv conversions as a GLSL or Metal statement; 0 if `style`
 * is not one of them. */
int toc_emit_shader_color(toc_sb *sb, int style);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_CODEGEN_COMMON_H_ */
