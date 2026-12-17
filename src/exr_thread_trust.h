/*
 * TinyEXR - thread pool trust helpers.
 *
 * The pool casts void* worker arguments, allocates its singleton with
 * libc calloc, and publishes it through the plain slot helpers; the
 * job loop itself (par_work) is checked in exr_thread.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_THREAD_TRUST_H
#define EXR_THREAD_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

static void pool_forked(void);

/* exr_thread_ret is void * under pthreads (NULL is the OK return) and int
 * under C11 threads, so only the pointer form takes _Nullable. */
#if defined(EXR_THREADS_PTHREAD)
#define EXR_TRUST_RET_NULLABLE _Nullable
#else
#define EXR_TRUST_RET_NULLABLE
#endif

__unsafe static inline exr_thread_ret EXR_TRUST_RET_NULLABLE par_worker(void *arg) {
    par_state *_Nullable st;
    __unsafe { st = __unsafe_forge_single(par_state *, arg); }
    if (!st) return EXR_THREAD_RET_OK;
    par_work(st);
    return EXR_THREAD_RET_OK;
}

/* The thread entry point receives the pool through void *: the one audited
 * cast, kept in a whole-__unsafe function of its own. */
__unsafe static inline par_pool *pool_from_arg(void *arg) { return (par_pool *)arg; }

static inline exr_thread_ret EXR_TRUST_RET_NULLABLE pool_worker(void *arg) {
    par_pool *pool = pool_from_arg(arg);
    unsigned long seen = 0;
    exr_mutex_lock(&pool->lock);
    for (;;) {
        par_state *_Unchecked _Nullable st;
        while (!pool->quit && (pool->wanted == 0 || pool->call == seen))
            exr_cond_wait(&pool->work, &pool->lock);
        if (pool->quit) break;
        seen = pool->call;
        st = pool->st;
        pool->wanted--;
        pool->active++;
        exr_mutex_unlock(&pool->lock);
        if (st) { __unsafe { par_work(st); } }
        exr_mutex_lock(&pool->lock);
        if (--pool->active == 0) exr_cond_signal(&pool->done);
    }
    exr_mutex_unlock(&pool->lock);
    return EXR_THREAD_RET_OK;
}

__unsafe static inline par_pool *_Nullable pool_get(void) {
    par_pool *pool = (par_pool *)exr_thread_pool_load();
    void *__single winner;
    if (pool) return pool;
    pool = (par_pool *)calloc(1, sizeof(*pool));
    if (!pool) return NULL;
    if (!exr_mutex_init(&pool->lock)) { free(pool); return NULL; }
    if (!exr_cond_init(&pool->work)) {
        exr_mutex_destroy(&pool->lock);
        free(pool);
        return NULL;
    }
    if (!exr_cond_init(&pool->done)) {
        exr_cond_destroy(&pool->work);
        exr_mutex_destroy(&pool->lock);
        free(pool);
        return NULL;
    }
    winner = exr_thread_pool_publish(pool);
    if (winner != pool) { /* another thread published first */
        exr_cond_destroy(&pool->done);
        exr_cond_destroy(&pool->work);
        exr_mutex_destroy(&pool->lock);
        free(pool);
        return (par_pool *)winner;
    }
#if defined(__unix__)
    (void)pthread_atfork(NULL, NULL, pool_forked);
#endif
    return pool;
}

__unsafe static inline int pool_run(par_state *st, int helpers) {
    par_pool *pool = pool_get();
    int i;
    if (!pool) return 0;
    exr_mutex_lock(&pool->lock);
    if (pool->busy) {
        exr_mutex_unlock(&pool->lock);
        return 0;
    }
    pool->busy = 1;
    /* If a start fails we simply have fewer helpers. */
    while (pool->count < helpers &&
           exr_thread_create(&pool->threads[pool->count], pool_worker, pool))
        pool->count++;
    pool->st = st;
    pool->call++;
    pool->wanted = helpers < pool->count ? helpers : pool->count;
    for (i = 0; i < pool->wanted; ++i) exr_cond_signal(&pool->work);
    exr_mutex_unlock(&pool->lock);

    par_work(st); /* calling thread participates */

    exr_mutex_lock(&pool->lock);
    pool->wanted = 0; /* the jobs are all claimed: late wakers stay out */
    while (pool->active > 0) exr_cond_wait(&pool->done, &pool->lock);
    pool->st = NULL;
    pool->busy = 0;
    exr_mutex_unlock(&pool->lock);
    return 1;
}

__unsafe static inline void pool_release(void) {
    par_pool *pool = (par_pool *)exr_thread_pool_load();
    int i, count;
    if (!pool) return;
    exr_mutex_lock(&pool->lock);
    if (pool->busy) {
        exr_mutex_unlock(&pool->lock);
        return;
    }
    pool->busy = 1;
    pool->quit = 1;
    count = pool->count;
    exr_cond_broadcast(&pool->work);
    exr_mutex_unlock(&pool->lock);
    for (i = 0; i < count; ++i) exr_thread_join(pool->threads[i]);
    exr_mutex_lock(&pool->lock);
    pool->count = 0;
    pool->quit = 0;
    pool->busy = 0;
    exr_mutex_unlock(&pool->lock);
}

__unsafe static inline int par_spawn(exr_thread_t *thread, par_state *st) {
    return exr_thread_create(thread, par_worker, st);
}

#endif /* EXR_THREAD_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
