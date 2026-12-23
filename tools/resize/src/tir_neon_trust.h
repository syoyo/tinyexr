/*
 * tir - AArch64 NEON load/store helper declarations (tir_kernels_neon.c).
 *
 * The pointer-taking loads/stores, immediate shifts, lane extracts and
 * saturating narrows live in tir_neon_platform.c (plain C), outside the
 * strict Safe C ratchet. These declarations carry the counted spans.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TIR_NEON_TRUST_H_
#define TIR_NEON_TRUST_H_

#include <stddef.h>
#include <stdint.h>

#include <arm_neon.h>

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

float32x4_t tir_sc_vld1q_f32(const float *__counted_by(4) p);
void tir_sc_vst1q_f32(float *__counted_by(4) p, float32x4_t v);
float32x2_t tir_sc_vld1_f32(const float *__counted_by(2) p);
void tir_sc_vst1_f32(float *__counted_by(2) p, float32x2_t v);
uint8x8_t tir_sc_vld1_u8(const uint8_t *__counted_by(8) p);
void tir_sc_vst1_u8(uint8_t *__counted_by(8) p, uint8x8_t v);
uint16x8_t tir_sc_vld1q_u16(const uint16_t *__counted_by(8) p);
void tir_sc_vst1q_u16(uint16_t *__counted_by(8) p, uint16x8_t v);
uint16x4_t tir_sc_vld1_u16(const uint16_t *__counted_by(4) p);
void tir_sc_vst1_u16(uint16_t *__counted_by(4) p, uint16x4_t v);

uint32x4_t tir_sc_vshlq_n_u32_16(uint32x4_t v);
uint32x4_t tir_sc_vshlq_n_u32_13(uint32x4_t v);
float tir_sc_vgetq_lane_f32(float32x4_t v, int lane);
float32x4_t tir_sc_vsetq_lane_f32_3(float x, float32x4_t v);
void tir_sc_s32x4_pair_to_u8(int32x4_t a, int32x4_t b,
                             uint8_t *__counted_by(8) out);
void tir_sc_s32x4_pair_to_u16(int32x4_t a, int32x4_t b,
                              uint16_t *__counted_by(8) out);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TIR_NEON_TRUST_H_ */
