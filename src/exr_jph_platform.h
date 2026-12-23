/*
 * TinyEXR - HTJ2K platform helpers and shared job context types.
 *
 * Plain-C definitions live in exr_jph_platform.c; checked units include this
 * header for the context layouts and the audited allocation/job helpers.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_JPH_PLATFORM_H_
#define TINYEXR_EXR_JPH_PLATFORM_H_

#include "exr_out_buf.h"
#include "exr_jph_profile.h"
#include "exr_jph_readers.h"
#include "exr_jph_entropy_reader.h"
#include "exr_jph_block.h"
#include "exr_jph_scalar.h"
#include "exr_jph_workspace.h"
#include "exr_jph_writer.h"
#include "exr_jph_packet_encode.h"
#include "exr_jph_packet_trust.h"
#include "exr_safec_helpers.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef struct {
    JphBuffer_decode_record records;
    size_t count;
    size_t tile_offset;
    exr_jph_gpu_block_decode_fn _Nullable gpu_fn;
    void *_Unchecked _Nullable gpu_user;
} JphCollectState;

typedef struct exr_jph_context_state {
    JphDecodeWorkspace decode_ws;
    JphPlanes planes;
    JphBuffer_precinct precincts;
    JphCodeblockList codeblocks;
    exr_jph_tag_tree inc_tree;
    exr_jph_tag_tree mmsb_tree;
    JphPlanes enc_planes;
    JphCodeblockList deferred; /* blocks decoded after the packets are parsed */
    int lazy_zero;
    JphBuffer_i32 enc_temp;   /* forward wavelet temporary plane */
    JphBuffer_u8 enc_out;     /* codestream before its exact-size copy */
} JphContextState;

typedef struct {
    const exr_allocator *_Unchecked a;
    const JphProfile *_Unchecked jp;
    JphPlanes *_Unchecked planes;
    const JphHtTables *_Unchecked htab;
    int use_avx2;
    const uint8_t *_Unchecked tile;
    size_t tile_size;
    const JphCodeblockSeg *_Unchecked segs;
    size_t count, per_group, groups;
    exr_result *_Unchecked rcs; /* one per group */
} JphDeferCtx;

typedef struct {
    JphBuffer_encode_record records;
    size_t count;
    JphBuffer_i32 coeffs;
    size_t coeff_count;
    exr_jph_gpu_block_encode_fn _Nullable gpu_enc_fn;
    void *_Unchecked _Nullable gpu_enc_user;
} JphEncCollect;

enum { JPH_GPU_ENCODE_STRIDE = 20480 };

JphBlockJob *_Owned _Nullable __counted_by(count)
jph_trust_alloc_block_jobs(const exr_allocator *a, size_t count);
exr_result *_Owned _Nullable __counted_by(count)
jph_trust_alloc_results(const exr_allocator *a, size_t count);
JphComponent *_Owned _Nullable __counted_by(count)
jph_trust_alloc_components(const exr_allocator *a, size_t count);
uint16_t *_Owned _Nullable __counted_by(count)
jph_trust_alloc_map(const exr_allocator *a, size_t count);
JphTagNode *_Owned _Nullable __counted_by(count)
jph_trust_alloc_tag_nodes(const exr_allocator *a, size_t count);
JphCodeblockSeg *_Owned _Nullable __counted_by(count)
jph_trust_alloc_codeblocks(const exr_allocator *a, size_t count, size_t bytes);

void jph_uvlc_init_tables_impl(JphHtTables *t);
void jph_vlc_init_tables_impl(JphHtTables *t);
void jph_init_uvlc_enc_tables(JphEncodeTables *tables);
void jph_init_vlc_enc_tables(JphEncodeTables *tables);
exr_result jph_decode_deferred_group(const exr_allocator *a, const JphProfile *jp,
    JphPlanes *planes, const JphHtTables *htab, int use_avx2,
    const uint8_t *__counted_by(tile_size) tile, size_t tile_size,
    const JphCodeblockSeg *__counted_by(count) segs, size_t count,
    size_t first, size_t end);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_EXR_JPH_PLATFORM_H_ */
