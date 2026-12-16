/*
 * TinyEXR - optional C11-threads worker pool for per-block parallel codec work.
 *
 * Gated by EXR_USE_THREADS (default off). When enabled, exr_parallel_for hands
 * jobs out of a shared atomic counter to the calling thread and to helpers. The
 * helpers are a pool of C11 <threads.h> (or pthread) workers started on first
 * use and kept until exr_set_num_threads(1); a call that finds the pool busy
 * (a concurrent or nested one) starts its own workers for the duration. On
 * macOS/Apple platforms (which do not ship <threads.h>) the workers come from
 * Grand Central Dispatch. When disabled (the default, and
 * always for freestanding builds) it runs the jobs serially and pulls in no
 * threading headers.
 *
 * The thread-count setter/getter are always defined so the public API exists in
 * every build; they simply have no effect when threads are compiled out.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_contracts.h"

/* Process-global worker count (always present; >1 only matters with threads). */
/* Safe C rejects mutable globals; _Atomic makes the setter/getter race-free. */
static _Atomic int g_num_threads = 1;

static void pool_release(void);

void exr_set_num_threads(int n) {
    g_num_threads = (n < 1) ? 1 : n;
    if (n <= 1) pool_release();
}
int exr_get_num_threads(void) { return g_num_threads; }

#if defined(EXR_USE_THREADS) && defined(__APPLE__)

/* Apple platforms do not ship C11 <threads.h>; use Grand Central Dispatch and
 * os_unfair_lock, both native (in libSystem, no extra link flags). We spawn
 * nthreads-1 GCD workers via dispatch_group_async_f (a C function pointer, so
 * no Objective-C blocks / -fblocks needed); the calling thread is the nth
 * worker. All of them drain the same shared, lock-guarded job counter, exactly
 * like the C11 path below. */
#include <dispatch/dispatch.h>
#include <os/lock.h>

static void pool_release(void) {} /* GCD owns its threads */

typedef struct {
    exr_par_fn fn;
    void *_Unchecked ctx; /* borrowed until every worker has drained */
    int njobs;
    int next; /* next unclaimed job index, guarded by lock */
    os_unfair_lock lock;
} par_state;

__unsafe static void par_worker(void *arg) {
    par_state *st = __unsafe_forge_single(par_state *, arg);
    for (;;) {
        int job;
        os_unfair_lock_lock(&st->lock);
        job = (st->next < st->njobs) ? st->next++ : -1;
        os_unfair_lock_unlock(&st->lock);
        if (job < 0) break;
        st->fn(st->ctx, job);
    }
}

static void par_release_group(dispatch_group_t _Owned g) { __unsafe { dispatch_release(g); } }
__unsafe static dispatch_queue_t _Static par_global_queue(void) {
    return dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
}
__unsafe static dispatch_group_t _Owned par_group_create(void) { return dispatch_group_create(); }
__unsafe static void par_group_wait(dispatch_group_t g) { dispatch_group_wait(g, DISPATCH_TIME_FOREVER); }
__unsafe static void par_group_async(dispatch_group_t g, dispatch_queue_t q, par_state *st) {
    dispatch_group_async_f(g, q, st, par_worker);
}
__unsafe static void par_worker_direct(par_state *st) { par_worker((void *)st); }

static void parallel_for_impl(int nthreads, int njobs, exr_par_fn fn, void *ctx,
                               exr_caller_fn caller) {
    par_state st;
    dispatch_queue_t q;
    dispatch_group_t _Owned grp;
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

#elif defined(EXR_USE_THREADS)

#include <stdatomic.h>
#include <stdlib.h>
#if defined(__unix__)
#include <pthread.h>
#endif
#if defined(EXR_THREADS_PTHREAD)
typedef pthread_t exr_thread_t;
typedef pthread_mutex_t exr_mutex_t;
typedef pthread_cond_t exr_cond_t;
typedef void *exr_thread_ret;
#define EXR_THREAD_RET_OK NULL
#include "exr_thread_pthread_trust.h"
#else
#include <threads.h>
typedef thrd_t exr_thread_t;
typedef mtx_t exr_mutex_t;
typedef cnd_t exr_cond_t;
typedef int exr_thread_ret;
#define EXR_THREAD_RET_OK 0
#include "exr_thread_c11_trust.h"
#endif

/* Upper bound on workers, so the thread handle array can be fixed and a
 * pathological count cannot exhaust resources. */
#define EXR_THREAD_CAP 64

typedef struct {
    exr_par_fn fn;
    void *_Unchecked ctx; /* borrowed until parallel_for_impl has its helpers back */
    int njobs;
    _Atomic int next; /* next unclaimed job index */
} par_state;

static void par_work(par_state *st) {
    for (;;) {
        int job = atomic_fetch_add_explicit(&st->next, 1, memory_order_relaxed);
        if (job >= st->njobs) break;
        __unsafe { st->fn(st->ctx, job); }
    }
}


/* ---- persistent pool ----------------------------------------------------- */

/* Everything below `lock` is guarded by it. The struct is allocated once and
 * never freed, so a pointer to it stays valid; only its workers come and go. */
typedef struct {
    exr_mutex_t lock;
    exr_cond_t work; /* workers wait here for a call to help with */
    exr_cond_t done; /* the caller waits here for its helpers */
    par_state *_Unchecked _Nullable st; /* the call being helped */
    unsigned long call;                 /* bumped for every new call */
    int wanted; /* helpers that may still join the current call */
    int active; /* helpers inside it */
    int busy;   /* a call (or a release) owns the pool */
    int quit;
    int count; /* running workers */
    exr_thread_t threads[EXR_THREAD_CAP];
} par_pool;

#include "exr_thread_trust.h"

/* The pool lives in exr_thread_pool_slot.c (plain C: Safe C refuses a
 * program-wide variable that holds a pointer). */


#if defined(__unix__)
/* A fork leaves the child without the workers and with their waits recorded in
 * the condition variables: abandon that pool and start afresh on next use. */
static void pool_forked(void) { exr_thread_pool_forget(); }
#endif


/* Run st with up to `helpers` pool workers besides the caller. Returns 0, having
 * run nothing, if the pool is unavailable or already in use. */

/* Join the pool's workers, unless a call is using them. */


static void parallel_for_impl(int nthreads, int njobs, exr_par_fn fn, void *ctx,
                               exr_caller_fn caller) {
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

    /* Own workers: a caller function runs beside them, or the pool is busy.
     * Spawn up to nthreads-1 helpers; the calling thread is the nth worker.
     * If a spawn fails we simply have fewer workers - correctness is unaffected
     * because every worker drains the same shared job counter. */
    for (i = 0; i < nthreads - 1; ++i) {
        if (par_spawn(&threads[spawned], &st))
            ++spawned;
    }

    if (caller) caller(ctx);
    else par_work(&st); /* calling thread participates */

    for (i = 0; i < spawned; ++i) exr_thread_join(threads[i]);
}

#else /* !EXR_USE_THREADS : serial, no <threads.h> (freestanding-safe) */

static void pool_release(void) {}

static void parallel_for_impl(int nthreads, int njobs, exr_par_fn fn, void *ctx,
                               exr_caller_fn caller) {
    int i;
    (void)nthreads;
    if (caller) caller(ctx);
    else for (i = 0; i < njobs; ++i) fn(ctx, i);
}

#endif /* EXR_USE_THREADS */

void exr_parallel_for(int nthreads, int njobs, exr_par_fn fn, void *ctx) {
    parallel_for_impl(nthreads, njobs, fn, ctx, NULL);
}

void exr_parallel_caller(int nthreads, exr_par_fn worker, exr_caller_fn caller,
                          void *ctx) {
    if (nthreads < 1) nthreads = 1;
    if (nthreads > 64) nthreads = 64;
    parallel_for_impl(nthreads, nthreads, worker, ctx, caller);
}

#if defined(EXR_USE_THREADS) && (defined(__APPLE__) || defined(EXR_THREADS_PTHREAD))
#include <sched.h>
void exr_thread_yield(void) { (void)sched_yield(); }
#elif defined(EXR_USE_THREADS)
void exr_thread_yield(void) { thrd_yield(); }
#else
void exr_thread_yield(void) {}
#endif

#if defined(EXR_USE_THREADS) && (defined(__APPLE__) || defined(EXR_THREADS_PTHREAD))
#include <pthread.h>
struct exr_wait_queue { pthread_mutex_t mutex; pthread_cond_t changed; };
#include "exr_thread_wq_trust.h"
exr_wait_queue *_Nullable exr_wait_queue_create(const exr_allocator *a) { return wq_trust_create(a); }
void exr_wait_queue_free(const exr_allocator *a, exr_wait_queue *q) { wq_trust_free(a, q); }
void exr_wait_queue_lock(exr_wait_queue *q) { wq_trust_lock(q); }
void exr_wait_queue_unlock(exr_wait_queue *q) { wq_trust_unlock(q); }
void exr_wait_queue_wait(exr_wait_queue *q) { wq_trust_wait(q); }
void exr_wait_queue_notify(exr_wait_queue *q) { wq_trust_notify(q); }

#elif defined(EXR_USE_THREADS)
struct exr_wait_queue { mtx_t mutex; cnd_t changed; };
#include "exr_thread_wq_trust.h"
exr_wait_queue *_Nullable exr_wait_queue_create(const exr_allocator *a) { return wq_trust_create(a); }
void exr_wait_queue_free(const exr_allocator *a, exr_wait_queue *q) { wq_trust_free(a, q); }
void exr_wait_queue_lock(exr_wait_queue *q) { wq_trust_lock(q); }
void exr_wait_queue_unlock(exr_wait_queue *q) { wq_trust_unlock(q); }
void exr_wait_queue_wait(exr_wait_queue *q) { wq_trust_wait(q); }
void exr_wait_queue_notify(exr_wait_queue *q) { wq_trust_notify(q); }
#else
exr_wait_queue *_Nullable exr_wait_queue_create(const exr_allocator *a) { (void)a; return NULL; }
void exr_wait_queue_free(const exr_allocator *a, exr_wait_queue *q) { (void)a; (void)q; }
void exr_wait_queue_lock(exr_wait_queue *q) { (void)q; }
void exr_wait_queue_unlock(exr_wait_queue *q) { (void)q; }
void exr_wait_queue_wait(exr_wait_queue *q) { (void)q; }
void exr_wait_queue_notify(exr_wait_queue *q) { (void)q; }
#endif
