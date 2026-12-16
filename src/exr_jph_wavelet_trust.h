/*
 * TinyEXR - HTJ2K wavelet parallel-job and fused-path trust helpers.
 *
 * Job callbacks cast the void* context and forge the counted spans
 * the caller sized; the fused finest-level path reads the _Unchecked
 * ctx borrows directly. The plane workers themselves are checked in
 * exr_jph_wavelet.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_JPH_WAVELET_TRUST_H
#define EXR_JPH_WAVELET_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

static const exr_allocator *jph_wavelet_allocator(const exr_allocator *_Nullable a);
static exr_result jph_inverse_plane(const exr_allocator *_Nullable a, JphPlane *plane,
    uint8_t ssiz, unsigned num_decomps, unsigned stop, JphDecodeWorkspace *ws);
static exr_result jph_forward_plane_i32(const exr_allocator *_Nullable a, JphPlane *plane,
                                        unsigned levels);
#if defined(EXR_X86)
static int jph_fused_band_size(size_t count, size_t w, size_t *rows,
                                        size_t *total);
#endif

typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    JphPlane *_Unchecked planes;
    const JphComponent *_Unchecked components;
    size_t count;
    unsigned num_decomps, stop;
    exr_result *_Unchecked rcs; /* one per plane */
} JphInverseCtx;

#if defined(EXR_X86)
typedef struct {
    const exr_allocator *_Unchecked a;
    const JphPlane *_Unchecked planes;
    const JphComponent *_Unchecked comps;
    const uint16_t *_Unchecked map;   /* component -> channel */
    uint8_t *_Unchecked dst;
    size_t count, w, h, lw, hw, lh, hh, dst_size, line_bytes;
    size_t bands, per_band;
    int mc_trans;
    exr_result *_Unchecked _Nullable rcs; /* one per band */
} JphFusedCtx;

#endif

typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    JphPlane *_Unchecked planes;
    size_t count;
    unsigned levels;
    exr_result *_Unchecked rcs; /* one per plane */
} JphForwardCtx;

__unsafe static inline void jph_inverse_job(void *vctx, int job) {
    JphInverseCtx *c = (JphInverseCtx *)vctx;
    JphPlane *planes = __unsafe_forge_bidi_indexable(JphPlane *, c->planes,
                                                     c->count * sizeof(JphPlane));
    const JphComponent *components = __unsafe_forge_bidi_indexable(
        const JphComponent *, c->components, c->count * sizeof(JphComponent));
    JphDecodeWorkspace ws;
    jph_decode_workspace_init(&ws);
    exr_result rc = jph_inverse_plane(c->a, &planes[job], components[job].ssiz,
                                      c->num_decomps, c->stop, &ws);
    jph_decode_workspace_free(jph_wavelet_allocator(c->a), &ws);
    __unsafe_forge_bidi_indexable(exr_result *, c->rcs, c->count * sizeof(exr_result))[job] = rc;
}

__unsafe static inline void jph_inverse_run(int threads, JphInverseCtx *ctx) {
    exr_parallel_for(threads, (int)ctx->count, jph_inverse_job, ctx);
}

#if defined(EXR_X86)
__unsafe static inline exr_result jph_fused_hrow(const JphFusedCtx *f, size_t k, size_t r,
                                          int32_t *out, int32_t *ev, int32_t *od) {
    const JphPlane *planes = __unsafe_forge_bidi_indexable(const JphPlane *, f->planes,
                                                           f->count * sizeof(JphPlane));
    const int32_t *row = planes[k].d32.data + r * f->w;
    return jph_inverse_53_i32_bounded_fast_avx2(row, f->lw, row + f->lw, f->hw,
        __unsafe_forge_bidi_indexable(int32_t *, out, f->w * sizeof(int32_t)), f->w,
        __unsafe_forge_bidi_indexable(int32_t *, ev, f->lw * sizeof(int32_t)),
        __unsafe_forge_bidi_indexable(int32_t *, od, f->hw * sizeof(int32_t)));
}

__unsafe static inline exr_result jph_fused_emit(const JphFusedCtx *f,
                                          int32_t *__counted_by(total) buf, size_t total,
                                          unsigned s, size_t y) {
    size_t w = f->w;
    exr_result rc;
    (void)total;
    const JphComponent *comps = __unsafe_forge_bidi_indexable(
        const JphComponent *, f->comps, f->count * sizeof(JphComponent));
    const uint16_t *map = __unsafe_forge_bidi_indexable(const uint16_t *, f->map,
                                                        f->count * sizeof(uint16_t));
    uint8_t *dst = __unsafe_forge_bidi_indexable(uint8_t *, f->dst, f->dst_size);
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

static inline exr_result jph_fused_band(const JphFusedCtx *f, size_t i0, size_t i1,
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

__unsafe static inline exr_result jph_fused_band_alloc(const JphFusedCtx *f, size_t i0, size_t i1) {
    size_t rows, total, bytes;
    if (jph_fused_band_size(f->count, f->w, &rows, &total) ||
        exr_mul_ovf(total, sizeof(int32_t), &bytes))
        return EXR_ERROR_LIMIT_EXCEEDED;
    void *__single raw = exr_malloc(f->a, bytes);
    if (!raw) return EXR_ERROR_OUT_OF_MEMORY;
    exr_result rc = jph_fused_band(f, i0, i1,
                                   __unsafe_forge_bidi_indexable(int32_t *, raw, bytes), total);
    exr_free(f->a, raw);
    return rc;
}

__unsafe static inline void jph_fused_job(void *vctx, int band) {
    JphFusedCtx *f = (JphFusedCtx *)vctx;
    size_t b = (size_t)band, i0 = b * f->per_band, i1 = i0 + f->per_band;
    if (i1 > f->lh) i1 = f->lh;
    __unsafe_forge_bidi_indexable(exr_result *, f->rcs, f->bands * sizeof(exr_result))[b] =
        i0 < i1 ? jph_fused_band_alloc(f, i0, i1) : EXR_SUCCESS;
}

__unsafe static inline exr_result jph_fused_run(JphFusedCtx *f, int threads, JphDecodeWorkspace *ws) {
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
    const exr_result *rcs = __unsafe_forge_bidi_indexable(const exr_result *, f->rcs,
                                                          f->bands * sizeof(exr_result));
    for (size_t b = 0; b < f->bands && rc == EXR_SUCCESS; ++b) rc = rcs[b];
    exr_free(f->a, f->rcs);
    f->rcs = NULL;
    return rc;
}

#endif /* EXR_X86 (fused path) */

__unsafe static inline void jph_forward_job(void *vctx, int job) {
    JphForwardCtx *c = (JphForwardCtx *)vctx;
    JphPlane *planes = __unsafe_forge_bidi_indexable(JphPlane *, c->planes,
                                                     c->count * sizeof(JphPlane));
    __unsafe_forge_bidi_indexable(exr_result *, c->rcs, c->count * sizeof(exr_result))[job] =
        jph_forward_plane_i32(c->a, &planes[job], c->levels);
}

__unsafe static inline void jph_forward_run(int threads, JphForwardCtx *ctx) {
    exr_parallel_for(threads, (int)ctx->count, jph_forward_job, ctx);
}

#endif /* EXR_JPH_WAVELET_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
