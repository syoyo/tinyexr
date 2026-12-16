/*
 * TinyEXR texcomp - byte ranges for strided images and compressed blocks.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_TEXCOMP_SPANS_H_
#define TINYEXR_TEXCOMP_SPANS_H_

#include "safec.h"
#include "texcomp_internal.h"

#include <string.h>

/* EAC alpha block shared by the EAC and ETC2 encoders. */
uint64_t tc_encode_eac_alpha(const uint8_t *__counted_by(16) alpha);

static inline int tc_span_mul_ovf(size_t a, size_t b, size_t *out) {
    if (a && b > SIZE_MAX / a) return 1;
    *out = a * b;
    return 0;
}

/* The final row only needs room for its pixels. A zero span is invalid. */
static inline size_t tc_image_span(uint32_t width, uint32_t height,
                                            size_t stride, size_t pixel_bytes) {
    size_t row, preceding;
    if (!width || !height || tc_span_mul_ovf(width, pixel_bytes, &row) || stride < row ||
        tc_span_mul_ovf(height - 1u, stride, &preceding) || row > SIZE_MAX - preceding)
        return 0;
    return preceding + row;
}

/* Existing input APIs require a complete buffer for their dimensions. */
static inline const uint8_t *__counted_by(size)
tc_input_span(const uint8_t *input, size_t size) {
    (void)size;
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, input, size); }
}

__unsafe static inline void tc_store_block_word(uint8_t *__counted_by(8) dst,
                                                 uint64_t word) {
    tc_wr_u64(dst, word);
}

/* Store a fixed-size value through a byte view whose capacity the caller has
 * already checked against the destination buffer. */
__unsafe static inline void tc_store_bytes(uint8_t *__unsafe_indexable dst,
                                            const void *__sized_by(n) src,
                                            size_t n) {
    uint8_t *__bidi_indexable d =
        __unsafe_forge_bidi_indexable(uint8_t *, dst, n);
    memcpy(d, src, n);
}

/* Load a fixed-size value from a bounded byte view (no type punning through a
 * pointer cast, and no alignment assumption on the source). */
static inline void tc_load_bytes(void *__sized_by(n) dst,
                                 const uint8_t *__counted_by(n) src,
                                 size_t n) {
    memcpy(dst, src, n);
}

#endif /* TINYEXR_TEXCOMP_SPANS_H_ */
