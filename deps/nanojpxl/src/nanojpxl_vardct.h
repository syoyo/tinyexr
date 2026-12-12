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
static inline void nj_dec_free(nj_dec *dec) { nj_memset(dec, 0, sizeof(*dec)); }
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
void nj_dct_2d(float *data, size_t stride, int w, int h, int inverse);
/* Inverse transform of a block whose only nonzero coefficients are the
   (w/8) x (h/8) LF corner. */
void nj_idct_2d_lf_only(float *data, size_t stride, int w, int h);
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

typedef struct {
    uint32_t nqf;
    uint32_t qf_thresholds[16];
    uint32_t nlf[3];
    int32_t lf_thresholds[3][16];
    uint8_t *block_ctx_map;
    uint32_t block_ctx_map_len;
    uint32_t num_block_clusters;
} nj_hf_block_ctx;

/* Slots are materialized on demand. The largest is 256x256 floats per
   channel, and a frame typically uses a handful of transform sizes, so
   building all 17 up front dominates the decode of a small image. */
struct nj_dq_encoding;
typedef struct {
    float *matrix[17][3];
    float *matrix_tr[17][3];
    struct nj_dq_encoding *enc;   /* 17 parsed, not-yet-built encodings */
} nj_dequant_matrices;

typedef struct {
    uint16_t *order[13][3];    /* NULL means "use the natural order" */
    nj_dec dist;
    int have_dist;
} nj_hf_pass;

/* Per-8x8-block varblock state. dct_select is NJ_BLK_* or a transform id. */
#define NJ_BLK_UNINIT   0xff
#define NJ_BLK_OCCUPIED 0xfe

typedef struct {
    uint8_t dct_select;
    uint8_t hf_nonzero_mask;
    uint8_t hf_transform_mask;
    int32_t hf_mul;
} nj_block_info;

typedef struct {
    int32_t *x_from_y, *b_from_y;
    uint32_t cfl_w, cfl_h;
    nj_block_info *block_info;
    uint32_t bw, bh;
    float *epf_sigma;
} nj_hf_meta;

/* Natural (zig-zag-ish) coefficient orders, materialized on demand. */
typedef struct {
    uint16_t *order[13];
} nj_natural_orders;

void nj_natural_orders_free(nj_ctx *ctx, nj_natural_orders *no);

void nj_quantizer_read(nj_br *br, nj_quantizer *q);
/* xyb: whether the frame is XYB-encoded, which decides the default Y-to-B
   correlation. */
void nj_lf_chan_corr_read(nj_br *br, nj_lf_chan_corr *c);
int nj_hf_block_ctx_read(nj_ctx *ctx, nj_br *br, nj_hf_block_ctx *bc);
void nj_hf_block_ctx_free(nj_ctx *ctx, nj_hf_block_ctx *bc);

int nj_dequant_matrices_read(nj_ctx *ctx, nj_br *br,
                              nj_dequant_matrices *dm, uint32_t num_lf_groups,
                              nj_ma_config *global_ma);
void nj_dequant_matrices_free(nj_ctx *ctx, nj_dequant_matrices *dm);
/* Builds the slot serving transform `tr`, if it is not built already. */
int nj_dequant_matrices_ensure(nj_ctx *ctx, nj_dequant_matrices *dm, int tr);

int nj_hf_pass_read(nj_ctx *ctx, nj_br *br, nj_hf_pass *hp,
                     const nj_hf_block_ctx *bc, uint32_t num_hf_presets,
                     nj_natural_orders *no);
void nj_hf_pass_free(nj_ctx *ctx, nj_hf_pass *hp);

/* Decodes one pass group's HF coefficients into three float planes (the
   quantized values are stored as int32 bit patterns). */
typedef struct {
    uint32_t num_hf_presets;
    const nj_hf_block_ctx *bc;
    nj_block_info *block_info;
    uint32_t bi_w, bi_h;
    size_t bi_stride;
    uint32_t jpeg_upsampling[3];
    const nj_mchan *lf_quant[3];   /* NULL when there is no LF image */
    nj_hf_pass *pass;
    uint32_t coeff_shift;
    nj_natural_orders *no;
    uint8_t discard_mask;              /* decode entropy, omit coefficient store */
} nj_hf_coeff_params;

int nj_write_hf_coeff(nj_ctx *ctx, nj_br *br,
                       const nj_hf_coeff_params *params, float *out[3],
                       size_t stride[3]);

void nj_hf_meta_free(nj_ctx *ctx, nj_hf_meta *m);
int nj_hf_meta_read(nj_ctx *ctx, nj_br *br, nj_hf_meta *m,
                     uint32_t num_lf_groups, uint32_t lf_group_idx,
                     uint32_t lf_width, uint32_t lf_height,
                     const uint32_t jpeg_upsampling[3], nj_ma_config *global_ma, const nj_epf *epf,
                     uint32_t quantizer_global_scale);

void nj_copy_lf_dequant(float *dst, size_t dstride, const nj_mchan *src,
                         const nj_quantizer *q, float m_lf,
                         int extra_precision);
int nj_adaptive_lf_smoothing(nj_ctx *ctx, float *plane[3], uint32_t width,
                              uint32_t height, size_t stride,
                              const float m_lf[3], const nj_quantizer *q);
void nj_cfl_lf(float *x, float *y, float *b, uint32_t w, uint32_t h,
                size_t stride, const nj_lf_chan_corr *corr);
void nj_cfl_hf(float *cx, float *cy, float *cb, size_t stride, uint32_t gw,
                uint32_t gh, const int32_t *x_from_y, const int32_t *b_from_y,
                uint32_t cfl_stride, const nj_lf_chan_corr *corr, int skip_x);
void nj_dequant_varblock(float *coeff, size_t stride, int tr, int32_t hf_mul,
                          int channel, const nj_dequant_matrices *dm,
                          const nj_quantizer *q, float qm_scale,
                          float quant_bias, float quant_bias_numerator);
void nj_transform_varblock(float *coeff, size_t stride, int tr);
void nj_transform_varblock_lf_only(float *coeff, size_t stride, int tr);
void nj_fill_varblock_lf(float *coeff, size_t stride, int tr,
                          const float *lf, size_t lf_stride, uint32_t lf_x,
                          uint32_t lf_y);

/* ===================================================================== */
/* filter -- gaborish and the edge-preserving filter                      */
/* ===================================================================== */

/* Filters plane[0..nchan-1] in place, each with its own weights. */
int nj_apply_gabor(nj_ctx *ctx, float *plane[3], int nchan, uint32_t w,
                    uint32_t h, size_t stride, const float weights[3][2]);
/* gray: plane[0] is a grayscale image that libjxl would filter as three
   identical channels; only plane[0] is read or written, and the result is
   what filtering three identical channels gives. */
int nj_apply_epf(nj_ctx *ctx, float *plane[3], int gray, uint32_t w,
                  uint32_t h, size_t stride, const float *sigma,
                  uint32_t sigma_stride, const nj_epf *epf);

#endif /* NANOJPXL_VARDCT_H_ */
