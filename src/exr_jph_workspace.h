/*
 * TinyEXR HTJ2K reusable typed buffers.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_JPH_WORKSPACE_H_
#define TINYEXR_EXR_JPH_WORKSPACE_H_

#include "safec.h"
#include "exr.h"
#include "exr_jph_profile.h"
#include "exr_jph_plan.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif
#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct {
    uint32_t w, h;
} JphSize;

typedef struct {
    uint32_t w, h;
    uint32_t cb_w, cb_h;
    uint32_t kmax;
    uint8_t exists;
} JphBandGeom;

typedef struct {
    uint32_t bx0, bx1, by0, by1;
} JphBandWindow;

typedef struct {
    uint32_t num_w, num_h;
    uint32_t cur_x, cur_y;
    JphSize res_size;
    JphBandGeom bands[4];
    JphBandWindow windows[4];
    uint32_t window_x, window_y;
    uint8_t bands_valid;
    uint8_t windows_valid;
} JphPrecinctState;

typedef struct {
    uint32_t comp;
    uint32_t res;
    uint32_t band;
    uint32_t x0;
    uint32_t y0;
    uint32_t missing_msbs;
    uint32_t active_passes;
    uint32_t length0;
    uint32_t length1;
    uint32_t width;
    uint32_t height;
    /* Geometry is computed while parsing the packet. Keeping it with the
     * segment avoids rebuilding all four bands for every codeblock callback. */
    JphBandGeom band_geom;
    uint32_t plane_row_off;
    uint32_t plane_col_off;
    /* Where the block's bytes are in the tile, for a deferred decode. */
    size_t data_offset;
    size_t data_size;
} JphCodeblockSeg;

typedef struct {
    JphCodeblockSeg *_Owned _Nullable __counted_by_or_null(cap) items;
    size_t count;
    size_t cap;
} JphCodeblockList;

exr_result jph_codeblock_list_append(const exr_allocator *a,
    JphCodeblockList *list, JphCodeblockSeg seg);
void jph_codeblock_list_free(const exr_allocator *a, JphCodeblockList *_Empties list);

/* Counted pointers preserve the ABI of the corresponding plain C struct. */
#define JPH_BUFFER_STORAGE(type, kind) \
    typedef struct { \
        size_t capacity; \
        type *_Owned _Nullable __counted_by_or_null(capacity) data; \
    } JphBuffer_##kind; \
    void jph_buffer_free_##kind(const exr_allocator *a, JphBuffer_##kind *_Empties buffer);

#define JPH_BUFFER(type, kind) \
    JPH_BUFFER_STORAGE(type, kind) \
    exr_result jph_buffer_reserve_##kind(const exr_allocator *a, \
        JphBuffer_##kind *buffer, size_t count);

JPH_BUFFER(uint8_t, u8)
JPH_BUFFER(uint16_t, u16)
JPH_BUFFER(uint32_t, u32)
JPH_BUFFER(uint64_t, u64)
JPH_BUFFER(int32_t, i32)
JPH_BUFFER(int64_t, i64)
JPH_BUFFER(JphPrecinctState, precinct)
JPH_BUFFER(size_t, offset)
JPH_BUFFER_STORAGE(exr_jph_cb_record, decode_record)
JPH_BUFFER_STORAGE(exr_jph_enc_record, encode_record)
#undef JPH_BUFFER
#undef JPH_BUFFER_STORAGE

/* Grow plan storage while preserving its initialized prefix. */
exr_result jph_buffer_append_decode_record(const exr_allocator *a,
    JphBuffer_decode_record *buffer, size_t used, size_t needed);
exr_result jph_buffer_append_encode_record(const exr_allocator *a,
    JphBuffer_encode_record *buffer, size_t used, size_t needed);
exr_result jph_buffer_append_i32(const exr_allocator *a,
    JphBuffer_i32 *buffer, size_t used, size_t needed);

/* The requested prefix was initialized by append before transferring ownership. */
exr_jph_cb_record *_Owned _Nullable __counted_by(count)
jph_buffer_take_decode_record(JphBuffer_decode_record *_Empties buffer, size_t count);
exr_jph_enc_record *_Owned _Nullable __counted_by(count)
jph_buffer_take_encode_record(JphBuffer_encode_record *_Empties buffer, size_t count);
int32_t *_Owned _Nullable __counted_by(count)
jph_buffer_take_i32(JphBuffer_i32 *_Empties buffer, size_t count);

#define JPH_BUFFER_TRUST_DECL(type, kind) \
    type *_Owned _Nullable __counted_by(count) \
    jph_trust_alloc_##kind(const exr_allocator *a, size_t count, size_t bytes); \
    type *_Owned _Nullable __counted_by(count) \
    jph_trust_take_##kind(JphBuffer_##kind *_Empties buffer, size_t count);
JPH_BUFFER_TRUST_DECL(uint8_t, u8)
JPH_BUFFER_TRUST_DECL(uint16_t, u16)
JPH_BUFFER_TRUST_DECL(uint32_t, u32)
JPH_BUFFER_TRUST_DECL(uint64_t, u64)
JPH_BUFFER_TRUST_DECL(int32_t, i32)
JPH_BUFFER_TRUST_DECL(int64_t, i64)
JPH_BUFFER_TRUST_DECL(JphPrecinctState, precinct)
JPH_BUFFER_TRUST_DECL(size_t, offset)
JPH_BUFFER_TRUST_DECL(exr_jph_cb_record, decode_record)
JPH_BUFFER_TRUST_DECL(exr_jph_enc_record, encode_record)
#undef JPH_BUFFER_TRUST_DECL

typedef struct {
    JphBuffer_u16 scratch;
    JphBuffer_u32 v_n32;
    JphBuffer_u32 buf32;
    JphBuffer_i32 inv53_temp32;
    JphBuffer_i32 inv53_ev32;
    JphBuffer_i32 inv53_od32;
    JphBuffer_i64 inv53_ev64;
    JphBuffer_i64 inv53_od64;
    JphBuffer_u64 magsgn_bits;
    JphBuffer_u64 sigprop_bits;
    JphBuffer_u8 magsgn_dbuf;
    JphBuffer_u16 scratch64;
    JphBuffer_u64 v_n64;
    JphBuffer_u64 signmag64;
} JphDecodeWorkspace;

void jph_decode_workspace_init(JphDecodeWorkspace *ws);
void jph_decode_workspace_free(const exr_allocator *a, JphDecodeWorkspace *_Empties ws);

/* Make *ws an empty workspace. Safe C 0.5.14 gives `= {0}` on this nested
 * owning aggregate no ownership rule, and an owning struct cannot be
 * returned by value, so it is filled through the pointer. */
exr_result jph_prepare_codeblock64(const exr_allocator *a, JphDecodeWorkspace *ws,
    size_t scratch_count, size_t v_n_count, size_t sample_count);
exr_result jph_prepare_codeblock32(const exr_allocator *a, JphDecodeWorkspace *ws,
    size_t scratch_count, size_t v_n_count, size_t sample_count,
    size_t magsgn_words, size_t sigprop_words, int clear);

/* HALF-only tiles use 32-bit coefficient planes. FLOAT and UINT use 64-bit
 * planes so reversible lifting can represent all supported samples. */
typedef struct {
    uint32_t w, h;
    JphBuffer_i32 d32;
    JphBuffer_i64 d64;
} JphPlane;

typedef struct {
    size_t count;
    JphPlane *_Owned _Nullable __counted_by_or_null(count) data;
} JphPlanes;

exr_result jph_planes_reserve(const exr_allocator *a, JphPlanes *planes, size_t count);
void jph_planes_free(const exr_allocator *a, JphPlanes *_Empties planes);
exr_result jph_plane_prepare(const exr_allocator *a, JphPlane *plane, JphSize size, int use_i32);
/* The same, leaving the samples uninitialized when zero is 0: for a plane
 * whose every sample the caller writes next. */
exr_result jph_plane_prepare_ex(const exr_allocator *a, JphPlane *plane, JphSize size,
                                int use_i32, int zero);

/* All of jph_postprocess_component_planes + jph_planes_to_pixels for chunks
 * of full-size HALF channels on the bounded int32 path, with the finest
 * wavelet level fused with RCT, NLT and the pack (AVX2). map gives each
 * component's channel; dst holds count channels of w HALF samples a line.
 * EXR_ERROR_UNSUPPORTED, before any change, when the chunk does not qualify. */
exr_result jph_inverse_fused_half(const exr_allocator *a, const JphProfile *jp,
    JphPlanes *planes, JphDecodeWorkspace *ws, int threads,
    const uint16_t *__counted_by(count) map, size_t count,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size);

/* Inverse wavelet (one plane per worker when threads > 1), RCT and NLT. */
exr_result jph_postprocess_component_planes(const exr_allocator *a, const JphProfile *jp,
    JphPlanes *planes, JphDecodeWorkspace *ws, int threads);

exr_result jph_inverse_53_2d_i32_ws(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels, JphDecodeWorkspace *ws, int bounded);
exr_result jph_inverse_53_2d_i64(const exr_allocator *_Nullable a,
    int64_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels);
exr_result exr_jph_inverse_53_2d_i32(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels);

exr_result exr_jph_forward_53_2d_i32(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels);
/* The same for planes whose lifting stays inside int32 (the all-HALF encode:
 * kmax 20, five levels), which lets SIMD use int32 lanes. */
exr_result jph_forward_53_2d_i32_bounded(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels);
/* Forward 5/3 (bounded int32) on every int32 plane, one plane per worker. */
exr_result jph_forward_planes_i32_parallel(const exr_allocator *_Nullable a,
    JphPlane *__counted_by(count) planes, size_t count, unsigned levels, int threads);
/* The same with its temporary plane kept in *temp between calls. */
exr_result jph_forward_53_2d_i32_bounded_ws(const exr_allocator *_Nullable a,
    int32_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels, JphBuffer_i32 *temp);
exr_result jph_forward_53_2d_i64(const exr_allocator *_Nullable a,
    int64_t *_Nullable __counted_by_or_null(width * height) data, size_t width,
    size_t height, unsigned levels);

typedef struct {
    int32_t x, y, width, lines;
} JphPixelWindow;

void jph_pack_i32_to_half_scalar(uint8_t *__counted_by(n * 2) dst,
    const int32_t *__counted_by(n) src, size_t n);
exr_result jph_pixels_to_planes(JphPixelWindow window,
    const exr_channel *__counted_by(count) channels, size_t count,
    JphPlane *__counted_by(count) planes, const uint8_t *__counted_by(n) block, size_t n);
exr_result jph_planes_to_pixels(JphPixelWindow window,
    const exr_channel *__counted_by(count) channels, size_t count,
    const uint16_t *__counted_by(count) map, const JphPlane *__counted_by(count) planes,
    uint8_t *__counted_by(n) dst, size_t n);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif
#endif
