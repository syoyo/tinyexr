/*
 * TinyEXR - PIZ workspace layouts shared with the plain-C trust module.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_PIZ_TYPES_H_
#define TINYEXR_EXR_PIZ_TYPES_H_

#include "safec.h"

#define PIZ_BITMAP_SIZE 8192
#define PIZ_USHORT_RANGE 65536
#define PIZ_HUF_ENCSIZE (PIZ_USHORT_RANGE + 1) /* 65537 */
#define HUF_DECBITS 14
#define HUF_DECSIZE (1 << HUF_DECBITS)

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef struct {
    uint32_t offset, count; /* range in long_storage */
} HufDec;

typedef struct {
    size_t offset, width, height, lanes, row_samples, samples, emitted;
    int sampling;
} PizChan;

typedef struct {
    int64_t *_Owned _Nullable __counted_by_or_null(PIZ_HUF_ENCSIZE) hcode;
    uint8_t *_Owned _Nullable __counted_by_or_null(PIZ_HUF_ENCSIZE) lengths;
    uint32_t *_Owned _Nullable __counted_by_or_null(symbols_capacity) symbols;
    size_t symbols_capacity;
    uint32_t *_Owned _Nullable __counted_by_or_null(HUF_DECSIZE) fast;
    HufDec *_Owned _Nullable __counted_by_or_null(HUF_DECSIZE) longdec;
    uint32_t *_Owned _Nullable __counted_by_or_null(HUF_DECSIZE) counts;
    uint32_t *_Owned _Nullable __counted_by_or_null(long_capacity) long_storage;
    size_t long_capacity;
    uint32_t *_Owned _Nullable __counted_by_or_null(ids_capacity) ids;
    size_t ids_capacity;
} PizHuffman;

typedef struct exr_piz_workspace {
    PizHuffman huffman;
    uint16_t *_Owned _Nullable __counted_by_or_null(PIZ_USHORT_RANGE) rev_lut;
    uint16_t *_Owned _Nullable __counted_by_or_null(tmp_capacity) tmp;
    size_t tmp_capacity;
    PizChan *_Owned _Nullable __counted_by_or_null(channels_capacity) channels;
    size_t channels_capacity;
    uint8_t *_Owned _Nullable __counted_by_or_null(PIZ_BITMAP_SIZE) bitmap;
    uint16_t bitmap_max;
    int bitmap_valid;
} PizHufWorkspace;

#define PIZ_ALLOC_DECLS(type, name) \
    type *_Owned _Nullable __counted_by(n) \
    piz_alloc_##name(const exr_allocator *a, size_t n, int clear);
PIZ_ALLOC_DECLS(uint16_t, u16)
PIZ_ALLOC_DECLS(uint32_t, u32)
PIZ_ALLOC_DECLS(int64_t, i64)
PIZ_ALLOC_DECLS(int, int)
PIZ_ALLOC_DECLS(HufDec, dec)
PIZ_ALLOC_DECLS(PizChan, chan)
#undef PIZ_ALLOC_DECLS

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_EXR_PIZ_TYPES_H_ */
