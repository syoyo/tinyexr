/*
 * TinyEXR - spectral Fourier transcendental polynomial vectors for the Lean
 * model (lean/Exr/SpectralTranscend.lean, lean/SpectralTranscendCheck.lean).
 * Format: <x_hex> <sinSmall_hex> <cosSmall_hex> <expPoly_hex>
 *         <reduced_hex> <sincos_sin_hex> <sincos_cos_hex> (binary64 bits)
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "exr_math_impl.h"

static uint64_t bits(double x) { uint64_t u; memcpy(&u, &x, 8); return u; }
static double from_bits(uint64_t u) { double x; memcpy(&x, &u, 8); return x; }

int main(void) {
    static const uint64_t in_bits[] = {
        0x0000000000000000ULL, 0x8000000000000000ULL,
        0x3fb999999999999aULL, 0xbfb999999999999aULL,
        0x3fc999999999999aULL, 0xbfc999999999999aULL,
        0x3fe0000000000000ULL, 0xbfe0000000000000ULL,
        0x3fe6666666666666ULL, 0xbfe6666666666666ULL,
        0x3fe921fb54442d18ULL, 0xbfe921fb54442d18ULL,
        0x3fd62e42fefa39efULL, 0xbfd62e42fefa39efULL,
        0x3ff0000000000000ULL, 0xbff0000000000000ULL,
        0x3fa1c3f7f1d0a3e7ULL, 0xbfd4f3c2b8a1d7e9ULL,
        0x3fc5555555555555ULL, 0xbfd0000000000000ULL,
        0x3ff921fb54442d18ULL, 0xbff921fb54442d18ULL,
        0x400921fb54442d18ULL, 0xc00921fb54442d18ULL,
        0x401921fb54442d18ULL, 0xc01921fb54442d18ULL,
        0x4014000000000000ULL, 0xc014000000000000ULL,
        0x4024000000000000ULL, 0xc024000000000000ULL,
        0x4059000000000000ULL, 0xc059000000000000ULL,
        0x408f400000000000ULL, 0xc08f400000000000ULL
    };
    for (size_t i = 0; i < sizeof(in_bits) / sizeof(in_bits[0]); ++i) {
        double x = from_bits(in_bits[i]);
        double qd = exr_math_i_floor64(x * EXR_MATH_I_2OPI + 0.5);
        int q = (int)qd;
        double r = x - (double)q * EXR_MATH_I_PIO2_HI;
        r -= (double)q * EXR_MATH_I_PIO2_LO;
        double sn, cs;
        exr_math_i_sincos64(x, &sn, &cs);
        printf("%016llx %016llx %016llx %016llx %016llx %016llx %016llx\n",
               (unsigned long long)in_bits[i],
               (unsigned long long)bits(exr_math_i_sin_small(x)),
               (unsigned long long)bits(exr_math_i_cos_small(x)),
               (unsigned long long)bits(exr_math_i_exp_poly(x)),
               (unsigned long long)bits(r),
               (unsigned long long)bits(sn),
               (unsigned long long)bits(cs));
    }
    return 0;
}
