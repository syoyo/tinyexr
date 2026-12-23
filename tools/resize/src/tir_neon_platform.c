/*
 * tir - AArch64 NEON platform helpers (plain C).
 *
 * Safe C 0.5.25 gives arm_neon.h pointer-taking intrinsics and several
 * builtin bit-cast macros no ownership contract, so those primitives live
 * here, outside the strict ratchet, like the x86 platform helpers.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stddef.h>
#include <stdint.h>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#include <string.h>

float32x4_t tir_sc_vld1q_f32(const float *p) {
    float32x4_t v;
    memcpy(&v, p, 16);
    return v;
}
void tir_sc_vst1q_f32(float *p, float32x4_t v) { memcpy(p, &v, 16); }
float32x2_t tir_sc_vld1_f32(const float *p) {
    float32x2_t v;
    memcpy(&v, p, 8);
    return v;
}
void tir_sc_vst1_f32(float *p, float32x2_t v) { memcpy(p, &v, 8); }
uint8x8_t tir_sc_vld1_u8(const uint8_t *p) {
    uint8x8_t v;
    memcpy(&v, p, 8);
    return v;
}
void tir_sc_vst1_u8(uint8_t *p, uint8x8_t v) { memcpy(p, &v, 8); }
uint16x8_t tir_sc_vld1q_u16(const uint16_t *p) {
    uint16x8_t v;
    memcpy(&v, p, 16);
    return v;
}
void tir_sc_vst1q_u16(uint16_t *p, uint16x8_t v) { memcpy(p, &v, 16); }
uint16x4_t tir_sc_vld1_u16(const uint16_t *p) {
    uint16x4_t v;
    memcpy(&v, p, 8);
    return v;
}
void tir_sc_vst1_u16(uint16_t *p, uint16x4_t v) { memcpy(p, &v, 8); }

uint32x4_t tir_sc_vshlq_n_u32_16(uint32x4_t v) { return vshlq_n_u32(v, 16); }
uint32x4_t tir_sc_vshlq_n_u32_13(uint32x4_t v) { return vshlq_n_u32(v, 13); }

float tir_sc_vgetq_lane_f32(float32x4_t v, int lane) {
    switch (lane) {
        case 0: return vgetq_lane_f32(v, 0);
        case 1: return vgetq_lane_f32(v, 1);
        case 2: return vgetq_lane_f32(v, 2);
        default: return vgetq_lane_f32(v, 3);
    }
}
float32x4_t tir_sc_vsetq_lane_f32_3(float x, float32x4_t v) {
    return vsetq_lane_f32(x, v, 3);
}

void tir_sc_s32x4_pair_to_u8(int32x4_t a, int32x4_t b, uint8_t *out) {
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
void tir_sc_s32x4_pair_to_u16(int32x4_t a, int32x4_t b, uint16_t *out) {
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
#endif
