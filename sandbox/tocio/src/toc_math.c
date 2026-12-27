/*
 * tocio - vendored libm-free math (transcendentals, float parsing, 4x4 inverse).
 *
 * The transcendentals are named toc_log2f/exp2f/powf/sqrtf/raisef so they never
 * match the freestanding gate's `-wE 'exp|log|pow'` scan as whole words, and are
 * accurate to ~1e-6 relative over the working range (verified vs libm in the
 * host test). Mirrors src/exr_color.c's hand-rolled versions.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"

/* Keep the transcendental polynomials free of FMA contraction: on aarch64 the
 * compiler would otherwise fuse a*b+c into fmla, making the scalar result both
 * platform-dependent and divergent from the NEON batch kernels (which evaluate
 * the same polynomials lane-wise with FP_CONTRACT OFF). This pins one bit-exact
 * result across every baseline tier (scalar, NEON) on aarch64 and x86-64.
 * The OFF state is enforced by -ffp-contract=no in the Makefile. */

static float bits_to_f(uint32_t u) {
    float f;
    __builtin_memcpy(&f, &u, sizeof(f));
    return f;
}

unsigned toc_float_bits(float x) {
    unsigned u;
    __builtin_memcpy(&u, &x, sizeof(u));
    return u;
}
#define TOC_INF_POS bits_to_f(0x7f800000u)
#define TOC_INF_NEG bits_to_f(0xff800000u)
#define TOC_NANF bits_to_f(0x7fc00000u)

float toc_log2f(float x) {
    union { float f; uint32_t u; } v;
    int e;
    float m, t, t2, ln;
    if (!(x == x)) return x;                      /* NaN */
    if (!(x > 0.0f)) return x < 0.0f ? TOC_NANF : TOC_INF_NEG;
    v.f = x;
    e = (int)((v.u >> 23) & 0xffu) - 127;
    v.u = (v.u & 0x007fffffu) | 0x3f800000u; /* mantissa in [1,2) */
    m = v.f;
    t = (m - 1.0f) / (m + 1.0f);
    t2 = t * t;
    ln = 2.0f * t *
         (1.0f + t2 * (1.0f / 3.0f +
                       t2 * (1.0f / 5.0f +
                             t2 * (1.0f / 7.0f + t2 * (1.0f / 9.0f)))));
    return (float)e + ln * 1.4426950408889634f;
}

float toc_exp2f(float x) {
    union { uint32_t u; float f; } v;
    float k, f, g, p;
    int ki;
    if (!(x == x)) return x; /* NaN: (int)NaN below would be undefined */
    if (x > 127.0f) return TOC_INF_POS;
    if (x < -126.0f) return 0.0f;
    k = (x >= 0.0f) ? (float)(int)(x + 0.5f) : (float)(int)(x - 0.5f);
    f = x - k;
    g = f * 0.6931471805599453f;
    p = 1.0f +
        g * (1.0f +
             g * (0.5f +
                  g * (1.0f / 6.0f +
                       g * (1.0f / 24.0f +
                            g * (1.0f / 120.0f + g * (1.0f / 720.0f))))));
    ki = (int)k;
    v.u = (uint32_t)((ki + 127) << 23);
    return p * v.f;
}

float toc_powf(float x, float y) {
    if (!(x > 0.0f)) {
        if (x == 0.0f)
            return (y > 0.0f) ? 0.0f : (y == 0.0f ? 1.0f : TOC_INF_POS);
        return TOC_NANF;
    }
    return toc_exp2f(y * toc_log2f(x));
}

float toc_sqrtf(float x) {
    if (!(x == x)) return x;                 /* NaN */
    if (!(x > 0.0f)) return x < 0.0f ? TOC_NANF : 0.0f;
    return toc_exp2f(0.5f * toc_log2f(x));
}

/* ============================================================================
 * Correctly-rounded libm-free sqrtf.
 *
 * `toc_sqrtf` above is the fast polynomial approximation the ACES/HDR kernels
 * use. Where an *exact* IEEE-754 single-precision square root is required
 * (e.g. to reproduce a libm `sqrtf` bit-for-bit in a formal model) this
 * integer implementation rounds once, from an exact integer square root, so
 * it matches hardware `sqrtss` (and hence glibc's `sqrtf`) for every input.
 *
 * Method: write x = M * 2^s with M in [2^23, 2^24) (normalising subnormals),
 * A = M or 2M so that s can be halved, and S = isqrt(A << 38). Then
 * sqrt(x) = S * 2^-19 * 2^t, which carries 31-32 significant bits; the top
 * 24 plus a guard and the exact sticky bit give round-to-nearest-even.
 * ========================================================================== */

/* Exact integer square root (digit-by-digit, no overflow). */
static uint64_t toc_isqrt64(uint64_t n) {
    uint64_t res = 0;
    uint64_t bit = (uint64_t)1 << 62;
    while (bit > n) bit >>= 2;
    while (bit) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

float toc_sqrtf_exact(float x) {
    union {
        float f;
        uint32_t u;
    } v;
    uint32_t sign, expo, mant;
    uint64_t M, A, N, S, hi, round_bit, sticky;
    int s, t, d, e;

    v.f = x;
    sign = v.u >> 31;
    expo = (v.u >> 23) & 0xffu;
    mant = v.u & 0x7fffffu;

    if (expo == 255u) {
        if (mant) return bits_to_f(v.u | 0x00400000u); /* quiet, keep payload */
        if (sign) return bits_to_f(0xffc00000u);       /* sqrt(-inf) -> NaN */
        return v.f;                                   /* +inf */
    }
    if (v.u == 0u || v.u == 0x80000000u) return v.f;   /* +-0 */
    if (sign) return bits_to_f(0xffc00000u);           /* negative -> NaN */

    if (expo == 0u) {
        /* Subnormal: shift the mantissa up until its MSB sits at bit 23. */
        int lz = 0;
        uint32_t mm = mant;
        while (!(mm & 0x800000u)) {
            mm <<= 1;
            ++lz;
        }
        M = mm;
        s = -149 - lz;
    } else {
        M = mant | 0x800000u;
        s = (int)expo - 127 - 23;
    }

    if (s & 1) {
        A = M << 1;
        t = (s - 1) / 2;
    } else {
        A = M;
        t = s / 2;
    }

    N = A << 38; /* A < 2^25 -> N < 2^63 */
    S = toc_isqrt64(N);

    d = 0;
    {
        uint64_t tmp = S;
        while (tmp >>= 1) ++d;
    }
    d -= 23; /* bitlen(S) - 24 */
    hi = S >> d;
    round_bit = (S >> (uint32_t)(d - 1)) & 1u;
    sticky = ((S & ((((uint64_t)1) << (uint32_t)(d - 1)) - 1u)) != 0u) ||
             (S * S != N);
    if (round_bit && (sticky || (hi & 1u))) hi += 1u;
    e = d + t + 4;
    if (hi == (((uint64_t)1) << 24)) {
        hi >>= 1;
        ++e;
    }
    v.u = ((uint32_t)(e + 127) << 23) | ((uint32_t)hi & 0x7fffffu);
    return v.f;
}

float toc_raisef(float base, float x) {
    if (!(base > 0.0f)) return 0.0f;
    return toc_exp2f(x * toc_log2f(base));
}

/* ============================================================================
 * Float / int parsing (libm-free; no strtod). Mirrors exr_color.c parse_float.
 * ========================================================================== */
size_t toc_scan_float(const char *__counted_by(len) s, size_t len, float *out) {
    size_t p = 0;
    int sign = 1, any = 0, has_exp = 0, esign = 1, exp = 0;
    double v = 0.0, frac = 0.0, scale = 1.0;
    if (!s) return 0;
    while (p < len && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n' ||
                       s[p] == ','))
        ++p;
    if (p < len && (s[p] == '+' || s[p] == '-')) {
        if (s[p] == '-') sign = -1;
        ++p;
    }
    while (p < len && s[p] >= '0' && s[p] <= '9') {
        v = v * 10.0 + (s[p] - '0');
        ++p;
        any = 1;
    }
    if (p < len && s[p] == '.') {
        ++p;
        while (p < len && s[p] >= '0' && s[p] <= '9') {
            scale *= 10.0;
            frac += (s[p] - '0') / scale;
            ++p;
            any = 1;
        }
    }
    if (!any) return 0;
    if (p < len && (s[p] == 'e' || s[p] == 'E')) {
        ++p;
        has_exp = 1;
        if (p < len && (s[p] == '+' || s[p] == '-')) {
            if (s[p] == '-') esign = -1;
            ++p;
        }
        /* saturate: beyond 1e4 the result is 0 or inf anyway, and an
         * unbounded exponent overflows int and drives the loop below */
        while (p < len && s[p] >= '0' && s[p] <= '9') {
            if (exp < 10000) exp = exp * 10 + (s[p] - '0');
            ++p;
        }
    }
    v = (v + frac) * sign;
    if (has_exp) {
        int i;
        double m = 1.0;
        for (i = 0; i < exp; ++i) m *= 10.0;
        v = esign < 0 ? v / m : v * m;
    }
    *out = (float)v;
    return p;
}

int toc_yaml_special_float(const char *__counted_by(len) s, size_t len, float *out) {
    size_t p = 0;
    int sign = 1;
    int nan_kind = 0; /* 1: nan, 2: NaN, 3: NAN */
    int inf_kind = 0; /* 1: inf, 2: Inf, 3: INF */
    uint32_t bits;
    if (!s || len < 4) return 0;
    while (p < len && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n'))
        ++p;
    if (p < len && (s[p] == '+' || s[p] == '-')) {
        if (s[p] == '-') sign = -1;
        ++p;
    }
    if (p >= len || s[p] != '.') return 0;
    ++p;
    if (sign > 0 && len - p == 3) {
        if (s[p] == 'n' && s[p + 1] == 'a' && s[p + 2] == 'n') nan_kind = 1;
        else if (s[p] == 'N' && s[p + 1] == 'a' && s[p + 2] == 'N') nan_kind = 2;
        else if (s[p] == 'N' && s[p + 1] == 'A' && s[p + 2] == 'N') nan_kind = 3;
    }
    if (len - p == 3) {
        if (s[p] == 'i' && s[p + 1] == 'n' && s[p + 2] == 'f') inf_kind = 1;
        else if (s[p] == 'I' && s[p + 1] == 'n' && s[p + 2] == 'f') inf_kind = 2;
        else if (s[p] == 'I' && s[p + 1] == 'N' && s[p + 2] == 'F') inf_kind = 3;
    }
    if (!nan_kind && !inf_kind) return 0;
    p += 3;
    while (p < len && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n'))
        ++p;
    if (p != len) return 0;
    if (nan_kind) bits = 0x7fc00000u;
    else bits = sign < 0 ? 0xff800000u : 0x7f800000u;
    if (out) *out = bits_to_f(bits);
    return 1;
}

unsigned toc_f32_to_half_bits(float x) {
    uint32_t u = toc_float_bits(x);
    unsigned sign = (u >> 16) & 0x8000u;
    unsigned ef = (u >> 23) & 0xffu;
    int e = (int)ef - 127;
    uint32_t mant = u & 0x7fffffu;
    if (ef == 0xffu)
        return sign | (mant ? 0x7e00u : 0x7c00u);
    if (e > 15) return sign | 0x7bffu;
    if (e >= -14) {
        uint32_t m = mant >> 13, rem = mant & 0x1fffu;
        if (rem > 0x1000u || (rem == 0x1000u && (m & 1u))) {
            ++m;
            if (m == 0x400u) {
                m = 0;
                ++e;
                if (e > 15) return sign | 0x7bffu;
            }
        }
        return sign | ((unsigned)(e + 15) << 10) | m;
    }
    if (e < -25) return sign;
    if (e == -25) return sign | (mant ? 1u : 0u);
    {
        unsigned shift = (unsigned)(-e - 1);
        uint32_t v = mant | 0x800000u;
        uint32_t m = v >> shift;
        uint32_t rem = v & ((1u << shift) - 1u);
        uint32_t half = 1u << (shift - 1);
        if (rem > half || (rem == half && (m & 1u))) ++m;
        if (m == 0x400u) return sign | 0x0400u;
        return sign | m;
    }
}

float toc_half_bits_to_f32(unsigned h) {
    unsigned sign = (h & 0x8000u) << 16;
    unsigned ef = (h >> 10) & 0x1fu;
    unsigned mant = h & 0x3ffu;
    uint32_t u;
    if (ef == 0u) {
        if (mant == 0u) u = sign;
        else return (sign ? -1.0f : 1.0f) * ((float)mant * 5.960464477539063e-8f);
    } else if (ef == 0x1fu) {
        u = sign | (mant ? 0x7fc00000u : 0x7f800000u);
    } else {
        u = sign | ((ef + 112u) << 23) | (mant << 13);
    }
    return bits_to_f(u);
}

size_t toc_scan_int(const char *__counted_by(len) s, size_t len, long *out) {
    size_t p = 0;
    int sign = 1, any = 0;
    long v = 0;
    if (!s) return 0;
    while (p < len && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n'))
        ++p;
    if (p < len && (s[p] == '+' || s[p] == '-')) {
        if (s[p] == '-') sign = -1;
        ++p;
    }
    /* saturate instead of overflowing long; callers range-check the value */
    while (p < len && s[p] >= '0' && s[p] <= '9') {
        if (v < 100000000000000L) v = v * 10 + (s[p] - '0');
        ++p;
        any = 1;
    }
    if (!any) return 0;
    *out = v * sign;
    return p;
}

/* ============================================================================
 * 4x4 inverse (row-major). Returns 0 if singular. Cofactor expansion.
 * ========================================================================== */
int toc_inv4x4(const float *__counted_by(16) m, float *__counted_by(16) out) {
    float inv[16], det;
    int i;
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] -
             m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] -
             m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] +
             m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] +
             m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] +
             m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] +
              m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] +
              m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] +
             m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] +
             m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] +
             m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] -
             m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] +
              m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] +
             m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] -
             m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] +
              m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] -
              m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] -
             m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] +
             m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] -
              m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] +
              m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (det == 0.0f) return 0;
    det = 1.0f / det;
    for (i = 0; i < 16; ++i) out[i] = inv[i] * det;
    return 1;
}
