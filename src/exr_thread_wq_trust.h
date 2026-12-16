/*
 * TinyEXR - wait-queue trust helpers (pthread and C11 backends).
 *
 * Queue creation/destruction initializes caller storage through the
 * backend primitives, which have no Safe C ownership contract.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_THREAD_WQ_TRUST_H
#define EXR_THREAD_WQ_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

#if defined(EXR_THREADS_PTHREAD)
__unsafe static inline exr_wait_queue *_Nullable wq_trust_create(const exr_allocator *a) {
    exr_wait_queue *q = (exr_wait_queue *)exr_malloc(a, sizeof(*q));
    if (!q) return NULL;
    if (pthread_mutex_init(&q->mutex, NULL)) { exr_free(a, q); return NULL; }
    if (pthread_cond_init(&q->changed, NULL)) {
        pthread_mutex_destroy(&q->mutex); exr_free(a, q); return NULL;
    }
    return q;
}
__unsafe static inline void wq_trust_free(const exr_allocator *a, exr_wait_queue *q) {
    if (!q) return;
    pthread_cond_destroy(&q->changed); pthread_mutex_destroy(&q->mutex); exr_free(a, q);
}
/* macOS stdio/pthread headers model mutex lock/unlock ownership in
 * Safe C 0.4.6, so no __unsafe block is needed there; on Linux glibc
 * they are unmodelled in 0.5.x and the audited blocks are required. */
#if defined(__APPLE__)
static inline void wq_trust_lock(exr_wait_queue *q) { if (q) (void)pthread_mutex_lock(&q->mutex); }
static inline void wq_trust_unlock(exr_wait_queue *q) { if (q) (void)pthread_mutex_unlock(&q->mutex); }
#else
static inline void wq_trust_lock(exr_wait_queue *q) { if (q) { __unsafe { (void)pthread_mutex_lock(&q->mutex); } } }
static inline void wq_trust_unlock(exr_wait_queue *q) { if (q) { __unsafe { (void)pthread_mutex_unlock(&q->mutex); } } }
#endif
__unsafe static inline void wq_trust_wait(exr_wait_queue *q) { if (q) (void)pthread_cond_wait(&q->changed, &q->mutex); }
__unsafe static inline void wq_trust_notify(exr_wait_queue *q) { if (q) (void)pthread_cond_broadcast(&q->changed); }
#else
__unsafe static inline exr_wait_queue *_Nullable wq_trust_create(const exr_allocator *a) {
    exr_wait_queue *q = (exr_wait_queue *)exr_malloc(a, sizeof(*q));
    if (!q) return NULL;
    if (mtx_init(&q->mutex, mtx_plain) != thrd_success) { exr_free(a, q); return NULL; }
    if (cnd_init(&q->changed) != thrd_success) {
        mtx_destroy(&q->mutex); exr_free(a, q); return NULL;
    }
    return q;
}
__unsafe static inline void wq_trust_free(const exr_allocator *a, exr_wait_queue *q) {
    if (!q) return;
    cnd_destroy(&q->changed); mtx_destroy(&q->mutex); exr_free(a, q);
}
__unsafe static inline void wq_trust_lock(exr_wait_queue *q) { if (q) (void)mtx_lock(&q->mutex); }
__unsafe static inline void wq_trust_unlock(exr_wait_queue *q) { if (q) (void)mtx_unlock(&q->mutex); }
__unsafe static inline void wq_trust_wait(exr_wait_queue *q) { if (q) (void)cnd_wait(&q->changed, &q->mutex); }
__unsafe static inline void wq_trust_notify(exr_wait_queue *q) { if (q) (void)cnd_broadcast(&q->changed); }
#endif

#endif /* EXR_THREAD_WQ_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
