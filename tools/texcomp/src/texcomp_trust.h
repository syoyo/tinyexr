/*
 * TinyEXR texcomp - CPUID trust helpers.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef TINYEXR_TEXCOMP_TRUST_H
#define TINYEXR_TEXCOMP_TRUST_H

#include "safec.h"
#include <string.h>

#if defined(TC_X86) && !defined(_MSC_VER)
#include <cpuid.h>
#endif

#if defined(TC_X86)
static inline void tc_cpuidex_trust(int out[4], int leaf, int subleaf) {
    unsigned int a, b, c, d;
    int ok = __get_cpuid_count((unsigned int)leaf, (unsigned int)subleaf, &a, &b,
                               &c, &d);
    if (!ok) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    out[0] = (int)a;
    out[1] = (int)b;
    out[2] = (int)c;
    out[3] = (int)d;
}
#endif /* TC_X86 */

static inline void tc_bc7_options_zero_trust(tc_bc7_options *opt) {
    *opt = (tc_bc7_options){0};
}
static inline void tc_astc_options_zero_trust(tc_astc_options *opt) {
    *opt = (tc_astc_options){0};
}
#if defined(TC_X86)
static inline unsigned long long tc_xgetbv0_trust(void) {
    return tc_xgetbv0_raw();
}
#endif /* TC_X86 */

#endif /* TINYEXR_TEXCOMP_TRUST_H */
