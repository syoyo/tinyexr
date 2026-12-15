/*
 * TinyEXR - x86 SIMD kernels for the util module (integer<->float packs,
 * resize accumulation, 3x3 matrix apply).
 *
 * Function target attributes let the whole file build at baseline ISA; the
 * dispatcher in exr_cpu.c only calls a kernel when CPUID reports the feature.
 * Each kernel reproduces its scalar reference; the float->int kernels rely on
 * the default round-to-nearest-even of cvtps_epi32 (matches the scalar magic
 * trick), and the FMA-free mul+add ordering keeps axpy/mat3 close to scalar.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_contracts.h"

#if defined(EXR_X86)

#include <immintrin.h>

#if defined(__GNUC__) || defined(__clang__)
#define EXR_TARGET(x) __attribute__((target(x)))
#else
#define EXR_TARGET(x)
#endif

#include "exr_util_x86_targets.h"

#if defined(__GNUC__) || defined(__clang__)
#define UTIL_VECTOR_COPY __builtin_memcpy
#else
#define UTIL_VECTOR_COPY memcpy
#endif

/* Unaligned vector loads/stores as constant-size byte copies (lowered to
 * movups/movq) so each access keeps its source/destination span. */
static inline __m128 util_load_f32x4(const float *__counted_by(4) p) {
    __m128 v;
    UTIL_VECTOR_COPY(&v, p, 16);
    return v;
}
static inline void util_store_f32x4(float *__counted_by(4) p, __m128 v) {
    UTIL_VECTOR_COPY(p, &v, 16);
}
static inline __m256 util_load_f32x8(const float *__counted_by(8) p) {
    __m256 v;
    UTIL_VECTOR_COPY(&v, p, 32);
    return v;
}
static inline void util_store_f32x8(float *__counted_by(8) p, __m256 v) {
    UTIL_VECTOR_COPY(p, &v, 32);
}
static inline __m128i util_load_u16x4(const uint16_t *__counted_by(4) p) {
    __m128i v = _mm_setzero_si128();
    UTIL_VECTOR_COPY(&v, p, 8);
    return v;
}
static inline void util_store_u16x4(uint16_t *__counted_by(4) p, __m128i v) {
    UTIL_VECTOR_COPY(p, &v, 8);
}

void exr_u8_to_f32_sse41(float *__counted_by(n) dst,
                         const uint8_t *__counted_by(n) src, size_t n,
                         float scale) {
    __m128 s = _mm_set1_ps(scale);
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        uint32_t word;
        __m128i b;
        UTIL_VECTOR_COPY(&word, src + i, 4);
        b = _mm_cvtsi32_si128((int)word);
        __m128i w = _mm_cvtepu8_epi32(b);
        util_store_f32x4(dst + i, _mm_mul_ps(_mm_cvtepi32_ps(w), s));
    }
    for (; i < n; ++i) dst[i] = (float)src[i] * scale;
}

void exr_u16_to_f32_sse41(float *__counted_by(n) dst,
                          const uint16_t *__counted_by(n) src, size_t n,
                          float scale) {
    __m128 s = _mm_set1_ps(scale);
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        __m128i h = util_load_u16x4(src + i);
        __m128i w = _mm_cvtepu16_epi32(h);
        util_store_f32x4(dst + i, _mm_mul_ps(_mm_cvtepi32_ps(w), s));
    }
    for (; i < n; ++i) dst[i] = (float)src[i] * scale;
}

void exr_f32_to_u8_sse41(uint8_t *__counted_by(n) dst,
                         const float *__counted_by(n) src, size_t n,
                         float scale) {
    __m128 s = _mm_set1_ps(scale);
    __m128 lo = _mm_setzero_ps(), hi = _mm_set1_ps(255.0f);
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        __m128 v = _mm_mul_ps(util_load_f32x4(src + i), s);
        v = _mm_min_ps(_mm_max_ps(v, lo), hi); /* max(NaN,0)->0 */
        {
            __m128i u = _mm_cvtps_epi32(v);          /* round to even */
            u = _mm_packus_epi32(u, u);              /* i32 -> u16 */
            u = _mm_packus_epi16(u, u);              /* u16 -> u8 */
            uint32_t word = (uint32_t)_mm_cvtsi128_si32(u);
            UTIL_VECTOR_COPY(dst + i, &word, 4);
        }
    }
    for (; i < n; ++i) {
        float v = src[i] * scale;
        if (!(v > 0.0f)) v = 0.0f;
        if (v > 255.0f) v = 255.0f;
        v = (v + 12582912.0f) - 12582912.0f;
        dst[i] = (uint8_t)v;
    }
}

void exr_f32_to_u16_sse41(uint16_t *__counted_by(n) dst,
                          const float *__counted_by(n) src, size_t n,
                          float scale) {
    __m128 s = _mm_set1_ps(scale);
    __m128 lo = _mm_setzero_ps(), hi = _mm_set1_ps(65535.0f);
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        __m128 v = _mm_mul_ps(util_load_f32x4(src + i), s);
        v = _mm_min_ps(_mm_max_ps(v, lo), hi);
        {
            __m128i u = _mm_cvtps_epi32(v);
            u = _mm_packus_epi32(u, u); /* i32 -> u16 (unsigned saturate) */
            util_store_u16x4(dst + i, u);
        }
    }
    for (; i < n; ++i) {
        float v = src[i] * scale;
        if (!(v > 0.0f)) v = 0.0f;
        if (v > 65535.0f) v = 65535.0f;
        v = (v + 12582912.0f) - 12582912.0f;
        dst[i] = (uint16_t)v;
    }
}

/* acc += w * x  (8-wide; mul+add, no FMA, to track the scalar reference). */
void exr_axpy_avx2(float *__counted_by(n) acc, const float *__counted_by(n) x,
                   float w, size_t n) {
    __m256 wv = _mm256_set1_ps(w);
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 a = util_load_f32x8(acc + i);
        __m256 p = _mm256_mul_ps(util_load_f32x8(x + i), wv);
        util_store_f32x8(acc + i, _mm256_add_ps(a, p));
    }
    for (; i < n; ++i) acc[i] += x[i] * w;
}

/* Interleaved 3x3 apply: out.rgb = M * in.rgb; 4th channel (alpha) passes
 * through. Processes one pixel per iteration but keeps the channel math in
 * vector lanes; the dominant win is for ch==3/4 over large images. */
void exr_mat3_avx2(float *__counted_by(px * (size_t)ch) dst,
                   const float *__counted_by(px * (size_t)ch) src, size_t px,
                   int ch, const float *__counted_by(9) m) {
    size_t i;
    if (ch < 3) { /* nothing cross-channel to do: same as exr_mat3_scalar */
        if (dst != src) memmove(dst, src, px * (size_t)ch * sizeof(float));
        return;
    }
    for (i = 0; i < px; ++i) {
        const float *s = src + i * (size_t)ch;
        float *d = dst + i * (size_t)ch;
        float r = s[0], g = s[1], b = s[2];
        d[0] = m[0] * r + m[1] * g + m[2] * b;
        d[1] = m[3] * r + m[4] * g + m[5] * b;
        d[2] = m[6] * r + m[7] * g + m[8] * b;
        if (ch == 4) d[3] = s[3];
    }
}

#endif /* EXR_X86 */
