/*
 * TinyEXR texcomp - unified-format bridge trust wrappers.
 *
 * These forwarders call the per-format public encoders through their
 * legacy (unannotated) declarations; the bounds are checked by the
 * public entry points below them.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef TINYEXR_TEXCOMP_UNI_TRUST_H
#define TINYEXR_TEXCOMP_UNI_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe static inline tc_result uni_astc_compress(const uint8_t *rgba, uint32_t width,
                                            uint32_t height, size_t stride,
                                            const tc_astc_options *ao, uint8_t *out,
                                            size_t out_size) {
    return tc_astc_compress_rgba8(rgba, width, height, stride, ao, out, out_size);
}
__unsafe static inline tc_result uni_bc7_compress(const uint8_t *rgba, uint32_t width,
                                           uint32_t height, size_t stride,
                                           const tc_bc7_options *bo, uint8_t *out,
                                           size_t out_size) {
    return tc_bc7_compress_rgba8(rgba, width, height, stride, bo, out, out_size);
}
__unsafe static inline tc_result uni_bc1_compress(const uint8_t *rgba, uint32_t width,
                                           uint32_t height, size_t stride,
                                           const tc_bc1_options *b1o, uint8_t *out,
                                           size_t out_size) {
    return tc_bc1_compress_rgba8(rgba, width, height, stride, b1o, out, out_size);
}
__unsafe static inline tc_result uni_etc2_compress(const uint8_t *rgba, uint32_t width,
                                            uint32_t height, size_t stride,
                                            const tc_etc2_options *eo, uint8_t *out,
                                            size_t out_size) {
    return tc_etc2_compress_rgba8(rgba, width, height, stride, eo, out, out_size);
}
__unsafe static inline int uni_decode_block(const uint8_t *__counted_by(n) blocks, size_t n,
                                     size_t off, uint8_t *tmp) {
    (void)n; /* bound only under Safe C; off + 16 <= n by the loop */
    return tc_astc_decode_block_rgba8(blocks + off, 4, 4, tmp);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_TEXCOMP_UNI_TRUST_H */
