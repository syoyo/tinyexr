/*
 * TinyEXR - Vulkan backend stubs that take T ** out-parameters.
 *
 * Built only when EXR_USE_VULKAN is off, beside the stub half of
 * src/exr_vk_vulkan.c. Strict Safe C (-fsafe-c) rejects T ** parameters, so these
 * three forwarding functions stay plain C11 while the rest of the stub backend
 * is in the Safe C ratchet. With EXR_USE_VULKAN the real definitions in
 * src/exr_vk_vulkan.c are used and this file is empty.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_vk.h"

#ifndef EXR_USE_VULKAN

exr_result exr_vk_context_create(const exr_allocator *a, const exr_vk_options *o,
                                 exr_vk_context **out) {
    (void)a;
    (void)o;
    if (out) *out = NULL;
    return EXR_ERROR_UNSUPPORTED;
}

exr_result exr_vk_save_to_memory(exr_vk_context *c, void **d, size_t *s,
                                 const exr_allocator *a, const exr_image *i,
                                 exr_compression k) {
    (void)c;
    return exr_save_to_memory(d, s, a, i, k);
}

exr_result exr_vk_part_to_rgba_float(exr_vk_context *c, const exr_allocator *a,
                                     const exr_part *p, float **o, int *w,
                                     int *h, int *ch) {
    (void)c;
    return exr_part_to_rgba_float(a, p, o, w, h, ch);
}

#else
/* ISO C requires a translation unit to declare something. */
typedef int exr_vk_api_unused;
#endif /* EXR_USE_VULKAN */
