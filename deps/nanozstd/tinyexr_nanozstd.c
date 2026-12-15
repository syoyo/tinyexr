/*
 * nanozstd as TinyEXR's Zstandard codec (make EXR_ZSTD=nanozstd): the
 * functions of deps/zstd/tinyexr_zstd.h, in one translation unit like the
 * vendored amalgamation they replace. Needs -Ideps/nanozstd -Ideps/zstd.
 * Compression levels are ignored.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanozstd.h"
#include "tinyexr_zstd.h"

/* TINYEXR_NANOZSTD_LINKED: the codec is linked from its own objects (the
 * strict Safe C builds); otherwise this file carries it. */
#ifndef TINYEXR_NANOZSTD_LINKED
#include "src/nanozstd_decode.c"
#include "src/nanozstd_encode.c"
#endif

size_t tinyexr_zstd_compress(void *dst, size_t dst_capacity, const void *src,
                             size_t src_size, int compression_level) {
  return nanozstd_compress(dst, dst_capacity, src, src_size,
                           compression_level);
}

size_t tinyexr_zstd_decompress(void *dst, size_t dst_capacity, const void *src,
                               size_t src_size) {
  return nanozstd_decompress(dst, dst_capacity, src, src_size);
}

size_t tinyexr_zstd_compress_bound(size_t src_size) {
  return nanozstd_compress_bound(src_size);
}

unsigned tinyexr_zstd_is_error(size_t code) {
  return (unsigned)nanozstd_is_error(code);
}

/* The static-workspace calls of the freestanding build. ZSTD_DCtx and
 * ZSTD_CCtx are opaque: here they are nanozstd's contexts. */

size_t tinyexr_zstd_ZSTD_estimateDCtxSize(void) {
  return nanozstd_estimate_dctx_size();
}

ZSTD_DCtx *tinyexr_zstd_ZSTD_initStaticDCtx(void *workspace,
                                            size_t workspace_size) {
  return (ZSTD_DCtx *)(void *)nanozstd_init_static_dctx(workspace,
                                                        workspace_size);
}

size_t tinyexr_zstd_ZSTD_decompressDCtx(ZSTD_DCtx *dctx, void *dst,
                                        size_t dst_capacity, const void *src,
                                        size_t src_size) {
  return nanozstd_decompress_dctx((nanozstd_dctx *)(void *)dctx, dst,
                                  dst_capacity, src, src_size);
}

size_t tinyexr_zstd_ZSTD_estimateCCtxSize(int compression_level) {
  return nanozstd_estimate_cctx_size(compression_level);
}

ZSTD_CCtx *tinyexr_zstd_ZSTD_initStaticCCtx(void *workspace,
                                            size_t workspace_size) {
  return (ZSTD_CCtx *)(void *)nanozstd_init_static_cctx(workspace,
                                                        workspace_size);
}

size_t tinyexr_zstd_ZSTD_compressCCtx(ZSTD_CCtx *cctx, void *dst,
                                      size_t dst_capacity, const void *src,
                                      size_t src_size, int compression_level) {
  return nanozstd_compress_cctx((nanozstd_cctx *)(void *)cctx, dst,
                                dst_capacity, src, src_size,
                                compression_level);
}
