/*
 * TinyEXR - source batch operation trust helpers.
 *
 * The operation's pointer fields are _Unchecked borrows owned manually
 * across resumable calls and worker threads; these accessors forge the
 * owned views, and the queue callbacks cast the void* job context.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_SOURCE_TRUST_H
#define EXR_SOURCE_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

void op_lock(source_operation *op);
void op_unlock(source_operation *op);
void op_notify(source_operation *op);
void op_wait(source_operation *op);
int source_work_one(source_operation *op);
exr_result source_drive(source_operation *op);

__unsafe static inline source_operation *sp_op(exr_reader *r) {
    return (source_operation *)exr_sc_reader_operation(r);
}

static inline uint8_t *_Owned _Nullable sp_job_take_data(source_job *j) {
    return _Take(j->data);
}

static inline uint8_t *_Owned _Nullable sp_job_take_scratch(source_job *j) {
    return _Take(j->scratch);
}

__unsafe static inline void sp_free_op(const exr_allocator *a, source_operation *op) {
    exr_free(a, op);
}

static inline uint64_t *_Owned _Nullable sp_op_take_prefix(source_operation *op) {
    return _Take(op->prefix);
}

__unsafe static inline exr_context *_Owned _Nullable sp_op_codec_context(const source_operation *op) {
    return (exr_context *_Owned _Nullable)op->codec_context;
}

static inline exr_context *_Owned _Nullable sp_op_take_codec_context(source_operation *op) {
    return _Take(op->codec_context);
}

__unsafe static inline source_operation *_Owned _Nullable sp_alloc_op(const exr_allocator *a) {
    return (source_operation *)exr_calloc(a, 1, sizeof(source_operation));
}

__unsafe static inline source_operation *sp_store_op(exr_reader *r,
                                                   source_operation *_Owned _Nullable __counted_by_or_null(1) op) {
    r->read_operation = (void *)op;
    return op;
}

__unsafe static inline void sp_shadow_copy(const source_operation *op, exr_reader *out) {
    *out = *op->reader;
}

static inline void sp_set_codec_context(source_operation *op, exr_context *_Owned _Nullable ctx) {
    (void)_Take(op->codec_context);
    op->codec_context = ctx;
}

static inline void sp_job_set_scratch(source_job *j, uint8_t *_Owned _Nullable p) {
    (void)_Take(j->scratch);
    j->scratch = p;
}

static inline void sp_op_set_prefix(source_operation *op, uint64_t *_Owned _Nullable p) {
    (void)_Take(op->prefix);
    op->prefix = p;
}

static inline void job_take_chunk(source_job *j, exr_out_buf *_Empties chunk) {
    (void)_Take(j->data);
    j->data = _Take(chunk->data);
    j->size = chunk->size;
    chunk->size = 0;
}

__unsafe static inline void chunk_drop(source_operation *op, exr_out_buf *_Empties chunk) {
    if (chunk->data) exr_source_recycle(op->reader, chunk->data, chunk->size);
    chunk->data = NULL;
    chunk->size = 0;
}

__unsafe static inline void source_background(void *user, int unused) {
    source_operation *op = (source_operation *)user;
    (void)unused;
    for (;;) {
        int stop;
        op_lock(op);
        while (!op->stop && (!op->queue_open || op->queue_next >= op->batch_count))
            op_wait(op);
        stop = op->stop;
        op_unlock(op);
        if (stop) return;
        (void)source_work_one(op);
    }
}

__unsafe static inline void source_producer(void *user) {
    source_operation *op = (source_operation *)user;
    op->result = source_drive(op);
    op_lock(op); op->stop = 1; op_notify(op); op_unlock(op);
}

__unsafe static inline void sp_parallel_caller(source_operation *op) {
    exr_parallel_caller(op->batch_width, source_background, source_producer, op);
}

__unsafe static inline exr_context *_Owned _Nullable
sp_create_context(const exr_allocator *a, exr_result *rc) {
    return exr_context_create(a, rc);
}

#endif /* EXR_SOURCE_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
