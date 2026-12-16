/*
 * tocio - ACES2 blob allocation trust helper.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_ACES2_TRUST_H
#define TOCIO_ACES2_TRUST_H

#include "../../../src/safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe static inline toc_aces2 *_Nullable a2_alloc_blob(const toc_allocator *_Nullable a) {
    toc_aces2 *_Nullable t;
    if (!a) a = toc_default_allocator();
    __unsafe { t = (toc_aces2 *)toc_malloc(a, sizeof(toc_aces2)); }
    if (t) *t = (toc_aces2){0};
    return t;
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_ACES2_TRUST_H */
