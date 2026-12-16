/*
 * TinyEXR - core allocator trust primitives.
 *
 * The allocator interface is caller-supplied function pointers over
 * void*: calling them (a->alloc/a->free) and the libc default
 * allocator have no Safe C ownership contract. These definitions are
 * the audited boundary; callers see the contracts in exr_contracts.h.
 * Included only by exr_core.c, after <stdlib.h> (hosted) and the
 * core_bytes/core_str_bytes views are declared.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_CORE_TRUST_H
#define EXR_CORE_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

static uint8_t *__counted_by(n) core_bytes(void *p, size_t n);
static const uint8_t *__counted_by(n) core_str_bytes(const char *s, size_t n);

#ifndef EXR_FREESTANDING
__unsafe static void *_Nullable default_alloc(void *user, size_t size) {
    (void)user;
    return malloc(size);
}
__unsafe static void default_free(void *user, void *ptr) {
    (void)user;
    free(ptr);
}
#endif

__unsafe int exr_allocator_valid(const exr_allocator *a) {
    return a && a->alloc && a->free;
}

__unsafe void *_Owned _Nullable exr_malloc(const exr_allocator *a, size_t size) {
    if (!a || !a->alloc) return NULL;
    if (size == 0) size = 1;
    return a->alloc(a->user, size);
}

/* Zeroing a large block is mostly page faults: spread it over the workers. */
#define CORE_ZERO_PIECE ((size_t)1u << 20)
#define CORE_ZERO_PARALLEL_MIN (4u * CORE_ZERO_PIECE)

typedef struct {
    uint8_t *_Unchecked p;
    size_t total;
} core_zero_ctx;

__unsafe static void core_zero_job(void *vc, int i) {
    const core_zero_ctx *c = (const core_zero_ctx *)vc;
    size_t off = (size_t)i * CORE_ZERO_PIECE, n = c->total - off;
    memset(core_bytes(c->p, c->total) + off, 0,
           n < CORE_ZERO_PIECE ? n : CORE_ZERO_PIECE);
}

__unsafe void *_Owned _Nullable exr_calloc(const exr_allocator *a, size_t count, size_t size) {
    size_t total;
    void *__single p;
    if (!a || !a->alloc) return NULL;
    if (exr_sc_mul_ovf(count, size, &total)) return NULL;
    if (total == 0) total = 1;
#ifndef EXR_FREESTANDING
    /* calloc leaves fresh pages untouched, so a large output is faulted in by
     * the workers that fill it instead of zeroed serially here. */
    if (a->alloc == default_alloc) return calloc(total, 1);
#endif
    p = a->alloc(a->user, total);
    if (!p) return p;
    if (total >= CORE_ZERO_PARALLEL_MIN && exr_get_num_threads() > 1 &&
        total / CORE_ZERO_PIECE < INT_MAX) {
        core_zero_ctx c;
        c.p = core_bytes(p, total);
        c.total = total;
        exr_parallel_for(exr_get_num_threads(),
                         (int)((total - 1u) / CORE_ZERO_PIECE) + 1, core_zero_job,
                         &c);
    } else {
        memset(core_bytes(p, total), 0, total);
    }
    return p;
}

__unsafe void exr_free(const exr_allocator *a, void *_Owned _Nullable ptr) {
    if (a && a->free && ptr) a->free(a->user, ptr);
}

__unsafe char *_Nullable exr_strdup(const exr_allocator *a, const char *s) {
    size_t n;
    char *__single p;
    if (!a || !a->alloc) return NULL;
    if (!s) s = "";
    n = exr_strlen(s) + 1;
    p = (char *)a->alloc(a->user, n);
    if (p) memcpy(core_bytes(p, n), core_str_bytes(s, n), n);
    return p;
}

#endif /* EXR_CORE_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
