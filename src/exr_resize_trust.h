/*
 * TinyEXR - resize axisfilter trust helper.
 *
 * Safe C does not infer the empty aggregate after individual field
 * moves, so freeing an axisfilter's owned arrays lives here.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_RESIZE_TRUST_H
#define EXR_RESIZE_TRUST_H

#include "safec.h"
#include "exr_internal.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe static inline void exr_trust_axisfilter_free(const exr_allocator *a,
                                                      axisfilter *_Empties f) {
    exr_safec_free(a, _Take(f->first));
    exr_safec_free(a, _Take(f->n));
    exr_safec_free(a, _Take(f->woff));
    exr_safec_free(a, _Take(f->w));
    f->dst = 0;
    f->max_n = 0;
}
__unsafe static inline void exr_trust_free_resizer(const exr_allocator *a,
                                                   exr_resizer *_Owned _Nullable r) {
    exr_free(a, r);
}

#endif /* EXR_RESIZE_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
