/*
 * TinyEXR texcomp - CPU extended feature register read (XGETBV).
 *
 * This is a platform primitive with no pointer arguments. It is plain C
 * because Safe C 0.5.25 has no rule for the xsave intrinsic and rejects
 * inline assembly outside an unchecked region. It stays outside the strict
 * ratchet, like the other *_api.c forwarders.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdatomic.h>

#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif

unsigned long long tc_xgetbv0_raw(void) {
#if defined(_MSC_VER)
#if defined(_M_X64) || defined(_M_IX86)
    return _xgetbv(0);
#else
    return 0;
#endif
#elif defined(__x86_64__) || defined(__i386__)
    unsigned int eax, edx;
    __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    return ((unsigned long long)edx << 32) | eax;
#else
    return 0;
#endif
}

struct tc_astc_encode_context;
struct tc_astc_options;

typedef int (*tc_astc_band_fn_local)(struct tc_astc_encode_context *ctx,
    const uint8_t *rgba, uint32_t width, uint32_t height, size_t stride,
    const struct tc_astc_options *opt, uint8_t *out, size_t out_size,
    uint32_t brow_begin, uint32_t brow_end);

#if !defined(__STDC_NO_THREADS__) && !defined(TC_NO_THREADS) && !defined(_WIN32)
#include <threads.h>
#define TC_PLATFORM_HAVE_THREADS 1
#endif

typedef struct tc_band_job {
    struct tc_astc_encode_context *ctx;
    const uint8_t *rgba;
    uint32_t width, height;
    size_t stride;
    const struct tc_astc_options *opt;
    uint8_t *out;
    size_t out_size;
    uint32_t brow_begin, brow_end;
    tc_astc_band_fn_local fn;
    int result;
} tc_band_job;

#ifdef TC_PLATFORM_HAVE_THREADS
static int tc_band_entry(void *arg) {
    tc_band_job *j = (tc_band_job *)arg;
    j->result = j->fn(j->ctx, j->rgba, j->width, j->height, j->stride,
                      j->opt, j->out, j->out_size, j->brow_begin, j->brow_end);
    return 0;
}
#endif

int tc_astc_run_bands(struct tc_astc_encode_context *ctxs, size_t ctx_bytes,
                      const uint8_t *rgba, uint32_t width, uint32_t height,
                      size_t stride, const struct tc_astc_options *opt,
                      uint8_t *out, size_t out_size, uint32_t blocks_y,
                      uint32_t nthreads, tc_astc_band_fn_local fn) {
    tc_band_job jobs[64];
    uint32_t t, row = 0, base, rem;
    int tr = 0;
    if (nthreads > 64u) nthreads = 64u;
    if (nthreads == 0u) return 0;
    base = blocks_y / nthreads;
    rem = blocks_y % nthreads;
    for (t = 0; t < nthreads; ++t) {
        uint32_t rows = base + (t < rem ? 1u : 0u);
        jobs[t].ctx = (struct tc_astc_encode_context *)
            ((char *)ctxs + (size_t)t * ctx_bytes);
        jobs[t].rgba = rgba;
        jobs[t].width = width;
        jobs[t].height = height;
        jobs[t].stride = stride;
        jobs[t].opt = opt;
        jobs[t].out = out;
        jobs[t].out_size = out_size;
        jobs[t].brow_begin = row;
        jobs[t].brow_end = row + rows;
        jobs[t].fn = fn;
        jobs[t].result = 0;
        row += rows;
    }
#ifdef TC_PLATFORM_HAVE_THREADS
    {
        thrd_t tids[64];
        uint32_t spawned = 0;
        for (t = 1; t < nthreads; ++t) {
            if (thrd_create(&tids[t], tc_band_entry, &jobs[t]) != thrd_success)
                break;
            ++spawned;
        }
        tc_band_entry(&jobs[0]);
        for (t = spawned + 1u; t < nthreads; ++t)
            tc_band_entry(&jobs[t]);
        for (t = 1; t <= spawned; ++t) {
            int rr;
            thrd_join(tids[t], &rr);
        }
    }
#else
    for (t = 0; t < nthreads; ++t) tc_band_entry(&jobs[t]);
#endif
    for (t = 0; t < nthreads; ++t) {
        if (jobs[t].result != 0) tr = jobs[t].result;
    }
    return tr;
}

struct tc_astc_encode_context;
typedef void (*tc_astc_hdr_ctx_init_fn_local)(struct tc_astc_encode_context *ctx);

struct tc_astc_encode_context *tc_astc_hdr_ctx_get(
    size_t ctx_bytes, tc_astc_hdr_ctx_init_fn_local init) {
    static _Atomic(void *) p = NULL;
    static _Atomic int lock = 0;
    void *v = atomic_load_explicit(&p, memory_order_acquire);
    if (!v) {
        while (atomic_exchange_explicit(&lock, 1, memory_order_acquire)) {
        }
        v = atomic_load_explicit(&p, memory_order_relaxed);
        if (!v) {
            v = calloc(1, ctx_bytes);
            if (v) {
                init((struct tc_astc_encode_context *)v);
                atomic_store_explicit(&p, v, memory_order_release);
            }
        }
        atomic_store_explicit(&lock, 0, memory_order_release);
    }
    return (struct tc_astc_encode_context *)v;
}

/* Safe C type-identity tokens for the annotated declarations in
 * texcomp_astc_trust.h / texcomp_astc_hdr_trust.h: safecc-compiled callers
 * reference these weak objects for plain-C definitions. Update the hashes if
 * a signature changes (the linker reports the new name). */
__attribute__((weak)) char tc_sc_shim_run_bands
    __asm__("__safec_type_differs_or_defined_without_safe_c.tc_astc_run_bands.B61474BF0B878D44");
__attribute__((weak)) char tc_sc_shim_run_bands_ctx
    __asm__("__safec_type_differs_or_defined_without_safe_c.tc_astc_run_bands.struct.tc_astc_encode_context.570299C81458C679");
__attribute__((weak)) char tc_sc_shim_hdr_ctx_get
    __asm__("__safec_type_differs_or_defined_without_safe_c.tc_astc_hdr_ctx_get.8795360D5CB312C1");
__attribute__((weak)) char tc_sc_shim_hdr_ctx_get_ctx
    __asm__("__safec_type_differs_or_defined_without_safe_c.tc_astc_hdr_ctx_get.struct.tc_astc_encode_context.570299C81458C679");
