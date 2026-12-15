/*
 * TinyEXR - pthread backend trust wrappers.
 *
 * pthread calls have no Safe C ownership contract for init/destroy
 * storage; these one-call wrappers are the audited boundary.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_THREAD_PTHREAD_TRUST_H
#define EXR_THREAD_PTHREAD_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe static inline int exr_mutex_init(exr_mutex_t *m) { return pthread_mutex_init(m, NULL) == 0; }
static inline void exr_mutex_lock(exr_mutex_t *m) { __unsafe { (void)pthread_mutex_lock(m); } }
static inline void exr_mutex_unlock(exr_mutex_t *m) { __unsafe { (void)pthread_mutex_unlock(m); } }
__unsafe static inline void exr_mutex_destroy(exr_mutex_t *m) { (void)pthread_mutex_destroy(m); }
__unsafe static inline int exr_cond_init(exr_cond_t *c) { return pthread_cond_init(c, NULL) == 0; }
__unsafe static inline void exr_cond_wait(exr_cond_t *c, exr_mutex_t *m) { (void)pthread_cond_wait(c, m); }
__unsafe static inline void exr_cond_signal(exr_cond_t *c) { (void)pthread_cond_signal(c); }
__unsafe static inline void exr_cond_broadcast(exr_cond_t *c) { (void)pthread_cond_broadcast(c); }
__unsafe static inline void exr_cond_destroy(exr_cond_t *c) { (void)pthread_cond_destroy(c); }
__unsafe static inline int exr_thread_create(exr_thread_t *t, exr_thread_ret (*fn)(void *),
                             void *arg) {
    return pthread_create(t, NULL, fn, arg) == 0;
}
__unsafe static inline void exr_thread_join(exr_thread_t t) { (void)pthread_join(t, NULL); }

#endif /* EXR_THREAD_PTHREAD_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
