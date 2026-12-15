/*
 * nanozstd - minimal Zstandard frame codec for OpenEXR.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * The API intentionally mirrors the small wrapper TinyEXR uses
 * (deps/zstd/tinyexr_zstd.h) so it can be selected with a build switch:
 * one-shot compress/decompress plus caller-workspace static contexts.
 */

#ifndef NANOZSTD_H_
#define NANOZSTD_H_

#ifdef __SAFE_C__
/* The public API keeps plain C types; the strict definitions add the spans. */
#pragma clang safe_c legacy
#endif

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Error values are encoded as size_t values close to SIZE_MAX, matching the
 * zstd convention. Use nanozstd_is_error() to test a result. */
#define NANOZSTD_ERROR_CORRUPT ((size_t)-1)
#define NANOZSTD_ERROR_UNSUPPORTED ((size_t)-2)
#define NANOZSTD_ERROR_DST_TOO_SMALL ((size_t)-3)
#define NANOZSTD_ERROR_INVALID_ARGUMENT ((size_t)-4)

int nanozstd_is_error(size_t code);
const char *nanozstd_error_string(size_t code);

/* Worst-case compressed size for src_size bytes of input. */
size_t nanozstd_compress_bound(size_t src_size);

/* One-shot compression. level selects parser effort: below 6 the newest
 * earlier position of each hash is tried, from 6 up a chain of four and one
 * step of lazy matching (slower, smaller). Any level gives a valid zstd frame.
 * Returns the compressed size, or an error. */
size_t nanozstd_compress(void *dst, size_t dst_capacity, const void *src,
                         size_t src_size, int level);

/* One-shot decompression of exactly one standard zstd frame. The input must
 * not contain trailing bytes. If the frame declares a content size, it must
 * equal the produced size. Returns the produced size or an error. */
size_t nanozstd_decompress(void *dst, size_t dst_capacity, const void *src,
                           size_t src_size);

/* No-malloc static decoder context. The workspace needs 8-byte alignment;
 * nanozstd_init_static_dctx aligns internally and returns NULL if the
 * workspace is too small. */
typedef struct nanozstd_dctx_s nanozstd_dctx;
size_t nanozstd_estimate_dctx_size(void);
nanozstd_dctx *nanozstd_init_static_dctx(void *workspace,
                                         size_t workspace_size);
size_t nanozstd_decompress_dctx(nanozstd_dctx *dctx, void *dst,
                                size_t dst_capacity, const void *src,
                                size_t src_size);

/* No-malloc static encoder context. */
typedef struct nanozstd_cctx_s nanozstd_cctx;
size_t nanozstd_estimate_cctx_size(int level);
nanozstd_cctx *nanozstd_init_static_cctx(void *workspace,
                                         size_t workspace_size);
size_t nanozstd_compress_cctx(nanozstd_cctx *cctx, void *dst,
                              size_t dst_capacity, const void *src,
                              size_t src_size, int level);

/* Diagnostic frame scan (used by tests / the Lean differential checker).
 * Fills magic/header fields and the offset of the first block. Returns 0 on
 * success, -1 if the frame header is malformed or unsupported. */
typedef struct nanozstd_frame_info {
  unsigned frame_content_size_flag;
  unsigned single_segment;
  unsigned checksum;
  unsigned dictionary_id;
  unsigned long long window_size;
  unsigned long long content_size; /* 0 when absent */
  int has_content_size;
  size_t header_size;
} nanozstd_frame_info;
int nanozstd_frame_scan(const void *src, size_t src_size,
                        nanozstd_frame_info *info);

#ifdef __cplusplus
}
#endif

#endif /* NANOZSTD_H_ */
