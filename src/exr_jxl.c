/*
 * TinyEXR - lossless JPEG XL chunks (EXR_COMPRESSION_JXL, a TinyEXR extension).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Chunk payload (little-endian):
 *     u32 magic "TJXL", u32 version (1)
 *     then per stream: u32 length, a JPEG XL file (libjxl wraps 16-bit
 *     lossless in the ISO container; a bare codestream is also accepted)
 *
 * The streams together hold one 16-bit grayscale image as wide as the chunk.
 * Its rows are the channel planes, one after another in channel order: a HALF
 * channel is one plane, FLOAT and UINT are a high-half and a low-half plane.
 * Subsampled rows are padded with their last sample. The image is cut every
 * max(1, 2^22 / width) rows into separate streams; nothing about the geometry
 * is stored, as it follows from the header and the chunk position.
 *
 * A chunk that would not shrink is stored raw, like the other codecs.
 */

#include "exr_out_buf.h"
#include "exr_internal.h"
#include "exr_safec_helpers.h"

#define JX_MAGIC 0x4C584A54u /* "TJXL" */
#define JX_VERSION 1u
#define JX_HEADER 8u
#define JX_STREAM_PIXELS ((size_t)1 << 22)
/* Padding can inflate the image of a strongly subsampled chunk. Both sides
 * refuse more than this, so a small chunk cannot demand a huge buffer. */
#define JX_PAD_SLACK ((size_t)1 << 20)

typedef struct {
    uint16_t *_Owned _Nullable __unsafe_indexable px; /* width * rows */
    size_t *_Owned _Nullable __unsafe_indexable planes; /* per channel: first row,
                                                         row count, filled */
    size_t width, rows;
} jx_image;

/* Samples of channel `c` on block line `line`. */
__unsafe static size_t jx_count(const exr_codec_ctx *ctx, int32_t line,
                                int32_t c) {
    const exr_channel *ch = &ctx->channels[c];
    int nx;
    if (((ctx->y + line) % ch->y_sampling) != 0) return 0;
    nx = exr_num_samples(ctx->x, (int64_t)ctx->x + ctx->width - 1,
                         ch->x_sampling);
    return nx > 0 ? (size_t)nx : 0;
}

__unsafe static void jx_free(const exr_allocator *a, jx_image *im) {
    exr_free(a, _Take(im->px));
    exr_free(a, _Take(im->planes));
}

/* Size the stacked image for a block of `n` bytes and allocate it.
 * EXR_ERROR_UNSUPPORTED: this block is not coded (the encoder stores it raw). */
__unsafe static exr_result jx_alloc(const exr_codec_ctx *ctx, size_t n,
                                    jx_image *im) {
    int32_t c, line, nch = ctx->num_channels;
    size_t rows = 0, block = 0, pixels, bytes, limit;
    size_t *planes;
    im->px = NULL;
    im->planes = NULL;
    im->width = 0;
    im->rows = 0;
    if (nch <= 0 || ctx->width <= 0 || ctx->num_lines <= 0)
        return EXR_ERROR_CORRUPT;
    if (exr_mul_ovf((size_t)nch, 3u * sizeof(size_t), &bytes))
        return EXR_ERROR_CORRUPT;
    im->planes = (size_t *)exr_malloc(ctx->alloc, bytes);
    if (!im->planes) return EXR_ERROR_OUT_OF_MEMORY;
    planes = __unsafe_forge_bidi_indexable(size_t *, im->planes, bytes);
    for (c = 0; c < nch; ++c) {
        const exr_channel *ch = &ctx->channels[c];
        size_t halves = ch->pixel_type == EXR_PIXEL_HALF ? 1u : 2u;
        size_t lines = 0, total = 0, add;
        if (ch->x_sampling <= 0 || ch->y_sampling <= 0) goto corrupt;
        for (line = 0; line < ctx->num_lines; ++line) {
            size_t count = jx_count(ctx, line, c);
            if (count > (size_t)ctx->width) goto corrupt;
            if (!count) continue;
            ++lines;
            if (exr_add_ovf(total, count, &total)) goto corrupt;
        }
        planes[3 * c] = rows;
        planes[3 * c + 1] = lines;
        planes[3 * c + 2] = 0;
        if (exr_mul_ovf(lines, halves, &add) || exr_add_ovf(rows, add, &rows) ||
            exr_mul_ovf(total, 2u * halves, &add) ||
            exr_add_ovf(block, add, &block))
            goto corrupt;
    }
    if (block != n) goto corrupt;
    im->width = (size_t)ctx->width;
    im->rows = rows;
    if (exr_mul_ovf(rows, im->width, &pixels) ||
        exr_mul_ovf(pixels, 2u, &bytes) || pixels == 0 || im->width > UINT32_MAX)
        goto corrupt;
    if (exr_mul_ovf(n, 4u, &limit) || exr_add_ovf(limit, JX_PAD_SLACK, &limit))
        limit = SIZE_MAX;
    if (bytes > limit) { jx_free(ctx->alloc, im); return EXR_ERROR_UNSUPPORTED; }
    im->px = (uint16_t *)exr_malloc(ctx->alloc, bytes);
    if (!im->px) { jx_free(ctx->alloc, im); return EXR_ERROR_OUT_OF_MEMORY; }
    return EXR_SUCCESS;
corrupt:
    jx_free(ctx->alloc, im);
    return EXR_ERROR_CORRUPT;
}

/* Copy between the packed block and the stacked planes. */
__unsafe static void jx_transform(const exr_codec_ctx *ctx, jx_image *im,
                                  int pack, uint8_t *__counted_by(n) block,
                                  size_t n) {
    int32_t line, c;
    size_t off = 0, i;
    (void)n; /* bound only under Safe C; jx_alloc checked the total */
    for (line = 0; line < ctx->num_lines; ++line) {
        for (c = 0; c < ctx->num_channels; ++c) {
            const exr_channel *ch = &ctx->channels[c];
            int wide = ch->pixel_type != EXR_PIXEL_HALF;
            size_t count = jx_count(ctx, line, c), row, lines;
            uint16_t *hi, *lo;
            if (!count) continue;
            lines = im->planes[3 * c + 1];
            row = im->planes[3 * c] + im->planes[3 * c + 2]++;
            hi = __unsafe_forge_bidi_indexable(uint16_t *,
                                               im->px + row * im->width,
                                               im->width * 2u);
            lo = wide ? __unsafe_forge_bidi_indexable(
                            uint16_t *, im->px + (row + lines) * im->width,
                            im->width * 2u)
                      : hi;
            if (pack) {
                for (i = 0; i < count; ++i, off += wide ? 4u : 2u) {
                    if (wide) {
                        uint32_t v = exr_rd_u32(block + off);
                        hi[i] = (uint16_t)(v >> 16);
                        lo[i] = (uint16_t)v;
                    } else {
                        hi[i] = exr_rd_u16(block + off);
                    }
                }
                for (i = count; i < im->width; ++i) {
                    hi[i] = hi[count - 1];
                    if (wide) lo[i] = lo[count - 1];
                }
            } else {
                for (i = 0; i < count; ++i, off += wide ? 4u : 2u) {
                    if (wide)
                        exr_wr_u32(block + off,
                                   ((uint32_t)hi[i] << 16) | lo[i]);
                    else
                        exr_wr_u16(block + off, hi[i]);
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

__unsafe exr_result exr_jxl_compress(const exr_codec_ctx *ctx,
                                     const uint8_t *__counted_by(n) block,
                                     size_t n, exr_out_buf *out) {
    const exr_allocator *a = ctx->alloc;
    jx_image im;
    uint8_t *_Owned _Nullable chunk = NULL;
    size_t per, row, pos = JX_HEADER;
    exr_result rc;

    out->size = 0;
    out->status = EXR_SUCCESS;
    if (!exr_jxl_has_encoder()) return out->status = EXR_ERROR_UNSUPPORTED;
    if (n <= JX_HEADER) return jx_store(a, block, n, out);
    rc = jx_alloc(ctx, n, &im);
    if (rc == EXR_ERROR_UNSUPPORTED) return jx_store(a, block, n, out);
    if (rc != EXR_SUCCESS) return out->status = rc;
    jx_transform(ctx, &im, 1,
                 __unsafe_forge_bidi_indexable(uint8_t *, block, n),
                 n); /* block is only read when packing */
    chunk = exr_safec_malloc_u8(a, n);
    if (!chunk) { jx_free(a, &im); return out->status = EXR_ERROR_OUT_OF_MEMORY; }
    exr_wr_u32(chunk, JX_MAGIC);
    exr_wr_u32(chunk + 4, JX_VERSION);
    per = jx_rows_per_stream(im.width);
    for (row = 0; row < im.rows; row += per) {
        size_t rows = im.rows - row < per ? im.rows - row : per;
        exr_out_buf stream = {0};
        rc = exr_jxl_encode_gray16(a,
                                   __unsafe_forge_single(const uint16_t *,
                                                         im.px + row * im.width),
                                   (uint32_t)im.width, (uint32_t)rows,
                                   JX_EFFORT, &stream);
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

__unsafe exr_result exr_jxl_decompress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size) {
    jx_image im;
    size_t per, row, pos = JX_HEADER;
    exr_result rc;

    if (src_size < JX_HEADER || exr_rd_u32(src) != JX_MAGIC ||
        exr_rd_u32(src + 4) != JX_VERSION)
        return EXR_ERROR_CORRUPT;
    rc = jx_alloc(ctx, dst_size, &im);
    if (rc == EXR_ERROR_UNSUPPORTED) return EXR_ERROR_CORRUPT;
    if (rc != EXR_SUCCESS) return rc;
    per = jx_rows_per_stream(im.width);
    for (row = 0; row < im.rows; row += per) {
        size_t rows = im.rows - row < per ? im.rows - row : per;
        uint32_t len;
        if (src_size - pos < 4u) { rc = EXR_ERROR_CORRUPT; break; }
        len = exr_rd_u32(src + pos);
        pos += 4;
        if (len > src_size - pos) { rc = EXR_ERROR_CORRUPT; break; }
        rc = exr_jxl_decode_gray16(ctx->alloc, src + pos, len,
                                   __unsafe_forge_single(uint16_t *,
                                                         im.px + row * im.width),
                                   (uint32_t)im.width,
                                   (uint32_t)rows);
        if (rc != EXR_SUCCESS) break;
        pos += len;
    }
    if (rc == EXR_SUCCESS && pos != src_size) rc = EXR_ERROR_CORRUPT;
    if (rc == EXR_SUCCESS) jx_transform(ctx, &im, 0, dst, dst_size);
    jx_free(ctx->alloc, &im);
    return rc;
}
