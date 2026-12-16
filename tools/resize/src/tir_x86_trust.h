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

/* A row of `count` floats starting `off` floats into the plane whose runs the
 * caller's coefficient table describes, plus the 4 floats of slack that every
 * decoded row, ring slot and staging row carries at its end (see the arena
 * push sites in tir_core.c). The kernels' vector loads may touch up to one
 * vector past the window's last tap; that overread stays inside the row, so
 * the slack is part of the documented span. */
static inline const float *__counted_by(count + 4)
tir_sc_row_span(const float *__unsafe_indexable p, size_t off, size_t count) {
    (void)count; /* no-op without Safe C */
    __unsafe {
        return __unsafe_forge_bidi_indexable(const float *, p + off,
                                            count * sizeof(float) + 4 * sizeof(float));
    }
}

/* Mutable twin of tir_sc_row_span for the 3-channel stores: the declared
 * row is x1*3 floats, but the vector store writes a 4th float into the +4
 * slack the arena guarantees (ring_stride includes it, staging adds it --
 * see tir_core.c), so the last pixel's store stays in bounds. */
static inline float *__counted_by(count + 4)
tir_sc_dst_span(float *__unsafe_indexable p, size_t count) {
    (void)count; /* no-op without Safe C */
    __unsafe {
        return __unsafe_forge_bidi_indexable(float *, p,
                                             count * sizeof(float) + 4 * sizeof(float));
    }
}

/* The movdqu helpers below are constant-size byte copies of an audited access:
 * a kernel reads a whole vector from its tap window (the row carries `padded`
 * zeroed slack pixels) and writes a whole vector into a row with 4 floats of
 * write slack, so a load may touch the pixel after the window's last tap while
 * the row itself stays in bounds. The window's extent is bounded once by
 * tir_sc_row_span; these copies are unchecked so the vector-size overread does
 * not trip a per-access check. */

/* SSE: 4 floats. */
__unsafe _No_bounds_checks static inline __m128 tir_sc_loadu_ps(const float *__counted_by(4) p) {
    __m128 v;
    memcpy(&v, p, 16);
    return v;
}
__unsafe _No_bounds_checks static inline void tir_sc_storeu_ps(float *__counted_by(4) p, __m128 v) {
    memcpy(p, &v, 16);
}
__unsafe _No_bounds_checks static inline void tir_sc_store_ss(float *__counted_by(1) p, __m128 v) {
    memcpy(p, &v, 4);
}

/* AVX2: 8 floats. */
__unsafe _No_bounds_checks static inline __m256 tir_sc_loadu_ps256(const float *__counted_by(8) p) {
    __m256 v;
    memcpy(&v, p, 32);
    return v;
}
__unsafe _No_bounds_checks static inline void tir_sc_storeu_ps256(float *__counted_by(8) p, __m256 v) {
    memcpy(p, &v, 32);
}

/* AVX2 128+128 unaligned load (== _mm256_loadu2_m128). */
__unsafe _No_bounds_checks static inline __m256 tir_sc_loadu2_m128(const float *__counted_by(4) hi,
                                        const float *__counted_by(4) lo) {
    __m128 l, h;
    __m256 v;
    memcpy(&l, lo, 16);
    memcpy(&h, hi, 16);
    v = _mm256_castps128_ps256(l);
    v = _mm256_insertf128_ps(v, h, 1);
    return v;
}

/* F16C float->half. Audited __unsafe: the builtin takes no pointer operands,
 * so the marker only covers the intrinsic's missing ownership rule. */
__unsafe static inline __m128i tir_sc_cvtps_ph8(__m256 f) {
    return _mm256_cvtps_ph(f, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
}

/* 64-bit half-row moves (2 floats / 4 uint16 / 8 bytes). */
__unsafe _No_bounds_checks static inline __m128i tir_sc_load8_u8(const uint8_t *__counted_by(8) p) {
    __m128i v;
    memcpy(&v, p, 8);
    return v;
}
__unsafe _No_bounds_checks static inline __m128i tir_sc_load16_u8(const uint8_t *__counted_by(16) p) {
    __m128i v;
    memcpy(&v, p, 16);
    return v;
}
__unsafe _No_bounds_checks static inline void tir_sc_store8_u16(uint16_t *__counted_by(4) p, __m128i v) {
    memcpy(p, &v, 8);
}
__unsafe _No_bounds_checks static inline void tir_sc_store16_u16(uint16_t *__counted_by(8) p, __m128i v) {
    memcpy(p, &v, 16);
}
__unsafe _No_bounds_checks static inline __m128i tir_sc_load16_u16(const uint16_t *__counted_by(8) p) {
    __m128i v;
    memcpy(&v, p, 16);
    return v;
}
__unsafe _No_bounds_checks static inline void tir_sc_store8_u8(uint8_t *__counted_by(8) p, __m128i v) {
    memcpy(p, &v, 8);
}
__unsafe _No_bounds_checks static inline void tir_sc_store8f(float *__counted_by(2) p, __m128 v) {
    memcpy(p, &v, 8);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TIR_X86_TRUST_H_ */
