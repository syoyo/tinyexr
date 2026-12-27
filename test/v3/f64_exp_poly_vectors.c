/*
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "exr_math_impl.h"

int main(int argc, char **argv) {
    FILE *out = argc > 1 ? fopen(argv[1], "w") : stdout;
    if (!out) return 1;
    {
        /* Same literals as the expf/exp64 split reduction in the header. */
        double hi = 6.93147180369123816490e-01;
        double lo = 1.90821492927058770002e-10;
        uint64_t hib, lob;
        memcpy(&hib, &hi, sizeof hib);
        memcpy(&lob, &lo, sizeof lob);
        fprintf(out, "constants %016" PRIx64 " %016" PRIx64 "\n", hib, lob);
    }
    for (int i = -5000; i <= 5000; ++i) {
        double x = (double)i * (0.35 / 5000.0);
        double y = exr_math_i_exp_poly(x);
        float z = (float)y;
        uint64_t xb, yb;
        uint32_t zb;
        memcpy(&xb, &x, sizeof xb);
        memcpy(&yb, &y, sizeof yb);
        memcpy(&zb, &z, sizeof zb);
        fprintf(out, "%016" PRIx64 " %016" PRIx64 " %08" PRIx32 "\n", xb, yb, zb);
    }
    if (out != stdout && fclose(out) != 0) return 1;
    return 0;
}
