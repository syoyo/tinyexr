/*
 * TinyEXR - private source-batch operation types.
 *
 * Shared by the checked resumable reader and the plain-C trust module that
 * holds the audited pointer-array accessors.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_SOURCE_TRUST_TYPES_H_
#define TINYEXR_EXR_SOURCE_TRUST_TYPES_H_

#include "exr_contracts.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

#define SOURCE_BATCH_CAP 64

/* The operation owns its buffer and prefix pointers; they are freed by
 * exr_source_operation_free or handed back to the reader by job_recycle.
 * The audited op_* / job_* accessors below attach sized views to them. */
typedef struct source_job {
    uint8_t *_Owned _Nullable data;
    size_t size;
    uint8_t *_Owned _Nullable scratch;
    size_t scratch_size;
    uint32_t index;
    exr_block_info bi;
    exr_result rc;
    uint64_t total;
} source_job;

typedef struct source_operation {
    exr_part output;
    int32_t part, x, y, lx, ly;
    int kind, pass, width, height;
    int batch_width, batch_count;
    uint32_t next, end;
    size_t owned;
    uint64_t total;
    uint64_t *_Owned _Nullable prefix;
    source_job jobs[SOURCE_BATCH_CAP];
    exr_reader *_Unchecked reader;
    exr_context *_Owned _Nullable codec_context;
    exr_wait_queue *_Unchecked _Nullable queue;
    int queue_open, queue_next, queue_left, stop, warmed;
    exr_result result;
} source_operation;

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_EXR_SOURCE_TRUST_TYPES_H_ */
