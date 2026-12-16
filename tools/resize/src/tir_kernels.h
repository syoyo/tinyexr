/*
 * tir - kernel dispatch table types, with the bounds every kernel relies on.
 *
 * Not a public header. Included by tir_internal.h *before* its
 * `safe_c legacy` pragma so the table and its function-pointer types keep
 * their annotations in checked translation units.
 *
 * The vertical/domain kernels take explicit element counts. The horizontal
 * kernels are table-driven: `dst`/`mn`/`mx` are indexed at x*ch for
 * x in [x0, x1), and `w` is indexed at x*padded + t, so those spans follow
 * from the parameters. `src` is read through start[] (a data-dependent run
 * offset), so the kernels carry only the caller-documented row contract and
 * do those gathers in an `__unsafe { }` block.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TIR_KERNELS_H_
#define TIR_KERNELS_H_

#include <stddef.h>
#include <stdint.h>

#include "../../../src/safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* vertical pass over n contiguous floats */
typedef void (*tir__v_bin_fn)(float *__counted_by(n) dst,
                              const float *__counted_by(n) src, float w,
                              size_t n);

/* Horizontal coefficient-table dot product for a fixed channel count.
 * For each output x in [x0, x1): dst[x*ch+c] = sum_t w[x*padded+t] *
 * src[(start[x]+t)*ch+c]. Weight rows are zero-padded; kernels may read
 * (and multiply by zero) up to `padded` taps, so the source row carries
 * `padded` zeroed slack pixels at its end. */
typedef void (*tir__h_dot_fn)(
    float *__counted_by((size_t)x1 * (size_t)ch) dst,
    const float *__unsafe_indexable src,
    const int32_t *__counted_by(x1) start,
    const int32_t *__counted_by(x1) count,
    const float *__counted_by((size_t)x1 * (size_t)padded) w, int padded,
    int x0, int x1, int ch);

typedef struct tir_kernels {
    /* vertical pass over n contiguous floats */
    tir__v_bin_fn v_mul;
    tir__v_bin_fn v_fma;
    void (*v_fma4)(float *__counted_by(n) dst, const float *__counted_by(n) r0,
                   const float *__counted_by(n) r1,
                   const float *__counted_by(n) r2,
                   const float *__counted_by(n) r3, float wa, float wb,
                   float wc, float wd, size_t n);
    /* horizontal pass, index = channels-1 */
    tir__h_dot_fn _Nonnull h_dot[4];
    /* anti-ringing */
    void (*h_minmax)(float *__counted_by((size_t)x1 * (size_t)ch) mn,
                     float *__counted_by((size_t)x1 * (size_t)ch) mx,
                     const float *__unsafe_indexable src,
                     const int32_t *__counted_by(x1) start,
                     const int32_t *__counted_by(x1) count, int x0, int x1,
                     int ch);
    void (*minmax_combine)(float *__counted_by(n) mn, float *__counted_by(n) mx,
                           const float *__counted_by(n) rmn,
                           const float *__counted_by(n) rmx, size_t n);
    void (*antiring_apply)(float *__counted_by(n) dst,
                           const float *__counted_by(n) mn,
                           const float *__counted_by(n) mx, float s, size_t n);
    void (*clamp_range)(float *__counted_by(n) dst, float lo, float hi,
                        size_t n);
    /* scanline type converters (n = samples) */
    void (*u8_to_f32)(float *__counted_by(n) dst,
                      const uint8_t *__counted_by(n) src, size_t n);
    void (*u16_to_f32)(float *__counted_by(n) dst,
                       const uint16_t *__counted_by(n) src, size_t n);
    void (*f16_to_f32)(float *__counted_by(n) dst,
                       const uint16_t *__counted_by(n) src, size_t n);
    void (*f32_to_u8)(uint8_t *__counted_by(n) dst,
                      const float *__counted_by(n) src, size_t n);
    void (*f32_to_u16)(uint16_t *__counted_by(n) dst,
                       const float *__counted_by(n) src, size_t n);
    void (*f32_to_f16)(uint16_t *__counted_by(n) dst,
                       const float *__counted_by(n) src, size_t n);
    /* domain kernels */
    void (*normalize3)(float *__counted_by(3 * npix) xyz,
                       float *_Nullable __counted_by(npix) len_out_or_null,
                       size_t npix);
    void (*premult4)(float *__counted_by(4 * npix) rgba, size_t npix);
    void (*unpremult4)(float *__counted_by(4 * npix) rgba, size_t npix);
} tir_kernels;


/* ---- kernel entry points (definitions in tir_kernels_{scalar,x86,neon,sve}.c) */

/* vertical pass over n contiguous floats */
void tir__v_mul_sc(float *__counted_by(n) dst, const float *__counted_by(n) src,
                   float w, size_t n);
void tir__v_fma_sc(float *__counted_by(n) dst, const float *__counted_by(n) src,
                   float w, size_t n);
void tir__v_fma4_sc(float *__counted_by(n) dst, const float *__counted_by(n) r0,
                    const float *__counted_by(n) r1,
                    const float *__counted_by(n) r2,
                    const float *__counted_by(n) r3, float wa, float wb,
                    float wc, float wd, size_t n);

/* horizontal dot, one entry per channel count */
void tir__h_dot1_sc(float *__counted_by((size_t)x1 * (size_t)ch) dst,
                    const float *__unsafe_indexable src,
                    const int32_t *__counted_by(x1) start,
                    const int32_t *__counted_by(x1) count,
                    const float *__counted_by((size_t)x1 * (size_t)padded) w,
                    int padded, int x0, int x1, int ch);
void tir__h_dot2_sc(float *__counted_by((size_t)x1 * (size_t)ch) dst,
                    const float *__unsafe_indexable src,
                    const int32_t *__counted_by(x1) start,
                    const int32_t *__counted_by(x1) count,
                    const float *__counted_by((size_t)x1 * (size_t)padded) w,
                    int padded, int x0, int x1, int ch);
void tir__h_dot3_sc(float *__counted_by((size_t)x1 * (size_t)ch) dst,
                    const float *__unsafe_indexable src,
                    const int32_t *__counted_by(x1) start,
                    const int32_t *__counted_by(x1) count,
                    const float *__counted_by((size_t)x1 * (size_t)padded) w,
                    int padded, int x0, int x1, int ch);
void tir__h_dot4_sc(float *__counted_by((size_t)x1 * (size_t)ch) dst,
                    const float *__unsafe_indexable src,
                    const int32_t *__counted_by(x1) start,
                    const int32_t *__counted_by(x1) count,
                    const float *__counted_by((size_t)x1 * (size_t)padded) w,
                    int padded, int x0, int x1, int ch);

/* anti-ringing + domain kernels */
void tir__h_minmax_sc(float *__counted_by((size_t)x1 * (size_t)ch) mn,
                      float *__counted_by((size_t)x1 * (size_t)ch) mx,
                      const float *__unsafe_indexable src,
                      const int32_t *__counted_by(x1) start,
                      const int32_t *__counted_by(x1) count, int x0, int x1,
                      int ch);
void tir__minmax_combine_sc(float *__counted_by(n) mn, float *__counted_by(n) mx,
                            const float *__counted_by(n) rmn,
                            const float *__counted_by(n) rmx, size_t n);
void tir__antiring_apply_sc(float *__counted_by(n) dst,
                            const float *__counted_by(n) mn,
                            const float *__counted_by(n) mx, float s,
                            size_t n);
void tir__clamp_range_sc(float *__counted_by(n) dst, float lo, float hi,
                         size_t n);
void tir__normalize3_sc(float *__counted_by(3 * npix) xyz,
                        float *_Nullable __counted_by(npix) len_out_or_null,
                        size_t npix);
void tir__premult4_sc(float *__counted_by(4 * npix) rgba, size_t npix);
void tir__unpremult4_sc(float *__counted_by(4 * npix) rgba, size_t npix);

/* scalar reference converters (convert.c) */
void tir__u8_to_f32_sc(float *__counted_by(n) dst,
                       const uint8_t *__counted_by(n) src, size_t n);
void tir__u16_to_f32_sc(float *__counted_by(n) dst,
                        const uint16_t *__counted_by(n) src, size_t n);
void tir__f16_to_f32_sc(float *__counted_by(n) dst,
                        const uint16_t *__counted_by(n) src, size_t n);
void tir__f32_to_u8_sc(uint8_t *__counted_by(n) dst,
                       const float *__counted_by(n) src, size_t n);
void tir__f32_to_u16_sc(uint16_t *__counted_by(n) dst,
                        const float *__counted_by(n) src, size_t n);
void tir__f32_to_f16_sc(uint16_t *__counted_by(n) dst,
                        const float *__counted_by(n) src, size_t n);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TIR_KERNELS_H_ */
