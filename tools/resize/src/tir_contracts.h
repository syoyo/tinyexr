/*
 * tir - Safe C contracts for functions declared in the legacy
 * tir_internal.h: the same functions, re-declared with their bounds
 * so strict files call them without __unsafe wrappers. Annotations
 * match the definitions exactly.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TIR_CONTRACTS_H_
#define TIR_CONTRACTS_H_

#include "tir_internal.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* ---- struct field annotations (types redeclarations) ---------------------
 * Redeclarations of the legacy tir__axis/tir_sampler with _Nullable on
 * the buffer fields, believed under the types pragma above. The axis
 * arrays are sized by caller-side counts (d is not a field), and the
 * sampler buffers are views into one arena allocation, so spans stay
 * with the tir_safec.h accessors; these annotations make the field
 * reads themselves checked. Layout unchanged. Guarded by __SAFE_C__. */
#ifdef __SAFE_C__
struct tir__axis {
    int32_t *_Nullable start;
    int32_t *_Nullable count;
    float *_Nullable w;
    int taps;
    int padded;
    int fast_lo, fast_hi;
    int32_t *_Nullable exc_idx;
    float *_Nullable exc_w;
    int n_exc;
    int32_t *_Nullable ar_start;
    int32_t *_Nullable ar_count;
    int ar_taps;
    int is_down;
};
struct tir_sampler {
    tir_allocator alloc;
    size_t arena_size;
    tir_options opt;
    int sw, sh, dw, dh;
    int ch;
    int wc;
    tir_pixel_type st, dt;
    tir__axis fx, fy;
    tir_kernels k;
    int v_first;
    int ring_cap;
    size_t ring_stride;
    float *_Nullable ring;
    float *_Nullable ring_mn;
    float *_Nullable ring_mx;
    int32_t *_Nullable ring_srcy;
    float *_Nullable decode_row;
    float *_Nullable staging;
    float *_Nullable stage_mn;
    float *_Nullable stage_mx;
    float *_Nullable vstaging;
    float *_Nullable vs_mn;
    float *_Nullable vs_mx;
    float *_Nullable stage_tmp;
    float *_Nullable repwin;
    int rows_pushed;
    int push_base;
    int cur_dst;
    int last_pending;
    tir_result err_sticky;
    float n_dec_a, n_dec_b;
    float n_enc_a, n_enc_b;
    int premult;
    int already_premult;
    int hicomp_ch;
    float ar_strength;
    float clamp_lo, clamp_hi;
    int do_clamp;
    float *_Nullable nlen_out;
};
#endif /* __SAFE_C__ */

/* Sampler creation: the strict core hands its pointer back through this
 * struct (a plain-C forwarder, tir_core_api.c, fills the public
 * tir_sampler **out). */
typedef struct tir_sampler_out {
    tir_sampler *_Unchecked _Nullable p; /* borrowed from the arena */
} tir_sampler_out;

tir_result tir__sampler_create(const tir_allocator *a, int src_w, int src_h,
                               int dst_w, int dst_h, int channels,
                               tir_pixel_type src_type, tir_pixel_type dst_type,
                               const tir_options *opt, tir_sampler_out *out);

tir_result tir__push_row(tir_sampler *s, int src_y, const void *src_row);
tir_result tir__pull_row(tir_sampler *s, int *__single out_dst_y,
                         void *dst_row);
void tir__reset(tir_sampler *s);

const tir_allocator *_Static tir__default_allocator(void);

/* Whole-image entry point: the buffers' extents come from the sampler
 * geometry, so the pointers themselves carry no count. */
tir_result tir_sampler_run(tir_sampler *s, const void *_Nullable src,
                           size_t src_row_stride_bytes, void *_Nullable dst,
                           size_t dst_row_stride_bytes);

/* convert.c scalar reference converters */
void tir__u8_to_f32_sc(float *__counted_by(n) dst, const uint8_t *__counted_by(n) src, size_t n);
void tir__u16_to_f32_sc(float *__counted_by(n) dst, const uint16_t *__counted_by(n) src, size_t n);
void tir__f16_to_f32_sc(float *__counted_by(n) dst, const uint16_t *__counted_by(n) src, size_t n);
void tir__f32_to_u8_sc(uint8_t *__counted_by(n) dst, const float *__counted_by(n) src, size_t n);
void tir__f32_to_u16_sc(uint16_t *__counted_by(n) dst, const float *__counted_by(n) src, size_t n);
void tir__f32_to_f16_sc(uint16_t *__counted_by(n) dst, const float *__counted_by(n) src, size_t n);
size_t tir__pixel_size(tir_pixel_type t);

/* Kernel-table installers (tir_cpu.c callers; definitions assign the
 * function pointers of one ISA set into *k). */
void tir__kernels_set_scalar(tir_kernels *k);
#if defined(TIR_X86)
void tir__kernels_set_sse2(tir_kernels *k);
void tir__kernels_set_sse41(tir_kernels *k);
void tir__kernels_set_avx2(tir_kernels *k);
#endif
#if defined(TIR_NEON)
void tir__kernels_set_neon(tir_kernels *k);
void tir__kernels_set_sve(tir_kernels *k);
#endif

/* domain.c */
float tir__rangecompress(float x);
float tir__rangeexpand(float y);
void tir__rangecompress_row(float *__counted_by(npix * (size_t)wc) px, size_t npix, int wc, int nch);
void tir__rangeexpand_row(float *__counted_by(npix * (size_t)wc) px, size_t npix, int wc, int nch);
void tir__nonfinite_zero(float *__counted_by(n) row, size_t n);
int tir__row_has_nonfinite(const float *__counted_by(n) row, size_t n);
void tir__nonfinite_repair(float *__counted_by((size_t)w * (size_t)ch) dst,
                           const float *__counted_by((size_t)w * (size_t)ch) prev,
                           const float *__counted_by((size_t)w * (size_t)ch) cur,
                           const float *__counted_by((size_t)w * (size_t)ch) next,
                           int w, int ch);
void tir__normal_decode_row(tir_sampler *s, float *row);
void tir__normal_encode_row(tir_sampler *s, float *row);

/* table.c */
tir_result tir__axis_measure(const tir__axis_params *p, tir__axis_dims *out);
void tir__axis_fill(const tir__axis_params *p, const tir__axis_dims *dims,
                    tir__axis *ax, double *scratch);
tir_result tir__axis_classify(const tir__axis_params *p, unsigned char *out,
                              tir__axis_dims *dims);

/* kernels_scalar.c: dst/mn/mx are indexed at x*ch for x in [x0,x1), w at
 * x*padded+t, so those spans follow from the parameters; src/start/count are
 * `__unsafe_indexable` (the run offsets are data) and gather inside an
 * `__unsafe { }` block. */
void tir__v_mul_sc(float *__counted_by(n) dst, const float *__counted_by(n) src,
                   float w, size_t n);
void tir__v_fma_sc(float *__counted_by(n) dst, const float *__counted_by(n) src,
                   float w, size_t n);
void tir__v_fma4_sc(float *__counted_by(n) dst, const float *__counted_by(n) r0,
                    const float *__counted_by(n) r1,
                    const float *__counted_by(n) r2,
                    const float *__counted_by(n) r3, float wa, float wb,
                    float wc, float wd, size_t n);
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

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TIR_CONTRACTS_H_ */
