/*
 * TinyEXR - resize axisfilter trust helper.
 *
 * Safe C does not infer the empty aggregate after individual field
 * moves, so freeing an axisfilter's owned arrays lives here.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_RESIZE_TRUST_H
#define EXR_RESIZE_TRUST_H

#include "safec.h"
#include "exr_internal.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

void exr_trust_axisfilter_free(const exr_allocator *a,
                                                      axisfilter *_Empties f);

void exr_trust_free_resizer(const exr_allocator *a,
                                                   exr_resizer *_Owned _Nullable r);


#endif /* EXR_RESIZE_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
