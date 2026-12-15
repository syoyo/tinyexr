/*
 * TinyEXR - Safe C contracts for internal functions declared in the legacy
 * exr_internal.h: the same functions, re-declared with their bounds and
 * ownership so that strict files call them without __unsafe wrappers.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_CONTRACTS_H_
#define TINYEXR_EXR_CONTRACTS_H_

#include "exr_internal.h"

#ifdef __SAFE_C__
/* Safe C believes these declarations as the functions' contracts. */
#pragma clang safe_c types
#endif

/* Stock clang wants every pointer in a header that mentions _Nullable
 * marked; Safe C assumes non-null by default, so this matches (and Safe C
 * accepts it). */
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* ---- checked arithmetic and allocators (exr_internal.h, exr_core.c) ----- */
static inline int exr_mul_ovf(size_t a, size_t b, size_t *out);
static inline int exr_add_ovf(size_t a, size_t b, size_t *out);
int exr_allocator_valid(const exr_allocator *a);
uint32_t exr_adler32(const uint8_t *__counted_by(n) data, size_t n,
                     uint32_t adler);

/* ---- part storage ----------------------------------------------------- */
/* (Functions taking an exr_reader are in exr_reader_decls.h.) */
/* Deep-copies src into dst (dst's old contents are not freed). */
exr_result exr_header_copy(const exr_allocator *a, exr_header *dst,
                           const exr_header *src);
exr_result exr_header_crop(const exr_allocator *a, exr_header *h, exr_box2i crop);
void exr_part_free(const exr_allocator *a, exr_part *part);
void exr_header_free(const exr_allocator *a, exr_header *hdr);
exr_result exr_block_uncompressed_size(const exr_channel *__counted_by(num_channels) channels,
                                       int32_t num_channels, int32_t x,
                                       int32_t y, int32_t width,
                                       int32_t num_lines, size_t *out_size);
exr_result exr_mip_generate(const exr_allocator *a, const exr_part *part,
    int round_up, exr_mip_pyramid *out);
void exr_mip_free(exr_mip_pyramid *_Nullable pyr);
exr_result exr_ripmap_generate(const exr_allocator *a, const exr_part *part,
    int round_up, exr_ripmap_pyramid *out);
void exr_ripmap_free(exr_ripmap_pyramid *_Nullable pyr);
exr_result exr_flat_planes_size(const exr_header *h, int32_t x0, int32_t y0,
    int32_t width, int32_t height, size_t *out);
exr_result exr_flat_planes_alloc(const exr_allocator *a, const exr_header *h,
                                 int32_t x0, int32_t y0, int32_t width,
                                 int32_t height, exr_part *out);

/* ---- byte transforms shared by RLE and ZIP (exr_codec.c) ---------------- */
void exr_predictor_decode(uint8_t *__counted_by(n) p, size_t n);
void exr_predictor_encode(uint8_t *__counted_by(n) p, size_t n);
void exr_interleave_decode(const uint8_t *__counted_by(n) src,
                           uint8_t *__counted_by(n) dst, size_t n);
void exr_interleave_encode(const uint8_t *__counted_by(n) src,
                           uint8_t *__counted_by(n) dst, size_t n);

/* ---- little-endian bytes (static inline in exr_internal.h) -------------- */
static inline uint16_t exr_rd_u16(const uint8_t *__counted_by(2) p);
static inline uint32_t exr_rd_u32(const uint8_t *__counted_by(4) p);
static inline int32_t exr_rd_i32(const uint8_t *__counted_by(4) p);
static inline uint64_t exr_rd_u64(const uint8_t *__counted_by(8) p);
static inline float exr_rd_f32(const uint8_t *__counted_by(4) p);
static inline void exr_wr_u16(uint8_t *__counted_by(2) p, uint16_t v);
static inline void exr_wr_u32(uint8_t *__counted_by(4) p, uint32_t v);
static inline void exr_wr_i32(uint8_t *__counted_by(4) p, int32_t v);
static inline void exr_wr_u64(uint8_t *__counted_by(8) p, uint64_t v);
static inline void exr_wr_f32(uint8_t *__counted_by(4) p, float f);

/* ---- one chunk's codecs (exr_codec.c dispatches) ------------------------- */
exr_result exr_decompress_block(const exr_codec_ctx *ctx,
    const uint8_t *_Nullable __counted_by_or_null(src_size) src, size_t src_size,
    uint8_t *_Nullable __counted_by_or_null(dst_size) dst, size_t dst_size);
exr_result exr_compress_block_owned(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(n) block, size_t n, exr_out_buf *out);

exr_result exr_rle_decompress(const exr_allocator *a,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size);
exr_result exr_rle_expand_only(const uint8_t *__counted_by(src_size) src,
    size_t src_size, uint8_t *__counted_by(dst_size) dst, size_t dst_size);
exr_result exr_rle_compress(const exr_allocator *a,
    const uint8_t *__counted_by(n) src, size_t n, exr_out_buf *out);

exr_result exr_zip_decompress(const exr_allocator *a,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size);
exr_result exr_zip_inflate_only(const uint8_t *__counted_by(src_size) src,
    size_t src_size, uint8_t *__counted_by(dst_size) dst, size_t dst_size);
exr_result exr_zip_compress(const exr_allocator *a,
    const uint8_t *__counted_by(n) src, size_t n, exr_out_buf *out);

exr_result exr_pxr24_decompress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size);
exr_result exr_pxr24_compress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(n) block, size_t n, exr_out_buf *out);

exr_result exr_piz_decompress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size);
exr_result exr_piz_compress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(n) block, size_t n, exr_out_buf *out);

exr_result exr_b44_decompress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size, int optimize_flat);
exr_result exr_b44_compress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(n) block, size_t n, exr_out_buf *out,
    int optimize_flat);

exr_result exr_zstd_exr_decompress(const exr_allocator *a,
    const exr_zstd_layout *l,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size);
exr_result exr_zstd_exr_compress(const exr_allocator *a,
    const exr_zstd_layout *l, const uint8_t *__counted_by(n) src, size_t n,
    exr_out_buf *out);
exr_result exr_zstd_decompress(const exr_allocator *a,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size);

exr_result exr_jph_decompress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size);
exr_result exr_jph_compress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(n) block, size_t n, exr_out_buf *out);

exr_context *_Owned _Nullable exr_context_create(const exr_allocator *alloc,
    exr_result *status);

exr_wait_queue *_Nullable exr_wait_queue_create(const exr_allocator *a);

exr_result exr_reader_tile_index(const exr_int_part *p, int tx, int ty,
    int lx, int ly, uint32_t *index);

const exr_attr *_Nullable exr_attr_find(const exr_attr_list *_Nullable list,
    const char *name);

exr_result exr_parse_chlist(const exr_allocator *a,
    const uint8_t *__counted_by(size) data, uint32_t size, exr_channel_list *out);

exr_result exr_header_validate(const exr_header *h, int enforce_short_names,
    int32_t *_Nullable out_width, int32_t *_Nullable out_height,
    int *_Nullable out_requires_long_names);

/* Deep block/tile encoders (exr_deep.c): owning cores, outputs own nothing
 * on failure. Identical annotations to the definitions. */
exr_result exr_deep_encode_block_ob(const exr_allocator *a, exr_compression comp,
    const exr_part *part, const uint64_t *prefix,
    int y0, int nlines, exr_out_buf *off,
    uint64_t *unpacked_off_size, exr_out_buf *samp,
    uint64_t *unpacked_samp_size);
exr_result exr_deep_encode_tile_ob(const exr_allocator *a, exr_compression comp,
    const exr_part *part, const uint64_t *prefix,
    int x0, int y0, int tile_w, int tile_h,
    exr_out_buf *off, uint64_t *unpacked_off_size,
    exr_out_buf *samp, uint64_t *unpacked_samp_size);

/* JPEG XL backend entry points (exr_jxl_api.c, plain C). Identical
 * annotations to the definitions. */
exr_result exr_jxl_encode_image(const exr_allocator *a, int type,
    const void *px, uint32_t w, uint32_t h,
    int effort, exr_out_buf *out);
exr_result exr_jxl_encode_lossy(const exr_allocator *a, const float *px,
    uint32_t w, uint32_t h, uint32_t nc, float distance, exr_out_buf *out);
exr_result exr_jxl_decode_lossy(const exr_allocator *a, const uint8_t *data,
    size_t size, float *px, uint32_t w, uint32_t h, uint32_t nc);
exr_result exr_jxl_decode_image(const exr_allocator *a, int type,
    const uint8_t *data, size_t size, void *px, uint32_t w, uint32_t h);


exr_result exr_jxl_decompress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size);
exr_result exr_jxl_compress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(n) block, size_t n, exr_out_buf *out);

/* zlib streams: the selected backend (exr_codec.c), the in-tree one
 * (exr_deflate.c) and libdeflate's (exr_libdeflate.c). */
exr_result exr_zlib_inflate(const uint8_t *__counted_by(src_size) src,
    size_t src_size, uint8_t *__counted_by(dst_cap) dst, size_t dst_cap,
    size_t *out_size);
exr_result exr_zlib_deflate(const exr_allocator *a,
    const uint8_t *__counted_by(n) src, size_t n, exr_out_buf *out);
exr_result exr_inflate_zlib(const uint8_t *__counted_by(src_size) src,
    size_t src_size, uint8_t *__counted_by(dst_cap) dst, size_t dst_cap,
    size_t *out_size);
exr_result exr_deflate_zlib(const exr_allocator *a,
    const uint8_t *__counted_by(n) src, size_t n, exr_out_buf *result);
exr_result exr_ld_inflate_zlib(const uint8_t *__counted_by(src_size) src,
    size_t src_size, uint8_t *__counted_by(dst_cap) dst, size_t dst_cap,
    size_t *out_size);
exr_result exr_ld_deflate_zlib(const exr_allocator *a,
    const uint8_t *__counted_by(n) src, size_t n, exr_out_buf *result);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif
