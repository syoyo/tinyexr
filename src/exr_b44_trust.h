/*
 * TinyEXR - B44 channel layout and perceptual table trust declarations.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_B44_TRUST_H_
#define TINYEXR_EXR_B44_TRUST_H_

#include "safec.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* The channel layout holds offsets into one scratch allocation. */
typedef struct {
    size_t offset, width, height, stride, row_bytes, bytes, columns, rows, emitted;
    int sampling, half, linear;
} b44_channel;

b44_channel *_Owned _Nullable __counted_by(n)
b44_alloc_channels(const exr_allocator *a, size_t n);
const uint16_t *_Static __counted_by(65536) b44_exp_table(void);
const uint16_t *_Static __counted_by(65536) b44_log_table(void);
void b44_fill_tables(void);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_EXR_B44_TRUST_H_ */
