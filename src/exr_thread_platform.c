/*
 * TinyEXR - worker pool and wait-queue platform layer.
 *
 * Plain-C implementation of the optional C11-threads / pthread / Grand
 * Central Dispatch worker pool and the wait queue used by the resumable
 * reader. The checked exr_thread.c only forwards the public entry points.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_contracts.h"

#if defined(EXR_USE_THREADS) && defined(__APPLE__)

#include <dispatch/dispatch.h>
#include <os/lock.h>
#include <pthread.h>
#include <stdlib.h>

typedef struct {
    exr_par_fn fn;
    void *ctx; /* borrowed until every worker has drained */
    int njobs;
    int next; /* next unclaimed job index, guarded by lock */
    os_unfair_lock lock;
} par_state;

static void par_worker(void *arg) {
    par_state *st = (par_state *)arg;
    for (;;) {
        int job;
        os_unfair_lock_lock(&st->lock);
        job = (st->next < st->njobs) ? st->next++ : -1;
        os_unfair_lock_unlock(&st->lock);
        if (job < 0) break;
        st->fn(st->ctx, job);
    }
}

static void par_release_group(dispatch_group_t g) { dispatch_release(g); }
static dispatch_queue_t par_global_queue(void) {
    return dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
}
static dispatch_group_t par_group_create(void) { return dispatch_group_create(); }
static void par_group_wait(dispatch_group_t g) { dispatch_group_wait(g, DISPATCH_TIME_FOREVER); }
static void par_group_async(dispatch_group_t g, dispatch_queue_t q, par_state *st) {
    dispatch_group_async_f(g, q, st, par_worker);
}
static void par_worker_direct(par_state *st) { par_worker((void *)st); }

void exr_threads_pool_release(void) {} /* GCD owns its threads */

void exr_threads_parallel_for_impl(int nthreads, int njobs, exr_par_fn fn,
                                   void *ctx, exr_caller_fn caller) {
    par_state st;
    dispatch_queue_t q;
    dispatch_group_t grp;
    int i;

    if (njobs <= 0) return;
    if (nthreads > njobs) nthreads = njobs;
    if (nthreads <= 1) { /* serial */
        if (caller) caller(ctx);
        else for (i = 0; i < njobs; ++i) fn(ctx, i);
        return;
    }

    st.fn = fn;
    st.ctx = ctx;
    st.njobs = njobs;
    st.next = 0;
    st.lock = (os_unfair_lock)OS_UNFAIR_LOCK_INIT;

    /* st lives on this stack frame; dispatch_group_wait below keeps it alive
     * for the whole worker lifetime, so capturing &st is safe. */
    q = par_global_queue();
    grp = par_group_create();
    if (!grp || !q) {
        if (grp) par_release_group(grp);
        if (caller) caller(ctx);
        else for (i = 0; i < njobs; ++i) fn(ctx, i);
        return;
    }
    for (i = 0; i < nthreads - 1; ++i)
        par_group_async(grp, q, &st);

    if (caller) caller(ctx);
    else par_worker_direct(&st); /* calling thread participates */

    par_group_wait(grp);
    par_release_group(grp);
}

void exr_threads_yield(void) { (void)sched_yield(); }

struct exr_wait_queue { pthread_mutex_t mutex; pthread_cond_t changed; };

exr_wait_queue *exr_threads_wq_create(const exr_allocator *a) {
    exr_wait_queue *q = (exr_wait_queue *)exr_malloc(a, sizeof(*q));
    if (!q) return NULL;
    if (pthread_mutex_init(&q->mutex, NULL)) { exr_free(a, q); return NULL; }
    if (pthread_cond_init(&q->changed, NULL)) {
        pthread_mutex_destroy(&q->mutex); exr_free(a, q); return NULL;
    }
    return q;
}
void exr_threads_wq_free(const exr_allocator *a, exr_wait_queue *q) {
    if (!q) return;
    pthread_cond_destroy(&q->changed); pthread_mutex_destroy(&q->mutex); exr_free(a, q);
}
void exr_threads_wq_lock(exr_wait_queue *q) { if (q) (void)pthread_mutex_lock(&q->mutex); }
void exr_threads_wq_unlock(exr_wait_queue *q) { if (q) (void)pthread_mutex_unlock(&q->mutex); }
void exr_threads_wq_wait(exr_wait_queue *q) { if (q) (void)pthread_cond_wait(&q->changed, &q->mutex); }
void exr_threads_wq_notify(exr_wait_queue *q) { if (q) (void)pthread_cond_broadcast(&q->changed); }

#elif defined(EXR_USE_THREADS)

#include <stdatomic.h>
#include <stdlib.h>
#include <sched.h>
#if defined(__unix__)
#include <pthread.h>
#endif
#if defined(EXR_THREADS_PTHREAD)
typedef pthread_t exr_thread_t;
typedef pthread_mutex_t exr_mutex_t;
typedef pthread_cond_t exr_cond_t;
typedef void *exr_thread_ret;
#define EXR_THREAD_RET_OK NULL
static int exr_mutex_init(exr_mutex_t *m) { return pthread_mutex_init(m, NULL) == 0; }
static void exr_mutex_lock(exr_mutex_t *m) { (void)pthread_mutex_lock(m); }
static void exr_mutex_unlock(exr_mutex_t *m) { (void)pthread_mutex_unlock(m); }
static void exr_mutex_destroy(exr_mutex_t *m) { (void)pthread_mutex_destroy(m); }
static int exr_cond_init(exr_cond_t *c) { return pthread_cond_init(c, NULL) == 0; }
static void exr_cond_wait(exr_cond_t *c, exr_mutex_t *m) { (void)pthread_cond_wait(c, m); }
static void exr_cond_signal(exr_cond_t *c) { (void)pthread_cond_signal(c); }
static void exr_cond_broadcast(exr_cond_t *c) { (void)pthread_cond_broadcast(c); }
static void exr_cond_destroy(exr_cond_t *c) { (void)pthread_cond_destroy(c); }
static int exr_thread_create(exr_thread_t *t, exr_thread_ret (*fn)(void *), void *arg) {
    return pthread_create(t, NULL, fn, arg) == 0;
}
static void exr_thread_join(exr_thread_t t) { (void)pthread_join(t, NULL); }
#else
#include <threads.h>
typedef thrd_t exr_thread_t;
typedef mtx_t exr_mutex_t;
typedef cnd_t exr_cond_t;
typedef int exr_thread_ret;
#define EXR_THREAD_RET_OK 0
static int exr_mutex_init(exr_mutex_t *m) { return mtx_init(m, mtx_plain) == thrd_success; }
static void exr_mutex_lock(exr_mutex_t *m) { (void)mtx_lock(m); }
static void exr_mutex_unlock(exr_mutex_t *m) { (void)mtx_unlock(m); }
static void exr_mutex_destroy(exr_mutex_t *m) { mtx_destroy(m); }
static int exr_cond_init(exr_cond_t *c) { return cnd_init(c) == thrd_success; }
static void exr_cond_wait(exr_cond_t *c, exr_mutex_t *m) { (void)cnd_wait(c, m); }
static void exr_cond_signal(exr_cond_t *c) { (void)cnd_signal(c); }
static void exr_cond_broadcast(exr_cond_t *c) { (void)cnd_broadcast(c); }
static void exr_cond_destroy(exr_cond_t *c) { cnd_destroy(c); }
static int exr_thread_create(exr_thread_t *t, exr_thread_ret (*fn)(void *), void *arg) {
    return thrd_create(t, (thrd_start_t)fn, arg) == thrd_success;
}
static void exr_thread_join(exr_thread_t t) { (void)thrd_join(t, NULL); }
#endif

#define EXR_THREAD_CAP 64

typedef struct {
    exr_par_fn fn;
    void *ctx; /* borrowed until parallel_for_impl has its helpers back */
    int njobs;
    _Atomic int next; /* next unclaimed job index */
} par_state;

static void par_work(par_state *st) {
    for (;;) {
        int job = atomic_fetch_add_explicit(&st->next, 1, memory_order_relaxed);
        if (job >= st->njobs) break;
        st->fn(st->ctx, job);
    }
}

typedef struct {
    exr_mutex_t lock;
    exr_cond_t work; /* workers wait here for a call to help with */
    exr_cond_t done; /* the caller waits here for its helpers */
    par_state *st;   /* the call being helped */
    unsigned long call; /* bumped for every new call */
    int wanted; /* helpers that may still join the current call */
    int active; /* helpers inside it */
    int busy;   /* a call (or a release) owns the pool */
    int quit;
    int count; /* running workers */
    exr_thread_t threads[EXR_THREAD_CAP];
} par_pool;

static exr_thread_ret par_worker(void *arg) {
    par_state *st = (par_state *)arg;
    if (!st) return EXR_THREAD_RET_OK;
    par_work(st);
    return EXR_THREAD_RET_OK;
}

static exr_thread_ret pool_worker(void *arg) {
    par_pool *pool = (par_pool *)arg;
    unsigned long seen = 0;
    exr_mutex_lock(&pool->lock);
    for (;;) {
        par_state *st;
        while (!pool->quit && (pool->wanted == 0 || pool->call == seen))
            exr_cond_wait(&pool->work, &pool->lock);
        if (pool->quit) break;
        seen = pool->call;
        st = pool->st;
        pool->wanted--;
        pool->active++;
        exr_mutex_unlock(&pool->lock);
        if (st) par_work(st);
        exr_mutex_lock(&pool->lock);
        if (--pool->active == 0) exr_cond_signal(&pool->done);
    }
    exr_mutex_unlock(&pool->lock);
    return EXR_THREAD_RET_OK;
}

static void pool_forked(void) { exr_thread_pool_forget(); }

static par_pool *pool_get(void) {
    par_pool *pool = (par_pool *)exr_thread_pool_load();
    void *winner;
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

static int pool_run(par_state *st, int helpers) {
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

void exr_threads_pool_release(void) {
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

static int par_spawn(exr_thread_t *thread, par_state *st) {
    return exr_thread_create(thread, par_worker, st);
}

void exr_threads_parallel_for_impl(int nthreads, int njobs, exr_par_fn fn,
                                   void *ctx, exr_caller_fn caller) {
    par_state st;
    exr_thread_t threads[EXR_THREAD_CAP];
    int spawned = 0, i;

    if (njobs <= 0) return;
    if (nthreads > njobs) nthreads = njobs;
    if (nthreads > EXR_THREAD_CAP) nthreads = EXR_THREAD_CAP;
    if (nthreads <= 1) { /* serial */
        if (caller) caller(ctx);
        else for (i = 0; i < njobs; ++i) fn(ctx, i);
        return;
    }

    st.fn = fn;
    st.ctx = ctx;
    st.njobs = njobs;
    st.next = 0; /* before any worker starts */
    if (!caller) {
        int ran;
        ran = pool_run(&st, nthreads - 1);
        if (ran) return;
    }

    for (i = 0; i < nthreads - 1; ++i) {
        if (par_spawn(&threads[spawned], &st))
            ++spawned;
    }

    if (caller) caller(ctx);
    else par_work(&st); /* calling thread participates */

    for (i = 0; i < spawned; ++i) exr_thread_join(threads[i]);
}

void exr_threads_yield(void) {
#if defined(__APPLE__) || defined(EXR_THREADS_PTHREAD)
    (void)sched_yield();
#else
    thrd_yield();
#endif
}

#if defined(__APPLE__) || defined(EXR_THREADS_PTHREAD)
struct exr_wait_queue { pthread_mutex_t mutex; pthread_cond_t changed; };
#else
struct exr_wait_queue { mtx_t mutex; cnd_t changed; };
#endif

exr_wait_queue *exr_threads_wq_create(const exr_allocator *a) {
    exr_wait_queue *q = (exr_wait_queue *)exr_malloc(a, sizeof(*q));
    if (!q) return NULL;
#if defined(__APPLE__) || defined(EXR_THREADS_PTHREAD)
    if (pthread_mutex_init(&q->mutex, NULL)) { exr_free(a, q); return NULL; }
    if (pthread_cond_init(&q->changed, NULL)) {
        pthread_mutex_destroy(&q->mutex); exr_free(a, q); return NULL;
    }
#else
    if (mtx_init(&q->mutex, mtx_plain) != thrd_success) { exr_free(a, q); return NULL; }
    if (cnd_init(&q->changed) != thrd_success) {
        mtx_destroy(&q->mutex); exr_free(a, q); return NULL;
    }
#endif
    return q;
}
void exr_threads_wq_free(const exr_allocator *a, exr_wait_queue *q) {
    if (!q) return;
#if defined(__APPLE__) || defined(EXR_THREADS_PTHREAD)
    pthread_cond_destroy(&q->changed); pthread_mutex_destroy(&q->mutex);
#else
    cnd_destroy(&q->changed); mtx_destroy(&q->mutex);
#endif
    exr_free(a, q);
}
#if defined(__APPLE__) || defined(EXR_THREADS_PTHREAD)
void exr_threads_wq_lock(exr_wait_queue *q) { if (q) (void)pthread_mutex_lock(&q->mutex); }
void exr_threads_wq_unlock(exr_wait_queue *q) { if (q) (void)pthread_mutex_unlock(&q->mutex); }
void exr_threads_wq_wait(exr_wait_queue *q) { if (q) (void)pthread_cond_wait(&q->changed, &q->mutex); }
void exr_threads_wq_notify(exr_wait_queue *q) { if (q) (void)pthread_cond_broadcast(&q->changed); }
#else
void exr_threads_wq_lock(exr_wait_queue *q) { if (q) (void)mtx_lock(&q->mutex); }
void exr_threads_wq_unlock(exr_wait_queue *q) { if (q) (void)mtx_unlock(&q->mutex); }
void exr_threads_wq_wait(exr_wait_queue *q) { if (q) (void)cnd_wait(&q->changed, &q->mutex); }
void exr_threads_wq_notify(exr_wait_queue *q) { if (q) (void)cnd_broadcast(&q->changed); }
#endif

#else /* !EXR_USE_THREADS : serial, no threading headers */

void exr_threads_pool_release(void) {}

void exr_threads_parallel_for_impl(int nthreads, int njobs, exr_par_fn fn,
                                   void *ctx, exr_caller_fn caller) {
    int i;
    (void)nthreads;
    if (caller) caller(ctx);
    else for (i = 0; i < njobs; ++i) fn(ctx, i);
}

void exr_threads_yield(void) {}

exr_wait_queue *exr_threads_wq_create(const exr_allocator *a) { (void)a; return NULL; }
void exr_threads_wq_free(const exr_allocator *a, exr_wait_queue *q) { (void)a; (void)q; }
void exr_threads_wq_lock(exr_wait_queue *q) { (void)q; }
void exr_threads_wq_unlock(exr_wait_queue *q) { (void)q; }
void exr_threads_wq_wait(exr_wait_queue *q) { (void)q; }
void exr_threads_wq_notify(exr_wait_queue *q) { (void)q; }

#endif
