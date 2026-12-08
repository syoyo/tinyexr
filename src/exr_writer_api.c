/*
 * TinyEXR - the writer's T ** entry points.
 *
 * Strict Safe C (-fsafe-c) rejects T ** parameters, so these forwarders stay
 * plain C11 while src/exr_writer.c is in the Safe C ratchet. They store the
 * owned results of exr_save_to_memory_ob / exr_writer_new /
 * exr_writer_finalize_ob into the caller's out-parameters.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_internal.h"

exr_result exr_save_to_memory_ctx(exr_context *context, void **out_data,
                                  size_t *out_size, const exr_allocator *alloc,
                                  const exr_image *img,
                                  exr_compression compression) {
    exr_out_buf out = {0};
    exr_result rc;
    if (!out_data || !out_size) return EXR_ERROR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0;
    rc = exr_save_to_memory_ob(context, alloc, img, compression, &out);
    if (rc == EXR_SUCCESS) {
        *out_data = out.data;
        *out_size = out.size;
    }
    return rc;
}

exr_result exr_save_to_memory(void **out_data, size_t *out_size,
                              const exr_allocator *alloc, const exr_image *img,
                              exr_compression compression) {
    return exr_save_to_memory_ctx(NULL, out_data, out_size, alloc, img,
                                  compression);
}

exr_result exr_writer_create_ctx(exr_context *context,
                                 const exr_allocator *alloc,
                                 exr_writer **out) {
    exr_result rc = EXR_SUCCESS;
    if (!out) return EXR_ERROR_INVALID_ARGUMENT;
    *out = exr_writer_new(context, alloc, &rc);
    return rc;
}

exr_result exr_writer_create(const exr_allocator *alloc, exr_writer **out) {
    return exr_writer_create_ctx(NULL, alloc, out);
}

exr_result exr_writer_finalize_to_memory(exr_writer *w, void **out_data,
                                         size_t *out_size) {
    exr_out_buf out = {0};
    exr_result rc;
    if (!w || !out_data || !out_size) return EXR_ERROR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0;
    rc = exr_writer_finalize_ob(w, &out);
    if (rc == EXR_SUCCESS) {
        *out_data = out.data;
        *out_size = out.size;
    }
    return rc;
}
