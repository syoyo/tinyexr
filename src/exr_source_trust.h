/*
 * TinyEXR - source batch operation trust helpers.
 *
 * The operation's pointer fields are _Unchecked borrows owned manually
 * across resumable calls and worker threads; the audited accessors that
 * forge the owned views and cast the void* job context live in the plain-C
 * trust module (exr_trust_api.c).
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

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

source_operation *sp_op(exr_reader *r);
void sp_free_op(const exr_allocator *a, source_operation *op);
exr_context *_Owned _Nullable sp_op_codec_context(const source_operation *op);
source_operation *_Owned _Nullable sp_alloc_op(const exr_allocator *a);
source_operation *sp_store_op(exr_reader *r,
                                                   source_operation *_Owned _Nullable __counted_by_or_null(1) op);
exr_result sp_store_op_header(exr_reader *r, int32_t part,
                              source_operation *_Owned _Nullable op);
exr_result sp_flat_planes_alloc_part(exr_reader *r, int32_t part,
                                     const exr_allocator *a,
                                     int32_t min_x, int32_t min_y,
                                     int32_t width, int32_t height);
void sp_shadow_copy(const source_operation *op, exr_reader *out);
void sp_job_recycle(source_operation *op, int i);
void chunk_drop(source_operation *op, exr_out_buf *_Empties chunk);
void source_background(void *user, int unused);
void source_producer(void *user);
void sp_parallel_caller(source_operation *op);
exr_context *_Owned _Nullable
sp_create_context(const exr_allocator *a, exr_result *rc);
exr_wait_queue *_Nullable sp_op_queue(const source_operation *op);
uint64_t *_Nullable sp_op_prefix_ptr(const source_operation *op);
uint64_t *__counted_by(n) op_prefix(const source_operation *op, size_t n);
exr_reader *sp_op_reader(const source_operation *op);
uint64_t op_image_limit(const source_operation *op);
exr_result op_block_info(source_operation *op, uint32_t index, exr_block_info *bi);
exr_result op_chunk(source_operation *op, uint32_t index, int counts_only,
                    exr_out_buf *chunk);

static inline uint8_t *_Owned _Nullable sp_job_take_data(source_job *j) {
    return _Take(j->data);
}

static inline uint8_t *_Owned _Nullable sp_job_take_scratch(source_job *j) {
    return _Take(j->scratch);
}

static inline uint64_t *_Owned _Nullable sp_op_take_prefix(source_operation *op) {
    return _Take(op->prefix);
}

static inline exr_context *_Owned _Nullable sp_op_take_codec_context(source_operation *op) {
    return _Take(op->codec_context);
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

#endif /* EXR_SOURCE_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
