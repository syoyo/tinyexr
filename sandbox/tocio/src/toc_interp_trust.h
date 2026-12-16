/*
 * tocio - interpreter SIMD dispatch audited helpers.
 *
 * The dispatch table (toc_simd, defined in toc_interp_table.c) holds
 * function pointers whose pointee types Safe C cannot state for the
 * table as a whole, and the calls through it pass op-array bounds the
 * kernel definitions declare. These helpers only store kernel
 * addresses into the table, or call through it with those bounds;
 * the only callers are toc_simd_init/force and batch_op in
 * toc_interp.c. Included only by toc_interp.c.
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

__unsafe static inline void simd_set_scalar(void) {
    toc_simd.matrix = toc_matrix_batch_scalar;
    toc_simd.range = toc_range_batch_scalar;
    toc_simd.exponent = toc_exponent_batch_scalar;
    toc_simd.log_ = toc_log_batch_scalar;
    toc_simd.log_camera = toc_logcam_batch_scalar;
    toc_simd.exp_linear = toc_explin_batch_scalar;
    toc_simd.cdl = toc_cdl_batch_scalar;
}

/* level 1: SSE2 / NEON; level 2: AVX2 range when the CPU has it. */
__unsafe static inline void simd_set_level(int level) {
#if defined(TOC_X86)
    if (level >= 1) {
        toc_simd.matrix = toc_matrix_batch_sse2;
        toc_simd.range = toc_range_batch_sse2;
    }
    if (level >= 2 && toc_cpu_has_avx2()) toc_simd.range = toc_range_batch_avx2;
#elif defined(TOC_NEON)
    if (level >= 1) {
        toc_simd.matrix = toc_matrix_batch_neon;
        toc_simd.range = toc_range_batch_neon;
        toc_simd.exponent = toc_exponent_batch_neon;
        toc_simd.log_ = toc_log_batch_neon;
        toc_simd.log_camera = toc_logcam_batch_neon;
        toc_simd.exp_linear = toc_explin_batch_neon;
        toc_simd.cdl = toc_cdl_batch_neon;
    }
#else
    (void)level;
#endif
}

/* Calls through the dispatch table. Audited: each passes the bounds the
 * kernels' definitions declare (the op's 16/4-float arrays, rgba npix*ch). */
__unsafe static inline void simd_matrix(const toc_op *op,
                                        float *__counted_by(npix * (size_t)ch) rgba,
                                        size_t npix, int ch) {
    toc_simd.matrix(op->u.matrix.m, op->u.matrix.off, rgba, npix, ch);
}
__unsafe static inline void simd_range(const toc_op *op,
                                       float *__counted_by(npix * (size_t)ch) rgba,
                                       size_t npix, int ch) {
    toc_simd.range(op->u.range.scale, op->u.range.offset, op->u.range.min,
                   op->u.range.max, op->u.range.clamp_lo, op->u.range.clamp_hi,
                   rgba, npix, ch);
}
/* exponent / log / log_camera / exp_linear / cdl entry for op->kind. */
__unsafe static inline void simd_op(const toc_op *op,
                                    float *__counted_by(npix * (size_t)ch) rgba,
                                    size_t npix, int ch) {
    toc_op_batch_fn fn;
    switch (op->kind) {
        case TOC_OP_EXPONENT: fn = toc_simd.exponent; break;
        case TOC_OP_LOG: fn = toc_simd.log_; break;
        case TOC_OP_LOG_CAMERA: fn = toc_simd.log_camera; break;
        case TOC_OP_EXP_LINEAR: fn = toc_simd.exp_linear; break;
        case TOC_OP_CDL: fn = toc_simd.cdl; break;
        default: return;
    }
    fn(op, rgba, npix, ch);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_INTERP_TRUST_H */
