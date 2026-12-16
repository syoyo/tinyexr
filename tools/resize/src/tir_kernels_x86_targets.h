/*
 * tir - x86 SIMD kernel target declarations (tir_kernels_x86.c).
 *
 * Safe C rejects a target attribute on a checked definition, so the ISA is
 * declared here (legacy, no Safe C rules) and inherited by the checked
 * definitions. The bounds match the definitions and the tir_kernels types.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TIR_KERNELS_X86_TARGETS_H_
#define TIR_KERNELS_X86_TARGETS_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __SAFE_C__
#pragma clang safe_c legacy
#endif

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

TIR_TGT("sse2")
static void v_mul_sse2(float *__counted_by(n) dst, const float *__counted_by(n) src,
                        float w, size_t n);
TIR_TGT("sse2")
static void v_fma_sse2(float *__counted_by(n) dst, const float *__counted_by(n) src,
                        float w, size_t n);
TIR_TGT("sse2")
static void v_fma4_sse2(float *__counted_by(n) dst, const float *__counted_by(n) r0,
                        const float *__counted_by(n) r1,
                        const float *__counted_by(n) r2,
                        const float *__counted_by(n) r3, float wa,
                        float wb, float wc, float wd, size_t n);
TIR_TGT("sse2")
static void h_dot1_sse2(float *__counted_by((size_t)x1 * (size_t)ch) dst,
                        const float *__unsafe_indexable src,
                        const int32_t *__counted_by(x1) start,
                        const int32_t *__counted_by(x1) count,
                        const float *__counted_by((size_t)x1 * (size_t)padded) w,
                        int padded, int x0, int x1, int ch);
TIR_TGT("sse2")
static void h_dot4_sse2(float *__counted_by((size_t)x1 * (size_t)ch) dst,
                        const float *__unsafe_indexable src,
                        const int32_t *__counted_by(x1) start,
                        const int32_t *__counted_by(x1) count,
                        const float *__counted_by((size_t)x1 * (size_t)padded) w,
                        int padded, int x0, int x1, int ch);
TIR_TGT("sse2")
static void h_dot2_sse2(float *__counted_by((size_t)x1 * (size_t)ch) dst,
                        const float *__unsafe_indexable src,
                        const int32_t *__counted_by(x1) start,
                        const int32_t *__counted_by(x1) count,
                        const float *__counted_by((size_t)x1 * (size_t)padded) w,
                        int padded, int x0, int x1, int ch);
TIR_TGT("sse2")
static void h_dot3_sse2(float *__counted_by((size_t)x1 * (size_t)ch) dst,
                        const float *__unsafe_indexable src,
                        const int32_t *__counted_by(x1) start,
                        const int32_t *__counted_by(x1) count,
                        const float *__counted_by((size_t)x1 * (size_t)padded) w,
                        int padded, int x0, int x1, int ch);
TIR_TGT("sse2")
static void minmax_combine_sse2(float *__counted_by(n) mn, float *__counted_by(n) mx,
                                const float *__counted_by(n) rmn,
                                const float *__counted_by(n) rmx, size_t n);
TIR_TGT("sse2")
static void antiring_apply_sse2(float *__counted_by(n) dst, const float *__counted_by(n) mn,
                                const float *__counted_by(n) mx,
                                float s, size_t n);
TIR_TGT("sse2")
static void clamp_range_sse2(float *__counted_by(n) dst, float lo, float hi, size_t n);
TIR_TGT("sse2")
static void normalize3_sse2(float *__counted_by(3 * npix) xyz,
                           float *_Nullable __counted_by(npix) len_out_or_null,
                           size_t npix);
TIR_TGT("sse2")
static void premult4_sse2(float *__counted_by(4 * npix) rgba, size_t npix);
TIR_TGT("sse2")
static void unpremult4_sse2(float *__counted_by(4 * npix) rgba, size_t npix);
TIR_TGT("sse2")
static void h_minmax_sse2(float *__counted_by((size_t)x1 * (size_t)ch) mn,
                          float *__counted_by((size_t)x1 * (size_t)ch) mx,
                          const float *__unsafe_indexable src,
                          const int32_t *__counted_by(x1) start,
                          const int32_t *__counted_by(x1) count, int x0,
                          int x1, int ch);
TIR_TGT("sse4.1")
static void u8_to_f32_sse41(float *__counted_by(n) dst,
                        const uint8_t *__counted_by(n) src, size_t n);
TIR_TGT("sse4.1")
static void u16_to_f32_sse41(float *__counted_by(n) dst,
                        const uint16_t *__counted_by(n) src, size_t n);
TIR_TGT("sse4.1")
static void f32_to_u8_sse41(uint8_t *__counted_by(n) dst,
                        const float *__counted_by(n) src, size_t n);
TIR_TGT("sse4.1")
static void f32_to_u16_sse41(uint16_t *__counted_by(n) dst,
                        const float *__counted_by(n) src, size_t n);
TIR_TGT(TIR_AVX2)
static void v_mul_avx2(float *__counted_by(n) dst, const float *__counted_by(n) src,
                        float w, size_t n);
TIR_TGT(TIR_AVX2)
static void v_fma_avx2(float *__counted_by(n) dst, const float *__counted_by(n) src,
                        float w, size_t n);
TIR_TGT(TIR_AVX2)
static void v_fma4_avx2(float *__counted_by(n) dst, const float *__counted_by(n) r0,
                        const float *__counted_by(n) r1,
                        const float *__counted_by(n) r2,
                        const float *__counted_by(n) r3, float wa,
                        float wb, float wc, float wd, size_t n);
TIR_TGT(TIR_AVX2)
static void h_dot1_avx2(float *__counted_by((size_t)x1 * (size_t)ch) dst,
                        const float *__unsafe_indexable src,
                        const int32_t *__counted_by(x1) start,
                        const int32_t *__counted_by(x1) count,
                        const float *__counted_by((size_t)x1 * (size_t)padded) w,
                        int padded, int x0, int x1, int ch);
TIR_TGT(TIR_AVX2)
static void h_dot2_avx2(float *__counted_by((size_t)x1 * (size_t)ch) dst,
                        const float *__unsafe_indexable src,
                        const int32_t *__counted_by(x1) start,
                        const int32_t *__counted_by(x1) count,
                        const float *__counted_by((size_t)x1 * (size_t)padded) w,
                        int padded, int x0, int x1, int ch);
TIR_TGT(TIR_AVX2)
static void h_dot3_avx2(float *__counted_by((size_t)x1 * (size_t)ch) dst,
                        const float *__unsafe_indexable src,
                        const int32_t *__counted_by(x1) start,
                        const int32_t *__counted_by(x1) count,
                        const float *__counted_by((size_t)x1 * (size_t)padded) w,
                        int padded, int x0, int x1, int ch);
TIR_TGT(TIR_AVX2)
static void h_dot4_avx2(float *__counted_by((size_t)x1 * (size_t)ch) dst,
                        const float *__unsafe_indexable src,
                        const int32_t *__counted_by(x1) start,
                        const int32_t *__counted_by(x1) count,
                        const float *__counted_by((size_t)x1 * (size_t)padded) w,
                        int padded, int x0, int x1, int ch);
TIR_TGT(TIR_AVX2)
static void minmax_combine_avx2(float *__counted_by(n) mn, float *__counted_by(n) mx,
                                const float *__counted_by(n) rmn,
                                const float *__counted_by(n) rmx, size_t n);
TIR_TGT(TIR_AVX2)
static void antiring_apply_avx2(float *__counted_by(n) dst, const float *__counted_by(n) mn,
                                const float *__counted_by(n) mx,
                                float s, size_t n);
TIR_TGT(TIR_AVX2)
static void clamp_range_avx2(float *__counted_by(n) dst, float lo, float hi, size_t n);
TIR_TGT(TIR_AVX2)
static void f16_to_f32_f16c(float *__counted_by(n) dst,
                        const uint16_t *__counted_by(n) src, size_t n);
TIR_TGT(TIR_AVX2)
static void f32_to_f16_f16c(uint16_t *__counted_by(n) dst,
                        const float *__counted_by(n) src, size_t n);
TIR_TGT(TIR_AVX2)
static void u8_to_f32_avx2(float *__counted_by(n) dst,
                        const uint8_t *__counted_by(n) src, size_t n);
TIR_TGT(TIR_AVX2)
static void u16_to_f32_avx2(float *__counted_by(n) dst,
                        const uint16_t *__counted_by(n) src, size_t n);

/* ---- load/store helpers defined in tir_x86_trust.h ---------------------- */

TIR_TGT("sse2") static inline __m128
tir_sc_loadu_ps(const float *__counted_by(4) p);
TIR_TGT("sse2") static inline void tir_sc_storeu_ps(float *__counted_by(4) p,
                                                    __m128 v);
TIR_TGT("sse2") static inline void tir_sc_store_ss(float *__counted_by(1) p,
                                                   __m128 v);
TIR_TGT("avx2") static inline __m256
tir_sc_loadu_ps256(const float *__counted_by(8) p);
TIR_TGT("avx2") static inline void
tir_sc_storeu_ps256(float *__counted_by(8) p, __m256 v);
TIR_TGT("sse2") static inline __m128i
tir_sc_load8_u8(const uint8_t *__counted_by(8) p);
TIR_TGT("sse2") static inline __m128i
tir_sc_load16_u8(const uint8_t *__counted_by(16) p);
TIR_TGT("avx2") static inline __m256
tir_sc_loadu2_m128(const float *__counted_by(4) hi,
                   const float *__counted_by(4) lo);
TIR_TGT("avx2,f16c") static inline __m128i tir_sc_cvtps_ph8(__m256 f);
TIR_TGT("sse2") static inline __m128i
tir_sc_load16_u16(const uint16_t *__counted_by(8) p);
TIR_TGT("sse2") static inline void
tir_sc_store8_u8(uint8_t *__counted_by(8) p, __m128i v);
TIR_TGT("sse2") static inline void
tir_sc_store8_u16(uint16_t *__counted_by(4) p, __m128i v);
TIR_TGT("sse2") static inline void
tir_sc_store16_u16(uint16_t *__counted_by(8) p, __m128i v);
TIR_TGT("sse2") static inline void tir_sc_store8f(float *__counted_by(2) p,
                                                  __m128 v);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TIR_KERNELS_X86_TARGETS_H_ */
