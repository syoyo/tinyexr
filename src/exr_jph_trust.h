/*
 * TinyEXR - JPH workspace typed allocation trust helpers.
 *
 * JphPlane storage holds owning buffers, so its allocation and free
 * cannot be expressed as a plain void* forge in checked code; these
 * typed helpers are the audited boundary.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_JPH_TRUST_H
#define EXR_JPH_TRUST_H

#include "safec.h"
#include "exr_internal.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe static inline JphPlane *_Owned _Nullable __counted_by(count)
jph_trust_alloc_planes(const exr_allocator *a, size_t count, size_t bytes) {
    (void)bytes; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(JphPlane *, exr_calloc(a, count ? count : 1, sizeof(JphPlane)), bytes);
}
__unsafe static inline void jph_trust_free_planes(const exr_allocator *a,
                                                   JphPlane *_Owned _Nullable data) {
    exr_free(a, data);
}
__unsafe static inline void jph_trust_free_codeblocks(const exr_allocator *a,
                                                      JphCodeblockSeg *_Owned _Nullable items) {
    exr_free(a, items);
}

#endif /* EXR_JPH_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
