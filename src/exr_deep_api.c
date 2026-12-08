/*
 * TinyEXR - deep encode entry points that return buffers through uint8_t **.
 *
 * Strict Safe C (-fsafe-c) rejects T ** parameters, so these forwarders stay
 * plain C11 while src/exr_deep.c is checked. They unpack the owned
 * exr_out_buf results of the *_ob cores.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_internal.h"

exr_result exr_deep_encode_block(const exr_allocator *a, exr_compression comp,
                                 const exr_part *part, const uint64_t *prefix,
                                 int y0, int nlines, uint8_t **packed_off,
                                 size_t *packed_off_size,
                                 uint64_t *unpacked_off_size,
                                 uint8_t **packed_samp, size_t *packed_samp_size,
                                 uint64_t *unpacked_samp_size) {
    exr_out_buf off = {0}, samp = {0};
    exr_result rc = exr_deep_encode_block_ob(a, comp, part, prefix, y0, nlines,
                                             &off, unpacked_off_size, &samp,
                                             unpacked_samp_size);
    *packed_off = off.data;
    *packed_off_size = off.size;
    *packed_samp = samp.data;
    *packed_samp_size = samp.size;
    return rc;
}

exr_result exr_deep_encode_tile(const exr_allocator *a, exr_compression comp,
                                const exr_part *part, const uint64_t *prefix,
                                int x0, int y0, int tile_w, int tile_h,
                                uint8_t **packed_off, size_t *packed_off_size,
                                uint64_t *unpacked_off_size, uint8_t **packed_samp,
                                size_t *packed_samp_size,
                                uint64_t *unpacked_samp_size) {
    exr_out_buf off = {0}, samp = {0};
    exr_result rc = exr_deep_encode_tile_ob(a, comp, part, prefix, x0, y0, tile_w,
                                            tile_h, &off, unpacked_off_size,
                                            &samp, unpacked_samp_size);
    *packed_off = off.data;
    *packed_off_size = off.size;
    *packed_samp = samp.data;
    *packed_samp_size = samp.size;
    return rc;
}
