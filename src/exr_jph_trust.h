/*
 * TinyEXR - JPH workspace typed allocation helpers.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_JPH_TRUST_H
#define EXR_JPH_TRUST_H

#include "safec.h"
#include "exr_internal.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

JphPlane *_Owned _Nullable __counted_by(count)
jph_trust_alloc_planes(const exr_allocator *a, size_t count, size_t bytes);
void jph_trust_free_planes(const exr_allocator *a,
                           JphPlane *_Owned _Nullable data);
void jph_trust_free_codeblocks(const exr_allocator *a,
                               JphCodeblockSeg *_Owned _Nullable items);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* EXR_JPH_TRUST_H */
