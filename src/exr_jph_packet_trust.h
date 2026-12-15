/*
 * TinyEXR - HTJ2K packet prepare job trust helpers.
 *
 * The job callback casts the void* context and forges the counted
 * spans the caller sized; the group worker itself is checked.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_JPH_PACKET_TRUST_H
#define EXR_JPH_PACKET_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef struct {
    uint32_t x, y, w, h;
    uint16_t plane;
    uint8_t kmax;
} JphBlockJob;

typedef struct {
    const exr_allocator *_Unchecked a;
    const JphPlane *_Unchecked planes;
    size_t num_planes;
    const JphBlockJob *_Unchecked jobs;
    JphEncodedCb *_Unchecked out;
    size_t count, per_group, groups;
    exr_result *_Unchecked _Nullable rcs; /* one per group */
} JphPrepareCtx;

exr_result jph_prepare_group(const exr_allocator *a,
    const JphPlane *__counted_by(num_planes) planes, size_t num_planes,
    const JphBlockJob *__counted_by(count) jobs, JphEncodedCb *__counted_by(count) out,
    size_t count, size_t first, size_t end);

__unsafe static inline void jph_trust_prepare_job(void *vctx, int group) {
    JphPrepareCtx *c = (JphPrepareCtx *)vctx;
    size_t g = (size_t)group, first = g * c->per_group, end = first + c->per_group;
    if (end > c->count) end = c->count;
    __unsafe_forge_bidi_indexable(exr_result *, c->rcs, c->groups * sizeof(exr_result))[g] =
        jph_prepare_group(c->a,
            __unsafe_forge_bidi_indexable(const JphPlane *, c->planes,
                                          c->num_planes * sizeof(JphPlane)),
            c->num_planes,
            __unsafe_forge_bidi_indexable(const JphBlockJob *, c->jobs,
                                          c->count * sizeof(JphBlockJob)),
            __unsafe_forge_bidi_indexable(JphEncodedCb *, c->out,
                                          c->count * sizeof(JphEncodedCb)),
            c->count, first < c->count ? first : c->count, end);
}

__unsafe static inline void jph_trust_run_prepare(int threads, JphPrepareCtx *ctx) {
    exr_parallel_for(threads, (int)ctx->groups, jph_trust_prepare_job, ctx);
}

__unsafe static inline JphEncodedCb *_Owned _Nullable __counted_by(count)
jph_trust_alloc_encoded_band(const exr_allocator *a, size_t count) {
    size_t bytes = count * sizeof(JphEncodedCb);
    (void)bytes; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(JphEncodedCb *, exr_calloc(a, count ? count : 1, sizeof(JphEncodedCb)), bytes);
}
__unsafe static inline void jph_trust_move_encoded(JphEncodedCb *dst, JphEncodedCb *src) {
    *dst = *src;
    src->data = NULL;
    src->size = 0;
}
__unsafe static inline void jph_trust_free_band_storage(const exr_allocator *a,
    JphEncodedCb *_Owned _Nullable blocks) {
    exr_free(a, blocks);
}

#endif /* EXR_JPH_PACKET_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
