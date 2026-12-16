/*
 * tocio - JIT audited helpers: the CPU probe, OS executable-memory
 * mapping (mmap/mprotect/munmap, Apple's MAP_JIT write toggle, the
 * icache flush), the toc_jit object allocation and the
 * mapping-as-function-pointer step. None has a Safe C ownership
 * contract; the mapping is handed out with the size it was mapped
 * with. Included only by toc_jit.c (after struct toc_jit).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_JIT_TRUST_H
#define TOCIO_JIT_TRUST_H

#include "../../../src/safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

#if defined(TOC_JIT_X86) && (defined(__GNUC__) || defined(__clang__))
/* Audited: __get_cpuid writes its four outputs; xgetbv reads XCR0 into two
 * registers and touches no memory. */
__unsafe static inline int host_has_avx(void) {
    unsigned a, b, cc, d, eax, edx;
    if (!__get_cpuid(1, &a, &b, &cc, &d)) return 0;
    if (!(cc & (1u << 27)) || !(cc & (1u << 28))) return 0; /* OSXSAVE + AVX */
    __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    (void)edx;
    return ((eax & 0x6u) == 0x6u) ? 1 : 0; /* XMM+YMM enabled */
}
#endif

#if defined(TOC_HAVE_MMAP)
/* Map mapsz writable bytes for the code, or NULL. The caller releases the
 * mapping with jit_unmap or hands it to the toc_jit (jit_set_mem). */
__unsafe static inline uint8_t *_Owned _Nullable __counted_by(mapsz) jit_map_rw(size_t mapsz) {
    void *__single mem;
#if !defined(TOC_JIT_X86) && defined(__APPLE__)
    /* Apple Silicon enforces W^X: map MAP_JIT and turn off this thread's
     * write protection until jit_seal. */
    mem = mmap(NULL, mapsz, PROT_READ | PROT_WRITE | PROT_EXEC,
               MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT, -1, 0);
    if (mem == MAP_FAILED) return NULL;
    pthread_jit_write_protect_np(0);
#else
    mem = mmap(NULL, mapsz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) return NULL;
#endif
    return __unsafe_forge_bidi_indexable(uint8_t *, mem, mapsz);
}
/* Make a jit_map_rw mapping executable (W^X) once its first len bytes hold
 * the code, and flush the icache where needed. Returns 0 on failure (the
 * mapping stays the caller's to release). */
__unsafe static inline int jit_seal(uint8_t *__counted_by(mapsz) mem, size_t mapsz, size_t len) {
#if !defined(TOC_JIT_X86) && defined(__APPLE__)
    (void)mapsz;
    pthread_jit_write_protect_np(1);
    sys_icache_invalidate((void *)mem, len);
#else
    if (mprotect((void *)mem, mapsz, PROT_READ | PROT_EXEC) != 0) return 0;
#if !defined(TOC_JIT_X86)
    __builtin___clear_cache((char *)mem, (char *)mem + len);
#else
    (void)len;
#endif
#endif
    return 1;
}
/* Audited: releases a mapping jit_map_code made with this size. */
__unsafe static inline void jit_unmap(uint8_t *_Owned _Nullable mem, size_t mapsz) {
    if (mem) munmap((void *)mem, mapsz);
}
/* Release the mapping a toc_jit holds. */
__unsafe static inline void jit_unmap_obj(toc_jit *j) {
    if (j->mem) munmap(j->mem, j->mapsz);
}
/* Store the sealed mapping in the object (it owns it from here on). */
__unsafe static inline void jit_set_mem(toc_jit *j, uint8_t *_Owned _Nullable __counted_by(mapsz) mem,
                                        size_t mapsz) {
    j->mem = (void *)mem;
    j->mapsz = mapsz;
}
#endif

/* Audited: a toc_jit block from the allocator, or NULL. */
__unsafe static inline toc_jit *_Owned _Nullable jit_obj_alloc(const toc_allocator *a) {
    return (toc_jit *)toc_malloc(a, sizeof(toc_jit));
}
/* Audited: j is a toc_jit block from jit_obj_alloc (via toc_jit_compile). */
__unsafe static inline void jit_obj_free(const toc_allocator *a, toc_jit *j) {
    toc_free(a, j);
}

/* Audited: the mapping holds the emitted function's code from its first byte. */
__unsafe static inline toc_jit_fn _Nullable jit_entry(const toc_jit *j) {
    toc_jit_fn fn;
    void *__single mem = j->mem;
    memcpy(&fn, &mem, sizeof(void *)); /* avoid object<->fn ptr warning */
    return fn;
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_JIT_TRUST_H */
