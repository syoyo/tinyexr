/*
 * TinyEXR - CUDA backend stubs that take T ** out-parameters.
 *
 * Built only when EXR_USE_CUDA is off, beside the stub half of
 * src/exr_gpu_cuda.c. Strict Safe C (-fsafe-c) rejects T ** parameters, so these
 * three forwarding functions stay plain C11 while the rest of the stub backend
 * is in the Safe C ratchet. With EXR_USE_CUDA the real definitions in
 * src/exr_gpu_cuda.c are used and this file is empty.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_gpu.h"

#ifndef EXR_USE_CUDA

exr_result exr_gpu_context_create(const exr_allocator *alloc,
                                  const exr_gpu_options *opts,
                                  exr_gpu_context **out) {
    (void)alloc;
    (void)opts;
    if (out) *out = NULL;
    return EXR_ERROR_UNSUPPORTED;
}

exr_result exr_gpu_save_to_memory(exr_gpu_context *ctx, void **out_data,
                                  size_t *out_size, const exr_allocator *alloc,
                                  const exr_image *img, exr_compression comp) {
    (void)ctx;
    return exr_save_to_memory(out_data, out_size, alloc, img, comp);
}

exr_result exr_gpu_part_to_rgba_float(exr_gpu_context *ctx, const exr_allocator *a,
                                      const exr_part *part, float **out, int *ow,
                                      int *oh, int *oc) {
    (void)ctx;
    return exr_part_to_rgba_float(a, part, out, ow, oh, oc);
}

#else
/* ISO C requires a translation unit to declare something. */
typedef int exr_gpu_api_unused;
#endif /* EXR_USE_CUDA */
