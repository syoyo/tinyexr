/*
 * TinyEXR - CPU capability reporting.
 *
 * Runtime CPUID detection (x86) chooses the best available kernel; a scalar
 * implementation is always present as a fallback. NEON is selected at compile
 * time on ARM. The detection, the dispatch-table setup, and the table itself
 * live in exr_simd_table.c (plain C11: CPUID writes and kernel-address stores
 * have no Safe C ownership contract); this unit only reports the cached caps.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_contracts.h"

#define CAP_F16C (1u << 8)

uint32_t exr_simd_capabilities(void) {
    return exr_cpu_caps_cached() &
           (EXR_SIMD_SSE2 | EXR_SIMD_SSE41 | EXR_SIMD_AVX2 | EXR_SIMD_NEON);
}

const char *__null_terminated exr_simd_info(void) {
    uint32_t c = exr_cpu_caps_cached();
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
