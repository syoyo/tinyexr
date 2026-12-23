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

#if (defined(__GNUC__) || defined(__clang__)) && \
    (defined(__i386__) || defined(__x86_64__))
int tx_cpuid(unsigned leaf, unsigned *a, unsigned *b, unsigned *c, unsigned *d);
int tx_cpuid_count(unsigned leaf, unsigned sub, unsigned *a, unsigned *b,
                   unsigned *c, unsigned *d);
#endif

#endif /* TOCIO_CPUID_TRUST_H */
