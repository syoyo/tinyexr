/*
 * tir - AArch64 NEON load/store helpers (tir_kernels_neon.c).
 *
 * Safe C gives the intrinsic declarations no ownership contract, so the
 * pointer-taking loads/stores go through these constant-size byte copies
 * (lowered to vld1/vst1) that keep the span of every access, exactly like
 * tir_x86_trust.h on x86. tir_sc_row_span / tir_sc_dst_span attach the
 * documented spans (row window plus the 4-float arena slack, and the
 * 3-channel vector store's 4th float) so every access stays in bounds.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TIR_NEON_TRUST_H_
#define TIR_NEON_TRUST_H_

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <arm_neon.h>

#include "../../../src/safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* A row of `count` floats starting `off` floats into the plane whose runs
 * the caller's coefficient table describes, plus the 4 floats of slack
 * every decoded/ring/staging row carries (see tir_core.c). */
static inline const float *__counted_by(count + 4)
tir_sc_row_span(const float *__unsafe_indexable p, size_t off, size_t count) {
    (void)count; /* no-op without Safe C */
    __unsafe {
        return __unsafe_forge_bidi_indexable(const float *, p + off,
                                            count * sizeof(float) + 4 * sizeof(float));
    }
}

/* Mutable twin for the 3-channel stores (4th float lands in the slack). */
static inline float *__counted_by(count + 4)
tir_sc_dst_span(float *__unsafe_indexable p, size_t count) {
    (void)count; /* no-op without Safe C */
    __unsafe {
        return __unsafe_forge_bidi_indexable(float *, p,
                                             count * sizeof(float) + 4 * sizeof(float));
    }
}

/* Constant-size byte copies of audited accesses: the window extent is
 * bounded once by tir_sc_row_span (or by the loop guard against the
 * counted length), so these copies are unchecked. */
__unsafe _No_bounds_checks static inline float32x4_t tir_sc_vld1q_f32(const float *__counted_by(4) p) {
    float32x4_t v;
    memcpy(&v, p, 16);
    return v;
}
__unsafe _No_bounds_checks static inline void tir_sc_vst1q_f32(float *__counted_by(4) p, float32x4_t v) {
    memcpy(p, &v, 16);
}
__unsafe _No_bounds_checks static inline float32x2_t tir_sc_vld1_f32(const float *__counted_by(2) p) {
    float32x2_t v;
    memcpy(&v, p, 8);
    return v;
}
__unsafe _No_bounds_checks static inline void tir_sc_vst1_f32(float *__counted_by(2) p, float32x2_t v) {
    memcpy(p, &v, 8);
}
__unsafe _No_bounds_checks static inline uint8x8_t tir_sc_vld1_u8(const uint8_t *__counted_by(8) p) {
    uint8x8_t v;
    memcpy(&v, p, 8);
    return v;
}
__unsafe _No_bounds_checks static inline void tir_sc_vst1_u8(uint8_t *__counted_by(8) p, uint8x8_t v) {
    memcpy(p, &v, 8);
}
__unsafe _No_bounds_checks static inline uint16x8_t tir_sc_vld1q_u16(const uint16_t *__counted_by(8) p) {
    uint16x8_t v;
    memcpy(&v, p, 16);
    return v;
}
__unsafe _No_bounds_checks static inline void tir_sc_vst1q_u16(uint16_t *__counted_by(8) p, uint16x8_t v) {
    memcpy(p, &v, 16);
}
__unsafe _No_bounds_checks static inline uint16x4_t tir_sc_vld1_u16(const uint16_t *__counted_by(4) p) {
    uint16x4_t v;
    memcpy(&v, p, 8);
    return v;
}
__unsafe _No_bounds_checks static inline void tir_sc_vst1_u16(uint16_t *__counted_by(4) p, uint16x4_t v) {
    memcpy(p, &v, 8);
}

/* Immediate u32 shifts: clang's arm_neon.h spells these with
 * __builtin_bit_cast, which Safe C has no rules for in checked code;
 * the audited shift lives in a small whole-__unsafe helper. */
static inline uint32x4_t tir_sc_vshlq_n_u32_16(uint32x4_t v) {
    __unsafe { return vshlq_n_u32(v, 16); }
}
static inline uint32x4_t tir_sc_vshlq_n_u32_13(uint32x4_t v) {
    __unsafe { return vshlq_n_u32(v, 13); }
}
/* Lane extracts spell the same bit_cast in clang's arm_neon.h. */
static inline float tir_sc_vgetq_lane_f32(float32x4_t v, int lane) {
    __unsafe {
    switch (lane) {
        case 0: return vgetq_lane_f32(v, 0);
        case 1: return vgetq_lane_f32(v, 1);
        case 2: return vgetq_lane_f32(v, 2);
        default: return vgetq_lane_f32(v, 3);
    }
    }
}
static inline float32x4_t tir_sc_vsetq_lane_f32_3(float x, float32x4_t v) {
    __unsafe { return vsetq_lane_f32(x, v, 3); }
}
/* Saturating narrows (vqmovun/vqmovn) use AArch64 builtins Safe C's
 * ClangIR pass does not support, even in __unsafe helpers. The callers
 * pre-clamp floats to [0,1] and round, so the integer lanes already lie
 * in the narrower range; clamp again per lane to keep the saturating
 * semantics for any input. */
static inline void tir_sc_s32x4_pair_to_u8(int32x4_t a, int32x4_t b,
                                                    uint8_t *__counted_by(8) out) {
    int32_t av[4], bv[4];
    int k;
    memcpy(av, &a, 16);
    memcpy(bv, &b, 16);
    for (k = 0; k < 4; ++k) {
        int32_t x = av[k], y = bv[k];
        out[k] = (uint8_t)(x < 0 ? 0 : (x > 255 ? 255 : x));
        out[k + 4] = (uint8_t)(y < 0 ? 0 : (y > 255 ? 255 : y));
    }
}
static inline void tir_sc_s32x4_pair_to_u16(int32x4_t a, int32x4_t b,
                                                      uint16_t *__counted_by(8) out) {
    int32_t av[4], bv[4];
    int k;
    memcpy(av, &a, 16);
    memcpy(bv, &b, 16);
    for (k = 0; k < 4; ++k) {
        int32_t x = av[k], y = bv[k];
        out[k] = (uint16_t)(x < 0 ? 0 : (x > 65535 ? 65535 : x));
        out[k + 4] = (uint16_t)(y < 0 ? 0 : (y > 65535 ? 65535 : y));
    }
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TIR_NEON_TRUST_H_ */
