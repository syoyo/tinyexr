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
#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* A codec context's allocator: NULL means the default one (none in
 * freestanding builds, where allocation then fails cleanly). */
static inline const exr_allocator *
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

/* Audited raw byte views: the caller has established that p addresses at
 * least n bytes (an attribute size, a checked plane size, a buffer it sized).
 * The single forge behind the per-module *_bytes / *_cbytes accessors. */
uint8_t *__counted_by(n) exr_sc_raw_bytes(void *_Nullable p, size_t n);

const uint8_t *__counted_by(n) exr_sc_raw_cbytes(const void *_Nullable p, size_t n);


/* Typed owning allocation with a `__counted_by(n)` span (void* cast audited). */
uint8_t *_Owned _Nullable __counted_by(n)
exr_safec_malloc_u8(const exr_allocator *a, size_t n);
#if defined(EXR_FREESTANDING) && !defined(EXR_NO_ZSTD)
/* One-shot decode over a workspace from `a` (zstd's malloc is stubbed out). */
exr_result exr_zstd_fs_decompress(const exr_allocator *a,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size);
/* One-shot encode the same way; *clen is zstd's result (a size or an error). */
exr_result exr_zstd_fs_compress(const exr_allocator *a,
    const uint8_t *__counted_by(n) src, size_t n,
    uint8_t *__counted_by(bound) dst, size_t bound, int level, size_t *clen);
#endif


/* Free an owned pointer (exr_free contract consumes the owner). */
static inline void exr_safec_free(const exr_allocator *a, void *_Owned _Nullable p) {
    exr_free(a, p);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_EXR_SAFEC_HELPERS_H_ */
