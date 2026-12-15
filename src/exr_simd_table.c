/*
 * TinyEXR - the SIMD dispatch table's definition (scalar defaults).
 *
 * exr_simd_init() / exr_simd_force() in exr_cpu.c upgrade the entries. The
 * static initializer of kernel addresses stays plain C11: strict Safe C
 * (-fsafe-c) checks a kernel only when it is called by name, so exr_cpu.c
 * stores addresses only from audited __unsafe functions.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_internal.h"

exr_simd_vtbl exr_simd = {
    exr_half_to_float_scalar, exr_float_to_half_scalar,
    exr_interleave_scalar, exr_predictor_decode_scalar,
    exr_predictor_encode_scalar, exr_u8_to_f32_scalar,
    exr_u16_to_f32_scalar, exr_f32_to_u8_scalar,
    exr_f32_to_u16_scalar, exr_axpy_scalar, exr_mat3_scalar,
    exr_adler32_scalar, exr_zx_join16_scalar, exr_zx_join32_scalar
};

void exr_simd_call_u8_to_f32(float *__counted_by(n) dst,
                                 const uint8_t *__counted_by(n) src, size_t n,
                                 float scale) {
    exr_simd.u8_to_f32(dst, src, n, scale);
}
void exr_simd_call_u16_to_f32(float *__counted_by(n) dst,
                                  const uint16_t *__counted_by(n) src, size_t n,
                                  float scale) {
    exr_simd.u16_to_f32(dst, src, n, scale);
}
void exr_simd_call_f32_to_u8(uint8_t *__counted_by(n) dst,
                                 const float *__counted_by(n) src, size_t n,
                                 float scale) {
    exr_simd.f32_to_u8(dst, src, n, scale);
}
void exr_simd_call_f32_to_u16(uint16_t *__counted_by(n) dst,
                                  const float *__counted_by(n) src, size_t n,
                                  float scale) {
    exr_simd.f32_to_u16(dst, src, n, scale);
}
void exr_simd_call_predictor_decode(uint8_t *__counted_by(n) p, size_t n) {
    exr_simd.predictor_decode(p, n);
}
void exr_simd_call_predictor_encode(uint8_t *__counted_by(n) p, size_t n) {
    exr_simd.predictor_encode(p, n);
}
void exr_simd_call_interleave(const uint8_t *__counted_by(n) src,
                              uint8_t *__counted_by(n) dst, size_t n) {
    exr_simd.interleave(src, dst, n);
}
void exr_simd_call_mat3(float *__counted_by(px * (size_t)ch) dst,
                        const float *__counted_by(px * (size_t)ch) src,
                        size_t px, int ch, const float *__counted_by(9) m) {
    exr_simd.mat3(dst, src, px, ch, m);
}
void exr_simd_call_axpy(float *__counted_by(n) acc,
                        const float *__counted_by(n) x, float w, size_t n) {
    exr_simd.axpy(acc, x, w, n);
}
void exr_simd_call_zx_join16(uint8_t *dst, const uint8_t *p0, const uint8_t *p1,
                             size_t count, int delta) {
    exr_simd.zx_join16(dst, p0, p1, count, delta);
}
void exr_simd_call_zx_join32(uint8_t *dst, const uint8_t *p0, const uint8_t *p1,
                             const uint8_t *p2, const uint8_t *p3, size_t count,
                             int delta) {
    exr_simd.zx_join32(dst, p0, p1, p2, p3, count, delta);
}
uint32_t exr_simd_call_adler32(const uint8_t *__counted_by(n) data, size_t n,
                              uint32_t adler) {
    return exr_simd.adler32(data, n, adler);
}
void exr_simd_call_half_to_float(const uint16_t *__counted_by(n) src,
                                 float *__counted_by(n) dst, size_t n) {
    exr_simd.half_to_float(src, dst, n);
}
void exr_simd_call_float_to_half(const float *__counted_by(n) src,
                                 uint16_t *__counted_by(n) dst, size_t n) {
    exr_simd.float_to_half(src, dst, n);
}

#ifndef CAP_F16C
#define CAP_F16C (1u << 8)
#endif

#if defined(EXR_X86)
#if defined(_MSC_VER)
static void cpuidex(int out[4], int leaf, int subleaf) {
    __cpuidex(out, leaf, subleaf);
}
static unsigned long long xgetbv0(void) { return _xgetbv(0); }
#else
#include <cpuid.h>
/* Audited: __get_cpuid_count writes only the four register locals. */
static void cpuidex(int out[4], int leaf, int subleaf) {
    unsigned int a, b, c, d;
    if (!__get_cpuid_count((unsigned int)leaf, (unsigned int)subleaf, &a, &b, &c, &d)) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    out[0] = (int)a; out[1] = (int)b; out[2] = (int)c; out[3] = (int)d;
}
/* Audited: reads XCR0 only. */
static unsigned long long xgetbv0(void) {
    unsigned int eax, edx;
    __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    return ((unsigned long long)edx << 32) | eax;
}
#endif

static uint32_t detect_caps(void) {
    uint32_t caps = 0;
    int r[4];
    int max_leaf;
    int have_avx = 0, have_osxsave = 0;
    cpuidex(r, 0, 0);
    max_leaf = r[0];
    if (max_leaf < 1) return 0;
    cpuidex(r, 1, 0);
    if (r[3] & (1 << 26)) caps |= EXR_SIMD_SSE2;   /* EDX.26 */
    if (r[2] & (1 << 19)) caps |= EXR_SIMD_SSE41;  /* ECX.19 */
    have_osxsave = (r[2] & (1 << 27)) != 0;        /* ECX.27 */
    have_avx = (r[2] & (1 << 28)) != 0;            /* ECX.28 */
    {
        int os_ymm = 0;
        if (have_osxsave) os_ymm = (xgetbv0() & 0x6) == 0x6;
        if (have_avx && os_ymm) {
            if (r[2] & (1 << 29)) caps |= CAP_F16C; /* ECX.29 */
            if (max_leaf >= 7) {
                cpuidex(r, 7, 0);
                if (r[1] & (1 << 5)) caps |= EXR_SIMD_AVX2; /* EBX.5 */
            }
        }
    }
    if (max_leaf >= 7) {
        cpuidex(r, 7, 0);
        if (r[1] & (1 << 8)) caps |= EXR_CAP_BMI2; /* EBX.8 */
    }
    return caps;
}
#endif /* EXR_X86 */
uint32_t exr_cpu_caps_cached(void) {
    static exr_atomic_long state = 0;
    /* Written once by the exr_once owner before state reaches 2. */
    static uint32_t caps = 0;
    int owner;
    if (exr_once_load(&state) == 2) return caps;
    owner = exr_once_begin(&state);
    if (owner > 0) {
#if defined(EXR_X86)
        caps = detect_caps();
#elif defined(EXR_NEON)
        caps = EXR_SIMD_NEON;
#else
        caps = 0;
#endif
        exr_once_finish(&state);
    } else if (owner < 0) {
        while (exr_once_load(&state) != 2) { /* initialization is very short */ }
    }
    return caps;
}

/* Benchmark-only forced tier: -1 = use real detection (default). Set by
 * exr_cpu_caps_force before any worker threads start. */
static int g_caps_force = -1;

uint32_t exr_cpu_caps(void) {
    uint32_t real = exr_cpu_caps_cached();
    if (g_caps_force < 0) return real;
    if (g_caps_force == 0) return 0; /* scalar */
    {
        uint32_t c = real & (EXR_SIMD_SSE2 | EXR_SIMD_SSE41);
        if (g_caps_force >= 2)
            c |= real & (EXR_SIMD_AVX2 | CAP_F16C | EXR_CAP_BMI2);
        return c;
    }
}

void exr_cpu_caps_force(int level) { g_caps_force = level; }
static void util_set_scalar(void) {
    exr_simd.u8_to_f32 = exr_u8_to_f32_scalar;
    exr_simd.u16_to_f32 = exr_u16_to_f32_scalar;
    exr_simd.f32_to_u8 = exr_f32_to_u8_scalar;
    exr_simd.f32_to_u16 = exr_f32_to_u16_scalar;
    exr_simd.axpy = exr_axpy_scalar;
    exr_simd.mat3 = exr_mat3_scalar;
}

static void util_set_simd(int level) {
    (void)level;
#if defined(EXR_X86)
    {
        uint32_t caps = exr_cpu_caps_cached();
        if (level >= 1 && (caps & EXR_SIMD_SSE41)) {
            exr_simd.u8_to_f32 = exr_u8_to_f32_sse41;
            exr_simd.u16_to_f32 = exr_u16_to_f32_sse41;
            exr_simd.f32_to_u8 = exr_f32_to_u8_sse41;
            exr_simd.f32_to_u16 = exr_f32_to_u16_sse41;
        }
        if (level >= 2 && (caps & EXR_SIMD_AVX2)) {
            exr_simd.axpy = exr_axpy_avx2;
            exr_simd.mat3 = exr_mat3_avx2;
        }
    }
#elif defined(EXR_NEON)
    if (level >= 1) {
        exr_simd.u8_to_f32 = exr_u8_to_f32_neon;
        exr_simd.u16_to_f32 = exr_u16_to_f32_neon;
        exr_simd.f32_to_u8 = exr_f32_to_u8_neon;
        exr_simd.f32_to_u16 = exr_f32_to_u16_neon;
        exr_simd.axpy = exr_axpy_neon;
        exr_simd.mat3 = exr_mat3_neon;
    }
#endif
}

void exr_simd_init(void) {
    static exr_atomic_long state = 0;
    uint32_t caps;
    int owner;
    if (exr_once_load(&state) == 2) return;
    owner = exr_once_begin(&state);
    if (owner == 0) return;
    if (owner < 0) {
        while (exr_once_load(&state) != 2) { /* wait for the single writer */ }
        return;
    }
    caps = exr_cpu_caps_cached();
    (void)caps; /* unused on non-x86 (NEON/scalar set the table directly) */

    exr_simd.half_to_float = exr_half_to_float_scalar;
    exr_simd.float_to_half = exr_float_to_half_scalar;
    exr_simd.interleave = exr_interleave_scalar;
    exr_simd.predictor_decode = exr_predictor_decode_scalar;
    exr_simd.predictor_encode = exr_predictor_encode_scalar;
    exr_simd.adler32 = exr_adler32_scalar;
    exr_simd.zx_join16 = exr_zx_join16_scalar;
    exr_simd.zx_join32 = exr_zx_join32_scalar;
    util_set_scalar();

#if defined(EXR_X86)
    if (caps & EXR_SIMD_AVX2) exr_simd.adler32 = exr_adler32_avx2;
    if (caps & EXR_SIMD_SSE2) {
        exr_simd.interleave = exr_interleave_sse2;
        exr_simd.predictor_decode = exr_predictor_decode_sse2;
        exr_simd.predictor_encode = exr_predictor_encode_sse2;
        exr_simd.zx_join16 = exr_zx_join16_sse2;
        exr_simd.zx_join32 = exr_zx_join32_sse2;
    }
    if (caps & EXR_SIMD_AVX2) exr_simd.interleave = exr_interleave_avx2;
    if (caps & CAP_F16C) {
        exr_simd.half_to_float = exr_half_to_float_f16c;
        exr_simd.float_to_half = exr_float_to_half_f16c;
    }
    util_set_simd(2);
#endif
#if defined(EXR_NEON)
    exr_simd.half_to_float = exr_half_to_float_neon;
    exr_simd.float_to_half = exr_float_to_half_neon;
    exr_simd.interleave = exr_interleave_neon;
    exr_simd.predictor_decode = exr_predictor_decode_neon;
    exr_simd.predictor_encode = exr_predictor_encode_neon;
    util_set_simd(1);
#endif
    exr_once_finish(&state);
}

void exr_simd_force(int level) {
    exr_simd.half_to_float = exr_half_to_float_scalar;
    exr_simd.float_to_half = exr_float_to_half_scalar;
    exr_simd.interleave = exr_interleave_scalar;
    exr_simd.predictor_decode = exr_predictor_decode_scalar;
    exr_simd.predictor_encode = exr_predictor_encode_scalar;
    exr_simd.adler32 = exr_adler32_scalar;
    exr_simd.zx_join16 = exr_zx_join16_scalar;
    exr_simd.zx_join32 = exr_zx_join32_scalar;
    util_set_scalar();
    util_set_simd(level);
#if defined(EXR_X86)
    {
        uint32_t caps = exr_cpu_caps_cached();
        if (level >= 1 && (caps & EXR_SIMD_SSE2)) {
            exr_simd.interleave = exr_interleave_sse2;
            exr_simd.predictor_decode = exr_predictor_decode_sse2;
            exr_simd.predictor_encode = exr_predictor_encode_sse2;
            exr_simd.zx_join16 = exr_zx_join16_sse2;
            exr_simd.zx_join32 = exr_zx_join32_sse2;
        }
        if (level >= 2 && (caps & EXR_SIMD_AVX2)) {
            exr_simd.interleave = exr_interleave_avx2;
            exr_simd.adler32 = exr_adler32_avx2;
        }
        if (level >= 2 && (caps & CAP_F16C)) {
            exr_simd.half_to_float = exr_half_to_float_f16c;
            exr_simd.float_to_half = exr_float_to_half_f16c;
        }
    }
#elif defined(EXR_NEON)
    if (level >= 1) {
        exr_simd.half_to_float = exr_half_to_float_neon;
        exr_simd.float_to_half = exr_float_to_half_neon;
        exr_simd.interleave = exr_interleave_neon;
        exr_simd.predictor_decode = exr_predictor_decode_neon;
        exr_simd.predictor_encode = exr_predictor_encode_neon;
    }
#else
    (void)level;
#endif
}


#if defined(EXR_X86)
#include <immintrin.h>
#define EXR_F16_RND_TRUST (_MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC)
#if defined(__GNUC__) || defined(__clang__)
__attribute__((target("f16c")))
#endif
__m128i sx_cvtps_ph8(__m256 f) {
    return _mm256_cvtps_ph(f, EXR_F16_RND_TRUST);
}
#if defined(__GNUC__) || defined(__clang__)
__attribute__((target("f16c")))
#endif
__m128i sx_cvtps_ph4(__m128 f) {
    return _mm_cvtps_ph(f, EXR_F16_RND_TRUST);
}
#endif
