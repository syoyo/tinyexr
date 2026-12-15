/*
 * TinyEXR HTJ2K forward and inverse wavelet traversal.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_scalar.h"
#include "exr_jph_profile.h"
#include "exr_jph_workspace.h"
#include "exr_safec_helpers.h"
#include "exr_jph_wavelet_trust.h"

static int jph_wavelet_simd_available(void) {
#if defined(EXR_X86)
    return (exr_cpu_caps() & EXR_SIMD_AVX2) != 0;
#elif defined(EXR_NEON)
    return 1;
#else
    return 0;
#endif
}

static const exr_allocator *jph_wavelet_allocator(const exr_allocator *_Nullable a) {
    static const exr_allocator empty = {0};
    const exr_allocator *d;
    if (a) return a;
    d = exr_default_allocator();
    return d ? d : &empty;
}

static int jph_wavelet_bad_size(size_t width, size_t height, size_t *count) {
    return exr_mul_ovf(width, height, count);
}

/* The callers validate the image geometry and reserve the SIMD scratch.
 * These wrappers bridge the legacy SIMD declarations. */
#if defined(EXR_X86)
static exr_result jph_inverse_bounded_level(
    int32_t *__counted_by(width * rh) data, size_t width, size_t rw, size_t rh,
    int32_t *__counted_by(rw * rh) temp, int32_t *__counted_by(rw) ev,
    int32_t *__counted_by(rw) od) {
    exr_result rc = jph_inverse_53_i32_bounded_rows_avx2(data, width, rw, rh, temp, ev, od);
    if (rc != EXR_SUCCESS) return rc;
    return jph_inverse_53_vert_i32_bounded_avx2(
        temp, rw, rh / 2 + rh % 2, rh / 2, data, width);
}
#endif

#if defined(EXR_X86) || defined(EXR_NEON)
static exr_result jph_inverse_row32(
    const int32_t *__counted_by(rw) row, size_t rw, int32_t *__counted_by(rw) out,
    int64_t *__counted_by(rw) ev, int64_t *__counted_by(rw) od) {
    size_t lw = rw / 2 + rw % 2;
#if defined(EXR_X86)
    return jph_inverse_53_i32_avx2(row, lw, row + lw, rw / 2, out, rw, ev, od);
#else
    return jph_inverse_53_i32_neon(row, lw, row + lw, rw / 2, out, rw, ev, od);
#endif
}

static exr_result jph_inverse_cols32(
    const int32_t *__counted_by(rw * rh) temp, size_t rw, size_t rh,
    int32_t *__counted_by(width * rh) data, size_t width) {
#if defined(EXR_X86)
    return jph_inverse_53_vert_i32_avx2(temp, rw, rh / 2 + rh % 2, rh / 2, data, width);
#else
    return jph_inverse_53_vert_i32_neon(temp, rw, rh / 2 + rh % 2, rh / 2, data, width);
#endif
}

static exr_result jph_inverse_row64(
    const int64_t *__counted_by(rw) row, size_t rw, int64_t *__counted_by(rw) out,
    int64_t *__counted_by(rw) ev, int64_t *__counted_by(rw) od) {
    size_t lw = rw / 2 + rw % 2;
#if defined(EXR_X86)
    return jph_inverse_53_i64_avx2(row, lw, row + lw, rw / 2, out, rw, ev, od);
#else
    return jph_inverse_53_i64_neon(row, lw, row + lw, rw / 2, out, rw, ev, od);
#endif
}

static exr_result jph_inverse_cols64(
    const int64_t *__counted_by(rw * rh) temp, size_t rw, size_t rh,
    int64_t *__counted_by(width * rh) data, size_t width) {
#if defined(EXR_X86)
    return jph_inverse_53_vert_i64_avx2(temp, rw, rh / 2 + rh % 2, rh / 2, data, width);
#else
    return jph_inverse_53_vert_i64_neon(temp, rw, rh / 2 + rh % 2, rh / 2, data, width);
#endif
}
#endif

static size_t jph_wavelet_extent(size_t size, unsigned shift) {
    while (shift--) size = size / 2 + size % 2;
    return size;
}

/* Levels `levels` down to stop + 1: stop 0 is the whole inverse, stop 1
 * leaves the finest level to jph_inverse_fused_half. */
static exr_result jph_inverse_levels32(
    int32_t *__counted_by(width * height) data, size_t width, size_t height,
    unsigned levels, unsigned stop, int use_simd, int bounded, JphDecodeWorkspace *ws) {
    int32_t *temp = ws->inv53_temp32.data;
    if (!temp) return EXR_ERROR_OUT_OF_MEMORY;
#if defined(EXR_X86)
    int32_t *even32 = ws->inv53_ev32.data, *odd32 = ws->inv53_od32.data;
#else
    (void)bounded;
#endif
#if defined(EXR_X86) || defined(EXR_NEON)
    int64_t *even64 = ws->inv53_ev64.data, *odd64 = ws->inv53_od64.data;
#else
    (void)use_simd;
#endif
    for (unsigned level = levels; level > stop; --level) {
        size_t rw = jph_wavelet_extent(width, level - 1);
        size_t rh = jph_wavelet_extent(height, level - 1);
        size_t lw = rw / 2 + rw % 2;
        exr_result rc;
#if defined(EXR_X86)
        if (use_simd && bounded) {
            if (!even32 || !odd32) return EXR_ERROR_OUT_OF_MEMORY;
            rc = jph_inverse_bounded_level(data, width, rw, rh, temp, even32, odd32);
            if (rc != EXR_SUCCESS) return rc;
            continue;
        }
#endif
        for (size_t y = 0; y < rh; ++y) {
            const int32_t *row = data + y * width;
#if defined(EXR_X86) || defined(EXR_NEON)
            if (use_simd) {
                if (!even64 || !odd64) return EXR_ERROR_OUT_OF_MEMORY;
                rc = jph_inverse_row32(row, rw, temp + y * rw, even64, odd64);
            } else
#endif
            {
                rc = exr_jph_inverse_53_i32(row, lw, row + lw, rw / 2, temp + y * rw, rw);
            }
            if (rc != EXR_SUCCESS) return rc;
        }
#if defined(EXR_X86) || defined(EXR_NEON)
        if (use_simd) rc = jph_inverse_cols32(temp, rw, rh, data, width);
        else
#endif
        {
            rc = exr_jph_inverse_53_vert_i32(temp, rw, rh / 2 + rh % 2, rh / 2, data, width);
        }
        if (rc != EXR_SUCCESS) return rc;
    }
    return EXR_SUCCESS;
}

static exr_result jph_inverse_53_2d_i32_stop(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels, unsigned stop, JphDecodeWorkspace *ws, int bounded) {
    if (levels > 32) return EXR_ERROR_INVALID_ARGUMENT;
    if (width == 0 || height == 0 || levels == 0) return EXR_SUCCESS;
    if (!data) return EXR_ERROR_INVALID_ARGUMENT;
    size_t count;
    if (jph_wavelet_bad_size(width, height, &count)) return EXR_ERROR_CORRUPT;

    const exr_allocator *alloc = jph_wavelet_allocator(a);
    exr_result rc = jph_buffer_reserve_i32(alloc, &ws->inv53_temp32, count);
    if (rc != EXR_SUCCESS) return rc;
    int use_simd = jph_wavelet_simd_available();
#if defined(EXR_X86)
    if (use_simd && bounded) {
        rc = jph_buffer_reserve_i32(alloc, &ws->inv53_ev32, width);
        if (rc != EXR_SUCCESS) return rc;
        rc = jph_buffer_reserve_i32(alloc, &ws->inv53_od32, width);
        if (rc != EXR_SUCCESS) return rc;
    } else
#endif
    if (use_simd) {
        rc = jph_buffer_reserve_i64(alloc, &ws->inv53_ev64, width);
        if (rc != EXR_SUCCESS) return rc;
        rc = jph_buffer_reserve_i64(alloc, &ws->inv53_od64, width);
        if (rc != EXR_SUCCESS) return rc;
    }
    return jph_inverse_levels32(data, width, height, levels, stop, use_simd, bounded, ws);
}

exr_result jph_inverse_53_2d_i32_ws(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels, JphDecodeWorkspace *ws, int bounded) {
    return jph_inverse_53_2d_i32_stop(a, data, width, height, levels, 0u, ws, bounded);
}

exr_result exr_jph_inverse_53_2d_i32(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels) {
    if (levels > 32) return EXR_ERROR_INVALID_ARGUMENT;
    if (width == 0 || height == 0 || levels == 0) return EXR_SUCCESS;
    if (!data) return EXR_ERROR_INVALID_ARGUMENT;
    /* Reject overflow before passing the dependent span to the workspace API. */
    if (width > SIZE_MAX / height) return EXR_ERROR_CORRUPT;
    const exr_allocator *alloc = jph_wavelet_allocator(a);
    JphDecodeWorkspace ws;
    jph_decode_workspace_init(&ws);
    exr_result rc = jph_inverse_53_2d_i32_ws(alloc, data, width, height, levels, &ws, 0);
    jph_decode_workspace_free(alloc, &ws);
    return rc;
}

exr_result jph_inverse_53_2d_i64(const exr_allocator *_Nullable a,
    int64_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels) {
    if (levels > 32) return EXR_ERROR_INVALID_ARGUMENT;
    if (width == 0 || height == 0 || levels == 0) return EXR_SUCCESS;
    if (!data) return EXR_ERROR_INVALID_ARGUMENT;
    size_t count;
    if (jph_wavelet_bad_size(width, height, &count)) return EXR_ERROR_CORRUPT;

    const exr_allocator *alloc = jph_wavelet_allocator(a);
    JphBuffer_i64 temp_buf = {0}, even_buf = {0}, odd_buf = {0};
    exr_result rc = jph_buffer_reserve_i64(alloc, &temp_buf, count);
    if (rc != EXR_SUCCESS) goto done;
    int64_t *temp = temp_buf.data;
    if (!temp) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
#if defined(EXR_X86) || defined(EXR_NEON)
    int use_simd = jph_wavelet_simd_available();
    if (use_simd) {
        rc = jph_buffer_reserve_i64(alloc, &even_buf, width);
        if (rc != EXR_SUCCESS) goto done;
        rc = jph_buffer_reserve_i64(alloc, &odd_buf, width);
        if (rc != EXR_SUCCESS) goto done;
    }
    int64_t *even = even_buf.data, *odd = odd_buf.data;
#endif
    for (unsigned level = levels; level > 0; --level) {
        size_t rw = jph_wavelet_extent(width, level - 1);
        size_t rh = jph_wavelet_extent(height, level - 1);
        size_t lw = rw / 2 + rw % 2;
        for (size_t y = 0; y < rh; ++y) {
            const int64_t *row = data + y * width;
#if defined(EXR_X86) || defined(EXR_NEON)
            if (use_simd) {
                if (!even || !odd) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
                rc = jph_inverse_row64(row, rw, temp + y * rw, even, odd);
            } else
#endif
            {
                rc = jph_inverse_53_i64(row, lw, row + lw, rw / 2, temp + y * rw, rw);
            }
            if (rc != EXR_SUCCESS) goto done;
        }
#if defined(EXR_X86) || defined(EXR_NEON)
        if (use_simd) rc = jph_inverse_cols64(temp, rw, rh, data, width);
        else
#endif
        {
            rc = jph_inverse_53_vert_i64(temp, rw, rh / 2 + rh % 2, rh / 2, data, width);
        }
        if (rc != EXR_SUCCESS) goto done;
    }
done:
    jph_buffer_free_i64(alloc, &odd_buf);
    jph_buffer_free_i64(alloc, &even_buf);
    jph_buffer_free_i64(alloc, &temp_buf);
    return rc;
}


#if defined(EXR_X86)
static exr_result jph_forward_row32(
    const int32_t *__counted_by(rw) row, size_t rw,
    int32_t *__counted_by(lw) low, size_t lw,
    int32_t *__counted_by(rw / 2) high, int64_t *__counted_by(rw) ev,
    int64_t *__counted_by(rw) od) {
    return jph_forward_53_i32_avx2(row, rw, low, lw, high, rw / 2, ev, od);
}

static exr_result jph_forward_cols32(
    const int32_t *__counted_by(width * rh) data, size_t width, size_t rw, size_t rh,
    int32_t *__counted_by(rw * rh) temp) {
    return jph_forward_53_vert_i32_avx2(data, width, rw, rh / 2 + rh % 2, rh / 2, temp);
}

/* One bounded level: columns into temp, then each row of temp back into data
 * as its low then high halves. */
static exr_result jph_forward_bounded_level(
    int32_t *__counted_by(width * rh) data, size_t width, size_t rw, size_t rh,
    int32_t *__counted_by(rw * rh) temp) {
    size_t lw = rw / 2 + rw % 2;
    exr_result rc = jph_forward_53_vert_i32_bounded_avx2(
        data, width, rw, rh / 2 + rh % 2, rh / 2, temp);
    for (size_t y = 0; rc == EXR_SUCCESS && y < rh; ++y)
        rc = jph_forward_53_i32_bounded_avx2(temp + y * rw, rw, data + y * width, lw,
                                             data + y * width + lw, rw / 2);
    return rc;
}
#endif

static exr_result jph_forward_53_2d_i32_core(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels, int bounded, JphBuffer_i32 *temp_buf);

/* The core with a temporary plane that lives only for this call. */
static exr_result jph_forward_53_2d_i32_local(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels, int bounded) {
    JphBuffer_i32 temp = {0};
    exr_result rc = jph_forward_53_2d_i32_core(a, data, width, height, levels,
                                               bounded, &temp);
    jph_buffer_free_i32(jph_wavelet_allocator(a), &temp);
    return rc;
}

exr_result exr_jph_forward_53_2d_i32(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels) {
    size_t count;
    /* Checked before data is passed on with its count. */
    if (width && height && jph_wavelet_bad_size(width, height, &count))
        return levels > 32 ? EXR_ERROR_INVALID_ARGUMENT : EXR_ERROR_CORRUPT;
    return jph_forward_53_2d_i32_local(a, data, width, height, levels, 0);
}

exr_result jph_forward_53_2d_i32_bounded(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels) {
    size_t count;
    /* Checked before data is passed on with its count. */
    if (width && height && jph_wavelet_bad_size(width, height, &count))
        return levels > 32 ? EXR_ERROR_INVALID_ARGUMENT : EXR_ERROR_CORRUPT;
    return jph_forward_53_2d_i32_local(a, data, width, height, levels, 1);
}

exr_result jph_forward_53_2d_i32_bounded_ws(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels, JphBuffer_i32 *temp) {
    size_t count;
    if (width && height && jph_wavelet_bad_size(width, height, &count))
        return levels > 32 ? EXR_ERROR_INVALID_ARGUMENT : EXR_ERROR_CORRUPT;
    return jph_forward_53_2d_i32_core(a, data, width, height, levels, 1, temp);
}

static exr_result jph_forward_53_2d_i32_core(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels, int bounded, JphBuffer_i32 *temp_buf) {
    if (levels > 32) return EXR_ERROR_INVALID_ARGUMENT;
    if (width == 0 || height == 0 || levels == 0) return EXR_SUCCESS;
    if (!data) return EXR_ERROR_INVALID_ARGUMENT;
    size_t count;
    if (jph_wavelet_bad_size(width, height, &count)) return EXR_ERROR_CORRUPT;

    const exr_allocator *alloc = jph_wavelet_allocator(a);
    JphBuffer_i32 low_buf = {0}, high_buf = {0};
#if defined(EXR_X86)
    JphBuffer_i64 even_buf = {0}, odd_buf = {0};
#endif
    /* The caller owns the temporary plane, so it can keep it across calls. */
    exr_result rc = jph_buffer_reserve_i32(alloc, temp_buf, count);
    if (rc != EXR_SUCCESS) goto done;
    rc = jph_buffer_reserve_i32(alloc, &low_buf, width / 2 + width % 2);
    if (rc != EXR_SUCCESS) goto done;
    rc = jph_buffer_reserve_i32(alloc, &high_buf, width > 1 ? width / 2 : 1);
    if (rc != EXR_SUCCESS) goto done;
    int32_t *temp = temp_buf->data, *low = low_buf.data, *high = high_buf.data;
    if (!temp || !low || !high) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
#if defined(EXR_X86)
    int use_simd = jph_wavelet_simd_available();
    if (use_simd) {
        rc = jph_buffer_reserve_i64(alloc, &even_buf, width);
        if (rc != EXR_SUCCESS) goto done;
        rc = jph_buffer_reserve_i64(alloc, &odd_buf, width);
        if (rc != EXR_SUCCESS) goto done;
    }
    int64_t *even = even_buf.data, *odd = odd_buf.data;
#endif
    size_t rw = width, rh = height;
#if !defined(EXR_X86)
    (void)bounded;
#endif
    for (unsigned level = 0; level < levels; ++level) {
        size_t lw = rw / 2 + rw % 2, hw = rw / 2;
        size_t lh = rh / 2 + rh % 2, hh = rh / 2;
#if defined(EXR_X86)
        if (use_simd && bounded) {
            rc = jph_forward_bounded_level(data, width, rw, rh, temp);
            if (rc != EXR_SUCCESS) goto done;
            rw = lw;
            rh = lh;
            continue;
        }
        if (use_simd) rc = jph_forward_cols32(data, width, rw, rh, temp);
        else
#endif
        {
            rc = jph_forward_53_vert_i32(data, width, rw, lh, hh, temp);
        }
        if (rc != EXR_SUCCESS) goto done;
        for (size_t y = 0; y < rh; ++y) {
            const int32_t *row = temp + y * rw;
#if defined(EXR_X86)
            if (use_simd) {
                if (!even || !odd) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
                rc = jph_forward_row32(row, rw, low, lw, high, even, odd);
            } else
#endif
            {
                rc = jph_forward_53_i32(row, rw, low, lw, high, hw);
            }
            if (rc != EXR_SUCCESS) goto done;
            int32_t *output = data + y * width;
            for (size_t x = 0; x < lw; ++x) output[x] = low[x];
            for (size_t x = 0; x < hw; ++x) output[lw + x] = high[x];
        }
        rw = lw;
        rh = lh;
    }
done:
#if defined(EXR_X86)
    jph_buffer_free_i64(alloc, &odd_buf);
    jph_buffer_free_i64(alloc, &even_buf);
#endif
    jph_buffer_free_i32(alloc, &high_buf);
    jph_buffer_free_i32(alloc, &low_buf);
    return rc;
}


#if defined(EXR_X86) || defined(EXR_NEON)
static exr_result jph_forward_row64(
    const int64_t *__counted_by(rw) row, size_t rw,
    int64_t *__counted_by(lw) low, size_t lw,
    int64_t *__counted_by(rw / 2) high, int64_t *__counted_by(rw) ev,
    int64_t *__counted_by(rw) od) {
#if defined(EXR_X86)
    return jph_forward_53_i64_avx2(row, rw, low, lw, high, rw / 2, ev, od);
#else
    return jph_forward_53_i64_neon(row, rw, low, lw, high, rw / 2, ev, od);
#endif
}

static exr_result jph_forward_cols64(
    const int64_t *__counted_by(width * rh) data, size_t width, size_t rw, size_t rh,
    int64_t *__counted_by(rw * rh) temp) {
#if defined(EXR_X86)
    return jph_forward_53_vert_i64_avx2(data, width, rw, rh / 2 + rh % 2, rh / 2, temp);
#else
    return jph_forward_53_vert_i64_neon(data, width, rw, rh / 2 + rh % 2, rh / 2, temp);
#endif
}
#endif

exr_result jph_forward_53_2d_i64(const exr_allocator *_Nullable a,
    int64_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels) {
    if (levels > 32) return EXR_ERROR_INVALID_ARGUMENT;
    if (width == 0 || height == 0 || levels == 0) return EXR_SUCCESS;
    if (!data) return EXR_ERROR_INVALID_ARGUMENT;
    size_t count;
    if (jph_wavelet_bad_size(width, height, &count)) return EXR_ERROR_CORRUPT;

    const exr_allocator *alloc = jph_wavelet_allocator(a);
    JphBuffer_i64 temp_buf = {0}, low_buf = {0}, high_buf = {0};
#if defined(EXR_X86) || defined(EXR_NEON)
    JphBuffer_i64 even_buf = {0}, odd_buf = {0};
#endif
    exr_result rc = jph_buffer_reserve_i64(alloc, &temp_buf, count);
    if (rc != EXR_SUCCESS) goto done;
    rc = jph_buffer_reserve_i64(alloc, &low_buf, width / 2 + width % 2);
    if (rc != EXR_SUCCESS) goto done;
    rc = jph_buffer_reserve_i64(alloc, &high_buf, width > 1 ? width / 2 : 1);
    if (rc != EXR_SUCCESS) goto done;
    int64_t *temp = temp_buf.data, *low = low_buf.data, *high = high_buf.data;
    if (!temp || !low || !high) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
#if defined(EXR_X86) || defined(EXR_NEON)
    int use_simd = jph_wavelet_simd_available();
    if (use_simd) {
        rc = jph_buffer_reserve_i64(alloc, &even_buf, width);
        if (rc != EXR_SUCCESS) goto done;
        rc = jph_buffer_reserve_i64(alloc, &odd_buf, width);
        if (rc != EXR_SUCCESS) goto done;
    }
    int64_t *even = even_buf.data, *odd = odd_buf.data;
#endif
    size_t rw = width, rh = height;
    for (unsigned level = 0; level < levels; ++level) {
        size_t lw = rw / 2 + rw % 2, hw = rw / 2;
        size_t lh = rh / 2 + rh % 2, hh = rh / 2;
#if defined(EXR_X86) || defined(EXR_NEON)
        if (use_simd) rc = jph_forward_cols64(data, width, rw, rh, temp);
        else
#endif
        {
            rc = jph_forward_53_vert_i64(data, width, rw, lh, hh, temp);
        }
        if (rc != EXR_SUCCESS) goto done;
        for (size_t y = 0; y < rh; ++y) {
            const int64_t *row = temp + y * rw;
#if defined(EXR_X86) || defined(EXR_NEON)
            if (use_simd) {
                if (!even || !odd) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
                rc = jph_forward_row64(row, rw, low, lw, high, even, odd);
            } else
#endif
            {
                rc = jph_forward_53_i64(row, rw, low, lw, high, hw);
            }
            if (rc != EXR_SUCCESS) goto done;
            int64_t *output = data + y * width;
            for (size_t x = 0; x < lw; ++x) output[x] = low[x];
            for (size_t x = 0; x < hw; ++x) output[lw + x] = high[x];
        }
        rw = lw;
        rh = lh;
    }
done:
#if defined(EXR_X86) || defined(EXR_NEON)
    jph_buffer_free_i64(alloc, &odd_buf);
    jph_buffer_free_i64(alloc, &even_buf);
#endif
    jph_buffer_free_i64(alloc, &high_buf);
    jph_buffer_free_i64(alloc, &low_buf);
    jph_buffer_free_i64(alloc, &temp_buf);
    return rc;
}

/* Inverse 5/3 of one component plane. */
exr_result jph_inverse_plane(const exr_allocator *_Nullable a, JphPlane *plane,
    uint8_t ssiz, unsigned num_decomps, unsigned stop, JphDecodeWorkspace *ws) {
    if (plane->d32.data) {
        unsigned depth = (ssiz & 0x7fu) + 1u;
        return jph_inverse_53_2d_i32_stop(a, plane->d32.data, plane->w, plane->h,
                                          num_decomps, stop, ws, depth <= 16u);
    }
    if (stop) return EXR_ERROR_INVALID_ARGUMENT; /* the fused path is int32 only */
    if (plane->d64.data)
        return jph_inverse_53_2d_i64(a, plane->d64.data, plane->w, plane->h, num_decomps);
    return EXR_ERROR_CORRUPT;
}



static exr_result *_Owned _Nullable __counted_by(count)
jph_forward_alloc_results(const exr_allocator *a, size_t count);
static void jph_forward_free_results(const exr_allocator *a,
                                              exr_result *_Owned _Nullable p);


/* Every plane's inverse 5/3, one plane per worker. */
static exr_result jph_inverse_planes_parallel(const exr_allocator *_Nullable a,
    JphPlane *__counted_by(count) planes, const JphComponent *__counted_by(count) components,
    size_t count, unsigned num_decomps, unsigned stop, int threads) {
    if (count > (size_t)INT32_MAX) return EXR_ERROR_LIMIT_EXCEEDED;
    const exr_allocator *alloc = jph_wavelet_allocator(a);
    exr_result *_Owned _Nullable rcs = jph_forward_alloc_results(alloc, count);
    exr_result *_Nullable results = rcs;
    exr_result rc = EXR_SUCCESS;
    if (!results) {
        rc = EXR_ERROR_OUT_OF_MEMORY;
    } else {
        JphInverseCtx ctx = {a, planes, components, count, num_decomps, stop, results};
        jph_inverse_run(threads, &ctx);
        for (size_t i = 0; i < count && rc == EXR_SUCCESS; ++i) rc = results[i];
    }
    jph_forward_free_results(alloc, rcs);
    return rc;
}

exr_result jph_postprocess_component_planes(const exr_allocator *a, const JphProfile *jp,
    JphPlanes *planes, JphDecodeWorkspace *ws, int threads) {
    JphPlane *data = planes->data;
    const JphComponent *components = jp->components;
    if (!data || !components || jp->csiz != planes->count) return EXR_ERROR_CORRUPT;

    if (threads > 1 && planes->count > 1) {
        exr_result rc = jph_inverse_planes_parallel(a, data, components, planes->count,
                                                    jp->num_decomps, 0u, threads);
        if (rc != EXR_SUCCESS) return rc;
    } else {
        for (size_t c = 0; c < planes->count; ++c) {
            exr_result rc = jph_inverse_plane(a, &data[c], components[c].ssiz,
                                              jp->num_decomps, 0u, ws);
            if (rc != EXR_SUCCESS) return rc;
        }
    }

    if (jp->mc_trans) {
        size_t count;
        if (planes->count < 3 || data[0].w != data[1].w || data[0].w != data[2].w ||
            data[0].h != data[1].h || data[0].h != data[2].h ||
            jph_wavelet_bad_size(data[0].w, data[0].h, &count))
            return EXR_ERROR_CORRUPT;
        exr_result rc;
        if (!data[0].d32.data != !data[1].d32.data ||
            !data[0].d32.data != !data[2].d32.data)
            return EXR_ERROR_CORRUPT; /* one coefficient type for the RCT */
        if (data[0].d32.data) {
            rc = exr_jph_inverse_rct_i32(data[0].d32.data, data[1].d32.data,
                                         data[2].d32.data, count);
        } else {
            rc = jph_inverse_rct_i64(data[0].d64.data, data[1].d64.data,
                                     data[2].d64.data, count);
        }
        if (rc != EXR_SUCCESS) return rc;
    }

    for (size_t c = 0; c < planes->count; ++c) {
        if (components[c].nlt_type == 0) continue;
        JphPlane *plane = &data[c];
        size_t count;
        if (components[c].nlt_type != 3 || jph_wavelet_bad_size(plane->w, plane->h, &count))
            return EXR_ERROR_CORRUPT;
        uint32_t depth = (components[c].ssiz & 0x7fu) + 1u;
        exr_result rc;
        if (plane->d32.data)
            rc = exr_jph_apply_nlt_type3_i32(plane->d32.data, count, depth);
        else
            rc = jph_apply_nlt_type3_i64(plane->d64.data, count, depth);
        if (rc != EXR_SUCCESS) return rc;
    }
    return EXR_SUCCESS;
}

/* ------------------------------------------------------------------------
 * The finest wavelet level fused with the RCT, the NLT and the HALF pack.
 * The finest level is three quarters of the wavelet work, and as whole-plane
 * passes every step streams the planes through memory. Here each output row
 * pair is made from a few input rows (horizontal inverse into a row, then
 * the vertical even/odd step in place) and goes through the RCT, the NLT and
 * the pack while it is in cache. Every sample sees the same operations as in
 * jph_postprocess_component_planes + jph_planes_to_pixels, column by column,
 * so the bytes are the same. Output rows depend only on the input rows, so
 * bands of rows run on separate threads.
 * ---------------------------------------------------------------------- */
/* Output bytes below which a chunk's fused stage runs on one thread. */
#define JPH_FUSED_PARALLEL_BYTES ((size_t)1u << 20)

#if defined(EXR_X86)

/* Horizontal inverse of plane row r into out (w samples). */

/* RCT, NLT and pack of output row y, from slot s of every component. */

/* int32 entries a band's rows take: four rows per component, then the
 * horizontal step's even/odd scratch. */
static int jph_fused_band_size(size_t count, size_t w, size_t *rows,
                                        size_t *total) {
    return exr_mul_ovf(count * 4u, w, rows) || exr_add_ovf(*rows, w + 16u, total);
}

/* Output rows 2*i0 .. 2*i1 - 1 (clipped to h), with buf of `total` entries
 * from jph_fused_band_size. Slots per component: the even row E[i] and
 * E[i+1], the high rows H[i] and H[i+1]; the odd row is made in place over
 * H[i]. */

/* A band with its own rows, for the workers. */


/* One band runs here on the workspace's rows, which persist across chunks;
 * several go to the workers, each with its own. */
#endif

exr_result jph_inverse_fused_half(const exr_allocator *a, const JphProfile *jp,
    JphPlanes *planes, JphDecodeWorkspace *ws, int threads,
    const uint16_t *__counted_by(count) map, size_t count,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size) {
#if defined(EXR_X86)
    JphPlane *data = planes->data;
    const JphComponent *components = jp->components;
    if (!data || !components || jp->csiz != planes->count || count != planes->count ||
        count == 0u || jp->num_decomps == 0u || !jph_wavelet_simd_available())
        return EXR_ERROR_UNSUPPORTED;
    size_t w = data[0].w, h = data[0].h, line_bytes, total;
    if (w == 0u || h < 2u || count > 32u || jph_wavelet_bad_size(count * 2u, w, &line_bytes) ||
        jph_wavelet_bad_size(line_bytes, h, &total) || total != dst_size)
        return EXR_ERROR_UNSUPPORTED;
    if (jp->mc_trans && count < 3u) return EXR_ERROR_UNSUPPORTED;
    uint32_t seen = 0u;
    for (size_t k = 0; k < count; ++k) {
        if (!data[k].d32.data || data[k].w != w || data[k].h != h ||
            ((components[k].ssiz & 0x7fu) + 1u) > 16u ||
            (components[k].nlt_type != 0 && components[k].nlt_type != 3) ||
            count > 32u || map[k] >= count || (seen >> map[k]) & 1u)
            return EXR_ERROR_UNSUPPORTED;
        seen |= 1u << map[k];
    }
    /* Workers pay off only on large chunks: a parallel call inside a pool
     * worker starts threads of its own. */
    if (total < JPH_FUSED_PARALLEL_BYTES) threads = 1;
    /* Coarse levels per plane, as the whole-plane path does them. */
    exr_result rc;
    if (jp->num_decomps > 1u) {
        if (threads > 1) {
            rc = jph_inverse_planes_parallel(a, data, components, count, jp->num_decomps,
                                             1u, threads);
        } else {
            rc = EXR_SUCCESS;
            for (size_t k = 0; k < count && rc == EXR_SUCCESS; ++k)
                rc = jph_inverse_plane(a, &data[k], components[k].ssiz, jp->num_decomps,
                                       1u, ws);
        }
        if (rc != EXR_SUCCESS) return rc;
    }
    JphFusedCtx f;
    f.a = jph_wavelet_allocator(a);
    f.planes = data;
    f.comps = components;
    f.map = map;
    f.dst = dst;
    f.count = count;
    f.w = w;
    f.h = h;
    f.lw = (w + 1u) / 2u;
    f.hw = w / 2u;
    f.lh = (h + 1u) / 2u;
    f.hh = h / 2u;
    f.dst_size = dst_size;
    f.line_bytes = line_bytes;
    f.mc_trans = jp->mc_trans != 0;
    f.rcs = NULL;
    f.bands = 1u;
    if (threads > 1) {
        size_t want = (size_t)threads * 2u;
        f.bands = want < f.lh ? want : f.lh;
    }
    f.per_band = (f.lh + f.bands - 1u) / f.bands;
    f.bands = (f.lh + f.per_band - 1u) / f.per_band;
    return jph_fused_run(&f, threads, ws);
#else
    (void)a; (void)jp; (void)planes; (void)ws; (void)threads; (void)map; (void)count;
    (void)dst; (void)dst_size;
    return EXR_ERROR_UNSUPPORTED;
#endif
}


exr_result jph_forward_plane_i32(const exr_allocator *_Nullable a, JphPlane *plane,
                                        unsigned levels) {
    if (!plane->d32.data) return EXR_SUCCESS;
    return jph_forward_53_2d_i32_bounded(a, plane->d32.data, plane->w, plane->h, levels);
}


static exr_result *_Owned _Nullable __counted_by(count)
jph_forward_alloc_results(const exr_allocator *a, size_t count) {
    size_t bytes;
    if (exr_mul_ovf(count, sizeof(exr_result), &bytes)) return NULL;
    __unsafe { return __unsafe_forge_bidi_indexable(exr_result *, exr_calloc(a, count ? count : 1, sizeof(exr_result)), bytes); }
}

static void jph_forward_free_results(const exr_allocator *a,
                                              exr_result *_Owned _Nullable p) {
    exr_safec_free(a, p);
}


exr_result jph_forward_planes_i32_parallel(const exr_allocator *_Nullable a,
    JphPlane *__counted_by(count) planes, size_t count, unsigned levels, int threads) {
    if (count == 0) return EXR_SUCCESS;
    if (count > (size_t)INT32_MAX) return EXR_ERROR_LIMIT_EXCEEDED;
    const exr_allocator *alloc = jph_wavelet_allocator(a);
    exr_result *_Owned _Nullable rcs = jph_forward_alloc_results(alloc, count);
    exr_result *_Nullable results = rcs;
    if (!results) {
        jph_forward_free_results(alloc, rcs);
        return EXR_ERROR_OUT_OF_MEMORY;
    }
    JphForwardCtx ctx = {a, planes, count, levels, results};
    jph_forward_run(threads, &ctx);
    exr_result rc = EXR_SUCCESS;
    for (size_t i = 0; i < count && rc == EXR_SUCCESS; ++i) rc = results[i];
    jph_forward_free_results(alloc, rcs);
    return rc;
}
