/*
 * nanozstd_exr - OpenEXR ZSTD chunk container (compression IDs 12 and 13).
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Compression 13 wraps one zstd frame in a 24-byte header:
 *
 *   u64 magic "zstd-exr", u32 format (1|2), u32 flags, u64 frame size
 *
 * The zstd frame holds the chunk regrouped into two segments: all 16-bit
 * samples first, then all 32-bit samples.  Each non-empty segment is
 * prefixed with its u64 byte length and stored as byte planes (all low
 * bytes, then all second bytes, ...).  With format 2 (flag bit 0) each row is
 * additionally stored as differences between neighbouring samples.
 * Chunks that do not shrink are stored raw; a raw chunk has the same size as
 * the unpacked data and is detected by the caller (or by this module when
 * src_size == dst_size).
 *
 * The layout of a chunk is described by a list of rows: one entry per
 * channel row, in the order the rows appear in the packed chunk.  Each entry
 * gives the element size (2 or 4 bytes) and the element count of that row.
 */

#ifndef NANOZSTD_EXR_H_
#define NANOZSTD_EXR_H_

#ifdef __SAFE_C__
/* The public API keeps plain C types; the strict definitions add the spans. */
#pragma clang safe_c legacy
#endif

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nanozstd_exr_row {
  uint32_t elems;
  uint8_t elem_size; /* 2 or 4 */
} nanozstd_exr_row;

/* Worst-case destination size for a chunk of src_size packed bytes: the
 * container is used only when it shrinks, otherwise the packed bytes are
 * stored as-is. */
size_t nanozstd_exr_compress_bound(size_t src_size);

/* Scratch size needed by compress/decompress for a chunk of packed size
 * `packed` (the transform's inner stream plus 16 bytes). */
size_t nanozstd_exr_scratch_size(size_t packed);

/* Compress a chunk.  Returns the number of bytes written (<= src_size: the
 * packed bytes are copied when the container would not shrink), or an error
 * code (test with nanozstd_is_error). */
size_t nanozstd_exr_compress(const nanozstd_exr_row *rows, size_t num_rows,
                             int delta, const void *src, size_t src_size,
                             void *scratch, size_t scratch_size, void *dst,
                             size_t dst_capacity);

/* Decompress a chunk into exactly dst_size packed bytes.  A raw chunk
 * (src_size == dst_size) is copied. */
size_t nanozstd_exr_decompress(const nanozstd_exr_row *rows, size_t num_rows,
                               const void *src, size_t src_size, void *scratch,
                               size_t scratch_size, void *dst, size_t dst_size);

#ifdef __cplusplus
}
#endif

#endif /* NANOZSTD_EXR_H_ */
