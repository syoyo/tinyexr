/*
 * TinyEXR - DEFLATE Huffman table layout shared with the plain-C trust module.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_DEFLATE_TYPES_H_
#define TINYEXR_EXR_DEFLATE_TYPES_H_

#include "safec.h"

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

#define DEFL_MAX_HUFF_TABLES 3
#define DEFL_MAX_HUFF_SYMBOLS 288
#define DEFL_MAX_HUFF_SYMBOLS_0 288
#define DEFL_MAX_HUFF_SYMBOLS_1 32
#define DEFL_MAX_HUFF_SYMBOLS_2 19
#define DEFL_MAX_SUPPORTED_HUFF_CODESIZE 32

/* Counts are 32-bit: a 16-bit count wraps to 0 after 65536 uses, which would
 * leave a used symbol without a code. */
typedef struct {
    uint32_t count[DEFL_MAX_HUFF_TABLES][DEFL_MAX_HUFF_SYMBOLS];
    uint16_t codes[DEFL_MAX_HUFF_TABLES][DEFL_MAX_HUFF_SYMBOLS];
    uint8_t sizes[DEFL_MAX_HUFF_TABLES][DEFL_MAX_HUFF_SYMBOLS];
} defl_huff;

/* Tokens of the greedy LZ parser. */
typedef struct {
    uint32_t litrun;
    uint16_t len;
    uint16_t dist;
} tok;

defl_huff *_Owned _Nullable __counted_by(n)
exr_sc_defl_alloc_huff(const exr_allocator *a, size_t n, int clear);
tok *_Owned _Nullable __counted_by(n)
exr_sc_defl_alloc_tok(const exr_allocator *a, size_t n);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_EXR_DEFLATE_TYPES_H_ */
