/*
 * TinyEXR - codec dispatch + shared post-processing (predictor / interleave).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_out_buf.h"
#include "exr_contracts.h"
#include "exr_safec_part.h"
#include "exr_safec_helpers.h"

/* One atomic selector keeps encode, decode, and reporting on the same backend. */
#ifdef EXR_USE_LIBDEFLATE
#if EXR_ZLIB_DEFAULT_LIBDEFLATE
#define EXR_ZLIB_DEFAULT EXR_ZLIB_LIBDEFLATE
#else
#define EXR_ZLIB_DEFAULT EXR_ZLIB_INTREE
#endif
static exr_atomic_long g_zlib_backend = EXR_ZLIB_DEFAULT;
#endif

exr_result exr_zlib_set_backend(exr_zlib_backend backend) {
#ifdef EXR_USE_LIBDEFLATE
    if (backend != EXR_ZLIB_INTREE && backend != EXR_ZLIB_LIBDEFLATE)
        backend = EXR_ZLIB_DEFAULT;
#if defined(_MSC_VER) && !defined(__clang__)
    (void)_InterlockedExchange(&g_zlib_backend, backend);
#else
    g_zlib_backend = backend;
#endif
#else
    if (backend == EXR_ZLIB_LIBDEFLATE) return EXR_ERROR_UNSUPPORTED;
#endif
    return EXR_SUCCESS;
}

#ifdef EXR_USE_LIBDEFLATE
static int zlib_uses_libdeflate(void) {
#if defined(_MSC_VER) && !defined(__clang__)
    return _InterlockedCompareExchange(&g_zlib_backend, 0, 0) == EXR_ZLIB_LIBDEFLATE;
#else
    return g_zlib_backend == EXR_ZLIB_LIBDEFLATE;
#endif
}
#endif

const char *__null_terminated exr_zlib_backend_name(void) {
#ifdef EXR_USE_LIBDEFLATE
    if (zlib_uses_libdeflate()) return "libdeflate";
#endif
    return "in-tree";
}

exr_result exr_zlib_inflate(const uint8_t *__counted_by(src_size) src,
                            size_t src_size, uint8_t *__counted_by(dst_cap) dst,
                            size_t dst_cap, size_t *out_size) {
#ifdef EXR_USE_LIBDEFLATE
    if (zlib_uses_libdeflate())
        return exr_ld_inflate_zlib(src, src_size, dst, dst_cap, out_size);
#endif
    return exr_inflate_zlib(src, src_size, dst, dst_cap, out_size);
}

exr_result exr_zlib_deflate(const exr_allocator *a,
                            const uint8_t *__counted_by(n) src, size_t n,
                            exr_out_buf *out) {
#ifdef EXR_USE_LIBDEFLATE
    if (zlib_uses_libdeflate()) return exr_ld_deflate_zlib(a, src, n, out);
#endif
    return exr_deflate_zlib(a, src, n, out);
}

#ifndef EXR_NO_ZSTD
static exr_zstd_layout codec_zstd_layout(const exr_codec_ctx *ctx) {
    return exr_sc_zstd_layout_from_ctx(ctx);
}
#endif

/*
 * Decompress one chunk's compressed payload into the canonical uncompressed
 * block layout (per scanline, then per channel: sample data).
 *
 * Per OpenEXR convention, when the compressed payload is the same size as the
 * uncompressed block, the data was stored verbatim (compression did not help),
 * so all codecs fall through to a plain copy in that case.
 */
exr_result exr_decompress_block(const exr_codec_ctx *ctx,
    const uint8_t *_Nullable __counted_by_or_null(src_size) src, size_t src_size,
    uint8_t *_Nullable __counted_by_or_null(dst_size) dst, size_t dst_size) {
    if (!ctx || !src || !dst) return EXR_ERROR_INVALID_ARGUMENT;
    if (src_size == 0 || dst_size == 0) {
        if (src_size != dst_size) return EXR_ERROR_CORRUPT;
        return EXR_SUCCESS;
    }
    if (src_size == dst_size) {
        memcpy(dst, src, dst_size);
        return EXR_SUCCESS;
    }
    if (src_size > dst_size &&
        ctx->compression != EXR_COMPRESSION_HTJ2K256 &&
        ctx->compression != EXR_COMPRESSION_HTJ2K32)
        return EXR_ERROR_CORRUPT;

    switch (ctx->compression) {
    case EXR_COMPRESSION_NONE:
        /* NONE never compresses; size mismatch means corruption. */
        return EXR_ERROR_CORRUPT;
    case EXR_COMPRESSION_RLE:
        return exr_rle_decompress(exr_codec_alloc(ctx->alloc), src, src_size, dst, dst_size);
    case EXR_COMPRESSION_ZIP:
    case EXR_COMPRESSION_ZIPS:
        return exr_zip_decompress(exr_codec_alloc(ctx->alloc), src, src_size, dst, dst_size);
    case EXR_COMPRESSION_PXR24:
        return exr_pxr24_decompress(ctx, src, src_size, dst, dst_size);
    case EXR_COMPRESSION_PIZ:
        return exr_piz_decompress(ctx, src, src_size, dst, dst_size);
    case EXR_COMPRESSION_B44:
        return exr_b44_decompress(ctx, src, src_size, dst, dst_size, 0);
    case EXR_COMPRESSION_B44A:
        return exr_b44_decompress(ctx, src, src_size, dst, dst_size, 1);
    case EXR_COMPRESSION_ZSTD:
#ifdef EXR_NO_ZSTD
        return EXR_ERROR_UNSUPPORTED;
#else
    {
        exr_zstd_layout l = codec_zstd_layout(ctx);
        return exr_zstd_exr_decompress(exr_codec_alloc(ctx->alloc), &l, src, src_size, dst,
                                       dst_size);
    }
#endif
    case EXR_COMPRESSION_ZSTD_LEGACY:
#ifdef EXR_NO_ZSTD
        return EXR_ERROR_UNSUPPORTED;
#else
        return exr_zstd_decompress(exr_codec_alloc(ctx->alloc), src, src_size, dst, dst_size);
#endif
    case EXR_COMPRESSION_EB1:
        return exr_eb1_decompress(ctx, src, src_size, dst, dst_size);
    case EXR_COMPRESSION_HTJ2K256:
    case EXR_COMPRESSION_HTJ2K32:
#ifdef EXR_NO_JPH
        return EXR_ERROR_UNSUPPORTED;
#else
        return exr_jph_decompress(ctx, src, src_size, dst, dst_size);
#endif
    case EXR_COMPRESSION_JXL:
        return exr_jxl_decompress(ctx, src, src_size, dst, dst_size);
    case EXR_COMPRESSION_DWAA:
    case EXR_COMPRESSION_DWAB:
        return EXR_ERROR_UNSUPPORTED;
    }
    return EXR_ERROR_UNSUPPORTED;
}

exr_result exr_compress_block_owned(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(n) block, size_t n, exr_out_buf *out) {
    out->size = 0;
    out->status = EXR_SUCCESS;
    switch (ctx->compression) {
    case EXR_COMPRESSION_NONE: {
        uint8_t *_Owned _Nullable data = exr_safec_malloc_u8(exr_codec_alloc(ctx->alloc), n ? n : 1);
        if (!data) return out->status = EXR_ERROR_OUT_OF_MEMORY;
        if (n != 0) memcpy(data, block, n);
        (void)_Take(out->data);
        out->data = data;
        out->size = n;
        return EXR_SUCCESS;
    }
    case EXR_COMPRESSION_RLE:
        return exr_rle_compress(exr_codec_alloc(ctx->alloc), block, n, out);
    case EXR_COMPRESSION_ZIP:
    case EXR_COMPRESSION_ZIPS:
        return exr_zip_compress(exr_codec_alloc(ctx->alloc), block, n, out);
    case EXR_COMPRESSION_PXR24:
        return exr_pxr24_compress(ctx, block, n, out);
#ifndef EXR_NO_ZSTD
    case EXR_COMPRESSION_ZSTD: {
        exr_zstd_layout l = codec_zstd_layout(ctx);
        return exr_zstd_exr_compress(exr_codec_alloc(ctx->alloc), &l, block, n, out);
    }
#endif
    case EXR_COMPRESSION_JXL:
        return exr_jxl_compress(ctx, block, n, out);
    case EXR_COMPRESSION_EB1:
        return exr_eb1_compress(ctx, block, n, out);
    case EXR_COMPRESSION_B44:
    case EXR_COMPRESSION_B44A:
        return exr_b44_compress(ctx, block, n, out, ctx->compression == EXR_COMPRESSION_B44A);
    case EXR_COMPRESSION_PIZ:
        return exr_piz_compress(ctx, block, n, out);
#ifndef EXR_NO_JPH
    case EXR_COMPRESSION_HTJ2K256:
    case EXR_COMPRESSION_HTJ2K32:
        return exr_jph_compress(ctx, block, n, out);
#endif
    /* Legacy ZSTD (id 12) is read-only: new output uses the current layout. */
    case EXR_COMPRESSION_ZSTD_LEGACY:
        return out->status = EXR_ERROR_UNSUPPORTED;
    /* DWA (lossy DCT) is intentionally unsupported. */
    case EXR_COMPRESSION_DWAA:
    case EXR_COMPRESSION_DWAB:
        return out->status = EXR_ERROR_UNSUPPORTED;
    default:
        return out->status = EXR_ERROR_UNSUPPORTED;
    }
}

/* ----------------------------------------------------------------------------
 * EXR post-DEFLATE reconstruction passes (shared by ZIP/ZIPS/RLE).
 * These match OpenEXR's ImfZipCompressor reconstruction exactly:
 *   predictor: each byte holds (delta + 128) vs the previous byte;
 *   interleave: source is the even-byte half followed by the odd-byte half.
 * ------------------------------------------------------------------------- */

void exr_predictor_decode_scalar(uint8_t *__counted_by(n) p, size_t n) {
    size_t i;
    for (i = 1; i < n; ++i) {
        int d = (int)p[i - 1] + (int)p[i] - 128;
        p[i] = (uint8_t)d;
    }
}

/* The kernels come from the exr_simd table (plain C, filled by
 * exr_simd_init before any call): the only trusted lines of this file. */
static void simd_predictor_decode(uint8_t *__counted_by(n) p, size_t n) {
    exr_simd_call_predictor_decode(p, n);
}
static void simd_predictor_encode(uint8_t *__counted_by(n) p, size_t n) {
    exr_simd_call_predictor_encode(p, n);
}
static void simd_interleave(const uint8_t *__counted_by(n) src,
                                     uint8_t *__counted_by(n) dst, size_t n) {
    exr_simd_call_interleave(src, dst, n);
}

void exr_predictor_decode(uint8_t *__counted_by(n) p, size_t n) {
    exr_simd_init();
    simd_predictor_decode(p, n);
}

void exr_interleave_decode(const uint8_t *__counted_by(n) src,
                           uint8_t *__counted_by(n) dst, size_t n) {
    exr_simd_init();
    simd_interleave(src, dst, n);
}

/* The four even-position bytes of a little-endian word, packed together. */
static uint32_t even_bytes(uint64_t x) {
    x &= 0x00ff00ff00ff00ffu;
    x = (x | (x >> 8)) & 0x0000ffff0000ffffu;
    return (uint32_t)(x | (x >> 16));
}

/* Split the leading whole groups of 4 pairs; returns the pairs done. */
static size_t interleave_words(const uint8_t *__counted_by(2 * pairs) src,
                                        uint8_t *__counted_by(pairs) even,
                                        uint8_t *__counted_by(pairs) odd,
                                        size_t pairs) {
    size_t i;
    for (i = 0; i + 4 <= pairs; i += 4) {
        const uint64_t x = exr_rd_u64(src + 2 * i);
        exr_wr_u32(even + i, even_bytes(x));
        exr_wr_u32(odd + i, even_bytes(x >> 8));
    }
    return i;
}

/* Forward byte split: even-position bytes into the first half, odd into the
 * second. Inverse of exr_interleave_decode. */
void exr_interleave_encode(const uint8_t *__counted_by(n) src,
                           uint8_t *__counted_by(n) dst, size_t n) {
    size_t odd = n / 2 + n % 2;
    size_t i = interleave_words(src, dst, dst + odd, n / 2);
    for (; i < n / 2; ++i) {
        dst[i] = src[2 * i];
        dst[odd + i] = src[2 * i + 1];
    }
    if (n % 2 != 0) dst[odd - 1] = src[n - 1];
}

/* Forward delta predictor: store (cur - prev + 128) per byte. Inverse of
 * exr_predictor_decode. */
void exr_predictor_encode_scalar(uint8_t *__counted_by(n) p, size_t n) {
    size_t i;
    int prev;
    if (n == 0) return;
    prev = p[0];
    for (i = 1; i < n; ++i) {
        int cur = p[i];
        p[i] = (uint8_t)(cur - prev + (128 + 256));
        prev = cur;
    }
}

void exr_predictor_encode(uint8_t *__counted_by(n) p, size_t n) {
    exr_simd_init();
    simd_predictor_encode(p, n);
}
