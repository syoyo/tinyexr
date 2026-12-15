/*
 * TinyEXR - HTJ2K block SIMD dispatchers (trust boundary).
 *
 * These thin dispatchers forward counted spans to the target kernels
 * whose bound expressions differ from the callers'; the kernels
 * themselves are checked in their own units.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_JPH_BLOCK_TRUST_H
#define EXR_JPH_BLOCK_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

#if defined(EXR_X86) || defined(EXR_NEON)
__unsafe static inline void jph_sigma_row_kernel(uint16_t *__counted_by(dst_count) dst,
    size_t dst_count, const uint16_t *__counted_by(2u * stride) src,
    uint32_t stride, uint32_t width) {
    (void)dst_count;
#if defined(EXR_X86)
    jph_build_sigma_row_avx2(dst, src, stride, width);
#else
    jph_build_sigma_row_neon(dst, src, stride, width);
#endif
}

__unsafe static inline void jph_coefficients64_kernel(int64_t *__counted_by(width) dst,
    const uint64_t *__counted_by(width) src, size_t width, unsigned shift) {
#if defined(EXR_X86)
    jph_extract_signmag_i64_to_i64_avx2(dst, src, width, shift);
#else
    jph_extract_signmag_i64_to_i64_neon(dst, src, width, shift);
#endif
}
#endif

#if defined(EXR_X86) || defined(EXR_NEON)
__unsafe static inline void jph_coefficients32_to64_kernel(int64_t *__counted_by(width) dst,
    const uint32_t *__counted_by(width) src, size_t width, unsigned shift) {
#if defined(EXR_X86)
    jph_extract_signmag_i32_to_i64_avx2(dst, src, width, shift);
#else
    jph_extract_signmag_i32_to_i64_neon(dst, src, width, shift);
#endif
}
#endif

#if defined(EXR_X86)
__unsafe static inline void jph_coefficients32_kernel(int32_t *__counted_by(width) dst,
    const uint32_t *__counted_by(width) src, size_t width, unsigned shift) {
    jph_extract_signmag_i32_to_i32_avx2(dst, src, width, shift);
}
#endif

#endif /* EXR_JPH_BLOCK_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
