/*
 * TinyEXR - ARM NEON load/store and lane helpers (plain-C boundary module).
 *
 * Compiled as ordinary C (outside the Safe C ratchet). The checked kernels
 * call these declarations from exr_neon_trust.h.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "exr_internal.h"

#if defined(EXR_NEON)
#include <arm_neon.h>

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif
/* MOVED_PLACEHOLDER */
/* Moved from src/exr_neon_trust.h. */
float32x4_t exr_sc_ld_f32x4(const float *__counted_by(4) p) {
    float32x4_t v;
    memcpy(&v, p, 16);
    return v;
}

void exr_sc_st_f32x4(float *__counted_by(4) p, float32x4_t v) {
    memcpy(p, &v, 16);
}

uint16x8_t exr_sc_ld_u16x8(const uint16_t *__counted_by(8) p) {
    uint16x8_t v;
    memcpy(&v, p, 16);
    return v;
}

void exr_sc_st_u16x8(uint16_t *__counted_by(8) p, uint16x8_t v) {
    memcpy(p, &v, 16);
}

uint16x4_t exr_sc_ld_u16x4(const uint16_t *__counted_by(4) p) {
    uint16x4_t v;
    memcpy(&v, p, 8);
    return v;
}

void exr_sc_st_u16x4(uint16_t *__counted_by(4) p, uint16x4_t v) {
    memcpy(p, &v, 8);
}

uint8x16_t exr_sc_ld_u8x16(const uint8_t *__counted_by(16) p) {
    uint8x16_t v;
    memcpy(&v, p, 16);
    return v;
}

void exr_sc_st_u8x16(uint8_t *__counted_by(16) p, uint8x16_t v) {
    memcpy(p, &v, 16);
}

uint8x8_t exr_sc_ld_u8x8(const uint8_t *__counted_by(8) p) {
    uint8x8_t v;
    memcpy(&v, p, 8);
    return v;
}

void exr_sc_st_u8x8(uint8_t *__counted_by(8) p, uint8x8_t v) {
    memcpy(p, &v, 8);
}

void exr_sc_st2_u8x16(uint8_t *__counted_by(32) p, uint8x16x2_t v) {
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

float exr_sc_vgetq_lane_f32(float32x4_t v, int lane) {
    {
        switch (lane) {
            case 0: return vgetq_lane_f32(v, 0);
            case 1: return vgetq_lane_f32(v, 1);
            case 2: return vgetq_lane_f32(v, 2);
            default: return vgetq_lane_f32(v, 3);
        }
    }
}

uint16_t exr_sc_vget_lane_u16(uint16x4_t v, int lane) {
    {
        switch (lane) {
            case 0: return vget_lane_u16(v, 0);
            case 1: return vget_lane_u16(v, 1);
            case 2: return vget_lane_u16(v, 2);
            default: return vget_lane_u16(v, 3);
        }
    }
}

uint8_t exr_sc_vget_lane_u8(uint8x8_t v, int lane) {
    {
        switch (lane) {
            case 0: return vget_lane_u8(v, 0);
            case 1: return vget_lane_u8(v, 1);
            case 2: return vget_lane_u8(v, 2);
            default: return vget_lane_u8(v, 3);
        }
    }
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
#endif /* EXR_NEON */
