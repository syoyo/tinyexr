/*
 * TinyEXR HTJ2K packet and entropy readers.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_readers.h"
#include "exr_jph_entropy_reader.h"
#include "exr_safec_helpers.h"

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
static inline int jph_word_has_ff(uint64_t v) {
    uint64_t x = ~v; /* 0x00 in each lane that held 0xFF */
    return ((x - UINT64_C(0x0101010101010101)) & ~x &
            UINT64_C(0x8080808080808080)) != 0u;
}
#endif

static inline uint64_t jph_unstuff_bits(
    const uint8_t *__counted_by(size) data, uint32_t size,
    uint64_t *__counted_by(words) out, size_t words) {
    uint64_t nbits = 0u;
    uint32_t idx, prevff = 0u;
    if (words < jph_magsgn_words(size)) return 0;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    /* Common-case fast path: with no 0xFF byte every byte contributes 8 bits at
     * a byte-aligned offset, so the host-order bit buffer is byte-identical to
     * the input. Copy and scan in one pass; the general bit packer overwrites
     * the partial copy if a stuffed byte appears. */
    {
        uint32_t i = 0u;
        for (; size - i >= 8u; i += 8u) {
            uint64_t v;
            memcpy(&v, data + i, 8u);
            out[i >> 3u] = v;
            if (jph_word_has_ff(v)) {
                goto slow_unstuff;
            }
        }
        uint64_t tail = 0;
        uint32_t tail_start = i;
        for (; i < size; ++i) {
            uint8_t b = data[i];
            if (b == 0xFFu) goto slow_unstuff;
            tail |= (uint64_t)b << ((i - tail_start) * 8u);
        }
        out[tail_start >> 3u] = tail;
        return (uint64_t)size * 8u;
    }
slow_unstuff:
#endif
    /* Slow path (stuffed stream): accumulate bits in a register and flush whole
     * words, instead of a per-byte read-modify-write of out[] plus a split-store
     * branch. `acc` holds the `accbits` not-yet-flushed low bits of word `w`. */
    {
        uint64_t acc = 0u;
        uint32_t accbits = 0u;
        size_t w = 0u;
        size_t out_words = jph_magsgn_words(size);
        for (idx = 0u; idx < size; ++idx) {
            uint8_t b = data[idx];
            uint32_t ub = prevff ? 7u : 8u;
            uint64_t uv = (uint64_t)(b & (uint8_t)((1u << ub) - 1u));
            uint32_t old = accbits;
            acc |= uv << old;
            accbits += ub;
            nbits += ub;
            if (accbits >= 64u) {
                out[w++] = acc;
                accbits -= 64u;
                /* carry the bits of uv that didn't fit (shift is 1..8 here). */
                acc = accbits ? (uv >> (64u - old)) : 0u;
            }
            prevff = (b == 0xffu) ? 1u : 0u;
        }
        if (accbits) out[w++] = acc;
        if (w < out_words) memset(out + w, 0, (out_words - w) * sizeof(uint64_t));
    }
    return nbits;
}

/* Number of bytes preceding the next cursor aligned to a four-byte word.
 * Do the alignment on integer addresses even when no bytes remain. */
static inline unsigned jph_vlc_alignment(const JphVlcRev *v) {
    return 1u + (unsigned)(((uintptr_t)v->data + v->pos - 1u) & 3u);
}

JphFrwd64 jph_frwd64_make(
    const uint8_t *__counted_by(size) data, size_t size, uint8_t fill) {
    JphFrwd64 r = {.data = data, .size = size};
    jph_frwd64_read8(&r, fill);
    return r;
}

JphMagSgn jph_forward_bits_make(
    uint64_t *__counted_by(words) bitbuf, size_t words,
    const uint8_t *__counted_by(size) data, uint32_t size, uint8_t fill) {
    JphMagSgn reader = {
        .buf = bitbuf, .words = words,
        .fill_word = fill ? UINT64_MAX : UINT64_C(0)
    };
    reader.real_bits = jph_unstuff_bits(data, size, bitbuf, words);
    return reader;
}

JphVlcRev jph_vlc_rev_make(
    const uint8_t *__counted_by(size) data, size_t size, size_t scup, int use_avx2) {
    JphVlcRev reader = {.data = data, .size = size, .use_avx2 = use_avx2};
    if (scup < 2u || scup > size) return reader;
    reader.min_pos = size - scup;
    reader.pos = size - 2u;
    uint8_t byte = data[reader.pos];
    reader.tmp = (uint64_t)(byte >> 4u);
    reader.bits = 4u - ((reader.tmp & 7u) == 7u);
    reader.unstuff = (byte | 0x0Fu) > 0x8Fu;

    unsigned align = jph_vlc_alignment(&reader);
    for (unsigned i = 0; i < align && reader.pos > reader.min_pos; ++i) {
        byte = data[--reader.pos];
        jph_vlc_rev_add_byte(&reader, byte);
    }
    if (reader.bits <= 32u) jph_vlc_rev_read(&reader);
    return reader;
}

JphVlcRev jph_mrp_rev_make(
    const uint8_t *__counted_by(size) data, size_t size, int use_avx2) {
    JphVlcRev reader = {
        .data = data, .size = size, .pos = size, .unstuff = 1u, .use_avx2 = use_avx2
    };
    unsigned align = jph_vlc_alignment(&reader);
    for (unsigned i = 0; i < align; ++i) {
        uint8_t byte = reader.pos > 0u ? data[--reader.pos] : 0u;
        jph_vlc_rev_add_byte(&reader, byte);
    }
    jph_vlc_rev_read(&reader);
    return reader;
}

exr_jph_bitreader exr_jph_bitreader_make(const uint8_t *_Nullable __counted_by_or_null(size) data,
                                         size_t size) {
    return (exr_jph_bitreader){.size = size, .data = data};
}

static exr_result jph_bitreader_fill(exr_jph_bitreader *br, unsigned need) {
    while (br->bit_count < need) {
        uint8_t byte;
        unsigned nbits = 8;
        if (!br->data || br->pos >= br->size) return EXR_ERROR_CORRUPT;
        byte = br->data[br->pos++];
        if (br->prev_ff) {
            if (byte & 0x80u) return EXR_ERROR_CORRUPT;
            nbits = 7;
            byte = (uint8_t)(byte & 0x7fu);
        }
        if (br->bit_count + nbits > 64u) return EXR_ERROR_CORRUPT;
        br->bits = (br->bits << nbits) | (uint64_t)byte;
        br->bit_count += nbits;
        br->prev_ff = (byte == 0xffu && nbits == 8u);
    }
    return EXR_SUCCESS;
}

exr_result exr_jph_bitreader_read(exr_jph_bitreader *br, unsigned nbits,
                                  uint32_t *out) {
    exr_result rc;
    uint64_t mask;
    if (!out || nbits > 32u) return EXR_ERROR_INVALID_ARGUMENT;
    if (nbits == 0) {
        *out = 0;
        return EXR_SUCCESS;
    }
    rc = jph_bitreader_fill(br, nbits);
    if (rc != EXR_SUCCESS) return rc;
    mask = (nbits == 32u) ? UINT64_C(0xffffffff) : ((UINT64_C(1) << nbits) - 1u);
    *out = (uint32_t)((br->bits >> (br->bit_count - nbits)) & mask);
    br->bit_count -= nbits;
    if (br->bit_count == 0) br->bits = 0;
    else br->bits &= ((UINT64_C(1) << br->bit_count) - 1u);
    return EXR_SUCCESS;
}

void exr_jph_bitreader_align(exr_jph_bitreader *br) {
    unsigned drop;
    drop = br->bit_count & 7u;
    if (drop) {
        br->bit_count -= drop;
        if (br->bit_count == 0) br->bits = 0;
        else br->bits &= ((UINT64_C(1) << br->bit_count) - 1u);
    }
}

exr_jph_ht_forward_reader exr_jph_ht_forward_make(
    const uint8_t *_Nullable __counted_by_or_null(size) data, size_t size, uint8_t fill_byte) {
    return (exr_jph_ht_forward_reader){.size = size, .data = data, .fill_byte = fill_byte};
}

static exr_result jph_ht_forward_fill(exr_jph_ht_forward_reader *r,
                                      unsigned need) {
    while (r->bit_count < need) {
        uint8_t byte;
        unsigned nbits = 8;
        int have_data = 0;
        if (r->data && r->pos < r->size) {
            byte = r->data[r->pos++];
            have_data = 1;
        } else {
            byte = r->fill_byte;
        }
        if (r->prev_ff) {
            if (have_data && (byte & 0x80u)) return EXR_ERROR_CORRUPT;
            byte &= 0x7fu;
            nbits = 7;
        }
        if (r->bit_count + nbits > 64u) return EXR_ERROR_CORRUPT;
        r->bits |= (uint64_t)byte << r->bit_count;
        r->bit_count += nbits;
        r->prev_ff = (nbits == 8u && byte == 0xffu);
    }
    return EXR_SUCCESS;
}

exr_result exr_jph_ht_forward_read(exr_jph_ht_forward_reader *r,
                                   unsigned nbits, uint32_t *out) {
    exr_result rc;
    uint64_t mask;
    if (!out || nbits > 32u) return EXR_ERROR_INVALID_ARGUMENT;
    if (nbits == 0) {
        *out = 0;
        return EXR_SUCCESS;
    }
    rc = jph_ht_forward_fill(r, nbits);
    if (rc != EXR_SUCCESS) return rc;
    mask = (nbits == 32u) ? UINT64_C(0xffffffff) : ((UINT64_C(1) << nbits) - 1u);
    *out = (uint32_t)(r->bits & mask);
    r->bits >>= nbits;
    r->bit_count -= nbits;
    return EXR_SUCCESS;
}

exr_jph_ht_reverse_reader exr_jph_ht_reverse_make(
    const uint8_t *_Nullable __counted_by_or_null(size) data, size_t size, int initial_unstuff, int zero_fill) {
    return (exr_jph_ht_reverse_reader){.size = size, .data = data, .pos = data ? size : 0,
                  .unstuff = initial_unstuff != 0, .zero_fill = zero_fill != 0};
}

static exr_result jph_ht_reverse_fill(exr_jph_ht_reverse_reader *r,
                                      unsigned need) {
    while (r->bit_count < need) {
        uint8_t byte = 0;
        unsigned nbits = 8;
        if (r->data && r->pos != 0) byte = r->data[--r->pos];
        else if (!r->zero_fill) byte = 0;
        if (r->unstuff && ((byte & 0x7fu) == 0x7fu)) {
            if (byte & 0x80u) return EXR_ERROR_CORRUPT;
            nbits = 7;
        }
        if (r->bit_count + nbits > 64u) return EXR_ERROR_CORRUPT;
        r->bits |= (uint64_t)(byte & ((1u << nbits) - 1u)) << r->bit_count;
        r->bit_count += nbits;
        r->unstuff = byte > 0x8fu;
    }
    return EXR_SUCCESS;
}

exr_result exr_jph_ht_reverse_read(exr_jph_ht_reverse_reader *r,
                                   unsigned nbits, uint32_t *out) {
    exr_result rc;
    uint64_t mask;
    if (!out || nbits > 32u) return EXR_ERROR_INVALID_ARGUMENT;
    if (nbits == 0) {
        *out = 0;
        return EXR_SUCCESS;
    }
    rc = jph_ht_reverse_fill(r, nbits);
    if (rc != EXR_SUCCESS) return rc;
    mask = (nbits == 32u) ? UINT64_C(0xffffffff) : ((UINT64_C(1) << nbits) - 1u);
    *out = (uint32_t)(r->bits & mask);
    r->bits >>= nbits;
    r->bit_count -= nbits;
    return EXR_SUCCESS;
}

exr_jph_mel_reader exr_jph_mel_make(
    const uint8_t *_Nullable __counted_by_or_null(size) data, size_t size) {
    return (exr_jph_mel_reader){.size = size, .data = data};
}

static exr_result jph_mel_read_bits(exr_jph_mel_reader *r, unsigned nbits,
                                    uint32_t *out) {
    uint64_t mask;
    if (!out || nbits > 32u) return EXR_ERROR_INVALID_ARGUMENT;
    while (r->bit_count < nbits) {
        uint8_t byte;
        unsigned add_bits = 8;
        if (r->data && r->pos < r->size) {
            byte = r->data[r->pos++];
            if (r->pos == r->size) byte |= 0x0fu;
        } else {
            byte = 0xffu;
        }
        if (r->prev_ff) {
            if (byte > 0x8fu) return EXR_ERROR_CORRUPT;
            byte &= 0x7fu;
            add_bits = 7;
        }
        if (r->bit_count + add_bits > 64u) return EXR_ERROR_CORRUPT;
        r->bits = (r->bits << add_bits) | (uint64_t)byte;
        r->bit_count += add_bits;
        r->prev_ff = (add_bits == 8u && byte == 0xffu);
    }
    if (nbits == 0) {
        *out = 0;
        return EXR_SUCCESS;
    }
    mask = (nbits == 32u) ? UINT64_C(0xffffffff) : ((UINT64_C(1) << nbits) - 1u);
    *out = (uint32_t)((r->bits >> (r->bit_count - nbits)) & mask);
    r->bit_count -= nbits;
    if (r->bit_count == 0) r->bits = 0;
    else r->bits &= ((UINT64_C(1) << r->bit_count) - 1u);
    return EXR_SUCCESS;
}

exr_result exr_jph_mel_get_run(exr_jph_mel_reader *r, uint32_t *zero_run,
                               int *has_one) {
    static const uint8_t mel_exp[13] = {
        0, 0, 0, 1, 1, 1, 2, 2, 2, 3, 3, 4, 5
    };
    uint32_t bit = 0, v = 0;
    uint8_t eval;
    exr_result rc;
    if (!zero_run || !has_one || r->k < 0 || r->k > 12)
        return EXR_ERROR_INVALID_ARGUMENT;
    eval = mel_exp[r->k];
    rc = jph_mel_read_bits(r, 1, &bit);
    if (rc != EXR_SUCCESS) return rc;
    if (bit) {
        *zero_run = (1u << eval) - 1u;
        *has_one = 0;
        if (r->k < 12) r->k++;
        return EXR_SUCCESS;
    }
    if (eval) {
        rc = jph_mel_read_bits(r, eval, &v);
        if (rc != EXR_SUCCESS) return rc;
    }
    *zero_run = v;
    *has_one = 1;
    if (r->k > 0) r->k--;
    return EXR_SUCCESS;
}

exr_result exr_jph_packet_read_pass_count(exr_jph_bitreader *br,
                                          uint32_t *raw_passes,
                                          uint32_t *active_passes,
                                          uint32_t *placeholder_groups) {
    uint32_t bit = 0, passes = 1, groups;
    exr_result rc;
    if (!raw_passes || !active_passes || !placeholder_groups)
        return EXR_ERROR_INVALID_ARGUMENT;

    rc = exr_jph_bitreader_read(br, 1, &bit);
    if (rc != EXR_SUCCESS) return rc;
    if (bit) {
        passes = 2;
        rc = exr_jph_bitreader_read(br, 1, &bit);
        if (rc != EXR_SUCCESS) return rc;
        if (bit) {
            rc = exr_jph_bitreader_read(br, 2, &bit);
            if (rc != EXR_SUCCESS) return rc;
            passes = 3u + bit;
            if (bit == 3u) {
                rc = exr_jph_bitreader_read(br, 5, &bit);
                if (rc != EXR_SUCCESS) return rc;
                passes = 6u + bit;
                if (bit == 31u) {
                    rc = exr_jph_bitreader_read(br, 7, &bit);
                    if (rc != EXR_SUCCESS) return rc;
                    passes = 37u + bit;
                }
            }
        }
    }

    groups = (passes - 1u) / 3u;
    *raw_passes = passes;
    *placeholder_groups = groups;
    *active_passes = passes - groups * 3u;
    if (*active_passes == 0u || *active_passes > 3u) return EXR_ERROR_CORRUPT;
    return EXR_SUCCESS;
}

exr_result exr_jph_packet_read_pass_lengths(exr_jph_bitreader *br,
                                            uint32_t active_passes,
                                            uint32_t placeholder_groups,
                                            uint32_t *_Nullable __counted_by_or_null(2) lengths) {
    uint32_t bit = 1, lblock = 3, nbits, v;
    exr_result rc;
    if (!lengths) return EXR_ERROR_INVALID_ARGUMENT;
    if (active_passes == 0u || active_passes > 3u)
        return EXR_ERROR_INVALID_ARGUMENT;
    lengths[0] = 0;
    lengths[1] = 0;

    while (bit) {
        rc = exr_jph_bitreader_read(br, 1, &bit);
        if (rc != EXR_SUCCESS) return rc;
        if (bit) {
            lblock++;
            if (lblock > 32u) return EXR_ERROR_CORRUPT;
        }
    }

    nbits = lblock + jph_bit_length_u32(placeholder_groups + 1u) - 1u;
    if (nbits > 32u) return EXR_ERROR_CORRUPT;
    rc = exr_jph_bitreader_read(br, nbits, &v);
    if (rc != EXR_SUCCESS) return rc;
    if (v < 2u || v >= 65535u) return EXR_ERROR_CORRUPT;
    lengths[0] = v;

    if (active_passes > 1u) {
        nbits = lblock + (active_passes > 2u ? 1u : 0u);
        if (nbits > 32u) return EXR_ERROR_CORRUPT;
        rc = exr_jph_bitreader_read(br, nbits, &v);
        if (rc != EXR_SUCCESS) return rc;
        if (v >= 2047u) return EXR_ERROR_CORRUPT;
        lengths[1] = v;
    }
    return EXR_SUCCESS;
}

exr_result jph_bitreader_terminate_packet(exr_jph_bitreader *br) {
    exr_jph_bitreader_align(br);
    if (br->prev_ff) {
        uint8_t byte;
        if (!br->data || br->pos >= br->size) return EXR_ERROR_CORRUPT;
        byte = br->data[br->pos++];
        if (byte & 0x80u) return EXR_ERROR_CORRUPT;
        br->prev_ff = 0;
    }
    br->bits = 0;
    br->bit_count = 0;
    return EXR_SUCCESS;
}


static JphTagNode *_Owned _Nullable __counted_by(count)
jph_alloc_tag_nodes(const exr_allocator *a, size_t count) {
    size_t bytes;
    if (exr_mul_ovf(count, sizeof(JphTagNode), &bytes)) return NULL;
    __unsafe { return __unsafe_forge_bidi_indexable(JphTagNode *, exr_calloc(a, count ? count : 1, sizeof(JphTagNode)), bytes); }
}

static const exr_allocator *jph_tag_allocator(const exr_allocator *a) {
    static const exr_allocator empty = {0};
    const exr_allocator *d;
    if (a) return a;
    d = exr_default_allocator();
    return d ? d : &empty;
}

static int jph_tag_add_level(uint32_t width, uint32_t height, size_t *total) {
    size_t nodes;
    return exr_mul_ovf(width, height, &nodes) || exr_add_ovf(*total, nodes, total);
}

exr_result exr_jph_tag_tree_init(const exr_allocator *a,
                                 exr_jph_tag_tree *tree, uint32_t width,
                                 uint32_t height) {
    uint32_t w = width, h = height, level = 0;
    size_t total = 0;
    if (!tree || tree->nodes) return EXR_ERROR_INVALID_ARGUMENT;
    a = jph_tag_allocator(a);
    if (width == 0 || height == 0) return EXR_ERROR_INVALID_ARGUMENT;
    while (1) {
        if (level >= EXR_JPH_TAGTREE_MAX_LEVELS) return EXR_ERROR_CORRUPT;
        tree->width[level] = w;
        tree->height[level] = h;
        tree->offset[level] = total;
        if (jph_tag_add_level(w, h, &total))
            return EXR_ERROR_CORRUPT;
        level++;
        if (w == 1u && h == 1u) break;
        w = w / 2u + w % 2u;
        h = h / 2u + h % 2u;
    }
    JphTagNode *_Owned _Nullable nodes = jph_alloc_tag_nodes(a, total);
    if (!nodes) return EXR_ERROR_OUT_OF_MEMORY;
    (void)_Take(tree->nodes); /* The caller supplied an empty tree. */
    tree->node_count = total;
    tree->nodes = nodes;
    tree->num_levels = level;
    return EXR_SUCCESS;
}

void exr_jph_tag_tree_free(const exr_allocator *a, exr_jph_tag_tree *_Empties tree) {
    a = jph_tag_allocator(a);
    exr_safec_free(a, _Take(tree->nodes));
    tree->num_levels = 0;
}

exr_result exr_jph_tag_tree_decode(exr_jph_tag_tree *tree,
                                   exr_jph_bitreader *br, uint32_t leaf_x,
                                   uint32_t leaf_y, uint32_t threshold,
                                   uint32_t *out_value) {
    uint32_t xs[EXR_JPH_TAGTREE_MAX_LEVELS];
    uint32_t ys[EXR_JPH_TAGTREE_MAX_LEVELS];
    uint32_t level, low = 0;
    if (!tree || !out_value || !tree->nodes)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (tree->num_levels == 0 || tree->num_levels > EXR_JPH_TAGTREE_MAX_LEVELS ||
        leaf_x >= tree->width[0] ||
        leaf_y >= tree->height[0])
        return EXR_ERROR_INVALID_ARGUMENT;

    xs[0] = leaf_x;
    ys[0] = leaf_y;
    for (level = 1; level < tree->num_levels; ++level) {
        xs[level] = xs[level - 1u] >> 1u;
        ys[level] = ys[level - 1u] >> 1u;
    }

    for (level = tree->num_levels; level > 0; --level) {
        uint32_t li = level - 1u;
        size_t idx = tree->offset[li] +
                     (size_t)ys[li] * tree->width[li] + xs[li];
        if (idx >= tree->node_count) return EXR_ERROR_CORRUPT;
        if (tree->nodes[idx].value < low) tree->nodes[idx].value = low;
        while (tree->nodes[idx].value < threshold && !tree->nodes[idx].known) {
            uint32_t bit = 0;
            exr_result rc = exr_jph_bitreader_read(br, 1, &bit);
            if (rc != EXR_SUCCESS) return rc;
            if (bit) tree->nodes[idx].known = 1;
            else tree->nodes[idx].value++;
        }
        low = tree->nodes[idx].value;
    }
    *out_value = low;
    return EXR_SUCCESS;
}

exr_result jph_tag_tree_prepare(const exr_allocator *a,
                                       exr_jph_tag_tree *tree,
                                       uint32_t width, uint32_t height) {
    if (!tree) return EXR_ERROR_INVALID_ARGUMENT;
    if (tree->nodes && tree->width[0] == width &&
        tree->height[0] == height) {
        memset(tree->nodes, 0, tree->node_count * sizeof(*tree->nodes));
        return EXR_SUCCESS;
    }
    exr_jph_tag_tree_free(a, tree);
    return exr_jph_tag_tree_init(a, tree, width, height);
}

exr_result jph_tag_tree_build_values(exr_jph_tag_tree *tree,
    const uint32_t *__counted_by(leaf_count) leaf_values, size_t leaf_count) {
    uint32_t level;
    if (!tree || !tree->nodes) return EXR_ERROR_INVALID_ARGUMENT;
    if (tree->num_levels == 0 || leaf_count != (size_t)tree->height[0] * tree->width[0])
        return EXR_ERROR_INVALID_ARGUMENT;
    for (uint32_t y = 0; y < tree->height[0]; ++y) {
        for (uint32_t x = 0; x < tree->width[0]; ++x) {
            size_t idx = tree->offset[0] + (size_t)y * tree->width[0] + x;
            tree->nodes[idx].value = leaf_values[(size_t)y * tree->width[0] + x];
        }
    }
    for (level = 1u; level < tree->num_levels; ++level) {
        uint32_t w = tree->width[level];
        uint32_t h = tree->height[level];
        uint32_t cw = tree->width[level - 1u];
        uint32_t ch = tree->height[level - 1u];
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                uint32_t v = UINT32_MAX;
                for (uint32_t yy = 0; yy < 2u; ++yy) {
                    uint32_t cy = (y << 1u) + yy;
                    if (cy >= ch) continue;
                    for (uint32_t xx = 0; xx < 2u; ++xx) {
                        uint32_t cx = (x << 1u) + xx;
                        size_t cidx;
                        if (cx >= cw) continue;
                        cidx = tree->offset[level - 1u] +
                               (size_t)cy * cw + cx;
                        if (tree->nodes[cidx].value < v) v = tree->nodes[cidx].value;
                    }
                }
                tree->nodes[tree->offset[level] + (size_t)y * w + x].value = v;
            }
        }
    }
    for (size_t i = 0; i < tree->node_count; ++i) tree->nodes[i].known = 0;
    return EXR_SUCCESS;
}



static exr_result jph_validate_forward_stuffing(const uint8_t *__counted_by(size) data,
                                                size_t size,
                                                uint8_t max_after_ff) {
    size_t i = 0u;
    int prev_ff = 0;
#if defined(EXR_X86)
    if (size >= 32u && (exr_cpu_caps() & EXR_SIMD_AVX2) != 0u)
        return jph_validate_forward_stuffing_avx2(data, size, max_after_ff);
#endif

    /* Find 0xff bytes a machine word at a time.  Only bytes immediately after
     * a marker need the format-specific comparison, so this remains exact for
     * both forward stuffing limits (0x7f and 0x8f) without falling back to a
     * byte loop for the remainder of a segment after the first marker. */
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    while (size - i >= sizeof(uint64_t)) {
        uint64_t v, x, marks;
        size_t j;
        memcpy(&v, data + i, sizeof(v));
        x = v ^ UINT64_C(0xffffffffffffffff);
        marks = (x - UINT64_C(0x0101010101010101)) & ~x &
                UINT64_C(0x8080808080808080);
        if (prev_ff && data[i] > max_after_ff) return EXR_ERROR_CORRUPT;
        while (marks) {
            j = (size_t)(__builtin_ctzll(marks) >> 3u);
            if (i + j + 1u < size && data[i + j + 1u] > max_after_ff)
                return EXR_ERROR_CORRUPT;
            marks &= marks - 1u;
        }
        prev_ff = data[i + sizeof(uint64_t) - 1u] == 0xffu;
        i += sizeof(uint64_t);
    }
#endif
    for (; i < size; ++i) {
        if (prev_ff && data[i] > max_after_ff) return EXR_ERROR_CORRUPT;
        prev_ff = data[i] == 0xffu;
    }
    return EXR_SUCCESS;
}

static exr_result jph_validate_reverse_stuffing(const uint8_t *__counted_by(size) data,
                                                size_t size,
                                                int initial_unstuff) {
    size_t i = size;
    int unstuff = initial_unstuff;

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    /* In reverse order a byte is invalid exactly when it is 0xff and the byte
     * immediately above it (the next byte in forward order) is >0x8f.  Scan
     * marker candidates by word while preserving the one-byte state at each
     * chunk boundary. */
    while (i >= sizeof(uint64_t)) {
        size_t base = i - sizeof(uint64_t);
        uint64_t v, x, marks;
        memcpy(&v, data + base, sizeof(v));
        x = v ^ UINT64_C(0xffffffffffffffff);
        marks = (x - UINT64_C(0x0101010101010101)) & ~x &
                UINT64_C(0x8080808080808080);
        while (marks) {
            size_t j = (size_t)(__builtin_ctzll(marks) >> 3u);
            if (j == sizeof(uint64_t) - 1u) {
                if (unstuff) return EXR_ERROR_CORRUPT;
            } else if (data[base + j + 1u] > 0x8fu) {
                return EXR_ERROR_CORRUPT;
            }
            marks &= marks - 1u;
        }
        unstuff = data[base] > 0x8fu;
        i = base;
    }
#endif
    for (; i > 0; --i) {
        uint8_t byte = data[i - 1u];
        if (unstuff && ((byte & 0x7fu) == 0x7fu) && (byte & 0x80u))
            return EXR_ERROR_CORRUPT;
        unstuff = byte > 0x8fu;
    }
    return EXR_SUCCESS;
}

exr_result jph_validate_ht_codeblock_segments(
    const uint8_t *__counted_by(data_size) data, size_t data_size,
    uint32_t missing_msbs, uint32_t active_passes, uint32_t length0,
    uint32_t length1, uint32_t width, uint32_t height) {
    if (width == 0u || height == 0u || width > 128u || height > 32u ||
        active_passes == 0u || active_passes > 3u ||
        (active_passes > 1u && length1 == 0u) ||
        missing_msbs > 62u || (missing_msbs >= 30u && active_passes > 1u))
        return EXR_ERROR_CORRUPT;
    if (length0 < 2u || length0 >= 65535u || length1 >= 2047u ||
        length0 > data_size || length1 != data_size - length0)
        return EXR_ERROR_CORRUPT;

    uint32_t scup = ((uint32_t)data[length0 - 1u] << 4u) |
                    ((uint32_t)data[length0 - 2u] & 0x0fu);
    if (scup < 2u || scup > length0 || scup > 4079u)
        return EXR_ERROR_CORRUPT;

    size_t cleanup_start = (size_t)length0 - scup;
    exr_result rc = jph_validate_forward_stuffing(data, cleanup_start, 0x7fu);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_validate_forward_stuffing(data + cleanup_start, scup - 1u, 0x8fu);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_validate_reverse_stuffing(data + cleanup_start + 1u, scup - 2u,
                                       (data[length0 - 1u] | 0x0fu) > 0x8fu);
    if (rc != EXR_SUCCESS || !length1) return rc;
    rc = jph_validate_forward_stuffing(data + length0, length1, 0x7fu);
    if (rc != EXR_SUCCESS) return rc;
    return jph_validate_reverse_stuffing(data + length0, length1, 1);
}
