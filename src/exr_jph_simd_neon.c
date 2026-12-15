/*
 * TinyEXR - ARM NEON kernels for the JPH (HTJ2K) codec.
 *
 * NEON counterparts of the x86 kernels in exr_jph_simd.c. The scalar functions
 * in exr_jph_scalar.c are the source of truth; every kernel here is bit-identical to
 * its `_scalar` counterpart (verified in test/unit/test_exr_v3.c).
 *
 * AArch64 NEON has native signed 64-bit arithmetic shift (vshrq_n_s64 == floor
 * division by 2^s for any sign), native 64-bit compares (vcltq/vcgtq_s64) and
 * interleaving stores (vst2), so these are simpler than the SSE2/AVX2 variants,
 * which had to synthesize all three. int64 lanes are processed 2-wide, int32
 * lanes 4-wide.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_contracts.h"

#if defined(EXR_NEON)

#include <arm_neon.h>

/* Use fixed-size typed copies under Safe C so each transfer checks its
 * complete lane span. The optimizer lowers the copies to vector accesses. */
#ifdef __SAFE_C__
#define JPH_NEON_LOAD(intrinsic, scalar, vector, lanes) \
    static inline vector jph_##intrinsic(const scalar *__counted_by(lanes) p) { \
        vector value; \
        __builtin_memcpy(&value, p, sizeof(value)); \
        return value; \
    }
#define JPH_NEON_STORE(intrinsic, scalar, vector, lanes) \
    static inline void jph_##intrinsic(scalar *__counted_by(lanes) p, vector value) { \
        __builtin_memcpy(p, &value, sizeof(value)); \
    }
#else
#define JPH_NEON_LOAD(intrinsic, scalar, vector, lanes) \
    static inline vector jph_##intrinsic(const scalar *p) { return intrinsic(p); }
#define JPH_NEON_STORE(intrinsic, scalar, vector, lanes) \
    static inline void jph_##intrinsic(scalar *p, vector value) { intrinsic(p, value); }
#endif

JPH_NEON_LOAD(vld1q_s64, int64_t, int64x2_t, 2)
JPH_NEON_LOAD(vld1q_s32, int32_t, int32x4_t, 4)
JPH_NEON_LOAD(vld1_s32, int32_t, int32x2_t, 2)
JPH_NEON_LOAD(vld1q_u32, uint32_t, uint32x4_t, 4)
JPH_NEON_LOAD(vld1q_u64, uint64_t, uint64x2_t, 2)
#ifdef __SAFE_C__
JPH_NEON_LOAD(vld1q_u16, uint16_t, uint16x8_t, 8)
#endif
JPH_NEON_STORE(vst1q_s64, int64_t, int64x2_t, 2)
JPH_NEON_STORE(vst1q_s32, int32_t, int32x4_t, 4)
JPH_NEON_STORE(vst1_s32, int32_t, int32x2_t, 2)
JPH_NEON_STORE(vst1_u8, uint8_t, uint8x8_t, 8)
JPH_NEON_STORE(vst1_u16, uint16_t, uint16x4_t, 4)
#undef JPH_NEON_LOAD
#undef JPH_NEON_STORE

static inline uint16x8_t jph_load_even_u16(const uint16_t *__counted_by(16) p) {
#ifdef __SAFE_C__
    return vuzp1q_u16(jph_vld1q_u16(p), jph_vld1q_u16(p + 8));
#else
    return vld2q_u16(p).val[0];
#endif
}

static inline void jph_store_interleaved_i32(int32_t *__counted_by(4) p,
                                            int32x2_t a, int32x2_t b) {
#ifdef __SAFE_C__
    jph_vst1_s32(p, vzip1_s32(a, b));
    jph_vst1_s32(p + 2, vzip2_s32(a, b));
#else
    int32x2x2_t pair = {.val = {a, b}};
    vst2_s32(p, pair);
#endif
}

static inline void jph_store_interleaved_i64(int64_t *__counted_by(4) p,
                                            int64x2_t a, int64x2_t b) {
#ifdef __SAFE_C__
    jph_vst1q_s64(p, vzip1q_s64(a, b));
    jph_vst1q_s64(p + 2, vzip2q_s64(a, b));
#else
    int64x2x2_t pair = {.val = {a, b}};
    vst2q_s64(p, pair);
#endif
}

static inline int32x2_t jph_narrow_i64(int64x2_t values) {
#ifdef __SAFE_C__
    return __builtin_convertvector(values, int32x2_t);
#else
    return vmovn_s64(values);
#endif
}

static inline uint16x4_t jph_narrow_u32(uint32x4_t values) {
#ifdef __SAFE_C__
    return __builtin_convertvector(values, uint16x4_t);
#else
    return vmovn_u32(values);
#endif
}

/* ----------------------------------------------------------------------------
 * NLT type-3 (float non-linearity): involution `if (v < 0) v = -v - bias`.
 * Element-independent masked negate; used by both encode and decode.
 * ------------------------------------------------------------------------- */

void jph_nlt_type3_i64_neon(int64_t *__counted_by(count) data, size_t count, int64_t bias) {
    size_t i = 0;
    int64x2_t vbias = vdupq_n_s64(bias);
    int64x2_t zero = vdupq_n_s64(0);
    for (; i + 2 <= count; i += 2) {
        int64x2_t v = jph_vld1q_s64(data + i);
        int64x2_t neg = vsubq_s64(vsubq_s64(zero, v), vbias); /* (0-v)-bias */
        uint64x2_t mask = vcltq_s64(v, zero);                 /* v < 0 */
        jph_vst1q_s64(data + i, vbslq_s64(mask, neg, v));
    }
    for (; i < count; ++i)
        if (data[i] < 0) data[i] = -data[i] - bias;
}

/* int32 NLT (bit_depth<=31): if v<0, v = ~v - biasm1 (== -v-bias, fits int32). */
void jph_nlt_type3_i32_neon(int32_t *__counted_by(count) data, size_t count, int32_t biasm1) {
    size_t i = 0;
    int32x4_t vb = vdupq_n_s32(biasm1);
    int32x4_t zero = vdupq_n_s32(0);
    for (; i + 4 <= count; i += 4) {
        int32x4_t v = jph_vld1q_s32(data + i);
        int32x4_t neg = vsubq_s32(vmvnq_s32(v), vb); /* ~v - biasm1 */
        uint32x4_t mask = vcltq_s32(v, zero);
        jph_vst1q_s32(data + i, vbslq_s32(mask, neg, v));
    }
    for (; i < count; ++i)
        if (data[i] < 0) data[i] = ~data[i] - biasm1;
}

/* ----------------------------------------------------------------------------
 * Pixel pack: int32 plane sample -> little-endian uint16 by truncation (low 16
 * bits). vmovn_u32 narrows (truncates) each 32-bit lane to 16 bits; the byte
 * reinterpret + vst1_u8 writes little-endian, matching the scalar store.
 * ------------------------------------------------------------------------- */
void jph_pack_i32_to_half_neon(uint8_t *__counted_by(2 * n) dst, const int32_t *__counted_by(n) src, size_t n) {
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        uint32x4_t v = vreinterpretq_u32_s32(jph_vld1q_s32(src + i));
        uint16x4_t s = jph_narrow_u32(v);
        jph_vst1_u8(dst + 2u * i, vreinterpret_u8_u16(s));
    }
    for (; i < n; ++i) {
        uint16_t b = (uint16_t)src[i];
        dst[2u * i] = (uint8_t)b;
        dst[2u * i + 1u] = (uint8_t)(b >> 8);
    }
}

/* ----------------------------------------------------------------------------
 * Sign-magnitude -> signed int64. word: bit 31 = sign, bits 0..30 = magnitude;
 * mag = (v & 0x7fffffff) >> shift; out = sign ? -mag : mag (sign-extended to
 * int64). mag in [0, 2^31-1] so -mag never reaches INT32_MIN.
 * ------------------------------------------------------------------------- */
void jph_extract_signmag_i32_to_i64_neon(int64_t *__counted_by(n) out, const uint32_t *__counted_by(n) buf,
                                         size_t n, unsigned shift) {
    size_t i = 0;
    uint32x4_t magmask = vdupq_n_u32(0x7fffffffu);
    uint32x4_t signbit = vdupq_n_u32(0x80000000u);
    int32x4_t nsh = vdupq_n_s32(-(int32_t)shift); /* vshlq with neg = >> shift */
    for (; i + 4 <= n; i += 4) {
        uint32x4_t v = jph_vld1q_u32(buf + i);
        int32x4_t mag = vreinterpretq_s32_u32(vshlq_u32(vandq_u32(v, magmask), nsh));
        int32x4_t neg = vnegq_s32(mag);
        uint32x4_t smask = vcgeq_u32(v, signbit); /* sign bit set */
        int32x4_t r = vbslq_s32(smask, neg, mag);
        jph_vst1q_s64(out + i, vmovl_s32(vget_low_s32(r)));      /* sign-extend lo */
        jph_vst1q_s64(out + i + 2, vmovl_s32(vget_high_s32(r))); /* sign-extend hi */
    }
    for (; i < n; ++i) {
        uint32_t v = buf[i];
        int32_t mag = (int32_t)((v & 0x7fffffffu) >> shift);
        out[i] = (v & 0x80000000u) ? -mag : mag;
    }
}

/* Sign-magnitude -> signed int64 for the full-precision HT path.  The
 * magnitude is shifted with variable-lane vshl because the pass-dependent
 * shift is not an immediate NEON operand. */
void jph_extract_signmag_i64_to_i64_neon(int64_t *__counted_by(n) out, const uint64_t *__counted_by(n) buf,
                                         size_t n, unsigned shift) {
    const uint64x2_t magmask = vdupq_n_u64(UINT64_C(0x7fffffffffffffff));
    const uint64x2_t signbit = vdupq_n_u64(UINT64_C(0x8000000000000000));
    const int64x2_t sh = vdupq_n_s64(-(int64_t)shift);
    size_t i = 0;
    for (; i + 2 <= n; i += 2) {
        uint64x2_t v = jph_vld1q_u64(buf + i);
        uint64x2_t mag = vshlq_u64(vandq_u64(v, magmask), sh);
        uint64x2_t neg = vreinterpretq_u64_s64(
            vnegq_s64(vreinterpretq_s64_u64(mag)));
        uint64x2_t isneg = vcgeq_u64(v, signbit);
        jph_vst1q_s64(out + i,
                  vbslq_s64(isneg, vreinterpretq_s64_u64(neg),
                            vreinterpretq_s64_u64(mag)));
    }
    for (; i < n; ++i) {
        uint64_t v = buf[i];
        uint64_t mag = (v & UINT64_C(0x7fffffffffffffff)) >> shift;
        out[i] = (v & UINT64_C(0x8000000000000000)) ? -(int64_t)mag
                                                     : (int64_t)mag;
    }
}

static inline uint16x8_t jph_rotate_sigma_pairs(uint16x8_t lanes) {
#ifdef __SAFE_C__
    return __builtin_shufflevector(lanes, lanes, 1, 2, 3, 4, 5, 6, 7, 0);
#else
    return vextq_u16(lanes, lanes, 1);
#endif
}

/* Build four-column SPP significance masks.  Four groups (16 columns) are
 * handled per iteration; lane deinterleaving extracts the even scratch entries consumed by
 * the OpenJPH sigma layout, while the scalar tail preserves edge semantics. */
void jph_build_sigma_row_neon(uint16_t *__counted_by((width + 3u) / 4u) dst, const uint16_t *__counted_by(2u * stride) src,
                                     uint32_t stride, uint32_t width) {
    const uint16x8_t mask30 = vdupq_n_u16(0x30u);
    const uint16x8_t maskc0 = vdupq_n_u16(0xc0u);
    uint32_t x = 0u;
    for (; x + 16u <= width; x += 16u) {
        uint16x8_t top = jph_load_even_u16(src + x);
        uint16x8_t bot = jph_load_even_u16(src + stride + x);
        uint16x8_t tn = jph_rotate_sigma_pairs(top);
        uint16x8_t bn = jph_rotate_sigma_pairs(bot);
        uint16x8_t t0 = vorrq_u16(
            vorrq_u16((vandq_u16(top, mask30) >> 4),
                      (vandq_u16(top, maskc0) >> 2)),
            vorrq_u16((vandq_u16(tn, mask30) << 4),
                      (vandq_u16(tn, maskc0) << 6)));
        uint16x8_t t1 = vorrq_u16(
            vorrq_u16((vandq_u16(bot, mask30) >> 2),
                      vandq_u16(bot, maskc0)),
            vorrq_u16((vandq_u16(bn, mask30) << 6),
                      (vandq_u16(bn, maskc0) << 8)));
        jph_vst1_u16(dst + x / 4u, vget_low_u16(vorrq_u16(t0, t1)));
    }
    for (; x < width; x += 4u) {
        uint32_t a = ((src[x] & 0x30u) >> 4u) |
                     ((src[x] & 0xc0u) >> 2u) |
                     ((src[x + 2u] & 0x30u) << 4u) |
                     ((src[x + 2u] & 0xc0u) << 6u);
        uint32_t b = ((src[stride + x] & 0x30u) >> 2u) |
                     (src[stride + x] & 0xc0u) |
                     ((src[stride + x + 2u] & 0x30u) << 6u) |
                     ((src[stride + x + 2u] & 0xc0u) << 8u);
        dst[x / 4u] = (uint16_t)(a | b);
    }
}

/* ----------------------------------------------------------------------------
 * Reversible 5/3 lifting. floor(v / 2^s) is just an arithmetic right shift on
 * AArch64 (vshrq_n_s64 / the scalar helper below round toward -inf for any
 * sign), so the NEON kernels mirror the AVX2 ones with native int64 lanes (2
 * wide). `ovf_any` ORs the two 64-bit lanes of the saturating-compare mask.
 * ------------------------------------------------------------------------- */

/* floor(v / 2^s); identical to exr_jph.c's jph_floor_div_pow2 / the AVX2 ref. */
static int64_t jph_sra64_ref(int64_t v, unsigned s) {
    int64_t d = (int64_t)1 << s;
    if (v >= 0) return v / d;
    return -(((-v) + d - 1) / d);
}

static int ovf_any(uint64x2_t m) {
    return vmaxvq_u32(vreinterpretq_u32_u64(m)) != 0u;
}

/* widen 2x int32 -> 2x int64 (sign-extend). */
static int64x2_t jph_widen_i32x2(const int32_t *__counted_by(2) p) {
    return vmovl_s32(jph_vld1_s32(p));
}

/* Inverse reversible 5/3 1D lifting (int32 fast path), bit-identical to
 * exr_jph_inverse_53_i32: int64 intermediates, floor-div by 2^s, and
 * EXR_ERROR_CORRUPT iff a reconstructed sample leaves int32. */
exr_result jph_inverse_53_i32_neon(const int32_t *__counted_by(low_count) low, size_t low_count,
                                   const int32_t *__counted_by(high_count) high, size_t high_count,
                                   int32_t *__counted_by(out_count) out, size_t out_count,
                                   int64_t *__counted_by(low_count) ev, int64_t *__counted_by(high_count) od) {
    size_t i;
    size_t expected_low = (out_count + 1u) / 2u;
    size_t expected_high = out_count / 2u;
    int64x2_t two = vdupq_n_s64(2);
    int64x2_t imin = vdupq_n_s64(INT32_MIN);
    int64x2_t imax = vdupq_n_s64(INT32_MAX);
    uint64x2_t ovf = vdupq_n_u64(0);

    if (low_count != expected_low || high_count != expected_high)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (out_count == 0) return EXR_SUCCESS;
    if (high_count == 0) { out[0] = low[0]; return EXR_SUCCESS; }

    /* predict: ev[i] = low[i] - floor((dl+dr+2)/4) */
    ev[0] = (int64_t)low[0] -
            jph_sra64_ref((int64_t)high[0] + (int64_t)high[0] + 2, 2);
    i = 1;
    for (; i + 2 <= high_count; i += 2) {
        int64x2_t dl = jph_widen_i32x2(high + i - 1);
        int64x2_t dr = jph_widen_i32x2(high + i);
        int64x2_t lo = jph_widen_i32x2(low + i);
        int64x2_t q = (vaddq_s64(vaddq_s64(dl, dr), two) >> 2);
        jph_vst1q_s64(ev + i, vsubq_s64(lo, q));
    }
    for (; i < low_count; ++i) {
        int64_t dl = high[i - 1];
        int64_t dr = (i < high_count) ? high[i] : high[high_count - 1];
        ev[i] = (int64_t)low[i] - jph_sra64_ref(dl + dr + 2, 2);
    }

    /* update: od[i] = high[i] + floor((ev[i]+ev[i+1])/2) */
    i = 0;
    for (; i + 2 <= high_count && i + 2 < low_count; i += 2) {
        int64x2_t e0 = jph_vld1q_s64(ev + i);
        int64x2_t e1 = jph_vld1q_s64(ev + i + 1);
        int64x2_t hi = jph_widen_i32x2(high + i);
        int64x2_t q = (vaddq_s64(e0, e1) >> 1);
        jph_vst1q_s64(od + i, vaddq_s64(hi, q));
    }
    for (; i < high_count; ++i) {
        int64_t e0 = ev[i];
        int64_t e1 = (i + 1u < low_count) ? ev[i + 1] : e0;
        od[i] = (int64_t)high[i] + jph_sra64_ref(e0 + e1, 1);
    }

    /* narrow + interleave with int32-range check */
    i = 0;
    for (; i + 2 <= high_count; i += 2) {
        int64x2_t e = jph_vld1q_s64(ev + i);
        int64x2_t o = jph_vld1q_s64(od + i);
        ovf = vorrq_u64(ovf, vcgtq_s64(e, imax));
        ovf = vorrq_u64(ovf, vcgtq_s64(imin, e));
        ovf = vorrq_u64(ovf, vcgtq_s64(o, imax));
        ovf = vorrq_u64(ovf, vcgtq_s64(imin, o));
        jph_store_interleaved_i32(out + 2u * i, jph_narrow_i64(e), jph_narrow_i64(o));
    }
    if (ovf_any(ovf)) return EXR_ERROR_CORRUPT;
    for (; i < high_count; ++i) {
        if (ev[i] < INT32_MIN || ev[i] > INT32_MAX) return EXR_ERROR_CORRUPT;
        if (od[i] < INT32_MIN || od[i] > INT32_MAX) return EXR_ERROR_CORRUPT;
        out[2u * i] = (int32_t)ev[i];
        out[2u * i + 1u] = (int32_t)od[i];
    }
    if (low_count > high_count) {
        if (ev[high_count] < INT32_MIN || ev[high_count] > INT32_MAX)
            return EXR_ERROR_CORRUPT;
        out[2u * high_count] = (int32_t)ev[high_count];
    }
    return EXR_SUCCESS;
}

/* Vertical (column) inverse 5/3, int32; bit-identical to
 * exr_jph_inverse_53_vert_i32. temp: lh low-rows then hh high-rows (stride rw)
 * -> rh interleaved rows in data (stride width). Columns are the SIMD axis. */
exr_result jph_inverse_53_vert_i32_neon(const int32_t *__counted_by(rw * (lh + hh)) temp, size_t rw,
                                        size_t lh, size_t hh,
                                        int32_t *__counted_by(width * (lh + hh)) data, size_t width) {
    size_t i, c;
    int64x2_t two = vdupq_n_s64(2);
    int64x2_t imin = vdupq_n_s64(INT32_MIN);
    int64x2_t imax = vdupq_n_s64(INT32_MAX);
    uint64x2_t ovf = vdupq_n_u64(0);
    int tail_ovf = 0;

    if (lh == 0u) return EXR_SUCCESS;
    if (hh == 0u) { for (c = 0u; c < rw; ++c) data[c] = temp[c]; return EXR_SUCCESS; }

    /* Phase 1: even rows -> data[2i] */
    for (i = 0u; i < lh; ++i) {
        const int32_t *lo = temp + i * rw;
        const int32_t *hL = temp + (lh + (i > 0u ? i - 1u : 0u)) * rw;
        const int32_t *hR = temp + (lh + (i < hh ? i : hh - 1u)) * rw;
        int32_t *dst = data + (2u * i) * width;
        for (c = 0u; c + 2u <= rw; c += 2u) {
            int64x2_t dl = jph_widen_i32x2(hL + c);
            int64x2_t dr = jph_widen_i32x2(hR + c);
            int64x2_t lov = jph_widen_i32x2(lo + c);
            int64x2_t e =
                vsubq_s64(lov, (vaddq_s64(vaddq_s64(dl, dr), two) >> 2));
            ovf = vorrq_u64(ovf, vcgtq_s64(e, imax));
            ovf = vorrq_u64(ovf, vcgtq_s64(imin, e));
            jph_vst1_s32(dst + c, jph_narrow_i64(e));
        }
        for (; c < rw; ++c) {
            int64_t e = (int64_t)lo[c] -
                        jph_sra64_ref((int64_t)hL[c] + (int64_t)hR[c] + 2, 2);
            if (e < INT32_MIN || e > INT32_MAX) tail_ovf = 1;
            dst[c] = (int32_t)e;
        }
    }
    if (tail_ovf || ovf_any(ovf)) return EXR_ERROR_CORRUPT;

    /* Phase 2: odd rows -> data[2i+1], reading even rows back */
    ovf = vdupq_n_u64(0);
    for (i = 0u; i < hh; ++i) {
        const int32_t *hi = temp + (lh + i) * rw;
        const int32_t *e0p = data + (2u * i) * width;
        const int32_t *e1p = data + (2u * (i + 1u < lh ? i + 1u : i)) * width;
        int32_t *dst = data + (2u * i + 1u) * width;
        for (c = 0u; c + 2u <= rw; c += 2u) {
            int64x2_t e0 = jph_widen_i32x2(e0p + c);
            int64x2_t e1 = jph_widen_i32x2(e1p + c);
            int64x2_t hv = jph_widen_i32x2(hi + c);
            int64x2_t o = vaddq_s64(hv, (vaddq_s64(e0, e1) >> 1));
            ovf = vorrq_u64(ovf, vcgtq_s64(o, imax));
            ovf = vorrq_u64(ovf, vcgtq_s64(imin, o));
            jph_vst1_s32(dst + c, jph_narrow_i64(o));
        }
        for (; c < rw; ++c) {
            int64_t o = (int64_t)hi[c] +
                        jph_sra64_ref((int64_t)e0p[c] + (int64_t)e1p[c], 1);
            if (o < INT32_MIN || o > INT32_MAX) tail_ovf = 1;
            dst[c] = (int32_t)o;
        }
    }
    if (tail_ovf || ovf_any(ovf)) return EXR_ERROR_CORRUPT;
    return EXR_SUCCESS;
}

/* Inverse reversible 5/3 1D lifting (int64, float/32-bit decode path);
 * bit-identical to jph_inverse_53_i64. Pure int64, no range check. */
exr_result jph_inverse_53_i64_neon(const int64_t *__counted_by(low_count) low, size_t low_count,
                                   const int64_t *__counted_by(high_count) high, size_t high_count,
                                   int64_t *__counted_by(out_count) out, size_t out_count,
                                   int64_t *__counted_by(low_count) ev, int64_t *__counted_by(high_count) od) {
    size_t i;
    size_t expected_low = (out_count + 1u) / 2u;
    size_t expected_high = out_count / 2u;
    int64x2_t two = vdupq_n_s64(2);
    if (low_count != expected_low || high_count != expected_high)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (out_count == 0) return EXR_SUCCESS;
    if (high_count == 0) { out[0] = low[0]; return EXR_SUCCESS; }

    ev[0] = low[0] - jph_sra64_ref(high[0] + high[0] + 2, 2);
    i = 1;
    for (; i + 2 <= high_count; i += 2) {
        int64x2_t dl = jph_vld1q_s64(high + i - 1);
        int64x2_t dr = jph_vld1q_s64(high + i);
        int64x2_t lo = jph_vld1q_s64(low + i);
        int64x2_t q = (vaddq_s64(vaddq_s64(dl, dr), two) >> 2);
        jph_vst1q_s64(ev + i, vsubq_s64(lo, q));
    }
    for (; i < low_count; ++i) {
        int64_t dl = high[i - 1];
        int64_t dr = (i < high_count) ? high[i] : high[high_count - 1];
        ev[i] = low[i] - jph_sra64_ref(dl + dr + 2, 2);
    }

    i = 0;
    for (; i + 2 <= high_count && i + 2 < low_count; i += 2) {
        int64x2_t e0 = jph_vld1q_s64(ev + i);
        int64x2_t e1 = jph_vld1q_s64(ev + i + 1);
        int64x2_t hi = jph_vld1q_s64(high + i);
        int64x2_t q = (vaddq_s64(e0, e1) >> 1);
        jph_vst1q_s64(od + i, vaddq_s64(hi, q));
    }
    for (; i < high_count; ++i) {
        int64_t e0 = ev[i];
        int64_t e1 = (i + 1u < low_count) ? ev[i + 1] : e0;
        od[i] = high[i] + jph_sra64_ref(e0 + e1, 1);
    }

    i = 0;
    for (; i + 2 <= high_count; i += 2) {
        int64x2_t e = jph_vld1q_s64(ev + i);
        int64x2_t o = jph_vld1q_s64(od + i);
        jph_store_interleaved_i64(out + 2u * i, e, o);
    }
    for (; i < high_count; ++i) { out[2u * i] = ev[i]; out[2u * i + 1u] = od[i]; }
    if (low_count > high_count) out[2u * high_count] = ev[high_count];
    return EXR_SUCCESS;
}

/* Vertical (column) inverse 5/3, int64; bit-identical to
 * jph_inverse_53_vert_i64. temp: lh low-rows, hh high-rows -> rh rows in data. */
exr_result jph_inverse_53_vert_i64_neon(const int64_t *__counted_by(rw * (lh + hh)) temp, size_t rw,
                                        size_t lh, size_t hh,
                                        int64_t *__counted_by(width * (lh + hh)) data, size_t width) {
    size_t i, c;
    int64x2_t two = vdupq_n_s64(2);
    if (lh == 0u) return EXR_SUCCESS;
    if (hh == 0u) { for (c = 0u; c < rw; ++c) data[c] = temp[c]; return EXR_SUCCESS; }

    for (i = 0u; i < lh; ++i) {
        const int64_t *lo = temp + i * rw;
        const int64_t *hL = temp + (lh + (i > 0u ? i - 1u : 0u)) * rw;
        const int64_t *hR = temp + (lh + (i < hh ? i : hh - 1u)) * rw;
        int64_t *dst = data + (2u * i) * width;
        for (c = 0u; c + 2u <= rw; c += 2u) {
            int64x2_t l = jph_vld1q_s64(lo + c);
            int64x2_t a = jph_vld1q_s64(hL + c);
            int64x2_t b = jph_vld1q_s64(hR + c);
            int64x2_t q = (vaddq_s64(vaddq_s64(a, b), two) >> 2);
            jph_vst1q_s64(dst + c, vsubq_s64(l, q));
        }
        for (; c < rw; ++c) dst[c] = lo[c] - jph_sra64_ref(hL[c] + hR[c] + 2, 2);
    }
    for (i = 0u; i < hh; ++i) {
        const int64_t *hi = temp + (lh + i) * rw;
        const int64_t *e0p = data + (2u * i) * width;
        const int64_t *e1p = data + (2u * (i + 1u < lh ? i + 1u : i)) * width;
        int64_t *dst = data + (2u * i + 1u) * width;
        for (c = 0u; c + 2u <= rw; c += 2u) {
            int64x2_t h = jph_vld1q_s64(hi + c);
            int64x2_t e0 = jph_vld1q_s64(e0p + c);
            int64x2_t e1 = jph_vld1q_s64(e1p + c);
            int64x2_t q = (vaddq_s64(e0, e1) >> 1);
            jph_vst1q_s64(dst + c, vaddq_s64(h, q));
        }
        for (; c < rw; ++c) dst[c] = hi[c] + jph_sra64_ref(e0p[c] + e1p[c], 1);
    }
    return EXR_SUCCESS;
}

/* Forward reversible 5/3 1D lifting (int64); bit-identical to
 * jph_forward_53_i64. ev/od are caller scratch of >= ceil(n/2) int64 each. */
exr_result jph_forward_53_i64_neon(const int64_t *__counted_by(n) src, size_t n, int64_t *__counted_by(low_count) low,
                                   size_t low_count, int64_t *__counted_by(high_count) high,
                                   size_t high_count, int64_t *__counted_by(low_count) ev, int64_t *__counted_by(high_count) od) {
    size_t nl = (n + 1u) / 2u, nh = n / 2u, i;
    int64x2_t two = vdupq_n_s64(2);

    if (low_count != nl || high_count != nh) return EXR_ERROR_INVALID_ARGUMENT;
    if (n == 0) return EXR_SUCCESS;

    for (i = 0; i < nl; ++i) ev[i] = src[2u * i];
    for (i = 0; i < nh; ++i) od[i] = src[2u * i + 1u];

    /* predict: high[i] = od[i] - floor((ev[i] + ev[i+1]) / 2) */
    i = 0;
    for (; i + 2 <= nh && i + 2 < nl; i += 2) {
        int64x2_t e0 = jph_vld1q_s64(ev + i);
        int64x2_t e1 = jph_vld1q_s64(ev + i + 1);
        int64x2_t o = jph_vld1q_s64(od + i);
        int64x2_t q = (vaddq_s64(e0, e1) >> 1);
        jph_vst1q_s64(high + i, vsubq_s64(o, q));
    }
    for (; i < nh; ++i) {
        int64_t e0 = ev[i];
        int64_t e1 = (i + 1u < nl) ? ev[i + 1] : e0;
        high[i] = od[i] - jph_sra64_ref(e0 + e1, 1);
    }

    /* update: low[i] = ev[i] + floor((high[i-1] + high[i] + 2) / 4) */
    if (nh == 0) { for (i = 0; i < nl; ++i) low[i] = ev[i]; return EXR_SUCCESS; }
    low[0] = ev[0] + jph_sra64_ref((int64_t)high[0] + (int64_t)high[0] + 2, 2);
    i = 1;
    for (; i + 2 <= nh; i += 2) {
        int64x2_t hl = jph_vld1q_s64(high + i - 1);
        int64x2_t hr = jph_vld1q_s64(high + i);
        int64x2_t ee = jph_vld1q_s64(ev + i);
        int64x2_t q = (vaddq_s64(vaddq_s64(hl, hr), two) >> 2);
        jph_vst1q_s64(low + i, vaddq_s64(ee, q));
    }
    for (; i < nl; ++i) {
        int64_t dl = high[i - 1];
        int64_t dr = (i < nh) ? high[i] : high[nh - 1];
        low[i] = ev[i] + jph_sra64_ref(dl + dr + 2, 2);
    }
    return EXR_SUCCESS;
}

/* Vertical (column) forward reversible 5/3, int64; bit-identical to
 * jph_forward_53_vert_i64. data's interleaved rows (stride width) -> subband
 * layout in temp (stride rw): lh low-rows then hh high-rows. */
exr_result jph_forward_53_vert_i64_neon(const int64_t *__counted_by(width * (lh + hh)) data, size_t width,
                                        size_t rw, size_t lh, size_t hh,
                                        int64_t *__counted_by(rw * (lh + hh)) temp) {
    size_t i, c;
    int64x2_t two = vdupq_n_s64(2);

    /* Phase 1: high rows -> temp[(lh+i)*rw] */
    for (i = 0u; i < hh; ++i) {
        const int64_t *e0 = data + (2u * i) * width;
        const int64_t *e1 = data + (2u * (i + 1u < lh ? i + 1u : i)) * width;
        const int64_t *od = data + (2u * i + 1u) * width;
        int64_t *hd = temp + (lh + i) * rw;
        for (c = 0u; c + 2u <= rw; c += 2u) {
            int64x2_t a = jph_vld1q_s64(e0 + c);
            int64x2_t b = jph_vld1q_s64(e1 + c);
            int64x2_t o = jph_vld1q_s64(od + c);
            int64x2_t q = (vaddq_s64(a, b) >> 1);
            jph_vst1q_s64(hd + c, vsubq_s64(o, q));
        }
        for (; c < rw; ++c) hd[c] = od[c] - jph_sra64_ref(e0[c] + e1[c], 1);
    }

    /* Phase 2: low rows -> temp[i*rw] */
    for (i = 0u; i < lh; ++i) {
        const int64_t *e0 = data + (2u * i) * width;
        int64_t *ld = temp + i * rw;
        if (hh == 0u) { for (c = 0u; c < rw; ++c) ld[c] = e0[c]; continue; }
        {
            const int64_t *hl = temp + (lh + (i > 0u ? i - 1u : 0u)) * rw;
            const int64_t *hr = temp + (lh + (i < hh ? i : hh - 1u)) * rw;
            for (c = 0u; c + 2u <= rw; c += 2u) {
                int64x2_t a = jph_vld1q_s64(e0 + c);
                int64x2_t l = jph_vld1q_s64(hl + c);
                int64x2_t r = jph_vld1q_s64(hr + c);
                int64x2_t q = (vaddq_s64(vaddq_s64(l, r), two) >> 2);
                jph_vst1q_s64(ld + c, vaddq_s64(a, q));
            }
            for (; c < rw; ++c) ld[c] = e0[c] + jph_sra64_ref(hl[c] + hr[c] + 2, 2);
        }
    }
    return EXR_SUCCESS;
}

#endif /* EXR_NEON */
