/*
 * TinyEXR - HTJ2K context-state and GPU-callback trust helpers.
 *
 * The context state list is borrowed through the legacy exr_context
 * (lock-guarded void* slots), the static tables publish through the
 * once helpers, and the GPU callbacks take legacy plan structs; these
 * are the audited boundaries. Included by exr_jph.c in sections.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_JPH_CTX_TRUST_H
#define EXR_JPH_CTX_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe static inline void jph_context_state_init(JphContextState *s) {
    *s = (JphContextState){0};
}

__unsafe static inline JphContextState *_Owned _Nullable jph_context_take(const exr_context *ctx) {
    JphContextState *state = NULL;
    exr_context *m = (exr_context *)ctx;
    exr_input_lock(&m->jph_lock);
    if (m->jph_count > 0 && m->jph_count <= EXR_JPH_STATE_SLOTS) {
        state = m->jph_state[--m->jph_count];
        m->jph_state[m->jph_count] = NULL;
    }
    exr_input_unlock(&m->jph_lock);
    return state;
}

__unsafe static inline int jph_is_default_allocator(const exr_allocator *a) {
    const exr_allocator *d = exr_default_allocator();
    return d && a->alloc == d->alloc && a->free == d->free && a->user == d->user;
}

__unsafe static inline const exr_context *jph_cache_home(const exr_context *ctx, const exr_allocator *a) {
    if (ctx->reader_owned && jph_is_default_allocator(a)) return exr_jph_shared_cache();
    return ctx;
}

__unsafe static inline exr_context *_Nullable jph_save_cache(const exr_allocator *a) {
    return jph_is_default_allocator(a) ? exr_jph_shared_cache() : NULL;
}

__unsafe static inline int32_t jph_cache_limit(const exr_context *ctx) {
    if (ctx != exr_jph_shared_cache()) return EXR_JPH_STATE_SLOTS;
    int n = exr_get_num_threads();
    if (n < 1) n = 1;
    if (n > EXR_JPH_STATE_SLOTS) n = EXR_JPH_STATE_SLOTS;
    return (int32_t)n;
}

__unsafe static inline int jph_context_can_cache(const exr_context *ctx, const exr_allocator *a) {
    if (ctx == exr_jph_shared_cache()) return 1; /* chosen for the default allocator */
    return ctx->alloc.alloc == a->alloc && ctx->alloc.free == a->free &&
           ctx->alloc.user == a->user;
}

__unsafe static inline JphContextState *_Owned _Nullable jph_context_new(const exr_allocator *a) {
    return (JphContextState *)exr_calloc(a, 1, sizeof(JphContextState));
}

__unsafe static inline JphContextState *_Owned _Nullable jph_context_give(
    const exr_context *ctx, JphContextState *_Owned state) {
    JphContextState *rest = state;
    exr_context *m = (exr_context *)ctx;
    exr_input_lock(&m->jph_lock);
    if (m->jph_count >= 0 && m->jph_count < jph_cache_limit(ctx)) {
        m->jph_state[m->jph_count++] = state;
        rest = NULL;
    }
    exr_input_unlock(&m->jph_lock);
    return rest;
}

__unsafe static inline void jph_context_free_shell(const exr_allocator *a,
    JphContextState *_Owned state) {
    exr_free(a, state);
}

static void jph_vlc_init_tables_impl(JphHtTables *tables);
static void jph_uvlc_init_tables_impl(JphHtTables *tables);
static void jph_init_uvlc_enc_tables(JphEncodeTables *tables);
static void jph_init_vlc_enc_tables(JphEncodeTables *tables);
__unsafe static inline const JphHtTables *_Static jph_trust_ht_tables(void) {
    static exr_atomic_long state;
    static JphHtTables tables;
    if (exr_once_load(&state) != 2) {
        int owner = exr_once_begin(&state);
        if (owner > 0) {
            jph_vlc_init_tables_impl(&tables);
            jph_uvlc_init_tables_impl(&tables);
            exr_once_finish(&state);
        } else if (owner < 0) {
            while (exr_once_load(&state) != 2) { /* Bounded initialization. */ }
        }
    }
    return &tables;
}

__unsafe static inline const JphEncodeTables *_Static jph_trust_encoder_tables(void) {
    static exr_atomic_long state;
    static JphEncodeTables tables;
    if (exr_once_load(&state) != 2) {
        int owner = exr_once_begin(&state);
        if (owner > 0) {
            jph_init_uvlc_enc_tables(&tables);
            jph_init_vlc_enc_tables(&tables);
            exr_once_finish(&state);
        } else if (owner < 0) {
            while (exr_once_load(&state) != 2) { /* Bounded initialization. */ }
        }
    }
    return &tables;
}

__unsafe static inline exr_result jph_call_gpu_decode(const JphCollectState *collect,
    const exr_jph_cb_record *_Nullable __counted_by_or_null(count) records, size_t count,
    const uint8_t *__counted_by(tile_size) tile_data, size_t tile_size, int components,
    const size_t *__counted_by(count) offsets,
    int32_t *__counted_by(total) coeffs, size_t total) {
    exr_jph_gpu_block_decode_fn fn = collect->gpu_fn;
    if (!fn) return EXR_ERROR_INVALID_ARGUMENT;
    exr_jph_cb_plan plan = {
        .records = (exr_jph_cb_record *)records, .num_records = count,
        .data = tile_data, .data_size = tile_size, .num_components = components
    };
    return fn(collect->gpu_user, &plan, offsets, total, coeffs);
}

__unsafe static inline void jph_trust_free_plan_data(const exr_allocator *a,
    const uint8_t *_Owned _Nullable data) {
    exr_free(a, (void *)data);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* EXR_JPH_CTX_TRUST_H */

#ifdef EXR_JPH_TRUST_DEFER
#ifndef EXR_JPH_TRUST_DEFER_H
#define EXR_JPH_TRUST_DEFER_H

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif


static exr_result jph_decode_deferred_group(const exr_allocator *a, const JphProfile *jp,
    JphPlanes *planes, const JphHtTables *htab, int use_avx2,
    const uint8_t *__counted_by(tile_size) tile, size_t tile_size,
    const JphCodeblockSeg *__counted_by(count) segs, size_t count,
    size_t first, size_t end);
__unsafe static inline void jph_decode_deferred_job(void *vctx, int group) {
    JphDeferCtx *c = (JphDeferCtx *)vctx;
    size_t g = (size_t)group, first = g * c->per_group, end = first + c->per_group;
    if (first > c->count) first = c->count;
    if (end > c->count) end = c->count;
    __unsafe_forge_bidi_indexable(exr_result *, c->rcs, c->groups * sizeof(exr_result))[g] =
        jph_decode_deferred_group(c->a, c->jp, c->planes, c->htab, c->use_avx2,
            __unsafe_forge_bidi_indexable(const uint8_t *, c->tile, c->tile_size),
            c->tile_size,
            __unsafe_forge_bidi_indexable(const JphCodeblockSeg *, c->segs,
                                          c->count * sizeof(JphCodeblockSeg)),
            c->count, first, end);
}

__unsafe static inline void jph_run_deferred(int threads, JphDeferCtx *ctx) {
    exr_parallel_for(threads, (int)ctx->groups, jph_decode_deferred_job, ctx);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* EXR_JPH_TRUST_DEFER_H */
#endif /* EXR_JPH_TRUST_DEFER */

#ifdef EXR_JPH_TRUST_ENC
#ifndef EXR_JPH_TRUST_ENC_H
#define EXR_JPH_TRUST_ENC_H

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe static inline void jph_enc_collect_init(JphEncCollect *c) {
    *c = (JphEncCollect){0};
}

__unsafe static inline exr_result jph_call_gpu_encode(const JphEncCollect *collect,
    exr_jph_enc_record *__counted_by(count) records, size_t count,
    int32_t *__counted_by(coeff_count) coeffs, size_t coeff_count,
    uint8_t *__counted_by(buffer_count * JPH_GPU_ENCODE_STRIDE) bytes, size_t buffer_count,
    uint32_t *__counted_by(buffer_count) missing,
    uint32_t *__counted_by(buffer_count) len0,
    uint32_t *__counted_by(buffer_count) lengths) {
    (void)buffer_count;
    exr_jph_gpu_block_encode_fn fn = collect->gpu_enc_fn;
    if (!fn) return EXR_ERROR_INVALID_ARGUMENT;
    exr_jph_enc_plan plan = {
        .records = records, .num_records = count,
        .coeffs = coeffs, .coeff_count = coeff_count
    };
    return fn(collect->gpu_enc_user, &plan, bytes, JPH_GPU_ENCODE_STRIDE,
              missing, len0, lengths);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* EXR_JPH_TRUST_ENC_H */
#endif /* EXR_JPH_TRUST_ENC */

