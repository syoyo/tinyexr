/*
 * TinyEXR - RLE codec (OpenEXR run-length encoding) + predictor + interleave.
 *
 * Wire format (signed byte count):
 *   count < 0 : -count literal bytes follow.
 *   count >= 0: the next byte is repeated count + 1 times.
 * After RLE decode, EXR applies the same predictor + interleave as ZIP.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_out_buf.h" /* before exr_internal.h (legacy): keep _Owned visible */
#include "exr_internal.h"
#include "exr_safec_helpers.h"

/* Small __unsafe wrappers: exr_internal.h is `safe_c legacy`, so these
 * library functions have no ownership contract; audited call sites here. */
__unsafe static void rle_predictor_decode(uint8_t *p, size_t n) { exr_predictor_decode(p, n); }
__unsafe static void rle_interleave_decode(uint8_t *a, uint8_t *b, size_t n) { exr_interleave_decode(a, b, n); }
__unsafe static void rle_interleave_encode(const uint8_t *a, uint8_t *b, size_t n) { exr_interleave_encode(a, b, n); }
__unsafe static void rle_predictor_encode(uint8_t *p, size_t n) { exr_predictor_encode(p, n); }

/* RLE-expand into dst (the pre-reconstruction buffer); no predictor/interleave. */
__unsafe _No_bounds_checks exr_result exr_rle_expand_only(const uint8_t *__unsafe_indexable src, size_t src_size,
                               uint8_t *__unsafe_indexable dst, size_t dst_size) {
    size_t in_pos = 0, out_pos = 0;

    while (in_pos < src_size && out_pos < dst_size) {
        int count = (int)(signed char)src[in_pos++];
        if (count < 0) {
            size_t len = (size_t)(-count);
            size_t k;
            if (src_size - in_pos < len || dst_size - out_pos < len)
                return EXR_ERROR_CORRUPT;
            for (k = 0; k < len; ++k) dst[out_pos + k] = src[in_pos + k]; /* memcpy */
            out_pos += len;
            in_pos += len;
        } else {
            size_t len = (size_t)count + 1;
            size_t k;
            uint8_t val;
            if (in_pos >= src_size || dst_size - out_pos < len)
                return EXR_ERROR_CORRUPT;
            val = src[in_pos++];
            for (k = 0; k < len; ++k) dst[out_pos + k] = val; /* memset */
            out_pos += len;
        }
    }
    if (out_pos != dst_size) return EXR_ERROR_CORRUPT;
    return EXR_SUCCESS;
}

__unsafe _No_bounds_checks exr_result exr_rle_decompress(const exr_allocator *a,
                              const uint8_t *__counted_by(src_size) src, size_t src_size,
                              uint8_t *__counted_by(dst_size) dst, size_t dst_size) {
    uint8_t *_Owned _Nullable tmp;
    exr_result rc;

    if (dst_size == 0) return EXR_SUCCESS; /* nothing to expand */
    tmp = exr_safec_malloc_u8(a, dst_size);
    if (!tmp) return EXR_ERROR_OUT_OF_MEMORY;

    rc = exr_rle_expand_only(src, src_size, tmp, dst_size);
    if (EXR_OK(rc)) {
        rle_predictor_decode(tmp, dst_size);
        rle_interleave_decode(tmp, dst, dst_size);
    }
    exr_safec_free(a, tmp);
    return rc;
}

/* OpenEXR RLE encode of an already split+predicted buffer. */
#define RLE_MIN_RUN 3
#define RLE_MAX_RUN 127
static int rle_first_byte(uint64_t x) { /* index of the lowest set byte */
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_ctzll(x) >> 3;
#else
    int i = 0;
    while (!(x & 0xffu)) { x >>= 8; i++; }
    return i;
#endif
}

/* A little-endian word; compilers turn this into one load. */
__unsafe _No_bounds_checks static uint64_t rle_load(
    const uint8_t *__unsafe_indexable p) {
    return (uint64_t)p[0] | ((uint64_t)p[1] << 8) | ((uint64_t)p[2] << 16) |
           ((uint64_t)p[3] << 24) | ((uint64_t)p[4] << 32) |
           ((uint64_t)p[5] << 40) | ((uint64_t)p[6] << 48) |
           ((uint64_t)p[7] << 56);
}

/* How many of the first `limit` bytes of p come before three equal bytes (all
 * of them when there are none). p has `avail` >= limit bytes. */
__unsafe _No_bounds_checks static size_t rle_find_run(
    const uint8_t *__unsafe_indexable p, size_t limit, size_t avail) {
    size_t i = 0;
    while (i < limit && avail - i >= 10) {
        const uint64_t a = rle_load(p + i), b = rle_load(p + i + 1);
        const uint64_t c = rle_load(p + i + 2);
        /* a byte of d is zero exactly where p[i], p[i+1], p[i+2] agree */
        const uint64_t d = (a ^ b) | (b ^ c);
        const uint64_t z = (d - 0x0101010101010101u) & ~d & 0x8080808080808080u;
        if (z) {
            i += (size_t)rle_first_byte(z);
            return i < limit ? i : limit;
        }
        i += 8;
    }
    if (i > limit) return limit;
    while (i < limit &&
           !(avail - i > 2 && p[i] == p[i + 1] && p[i + 1] == p[i + 2]))
        ++i;
    return i;
}

__unsafe _No_bounds_checks static size_t rle_encode(const uint8_t *__unsafe_indexable in, size_t n, uint8_t *__unsafe_indexable out) {
    const uint8_t *__unsafe_indexable in_end = in + n;
    const uint8_t *__unsafe_indexable run_start = in;
    uint8_t *__unsafe_indexable w = out;
    while (run_start < in_end) {
        const uint8_t *__unsafe_indexable run_end = run_start + 1;
        while (run_end < in_end && *run_start == *run_end &&
               (size_t)(run_end - run_start) - 1 < RLE_MAX_RUN)
            ++run_end;
        if (run_end - run_start >= RLE_MIN_RUN) {
            *w++ = (uint8_t)(signed char)((run_end - run_start) - 1);
            *w++ = *run_start;
            run_start = run_end;
        } else {
            const uint8_t *__unsafe_indexable literal_start = run_start;
            /* Stop before a compressible run; leave it for the next loop. */
            {
                const size_t avail = (size_t)(in_end - run_start);
                run_end = run_start +
                          rle_find_run(run_start, avail < RLE_MAX_RUN
                                                      ? avail : RLE_MAX_RUN,
                                       avail);
            }
            *w++ = (uint8_t)(signed char)(literal_start - run_end);
            while (literal_start < run_end) *w++ = *literal_start++;
            run_start = run_end;
        }
    }
    return (size_t)(w - out);
}

/* Restructured (Safe C): no `uint8_t **`; caller passes `exr_out_buf *out`
 * (init `{0}`); output `_Owned`, caller frees `out->data` with exr_free.
 * `__unsafe { }` around the owned `out->data` stores + `rle_encode`;
 * memcpy replaced with a loop. */
__unsafe _No_bounds_checks exr_result exr_rle_compress(const exr_allocator *a, const uint8_t *__counted_by(n) src, size_t n,
                            exr_out_buf *out) {
    uint8_t *_Owned _Nullable tmp;
    uint8_t *_Owned _Nullable rle;
    size_t rlen, cap;
    out->size = 0;
    out->status = EXR_SUCCESS;
    if (n == 0) {
        uint8_t *_Owned _Nullable z = exr_safec_malloc_u8(a, 1);
        if (!z) { out->status = EXR_ERROR_OUT_OF_MEMORY; return out->status; }
        (void)_Take(out->data); out->data = z;
        return EXR_SUCCESS;
    }
    tmp = exr_safec_malloc_u8(a, n);
    cap = n + n / RLE_MAX_RUN + 16;
    rle = exr_safec_malloc_u8(a, cap);
    if (!tmp || !rle) {
        exr_safec_free(a, tmp);
        exr_safec_free(a, rle);
        out->status = EXR_ERROR_OUT_OF_MEMORY; return out->status;
    }
    rle_interleave_encode(src, tmp, n);
    rle_predictor_encode(tmp, n);
    __unsafe { rlen = rle_encode(tmp, n, rle); }
    exr_safec_free(a, tmp);

    if (rlen >= n) { /* did not help: store the original canonical block raw */
        size_t k;
        uint8_t *_Owned _Nullable raw;
        exr_safec_free(a, rle);
        raw = exr_safec_malloc_u8(a, n);
        if (!raw) { out->status = EXR_ERROR_OUT_OF_MEMORY; return out->status; }
        for (k = 0; k < n; ++k) raw[k] = src[k]; /* memcpy */
        (void)_Take(out->data); out->data = raw; out->size = n;
        return EXR_SUCCESS;
    }
    (void)_Take(out->data); out->data = rle; out->size = rlen;
    return EXR_SUCCESS;
}
