/*
 * TinyEXR - lossless JPEG XL chunks (EXR_COMPRESSION_JXL, a TinyEXR extension).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Chunk payload (little-endian):
 *     u32 magic "TJXL", u32 version
 *     then per stream: u32 length, a JPEG XL file (libjxl wraps 16-bit
 *     lossless in the ISO container; a bare codestream is also accepted)
 *
 * The streams hold grayscale images as wide as the chunk. Their rows are
 * channel planes, one after another in channel order. Subsampled rows are
 * padded with their last sample. Each image is cut every max(1, 2^22 / width)
 * rows into separate streams; nothing about the geometry is stored, as it
 * follows from the header and the chunk position.
 *
 * Version 2 has up to three images, in this order: the UINT channels as
 * 16-bit integers (a high-half and a low-half plane each), the HALF channels
 * as float16 and the FLOAT channels as float32. Version 1 has one 16-bit
 * integer image: a HALF channel is one plane of bit patterns, FLOAT and UINT
 * are a high and a low plane. nanojpxl writes version 2 and the libjxl backend
 * version 1; both are read.
 *
 * Version 3 is a chunk with lossy colour (EXR_ATTR_JXL_DISTANCE):
 *     u32 magic, u32 3, u32 body version (1 or 2), u32 n (1 or 3),
 *     n x u32 channel index, in the order R, G, B (or the one Y),
 *     u32 length, a JPEG XL file holding a VarDCT image of n channels of
 *     linear float, as wide and high as the chunk,
 *     then the streams of the body version for all other channels.
 *
 * With exr_codec_ctx.jxl_mantissa_bits set, HALF and FLOAT samples are rounded
 * while packing (EXR_ATTR_JXL_MANTISSA_BITS); reading does not differ.
 *
 * A chunk that would not shrink is stored raw, like the other codecs.
 */

#include "exr_out_buf.h"
#include "exr_contracts.h"
#include "exr_safec_helpers.h"

#define JX_MAGIC 0x4C584A54u /* "TJXL" */
#define JX_HEADER 8u
#define JX_GROUPS 3
#define JX_LOSSY 3u
#define JX_STREAM_PIXELS ((size_t)1 << 22)
/* Padding can inflate the images of a strongly subsampled chunk. Both sides
 * refuse more than this, so a small chunk cannot demand a huge buffer. */
#define JX_PAD_SLACK ((size_t)1 << 20)

typedef struct {
    uint8_t *_Owned _Nullable __unsafe_indexable px; /* the images */
    size_t *_Owned _Nullable __unsafe_indexable planes; /* per channel: first row,
                                                         row count, filled */
    size_t width;
    size_t rows[JX_GROUPS];   /* of each image */
    size_t offset[JX_GROUPS]; /* of each image in px, in bytes */
    uint32_t version;
} jx_image;

/* The channels coded as one lossy image; n is 0 when there is none. */
typedef struct {
    uint32_t n;
    int32_t ch[3]; /* R, G, B or Y */
} jx_colour;

static int jx_is_colour(const jx_colour *col, int32_t c) {
    uint32_t k;
    for (k = 0; k < col->n; ++k)
        if (col->ch[k] == c) return 1;
    return 0;
}

/* Where a channel goes: which image (the sample type of its streams), and in
 * how many planes. Version 1 has only the first image. */
static int jx_group(uint32_t version, exr_pixel_type type) {
    if (version == 1u) return EXR_JXL_UINT16;
    return type == EXR_PIXEL_HALF    ? EXR_JXL_FLOAT16
           : type == EXR_PIXEL_FLOAT ? EXR_JXL_FLOAT32
                                     : EXR_JXL_UINT16;
}
static size_t jx_planes(uint32_t version, exr_pixel_type type) {
    if (type == EXR_PIXEL_UINT) return 2u;
    return version == 1u && type == EXR_PIXEL_FLOAT ? 2u : 1u;
}
static size_t jx_sample_size(int group) {
    return group == EXR_JXL_FLOAT32 ? 4u : 2u;
}

/* Round a HALF or FLOAT bit pattern to a multiple of 1 << drop, never to
 * infinity; infinities and NaN are kept. */
static uint32_t jx_round(uint32_t v, unsigned drop, uint32_t sign,
                         uint32_t inf) {
    uint32_t mag = v & ~sign, mask, r;
    if (!drop || mag >= inf) return v;
    mask = (1u << drop) - 1u;
    r = (mag + (1u << (drop - 1u))) & ~mask;
    if (r >= inf) r = mag & ~mask;
    return (v & sign) | r;
}

/* Low bits to clear in a channel's samples. */
static unsigned jx_drop(int32_t keep, exr_pixel_type type) {
    int32_t mantissa = type == EXR_PIXEL_HALF    ? 10
                       : type == EXR_PIXEL_FLOAT ? 23
                                                 : 0;
    return keep > 0 && keep < mantissa ? (unsigned)(mantissa - keep) : 0u;
}

/* Samples of channel `c` on block line `line`. */
static size_t jx_count(const exr_codec_ctx *ctx, int32_t line,
                                int32_t c) {
    const exr_channel *ch;
    int nx;
    if (!ctx->channels) return 0;
    ch = &ctx->channels[c];
    if (((ctx->y + line) % ch->y_sampling) != 0) return 0;
    nx = exr_num_samples(ctx->x, (int64_t)ctx->x + ctx->width - 1,
                         ch->x_sampling);
    return nx > 0 ? (size_t)nx : 0;
}

__unsafe static void jx_free(const exr_allocator *a, jx_image *im) {
    exr_free(a, _Take(im->px));
    exr_free(a, _Take(im->planes));
}

/* A channel that may be coded lossy. Lossy colour is not for subsampled or
 * integer channels. */
static int jx_may_be_colour(const exr_channel *ch) {
    return (ch->pixel_type == EXR_PIXEL_HALF ||
            ch->pixel_type == EXR_PIXEL_FLOAT) &&
           ch->x_sampling == 1 && ch->y_sampling == 1;
}

__unsafe static int32_t jx_find(const exr_codec_ctx *ctx,
                                const char *__null_terminated name) {
    int32_t c;
    for (c = 0; c < ctx->num_channels; ++c) {
        const exr_channel *ch = &ctx->channels[c];
        if (exr_strcmp(__unsafe_forge_null_terminated(const char *, ch->name),
                       name) == 0 &&
            jx_may_be_colour(ch))
            return c;
    }
    return -1;
}

static void jx_pick_colour(const exr_codec_ctx *ctx, jx_colour *col) {
    const int32_t r = jx_find(ctx, "R"), g = jx_find(ctx, "G"),
                  b = jx_find(ctx, "B"), y = jx_find(ctx, "Y");
    col->n = 0;
    col->ch[0] = col->ch[1] = col->ch[2] = 0;
    if (r >= 0 && g >= 0 && b >= 0) {
        col->n = 3;
        col->ch[0] = r;
        col->ch[1] = g;
        col->ch[2] = b;
    } else if (y >= 0) {
        col->n = 1;
        col->ch[0] = y;
    }
}

/* Copy the colour channels between the packed block and an interleaved float
 * image. Returns 0 when packing meets an infinity or a NaN. */
__unsafe static int jx_colour_copy(const exr_codec_ctx *ctx,
                                   const jx_colour *col, float *px, int pack,
                                   uint8_t *__counted_by(n) block, size_t n) {
    const size_t width = (size_t)ctx->width;
    /* the caller allocated width * num_lines * col->n floats */
    float *all = __unsafe_forge_bidi_indexable(
        float *, px,
        width * (size_t)ctx->num_lines * col->n * sizeof(float));
    int32_t line, c;
    size_t off = 0, i;
    uint32_t k;
    (void)n;
    for (line = 0; line < ctx->num_lines; ++line) {
        for (c = 0; c < ctx->num_channels; ++c) {
            const int half = ctx->channels[c].pixel_type == EXR_PIXEL_HALF;
            const size_t count = jx_count(ctx, line, c);
            for (k = 0; k < col->n && col->ch[k] != c; ++k) {}
            if (k == col->n) {
                off += count * (half ? 2u : 4u);
                continue;
            }
            for (i = 0; i < count; ++i, off += half ? 2u : 4u) {
                float *at = all + ((size_t)line * width + i) * col->n + k;
                uint16_t h;
                uint32_t v;
                float f;
                if (pack) {
                    if (half) {
                        h = exr_rd_u16(block + off);
                        if ((h & 0x7c00u) == 0x7c00u) return 0;
                        exr_half_to_float(&h, &f, 1);
                    } else {
                        v = exr_rd_u32(block + off);
                        if ((v & 0x7f800000u) == 0x7f800000u) return 0;
                        memcpy(&f, &v, 4);
                    }
                    *at = f;
                } else {
                    f = *at;
                    if (half) {
                        /* the error must not carry a value to infinity */
                        if (f > 65504.0f) f = 65504.0f;
                        if (f < -65504.0f) f = -65504.0f;
                        exr_float_to_half(&f, &h, 1);
                        exr_wr_u16(block + off, h);
                    } else {
                        memcpy(&v, &f, 4);
                        exr_wr_u32(block + off, v);
                    }
                }
            }
        }
    }
    return 1;
}

/* Size the images of a block of `n` bytes and allocate them.
 * EXR_ERROR_UNSUPPORTED: this block is not coded (the encoder stores it raw). */
__unsafe static exr_result jx_alloc(const exr_codec_ctx *ctx, size_t n,
                                    uint32_t version, const jx_colour *col,
                                    jx_image *im) {
    int32_t c, line, nch = ctx->num_channels;
    size_t block = 0, padded = 0, total_bytes = 0, bytes, limit;
    size_t *planes;
    int k;
    im->px = NULL;
    im->planes = NULL;
    im->width = 0;
    im->version = version;
    for (k = 0; k < JX_GROUPS; ++k) im->rows[k] = im->offset[k] = 0;
    if (nch <= 0 || ctx->width <= 0 || ctx->num_lines <= 0)
        return EXR_ERROR_CORRUPT;
    if (exr_mul_ovf((size_t)nch, 3u * sizeof(size_t), &bytes))
        return EXR_ERROR_CORRUPT;
    im->planes = (size_t *)exr_malloc(exr_codec_alloc(ctx->alloc), bytes);
    if (!im->planes) return EXR_ERROR_OUT_OF_MEMORY;
    planes = __unsafe_forge_bidi_indexable(size_t *, im->planes, bytes);
    for (c = 0; c < nch; ++c) {
        const exr_channel *ch = &ctx->channels[c];
        size_t lines = 0, total = 0, add;
        if (ch->x_sampling <= 0 || ch->y_sampling <= 0) goto corrupt;
        for (line = 0; line < ctx->num_lines; ++line) {
            size_t count = jx_count(ctx, line, c);
            if (count > (size_t)ctx->width) goto corrupt;
            if (!count) continue;
            ++lines;
            if (exr_add_ovf(total, count, &total)) goto corrupt;
        }
        k = jx_group(version, ch->pixel_type);
        planes[3 * c] = im->rows[k];
        planes[3 * c + 1] = lines;
        planes[3 * c + 2] = 0;
        /* a lossy channel has no planes, only its share of the block */
        if (exr_mul_ovf(jx_is_colour(col, c) ? 0u : lines,
                        jx_planes(version, ch->pixel_type), &add) ||
            exr_add_ovf(im->rows[k], add, &im->rows[k]) ||
            exr_mul_ovf(total, ch->pixel_type == EXR_PIXEL_HALF ? 2u : 4u,
                        &add) ||
            exr_add_ovf(block, add, &block))
            goto corrupt;
    }
    if (block != n || block == 0) goto corrupt;
    im->width = (size_t)ctx->width;
    if (im->width > UINT32_MAX) goto corrupt;
    for (k = 0; k < JX_GROUPS; ++k) {
        if (exr_mul_ovf(im->rows[k], im->width, &bytes) ||
            exr_mul_ovf(bytes, jx_sample_size(k), &bytes) ||
            exr_add_ovf(padded, bytes, &padded))
            goto corrupt;
        im->offset[k] = total_bytes; /* each image 16-byte aligned */
        if (exr_add_ovf(bytes, 15u, &bytes) ||
            exr_add_ovf(total_bytes, bytes & ~(size_t)15u, &total_bytes))
            goto corrupt;
    }
    if (exr_mul_ovf(n, 4u, &limit) || exr_add_ovf(limit, JX_PAD_SLACK, &limit))
        limit = SIZE_MAX;
    if (padded > limit) { jx_free(exr_codec_alloc(ctx->alloc), im); return EXR_ERROR_UNSUPPORTED; }
    im->px = (uint8_t *)exr_malloc(exr_codec_alloc(ctx->alloc),
                                   total_bytes ? total_bytes : 16u);
    if (!im->px) { jx_free(exr_codec_alloc(ctx->alloc), im); return EXR_ERROR_OUT_OF_MEMORY; }
    return EXR_SUCCESS;
corrupt:
    jx_free(exr_codec_alloc(ctx->alloc), im);
    return EXR_ERROR_CORRUPT;
}

/* Byte offset in im->px of row `row` of image k. */
static size_t jx_row(const jx_image *im, int k, size_t row) {
    return im->offset[k] + row * im->width * jx_sample_size(k);
}

/* Copy between the packed block and the stacked planes. */
__unsafe static void jx_transform(const exr_codec_ctx *ctx, jx_image *im,
                                  const jx_colour *col, int pack,
                                  uint8_t *__counted_by(n) block, size_t n) {
    int32_t line, c;
    size_t off = 0, i;
    (void)n; /* bound only under Safe C; jx_alloc checked the total */
    for (line = 0; line < ctx->num_lines; ++line) {
        for (c = 0; c < ctx->num_channels; ++c) {
            const exr_channel *ch = &ctx->channels[c];
            const exr_pixel_type type = ch->pixel_type;
            const int k = jx_group(im->version, type);
            const unsigned drop =
                pack ? jx_drop(ctx->jxl_mantissa_bits, type) : 0u;
            size_t count = jx_count(ctx, line, c), row, lines;
            if (!count) continue;
            if (jx_is_colour(col, c)) {
                off += count * (type == EXR_PIXEL_HALF ? 2u : 4u);
                continue;
            }
            lines = im->planes[3 * c + 1];
            row = im->planes[3 * c] + im->planes[3 * c + 2]++;
            if (type == EXR_PIXEL_HALF) { /* uint16 or float16 image */
                uint16_t *out = __unsafe_forge_bidi_indexable(
                    uint16_t *, im->px + jx_row(im, k, row), im->width * 2u);
                for (i = 0; i < count; ++i, off += 2u) {
                    if (pack)
                        out[i] = (uint16_t)jx_round(exr_rd_u16(block + off),
                                                    drop, 0x8000u, 0x7c00u);
                    else
                        exr_wr_u16(block + off, out[i]);
                }
                if (pack)
                    for (i = count; i < im->width; ++i) out[i] = out[count - 1];
            } else if (k == EXR_JXL_FLOAT32) {
                uint32_t *out = __unsafe_forge_bidi_indexable(
                    uint32_t *, im->px + jx_row(im, k, row), im->width * 4u);
                for (i = 0; i < count; ++i, off += 4u) {
                    if (pack)
                        out[i] = jx_round(exr_rd_u32(block + off), drop,
                                          0x80000000u, 0x7f800000u);
                    else
                        exr_wr_u32(block + off, out[i]);
                }
                if (pack)
                    for (i = count; i < im->width; ++i) out[i] = out[count - 1];
            } else { /* 32 bits as a high and a low plane */
                uint16_t *hi = __unsafe_forge_bidi_indexable(
                    uint16_t *, im->px + jx_row(im, k, row), im->width * 2u);
                uint16_t *lo = __unsafe_forge_bidi_indexable(
                    uint16_t *, im->px + jx_row(im, k, row + lines), im->width * 2u);
                for (i = 0; i < count; ++i, off += 4u) {
                    if (pack) {
                        uint32_t v = exr_rd_u32(block + off);
                        if (type == EXR_PIXEL_FLOAT)
                            v = jx_round(v, drop, 0x80000000u, 0x7f800000u);
                        hi[i] = (uint16_t)(v >> 16);
                        lo[i] = (uint16_t)v;
                    } else {
                        exr_wr_u32(block + off,
                                   ((uint32_t)hi[i] << 16) | lo[i]);
                    }
                }
                if (pack)
                    for (i = count; i < im->width; ++i) {
                        hi[i] = hi[count - 1];
                        lo[i] = lo[count - 1];
                    }
            }
        }
    }
}

static size_t jx_rows_per_stream(size_t width) {
    size_t per = JX_STREAM_PIXELS / width;
    return per ? per : 1;
}

static exr_result jx_store(const exr_allocator *a,
                           const uint8_t *__counted_by(n) src, size_t n,
                           exr_out_buf *out) {
    uint8_t *_Owned _Nullable copy = exr_safec_malloc_u8(a, n ? n : 1);
    if (!copy) return out->status = EXR_ERROR_OUT_OF_MEMORY;
    for (size_t i = 0; i < n; ++i) copy[i] = src[i];
    (void)_Take(out->data);
    out->data = copy;
    out->size = n;
    return EXR_SUCCESS;
}

/* libjxl encoder effort (nanojpxl ignores it). Never use 1: in libjxl 0.11.1 that "fast lossless"
 * path writes out of bounds on incompressible 16-bit images about 256 wide or
 * narrower. 4 compresses better than 3 at twice the encode time. */
#define JX_EFFORT 4

/* The lossy stream of a block. UNSUPPORTED: these samples cannot be coded
 * lossy. */
__unsafe static exr_result jx_encode_colour(const exr_codec_ctx *ctx,
                                            const jx_colour *col,
                                            uint8_t *__counted_by(n) block,
                                            size_t n, exr_out_buf *stream) {
    size_t samples, bytes;
    float distance = ctx->jxl_distance;
    float *px;
    exr_result rc = EXR_ERROR_UNSUPPORTED;
    if (exr_mul_ovf((size_t)ctx->width, (size_t)ctx->num_lines, &samples) ||
        exr_mul_ovf(samples, col->n * sizeof(float), &bytes))
        return EXR_ERROR_CORRUPT;
    px = (float *)exr_malloc(exr_codec_alloc(ctx->alloc), bytes);
    if (!px) return EXR_ERROR_OUT_OF_MEMORY;
    if (distance < 0.01f) distance = 0.01f;
    if (distance > 15.0f) distance = 15.0f;
    if (jx_colour_copy(ctx, col, px, 1, block, n))
        rc = exr_jxl_encode_lossy(exr_codec_alloc(ctx->alloc), px, (uint32_t)ctx->width,
                                  (uint32_t)ctx->num_lines, col->n, distance,
                                  stream);
    exr_free(exr_codec_alloc(ctx->alloc), px);
    return rc;
}

__unsafe exr_result exr_jxl_compress(const exr_codec_ctx *ctx,
                                     const uint8_t *__counted_by(n) block,
                                     size_t n, exr_out_buf *out) {
    const exr_allocator *a = exr_codec_alloc(ctx->alloc);
    jx_image im;
    uint8_t *_Owned _Nullable chunk = NULL;
    size_t per, row, pos = JX_HEADER;
    const uint32_t version = exr_jxl_chunk_version();
    jx_colour col;
    exr_out_buf lossy = {0};
    exr_result rc;
    int k;

    out->size = 0;
    out->status = EXR_SUCCESS;
    if (!exr_jxl_has_encoder()) return out->status = EXR_ERROR_UNSUPPORTED;
    if (ctx->jxl_distance > 0.0f && !exr_jxl_has_lossy_encoder())
        return out->status = EXR_ERROR_UNSUPPORTED;
    if (n <= JX_HEADER) return jx_store(a, block, n, out);
    col.n = 0;
    if (ctx->jxl_distance > 0.0f) jx_pick_colour(ctx, &col);
    rc = jx_alloc(ctx, n, version, &col, &im);
    if (rc == EXR_ERROR_UNSUPPORTED) return jx_store(a, block, n, out);
    if (rc != EXR_SUCCESS) return out->status = rc;
    jx_transform(ctx, &im, &col, 1,
                 __unsafe_forge_bidi_indexable(uint8_t *, block, n),
                 n); /* block is only read when packing */
    if (col.n) {
        rc = jx_encode_colour(ctx, &col,
                              __unsafe_forge_bidi_indexable(uint8_t *, block,
                                                            n),
                              n, &lossy);
        if (rc == EXR_ERROR_UNSUPPORTED) { /* infinities or NaN: lossless */
            jx_free(a, &im);
            col.n = 0;
            rc = jx_alloc(ctx, n, version, &col, &im);
            if (rc == EXR_ERROR_UNSUPPORTED) return jx_store(a, block, n, out);
            if (rc != EXR_SUCCESS) return out->status = rc;
            jx_transform(ctx, &im, &col, 1,
                         __unsafe_forge_bidi_indexable(uint8_t *, block, n), n);
        } else if (rc != EXR_SUCCESS) {
            jx_free(a, &im);
            return out->status = rc;
        }
    }
    chunk = exr_safec_malloc_u8(a, n);
    if (!chunk) {
        exr_safec_free(a, _Take(lossy.data));
        jx_free(a, &im);
        return out->status = EXR_ERROR_OUT_OF_MEMORY;
    }
    exr_wr_u32(chunk, JX_MAGIC);
    exr_wr_u32(chunk + 4, version);
    if (col.n) {
        const size_t header = 20u + 4u * (size_t)col.n;
        uint32_t i;
        if (lossy.size > UINT32_MAX || n <= header + 8u ||
            lossy.size >= n - header - 8u) { /* not smaller than raw */
            exr_safec_free(a, _Take(lossy.data));
            jx_free(a, &im);
            exr_safec_free(a, chunk);
            return jx_store(a, block, n, out);
        }
        exr_wr_u32(chunk + 4, JX_LOSSY);
        exr_wr_u32(chunk + 8, version);
        exr_wr_u32(chunk + 12, col.n);
        for (i = 0; i < col.n; ++i)
            exr_wr_u32(chunk + 16 + 4u * i, (uint32_t)col.ch[i]);
        pos = 16u + 4u * (size_t)col.n;
        exr_wr_u32(chunk + pos, (uint32_t)lossy.size);
        pos += 4;
        memcpy(chunk + pos,
               __unsafe_forge_bidi_indexable(const uint8_t *, lossy.data,
                                             lossy.size),
               lossy.size);
        pos += lossy.size;
        exr_safec_free(a, _Take(lossy.data));
    }
    per = jx_rows_per_stream(im.width);
    for (k = 0; k < JX_GROUPS && rc == EXR_SUCCESS; ++k) {
        for (row = 0; row < im.rows[k]; row += per) {
            size_t rows = im.rows[k] - row < per ? im.rows[k] - row : per;
            exr_out_buf stream = {0};
            rc = exr_jxl_encode_image(
                a, k, __unsafe_forge_single(const void *,
                                               im.px + jx_row(&im, k, row)),
                (uint32_t)im.width, (uint32_t)rows, JX_EFFORT, &stream);
            if (rc == EXR_ERROR_UNSUPPORTED) { /* the encoder refuses it: raw */
                jx_free(a, &im);
                exr_safec_free(a, chunk);
                return jx_store(a, block, n, out);
            }
            if (rc != EXR_SUCCESS) break;
            if (stream.size > UINT32_MAX || n - pos <= 4u ||
                stream.size >= n - pos - 4u) { /* not smaller than raw */
                exr_safec_free(a, _Take(stream.data));
                jx_free(a, &im);
                exr_safec_free(a, chunk);
                return jx_store(a, block, n, out);
            }
            exr_wr_u32(chunk + pos, (uint32_t)stream.size);
            pos += 4;
            memcpy(chunk + pos,
                   __unsafe_forge_bidi_indexable(const uint8_t *, stream.data,
                                                 stream.size),
                   stream.size);
            pos += stream.size;
            exr_safec_free(a, _Take(stream.data));
        }
    }
    jx_free(a, &im);
    if (rc != EXR_SUCCESS) {
        exr_safec_free(a, chunk);
        return out->status = rc;
    }
    (void)_Take(out->data);
    out->data = chunk;
    out->size = pos;
    return EXR_SUCCESS;
}

/* Version 3's header and lossy stream, decoded into the block. */
__unsafe static exr_result jx_decode_colour(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size, jx_colour *col,
    uint32_t *body, size_t *pos) {
    size_t at, samples, bytes, lines = 0;
    uint32_t i, len;
    float *px;
    exr_result rc;
    int32_t line;

    if (src_size < 16u) return EXR_ERROR_CORRUPT;
    *body = exr_rd_u32(src + 8);
    col->n = exr_rd_u32(src + 12);
    if ((*body != 1u && *body != 2u) || (col->n != 1u && col->n != 3u))
        return EXR_ERROR_CORRUPT;
    at = 16u + 4u * (size_t)col->n;
    if (src_size < at + 4u) return EXR_ERROR_CORRUPT;
    for (i = 0; i < col->n; ++i) {
        const uint32_t c = exr_rd_u32(src + 16 + 4u * i);
        uint32_t j;
        if (ctx->num_channels <= 0 || c >= (uint32_t)ctx->num_channels ||
            !jx_may_be_colour(&ctx->channels[c]))
            return EXR_ERROR_CORRUPT;
        for (j = 0; j < i; ++j)
            if (col->ch[j] == (int32_t)c) return EXR_ERROR_CORRUPT;
        col->ch[i] = (int32_t)c;
    }
    len = exr_rd_u32(src + at);
    at += 4;
    if (len > src_size - at) return EXR_ERROR_CORRUPT;
    /* the block size must be what the geometry says before it is written */
    if (ctx->width <= 0 || ctx->num_lines <= 0) return EXR_ERROR_CORRUPT;
    for (line = 0; line < ctx->num_lines; ++line) {
        int32_t c;
        for (c = 0; c < ctx->num_channels; ++c) {
            const size_t count = jx_count(ctx, line, c);
            const size_t size =
                ctx->channels[c].pixel_type == EXR_PIXEL_HALF ? 2u : 4u;
            if (count > (size_t)ctx->width ||
                exr_mul_ovf(count, size, &bytes) ||
                exr_add_ovf(lines, bytes, &lines))
                return EXR_ERROR_CORRUPT;
        }
    }
    if (lines != dst_size) return EXR_ERROR_CORRUPT;
    if (exr_mul_ovf((size_t)ctx->width, (size_t)ctx->num_lines, &samples) ||
        exr_mul_ovf(samples, col->n * sizeof(float), &bytes))
        return EXR_ERROR_CORRUPT;
    px = (float *)exr_malloc(exr_codec_alloc(ctx->alloc), bytes);
    if (!px) return EXR_ERROR_OUT_OF_MEMORY;
    rc = exr_jxl_decode_lossy(exr_codec_alloc(ctx->alloc), src + at, len, px,
                              (uint32_t)ctx->width, (uint32_t)ctx->num_lines,
                              col->n);
    if (rc == EXR_SUCCESS)
        (void)jx_colour_copy(ctx, col, px, 0, dst, dst_size);
    exr_free(exr_codec_alloc(ctx->alloc), px);
    *pos = at + len;
    return rc;
}

__unsafe exr_result exr_jxl_decompress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size) {
    jx_image im;
    size_t per, row, pos = JX_HEADER;
    jx_colour col;
    uint32_t version;
    exr_result rc;
    int k;

    if (src_size < JX_HEADER || exr_rd_u32(src) != JX_MAGIC)
        return EXR_ERROR_CORRUPT;
    version = exr_rd_u32(src + 4);
    col.n = 0;
    if (version == JX_LOSSY) {
        rc = jx_decode_colour(ctx, src, src_size, dst, dst_size, &col,
                              &version, &pos);
        if (rc != EXR_SUCCESS) return rc;
    } else if (version != 1u && version != 2u) {
        return EXR_ERROR_CORRUPT;
    }
    rc = jx_alloc(ctx, dst_size, version, &col, &im);
    if (rc == EXR_ERROR_UNSUPPORTED) return EXR_ERROR_CORRUPT;
    if (rc != EXR_SUCCESS) return rc;
    per = jx_rows_per_stream(im.width);
    for (k = 0; k < JX_GROUPS && rc == EXR_SUCCESS; ++k) {
        for (row = 0; row < im.rows[k]; row += per) {
            size_t rows = im.rows[k] - row < per ? im.rows[k] - row : per;
            uint32_t len;
            if (src_size - pos < 4u) { rc = EXR_ERROR_CORRUPT; break; }
            len = exr_rd_u32(src + pos);
            pos += 4;
            if (len > src_size - pos) { rc = EXR_ERROR_CORRUPT; break; }
            rc = exr_jxl_decode_image(
                exr_codec_alloc(ctx->alloc), k, src + pos, len,
                __unsafe_forge_single(void *, im.px + jx_row(&im, k, row)),
                (uint32_t)im.width, (uint32_t)rows);
            if (rc != EXR_SUCCESS) break;
            pos += len;
        }
    }
    if (rc == EXR_SUCCESS && pos != src_size) rc = EXR_ERROR_CORRUPT;
    if (rc == EXR_SUCCESS) jx_transform(ctx, &im, &col, 0, dst, dst_size);
    jx_free(exr_codec_alloc(ctx->alloc), &im);
    return rc;
}
