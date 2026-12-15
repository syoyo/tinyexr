/*
 * TinyEXR - the slot holding the persistent thread pool (exr_thread.c).
 *
 * Plain C11, outside the Safe C ratchet: strict Safe C rejects a variable
 * shared by the whole program that holds a pointer, and the pool is reached
 * through exactly one. The pool is allocated once and never freed (see
 * par_pool in exr_thread.c), so the pointer handed out stays valid. The slot
 * stores it as void *; only exr_thread.c knows its type.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_internal.h"

#if defined(EXR_USE_THREADS) && !defined(__APPLE__)
#include <stdatomic.h>

static _Atomic(void *) exr_thread_pool_slot;

void *exr_thread_pool_load(void) { return atomic_load(&exr_thread_pool_slot); }

void *exr_thread_pool_publish(void *pool) {
    void *expected = NULL;
    if (atomic_compare_exchange_strong(&exr_thread_pool_slot, &expected, pool))
        return pool;
    return expected; /* another thread published first */
}

void exr_thread_pool_forget(void) { atomic_store(&exr_thread_pool_slot, NULL); }
#else
typedef int exr_thread_pool_slot_unused; /* no pool in this build */
#endif
