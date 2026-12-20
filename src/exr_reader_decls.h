/*
 * TinyEXR - internal functions that take an exr_reader, declared for Safe C
 * before exr_internal.h's legacy pragma.
 *
 * exr_reader holds _Atomic fields, and Safe C rejects a checked call that
 * passes one to a function whose first declaration is legacy (it cannot see
 * how the callee touches them). Declared here first, in plain program code,
 * these are checked like any other function. Keep each declaration identical
 * to its definition.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_READER_DECLS_H_
#define TINYEXR_EXR_READER_DECLS_H_

#include <stddef.h>
#include <stdint.h>
#include "safec.h"
#include "exr.h"
#include "exr_out_buf.h"

/* Unannotated pointers are non-null (stock clang wants that said, once one
 * is _Nullable). */
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* A position in the reader's source; its size travels beside it. Raw (not a
 * one-element pointer): an empty chunk at the end of the file points one past
 * the last byte, which a bounds-checked pointer may not become. */
typedef struct {
    const uint8_t *_Unchecked _Nullable __unsafe_indexable data;
} exr_input_range;

/* The bodies of exr_reader_parse_header and exr_reader_read_part (the public
 * names are declared in exr.h). */
exr_result exr_reader_decode_deep_counts_core(exr_reader *r, int32_t part,
                                                uint32_t idx, int32_t *counts,
                                                size_t counts_capacity,
                                                uint64_t *out_total_samples);
exr_result exr_reader_decode_deep_samples_core(exr_reader *r, int32_t part,
                                               uint32_t idx, exr_buffer *chan_dst,
                                               size_t channel_count);
exr_result exr_reader_decode_block_core(exr_reader *r, int32_t part, uint32_t idx,
                                          void *dst, size_t dst_size);
void exr_jph_context_free(exr_context *ctx);
void exr_piz_context_free(exr_context *ctx);
void exr_context_destroy_core(exr_context *_Owned _Nullable ctx);
int32_t exr_reader_num_parts_core(const exr_reader *r);
const exr_header *_Nullable exr_reader_part_header_core(const exr_reader *r, int32_t part);
int exr_is_spectral_fourier_core(const exr_header *_Nullable hdr);
void exr_source_recycle(exr_reader *r, uint8_t *_Nullable data, size_t size);
exr_reader *exr_reader_open_source_core(
    const exr_data_source *src, const exr_allocator *alloc,
    exr_result *status);
exr_reader *exr_reader_open_memory_ctx_core(
    exr_context *context, const void *data, size_t size,
    const exr_allocator *alloc, exr_result *status);
exr_reader *exr_reader_open_memory_core(
    const void *data, size_t size,
    const exr_allocator *alloc, exr_result *status);
struct exr_int_part;
exr_result exr_deep_decode_counts_core(exr_reader *r, struct exr_int_part *p,
                                         int32_t part_idx, uint32_t idx, int bw,
                                         int bh, int is_tiled, int32_t *counts,
                                         uint64_t *out_total_samples);
exr_result exr_deep_decode_samples_core(exr_reader *r, struct exr_int_part *p,
                                        int32_t part_idx, uint32_t idx, int bw,
                                        int bh, int is_tiled,
                                        exr_buffer *chan_dst);
void exr_source_operation_free(exr_reader *r);
void exr_source_free(exr_reader *r);
exr_result exr_reader_block_info_core(exr_reader *r, int32_t part, uint32_t idx,
                                       exr_block_info *out);
exr_result exr_load_reader_core(exr_reader *r, const exr_allocator *a,
                                 exr_image *out);
exr_result exr_spectral_read_part_core(exr_reader *_Nullable r, int32_t part,
                                       exr_spectral_image *_Nullable out);
exr_result exr_save_to_memory_ob(exr_context *context,
                                 const exr_allocator *alloc,
                                 const exr_image *img,
                                 exr_compression compression, exr_out_buf *out);
exr_result exr_reader_parse(exr_reader *r);
exr_result exr_reader_read_part_core(exr_reader *r, int32_t part, exr_part *out);
exr_result exr_reader_check_chunk(const exr_reader *r, int32_t part, uint32_t index,
                                  const uint8_t *hdr_raw);
exr_result exr_source_read_part(exr_reader *r, int32_t part, int kind,
                                int32_t x, int32_t y, int32_t lx, int32_t ly,
                                exr_part *out);
exr_result exr_source_select(exr_reader *r, int32_t part, uint32_t index);
exr_result exr_source_headers(exr_reader *r);
exr_result exr_source_prefix(exr_reader *r, size_t needed);
exr_result exr_source_chunk(exr_reader *r, int32_t part, uint32_t index,
                            int counts_only, exr_out_buf *out);
exr_result exr_reader_fetch_range(exr_reader *r, uint64_t offset, size_t size,
                                  exr_input_range *out);
uint64_t exr_reader_image_limit(const exr_reader *r);
/* exr_context holds _Atomic fields too; its limits (0: none). */
uint64_t exr_context_max_image_bytes(const exr_context *_Nullable ctx);
uint64_t exr_context_max_file_bytes(const exr_context *_Nullable ctx);
uint64_t exr_context_max_header_bytes(const exr_context *_Nullable ctx);
struct exr_int_part; /* exr_internal.h */
exr_result exr_read_deep_scanline_part(exr_reader *r, struct exr_int_part *p,
                                       int32_t part_idx, exr_part *out);
exr_result exr_read_deep_tiled_part(exr_reader *r, struct exr_int_part *p,
                                    int32_t part_idx, exr_part *out);
/* Checked helpers called with both a reader and a part borrowed from it. */
exr_result parse_one_header(exr_reader *r,
                            const uint8_t *__counted_by(size) buf,
                            size_t size, size_t *pos, struct exr_int_part *part);
exr_result interpret_header(exr_reader *r, struct exr_int_part *part);
exr_result part_chunk_count(exr_reader *r, struct exr_int_part *part,
                            uint32_t *out_count);
exr_result exr_sc_interpret_header(exr_reader *r);
exr_result exr_sc_part_chunk_count(exr_reader *r, int32_t part_idx,
                                   uint32_t *out_count);
exr_result read_scanline_part(exr_reader *r, struct exr_int_part *p,
                              int32_t part_idx, exr_part *out);
exr_result read_tiled_part(exr_reader *r, struct exr_int_part *p,
                           int32_t part_idx, exr_part *out);
exr_result exr_sc_parse_one_header(exr_reader *r, size_t *pos);
exr_result exr_sc_read_scanline_part(exr_reader *r, int32_t part_idx, exr_part *out);
exr_result exr_sc_read_tiled_part(exr_reader *r, int32_t part_idx, exr_part *out);
exr_result exr_sc_read_deep_scanline_part(exr_reader *r, int32_t part_idx, exr_part *out);
exr_result exr_sc_read_deep_tiled_part(exr_reader *r, int32_t part_idx, exr_part *out);
exr_result exr_sc_deep_decode_counts(exr_reader *r, int32_t part_idx, uint32_t idx,
                                     int bw, int bh, int is_tiled, int32_t *counts,
                                     uint64_t *out_total_samples);
exr_result exr_sc_deep_decode_samples(exr_reader *r, int32_t part_idx, uint32_t idx,
                                      int bw, int bh, int is_tiled,
                                      exr_buffer *chan_dst);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_EXR_READER_DECLS_H_ */
