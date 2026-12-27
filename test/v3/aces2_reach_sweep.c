/*
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 * Included after toc_aces2.c to inspect the search used by gamut setup.
 */
#include <stdio.h>
#include <string.h>

int main(void) {
    toc_jmh in, reach;
    unsigned max_steps = 0;
    if (!init_jmh(&in, AP0_PRIM) || !init_jmh(&reach, AP1_PRIM)) return 1;
    for (unsigned peak = 1; peak <= 10000; ++peak) {
        toc_aces2 a;
        float limA, maxsrc, expected[6][3], actual[8][3];
        unsigned mn = 0;
        init_tonescale(&a, (float)peak);
        limA = J_to_achromatic_n(Y_to_J((float)peak, &in), reach.inv_cz);
        maxsrc = a.ts_fwd_limit;
        printf("%u", peak);
        for (unsigned i = 0; i < 6; ++i) {
            float lower = 0.0f, upper = maxsrc, v[3];
            unsigned steps = 0;
            uint32_t bits;
            unit_cube_corner(i, v);
            while ((upper - lower) > A2_REACH_TOL) {
                float test, c[3], aab[3];
                if (++steps >= 64) {
                    fprintf(stderr, "search exhausted: peak %u corner %u\n", peak, i);
                    return 1;
                }
                test = (lower + upper) / 2.0f;
                c[0] = test * v[0]; c[1] = test * v[1]; c[2] = test * v[2];
                rgb_to_aab(c, &reach, aab);
                if (aab[0] < limA) lower = test;
                else upper = test;
                if (aab[0] == limA) break;
            }
            if (steps > max_steps) max_steps = steps;
            {
                float c[3], aab[3];
                c[0] = upper * v[0]; c[1] = upper * v[1]; c[2] = upper * v[2];
                rgb_to_aab(c, &reach, aab);
                aab_to_jmh(aab, &reach, expected[i]);
                if (expected[i][2] < expected[mn][2]) mn = i;
            }
            memcpy(&bits, &upper, sizeof bits);
            printf(" %u", bits);
        }
        /* Check the bounded instrumentation against the actual C helper. */
        build_reach_corners(actual, &reach, Y_to_J((float)peak, &in), maxsrc);
        for (unsigned i = 0; i < 6; ++i) {
            if (memcmp(actual[i + 1], expected[(i + mn) % 6], sizeof expected[0])) {
                fprintf(stderr, "C helper mismatch: peak %u corner %u\n", peak, i);
                return 1;
            }
        }
        putchar('\n');
    }
    fprintf(stderr, "reach sweep: 60000 searches, max %u iterations\n", max_steps);
    return 0;
}
