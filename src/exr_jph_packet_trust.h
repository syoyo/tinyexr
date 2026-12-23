/*
 * TinyEXR - HTJ2K packet prepare job helpers.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_JPH_PACKET_TRUST_H
#define EXR_JPH_PACKET_TRUST_H

#include "safec.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef struct {
    uint32_t x, y, w, h;
    uint16_t plane;
    uint8_t kmax;
} JphBlockJob;

typedef struct {
    const exr_allocator *_Unchecked a;
    const JphPlane *_Unchecked planes;
    size_t num_planes;
    const JphBlockJob *_Unchecked jobs;
    JphEncodedCb *_Unchecked out;
    size_t count, per_group, groups;
    exr_result *_Unchecked _Nullable rcs; /* one per group */
} JphPrepareCtx;

exr_result jph_prepare_group(const exr_allocator *a,
    const JphPlane *__counted_by(num_planes) planes, size_t num_planes,
    const JphBlockJob *__counted_by(count) jobs, JphEncodedCb *__counted_by(count) out,
    size_t count, size_t first, size_t end);

void jph_trust_prepare_job(void *vctx, int group);
void jph_trust_run_prepare(int threads, JphPrepareCtx *ctx);
JphEncodedCb *_Owned _Nullable __counted_by(count)
jph_trust_alloc_encoded_band(const exr_allocator *a, size_t count);
void jph_trust_move_encoded(JphEncodedCb *dst, JphEncodedCb *src);
void jph_trust_free_band_storage(const exr_allocator *a,
    JphEncodedCb *_Owned _Nullable blocks);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* EXR_JPH_PACKET_TRUST_H */
