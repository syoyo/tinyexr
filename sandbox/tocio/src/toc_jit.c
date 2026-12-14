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
 * The code generators are strict Safe C (toc_jit_x86.c, toc_jit_arm64.c, via
 * toc_jit_emit). This file stays plain C11: it is the public API (toc_jit_compile
 * returns through a `toc_jit **`), it maps the code executable
 * (mmap/mprotect/munmap, the icache flush, Apple's MAP_JIT write toggle), turns
 * the mapping into a function pointer, and reads XCR0 with inline assembly --
 * none of which Safe C can check.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_jit.h"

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

struct toc_jit {
    void *mem;     /* executable mapping */
    size_t mapsz;  /* rounded map size */
    toc_jit_fn fn;
    toc_allocator alloc;
};

#if defined(TOC_JIT_X86) && (defined(__GNUC__) || defined(__clang__))
static int host_has_avx(void) {
    unsigned a, b, cc, d, eax, edx;
    if (!__get_cpuid(1, &a, &b, &cc, &d)) return 0;
    if (!(cc & (1u << 27)) || !(cc & (1u << 28))) return 0; /* OSXSAVE + AVX */
    __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    return ((eax & 0x6u) == 0x6u) ? 1 : 0; /* XMM+YMM enabled */
}
#else
static int host_has_avx(void) { return 0; }
#endif

toc_result toc_jit_compile(const toc_op_list *ops, int channels,
                           const toc_allocator *a, toc_jit **out) {
#if !defined(TOC_HAVE_MMAP)
    (void)ops; (void)channels; (void)a; (void)out;
    (void)host_has_avx;
    return TOC_ERROR_UNSUPPORTED;
#else
    toc_jit_code c;
    toc_jit *j;
    size_t pgsz = 4096, mapsz;
    void *mem;
    int avx;
    if (!ops || !out || (channels != 3 && channels != 4))
        return TOC_ERROR_INVALID_ARGUMENT;
    if (!a) a = toc_default_allocator();
    *out = NULL;
    memset(&c, 0, sizeof(c));
    c.alloc = *a;

    avx = (channels == 4 && host_has_avx());
    toc_jit_emit(ops, channels, avx,
                 (uint64_t)(uintptr_t)&toc_apply_op_pixel, &c);

    if (c.oom) { toc_free(a, c.buf); return TOC_ERROR_OUT_OF_MEMORY; }

    /* copy into an executable mapping (W^X) */
    mapsz = (c.len + pgsz - 1) & ~(pgsz - 1);
#if !defined(TOC_JIT_X86) && defined(__APPLE__)
    /* Apple Silicon enforces W^X: map MAP_JIT, toggle write-protect per thread,
     * then flush the icache before executing. */
    mem = mmap(NULL, mapsz, PROT_READ | PROT_WRITE | PROT_EXEC,
               MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT, -1, 0);
    if (mem == MAP_FAILED) { toc_free(a, c.buf); return TOC_ERROR_UNSUPPORTED; }
    pthread_jit_write_protect_np(0);
    memcpy(mem, c.buf, c.len);
    pthread_jit_write_protect_np(1);
    sys_icache_invalidate(mem, c.len);
    toc_free(a, c.buf);
#else
    mem = mmap(NULL, mapsz, PROT_READ | PROT_WRITE,
               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) { toc_free(a, c.buf); return TOC_ERROR_UNSUPPORTED; }
    memcpy(mem, c.buf, c.len);
    toc_free(a, c.buf);
    if (mprotect(mem, mapsz, PROT_READ | PROT_EXEC) != 0) {
        munmap(mem, mapsz);
        return TOC_ERROR_UNSUPPORTED;
    }
#if !defined(TOC_JIT_X86)
    __builtin___clear_cache((char *)mem, (char *)mem + c.len);
#endif
#endif
    j = (toc_jit *)toc_malloc(a, sizeof(*j));
    if (!j) { munmap(mem, mapsz); return TOC_ERROR_OUT_OF_MEMORY; }
    j->mem = mem;
    j->mapsz = mapsz;
    j->alloc = *a;
    memcpy(&j->fn, &mem, sizeof(void *)); /* avoid object<->fn ptr warning */
    *out = j;
    return TOC_SUCCESS;
#endif
}

toc_jit_fn toc_jit_func(const toc_jit *j) { return j ? j->fn : NULL; }

void toc_jit_destroy(toc_jit *j) {
    toc_allocator a;
    if (!j) return;
    a = j->alloc;
#if defined(TOC_HAVE_MMAP)
    if (j->mem) munmap(j->mem, j->mapsz);
#endif
    toc_free(&a, j);
}

#else /* other architectures: stub */

#include <stddef.h>
struct toc_jit { int unused; };
toc_result toc_jit_compile(const toc_op_list *ops, int channels,
                           const toc_allocator *a, toc_jit **out) {
    (void)ops; (void)channels; (void)a;
    if (out) *out = NULL;
    return TOC_ERROR_UNSUPPORTED;
}
toc_jit_fn toc_jit_func(const toc_jit *j) { (void)j; return NULL; }
void toc_jit_destroy(toc_jit *j) { (void)j; }

#endif
