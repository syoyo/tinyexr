/*
 * tocio - x86 SIMD batch kernels for the interpreter (matrix, range). Each
 * reproduces its scalar reference using the same mul/add order (no FMA), so the
 * parity test matches. Function target attributes let the whole file build at
 * baseline ISA; the dispatcher only calls a kernel the CPU supports.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "../../../src/safec.h"
#include "toc_internal.h"
#include "toc_interp.h"

#if defined(TOC_X86)

#include <immintrin.h>

#if defined(__GNUC__) || defined(__clang__)
#define TOC_TARGET(x) __attribute__((target(x)))
#include <cpuid.h>
#else
#define TOC_TARGET(x)
#endif

#include "toc_interp_x86_targets.h"

#if defined(__GNUC__) || defined(__clang__)
#define TX_COPY __builtin_memcpy
#else
#define TX_COPY memcpy
#endif

#if defined(__GNUC__) || defined(__clang__)
/* Audited: the cpuid.h helpers only write the four register outputs. */
__unsafe static int tx_cpuid(unsigned leaf, unsigned *a, unsigned *b,
                             unsigned *c, unsigned *d) {
    return __get_cpuid(leaf, a, b, c, d);
}
__unsafe static int tx_cpuid_count(unsigned leaf, unsigned sub, unsigned *a,
                                   unsigned *b, unsigned *c, unsigned *d) {
    return __get_cpuid_count(leaf, sub, a, b, c, d);
}
#endif

unsigned toc_cpu_has_avx2(void) {
#if defined(__GNUC__) || defined(__clang__)
    unsigned a, b, c, d;
    if (!tx_cpuid(1, &a, &b, &c, &d)) return 0;
    /* OSXSAVE + AVX */
    if (!(c & (1u << 27)) || !(c & (1u << 28))) return 0;
    if (!tx_cpuid_count(7, 0, &a, &b, &c, &d)) return 0;
    return (b & (1u << 5)) ? 1u : 0u; /* AVX2 = EBX bit 5 */
#else
    return 0;
#endif
}

/* Unaligned vector loads/stores as constant-size byte copies (lowered to
 * movups/vmovups) so each access keeps its source/destination span. */
static inline __m128 tx_load_f32x4(const float *__counted_by(4) p) {
    __m128 v;
    TX_COPY(&v, p, 16);
    return v;
}
static inline void tx_store_f32x4(float *__counted_by(4) p, __m128 v) {
    TX_COPY(p, &v, 16);
}
static inline __m256 tx_load_f32x8(const float *__counted_by(8) p) {
    __m256 v;
    TX_COPY(&v, p, 32);
    return v;
}
static inline void tx_store_f32x8(float *__counted_by(8) p, __m256 v) {
    TX_COPY(p, &v, 32);
}
/* The same 4 floats in both 128-bit halves. */
static inline __m256 tx_dup_f32x4(const float *__counted_by(4) p) {
    return _mm256_set_m128(tx_load_f32x4(p), tx_load_f32x4(p));
}

/* matrix: m is col-major (m[0..3] = column 0). For ch==4 use SSE; ch==3 falls
 * back to scalar (no alpha lane). out_lane[r] = c0[r]*r + c1[r]*g + c2[r]*b +
 * c3[r]*a + off[r], same association as the scalar reference. Bounds on the
 * definition: m 16 floats, off 4, rgba npix*ch. */
void toc_matrix_batch_sse2(const float *__counted_by(16) m,
                           const float *__counted_by(4) off,
                           float *__counted_by(npix * (size_t)ch) rgba,
                           size_t npix, int ch) {
    __m128 c0, c1, c2, c3, vo;
    size_t i;
    if (ch != 4) { toc_matrix_batch_scalar(m, off, rgba, npix, ch); return; }
    c0 = tx_load_f32x4(m + 0);
    c1 = tx_load_f32x4(m + 4);
    c2 = tx_load_f32x4(m + 8);
    c3 = tx_load_f32x4(m + 12);
    vo = tx_load_f32x4(off);
    for (i = 0; i < npix; ++i) {
        float *px = rgba + i * 4;
        __m128 r = _mm_set1_ps(px[0]);
        __m128 g = _mm_set1_ps(px[1]);
        __m128 b = _mm_set1_ps(px[2]);
        __m128 a = _mm_set1_ps(px[3]);
        __m128 v = _mm_add_ps(_mm_mul_ps(c0, r), _mm_mul_ps(c1, g));
        v = _mm_add_ps(v, _mm_mul_ps(c2, b));
        v = _mm_add_ps(v, _mm_mul_ps(c3, a));
        v = _mm_add_ps(v, vo);
        tx_store_f32x4(px, v);
    }
}

void toc_range_batch_sse2(const float *__counted_by(4) scale,
                          const float *__counted_by(4) offset,
                          const float *__counted_by(4) vmin,
                          const float *__counted_by(4) vmax, int clamp_lo,
                          int clamp_hi, float *__counted_by(npix * (size_t)ch) rgba,
                          size_t npix, int ch) {
    __m128 vs, vof, lo, hi;
    size_t i;
    if (ch != 4) {
        toc_range_batch_scalar(scale, offset, vmin, vmax, clamp_lo, clamp_hi,
                               rgba, npix, ch);
        return;
    }
    vs = tx_load_f32x4(scale);
    vof = tx_load_f32x4(offset);
    lo = tx_load_f32x4(vmin);
    hi = tx_load_f32x4(vmax);
    for (i = 0; i < npix; ++i) {
        float *px = rgba + i * 4;
        __m128 v = _mm_add_ps(_mm_mul_ps(tx_load_f32x4(px), vs), vof);
        if (clamp_lo) v = _mm_max_ps(v, lo);
        if (clamp_hi) v = _mm_min_ps(v, hi);
        tx_store_f32x4(px, v);
    }
}

/* AVX2 range: process 2 RGBA pixels (8 floats) per iteration. */
void toc_range_batch_avx2(const float *__counted_by(4) scale,
                          const float *__counted_by(4) offset,
                          const float *__counted_by(4) vmin,
                          const float *__counted_by(4) vmax, int clamp_lo,
                          int clamp_hi, float *__counted_by(npix * (size_t)ch) rgba,
                          size_t npix, int ch) {
    __m256 vs, vof, lo, hi;
    size_t i = 0, n2;
    if (ch != 4) {
        toc_range_batch_scalar(scale, offset, vmin, vmax, clamp_lo, clamp_hi,
                               rgba, npix, ch);
        return;
    }
    vs = tx_dup_f32x4(scale);
    vof = tx_dup_f32x4(offset);
    lo = tx_dup_f32x4(vmin);
    hi = tx_dup_f32x4(vmax);
    n2 = npix & ~(size_t)1;
    for (; i < n2; i += 2) {
        float *px = rgba + i * 4;
        __m256 v = _mm256_add_ps(_mm256_mul_ps(tx_load_f32x8(px), vs), vof);
        if (clamp_lo) v = _mm256_max_ps(v, lo);
        if (clamp_hi) v = _mm256_min_ps(v, hi);
        tx_store_f32x8(px, v);
    }
    if (i < npix)
        toc_range_batch_sse2(scale, offset, vmin, vmax, clamp_lo, clamp_hi,
                             rgba + i * 4, npix - i, ch);
}

#endif /* TOC_X86 */
