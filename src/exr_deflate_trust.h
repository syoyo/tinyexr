/*
 * TinyEXR - deflate Huffman table allocation trust helper.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_DEFLATE_TRUST_H
#define EXR_DEFLATE_TRUST_H

#include "safec.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

defl_huff *_Owned _Nullable enc_alloc_huff(const exr_allocator *a);


#endif /* EXR_DEFLATE_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
