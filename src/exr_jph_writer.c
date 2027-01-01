/*
 * TinyEXR HTJ2K bounded chunk and packet writer.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_writer.h"
#include "exr_jph_entropy_writer.h"
#ifdef EXR_FREESTANDING
#include "freestanding/string.h"
#else
#include <string.h>
#endif

size_t jph_write_cleanup_pass(uint8_t *__counted_by(cap) out, size_t cap,
    const JphMsEnc *ms, const JphMelEnc *mel, const JphVlcEnc *vlc) {
    uint64_t scup = (uint64_t)mel->pos + vlc->pos;
    uint64_t lcup = ms->pos + scup;
    if (lcup < 2u) {
        lcup = 2u;
        scup = 2u;
    }
    if (lcup > cap || lcup > UINT32_MAX || scup < 2u || scup > 4079u ||
        ms->pos > ms->cap || mel->pos > mel->cap || vlc->pos > vlc->cap)
        return 0;

    size_t pos = 0;
    memcpy(out, ms->buf, ms->pos);
    pos += ms->pos;
    memcpy(out + pos, mel->buf, mel->pos);
    pos += mel->pos;
    memcpy(out + pos, vlc->buf + (vlc->cap - vlc->pos), vlc->pos);
    pos += vlc->pos;
    while (pos < (size_t)lcup) out[pos++] = 0;
    out[lcup - 2u] = (uint8_t)((out[lcup - 2u] & 0xF0u) | (scup & 0x0Fu));
    out[lcup - 1u] = (uint8_t)(scup >> 4);
    return (size_t)lcup;
}

JphWriter jph_writer_make(uint8_t *__counted_by(size) data, size_t size) {
    return (JphWriter){.data = data, .size = size};
}

static void jph_put_u8(JphWriter *w, uint8_t value) {
    w->data[w->pos++] = value;
}

static void jph_put_be16(JphWriter *w, uint16_t value) {
    jph_put_u8(w, (uint8_t)(value >> 8));
    jph_put_u8(w, (uint8_t)value);
}

static void jph_write_be32(uint8_t *__counted_by(4) dst, uint32_t value) {
    dst[0] = (uint8_t)(value >> 24);
    dst[1] = (uint8_t)(value >> 16);
    dst[2] = (uint8_t)(value >> 8);
    dst[3] = (uint8_t)value;
}

static void jph_put_be32(JphWriter *w, uint32_t value) {
    jph_write_be32(w->data + w->pos, value);
    w->pos += 4;
}

exr_result jph_writer_bytes(JphWriter *w, const uint8_t *__counted_by(size) bytes, size_t size) {
    if (w->pos > w->size || size > w->size - w->pos)
        return EXR_ERROR_CORRUPT;
    if (size) memcpy(w->data + w->pos, bytes, size);
    w->pos += size;
    return EXR_SUCCESS;
}

/* Sqcd/Sqcc and the 16 band exponents for a reversible K_max. */
static void jph_put_quant(JphWriter *w, uint32_t kmax) {
    uint32_t guard = kmax > 30 ? kmax - 29 : 1;
    uint32_t exponent = kmax > 30 ? 30 : kmax;
    jph_put_u8(w, (uint8_t)(guard << 5));
    for (size_t b = 0; b < 16; ++b) jph_put_u8(w, (uint8_t)(exponent << 3));
}

exr_result jph_write_headers(JphWriter *w, uint32_t width, uint32_t height,
    const exr_channel *__counted_by(count) channels, size_t count,
    const uint16_t *__counted_by(count) map, int mc_trans,
    const uint8_t *__counted_by(count) kmax, size_t *sot) {
    uint32_t kdef = 36u;
    size_t nqcc = 0u;
    if (count == 0 || count > (UINT16_MAX - 38u) / 3u)
        return EXR_ERROR_INVALID_ARGUMENT;
    for (size_t c = 0; c < count; ++c) {
        if (map[c] >= count) return EXR_ERROR_CORRUPT;
        if (kmax[c] == 0 || kmax[c] > 36) return EXR_ERROR_INVALID_ARGUMENT;
        if (kmax[c] < kdef) kdef = kmax[c];
    }
    for (size_t c = 0; c < count; ++c) nqcc += kmax[c] != kdef;
    size_t cbytes = count < 257u ? 1u : 2u;

    /* HT wrapper, SOC, SIZ, CAP, COD, QCD, QCCs, per-component NLT, and
     * SOT/SOD. count <= 21833, so this cannot overflow. */
    size_t header_size = 8u + 2u + 40u + 10u + 14u + 21u + 14u + count * 13u +
                         nqcc * (21u + cbytes);
    if (w->pos > w->size || header_size > w->size - w->pos)
        return EXR_ERROR_CORRUPT;

    jph_put_be16(w, 0x4854); /* HT wrapper */
    jph_put_be32(w, (uint32_t)(2u + count * 2u));
    jph_put_be16(w, (uint16_t)count);
    for (size_t c = 0; c < count; ++c) jph_put_be16(w, map[c]);

    jph_put_be16(w, 0xff4f); /* SOC */
    jph_put_be16(w, 0xff51); /* SIZ */
    jph_put_be16(w, (uint16_t)(38u + count * 3u));
    jph_put_be16(w, 0x4000); /* HT profile */
    jph_put_be32(w, width);
    jph_put_be32(w, height);
    jph_put_be32(w, 0);
    jph_put_be32(w, 0);
    jph_put_be32(w, width);
    jph_put_be32(w, height);
    jph_put_be32(w, 0);
    jph_put_be32(w, 0);
    jph_put_be16(w, (uint16_t)count);
    for (size_t c = 0; c < count; ++c) {
        const exr_channel *ch = channels + map[c];
        uint8_t depth = ch->pixel_type == EXR_PIXEL_HALF ? 16 : 32;
        uint8_t sign = ch->pixel_type == EXR_PIXEL_UINT ? 0 : 0x80u;
        jph_put_u8(w, (uint8_t)(sign | (depth - 1)));
        jph_put_u8(w, (uint8_t)(ch->x_sampling > 0 ? ch->x_sampling : 1));
        jph_put_u8(w, (uint8_t)(ch->y_sampling > 0 ? ch->y_sampling : 1));
    }

    jph_put_be16(w, 0xff50); /* CAP */
    jph_put_be16(w, 8);
    jph_put_be32(w, 0x00020000);
    jph_put_be16(w, 0x000b);

    jph_put_be16(w, 0xff52); /* COD */
    jph_put_be16(w, 12);
    jph_put_u8(w, 0);
    jph_put_u8(w, 2); /* RPCL progression */
    jph_put_be16(w, 1); /* one layer */
    jph_put_u8(w, (uint8_t)mc_trans);
    jph_put_u8(w, 5); /* five decompositions */
    jph_put_u8(w, 5); /* 128-wide code blocks */
    jph_put_u8(w, 3); /* 32-high code blocks */
    jph_put_u8(w, 0x40);
    jph_put_u8(w, 1); /* reversible 5/3 */

    jph_put_be16(w, 0xff5c); /* QCD */
    jph_put_be16(w, 19);
    jph_put_quant(w, kdef);
    for (size_t c = 0; c < count; ++c) {
        if (kmax[map[c]] == kdef) continue;
        jph_put_be16(w, 0xff5d); /* QCC */
        jph_put_be16(w, (uint16_t)(19u + cbytes));
        if (cbytes == 1u) jph_put_u8(w, (uint8_t)c);
        else jph_put_be16(w, (uint16_t)c);
        jph_put_quant(w, kmax[map[c]]);
    }

    for (size_t c = 0; c < count; ++c) {
        exr_pixel_type type = channels[map[c]].pixel_type;
        uint8_t depth = type == EXR_PIXEL_HALF ? 16 : 32;
        uint8_t sign = type == EXR_PIXEL_UINT ? 0 : 0x80u;
        jph_put_be16(w, 0xff76); /* NLT */
        jph_put_be16(w, 6);
        jph_put_be16(w, (uint16_t)c);
        jph_put_u8(w, (uint8_t)(sign | (depth - 1)));
        jph_put_u8(w, sign ? 3 : 0);
    }

    *sot = w->pos;
    jph_put_be16(w, 0xff90); /* SOT */
    jph_put_be16(w, 10);
    jph_put_be16(w, 0);
    jph_put_be32(w, 0); /* patched after the packets */
    jph_put_u8(w, 0);
    jph_put_u8(w, 1);
    jph_put_be16(w, 0xff93); /* SOD */
    return EXR_SUCCESS;
}

exr_result jph_finish_codestream(JphWriter *w, size_t sot) {
    if (w->pos > w->size || w->size - w->pos < 2 ||
        sot > w->pos || w->pos - sot < 14 || w->pos - sot > UINT32_MAX)
        return EXR_ERROR_CORRUPT;
    jph_write_be32(w->data + sot + 6, (uint32_t)(w->pos - sot));
    jph_put_be16(w, 0xffd9);
    return EXR_SUCCESS;
}

static exr_result jph_packet_writer_flush_byte(JphWriter *w, JphPacketBits *bw) {
    uint8_t limit;
    if (!bw || w->pos >= w->size) return EXR_ERROR_CORRUPT;
    limit = bw->prev_ff ? 7u : 8u;
    if (bw->used < limit) bw->cur = (uint8_t)(bw->cur << (limit - bw->used));
    w->data[w->pos++] = bw->cur;
    bw->prev_ff = (limit == 8u && bw->cur == 0xffu);
    bw->cur = 0u;
    bw->used = 0u;
    return EXR_SUCCESS;
}

exr_result jph_packet_put_bit(JphWriter *w, JphPacketBits *bw, uint32_t bit) {
    uint8_t limit;
    if (!bw) return EXR_ERROR_INVALID_ARGUMENT;
    limit = bw->prev_ff ? 7u : 8u;
    bw->cur = (uint8_t)((bw->cur << 1u) | (bit & 1u));
    bw->used++;
    if (bw->used == limit) return jph_packet_writer_flush_byte(w, bw);
    return EXR_SUCCESS;
}

static exr_result jph_packet_put_bits(JphWriter *w, JphPacketBits *bw, uint32_t value,
                                      uint32_t nbits) {
    if (nbits > 32u) return EXR_ERROR_CORRUPT;
    while (nbits) {
        exr_result rc;
        nbits--;
        rc = jph_packet_put_bit(w, bw, (value >> nbits) & 1u);
        if (rc != EXR_SUCCESS) return rc;
    }
    return EXR_SUCCESS;
}

exr_result jph_packet_put_zeros(JphWriter *w, JphPacketBits *bw, uint32_t nbits) {
    while (nbits) {
        exr_result rc = jph_packet_put_bit(w, bw, 0u);
        if (rc != EXR_SUCCESS) return rc;
        nbits--;
    }
    return EXR_SUCCESS;
}

exr_result jph_packet_writer_finish(JphWriter *w, JphPacketBits *bw) {
    exr_result rc = EXR_SUCCESS;
    if (!bw) return EXR_ERROR_INVALID_ARGUMENT;
    if (bw->used) rc = jph_packet_writer_flush_byte(w, bw);
    /* If the packet header ends on a 0xFF byte, JPEG2000 bit-stuffing requires
     * a trailing 0x00: the decoder consumes a stuffing byte after every 0xFF,
     * including at packet termination (jph_bitreader_terminate_packet reads one
     * when prev_ff is set). Omitting it desyncs the following codeblock data by
     * one byte whenever a header happens to end in 0xFF (data/geometry
     * dependent). Matches OpenJPH's packet-header termination. */
    if (rc == EXR_SUCCESS && bw->prev_ff) {
        if (w->pos >= w->size) return EXR_ERROR_CORRUPT;
        w->data[w->pos++] = 0x00u;
        bw->prev_ff = 0u;
    }
    return rc;
}

exr_result jph_packet_write_tag_tree_leaf(JphWriter *w, JphPacketBits *bw,
                                                 exr_jph_tag_tree *tree,
                                                 uint32_t leaf_x,
                                                 uint32_t leaf_y,
                                                 int is_mmsb) {
    uint32_t cur_lev;
    if (!bw || !tree || !tree->nodes || tree->num_levels > EXR_JPH_TAGTREE_MAX_LEVELS ||
        leaf_x >= tree->width[0] ||
        leaf_y >= tree->height[0])
        return EXR_ERROR_INVALID_ARGUMENT;
    for (cur_lev = tree->num_levels; cur_lev > 0u; --cur_lev) {
        uint32_t levm1 = cur_lev - 1u;
        uint32_t cx = leaf_x >> levm1;
        uint32_t cy = leaf_y >> levm1;
        size_t idx = tree->offset[levm1] +
                     (size_t)cy * tree->width[levm1] + cx;
        uint32_t parent = 0u;
        uint32_t child;
        exr_result rc;
        if (idx >= tree->node_count) return EXR_ERROR_CORRUPT;
        child = tree->nodes[idx].value;
        if (cur_lev < tree->num_levels) {
            uint32_t px = leaf_x >> cur_lev;
            uint32_t py = leaf_y >> cur_lev;
            size_t pidx = tree->offset[cur_lev] +
                          (size_t)py * tree->width[cur_lev] + px;
            if (pidx >= tree->node_count) return EXR_ERROR_CORRUPT;
            parent = tree->nodes[pidx].value;
        }
        if (!tree->nodes[idx].known) {
            if (child < parent) return EXR_ERROR_CORRUPT;
            if (is_mmsb) {
                rc = jph_packet_put_zeros(w, bw, child - parent);
                if (rc != EXR_SUCCESS) return rc;
                rc = jph_packet_put_bit(w, bw, 1u);
            } else {
                if (child - parent > 1u) return EXR_ERROR_CORRUPT;
                rc = jph_packet_put_bit(w, bw, 1u - (child - parent));
            }
            if (rc != EXR_SUCCESS) return rc;
            tree->nodes[idx].known = 1u;
        }
        if (!is_mmsb && child > 0u) break;
    }
    return EXR_SUCCESS;
}

exr_result jph_packet_write_pass_lengths(JphWriter *w, JphPacketBits *bw,
                                                uint32_t length0,
                                                uint32_t length1,
                                                uint32_t active_passes) {
    uint32_t bits1, bits2 = 0u, extra_bit, bits, i;
    exr_result rc;
    if (!bw || active_passes == 0u || active_passes > 3u || length0 == 0u)
        return EXR_ERROR_INVALID_ARGUMENT;
    bits1 = jph_bit_length_u32(length0);
    extra_bit = active_passes > 2u ? 1u : 0u;
    if (active_passes > 1u) bits2 = jph_bit_length_u32(length1);
    bits = bits1;
    if (bits2 > extra_bit && bits2 - extra_bit > bits) bits = bits2 - extra_bit;
    bits = bits > 3u ? bits - 3u : 0u;
    for (i = 0u; i < bits; ++i) {
        rc = jph_packet_put_bit(w, bw, 1u);
        if (rc != EXR_SUCCESS) return rc;
    }
    rc = jph_packet_put_bit(w, bw, 0u);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_packet_put_bits(w, bw, length0, bits + 3u);
    if (rc != EXR_SUCCESS) return rc;
    if (active_passes > 1u)
        rc = jph_packet_put_bits(w, bw, length1, bits + 3u + extra_bit);
    return rc;
}
