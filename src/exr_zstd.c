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

__unsafe exr_result exr_zstd_decompress(const exr_allocator *a,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size) {
    size_t n;

#ifdef EXR_FREESTANDING
    /* Freestanding: zstd's internal malloc is stubbed out (see the Makefile's
     * EXR_FREESTANDING_ZSTD object), so drive the no-malloc static-DCtx path
     * over a workspace from the caller's allocator. The DCtx state is small and
     * constant (one-shot decode reads back-references straight from dst).
     * ZSTD_initStaticDCtx requires an 8-byte-aligned workspace, which a custom
     * allocator is not obliged to provide, so over-allocate and align it. */
    uint8_t *_Owned _Nullable base;
    uint8_t *ws;
    size_t wsize, capacity;
    ZSTD_DCtx *dctx;

    wsize = tinyexr_zstd_ZSTD_estimateDCtxSize();
    if (wsize == 0) return EXR_ERROR_CORRUPT; /* defensive: never happens */
    if (exr_add_ovf(wsize, 7u, &capacity)) return EXR_ERROR_OUT_OF_MEMORY;
    base = exr_safec_malloc_u8(a, capacity);
    if (!base) return EXR_ERROR_OUT_OF_MEMORY;
    ws = base + ((-(uintptr_t)base) & 7u);
    dctx = tinyexr_zstd_ZSTD_initStaticDCtx(ws, wsize);
    if (!dctx) { exr_safec_free(a, base); return EXR_ERROR_CORRUPT; }
    n = tinyexr_zstd_ZSTD_decompressDCtx(dctx, dst, dst_size, src, src_size);
    exr_safec_free(a, base);
#else
    (void)a;
    n = tinyexr_zstd_decompress(dst, dst_size, src, src_size);
#endif
    if (tinyexr_zstd_is_error(n) || n != dst_size) return EXR_ERROR_CORRUPT;
    return EXR_SUCCESS;
}

#ifndef EXR_ZSTD_DECODE_ONLY
__unsafe
#endif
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
        size_t work = tinyexr_zstd_ZSTD_estimateCCtxSize(EXR_ZSTD_LEVEL);
        size_t capacity;
        if (work == 0 || tinyexr_zstd_is_error(work) || exr_add_ovf(work, 7u, &capacity)) {
            exr_safec_free(a, comp);
            return out->status = EXR_ERROR_CORRUPT;
        }
        uint8_t *_Owned _Nullable base = exr_safec_malloc_u8(a, capacity);
        if (!base) {
            exr_safec_free(a, comp);
            return out->status = EXR_ERROR_OUT_OF_MEMORY;
        }
        uint8_t *workspace = base + ((-(uintptr_t)base) & 7u);
        ZSTD_CCtx *cctx = tinyexr_zstd_ZSTD_initStaticCCtx(workspace, work);
        if (!cctx) {
            exr_safec_free(a, base);
            exr_safec_free(a, comp);
            return out->status = EXR_ERROR_CORRUPT;
        }
        clen = tinyexr_zstd_ZSTD_compressCCtx(cctx, comp, bound, src, n, EXR_ZSTD_LEVEL);
        exr_safec_free(a, base);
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
