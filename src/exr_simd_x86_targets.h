/*
 * TinyEXR x86 SIMD kernel target declarations (exr_simd_x86.c).
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_SIMD_X86_TARGETS_H_
#define TINYEXR_EXR_SIMD_X86_TARGETS_H_

/* Safe C rejects target on a checked definition. Inherit the ISA from these
 * declarations. All kernel bodies are compiled with their Safe C contracts. */
#ifdef __SAFE_C__
#pragma clang safe_c legacy
#endif

EXR_TARGET("sse2") static inline __m128i sx_load_u8x16(const uint8_t *p);
EXR_TARGET("sse2") static inline void sx_store_u8x16(uint8_t *p, __m128i v);
EXR_TARGET("avx2") static inline __m256i sx_load_u8x32(const uint8_t *p);
EXR_TARGET("avx2") static inline void sx_store_u8x32(uint8_t *p, __m256i v);
EXR_TARGET("sse2") static inline void sx_store_u32x4(uint32_t *p, __m128i v);
EXR_TARGET("avx2") static inline void sx_store_u32x8(uint32_t *p, __m256i v);
EXR_TARGET("sse2") static inline __m128i sx_load_u16x8(const uint16_t *p);
EXR_TARGET("sse2") static inline void sx_store_u16x8(uint16_t *p, __m128i v);
EXR_TARGET("avx2") static inline __m256 sx_load_f32x8(const float *p);
EXR_TARGET("avx2") static inline void sx_store_f32x8(float *p, __m256 v);

EXR_TARGET("avx2,f16c") static inline __m128i sx_cvtps_ph8(__m256 f);
EXR_TARGET("avx2,f16c") static inline __m128i sx_cvtps_ph4(__m128 f);

EXR_TARGET("sse2")
void exr_interleave_sse2(const uint8_t *src, uint8_t *dst, size_t n);
EXR_TARGET("sse2")
void exr_predictor_decode_sse2(uint8_t *p, size_t n);
EXR_TARGET("sse2")
void exr_predictor_encode_sse2(uint8_t *p, size_t n);
EXR_TARGET("sse2")
void exr_zx_join16_sse2(uint8_t *dst, const uint8_t *p0, const uint8_t *p1,
                        size_t count, int delta);
EXR_TARGET("sse2")
void exr_zx_join32_sse2(uint8_t *dst, const uint8_t *p0, const uint8_t *p1,
                        const uint8_t *p2, const uint8_t *p3, size_t count,
                        int delta);
EXR_TARGET("sse4.1")
void exr_fpnge_lookup_sse41(const exr_fpnge_table *t, const uint8_t *src,
                            size_t count, uint8_t *nb, uint8_t *blo,
                            uint8_t *bhi);
EXR_TARGET("avx2")
void exr_fpnge_lookup_avx2(const exr_fpnge_table *t, const uint8_t *src,
                           size_t count, uint8_t *nb, uint8_t *blo,
                           uint8_t *bhi);
EXR_TARGET("sse4.1")
size_t exr_fpnge_pack16_sse41(const uint8_t *nb, const uint8_t *blo,
                              const uint8_t *bhi, size_t count,
                              uint32_t *combined, uint32_t *cnb);
EXR_TARGET("avx2")
size_t exr_fpnge_pack16_avx2(const uint8_t *nb, const uint8_t *blo,
                             const uint8_t *bhi, size_t count,
                             uint32_t *combined, uint32_t *cnb);
EXR_TARGET("avx2")
void exr_interleave_avx2(const uint8_t *src, uint8_t *dst, size_t n);
EXR_TARGET("avx2")
uint32_t exr_adler32_avx2(const uint8_t *p, size_t n, uint32_t adler);
EXR_TARGET("avx2,f16c")
void exr_half_to_float_f16c(const uint16_t *src, float *dst, size_t count);
EXR_TARGET("avx2,f16c")
void exr_float_to_half_f16c(const float *src, uint16_t *dst, size_t count);

#endif /* TINYEXR_EXR_SIMD_X86_TARGETS_H_ */
