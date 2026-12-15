/*
 * TinyEXR HTJ2K scalar reversible transforms.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_scalar.h"
#include "exr_contracts.h"

exr_result exr_jph_inverse_53_i32(const int32_t *_Nullable __counted_by_or_null(low_count) low, size_t low_count,
                                  const int32_t *_Nullable __counted_by_or_null(high_count) high, size_t high_count,
                                  int32_t *_Nullable __counted_by_or_null(out_count) out, size_t out_count) {
    size_t i;
    size_t expected_low = out_count / 2u + out_count % 2u;
    size_t expected_high = out_count / 2u;

    if (low_count != expected_low || high_count != expected_high)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (out_count == 0) return EXR_SUCCESS;
    if (!low || !out) return EXR_ERROR_INVALID_ARGUMENT;
    if (high_count == 0) {
        out[0] = low[0];
        return EXR_SUCCESS;
    }
    if (!high) return EXR_ERROR_INVALID_ARGUMENT;

    for (i = 0; i < low_count; ++i) {
        int64_t dl = high[i > 0 ? i - 1u : 0u];
        int64_t dr = high[i < high_count ? i : high_count - 1u];
        int64_t even = (int64_t)low[i] - jph_floor_div_pow2(dl + dr + 2, 2);
        exr_result rc = jph_i64_to_i32(even, &out[2u * i]);
        if (rc != EXR_SUCCESS) return rc;
    }
    for (i = 0; i < high_count; ++i) {
        int64_t e0 = out[2u * i];
        int64_t e1 = (i + 1u < low_count) ? out[2u * (i + 1u)] : e0;
        int64_t odd = (int64_t)high[i] + jph_floor_div_pow2(e0 + e1, 1);
        exr_result rc = jph_i64_to_i32(odd, &out[2u * i + 1u]);
        if (rc != EXR_SUCCESS) return rc;
    }
    return EXR_SUCCESS;
}

/* Even an out-of-profile coefficient must never overflow a lifting step. */
static int jph_add_i64(int64_t a, int64_t b, int64_t *out) {
    if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b)) return 0;
    *out = a + b;
    return 1;
}

static int jph_sub_i64(int64_t a, int64_t b, int64_t *out) {
    if ((b > 0 && a < INT64_MIN + b) || (b < 0 && a > INT64_MAX + b)) return 0;
    *out = a - b;
    return 1;
}

/* Split the sum into quotients and remainders before adding. The lifting
 * steps use shift 1 or 2, and the bias is at most 2. */
static int64_t jph_lifting_average(int64_t a, int64_t b, unsigned shift, int bias) {
    int64_t d = (int64_t)1 << shift;
    int64_t aq = jph_floor_div_pow2(a, shift);
    int64_t bq = jph_floor_div_pow2(b, shift);
    int64_t remainder = (a - aq * d) + (b - bq * d) + bias;
    return aq + bq + remainder / d;
}

exr_result jph_inverse_53_i64(const int64_t *_Nullable __counted_by_or_null(low_count) low, size_t low_count,
                              const int64_t *_Nullable __counted_by_or_null(high_count) high, size_t high_count,
                              int64_t *_Nullable __counted_by_or_null(out_count) out, size_t out_count) {
    size_t i;
    size_t expected_low = out_count / 2u + out_count % 2u;
    size_t expected_high = out_count / 2u;
    if (low_count != expected_low || high_count != expected_high)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (out_count == 0) return EXR_SUCCESS;
    if (!low || !out) return EXR_ERROR_INVALID_ARGUMENT;
    if (high_count == 0) {
        out[0] = low[0];
        return EXR_SUCCESS;
    }
    if (!high) return EXR_ERROR_INVALID_ARGUMENT;
    for (i = 0; i < low_count; ++i) {
        int64_t dl = high[i > 0 ? i - 1u : 0u];
        int64_t dr = high[i < high_count ? i : high_count - 1u];
        if (!jph_sub_i64(low[i], jph_lifting_average(dl, dr, 2, 2), &out[2u * i]))
            return EXR_ERROR_CORRUPT;
    }
    for (i = 0; i < high_count; ++i) {
        int64_t e0 = out[2u * i];
        int64_t e1 = (i + 1u < low_count) ? out[2u * (i + 1u)] : e0;
        if (!jph_add_i64(high[i], jph_lifting_average(e0, e1, 1, 0), &out[2u * i + 1u]))
            return EXR_ERROR_CORRUPT;
    }
    return EXR_SUCCESS;
}

exr_result jph_forward_53_i32(const int32_t *_Nullable __counted_by_or_null(n) src, size_t n,
                                     int32_t *_Nullable __counted_by_or_null(low_count) low, size_t low_count,
                                     int32_t *_Nullable __counted_by_or_null(high_count) high, size_t high_count) {
    size_t nl = n / 2u + n % 2u, nh = n / 2u, i;
    if (!src || !low || !high) return EXR_ERROR_INVALID_ARGUMENT;
    if (low_count != nl || high_count != nh) return EXR_ERROR_INVALID_ARGUMENT;
    if (n == 0) return EXR_SUCCESS;
    /* High-pass (predict): odd samples */
    for (i = 0; i < nh; ++i) {
        int64_t e0 = (int64_t)src[2u * i];
        int64_t e1 = (i + 1u < nl) ? (int64_t)src[2u * (i + 1u)] : e0;
        high[i] = (int32_t)((int64_t)src[2u * i + 1u] -
                            jph_floor_div_pow2(e0 + e1, 1));
    }
    /* Low-pass (update): even samples */
    for (i = 0; i < nl; ++i) {
        int64_t dl = (nh > 0) ? ((i > 0) ? (int64_t)high[i - 1u] : (int64_t)high[0]) : 0;
        int64_t dr = (nh > 0) ? ((i < nh) ? (int64_t)high[i] : (int64_t)high[nh - 1u]) : 0;
        low[i] = (int32_t)((int64_t)src[2u * i] +
                           jph_floor_div_pow2(dl + dr + 2, 2));
    }
    return EXR_SUCCESS;
}

exr_result jph_forward_53_i64(const int64_t *_Nullable __counted_by_or_null(n) src, size_t n,
                                     int64_t *_Nullable __counted_by_or_null(low_count) low, size_t low_count,
                                     int64_t *_Nullable __counted_by_or_null(high_count) high, size_t high_count) {
    size_t nl = n / 2u + n % 2u, nh = n / 2u, i;
    if (!src || !low || !high) return EXR_ERROR_INVALID_ARGUMENT;
    if (low_count != nl || high_count != nh) return EXR_ERROR_INVALID_ARGUMENT;
    if (n == 0) return EXR_SUCCESS;
    for (i = 0; i < nh; ++i) {
        int64_t e0 = src[2u * i];
        int64_t e1 = (i + 1u < nl) ? src[2u * (i + 1u)] : e0;
        if (!jph_sub_i64(src[2u * i + 1u], jph_lifting_average(e0, e1, 1, 0), &high[i]))
            return EXR_ERROR_CORRUPT;
    }
    for (i = 0; i < nl; ++i) {
        int64_t dl = (nh > 0) ? ((i > 0) ? high[i - 1u] : high[0]) : 0;
        int64_t dr = (nh > 0) ? ((i < nh) ? high[i] : high[nh - 1u]) : 0;
        if (!jph_add_i64(src[2u * i], jph_lifting_average(dl, dr, 2, 2), &low[i]))
            return EXR_ERROR_CORRUPT;
    }
    return EXR_SUCCESS;
}

exr_result exr_jph_forward_nlt_type3_i32(int32_t *_Nullable __counted_by_or_null(count) data, size_t count,
                                         uint32_t bit_depth) {
    size_t i;
    int64_t bias;
    if (bit_depth == 0 || bit_depth > 32u) return EXR_ERROR_INVALID_ARGUMENT;
    if (count == 0) return EXR_SUCCESS;
    if (!data) return EXR_ERROR_INVALID_ARGUMENT;
    bias = ((int64_t)1 << (bit_depth - 1u)) + 1;
    for (i = 0; i < count; ++i) {
        int64_t v = data[i];
        if (v == INT32_MIN) return EXR_ERROR_CORRUPT;
        if (v < 0) {
            int64_t neg = -v - bias;
            if (neg < INT32_MIN || neg > INT32_MAX) return EXR_ERROR_CORRUPT;
            data[i] = (int32_t)neg;
        }
    }
    return EXR_SUCCESS;
}

void jph_nlt_type3_i32_scalar(int32_t *__counted_by(count) data, size_t count, int32_t biasm1) {
    size_t i;
    for (i = 0; i < count; ++i)
        if (data[i] < 0) data[i] = ~data[i] - biasm1;
}


static int jph_vertical_shape_valid(size_t width, size_t rw, size_t lh, size_t hh) {
    if (rw > width || hh > lh || lh - hh > 1 || lh > SIZE_MAX - hh)
        return 0;
    return width == 0 || lh + hh <= SIZE_MAX / width;
}

/* Row-wise (column-parallel) vertical inverse reversible 5/3, int32. This is the
 * source of truth for the SIMD jph_inverse_53_vert_i32_avx2: it must stay
 * bit-identical. `temp` holds `lh` contiguous low-rows [0..lh) then `hh`
 * high-rows [lh..lh+hh), each `rw` wide (stride rw). The rh = lh+hh
 * reconstructed rows are written interleaved into `data` (stride `width`): even
 * output row 2i is the predict of low row i, odd output row 2i+1 the update of
 * high row i. Per column this is exactly exr_jph_inverse_53_i32; running it
 * row-wise over all columns avoids the strided gather/scatter (and the natural
 * SIMD axis is the column, so it vectorizes cleanly). Returns EXR_ERROR_CORRUPT
 * iff any reconstructed sample leaves int32 (matching the 1D kernel). */
exr_result exr_jph_inverse_53_vert_i32(const int32_t *_Nullable __counted_by_or_null((lh + hh) * rw) temp, size_t rw,
                                       size_t lh, size_t hh,
                                       int32_t *_Nullable __counted_by_or_null((lh + hh) * width) data, size_t width) {
    size_t i, c;
    if (!jph_vertical_shape_valid(width, rw, lh, hh)) return EXR_ERROR_INVALID_ARGUMENT;
    if (rw == 0 || lh == 0) return EXR_SUCCESS;
    if (!temp || !data) return EXR_ERROR_INVALID_ARGUMENT;
    if (hh == 0u) {                   /* rh == 1: copy low row 0 verbatim */
        for (c = 0u; c < rw; ++c) data[c] = temp[c];
        return EXR_SUCCESS;
    }
    /* Phase 1: even output rows -> data[2i]. */
    for (i = 0u; i < lh; ++i) {
        const int32_t *lo = temp + i * rw;
        const int32_t *hL = temp + (lh + (i > 0u ? i - 1u : 0u)) * rw;
        const int32_t *hR = temp + (lh + (i < hh ? i : hh - 1u)) * rw;
        int32_t *dst = data + (2u * i) * width;
        for (c = 0u; c < rw; ++c) {
            int64_t e = (int64_t)lo[c] -
                        jph_floor_div_pow2((int64_t)hL[c] + (int64_t)hR[c] + 2, 2);
            exr_result rc = jph_i64_to_i32(e, &dst[c]);
            if (rc != EXR_SUCCESS) return rc;
        }
    }
    /* Phase 2: odd output rows -> data[2i+1], reading even rows back from data.
     * Every even of the whole plane has passed the int32 range check above, so
     * each read-back equals its exact int64 value -- bit-identical to the 1D
     * kernel, which likewise reads narrowed evens back for the update. */
    for (i = 0u; i < hh; ++i) {
        const int32_t *hi = temp + (lh + i) * rw;
        const int32_t *e0p = data + (2u * i) * width;
        const int32_t *e1p = data + (2u * (i + 1u < lh ? i + 1u : i)) * width;
        int32_t *dst = data + (2u * i + 1u) * width;
        for (c = 0u; c < rw; ++c) {
            int64_t o = (int64_t)hi[c] +
                        jph_floor_div_pow2((int64_t)e0p[c] + (int64_t)e1p[c], 1);
            exr_result rc = jph_i64_to_i32(o, &dst[c]);
            if (rc != EXR_SUCCESS) return rc;
        }
    }
    return EXR_SUCCESS;
}

/* Row-wise (column-parallel) vertical inverse 5/3, int64. Source of truth for
 * jph_inverse_53_vert_i64_avx2. Mirrors exr_jph_inverse_53_vert_i32 but stays
 * full int64 (with checked lifting arithmetic): `temp` holds lh low-rows then hh
 * high-rows (stride rw); writes the rh interleaved rows into `data` (stride
 * width). Per column this is exactly jph_inverse_53_i64. */
exr_result jph_inverse_53_vert_i64(const int64_t *_Nullable __counted_by_or_null((lh + hh) * rw) temp, size_t rw,
                                   size_t lh, size_t hh,
                                   int64_t *_Nullable __counted_by_or_null((lh + hh) * width) data, size_t width) {
    size_t i, c;
    if (!jph_vertical_shape_valid(width, rw, lh, hh)) return EXR_ERROR_INVALID_ARGUMENT;
    if (rw == 0 || lh == 0) return EXR_SUCCESS;
    if (!temp || !data) return EXR_ERROR_INVALID_ARGUMENT;
    if (hh == 0u) { /* rh == 1: copy low row 0 */
        for (c = 0u; c < rw; ++c) data[c] = temp[c];
        return EXR_SUCCESS;
    }
    /* Phase 1: even rows -> data[2i]. */
    for (i = 0u; i < lh; ++i) {
        const int64_t *lo = temp + i * rw;
        const int64_t *hL = temp + (lh + (i > 0u ? i - 1u : 0u)) * rw;
        const int64_t *hR = temp + (lh + (i < hh ? i : hh - 1u)) * rw;
        int64_t *dst = data + (2u * i) * width;
        for (c = 0u; c < rw; ++c)
            if (!jph_sub_i64(lo[c], jph_lifting_average(hL[c], hR[c], 2, 2), &dst[c]))
                return EXR_ERROR_CORRUPT;
    }
    /* Phase 2: odd rows -> data[2i+1], reading even rows back from data. */
    for (i = 0u; i < hh; ++i) {
        const int64_t *hi = temp + (lh + i) * rw;
        const int64_t *e0p = data + (2u * i) * width;
        const int64_t *e1p = data + (2u * (i + 1u < lh ? i + 1u : i)) * width;
        int64_t *dst = data + (2u * i + 1u) * width;
        for (c = 0u; c < rw; ++c)
            if (!jph_add_i64(hi[c], jph_lifting_average(e0p[c], e1p[c], 1, 0), &dst[c]))
                return EXR_ERROR_CORRUPT;
    }
    return EXR_SUCCESS;
}

/* Row-wise (column-parallel) forward reversible 5/3 vertical pass, int32. Source
 * of truth for jph_forward_53_vert_i32_avx2 (must stay bit-identical). Reads the
 * rh = lh+hh interleaved rows of `data` (stride `width`) -- even rows 2i, odd
 * rows 2i+1 -- and writes the subband layout into `temp` (stride rw): lh low-rows
 * [0..lh) then hh high-rows [lh..lh+hh). Per column this is exactly
 * jph_forward_53_i32; doing it row-wise avoids the strided column gather/scatter
 * (columns are the natural SIMD axis). `data` and `temp` are distinct buffers. */
exr_result jph_forward_53_vert_i32(const int32_t *_Nullable __counted_by_or_null((lh + hh) * width) data, size_t width,
                                           size_t rw, size_t lh, size_t hh,
                                           int32_t *_Nullable __counted_by_or_null((lh + hh) * rw) temp) {
    size_t i, c;
    if (!jph_vertical_shape_valid(width, rw, lh, hh)) return EXR_ERROR_INVALID_ARGUMENT;
    if (rw == 0 || lh == 0) return EXR_SUCCESS;
    if (!temp || !data) return EXR_ERROR_INVALID_ARGUMENT;
    /* Phase 1: high rows -> temp[(lh+i)*rw] */
    for (i = 0u; i < hh; ++i) {
        const int32_t *e0 = data + (2u * i) * width;
        const int32_t *e1 = data + (2u * (i + 1u < lh ? i + 1u : i)) * width;
        const int32_t *od = data + (2u * i + 1u) * width;
        int32_t *hd = temp + (lh + i) * rw;
        for (c = 0u; c < rw; ++c)
            hd[c] = (int32_t)((int64_t)od[c] -
                              jph_floor_div_pow2((int64_t)e0[c] + (int64_t)e1[c], 1));
    }
    /* Phase 2: low rows -> temp[i*rw] */
    for (i = 0u; i < lh; ++i) {
        const int32_t *e0 = data + (2u * i) * width;
        int32_t *ld = temp + i * rw;
        if (hh == 0u) {
            for (c = 0u; c < rw; ++c) ld[c] = e0[c];
        } else {
            const int32_t *hl = temp + (lh + (i > 0u ? i - 1u : 0u)) * rw;
            const int32_t *hr = temp + (lh + (i < hh ? i : hh - 1u)) * rw;
            for (c = 0u; c < rw; ++c)
                ld[c] = (int32_t)((int64_t)e0[c] +
                                  jph_floor_div_pow2((int64_t)hl[c] + (int64_t)hr[c] + 2, 2));
        }
    }
    return EXR_SUCCESS;
}

/* Row-wise (column-parallel) forward reversible 5/3 vertical pass, int64. Source
 * of truth for jph_forward_53_vert_i64_avx2 (must stay bit-identical). Reads the
 * rh = lh+hh interleaved rows of `data` (stride `width`) -- even rows 2i, odd
 * rows 2i+1 -- and writes the subband layout into `temp` (stride rw): lh low-rows
 * [0..lh) then hh high-rows [lh..lh+hh). Per column this is exactly
 * jph_forward_53_i64; doing it row-wise avoids the strided column gather/scatter
 * (columns are the natural SIMD axis). `data` and `temp` are distinct buffers. */
static int64_t jph_signed_lifting_word(uint64_t bits) {
    if (bits <= INT64_MAX) return (int64_t)bits;
    return -1 - (int64_t)(UINT64_MAX - bits);
}

exr_result jph_forward_53_vert_i64(const int64_t *_Nullable __counted_by_or_null((lh + hh) * width) data, size_t width,
                                   size_t rw, size_t lh, size_t hh,
                                   int64_t *_Nullable __counted_by_or_null((lh + hh) * rw) temp) {
    size_t i, c;
    if (!jph_vertical_shape_valid(width, rw, lh, hh)) return EXR_ERROR_INVALID_ARGUMENT;
    if (rw == 0 || lh == 0) return EXR_SUCCESS;
    if (!temp || !data) return EXR_ERROR_INVALID_ARGUMENT;
    /* Phase 1: high rows -> temp[(lh+i)*rw]. high[i] = odd[i] - floor((e0+e1)/2)
     * where e1 (even[i+1]) clamps to even[i] at the bottom edge. */
    for (i = 0u; i < hh; ++i) {
        const int64_t *e0 = data + (2u * i) * width;
        const int64_t *e1 = data + (2u * (i + 1u < lh ? i + 1u : i)) * width;
        const int64_t *od = data + (2u * i + 1u) * width;
        int64_t *hd = temp + (lh + i) * rw;
        for (c = 0u; c < rw; ++c) {
            /* Match the SIMD lane arithmetic even for full-width test inputs. */
            int64_t sum = jph_signed_lifting_word((uint64_t)e0[c] + (uint64_t)e1[c]);
            int64_t prediction = jph_floor_div_pow2(sum, 1);
            hd[c] = jph_signed_lifting_word((uint64_t)od[c] - (uint64_t)prediction);
        }
    }
    /* Phase 2: low rows -> temp[i*rw]. low[i] = even[i] + floor((dl+dr+2)/4),
     * dl=high[i-1] (clamp 0), dr=high[i] (clamp hh-1). hh==0 -> low[i]=even[i]. */
    for (i = 0u; i < lh; ++i) {
        const int64_t *e0 = data + (2u * i) * width;
        int64_t *ld = temp + i * rw;
        if (hh == 0u) {
            for (c = 0u; c < rw; ++c) ld[c] = e0[c];
        } else {
            const int64_t *hl = temp + (lh + (i > 0u ? i - 1u : 0u)) * rw;
            const int64_t *hr = temp + (lh + (i < hh ? i : hh - 1u)) * rw;
            for (c = 0u; c < rw; ++c) {
                int64_t sum = jph_signed_lifting_word((uint64_t)hl[c] + (uint64_t)hr[c] + 2);
                int64_t update = jph_floor_div_pow2(sum, 2);
                ld[c] = jph_signed_lifting_word((uint64_t)e0[c] + (uint64_t)update);
            }
        }
    }
    return EXR_SUCCESS;
}

/* Runtime dispatch into legacy SIMD declarations using validated spans. */
#if defined(EXR_X86)
__unsafe static size_t jph_rct_i32_simd(int32_t *__counted_by(count) c0,
    int32_t *__counted_by(count) c1, int32_t *__counted_by(count) c2,
    size_t count, int inverse) {
    uint32_t caps = exr_cpu_caps();
    if (caps & EXR_SIMD_AVX2)
        return inverse ? jph_inverse_rct_i32_avx2(c0, c1, c2, count)
                       : jph_forward_rct_i32_avx2(c0, c1, c2, count);
    if (caps & EXR_SIMD_SSE2)
        return inverse ? jph_inverse_rct_i32_sse2(c0, c1, c2, count)
                       : jph_forward_rct_i32_sse2(c0, c1, c2, count);
    return 0;
}
#endif

#if defined(EXR_X86) || defined(EXR_NEON)
__unsafe static int jph_nlt_i32_simd(int32_t *__counted_by(count) data,
    size_t count, int32_t biasm1) {
#if defined(EXR_X86)
    uint32_t caps = exr_cpu_caps();
    if (caps & EXR_SIMD_AVX2) jph_nlt_type3_i32_avx2(data, count, biasm1);
    else if (caps & EXR_SIMD_SSE2) jph_nlt_type3_i32_sse2(data, count, biasm1);
    else return 0;
#else
    jph_nlt_type3_i32_neon(data, count, biasm1);
#endif
    return 1;
}
#endif

#if defined(EXR_X86) || defined(EXR_NEON)
__unsafe static int jph_nlt_i64_simd(int64_t *__counted_by(count) data,
    size_t count, int64_t bias) {
#if defined(EXR_X86)
    uint32_t caps = exr_cpu_caps();
    if (caps & EXR_SIMD_AVX2) jph_nlt_type3_i64_avx2(data, count, bias);
    else if (caps & EXR_SIMD_SSE2) jph_nlt_type3_i64_sse2(data, count, bias);
    else return 0;
#else
    jph_nlt_type3_i64_neon(data, count, bias);
#endif
    return 1;
}
#endif

exr_result exr_jph_inverse_rct_i32(int32_t *_Nullable __counted_by_or_null(count) c0, int32_t *_Nullable __counted_by_or_null(count) c1, int32_t *_Nullable __counted_by_or_null(count) c2,
                                   size_t count) {
    size_t i = 0;
    if (count == 0) return EXR_SUCCESS;
    if (!c0 || !c1 || !c2) return EXR_ERROR_INVALID_ARGUMENT;
#if defined(EXR_X86)
    i = jph_rct_i32_simd(c0, c1, c2, count, 1);
#endif
    for (; i < count; ++i) {
        int64_t y = c0[i];
        int64_t db = c1[i];
        int64_t dr = c2[i];
        int64_t g = y - jph_floor_div_pow2(db + dr, 2);
        int64_t r = dr + g;
        int64_t b = db + g;
        exr_result rc = jph_i64_to_i32(r, &c0[i]);
        if (rc != EXR_SUCCESS) return rc;
        rc = jph_i64_to_i32(g, &c1[i]);
        if (rc != EXR_SUCCESS) return rc;
        rc = jph_i64_to_i32(b, &c2[i]);
        if (rc != EXR_SUCCESS) return rc;
    }
    return EXR_SUCCESS;
}

/* Forward RCT: R/G/B → Y/Cb/Cr (inverse of existing inverse_rct). */
exr_result exr_jph_forward_rct_i32(int32_t *_Nullable __counted_by_or_null(count) c0, int32_t *_Nullable __counted_by_or_null(count) c1, int32_t *_Nullable __counted_by_or_null(count) c2,
                                   size_t count) {
    size_t i = 0;
    if (count == 0) return EXR_SUCCESS;
    if (!c0 || !c1 || !c2) return EXR_ERROR_INVALID_ARGUMENT;
#if defined(EXR_X86)
    i = jph_rct_i32_simd(c0, c1, c2, count, 0);
#endif
    for (; i < count; ++i) {
        int64_t r = c0[i], g = c1[i], b = c2[i];
        int64_t y  = jph_floor_div_pow2(r + b + 2 * g, 2);
        int64_t db = b - g;
        int64_t dr = r - g;
        if (y < INT32_MIN || y > INT32_MAX ||
            db < INT32_MIN || db > INT32_MAX ||
            dr < INT32_MIN || dr > INT32_MAX)
            return EXR_ERROR_CORRUPT;
        c0[i] = (int32_t)y;
        c1[i] = (int32_t)db;
        c2[i] = (int32_t)dr;
    }
    return EXR_SUCCESS;
}

exr_result jph_inverse_rct_i64(int64_t *_Nullable __counted_by_or_null(count) c0, int64_t *_Nullable __counted_by_or_null(count) c1, int64_t *_Nullable __counted_by_or_null(count) c2,
                                      size_t count) {
    size_t i;
    if (count == 0) return EXR_SUCCESS;
    if (!c0 || !c1 || !c2) return EXR_ERROR_INVALID_ARGUMENT;
    for (i = 0; i < count; ++i) {
        int64_t y = c0[i];
        int64_t db = c1[i];
        int64_t dr = c2[i];
        int64_t g, r, b;
        if (!jph_sub_i64(y, jph_lifting_average(db, dr, 2, 0), &g) ||
            !jph_add_i64(dr, g, &r) || !jph_add_i64(db, g, &b))
            return EXR_ERROR_CORRUPT;
        c0[i] = r;
        c1[i] = g;
        c2[i] = b;
    }
    return EXR_SUCCESS;
}

exr_result jph_forward_rct_i64(int64_t *_Nullable __counted_by_or_null(count) c0, int64_t *_Nullable __counted_by_or_null(count) c1, int64_t *_Nullable __counted_by_or_null(count) c2,
                                      size_t count) {
    size_t i;
    if (count == 0) return EXR_SUCCESS;
    if (!c0 || !c1 || !c2) return EXR_ERROR_INVALID_ARGUMENT;
    for (i = 0; i < count; ++i) {
        int64_t r = c0[i], g = c1[i], b = c2[i];
        int64_t cb, cr;
        if (!jph_sub_i64(b, g, &cb) || !jph_sub_i64(r, g, &cr))
            return EXR_ERROR_CORRUPT;
        /* Combine quotients and remainders to avoid overflowing the weighted sum. */
        int64_t rq = jph_floor_div_pow2(r, 2);
        int64_t bq = jph_floor_div_pow2(b, 2);
        int64_t gq = jph_floor_div_pow2(g, 1);
        int64_t remainder = (r - rq * 4) + (b - bq * 4) + (g - gq * 2) * 2;
        c0[i] = rq + bq + gq + remainder / 4;
        c1[i] = cb;
        c2[i] = cr;
    }
    return EXR_SUCCESS;
}

/* Scalar reference: if v<0, v = ~v - biasm1 (== -v-bias for bit_depth<=31). */
exr_result exr_jph_apply_nlt_type3_i32(int32_t *_Nullable __counted_by_or_null(count) data, size_t count,
                                       uint32_t bit_depth) {
    size_t i;
    int64_t bias;
    if (bit_depth == 0 || bit_depth > 32u) return EXR_ERROR_INVALID_ARGUMENT;
    if (count == 0) return EXR_SUCCESS;
    if (!data) return EXR_ERROR_INVALID_ARGUMENT;
    bias = ((int64_t)1 << (bit_depth - 1u)) + 1;
    /* For bit_depth <= 31, -v-bias always lands in int32 (~v in [0,2^31-1],
     * minus a non-negative bias-1), so it equals ~v-(bias-1) computed purely in
     * int32 - no range check needed; dispatch to SIMD. */
    if (bit_depth <= 31u) {
        int32_t biasm1 = (int32_t)(bias - 1);
#if defined(EXR_X86) || defined(EXR_NEON)
        if (jph_nlt_i32_simd(data, count, biasm1)) return EXR_SUCCESS;
#endif
        jph_nlt_type3_i32_scalar(data, count, biasm1);
        return EXR_SUCCESS;
    }
    /* bit_depth == 32 (not reached on the all-HALF int32 fast path). */
    for (i = 0; i < count; ++i) {
        int64_t v = data[i];
        if (v < 0) {
            exr_result rc = jph_i64_to_i32(-v - bias, &data[i]);
            if (rc != EXR_SUCCESS) return rc;
        }
    }
    return EXR_SUCCESS;
}

exr_result jph_apply_nlt_type3_i64(int64_t *_Nullable __counted_by_or_null(count) data, size_t count,
                                          uint32_t bit_depth) {
    int64_t bias;
    if (bit_depth == 0 || bit_depth > 32u) return EXR_ERROR_INVALID_ARGUMENT;
    if (count == 0) return EXR_SUCCESS;
    if (!data) return EXR_ERROR_INVALID_ARGUMENT;
    bias = ((int64_t)1 << (bit_depth - 1u)) + 1;
#if defined(EXR_X86) || defined(EXR_NEON)
    if (jph_nlt_i64_simd(data, count, bias)) return EXR_SUCCESS;
#endif
    jph_nlt_type3_i64_scalar(data, count, bias);
    return EXR_SUCCESS;
}

/* Scalar reference (source of truth) for the NLT type-3 involution. */
void jph_nlt_type3_i64_scalar(int64_t *__counted_by(count) data, size_t count, int64_t bias) {
    size_t i;
    for (i = 0; i < count; ++i) {
        if (data[i] < 0) data[i] = jph_signed_lifting_word((uint64_t)~data[i] - ((uint64_t)bias - 1));
    }
}
