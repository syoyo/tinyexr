/*
 * TinyEXR - resize resizer and filter-table layouts shared with the plain-C
 * trust module.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_RESIZE_TYPES_H_
#define TINYEXR_EXR_RESIZE_TYPES_H_

#include "exr_contracts.h"

/* ---- per-axis contributor table (contiguous mapped runs) ----------------- */
typedef struct {
    int *_Owned _Nullable __counted_by_or_null(first_len) first;   /* [dst] first mapped source index */
    int *_Owned _Nullable __counted_by_or_null(n_len) n;       /* [dst] contiguous run length */
    size_t *_Owned _Nullable __counted_by_or_null(woff_len) woff; /* [dst] offset into w */
    float *_Owned _Nullable __counted_by_or_null(w_len) w;     /* packed run weights */
    int dst;
    int max_n;
    size_t first_len, n_len, woff_len, w_len;
} axisfilter;

struct exr_resizer {
    exr_allocator alloc;
    int sw, sh, dw, dh, channels;
    exr_pixel_type io_type;
    axisfilter fx, fy;
    /* ring of horizontally-resampled source rows, slot i at [i*rowf, +rowf) */
    int ring_cap;
    size_t rowf;    /* dw*channels floats per ring row */
    float *_Owned _Nullable __counted_by_or_null(ring_len) ring;      /* [ring_cap*rowf] */
    int *_Owned _Nullable __counted_by_or_null(ring_srcy_len) ring_srcy;   /* [ring_cap], -1 empty */
    int next_src;   /* expected next src_y (must be >= this value) */
    float *_Owned _Nullable __counted_by_or_null(srcf_len) srcf;      /* sw*channels widen scratch */
    float *_Owned _Nullable __counted_by_or_null(accum_len) accum;     /* dw*channels vertical scratch */
    int cur_dst;
    size_t ring_len, ring_srcy_len, srcf_len, accum_len;
};

#endif /* TINYEXR_EXR_RESIZE_TYPES_H_ */
