/*
 * tir - x86 CPU-probe audited helpers (CPUID writes the four register
 * outputs; xgetbv reads XCR0 into two registers and touches no memory).
 * Included only by tir_cpu.c, after <cpuid.h>.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TIR_CPU_TRUST_H
#define TIR_CPU_TRUST_H

#include "../../../src/safec.h"

#if defined(__GNUC__) || defined(__clang__)
__unsafe static inline void cpuidex_(int out[4], int leaf, int subleaf) {
    unsigned int a, b, c, d;
    if (!__get_cpuid_count((unsigned int)leaf, (unsigned int)subleaf, &a, &b,
                           &c, &d)) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    out[0] = (int)a;
    out[1] = (int)b;
    out[2] = (int)c;
    out[3] = (int)d;
}
__unsafe static inline unsigned long long xgetbv0_(void) {
    unsigned int eax, edx;
    __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    return ((unsigned long long)edx << 32) | eax;
}
#endif

#endif /* TIR_CPU_TRUST_H */
