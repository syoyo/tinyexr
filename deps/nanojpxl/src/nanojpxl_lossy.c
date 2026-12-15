/*
 * nanojpxl - lossy (VarDCT) images: headers, the frame's sections and the
 * reconstruction order. The order of operations follows jxldec's decode.c.
 *
 * Copyright (c) 2026 Krzysztof Kowalczyk (jxldec)
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: MIT
 */
#include "nanojpxl_vardct.h"

#define REQUIRE(cond, code)     \
    do {                        \
        if (!(cond)) return (code); \
    } while (0)
#define IN_PROFILE(cond) REQUIRE(cond, NANOJPXL_ERROR_UNSUPPORTED)
#define WELL_FORMED(cond) REQUIRE(cond, NANOJPXL_ERROR_CORRUPT)

/* The largest image: its coefficients alone are 12 bytes a pixel. */
#define MAX_PIXELS ((size_t)1 << 26)

typedef struct {
    uint32_t channels; /* of the output: 1 or 3 */
    float intensity_target;
    float opsin_inv[9], opsin_bias[3];
    float quant_bias[3], quant_bias_numerator;
} image_info;

typedef struct {
    int skip_smoothing;
    uint32_t x_qm_scale, b_qm_scale;
    uint32_t num_passes, shift[16];
    nj_gabor gab;
    nj_epf epf;
} frame_info;
NJ_ZERO_FN(frame_info_zero, frame_info)

/* ---- headers ---- */

static void skip_custom_xy(nj_br *br) {
    int i;
    for (i = 0; i < 2; ++i)
        (void)nj_br_u32(br, 0, 19, 524288, 19, 1048576, 20, 2097152, 21);
}

static nanojpxl_result read_colour(nj_br *br, image_info *info) {
    uint32_t space, white = 1, primaries = 1;
    info->channels = 3;
    if (nj_br_bool(br)) return NANOJPXL_OK; /* sRGB */
    IN_PROFILE(!nj_br_bool(br));            /* ICC profile */
    space = nj_br_enum(br);
    IN_PROFILE(space <= 1);                 /* RGB or gray */
    white = nj_br_enum(br);
    if (white == 2) skip_custom_xy(br);
    if (space == 0) primaries = nj_br_enum(br);
    IN_PROFILE(white == 1 && primaries == 1); /* D65, sRGB */
    if (nj_br_bool(br))                     /* the transfer function does */
        (void)nj_br_read(br, 24);           /* not matter: output is linear */
    else
        (void)nj_br_enum(br);
    (void)nj_br_enum(br);                   /* rendering intent */
    info->channels = space == 1 ? 1u : 3u;
    return NANOJPXL_OK;
}

static nanojpxl_result read_image_header(nj_br *br, uint32_t *width,
                                         uint32_t *height, image_info *info) {
    static const float opsin_inv[9] = {
        11.031566901960783f, -9.866943921568629f, -0.16462299647058826f,
        -3.254147380392157f, 4.418770392156863f,  -0.16462299647058826f,
        -3.6588512862745097f, 2.7129230470588235f, 1.9459282392156863f};
    int i, extra_fields = 0;
    nanojpxl_result r;

    info->channels = 3;
    info->intensity_target = 255.0f;
    nj_copy_f32(info->opsin_inv, opsin_inv, 9);
    for (i = 0; i < 3; ++i) info->opsin_bias[i] = -0.0037930732552754493f;
    info->quant_bias[0] = 1.0f - 0.05465007330715401f;
    info->quant_bias[1] = 1.0f - 0.07005449891748593f;
    info->quant_bias[2] = 1.0f - 0.049935103337343655f;
    info->quant_bias_numerator = 0.145f;

    WELL_FORMED(nj_br_read(br, 16) == 0x0aff);
    nj_read_size(br, width, height);
    WELL_FORMED(!br->err && *width != 0 && *height != 0);
    if (!nj_br_bool(br)) { /* image metadata */
        extra_fields = nj_br_bool(br);
        if (extra_fields) {
            IN_PROFILE(nj_br_read(br, 3) == 0); /* orientation 1 */
            IN_PROFILE(!nj_br_bool(br));        /* intrinsic size */
            IN_PROFILE(!nj_br_bool(br));        /* preview */
            IN_PROFILE(!nj_br_bool(br));        /* animation */
        }
        if (nj_br_bool(br)) { /* float samples */
            (void)nj_br_u32(br, 32, 0, 16, 0, 24, 0, 1, 6);
            (void)nj_br_read(br, 4);
        } else {
            (void)nj_br_u32(br, 8, 0, 10, 0, 12, 0, 1, 6);
        }
        (void)nj_br_bool(br); /* 16-bit buffers suffice */
        IN_PROFILE(nj_br_u32(br, 0, 0, 1, 0, 2, 4, 1, 12) == 0); /* extra */
        IN_PROFILE(nj_br_bool(br)); /* XYB */
        r = read_colour(br, info);
        if (r != NANOJPXL_OK) return r;
        if (extra_fields && !nj_br_bool(br)) { /* tone mapping */
            info->intensity_target = nj_br_f16(br);
            (void)nj_br_f16(br);
            (void)nj_br_bool(br);
            (void)nj_br_f16(br);
        }
        nj_read_extensions(br);
    }
    if (!nj_br_bool(br)) { /* custom transform data */
        uint32_t mask;
        if (!nj_br_bool(br)) {
            for (i = 0; i < 9; ++i) info->opsin_inv[i] = nj_br_f16(br);
            for (i = 0; i < 3; ++i) info->opsin_bias[i] = nj_br_f16(br);
            for (i = 0; i < 3; ++i) info->quant_bias[i] = nj_br_f16(br);
            info->quant_bias_numerator = nj_br_f16(br);
        }
        mask = nj_br_read(br, 3); /* upsampling weights, unused here */
        for (i = 0; mask & 1u && i < 15; ++i) (void)nj_br_f16(br);
        for (i = 0; mask & 2u && i < 55; ++i) (void)nj_br_f16(br);
        for (i = 0; mask & 4u && i < 210; ++i) (void)nj_br_f16(br);
    }
    WELL_FORMED(!br->err && info->intensity_target > 0.0f);
    return NANOJPXL_OK;
}

static void default_filters(frame_info *fh) {
    static const float sharp[8] = {0.0f,        1.0f / 7.0f, 2.0f / 7.0f,
                                   3.0f / 7.0f, 4.0f / 7.0f, 5.0f / 7.0f,
                                   6.0f / 7.0f, 1.0f};
    int i;
    fh->gab.enabled = 1;
    for (i = 0; i < 3; ++i) {
        fh->gab.weights[i][0] = 0.115169525f;
        fh->gab.weights[i][1] = 0.061248592f;
    }
    nj_copy_f32(fh->epf.sharp_lut, sharp, 8);
    fh->epf.channel_scale[0] = 40.0f;
    fh->epf.channel_scale[1] = 5.0f;
    fh->epf.channel_scale[2] = 3.5f;
    fh->epf.quant_mul = 0.46f;
    fh->epf.pass0_sigma_scale = 0.9f;
    fh->epf.pass2_sigma_scale = 6.5f;
    fh->epf.border_sad_mul = 2.0f / 3.0f;
    fh->epf.sigma_for_modular = 1.0f;
    fh->epf.iters = 2;
    fh->epf.enabled = 1;
}

static void read_filters(nj_br *br, frame_info *fh) {
    int i, j;
    fh->gab.enabled = nj_br_bool(br);
    if (fh->gab.enabled && nj_br_bool(br))
        for (i = 0; i < 3; ++i)
            for (j = 0; j < 2; ++j) fh->gab.weights[i][j] = nj_br_f16(br);
    fh->epf.iters = nj_br_read(br, 2);
    fh->epf.enabled = fh->epf.iters != 0;
    if (!fh->epf.enabled) return;
    if (nj_br_bool(br))
        for (i = 0; i < 8; ++i) fh->epf.sharp_lut[i] = nj_br_f16(br);
    if (nj_br_bool(br)) {
        for (i = 0; i < 3; ++i) fh->epf.channel_scale[i] = nj_br_f16(br);
        (void)nj_br_read(br, 32);
    }
    if (nj_br_bool(br)) {
        fh->epf.quant_mul = nj_br_f16(br);
        fh->epf.pass0_sigma_scale = nj_br_f16(br);
        fh->epf.pass2_sigma_scale = nj_br_f16(br);
        fh->epf.border_sad_mul = nj_br_f16(br);
    }
}

static nanojpxl_result read_frame_header(nj_br *br, frame_info *fh) {
    uint32_t i, name, num_ds;
    uint64_t flags;
    frame_info_zero(fh);
    fh->x_qm_scale = 3;
    fh->b_qm_scale = 2;
    fh->num_passes = 1;
    default_filters(fh);
    if (nj_br_bool(br)) return br->err ? NANOJPXL_ERROR_CORRUPT : NANOJPXL_OK;
    IN_PROFILE(nj_br_read(br, 2) == 0); /* regular frame */
    IN_PROFILE(nj_br_read(br, 1) == 0); /* VarDCT */
    flags = nj_br_u64(br);
    IN_PROFILE((flags & ~(uint64_t)0x80) == 0);
    fh->skip_smoothing = (flags & 0x80) != 0;
    IN_PROFILE(nj_br_u32(br, 1, 0, 2, 0, 4, 0, 8, 0) == 1); /* upsampling */
    fh->x_qm_scale = nj_br_read(br, 3);
    fh->b_qm_scale = nj_br_read(br, 3);
    fh->num_passes = nj_br_u32(br, 1, 0, 2, 0, 3, 0, 4, 3);
    WELL_FORMED(fh->num_passes <= 11);
    if (fh->num_passes != 1) {
        num_ds = nj_br_u32(br, 0, 0, 1, 0, 2, 0, 3, 1);
        WELL_FORMED(num_ds <= 4);
        for (i = 0; i + 1 < fh->num_passes; ++i)
            fh->shift[i] = nj_br_read(br, 2);
        /* which passes complete a downsampled image: not needed */
        for (i = 0; i < num_ds; ++i)
            (void)nj_br_u32(br, 1, 0, 2, 0, 4, 0, 8, 0);
        for (i = 0; i < num_ds; ++i)
            (void)nj_br_u32(br, 0, 0, 1, 0, 2, 0, 0, 3);
    }
    IN_PROFILE(!nj_br_bool(br)); /* crop */
    IN_PROFILE(nj_br_u32(br, 0, 0, 1, 0, 2, 0, 3, 2) == 0); /* replace */
    IN_PROFILE(nj_br_bool(br));  /* the only frame */
    name = nj_br_u32(br, 0, 0, 0, 4, 16, 5, 48, 10);
    nj_br_skip(br, (size_t)name * 8);
    if (!nj_br_bool(br)) {
        read_filters(br, fh);
        nj_read_extensions(br);
    }
    nj_read_extensions(br);
    WELL_FORMED(!br->err);
    return NANOJPXL_OK;
}

/* ---- frame ---- */

typedef struct {
    uint32_t bw, bh;     /* blocks */
    uint32_t cfl_w, cfl_h;
    size_t ps;           /* floats between rows of a plane */
    nj_fplanes lf;       /* one value a block: X, Y, B */
    nj_iplanes lfq;
    nj_fplanes coeff;    /* coefficients, then samples */
    nj_buf_f32 epf_sigma;
    nj_buf_i32 x_from_y, b_from_y;
    nj_buf_blk block_info;
    nj_quantizer quantizer;
    nj_lf_chan_corr chan_corr;
    nj_hf_block_ctx block_ctx;
    nj_dequant_matrices dm;
    nj_natural_orders orders;
} vardct;
NJ_ZERO_FN(vardct_zero, vardct)

static uint32_t div_up(uint32_t a, uint32_t b) {
    return (uint32_t)(((uint64_t)a + b - 1) / b);
}

static nanojpxl_result failed(const nj_ctx *ctx) {
    return ctx->out_of_memory ? NANOJPXL_ERROR_WORKSPACE
                              : NANOJPXL_ERROR_CORRUPT;
}

static nanojpxl_result alloc_frame(nj_ctx *ctx, vardct *v, uint32_t w,
                                   uint32_t h) {
    size_t blocks, samples, i;
    int c;
    v->bw = div_up(w, 8);
    v->bh = div_up(h, 8);
    v->ps = (size_t)v->bw * 8;
    /* keep the rows out of one another's L1 set on widths near 1024 */
    if (v->ps % 1024 < 32 || v->ps % 1024 > 1024 - 32) v->ps += 64;
    v->cfl_w = div_up(v->bw * 8, 64);
    v->cfl_h = div_up(v->bh * 8, 64);
    blocks = (size_t)v->bw * v->bh;
    if (!nj_size_mul(v->ps, (size_t)v->bh * 8, &samples))
        return NANOJPXL_ERROR_UNSUPPORTED;
    v->lf.len = blocks;
    v->lfq.len = blocks;
    v->coeff.len = samples;
    for (c = 0; c < 3; ++c) {
        v->lf.p[c] = nj_alloc_f32(ctx, blocks);
        v->lfq.p[c] = nj_alloc_i32(ctx, blocks);
        v->coeff.p[c] = nj_alloc_f32(ctx, samples);
        if (!v->lf.p[c] || !v->lfq.p[c] || !v->coeff.p[c])
            return NANOJPXL_ERROR_WORKSPACE;
    }
    if (nj_buf_alloc_blk(ctx, &v->block_info, blocks) != 0 ||
        nj_buf_alloc_f32(ctx, &v->epf_sigma, blocks) != 0 ||
        nj_buf_alloc_i32(ctx, &v->x_from_y, (size_t)v->cfl_w * v->cfl_h) !=
            0 ||
        nj_buf_alloc_i32(ctx, &v->b_from_y, (size_t)v->cfl_w * v->cfl_h) != 0)
        return NANOJPXL_ERROR_WORKSPACE;
    {
        nj_block_info *bi = nj_blks(&v->block_info);
        for (i = 0; i < blocks; ++i) bi[i].dct_select = NJ_BLK_UNINIT;
    }
    return NANOJPXL_OK;
}

/* The quantised LF image of one LF group. */
static nanojpxl_result read_lf(nj_ctx *ctx, nj_br *br, vardct *v,
                               const float *__counted_by(3) m_lf,
                               uint32_t index, uint32_t w, uint32_t h,
                               uint32_t bx0, uint32_t by0,
                               nj_ma_config *NJ_NULLABLE global) {
    /* planes are X, Y, B; the stream has Y, X, B */
    static const int stream_of[3] = {1, 0, 2};
    const uint32_t extra_precision = nj_br_read(br, 2);
    nj_mchan chans[3];
    nanojpxl_result r;
    uint32_t x, y;
    int i;
    for (i = 0; i < 3; ++i) {
        nj_mchan_zero(&chans[i]);
        chans[i].w = w;
        chans[i].h = h;
        chans[i].stride = w;
        chans[i].len = (size_t)w * h;
        chans[i].data = nj_alloc_i32(ctx, chans[i].len);
        if (!chans[i].data) return NANOJPXL_ERROR_WORKSPACE;
    }
    r = nj_decode_plain(ctx, br, global, 1 + index, chans, 3);
    if (r != NANOJPXL_OK) return r;
    for (i = 0; i < 3; ++i) {
        const nj_mchan *src = &chans[stream_of[i]];
        const int32_t *in = nj_chan_data(src);
        int32_t *lfq = nj_iplane(&v->lfq, i);
        nj_copy_lf_dequant(nj_fplane(&v->lf, i) + (size_t)by0 * v->bw + bx0,
                           v->bw, src, &v->quantizer, m_lf[i],
                           (int)extra_precision);
        for (y = 0; y < h; ++y)
            for (x = 0; x < w; ++x)
                lfq[(size_t)(by0 + y) * v->bw + bx0 + x] =
                    in[(size_t)y * w + x];
    }
    return NANOJPXL_OK;
}

static void merge_hf_meta(vardct *v, const nj_hf_meta *m, uint32_t bx0,
                          uint32_t by0) {
    nj_block_info *vbi = nj_blks(&v->block_info);
    float *vsig = nj_f32s(&v->epf_sigma);
    int32_t *vx = nj_i32s(&v->x_from_y), *vb = nj_i32s(&v->b_from_y);
    const nj_block_info *mbi = nj_blks(&m->block_info);
    const float *msig = nj_f32s(&m->epf_sigma);
    const int32_t *mx = nj_i32s(&m->x_from_y), *mb = nj_i32s(&m->b_from_y);
    uint32_t x, y;
    for (y = 0; y < m->bh && by0 + y < v->bh; ++y)
        for (x = 0; x < m->bw && bx0 + x < v->bw; ++x) {
            const size_t to = (size_t)(by0 + y) * v->bw + bx0 + x;
            const float sigma = msig[(size_t)y * m->bw + x];
            vbi[to] = mbi[(size_t)y * m->bw + x];
            vsig[to] = sigma >= 0.3f ? NJ_EPF_INV_SIGMA_NUM / sigma : 0.0f;
        }
    for (y = 0; y < m->cfl_h && by0 / 8 + y < v->cfl_h; ++y)
        for (x = 0; x < m->cfl_w && bx0 / 8 + x < v->cfl_w; ++x) {
            const size_t to = (size_t)(by0 / 8 + y) * v->cfl_w + bx0 / 8 + x;
            vx[to] = mx[(size_t)y * m->cfl_w + x];
            vb[to] = mb[(size_t)y * m->cfl_w + x];
        }
}

/* Dequantise, undo chroma-from-luma and inverse-transform every varblock. */
static void finish_blocks(vardct *v, const image_info *info,
                          const frame_info *fh) {
    float qm_scale[3];
    uint32_t bx, by;
    int c;
    qm_scale[0] = nj_powf(0.8f, (float)fh->x_qm_scale - 2.0f);
    qm_scale[1] = 1.0f;
    qm_scale[2] = nj_powf(0.8f, (float)fh->b_qm_scale - 2.0f);
    const nj_block_info *binfo = nj_blks(&v->block_info);
    for (c = 0; c < 3; ++c)
        for (by = 0; by < v->bh; ++by)
            for (bx = 0; bx < v->bw; ++bx) {
                const nj_block_info *bi = &binfo[(size_t)by * v->bw + bx];
                if (bi->dct_select >= NJ_TR_COUNT) continue;
                if (!(bi->hf_nonzero_mask & (1u << c))) continue;
                nj_dequant_varblock(
                    nj_fplane(&v->coeff, c) + (size_t)(by * 8) * v->ps +
                        bx * 8,
                    v->ps, bi->dct_select, bi->hf_mul, c, &v->dm,
                    &v->quantizer, qm_scale[c], info->quant_bias[c],
                    info->quant_bias_numerator);
            }
    nj_cfl_hf(&v->coeff, v->ps, v->bw * 8, v->bh * 8, nj_i32s(&v->x_from_y),
              nj_i32s(&v->b_from_y), v->cfl_w, &v->chan_corr, 0);
    for (c = 0; c < 3; ++c)
        for (by = 0; by < v->bh; ++by)
            for (bx = 0; bx < v->bw; ++bx) {
                const nj_block_info *bi = &binfo[(size_t)by * v->bw + bx];
                float *blk;
                if (bi->dct_select >= NJ_TR_COUNT) continue;
                blk = nj_fplane(&v->coeff, c) + (size_t)(by * 8) * v->ps +
                      bx * 8;
                nj_fill_varblock_lf(blk, v->ps, bi->dct_select,
                                    nj_fplane(&v->lf, c), v->bw, bx, by);
                /* X and B take a multiple of Y's coefficients */
                if (!(bi->hf_nonzero_mask & ((1u << c) | (1u << 1))))
                    nj_transform_varblock_lf_only(blk, v->ps, bi->dct_select);
                else
                    nj_transform_varblock(blk, v->ps, bi->dct_select);
            }
}

/* XYB to linear sRGB, or to its luminance for a gray image. */
static void write_output(const vardct *v, const image_info *info,
                         float *__bidi_indexable dst, uint32_t w, uint32_t h,
                         size_t stride) {
    const float scale = 255.0f / info->intensity_target;
    const float *m = info->opsin_inv, *bias = info->opsin_bias;
    float cbrt_bias[3];
    uint32_t x, y;
    int k;
    for (k = 0; k < 3; ++k) cbrt_bias[k] = nj_cbrtf(bias[k]);
    for (y = 0; y < h; ++y) {
        const float *px = nj_fplane(&v->coeff, 0) + (size_t)y * v->ps;
        const float *py = nj_fplane(&v->coeff, 1) + (size_t)y * v->ps;
        const float *pb = nj_fplane(&v->coeff, 2) + (size_t)y * v->ps;
        float *out = dst + (size_t)y * stride;
        for (x = 0; x < w; ++x) {
            const float gl = py[x] + px[x] - cbrt_bias[0];
            const float gm = py[x] - px[x] - cbrt_bias[1];
            const float gs = pb[x] - cbrt_bias[2];
            const float l = (gl * gl * gl + bias[0]) * scale;
            const float mm = (gm * gm * gm + bias[1]) * scale;
            const float s = (gs * gs * gs + bias[2]) * scale;
            const float r = m[0] * l + m[1] * mm + m[2] * s;
            const float g = m[3] * l + m[4] * mm + m[5] * s;
            const float b = m[6] * l + m[7] * mm + m[8] * s;
            if (info->channels == 1) {
                out[x] = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            } else {
                out[3 * (size_t)x] = r;
                out[3 * (size_t)x + 1] = g;
                out[3 * (size_t)x + 2] = b;
            }
        }
    }
}

static nanojpxl_result decode_frame(nj_ctx *ctx, nj_br *br,
                                    float *__bidi_indexable dst,
                                    uint32_t width, uint32_t height,
                                    uint32_t channels, size_t stride) {
    nj_toc toc;
    image_info info;
    frame_info fh;
    vardct v;
    nj_ma_config global;
    nj_buf_hf_pass passes;
    uint32_t w, h, num_groups, num_lf_groups, groups_per_row, lf_per_row;
    uint32_t num_presets, i, p, g;
    const uint32_t dim = 256; /* VarDCT groups */
    float m_lf[3] = {1.0f / 32.0f, 1.0f / 4.0f, 1.0f / 2.0f};
    size_t pixels;
    nanojpxl_result r;
    int has_global = 0;

    REQUIRE(nj_size_mul(width, height, &pixels) && pixels <= MAX_PIXELS,
            NANOJPXL_ERROR_UNSUPPORTED);
    r = read_image_header(br, &w, &h, &info);
    if (r != NANOJPXL_OK) return r;
    REQUIRE(w == width && h == height && info.channels == channels,
            NANOJPXL_ERROR_CORRUPT);
    nj_br_zero_pad_to_byte(br);
    r = read_frame_header(br, &fh);
    if (r != NANOJPXL_OK) return r;

    groups_per_row = div_up(w, dim);
    num_groups = groups_per_row * div_up(h, dim);
    lf_per_row = div_up(div_up(w, 8), dim);
    num_lf_groups = lf_per_row * div_up(div_up(h, 8), dim);
    r = nj_read_toc(ctx, br,
                    num_groups == 1 && fh.num_passes == 1
                        ? 1u
                        : 2u + num_lf_groups + num_groups * fh.num_passes,
                    &toc);
    if (r != NANOJPXL_OK) return r;

    vardct_zero(&v);
    r = alloc_frame(ctx, &v, w, h);
    if (r != NANOJPXL_OK) return r;

    /* ----- LF global ----- */
    r = nj_enter_section(br, &toc, 0);
    if (r != NANOJPXL_OK) return r;
    if (!nj_br_bool(br))
        for (i = 0; i < 3; ++i) m_lf[i] = nj_br_f16(br);
    nj_quantizer_read(br, &v.quantizer);
    if (nj_hf_block_ctx_read(ctx, br, &v.block_ctx) != 0) return failed(ctx);
    nj_lf_chan_corr_read(br, &v.chan_corr);
    WELL_FORMED(!br->err && v.quantizer.global_scale && v.quantizer.quant_lf);
    nj_ma_config_zero(&global);
    if (nj_br_bool(br)) {
        const size_t limit =
            (size_t)NJ_MIN(1024 + pixels * 3 / 16, (size_t)1 << 22);
        if (nj_ma_config_read(ctx, br, &global, limit) != 0)
            return failed(ctx);
        has_global = 1;
    }

    /* ----- LF groups ----- */
    for (i = 0; i < num_lf_groups; ++i) {
        const uint32_t bx0 = (i % lf_per_row) * dim;
        const uint32_t by0 = (i / lf_per_row) * dim;
        const uint32_t bw = NJ_MIN(dim, v.bw - bx0);
        const uint32_t bh = NJ_MIN(dim, v.bh - by0);
        static const uint32_t no_subsampling[3] = {0, 0, 0};
        nj_hf_meta meta;
        int rc;
        r = nj_enter_section(br, &toc, 1 + i);
        if (r != NANOJPXL_OK) return r;
        if (has_global)
            r = read_lf(ctx, br, &v, m_lf, i, bw, bh, bx0, by0, &global);
        else
            r = read_lf(ctx, br, &v, m_lf, i, bw, bh, bx0, by0, NULL);
        if (r != NANOJPXL_OK) return r;
        if (has_global)
            rc = nj_hf_meta_read(ctx, br, &meta, num_lf_groups, i, bw * 8,
                                 bh * 8, no_subsampling, &global, &fh.epf,
                                 v.quantizer.global_scale);
        else
            rc = nj_hf_meta_read(ctx, br, &meta, num_lf_groups, i, bw * 8,
                                 bh * 8, no_subsampling, NULL, &fh.epf,
                                 v.quantizer.global_scale);
        if (rc != 0) return failed(ctx);
        merge_hf_meta(&v, &meta, bx0, by0);
    }

    /* ----- HF global ----- */
    r = nj_enter_section(br, &toc, 1 + num_lf_groups);
    if (r != NANOJPXL_OK) return r;
    if ((has_global ? nj_dequant_matrices_read(ctx, br, &v.dm, num_lf_groups,
                                               &global)
                    : nj_dequant_matrices_read(ctx, br, &v.dm, num_lf_groups,
                                               NULL)) != 0)
        return failed(ctx);
    num_presets =
        nj_br_read(br, (int)nj_bitlen(num_groups > 1 ? num_groups - 1 : 0)) +
        1;
    if (nj_buf_alloc_hf_pass(ctx, &passes, fh.num_passes) != 0)
        return NANOJPXL_ERROR_WORKSPACE;
    for (p = 0; p < fh.num_passes; ++p)
        if (nj_hf_pass_read(ctx, br, &nj_hf_passs(&passes)[p], &v.block_ctx,
                            num_presets, &v.orders) != 0)
            return failed(ctx);

    /* ----- pass groups ----- */
    for (p = 0; p < fh.num_passes; ++p)
        for (g = 0; g < num_groups; ++g) {
            const uint32_t bx0 = (g % groups_per_row) * (dim / 8);
            const uint32_t by0 = (g / groups_per_row) * (dim / 8);
            nj_hf_coeff_params hp;
            r = nj_enter_section(br, &toc,
                                 2 + num_lf_groups + p * num_groups + g);
            if (r != NANOJPXL_OK) return r;
            hp.num_hf_presets = num_presets;
            hp.bi_w = NJ_MIN(dim / 8, v.bw - bx0);
            hp.bi_h = NJ_MIN(dim / 8, v.bh - by0);
            hp.bi_origin = (size_t)by0 * v.bw + bx0;
            hp.bi_stride = v.bw;
            hp.out_origin = (size_t)(by0 * 8) * v.ps + bx0 * 8;
            hp.out_stride = v.ps;
            hp.coeff_shift = fh.shift[p];
            hp.discard_mask = 0;
            if (nj_write_hf_coeff(ctx, br, &hp, &v.block_ctx,
                                  &nj_hf_passs(&passes)[p], &v.orders,
                                  nj_blks(&v.block_info), v.block_info.size,
                                  &v.lfq, &v.coeff) != 0)
                return failed(ctx);
        }

    /* ----- reconstruction ----- */
    nj_cfl_lf(&v.lf, v.bw, v.bh, v.bw, &v.chan_corr);
    if (!fh.skip_smoothing &&
        nj_adaptive_lf_smoothing(ctx, &v.lf, v.bw, v.bh, v.bw, m_lf,
                                 &v.quantizer) != 0)
        return failed(ctx);
    for (i = 0; i < (size_t)v.bw * v.bh; ++i) {
        const uint8_t t = nj_blks(&v.block_info)[i].dct_select;
        if (t < NJ_TR_COUNT &&
            nj_dequant_matrices_ensure(ctx, &v.dm, t) != 0)
            return failed(ctx);
    }
    finish_blocks(&v, &info, &fh);
    if (fh.gab.enabled &&
        nj_apply_gabor(ctx, &v.coeff, 3, w, h, v.ps, &fh.gab) != 0)
        return failed(ctx);
    if (fh.epf.enabled &&
        nj_apply_epf(ctx, &v.coeff, 0, w, h, v.ps, nj_f32s(&v.epf_sigma), v.bw,
                     &fh.epf) != 0)
        return failed(ctx);
    write_output(&v, &info, dst, w, h, stride);
    return NANOJPXL_OK;
}

/* Decode src into dst. */
static nanojpxl_result decode_image(nj_ctx *ctx, float *__bidi_indexable dst,
                                    uint32_t width, uint32_t height,
                                    uint32_t channels, size_t stride,
                                    const uint8_t *__counted_by(src_size) src,
                                    size_t src_size) {
    nj_stream s;
    nanojpxl_result r = nj_open_stream(src, src_size, &s);
    if (r != NANOJPXL_OK) return r;
    if (s.boxes > 1) {
        nj_buf_u8 joined;
        REQUIRE(nj_buf_alloc_raw_u8(ctx, &joined, s.total) == 0,
                NANOJPXL_ERROR_WORKSPACE);
        nj_join_stream(src, src_size, nj_u8s(&joined), s.total);
        {
            const uint8_t *js = nj_u8s(&joined);
            nj_br br = NJ_BR_INIT(js, s.total);
            return decode_frame(ctx, &br, dst, width, height, channels,
                                stride);
        }
    }
    {
        nj_br br = NJ_BR_INIT(src + s.off, s.total);
        return decode_frame(ctx, &br, dst, width, height, channels, stride);
    }
}

/* ---- public ---- */

nanojpxl_result nanojpxl_info_lossy(
    const void *NJ_NULLABLE __sized_by(src_size) src, size_t src_size,
    uint32_t *NJ_NULLABLE width, uint32_t *NJ_NULLABLE height,
    uint32_t *NJ_NULLABLE channels) {
    const uint8_t *in = nj_dbytes_c(src, src_size);
    nj_stream s;
    image_info info;
    nanojpxl_result r;
    REQUIRE(src && width && height && channels,
            NANOJPXL_ERROR_INVALID_ARGUMENT);
    r = nj_open_stream(in, src_size, &s);
    if (r != NANOJPXL_OK) return r;
    /* joining boxes needs a workspace */
    REQUIRE(s.boxes == 1, NANOJPXL_ERROR_UNSUPPORTED);
    {
        nj_br br = NJ_BR_INIT(in + s.off, s.total);
        r = read_image_header(&br, width, height, &info);
    }
    if (r == NANOJPXL_OK) *channels = info.channels;
    return r;
}

size_t nanojpxl_decode_lossy_workspace_size(uint32_t width, uint32_t height) {
    /* coefficient and filter planes, the LZ77 window, trees, histograms and
     * dequantisation matrices */
    const size_t fixed = (size_t)48 << 20;
    size_t n;
    if (!nj_size_mul(width, height, &n) || n > MAX_PIXELS) return 0;
    /* a narrow image still codes whole blocks */
    if (!nj_size_mul((size_t)width + 80, (size_t)height + 8, &n) ||
        n > (SIZE_MAX - fixed) / 48)
        return 0;
    return fixed + n * 48;
}

/* The caller's output: rows of stride floats, the last width * channels. */
__unsafe static inline float *__bidi_indexable
lossy_plane(float *NJ_NULLABLE p, size_t n) {
    return __unsafe_forge_bidi_indexable(float *, p, n * sizeof(float));
}

nanojpxl_result nanojpxl_decode_lossy(
    float *NJ_NULLABLE dst, uint32_t width, uint32_t height, uint32_t channels,
    size_t stride, const void *NJ_NULLABLE __sized_by(src_size) src,
    size_t src_size, void *NJ_NULLABLE __sized_by(workspace_size) workspace,
    size_t workspace_size) {
    uint8_t *ws = nj_dbytes(workspace, workspace_size);
    nj_ctx ctx;
    nanojpxl_result r;
    size_t misalign;

    REQUIRE(dst && src && workspace && width && height &&
                (channels == 1 || channels == 3) &&
                stride >= (size_t)width * channels,
            NANOJPXL_ERROR_INVALID_ARGUMENT);
    misalign = (size_t)(-(uintptr_t)workspace & 15u);
    REQUIRE(workspace_size > misalign, NANOJPXL_ERROR_WORKSPACE);
    ctx.cap = (workspace_size - misalign) & ~(size_t)15u;
    ctx.base = ws + misalign;
    ctx.used = 0;
    ctx.out_of_memory = 0;
    NJ_POISON(ctx.base, ctx.cap);
    r = decode_image(&ctx,
                     lossy_plane(dst, (size_t)(height - 1) * stride +
                                          (size_t)width * channels),
                     width, height, channels, stride,
                     nj_dbytes_c(src, src_size), src_size);
    NJ_UNPOISON(ctx.base, ctx.cap);
    return r;
}
