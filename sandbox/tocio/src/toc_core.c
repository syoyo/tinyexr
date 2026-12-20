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
#include "toc_safec.h"

/* ============================================================================
 * Default allocator (hosted: malloc/free; freestanding: none -> caller must
 * supply one). The malloc branch is #ifdef'd out so the freestanding gate's
 * symbol scan never sees malloc/free.
 * ========================================================================== */
#ifndef TOC_FREESTANDING
#include <stdlib.h>
#endif
#include "toc_core_trust.h"

const toc_allocator *toc_default_allocator(void) { return &g_default; }

/* Copy s[0..n) into a fresh NUL-terminated allocation (s holds >= n bytes). */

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
    toc_sc_arena_set_alloc(ar, a ? a : toc_default_allocator());
    toc_sc_arena_set_head(ar, NULL);
}

void *_Owned _Nullable toc_arena_alloc(toc_arena *ar, size_t size) {
    toc_arena_block *b = toc_sc_arena_head(ar);
    size_t aligned;
    if (size > SIZE_MAX - 15u) return NULL;
    aligned = (size + 15u) & ~(size_t)15u;
    if (aligned < size) return NULL;
    if (!b || toc_sc_block_used(b) + aligned > toc_sc_block_cap(b)) {
        size_t cap = aligned > TOC_ARENA_MIN ? aligned : TOC_ARENA_MIN;
        size_t total, total2;
        void *_Owned _Nullable __single raw;
        const toc_allocator *aa;
        if (cap < aligned) return NULL;
        if (toc_sc_mul_ovf(1, cap, &total)) return NULL;
        if (cap > SIZE_MAX - sizeof(toc_arena_block)) return NULL;
        total2 = sizeof(toc_arena_block) + cap;
        aa = toc_sc_arena_alloc(ar);
        raw = toc_malloc(aa, total2);
        if (!raw) return NULL;
        b = toc_sc_block_from_raw(raw);
        toc_sc_block_set_next(b, toc_sc_arena_head(ar));
        toc_sc_block_set_used(b, aligned);
        toc_sc_block_set_cap(b, cap);
        toc_sc_arena_set_head(ar, b);
        {
            void *_Owned _Nullable __single res = toc_sc_block_data_at(b, 0);
            (void)_Take(raw);
            return res;
        }
    }
    {
        /* The block's data area follows its header: cap bytes, used of them
         * handed out. */
        size_t off = toc_sc_block_used(b);
        toc_sc_block_set_used(b, off + aligned);
        return toc_sc_block_data_at(b, off);
    }
}

/* Copy s[0..n) into the arena, NUL-terminated (s holds >= n bytes). */

/* Free every arena block: walking and freeing the same list is the audited
 * ownership transfer (each next block is read before its predecessor dies). */
__unsafe static void arena_blocks_free(toc_arena *ar) {
    toc_arena_block *b = ar->head;
    while (b) {
        toc_arena_block *next = b->next;
        toc_sc_free_block(&ar->alloc, b);
        b = next;
    }
}

void toc_arena_free(toc_arena *ar) {
    arena_blocks_free(ar);
    toc_sc_arena_set_head(ar, NULL);
}

/* ============================================================================
 * Op-list builder
 * ========================================================================== */

int toc_op_list_own(toc_op_list *list, float *data) {
    if (toc_sc_op_list_owned_count(list) == toc_sc_op_list_owned_cap(list)) {
        size_t ncap = toc_sc_op_list_owned_cap(list) ? toc_sc_op_list_owned_cap(list) * 2 : 4;
        size_t bytes;
        void *_Owned _Nullable __single n;
        size_t ocount = toc_sc_op_list_owned_count(list);
        if (toc_sc_mul_ovf(ncap, sizeof(float *), &bytes)) return 0;
        n = toc_malloc(&list->alloc, bytes);
        if (!n) return 0;
        if (toc_sc_op_list_owned_ptr(list)) {
            void *__single _Nullable old = toc_sc_op_list_owned_ptr(list);
            memcpy(toc_sc_span_u8_v(n, bytes),
                   toc_sc_span_u8_c(old, ocount * sizeof(float *)),
                   ocount * sizeof(float *));
            toc_sc_free_owned_array(&list->alloc, old);
        }
        toc_sc_op_list_set_owned(list, toc_sc_owned_from_raw(n));
        (void)_Take(n);
        toc_sc_op_list_set_owned_cap(list, (uint32_t)ncap);
    }
    {
        size_t ocount = toc_sc_op_list_owned_count(list);
        toc_sc_op_list_owned_set(list, ocount, data);
        toc_sc_op_list_set_owned_count(list, ocount + 1);
    }
    return 1;
}

void toc_op_list_free(toc_op_list *list) {
    const toc_allocator *a;
    size_t i;
    toc_allocator alloc;
    if (!list) return;
    a = toc_sc_op_list_alloc(list);
    alloc = *a;
    a = &alloc;
    {
        size_t ocount = toc_sc_op_list_owned_count(list);
        for (i = 0; i < ocount; ++i)
            toc_sc_free_floats(a, toc_sc_op_list_owned_at(list, i));
    }
    toc_sc_free_owned_array(a, toc_sc_op_list_owned_ptr(list));
    toc_sc_free_ops_array(a, toc_sc_op_list_ops_ptr(list));
    toc_sc_op_list_zero(list);
    toc_sc_free_op_list(&alloc, list);
}
