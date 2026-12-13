/*
 * tinyexr-side implementation for the OpenEXR comparison benchmark.
 * Compiled as C (includes exr.h); see bench_tx.h for the rationale.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#define _POSIX_C_SOURCE 199309L

#include "bench_tx.h"
#include "exr.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef struct {
    size_t size;
    max_align_t alignment;
} TxAllocHeader;

/* Atomic: codec workers allocate concurrently. */
static _Atomic size_t g_alloc_live = 0;
static _Atomic size_t g_alloc_peak = 0;

static void *bench_alloc(void *user, size_t size) {
    TxAllocHeader *h;
    (void)user;
    h = (TxAllocHeader *)malloc(sizeof(*h) + (size ? size : 1u));
    if (!h) return NULL;
    h->size = size;
    {
        size_t live = atomic_fetch_add(&g_alloc_live, size) + size;
        size_t peak = atomic_load(&g_alloc_peak);
        while (live > peak &&
               !atomic_compare_exchange_weak(&g_alloc_peak, &peak, live)) {
        }
    }
    return (void *)(h + 1);
}

static void bench_free(void *user, void *ptr) {
    TxAllocHeader *h;
    (void)user;
    if (!ptr) return;
    h = ((TxAllocHeader *)ptr) - 1;
    g_alloc_live -= h->size;
    free(h);
}

static const exr_allocator g_allocator = {NULL, bench_alloc, bench_free};

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

/* Canonical codec list shared with the OpenEXR side (matched by name). */
/* Time budget per cell, in seconds (EXR_BENCH_MS overrides). */
static double budget_sec(void) {
    const char *e = getenv("EXR_BENCH_MS");
    return e && atoi(e) > 0 ? atoi(e) * 1e-3 : 0.3;
}

static const struct {
    const char *name;
    exr_compression comp;
} g_codecs[] = {
    {"none", EXR_COMPRESSION_NONE},   {"rle", EXR_COMPRESSION_RLE},
    {"zips", EXR_COMPRESSION_ZIPS},   {"zip", EXR_COMPRESSION_ZIP},
    {"piz", EXR_COMPRESSION_PIZ},     {"pxr24", EXR_COMPRESSION_PXR24},
    {"b44", EXR_COMPRESSION_B44},     {"htj2k256", EXR_COMPRESSION_HTJ2K256},
    {"htj2k32", EXR_COMPRESSION_HTJ2K32},
    {"b44a", EXR_COMPRESSION_B44A},   {"zstd", EXR_COMPRESSION_ZSTD},
};

static exr_image g_src;
static int g_loaded = 0;
static exr_context *g_ctx = NULL;

int bench_tx_load(const char *path, int *w, int *h) {
    memset(&g_src, 0, sizeof(g_src));
    if ((g_ctx = exr_context_create(&g_allocator, NULL)) == NULL ||
        !EXR_OK(exr_load_from_file_ctx(g_ctx, path, &g_allocator, &g_src))) {
        exr_context_destroy(g_ctx);
        g_ctx = NULL;
        return 0;
    }
    g_loaded = 1;
    if (w) *w = g_src.parts[0].width;
    if (h) *h = g_src.parts[0].height;
    return 1;
}

int bench_tx_codec_count(void) {
    return (int)(sizeof(g_codecs) / sizeof(g_codecs[0]));
}

const char *bench_tx_codec_name(int i) {
    if (i < 0 || i >= bench_tx_codec_count()) return "?";
    return g_codecs[i].name;
}

bench_tx_result bench_tx_run(int i, double mpix) {
    bench_tx_result r;
    exr_compression comp;
    void *buf = NULL;
    size_t sz = 0;

    r.enc_mpix = r.dec_mpix = 0;
    r.size = 0;
    r.peak_bytes = 0;
    r.ok = 0;
    if (!g_loaded || i < 0 || i >= bench_tx_codec_count()) return r;
    comp = g_codecs[i].comp;

    {
        size_t run_base = g_alloc_live;
        g_alloc_peak = g_alloc_live;
        if (!EXR_OK(exr_save_to_memory_ctx(g_ctx, &buf, &sz, &g_allocator,
                                           &g_src, comp)))
            return r;
        r.peak_bytes = g_alloc_peak > run_base ? g_alloc_peak - run_base : 0;
    }
    r.size = sz;

    /* Both loops report the fastest iteration: it is the least disturbed by
     * other load on the machine. */
    if (!getenv("EXR_BENCH_DECODE_ONLY")) { /* encode */
        double budget = budget_sec(), start = now_sec(), best = 0;
        long it = 0;
        do {
            void *o = NULL;
            size_t os = 0;
            double t0 = now_sec(), dt;
            if (!EXR_OK(exr_save_to_memory_ctx(g_ctx, &o, &os, &g_allocator,
                                               &g_src, comp))) {
                bench_free(NULL, buf);
                return r;
            }
            dt = now_sec() - t0;
            bench_free(NULL, o);
            if (it == 0 || dt < best) best = dt;
            ++it;
        } while (it < 3 || now_sec() - start < budget);
        r.enc_mpix = mpix / best;
    }
    if (!getenv("EXR_BENCH_ENCODE_ONLY")) { /* decode */
        double budget = budget_sec(), start = now_sec(), best = 0;
        long it = 0;
        do {
            exr_image img;
            exr_result rc;
            double t0, dt;
            memset(&img, 0, sizeof(img));
            t0 = now_sec();
            rc = exr_load_from_memory_ctx(g_ctx, buf, sz, &g_allocator, &img);
            dt = now_sec() - t0;
            if (!EXR_OK(rc)) {
                fprintf(stderr, "tinyexr: decode failed (%s)\n",
                        exr_result_string(rc));
                bench_free(NULL, buf);
                return r;
            }
            exr_image_free(&img);
            if (it == 0 || dt < best) best = dt;
            ++it;
        } while (it < 3 || now_sec() - start < budget);
        r.dec_mpix = mpix / best;
    }
    bench_free(NULL, buf);
    r.ok = 1;
    return r;
}

void bench_tx_unload(void) {
    if (g_loaded) {
        exr_image_free(&g_src);
        exr_context_destroy(g_ctx);
        g_ctx = NULL;
        g_loaded = 0;
    }
}

const char *bench_tx_simd_info(void) { return exr_simd_info(); }

void bench_tx_set_threads(int n) { exr_set_num_threads(n); }
