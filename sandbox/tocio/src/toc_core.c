/*
 * tocio - allocator helpers, bump arena, op-list builder, result strings.
 *
 * Strict Safe C trust base (like src/exr_core.c): the allocation and
 * lifetime functions here hand out and take back raw allocator memory, so
 * they are __unsafe, and each forged span is the size of the allocation the
 * function itself made or was given.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "../../../src/safec.h"
#include "toc_internal.h"

/* ============================================================================
 * Default allocator (hosted: malloc/free; freestanding: none -> caller must
 * supply one). The malloc branch is #ifdef'd out so the freestanding gate's
 * symbol scan never sees malloc/free.
 * ========================================================================== */
#ifndef TOC_FREESTANDING
#include <stdlib.h>
__unsafe static void *_Nullable toc_sys_alloc(void *user, size_t size) {
    (void)user;
    return malloc(size ? size : 1);
}
__unsafe static void toc_sys_free(void *user, void *ptr) {
    (void)user;
    free(ptr);
}
static const toc_allocator g_default = {NULL, toc_sys_alloc, toc_sys_free};
#else
static const toc_allocator g_default = {NULL, NULL, NULL};
#endif

const toc_allocator *toc_default_allocator(void) { return &g_default; }

__unsafe void *_Nullable toc_malloc(const toc_allocator *a, size_t size) {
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
__unsafe void toc_free(const toc_allocator *a, void *ptr) {
    if (!a) a = &g_default;
    if (ptr && a->free) a->free(a->user, ptr);
}
/* Copy s[0..n) into a fresh NUL-terminated allocation (s holds >= n bytes). */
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

const char *toc_result_string(toc_result r) {
    switch (r) {
        case TOC_SUCCESS: return "success";
        case TOC_ERROR_INVALID_ARGUMENT: return "invalid argument";
        case TOC_ERROR_PARSE: return "parse error";
        case TOC_ERROR_UNSUPPORTED: return "unsupported feature";
        case TOC_ERROR_OUT_OF_MEMORY: return "out of memory";
        case TOC_ERROR_IO: return "I/O error";
        case TOC_ERROR_NOT_FOUND: return "not found";
        case TOC_ERROR_NONINVERTIBLE: return "non-invertible transform";
    }
    return "unknown error";
}

/* ============================================================================
 * Bump arena
 * ========================================================================== */
#define TOC_ARENA_MIN 8192u

void toc_arena_init(toc_arena *ar, const toc_allocator *a) {
    ar->alloc = a ? *a : g_default;
    ar->head = NULL;
}

__unsafe void *_Nullable toc_arena_alloc(toc_arena *ar, size_t size) {
    toc_arena_block *b = ar->head;
    size_t aligned;
    if (size > SIZE_MAX - 15u) return NULL;
    aligned = (size + 15u) & ~(size_t)15u;
    if (aligned < size) return NULL;
    if (!b || b->used + aligned > b->cap) {
        size_t cap = aligned > TOC_ARENA_MIN ? aligned : TOC_ARENA_MIN;
        size_t total, total2;
        if (cap < aligned) return NULL;
        if (toc_mul_ovf(1, cap, &total)) return NULL;
        if (cap > SIZE_MAX - sizeof(toc_arena_block)) return NULL;
        total2 = sizeof(toc_arena_block) + cap;
        {
            void *__single raw = toc_malloc(&ar->alloc, total2);
            if (!raw) return NULL;
            __unsafe { b = (toc_arena_block *)raw; }
        }
        b->next = ar->head;
        b->used = 0;
        b->cap = cap;
        ar->head = b;
    }
    {
        /* The block's data area follows its header: cap bytes, used of them
         * handed out. */
        size_t off = b->used;
        b->used += aligned;
        __unsafe {
            char *data = __unsafe_forge_bidi_indexable(char *, (void *)(b + 1), b->cap);
            return (void *)(data + off);
        }
    }
}

/* Copy s[0..n) into the arena, NUL-terminated (s holds >= n bytes). */
__unsafe char *_Nullable toc_arena_strndup(toc_arena *ar, const char *s, size_t n) {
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

__unsafe void toc_arena_free(toc_arena *ar) {
    toc_arena_block *b = ar->head;
    while (b) {
        toc_arena_block *next = b->next;
        toc_free(&ar->alloc, (void *)b);
        b = next;
    }
    ar->head = NULL;
}

/* ============================================================================
 * Op-list builder
 * ========================================================================== */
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

__unsafe int toc_op_list_own(toc_op_list *list, float *data) {
    if (list->owned_count == list->owned_cap) {
        size_t ncap = list->owned_cap ? list->owned_cap * 2 : 4;
        size_t bytes;
        void *__single n;
        if (toc_mul_ovf(ncap, sizeof(float *), &bytes)) return 0;
        n = toc_malloc(&list->alloc, bytes);
        if (!n) return 0;
        if (list->owned) {
            __unsafe {
                memcpy(__unsafe_forge_bidi_indexable(char *, n, bytes),
                       __unsafe_forge_bidi_indexable(const char *, (const void *)list->owned,
                                                     list->owned_count * sizeof(float *)),
                       list->owned_count * sizeof(float *));
            }
            toc_free(&list->alloc, (void *)list->owned);
        }
        __unsafe { list->owned = (float **)n; }
        list->owned_cap = ncap;
    }
    __unsafe {
        float *__single *owned = __unsafe_forge_bidi_indexable(
            float *__single *, list->owned, list->owned_cap * sizeof(float *));
        owned[list->owned_count++] = data;
    }
    return 1;
}

__unsafe void toc_op_list_free(toc_op_list *list) {
    const toc_allocator *a;
    size_t i;
    if (!list) return;
    a = &list->alloc;
    __unsafe {
        float *__single *owned = __unsafe_forge_bidi_indexable(
            float *__single *, list->owned, list->owned_count * sizeof(float *));
        for (i = 0; i < list->owned_count; ++i) toc_free(a, (void *)owned[i]);
    }
    toc_free(a, (void *)list->owned);
    toc_free(a, (void *)list->ops);
    {
        toc_allocator alloc = list->alloc;
        __unsafe {
            memset(__unsafe_forge_bidi_indexable(char *, (void *)list, sizeof(*list)), 0,
                   sizeof(*list));
        }
        toc_free(&alloc, (void *)list);
    }
}
