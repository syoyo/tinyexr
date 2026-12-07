/*
 * TinyEXR - Safe C helpers shared by checked translation units.
 *
 * Safe C rejects `void *` -> typed casts and calling library functions with no
 * ownership contract; these audited wrappers keep that in one place. Included
 * *after* exr_internal.h (it relies on the `safe_c legacy` declarations of
 * exr_malloc/exr_free, which are trusted as declared).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_SAFEC_HELPERS_H_
#define TINYEXR_EXR_SAFEC_HELPERS_H_

#include "exr_internal.h"

/* Stock clang with -Wnullability-completeness wants every pointer in a header
 * that mentions _Nullable marked; Safe C assumes non-null by default, so this
 * pragma matches (and Safe C accepts it). */
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* Read the borrowed allocator from the legacy codec context. */
__unsafe static inline const exr_allocator *exr_safec_codec_allocator(const exr_codec_ctx *ctx) {
    return ctx->alloc;
}

/* Fixed-size endian primitives from the legacy internal header. */
__unsafe static inline uint16_t exr_safec_rd_u16(const uint8_t *__counted_by(2) p) {
    return exr_rd_u16(p);
}

__unsafe static inline void exr_safec_wr_u16(uint8_t *__counted_by(2) p, uint16_t v) {
    exr_wr_u16(p, v);
}

__unsafe static inline uint32_t exr_safec_rd_u32(const uint8_t *__counted_by(4) p) {
    return exr_rd_u32(p);
}

__unsafe static inline void exr_safec_wr_u32(uint8_t *__counted_by(4) p, uint32_t v) {
    exr_wr_u32(p, v);
}

/* Typed owning allocation with a `__counted_by(n)` span (void* cast audited). */
__unsafe static inline uint8_t *_Owned _Nullable __counted_by(n)
exr_safec_malloc_u8(const exr_allocator *a, size_t n) {
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, (uint8_t *)exr_malloc(a, n), n); }
}

/* Free an owned pointer (exr_free has no Safe C ownership contract). */
__unsafe static inline void exr_safec_free(const exr_allocator *a, void *_Owned _Nullable p) {
    exr_free(a, p);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_EXR_SAFEC_HELPERS_H_ */
