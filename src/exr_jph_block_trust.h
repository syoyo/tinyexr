/*
 * TinyEXR - HTJ2K block SIMD dispatchers.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_JPH_BLOCK_TRUST_H
#define EXR_JPH_BLOCK_TRUST_H

#include "safec.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

#if defined(EXR_X86) || defined(EXR_NEON)
void jph_sigma_row_kernel(uint16_t *__counted_by(dst_count) dst,
    size_t dst_count, const uint16_t *__counted_by(2u * stride) src,
    uint32_t stride, uint32_t width);
void jph_coefficients64_kernel(int64_t *__counted_by(width) dst,
    const uint64_t *__counted_by(width) src, size_t width, unsigned shift);
void jph_coefficients32_to64_kernel(int64_t *__counted_by(width) dst,
    const uint32_t *__counted_by(width) src, size_t width, unsigned shift);
#endif

#if defined(EXR_X86)
void jph_coefficients32_kernel(int32_t *__counted_by(width) dst,
    const uint32_t *__counted_by(width) src, size_t width, unsigned shift);
#endif

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* EXR_JPH_BLOCK_TRUST_H */
