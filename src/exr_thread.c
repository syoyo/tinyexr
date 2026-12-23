/*
 * TinyEXR - optional worker pool public entry points.
 *
 * Gated by EXR_USE_THREADS (default off). The platform worker pool and wait
 * queue live in the plain-C exr_thread_platform.c; this checked unit keeps the
 * process-global worker count and forwards the public API.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_contracts.h"

/* Process-global worker count (always present; >1 only matters with threads). */
/* Safe C rejects mutable globals; _Atomic makes the setter/getter race-free. */
static _Atomic int g_num_threads = 1;

void exr_set_num_threads(int n) {
    g_num_threads = (n < 1) ? 1 : n;
    if (n <= 1) exr_threads_pool_release();
}
int exr_get_num_threads(void) { return g_num_threads; }

void exr_parallel_for(int nthreads, int njobs, exr_par_fn fn, void *ctx) {
    exr_threads_parallel_for_impl(nthreads, njobs, fn, ctx, NULL);
}

void exr_parallel_caller(int nthreads, exr_par_fn worker, exr_caller_fn caller,
                          void *ctx) {
    if (nthreads < 1) nthreads = 1;
    if (nthreads > 64) nthreads = 64;
    exr_threads_parallel_for_impl(nthreads, nthreads, worker, ctx, caller);
}

void exr_thread_yield(void) { exr_threads_yield(); }

exr_wait_queue *_Nullable exr_wait_queue_create(const exr_allocator *a) {
    return exr_threads_wq_create(a);
}
void exr_wait_queue_free(const exr_allocator *a, exr_wait_queue *q) {
    exr_threads_wq_free(a, q);
}
void exr_wait_queue_lock(exr_wait_queue *q) { exr_threads_wq_lock(q); }
void exr_wait_queue_unlock(exr_wait_queue *q) { exr_threads_wq_unlock(q); }
void exr_wait_queue_wait(exr_wait_queue *q) { exr_threads_wq_wait(q); }
void exr_wait_queue_notify(exr_wait_queue *q) { exr_threads_wq_notify(q); }
