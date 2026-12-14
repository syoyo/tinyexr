/*
 * tocio - JIT backend (x86-64 SSE2/AVX + AArch64 NEON). Emits machine code for
 * an op chain into executable memory and runs it directly (no disk / dlopen).
 * Hosted-only (needs OS executable memory via mmap); excluded from the
 * freestanding core.
 *
 * The emitted function is `void fn(float *rgba, size_t npix)` over interleaved
 * RGBA. matrix/range are inlined as SIMD (bit-exact with the matching
 * interpreter tier); every other op calls toc_apply_op_pixel(op, px, ch) with
 * the op's address baked in. `channels` is baked at compile time.
 *
 * Strict Safe C. The code generators are toc_jit_x86.c / toc_jit_arm64.c (via
 * toc_jit_emit); this file builds the toc_jit object around their output. The
 * public toc_jit_compile (it returns through a `toc_jit **`) is the plain-C
 * forwarder in toc_jit_api.c. What Safe C cannot check stays in small audited
 * helpers: jit_map_rw / jit_seal / jit_unmap (mmap, mprotect, munmap, Apple's
 * MAP_JIT write toggle, the icache flush; the mapping is handed out with the
 * size it was mapped with, and the code is copied into it by checked code),
 * jit_entry (the executable mapping as a function pointer) and the CPUID/XCR0
 * probe.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "../../../src/safec.h"
#include "toc_internal.h"
#include "toc_jit.h"
#include "toc_jit_buf.h"

#if defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__) ||          \
    defined(_M_ARM64)

#include <stddef.h>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#define TOC_HAVE_MMAP 1
#endif

#if defined(__x86_64__) || defined(_M_X64)
#define TOC_JIT_X86 1
#if defined(__GNUC__) || defined(__clang__)
#include <cpuid.h>
#endif
#else
#if defined(__APPLE__)
#include <libkern/OSCacheControl.h> /* sys_icache_invalidate */
#include <pthread.h>                /* pthread_jit_write_protect_np */
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif
#endif
#endif

/* mem is an OS mapping (not allocator memory) of mapsz bytes; it is released
 * with munmap in toc_jit_destroy. */
struct toc_jit {
    void *_Unchecked _Nullable mem;
    size_t mapsz;
    toc_allocator alloc;
};

#if defined(TOC_JIT_X86) && (defined(__GNUC__) || defined(__clang__))
/* Audited: __get_cpuid writes its four outputs; xgetbv reads XCR0 into two
 * registers and touches no memory. */
__unsafe static int host_has_avx(void) {
    unsigned a, b, cc, d, eax, edx;
    if (!__get_cpuid(1, &a, &b, &cc, &d)) return 0;
    if (!(cc & (1u << 27)) || !(cc & (1u << 28))) return 0; /* OSXSAVE + AVX */
    __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    (void)edx;
    return ((eax & 0x6u) == 0x6u) ? 1 : 0; /* XMM+YMM enabled */
}
#else
static int host_has_avx(void) { return 0; }
#endif

#if defined(TOC_HAVE_MMAP)
/* Map mapsz writable bytes for the code, or NULL. The caller releases the
 * mapping with jit_unmap or hands it to the toc_jit (jit_set_mem). */
__unsafe static uint8_t *_Owned _Nullable __counted_by(mapsz) jit_map_rw(size_t mapsz) {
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
__unsafe static int jit_seal(uint8_t *__counted_by(mapsz) mem, size_t mapsz, size_t len) {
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
__unsafe static void jit_unmap(uint8_t *_Owned _Nullable mem, size_t mapsz) {
    if (mem) munmap((void *)mem, mapsz);
}
/* Release the mapping a toc_jit holds. */
__unsafe static void jit_unmap_obj(toc_jit *j) {
    if (j->mem) munmap(j->mem, j->mapsz);
}
/* Store the sealed mapping in the object (it owns it from here on). */
__unsafe static void jit_set_mem(toc_jit *j, uint8_t *_Owned _Nullable __counted_by(mapsz) mem,
                                 size_t mapsz) {
    j->mem = (void *)mem;
    j->mapsz = mapsz;
}
#endif

/* Audited: a toc_jit block from the allocator, or NULL. */
__unsafe static toc_jit *_Owned _Nullable jit_obj_alloc(const toc_allocator *a) {
    return (toc_jit *)toc_malloc(a, sizeof(toc_jit));
}

toc_jit *_Owned _Nullable toc_jit_new(const toc_op_list *ops, int channels,
                                      const toc_allocator *a, uint64_t helper,
                                      toc_result *out_rc) {
#if !defined(TOC_HAVE_MMAP)
    (void)ops; (void)channels; (void)a; (void)helper;
    (void)host_has_avx;
    *out_rc = TOC_ERROR_UNSUPPORTED;
    return NULL;
#else
    toc_jit_code c;
    toc_jit *_Owned _Nullable j;
    size_t pgsz = 4096, mapsz;
    int avx;
    c.buf = NULL;
    c.cap = 0;
    c.len = 0;
    c.oom = 0;
    c.alloc = *a;

    avx = (channels == 4 && host_has_avx());
    toc_jit_emit(ops, channels, avx, helper, &c);

    if (c.oom) {
        jit_free(a, _Take(c.buf));
        *out_rc = TOC_ERROR_OUT_OF_MEMORY;
        return NULL;
    }
    if (!c.buf) { /* nothing emitted: the empty mapping cannot be made */
        *out_rc = TOC_ERROR_UNSUPPORTED;
        return NULL;
    }

    /* copy into an executable mapping (W^X) */
    mapsz = (c.len + pgsz - 1) & ~(pgsz - 1);
    uint8_t *_Owned _Nullable mem = jit_map_rw(mapsz);
    if (!mem) {
        jit_free(a, _Take(c.buf));
        *out_rc = TOC_ERROR_UNSUPPORTED;
        return NULL;
    }
    memcpy(mem, c.buf, c.len);
    jit_free(a, _Take(c.buf));
    if (!jit_seal(mem, mapsz, c.len)) {
        jit_unmap(_Take(mem), mapsz);
        *out_rc = TOC_ERROR_UNSUPPORTED;
        return NULL;
    }
    j = jit_obj_alloc(a);
    if (!j) {
        jit_unmap(_Take(mem), mapsz);
        *out_rc = TOC_ERROR_OUT_OF_MEMORY;
        return NULL;
    }
    jit_set_mem(j, _Take(mem), mapsz);
    j->alloc = *a;
    *out_rc = TOC_SUCCESS;
    return j;
#endif
}

/* Audited: the mapping holds the emitted function's code from its first byte. */
__unsafe static toc_jit_fn _Nullable jit_entry(const toc_jit *j) {
    toc_jit_fn fn;
    void *__single mem = j->mem;
    memcpy(&fn, &mem, sizeof(void *)); /* avoid object<->fn ptr warning */
    return fn;
}

toc_jit_fn _Nullable toc_jit_func(const toc_jit *_Nullable j) {
    return j ? jit_entry(j) : NULL;
}

/* Audited: j is a toc_jit block from jit_obj_alloc (via toc_jit_compile). */
__unsafe void toc_jit_destroy(toc_jit *_Nullable j) {
    toc_allocator a;
    if (!j) return;
    a = j->alloc;
#if defined(TOC_HAVE_MMAP)
    jit_unmap_obj(j);
#endif
    toc_free(&a, j);
}

#else /* other architectures: stub */

#include <stddef.h>
struct toc_jit { int unused; };
toc_jit *_Owned _Nullable toc_jit_new(const toc_op_list *ops, int channels,
                                      const toc_allocator *a, uint64_t helper,
                                      toc_result *out_rc) {
    (void)ops; (void)channels; (void)a; (void)helper;
    *out_rc = TOC_ERROR_UNSUPPORTED;
    return NULL;
}
toc_jit_fn _Nullable toc_jit_func(const toc_jit *_Nullable j) { (void)j; return NULL; }
void toc_jit_destroy(toc_jit *_Nullable j) { (void)j; }

#endif
