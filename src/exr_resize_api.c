/*
 * TinyEXR - exr_resizer_create, the streaming resizer's T ** entry point.
 *
 * Strict Safe C (-fsafe-c) rejects T ** parameters, so this forwarder stays
 * plain C11 while src/exr_resize.c is in the Safe C ratchet. It stores the
 * owned result of exr_resizer_new into the caller's out-parameter.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_internal.h"

exr_result exr_resizer_create(const exr_allocator *a, int sw, int sh, int dw,
                              int dh, int channels, exr_pixel_type io_type,
                              exr_resize_filter filter, exr_edge_mode edge,
                              exr_resizer **out) {
    exr_result rc = EXR_SUCCESS;
    if (out) *out = NULL;
    if (!out) return EXR_ERROR_INVALID_ARGUMENT;
    *out = exr_resizer_new(a, sw, sh, dw, dh, channels, io_type, filter, edge,
                           &rc);
    return rc;
}
