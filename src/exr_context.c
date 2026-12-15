/*
 * TinyEXR - reusable generic EXR codec context.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_contracts.h"
#include "exr_safec_helpers.h"
#include "exr_safec_part.h"

#define EXR_DEFAULT_RESOURCE_LIMIT (UINT64_C(1) << 30)
#define EXR_DEFAULT_HEADER_LIMIT (UINT64_C(64) << 20)

const exr_allocator *_Nullable exr_context_allocator(const exr_context *ctx) {
    return ctx ? &ctx->alloc : NULL;
}

uint64_t exr_context_max_image_bytes(const exr_context *_Nullable ctx) {
    return ctx ? ctx->max_image_bytes : EXR_DEFAULT_RESOURCE_LIMIT;
}

uint64_t exr_context_max_file_bytes(const exr_context *_Nullable ctx) {
    return ctx ? ctx->max_file_bytes : EXR_DEFAULT_RESOURCE_LIMIT;
}

uint64_t exr_context_max_header_bytes(const exr_context *_Nullable ctx) {
    return ctx ? ctx->max_header_bytes : EXR_DEFAULT_HEADER_LIMIT;
}

/* The custom allocator's result is a single context object. */
static exr_context *_Owned _Nullable __counted_by_or_null(1)
context_alloc_raw(const exr_allocator *a) {
    __unsafe {
        return __unsafe_forge_bidi_indexable(exr_context *,
                                            exr_calloc(a, 1, sizeof(exr_context)),
                                            sizeof(exr_context));
    }
}
static exr_context *_Owned _Nullable context_allocate(const exr_allocator *a) {
    return context_alloc_raw(a);
}

static const exr_allocator *_Static _Nullable context_default_allocator(void) {
    return exr_default_allocator();
}

static int context_allocator_valid(const exr_allocator *a) {
    return exr_allocator_valid(a);
}

exr_context *_Owned _Nullable exr_context_create(const exr_allocator *alloc,
                                                         exr_result *status) {
    const exr_allocator *a = alloc ? alloc : context_default_allocator();
    if (!a || !context_allocator_valid(a)) {
        if (status) *status = EXR_ERROR_INVALID_ARGUMENT;
        return NULL;
    }
    exr_context *_Owned _Nullable ctx = context_allocate(a);
    if (!ctx) {
        if (status) *status = EXR_ERROR_OUT_OF_MEMORY;
        return NULL;
    }
    ctx->alloc = *a;
    ctx->max_image_bytes = EXR_DEFAULT_RESOURCE_LIMIT;
    ctx->max_file_bytes = EXR_DEFAULT_RESOURCE_LIMIT;
    ctx->max_header_bytes = EXR_DEFAULT_HEADER_LIMIT;
    if (status) *status = EXR_SUCCESS;
    return ctx;
}

exr_result exr_context_set_max_header_bytes(exr_context *ctx,
                                            uint64_t max_bytes) {
    if (!ctx) return EXR_ERROR_INVALID_ARGUMENT;
    ctx->max_header_bytes = max_bytes;
    return EXR_SUCCESS;
}

exr_result exr_context_set_max_image_bytes(exr_context *ctx,
                                           uint64_t max_bytes) {
    if (!ctx) return EXR_ERROR_INVALID_ARGUMENT;
    ctx->max_image_bytes = max_bytes;
    return EXR_SUCCESS;
}

exr_result exr_context_set_max_file_bytes(exr_context *ctx,
                                          uint64_t max_bytes) {
    if (!ctx) return EXR_ERROR_INVALID_ARGUMENT;
    ctx->max_file_bytes = max_bytes;
    return EXR_SUCCESS;
}


void exr_context_destroy_core(exr_context *_Owned _Nullable ctx) {
    if (!ctx) return;
#ifndef EXR_NO_JPH
    exr_jph_context_free(ctx);
#endif
    exr_piz_context_free(ctx);
    {
        exr_allocator ac = *exr_sc_context_alloc(ctx);
        exr_sc_free_context(&ac, _Take(ctx));
    }
}
