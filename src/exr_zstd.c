/*
 * TinyEXR - Zstandard codec glue.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_out_buf.h"
#include "exr_contracts.h"
#include "exr_safec_helpers.h"
#include "tinyexr_zstd.h"

/* OpenEXR's default level (OpenEXRCore base.c), so files come out the same
 * size as OpenEXR's. */
#define EXR_ZSTD_LEVEL 5

exr_result exr_zstd_decompress(const exr_allocator *a,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size) {
#ifdef EXR_FREESTANDING
    return exr_zstd_fs_decompress(a, src, src_size, dst, dst_size);
#else
    size_t n;
    (void)a;
    n = tinyexr_zstd_decompress(dst, dst_size, src, src_size);
    if (tinyexr_zstd_is_error(n) || n != dst_size) return EXR_ERROR_CORRUPT;
    return EXR_SUCCESS;
#endif
}

exr_result exr_zstd_compress(const exr_allocator *a,
                                      const uint8_t *__counted_by(n) src,
                                      size_t n, exr_out_buf *out) {
    out->size = 0;
#ifdef EXR_ZSTD_DECODE_ONLY
    (void)a; (void)src; (void)n;
    return out->status = EXR_ERROR_UNSUPPORTED;
#else
    uint8_t *_Owned _Nullable comp;
    out->status = EXR_SUCCESS;
    if (n != 0) {
        size_t bound = tinyexr_zstd_compress_bound(n);
        if (tinyexr_zstd_is_error(bound) || bound == 0)
            return out->status = EXR_ERROR_CORRUPT;
        comp = exr_safec_malloc_u8(a, bound);
        if (!comp) return out->status = EXR_ERROR_OUT_OF_MEMORY;
        size_t clen;
#ifdef EXR_FREESTANDING
        out->status = exr_zstd_fs_compress(a, src, n, comp, bound,
                                           EXR_ZSTD_LEVEL, &clen);
        if (out->status != EXR_SUCCESS) {
            exr_safec_free(a, comp);
            return out->status;
        }
#else
        clen = tinyexr_zstd_compress(comp, bound, src, n, EXR_ZSTD_LEVEL);
#endif
        if (!tinyexr_zstd_is_error(clen) && clen < n) {
            (void)_Take(out->data);
            out->data = comp;
            out->size = clen;
            return EXR_SUCCESS;
        }
        exr_safec_free(a, comp);
    }

    comp = exr_safec_malloc_u8(a, n ? n : 1);
    if (!comp) return out->status = EXR_ERROR_OUT_OF_MEMORY;
    for (size_t i = 0; i < n; ++i) comp[i] = src[i];
    (void)_Take(out->data);
    out->data = comp;
    out->size = n;
    return EXR_SUCCESS;
#endif
}
