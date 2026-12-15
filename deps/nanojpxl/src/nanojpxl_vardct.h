/*
 * nanojpxl - declarations of the VarDCT decoder.
 *
 * Cut from jxldec (MIT, see LICENSE): SIMD paths removed, allocation from the
 * decoder's arena, no libc or libm.
 *
 * Copyright (c) 2026 Krzysztof Kowalczyk (jxldec)
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: MIT
 */
#ifndef NANOJPXL_VARDCT_H_
#define NANOJPXL_VARDCT_H_

#include "nanojpxl_internal.h"
#include "nanojpxl_math.h"

#define NJ_MAX(a, b) ((a) > (b) ? (a) : (b))
#define NJ_SQRT2 1.4142135623730951f

/* The jxldec names the cut code uses, over nanojpxl's own entry points. */
static inline uint32_t nj_dec_read_clustered_no_lz77(nj_dec *dec, nj_br *br,
                                                     uint32_t cluster) {
    return nj_dec_read_clustered(dec, br, cluster, 0);
}
static inline uint32_t nj_dec_hybrid_uint(nj_br *br, const nj_int_config *cfg,
                                          uint32_t token) {
    return nj_read_uint(br, cfg, token);
}
float nj_br_f16(nj_br *br);

typedef struct {
    int enabled;
    float weights[3][2];
} nj_gabor;

typedef struct {
    int enabled;
    uint32_t iters;
    float sharp_lut[8];
    float channel_scale[3];
    float quant_mul;
    float pass0_sigma_scale;
    float pass2_sigma_scale;
    float border_sad_mul;
    float sigma_for_modular;
} nj_epf;

#define NJ_EPF_INV_SIGMA_NUM \
    (6.6f * (0.70710678118654752f - 1.0f))

typedef struct {
    uint32_t num_passes;
    uint32_t num_ds;
    uint32_t shift[16];
    uint32_t downsample[8];
    uint32_t last_pass[8];
} nj_passes;

/* In-place separable 2D DCT over a w x h block (stride in floats).
   inverse == 0 is the analysis transform, 1 the synthesis transform. */
void nj_dct_2d(float *__bidi_indexable data, size_t stride, int w, int h, int inverse);
/* Inverse transform of a block whose only nonzero coefficients are the
   (w/8) x (h/8) LF corner. */
void nj_idct_2d_lf_only(float *__bidi_indexable data, size_t stride, int w, int h);
float nj_scale_f(int c, int logb);

/* Varblock transform types, in bitstream order. */
typedef enum {
    NJ_TR_DCT8 = 0, NJ_TR_HORNUSS, NJ_TR_DCT2, NJ_TR_DCT4, NJ_TR_DCT16,
    NJ_TR_DCT32, NJ_TR_DCT16X8, NJ_TR_DCT8X16, NJ_TR_DCT32X8,
    NJ_TR_DCT8X32, NJ_TR_DCT32X16, NJ_TR_DCT16X32, NJ_TR_DCT4X8,
    NJ_TR_DCT8X4, NJ_TR_AFV0, NJ_TR_AFV1, NJ_TR_AFV2, NJ_TR_AFV3,
    NJ_TR_DCT64, NJ_TR_DCT64X32, NJ_TR_DCT32X64, NJ_TR_DCT128,
    NJ_TR_DCT128X64, NJ_TR_DCT64X128, NJ_TR_DCT256, NJ_TR_DCT256X128,
    NJ_TR_DCT128X256, NJ_TR_COUNT
} nj_transform_type;

typedef struct {
    uint32_t global_scale;
    uint32_t quant_lf;
} nj_quantizer;

typedef struct {
    uint32_t colour_factor;
    float base_correlation_x, base_correlation_b;
    uint32_t x_factor_lf, b_factor_lf;
} nj_lf_chan_corr;

/* Three planes in the arena, len floats (or int32 bit patterns) each, read
 * through nj_fplane. An EPF ring holds rows base.. of a full-size plane:
 * sample i of the full plane is at i - bias (the callers subtract it, so no
 * pointer outside the buffer is ever formed). */
typedef struct {
    float *_Unchecked NJ_NULLABLE p[3];
    size_t len;
    size_t bias;
} nj_fplanes;
__unsafe NJ_UNUSED static inline float *__bidi_indexable
nj_fplane(const nj_fplanes *s, int c) {
    return __unsafe_forge_bidi_indexable(
        float *, s->p[c], s->p[c] ? s->len * sizeof(float) : 0);
}
/* The same plane as int32: VarDCT accumulates the quantised coefficients as
 * integers in the float plane's bit patterns. */
__unsafe NJ_UNUSED static inline int32_t *__bidi_indexable
nj_fplane_bits(const nj_fplanes *s, int c) {
    return __unsafe_forge_bidi_indexable(
        int32_t *, s->p[c], s->p[c] ? s->len * sizeof(int32_t) : 0);
}
NJ_ZERO_FN(nj_fplanes_zero, nj_fplanes)

typedef struct {
    int32_t *_Unchecked NJ_NULLABLE p[3];
    size_t len;
} nj_iplanes;
__unsafe NJ_UNUSED static inline int32_t *__bidi_indexable
nj_iplane(const nj_iplanes *s, int c) {
    return __unsafe_forge_bidi_indexable(
        int32_t *, s->p[c], s->p[c] ? s->len * sizeof(int32_t) : 0);
}

typedef struct {
    uint32_t nqf;
    uint32_t qf_thresholds[16];
    uint32_t nlf[3];
    int32_t lf_thresholds[3][16];
    nj_buf_u8 map; /* the block context map */
    uint32_t num_block_clusters;
} nj_hf_block_ctx;
NJ_ZERO_FN(nj_hf_block_ctx_zero, nj_hf_block_ctx)

/* One channel's parameter list for a DCT-family matrix. */
typedef struct {
    float v[32];
    uint32_t n;
} nj_dq_params;

typedef struct nj_dq_encoding {
    int mode;            /* 0 dct, 1 hornuss, 2 dct2, 3 dct4, 4 dct4x8,
                            5 afv, 7 raw */
    nj_dq_params dct[3];
    nj_dq_params dct4x4[3];
    float fixed[3][9];
    float denominator;
    nj_buf_i32 raw[3];
} nj_dq_encoding;
NJ_BUF_FNS(dq_enc, nj_dq_encoding)
NJ_ZERO_FN(nj_dq_encoding_zero, nj_dq_encoding)

/* Slots are materialized on demand. The largest is 256x256 floats per
   channel, and a frame typically uses a handful of transform sizes, so
   building all 17 up front dominates the decode of a small image. */
typedef struct {
    nj_buf_f32 matrix[17][3];
    nj_buf_f32 matrix_tr[17][3];
    nj_buf_dq_enc enc;   /* 17 parsed, not-yet-built encodings */
} nj_dequant_matrices;
NJ_ZERO_FN(nj_dequant_matrices_zero, nj_dequant_matrices)

typedef struct {
    nj_buf_u16 order[13][3];    /* empty means "use the natural order" */
    nj_dec dist;
    int have_dist;
} nj_hf_pass;
NJ_BUF_FNS(hf_pass, nj_hf_pass)
NJ_ZERO_FN(nj_hf_pass_zero, nj_hf_pass)

/* Per-8x8-block varblock state. dct_select is NJ_BLK_* or a transform id. */
#define NJ_BLK_UNINIT   0xff
#define NJ_BLK_OCCUPIED 0xfe

typedef struct {
    uint8_t dct_select;
    uint8_t hf_nonzero_mask;
    uint8_t hf_transform_mask;
    int32_t hf_mul;
} nj_block_info;
NJ_BUF_FNS(blk, nj_block_info)

typedef struct {
    nj_buf_i32 x_from_y, b_from_y; /* cfl_w x cfl_h */
    uint32_t cfl_w, cfl_h;
    nj_buf_blk block_info;         /* bw x bh */
    uint32_t bw, bh;
    nj_buf_f32 epf_sigma;          /* bw x bh */
} nj_hf_meta;
NJ_ZERO_FN(nj_hf_meta_zero, nj_hf_meta)

/* Natural (zig-zag-ish) coefficient orders, materialized on demand. */
typedef struct {
    nj_buf_u16 order[13];
} nj_natural_orders;
NJ_ZERO_FN(nj_natural_orders_zero, nj_natural_orders)

void nj_natural_orders_free(nj_ctx *ctx, nj_natural_orders *no);

void nj_quantizer_read(nj_br *br, nj_quantizer *q);
/* xyb: whether the frame is XYB-encoded, which decides the default Y-to-B
   correlation. */
void nj_lf_chan_corr_read(nj_br *br, nj_lf_chan_corr *c);
int nj_hf_block_ctx_read(nj_ctx *ctx, nj_br *br, nj_hf_block_ctx *bc);
void nj_hf_block_ctx_free(nj_ctx *ctx, nj_hf_block_ctx *bc);

int nj_dequant_matrices_read(nj_ctx *ctx, nj_br *br,
                              nj_dequant_matrices *dm, uint32_t num_lf_groups,
                              nj_ma_config *NJ_NULLABLE global_ma);
void nj_dequant_matrices_free(nj_ctx *ctx, nj_dequant_matrices *dm);
/* Builds the slot serving transform `tr`, if it is not built already. */
int nj_dequant_matrices_ensure(nj_ctx *ctx, nj_dequant_matrices *dm, int tr);

int nj_hf_pass_read(nj_ctx *ctx, nj_br *br, nj_hf_pass *hp,
                     const nj_hf_block_ctx *bc, uint32_t num_hf_presets,
                     nj_natural_orders *no);
void nj_hf_pass_free(nj_ctx *ctx, nj_hf_pass *hp);

/* Decodes one pass group's HF coefficients into the three planes of `out`
   (the quantized values are stored as int32 bit patterns). The group's
   blocks start at block_info[bi_origin], its samples at out[out_origin]. */
typedef struct {
    uint32_t num_hf_presets;
    uint32_t bi_w, bi_h;
    size_t bi_origin, bi_stride; /* also of lf_quant */
    size_t out_origin, out_stride;
    uint32_t coeff_shift;
    uint8_t discard_mask;              /* decode entropy, omit coefficient store */
} nj_hf_coeff_params;

int nj_write_hf_coeff(nj_ctx *ctx, nj_br *br,
                       const nj_hf_coeff_params *params,
                       const nj_hf_block_ctx *bc, nj_hf_pass *pass,
                       nj_natural_orders *no,
                       nj_block_info *__counted_by(nbi) block_info, size_t nbi,
                       const nj_iplanes *NJ_NULLABLE lf_quant,
                       const nj_fplanes *out);

void nj_hf_meta_free(nj_ctx *ctx, nj_hf_meta *m);
int nj_hf_meta_read(nj_ctx *ctx, nj_br *br, nj_hf_meta *m,
                     uint32_t num_lf_groups, uint32_t lf_group_idx,
                     uint32_t lf_width, uint32_t lf_height,
                     const uint32_t *__counted_by(3) jpeg_upsampling,
                     nj_ma_config *NJ_NULLABLE global_ma,
                     const nj_epf *NJ_NULLABLE epf,
                     uint32_t quantizer_global_scale);

void nj_copy_lf_dequant(float *__bidi_indexable dst, size_t dstride,
                         const nj_mchan *src, const nj_quantizer *q,
                         float m_lf, int extra_precision);
int nj_adaptive_lf_smoothing(nj_ctx *ctx, const nj_fplanes *plane,
                              uint32_t width, uint32_t height, size_t stride,
                              const float *__counted_by(3) m_lf,
                              const nj_quantizer *q);
void nj_cfl_lf(const nj_fplanes *p, uint32_t w, uint32_t h, size_t stride,
                const nj_lf_chan_corr *corr);
void nj_cfl_hf(const nj_fplanes *p, size_t stride, uint32_t gw, uint32_t gh,
                const int32_t *__bidi_indexable x_from_y,
                const int32_t *__bidi_indexable b_from_y,
                uint32_t cfl_stride, const nj_lf_chan_corr *corr, int skip_x);
void nj_dequant_varblock(float *__bidi_indexable coeff, size_t stride, int tr,
                          int32_t hf_mul, int channel,
                          const nj_dequant_matrices *dm,
                          const nj_quantizer *q, float qm_scale,
                          float quant_bias, float quant_bias_numerator);
void nj_transform_varblock(float *__bidi_indexable coeff, size_t stride,
                           int tr);
void nj_transform_varblock_lf_only(float *__bidi_indexable coeff,
                                   size_t stride, int tr);
void nj_fill_varblock_lf(float *__bidi_indexable coeff, size_t stride, int tr,
                          const float *__bidi_indexable lf, size_t lf_stride,
                          uint32_t lf_x, uint32_t lf_y);

/* ===================================================================== */
/* filter -- gaborish and the edge-preserving filter                      */
/* ===================================================================== */

/* Filters the first nchan planes in place, each with its own weights. */
int nj_apply_gabor(nj_ctx *ctx, const nj_fplanes *plane, int nchan,
                    uint32_t w, uint32_t h, size_t stride,
                    const nj_gabor *gab);
/* gray: plane 0 is a grayscale image that libjxl would filter as three
   identical channels; only plane 0 is read or written, and the result is
   what filtering three identical channels gives. */
int nj_apply_epf(nj_ctx *ctx, const nj_fplanes *plane, int gray, uint32_t w,
                  uint32_t h, size_t stride,
                  const float *__bidi_indexable sigma, uint32_t sigma_stride,
                  const nj_epf *epf);

#endif /* NANOJPXL_VARDCT_H_ */
