/*
 * TinyEXR - Safe C contracts for internal functions declared in the legacy
 * exr_internal.h: the same functions, re-declared with their bounds and
 * ownership so that strict files call them directly.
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

/* ---- struct field annotations (types redeclarations) ---------------------
 * The legacy definitions (include/exr.h, src/exr_internal.h) carry no
 * bounds; these redeclarations, believed under the types pragma above,
 * attach the documented invariants so strict code may read the fields
 * directly. Layout is unchanged (annotations only). Guarded by
 * __SAFE_C__: other compilers keep the legacy definitions. Field order
 * and types must match the originals exactly. */
#ifdef __SAFE_C__
struct exr_header {
    exr_part_type part_type;
    exr_compression compression;
    exr_line_order line_order;
    exr_box2i data_window;
    exr_box2i display_window;
    float pixel_aspect_ratio;
    float screen_window_center_x;
    float screen_window_center_y;
    float screen_window_width;
    uint8_t has_chromaticities;
    float chromaticities[8];
    int32_t num_channels;
    exr_channel *_Nullable __counted_by_or_null(num_channels) channels;
    uint8_t tiled;
    uint32_t tile_x_size;
    uint32_t tile_y_size;
    exr_tile_level_mode level_mode;
    exr_tile_rounding_mode rounding_mode;
    char name[EXR_MAX_NAME];
    exr_attr_list *_Nullable attrs;
};
struct exr_part {
    exr_header header;
    int32_t width;
    int32_t height;
    void *_Nullable *images;
    void *_Nullable images_block;
    uint8_t is_deep;
    int32_t *_Nullable __counted_by_or_null((size_t)width * (size_t)height)
        deep_sample_counts;
    void *_Nullable *deep_images;
    uint64_t deep_total_samples;
};
struct exr_image {
    int32_t num_parts;
    exr_part *_Nullable __counted_by_or_null(num_parts) parts;
    exr_allocator alloc;
};
struct exr_attribute {
    const char *__null_terminated name;
    const char *__null_terminated type_name;
    const void *__sized_by(size) data;
    uint32_t size;
};
struct exr_input_buffer {
    uint8_t *_Owned _Nullable __counted_by_or_null(capacity) data;
    size_t capacity, size, target;
    uint64_t offset, stamp;
};
struct exr_preview_image {
    uint32_t width;
    uint32_t height;
    const uint8_t *_Nullable pixels;
};
struct exr_attr {
    char *__null_terminated name;
    char *__null_terminated type_name;
    uint8_t *_Nullable data;
    uint32_t size;
};
struct exr_attr_list {
    exr_attr *_Nullable __counted_by_or_null(capacity) items;
    uint32_t count;
    uint32_t capacity;
};
struct exr_reader {
    exr_allocator alloc;
    exr_context *_Nullable context;
    exr_context codec_context;
    exr_context *_Nullable codec_cache;
    int codec_threads;

    exr_src_kind kind;
    const uint8_t *_Nullable __counted_by_or_null(mem_size) mem;
    size_t mem_size;
    int free_mem;
    exr_data_source src;

    int parsed;
    int parse_done;
    exr_result parse_rc;
    uint64_t metadata_bytes;
    uint64_t image_limit_override;
    int has_image_limit_override;
    uint32_t version_flags;
    int is_tiled;
    int is_multipart;
    int is_deep;
    int long_names;

    exr_int_part *_Nullable __counted_by_or_null(parts_cap) parts;
    int32_t num_parts;
    int32_t parts_cap;

    uint64_t file_size, source_base;
    exr_input_buffer prefix, ranges[3];
    exr_input_buffer *_Nullable pending_buffer;
    uint64_t input_clock;
    int have_pending;
    exr_pending_read pending;
    size_t scan_pos, scan_length, header_end, metadata_end;
    int scan_state, parse_stage;
    uint32_t scan_payload;
    int active_chunk;
    int32_t active_part;
    uint32_t active_index;
    void *_Nullable read_operation;
    void *_Nullable owned_source;
    void (*_Nullable close_source)(void *);
};
struct exr_buffer {
    void *_Nullable data;
    size_t size;
};
struct exr_const_buffer {
    const void *_Nullable data;
    size_t size;
};
struct exr_spectral_image {
    int32_t width, height;
    exr_spectrum_type type;
    int32_t num_wavelengths;
    float *_Owned _Nullable wavelengths;
    float *_Owned _Nullable stokes[4];
    char units[64];
    char handedness[8];
    exr_allocator alloc;
};
struct exr_lut3d {
    int size;
    const float *_Nullable data;
    float domain_min[3];
    float domain_max[3];
};
struct exr_zstd_layout {
    const exr_channel *_Nullable __counted_by_or_null(num_channels) channels;
    int32_t num_channels;
    int32_t x, y, width, num_lines;
    const int32_t *_Nullable counts;
    size_t first, stride;
    const uint8_t *_Nullable cum;
};
struct exr_int_part {
    exr_header header;
    uint64_t *_Nullable __counted_by_or_null(num_chunks) offsets;
    uint32_t num_chunks;
    int32_t width;
    int32_t height;
    int32_t num_x_levels;
    int32_t num_y_levels;
    int32_t *_Nullable level_width;
    int32_t *_Nullable level_height;
    int32_t *_Nullable level_x_tiles;
    int32_t *_Nullable level_y_tiles;
};
#endif /* __SAFE_C__ */

/* ---- checked arithmetic and allocators (exr_internal.h, exr_core.c) ----- */
exr_result exr_flat_plane_bytes(const exr_header *h, int32_t c, int32_t x0,
    int32_t y0, int32_t width, int32_t height, size_t *out);
void exr_deep_level_free(const exr_allocator *a, exr_part *level);
struct libdeflate_compressor;
struct libdeflate_decompressor;
struct libdeflate_compressor *_Owned _Nullable libdeflate_alloc_compressor(int compression_level);
void libdeflate_free_compressor(struct libdeflate_compressor *_Owned _Nullable compressor);
struct libdeflate_decompressor *_Owned _Nullable libdeflate_alloc_decompressor(void);
void libdeflate_free_decompressor(struct libdeflate_decompressor *_Owned _Nullable decompressor);
enum libdeflate_result;
size_t libdeflate_zlib_compress_bound(struct libdeflate_compressor *compressor,
    size_t in_nbytes);
size_t libdeflate_zlib_compress(struct libdeflate_compressor *compressor,
    const void *__sized_by(in_nbytes) in, size_t in_nbytes,
    void *__sized_by(out_nbytes_avail) out, size_t out_nbytes_avail);
enum libdeflate_result libdeflate_zlib_decompress(
    struct libdeflate_decompressor *decompressor,
    const void *__sized_by(in_nbytes) in, size_t in_nbytes,
    void *__sized_by(out_nbytes_avail) out, size_t out_nbytes_avail,
    size_t *actual_out_nbytes_ret);
uint32_t exr_simd_call_adler32(const uint8_t *__counted_by(n) data, size_t n,
    uint32_t adler);
void exr_simd_call_half_to_float(const uint16_t *__counted_by(n) src,
    float *__counted_by(n) dst, size_t n);
void exr_simd_call_float_to_half(const float *__counted_by(n) src,
    uint16_t *__counted_by(n) dst, size_t n);
void exr_fpnge_lookup_avx2(const exr_fpnge_table *t,
    const uint8_t *__counted_by(count) src, size_t count,
    uint8_t *__counted_by(count) nb, uint8_t *__counted_by(count) blo,
    uint8_t *__counted_by(count) bhi);
void exr_fpnge_lookup_sse41(const exr_fpnge_table *t,
    const uint8_t *__counted_by(count) src, size_t count,
    uint8_t *__counted_by(count) nb, uint8_t *__counted_by(count) blo,
    uint8_t *__counted_by(count) bhi);
size_t exr_fpnge_pack16_avx2(const uint8_t *__counted_by(count) nb,
    const uint8_t *__counted_by(count) blo,
    const uint8_t *__counted_by(count) bhi, size_t count,
    uint32_t *__counted_by(count / 2) combined,
    uint32_t *__counted_by(count / 2) cnb);
size_t exr_fpnge_pack16_sse41(const uint8_t *__counted_by(count) nb,
    const uint8_t *__counted_by(count) blo,
    const uint8_t *__counted_by(count) bhi, size_t count,
    uint32_t *__counted_by(count / 2) combined,
    uint32_t *__counted_by(count / 2) cnb);
int b44_once_begin(exr_atomic_long *state);
long b44_once_load(const exr_atomic_long *state);
void b44_once_finish(exr_atomic_long *state);
void exr_half_to_float(const uint16_t *__counted_by(count) src,
    float *__counted_by(count) dst, size_t count);
void exr_float_to_half(const float *__counted_by(count) src,
    uint16_t *__counted_by(count) dst, size_t count);
void jph_pack_i32_to_half_neon(uint8_t *__counted_by(2 * n) dst,
                                const int32_t *__counted_by(n) src, size_t n);
void jph_pack_i32_to_half_avx2(uint8_t *__counted_by(2 * n) dst,
    const int32_t *__counted_by(n) src, size_t n);
void jph_pack_i32_to_half_sse41(uint8_t *__counted_by(2 * n) dst,
    const int32_t *__counted_by(n) src, size_t n);
size_t jph_deinterleave_half_avx2(const uint8_t *__counted_by(2 * count) src,
    int32_t *__counted_by(count) dst, size_t count);
size_t jph_deinterleave_half_sse2(const uint8_t *__counted_by(2 * count) src,
    int32_t *__counted_by(count) dst, size_t count);
void exr_fpnge_lookup_scalar(const exr_fpnge_table *t,
    const uint8_t *__counted_by(count) src, size_t count,
    uint8_t *__counted_by(count) nb, uint8_t *__counted_by(count) blo,
    uint8_t *__counted_by(count) bhi);
size_t jph_forward_rct_i32_avx2(int32_t *__counted_by(count) c0, int32_t *__counted_by(count) c1, int32_t *__counted_by(count) c2,
                                size_t count);
size_t jph_inverse_rct_i32_avx2(int32_t *__counted_by(count) c0, int32_t *__counted_by(count) c1, int32_t *__counted_by(count) c2,
                                size_t count);
size_t jph_forward_rct_i32_sse2(int32_t *__counted_by(count) c0, int32_t *__counted_by(count) c1, int32_t *__counted_by(count) c2,
                                size_t count);
size_t jph_inverse_rct_i32_sse2(int32_t *__counted_by(count) c0, int32_t *__counted_by(count) c1, int32_t *__counted_by(count) c2,
                                size_t count);
void jph_nlt_type3_i32_avx2(int32_t *__counted_by(count) data, size_t count, int32_t biasm1);
void jph_nlt_type3_i32_sse2(int32_t *__counted_by(count) data, size_t count, int32_t biasm1);
void jph_nlt_type3_i32_neon(int32_t *__counted_by(count) data, size_t count, int32_t biasm1);
void jph_nlt_type3_i64_avx2(int64_t *__counted_by(count) data, size_t count, int64_t bias);
void jph_nlt_type3_i64_sse2(int64_t *__counted_by(count) data, size_t count, int64_t bias);
void jph_nlt_type3_i64_neon(int64_t *__counted_by(count) data, size_t count, int64_t bias);
void jph_enc_proc_pixel_8q_avx2(const int32_t *__counted_by(16 + 16 * contiguous) row0, const int32_t *__counted_by(16) row1,
                                int contiguous, uint32_t shift, uint32_t p,
                                int32_t *__counted_by(32) eq, int32_t *__counted_by(32) sarr,
                                int32_t *__counted_by(8) rho8, int32_t *__counted_by(8) eqmax8,
                                uint64_t *max_val);
void jph_enc_context_8q_avx2(int initial, const int32_t *__counted_by(32) eq,
                             const int32_t *__counted_by(8) rho8, const int32_t *__counted_by(8) eqmax8,
                             int32_t *__counted_by(528) e_line, int32_t *__counted_by(528) cx_line, uint32_t xv,
                             int *prev_cq, int *prev_e, int *prev_cx,
                             int32_t *__counted_by(8) cq8, int32_t *__counted_by(8) eps8, int32_t *__counted_by(8) uq8,
                             int32_t *__counted_by(8) Uq8);
void jph_enc_ms_prep_8q_avx2(const int32_t *__counted_by(8) rho8, const int32_t *__counted_by(8) Uq8,
                             const int32_t *__counted_by(8) tuple8, const int32_t *__counted_by(32) sarr,
                             int32_t *__counted_by(32) m_n, int32_t *__counted_by(32) cwd_s);
void jph_encode_prepare_quad_from32_sse2(const int32_t *__counted_by(((size_t)y0 + y + 1u) * stride + (size_t)x0 + x + 2u) plane_data,
                                          uint32_t stride, uint32_t x0,
                                          uint32_t y0, uint32_t x, uint32_t y,
                                          uint32_t shift, uint32_t p,
                                          int *rho, int *e_qmax, int *__counted_by(4) e_q,
                                          uint64_t *__counted_by(4) s, uint64_t *max_val);
void jph_encode_prepare_quad_i32_sse2(const int64_t *__counted_by(((size_t)y0 + y + 1u) * stride + (size_t)x0 + x + 2u) plane_data,
                                       uint32_t stride, uint32_t x0,
                                       uint32_t y0, uint32_t x, uint32_t y,
                                       uint32_t shift, uint32_t p,
                                       int *rho, int *e_qmax, int *__counted_by(4) e_q,
                                       uint64_t *__counted_by(4) s, uint64_t *max_val);
#if !defined(__x86_64__) && !defined(_M_X64) && !defined(__i386__) && !defined(_M_IX86)
/* The typedef lives in exr_internal.h's x86 block; forward-declare it on
 * other arches so the AVX2 contracts below still parse (the functions
 * themselves are x86-only and never defined/called here). */
typedef struct JphFrwdAvx2 JphFrwdAvx2;
#endif
void jph_decode_two_quad32_frwd_avx2(uint32_t *__counted_by(4) row0, uint32_t *__counted_by(4) row1,
                                     uint32_t *__counted_by(4) bottom_vn,
                                     const uint16_t *__counted_by(4) inf_uq,
                                     const uint32_t *__counted_by(2) u_q,
                                     JphFrwdAvx2 *magsgn, unsigned p);
int jph_step2_32_dbuf_avx2(uint32_t *__counted_by(buf_count) buf, size_t buf_count,
                           const uint16_t *__counted_by(scratch_count) scratch,
                           size_t scratch_count,
                           uint32_t *__counted_by(vn_count) vns, size_t vn_count,
                           const uint8_t *__counted_by(dcap) dbuf, size_t dcap,
                           uint32_t limit, uint32_t width, uint32_t height,
                           uint32_t sstr, uint32_t mmsbp2, unsigned p);
uint32_t jph_destuff_frwd_ff_avx2(const uint8_t *__counted_by(size) src, uint32_t size,
                                  uint8_t *__counted_by(cap) dst, size_t cap);
void jph_decode_four_quad16_frwd_avx2(uint32_t *__counted_by(8) row0, uint32_t *__counted_by(8) row1,
                                      uint16_t *__counted_by(8) bottom_vn,
                                      const uint16_t *__counted_by(8) inf_uq,
                                      const uint32_t *__counted_by(4) u_q,
                                      JphFrwdAvx2 *magsgn,
                                      unsigned p16);
void jph_decode_four_quad16_avx2(uint32_t *__counted_by(8) row0, uint32_t *__counted_by(8) row1,
                                 uint16_t *__counted_by(8) bottom_vn,
                                 const uint16_t *__counted_by(8) inf_uq,
                                 const uint32_t *__counted_by(4) u_q,
                                 const uint64_t *__counted_by(real_bits / 64u + 2u) bits, uint64_t real_bits,
                                 uint64_t *cursor, unsigned p16);
void jph_sigprop_quad_avx2(uint32_t *__counted_by(3u * sstr + 4u) dpp, uint32_t sstr,
                           uint16_t *__counted_by(2) prev_sig, const uint16_t *__counted_by(mstr + 2u) cur_sig,
                           uint32_t mstr, uint32_t prev, uint32_t pattern,
                           const uint64_t *__counted_by(real_bits / 64u + 2u) bits, uint64_t real_bits,
                           uint64_t *cursor, unsigned p,
                           uint32_t *out_prev);
void exr_image_free(exr_image *img);
exr_result exr_writer_finalize_ob(exr_writer *w, exr_out_buf *out);
const exr_allocator *exr_writer_allocator(const exr_writer *w);
exr_result exr_writer_begin_stream(exr_writer *w,
    const exr_data_sink *sink, exr_compression comp);
exr_result jph_inverse_53_i32_bounded_rows_avx2(
    const int32_t *__counted_by(width * rh) data, size_t width, size_t rw, size_t rh, int32_t *__counted_by(rw * rh) temp,
    int32_t *__counted_by(rw / 2 + rw % 2) ev, int32_t *__counted_by(rw / 2) od);
exr_result jph_inverse_53_vert_i32_bounded_avx2(const int32_t *__counted_by(rw * (lh + hh)) temp, size_t rw,
                                               size_t lh, size_t hh,
                                               int32_t *__counted_by(width * (lh + hh)) data, size_t width);
exr_result jph_inverse_53_i32_avx2(const int32_t *__counted_by(low_count) low, size_t low_count,
                                   const int32_t *__counted_by(high_count) high, size_t high_count,
                                   int32_t *__counted_by(out_count) out, size_t out_count,
                                   int64_t *__counted_by(low_count) ev, int64_t *__counted_by(high_count) od);
exr_result jph_inverse_53_i32_neon(const int32_t *__counted_by(low_count) low, size_t low_count,
                                   const int32_t *__counted_by(high_count) high, size_t high_count,
                                   int32_t *__counted_by(out_count) out, size_t out_count,
                                   int64_t *__counted_by(low_count) ev, int64_t *__counted_by(high_count) od);
exr_result jph_inverse_53_vert_i32_avx2(const int32_t *__counted_by(rw * (lh + hh)) temp, size_t rw,
                                        size_t lh, size_t hh,
                                        int32_t *__counted_by(width * (lh + hh)) data, size_t width);
exr_result jph_inverse_53_vert_i32_neon(const int32_t *__counted_by(rw * (lh + hh)) temp, size_t rw,
                                        size_t lh, size_t hh,
                                        int32_t *__counted_by(width * (lh + hh)) data, size_t width);
exr_result jph_inverse_53_i64_avx2(const int64_t *__counted_by(low_count) low, size_t low_count,
                                   const int64_t *__counted_by(high_count) high, size_t high_count,
                                   int64_t *__counted_by(out_count) out, size_t out_count,
                                   int64_t *__counted_by(low_count) ev, int64_t *__counted_by(high_count) od);
exr_result jph_inverse_53_i64_neon(const int64_t *__counted_by(low_count) low, size_t low_count,
                                   const int64_t *__counted_by(high_count) high, size_t high_count,
                                   int64_t *__counted_by(out_count) out, size_t out_count,
                                   int64_t *__counted_by(low_count) ev, int64_t *__counted_by(high_count) od);
exr_result jph_inverse_53_vert_i64_avx2(const int64_t *__counted_by(rw * (lh + hh)) temp, size_t rw,
                                        size_t lh, size_t hh,
                                        int64_t *__counted_by(width * (lh + hh)) data, size_t width);
exr_result jph_inverse_53_vert_i64_neon(const int64_t *__counted_by(rw * (lh + hh)) temp, size_t rw,
                                        size_t lh, size_t hh,
                                        int64_t *__counted_by(width * (lh + hh)) data, size_t width);
exr_result jph_forward_53_i32_avx2(const int32_t *__counted_by(n) src, size_t n, int32_t *__counted_by(low_count) low,
                                    size_t low_count, int32_t *__counted_by(high_count) high,
                                    size_t high_count, int64_t *__counted_by(low_count) ev, int64_t *__counted_by(high_count) od);
exr_result jph_forward_53_vert_i32_avx2(const int32_t *__counted_by(width * (lh + hh)) data, size_t width,
                                        size_t rw, size_t lh, size_t hh,
                                        int32_t *__counted_by(rw * (lh + hh)) temp);
exr_result jph_forward_53_vert_i32_bounded_avx2(const int32_t *__counted_by(width * (lh + hh)) data,
                                                size_t width, size_t rw, size_t lh, size_t hh,
                                                int32_t *__counted_by(rw * (lh + hh)) temp);
exr_result jph_forward_53_i32_bounded_avx2(const int32_t *__counted_by(n) src, size_t n,
                                           int32_t *__counted_by(low_count) low, size_t low_count,
                                           int32_t *__counted_by(high_count) high, size_t high_count);
exr_result jph_forward_53_i64_avx2(const int64_t *__counted_by(n) src, size_t n, int64_t *__counted_by(low_count) low,
                                   size_t low_count, int64_t *__counted_by(high_count) high,
                                   size_t high_count, int64_t *__counted_by(low_count) ev, int64_t *__counted_by(high_count) od);
exr_result jph_forward_53_i64_neon(const int64_t *__counted_by(n) src, size_t n, int64_t *__counted_by(low_count) low,
                                   size_t low_count, int64_t *__counted_by(high_count) high,
                                   size_t high_count, int64_t *__counted_by(low_count) ev, int64_t *__counted_by(high_count) od);
exr_result jph_forward_53_vert_i64_avx2(const int64_t *__counted_by(width * (lh + hh)) data, size_t width,
                                        size_t rw, size_t lh, size_t hh,
                                        int64_t *__counted_by(rw * (lh + hh)) temp);
exr_result jph_forward_53_vert_i64_neon(const int64_t *__counted_by(width * (lh + hh)) data, size_t width,
                                        size_t rw, size_t lh, size_t hh,
                                        int64_t *__counted_by(rw * (lh + hh)) temp);
exr_result jph_inverse_53_i32_bounded_fast_avx2(
    const int32_t *__counted_by(low_count) low, size_t low_count, const int32_t *__counted_by(high_count) high,
    size_t high_count, int32_t *__counted_by(out_count) out, size_t out_count, int32_t *__counted_by(low_count) ev,
    int32_t *__counted_by(high_count) od);
void jph_inv53_even_row_i32_avx2(int32_t *__counted_by(n) lo,
                                 const int32_t *__counted_by(n) hl,
                                 const int32_t *__counted_by(n) hr, size_t n);
void jph_inv53_odd_row_i32_avx2(int32_t *__counted_by(n) hi,
                                const int32_t *__counted_by(n) e0,
                                const int32_t *__counted_by(n) e1, size_t n);
exr_result exr_attr_list_append(const exr_allocator *a, exr_attr_list *list,
    const char *__counted_by(name_len) name, size_t name_len,
    const char *__counted_by(type_len) type, size_t type_len,
    const uint8_t *__counted_by(size) data, uint32_t size);
void exr_attr_list_free(const exr_allocator *a, exr_attr_list *_Owned _Nullable list);
void exr_parallel_for(int nthreads, int njobs, exr_par_fn fn, void *ctx);
void exr_parallel_caller(int nthreads, exr_par_fn worker, exr_caller_fn caller, void *ctx);
/* Platform worker pool / wait queue (exr_thread_platform.c, plain C). */
void exr_threads_pool_release(void);
void exr_threads_parallel_for_impl(int nthreads, int njobs, exr_par_fn fn,
                                   void *_Nullable ctx,
                                   exr_caller_fn _Nullable caller);
void exr_threads_yield(void);
exr_wait_queue *_Nullable exr_threads_wq_create(const exr_allocator *a);
void exr_threads_wq_free(const exr_allocator *a, exr_wait_queue *q);
void exr_threads_wq_lock(exr_wait_queue *q);
void exr_threads_wq_unlock(exr_wait_queue *q);
void exr_threads_wq_wait(exr_wait_queue *q);
void exr_threads_wq_notify(exr_wait_queue *q);
exr_writer *_Owned _Nullable exr_writer_new(exr_context *context,
    const exr_allocator *_Nullable alloc, exr_result *status);
exr_result exr_header_get_float_attribute(const exr_header *hdr,
    const char *name, float *out);
exr_result exr_deep_build_level(const exr_allocator *a, const exr_part *src,
    const uint64_t *prefix, int32_t lw, int32_t lh, exr_part *out);
exr_result exr_header_find_attribute(const exr_header *hdr, const char *name,
    exr_attribute *out);
exr_result exr_header_get_string_attribute(const exr_header *hdr,
    const char *name, char *_Nullable __counted_by_or_null(buf_size) buf,
    size_t buf_size, size_t *_Nullable out_len);
exr_result exr_header_set_attribute(const exr_allocator *_Nullable alloc, exr_header *hdr,
    const char *name, const char *type_name, const void *data, uint32_t size);
exr_result exr_header_set_string_attribute(const exr_allocator *_Nullable alloc,
    exr_header *hdr, const char *name, const char *value);
exr_result exr_header_set_int_attribute(const exr_allocator *_Nullable alloc,
    exr_header *hdr, const char *name, int32_t value);
exr_result exr_header_get_int_attribute(const exr_header *hdr,
    const char *name, int32_t *out);
exr_result exr_header_set_preview_image(const exr_allocator *alloc,
    exr_header *hdr, const exr_preview_image *preview);
exr_result exr_header_get_preview_image(const exr_header *hdr,
    exr_preview_image *out);
exr_result exr_spectral_fourier_fill(const exr_allocator *a, const exr_part *part,
    uint64_t limit, exr_spectral_image *out);
exr_result exr_save_to_file(const char *path, const exr_image *img,
    exr_compression comp);
exr_result exr_tonemap_float(float *__counted_by(pixel_count * (size_t)channels) dst,
    const float *__counted_by(pixel_count * (size_t)channels) src,
    size_t pixel_count, int channels, exr_tonemap_op op,
    const exr_tonemap_params *params);
exr_result exr_rgba_float_to_part(const exr_allocator *_Nullable a,
    const float *_Nullable rgba, int width, int height, int channels,
    exr_pixel_type dst_type, exr_part *_Nullable out);
unsigned tinyexr_zstd_is_error(size_t code);
exr_result exr_load_from_file(const char *path, const exr_allocator *alloc,
    exr_image *out);
exr_result exr_load_from_memory(const void *data, size_t size,
    const exr_allocator *alloc, exr_image *out);
exr_result exr_convert_pixels(void *_Nullable dst, exr_pixel_type dst_type,
    const void *_Nullable src,
    exr_pixel_type src_type, size_t count, exr_convert_mode mode);
exr_result exr_resize_float(const exr_allocator *_Nullable a, const float *_Nullable src, int src_w,
    int src_h, size_t src_row_stride, float *_Nullable dst, int dst_w, int dst_h,
    size_t dst_row_stride, int channels, exr_resize_filter filter,
    exr_edge_mode edge, int alpha_channel);
exr_result exr_color_apply_matrix(float *_Nullable __counted_by_or_null(pixel_count * (size_t)channels) dst,
    const float *_Nullable __counted_by_or_null(pixel_count * (size_t)channels) src,
    size_t pixel_count, int channels, const float m[_Nullable 9]);
exr_result exr_encode_transfer(float *_Nullable __counted_by_or_null(count) dst,
    const float *_Nullable __counted_by_or_null(count) src, size_t count,
    exr_transfer tf);
exr_result exr_decode_transfer(float *_Nullable __counted_by_or_null(count) dst,
    const float *_Nullable __counted_by_or_null(count) src, size_t count,
    exr_transfer tf);
exr_result exr_lut3d_apply(float *_Nullable __counted_by_or_null(pixel_count * (size_t)channels) dst,
    const float *_Nullable __counted_by_or_null(pixel_count * (size_t)channels) src,
    size_t pixel_count, int channels, const exr_lut3d *_Nullable lut,
    exr_lut_interp interp);
exr_result exr_zstd_compress(const exr_allocator *a,
    const uint8_t *__counted_by(n) src, size_t n, exr_out_buf *out);
size_t tinyexr_zstd_decompress(void *dst, size_t dst_capacity,
    const void *src, size_t src_size);
void exr_convert_zero_part(exr_part *p);
int exr_convert_set_part_channels(exr_part *p, const exr_allocator *a, int channels);
int exr_convert_set_part_images(exr_part *p, const exr_allocator *a, int channels);
void exr_convert_set_image(exr_part *p, int32_t c, void *_Owned _Nullable plane);
void exr_simd_call_mat3(float *__counted_by(px * (size_t)ch) dst,
    const float *__counted_by(px * (size_t)ch) src, size_t px, int ch,
    const float *__counted_by(9) m);
const exr_allocator *_Static _Nullable exr_default_allocator(void);
void exr_simd_call_axpy(float *__counted_by(n) acc,
    const float *__counted_by(n) x, float w, size_t n);
size_t tinyexr_zstd_compress(void *dst, size_t dst_capacity, const void *src,
    size_t src_size, int compression_level);
size_t tinyexr_zstd_compress_bound(size_t src_size);
void exr_simd_call_zx_join16(uint8_t *__counted_by(2 * count) dst,
    const uint8_t *__counted_by(count) p0, const uint8_t *__counted_by(count) p1,
    size_t count, int delta);
void exr_simd_call_zx_join32(uint8_t *__counted_by(4 * count) dst,
    const uint8_t *__counted_by(count) p0, const uint8_t *__counted_by(count) p1,
    const uint8_t *__counted_by(count) p2, const uint8_t *__counted_by(count) p3,
    size_t count, int delta);
void exr_wait_queue_lock(exr_wait_queue *q);
void exr_wait_queue_unlock(exr_wait_queue *q);
void exr_wait_queue_wait(exr_wait_queue *q);
void exr_wait_queue_notify(exr_wait_queue *q);
void exr_wait_queue_free(const exr_allocator *a, exr_wait_queue *q);
void exr_simd_call_u8_to_f32(float *__counted_by(n) dst,
    const uint8_t *__counted_by(n) src, size_t n, float scale);
void exr_simd_call_u16_to_f32(float *__counted_by(n) dst,
    const uint16_t *__counted_by(n) src, size_t n, float scale);
void exr_simd_call_f32_to_u8(uint8_t *__counted_by(n) dst,
    const float *__counted_by(n) src, size_t n, float scale);
void exr_simd_call_f32_to_u16(uint16_t *__counted_by(n) dst,
    const float *__counted_by(n) src, size_t n, float scale);
void exr_simd_call_predictor_decode(uint8_t *__counted_by(n) p, size_t n);
void exr_simd_call_predictor_encode(uint8_t *__counted_by(n) p, size_t n);
void exr_simd_call_interleave(const uint8_t *__counted_by(n) src,
    uint8_t *__counted_by(n) dst, size_t n);

exr_result exr_luminance_weights(const float chroma[_Nullable 8], int present,
    float yw[_Nullable 3]);
void *_Owned _Nullable exr_malloc(const exr_allocator *a, size_t size);
void *_Owned _Nullable exr_calloc(const exr_allocator *a, size_t count, size_t size);
char *_Owned _Nullable exr_strdup(const exr_allocator *a, const char *__null_terminated s);
void exr_free(const exr_allocator *a, void *_Owned _Nullable ptr);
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

void exr_context_destroy(exr_context *_Owned _Nullable ctx);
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
