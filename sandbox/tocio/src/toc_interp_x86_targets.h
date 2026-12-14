/*
 * tocio - x86 SIMD interpreter kernel target declarations
 * (toc_interp_simd_x86.c).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_INTERP_X86_TARGETS_H_
#define TOCIO_INTERP_X86_TARGETS_H_

/* Safe C rejects target on a checked definition. Inherit the ISA from these
 * declarations. All kernel bodies are compiled with their Safe C contracts. */
#ifdef __SAFE_C__
#pragma clang safe_c legacy
#endif

TOC_TARGET("avx2") static inline __m256 tx_load_f32x8(const float *p);
TOC_TARGET("avx2") static inline void tx_store_f32x8(float *p, __m256 v);
TOC_TARGET("avx2") static inline __m256 tx_dup_f32x4(const float *p);

TOC_TARGET("sse2")
void toc_matrix_batch_sse2(const float *m, const float *off, float *rgba,
                           size_t npix, int ch);
TOC_TARGET("sse2")
void toc_range_batch_sse2(const float *scale, const float *offset,
                          const float *vmin, const float *vmax, int clamp_lo,
                          int clamp_hi, float *rgba, size_t npix, int ch);
TOC_TARGET("avx2")
void toc_range_batch_avx2(const float *scale, const float *offset,
                          const float *vmin, const float *vmax, int clamp_lo,
                          int clamp_hi, float *rgba, size_t npix, int ch);

#endif /* TOCIO_INTERP_X86_TARGETS_H_ */
