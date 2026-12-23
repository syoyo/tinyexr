/*
 * TinyEXR - HTJ2K context-state and GPU-callback helpers.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_JPH_CTX_TRUST_H
#define EXR_JPH_CTX_TRUST_H

#include "safec.h"
#include "exr_jph_platform.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

void jph_context_state_init(JphContextState *s);
JphContextState *_Owned _Nullable jph_context_take(const exr_context *ctx);
int jph_is_default_allocator(const exr_allocator *a);
const exr_context *jph_cache_home(const exr_context *ctx, const exr_allocator *a);
exr_context *_Nullable jph_save_cache(const exr_allocator *a);
int32_t jph_cache_limit(const exr_context *ctx);
int jph_context_can_cache(const exr_context *ctx, const exr_allocator *a);
JphContextState *_Owned _Nullable jph_context_new(const exr_allocator *a);
JphContextState *_Owned _Nullable jph_context_give(
    const exr_context *ctx, JphContextState *_Owned state);
void jph_context_free_shell(const exr_allocator *a, JphContextState *_Owned state);
const JphHtTables *_Static jph_trust_ht_tables(void);
const JphEncodeTables *_Static jph_trust_encoder_tables(void);
exr_result jph_call_gpu_decode(const JphCollectState *collect,
    const exr_jph_cb_record *_Nullable __counted_by_or_null(count) records, size_t count,
    const uint8_t *__counted_by(tile_size) tile_data, size_t tile_size, int components,
    const size_t *__counted_by(count) offsets,
    int32_t *__counted_by(total) coeffs, size_t total);
void jph_trust_free_plan_data(const exr_allocator *a,
    const uint8_t *_Owned _Nullable data);
void jph_decode_deferred_job(void *vctx, int group);
void jph_run_deferred(int threads, JphDeferCtx *ctx);
void jph_enc_collect_init(JphEncCollect *c);
exr_result jph_call_gpu_encode(const JphEncCollect *collect,
    exr_jph_enc_record *__counted_by(count) records, size_t count,
    int32_t *__counted_by(coeff_count) coeffs, size_t coeff_count,
    uint8_t *__counted_by(buffer_count * JPH_GPU_ENCODE_STRIDE) bytes, size_t buffer_count,
    uint32_t *__counted_by(buffer_count) missing,
    uint32_t *__counted_by(buffer_count) len0,
    uint32_t *__counted_by(buffer_count) lengths);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* EXR_JPH_CTX_TRUST_H */
