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

exr_result jph_write_packet_for_component_res(const exr_allocator *a,
    JphWriter *writer, const JphPlane *plane, JphSize comp_size,
    uint32_t res, uint32_t num_decomps, uint32_t kmax, JphGpuEncOutputs *_Nullable gpu);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif
#endif
