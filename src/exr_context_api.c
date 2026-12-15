/*
 * TinyEXR - exr_context_destroy and the raw context allocation, plain C.
 *
 * Strict Safe C (-fsafe-c) rejects casts between unrelated pointer types
 * and passing an exr_context (which holds _Atomic fields) to functions
 * declared in legacy headers, so destroy (which hands the context to the
 * JPH/PIZ teardown helpers and frees it) and the raw allocation stay
 * plain C11 while src/exr_context.c is in the Safe C ratchet.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_reader_decls.h"
#include "exr_internal.h"


void exr_context_destroy(exr_context *_Owned _Nullable ctx) {
    exr_context_destroy_core(ctx);
}
