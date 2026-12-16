/*
 * Owned result buffers for Safe C interfaces.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_OUT_BUF_H_
#define TINYEXR_EXR_OUT_BUF_H_

#include <stddef.h>
#include <stdint.h>
#include "safec.h"
#include "exr.h"   /* exr_result */

#ifdef __SAFE_C__
/* not legacy: expose `_Owned` on `data` for Safe C ownership checking */
#pragma clang safe_c types
#endif

typedef struct { uint8_t *_Owned _Nullable data; size_t size; exr_result status; } exr_out_buf;

typedef struct {
    exr_channel *_Owned _Nullable __counted_by_or_null(count) channels;
    int32_t count;
} exr_channel_list;

#endif
