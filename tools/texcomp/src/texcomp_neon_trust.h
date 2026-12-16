/*
 * TinyEXR texcomp - ARM NEON load/store and reinterpret helpers.
 *
 * Safe C gives the intrinsic declarations no ownership contract, and
 * several arm_neon.h macros expand to unchecked builtins/bit casts, so
 * pointer-taking loads/stores go through constant-size byte copies
 * (lowered to vld1/vst1) and reinterprets through byte copies, exactly
 * like the JPH NEON load/store macros and tir_neon_trust.h.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef TINYEXR_TEXCOMP_NEON_TRUST_H
#define TINYEXR_TEXCOMP_NEON_TRUST_H

#include "safec.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <arm_neon.h>

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe _No_bounds_checks static inline int32x4_t tc_sc_ld_s32x4(const int32_t *__counted_by(4) p) {
    int32x4_t v;
    memcpy(&v, p, 16);
    return v;
}
__unsafe _No_bounds_checks static inline void tc_sc_st_u32x4(uint32_t *__counted_by(4) p, uint32x4_t v) {
    memcpy(p, &v, 16);
}
__unsafe _No_bounds_checks static inline uint64x2_t tc_sc_ld_u64x2(const uint64_t *__counted_by(2) p) {
    uint64x2_t v;
    memcpy(&v, p, 16);
    return v;
}
__unsafe _No_bounds_checks static inline uint8x8_t tc_sc_ld_u8x8(const uint8_t *__counted_by(8) p) {
    uint8x8_t v;
    memcpy(&v, p, 8);
    return v;
}
/* vld4q_u8: load 64 bytes and deinterleave into four vectors. */
static inline uint8x16x4_t tc_sc_ld4_u8(const uint8_t *__counted_by(64) p) {
    uint8_t raw[64], de[4][16];
    uint8x16x4_t r;
    int k, lane;
    __builtin_memcpy(raw, p, 64);
    for (lane = 0; lane < 4; ++lane)
        for (k = 0; k < 16; ++k) de[lane][k] = raw[k * 4 + lane];
    __builtin_memcpy(&r.val[0], de[0], 16);
    __builtin_memcpy(&r.val[1], de[1], 16);
    __builtin_memcpy(&r.val[2], de[2], 16);
    __builtin_memcpy(&r.val[3], de[3], 16);
    return r;
}

/* Reinterprets and half-vector extracts via byte copies (the intrinsic
 * macros spell __builtin_bit_cast, which Safe C has no rules for). */
static inline uint32x4_t tc_sc_reinterp_u32_s32(int32x4_t v) {
    uint32x4_t r;
    __builtin_memcpy(&r, &v, 16);
    return r;
}
static inline int16x8_t tc_sc_reinterp_s16_u16(uint16x8_t v) {
    int16x8_t r;
    __builtin_memcpy(&r, &v, 16);
    return r;
}
static inline uint8x16_t tc_sc_reinterp_u8_u64(uint64x2_t v) {
    uint8x16_t r;
    __builtin_memcpy(&r, &v, 16);
    return r;
}
static inline uint16x4_t tc_sc_vget_low_u16(uint16x8_t v) {
    uint16x4_t r;
    __builtin_memcpy(&r, &v, 8);
    return r;
}
static inline uint16x4_t tc_sc_vget_high_u16(uint16x8_t v) {
    uint16x4_t r;
    uint8_t raw[16];
    __builtin_memcpy(raw, &v, 16);
    __builtin_memcpy(&r, raw + 8, 8);
    return r;
}
static inline int16x4_t tc_sc_vget_low_s16(int16x8_t v) {
    int16x4_t r;
    __builtin_memcpy(&r, &v, 8);
    return r;
}
static inline int16x4_t tc_sc_vget_high_s16(int16x8_t v) {
    int16x4_t r;
    uint8_t raw[16];
    __builtin_memcpy(raw, &v, 16);
    __builtin_memcpy(&r, raw + 8, 8);
    return r;
}
/* __builtin_neon_vcntq_v is unimplemented in Safe C 0.4.6's ClangIR
 * pass; spell the per-byte popcount with SWAR bit tricks. */
static inline uint8x16_t tc_sc_vcntq_u8(uint8x16_t v) {
    uint8_t t[16];
    uint8x16_t r;
    int k;
    __builtin_memcpy(t, &v, 16);
    for (k = 0; k < 16; ++k) {
        uint8_t x = t[k];
        x = (uint8_t)(x - ((x >> 1) & 0x55u));
        x = (uint8_t)((x & 0x33u) + ((x >> 2) & 0x33u));
        t[k] = (uint8_t)((x + (x >> 4)) & 0x0fu);
    }
    __builtin_memcpy(&r, t, 16);
    return r;
}
static inline uint16x8_t tc_sc_vshrq_n_u16_6(uint16x8_t v) {
    __unsafe { return vshrq_n_u16(v, 6); }
}
static inline uint64_t tc_sc_vgetq_lane_u64(uint64x2_t v, int lane) {
    uint64_t t[2];
    __builtin_memcpy(t, &v, 16);
    return t[lane];
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_TEXCOMP_NEON_TRUST_H */
