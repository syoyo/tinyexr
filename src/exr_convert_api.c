/*
 * TinyEXR - exr_part_to_rgba_float / exr_part_yc_to_rgba_float, the float **
 * entry points of the convert module.
 *
 * Strict Safe C (-fsafe-c) rejects T ** parameters, so these forwarders stay
 * plain C11 while src/exr_convert.c is in the Safe C ratchet. They store the
 * owned buffer returned by the *_new cores into the caller's out-parameter.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_internal.h"

exr_result exr_part_to_rgba_float(const exr_allocator *a, const exr_part *part,
                                  float **out, int *out_width, int *out_height,
                                  int *out_channels) {
    exr_result rc = EXR_SUCCESS;
    int w = 0, h = 0, c = 0;
    if (out) *out = NULL;
    if (!out) return EXR_ERROR_INVALID_ARGUMENT;
    *out = exr_part_to_rgba_float_new(a, part, &w, &h, &c, &rc);
    if (rc == EXR_SUCCESS) {
        if (out_width) *out_width = w;
        if (out_height) *out_height = h;
        if (out_channels) *out_channels = c;
    }
    return rc;
}

exr_result exr_part_yc_to_rgba_float(const exr_allocator *a,
                                     const exr_part *part, float **out,
                                     int *out_width, int *out_height) {
    exr_result rc = EXR_SUCCESS;
    int w = 0, h = 0;
    if (out) *out = NULL;
    if (!out) return EXR_ERROR_INVALID_ARGUMENT;
    *out = exr_part_yc_to_rgba_float_new(a, part, &w, &h, &rc);
    if (rc == EXR_SUCCESS) {
        if (out_width) *out_width = w;
        if (out_height) *out_height = h;
    }
    return rc;
}

/* Store helpers for the checked convert core: field stores of differently
 * typed allocations are plain-C territory. */
void exr_convert_zero_part(exr_part *p) { *p = (exr_part){0}; }

int exr_convert_set_part_channels(exr_part *p, const exr_allocator *a, int channels) {
    p->header.channels =
        (exr_channel *)exr_calloc(a, (size_t)channels, sizeof(exr_channel));
    return p->header.channels != NULL;
}

int exr_convert_set_part_images(exr_part *p, const exr_allocator *a, int channels) {
    p->images = (void **)exr_calloc(a, (size_t)channels, sizeof(void *));
    return p->images != NULL;
}

void exr_convert_set_image(exr_part *p, int32_t c, void *_Owned _Nullable plane) {
    int32_t n = p->header.num_channels;
    if (c < 0 || c >= n || !p->images) return;
    p->images[c] = plane;
}
