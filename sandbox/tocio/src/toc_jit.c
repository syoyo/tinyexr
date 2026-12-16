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

#include "toc_jit_trust.h"

#if defined(TOC_JIT_X86) && (defined(__GNUC__) || defined(__clang__))
#else
static int host_has_avx(void) { return 0; }
#endif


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
    __builtin_memcpy(mem, c.buf, c.len);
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

toc_jit_fn _Nullable toc_jit_func(const toc_jit *_Nullable j) {
    return j ? jit_entry(j) : NULL;
}

void toc_jit_destroy(toc_jit *_Nullable j) {
    toc_allocator a;
    if (!j) return;
    a = j->alloc;
#if defined(TOC_HAVE_MMAP)
    jit_unmap_obj(j);
#endif
    jit_obj_free(&a, j);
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
