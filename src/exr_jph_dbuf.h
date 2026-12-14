/*
 * TinyEXR HTJ2K de-stuffed entropy segments: the VLC and MagSgn bytes are
 * de-stuffed once into flat buffers, then read at bit positions.
 * After OpenJPH's destuff/dfetch approach (BSD-2-Clause, Aous Naman).
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef TINYEXR_EXR_JPH_DBUF_H_
#define TINYEXR_EXR_JPH_DBUF_H_

#include "exr_jph_block.h"
#include "exr_safec_helpers.h"

/* The VLC segment is at most scup - 1 < 4095 bytes. */
#define JPH_VLC_DBUF_CAP 4096u

/* The little-endian helpers live in the legacy header. */
__unsafe static inline uint64_t jph_vlc_load64(const uint8_t *__counted_by(8) p) {
    return exr_rd_u64(p);
}
__unsafe static inline void jph_vlc_fill64(uint8_t *__counted_by(8) p, uint64_t v) {
    exr_wr_u64(p, v);
}

/* A 56..63-bit window over the de-stuffed VLC bytes in vlc_buf, refilled
 * once per quad pair; uses the caller's vlc_val, vlc_bits, vlc_off and
 * vlc_limit. Past the end it reads zeros. */
#define JPH_VLC_REFILL() \
    do { \
        uint32_t o_ = vlc_off < vlc_limit ? vlc_off : vlc_limit; \
        vlc_val |= jph_vlc_load64(vlc_buf + o_) << vlc_bits; \
        vlc_off += (63u - vlc_bits) >> 3u; \
        vlc_bits |= 56u; \
    } while (0)
#define JPH_VLC_CONSUME(n) \
    do { \
        uint32_t n_ = (n); \
        vlc_val >>= n_; \
        vlc_bits -= n_; \
    } while (0)

/* De-stuff the VLC segment backward from data[lcup - 2] into dst (cap >=
 * JPH_VLC_DBUF_CAP + 72), then 64 zero bytes. Returns the refill clamp. */
uint32_t jph_destuff_vlc(const uint8_t *__counted_by(lcup) data, uint32_t lcup,
                         uint32_t scup, uint8_t *__counted_by(cap) dst,
                         size_t cap);

/* De-stuff `size` MagSgn bytes as JphFrwd64 reads them (cap >= size + 65):
 * a byte gives 7 bits when the value read before it, after its own masking,
 * was 0xFF. The bits above the stream in the last byte are ones, then 64
 * bytes of 0xFF. Returns the clamp offset for jph_dfetch64. */
uint32_t jph_destuff_frwd64(const uint8_t *__counted_by(size) src, uint32_t size,
                            uint8_t *__counted_by(cap) dst, size_t cap);

/* 64 stream bits from bit `pos` (ones at and past the end). */
static inline uint64_t jph_dfetch64(const uint8_t *__counted_by(cap) dbuf,
                                    size_t cap, uint32_t limit, size_t pos) {
    size_t off = pos >> 3u;
    unsigned k = (unsigned)(pos & 7u);
    uint64_t v;
    (void)cap;
    if (off > limit) off = limit;
    v = jph_vlc_load64(dbuf + off) >> k;
    if (k) v |= (uint64_t)dbuf[off + 8u] << (64u - k);
    return v;
}

#endif /* TINYEXR_EXR_JPH_DBUF_H_ */
