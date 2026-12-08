/*
 * TinyEXR util x86 kernel target declarations.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_UTIL_X86_TARGETS_H_
#define TINYEXR_EXR_UTIL_X86_TARGETS_H_

/* Safe C rejects target on a checked definition. Inherit the ISA from these
 * declarations. All kernel bodies are compiled with their Safe C contracts. */
#ifdef __SAFE_C__
#pragma clang safe_c legacy
#endif

EXR_TARGET("sse2") static inline __m128 util_load_f32x4(const float *p);
EXR_TARGET("sse2") static inline void util_store_f32x4(float *p, __m128 v);
EXR_TARGET("avx2") static inline __m256 util_load_f32x8(const float *p);
EXR_TARGET("avx2") static inline void util_store_f32x8(float *p, __m256 v);
EXR_TARGET("sse2") static inline __m128i util_load_u16x4(const uint16_t *p);
EXR_TARGET("sse2") static inline void util_store_u16x4(uint16_t *p, __m128i v);

EXR_TARGET("sse4.1")
void exr_u8_to_f32_sse41(float *dst, const uint8_t *src, size_t n, float scale);
EXR_TARGET("sse4.1")
void exr_u16_to_f32_sse41(float *dst, const uint16_t *src, size_t n,
                          float scale);
EXR_TARGET("sse4.1")
void exr_f32_to_u8_sse41(uint8_t *dst, const float *src, size_t n, float scale);
EXR_TARGET("sse4.1")
void exr_f32_to_u16_sse41(uint16_t *dst, const float *src, size_t n,
                          float scale);
EXR_TARGET("avx2")
void exr_axpy_avx2(float *acc, const float *x, float w, size_t n);
EXR_TARGET("avx2")
void exr_mat3_avx2(float *dst, const float *src, size_t px, int ch,
                   const float *m);

#endif /* TINYEXR_EXR_UTIL_X86_TARGETS_H_ */
