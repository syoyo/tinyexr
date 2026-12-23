/*
 * TinyEXR - PIZ workspace release trust helpers.
 *
 * Safe C does not infer the empty aggregate after individual field
 * moves, and the cached workspace is borrowed through the legacy
 * context's piz_state void*; these helpers are the audited boundary.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_PIZ_TRUST_H
#define EXR_PIZ_TRUST_H

#include "safec.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

void piz_trust_huffman_release(const exr_allocator *a,
                                                      PizHuffman *_Empties h);

void piz_trust_workspace_release(const exr_allocator *a,
                                                        PizHufWorkspace *_Empties w);

void piz_trust_context_free(exr_context *ctx);

PizHufWorkspace *_Nullable piz_trust_cached_workspace(const exr_context *ctx);

const exr_allocator *piz_trust_context_allocator(const exr_context *ctx);

exr_result piz_decompress_with_workspace(const exr_codec_ctx *ctx,
    const exr_allocator *a, PizHufWorkspace *scratch,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size);
exr_result piz_decode_cached(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size);


#endif /* EXR_PIZ_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
