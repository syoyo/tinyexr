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

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe static inline void piz_trust_huffman_release(const exr_allocator *a,
                                                      PizHuffman *_Empties h) {
    exr_safec_free(a, _Take(h->long_storage));
    exr_safec_free(a, _Take(h->ids));
    exr_safec_free(a, _Take(h->counts));
    exr_safec_free(a, _Take(h->longdec));
    exr_safec_free(a, _Take(h->fast));
    exr_safec_free(a, _Take(h->hcode));
    exr_safec_free(a, _Take(h->lengths));
    exr_safec_free(a, _Take(h->symbols));
}
__unsafe static inline void piz_trust_workspace_release(const exr_allocator *a,
                                                        PizHufWorkspace *_Empties w) {
    piz_trust_huffman_release(a, &w->huffman);
    exr_safec_free(a, _Take(w->channels));
    exr_safec_free(a, _Take(w->tmp));
    exr_safec_free(a, _Take(w->rev_lut));
    exr_safec_free(a, _Take(w->bitmap));
}
__unsafe static inline void piz_trust_context_free(exr_context *ctx) {
    if (!ctx || !ctx->piz_state) return;
    {
        PizHufWorkspace *_Owned w = ctx->piz_state;
        const exr_allocator *a = exr_context_allocator(ctx);
        ctx->piz_state = NULL;
        piz_trust_workspace_release(a, w);
        exr_safec_free(a, w);
    }
}
__unsafe static inline PizHufWorkspace *_Nullable piz_trust_cached_workspace(const exr_context *ctx) {
    exr_context *m = (exr_context *)ctx;
    if (!m->piz_state) {
        const exr_allocator *a = exr_context_allocator(m);
        PizHufWorkspace *w = (PizHufWorkspace *)exr_malloc(a, sizeof(*w));
        if (!w) return NULL;
        *w = (PizHufWorkspace){0};
        m->piz_state = w;
    }
    return m->piz_state
               ? __unsafe_forge_single(PizHufWorkspace *, (void *)m->piz_state)
               : NULL;
}
__unsafe static inline const exr_allocator *piz_trust_context_allocator(const exr_context *ctx) {
    return __unsafe_forge_single(const exr_allocator *, (uintptr_t)exr_context_allocator((exr_context *)ctx));
}

#endif /* EXR_PIZ_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
