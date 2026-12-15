/*
 * nanojpxl - VarDCT coefficients, dequantisation and inverse varblock transforms.
 *
 * Cut from jxldec (MIT, see LICENSE): SIMD paths removed, allocation from the
 * decoder's arena, no libc or libm.
 *
 * Copyright (c) 2026 Krzysztof Kowalczyk (jxldec)
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: MIT
 */
#include "nanojpxl_vardct.h"


/* SSE2 is baseline on x64. -DJXL_VARDCT_FORCE_SCALAR builds the scalar path
   alone so the two can be diffed. The SSE2 loops here run across x with no
   cross-lane dependency, so each lane performs the same operations in the
   same order as the scalar code and rounds identically. The AVX2+FMA
   dequantiser (dequant_varblock8_core) is the exception: it uses the
   approximate reciprocal plus one FMA refinement step where the others
   divide, so its output is close to, not identical to, the scalar path's. */

/* ===================================================================== */
/* transform type tables                                                  */
/* ===================================================================== */

/* {blocks wide, blocks high} per transform type. */
static const uint8_t tr_size[NJ_TR_COUNT][2] = {
    {1,1},{1,1},{1,1},{1,1},{2,2},{4,4},{1,2},{2,1},{1,4},{4,1},{2,4},{4,2},
    {1,1},{1,1},{1,1},{1,1},{1,1},{1,1},{8,8},{4,8},{8,4},{16,16},{8,16},
    {16,8},{32,32},{16,32},{32,16}
};

static const uint8_t tr_matrix_idx[NJ_TR_COUNT] = {
    0,1,2,3,4,5,6,6,7,7,8,8,9,9,10,10,10,10,11,12,12,13,14,14,15,16,16
};

static const uint8_t tr_order[NJ_TR_COUNT] = {
    0,1,1,1,2,3,4,4,5,5,6,6,1,1,1,1,1,1,7,8,8,9,10,10,11,12,12
};

/* {width, height} of the dequantization matrix, in samples. */
static const uint16_t tr_matrix_dims[17][2] = {
    {8,8},{8,8},{8,8},{8,8},{16,16},{32,32},{16,8},{32,8},{32,16},{8,8},
    {8,8},{64,64},{64,32},{128,128},{128,64},{256,256},{256,128}
};

static void nj_tr_select_size(int tr, uint32_t *bw, uint32_t *bh) {
    *bw = tr_size[tr][0];
    *bh = tr_size[tr][1];
}

static int nj_tr_matrix_index(int tr) { return tr_matrix_idx[tr]; }
static int nj_tr_order_id(int tr) { return tr_order[tr]; }

static void nj_tr_matrix_size(int tr, uint32_t *w, uint32_t *h) {
    int idx = tr_matrix_idx[tr];
    *w = tr_matrix_dims[idx][0];
    *h = tr_matrix_dims[idx][1];
}

static int nj_tr_need_transpose(int tr) {
    switch (tr) {
        case NJ_TR_HORNUSS: case NJ_TR_DCT2: case NJ_TR_DCT4:
        case NJ_TR_DCT4X8: case NJ_TR_DCT8X4:
        case NJ_TR_AFV0: case NJ_TR_AFV1: case NJ_TR_AFV2: case NJ_TR_AFV3:
            return 0;
        default: return tr_size[tr][1] >= tr_size[tr][0];
    }
}

/* ===================================================================== */
/* natural coefficient order                                              */
/* ===================================================================== */

static const uint16_t order_block_sizes[13][2] = {
    {8,8},{8,8},{16,16},{32,32},{16,8},{32,8},{32,16},{64,64},{64,32},
    {128,128},{128,64},{256,256},{256,128}
};

/* Coefficients are visited LF-block first, then along anti-diagonals. The
   `x < lbw && y < lbw` test (lbw twice) mirrors libjxl exactly. */
static void fill_natural_order(uint32_t bw, uint32_t bh,
                               uint16_t *__bidi_indexable out) {
    uint32_t y_scale = bw / bh;
    uint32_t lbw = bw / 8, lbh = bh / 8;
    uint32_t idx = 0, dist;

    while (idx < lbw * lbh) {
        uint32_t x = idx % lbw;
        uint32_t y = idx / lbw;
        out[idx * 2] = (uint16_t)x;
        out[idx * 2 + 1] = (uint16_t)y;
        idx++;
    }
    for (dist = 1; dist < 2 * bw; dist++) {
        uint32_t margin = dist > bw ? dist - bw : 0;
        uint32_t order;
        for (order = margin; order < dist - margin; order++) {
            uint32_t x, y;
            if (dist % 2 == 1) { x = order; y = dist - 1 - order; }
            else { x = dist - 1 - order; y = order; }
            if (x < lbw && y < lbw) continue;
            if (y % y_scale != 0) continue;
            out[idx * 2] = (uint16_t)x;
            out[idx * 2 + 1] = (uint16_t)(y / y_scale);
            idx++;
        }
    }
}

/* Builds natural order `order_id` if it is not built yet; -1 without
   memory. */
static int nj_natural_order(nj_ctx *ctx, nj_natural_orders *no, int order_id) {
    uint32_t bw, bh;
    if (order_id < 0 || order_id >= 13) return -1;
    if (no->order[order_id].data) return 0;
    bw = order_block_sizes[order_id][0];
    bh = order_block_sizes[order_id][1];
    if (nj_buf_alloc_u16(ctx, &no->order[order_id], (size_t)bw * bh * 2) != 0)
        return -1;
    fill_natural_order(bw, bh, nj_u16s(&no->order[order_id]));
    return 0;
}

void nj_natural_orders_free(nj_ctx *ctx, nj_natural_orders *no) {
    (void)ctx;
    nj_natural_orders_zero(no);
}

/* ===================================================================== */
/* quantizer / channel correlation / block contexts                       */
/* ===================================================================== */

void nj_quantizer_read(nj_br *br, nj_quantizer *q) {
    q->global_scale = nj_br_u32(br, 1, 11, 2049, 11, 4097, 12, 8193, 16);
    q->quant_lf = nj_br_u32(br, 16, 0, 1, 5, 1, 8, 1, 16);
}

void nj_lf_chan_corr_read(nj_br *br, nj_lf_chan_corr *c) {
    c->colour_factor = 84;
    c->base_correlation_x = 0.0f;
    /* The default Y-to-B correlation is 1.0 for every frame, XYB or not:
       libjxl's decoder builds its ColorCorrelationMap with XYB = true. Only
       its encoder zeroes it for non-XYB frames, and then writes the 0
       explicitly (not "all default"). Affinity Photo writes plain-RGB VarDCT
       frames that rely on the 1.0 default (issue #2). */
    c->base_correlation_b = 1.0f;
    c->x_factor_lf = 128;
    c->b_factor_lf = 128;
    if (nj_br_bool(br)) return;
    c->colour_factor = nj_br_u32(br, 84, 0, 256, 0, 2, 8, 258, 16);
    c->base_correlation_x = nj_br_f16(br);
    c->base_correlation_b = nj_br_f16(br);
    c->x_factor_lf = nj_br_read(br, 8);
    c->b_factor_lf = nj_br_read(br, 8);
}

static const uint8_t default_block_ctx_map[39] = {
    0, 1, 2, 2, 3, 3, 4, 5, 6, 6, 6, 6, 6, 7, 8, 9, 9, 10, 11, 12, 13, 14, 14,
    14, 14, 14, 7, 8, 9, 9, 10, 11, 12, 13, 14, 14, 14, 14, 14
};

int nj_hf_block_ctx_read(nj_ctx *ctx, nj_br *br, nj_hf_block_ctx *bc) {
    uint32_t bsize = 1, i, c;

    nj_hf_block_ctx_zero(bc);
    if (nj_br_bool(br)) {
        bc->num_block_clusters = 15;
        if (nj_buf_alloc_raw_u8(ctx, &bc->map, 39) != 0) return -1;
        nj_copy_u8(nj_u8s(&bc->map), default_block_ctx_map, 39);
        return 0;
    }

    for (c = 0; c < 3; c++) {
        bc->nlf[c] = nj_br_read(br, 4);
        if (bc->nlf[c] > 15) return -1;
        bsize *= bc->nlf[c] + 1;
        for (i = 0; i < bc->nlf[c]; i++) {
            uint32_t t = nj_br_u32(br, 0, 4, 16, 8, 272, 16, 65808, 32);
            bc->lf_thresholds[c][i] = nj_unpack_signed(t);
        }
    }
    bc->nqf = nj_br_read(br, 4);
    if (bc->nqf > 15) return -1;
    bsize *= bc->nqf + 1;
    for (i = 0; i < bc->nqf; i++) {
        bc->qf_thresholds[i] = 1 + nj_br_u32(br, 0, 2, 4, 3, 12, 5, 44, 8);
    }
    if (br->err || bsize > 64) {
        NJ_ERR(ctx, "vardct: bad block context sizes");
        return -1;
    }

    if (nj_buf_alloc_u8(ctx, &bc->map, (size_t)bsize * 39) != 0) return -1;
    if (nj_read_clusters(ctx, br, bsize * 39, nj_u8s(&bc->map),
                          &bc->num_block_clusters) != 0)
        return -1;
    /* libjxl's limit (entropy_coder.cc). */
    if (bc->num_block_clusters > 16) {
        NJ_ERR(ctx, "vardct: too many block contexts");
        return -1;
    }
    return 0;
}

void nj_hf_block_ctx_free(nj_ctx *ctx, nj_hf_block_ctx *bc) {
    (void)ctx;
    bc->map.data = NULL;
    bc->map.size = 0;
}

/* ===================================================================== */
/* dequantization matrices                                                */
/* ===================================================================== */

static const float dq_seq_a[7] = {
    -1.025f, -0.78f, -0.65012f, -0.19041574f, -0.20819396f, -0.421064f,
    -0.32733846f
};
static const float dq_seq_b[7] = {
    -0.30419582f, -0.36330363f, -0.3566038f, -0.34430745f, -0.33699593f,
    -0.30180866f, -0.27321684f
};
static const float dq_seq_c[7] = {
    -1.2f, -1.2f, -0.8f, -0.7f, -0.7f, -0.4f, -0.5f
};
static const float dct4x8_params[3][4] = {
    {2198.0505f, -0.96269625f, -0.7619425f, -0.65511405f},
    {764.36554f, -0.926302f, -0.967523f, -0.2784529f},
    {527.10754f, -1.4594386f, -1.4500821f, -1.5843723f}
};
static const float dct4_params[3][4] = {
    {2200.0f, 0.0f, 0.0f, 0.0f},
    {392.0f, 0.0f, 0.0f, 0.0f},
    {112.0f, -0.25f, -0.25f, -0.5f}
};

static void dq_seq(nj_dq_encoding *e, float a, float b, float c) {
    int i;
    e->mode = 0;
    e->dct[0].n = e->dct[1].n = e->dct[2].n = 8;
    e->dct[0].v[0] = a;
    e->dct[1].v[0] = b;
    e->dct[2].v[0] = c;
    for (i = 0; i < 7; i++) {
        e->dct[0].v[i + 1] = dq_seq_a[i];
        e->dct[1].v[i + 1] = dq_seq_b[i];
        e->dct[2].v[i + 1] = dq_seq_c[i];
    }
}

static void dq_set_dct(nj_dq_encoding *e, const float *__counted_by(n0) c0,
                       uint32_t n0, const float *__counted_by(n1) c1,
                       uint32_t n1, const float *__counted_by(n2) c2,
                       uint32_t n2) {
    e->mode = 0;
    nj_copy_f32(e->dct[0].v, c0, n0); e->dct[0].n = n0;
    nj_copy_f32(e->dct[1].v, c1, n1); e->dct[1].n = n1;
    nj_copy_f32(e->dct[2].v, c2, n2); e->dct[2].n = n2;
}

static void dq_default(nj_dq_encoding *e, int tr) {
    static const float d8_0[6] = {3150.0f, 0.0f, -0.4f, -0.4f, -0.4f, -2.0f};
    static const float d8_1[6] = {560.0f, 0.0f, -0.3f, -0.3f, -0.3f, -0.3f};
    static const float d8_2[6] = {512.0f, -2.0f, -1.0f, 0.0f, -1.0f, -2.0f};
    static const float d16_0[7] = {8996.873f, -1.3000778f, -0.4942453f,
                                   -0.43909377f, -0.6350102f, -0.9017726f,
                                   -1.6162099f};
    static const float d16_1[7] = {3191.4836f, -0.67424583f, -0.80745816f,
                                   -0.4492584f, -0.3586544f, -0.3132239f,
                                   -0.37615025f};
    static const float d16_2[7] = {1157.504f, -2.0531423f, -1.4f, -0.5068713f,
                                   -0.4270873f, -1.4856834f, -4.920914f};
    static const float d32_0[8] = {15718.408f, -1.025f, -0.98f, -0.9012f,
                                   -0.4f, -0.48819396f, -0.421064f, -0.27f};
    static const float d32_1[8] = {7305.7637f, -0.8041958f, -0.76330364f,
                                   -0.5566038f, -0.49785304f, -0.43699592f,
                                   -0.40180868f, -0.27321684f};
    static const float d32_2[8] = {3803.5317f, -3.0607336f, -2.041327f,
                                   -2.023565f, -0.54953897f, -0.4f, -0.4f,
                                   -0.3f};
    static const float d816_0[7] = {7240.7734f, -0.7f, -0.7f, -0.2f, -0.2f,
                                    -0.2f, -0.5f};
    static const float d816_1[7] = {1448.1547f, -0.5f, -0.5f, -0.5f, -0.2f,
                                    -0.2f, -0.2f};
    static const float d816_2[7] = {506.85413f, -1.4f, -0.2f, -0.5f, -0.5f,
                                    -1.5f, -3.6f};
    static const float d832_0[8] = {16283.249f, -1.7812846f, -1.6309059f,
                                    -1.0382179f, -0.85f, -0.7f, -0.9f,
                                    -1.2360638f};
    static const float d832_1[8] = {5089.1577f, -0.3200494f, -0.3536285f,
                                    -0.3034f, -0.61f, -0.5f, -0.5f, -0.6f};
    static const float d832_2[8] = {3397.7761f, -0.32132736f, -0.3450762f,
                                    -0.7034f, -0.9f, -1.0f, -1.0f, -1.1754606f};
    static const float d1632_0[8] = {13844.971f, -0.971138f, -0.658f, -0.42026f,
                                     -0.22712f, -0.2206f, -0.226f, -0.6f};
    static const float d1632_1[8] = {4798.964f, -0.6112531f, -0.8377079f,
                                     -0.7901486f, -0.26927274f, -0.38272768f,
                                     -0.22924222f, -0.20719099f};
    static const float d1632_2[8] = {1807.2369f, -1.2f, -1.2f, -0.7f, -0.7f,
                                     -0.7f, -0.4f, -0.5f};
    int c, i;

    nj_dq_encoding_zero(e);
    switch (tr) {
        case NJ_TR_DCT8: dq_set_dct(e, d8_0, 6, d8_1, 6, d8_2, 6); break;
        case NJ_TR_HORNUSS:
            e->mode = 1;
            e->fixed[0][0] = 280.0f; e->fixed[0][1] = 3160.0f; e->fixed[0][2] = 3160.0f;
            e->fixed[1][0] = 60.0f;  e->fixed[1][1] = 864.0f;  e->fixed[1][2] = 864.0f;
            e->fixed[2][0] = 18.0f;  e->fixed[2][1] = 200.0f;  e->fixed[2][2] = 200.0f;
            break;
        case NJ_TR_DCT2: {
            static const float p[3][6] = {
                {3840.0f, 2560.0f, 1280.0f, 640.0f, 480.0f, 300.0f},
                {960.0f, 640.0f, 320.0f, 180.0f, 140.0f, 120.0f},
                {640.0f, 320.0f, 128.0f, 64.0f, 32.0f, 16.0f}
            };
            e->mode = 2;
            for (c = 0; c < 3; c++) for (i = 0; i < 6; i++) e->fixed[c][i] = p[c][i];
            break;
        }
        case NJ_TR_DCT4:
            e->mode = 3;
            for (c = 0; c < 3; c++) {
                e->fixed[c][0] = 1.0f;
                e->fixed[c][1] = 1.0f;
                nj_copy_f32(e->dct[c].v, dct4_params[c], 4);
                e->dct[c].n = 4;
            }
            break;
        case NJ_TR_DCT16: dq_set_dct(e, d16_0, 7, d16_1, 7, d16_2, 7); break;
        case NJ_TR_DCT32: dq_set_dct(e, d32_0, 8, d32_1, 8, d32_2, 8); break;
        case NJ_TR_DCT16X8:
        case NJ_TR_DCT8X16: dq_set_dct(e, d816_0, 7, d816_1, 7, d816_2, 7); break;
        case NJ_TR_DCT32X8:
        case NJ_TR_DCT8X32: dq_set_dct(e, d832_0, 8, d832_1, 8, d832_2, 8); break;
        case NJ_TR_DCT32X16:
        case NJ_TR_DCT16X32: dq_set_dct(e, d1632_0, 8, d1632_1, 8, d1632_2, 8); break;
        case NJ_TR_DCT4X8:
        case NJ_TR_DCT8X4:
            e->mode = 4;
            for (c = 0; c < 3; c++) {
                e->fixed[c][0] = 1.0f;
                nj_copy_f32(e->dct[c].v, dct4x8_params[c], 4);
                e->dct[c].n = 4;
            }
            break;
        case NJ_TR_AFV0: case NJ_TR_AFV1: case NJ_TR_AFV2: case NJ_TR_AFV3: {
            static const float p[3][9] = {
                {3072.0f, 3072.0f, 256.0f, 256.0f, 256.0f, 414.0f, 0.0f, 0.0f, 0.0f},
                {1024.0f, 1024.0f, 50.0f, 50.0f, 50.0f, 58.0f, 0.0f, 0.0f, 0.0f},
                {384.0f, 384.0f, 12.0f, 12.0f, 12.0f, 22.0f, -0.25f, -0.25f, -0.25f}
            };
            e->mode = 5;
            for (c = 0; c < 3; c++) {
                for (i = 0; i < 9; i++) e->fixed[c][i] = p[c][i];
                nj_copy_f32(e->dct[c].v, dct4x8_params[c], 4);
                e->dct[c].n = 4;
                nj_copy_f32(e->dct4x4[c].v, dct4_params[c], 4);
                e->dct4x4[c].n = 4;
            }
            break;
        }
        case NJ_TR_DCT64: dq_seq(e, 23966.166f, 8380.191f, 4493.024f); break;
        case NJ_TR_DCT32X64:
        case NJ_TR_DCT64X32: dq_seq(e, 15358.898f, 5597.3604f, 2919.9617f); break;
        case NJ_TR_DCT128: dq_seq(e, 47932.332f, 16760.383f, 8986.048f); break;
        case NJ_TR_DCT64X128:
        case NJ_TR_DCT128X64: dq_seq(e, 30717.797f, 11194.721f, 5839.9233f); break;
        case NJ_TR_DCT256: dq_seq(e, 95864.664f, 33520.766f, 17972.096f); break;
        default: dq_seq(e, 61435.594f, 24209.441f, 12979.847f); break;
    }
}

static float dq_interpolate(float pos, float max,
                            const float *__bidi_indexable bands, int len) {
    float scaled_pos, frac;
    int idx;
    float a, b;
    if (len == 1) return bands[0];
    scaled_pos = pos * (float)(len - 1) / max;
    idx = (int)scaled_pos;
    if (idx < 0) idx = 0;
    if (idx >= len - 1) idx = len - 2;
    frac = scaled_pos - (float)idx;
    a = bands[idx];
    b = bands[idx + 1];
    return a * nj_powf(b / a, frac);
}

static float dq_mult(float x) {
    return x > 0.0f ? 1.0f + x : 1.0f / (1.0f - x);
}

static int dct_quant_weights(const float *__bidi_indexable params, uint32_t n,
                             uint32_t width, uint32_t height,
                             float *__bidi_indexable out) {
    float bands[32];
    uint32_t i, x, y;
    float last = params[0];
    bands[0] = last;
    for (i = 1; i < n; i++) {
        float band = last * dq_mult(params[i]);
        if (!(band > 0.0f)) return -1;
        bands[i] = band;
        last = band;
    }
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            float dx = (float)x / (float)(width - 1);
            float dy = (float)y / (float)(height - 1);
            float distance = nj_sqrtf(dx * dx + dy * dy);
            out[y * width + x] =
                dq_interpolate(distance, 1.4142135623730951f + 1e-6f, bands, (int)n);
        }
    }
    return 0;
}

static const float afv_freqs[16] = {
    0.0f, 0.0f, 0.8517779f, 5.3777843f, 0.0f, 0.0f, 4.734748f, 5.4492455f,
    1.659827f, 4.0f, 7.275749f, 10.423227f, 2.6629324f, 7.6306577f, 8.962389f,
    12.971662f
};

/* The reciprocal dequant weights of one channel of a matrix, n samples of
   width x height at out. */
static int dq_into_channel(nj_ctx *ctx, const nj_dq_encoding *e, int c,
                           uint32_t width, uint32_t height,
                           float *__counted_by(n) out, uint32_t n) {
    uint32_t i, x, y;
    (void)ctx;
    switch (e->mode) {
        case 0:
            if (dct_quant_weights(e->dct[c].v, e->dct[c].n, width, height,
                                  out) != 0)
                return -1;
            break;
        case 1:
            for (i = 0; i < 64; i++) out[i] = e->fixed[c][0];
            out[0] = 1.0f;
            out[1] = e->fixed[c][1];
            out[8] = e->fixed[c][1];
            out[9] = e->fixed[c][2];
            break;
        case 2:
            out[0] = 1.0f;
            for (i = 0; i < 6; i++) {
                uint32_t shift = i / 2;
                uint32_t dim = 1u << shift;
                float val = e->fixed[c][i];
                if (i % 2 == 0) {
                    for (y = 0; y < dim; y++) {
                        for (x = dim; x < dim * 2; x++) {
                            out[y * 8 + x] = val;
                            out[x * 8 + y] = val;
                        }
                    }
                } else {
                    for (y = dim; y < dim * 2; y++) {
                        for (x = dim; x < dim * 2; x++) out[y * 8 + x] = val;
                    }
                }
            }
            break;
        case 3: {
            float mat[16];
            if (dct_quant_weights(e->dct[c].v, e->dct[c].n, 4, 4, mat) != 0)
                return -1;
            for (y = 0; y < 4; y++) {
                for (x = 0; x < 4; x++) {
                    float v = mat[y * 4 + x];
                    out[y * 16 + x * 2] = v;
                    out[y * 16 + x * 2 + 1] = v;
                    out[(y * 2 + 1) * 8 + x * 2] = v;
                    out[(y * 2 + 1) * 8 + x * 2 + 1] = v;
                }
            }
            out[1] /= e->fixed[c][0];
            out[8] /= e->fixed[c][0];
            out[9] /= e->fixed[c][1];
            break;
        }
        case 4: {
            float mat[32];
            if (dct_quant_weights(e->dct[c].v, e->dct[c].n, 8, 4, mat) != 0)
                return -1;
            for (y = 0; y < 4; y++) {
                for (x = 0; x < 8; x++) {
                    out[(y * 2) * 8 + x] = mat[y * 8 + x];
                    out[(y * 2 + 1) * 8 + x] = mat[y * 8 + x];
                }
            }
            out[8] /= e->fixed[c][0];
            break;
        }
        case 5: {
            float w48[32], w44[16], bands[4];
            float prev;
            if (dct_quant_weights(e->dct[c].v, e->dct[c].n, 8, 4, w48) != 0)
                return -1;
            if (dct_quant_weights(e->dct4x4[c].v, e->dct4x4[c].n, 4, 4, w44) != 0)
                return -1;
            bands[0] = e->fixed[c][5];
            prev = bands[0];
            for (i = 1; i < 4; i++) {
                bands[i] = prev * dq_mult(e->fixed[c][5 + i]);
                prev = bands[i];
            }
            for (y = 0; y < 4; y++) {
                for (x = 0; x < 4; x++) {
                    float v;
                    if (x == 0 && y == 0) v = 1.0f;
                    else if (x == 0 && y == 1) v = e->fixed[c][2];
                    else if (x == 1 && y == 0) v = e->fixed[c][3];
                    else if (x == 1 && y == 1) v = e->fixed[c][4];
                    else {
                        v = dq_interpolate(afv_freqs[y * 4 + x] - afv_freqs[2],
                                           afv_freqs[15] - afv_freqs[2] + 1e-6f,
                                           bands, 4);
                    }
                    out[16 * y + 2 * x] = v;
                }
            }
            for (y = 0; y < 4; y++) {
                const uint32_t row0 = y * 16, row1 = row0 + 8;
                for (x = 0; x < 8; x++) {
                    out[row1 + x] =
                        (y == 0 && x == 0) ? e->fixed[c][0] : w48[y * 8 + x];
                }
                for (x = 0; x < 4; x++) {
                    out[row0 + x * 2 + 1] =
                        (y == 0 && x == 0) ? e->fixed[c][1] : w44[y * 4 + x];
                }
            }
            break;
        }
        default: { /* raw */
            const int32_t *raw = nj_i32s(&e->raw[c]);
            for (i = 0; i < n; i++) out[i] = (float)raw[i] * e->denominator;
            break;
        }
    }

    if (e->mode != 7) {
        for (i = 0; i < n; i++) out[i] = 1.0f / out[i];
    }
    for (i = 0; i < n; i++) {
        if (!(out[i] < 1e8f) || !(out[i] > 0.0f)) {
            NJ_ERR(ctx, "vardct: bad dequant matrix element");
            return -1;
        }
    }
    return 0;
}

/* Builds the reciprocal dequant weights of one matrix (all 3 channels). */
static int dq_into_matrix(nj_ctx *ctx, const nj_dq_encoding *e, int tr,
                          nj_buf_f32 *__counted_by(3) out) {
    uint32_t width, height, n;
    int c;
    nj_tr_matrix_size(tr, &width, &height);
    n = width * height;
    for (c = 0; c < 3; c++) {
        if (nj_buf_alloc_f32(ctx, &out[c], n) != 0) return -1;
        if (dq_into_channel(ctx, e, c, width, height, nj_f32s(&out[c]), n) !=
            0)
            return -1;
    }
    return 0;
}

static int read_dct_params(nj_ctx *ctx, nj_br *br,
                           nj_dq_params *__counted_by(3) p) {
    uint32_t n = nj_br_read(br, 4) + 1;
    uint32_t c, i;
    if (n > 32) {
        NJ_ERR(ctx, "vardct: too many dct params");
        return -1;
    }
    for (c = 0; c < 3; c++) p[c].n = n;
    for (c = 0; c < 3; c++) {
        for (i = 0; i < n; i++) p[c].v[i] = nj_br_f16(br);
    }
    for (c = 0; c < 3; c++) p[c].v[0] *= 64.0f;
    return 0;
}

static void read_fixed(nj_br *br, nj_dq_encoding *e, int n) {
    int c, i;
    for (c = 0; c < 3; c++) {
        for (i = 0; i < n; i++) e->fixed[c][i] = nj_br_f16(br);
    }
}

/* The 17 matrix slots, in bitstream order. */
static const uint8_t dq_slot_tr[17] = {
    NJ_TR_DCT8, NJ_TR_HORNUSS, NJ_TR_DCT2, NJ_TR_DCT4, NJ_TR_DCT16,
    NJ_TR_DCT32, NJ_TR_DCT8X16, NJ_TR_DCT8X32, NJ_TR_DCT16X32,
    NJ_TR_DCT4X8, NJ_TR_AFV0, NJ_TR_DCT64, NJ_TR_DCT32X64, NJ_TR_DCT128,
    NJ_TR_DCT64X128, NJ_TR_DCT256, NJ_TR_DCT128X256
};

int nj_dequant_matrices_read(nj_ctx *ctx, nj_br *br,
                              nj_dequant_matrices *dm, uint32_t num_lf_groups,
                              nj_ma_config *NJ_NULLABLE global_ma) {
    int all_default;
    uint32_t slot;
    int rc = -1;
    nj_dq_encoding *e;

    nj_dequant_matrices_zero(dm);
    if (nj_buf_alloc_dq_enc(ctx, &dm->enc, 17) != 0) return -1;
    all_default = nj_br_bool(br);

    for (slot = 0; slot < 17; slot++) {
        int tr = dq_slot_tr[slot];
        uint32_t mw, mh;

        nj_tr_matrix_size(tr, &mw, &mh);
        e = &nj_dq_encs(&dm->enc)[slot];

        if (all_default) {
            dq_default(e, tr);
        } else {
            uint32_t mode = nj_br_read(br, 3);
            int midx = nj_tr_matrix_index(tr);
            if (mode >= 1 && mode <= 5 &&
                !(midx == 0 || midx == 1 || midx == 2 || midx == 3 ||
                  midx == 9 || midx == 10)) {
                NJ_ERR(ctx, "vardct: invalid dequant encoding mode");
                goto done;
            }
            nj_dq_encoding_zero(e);
            switch (mode) {
                case 0: dq_default(e, tr); break;
                /* libjxl scales both by 64 after reading (quant_weights.cc,
                   kQuantModeID / kQuantModeDCT2); the built-in defaults are
                   already in that domain. jxl-oxide omits it. */
                case 1:
                case 2: {
                    int ci, i, nw = mode == 1 ? 3 : 6;
                    e->mode = (int)mode;
                    read_fixed(br, e, nw);
                    for (ci = 0; ci < 3; ci++) {
                        for (i = 0; i < nw; i++) e->fixed[ci][i] *= 64.0f;
                    }
                    break;
                }
                case 3:
                    e->mode = 3;
                    read_fixed(br, e, 2);
                    if (read_dct_params(ctx, br, e->dct) != 0) goto done;
                    break;
                case 4:
                    e->mode = 4;
                    read_fixed(br, e, 1);
                    if (read_dct_params(ctx, br, e->dct) != 0) goto done;
                    break;
                case 5: {
                    int ci, i;
                    e->mode = 5;
                    read_fixed(br, e, 9);
                    for (ci = 0; ci < 3; ci++) {
                        for (i = 0; i < 6; i++) e->fixed[ci][i] *= 64.0f;
                    }
                    if (read_dct_params(ctx, br, e->dct) != 0) goto done;
                    if (read_dct_params(ctx, br, e->dct4x4) != 0) goto done;
                    break;
                }
                case 6:
                    e->mode = 0;
                    if (read_dct_params(ctx, br, e->dct) != 0) goto done;
                    break;
                default: {
                    nj_mchan chans[3];
                    int k;
                    e->mode = 7;
                    e->denominator = nj_br_f16(br);
                    for (k = 0; k < 3; k++) {
                        nj_mchan_zero(&chans[k]);
                        chans[k].w = mw;
                        chans[k].h = mh;
                        chans[k].stride = mw;
                        chans[k].len = (size_t)mw * mh;
                        chans[k].data = nj_alloc_i32(ctx, chans[k].len);
                        if (!chans[k].data) goto done;
                    }
                    if (nj_decode_plain(ctx, br, global_ma,
                                        1 + num_lf_groups * 3 + slot, chans,
                                        3) != NANOJPXL_OK)
                        goto done;
                    for (k = 0; k < 3; k++) {
                        e->raw[k].data = chans[k].data;
                        e->raw[k].size = chans[k].len;
                    }
                    break;
                }
            }
        }

        /* Mode 7's samples belong to the Modular image freed just below, so
           that slot has to be built now; the rest wait until a varblock asks
           for them. */
        if (e->mode == 7) {
            if (nj_dequant_matrices_ensure(ctx, dm, tr) != 0) goto done;
        }
    }
    rc = 0;

done:
    if (rc != 0) nj_dequant_matrices_free(ctx, dm);
    return rc;
}

int nj_dequant_matrices_ensure(nj_ctx *ctx, nj_dequant_matrices *dm,
                                int tr) {
    int slot = nj_tr_matrix_index(tr);
    uint32_t mw, mh, i, x, y;
    int c;

    if (slot < 0 || slot >= 17 || !dm->enc.data || dm->enc.size < 17)
        return -1;
    if (dm->matrix[slot][0].data) return 0;

    nj_tr_matrix_size(tr, &mw, &mh);
    if (dq_into_matrix(ctx, &nj_dq_encs(&dm->enc)[slot], tr, dm->matrix[slot]) !=
        0)
        return -1;
    /* The transposed copy is what varblocks with need_transpose use. */
    for (c = 0; c < 3; c++) {
        const float *m;
        float *t;
        if (nj_buf_alloc_f32(ctx, &dm->matrix_tr[slot][c], (size_t)mw * mh) !=
            0)
            return -1;
        m = nj_f32s(&dm->matrix[slot][c]);
        t = nj_f32s(&dm->matrix_tr[slot][c]);
        for (i = 0; i < mw * mh; i++) {
            x = i % mh;
            y = i / mh;
            t[i] = m[x * mw + y];
        }
    }
    return 0;
}

void nj_dequant_matrices_free(nj_ctx *ctx, nj_dequant_matrices *dm) {
    (void)ctx;
    nj_dequant_matrices_zero(dm);
}

/* ===================================================================== */
/* HF pass (coefficient orders + distributions)                           */
/* ===================================================================== */

int nj_hf_pass_read(nj_ctx *ctx, nj_br *br, nj_hf_pass *hp,
                     const nj_hf_block_ctx *bc, uint32_t num_hf_presets,
                     nj_natural_orders *no) {
    uint32_t used_orders;
    nj_dec perm_dec;
    int have_perm = 0;
    uint32_t idx;
    int rc = -1;

    nj_hf_pass_zero(hp);
    nj_dec_zero(&perm_dec);

    used_orders = nj_br_u32(br, 0x5F, 0, 0x13, 0, 0x00, 0, 0, 13);
    if (used_orders != 0) {
        if (nj_dec_init(ctx, &perm_dec, br, 8) != 0) return -1;
        nj_dec_begin(&perm_dec, br);
        have_perm = 1;
    }

    for (idx = 0; idx < 13; idx++) {
        if (have_perm && (used_orders & 1)) {
            uint32_t bw = order_block_sizes[idx][0];
            uint32_t bh = order_block_sizes[idx][1];
            uint32_t size = bw * bh;
            uint32_t skip = size / 64;
            nj_buf_u32 pb;
            int c;
            if (nj_natural_order(ctx, no, (int)idx) != 0) goto done;
            if (nj_buf_alloc_u32(ctx, &pb, size) != 0) goto done;
            for (c = 0; c < 3; c++) {
                const uint16_t *nat;
                const uint32_t *perm;
                uint16_t *ord;
                uint32_t i;
                if (nj_read_permutation(ctx, &perm_dec, br, size, skip,
                                        nj_u32s(&pb)) != 0)
                    goto done;
                if (nj_buf_alloc_u16(ctx, &hp->order[idx][c],
                                     (size_t)size * 2) != 0)
                    goto done;
                nat = nj_u16s(&no->order[idx]);
                perm = nj_u32s(&pb);
                ord = nj_u16s(&hp->order[idx][c]);
                for (i = 0; i < size; i++) {
                    ord[i * 2] = nat[perm[i] * 2];
                    ord[i * 2 + 1] = nat[perm[i] * 2 + 1];
                }
            }
        }
        used_orders >>= 1;
    }
    if (have_perm && nj_dec_finalize(&perm_dec) != 0) {
        NJ_ERR(ctx, "vardct: bad coefficient order stream");
        goto done;
    }

    /* 495 * presets * clusters must not wrap: the per-group cluster_base
       check in nj_write_hf_coeff relies on num_dist being the true product. */
    if ((uint64_t)495 * num_hf_presets * bc->num_block_clusters > 0x7fffffffu) {
        NJ_ERR(ctx, "vardct: too many HF distributions");
        goto done;
    }
    if (nj_dec_init(ctx, &hp->dist, br,
                     495 * num_hf_presets * bc->num_block_clusters) != 0)
        goto done;
    hp->have_dist = 1;
    rc = 0;

done:
    nj_dec_free(&perm_dec);
    if (rc != 0) nj_hf_pass_free(ctx, hp);
    return rc;
}

void nj_hf_pass_free(nj_ctx *ctx, nj_hf_pass *hp) {
    (void)ctx;
    nj_hf_pass_zero(hp);
}

/* ===================================================================== */
/* HF coefficient decoding                                                */
/* ===================================================================== */

static const uint32_t coeff_freq_context[63] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 15, 16, 16, 17, 17,
    18, 18, 19, 19, 20, 20, 21, 21, 22, 22, 23, 23, 23, 23, 24, 24, 24, 24, 25,
    25, 25, 25, 26, 26, 26, 26, 27, 27, 27, 27, 28, 28, 28, 28, 29, 29, 29, 29,
    30, 30, 30, 30
};
static const uint32_t coeff_num_nonzero_context[63] = {
    0, 31, 62, 62, 93, 93, 93, 93, 123, 123, 123, 123, 152, 152, 152, 152, 152,
    152, 152, 152, 180, 180, 180, 180, 180, 180, 180, 180, 180, 180, 180, 180,
    206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206,
    206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206,
    206
};

/* Coefficients accumulate across passes from values a crafted stream fully
   controls, so the add wraps as unsigned rather than overflowing a signed int. */
#define NJ_COEFF_ADD(dst, v) ((dst) = (int32_t)((uint32_t)(dst) + (uint32_t)(v)))

int nj_write_hf_coeff(nj_ctx *ctx, nj_br *br,
                       const nj_hf_coeff_params *p,
                       const nj_hf_block_ctx *bc, nj_hf_pass *pass,
                       nj_natural_orders *no,
                       nj_block_info *__counted_by(nbi) block_info, size_t nbi,
                       const nj_iplanes *NJ_NULLABLE lf_quant,
                       const nj_fplanes *out) {
    nj_dec *dist = &pass->dist;
    const uint8_t *bcmap = nj_u8s(&bc->map);
    uint32_t lf_idx_mul = (bc->nlf[0] + 1) * (bc->nlf[1] + 1) * (bc->nlf[2] + 1);
    uint32_t hf_idx_mul = bc->nqf + 1;
    int hshifts[3], vshifts[3];
    uint32_t ctx_size, cluster_base;
    uint32_t hfp_bits, hfp;
    nj_buf_u32 nzb;
    uint32_t *nz_all;
    size_t nz_row[3]; /* each channel's row of nz_all */
    uint32_t nz_len[3];
    uint32_t order0_offsets[3][64];
    uint8_t order0_ready[3] = {0, 0, 0};
    uint32_t x, y;
    int c, rc = -1;

    (void)nbi; /* bounds block_info */
    for (c = 0; c < 3; c++) {
        hshifts[c] = vshifts[c] = 0;
    }

    hfp_bits = nj_bitlen(p->num_hf_presets > 1 ? p->num_hf_presets - 1 : 0);
    hfp = nj_br_read(br, (int)hfp_bits);
    if (hfp >= p->num_hf_presets) {
        NJ_ERR(ctx, "vardct: HF preset out of range");
        return -1;
    }
    ctx_size = 495 * bc->num_block_clusters;
    cluster_base = ctx_size * hfp;
    if (cluster_base + ctx_size > dist->num_dist) {
        NJ_ERR(ctx, "vardct: HF cluster map too small");
        return -1;
    }

    nj_dec_begin(dist, br);

    {
        size_t nz_total = 0;
        for (c = 0; c < 3; c++) {
            nz_len[c] =
                (p->bi_w + ((1u << hshifts[c]) - 1)) >> hshifts[c];
            nz_total += nz_len[c] ? nz_len[c] : 1;
        }
        if (nj_buf_alloc_u32(ctx, &nzb, nz_total) != 0) return -1;
        nz_row[0] = 0;
        for (c = 1; c < 3; c++) {
            nz_row[c] = nz_row[c - 1] + (nz_len[c - 1] ? nz_len[c - 1] : 1);
        }
    }

    nz_all = nj_u32s(&nzb);
    for (y = 0; y < p->bi_h; y++) {
        for (x = 0; x < p->bi_w; x++) {
            nj_block_info *bi =
                &block_info[p->bi_origin + (size_t)y * p->bi_stride + x];
            uint32_t bw8, bh8, num_blocks, num_blocks_log, order_id;
            uint32_t lf_idx = 0, hf_idx = 0;
            int32_t qf;
            int ci, need_transpose;

            if (bi->dct_select >= NJ_TR_COUNT) continue;
            qf = bi->hf_mul;
            nj_tr_select_size(bi->dct_select, &bw8, &bh8);
            num_blocks = bw8 * bh8;
            num_blocks_log = nj_bitlen(num_blocks) - 1;
            order_id = (uint32_t)nj_tr_order_id(bi->dct_select);
            need_transpose = nj_tr_need_transpose(bi->dct_select);

            if (lf_quant) {
                static const int order[3] = {0, 2, 1};
                int k;
                for (k = 0; k < 3; k++) {
                    int cc = order[k];
                    uint32_t i;
                    uint32_t sx = x >> hshifts[cc];
                    uint32_t sy = y >> vshifts[cc];
                    int32_t q;
                    lf_idx *= bc->nlf[cc] + 1;
                    if (sx >= p->bi_w || sy >= p->bi_h) continue;
                    q = nj_iplane(lf_quant, cc)[p->bi_origin +
                                                (size_t)sy * p->bi_stride + sx];
                    for (i = 0; i < bc->nlf[cc]; i++) {
                        if (q > bc->lf_thresholds[cc][i]) lf_idx++;
                    }
                }
            }
            {
                uint32_t i;
                for (i = 0; i < bc->nqf; i++) {
                    if (qf > (int32_t)bc->qf_thresholds[i]) hf_idx++;
                }
            }

            for (ci = 0; ci < 3; ci++) {
                uint32_t ch_idx = (uint32_t)ci * 13 + order_id;
                int cc = (ci == 0) ? 1 : (ci == 1 ? 0 : 2);
                int hshift = hshifts[cc], vshift = vshifts[cc];
                uint32_t sx = x >> hshift, sy = y >> vshift;
                uint32_t idx, block_ctx, nz_ctx, predicted;
                uint32_t non_zeros, non_zeros_val;
                uint32_t dx8;
                uint32_t is_prev_nonzero;
                int have_ord = 0;   /* coefficients are stored */
                int use_offsets = 0; /* through order0_offsets[cc] */
                size_t coeff_stride = p->out_stride;
                size_t coeff_at; /* the block's first sample */
                uint32_t coeff_ctx_base;
                uint32_t k;
                const uint32_t *nzr;

                if (hshift != 0 || vshift != 0) {
                    if ((sx << hshift) != x || (sy << vshift) != y) continue;
                    if (block_info[p->bi_origin + (size_t)sy * p->bi_stride +
                                   sx]
                            .dct_select >= NJ_TR_COUNT)
                        continue;
                }

                idx = (ch_idx * hf_idx_mul + hf_idx) * lf_idx_mul + lf_idx;
                if (idx >= bc->map.size) {
                    NJ_ERR(ctx, "vardct: block context out of range");
                    goto done;
                }
                block_ctx = bcmap[idx];

                nzr = nz_all + nz_row[cc];
                if (sy == 0) {
                    predicted = (sx == 0) ? 32 : nzr[sx - 1];
                } else if (sx == 0) {
                    predicted = nzr[sx];
                } else {
                    predicted = (nzr[sx] + nzr[sx - 1] + 1) >> 1;
                }
                nz_ctx = block_ctx +
                         (predicted >= 8 ? 4 + predicted / 2 : predicted) *
                             bc->num_block_clusters;

                if (dist->lz77_enabled) {
                    non_zeros = nj_dec_read_clustered(
                        dist, br, nj_dec_clusters(dist)[cluster_base + nz_ctx],
                        0);
                } else {
                    non_zeros = nj_dec_read_clustered_no_lz77(
                        dist, br,
                        nj_dec_clusters(dist)[cluster_base + nz_ctx]);
                }
                if (non_zeros > (63u << num_blocks_log)) {
                    NJ_ERR(ctx, "vardct: non_zeros too large");
                    goto done;
                }
                non_zeros_val = (non_zeros + num_blocks - 1) >> num_blocks_log;
                for (dx8 = 0; dx8 < bw8 && sx + dx8 < nz_len[cc]; dx8++) {
                    nz_all[nz_row[cc] + sx + dx8] = non_zeros_val;
                }
                if (non_zeros == 0) continue;
                bi->hf_nonzero_mask |= (uint8_t)(1u << cc);

                is_prev_nonzero = (non_zeros <= num_blocks * 4) ? 1 : 0;
                coeff_at = p->out_origin + (size_t)(sy * 8) * coeff_stride +
                           sx * 8;
                if (!(p->discard_mask & (1u << cc))) {
                    /* a coefficient order the pass does not permute is the
                       natural one */
                    if (!pass->order[order_id][cc].data) {
                        if (nj_natural_order(ctx, no, (int)order_id) != 0)
                            goto done;
                        pass->order[order_id][cc].data = no->order[order_id].data;
                        pass->order[order_id][cc].size = no->order[order_id].size;
                    }
                    have_ord = 1;
                    if (num_blocks == 1 && order_id == 0) {
                        if (!order0_ready[cc]) {
                            const uint16_t *ord =
                                nj_u16s(&pass->order[order_id][cc]);
                            uint32_t oi;
                            for (oi = 0; oi < 64; oi++) {
                                uint32_t odx = ord[oi * 2], ody = ord[oi * 2 + 1];
                                if (need_transpose) {
                                    uint32_t t = odx; odx = ody; ody = t;
                                }
                                order0_offsets[cc][oi] =
                                    (uint32_t)(ody * coeff_stride + odx);
                            }
                            order0_ready[cc] = 1;
                        }
                        use_offsets = 1;
                    }
                }

                coeff_ctx_base = block_ctx * 458 + 37 * bc->num_block_clusters;
                if (use_offsets && p->coeff_shift == 0 &&
                    !dist->lz77_enabled && !dist->use_prefix) {
                    /* The ANS form of the loop below, which is most of a
                       VarDCT decode (about half of a JPEG transcode's). Going
                       through nj_dec_read_clustered_no_lz77 costs two calls
                       per coefficient, a prefix-or-ANS test, and a trip
                       through memory for the coder state and the bit reader,
                       which no compiler can keep in registers across those
                       calls. Here both are locals for the whole block -- the
                       bit reader only escapes to the rare hybrid-uint tail --
                       and are written back at the end, as
                       modular_decode_grad_wp_nec does for Modular. The
                       symbols and values are the same; only where the state
                       lives changes. */
                    nj_br lbr = NJ_BR_COPY(br);
                    uint32_t state = dist->state;
                    const uint8_t *clusters =
                        nj_dec_clusters(dist) + cluster_base + coeff_ctx_base;
                    const nj_ans_hist *ans = nj_dec_ans(dist);
                    const nj_int_config *configs = nj_dec_configs(dist);
                    int32_t *coeff_out = nj_fplane_bits(out, cc) + coeff_at;
                    const uint32_t *offsets = order0_offsets[cc];
                    int bad = 0;
                    for (k = 1; k < 64; k++) {
                        uint32_t nzi = non_zeros - 1;
                        uint32_t fi = k - 1;
                        uint32_t coeff_ctx =
                            (coeff_num_nonzero_context[nzi] +
                             coeff_freq_context[fi]) * 2 + is_prev_nonzero;
                        uint32_t ucoeff, cl;
                        int32_t coeff;

                        if (coeff_ctx >= 458) {
                            bad = 1;
                            break;
                        }
                        cl = clusters[coeff_ctx];
                        ucoeff = nj_ans_read_symbol(&ans[cl], &lbr, &state);
                        if (ucoeff >= configs[cl].split) {
                            ucoeff = nj_dec_hybrid_uint(&lbr, &configs[cl],
                                                        ucoeff);
                        }
                        coeff = (int32_t)((ucoeff >> 1) ^
                                          (((~ucoeff) & 1u) - 1u));
                        NJ_COEFF_ADD(coeff_out[offsets[k]], coeff);
                        is_prev_nonzero = ucoeff != 0;
                        non_zeros -= is_prev_nonzero;
                        if (non_zeros == 0) break;
                    }
                    nj_br_store(br, &lbr);
                    dist->state = state;
                    if (bad) {
                        NJ_ERR(ctx, "vardct: too many zeros in varblock");
                        goto done;
                    }
                } else if (use_offsets && p->coeff_shift == 0 &&
                           !dist->lz77_enabled) {
                    int32_t *coeff_out = nj_fplane_bits(out, cc) + coeff_at;
                    for (k = 1; k < 64; k++) {
                        uint32_t nzi = non_zeros - 1;
                        uint32_t fi = k - 1;
                        uint32_t coeff_ctx =
                            (coeff_num_nonzero_context[nzi] +
                             coeff_freq_context[fi]) * 2 + is_prev_nonzero;
                        uint32_t ucoeff;
                        int32_t coeff;

                        if (coeff_ctx >= 458) {
                            NJ_ERR(ctx, "vardct: too many zeros in varblock");
                            goto done;
                        }
                        ucoeff = nj_dec_read_clustered_no_lz77(
                            dist, br,
                            nj_dec_clusters(dist)[cluster_base +
                                                  coeff_ctx_base + coeff_ctx]);
                        /* Match libjxl's branchless hot loop: adding zero is
                           cheaper than a hard-to-predict branch on sparse
                           coefficients, and the boolean updates both state
                           variables without a second branch. */
                        coeff = (int32_t)((ucoeff >> 1) ^
                                          (((~ucoeff) & 1u) - 1u));
                        NJ_COEFF_ADD(coeff_out[order0_offsets[cc][k]], coeff);
                        is_prev_nonzero = ucoeff != 0;
                        non_zeros -= is_prev_nonzero;
                        if (non_zeros == 0) break;
                    }
                } else if (use_offsets) {
                    int32_t *coeff_out = nj_fplane_bits(out, cc) + coeff_at;
                    for (k = 1; k < 64; k++) {
                        uint32_t nzi = non_zeros - 1;
                        uint32_t fi = k - 1;
                        uint32_t coeff_ctx =
                            (coeff_num_nonzero_context[nzi] +
                             coeff_freq_context[fi]) * 2 + is_prev_nonzero;
                        uint32_t ucoeff;
                        int32_t coeff;

                        if (coeff_ctx >= 458) {
                            NJ_ERR(ctx, "vardct: too many zeros in varblock");
                            goto done;
                        }
                        ucoeff = nj_dec_read_clustered(
                            dist, br,
                            nj_dec_clusters(dist)[cluster_base +
                                                  coeff_ctx_base + coeff_ctx],
                            0);
                        if (ucoeff == 0) {
                            is_prev_nonzero = 0;
                            continue;
                        }
                        coeff = (int32_t)((uint32_t)nj_unpack_signed(ucoeff)
                                          << p->coeff_shift);
                        NJ_COEFF_ADD(coeff_out[order0_offsets[cc][k]], coeff);
                        is_prev_nonzero = 1;
                        non_zeros--;
                        if (non_zeros == 0) break;
                    }
                } else if (num_blocks == 1) {
                    /* The overwhelmingly common 8x8 case. libjxl selects
                       this shape at compile time; keeping it separate here
                       likewise removes two variable shifts and their bounds
                       checks from every coefficient. */
                    for (k = 1; k < 64; k++) {
                        uint32_t nzi = non_zeros - 1;
                        uint32_t fi = k - 1;
                        uint32_t coeff_ctx =
                            (coeff_num_nonzero_context[nzi] +
                             coeff_freq_context[fi]) * 2 + is_prev_nonzero;
                        uint32_t ucoeff;
                        int32_t coeff;
                        uint32_t dx, dy;

                        if (coeff_ctx >= 458) {
                            NJ_ERR(ctx, "vardct: too many zeros in varblock");
                            goto done;
                        }
                        ucoeff = nj_dec_read_clustered(
                            dist, br,
                            nj_dec_clusters(dist)[cluster_base +
                                                  coeff_ctx_base + coeff_ctx],
                            0);
                        if (ucoeff == 0) {
                            is_prev_nonzero = 0;
                            continue;
                        }
                        coeff = (int32_t)((uint32_t)nj_unpack_signed(ucoeff)
                                          << p->coeff_shift);
                        if (have_ord) {
                            const uint16_t *ord =
                                nj_u16s(&pass->order[order_id][cc]);
                            dx = ord[k * 2];
                            dy = ord[k * 2 + 1];
                            if (need_transpose) {
                                uint32_t t = dx; dx = dy; dy = t;
                            }
                            NJ_COEFF_ADD(nj_fplane_bits(out, cc)
                                             [coeff_at +
                                              (size_t)dy * coeff_stride + dx],
                                         coeff);
                        }
                        is_prev_nonzero = 1;
                        non_zeros--;
                        if (non_zeros == 0) break;
                    }
                } else {
                    for (k = num_blocks; k < num_blocks * 64; k++) {
                        uint32_t kk = k - num_blocks;
                        uint32_t nzi = (non_zeros - 1) >> num_blocks_log;
                        uint32_t fi = kk >> num_blocks_log;
                        uint32_t coeff_ctx;
                        uint32_t ucoeff;
                        int32_t coeff;
                        uint32_t dx, dy;

                        if (nzi > 62 || fi > 62) {
                            NJ_ERR(ctx,
                                    "vardct: coefficient context out of range");
                            goto done;
                        }
                        coeff_ctx = (coeff_num_nonzero_context[nzi] +
                                     coeff_freq_context[fi]) * 2 +
                                    is_prev_nonzero;
                        if (coeff_ctx >= 458) {
                            NJ_ERR(ctx, "vardct: too many zeros in varblock");
                            goto done;
                        }
                        ucoeff = nj_dec_read_clustered(
                            dist, br,
                            nj_dec_clusters(dist)[cluster_base +
                                                  coeff_ctx_base + coeff_ctx],
                            0);
                        if (ucoeff == 0) {
                            is_prev_nonzero = 0;
                            continue;
                        }
                        coeff = (int32_t)((uint32_t)nj_unpack_signed(ucoeff)
                                          << p->coeff_shift);
                        if (have_ord) {
                            const uint16_t *ord =
                                nj_u16s(&pass->order[order_id][cc]);
                            dx = ord[k * 2];
                            dy = ord[k * 2 + 1];
                            if (need_transpose) {
                                uint32_t t = dx; dx = dy; dy = t;
                            }
                            /* Coefficients accumulate as integers, stored in
                               the float plane's bit pattern until
                               dequantization. */
                            NJ_COEFF_ADD(nj_fplane_bits(out, cc)
                                             [coeff_at +
                                              (size_t)dy * coeff_stride + dx],
                                         coeff);
                        }
                        is_prev_nonzero = 1;
                        non_zeros--;
                        if (non_zeros == 0) break;
                    }
                }
                /* Ran out of block with coefficients still owed: libjxl's
                   "Invalid AC: nzeros at end of block". */
                if (non_zeros != 0) {
                    NJ_ERR(ctx, "vardct: non-zero count exceeds the block");
                    goto done;
                }
                if (br->err || dist->err) {
                    NJ_ERR(ctx, "vardct: truncated HF coefficients");
                    goto done;
                }
            }
        }
    }

    if (nj_dec_finalize(dist) != 0) {
        NJ_ERR(ctx, "vardct: bad HF coefficient ANS state");
        goto done;
    }
    rc = 0;

done:
    return rc;
}

/* ===================================================================== */
/* HF metadata (varblock layout, chroma-from-luma, EPF sigma)             */
/* ===================================================================== */

void nj_hf_meta_free(nj_ctx *ctx, nj_hf_meta *m) {
    (void)ctx;
    nj_hf_meta_zero(m);
}

/* Reads the per-LF-group varblock metadata: four Modular channels holding
   the chroma-from-luma factors, the (dct_select, hf_mul) pairs in decode
   order, and the EPF sharpness map. The pairs are then painted over the
   block grid, which is also how the layout gets validated. */
int nj_hf_meta_read(nj_ctx *ctx, nj_br *br, nj_hf_meta *m,
                     uint32_t num_lf_groups, uint32_t lf_group_idx,
                     uint32_t lf_width, uint32_t lf_height,
                     const uint32_t *__counted_by(3) jpeg_upsampling,
                     nj_ma_config *NJ_NULLABLE global_ma,
                     const nj_epf *NJ_NULLABLE epf,
                     uint32_t quantizer_global_scale) {
    uint32_t bw = (lf_width + 7) / 8;
    uint32_t bh = (lf_height + 7) / 8;
    uint32_t cfl_w = (lf_width + 63) / 64;
    uint32_t cfl_h = (lf_height + 63) / 64;
    uint32_t nb_blocks;
    nj_mchan chans[4];
    int h_up = 0, v_up = 0, i;
    uint32_t x, y, data_idx = 0;
    float epf_quant_mul = 0.0f;
    int rc = -1;

    nj_hf_meta_zero(m);
    for (i = 0; i < 3; i++) {
        if (jpeg_upsampling[i] == 1 || jpeg_upsampling[i] == 2) h_up = 1;
        if (jpeg_upsampling[i] == 1 || jpeg_upsampling[i] == 3) v_up = 1;
    }
    if (h_up) bw = ((bw + 1) / 2) * 2;
    if (v_up) bh = ((bh + 1) / 2) * 2;

    nb_blocks = 1 + nj_br_read(br, (int)nj_bitlen(bw * bh > 1 ? bw * bh - 1 : 0));
    if (nb_blocks > bw * bh || br->err) {
        NJ_ERR(ctx, "vardct: bad varblock count");
        return -1;
    }

    for (i = 0; i < 4; i++) nj_mchan_zero(&chans[i]);
    chans[0].w = chans[1].w = cfl_w;
    chans[0].h = chans[1].h = cfl_h;
    chans[2].w = nb_blocks;
    chans[2].h = 2;
    chans[3].w = bw;
    chans[3].h = bh;
    for (i = 0; i < 4; i++) {
        chans[i].stride = chans[i].w;
        chans[i].len = (size_t)chans[i].w * chans[i].h;
        chans[i].data = nj_alloc_i32(ctx, chans[i].len);
        if (!chans[i].data) return -1;
    }
    if (nj_decode_plain(ctx, br, global_ma, 1 + 2 * num_lf_groups + lf_group_idx,
                        chans, 4) != NANOJPXL_OK)
        return -1;

    m->cfl_w = cfl_w;
    m->cfl_h = cfl_h;
    m->bw = bw;
    m->bh = bh;
    if (nj_buf_alloc_i32(ctx, &m->x_from_y, (size_t)cfl_w * cfl_h) != 0 ||
        nj_buf_alloc_i32(ctx, &m->b_from_y, (size_t)cfl_w * cfl_h) != 0 ||
        nj_buf_alloc_blk(ctx, &m->block_info, (size_t)bw * bh) != 0 ||
        nj_buf_alloc_f32(ctx, &m->epf_sigma, (size_t)bw * bh) != 0)
        goto done;

    {
        int32_t *xfy = nj_i32s(&m->x_from_y), *bfy = nj_i32s(&m->b_from_y);
        const int32_t *c0 = nj_chan_data(&chans[0]);
        const int32_t *c1 = nj_chan_data(&chans[1]);
        nj_block_info *bi = nj_blks(&m->block_info);
        for (y = 0; y < cfl_h; y++) {
            for (x = 0; x < cfl_w; x++) {
                xfy[(size_t)y * cfl_w + x] =
                    c0[(size_t)y * chans[0].stride + x];
                bfy[(size_t)y * cfl_w + x] =
                    c1[(size_t)y * chans[1].stride + x];
            }
        }
        for (i = 0; i < (int)(bw * bh); i++)
            bi[i].dct_select = NJ_BLK_UNINIT;
    }

    if (epf && epf->enabled) {
        epf_quant_mul = epf->quant_mul * 65536.0f / (float)quantizer_global_scale;
    }

    for (y = 0; y < bh; y++) {
        nj_block_info *binfo = nj_blks(&m->block_info);
        float *sigma = nj_f32s(&m->epf_sigma);
        const int32_t *c2 = nj_chan_data(&chans[2]);
        const int32_t *c3 = nj_chan_data(&chans[3]);
        x = 0;
        while (x < bw) {
            nj_block_info *cur = &binfo[(size_t)y * bw + x];
            uint32_t dw, dh, dx, dy;
            int32_t dct_select, hf_mul;
            float sigma_base = 0.0f;

            if (cur->dct_select != NJ_BLK_UNINIT) { x++; continue; }
            if (data_idx >= nb_blocks) {
                NJ_ERR(ctx, "vardct: block info does not fill the LF group");
                goto done;
            }
            dct_select = c2[data_idx];
            /* The quant field is clamped, not validated: libjxl stores
               1 + clamp(raw, 0, 255) (dec_modular.cc, kQuantMax). */
            hf_mul = c2[chans[2].stride + data_idx];
            if (hf_mul < 0) hf_mul = 0;
            if (hf_mul > 255) hf_mul = 255;
            hf_mul += 1;
            if (dct_select < 0 || dct_select >= NJ_TR_COUNT) {
                NJ_ERR(ctx, "vardct: bad varblock descriptor");
                goto done;
            }
            nj_tr_select_size(dct_select, &dw, &dh);
            if ((dw > 1 || dh > 1) && (h_up || v_up)) {
                NJ_ERR(ctx, "vardct: multi-block transform with chroma "
                             "subsampling");
                goto done;
            }
            if ((x % 32) + dw > 32 || (y % 32) + dh > 32) {
                NJ_ERR(ctx, "vardct: varblock crosses a pass group border");
                goto done;
            }
            if (epf_quant_mul != 0.0f) sigma_base = epf_quant_mul / (float)hf_mul;

            for (dy = 0; dy < dh; dy++) {
                for (dx = 0; dx < dw; dx++) {
                    nj_block_info *b;
                    if (x + dx >= bw || y + dy >= bh) {
                        NJ_ERR(ctx, "vardct: varblock does not fit the LF group");
                        goto done;
                    }
                    b = &binfo[(size_t)(y + dy) * bw + (x + dx)];
                    if (b->dct_select != NJ_BLK_UNINIT) {
                        NJ_ERR(ctx, "vardct: varblocks overlap");
                        goto done;
                    }
                    if (dx == 0 && dy == 0) {
                        b->dct_select = (uint8_t)dct_select;
                        b->hf_mul = hf_mul;
                    } else {
                        b->dct_select = NJ_BLK_OCCUPIED;
                    }
                    /* Validated whether or not EPF is on, as in libjxl. */
                    if (x + dx < chans[3].w && y + dy < chans[3].h) {
                        int32_t sharp =
                            c3[(size_t)(y + dy) * chans[3].stride + (x + dx)];
                        if (sharp < 0 || sharp >= 8) {
                            NJ_ERR(ctx, "vardct: bad EPF sharpness");
                            goto done;
                        }
                        if (sigma_base != 0.0f && epf) {
                            sigma[(size_t)(y + dy) * bw + (x + dx)] =
                                sigma_base * epf->sharp_lut[sharp];
                        }
                    }
                }
            }
            data_idx++;
            x += dw;
        }
    }
    rc = 0;

done:
    if (rc != 0) nj_hf_meta_free(ctx, m);
    return rc;
}

/* ===================================================================== */
/* LF dequantization and smoothing                                        */
/* ===================================================================== */

void nj_copy_lf_dequant(float *__bidi_indexable dst, size_t dstride,
                         const nj_mchan *src, const nj_quantizer *q,
                         float m_lf, int extra_precision) {
    int precision_scale = 1 << (9 - extra_precision);
    double scale_inv = (double)q->global_scale * (double)q->quant_lf;
    float scale = (float)((double)m_lf * precision_scale / scale_inv);
    const int32_t *data = nj_chan_data(src);
    uint32_t x, y;
    for (y = 0; y < src->h; y++) {
        const int32_t *row = data + (size_t)y * src->stride;
        float *out = dst + (size_t)y * dstride;
        for (x = 0; x < src->w; x++) out[x] = (float)row[x] * scale;
    }
}

/* Smooths the LF image where the local gradient is small -- what the encoder
   assumed when it quantized. Every output row reads the *unsmoothed* rows
   above and below it, and rows are smoothed in place top to bottom, so the
   one row that has already been overwritten when it is needed -- the one
   above -- is kept in a buffer. That and the up+down sums take three rows
   per channel, where this used to precompute the sums for the whole image
   (three planes of width x height floats). The sums are the same additions
   in the same order, so the output is unchanged. */
int nj_adaptive_lf_smoothing(nj_ctx *ctx, const nj_fplanes *plane,
                              uint32_t width, uint32_t height, size_t stride,
                              const float *__counted_by(3) m_lf,
                              const nj_quantizer *q) {
    const float scale_self = 0.052262735f;
    const float scale_side = 0.2034514f;
    const float scale_diag = 0.03348292f;
    double scale_inv = (double)q->global_scale * (double)q->quant_lf;
    float lf[3];
    nj_buf_f32 bb;
    float *buf;
    /* rows of buf: up, next up and up + down sums of each channel */
    size_t up[3], next_up[3], ud[3];
    size_t n;
    uint32_t x, y;
    int c;

    if (width <= 2 || height <= 2) return 0;
    for (c = 0; c < 3; c++) lf[c] = (float)(512.0 * (double)m_lf[c] / scale_inv);

    if (!nj_size_mul(width, 9, &n)) return -1;
    if (nj_buf_alloc_raw_f32(ctx, &bb, n) != 0) return -1;
    buf = nj_f32s(&bb);
    for (c = 0; c < 3; c++) {
        const float *pc = nj_fplane(plane, c);
        up[c] = (size_t)width * (3 * c);
        next_up[c] = (size_t)width * (3 * c + 1);
        ud[c] = (size_t)width * (3 * c + 2);
        /* Row 0 is never smoothed, but keep the loop uniform. */
        for (x = 0; x < width; x++) buf[up[c] + x] = pc[x];
    }

    for (y = 0; y + 2 < height; y++) {
        size_t row[3]; /* of each plane */
        float prev[3];
        for (c = 0; c < 3; c++) {
            float *pc = nj_fplane(plane, c);
            const size_t down = (size_t)(y + 2) * stride;
            size_t t;
            row[c] = (size_t)(y + 1) * stride;
            for (x = 0; x < width; x++)
                buf[ud[c] + x] = buf[up[c] + x] + pc[down + x];
            /* Row y + 1 as it was, for the row below to read as its up. */
            for (x = 0; x < width; x++) buf[next_up[c] + x] = pc[row[c] + x];
            t = up[c];
            up[c] = next_up[c];
            next_up[c] = t;
            prev[c] = pc[row[c]];
        }
        for (x = 1; x + 1 < width; x++) {
            float self[3], wa[3], gap = 0.5f, gap_scale;
            for (c = 0; c < 3; c++) {
                const float *pc = nj_fplane(plane, c);
                float side = prev[c] + pc[row[c] + x + 1] + buf[ud[c] + x];
                float diag = buf[ud[c] + x - 1] + buf[ud[c] + x + 1];
                float gap_t;
                self[c] = pc[row[c] + x];
                wa[c] = self[c] * scale_self + side * scale_side + diag * scale_diag;
                gap_t = nj_fabsf(wa[c] - self[c]) / lf[c];
                if (gap_t > gap) gap = gap_t;
            }
            gap_scale = 3.0f - 4.0f * gap;
            if (gap_scale < 0.0f) gap_scale = 0.0f;
            for (c = 0; c < 3; c++) {
                float *pc = nj_fplane(plane, c);
                pc[row[c] + x] = (wa[c] - self[c]) * gap_scale + self[c];
                prev[c] = self[c];
            }
        }
    }
    return 0;
}

void nj_cfl_lf(const nj_fplanes *p, uint32_t w, uint32_t h, size_t stride,
                const nj_lf_chan_corr *corr) {
    float kx = corr->base_correlation_x +
               ((float)((int32_t)corr->x_factor_lf - 128) / (float)corr->colour_factor);
    float kb = corr->base_correlation_b +
               ((float)((int32_t)corr->b_factor_lf - 128) / (float)corr->colour_factor);
    float *x = nj_fplane(p, 0);
    const float *y = nj_fplane(p, 1);
    float *b = nj_fplane(p, 2);
    uint32_t i, j;
    for (j = 0; j < h; j++) {
        float *rx = x + (size_t)j * stride;
        const float *ry = y + (size_t)j * stride;
        float *rb = b + (size_t)j * stride;
        for (i = 0; i < w; i++) {
            rx[i] += kx * ry[i];
            rb[i] += kb * ry[i];
        }
    }
}

/* ===================================================================== */
/* dequantization, chroma-from-luma and the inverse varblock transform     */
/* ===================================================================== */

/* Turns the accumulated integer coefficients of one varblock into floats,
   applying the quantization bias, the dequant matrix and the global scale. */
/* Declared for the batched VarDCT path in decode.c, which is compiled out
   together with this kernel (NJ_HAVE_BATCH_DCT8), so this is never called. */
void nj_dequant_varblock(float *__bidi_indexable coeff, size_t stride, int tr,
                          int32_t hf_mul, int channel,
                          const nj_dequant_matrices *dm,
                          const nj_quantizer *q, float qm_scale,
                          float quant_bias, float quant_bias_numerator) {
    uint32_t bw, bh, w, h, x, y;
    const float *matrix;
    float mul;
    int slot = nj_tr_matrix_index(tr);

    nj_tr_select_size(tr, &bw, &bh);
    w = bw * 8;
    h = bh * 8;
    mul = 65536.0f / ((float)q->global_scale * (float)hf_mul) * qm_scale;
    if (nj_tr_need_transpose(tr))
        matrix = nj_f32s(&dm->matrix_tr[slot][channel]);
    else
        matrix = nj_f32s(&dm->matrix[slot][channel]);


    for (y = 0; y < h; y++) {
        float *row = coeff + (size_t)y * stride;
        const float *mrow = matrix + (size_t)y * w;
        x = 0;
        for (; x < w; x++) {
            int32_t qn = (int32_t)nj_f32_bits(row[x]);
            float v = (float)qn;
            if (nj_fabsf(v) <= 1.0f) v *= quant_bias;
            else v -= quant_bias_numerator / v;
            v *= mrow[x];
            v *= mul;
            row[x] = v;
        }
    }
}

void nj_cfl_hf(const nj_fplanes *p, size_t stride, uint32_t gw, uint32_t gh,
                const int32_t *__bidi_indexable x_from_y,
                const int32_t *__bidi_indexable b_from_y,
                uint32_t cfl_stride, const nj_lf_chan_corr *corr, int skip_x) {
    float *cx = nj_fplane(p, 0);
    const float *cy = nj_fplane(p, 1);
    float *cb = nj_fplane(p, 2);
    uint32_t x, y, x0;
    /* The two correlation factors are indexed by x / 64, so they are constant
       over each run of 64 columns -- but the loop was recomputing them per
       sample, an int-to-float and a divide each. Walking the row in runs of
       64 hoists both out, and what is left is two multiply-accumulates that
       vectorise directly. */
    for (y = 0; y < gh; y++) {
        const int32_t *xr = x_from_y + (size_t)(y / 64) * cfl_stride;
        const int32_t *br_ = b_from_y + (size_t)(y / 64) * cfl_stride;
        float *rx = cx + (size_t)y * stride;
        const float *ry = cy + (size_t)y * stride;
        float *rb = cb + (size_t)y * stride;
        for (x0 = 0; x0 < gw; x0 += 64) {
            uint32_t xe = x0 + 64 < gw ? x0 + 64 : gw;
            float kx = corr->base_correlation_x +
                       ((float)xr[x0 / 64] / (float)corr->colour_factor);
            float kb = corr->base_correlation_b +
                       ((float)br_[x0 / 64] / (float)corr->colour_factor);
            x = x0;
            for (; x < xe; x++) {
                if (!skip_x) rx[x] += kx * ry[x];
                rb[x] += kb * ry[x];
            }
        }
    }
}

/* ----- the small non-DCT varblock transforms ----- */

static void idct2_in_place(float *__bidi_indexable block, size_t stride,
                           int size) {
    float scratch[64];
    int num = size / 2;
    int x, y;
    for (y = 0; y < num; y++) {
        for (x = 0; x < num; x++) {
            float c00 = block[(size_t)y * stride + x];
            float c01 = block[(size_t)y * stride + x + num];
            float c10 = block[(size_t)(y + num) * stride + x];
            float c11 = block[(size_t)(y + num) * stride + x + num];
            scratch[(2 * y) * size + 2 * x] = c00 + c01 + c10 + c11;
            scratch[(2 * y) * size + 2 * x + 1] = c00 + c01 - c10 - c11;
            scratch[(2 * y + 1) * size + 2 * x] = c00 - c01 + c10 - c11;
            scratch[(2 * y + 1) * size + 2 * x + 1] = c00 - c01 - c10 + c11;
        }
    }
    for (y = 0; y < size; y++) {
        for (x = 0; x < size; x++)
            block[(size_t)y * stride + x] = scratch[y * size + x];
    }
}

static void transform_dct2(float *__bidi_indexable b, size_t s) {
    idct2_in_place(b, s, 2);
    idct2_in_place(b, s, 4);
    idct2_in_place(b, s, 8);
}

static void transform_dct4(float *__bidi_indexable b, size_t s) {
    float scratch[64];
    int x, y, ix, iy;
    idct2_in_place(b, s, 2);
    for (y = 0; y < 2; y++) {
        for (x = 0; x < 2; x++) {
            float *sc = scratch + (y * 2 + x) * 16;
            for (iy = 0; iy < 4; iy++) {
                for (ix = 0; ix < 4; ix++) {
                    sc[ix * 4 + iy] = b[(size_t)(y + iy * 2) * s + (x + ix * 2)];
                }
            }
            nj_dct_2d(sc, 4, 4, 4, 1);
        }
    }
    for (y = 0; y < 2; y++) {
        for (x = 0; x < 2; x++) {
            const float *sc = scratch + (y * 2 + x) * 16;
            for (iy = 0; iy < 4; iy++) {
                for (ix = 0; ix < 4; ix++) {
                    b[(size_t)(y * 4 + iy) * s + (x * 4 + ix)] = sc[iy * 4 + ix];
                }
            }
        }
    }
}

static void transform_hornuss(float *__bidi_indexable b, size_t s) {
    float scratch[64];
    int x, y, ix, iy, i;
    idct2_in_place(b, s, 2);
    for (y = 0; y < 2; y++) {
        for (x = 0; x < 2; x++) {
            float *sc = scratch + (y * 2 + x) * 16;
            float residual_sum = 0.0f, avg;
            for (iy = 0; iy < 4; iy++) {
                for (ix = 0; ix < 4; ix++) {
                    sc[iy * 4 + ix] = b[(size_t)(y + iy * 2) * s + (x + ix * 2)];
                }
            }
            for (i = 1; i < 16; i++) residual_sum += sc[i];
            avg = sc[0] - residual_sum / 16.0f;
            sc[0] = sc[5];
            sc[5] = 0.0f;
            for (i = 0; i < 16; i++) sc[i] += avg;
        }
    }
    for (y = 0; y < 2; y++) {
        for (x = 0; x < 2; x++) {
            const float *sc = scratch + (y * 2 + x) * 16;
            for (iy = 0; iy < 4; iy++) {
                for (ix = 0; ix < 4; ix++) {
                    b[(size_t)(y * 4 + iy) * s + (x * 4 + ix)] = sc[iy * 4 + ix];
                }
            }
        }
    }
}

static void transform_dct4x8(float *__bidi_indexable b, size_t s,
                             int transposed) {
    float scratch[64];
    int idx, x, y, ix, iy;
    float c0 = b[0], c1 = b[s];
    b[0] = c0 + c1;
    b[s] = c0 - c1;
    for (idx = 0; idx < 2; idx++) {
        float *sc = scratch + idx * 32;
        for (iy = 0; iy < 4; iy++) {
            for (ix = 0; ix < 8; ix++) {
                sc[iy * 8 + ix] = b[(size_t)(iy * 2 + idx) * s + ix];
            }
        }
        nj_dct_2d(sc, 8, 8, 4, 1);
    }
    if (transposed) {
        for (y = 0; y < 8; y++) {
            for (x = 0; x < 8; x++) b[(size_t)x * s + y] = scratch[y * 8 + x];
        }
    } else {
        for (y = 0; y < 8; y++) {
            for (x = 0; x < 8; x++) b[(size_t)y * s + x] = scratch[y * 8 + x];
        }
    }
}

static const float nj_afv_basis[16][16] = {
    {
        0.25f, 0.25f, 0.25f, 0.25f,
        0.25f, 0.25f, 0.25f, 0.25f,
        0.25f, 0.25f, 0.25f, 0.25f,
        0.25f, 0.25f, 0.25f, 0.25f,
    },
    {
        0.876902929799142f, 0.2206518106944235f, -0.10140050393753763f, -0.1014005039375375f,
        0.2206518106944236f, -0.10140050393753777f, -0.10140050393753772f, -0.10140050393753763f,
        -0.10140050393753758f, -0.10140050393753769f, -0.1014005039375375f, -0.10140050393753768f,
        -0.10140050393753768f, -0.10140050393753759f, -0.10140050393753763f, -0.10140050393753741f,
    },
    {
        0.0f, 0.0f, 0.40670075830260755f, 0.44444816619734445f,
        0.0f, 0.0f, 0.19574399372042936f, 0.2929100136981264f,
        -0.40670075830260716f, -0.19574399372042872f, 0.0f, 0.11379074460448091f,
        -0.44444816619734384f, -0.29291001369812636f, -0.1137907446044814f, 0.0f,
    },
    {
        0.0f, 0.0f, -0.21255748058288748f, 0.3085497062849767f,
        0.0f, 0.4706702258572536f, -0.1621205195722993f, 0.0f,
        -0.21255748058287047f, -0.16212051957228327f, -0.47067022585725277f, -0.1464291867126764f,
        0.3085497062849487f, 0.0f, -0.14642918671266536f, 0.4251149611657548f,
    },
    {
        0.0f, -0.7071067811865474f, 0.0f, 0.0f,
        0.7071067811865476f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f,
    },
    {
        -0.4105377591765233f, 0.6235485373547691f, -0.06435071657946274f, -0.06435071657946266f,
        0.6235485373547694f, -0.06435071657946284f, -0.0643507165794628f, -0.06435071657946274f,
        -0.06435071657946272f, -0.06435071657946279f, -0.06435071657946266f, -0.06435071657946277f,
        -0.06435071657946277f, -0.06435071657946273f, -0.06435071657946274f, -0.0643507165794626f,
    },
    {
        0.0f, 0.0f, -0.4517556589999482f, 0.15854503551840063f,
        0.0f, -0.04038515160822202f, 0.0074182263792423875f, 0.39351034269210167f,
        -0.45175565899994635f, 0.007418226379244351f, 0.1107416575309343f, 0.08298163094882051f,
        0.15854503551839705f, 0.3935103426921022f, 0.0829816309488214f, -0.45175565899994796f,
    },
    {
        0.0f, 0.0f, -0.304684750724869f, 0.5112616136591823f,
        0.0f, 0.0f, -0.290480129728998f, -0.06578701549142804f,
        0.304684750724884f, 0.2904801297290076f, 0.0f, -0.23889773523344604f,
        -0.5112616136592012f, 0.06578701549142545f, 0.23889773523345467f, 0.0f,
    },
    {
        0.0f, 0.0f, 0.3017929516615495f, 0.25792362796341184f,
        0.0f, 0.16272340142866204f, 0.09520022653475037f, 0.0f,
        0.3017929516615503f, 0.09520022653475055f, -0.16272340142866173f, -0.35312385449816297f,
        0.25792362796341295f, 0.0f, -0.3531238544981624f, -0.6035859033230976f,
    },
    {
        0.0f, 0.0f, 0.40824829046386274f, 0.0f,
        0.0f, 0.0f, 0.0f, -0.4082482904638628f,
        -0.4082482904638635f, 0.0f, 0.0f, -0.40824829046386296f,
        0.0f, 0.4082482904638634f, 0.408248290463863f, 0.0f,
    },
    {
        0.0f, 0.0f, 0.1747866975480809f, 0.0812611176717539f,
        0.0f, 0.0f, -0.3675398009862027f, -0.307882213957909f,
        -0.17478669754808135f, 0.3675398009862011f, 0.0f, 0.4826689115059883f,
        -0.08126111767175039f, 0.30788221395790305f, -0.48266891150598584f, 0.0f,
    },
    {
        0.0f, 0.0f, -0.21105601049335784f, 0.18567180916109802f,
        0.0f, 0.0f, 0.49215859013738733f, -0.38525013709251915f,
        0.21105601049335806f, -0.49215859013738905f, 0.0f, 0.17419412659916217f,
        -0.18567180916109904f, 0.3852501370925211f, -0.1741941265991621f, 0.0f,
    },
    {
        0.0f, 0.0f, -0.14266084808807264f, -0.3416446842253372f,
        0.0f, 0.7367497537172237f, 0.24627107722075148f, -0.08574019035519306f,
        -0.14266084808807344f, 0.24627107722075137f, 0.14883399227113567f, -0.04768680350229251f,
        -0.3416446842253373f, -0.08574019035519267f, -0.047686803502292804f, -0.14266084808807242f,
    },
    {
        0.0f, 0.0f, -0.13813540350758585f, 0.3302282550303788f,
        0.0f, 0.08755115000587084f, -0.07946706605909573f, -0.4613374887461511f,
        -0.13813540350758294f, -0.07946706605910261f, 0.49724647109535086f, 0.12538059448563663f,
        0.3302282550303805f, -0.4613374887461554f, 0.12538059448564315f, -0.13813540350758452f,
    },
    {
        0.0f, 0.0f, -0.17437602599651067f, 0.0702790691196284f,
        0.0f, -0.2921026642334881f, 0.3623817333531167f, 0.0f,
        -0.1743760259965108f, 0.36238173335311646f, 0.29210266423348785f, -0.4326608024727445f,
        0.07027906911962818f, 0.0f, -0.4326608024727457f, 0.34875205199302267f,
    },
    {
        0.0f, 0.0f, 0.11354987314994337f, -0.07417504595810355f,
        0.0f, 0.19402893032594343f, -0.435190496523228f, 0.21918684838857466f,
        0.11354987314994257f, -0.4351904965232251f, 0.5550443808910661f, -0.25468277124066463f,
        -0.07417504595810233f, 0.2191868483885728f, -0.25468277124066413f, 0.1135498731499429f,
    },
};

static void transform_afv(float *__bidi_indexable b, size_t s, int n) {
    int flip_x = n % 2, flip_y = n / 2;
    float coeff_afv[16], samples_afv[16];
    float scratch_4x4[16], scratch_4x8[32];
    int i, j, ix, iy;

    coeff_afv[0] = (b[0] + b[1] + b[s]) * 4.0f;
    for (i = 1; i < 16; i++) {
        iy = i / 4;
        ix = i % 4;
        coeff_afv[i] = b[(size_t)(2 * iy) * s + 2 * ix];
    }
    for (i = 0; i < 16; i++) samples_afv[i] = 0.0f;
    for (i = 0; i < 16; i++) {
        for (j = 0; j < 16; j++) {
            samples_afv[j] += coeff_afv[i] * nj_afv_basis[i][j];
        }
    }

    for (i = 0; i < 16; i++) scratch_4x4[i] = 0.0f;
    scratch_4x4[0] = b[0] - b[1] + b[s];
    for (iy = 0; iy < 4; iy++) {
        for (ix = 0; ix < 4; ix++) {
            if ((ix | iy) == 0) continue;
            scratch_4x4[ix * 4 + iy] = b[(size_t)(2 * iy) * s + 2 * ix + 1];
        }
    }
    nj_dct_2d(scratch_4x4, 4, 4, 4, 1);

    for (i = 0; i < 32; i++) scratch_4x8[i] = 0.0f;
    scratch_4x8[0] = b[0] - b[s];
    for (iy = 0; iy < 4; iy++) {
        for (ix = 0; ix < 8; ix++) {
            if ((ix | iy) == 0) continue;
            scratch_4x8[iy * 8 + ix] = b[(size_t)(2 * iy + 1) * s + ix];
        }
    }
    nj_dct_2d(scratch_4x8, 8, 8, 4, 1);

    for (iy = 0; iy < 4; iy++) {
        int afv_y = flip_y == 0 ? iy : 3 - iy;
        for (ix = 0; ix < 4; ix++) {
            int afv_x = flip_x == 0 ? ix : 3 - ix;
            b[(size_t)(flip_y * 4 + iy) * s + flip_x * 4 + ix] =
                samples_afv[afv_y * 4 + afv_x];
        }
    }
    for (iy = 0; iy < 4; iy++) {
        for (ix = 0; ix < 4; ix++) {
            b[(size_t)(flip_y * 4 + iy) * s + (1 - flip_x) * 4 + ix] =
                scratch_4x4[iy * 4 + ix];
        }
    }
    for (iy = 0; iy < 4; iy++) {
        for (ix = 0; ix < 8; ix++)
            b[(size_t)((1 - flip_y) * 4 + iy) * s + ix] = scratch_4x8[iy * 8 + ix];
    }
}

/* Runs the inverse transform of one varblock, after its DC has been filled
   in from the LF image. */
void nj_transform_varblock(float *__bidi_indexable coeff, size_t stride,
                           int tr) {
    uint32_t bw, bh;
    nj_tr_select_size(tr, &bw, &bh);
    switch (tr) {
        case NJ_TR_DCT2: transform_dct2(coeff, stride); break;
        case NJ_TR_DCT4: transform_dct4(coeff, stride); break;
        case NJ_TR_HORNUSS: transform_hornuss(coeff, stride); break;
        case NJ_TR_DCT4X8: transform_dct4x8(coeff, stride, 0); break;
        case NJ_TR_DCT8X4: transform_dct4x8(coeff, stride, 1); break;
        case NJ_TR_AFV0: transform_afv(coeff, stride, 0); break;
        case NJ_TR_AFV1: transform_afv(coeff, stride, 1); break;
        case NJ_TR_AFV2: transform_afv(coeff, stride, 2); break;
        case NJ_TR_AFV3: transform_afv(coeff, stride, 3); break;
        default:
            nj_dct_2d(coeff, stride, (int)(bw * 8), (int)(bh * 8), 1);
            break;
    }
}

/* The same for a varblock that has no HF coefficients, only the LF corner
   nj_fill_varblock_lf wrote. Only the plain DCTs larger than 8x8 have a
   shortcut for that. */
void nj_transform_varblock_lf_only(float *__bidi_indexable coeff,
                                   size_t stride, int tr) {
    uint32_t bw, bh;
    nj_tr_select_size(tr, &bw, &bh);
    switch (tr) {
        case NJ_TR_DCT8:
        case NJ_TR_DCT2:
        case NJ_TR_DCT4:
        case NJ_TR_HORNUSS:
        case NJ_TR_DCT4X8:
        case NJ_TR_DCT8X4:
        case NJ_TR_AFV0:
        case NJ_TR_AFV1:
        case NJ_TR_AFV2:
        case NJ_TR_AFV3:
            nj_transform_varblock(coeff, stride, tr);
            break;
        default:
            nj_idct_2d_lf_only(coeff, stride, (int)(bw * 8), (int)(bh * 8));
            break;
    }
}

/* Writes the varblock's DC coefficients from the LF image. For multi-block
   transforms the LF samples are themselves DCT'd and rescaled. */
void nj_fill_varblock_lf(float *__bidi_indexable coeff, size_t stride, int tr,
                          const float *__bidi_indexable lf, size_t lf_stride,
                          uint32_t lf_x, uint32_t lf_y) {
    uint32_t bw, bh, x, y;
    int logbw, logbh;

    nj_tr_select_size(tr, &bw, &bh);
    if (bw == 1 && bh == 1) {
        coeff[0] = lf[(size_t)lf_y * lf_stride + lf_x];
        return;
    }
    for (y = 0; y < bh; y++) {
        for (x = 0; x < bw; x++) {
            coeff[(size_t)y * stride + x] =
                lf[(size_t)(lf_y + y) * lf_stride + (lf_x + x)];
        }
    }
    logbw = (int)nj_bitlen(bw) - 1;
    logbh = (int)nj_bitlen(bh) - 1;
    nj_dct_2d(coeff, stride, (int)bw, (int)bh, 0);
    for (y = 0; y < bh; y++) {
        for (x = 0; x < bw; x++) {
            coeff[(size_t)y * stride + x] /=
                nj_scale_f((int)y, 5 - logbh) * nj_scale_f((int)x, 5 - logbw);
        }
    }
}

