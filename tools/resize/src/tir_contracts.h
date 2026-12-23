/*
 * tir - Safe C contracts for functions declared in the legacy
 * tir_internal.h: the same functions, re-declared with their bounds
 * so strict files call them directly. Annotations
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
    int32_t *_Owned _Nullable __counted_by(start_n) start;
    int32_t *_Owned _Nullable __counted_by(count_n) count;
    float *_Owned _Nullable __counted_by(w_n) w;
    int taps;
    int padded;
    int fast_lo, fast_hi;
    int32_t *_Owned _Nullable __counted_by(exc_idx_n) exc_idx;
    float *_Owned _Nullable __counted_by(exc_w_n) exc_w;
    int n_exc;
    int32_t *_Owned _Nullable __counted_by(ar_start_n) ar_start;
    int32_t *_Owned _Nullable __counted_by(ar_count_n) ar_count;
    int ar_taps;
    int is_down;
    size_t start_n, count_n, w_n, exc_idx_n, exc_w_n, ar_start_n, ar_count_n;
};
struct tir_sampler {
    tir_allocator alloc;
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
    float *_Owned _Nullable __counted_by(ring_n) ring;
    float *_Owned _Nullable __counted_by(ring_mn_n) ring_mn;
    float *_Owned _Nullable __counted_by(ring_mx_n) ring_mx;
    int32_t *_Owned _Nullable __counted_by(srcy_n) ring_srcy;
    float *_Owned _Nullable __counted_by(decode_n) decode_row;
    float *_Owned _Nullable __counted_by(staging_n) staging;
    float *_Owned _Nullable __counted_by(stage_mn_n) stage_mn;
    float *_Owned _Nullable __counted_by(stage_mx_n) stage_mx;
    float *_Owned _Nullable __counted_by(vstaging_n) vstaging;
    float *_Owned _Nullable __counted_by(vs_mn_n) vs_mn;
    float *_Owned _Nullable __counted_by(vs_mx_n) vs_mx;
    float *_Owned _Nullable __counted_by(stage_tmp_n) stage_tmp;
    float *_Owned _Nullable __counted_by(repwin_n) repwin;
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
    float *_Unchecked _Nullable nlen_out;
    size_t ring_n, ring_mn_n, ring_mx_n, srcy_n, decode_n, staging_n;
    size_t stage_mn_n, stage_mx_n, vstaging_n, vs_mn_n, vs_mx_n, stage_tmp_n;
    size_t repwin_n;
};
#endif /* __SAFE_C__ */

/* Sampler creation: the strict core hands its pointer back through this
 * struct (a plain-C forwarder, tir_core_api.c, fills the public
 * tir_sampler **out). */
typedef struct tir_sampler_out {
    tir_sampler *_Owned _Nullable p; /* transfers ownership to the caller */
} tir_sampler_out;

/* ---- plain-C platform helpers (tir_platform.c) --------------------------- */
float *_Owned _Nullable __counted_by(n) tir__alloc_f32(const tir_allocator *a,
                                                       size_t n);
int32_t *_Owned _Nullable __counted_by(n) tir__alloc_i32(const tir_allocator *a,
                                                         size_t n);
double *_Owned _Nullable __counted_by(n) tir__alloc_f64(const tir_allocator *a,
                                                        size_t n);
tir_sampler *_Owned _Nullable tir__alloc_sampler(const tir_allocator *a);
void tir__free_f32(const tir_allocator *a, float *_Owned _Nullable p);
void tir__free_i32(const tir_allocator *a, int32_t *_Owned _Nullable p);
void tir__free_f64(const tir_allocator *a, double *_Owned _Nullable p);
void tir__discard_sampler(tir_sampler *_Owned _Nullable p);
void tir__free_sampler(const tir_allocator *a,
                       tir_sampler *_Owned _Nullable s);
void tir__zero_options(tir_options *opt);
void tir__set_nlen(tir_sampler *s, const tir_options *o);
float *_Nullable __counted_by(dw) tir__nlen_row(const tir_sampler *s, int oy,
                                                int dw);
void tir__row_in(const tir_sampler *s, float *__counted_by(n) dst,
                 const uint8_t *_Nullable __counted_by(src_bytes) src,
                 size_t n, size_t src_bytes);
void tir__row_out(const tir_sampler *s, uint8_t *__counted_by(dst_bytes) dst,
                  size_t dst_bytes, const float *__counted_by(n) src,
                  size_t n);
void tir__build_table(int level, uint32_t caps);
void tir__kernel_copy(tir_kernels *dst);
#if defined(TIR_X86)
void tir__cpuid(int *__counted_by(4) out, int leaf, int subleaf);
unsigned long long tir__xgetbv0(void);
#endif

tir_result tir__sampler_create(const tir_allocator *a, int src_w, int src_h,
                               int dst_w, int dst_h, int channels,
                               tir_pixel_type src_type, tir_pixel_type dst_type,
                               const tir_options *opt, tir_sampler_out *out);

tir_result tir__push_row(tir_sampler *s, int src_y,
                         const uint8_t *__counted_by(src_row_bytes) src_row,
                         size_t src_row_bytes);
tir_result tir__pull_row(tir_sampler *s, int *__single out_dst_y,
                         uint8_t *__counted_by(dst_row_bytes) dst_row,
                         size_t dst_row_bytes);
void tir__reset(tir_sampler *s);

const tir_allocator *_Static tir__default_allocator(void);

/* Whole-image entry point: the buffers' extents come from the sampler
 * geometry, so the pointers themselves carry no count. */
tir_result tir_sampler_run(tir_sampler *s, const void *_Nullable src,
                           size_t src_row_stride_bytes, void *_Nullable dst,
                           size_t dst_row_stride_bytes);

/* core.c whole-image range runner: byte spans include every row
 * (row stride * row count, last row complete). */
tir_result tir__run_range(tir_sampler *s,
                          const uint8_t *__counted_by(src_bytes) src,
                          size_t src_bytes, size_t src_row_stride_bytes,
                          uint8_t *__counted_by(dst_bytes) dst,
                          size_t dst_bytes, size_t dst_row_stride_bytes,
                          int y0, int y1);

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
void tir__normal_decode_row(int encoding, float a, float b, int sw, int wc,
                            float *__counted_by(row_n) row, size_t row_n);
void tir__normal_encode_row(int encoding, float a, float b, int dw, int wc,
                            float *__counted_by(row_n) row, size_t row_n);

/* table.c */
tir_result tir__axis_measure(const tir__axis_params *p, tir__axis_dims *out);
void tir__axis_fill(const tir__axis_params *p, const tir__axis_dims *dims,
                    tir__axis *ax,
                    double *__counted_by(scratch_n) scratch, size_t scratch_n);
tir_result tir__axis_classify(const tir__axis_params *p,
                              unsigned char *__counted_by(out_n) out,
                              size_t out_n, tir__axis_dims *dims);

/* kernels_scalar.c: dst/mn/mx are indexed at x*ch for x in [x0,x1), w at
 * x*padded+t, so those spans follow from the parameters; run offsets are
 * plain data. */
void tir__v_mul_sc(float *__counted_by(n) dst, const float *__counted_by(n) src,
                   float w, size_t n);
void tir__v_fma_sc(float *__counted_by(n) dst, const float *__counted_by(n) src,
                   float w, size_t n);
void tir__v_fma4_sc(float *__counted_by(n) dst, const float *__counted_by(n) r0,
                    const float *__counted_by(n) r1,
                    const float *__counted_by(n) r2,
                    const float *__counted_by(n) r3, float wa, float wb,
                    float wc, float wd, size_t n);
void tir__h_dot1_sc(float *__counted_by(dst_n) dst, size_t dst_n,
                    const float *__counted_by(src_n) src, size_t src_n,
                    const int32_t *__counted_by(x1) start,
                    const int32_t *__counted_by(x1) count,
                    const float *__counted_by(w_n) w, size_t w_n, int padded,
                    int x0, int x1, int ch);
void tir__h_dot2_sc(float *__counted_by(dst_n) dst, size_t dst_n,
                    const float *__counted_by(src_n) src, size_t src_n,
                    const int32_t *__counted_by(x1) start,
                    const int32_t *__counted_by(x1) count,
                    const float *__counted_by(w_n) w, size_t w_n, int padded,
                    int x0, int x1, int ch);
void tir__h_dot3_sc(float *__counted_by(dst_n) dst, size_t dst_n,
                    const float *__counted_by(src_n) src, size_t src_n,
                    const int32_t *__counted_by(x1) start,
                    const int32_t *__counted_by(x1) count,
                    const float *__counted_by(w_n) w, size_t w_n, int padded,
                    int x0, int x1, int ch);
void tir__h_dot4_sc(float *__counted_by(dst_n) dst, size_t dst_n,
                    const float *__counted_by(src_n) src, size_t src_n,
                    const int32_t *__counted_by(x1) start,
                    const int32_t *__counted_by(x1) count,
                    const float *__counted_by(w_n) w, size_t w_n, int padded,
                    int x0, int x1, int ch);
void tir__h_minmax_sc(float *__counted_by(mn_n) mn, size_t mn_n,
                      float *__counted_by(mx_n) mx, size_t mx_n,
                      const float *__counted_by(src_n) src, size_t src_n,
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
void tir__normalize3_sc(float *__counted_by(3 * npix + 4) xyz,
                        float *_Nullable __counted_by(npix) len_out_or_null,
                        size_t npix);
void tir__premult4_sc(float *__counted_by(4 * npix) rgba, size_t npix);
void tir__unpremult4_sc(float *__counted_by(4 * npix) rgba, size_t npix);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TIR_CONTRACTS_H_ */
