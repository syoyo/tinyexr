/*
 * TinyEXR - HTJ2K wavelet parallel-job and fused-path helpers.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_JPH_WAVELET_TRUST_H
#define EXR_JPH_WAVELET_TRUST_H

#include "safec.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

const exr_allocator *jph_wavelet_allocator(const exr_allocator *_Nullable a);
exr_result jph_inverse_plane(const exr_allocator *_Nullable a, JphPlane *plane,
    uint8_t ssiz, unsigned num_decomps, unsigned stop, JphDecodeWorkspace *ws);
exr_result jph_forward_plane_i32(const exr_allocator *_Nullable a, JphPlane *plane,
                                 unsigned levels);

typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    JphPlane *_Unchecked planes;
    const JphComponent *_Unchecked components;
    size_t count;
    unsigned num_decomps, stop;
    exr_result *_Unchecked rcs; /* one per plane */
} JphInverseCtx;

#if defined(EXR_X86)
typedef struct {
    const exr_allocator *_Unchecked a;
    const JphPlane *_Unchecked planes;
    const JphComponent *_Unchecked comps;
    const uint16_t *_Unchecked map;   /* component -> channel */
    uint8_t *_Unchecked dst;
    size_t count, w, h, lw, hw, lh, hh, dst_size, line_bytes;
    size_t bands, per_band;
    int mc_trans;
    exr_result *_Unchecked _Nullable rcs; /* one per band */
} JphFusedCtx;
#endif

typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    JphPlane *_Unchecked planes;
    size_t count;
    unsigned levels;
    exr_result *_Unchecked rcs; /* one per plane */
} JphForwardCtx;

void jph_inverse_run(int threads, JphInverseCtx *ctx);
#if defined(EXR_X86)
exr_result jph_fused_run(JphFusedCtx *f, int threads, JphDecodeWorkspace *ws);
#endif
void jph_forward_run(int threads, JphForwardCtx *ctx);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* EXR_JPH_WAVELET_TRUST_H */
