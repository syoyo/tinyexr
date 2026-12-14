/*
 * TinyEXR HTJ2K packet encode traversal.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_JPH_PACKET_ENCODE_H_
#define TINYEXR_EXR_JPH_PACKET_ENCODE_H_

#include "exr_jph_block.h"
#include "exr_jph_writer.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif
#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct JphGpuEncOutputs JphGpuEncOutputs;

/* The checked packet writer accepts GPU output through this bounded copy. */
exr_result jph_copy_gpu_block(JphGpuEncOutputs *batch,
    uint8_t *__counted_by(capacity) coded, size_t capacity, size_t *size,
    uint32_t *missing, uint32_t *__counted_by(2) lengths);

/* One encoded code block: its bytes (none when it has no significant
 * coefficient), pass lengths and missing MSBs. */
typedef struct {
    size_t size;
    uint8_t *_Owned _Nullable __counted_by_or_null(size) data;
    uint32_t lengths[2];
    uint32_t missing;
} JphEncodedCb;

/* Every code block of a chunk, encoded ahead of the packet writer in the
 * order it visits them (resolution, component, band, row, column). */
typedef struct {
    size_t count, cursor;
    JphEncodedCb *_Owned _Nullable __counted_by_or_null(count) blocks;
} JphPreparedBlocks;

/* Encode the code blocks of `count` planes (visited in `order`; kmax is per
 * plane) on up to `threads` workers. */
exr_result jph_prepare_blocks(const exr_allocator *a,
    const JphPlane *__counted_by(count) planes, size_t count,
    const uint16_t *__counted_by(count) order, const uint8_t *__counted_by(count) kmax,
    uint32_t num_decomps, int threads, JphPreparedBlocks *out);
void jph_prepared_blocks_free(const exr_allocator *a, JphPreparedBlocks *_Empties blocks);

/* With `prepared`, code blocks are taken from it instead of being encoded. */
exr_result jph_write_packet_for_component_res(const exr_allocator *a,
    JphWriter *writer, const JphPlane *plane, JphSize comp_size,
    uint32_t res, uint32_t num_decomps, uint32_t kmax, JphGpuEncOutputs *_Nullable gpu,
    JphPreparedBlocks *_Nullable prepared);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif
#endif
