/*
 * TinyEXR - C11 threads backend trust wrappers.
 *
 * <threads.h> operations have no Safe C ownership contract; these
 * one-call wrappers are the audited boundary (the pthread backend's
 * equivalents are checked with __unsafe blocks in exr_thread.c).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_THREAD_C11_TRUST_H
#define EXR_THREAD_C11_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe static inline int exr_mutex_init(exr_mutex_t *m) { return mtx_init(m, mtx_plain) == thrd_success; }
__unsafe static inline void exr_mutex_lock(exr_mutex_t *m) { (void)mtx_lock(m); }
__unsafe static inline void exr_mutex_unlock(exr_mutex_t *m) { (void)mtx_unlock(m); }
__unsafe static inline void exr_mutex_destroy(exr_mutex_t *m) { mtx_destroy(m); }
__unsafe static inline int exr_cond_init(exr_cond_t *c) { return cnd_init(c) == thrd_success; }
__unsafe static inline void exr_cond_wait(exr_cond_t *c, exr_mutex_t *m) { (void)cnd_wait(c, m); }
__unsafe static inline void exr_cond_signal(exr_cond_t *c) { (void)cnd_signal(c); }
__unsafe static inline void exr_cond_broadcast(exr_cond_t *c) { (void)cnd_broadcast(c); }
__unsafe static inline void exr_cond_destroy(exr_cond_t *c) { cnd_destroy(c); }
__unsafe static inline int exr_thread_create(exr_thread_t *t, exr_thread_ret (*fn)(void *),
                             void *arg) {
    return thrd_create(t, (thrd_start_t)fn, arg) == thrd_success;
}
__unsafe static inline void exr_thread_join(exr_thread_t t) { (void)thrd_join(t, NULL); }

#endif /* EXR_THREAD_C11_TRUST_H */

#ifdef EXR_THREAD_C11_WQ
#ifndef EXR_THREAD_C11_WQ_H
#define EXR_THREAD_C11_WQ_H

__unsafe static inline exr_wait_queue *_Nullable exr_wait_queue_create(const exr_allocator *a) {
    exr_wait_queue *q = (exr_wait_queue *)exr_malloc(a, sizeof(*q));
    if (!q) return NULL;
    if (mtx_init(&q->mutex, mtx_plain) != thrd_success) { exr_free(a, q); return NULL; }
    if (cnd_init(&q->changed) != thrd_success) {
        mtx_destroy(&q->mutex); exr_free(a, q); return NULL;
    }
    return q;
}
__unsafe static inline void exr_wait_queue_free(const exr_allocator *a, exr_wait_queue *q) {
    if (!q) return;
    cnd_destroy(&q->changed); mtx_destroy(&q->mutex); exr_free(a, q);
}
__unsafe static inline void exr_wait_queue_lock(exr_wait_queue *q) { if (q) (void)mtx_lock(&q->mutex); }
__unsafe static inline void exr_wait_queue_unlock(exr_wait_queue *q) { if (q) (void)mtx_unlock(&q->mutex); }
__unsafe static inline void exr_wait_queue_wait(exr_wait_queue *q) { if (q) (void)cnd_wait(&q->changed, &q->mutex); }
__unsafe static inline void exr_wait_queue_notify(exr_wait_queue *q) { if (q) (void)cnd_broadcast(&q->changed); }

#endif /* EXR_THREAD_C11_WQ_H */
#endif /* EXR_THREAD_C11_WQ */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
