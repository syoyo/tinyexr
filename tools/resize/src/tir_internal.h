/*
 * tir - internal declarations shared across the implementation files.
 *
 * Not a public header. Everything here may change without notice.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TIR_INTERNAL_H_
#define TIR_INTERNAL_H_

#include "tir_kernels.h"
#include "tir_checked.h"

#ifdef __SAFE_C__
#pragma clang safe_c legacy
#endif

#include <stdint.h>
#include <string.h>

#include "tir.h"

/* ---- libm-free math (see deps/math/exr_math_impl.h) ----------------------- */
float tir_math_logf(float x);
float tir_math_expf(float x);
float tir_math_sqrtf_exact(float x);
double tir_math_sin(double x);
double tir_math_cos(double x);
double tir_math_exp64(double x);
double tir_math_sqrt64(double x);
double tir_math_floor64(double x);
double tir_math_ceil64(double x);
double tir_math_fabs64(double x);

static inline int tir__finite32(float x) {
    union { float f; uint32_t u; } v;
    v.f = x;
    return (v.u & 0x7f800000u) != 0x7f800000u;
}
static inline int tir__isnan32(float x) {
    union { float f; uint32_t u; } v;
    v.f = x;
    return ((v.u & 0x7f800000u) == 0x7f800000u) && ((v.u & 0x007fffffu) != 0u);
}
static inline float tir__inf32(void) {
    union { uint32_t u; float f; } v;
    v.u = 0x7f800000u;
    return v.f;
}
#define TIR_INF_F tir__inf32()

/* ===========================================================================
 * Architecture gates
 * ========================================================================= */
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
#define TIR_X86 1
#endif

#if (defined(__aarch64__) || defined(_M_ARM64)) && \
    (defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64))
#define TIR_NEON 1
#endif

#define TIR_MAX_DIMENSION (1 << 24)

/* Weight rows are zero-padded to a multiple of TIR_PAD floats so the
 * horizontal kernels loop in whole blocks with no scalar tail. 4 keeps the
 * tables compact (better cache) for the common small-tap filters; every
 * kernel reads the weight table in <=4-wide blocks or predicated (SVE). */
#define TIR_PAD 4

/* Overflow-checked size arithmetic lives in tir_checked.h (checked). */

const tir_allocator *tir__default_allocator(void);

/* convert.c: bytes per stored pixel of a pixel type. */
size_t tir__pixel_size(tir_pixel_type t);

/* ===========================================================================
 * Kernel dispatch table
 * ========================================================================= */

/* tir_kernels (with the bounds each kernel relies on) lives in
 * tir_kernels.h, included above before the legacy pragma. */

/* Active global table (installed by tir__kernels_init). */
extern tir_kernels tir__k;

/* Lazily detect CPU caps and install the best kernel set (idempotent). */
void tir__kernels_init(void);
/* Fill `k` with the scalar reference kernels (bit-stable source of truth). */
void tir__kernels_set_scalar(tir_kernels *k);

/* Per-ISA overrides; each only touches what it implements. Definitions live
 * in the ISA translation units and are safe to call only after the matching
 * capability check. */
#if defined(TIR_X86)
void tir__kernels_set_sse2(tir_kernels *k);
void tir__kernels_set_sse41(tir_kernels *k);
void tir__kernels_set_avx2(tir_kernels *k);
#endif
#if defined(TIR_NEON)
void tir__kernels_set_neon(tir_kernels *k);
/* 1 when tir_kernels_sve.c was compiled with SVE support (data flag so the
 * baseline TU can test it without executing any SVE code); set_sve is a
 * no-op stub in the non-SVE build. Call set_sve only after the HWCAP gate. */
extern const int tir__have_sve_kernels;
void tir__kernels_set_sve(tir_kernels *k);
#endif

/* ===========================================================================
 * Per-axis coefficient tables
 * ========================================================================= */

/* Fast outputs [fast_lo, fast_hi) read a contiguous in-bounds source run
 * [start, start+count) with a zero-padded weight row. Outputs outside that
 * range (only possible with EDGE_WRAP borders) are "exceptions" resolved by
 * a scalar gather over explicit (index, weight) pairs. */
typedef struct tir__axis {
    int32_t *start;   /* [d] run start (valid for fast outputs) */
    int32_t *count;   /* [d] real tap count (<= taps) */
    float *w;         /* [d * padded] zero-padded weight rows */
    int taps;         /* max real count over all outputs */
    int padded;       /* taps rounded up to TIR_PAD */
    int fast_lo, fast_hi;
    int32_t *exc_idx; /* [n_exc * taps] mapped source indices */
    float *exc_w;     /* [n_exc * taps] */
    int n_exc;        /* fast_lo + (d - fast_hi) */
    /* anti-ringing reduced footprint: contiguous run per output, always a
     * subset of the filter run for fast outputs (ring residency). */
    int32_t *ar_start; /* [d] */
    int32_t *ar_count; /* [d] */
    int ar_taps;
    int is_down;
    /* element counts of the owned tables (checked by Safe C) */
    size_t start_n, count_n, w_n, exc_idx_n, exc_w_n, ar_start_n, ar_count_n;
} tir__axis;

/* Sizes needed to carve a tir__axis (+ build scratch) out of the arena. */
typedef struct tir__axis_dims {
    int taps;
    int padded;
    int n_exc;
    int fast_lo, fast_hi;
    int ar_taps;
    int win_max; /* raw window width bound (build scratch elements) */
} tir__axis_dims;

typedef struct tir__axis_params {
    int s, d;
    tir_filter filter;
    tir_edge_mode edge;
    tir_registration reg;
    float filter_scale;
    float gaussian_sigma;
} tir__axis_params;

/* Measure pass: no allocation, computes the dims above. */
tir_result tir__axis_measure(const tir__axis_params *p, tir__axis_dims *out);
/* Fill pass: arrays already carved into `ax`; scratch holds 2 * win_max
 * doubles. Must be called with the same params as the measure pass. */
void tir__axis_fill(const tir__axis_params *p, const tir__axis_dims *dims,
                    tir__axis *ax, double *scratch, size_t scratch_n);
/* Differential-gate hook (see tir_table.c). */
tir_result tir__axis_classify(const tir__axis_params *p, unsigned char *out,
                              size_t out_n, tir__axis_dims *dims);

/* ===========================================================================
 * Sampler
 * ========================================================================= */

struct tir_sampler {
    tir_allocator alloc;
    tir_options opt; /* resolved: no AUTO/negative-auto values remain */
    int sw, sh, dw, dh;
    int ch; /* io channels (1..4) */
    int wc; /* work channels (== ch, except NORMAL_RG: 2 -> 3) */
    tir_pixel_type st, dt;
    tir__axis fx, fy;
    tir_kernels k; /* kernel set bound at create (scalar if deterministic) */

    /* Pass order, chosen by the multiply-count cost model at create time.
     * h-first: the ring holds horizontally-resampled rows (dst width).
     * v-first: the ring holds raw decoded rows (src width); the vertical
     * blend lands in vstaging and the horizontal pass runs per output row. */
    int v_first;
    int ring_cap;
    size_t ring_stride;    /* floats per ring row */
    float *ring;           /* [ring_cap * ring_stride] */
    float *ring_mn;        /* h-first antiring only, else NULL */
    float *ring_mx;
    int32_t *ring_srcy;    /* source row resident per slot, -1 empty */

    float *decode_row;     /* [(sw + fx.padded) * wc], slack tail zeroed */
    float *staging;        /* [dw * wc + 4] */
    float *stage_mn;       /* antiring only, dst width */
    float *stage_mx;
    float *vstaging;       /* v-first only: [(sw + fx.padded) * wc], slack 0 */
    float *vs_mn;          /* v-first antiring only, src width */
    float *vs_mx;
    float *stage_tmp;      /* v-first antiring only, dst width scratch */
    float *repwin;         /* [3 * sw * ch] raw rows, REPAIR only */

    /* streaming state */
    int rows_pushed;
    int push_base;    /* first source row of this run (band runs start late) */
    int cur_dst;
    int last_pending; /* REPAIR: last source row decoded but not finalized */
    tir_result err_sticky;

    /* resolved domain params */
    float n_dec_a, n_dec_b; /* normal decode n = a*v + b (source type) */
    float n_enc_a, n_enc_b; /* normal encode v = (n - b) / a (dest type) */
    int premult;            /* premult -> filter -> unpremult */
    int already_premult;    /* filter as-is, no unpremult */
    int hicomp_ch;          /* leading channels to range-compress (0 = off) */
    float ar_strength;      /* 0 = off */
    float clamp_lo, clamp_hi;
    int do_clamp;
    float *nlen_out;
    /* element counts of the owned buffers (checked by Safe C) */
    size_t ring_n, ring_mn_n, ring_mx_n, srcy_n, decode_n, staging_n;
    size_t stage_mn_n, stage_mx_n, vstaging_n, vs_mn_n, vs_mx_n, stage_tmp_n;
    size_t repwin_n;
};

/* pipeline.c */
tir_result tir__push_row(tir_sampler *s, int src_y, const uint8_t *src_row,
                        size_t src_row_bytes);
tir_result tir__pull_row(tir_sampler *s, int *out_dst_y, uint8_t *dst_row,
                         size_t dst_row_bytes);
void tir__reset(tir_sampler *s);

/* core.c: run destination rows [y0, y1) through a private sampler (used by
 * the whole-image path and by each worker band). */
tir_result tir__run_range(tir_sampler *s, const uint8_t *src,
                          size_t src_bytes, size_t src_row_stride_bytes,
                          uint8_t *dst, size_t dst_bytes,
                          size_t dst_row_stride_bytes, int y0, int y1);

#if defined(TIR_ENABLE_THREADS)
/* thread.c: band-parallel whole-image run (one clone sampler per worker). */
tir_result tir__run_threads(tir_sampler *s, const uint8_t *src,
                            size_t src_bytes, size_t src_row_stride_bytes,
                            uint8_t *dst, size_t dst_bytes,
                            size_t dst_row_stride_bytes, int nthreads);
#endif

/* domain.c */
float tir__rangecompress(float x);
float tir__rangeexpand(float y);
void tir__rangecompress_row(float *px, size_t npix, int wc, int nch);
void tir__rangeexpand_row(float *px, size_t npix, int wc, int nch);
/* Scrub NaN/Inf: ZERO in place; REPAIR averages finite 3x3 neighbors of the
 * raw window rows (prev/cur/next may alias cur at the borders). */
void tir__nonfinite_zero(float *row, size_t n);
int tir__row_has_nonfinite(const float *row, size_t n);
void tir__nonfinite_repair(float *dst, const float *prev, const float *cur,
                           const float *next, int w, int ch);
void tir__normal_decode_row(int encoding, float a, float b, int sw, int wc,
                            float *row, size_t row_n);
void tir__normal_encode_row(int encoding, float a, float b, int dw, int wc,
                            float *row, size_t row_n);

/* Kernel function declarations (with their bounds) live in tir_kernels.h,
 * included above before the legacy pragma. */

#endif /* TIR_INTERNAL_H_ */
