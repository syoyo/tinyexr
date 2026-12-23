/*
 * TinyEXR texcomp - ASTC threaded band launcher (plain-C platform helper).
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef TINYEXR_TEXCOMP_ASTC_TRUST_H
#define TINYEXR_TEXCOMP_ASTC_TRUST_H

#include "safec.h"
#include <stddef.h>
#include <stdint.h>

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef int (*tc_astc_band_fn)(struct tc_astc_encode_context *ctx,
    const uint8_t *__counted_by((size_t)height * stride) rgba,
    uint32_t width, uint32_t height, size_t stride,
    const struct tc_astc_options *opt,
    uint8_t *__counted_by(out_size) out, size_t out_size,
    uint32_t brow_begin, uint32_t brow_end);

int tc_astc_run_bands(struct tc_astc_encode_context *__counted_by(nthreads) ctxs,
    size_t ctx_bytes,
    const uint8_t *__counted_by((size_t)height * stride) rgba,
    uint32_t width, uint32_t height, size_t stride,
    const struct tc_astc_options *opt,
    uint8_t *__counted_by(out_size) out, size_t out_size,
    uint32_t blocks_y, uint32_t nthreads, tc_astc_band_fn fn);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_TEXCOMP_ASTC_TRUST_H */
