/*
 * TinyEXR HTJ2K scalar reversible transforms.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_JPH_SCALAR_H_
#define TINYEXR_EXR_JPH_SCALAR_H_

#include "safec.h"
#include "exr.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif
#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

static inline int64_t jph_floor_div_pow2(int64_t v, unsigned shift) {
    int64_t d = (int64_t)1 << shift;
    return v / d - (v < 0 && v % d != 0);
}

static inline exr_result jph_i64_to_i32(int64_t v, int32_t *out) {
    if (v < (int64_t)INT32_MIN || v > (int64_t)INT32_MAX)
        return EXR_ERROR_CORRUPT;
    *out = (int32_t)v;
    return EXR_SUCCESS;
}

exr_result exr_jph_inverse_53_i32(const int32_t *_Nullable __counted_by_or_null(low_count) low, size_t low_count,
                                  const int32_t *_Nullable __counted_by_or_null(high_count) high, size_t high_count,
                                  int32_t *_Nullable __counted_by_or_null(out_count) out, size_t out_count);
exr_result jph_inverse_53_i64(const int64_t *_Nullable __counted_by_or_null(low_count) low, size_t low_count,
                              const int64_t *_Nullable __counted_by_or_null(high_count) high, size_t high_count,
                              int64_t *_Nullable __counted_by_or_null(out_count) out, size_t out_count);
exr_result jph_forward_53_i32(const int32_t *_Nullable __counted_by_or_null(n) src, size_t n,
                                     int32_t *_Nullable __counted_by_or_null(low_count) low, size_t low_count,
                                     int32_t *_Nullable __counted_by_or_null(high_count) high, size_t high_count);
exr_result jph_forward_53_i64(const int64_t *_Nullable __counted_by_or_null(n) src, size_t n,
                                     int64_t *_Nullable __counted_by_or_null(low_count) low, size_t low_count,
                                     int64_t *_Nullable __counted_by_or_null(high_count) high, size_t high_count);
exr_result exr_jph_forward_nlt_type3_i32(int32_t *_Nullable __counted_by_or_null(count) data, size_t count,
                                         uint32_t bit_depth);
void jph_nlt_type3_i32_scalar(int32_t *__counted_by(count) data, size_t count, int32_t biasm1);

exr_result exr_jph_inverse_53_vert_i32(const int32_t *_Nullable __counted_by_or_null((lh + hh) * rw) temp, size_t rw,
                                       size_t lh, size_t hh,
                                       int32_t *_Nullable __counted_by_or_null((lh + hh) * width) data, size_t width);
exr_result jph_inverse_53_vert_i64(const int64_t *_Nullable __counted_by_or_null((lh + hh) * rw) temp, size_t rw,
                                   size_t lh, size_t hh,
                                   int64_t *_Nullable __counted_by_or_null((lh + hh) * width) data, size_t width);
exr_result jph_forward_53_vert_i32(const int32_t *_Nullable __counted_by_or_null((lh + hh) * width) data, size_t width,
                                           size_t rw, size_t lh, size_t hh,
                                           int32_t *_Nullable __counted_by_or_null((lh + hh) * rw) temp);
exr_result jph_forward_53_vert_i64(const int64_t *_Nullable __counted_by_or_null((lh + hh) * width) data, size_t width,
                                   size_t rw, size_t lh, size_t hh,
                                   int64_t *_Nullable __counted_by_or_null((lh + hh) * rw) temp);

exr_result exr_jph_inverse_rct_i32(int32_t *_Nullable __counted_by_or_null(count) c0, int32_t *_Nullable __counted_by_or_null(count) c1, int32_t *_Nullable __counted_by_or_null(count) c2,
                                   size_t count);
exr_result exr_jph_forward_rct_i32(int32_t *_Nullable __counted_by_or_null(count) c0, int32_t *_Nullable __counted_by_or_null(count) c1, int32_t *_Nullable __counted_by_or_null(count) c2,
                                   size_t count);
exr_result jph_inverse_rct_i64(int64_t *_Nullable __counted_by_or_null(count) c0, int64_t *_Nullable __counted_by_or_null(count) c1, int64_t *_Nullable __counted_by_or_null(count) c2,
                                      size_t count);
exr_result jph_forward_rct_i64(int64_t *_Nullable __counted_by_or_null(count) c0, int64_t *_Nullable __counted_by_or_null(count) c1, int64_t *_Nullable __counted_by_or_null(count) c2,
                                      size_t count);
exr_result exr_jph_apply_nlt_type3_i32(int32_t *_Nullable __counted_by_or_null(count) data, size_t count,
                                       uint32_t bit_depth);
exr_result jph_apply_nlt_type3_i64(int64_t *_Nullable __counted_by_or_null(count) data, size_t count,
                                          uint32_t bit_depth);
void jph_nlt_type3_i64_scalar(int64_t *__counted_by(count) data, size_t count, int64_t bias);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif
#endif
