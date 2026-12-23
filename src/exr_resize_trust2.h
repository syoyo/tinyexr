/*
 * TinyEXR - resize resizer allocation trust helper.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_RESIZE_TRUST2_H
#define EXR_RESIZE_TRUST2_H

#include "safec.h"
#include "exr_internal.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

exr_resizer *_Owned _Nullable
exr_trust_alloc_resizer(const exr_allocator *a);


#endif /* EXR_RESIZE_TRUST2_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
