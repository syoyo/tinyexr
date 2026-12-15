/*
 * TinyEXR - deflate Huffman table allocation trust helper.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_DEFLATE_TRUST_H
#define EXR_DEFLATE_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe static inline defl_huff *_Owned _Nullable enc_alloc_huff(const exr_allocator *a) {
    return __unsafe_forge_single(defl_huff *, (uintptr_t)exr_calloc(a, 1, sizeof(defl_huff)));
}

#endif /* EXR_DEFLATE_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
