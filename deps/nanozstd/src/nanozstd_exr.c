/*
 * nanozstd_exr - OpenEXR ZSTD chunk container implementation.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * The wire format follows OpenEXR 3.5's internal_zstd.c (BSD-3-Clause,
 * Copyright (c) Contributors to the OpenEXR Project); this is an independent
 * implementation of that format.
 */

#include "nanozstd_exr.h"

#include "nanozstd.h"
#include "nanozstd_internal.h"

#define NZX_HEADER 24u
#define NZX_DELTA 1u

static const uint64_t nzx_magic = 8248453963162350458ull;

/* Validate the row list against `packed` and return the 16-bit byte total. */
static int nzx_split(const nanozstd_exr_row *NZ_NULLABLE __counted_by(num_rows) rows,
                     size_t num_rows, size_t packed, size_t *half) {
  size_t total[2] = {0, 0};
  size_t i;
  for (i = 0; rows && i < num_rows; ++i) {
    size_t bytes;
    unsigned k;
    if (rows[i].elem_size != 2 && rows[i].elem_size != 4) return NZ_ERR_CORRUPT;
    k = rows[i].elem_size == 4;
    bytes = (size_t)rows[i].elems * rows[i].elem_size;
    if (rows[i].elems != 0 &&
        bytes / rows[i].elem_size != rows[i].elems)
      return NZ_ERR_CORRUPT;
    if (total[k] > SIZE_MAX - bytes) return NZ_ERR_CORRUPT;
    total[k] += bytes;
  }
  if (total[0] > packed || total[1] != packed - total[0])
    return NZ_ERR_CORRUPT;
  *half = total[0];
  return NZ_OK;
}

static size_t nzx_inner_size(size_t packed, size_t half) {
  return packed + (half ? 8u : 0u) + (packed > half ? 8u : 0u);
}

/* Write or check the per-segment length prefixes; fill seg[]/elems[]. */
static int nzx_segments(uint8_t *__counted_by(inner_size) inner,
                        size_t inner_size, size_t packed, size_t half,
                        int write, size_t *__counted_by(2) seg,
                        size_t *__counted_by(2) elems) {
  size_t len[2], pos = 0;
  int k;
  len[0] = half;
  len[1] = packed - half;
  for (k = 0; k < 2; ++k) {
    seg[k] = 0;
    elems[k] = 0;
    if (!len[k]) continue;
    if (pos + 8 > inner_size) return NZ_ERR_CORRUPT;
    if (write)
      nz_wr64(inner + pos, (uint64_t)len[k]);
    else if (nz_rd64(inner + pos) != (uint64_t)len[k])
      return NZ_ERR_CORRUPT;
    pos += 8;
    seg[k] = pos;
    elems[k] = len[k] / (k ? 4u : 2u);
    pos += len[k];
  }
  return NZ_OK;
}

/* Move every row of the packed chunk src into the inner stream. */
static void nzx_pack(const nanozstd_exr_row *NZ_NULLABLE __counted_by(num_rows) rows,
                     size_t num_rows, int delta,
                     const uint8_t *__counted_by(src_n) src, size_t src_n,
                     uint8_t *__counted_by(inner_n) inner, size_t inner_n,
                     const size_t *__counted_by(2) seg,
                     const size_t *__counted_by(2) elems) {
  size_t at[2] = {0, 0}, off = 0, r;
  (void)src_n; /* the span lengths are for the checker */
  (void)inner_n;
  if (!rows) return; /* then there are no rows */
  for (r = 0; r < num_rows; ++r) {
    unsigned es = rows[r].elem_size;
    unsigned k = es == 4;
    uint32_t prev = 0;
    size_t i;
    for (i = 0; i < rows[r].elems; ++i, off += es) {
      size_t e = seg[k] + at[k] + i;
      uint32_t v = 0, w;
      unsigned b;
      for (b = 0; b < es; ++b) v |= (uint32_t)src[off + b] << (8u * b);
      w = delta ? v - prev : v;
      prev = v;
      for (b = 0; b < es; ++b)
        inner[e + b * elems[k]] = (uint8_t)(w >> (8u * b));
    }
    at[k] += rows[r].elems;
  }
}

/* Move every row of the inner stream back into the packed chunk. */
static void nzx_unpack(const nanozstd_exr_row *NZ_NULLABLE __counted_by(num_rows) rows,
                       size_t num_rows, int delta,
                       uint8_t *__counted_by(packed_n) packed, size_t packed_n,
                       const uint8_t *__counted_by(inner_n) inner,
                       size_t inner_n, const size_t *__counted_by(2) seg,
                       const size_t *__counted_by(2) elems) {
  size_t at[2] = {0, 0}, off = 0, r;
  (void)packed_n; /* the span lengths are for the checker */
  (void)inner_n;
  if (!rows) return; /* then there are no rows */
  for (r = 0; r < num_rows; ++r) {
    unsigned es = rows[r].elem_size;
    unsigned k = es == 4;
    uint32_t prev = 0;
    size_t i;
    for (i = 0; i < rows[r].elems; ++i, off += es) {
      size_t e = seg[k] + at[k] + i;
      uint32_t v = 0;
      unsigned b;
      for (b = 0; b < es; ++b)
        v |= (uint32_t)inner[e + b * elems[k]] << (8u * b);
      if (delta) v += prev;
      prev = v;
      for (b = 0; b < es; ++b) packed[off + b] = (uint8_t)(v >> (8u * b));
    }
    at[k] += rows[r].elems;
  }
}

size_t nanozstd_exr_compress_bound(size_t src_size) {
  return 24 + nanozstd_compress_bound(src_size + 16);
}

size_t nanozstd_exr_scratch_size(size_t packed) { return packed + 16; }

size_t nanozstd_exr_compress(
    const nanozstd_exr_row *NZ_NULLABLE __counted_by(num_rows) rows,
    size_t num_rows, int delta,
    const void *NZ_NULLABLE __sized_by(src_size) src, size_t src_size,
    void *NZ_NULLABLE __sized_by(scratch_size) scratch, size_t scratch_size,
    void *NZ_NULLABLE __sized_by(dst_capacity) dst, size_t dst_capacity) {
  const uint8_t *s = nz_dbytes_c(src, src_size);
  uint8_t *d = nz_dbytes(dst, dst_capacity);
  uint8_t *inner = nz_dbytes(scratch, scratch_size);
  size_t half = 0, inner_size, seg[2], elems[2], frame, total;
  int rc;

  if ((!src && src_size) || (!dst && dst_capacity) ||
      (!scratch && scratch_size) || (!rows && num_rows))
    return NANOZSTD_ERROR_INVALID_ARGUMENT;
  if (dst_capacity < src_size) return NANOZSTD_ERROR_DST_TOO_SMALL;
  if (src_size == 0) return 0;
  rc = nzx_split(rows, num_rows, src_size, &half);
  if (rc != NZ_OK) return NANOZSTD_ERROR_CORRUPT;
  inner_size = nzx_inner_size(src_size, half);
  if (scratch_size < inner_size) return NANOZSTD_ERROR_DST_TOO_SMALL;
  rc = nzx_segments(inner, inner_size, src_size, half, 1, seg, elems);
  if (rc != NZ_OK) return NANOZSTD_ERROR_CORRUPT;
  nzx_pack(rows, num_rows, delta, s, src_size, inner, inner_size, seg, elems);
  if (dst_capacity < 24) return NANOZSTD_ERROR_DST_TOO_SMALL;
  frame = nz_compress_span(d + 24, dst_capacity - 24, inner, inner_size, 1);
  if (nanozstd_is_error(frame) || frame >= src_size ||
      24 + frame >= src_size) {
    nz_move(d, s, src_size);
    return src_size;
  }
  nz_wr64(d, nzx_magic);
  nz_wr32(d + 8, delta ? 2u : 1u);
  nz_wr32(d + 12, delta ? NZX_DELTA : 0u);
  nz_wr64(d + 16, (uint64_t)frame);
  total = 24 + frame;
  return total;
}

size_t nanozstd_exr_decompress(
    const nanozstd_exr_row *NZ_NULLABLE __counted_by(num_rows) rows,
    size_t num_rows, const void *NZ_NULLABLE __sized_by(src_size) src,
    size_t src_size, void *NZ_NULLABLE __sized_by(scratch_size) scratch,
    size_t scratch_size, void *NZ_NULLABLE __sized_by(dst_size) dst,
    size_t dst_size) {
  const uint8_t *s = nz_dbytes_c(src, src_size);
  uint8_t *d = nz_dbytes(dst, dst_size);
  uint8_t *inner = nz_dbytes(scratch, scratch_size);
  size_t half = 0, inner_size, seg[2], elems[2], got;
  uint32_t format, flags;
  int rc;

  if ((!src && src_size) || (!dst && dst_size) || (!scratch && scratch_size) ||
      (!rows && num_rows))
    return NANOZSTD_ERROR_INVALID_ARGUMENT;
  if (src_size == dst_size) { /* raw chunk */
    nz_move(d, s, dst_size);
    return dst_size;
  }
  if (src_size < NZX_HEADER || nz_rd64(s) != nzx_magic)
    return NANOZSTD_ERROR_CORRUPT;
  format = nz_rd32(s + 8);
  flags = nz_rd32(s + 12);
  if (!((format == 1u && flags == 0u) ||
        (format == 2u && (flags & ~NZX_DELTA) == 0u)))
    return NANOZSTD_ERROR_CORRUPT;
  if (nz_rd64(s + 16) != (uint64_t)(src_size - NZX_HEADER))
    return NANOZSTD_ERROR_CORRUPT;
  rc = nzx_split(rows, num_rows, dst_size, &half);
  if (rc != NZ_OK) return NANOZSTD_ERROR_CORRUPT;
  inner_size = nzx_inner_size(dst_size, half);
  if (scratch_size < inner_size) return NANOZSTD_ERROR_DST_TOO_SMALL;
  got = nz_decompress_span(inner, inner_size, s + NZX_HEADER,
                           src_size - NZX_HEADER);
  if (nanozstd_is_error(got) || got != inner_size)
    return NANOZSTD_ERROR_CORRUPT;
  rc = nzx_segments(inner, inner_size, dst_size, half, 0, seg, elems);
  if (rc != NZ_OK) return NANOZSTD_ERROR_CORRUPT;
  nzx_unpack(rows, num_rows, (flags & NZX_DELTA) != 0u, d, dst_size, inner,
             inner_size, seg, elems);
  return dst_size;
}
