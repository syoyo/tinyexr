/*
 * TinyEXR HTJ2K codestream profile and marker readers.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_JPH_PROFILE_H_
#define TINYEXR_EXR_JPH_PROFILE_H_

#include "safec.h"
#include "exr.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef struct {
    uint8_t ssiz, xrsiz, yrsiz, nlt_type;
    /* A zero count means this component uses the default QCD. */
    uint8_t qcc_exp[16];
    uint8_t qcc_count, qcc_guard_bits;
} JphComponent;

typedef struct {
    uint32_t xsiz, ysiz, xosiz, yosiz;
    uint32_t xtsiz, ytsiz, xtosiz, ytosiz;
    uint32_t psot;
    size_t sot_offset, tile_offset, tile_data_size;
    uint16_t rsiz, csiz;
    JphComponent *_Owned _Nullable __counted_by_or_null(csiz) components;
    uint8_t qcd_exp[16];
    uint8_t qcd_count, qcd_guard_bits;
    uint8_t num_decomps, mc_trans;
    int saw_siz, saw_cap, saw_cod, saw_qcd, saw_sot;
    int saw_sod, saw_qcc;
} JphProfile;

typedef struct {
    size_t count;
    uint16_t *_Owned _Nullable __counted_by_or_null(count) map;
    size_t codestream_offset;
} JphChunkHeader;

exr_result jph_parse_ht_header(const exr_allocator *a, int32_t num_channels,
    const uint8_t *__counted_by(size) src, size_t size, JphChunkHeader *out);

static inline uint16_t jph_be16(const uint8_t *__counted_by(2) p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static inline uint32_t jph_be32(const uint8_t *__counted_by(4) p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* The caller initializes the profile to zero and releases its components. */
exr_result jph_parse_profile(const exr_allocator *a,
    const uint8_t *__counted_by(size) src, size_t size, JphProfile *jp);
void jph_profile_release(const exr_allocator *a, JphProfile *_Empties jp);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif
