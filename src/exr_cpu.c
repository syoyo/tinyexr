/*
 * TinyEXR - CPU feature detection + SIMD dispatch table.
 *
 * Runtime CPUID detection (x86) chooses the best available kernel; a scalar
 * implementation is always present as a fallback. NEON is selected at compile
 * time on ARM. The dispatch model follows fpng's CPUID approach.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_contracts.h"
#if defined(_MSC_VER)
#include <intrin.h>
#endif

#define CAP_F16C (1u << 8)

#if defined(EXR_X86)
#if defined(_MSC_VER)
static void cpuidex(int out[4], int leaf, int subleaf) {
    __cpuidex(out, leaf, subleaf);
}
static unsigned long long xgetbv0(void) { return _xgetbv(0); }
#else
#include <cpuid.h>
/* Audited: __get_cpuid_count writes only the four register locals. */
__unsafe static void cpuidex(int out[4], int leaf, int subleaf) {
    unsigned int a, b, c, d;
    if (!__get_cpuid_count((unsigned int)leaf, (unsigned int)subleaf, &a, &b, &c, &d)) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    out[0] = (int)a; out[1] = (int)b; out[2] = (int)c; out[3] = (int)d;
}
/* Audited: reads XCR0 only. */
__unsafe static unsigned long long xgetbv0(void) {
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

/* Only the winning thread writes caps; readers acquire the published state. */
__unsafe static uint32_t cpu_caps_cached(void) {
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
__unsafe static int g_caps_force = -1;

uint32_t exr_cpu_caps(void) {
    uint32_t real = cpu_caps_cached();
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

/* The dispatch table itself (scalar defaults) is defined in exr_simd_table.c:
 * its static initializer of unchecked kernel addresses stays plain C. */

/* Audited: the __unsafe functions below only store kernel addresses into the
 * dispatch table. Every kernel takes (dst, src, n) spans of n elements (the
 * matrix kernel also 9 floats of m) and keeps no pointer; callers in checked
 * files pass bounded spans through small __unsafe wrappers. */

/* Util-module kernels: scalar defaults, then optional SIMD upgrade. Shared by
 * exr_simd_init() and exr_simd_force() so parity tests can pin a tier. */
__unsafe static void util_set_scalar(void) {
    exr_simd.u8_to_f32 = exr_u8_to_f32_scalar;
    exr_simd.u16_to_f32 = exr_u16_to_f32_scalar;
    exr_simd.f32_to_u8 = exr_f32_to_u8_scalar;
    exr_simd.f32_to_u16 = exr_f32_to_u16_scalar;
    exr_simd.axpy = exr_axpy_scalar;
    exr_simd.mat3 = exr_mat3_scalar;
}

__unsafe static void util_set_simd(int level) {
    (void)level;
#if defined(EXR_X86)
    {
        uint32_t caps = cpu_caps_cached();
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

__unsafe void exr_simd_init(void) {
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
    caps = cpu_caps_cached();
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

__unsafe void exr_simd_force(int level) {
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
        uint32_t caps = cpu_caps_cached();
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

uint32_t exr_simd_capabilities(void) {
    return cpu_caps_cached() &
           (EXR_SIMD_SSE2 | EXR_SIMD_SSE41 | EXR_SIMD_AVX2 | EXR_SIMD_NEON);
}

const char *__null_terminated exr_simd_info(void) {
    uint32_t c = cpu_caps_cached();
#if defined(EXR_NEON)
    (void)c;
    return "neon";
#else
    if (c & EXR_SIMD_AVX2) {
        if (c & CAP_F16C) return "avx2+f16c";
        return "avx2";
    }
    if (c & EXR_SIMD_SSE41) return "sse4.1";
    if (c & EXR_SIMD_SSE2) return "sse2";
    return "scalar";
#endif
}
