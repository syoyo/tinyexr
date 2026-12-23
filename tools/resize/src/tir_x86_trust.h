/*
 * tir - x86 SIMD load/store helpers (tir_kernels_x86.c).
 *
 * Safe C gives the intrinsic declarations no ownership contract, so the
 * pointer-taking loads/stores go through these constant-size byte copies
 * (lowered to movdqu/vmovdqu) that keep the span of every access. The
 * target-attributed declarations live in tir_kernels_x86_targets.h (a
 * legacy header), so the definitions below inherit the ISA and stay
 * checkable.
 *
 * tir_sc_row_span re-attaches the documented span to a row offset that the
 * caller computed from its coefficient table, so the row reads stay checked.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TIR_X86_TRUST_H_
#define TIR_X86_TRUST_H_

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <immintrin.h>

#include "../../../src/safec.h"
#include "tir_kernels_x86_targets.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* SSE: 4 floats. */
static inline __m128 tir_sc_loadu_ps(const float *__counted_by(4) p) {
    __m128 v;
    memcpy(&v, p, 16);
    return v;
}
static inline void tir_sc_storeu_ps(float *__counted_by(4) p, __m128 v) {
    memcpy(p, &v, 16);
}
static inline void tir_sc_store_ss(float *__counted_by(1) p, __m128 v) {
    memcpy(p, &v, 4);
}

/* AVX2: 8 floats. */
static inline __m256 tir_sc_loadu_ps256(const float *__counted_by(8) p) {
    __m256 v;
    memcpy(&v, p, 32);
    return v;
}
static inline void tir_sc_storeu_ps256(float *__counted_by(8) p, __m256 v) {
    memcpy(p, &v, 32);
}

/* AVX2 128+128 unaligned load (== _mm256_loadu2_m128). */
static inline __m256 tir_sc_loadu2_m128(const float *__counted_by(4) hi,
                                        const float *__counted_by(4) lo) {
    __m128 l, h;
    __m256 v;
    memcpy(&l, lo, 16);
    memcpy(&h, hi, 16);
    v = _mm256_castps128_ps256(l);
    v = _mm256_insertf128_ps(v, h, 1);
    return v;
}

/* 64-bit half-row moves (2 floats / 4 uint16 / 8 bytes). */
static inline __m128i tir_sc_load8_u8(const uint8_t *__counted_by(8) p) {
    __m128i v;
    memcpy(&v, p, 8);
    return v;
}
static inline __m128i tir_sc_load16_u8(const uint8_t *__counted_by(16) p) {
    __m128i v;
    memcpy(&v, p, 16);
    return v;
}
static inline void tir_sc_store8_u16(uint16_t *__counted_by(4) p, __m128i v) {
    memcpy(p, &v, 8);
}
static inline void tir_sc_store16_u16(uint16_t *__counted_by(8) p, __m128i v) {
    memcpy(p, &v, 16);
}
static inline __m128i tir_sc_load16_u16(const uint16_t *__counted_by(8) p) {
    __m128i v;
    memcpy(&v, p, 16);
    return v;
}
static inline void tir_sc_store8_u8(uint8_t *__counted_by(8) p, __m128i v) {
    memcpy(p, &v, 8);
}
static inline void tir_sc_store8f(float *__counted_by(2) p, __m128 v) {
    memcpy(p, &v, 8);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TIR_X86_TRUST_H_ */
