/*
 * TinyEXR - HTJ2K plain-C platform helpers.
 *
 * Audited allocation, job-context and table helpers used by the checked
 * HTJ2K units. No Safe C annotations are required in this translation unit.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_platform.h"
#include "exr_jph_block_trust.h"
#include "exr_jph_trust.h"
#include "exr_jph_packet_trust.h"
#include "exr_jph_wavelet_trust.h"
#include "exr_jph_ctx_trust.h"

#ifdef EXR_FREESTANDING
#include "freestanding/string.h"
#else
#include <string.h>
#endif

/* ---- typed allocation helpers ------------------------------------------- */

JphBlockJob *jph_trust_alloc_block_jobs(const exr_allocator *a, size_t count) {
    return (JphBlockJob *)exr_calloc(a, count ? count : 1, sizeof(JphBlockJob));
}
exr_result *jph_trust_alloc_results(const exr_allocator *a, size_t count) {
    return (exr_result *)exr_calloc(a, count ? count : 1, sizeof(exr_result));
}
JphComponent *jph_trust_alloc_components(const exr_allocator *a, size_t count) {
    return (JphComponent *)exr_calloc(a, count ? count : 1, sizeof(JphComponent));
}
uint16_t *jph_trust_alloc_map(const exr_allocator *a, size_t count) {
    size_t bytes = count * sizeof(uint16_t);
    return (uint16_t *)exr_malloc(a, bytes ? bytes : 1);
}
JphTagNode *jph_trust_alloc_tag_nodes(const exr_allocator *a, size_t count) {
    return (JphTagNode *)exr_calloc(a, count ? count : 1, sizeof(JphTagNode));
}
JphCodeblockSeg *jph_trust_alloc_codeblocks(const exr_allocator *a, size_t count,
                                            size_t bytes) {
    (void)count;
    return (JphCodeblockSeg *)exr_malloc(a, bytes ? bytes : 1);
}
void jph_decode_workspace_init(JphDecodeWorkspace *ws) {
    *ws = (JphDecodeWorkspace){0};
}

/* ---- workspace buffer helpers ------------------------------------------- */

#define JPH_BUF_TRUST_IMPL(type, kind) \
    type *jph_trust_alloc_##kind(const exr_allocator *a, size_t count, size_t bytes) { \
        (void)count; (void)bytes; \
        return (type *)exr_malloc(a, bytes ? bytes : 1); \
    } \
    type *jph_trust_take_##kind(JphBuffer_##kind *buffer, size_t count) { \
        (void)count; \
        type *data = _Take(buffer->data); \
        buffer->capacity = 0; \
        buffer->data = NULL; \
        return data; \
    }
JPH_BUF_TRUST_IMPL(uint8_t, u8)
JPH_BUF_TRUST_IMPL(uint16_t, u16)
JPH_BUF_TRUST_IMPL(uint32_t, u32)
JPH_BUF_TRUST_IMPL(uint64_t, u64)
JPH_BUF_TRUST_IMPL(int32_t, i32)
JPH_BUF_TRUST_IMPL(int64_t, i64)
JPH_BUF_TRUST_IMPL(JphPrecinctState, precinct)
JPH_BUF_TRUST_IMPL(size_t, offset)
JPH_BUF_TRUST_IMPL(exr_jph_cb_record, decode_record)
JPH_BUF_TRUST_IMPL(exr_jph_enc_record, encode_record)
#undef JPH_BUF_TRUST_IMPL

JphPlane *jph_trust_alloc_planes(const exr_allocator *a, size_t count, size_t bytes) {
    (void)bytes;
    return (JphPlane *)exr_calloc(a, count ? count : 1, sizeof(JphPlane));
}
void jph_trust_free_planes(const exr_allocator *a, JphPlane *data) {
    exr_free(a, data);
}
void jph_trust_free_codeblocks(const exr_allocator *a, JphCodeblockSeg *items) {
    exr_free(a, items);
}

/* ---- block SIMD dispatchers --------------------------------------------- */

#if defined(EXR_X86) || defined(EXR_NEON)
void jph_sigma_row_kernel(uint16_t *dst, size_t dst_count,
                          const uint16_t *src, uint32_t stride, uint32_t width) {
    (void)dst_count;
#if defined(EXR_X86)
    jph_build_sigma_row_avx2(dst, src, stride, width);
#else
    jph_build_sigma_row_neon(dst, src, stride, width);
#endif
}
void jph_coefficients64_kernel(int64_t *dst, const uint64_t *src,
                               size_t width, unsigned shift) {
#if defined(EXR_X86)
    jph_extract_signmag_i64_to_i64_avx2(dst, src, width, shift);
#else
    jph_extract_signmag_i64_to_i64_neon(dst, src, width, shift);
#endif
}
void jph_coefficients32_to64_kernel(int64_t *dst, const uint32_t *src,
                                    size_t width, unsigned shift) {
#if defined(EXR_X86)
    jph_extract_signmag_i32_to_i64_avx2(dst, src, width, shift);
#else
    jph_extract_signmag_i32_to_i64_neon(dst, src, width, shift);
#endif
}
#endif
#if defined(EXR_X86)
void jph_coefficients32_kernel(int32_t *dst, const uint32_t *src,
                               size_t width, unsigned shift) {
    jph_extract_signmag_i32_to_i32_avx2(dst, src, width, shift);
}
#endif

/* ---- packet prepare job helpers ----------------------------------------- */

void jph_trust_prepare_job(void *vctx, int group) {
    JphPrepareCtx *c = (JphPrepareCtx *)vctx;
    size_t g = (size_t)group, first = g * c->per_group, end = first + c->per_group;
    if (end > c->count) end = c->count;
    ((exr_result *)c->rcs)[g] =
        jph_prepare_group(c->a,
            (const JphPlane *)c->planes, c->num_planes,
            (const JphBlockJob *)c->jobs,
            (JphEncodedCb *)c->out,
            c->count, first < c->count ? first : c->count, end);
}
void jph_trust_run_prepare(int threads, JphPrepareCtx *ctx) {
    exr_parallel_for(threads, (int)ctx->groups, jph_trust_prepare_job, ctx);
}
JphEncodedCb *jph_trust_alloc_encoded_band(const exr_allocator *a, size_t count) {
    return (JphEncodedCb *)exr_calloc(a, count ? count : 1, sizeof(JphEncodedCb));
}
void jph_trust_move_encoded(JphEncodedCb *dst, JphEncodedCb *src) {
    *dst = *src;
    src->data = NULL;
    src->size = 0;
}
void jph_trust_free_band_storage(const exr_allocator *a, JphEncodedCb *blocks) {
    exr_free(a, blocks);
}

/* ---- wavelet job and fused helpers ------------------------------------- */

void jph_inverse_job(void *vctx, int job) {
    JphInverseCtx *c = (JphInverseCtx *)vctx;
    JphPlane *planes = ((JphPlane *)(c->planes));
    const JphComponent *components = ((const JphComponent *)(c->components));
    JphDecodeWorkspace ws;
    jph_decode_workspace_init(&ws);
    exr_result rc = jph_inverse_plane(c->a, &planes[job], components[job].ssiz,
                                      c->num_decomps, c->stop, &ws);
    jph_decode_workspace_free(jph_wavelet_allocator(c->a), &ws);
    ((exr_result *)(c->rcs))[job] = rc;
}

void jph_inverse_run(int threads, JphInverseCtx *ctx) {
    exr_parallel_for(threads, (int)ctx->count, jph_inverse_job, ctx);
}

#if defined(EXR_X86)
static int jph_fused_band_size(size_t count, size_t w, size_t *rows,
                                        size_t *total) {
    return exr_mul_ovf(count * 4u, w, rows) || exr_add_ovf(*rows, w + 16u, total);
}

exr_result jph_fused_hrow(const JphFusedCtx *f, size_t k, size_t r,
                                          int32_t *out, int32_t *ev, int32_t *od) {
    const JphPlane *planes = ((const JphPlane *)(f->planes));
    const int32_t *row = planes[k].d32.data + r * f->w;
    return jph_inverse_53_i32_bounded_fast_avx2(row, f->lw, row + f->lw, f->hw,
        ((int32_t *)(out)), f->w,
        ((int32_t *)(ev)),
        ((int32_t *)(od)));
}

exr_result jph_fused_emit(const JphFusedCtx *f,
                                          int32_t *__counted_by(total) buf, size_t total,
                                          unsigned s, size_t y) {
    size_t w = f->w;
    exr_result rc;
    (void)total;
    const JphComponent *comps = ((const JphComponent *)(f->comps));
    const uint16_t *map = ((const uint16_t *)(f->map));
    uint8_t *dst = ((uint8_t *)(f->dst));
    if (f->mc_trans) {
        rc = exr_jph_inverse_rct_i32(buf + (0u * 4u + s) * w, buf + (1u * 4u + s) * w,
                                     buf + (2u * 4u + s) * w, w);
        if (rc != EXR_SUCCESS) return rc;
    }
    for (size_t k = 0; k < f->count; ++k) {
        int32_t *row = buf + (k * 4u + s) * w;
        if (comps[k].nlt_type == 3) {
            rc = exr_jph_apply_nlt_type3_i32(row, w, (comps[k].ssiz & 0x7fu) + 1u);
            if (rc != EXR_SUCCESS) return rc;
        }
        jph_pack_i32_to_half_avx2(dst + y * f->line_bytes + (size_t)map[k] * w * 2u, row, w);
    }
    return EXR_SUCCESS;
}

exr_result jph_fused_band(const JphFusedCtx *f, size_t i0, size_t i1,
                                          int32_t *__counted_by(total) buf, size_t total) {
    size_t w = f->w, rows, need;
    if (jph_fused_band_size(f->count, w, &rows, &need) || need > total)
        return EXR_ERROR_LIMIT_EXCEEDED;
    int32_t *ev = buf + rows, *od = ev + f->lw;
    unsigned se = 0u, sn = 1u, sh = 2u, shn = 3u, t;
    size_t lh = f->lh, hh = f->hh, k, i;
    exr_result rc = EXR_SUCCESS;
#define JPH_FROW(k, s) (buf + ((k) * 4u + (s)) * w)
    for (k = 0; k < f->count && rc == EXR_SUCCESS; ++k) {
        size_t hp = i0 > 0u ? i0 - 1u : 0u, hc = i0 < hh ? i0 : hh - 1u;
        rc = jph_fused_hrow(f, k, lh + hp, JPH_FROW(k, shn), ev, od);
        if (rc == EXR_SUCCESS) rc = jph_fused_hrow(f, k, lh + hc, JPH_FROW(k, sh), ev, od);
        if (rc == EXR_SUCCESS) rc = jph_fused_hrow(f, k, i0, JPH_FROW(k, se), ev, od);
        if (rc == EXR_SUCCESS)
            jph_inv53_even_row_i32_avx2(JPH_FROW(k, se), JPH_FROW(k, shn), JPH_FROW(k, sh), w);
    }
    for (i = i0; i < i1 && rc == EXR_SUCCESS; ++i) {
        if (i >= hh) { /* odd height: the last even row has no odd row */
            rc = jph_fused_emit(f, buf, total, se, 2u * i);
            break;
        }
        int have_next = i + 1u < lh;
        for (k = 0; k < f->count && rc == EXR_SUCCESS; ++k) {
            if (have_next) {
                size_t j = i + 1u < hh ? i + 1u : hh - 1u;
                rc = jph_fused_hrow(f, k, lh + j, JPH_FROW(k, shn), ev, od);
                if (rc == EXR_SUCCESS) rc = jph_fused_hrow(f, k, i + 1u, JPH_FROW(k, sn), ev, od);
                if (rc != EXR_SUCCESS) break;
                jph_inv53_even_row_i32_avx2(JPH_FROW(k, sn), JPH_FROW(k, sh),
                                            JPH_FROW(k, shn), w);
            }
            jph_inv53_odd_row_i32_avx2(JPH_FROW(k, sh), JPH_FROW(k, se),
                                       JPH_FROW(k, have_next ? sn : se), w);
        }
        if (rc == EXR_SUCCESS) rc = jph_fused_emit(f, buf, total, se, 2u * i);
        if (rc == EXR_SUCCESS) rc = jph_fused_emit(f, buf, total, sh, 2u * i + 1u);
        t = se; se = sn; sn = t;
        t = sh; sh = shn; shn = t;
    }
#undef JPH_FROW
    return rc;
}

exr_result jph_fused_band_alloc(const JphFusedCtx *f, size_t i0, size_t i1) {
    size_t rows, total, bytes;
    if (jph_fused_band_size(f->count, f->w, &rows, &total) ||
        exr_mul_ovf(total, sizeof(int32_t), &bytes))
        return EXR_ERROR_LIMIT_EXCEEDED;
    void *raw = exr_malloc(f->a, bytes);
    if (!raw) return EXR_ERROR_OUT_OF_MEMORY;
    exr_result rc = jph_fused_band(f, i0, i1,
                                   ((int32_t *)(raw)), total);
    exr_free(f->a, raw);
    return rc;
}

void jph_fused_job(void *vctx, int band) {
    JphFusedCtx *f = (JphFusedCtx *)vctx;
    size_t b = (size_t)band, i0 = b * f->per_band, i1 = i0 + f->per_band;
    if (i1 > f->lh) i1 = f->lh;
    ((exr_result *)(f->rcs))[b] =
        i0 < i1 ? jph_fused_band_alloc(f, i0, i1) : EXR_SUCCESS;
}

exr_result jph_fused_run(JphFusedCtx *f, int threads, JphDecodeWorkspace *ws) {
    exr_result rc = EXR_SUCCESS;
    if (f->bands == 1u) {
        size_t rows, total;
        if (jph_fused_band_size(f->count, f->w, &rows, &total))
            return EXR_ERROR_LIMIT_EXCEEDED;
        rc = jph_buffer_reserve_i32(f->a, &ws->inv53_temp32, total);
        if (rc != EXR_SUCCESS) return rc;
        int32_t *buf = ws->inv53_temp32.data;
        if (!buf || ws->inv53_temp32.capacity < total) return EXR_ERROR_OUT_OF_MEMORY;
        return jph_fused_band(f, 0u, f->lh, buf, total);
    }
    f->rcs = (exr_result *)exr_calloc(f->a, f->bands, sizeof(exr_result));
    if (!f->rcs) return EXR_ERROR_OUT_OF_MEMORY;
    exr_parallel_for(threads, (int)f->bands, jph_fused_job, f);
    const exr_result *rcs = ((const exr_result *)(f->rcs));
    for (size_t b = 0; b < f->bands && rc == EXR_SUCCESS; ++b) rc = rcs[b];
    exr_free(f->a, f->rcs);
    f->rcs = NULL;
    return rc;
}

#endif /* EXR_X86 (fused path) */

void jph_forward_job(void *vctx, int job) {
    JphForwardCtx *c = (JphForwardCtx *)vctx;
    JphPlane *planes = ((JphPlane *)(c->planes));
    ((exr_result *)(c->rcs))[job] =
        jph_forward_plane_i32(c->a, &planes[job], c->levels);
}

void jph_forward_run(int threads, JphForwardCtx *ctx) {
    exr_parallel_for(threads, (int)ctx->count, jph_forward_job, ctx);
}




/* ---- context state and GPU callback helpers ---------------------------- */

void jph_context_state_init(JphContextState *s) {
    *s = (JphContextState){0};
}

JphContextState *_Owned _Nullable jph_context_take(const exr_context *ctx) {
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

int jph_is_default_allocator(const exr_allocator *a) {
    const exr_allocator *d = exr_default_allocator();
    return d && a->alloc == d->alloc && a->free == d->free && a->user == d->user;
}

const exr_context *jph_cache_home(const exr_context *ctx, const exr_allocator *a) {
    if (ctx->reader_owned && jph_is_default_allocator(a)) return exr_jph_shared_cache();
    return ctx;
}

exr_context *_Nullable jph_save_cache(const exr_allocator *a) {
    return jph_is_default_allocator(a) ? exr_jph_shared_cache() : NULL;
}

int32_t jph_cache_limit(const exr_context *ctx) {
    if (ctx != exr_jph_shared_cache()) return EXR_JPH_STATE_SLOTS;
    int n = exr_get_num_threads();
    if (n < 1) n = 1;
    if (n > EXR_JPH_STATE_SLOTS) n = EXR_JPH_STATE_SLOTS;
    return (int32_t)n;
}

int jph_context_can_cache(const exr_context *ctx, const exr_allocator *a) {
    if (ctx == exr_jph_shared_cache()) return 1; /* chosen for the default allocator */
    return ctx->alloc.alloc == a->alloc && ctx->alloc.free == a->free &&
           ctx->alloc.user == a->user;
}

JphContextState *_Owned _Nullable jph_context_new(const exr_allocator *a) {
    return (JphContextState *)exr_calloc(a, 1, sizeof(JphContextState));
}

JphContextState *_Owned _Nullable jph_context_give(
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

void jph_context_free_shell(const exr_allocator *a,
    JphContextState *_Owned state) {
    exr_free(a, state);
}

const JphHtTables *_Static jph_trust_ht_tables(void) {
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

const JphEncodeTables *_Static jph_trust_encoder_tables(void) {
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

exr_result jph_call_gpu_decode(const JphCollectState *collect,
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

void jph_trust_free_plan_data(const exr_allocator *a,
    const uint8_t *_Owned _Nullable data) {
    exr_free(a, (void *)data);
}






void jph_decode_deferred_job(void *vctx, int group) {
    JphDeferCtx *c = (JphDeferCtx *)vctx;
    size_t g = (size_t)group, first = g * c->per_group, end = first + c->per_group;
    if (first > c->count) first = c->count;
    if (end > c->count) end = c->count;
    ((exr_result *)(c->rcs))[g] =
        jph_decode_deferred_group(c->a, c->jp, c->planes, c->htab, c->use_avx2,
            ((const uint8_t *)(c->tile)),
            c->tile_size,
            ((const JphCodeblockSeg *)(c->segs)),
            c->count, first, end);
}

void jph_run_deferred(int threads, JphDeferCtx *ctx) {
    exr_parallel_for(threads, (int)ctx->groups, jph_decode_deferred_job, ctx);
}





void jph_enc_collect_init(JphEncCollect *c) {
    *c = (JphEncCollect){0};
}

exr_result jph_call_gpu_encode(const JphEncCollect *collect,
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



