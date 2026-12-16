/*
 * tocio - allocator trust primitives.
 *
 * The allocator interface is caller-supplied function pointers over
 * void*: calling them (a->alloc/a->free) and the libc default
 * allocator have no Safe C ownership contract. These definitions are
 * the audited boundary; callers see the contracts in toc_contracts.h.
 * Included only by toc_core.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_CORE_TRUST_H
#define TOCIO_CORE_TRUST_H

#include "../../../src/safec.h"
#include <string.h>
#include <stdlib.h>

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

#ifndef TOC_FREESTANDING
__unsafe static inline void *_Nullable toc_sys_alloc(void *user, size_t size) {
    (void)user;
    return malloc(size ? size : 1);
}
__unsafe static inline void toc_sys_free(void *user, void *ptr) {
    (void)user;
    free(ptr);
}
static const toc_allocator g_default = {NULL, toc_sys_alloc, toc_sys_free};
#else
static const toc_allocator g_default = {NULL, NULL, NULL};
#endif

__unsafe char *_Owned _Nullable toc_arena_strndup(toc_arena *ar, const char *s, size_t n) {
    void *__single raw;
    if (n == SIZE_MAX) return NULL;
    raw = toc_arena_alloc(ar, n + 1);
    if (!raw) return NULL;
    __unsafe {
        char *p = __unsafe_forge_bidi_indexable(char *, raw, n + 1);
        memcpy(p, __unsafe_forge_bidi_indexable(const char *, s, n), n);
        p[n] = 0;
    }
    return (char *)raw;
}
__unsafe void *_Owned _Nullable toc_malloc(const toc_allocator *a, size_t size) {
    if (!a) a = &g_default;
    if (!a->alloc) return NULL;
    return a->alloc(a->user, size ? size : 1);
}
__unsafe void *_Nullable toc_calloc(const toc_allocator *a, size_t count, size_t size) {
    size_t total;
    void *__single p;
    if (toc_mul_ovf(count, size, &total)) return NULL;
    if (!total) total = 1;
    p = toc_malloc(a, total);
    if (p) {
        __unsafe { memset(__unsafe_forge_bidi_indexable(char *, p, total), 0, total); }
    }
    return p;
}
__unsafe void toc_free(const toc_allocator *a, void *_Owned _Nullable ptr) {
    if (!a) a = &g_default;
    if (ptr && a->free) a->free(a->user, ptr);
}
__unsafe char *_Nullable toc_strndup(const toc_allocator *a, const char *s, size_t n) {
    void *__single raw;
    if (n == SIZE_MAX) return NULL;
    raw = toc_malloc(a, n + 1);
    if (!raw) return NULL;
    __unsafe {
        char *p = __unsafe_forge_bidi_indexable(char *, raw, n + 1);
        memcpy(p, __unsafe_forge_bidi_indexable(const char *, s, n), n);
        p[n] = 0;
    }
    return (char *)raw;
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

__unsafe toc_op *_Nullable toc_op_list_push(toc_op_list *list, toc_op_kind kind) {
    /* Bound the flattened list so exponential transform expansion fails. */
    if (list->count >= TOC_MAX_OPS) return NULL;
    if (list->count == list->cap) {
        size_t ncap;
        size_t bytes;
        if (list->cap > SIZE_MAX / 2) return NULL;
        ncap = list->cap ? list->cap * 2 : 8;
        void *__single n;
        if (toc_mul_ovf(ncap, sizeof(toc_op), &bytes)) return NULL;
        n = toc_malloc(&list->alloc, bytes);
        if (!n) return NULL;
        if (list->ops) {
            __unsafe {
                memcpy(__unsafe_forge_bidi_indexable(char *, n, bytes),
                       __unsafe_forge_bidi_indexable(const char *, (const void *)list->ops,
                                                     list->count * sizeof(toc_op)),
                       list->count * sizeof(toc_op));
            }
            toc_free(&list->alloc, (void *)list->ops);
        }
        __unsafe { list->ops = (toc_op *)n; }
        list->cap = ncap;
    }
    __unsafe {
        toc_op *ops = __unsafe_forge_bidi_indexable(toc_op *, list->ops,
                                                    list->cap * sizeof(toc_op));
        toc_op *op = &ops[list->count++];
        memset(op, 0, sizeof(*op));
        op->kind = kind;
        return op;
    }
}

#endif /* TOCIO_CORE_TRUST_H */
