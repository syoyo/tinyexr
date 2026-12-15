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

#include "exr_contracts.h"

/* Stock clang with -Wnullability-completeness wants every pointer in a header
 * that mentions _Nullable marked; Safe C assumes non-null by default, so this
 * pragma matches (and Safe C accepts it). */
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* A codec context's allocator: NULL means the default one (none in
 * freestanding builds, where allocation then fails cleanly). */
__unsafe static inline const exr_allocator *
exr_codec_alloc(const exr_allocator *_Nullable a) {
    static const exr_allocator none = {0};
    const exr_allocator *_Nullable d;
    if (a) return a;
    d = exr_default_allocator();
    return d ? d : &none;
}

/* Fixed-size endian primitives (contracts in exr_contracts.h). */
static inline uint16_t exr_safec_rd_u16(const uint8_t *__counted_by(2) p) {
    return exr_rd_u16(p);
}

static inline void exr_safec_wr_u16(uint8_t *__counted_by(2) p, uint16_t v) {
    exr_wr_u16(p, v);
}

static inline uint32_t exr_safec_rd_u32(const uint8_t *__counted_by(4) p) {
    return exr_rd_u32(p);
}

static inline void exr_safec_wr_u32(uint8_t *__counted_by(4) p, uint32_t v) {
    exr_wr_u32(p, v);
}

/* Typed owning allocation with a `__counted_by(n)` span (void* cast audited). */
__unsafe static inline uint8_t *_Owned _Nullable __counted_by(n)
exr_safec_malloc_u8(const exr_allocator *a, size_t n) {
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, (uint8_t *)exr_malloc(a, n), n); }
}

/* Zeroed allocation of an attribute list (void* cast audited). */
__unsafe static inline exr_attr_list *_Nullable
exr_safec_calloc_attr_list(const exr_allocator *a) {
    __unsafe { return (exr_attr_list *)exr_calloc(a, 1, sizeof(exr_attr_list)); }
}

/* Zeroed allocation of n attribute slots (void* cast audited). */
__unsafe static inline exr_attr *_Nullable
exr_safec_calloc_attrs(const exr_allocator *a, size_t n) {
    __unsafe { return (exr_attr *)exr_calloc(a, n, sizeof(exr_attr)); }
}

/* Free an owned pointer (exr_free has no Safe C ownership contract). */
__unsafe static inline void exr_safec_free(const exr_allocator *a, void *_Owned _Nullable p) {
    exr_free(a, p);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_EXR_SAFEC_HELPERS_H_ */
