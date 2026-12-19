/*
 * Binary64 literal conversion vectors for the Fourier transcendental core
 * (lean/Exr/SpectralRound.lean + lean/SpectralRoundCheck.lean).
 * Prints the IEEE-754 bit pattern emitted by the C compiler for every
 * coefficient/constant literal used by the C sin_small/cos_small/exp_poly and
 * Cody-Waite range reduction, plus packed binary64 finite/zero decompositions
 * (normal, subnormal, signed zero) checked against the Lean binary64 unpack
 * model.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void emit(const char *name, double v) {
    uint64_t u = 0;
    memcpy(&u, &v, sizeof u);
    printf("L %s %" PRIu64 "\n", name, u);
}

static void emitFiniteBits(const char *name, uint64_t bits) {
    uint64_t sign = bits >> 63;
    uint64_t exp_field = (bits >> 52) & 0x7ffu;
    uint64_t frac = bits & ((UINT64_C(1) << 52) - 1);
    uint64_t mantissa;
    int exponent;
    if (exp_field == 0) {
        mantissa = frac;
        exponent = -1074;
    } else {
        mantissa = (UINT64_C(1) << 52) | frac;
        exponent = (int)exp_field - 1075;
    }
    printf("F %s %" PRIu64 " %" PRIu64 " %" PRIu64 " %d\n", name, bits, sign,
           mantissa, exponent);
}

static void emitZeroBits(const char *name, uint64_t bits) {
    printf("Z %s %" PRIu64 " %" PRIu64 "\n", name, bits, bits >> 63);
}

static uint64_t bitsOf(double v) {
    uint64_t u = 0;
    memcpy(&u, &v, sizeof u);
    return u;
}

static void emitFinite(const char *name, double v) {
    emitFiniteBits(name, bitsOf(v));
}

static uint64_t round_rng = 0x243f6a8885a308d3ULL;
static uint64_t rrnd(void) {
    uint64_t z = (round_rng += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

static uint64_t nearest_even_shift(uint64_t m, int n) {
    if (n <= 0) return m;
    uint64_t q = m >> n;
    uint64_t rem = m & ((UINT64_C(1) << n) - 1);
    uint64_t half = UINT64_C(1) << (n - 1);
    if (rem > half || (rem == half && (q & 1ULL) != 0)) q++;
    return q;
}

static void emitRoundVectors(void) {
    int n;
    for (n = 0; n <= 53; ++n) {
        uint64_t m = rrnd() & ((UINT64_C(1) << 53) - 1);
        if (n >= 1) {
            uint64_t q = rrnd() & ((UINT64_C(1) << 20) - 1);
            uint64_t remkind = rrnd() % 3u;
            uint64_t low = n == 1 ? 0 : (rrnd() & ((UINT64_C(1) << (n - 1)) - 1));
            uint64_t r = remkind == 0 ? UINT64_C(1) << (n - 1)
                       : remkind == 1 ? ((UINT64_C(1) << (n - 1)) + low)
                       : (low % (UINT64_C(1) << (n - 1)));
            if (r >= (UINT64_C(1) << n)) r = (UINT64_C(1) << n) - 1;
            m = (q << n) | r;
        }
        printf("R %" PRIu64 " %d %" PRIu64 "\n", m, n, nearest_even_shift(m, n));
    }
    /* Explicit edge ties (even/odd quotient) and zero shift. */
    printf("R %" PRIu64 " %d %" PRIu64 "\n", UINT64_C(0), 0, UINT64_C(0));
    printf("R %" PRIu64 " %d %" PRIu64 "\n", UINT64_C(1), 0, UINT64_C(1));
    printf("R %" PRIu64 " %d %" PRIu64 "\n", UINT64_C(3), 1, nearest_even_shift(3, 1));
    printf("R %" PRIu64 " %d %" PRIu64 "\n", UINT64_C(5), 1, nearest_even_shift(5, 1));
    printf("R %" PRIu64 " %d %" PRIu64 "\n", UINT64_C(1) << 52, 52, nearest_even_shift(UINT64_C(1) << 52, 52));
    printf("R %" PRIu64 " %d %" PRIu64 "\n", (UINT64_C(1) << 52) + (UINT64_C(1) << 51), 52,
           nearest_even_shift((UINT64_C(1) << 52) + (UINT64_C(1) << 51), 52));
}


static int finite_bits(uint64_t b) {
    return ((b >> 52) & 0x7ffu) != 0x7ffu;
}

static void emitDiv(uint64_t a, uint64_t b) {
    double x, y;
    memcpy(&x, &a, sizeof x);
    memcpy(&y, &b, sizeof y);
    double r = x / y;
    uint64_t rb = bitsOf(r);
    if (!finite_bits(rb)) return;
    printf("V %" PRIu64 " %" PRIu64 " %" PRIu64 "\n", a, b, rb);
}

static void emitDivisionVectors(void) {
    static const uint64_t handy[] = {
        UINT64_C(0x0000000000000000),
        UINT64_C(0x0000000000000001),
        UINT64_C(0x0000000000000002),
        UINT64_C(0x0000000000000003),
        UINT64_C(0x0000000000000005),
        UINT64_C(0x000fffffffffffff),
        UINT64_C(0x0010000000000000),
        UINT64_C(0x3ff0000000000000),
        UINT64_C(0x4000000000000000),
        UINT64_C(0x4008000000000000),
        UINT64_C(0x400921fb54442d18),
        UINT64_C(0x7fefffffffffffff),
        UINT64_C(0x8000000000000000),
        UINT64_C(0x8000000000000001),
        UINT64_C(0x8000000000000003),
        UINT64_C(0xbff0000000000000),
        UINT64_C(0xc008000000000000)
    };
    size_t n = sizeof handy / sizeof handy[0];
    for (size_t i = 0; i < n; ++i)
        for (size_t j = 0; j < n; ++j)
            if (i != j) emitDiv(handy[i], handy[j]);
    for (int k = 0; k < 120; ++k) {
        uint64_t a = rrnd(), b = rrnd();
        /* Moderate exponent fields keep most random quotients finite. */
        uint64_t ea = 0x380u + (rrnd() % 0x300u);
        uint64_t eb = 0x380u + (rrnd() % 0x300u);
        a = (a & ~(UINT64_C(0x7ff) << 52)) | ((ea & 0x7ffu) << 52);
        b = (b & ~(UINT64_C(0x7ff) << 52)) | ((eb & 0x7ffu) << 52);
        emitDiv(a, b);
    }
}


static int is_nan_bits(uint64_t b) {
    return ((b >> 52) & 0x7ffu) == 0x7ffu &&
           (b & ((UINT64_C(1) << 52) - 1)) != 0;
}

static void emitSpecOp(char op, uint64_t ab, uint64_t bb) {
    double a, b;
    memcpy(&a, &ab, sizeof a);
    memcpy(&b, &bb, sizeof b);
    volatile double va = a, vb = b;
    double r;
    switch (op) {
        case '+': r = va + vb; break;
        case '-': r = va - vb; break;
        case '*': r = va * vb; break;
        default: r = va / vb; break;
    }
    uint64_t rb = bitsOf(r);
    if (is_nan_bits(rb)) rb = UINT64_C(0x7ff8000000000000);
    printf("W %c %" PRIu64 " %" PRIu64 " %" PRIu64 "\n", op, ab, bb, rb);
}

static void emitSpecialOpVectors(void) {
    static const uint64_t vals[] = {
        UINT64_C(0x0000000000000000), /* +0 */
        UINT64_C(0x8000000000000000), /* -0 */
        UINT64_C(0x7ff0000000000000), /* +inf */
        UINT64_C(0xfff0000000000000), /* -inf */
        UINT64_C(0x7ff8000000000000), /* qNaN */
        UINT64_C(0x3ff0000000000000), /* 1 */
        UINT64_C(0xbff0000000000000), /* -1 */
        UINT64_C(0x4000000000000000), /* 2 */
        UINT64_C(0x0000000000000001), /* min subnormal */
        UINT64_C(0x8000000000000001), /* -min subnormal */
        UINT64_C(0x7fefffffffffffff)  /* max finite */
    };
    static const char ops[] = {'+', '-', '*', '/'};
    size_t nv = sizeof vals / sizeof vals[0];
    for (size_t oi = 0; oi < sizeof ops; ++oi)
        for (size_t i = 0; i < nv; ++i)
            for (size_t j = 0; j < nv; ++j)
                emitSpecOp(ops[oi], vals[i], vals[j]);
}

int main(void) {
    /* sin_small coefficients */
    emit("sin_15", -1.0 / 1307674368000.0);
    emit("sin_13", 1.0 / 6227020800.0);
    emit("sin_11", -1.0 / 39916800.0);
    emit("sin_9", 1.0 / 362880.0);
    emit("sin_7", -1.0 / 5040.0);
    emit("sin_5", 1.0 / 120.0);
    emit("sin_3", -1.0 / 6.0);
    /* cos_small coefficients */
    emit("cos_14", -1.0 / 87178291200.0);
    emit("cos_12", 1.0 / 479001600.0);
    emit("cos_10", -1.0 / 3628800.0);
    emit("cos_8", 1.0 / 40320.0);
    emit("cos_6", -1.0 / 720.0);
    emit("cos_4", 1.0 / 24.0);
    emit("cos_2", -0.5);
    /* exp_poly coefficients */
    emit("exp_16", 1.0 / 20922789888000.0);
    emit("exp_15", 1.0 / 1307674368000.0);
    emit("exp_14", 1.0 / 87178291200.0);
    emit("exp_13", 1.0 / 6227020800.0);
    emit("exp_12", 1.0 / 479001600.0);
    emit("exp_11", 1.0 / 39916800.0);
    emit("exp_10", 1.0 / 3628800.0);
    emit("exp_9", 1.0 / 362880.0);
    emit("exp_8", 1.0 / 40320.0);
    emit("exp_7", 1.0 / 5040.0);
    emit("exp_6", 1.0 / 720.0);
    emit("exp_5", 1.0 / 120.0);
    emit("exp_4", 1.0 / 24.0);
    emit("exp_3", 1.0 / 6.0);
    emit("exp_2", 1.0 / 2.0);
    emit("exp_1", 1.0);
    /* Cody-Waite / quadrant constants */
    emit("pio2_hi", 1.570796326794896558e+00);
    emit("pio2_lo", 6.123233995736766036e-17);
    emit("two_over_pi", 0.63661977236758134308);
    /* Packed binary64 unpack vectors for the Lean Float.Model bridge. */
    emitZeroBits("zero_pos", UINT64_C(0x0000000000000000));
    emitZeroBits("zero_neg", UINT64_C(0x8000000000000000));
    emitFiniteBits("min_subnormal", UINT64_C(0x0000000000000001));
    emitFiniteBits("neg_min_subnormal", UINT64_C(0x8000000000000001));
    emitFiniteBits("max_subnormal", UINT64_C(0x000fffffffffffff));
    emitFiniteBits("min_normal", UINT64_C(0x0010000000000000));
    emitFiniteBits("one", UINT64_C(0x3ff0000000000000));
    emitFiniteBits("neg_one", UINT64_C(0xbff0000000000000));
    emitFiniteBits("pi_approx", UINT64_C(0x400921fb54442d18));
    emitFinite("pio2_hi", 1.570796326794896558e+00);
    emitFinite("pio2_lo", 6.123233995736766036e-17);
    emitFinite("two_over_pi", 0.63661977236758134308);
    emitFinite("sin_3", -1.0 / 6.0);
    emitFinite("exp_16", 1.0 / 20922789888000.0);
    emitRoundVectors();
    emitDivisionVectors();
    emitSpecialOpVectors();
    return 0;
}
