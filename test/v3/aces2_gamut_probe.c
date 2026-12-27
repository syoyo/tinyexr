/*
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 * Included after toc_aces2.c by the gamut differential build.
 */
#include <stdio.h>
#include <string.h>

static void gamut_probe_float(float f) {
    uint32_t bits;
    memcpy(&bits, &f, sizeof bits);
    printf(" %08x", bits);
}

int main(void) {
    static const float rec709[8] = {0.64f, 0.33f, 0.3f, 0.6f, 0.15f, 0.06f, 0.3127f, 0.329f};
    static const float p3[8] = {0.68f, 0.32f, 0.265f, 0.69f, 0.15f, 0.06f, 0.3127f, 0.329f};
    static const float rec2020[8] = {0.708f, 0.292f, 0.17f, 0.797f, 0.131f, 0.046f, 0.3127f, 0.329f};
    const float *primaries[] = {AP1_PRIM, AP0_PRIM, rec709, rec709, p3, p3,
                                rec2020, rec2020, rec2020};
    const float peaks[] = {100.0f, 1000.0f, 100.0f, 10000.0f, 500.0f, 4000.0f,
                           48.0f, 108.0f, 1000.0f};
    for (int t = 0; t < 9; ++t) {
        toc_jmh in, reach, out;
        toc_aces2 a;
        float rgb[8][3], limiting[8][3], reachable[8][3], sorted[12];
        if (!init_jmh(&in, AP0_PRIM) || !init_jmh(&reach, AP1_PRIM) ||
            !init_jmh(&out, primaries[t])) return 1;
        init_tonescale(&a, peaks[t]);
        float j = Y_to_J(peaks[t], &in);
        build_reach_corners(reachable, &reach, j, a.ts_fwd_limit);
        build_limiting_corners(rgb, limiting, &out, peaks[t]);
        if (!hues_ascend(reachable) || !hues_ascend(limiting)) return 1;
        unsigned n = extract_sorted_hues(sorted, reachable, limiting);
        printf("%d", t);
        for (int i = 0; i < 8; ++i)
            for (int k = 0; k < 3; ++k) gamut_probe_float(reachable[i][k]);
        for (int i = 0; i < 8; ++i)
            for (int k = 0; k < 3; ++k) gamut_probe_float(limiting[i][k]);
        printf(" %u", n);
        for (unsigned i = 0; i < n; ++i) gamut_probe_float(sorted[i]);
        float table[TOC_ACES2_TSIZE];
        if (!build_hue_table(table, sorted, n)) return 1;
        for (int i = 0; i < TOC_ACES2_TSIZE; ++i) gamut_probe_float(table[i]);
        memcpy(a.hue_table, table, sizeof table);
        build_cusp_table(&a, rgb, limiting, &out);
        init_chroma(&a, peaks[t]);
        a.limit_J_max = j;
        a.mid_J = Y_to_J(a.ts_c_t * A2_REF_LUM, &in);
        a.focus_dist = A2_FOCUS_DISTANCE + A2_FOCUS_DISTANCE * A2_FOCUS_DISTANCE_SCALING * a.ts_log_peak;
        a.lower_hull_gamma_inv = 1.0f / (1.14f + 0.07f * a.ts_log_peak);
        make_upper_hull_gamma(&a, &out, peaks[t]);
        for (int i = 0; i < TOC_ACES2_TSIZE; ++i) {
            gamut_probe_float(a.cusp_J[i]);
            gamut_probe_float(a.cusp_M[i]);
            gamut_probe_float(a.cusp_g[i]);
        }
        putchar('\n');
    }
    return 0;
}
