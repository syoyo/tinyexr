/*
 * TinyEXR - exr_lut3d_parse_cube, the color module's float ** entry point.
 *
 * Strict Safe C (-fsafe-c) rejects T ** parameters, so this forwarder stays
 * plain C11 while src/exr_color.c is in the Safe C ratchet. It stores the
 * owned sample array from exr_lut3d_parse_cube_new into *out_owned and points
 * the LUT view at it.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_internal.h"

exr_result exr_lut3d_parse_cube(const exr_allocator *a, const char *text,
                                size_t len, exr_lut3d *out, float **out_owned) {
    exr_result rc = EXR_SUCCESS;
    float *data;
    if (!text || !out || !out_owned) return EXR_ERROR_INVALID_ARGUMENT;
    *out_owned = NULL;
    data = exr_lut3d_parse_cube_new(a, text, len, out, &rc);
    if (rc != EXR_SUCCESS) return rc;
    out->data = data;
    *out_owned = data;
    return EXR_SUCCESS;
}
