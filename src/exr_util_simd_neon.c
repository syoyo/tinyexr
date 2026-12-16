/*
 * TinyEXR - ARM NEON kernels for the util module (integer<->float packs,
 * resize accumulation, 3x3 matrix apply). Compile-time selected on ARM; each
 * kernel reproduces its scalar reference (round-to-nearest-even via vcvtnq,
 * NaN scrubbed to 0, mul+add ordering for axpy).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_contracts.h"

#if defined(EXR_NEON)

#include <arm_neon.h>
#include "exr_neon_trust.h"

void exr_u8_to_f32_neon(float *__counted_by(n) dst,
                        const uint8_t *__counted_by(n) src, size_t n,
                        float scale) {
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint16x8_t w16 = vmovl_u8(exr_sc_ld_u8x8(src + i));
        uint32x4_t lo = vmovl_u16(vget_low_u16(w16));
        uint32x4_t hi = vmovl_u16(vget_high_u16(w16));
        exr_sc_st_f32x4(dst + i, vmulq_n_f32(vcvtq_f32_u32(lo), scale));
        exr_sc_st_f32x4(dst + i + 4, vmulq_n_f32(vcvtq_f32_u32(hi), scale));
    }
    for (; i < n; ++i) dst[i] = (float)src[i] * scale;
}

void exr_u16_to_f32_neon(float *__counted_by(n) dst,
                         const uint16_t *__counted_by(n) src, size_t n,
                         float scale) {
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        uint32x4_t w = vmovl_u16(exr_sc_ld_u16x4(src + i));
        exr_sc_st_f32x4(dst + i, vmulq_n_f32(vcvtq_f32_u32(w), scale));
    }
    for (; i < n; ++i) dst[i] = (float)src[i] * scale;
}

static float32x4_t neon_prep(float32x4_t v, float32x4_t maxv) {
    uint32x4_t isnum = vceqq_f32(v, v); /* 0 where NaN */
    v = vbslq_f32(isnum, v, vdupq_n_f32(0.0f));
    v = vmaxq_f32(v, vdupq_n_f32(0.0f));
    return vminq_f32(v, maxv);
}

void exr_f32_to_u8_neon(uint8_t *__counted_by(n) dst,
                        const float *__counted_by(n) src, size_t n,
                        float scale) {
    float32x4_t maxv = vdupq_n_f32(255.0f);
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        float32x4_t v = vmulq_n_f32(exr_sc_ld_f32x4(src + i), scale);
        uint32x4_t u = vcvtnq_u32_f32(neon_prep(v, maxv));
        /* lanes are already in [0,255] after prep+round: saturating
         * narrows (ClangIR-unsupported builtins) are exact truncations */
        uint32_t uv[4];
        __builtin_memcpy(uv, &u, sizeof(uv));
        dst[i + 0] = (uint8_t)uv[0];
        dst[i + 1] = (uint8_t)uv[1];
        dst[i + 2] = (uint8_t)uv[2];
        dst[i + 3] = (uint8_t)uv[3];
    }
    for (; i < n; ++i) {
        float v = src[i] * scale;
        if (!(v > 0.0f)) v = 0.0f;
        if (v > 255.0f) v = 255.0f;
        v = (v + 12582912.0f) - 12582912.0f;
        dst[i] = (uint8_t)v;
    }
}

void exr_f32_to_u16_neon(uint16_t *__counted_by(n) dst,
                         const float *__counted_by(n) src, size_t n,
                         float scale) {
    float32x4_t maxv = vdupq_n_f32(65535.0f);
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        float32x4_t v = vmulq_n_f32(exr_sc_ld_f32x4(src + i), scale);
        uint32x4_t u = vcvtnq_u32_f32(neon_prep(v, maxv));
        uint32_t uv[4];
        __builtin_memcpy(uv, &u, sizeof(uv));
        dst[i + 0] = (uint16_t)uv[0];
        dst[i + 1] = (uint16_t)uv[1];
        dst[i + 2] = (uint16_t)uv[2];
        dst[i + 3] = (uint16_t)uv[3];
    }
    for (; i < n; ++i) {
        float v = src[i] * scale;
        if (!(v > 0.0f)) v = 0.0f;
        if (v > 65535.0f) v = 65535.0f;
        v = (v + 12582912.0f) - 12582912.0f;
        dst[i] = (uint16_t)v;
    }
}

void exr_axpy_neon(float *__counted_by(n) acc,
                   const float *__counted_by(n) x, float w, size_t n) {
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        float32x4_t a = exr_sc_ld_f32x4(acc + i);
        float32x4_t p = vmulq_n_f32(exr_sc_ld_f32x4(x + i), w);
        exr_sc_st_f32x4(acc + i, vaddq_f32(a, p));
    }
    for (; i < n; ++i) acc[i] += x[i] * w;
}

void exr_mat3_neon(float *__counted_by(px * (size_t)ch) dst,
                   const float *__counted_by(px * (size_t)ch) src, size_t px,
                   int ch, const float *__counted_by(9) m) {
    size_t i;
    if (ch < 3) { /* nothing cross-channel to do: same as exr_mat3_scalar */
        if (dst != src) memmove(dst, src, px * (size_t)ch * sizeof(float));
        return;
    }
    for (i = 0; i < px; ++i) {
        const float *s = src + i * (size_t)ch;
        float *d = dst + i * (size_t)ch;
        float r = s[0], g = s[1], b = s[2];
        d[0] = m[0] * r + m[1] * g + m[2] * b;
        d[1] = m[3] * r + m[4] * g + m[5] * b;
        d[2] = m[6] * r + m[7] * g + m[8] * b;
        if (ch == 4) d[3] = s[3];
    }
}

#endif /* EXR_NEON */
