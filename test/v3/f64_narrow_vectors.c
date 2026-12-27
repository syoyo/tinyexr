/*
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint64_t state = UINT64_C(0x42b439e7a5d110e3);
static uint64_t next_bits(void) {
    uint64_t x = (state += UINT64_C(0x9e3779b97f4a7c15));
    x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
    return x ^ (x >> 31);
}
static void emit(FILE *out, uint64_t bits) {
    double d;
    float f;
    uint32_t result;
    memcpy(&d, &bits, sizeof d);
    f = (float)d;
    memcpy(&result, &f, sizeof result);
    fprintf(out, "%016" PRIx64 " %08" PRIx32 "\n", bits, result);
}
int main(int argc, char **argv) {
    static const uint64_t edges[] = {
        UINT64_C(0), UINT64_C(0x8000000000000000),
        UINT64_C(0x3ff0000000000000), UINT64_C(0x3ff0000010000000),
        UINT64_C(0x3ff0000030000000), UINT64_C(0x3690000000000000),
        UINT64_C(0x36a0000000000000), UINT64_C(0x36a8000000000000),
        UINT64_C(0x47efffffe0000000), UINT64_C(0x47effffff0000000),
        UINT64_C(0x7ff0000000000000), UINT64_C(0xfff0000000000000)
    };
    FILE *out = argc > 1 ? fopen(argv[1], "w") : stdout;
    if (!out) return 1;
    for (size_t i = 0; i < sizeof edges / sizeof edges[0]; ++i) emit(out, edges[i]);
    for (unsigned i = 0; i < 50000; ++i) {
        uint64_t bits = next_bits();
        if ((bits & UINT64_C(0x7ff0000000000000)) == UINT64_C(0x7ff0000000000000))
            bits ^= UINT64_C(0x0010000000000000); /* keep NaN payloads out */
        emit(out, bits);
    }
    /* Halfway cases and their immediate binary64 neighbours exercise
     * round-to-nearest-even for both signs across the binary32 range. */
    for (unsigned i = 0; i < 10000; ++i) {
        uint32_t lo = (uint32_t)(next_bits() % UINT64_C(0x7f7fffff));
        uint32_t hi = lo + 1;
        float a, b;
        double mid;
        uint64_t bits;
        memcpy(&a, &lo, sizeof a);
        memcpy(&b, &hi, sizeof b);
        mid = ((double)a + (double)b) * 0.5;
        memcpy(&bits, &mid, sizeof bits);
        for (int delta = -1; delta <= 1; ++delta) {
            uint64_t value = (uint64_t)((int64_t)bits + delta);
            emit(out, value);
            emit(out, value | UINT64_C(0x8000000000000000));
        }
    }
    if (out != stdout && fclose(out) != 0) return 1;
    return 0;
}
