/*
 * tocio - x86 CPUID audited helpers (the cpuid.h helpers only write
 * the four register outputs). Included only by toc_interp_simd_x86.c,
 * after <cpuid.h>.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_CPUID_TRUST_H
#define TOCIO_CPUID_TRUST_H

#include "../../../src/safec.h"

#if defined(__GNUC__) || defined(__clang__)
__unsafe static inline int tx_cpuid(unsigned leaf, unsigned *a, unsigned *b,
                                    unsigned *c, unsigned *d) {
    return __get_cpuid(leaf, a, b, c, d);
}
__unsafe static inline int tx_cpuid_count(unsigned leaf, unsigned sub, unsigned *a,
                                          unsigned *b, unsigned *c, unsigned *d) {
    return __get_cpuid_count(leaf, sub, a, b, c, d);
}
#endif

#endif /* TOCIO_CPUID_TRUST_H */
