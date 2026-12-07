/*
 * TinyEXR HTJ2K GPU coefficient plans.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_JPH_PLAN_H_
#define TINYEXR_EXR_JPH_PLAN_H_

#include "safec.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

typedef struct exr_jph_cb_record {
    uint32_t width, height;       /* code-block dims (<=128 x <=32) */
    uint32_t missing_msbs, active_passes;
    uint32_t length0, length1;    /* lcup, len2 */
    uint32_t kmax;
    uint32_t comp, res, band, x0, y0;
    uint32_t dst_row, dst_col;    /* origin in the component plane */
    uint32_t plane_w, plane_h;    /* component plane dims */
    size_t   data_offset;         /* byte offset into plan->data */
    size_t   data_size;
    int      i32_eligible;        /* missing_msbs<30 && kmax<=30 (else CPU) */
} exr_jph_cb_record;

typedef struct exr_jph_cb_plan {
    exr_jph_cb_record *_Owned _Nullable __counted_by_or_null(num_records) records;
    size_t num_records;
    const uint8_t *_Owned _Nullable __counted_by_or_null(data_size) data;                /* contiguous copy of the tile codestream */
    size_t data_size;
    int num_components;
} exr_jph_cb_plan;

typedef struct exr_jph_enc_record {
    uint32_t width, height, kmax;
    int      plane_is_i32;        /* all-HALF i32 plane (GPU-eligible path) */
    size_t   coeff_offset;        /* int32 element offset into plan->coeffs */
} exr_jph_enc_record;

typedef struct exr_jph_enc_plan {
    exr_jph_enc_record *_Owned _Nullable __counted_by_or_null(num_records) records;
    size_t num_records;
    int32_t *_Owned _Nullable __counted_by_or_null(coeff_count) coeffs;              /* concatenated cb_w*cb_h tiles, stride=cb_w */
    size_t coeff_count;
} exr_jph_enc_plan;

#endif
