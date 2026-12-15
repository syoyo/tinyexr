/*
 * TinyEXR - OpenEXR ZSTD chunk layout (compression 13).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * The wire format follows OpenEXR 3.5's internal_zstd.c
 * (BSD-3-Clause, Copyright (c) Contributors to the OpenEXR Project); this is
 * an independent implementation of that format.
 *
 *   header (24 bytes, little-endian):
 *     u64 magic "zstd-exr", u32 format (1|2), u32 flags, u64 frame size
 *   one zstd frame holding one or two segments:
 *     u64 length, then that many bytes split into byte planes
 *
 * Before the split, the chunk's rows are regrouped: all 16-bit rows first,
 * then all 32-bit rows (one segment each). Flat images also store each row as
 * differences between neighbouring samples (format 2, flag bit 0).
 * A chunk that would not shrink is stored raw, without the header.
 */

#include "exr_out_buf.h"
#include "exr_contracts.h"
#include "exr_safec_helpers.h"
#include "exr_safec_part.h"

/* Join one row's byte planes into 16-bit or 32-bit samples (plane b holds
 * byte b of every sample), optionally undoing the differences. The scalar
 * references for exr_simd.zx_join16 / zx_join32; kept outside EXR_NO_ZSTD
 * because the dispatch table names them. */
void exr_zx_join16_scalar(uint8_t *__counted_by(2 * count) dst,
                          const uint8_t *__counted_by(count) p0,
                          const uint8_t *__counted_by(count) p1, size_t count,
                          int delta) {
    uint32_t prev = 0, mask = delta ? 0xffffffffu : 0u;
    size_t i;
    for (i = 0; i < count; ++i) {
        uint32_t v = (uint32_t)p0[i] | ((uint32_t)p1[i] << 8);
        v += prev & mask;
        prev = v;
        exr_wr_u16(dst + 2 * i, (uint16_t)v);
    }
}
void exr_zx_join32_scalar(uint8_t *__counted_by(4 * count) dst,
                          const uint8_t *__counted_by(count) p0,
                          const uint8_t *__counted_by(count) p1,
                          const uint8_t *__counted_by(count) p2,
                          const uint8_t *__counted_by(count) p3, size_t count,
                          int delta) {
    uint32_t prev = 0, mask = delta ? 0xffffffffu : 0u;
    size_t i;
    for (i = 0; i < count; ++i) {
        uint32_t v = (uint32_t)p0[i] | ((uint32_t)p1[i] << 8) |
                     ((uint32_t)p2[i] << 16) | ((uint32_t)p3[i] << 24);
        v += prev & mask;
        prev = v;
        exr_wr_u32(dst + 4 * i, v);
    }
}

#ifndef EXR_NO_ZSTD

#define ZX_HEADER 24u
#define ZX_DELTA 1u

/* The 8-byte wire magic, 8248453963162350458 as a little-endian u64. */
static const uint64_t zx_magic = 8248453963162350458u;

/* Samples channel `c` contributes to `line`, and their size in bytes. */
static exr_result zx_row(const exr_zstd_layout *l, int32_t line,
                                   int32_t c, size_t deep_total, size_t *n,
                                   unsigned *elsize) {
    const exr_channel *chs = exr_sc_layout_channels(l, (size_t)(l->num_channels > 0 ? l->num_channels : 0));
    const exr_channel *ch;
    int nx;
    *elsize = 4;
    if (!chs) { /* deep sample-count table: one uint32 per pixel */
        *n = (size_t)l->width;
        return EXR_SUCCESS;
    }
    ch = &chs[c];
    *elsize = (unsigned)exr_pixel_size(ch->pixel_type);
    if (exr_sc_layout_has_counts(l) || exr_sc_layout_has_cum(l)) {
        *n = deep_total;
        return EXR_SUCCESS;
    }
    if (ch->x_sampling <= 0 || ch->y_sampling <= 0) return EXR_ERROR_CORRUPT;
    *n = 0;
    if (((l->y + line) % ch->y_sampling) != 0) return EXR_SUCCESS;
    nx = exr_num_samples(l->x, (int64_t)l->x + l->width - 1, ch->x_sampling);
    if (nx > 0) *n = (size_t)nx;
    return EXR_SUCCESS;
}

/* Deep sample total of one line. */
static exr_result zx_line_total(const exr_zstd_layout *l, int32_t line,
                                          size_t *out) {
    size_t total = 0;
    int32_t x;
    *out = 0;
    if (!exr_sc_layout_channels(l, 0) || l->width <= 0) return EXR_SUCCESS;
    if (exr_sc_layout_has_cum(l)) { /* cumulative per line: the last entry is the total */
        const uint8_t *entry = exr_sc_layout_cum_entry(
            l, 4u * ((size_t)line * (size_t)l->width + (size_t)l->width - 1u));
        int32_t last = exr_rd_i32(entry);
        if (last < 0) return EXR_ERROR_CORRUPT;
        *out = (size_t)last;
    } else if (exr_sc_layout_has_counts(l)) {
        for (x = 0; x < l->width; ++x) {
            int32_t v = exr_sc_layout_count_at(
                l, l->first + (size_t)line * l->stride + (size_t)x);
            if (v < 0 || exr_add_ovf(total, (size_t)v, &total))
                return EXR_ERROR_CORRUPT;
        }
        *out = total;
    }
    return EXR_SUCCESS;
}

/* Byte totals of the 16-bit and 32-bit rows; they must add up to `n`. */
static exr_result zx_split(const exr_zstd_layout *l, size_t n,
                                    size_t *half_bytes) {
    size_t total[2] = {0, 0};
    int32_t line, c, nch = exr_sc_layout_channels(l, (size_t)(l->num_channels > 0 ? l->num_channels : 0)) ? l->num_channels : 1;
    for (line = 0; line < l->num_lines; ++line) {
        size_t deep = 0;
        exr_result rc = zx_line_total(l, line, &deep);
        if (rc != EXR_SUCCESS) return rc;
        for (c = 0; c < nch; ++c) {
            size_t count, bytes;
            unsigned es;
            rc = zx_row(l, line, c, deep, &count, &es);
            if (rc != EXR_SUCCESS) return rc;
            if ((es != 2 && es != 4) || exr_mul_ovf(count, es, &bytes) ||
                exr_add_ovf(total[es == 4], bytes, &total[es == 4]))
                return EXR_ERROR_CORRUPT;
        }
    }
    if (total[0] > n || total[1] != n - total[0]) return EXR_ERROR_CORRUPT;
    *half_bytes = total[0];
    return EXR_SUCCESS;
}

/* One row of 16-bit or 32-bit samples to or from its byte planes (plane b holds
 * byte b of every sample), optionally as differences modulo the sample width. */
static void zx_split16(const uint8_t *__counted_by(2 * count) src,
                       uint8_t *__counted_by(count) p0,
                       uint8_t *__counted_by(count) p1, size_t count,
                       int delta) {
    uint32_t prev = 0, mask = delta ? 0xffffffffu : 0u;
    size_t i;
    for (i = 0; i < count; ++i) {
        uint32_t v = exr_rd_u16(src + 2 * i), w = v - (prev & mask);
        prev = v;
        p0[i] = (uint8_t)w;
        p1[i] = (uint8_t)(w >> 8);
    }
}
static void zx_split32(const uint8_t *__counted_by(4 * count) src,
                       uint8_t *__counted_by(count) p0,
                       uint8_t *__counted_by(count) p1,
                       uint8_t *__counted_by(count) p2,
                       uint8_t *__counted_by(count) p3, size_t count,
                       int delta) {
    uint32_t prev = 0, mask = delta ? 0xffffffffu : 0u;
    size_t i;
    for (i = 0; i < count; ++i) {
        uint32_t v = exr_rd_u32(src + 4 * i), w = v - (prev & mask);
        prev = v;
        p0[i] = (uint8_t)w;
        p1[i] = (uint8_t)(w >> 8);
        p2[i] = (uint8_t)(w >> 16);
        p3[i] = (uint8_t)(w >> 24);
    }
}
/* Move every row between the packed chunk and the inner stream. `seg[k]` is
 * where the byte planes of the 16-bit (k = 0) or 32-bit (k = 1) rows start in
 * `inner`, and `elems[k]` their element count. */
static exr_result zx_transform(const exr_zstd_layout *l, int encode,
                                         int delta,
                                         uint8_t *__counted_by(n) packed,
                                         size_t n,
                                         uint8_t *__counted_by(inner_size) inner,
                                         size_t inner_size,
                                         const size_t *__counted_by(2) seg,
                                         const size_t *__counted_by(2) elems) {
    size_t at[2] = {0, 0}, off = 0;
    (void)n; (void)inner_size; /* bounds only under Safe C */
    if (!encode) exr_simd_init();
    int32_t line, c, nch = exr_sc_layout_channels(l, (size_t)(l->num_channels > 0 ? l->num_channels : 0)) ? l->num_channels : 1;
    for (line = 0; line < l->num_lines; ++line) {
        size_t deep = 0;
        exr_result rc = zx_line_total(l, line, &deep);
        if (rc != EXR_SUCCESS) return rc;
        for (c = 0; c < nch; ++c) {
            size_t count, e, step;
            unsigned es;
            int k;
            rc = zx_row(l, line, c, deep, &count, &es);
            if (rc != EXR_SUCCESS) return rc;
            if (!count) continue;
            k = es == 4;
            e = seg[k] + at[k];
            step = elems[k];
            if (es == 2) {
                if (encode)
                    zx_split16(packed + off, inner + e, inner + e + step,
                               count, delta);
                else
                    exr_simd_call_zx_join16(packed + off, inner + e,
                                            inner + e + step, count, delta);
            } else {
                if (encode)
                    zx_split32(packed + off, inner + e, inner + e + step,
                               inner + e + 2 * step, inner + e + 3 * step,
                               count, delta);
                else
                    exr_simd_call_zx_join32(packed + off, inner + e,
                                            inner + e + step, inner + e + 2 * step,
                                            inner + e + 3 * step, count, delta);
            }
            off += count * es;
            at[k] += count;
        }
    }
    return EXR_SUCCESS;
}
static exr_result zx_transform_enc(const exr_zstd_layout *l, int delta,
                                            const uint8_t *__counted_by(n) src,
                                            size_t n,
                                            uint8_t *__counted_by(inner_size) inner,
                                            size_t inner_size,
                                            const size_t *__counted_by(2) seg,
                                            const size_t *__counted_by(2) elems) {
    return zx_transform(l, 1, delta, exr_sc_u8_mut_c(src, n), n, inner,
                        inner_size, seg, elems);
}

/* Lay out the inner stream for `n` packed bytes: where each segment's data
 * starts and its element count. With `write`, stores the lengths; without it,
 * checks them. */
static exr_result zx_segments(uint8_t *__counted_by(inner_size) inner,
                                       size_t inner_size, size_t n, size_t half,
                                       int write, size_t *__counted_by(2) seg,
                                       size_t *__counted_by(2) elems) {
    size_t len[2], pos = 0;
    int k;
    len[0] = half;
    len[1] = n - half;
    for (k = 0; k < 2; ++k) {
        seg[k] = 0;
        elems[k] = 0;
        if (!len[k]) continue;
        if (pos + 8 > inner_size) return EXR_ERROR_CORRUPT;
        if (write) exr_wr_u64(inner + pos, (uint64_t)len[k]);
        else if (exr_rd_u64(inner + pos) != (uint64_t)len[k])
            return EXR_ERROR_CORRUPT;
        pos += 8;
        seg[k] = pos;
        elems[k] = len[k] / (k ? 4u : 2u);
        pos += len[k];
    }
    return EXR_SUCCESS;
}

static size_t zx_inner_size(size_t n, size_t half) {
    return n + (half ? 8u : 0u) + (n > half ? 8u : 0u);
}

static exr_result zx_store(const exr_allocator *a,
                                    const uint8_t *__counted_by(n) src,
                                    size_t n, exr_out_buf *out) {
    uint8_t *_Owned _Nullable copy = exr_safec_malloc_u8(a, n ? n : 1);
    if (!copy) return out->status = EXR_ERROR_OUT_OF_MEMORY;
    for (size_t i = 0; i < n; ++i) copy[i] = src[i];
    (void)_Take(out->data);
    out->data = copy;
    out->size = n;
    return EXR_SUCCESS;
}

static const uint8_t *__counted_by(n) zx_ob_span(const exr_out_buf *ob, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, ob->data, n); }
}

exr_result exr_zstd_exr_compress(const exr_allocator *a,
                                          const exr_zstd_layout *l,
                                          const uint8_t *__counted_by(n) src, size_t n,
                                          exr_out_buf *out) {
    int delta = exr_sc_layout_channels(l, (size_t)(l->num_channels > 0 ? l->num_channels : 0)) && !exr_sc_layout_has_counts(l) &&
                  !exr_sc_layout_has_cum(l);
    size_t seg[2], elems[2], half = 0, inner_size, total;
    uint8_t *_Owned _Nullable inner = NULL;
    uint8_t *_Owned _Nullable chunk = NULL;
    exr_out_buf frame = {0};
    exr_result rc;

    out->size = 0;
    out->status = EXR_SUCCESS;
    if (n == 0) return zx_store(a, src, n, out);
    if (n > SIZE_MAX - 16u - ZX_HEADER) return out->status = EXR_ERROR_CORRUPT;
    rc = zx_split(l, n, &half);
    if (rc != EXR_SUCCESS) return out->status = rc;
    inner_size = zx_inner_size(n, half);
    inner = exr_safec_malloc_u8(a, inner_size);
    if (!inner) return out->status = EXR_ERROR_OUT_OF_MEMORY;
    rc = zx_segments(inner, inner_size, n, half, 1, seg, elems);
    if (rc == EXR_SUCCESS)
        rc = zx_transform_enc(l, delta, src, n, inner, inner_size, seg, elems);
    if (rc == EXR_SUCCESS)
        rc = exr_zstd_compress(a, inner, inner_size, &frame);
    exr_safec_free(a, inner);
    if (rc != EXR_SUCCESS) { exr_safec_free(a, _Take(frame.data)); return out->status = rc; }

    /* Not smaller than the packed data (which includes zstd not shrinking the
     * inner stream at all): store raw, as OpenEXR does. */
    if (frame.size >= n || ZX_HEADER + frame.size >= n) {
        exr_safec_free(a, _Take(frame.data));
        return zx_store(a, src, n, out);
    }
    total = ZX_HEADER + frame.size;
    chunk = exr_safec_malloc_u8(a, total);
    if (!chunk) {
        exr_safec_free(a, _Take(frame.data));
        return out->status = EXR_ERROR_OUT_OF_MEMORY;
    }
    exr_wr_u64(chunk, zx_magic);
    exr_wr_u32(chunk + 8, delta ? 2u : 1u);
    exr_wr_u32(chunk + 12, delta ? ZX_DELTA : 0u);
    exr_wr_u64(chunk + 16, (uint64_t)frame.size);
    memcpy(chunk + ZX_HEADER, zx_ob_span(&frame, frame.size), frame.size);
    exr_safec_free(a, _Take(frame.data));
    (void)_Take(out->data);
    out->data = chunk;
    out->size = total;
    return EXR_SUCCESS;
}

exr_result exr_zstd_exr_decompress(const exr_allocator *a,
                                            const exr_zstd_layout *l,
                                            const uint8_t *__counted_by(src_size) src, size_t src_size,
                                            uint8_t *__counted_by(dst_size) dst, size_t dst_size) {
    uint32_t format, flags;
    size_t seg[2], elems[2], half = 0, inner_size;
    uint8_t *_Owned _Nullable inner = NULL;
    exr_result rc;

    if (src_size < ZX_HEADER || exr_rd_u64(src) != zx_magic)
        return EXR_ERROR_CORRUPT;
    format = exr_rd_u32(src + 8);
    flags = exr_rd_u32(src + 12);
    if (!((format == 1u && flags == 0u) ||
          (format == 2u && (flags & ~ZX_DELTA) == 0u)))
        return EXR_ERROR_CORRUPT;
    if (exr_rd_u64(src + 16) != (uint64_t)(src_size - ZX_HEADER) ||
        dst_size > SIZE_MAX - 16u)
        return EXR_ERROR_CORRUPT;
    rc = zx_split(l, dst_size, &half);
    if (rc != EXR_SUCCESS) return rc;
    inner_size = zx_inner_size(dst_size, half);
    inner = exr_safec_malloc_u8(a, inner_size ? inner_size : 1);
    if (!inner) return EXR_ERROR_OUT_OF_MEMORY;
    rc = exr_zstd_decompress(a, src + ZX_HEADER, src_size - ZX_HEADER, inner,
                             inner_size);
    if (rc == EXR_SUCCESS)
        rc = zx_segments(inner, inner_size, dst_size, half, 0, seg, elems);
    if (rc == EXR_SUCCESS)
        rc = zx_transform(l, 0, (flags & ZX_DELTA) != 0u, dst, dst_size, inner,
                          inner_size, seg, elems);
    exr_safec_free(a, inner);
    return rc;
}

#endif /* EXR_NO_ZSTD */
