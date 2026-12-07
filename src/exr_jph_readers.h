/*
 * TinyEXR HTJ2K packet and entropy reader interfaces.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_JPH_READERS_H_
#define TINYEXR_EXR_JPH_READERS_H_

#include "safec.h"
#include "exr.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef struct _View exr_jph_bitreader {
    size_t size, pos;
    const uint8_t *_Nullable __counted_by_or_null(size) data;
    uint64_t bits;
    unsigned bit_count;
    int prev_ff;
} exr_jph_bitreader;

exr_jph_bitreader exr_jph_bitreader_make(
    const uint8_t *_Nullable __counted_by_or_null(size) data, size_t size);
exr_result exr_jph_bitreader_read(exr_jph_bitreader *br, unsigned nbits,
                                  uint32_t *out);
void exr_jph_bitreader_align(exr_jph_bitreader *br);
exr_result exr_jph_packet_read_pass_count(exr_jph_bitreader *br,
                                          uint32_t *raw_passes,
                                          uint32_t *active_passes,
                                          uint32_t *placeholder_groups);
exr_result exr_jph_packet_read_pass_lengths(exr_jph_bitreader *br,
                                            uint32_t active_passes,
                                            uint32_t placeholder_groups,
                                            uint32_t *_Nullable __counted_by_or_null(2) lengths);

typedef struct _View exr_jph_ht_forward_reader {
    size_t size, pos;
    const uint8_t *_Nullable __counted_by_or_null(size) data;
    uint64_t bits;
    unsigned bit_count;
    uint8_t fill_byte;
    int prev_ff;
} exr_jph_ht_forward_reader;

typedef struct _View exr_jph_ht_reverse_reader {
    size_t size, pos;
    const uint8_t *_Nullable __counted_by_or_null(size) data;
    uint64_t bits;
    unsigned bit_count;
    int unstuff;
    int zero_fill;
} exr_jph_ht_reverse_reader;

typedef struct _View exr_jph_mel_reader {
    size_t size, pos;
    const uint8_t *_Nullable __counted_by_or_null(size) data;
    uint64_t bits;
    unsigned bit_count;
    int prev_ff;
    int k;
} exr_jph_mel_reader;

exr_jph_ht_forward_reader exr_jph_ht_forward_make(
    const uint8_t *_Nullable __counted_by_or_null(size) data, size_t size, uint8_t fill_byte);
exr_result exr_jph_ht_forward_read(exr_jph_ht_forward_reader *r,
                                   unsigned nbits, uint32_t *out);
exr_jph_ht_reverse_reader exr_jph_ht_reverse_make(
    const uint8_t *_Nullable __counted_by_or_null(size) data, size_t size, int initial_unstuff, int zero_fill);
exr_result exr_jph_ht_reverse_read(exr_jph_ht_reverse_reader *r,
                                   unsigned nbits, uint32_t *out);
exr_jph_mel_reader exr_jph_mel_make(
    const uint8_t *_Nullable __counted_by_or_null(size) data, size_t size);
exr_result exr_jph_mel_get_run(exr_jph_mel_reader *r, uint32_t *zero_run,
                               int *has_one);

#define EXR_JPH_TAGTREE_MAX_LEVELS 32

typedef struct {
    uint32_t value;
    uint8_t known;
} JphTagNode;

typedef struct exr_jph_tag_tree {
    uint32_t num_levels;
    uint32_t width[EXR_JPH_TAGTREE_MAX_LEVELS];
    uint32_t height[EXR_JPH_TAGTREE_MAX_LEVELS];
    size_t offset[EXR_JPH_TAGTREE_MAX_LEVELS];
    size_t node_count;
    JphTagNode *_Owned _Nullable __counted_by_or_null(node_count) nodes;
} exr_jph_tag_tree;

exr_result exr_jph_tag_tree_init(const exr_allocator *a,
                                 exr_jph_tag_tree *tree, uint32_t width,
                                 uint32_t height);
void exr_jph_tag_tree_free(const exr_allocator *a, exr_jph_tag_tree *_Empties tree);
exr_result exr_jph_tag_tree_decode(exr_jph_tag_tree *tree,
                                   exr_jph_bitreader *br, uint32_t leaf_x,
                                   uint32_t leaf_y, uint32_t threshold,
                                   uint32_t *out_value);

exr_result jph_tag_tree_prepare(const exr_allocator *a, exr_jph_tag_tree *tree,
                                uint32_t width, uint32_t height);
exr_result jph_tag_tree_build_values(exr_jph_tag_tree *tree,
    const uint32_t *__counted_by(leaf_count) leaf_values, size_t leaf_count);

exr_result jph_bitreader_terminate_packet(exr_jph_bitreader *br);

/* Packet headers use the tag trees as a stream of single bits.  Keep the
 * public/general reader above as the source of truth, but avoid its variable
 * width mask and call overhead in the decoder's validated hot path. */
static inline exr_result jph_packet_read_bit(exr_jph_bitreader *br,
                                             uint32_t *out) {
    uint8_t byte;
    unsigned nbits;
    if (!out) return EXR_ERROR_INVALID_ARGUMENT;
    if (br->bit_count == 0u) {
        if (!br->data || br->pos >= br->size) return EXR_ERROR_CORRUPT;
        byte = br->data[br->pos++];
        nbits = 8u;
        if (br->prev_ff) {
            if (byte & 0x80u) return EXR_ERROR_CORRUPT;
            byte = (uint8_t)(byte & 0x7fu);
            nbits = 7u;
        }
        br->bits = byte;
        br->bit_count = nbits;
        br->prev_ff = (byte == 0xffu && nbits == 8u);
    }
    *out = (uint32_t)((br->bits >> (br->bit_count - 1u)) & 1u);
    --br->bit_count;
    if (br->bit_count == 0u) br->bits = 0u;
    else br->bits &= (UINT64_C(1) << br->bit_count) - 1u;
    return EXR_SUCCESS;
}

static inline uint32_t jph_bit_length_u32(uint32_t v) {
    uint32_t n = 0;
    while (v) {
        n++;
        v >>= 1u;
    }
    return n;
}

/* The packet parser has already checked the band and codeblock geometry, so
 * the leaf coordinates and tree storage are known-valid here.  Keeping this
 * private variant inline removes the public API validation and lets the
 * compiler fold the small path/index loops into the precinct traversal. */
static inline exr_result jph_packet_tag_tree_decode_path(
    exr_jph_tag_tree *tree, exr_jph_bitreader *br,
    const size_t *__counted_by(EXR_JPH_TAGTREE_MAX_LEVELS) path, uint32_t threshold,
    uint32_t *out_value) {
    uint32_t level, low = 0u;
    if (!tree->nodes) return EXR_ERROR_INVALID_ARGUMENT;

    for (level = tree->num_levels; level > 0u; --level) {
        uint32_t li = level - 1u;
        size_t idx = path[li];
        if (tree->nodes[idx].value < low) tree->nodes[idx].value = low;
        while (tree->nodes[idx].value < threshold && !tree->nodes[idx].known) {
            uint32_t bit;
            exr_result rc = jph_packet_read_bit(br, &bit);
            if (rc != EXR_SUCCESS) return rc;
            if (bit) tree->nodes[idx].known = 1u;
            else tree->nodes[idx].value++;
        }
        low = tree->nodes[idx].value;
    }
    *out_value = low;
    return EXR_SUCCESS;
}

exr_result jph_validate_ht_codeblock_segments(
    const uint8_t *__counted_by(data_size) data, size_t data_size,
    uint32_t missing_msbs, uint32_t active_passes, uint32_t length0,
    uint32_t length1, uint32_t width, uint32_t height);

/* x86 backend. The caller dispatches only after a runtime capability check. */
exr_result jph_validate_forward_stuffing_avx2(
    const uint8_t *__counted_by(size) data, size_t size, uint8_t max_after_ff);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif
