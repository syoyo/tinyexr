/*
 * TinyEXR HTJ2K code-block interfaces.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_JPH_BLOCK_H_
#define TINYEXR_EXR_JPH_BLOCK_H_

#include "exr_jph_workspace.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif
#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct JphHtTables JphHtTables;
#define JPH_VLC_TBL_SIZE 1024u
#define JPH_UVLC_TBL0_SIZE (256u + 64u)
#define JPH_UVLC_TBL1_SIZE 256u
#define JPH_QUAD_STRIDE_QUADS 8u
#define JPH_QUAD_MAX_PER_ROW 513u
#define JPH_V_N_SIZE 516u
#define JPH_MAX_ENCODE_KMAX 36u

struct JphHtTables {
    uint16_t vlc_tbl0[JPH_VLC_TBL_SIZE];
    uint16_t vlc_tbl1[JPH_VLC_TBL_SIZE];
    uint16_t uvlc_tbl0[JPH_UVLC_TBL0_SIZE];
    uint16_t uvlc_tbl1[JPH_UVLC_TBL1_SIZE];
    uint8_t uvlc_bias[JPH_UVLC_TBL0_SIZE];
};

static inline uint32_t jph_popcount32(uint32_t v) {
    v = v - ((v >> 1u) & 0x55555555u);
    v = (v & 0x33333333u) + ((v >> 2u) & 0x33333333u);
    return (((v + (v >> 4u)) & 0x0f0f0f0fu) * 0x01010101u) >> 24u;
}

static inline uint32_t jph_load_u32_from_u16(const uint16_t *__counted_by(2) p) {
    return ((uint32_t)p[0]) | ((uint32_t)p[1] << 16u);
}

static inline uint64_t jph_mask64(uint32_t nbits) {
    return nbits >= 64u ? UINT64_MAX : ((UINT64_C(1) << nbits) - 1u);
}

/* Compute the magnitude in unsigned arithmetic, including INT64_MIN. */
static inline uint64_t jph_abs_i64_to_u64(int64_t v) {
    uint64_t mask = (uint64_t)(v >> 63);
    return ((uint64_t)v ^ mask) - mask;
}

static inline int jph_clz64(uint64_t v) {
    if (!v) return 64;
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_clzll(v); /* single lzcnt/bsr on x86; v != 0 guaranteed */
#else
    {
        int n = 0;
        if (!(v & UINT64_C(0xFFFFFFFF00000000))) { n += 32; v <<= 32; }
        if (!(v & UINT64_C(0xFFFF000000000000))) { n += 16; v <<= 16; }
        if (!(v & UINT64_C(0xFF00000000000000))) { n += 8;  v <<= 8;  }
        if (!(v & UINT64_C(0xF000000000000000))) { n += 4;  v <<= 4;  }
        if (!(v & UINT64_C(0xC000000000000000))) { n += 2;  v <<= 2;  }
        if (!(v & UINT64_C(0x8000000000000000))) { n += 1;  }
        return n;
    }
#endif
}

static inline int jph_clz32(uint32_t v) {
    if (!v) return 32;
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_clz(v);
#else
    {
        int n = 0;
        if (!(v & UINT32_C(0xFFFF0000))) { n += 16; v <<= 16; }
        if (!(v & UINT32_C(0xFF000000))) { n += 8;  v <<= 8;  }
        if (!(v & UINT32_C(0xF0000000))) { n += 4;  v <<= 4;  }
        if (!(v & UINT32_C(0xC0000000))) { n += 2;  v <<= 2;  }
        if (!(v & UINT32_C(0x80000000))) { n += 1;  }
        return n;
    }
#endif
}

static inline uint32_t jph_divceil_u32(uint32_t a, uint32_t b) {
    return b ? a / b + (a % b != 0) : 0;
}

static inline uint32_t jph_ceil_div_pow2_u32(uint32_t v, uint32_t shift) {
    while (shift--) v = v / 2u + v % 2u;
    return v;
}

static inline JphSize jph_resolution_size(JphSize comp_size, uint32_t num_decomps,
                                   uint32_t res) {
    uint32_t shift = num_decomps - res;
    JphSize s;
    s.w = jph_ceil_div_pow2_u32(comp_size.w, shift);
    s.h = jph_ceil_div_pow2_u32(comp_size.h, shift);
    return s;
}

static inline void jph_build_band_geoms_from_size(JphSize comp_size,
                                            uint32_t num_decomps,
                                            uint32_t res,
                                            JphBandGeom *__counted_by(4) bands) {
    JphSize rs;
    uint32_t shift = num_decomps - res;
    rs.w = jph_ceil_div_pow2_u32(comp_size.w, shift);
    rs.h = jph_ceil_div_pow2_u32(comp_size.h, shift);
    for (size_t i = 0; i < 4u; ++i) bands[i] = (JphBandGeom){0};

    if (res == 0u) {
        bands[0].w = rs.w; bands[0].h = rs.h;
        bands[0].exists = (rs.w != 0u && rs.h != 0u);
        return;
    }
    bands[1].w = rs.w >> 1u;  bands[1].h = rs.h / 2u + rs.h % 2u;
    bands[2].w = rs.w / 2u + rs.w % 2u; bands[2].h = rs.h >> 1u;
    bands[3].w = rs.w >> 1u;  bands[3].h = rs.h >> 1u;
    for (uint32_t b = 1; b < 4; ++b)
        bands[b].exists = (bands[b].w != 0u && bands[b].h != 0u);
}

static inline void jph_band_offsets(JphSize comp_size, uint32_t num_decomps,
                             uint32_t res, uint32_t band,
                             uint32_t *row_off, uint32_t *col_off) {
    JphSize rs = jph_resolution_size(comp_size, num_decomps, res);
    *row_off = 0u;
    *col_off = 0u;
    if (res == 0u || band == 0u) return;
    if (band == 1u) {
        *col_off = rs.w / 2u + rs.w % 2u;
    } else if (band == 2u) {
        *row_off = rs.h / 2u + rs.h % 2u;
    } else if (band == 3u) {
        *row_off = rs.h / 2u + rs.h % 2u;
        *col_off = rs.w / 2u + rs.w % 2u;
    }
}

/* The final row only needs width elements, even with a larger stride. */
static inline int jph_block_destination_fits(size_t width, size_t height,
                                             size_t stride, size_t count) {
    return height > 0 && width > 0 && stride >= width && count >= width &&
           height - 1u <= (count - width) / stride;
}

exr_result jph_build_sigma_map(uint16_t *__counted_by(count) scratch, size_t count,
    uint32_t stride, uint32_t sigma_stride, uint32_t width, uint32_t height,
    int use_avx2);
exr_result jph_store_codeblock32(const uint32_t *__counted_by(src_count) src,
    size_t src_count, size_t src_stride,
    int64_t *_Nullable __counted_by_or_null(out_count) out64,
    int32_t *_Nullable __counted_by_or_null(out_count) out32,
    size_t out_count, size_t out_stride, size_t width, size_t height,
    unsigned shift, int use_avx2);

typedef struct {
    uint8_t pre, pre_len, suf, suf_len, ext, ext_len;
} JphUvlcEnc;

/* U_q pairs below this have no extension bits: one table entry each. */
#define JPH_UVLC_PAIR_N 33u

typedef struct {
    JphUvlcEnc uvlc[75];
    uint16_t vlc0[2048], vlc1[2048];
    /* [initial row][u_q0 * 33 + u_q1]: the pair's U-VLC codeword << 5 |
     * its length, as jph_encode_uvlc_pair writes it (after OpenJPH's
     * uvlc_tbl_pair1/2). */
    uint32_t uvlc_pair[2][JPH_UVLC_PAIR_N * JPH_UVLC_PAIR_N];
} JphEncodeTables;

__unsafe const JphEncodeTables *_Static jph_encoder_tables(void);
exr_result jph_encode_block(
    const int64_t *_Nullable __counted_by_or_null(plane_count) plane64,
    const int32_t *_Nullable __counted_by_or_null(plane_count) plane32,
    size_t plane_count, uint32_t plane_stride,
    uint32_t cb_x0, uint32_t cb_y0, uint32_t cb_w, uint32_t cb_h, uint32_t kmax,
    uint32_t *out_missing_msbs, uint32_t *__counted_by(2) out_lengths,
    uint8_t *__counted_by(out_cap) out_buf, size_t out_cap, size_t *out_size);

__unsafe const JphHtTables *_Static jph_ht_tables(void);
exr_result jph_decode_block_coefficients(const JphCodeblockSeg *seg,
    const uint8_t *__counted_by(data_size) data, size_t data_size,
    const JphHtTables *htab,
    int64_t *_Nullable __counted_by_or_null(out_count) out64,
    int32_t *_Nullable __counted_by_or_null(out_count) out32,
    size_t out_count, uint32_t out_stride, uint32_t kmax,
    const exr_allocator *a, JphDecodeWorkspace *_Nullable ws, int use_avx2);
exr_result jph_decode_block64_cleanup(const JphCodeblockSeg *seg,
    const uint8_t *__counted_by(data_size) data, size_t data_size,
    const JphHtTables *htab, int64_t *__counted_by(out_count) out,
    size_t out_count, uint32_t out_stride, uint32_t kmax,
    const exr_allocator *a, JphDecodeWorkspace *_Nullable ws);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif
#endif
