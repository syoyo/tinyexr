/*
 * TinyEXR - ZIP/ZIPS codec glue (inflate + predictor + interleave).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_out_buf.h"
#include "exr_contracts.h"
#include "exr_safec_helpers.h"

/* Inflate into dst (the pre-reconstruction buffer); no predictor/interleave. */
exr_result exr_zip_inflate_only(const uint8_t *__counted_by(src_size) src,
                                size_t src_size,
                                uint8_t *__counted_by(dst_size) dst,
                                size_t dst_size) {
    size_t out_size = 0;
    exr_result rc = exr_zlib_inflate(src, src_size, dst, dst_size, &out_size);
    if (EXR_OK(rc) && out_size != dst_size) rc = EXR_ERROR_CORRUPT;
    return rc;
}

exr_result exr_zip_decompress(const exr_allocator *a,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size) {
    uint8_t *_Owned _Nullable tmp;
    size_t tmp_size;
    exr_result rc;
    if (!a || !src || !dst) return EXR_ERROR_INVALID_ARGUMENT;
    if (!exr_allocator_valid(a)) return EXR_ERROR_INVALID_ARGUMENT;
    if (dst_size == 0) return EXR_ERROR_INVALID_ARGUMENT;
    if (exr_add_ovf(dst_size, 8, &tmp_size)) return EXR_ERROR_OUT_OF_MEMORY;
    tmp = exr_safec_malloc_u8(a, tmp_size);
    if (!tmp) return EXR_ERROR_OUT_OF_MEMORY;

    {
        size_t out_size = 0;
        rc = exr_zlib_inflate(src, src_size, tmp, tmp_size, &out_size);
        if (EXR_OK(rc) && out_size != dst_size) rc = EXR_ERROR_CORRUPT;
    }
    if (EXR_OK(rc)) {
        exr_predictor_decode(tmp, dst_size);
        exr_interleave_decode(tmp, dst, dst_size);
    }
    exr_safec_free(a, tmp);
    return rc;
}

exr_result exr_zip_compress(const exr_allocator *a,
                                     const uint8_t *__counted_by(n) src, size_t n,
                                     exr_out_buf *out) {
    uint8_t *_Owned _Nullable tmp;
    exr_out_buf compressed = {0};
    out->size = 0;
    out->status = EXR_SUCCESS;

    if (n != 0) {
        tmp = exr_safec_malloc_u8(a, n);
        if (!tmp) return out->status = EXR_ERROR_OUT_OF_MEMORY;
        exr_interleave_encode(src, tmp, n);
        exr_predictor_encode(tmp, n);
        exr_result rc = exr_zlib_deflate(a, tmp, n, &compressed);
        exr_safec_free(a, tmp);
        if (EXR_OK(rc) && compressed.size < n) {
            (void)_Take(out->data);
            out->data = _Take(compressed.data);
            out->size = compressed.size;
            return EXR_SUCCESS;
        }
        exr_safec_free(a, _Take(compressed.data));
    }

    tmp = exr_safec_malloc_u8(a, n ? n : 1);
    if (!tmp) return out->status = EXR_ERROR_OUT_OF_MEMORY;
    for (size_t i = 0; i < n; ++i) tmp[i] = src[i];
    (void)_Take(out->data);
    out->data = tmp;
    out->size = n;
    return EXR_SUCCESS;
}
