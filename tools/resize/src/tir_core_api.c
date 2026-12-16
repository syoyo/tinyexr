/*
 * tir - public sampler creation (plain C).
 *
 * The public API hands a tir_sampler back through a `tir_sampler **` out
 * parameter, which strict Safe C rejects; this forwarder fills it from the
 * checked core's tir_sampler_out.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdlib.h>

#include "tir_internal.h"
#include "tir_contracts.h"

/* The default allocator's vtable: plain C so the (legacy, unannotated)
 * tir_allocator function-pointer types need no ownership contract. */
__unsafe static void *tir__malloc_shim(void *user, size_t size) {
    (void)user;
    return malloc(size);
}
__unsafe static void tir__free_shim(void *user, void *ptr) {
    (void)user;
    free(ptr);
}

const tir_allocator *tir__default_allocator(void) {
    static const tir_allocator a = {NULL, tir__malloc_shim, tir__free_shim};
    return &a;
}

tir_result tir_sampler_create(const tir_allocator *a, int src_w, int src_h,
                              int dst_w, int dst_h, int channels,
                              tir_pixel_type src_type, tir_pixel_type dst_type,
                              const tir_options *opt, tir_sampler *_Nullable *__single out) {
    tir_sampler_out o;
    tir_result rc;

    if (out) *out = NULL;
    if (!out) return TIR_ERROR_INVALID_ARGUMENT;
    o.p = NULL;
    rc = tir__sampler_create(a, src_w, src_h, dst_w, dst_h, channels, src_type,
                             dst_type, opt, &o);
    if (rc == TIR_SUCCESS) *out = o.p;
    return rc;
}
