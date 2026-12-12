/*
 * nanojpxl - the few functions of <math.h> the lossy decoder needs.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef NANOJPXL_MATH_H_
#define NANOJPXL_MATH_H_

#include <stdint.h>

static inline float nj_fabsf(float x) { return x < 0 ? -x : x; }

static inline double nj_sqrt(double x) {
    union { double d; uint64_t u; } v;
    int i;
    if (!(x > 0)) return 0;
    v.d = x;
    v.u = (v.u >> 1) + ((uint64_t)1023 << 51); /* halve the exponent */
    for (i = 0; i < 5; ++i) v.d = 0.5 * (v.d + x / v.d);
    return v.d;
}
static inline float nj_sqrtf(float x) { return (float)nj_sqrt((double)x); }

/* log2 of a positive finite x. */
static inline double nj_log2(double x) {
    union { double d; uint64_t u; } v;
    double m, t, t2, sum, term;
    int e, k;
    v.d = x;
    e = (int)(v.u >> 52) - 1023;
    v.u = (v.u & 0x000fffffffffffffull) | 0x3ff0000000000000ull;
    m = v.d;
    if (m > 1.4142135623730951) { m *= 0.5; ++e; }
    t = (m - 1) / (m + 1); /* ln m = 2 atanh t, |t| < 0.172 */
    t2 = t * t;
    sum = 0;
    term = t;
    for (k = 1; k < 20; k += 2) { sum += term / k; term *= t2; }
    return e + 2 * sum * 1.4426950408889634;
}

static inline double nj_exp2(double x) {
    union { double d; uint64_t u; } v;
    double f, sum, term;
    int64_t n;
    int k;
    if (x > 1023) x = 1023;
    if (!(x > -1022)) return 0;
    n = (int64_t)(x < 0 ? x - 0.5 : x + 0.5);
    f = (x - (double)n) * 0.6931471805599453;
    sum = 1;
    term = 1;
    for (k = 1; k < 14; ++k) { term *= f / k; sum += term; }
    v.u = (uint64_t)(n + 1023) << 52;
    return sum * v.d;
}

/* x^y for x >= 0, which is all the decoder asks for. */
static inline float nj_powf(float x, float y) {
    if (y == 0) return 1;
    if (!(x > 0)) return 0;
    return (float)nj_exp2((double)y * nj_log2((double)x));
}

static inline float nj_cbrtf(float x) {
    const float a = nj_fabsf(x);
    double r;
    if (!(a > 0)) return x;
    r = nj_exp2(nj_log2((double)a) / 3);
    return (float)(x < 0 ? -r : r);
}

/* cos for arguments of a few turns. */
static inline double nj_cos(double x) {
    const double pi = 3.14159265358979323846;
    double sum = 1, term = 1;
    int k;
    if (x < 0) x = -x;
    while (x > pi) x -= 2 * pi;
    for (k = 1; k < 13; ++k) {
        term *= -x * x / ((2 * k - 1) * (2 * k));
        sum += term;
    }
    return sum;
}

#endif /* NANOJPXL_MATH_H_ */
