/*
 * TinyEXR HTJ2K bounded chunk and packet writer.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_JPH_WRITER_H_
#define TINYEXR_EXR_JPH_WRITER_H_

#include "exr_jph_readers.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

typedef struct _View {
    size_t size, pos;
    uint8_t *__counted_by(size) data;
} JphWriter;

typedef struct {
    uint8_t cur, used, prev_ff;
} JphPacketBits;

JphWriter jph_writer_make(uint8_t *__counted_by(size) data, size_t size);
/* kmax[f] is file channel f's K_max: QCD carries the smallest, and each
 * component with another one gets a QCC. */
exr_result jph_write_headers(JphWriter *w, uint32_t width, uint32_t height,
    const exr_channel *__counted_by(count) channels, size_t count,
    const uint16_t *__counted_by(count) map, int mc_trans,
    const uint8_t *__counted_by(count) kmax, size_t *sot);
exr_result jph_finish_codestream(JphWriter *w, size_t sot);
exr_result jph_writer_bytes(JphWriter *w, const uint8_t *__counted_by(size) bytes, size_t size);

exr_result jph_packet_put_bit(JphWriter *w, JphPacketBits *bw, uint32_t bit);
exr_result jph_packet_put_zeros(JphWriter *w, JphPacketBits *bw, uint32_t nbits);
exr_result jph_packet_writer_finish(JphWriter *w, JphPacketBits *bw);
exr_result jph_packet_write_tag_tree_leaf(JphWriter *w, JphPacketBits *bw,
                                                 exr_jph_tag_tree *tree,
                                                 uint32_t leaf_x,
                                                 uint32_t leaf_y,
                                                 int is_mmsb);
exr_result jph_packet_write_pass_lengths(JphWriter *w, JphPacketBits *bw,
                                                uint32_t length0,
                                                uint32_t length1,
                                                uint32_t active_passes);
#endif
