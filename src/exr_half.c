/*
 * TinyEXR - half <-> float conversion (scalar kernels + public dispatch).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_contracts.h"
#include "exr_safec_part.h"

static float half_bits_to_float(uint16_t h) {
    uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
    uint32_t exp = (h >> 10) & 0x1fu;
    uint32_t mant = h & 0x3ffu;
    uint32_t f;
    float out;
    if (exp == 0) {
        if (mant == 0) {
            f = sign; /* +/- zero */
        } else {
            int e = -1;
            do {
                mant <<= 1;
                ++e;
            } while ((mant & 0x400u) == 0);
            mant &= 0x3ffu;
            f = sign | ((uint32_t)(127 - 15 - e) << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        f = sign | 0x7f800000u | (mant << 13);
    } else {
        f = sign | ((exp - 15 + 127) << 23) | (mant << 13);
    }
    memcpy(&out, &f, sizeof(out));
    return out;
}

static uint16_t float_to_half_bits(float fv) {
    uint32_t x;
    uint32_t sign, mant;
    int32_t exp;
    memcpy(&x, &fv, sizeof(x));
    sign = (x >> 16) & 0x8000u;
    exp = (int32_t)((x >> 23) & 0xffu);
    mant = x & 0x7fffffu;

    if (exp == 0xff) /* inf / nan */
        return (uint16_t)(sign | 0x7c00u | (mant ? (0x200u | (mant >> 13)) : 0u));

    exp = exp - 127 + 15;
    if (exp >= 31) return (uint16_t)(sign | 0x7c00u); /* overflow -> inf */

    if (exp <= 0) {
        uint32_t r, rem, halfbit;
        int shift;
        if (exp < -10) return (uint16_t)sign; /* underflow -> 0 */
        mant |= 0x800000u;
        shift = 14 - exp;
        r = mant >> shift;
        rem = mant & ((1u << shift) - 1u);
        halfbit = 1u << (shift - 1);
        if (rem > halfbit || (rem == halfbit && (r & 1u))) ++r;
        return (uint16_t)(sign | r);
    } else {
        uint32_t r = mant >> 13;
        uint32_t rem = mant & 0x1fffu;
        if (rem > 0x1000u || (rem == 0x1000u && (r & 1u))) {
            ++r;
            if (r == 0x400u) {
                r = 0;
                ++exp;
                if (exp >= 31) return (uint16_t)(sign | 0x7c00u);
            }
        }
        return (uint16_t)(sign | ((uint32_t)exp << 10) | r);
    }
}

void exr_half_to_float_scalar(const uint16_t *__counted_by(count) src,
                              float *__counted_by(count) dst, size_t count) {
    size_t i;
    for (i = 0; i < count; ++i) dst[i] = half_bits_to_float(src[i]);
}

void exr_float_to_half_scalar(const float *__counted_by(count) src,
                              uint16_t *__counted_by(count) dst, size_t count) {
    size_t i;
    for (i = 0; i < count; ++i) dst[i] = float_to_half_bits(src[i]);
}

void exr_interleave_scalar(const uint8_t *__counted_by(n) src,
                           uint8_t *__counted_by(n) dst, size_t n) {
    /* Index-based de-split (bit-identical to the t1/t2 walk): src holds n
     * bytes split at `half`; dst[k] interleaves them. */
    size_t half = (n + 1) / 2;
    size_t i = 0, j = half, k = 0;
    while (k < n) {
        dst[k++] = src[i++];
        if (k < n) dst[k++] = src[j++];
    }
}

/* Public dispatch entry points. */
/* exr_simd is a runtime-filled dispatch table read after exr_simd_init();
 * Safe C's mutable-global / loaded-pointer rules are satisfied by the
 * initialized-once pattern; these two dispatchers are audited raw helpers. */
void exr_half_to_float(const uint16_t *__counted_by(count) src, float *__counted_by(count) dst, size_t count) {
    exr_simd_init();
    exr_simd_call_half_to_float(exr_sc_span_u16_c(src, count), exr_sc_span_f32_v(dst, count), count);
}
void exr_float_to_half(const float *__counted_by(count) src, uint16_t *__counted_by(count) dst, size_t count) {
    exr_simd_init();
    exr_simd_call_float_to_half(exr_sc_span_f32_c(src, count), exr_sc_span_u16_v(dst, count), count);
}
