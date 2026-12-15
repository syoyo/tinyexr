/*
 * nanojpxl - container, headers and frame layout, following the Lean model
 * (lean/NanoJpxl/Headers.lean and Frame.lean).
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_internal.h"

#define NJ_REQUIRE(cond, code) \
    do {                       \
        if (!(cond)) return (code); \
    } while (0)
#define OUT_OF_PROFILE(cond) NJ_REQUIRE(cond, NANOJPXL_ERROR_UNSUPPORTED)
#define WELL_FORMED(cond) NJ_REQUIRE(cond, NANOJPXL_ERROR_CORRUPT)

const char *nanojpxl_error_string(nanojpxl_result r) {
    switch (r) {
        case NANOJPXL_OK: return "ok";
        case NANOJPXL_ERROR_CORRUPT: return "corrupt stream";
        case NANOJPXL_ERROR_UNSUPPORTED: return "unsupported JPEG XL feature";
        case NANOJPXL_ERROR_WORKSPACE: return "workspace too small";
        case NANOJPXL_ERROR_DST_TOO_SMALL: return "destination too small";
        default: return "invalid argument";
    }
}

/* ---- container ---- */

static uint64_t be(const uint8_t *__counted_by(n) p, unsigned n) {
    uint64_t v = 0;
    unsigned i;
    for (i = 0; i < n; ++i) v = (v << 8) | p[i];
    return v;
}

/* Walk the codestream boxes; copy their payloads to `out` (out_size bytes)
 * when it is given. */
static nanojpxl_result walk_boxes(const uint8_t *__counted_by(len) d,
                                  size_t len, nj_stream *s,
                                  uint8_t *NJ_NULLABLE __counted_by(out_size)
                                      out,
                                  size_t out_size) {
    size_t pos = 12, at = 0;
    s->boxes = 0;
    s->total = 0;
    while (len - pos >= 8) {
        uint64_t size = be(d + pos, 4);
        const uint32_t type = (uint32_t)be(d + pos + 4, 4);
        size_t hdr = 8, skip = 0, n;
        if (size == 1) {
            if (len - pos < 16) break;
            size = be(d + pos + 8, 8);
            hdr = 16;
        } else if (size == 0) {
            size = len - pos;
        }
        WELL_FORMED(size >= hdr);
        if (size > len - pos) size = len - pos;
        if (type == 0x6a786c63u /* jxlc */ || type == 0x6a786c70u /* jxlp */) {
            skip = type == 0x6a786c70u ? 4u : 0u;
            WELL_FORMED(size >= hdr + skip);
            n = (size_t)size - hdr - skip;
            if (s->boxes == 0) s->off = pos + hdr + skip;
            if (out) {
                WELL_FORMED(n <= out_size - at);
                nj_copy_u8(out + at, d + pos + hdr + skip, n);
                at += n;
            }
            s->boxes++;
            s->total += n;
        }
        pos += (size_t)size;
    }
    WELL_FORMED(s->boxes != 0);
    return NANOJPXL_OK;
}

nanojpxl_result nj_open_stream(const uint8_t *__counted_by(len) d, size_t len,
                               nj_stream *s) {
    static const uint8_t signature[12] = {0,    0,    0,    0x0c, 0x4a, 0x58,
                                          0x4c, 0x20, 0x0d, 0x0a, 0x87, 0x0a};
    size_t i;
    if (len >= 2 && d[0] == 0xff && d[1] == 0x0a) {
        s->off = 0;
        s->boxes = 1;
        s->total = len;
        return NANOJPXL_OK;
    }
    WELL_FORMED(len >= 12);
    for (i = 0; i < 12; ++i) WELL_FORMED(d[i] == signature[i]);
    return walk_boxes(d, len, s, NULL, 0);
}

void nj_join_stream(const uint8_t *__counted_by(len) d, size_t len,
                    uint8_t *__counted_by(total) out, size_t total) {
    nj_stream s;
    (void)walk_boxes(d, len, &s, out, total);
}

/* ---- headers ---- */

void nj_read_size(nj_br *br, uint32_t *width, uint32_t *height) {
    const int div8 = nj_br_bool(br);
    uint32_t ratio, w, h;
    h = div8 ? 8u * (nj_br_read(br, 5) + 1u)
             : nj_br_u32(br, 1, 9, 1, 13, 1, 18, 1, 30);
    ratio = nj_br_read(br, 3);
    switch (ratio) {
        case 0:
            w = div8 ? 8u * (nj_br_read(br, 5) + 1u)
                     : nj_br_u32(br, 1, 9, 1, 13, 1, 18, 1, 30);
            break;
        case 1: w = h; break;
        case 2: w = (uint32_t)((uint64_t)h * 12 / 10); break;
        case 3: w = (uint32_t)((uint64_t)h * 4 / 3); break;
        case 4: w = (uint32_t)((uint64_t)h * 3 / 2); break;
        case 5: w = (uint32_t)((uint64_t)h * 16 / 9); break;
        case 6: w = (uint32_t)((uint64_t)h * 5 / 4); break;
        default: w = (uint32_t)((uint64_t)h * 2); break;
    }
    *width = w;
    *height = h;
}

void nj_read_extensions(nj_br *br) {
    const uint64_t mask = nj_br_u64(br);
    uint64_t total = 0, n;
    unsigned i;
    for (i = 0; i < 64; ++i) {
        if (!((mask >> i) & 1u)) continue;
        n = nj_br_u64(br);
        if (n > (uint64_t)1 << 32 || total > (uint64_t)1 << 32) {
            br->err = 1;
            return;
        }
        total += n;
    }
    if (total > SIZE_MAX / 2) {
        br->err = 1;
        return;
    }
    nj_br_skip(br, (size_t)total);
}

static nanojpxl_result read_image_header(nj_br *br, uint32_t *width,
                                         uint32_t *height,
                                         nanojpxl_sample_type *type) {
    uint32_t white;
    int i;
    WELL_FORMED(nj_br_read(br, 16) == 0x0aff);
    nj_read_size(br, width, height);
    WELL_FORMED(!br->err && *width != 0 && *height != 0);
    OUT_OF_PROFILE(!nj_br_bool(br)); /* default metadata */
    if (nj_br_bool(br)) {            /* extra fields */
        OUT_OF_PROFILE(0);           /* orientation, preview, animation */
    }
    if (nj_br_bool(br)) {            /* float samples */
        const uint32_t bits = nj_br_u32(br, 32, 0, 16, 0, 24, 0, 1, 6);
        const uint32_t exponent_bits = nj_br_read(br, 4) + 1u;
        OUT_OF_PROFILE((bits == 16 && exponent_bits == 5) ||
                       (bits == 32 && exponent_bits == 8));
        *type = bits == 16 ? NANOJPXL_FLOAT16 : NANOJPXL_FLOAT32;
    } else {
        OUT_OF_PROFILE(nj_br_u32(br, 8, 0, 10, 0, 12, 0, 1, 6) == 16);
        *type = NANOJPXL_UINT16;
    }
    (void)nj_br_bool(br);            /* 16-bit buffers suffice */
    OUT_OF_PROFILE(nj_br_u32(br, 0, 0, 1, 0, 2, 4, 1, 12) == 0); /* extra */
    OUT_OF_PROFILE(!nj_br_bool(br)); /* XYB */
    OUT_OF_PROFILE(!nj_br_bool(br)); /* default colour encoding is RGB */
    OUT_OF_PROFILE(!nj_br_bool(br)); /* ICC */
    OUT_OF_PROFILE(nj_br_enum(br) == 1); /* gray */
    white = nj_br_enum(br);
    if (white == 2)
        for (i = 0; i < 2; ++i)
            (void)nj_br_u32(br, 0, 19, 524288, 19, 1048576, 20, 2097152, 21);
    if (nj_br_bool(br))
        (void)nj_br_read(br, 24);
    else
        (void)nj_br_enum(br);
    (void)nj_br_enum(br); /* rendering intent */
    nj_read_extensions(br);
    if (!nj_br_bool(br)) OUT_OF_PROFILE(nj_br_read(br, 3) == 0);
    WELL_FORMED(!br->err);
    return NANOJPXL_OK;
}

static nanojpxl_result read_frame_header(nj_br *br, uint32_t *group_shift) {
    uint32_t name;
    OUT_OF_PROFILE(!nj_br_bool(br));            /* VarDCT default */
    OUT_OF_PROFILE(nj_br_read(br, 2) == 0);     /* regular frame */
    OUT_OF_PROFILE(nj_br_read(br, 1) == 1);     /* Modular */
    OUT_OF_PROFILE(nj_br_u64(br) == 0);         /* flags */
    OUT_OF_PROFILE(!nj_br_bool(br));            /* YCbCr */
    OUT_OF_PROFILE(nj_br_u32(br, 1, 0, 2, 0, 4, 0, 8, 0) == 1);
    *group_shift = nj_br_read(br, 2);
    OUT_OF_PROFILE(nj_br_u32(br, 1, 0, 2, 0, 3, 0, 4, 3) == 1); /* passes */
    OUT_OF_PROFILE(!nj_br_bool(br));            /* crop */
    OUT_OF_PROFILE(nj_br_u32(br, 0, 0, 1, 0, 2, 0, 3, 2) == 0); /* replace */
    OUT_OF_PROFILE(nj_br_bool(br));             /* only frame */
    name = nj_br_u32(br, 0, 0, 0, 4, 16, 5, 48, 10);
    nj_br_skip(br, (size_t)name * 8);
    OUT_OF_PROFILE(!nj_br_bool(br));            /* default filters */
    OUT_OF_PROFILE(!nj_br_bool(br));            /* gaborish */
    OUT_OF_PROFILE(nj_br_read(br, 2) == 0);     /* edge-preserving filter */
    nj_read_extensions(br);
    nj_read_extensions(br);
    WELL_FORMED(!br->err);
    return NANOJPXL_OK;
}

nanojpxl_result nanojpxl_info_type(
    const void *NJ_NULLABLE __sized_by(src_size) src, size_t src_size,
    uint32_t *NJ_NULLABLE width, uint32_t *NJ_NULLABLE height,
    nanojpxl_sample_type *NJ_NULLABLE type) {
    const uint8_t *in = nj_dbytes_c(src, src_size);
    nj_stream s;
    nanojpxl_result r;
    NJ_REQUIRE(src && width && height && type,
               NANOJPXL_ERROR_INVALID_ARGUMENT);
    r = nj_open_stream(in, src_size, &s);
    if (r != NANOJPXL_OK) return r;
    /* joining boxes needs a workspace */
    NJ_REQUIRE(s.boxes == 1, NANOJPXL_ERROR_UNSUPPORTED);
    {
        nj_br br = NJ_BR_INIT(in + s.off, s.total);
        return read_image_header(&br, width, height, type);
    }
}

nanojpxl_result nanojpxl_info(const void *NJ_NULLABLE __sized_by(src_size) src,
                              size_t src_size, uint32_t *NJ_NULLABLE width,
                              uint32_t *NJ_NULLABLE height) {
    nanojpxl_sample_type type;
    return nanojpxl_info_type(src, src_size, width, height, &type);
}

/* ---- frame ---- */

nanojpxl_result nj_read_toc(nj_ctx *ctx, nj_br *br, uint32_t count,
                            nj_toc *toc) {
    nj_buf_u32 pb, sb;
    nj_buf_size ob;
    uint32_t *perm, *sizes;
    size_t *offs, *toc_off, *toc_len, acc;
    uint32_t i;
    WELL_FORMED(count <= 65536);
    (void)nj_buf_alloc_u32(ctx, &pb, count);
    (void)nj_buf_alloc_u32(ctx, &sb, count);
    (void)nj_buf_alloc_size(ctx, &ob, count);
    toc->off = nj_alloc_size(ctx, count);
    toc->len = nj_alloc_size(ctx, count);
    toc->count = count;
    NJ_REQUIRE(pb.data && sb.data && ob.data && toc->off && toc->len,
               NANOJPXL_ERROR_WORKSPACE);
    perm = nj_u32s(&pb);
    sizes = nj_u32s(&sb);
    offs = nj_sizes(&ob);
    for (i = 0; i < count; ++i) perm[i] = i;
    if (nj_br_bool(br)) {
        nj_dec dec;
        NJ_REQUIRE(nj_dec_init(ctx, &dec, br, 8) == 0,
                   ctx->out_of_memory ? NANOJPXL_ERROR_WORKSPACE
                                      : NANOJPXL_ERROR_CORRUPT);
        nj_dec_begin(&dec, br);
        NJ_REQUIRE(nj_read_permutation(ctx, &dec, br, count, 0, perm) == 0 &&
                       nj_dec_finalize(&dec) == 0,
                   ctx->out_of_memory ? NANOJPXL_ERROR_WORKSPACE
                                      : NANOJPXL_ERROR_CORRUPT);
    }
    nj_br_zero_pad_to_byte(br);
    for (i = 0; i < count; ++i)
        sizes[i] = nj_br_u32(br, 0, 10, 1024, 14, 17408, 22, 4211712, 30);
    nj_br_zero_pad_to_byte(br);
    WELL_FORMED(!br->err);
    acc = nj_br_bits_read(br) / 8;
    for (i = 0; i < count; ++i) {
        WELL_FORMED(sizes[i] <= SIZE_MAX - acc);
        offs[i] = acc;
        acc += sizes[i];
    }
    toc_off = nj_toc_off(toc);
    toc_len = nj_toc_len(toc);
    for (i = 0; i < count; ++i) {
        WELL_FORMED(perm[i] < count);
        toc_off[i] = offs[perm[i]];
        toc_len[i] = sizes[perm[i]];
    }
    return NANOJPXL_OK;
}

/* Point `br` at section i. */
nanojpxl_result nj_enter_section(nj_br *br, const nj_toc *toc, uint32_t i) {
    size_t off, len;
    if (toc->count <= 1) return NANOJPXL_OK;
    WELL_FORMED(i < toc->count);
    off = nj_toc_off(toc)[i];
    len = nj_toc_len(toc)[i];
    WELL_FORMED(off <= br->size && len <= br->size - off);
    br->byte_pos = off;
    br->end = off + len;
    br->buf = 0;
    br->nbits = 0;
    br->err = 0;
    return NANOJPXL_OK;
}

size_t nanojpxl_decode_workspace_size(uint32_t width, uint32_t height) {
    /* image, one group, palette tables, the 1M-value LZ77 window, trees and
     * histograms */
    const size_t fixed = (size_t)16 << 20;
    size_t n;
    if (!nj_size_mul(width, height, &n) || n > (SIZE_MAX - fixed) / 24) return 0;
    return fixed + n * 24;
}

static uint32_t div_up(uint32_t a, uint32_t b) {
    return (uint32_t)(((uint64_t)a + b - 1) / b);
}

/* The frame of a codestream read by br; the image is left in *result. */
static nanojpxl_result decode_frame(nj_ctx *ctx, nj_br *br,
                                    nanojpxl_sample_type want, uint32_t width,
                                    uint32_t height, nj_mchan *result) {
    nj_toc toc;
    nj_ma_config global, local;
    nj_header header;
    nj_channels cl;
    uint32_t w, h, shift, dim, nx, ny, groups, lf_groups, split, g, x, y;
    nanojpxl_result r;
    size_t pixels, mark;
    nanojpxl_sample_type type;
    uint32_t depth;

    NJ_REQUIRE(nj_size_mul(width, height, &pixels) && pixels <= (1u << 28),
               NANOJPXL_ERROR_UNSUPPORTED);
    r = read_image_header(br, &w, &h, &type);
    if (r != NANOJPXL_OK) return r;
    OUT_OF_PROFILE(type == want);
    WELL_FORMED(w == width && h == height);
    depth = type == NANOJPXL_FLOAT32 ? 24u : 16u; /* for palettes */
    nj_br_zero_pad_to_byte(br);
    r = read_frame_header(br, &shift);
    if (r != NANOJPXL_OK) return r;

    dim = 128u << shift;
    nx = div_up(w, dim);
    ny = div_up(h, dim);
    WELL_FORMED((uint64_t)nx * ny <= 65536);
    groups = nx * ny;
    lf_groups = div_up(div_up(w, 8), dim) * div_up(div_up(h, 8), dim);
    r = nj_read_toc(ctx, br, groups == 1 ? 1u : 2u + lf_groups + groups, &toc);
    if (r != NANOJPXL_OK) return r;
    r = nj_enter_section(br, &toc, 0);
    if (r != NANOJPXL_OK) return r;

    if (!nj_br_bool(br)) nj_br_skip(br, 48); /* LF dequantisation */
    nj_ma_config_zero(&global);
    if (nj_br_bool(br))
        NJ_REQUIRE(nj_ma_config_read(ctx, br, &global,
                                     (size_t)NJ_MIN(1024 + pixels / 16,
                                                    (size_t)1 << 22)) == 0,
                   ctx->out_of_memory ? NANOJPXL_ERROR_WORKSPACE
                                      : NANOJPXL_ERROR_CORRUPT);

    nj_channels_zero(&cl);
    cl.n = 1;
    cl.chans[0].w = w;
    cl.chans[0].h = h;
    cl.chans[0].stride = w;
    cl.chans[0].data = nj_alloc_i32(ctx, pixels);
    cl.chans[0].len = pixels;
    NJ_REQUIRE(cl.chans[0].data, NANOJPXL_ERROR_WORKSPACE);
    nj_ma_config_zero(&local);
    r = nj_stream_setup(ctx, br, &global, &local, &header, &cl);
    if (r != NANOJPXL_OK) return r;

    /* leading channels that fit a group are coded in the global stream */
    for (split = 0; split < cl.n; ++split)
        if (!cl.is_table[split] &&
            (cl.chans[split].w > dim || cl.chans[split].h > dim))
            break;
    r = nj_decode_stream(ctx, br, &global, &local, &header, 0, cl.chans,
                         split);
    if (r != NANOJPXL_OK) return r;

    if (split < cl.n) {
        /* only the image itself can be larger than a group */
        int32_t *image;
        WELL_FORMED(groups > 1 && split + 1 == cl.n);
        mark = ctx->used;
        for (g = 0; g < groups; ++g) {
            const uint32_t x0 = (g % nx) * dim, y0 = (g / nx) * dim;
            nj_channels tile;
            nj_header th;
            nj_ma_config tl;
            nj_mchan out;
            const int32_t *in;

            nj_release(ctx, mark);
            r = nj_enter_section(br, &toc, 2u + lf_groups + g);
            if (r != NANOJPXL_OK) return r;
            nj_channels_zero(&tile);
            tile.n = 1;
            tile.chans[0].w = NJ_MIN(dim, w - x0);
            tile.chans[0].h = NJ_MIN(dim, h - y0);
            tile.chans[0].stride = tile.chans[0].w;
            tile.chans[0].len = (size_t)tile.chans[0].w * tile.chans[0].h;
            tile.chans[0].data = nj_alloc_i32(ctx, tile.chans[0].len);
            NJ_REQUIRE(tile.chans[0].data, NANOJPXL_ERROR_WORKSPACE);
            /* a window allocated for this group dies with it */
            global.dec.window = NULL;
            nj_ma_config_zero(&tl);
            r = nj_stream_setup(ctx, br, &global, &tl, &th, &tile);
            if (r != NANOJPXL_OK) return r;
            r = nj_decode_stream(ctx, br, &global, &tl, &th,
                                 1u + 3u * lf_groups + 17u + g, tile.chans,
                                 tile.n);
            if (r != NANOJPXL_OK) return r;
            r = nj_invert_transforms(ctx, &th, &tile, depth, &out);
            if (r != NANOJPXL_OK) return r;
            image = nj_chan_data(&cl.chans[split]);
            in = nj_chan_data(&out);
            for (y = 0; y < out.h; ++y)
                for (x = 0; x < out.w; ++x)
                    image[(size_t)(y0 + y) * w + x0 + x] =
                        in[(size_t)y * out.stride + x];
        }
    }
    r = nj_invert_transforms(ctx, &header, &cl, depth, result);
    if (r != NANOJPXL_OK) return r;
    WELL_FORMED(result->w == w && result->h == h);
    return NANOJPXL_OK;
}

/* Decode src into *result, a w x h channel in the arena. */
static nanojpxl_result decode_image(nj_ctx *ctx, nanojpxl_sample_type want,
                                    uint32_t width, uint32_t height,
                                    const uint8_t *__counted_by(src_size) src,
                                    size_t src_size, nj_mchan *result) {
    nj_stream s;
    nanojpxl_result r = nj_open_stream(src, src_size, &s);
    if (r != NANOJPXL_OK) return r;
    if (s.boxes > 1) {
        nj_buf_u8 joined;
        NJ_REQUIRE(nj_buf_alloc_raw_u8(ctx, &joined, s.total) == 0,
                   NANOJPXL_ERROR_WORKSPACE);
        nj_join_stream(src, src_size, nj_u8s(&joined), s.total);
        {
            const uint8_t *js = nj_u8s(&joined);
            nj_br br = NJ_BR_INIT(js, s.total);
            return decode_frame(ctx, &br, want, width, height, result);
        }
    }
    {
        nj_br br = NJ_BR_INIT(src + s.off, s.total);
        return decode_frame(ctx, &br, want, width, height, result);
    }
}

/* Declared in nanojpxl_internal.h. */
nanojpxl_result nj_decode_any(
    uint16_t *NJ_NULLABLE __counted_by(dst_len) dst16,
    float *NJ_NULLABLE __counted_by(dst_len) dst32, size_t dst_len,
    nanojpxl_sample_type want, uint32_t width, uint32_t height, size_t stride,
    const void *NJ_NULLABLE __sized_by(src_size) src, size_t src_size,
    void *NJ_NULLABLE __sized_by(workspace_size) workspace,
    size_t workspace_size) {
    uint8_t *ws = nj_dbytes(workspace, workspace_size);
    nj_ctx ctx;
    nj_mchan result;
    nanojpxl_result r;
    size_t misalign;
    uint32_t x, y;

    (void)dst_len; /* bounds the destination spans */

    NJ_REQUIRE((dst16 || dst32) && src && workspace && width && height &&
                   stride >= width,
               NANOJPXL_ERROR_INVALID_ARGUMENT);
    misalign = (size_t)(-(uintptr_t)workspace & 15u);
    NJ_REQUIRE(workspace_size > misalign, NANOJPXL_ERROR_WORKSPACE);
    ctx.cap = (workspace_size - misalign) & ~(size_t)15u;
    ctx.base = ws + misalign;
    ctx.used = 0;
    ctx.out_of_memory = 0;
    NJ_POISON(ctx.base, ctx.cap);
    nj_mchan_zero(&result);
    r = decode_image(&ctx, want, width, height, nj_dbytes_c(src, src_size),
                     src_size, &result);
    if (r == NANOJPXL_OK) {
        const int32_t *img = nj_chan_data(&result);
        for (y = 0; y < height; ++y) {
            const int32_t *in = img + (size_t)y * width;
            if (dst32) { /* the value is the bit pattern */
                float *out = dst32 + (size_t)y * stride;
                for (x = 0; x < width; ++x)
                    out[x] = nj_bits_f32((uint32_t)in[x]);
            } else if (dst16) {
                uint16_t *out = dst16 + (size_t)y * stride;
                if (want == NANOJPXL_FLOAT16)
                    for (x = 0; x < width; ++x) out[x] = (uint16_t)in[x];
                else
                    for (x = 0; x < width; ++x)
                        out[x] = (uint16_t)(in[x] < 0       ? 0
                                            : in[x] > 65535 ? 65535
                                                            : in[x]);
            }
        }
    }
    NJ_UNPOISON(ctx.base, ctx.cap);
    return r;
}

/* Samples a w x h image with row stride `stride` spans. */
#define NJ_PLANE(w, h, stride) ((h) ? (size_t)((h) - 1) * (stride) + (w) : 0)

/* The caller's output plane: NJ_PLANE samples, as nanojpxl.h requires. */
__unsafe static inline uint16_t *__bidi_indexable
plane_u16(uint16_t *NJ_NULLABLE p, size_t n) {
    return __unsafe_forge_bidi_indexable(uint16_t *, p, n * sizeof(uint16_t));
}
__unsafe static inline float *__bidi_indexable
plane_f32(float *NJ_NULLABLE p, size_t n) {
    return __unsafe_forge_bidi_indexable(float *, p, n * sizeof(float));
}

nanojpxl_result nanojpxl_decode_gray16(
    uint16_t *NJ_NULLABLE dst,
    uint32_t width, uint32_t height, size_t stride,
    const void *NJ_NULLABLE __sized_by(src_size) src, size_t src_size,
    void *NJ_NULLABLE __sized_by(workspace_size) workspace,
    size_t workspace_size) {
    const size_t n = NJ_PLANE(width, height, stride);
    if (!dst) return NANOJPXL_ERROR_INVALID_ARGUMENT;
    return nj_decode_any(plane_u16(dst, n), NULL, n, NANOJPXL_UINT16, width, height, stride, src, src_size,
                      workspace, workspace_size);
}

nanojpxl_result nanojpxl_decode_float16(
    uint16_t *NJ_NULLABLE dst,
    uint32_t width, uint32_t height, size_t stride,
    const void *NJ_NULLABLE __sized_by(src_size) src, size_t src_size,
    void *NJ_NULLABLE __sized_by(workspace_size) workspace,
    size_t workspace_size) {
    const size_t n = NJ_PLANE(width, height, stride);
    if (!dst) return NANOJPXL_ERROR_INVALID_ARGUMENT;
    return nj_decode_any(plane_u16(dst, n), NULL, n, NANOJPXL_FLOAT16, width, height, stride, src, src_size,
                      workspace, workspace_size);
}

nanojpxl_result nanojpxl_decode_float32(
    float *NJ_NULLABLE dst,
    uint32_t width, uint32_t height, size_t stride,
    const void *NJ_NULLABLE __sized_by(src_size) src, size_t src_size,
    void *NJ_NULLABLE __sized_by(workspace_size) workspace,
    size_t workspace_size) {
    const size_t n = NJ_PLANE(width, height, stride);
    if (!dst) return NANOJPXL_ERROR_INVALID_ARGUMENT;
    return nj_decode_any(NULL, plane_f32(dst, n), n, NANOJPXL_FLOAT32, width, height, stride, src, src_size,
                      workspace, workspace_size);
}
