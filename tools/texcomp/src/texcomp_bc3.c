/*
 * TinyEXR texcomp - BC3 (DXT5) encoder
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */

#include "safec.h"
#include "texcomp.h"
#include "texcomp_contracts.h"
#include "texcomp_spans.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static void bc3_encode_pair(const uint8_t block[16][4], const uint8_t alpha[16],
                                      uint8_t *__counted_by(16) encoded) {
    tc_encode_bc4_block(alpha, encoded);
    tc_encode_bc1_color_block(block, 0, encoded + 8u);
}

static void bc3_decode_pair(const uint8_t *__counted_by(16) encoded,
                                      uint8_t alpha[16], uint8_t block[16][4]) {
    tc_decode_bc4_block(encoded, alpha);
    tc_decode_bc1_color_block(encoded + 8u, 0, block);
}

tc_result tc_bc3_compress_rgba8(const uint8_t *__counted_by((size_t)height * stride) rgba, uint32_t width,
                                uint32_t height, size_t stride,
                                const tc_bc3_options *opt, uint8_t *__counted_by_or_null(out_size) out_bc3,
                                size_t out_size) {
    size_t bx, by, x, y, xx, yy;
    uint8_t block[16][4];
    uint8_t alpha[16];
    size_t need, off = 0;
    (void)opt;

    if (!rgba || !out_bc3 || !width || !height) return TC_ERROR_INVALID_ARGUMENT;
    size_t image_size = tc_image_span(width, height, stride, 4u);
    if (!image_size) return TC_ERROR_INVALID_ARGUMENT;
    need = tc_bc3_compressed_size(width, height);
    if (!need || out_size < need) return TC_ERROR_INVALID_ARGUMENT;
    const uint8_t *pixels = rgba;

    for (by = 0; by < height; by += 4) {
        for (bx = 0; bx < width; bx += 4) {
            for (yy = 0; yy < 4; ++yy) {
                y = by + yy;
                if (y >= height) y = height - 1u;
                for (xx = 0; xx < 4; ++xx) {
                    const uint8_t *src;
                    x = bx + xx;
                    if (x >= width) x = width - 1u;
                    src = pixels + (size_t)y * stride + (size_t)x * 4u;
                    block[yy * 4u + xx][0] = src[0];
                    block[yy * 4u + xx][1] = src[1];
                    block[yy * 4u + xx][2] = src[2];
                    block[yy * 4u + xx][3] = src[3];
                    alpha[yy * 4u + xx] = src[3];
                }
            }
            /* DXT5: 8-byte BC4 alpha block followed by the 8-byte colour block
             * (always 4-colour mode, so no endpoint-order constraint). */
            bc3_encode_pair(block, alpha, out_bc3 + off);
            off += 16u;
        }
    }
    return TC_SUCCESS;
}

/* --- decode ------------------------------------------------------------- */

tc_result tc_bc3_decompress_rgba8(const uint8_t *__counted_by((((size_t)width + 3u) / 4u) * (((size_t)height + 3u) / 4u) * 16u) bc3, uint32_t width,
                                  uint32_t height, size_t stride,
                                  uint8_t *__counted_by_or_null(out_size) out_rgba, size_t out_size) {
    size_t bxc, bx, by, xx, yy;
    if (!bc3 || !out_rgba || !width || !height) return TC_ERROR_INVALID_ARGUMENT;
    size_t image_size = tc_image_span(width, height, stride, 4u);
    size_t compressed_size = tc_bc3_compressed_size(width, height);
    if (!image_size || out_size < image_size || !compressed_size)
        return TC_ERROR_INVALID_ARGUMENT;
    const uint8_t *blocks = bc3;
    bxc = (size_t)width / 4u + (width % 4u != 0);
    for (by = 0; by < height; by += 4u)
        for (bx = 0; bx < width; bx += 4u) {
            uint8_t px[16][4], alpha[16];
            /* DXT5 block: 8-byte BC4 alpha, then the 8-byte colour block (which
             * is always 4-colour in BC3 -- hence dxt1 = 0). */
            size_t bi = ((size_t)(by / 4u) * bxc + bx / 4u) * 16u;
            bc3_decode_pair(blocks + bi, alpha, px);
            for (yy = 0; yy < 4u && by + yy < height; ++yy)
                for (xx = 0; xx < 4u && bx + xx < width; ++xx) {
                    uint8_t *d = out_rgba + (size_t)(by + yy) * stride +
                                 (size_t)(bx + xx) * 4u;
                    uint32_t t = yy * 4u + xx;
                    d[0] = px[t][0];
                    d[1] = px[t][1];
                    d[2] = px[t][2];
                    d[3] = alpha[t];
                }
        }
    return TC_SUCCESS;
}
