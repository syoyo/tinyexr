/*
 * TinyEXR - ARM NEON load/store and lane helpers (exr_simd_neon.c,
 * exr_util_simd_neon.c).
 *
 * Safe C gives the intrinsic declarations no ownership contract, and
 * several arm_neon.h macros expand to unchecked builtins/bit casts, so
 * the pointer-taking loads/stores go through constant-size byte copies
 * (lowered to vld1/vst1) and the lane/reinterpret intrinsics through
 * small audited helpers, mirroring tir_neon_trust.h.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_NEON_TRUST_H
#define TINYEXR_EXR_NEON_TRUST_H

#include "safec.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <arm_neon.h>

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe _No_bounds_checks static inline float32x4_t exr_sc_ld_f32x4(const float *__counted_by(4) p) {
    float32x4_t v;
    memcpy(&v, p, 16);
    return v;
}
__unsafe _No_bounds_checks static inline void exr_sc_st_f32x4(float *__counted_by(4) p, float32x4_t v) {
    memcpy(p, &v, 16);
}
__unsafe _No_bounds_checks static inline uint16x8_t exr_sc_ld_u16x8(const uint16_t *__counted_by(8) p) {
    uint16x8_t v;
    memcpy(&v, p, 16);
    return v;
}
__unsafe _No_bounds_checks static inline void exr_sc_st_u16x8(uint16_t *__counted_by(8) p, uint16x8_t v) {
    memcpy(p, &v, 16);
}
__unsafe _No_bounds_checks static inline uint16x4_t exr_sc_ld_u16x4(const uint16_t *__counted_by(4) p) {
    uint16x4_t v;
    memcpy(&v, p, 8);
    return v;
}
__unsafe _No_bounds_checks static inline void exr_sc_st_u16x4(uint16_t *__counted_by(4) p, uint16x4_t v) {
    memcpy(p, &v, 8);
}
__unsafe _No_bounds_checks static inline uint8x16_t exr_sc_ld_u8x16(const uint8_t *__counted_by(16) p) {
    uint8x16_t v;
    memcpy(&v, p, 16);
    return v;
}
__unsafe _No_bounds_checks static inline void exr_sc_st_u8x16(uint8_t *__counted_by(16) p, uint8x16_t v) {
    memcpy(p, &v, 16);
}
__unsafe _No_bounds_checks static inline uint8x8_t exr_sc_ld_u8x8(const uint8_t *__counted_by(8) p) {
    uint8x8_t v;
    memcpy(&v, p, 8);
    return v;
}
__unsafe _No_bounds_checks static inline void exr_sc_st_u8x8(uint8_t *__counted_by(8) p, uint8x8_t v) {
    memcpy(p, &v, 8);
}
/* vst2q_u8: interleaving store of two 16-byte vectors (32 bytes). */
__unsafe _No_bounds_checks static inline void exr_sc_st2_u8x16(uint8_t *__counted_by(32) p, uint8x16x2_t v) {
    uint8_t tmp[32];
    uint8_t a[16], b[16];
    int k;
    memcpy(a, &v.val[0], 16);
    memcpy(b, &v.val[1], 16);
    for (k = 0; k < 16; ++k) {
        tmp[2 * k] = a[k];
        tmp[2 * k + 1] = b[k];
    }
    memcpy(p, tmp, 32);
}

/* Lane extracts/inserts and reinterprets spell __builtin_bit_cast in
 * clang's arm_neon.h, which Safe C has no rules for in checked code. */
static inline float exr_sc_vgetq_lane_f32(float32x4_t v, int lane) {
    __unsafe {
        switch (lane) {
            case 0: return vgetq_lane_f32(v, 0);
            case 1: return vgetq_lane_f32(v, 1);
            case 2: return vgetq_lane_f32(v, 2);
            default: return vgetq_lane_f32(v, 3);
        }
    }
}
static inline uint16_t exr_sc_vget_lane_u16(uint16x4_t v, int lane) {
    __unsafe {
        switch (lane) {
            case 0: return vget_lane_u16(v, 0);
            case 1: return vget_lane_u16(v, 1);
            case 2: return vget_lane_u16(v, 2);
            default: return vget_lane_u16(v, 3);
        }
    }
}
static inline uint8_t exr_sc_vget_lane_u8(uint8x8_t v, int lane) {
    __unsafe {
        switch (lane) {
            case 0: return vget_lane_u8(v, 0);
            case 1: return vget_lane_u8(v, 1);
            case 2: return vget_lane_u8(v, 2);
            default: return vget_lane_u8(v, 3);
        }
    }
}
static inline uint8x16_t exr_sc_vsetq_lane_u8(uint8_t x, uint8x16_t v) {
    uint8_t t[16];
    __builtin_memcpy(t, &v, 16);
    t[0] = x;
    __builtin_memcpy(&v, t, 16);
    return v;
}
static inline float16x4_t exr_sc_vreinterpret_f16_u16(uint16x4_t v) {
    return vreinterpret_f16_u16(v);
}
static inline uint16x4_t exr_sc_vreinterpret_u16_f16(float16x4_t v) {
    return vreinterpret_u16_f16(v);
}
static inline float32x4_t exr_sc_vcvt_f32_f16(float16x4_t v) {
    return vcvt_f32_f16(v);
}
static inline float16x4_t exr_sc_vcvt_f16_f32(float32x4_t v) {
    return vcvt_f16_f32(v);
}
static inline uint8x16_t exr_sc_vextq_u8(uint8x16_t a, uint8x16_t b, int n) {
    /* __builtin_neon_vextq_v is unimplemented in Safe C's ClangIR pass;
     * spell the extract with byte copies (same instructions via the
     * compiler's recognizer or a short scalar shuffle). */
    uint8_t av[16], bv[16], rv[16];
    uint8x16_t r;
    int k;
    __builtin_memcpy(av, &a, 16);
    __builtin_memcpy(bv, &b, 16);
    for (k = 0; k < 16; ++k) rv[k] = (n + k < 16) ? av[n + k] : bv[n + k - 16];
    __builtin_memcpy(&r, rv, 16);
    return r;
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_EXR_NEON_TRUST_H */
