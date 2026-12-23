/*
 * TinyEXR texcomp - ASTC HDR shared encode context once-init helper.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef TINYEXR_TEXCOMP_ASTC_HDR_TRUST_H
#define TINYEXR_TEXCOMP_ASTC_HDR_TRUST_H

#include "safec.h"
#include <stddef.h>

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

struct tc_astc_encode_context;
typedef void (*tc_astc_hdr_ctx_init_fn)(struct tc_astc_encode_context *ctx);

struct tc_astc_encode_context *_Static tc_astc_hdr_ctx_get(
    size_t ctx_bytes, tc_astc_hdr_ctx_init_fn init);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_TEXCOMP_ASTC_HDR_TRUST_H */
