/*
 * TinyEXR HTJ2K conversion between component planes and EXR chunk rows.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_scalar.h"
#include "exr_jph_workspace.h"
#include "exr_safec_helpers.h"

static size_t jph_pixel_bytes(exr_pixel_type type) {
    switch (type) {
    case EXR_PIXEL_HALF: return 2;
    case EXR_PIXEL_UINT:
    case EXR_PIXEL_FLOAT: return 4;
    }
    return 0;
}

void jph_pack_i32_to_half_scalar(uint8_t *__counted_by(n * 2) dst,
    const int32_t *__counted_by(n) src, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        uint16_t bits = (uint16_t)src[i];
        dst[2 * i] = (uint8_t)bits;
        dst[2 * i + 1] = (uint8_t)(bits >> 8);
    }
}

#if defined(EXR_X86) || defined(EXR_NEON)
__unsafe static void jph_pack_half_simd(uint8_t *__counted_by(n * 2) dst,
    const int32_t *__counted_by(n) src, size_t n, uint32_t caps) {
#if defined(EXR_X86)
    if (caps & EXR_SIMD_AVX2) jph_pack_i32_to_half_avx2(dst, src, n);
    else jph_pack_i32_to_half_sse41(dst, src, n);
#else
    (void)caps;
    jph_pack_i32_to_half_neon(dst, src, n);
#endif
}
#endif

#if defined(EXR_X86)
__unsafe static void jph_unpack_half_simd(const uint8_t *__counted_by(n * 2) src,
    int32_t *__counted_by(n) dst, size_t n, uint32_t caps) {
    if (caps & EXR_SIMD_AVX2) (void)jph_deinterleave_half_avx2(src, dst, n);
    else (void)jph_deinterleave_half_sse2(src, dst, n);
}
#endif

static exr_result jph_unpack_row(const uint8_t *__counted_by(bytes) block, size_t bytes,
    size_t n, exr_pixel_type type, JphPlane *plane, size_t row, uint32_t caps) {
    (void)bytes;
    size_t base = row * plane->w;
    int32_t *d32 = plane->d32.data;
    if (d32) {
        if (type != EXR_PIXEL_HALF) return EXR_ERROR_CORRUPT;
        int32_t *dst = d32 + base;
#if defined(EXR_X86)
        if (caps & (EXR_SIMD_AVX2 | EXR_SIMD_SSE2))
            jph_unpack_half_simd(block, dst, n, caps);
        else
#else
        (void)caps;
#endif
        {
            for (size_t x = 0; x < n; ++x)
                dst[x] = (int16_t)exr_safec_rd_u16(block + 2 * x);
        }
        /* Apply the involution while this row is still in cache. */
        return exr_jph_apply_nlt_type3_i32(dst, n, 16);
    }
    int64_t *d64 = plane->d64.data;
    if (!d64) return EXR_ERROR_CORRUPT;
    int64_t *dst = d64 + base;
    if (type == EXR_PIXEL_HALF) {
        for (size_t x = 0; x < n; ++x)
            dst[x] = (int16_t)exr_safec_rd_u16(block + 2 * x);
    } else if (type == EXR_PIXEL_UINT) {
        for (size_t x = 0; x < n; ++x)
            dst[x] = exr_safec_rd_u32(block + 4 * x);
    } else {
        for (size_t x = 0; x < n; ++x)
            dst[x] = (int32_t)exr_safec_rd_u32(block + 4 * x);
    }
    return EXR_SUCCESS;
}

static exr_result jph_pack_row(uint8_t *__counted_by(bytes) dst, size_t bytes,
    size_t n, exr_pixel_type type, const JphPlane *plane, size_t row, uint32_t caps) {
    (void)bytes;
    size_t base = row * plane->w;
    const int32_t *d32 = plane->d32.data;
    if (d32) {
        if (type != EXR_PIXEL_HALF) return EXR_ERROR_CORRUPT;
#if defined(EXR_NEON)
        jph_pack_half_simd(dst, d32 + base, n, caps);
#else
#if defined(EXR_X86)
        if (caps & (EXR_SIMD_AVX2 | EXR_SIMD_SSE41))
            jph_pack_half_simd(dst, d32 + base, n, caps);
        else
#endif
            jph_pack_i32_to_half_scalar(dst, d32 + base, n);
#endif
#if !defined(EXR_X86) && !defined(EXR_NEON)
        (void)caps;
#endif
        return EXR_SUCCESS;
    }
    const int64_t *d64 = plane->d64.data;
    if (!d64) return EXR_ERROR_CORRUPT;
    const int64_t *src = d64 + base;
    if (type == EXR_PIXEL_HALF) {
        for (size_t x = 0; x < n; ++x) {
            int64_t v = src[x];
            if (v < INT16_MIN || v > INT16_MAX) return EXR_ERROR_CORRUPT;
            exr_safec_wr_u16(dst + 2 * x, (uint16_t)v);
        }
    } else {
        int64_t min = type == EXR_PIXEL_UINT ? 0 : INT32_MIN;
        int64_t max = type == EXR_PIXEL_UINT ? (int64_t)UINT32_MAX : INT32_MAX;
        for (size_t x = 0; x < n; ++x) {
            int64_t v = src[x];
            if (v < min || v > max) return EXR_ERROR_CORRUPT;
            exr_safec_wr_u32(dst + 4 * x, (uint32_t)v);
        }
    }
    return EXR_SUCCESS;
}

exr_result jph_pixels_to_planes(JphPixelWindow window,
    const exr_channel *__counted_by(count) channels, size_t count,
    JphPlane *__counted_by(count) planes, const uint8_t *__counted_by(n) block, size_t n) {
    size_t pos = 0;
    uint32_t caps = exr_cpu_caps();
    int64_t x_end = (int64_t)window.x + window.width - 1;
    for (int32_t line = 0; line < window.lines; ++line) {
        int64_t y = (int64_t)window.y + line;
        for (size_t c = 0; c < count; ++c) {
            const exr_channel *ch = channels + c;
            int xs = ch->x_sampling > 0 ? ch->x_sampling : 1;
            int ys = ch->y_sampling > 0 ? ch->y_sampling : 1;
            if (y % ys != 0) continue;
            JphPlane *plane = planes + c;
            size_t nx = (size_t)exr_num_samples(window.x, x_end, xs);
            int row = exr_num_samples(window.y, y, ys) - 1;
            size_t bpp = jph_pixel_bytes(ch->pixel_type);
            /* Whole rows only (an empty row is a clamped, zeroed plane):
             * the encoder leaves planes uninitialized. */
            if (!bpp || row < 0 || (uint32_t)row >= plane->h ||
                (nx && nx != plane->w) || nx > plane->w || nx > (n - pos) / bpp)
                return EXR_ERROR_CORRUPT;
            size_t bytes = nx * bpp;
            if (bytes) {
                exr_result rc = jph_unpack_row(block + pos, bytes, nx,
                                                ch->pixel_type, plane, (size_t)row, caps);
                if (rc != EXR_SUCCESS) return rc;
            }
            pos += bytes;
        }
    }
    return pos == n ? EXR_SUCCESS : EXR_ERROR_CORRUPT;
}

exr_result jph_planes_to_pixels(JphPixelWindow window,
    const exr_channel *__counted_by(count) channels, size_t count,
    const uint16_t *__counted_by(count) map, const JphPlane *__counted_by(count) planes,
    uint8_t *__counted_by(n) dst, size_t n) {
    size_t pos = 0;
    uint32_t caps = exr_cpu_caps();
    int64_t x_end = (int64_t)window.x + window.width - 1;
    for (int32_t line = 0; line < window.lines; ++line) {
        int64_t y = (int64_t)window.y + line;
        for (size_t c = 0; c < count; ++c) {
            const exr_channel *ch = channels + c;
            int xs = ch->x_sampling > 0 ? ch->x_sampling : 1;
            int ys = ch->y_sampling > 0 ? ch->y_sampling : 1;
            if (y % ys != 0) continue;
            size_t comp = 0;
            while (comp < count && map[comp] != c) ++comp;
            if (comp == count) return EXR_ERROR_CORRUPT;
            const JphPlane *plane = planes + comp;
            size_t nx = (size_t)exr_num_samples(window.x, x_end, xs);
            int row = exr_num_samples(window.y, y, ys) - 1;
            size_t bpp = jph_pixel_bytes(ch->pixel_type);
            if (!bpp || row < 0 || (uint32_t)row >= plane->h ||
                nx > plane->w || nx > (n - pos) / bpp)
                return EXR_ERROR_CORRUPT;
            size_t bytes = nx * bpp;
            if (bytes) {
                exr_result rc = jph_pack_row(dst + pos, bytes, nx,
                                              ch->pixel_type, plane, (size_t)row, caps);
                if (rc != EXR_SUCCESS) return rc;
            }
            pos += bytes;
        }
    }
    return pos == n ? EXR_SUCCESS : EXR_ERROR_CORRUPT;
}
