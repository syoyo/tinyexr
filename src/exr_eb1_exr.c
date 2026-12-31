/*
 * exr_eb1_exr — EXR chunk adapter for the portable exr_eb1 C11 codec.
 *
 * Applies exr_eb1 per channel on canonical EXR blocks. v1 policy:
 *   - lossy applies only to EXR_PIXEL_FLOAT channels with x_sampling==1 &&
 *     y_sampling==1; any other channel type/sampling → WHOLE-BLOCK STORE-RAW.
 *   - whole-block store-raw-if-bigger (output == raw n bytes; src==dst→memcpy).
 *   - mode: EXR_EB1_REVERSIBLE (default, epsilon<=0) or EXR_EB1_ABS
 *     (epsilon>0, per ctx->eb1_epsilon, per-channel guaranteed bound).
 *   - NOT valid for deep data (caller must reject; deep path untouched).
 *
 * Canonical EXR block layout (little-endian): per scanline, per channel,
 * `nx` samples * pixel_size, channels in ctx->channels order. We only operate
 * on the all-FLOAT sx=sy=1 case; raw passthrough otherwise.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "exr_internal.h"
#include "exr_out_buf.h"
#include "exr_eb1.h"

#include <string.h>

#ifndef EXR_NO_EB1

#define EB1X_MAGIC 0x00314258u /* 'XB1\0' LE */
#define EB1X_MAGIC_Z 0x5a423158u /* 'XB1Z' LE: zstd-tail-wrapped XB1 */
#define EB1X_VER 1u
#define EB1X_HDR 20u

/* little-endian float32 I/O (no UB; canonical EXR is LE) */
static float rd_f32le(const uint8_t *p) {
    unsigned u = (unsigned)p[0] | ((unsigned)p[1] << 8) |
                 ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
    float f; memcpy(&f, &u, 4); return f;
}
static float eb1x_bits_to_f32(unsigned u) { float f; memcpy(&f, &u, 4); return f; }
static void wr_f32le(uint8_t *p, float f) {
    unsigned u; memcpy(&u, &f, 4);
    p[0] = (uint8_t)(u & 0xFF); p[1] = (uint8_t)((u >> 8) & 0xFF);
    p[2] = (uint8_t)((u >> 16) & 0xFF); p[3] = (uint8_t)((u >> 24) & 0xFF);
}
static unsigned rd_u32le(const uint8_t *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) |
           ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}
static void wr_u32le(uint8_t *p, unsigned v) {
    p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF); p[3] = (uint8_t)((v >> 24) & 0xFF);
}
static void wr_u16le(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)((v >> 8) & 0xFF); }
static unsigned rd_u16le(const uint8_t *p) { return (unsigned)p[0] | ((unsigned)p[1] << 8); }

static int eb1x_eligible(const exr_codec_ctx *ctx) {
    int32_t c;
    if (ctx->num_channels <= 0 || ctx->width <= 0 || ctx->num_lines <= 0) return 0;
    for (c = 0; c < ctx->num_channels; ++c) {
        const exr_channel *ch = &ctx->channels[c];
        if (ch->pixel_type != EXR_PIXEL_FLOAT) return 0;
        if (ch->x_sampling != 1 || ch->y_sampling != 1) return 0;
    }
    return 1;
}

static exr_result raw_copy(const exr_allocator *a, const uint8_t *src, size_t n,
                           uint8_t **out_data, size_t *out_size) {
    uint8_t *o = (uint8_t *)exr_malloc(a, n ? n : 1);
    if (!o) return EXR_ERROR_OUT_OF_MEMORY;
    if (n) memcpy(o, src, n);
    *out_data = o; *out_size = n; return EXR_SUCCESS;
}


#ifndef EXR_NO_EB1
exr_eb1_result exr_eb1_stream_info(const unsigned char *stream, size_t len,
                                   size_t *nx_out, size_t *ny_out,
                                   int *mode_out, float *eps_out,
                                   float *maxerr_out) {
    unsigned magic;
    if (!stream || len < EB1X_HDR) return EXR_EB1_ERR_ARG;
    magic = rd_u32le(stream);
#if !defined(EXR_NO_ZSTD) && !defined(EXR_FREESTANDING)
    if (magic == EB1X_MAGIC_Z) {
        size_t inner_len, zstd_len; uint8_t *un; exr_eb1_result rc;
        if (len < 12u) return EXR_EB1_ERR_CORRUPT;
        inner_len = rd_u32le(stream + 4u); zstd_len = rd_u32le(stream + 8u);
        if (inner_len < EB1X_HDR || zstd_len > len - 12u) return EXR_EB1_ERR_CORRUPT;
        un = (uint8_t *)exr_malloc(exr_default_allocator(), inner_len);
        if (!un) return EXR_EB1_ERR_OVERFLOW;
        if (exr_zstd_decompress(exr_default_allocator(), stream + 12u, zstd_len,
                                un, inner_len) != EXR_SUCCESS) {
            exr_free(exr_default_allocator(), un);
            return EXR_EB1_ERR_CORRUPT;
        }
        rc = exr_eb1_stream_info(un, inner_len, nx_out, ny_out, mode_out,
                                 eps_out, maxerr_out);
        exr_free(exr_default_allocator(), un);
        return rc;
    }
#endif
    if (magic != EB1X_MAGIC) return EXR_EB1_ERR_CORRUPT;
    if (stream[4] != EB1X_VER) return EXR_EB1_ERR_CORRUPT;
    if (nx_out) *nx_out = rd_u32le(stream + 8u);
    if (ny_out) *ny_out = rd_u32le(stream + 12u);
    if (mode_out) *mode_out = (int)stream[5];  /* 0 REVERSIBLE, 1 ABS, 2 REL */
    /* eps is an EXR header attribute (`eb1_epsilon`), not in the XB1 chunk. */
    if (eps_out) *eps_out = 0.0f;
    if (maxerr_out) *maxerr_out = eb1x_bits_to_f32(rd_u32le(stream + 16u)); /* reserved word */
    return EXR_EB1_OK;
}
#endif

/* ---------------- compress ---------------------------------------- */

exr_result exr_eb1_compress_block(const exr_codec_ctx *ctx, const uint8_t *block,
                                  size_t n, uint8_t **out_data, size_t *out_size) {
#ifdef EXR_EB1_DECODE_ONLY
    (void)ctx; (void)block; (void)n; (void)out_data; (void)out_size;
    return EXR_ERROR_UNSUPPORTED;
#else
    const exr_allocator *a;
    size_t num_lines, width, nch, plane, line_stride, total_chan_bytes, raw4;
    size_t total = 0, cap;
    int32_t c;
    int mode;
    float eps;
    uint8_t *out = NULL, *w;
    float *inplane = NULL, *rec = NULL;
    uint8_t *ebuf = NULL;
    float chunk_maxerr = 0.0f;
    size_t ebuf_cap;
    exr_result rc = EXR_ERROR_UNSUPPORTED;

    if (!ctx || !block || !out_data || !out_size) return EXR_ERROR_INVALID_ARGUMENT;
    *out_data = NULL; *out_size = 0;
    a = ctx->alloc;

    if (!eb1x_eligible(ctx)) return raw_copy(a, block, n, out_data, out_size);

    num_lines = (size_t)ctx->num_lines;
    width = (size_t)ctx->width;
    nch = (size_t)ctx->num_channels;
    /* overflow checks */
    if (width && num_lines > ((size_t)-1) / width) return raw_copy(a, block, n, out_data, out_size);
    plane = width * num_lines;
    if (nch && plane > ((size_t)-1) / nch) return raw_copy(a, block, n, out_data, out_size);
    if (plane > ((size_t)-1) / 4u) return raw_copy(a, block, n, out_data, out_size);
    line_stride = nch * width * 4u;
    if (num_lines && line_stride > ((size_t)-1) / num_lines) return raw_copy(a, block, n, out_data, out_size);
    total_chan_bytes = line_stride * num_lines;         /* == n */
    raw4 = plane * 4u;                                  /* per-channel raw bytes */
    if (n != total_chan_bytes) return raw_copy(a, block, n, out_data, out_size); /* safety */

    /* capacity for output wrapper: hdr + per-channel(4 + eb1 bound) + raw fallback */
    ebuf_cap = exr_eb1_bound_f32(plane);
    if (ebuf_cap == (size_t)-1) return raw_copy(a, block, n, out_data, out_size);
    cap = EB1X_HDR + nch * (4u + ebuf_cap);
    if (cap < EB1X_HDR || cap < n) cap = (cap < n ? n : cap) + 64u;

    out = (uint8_t *)exr_malloc(a, cap ? cap : 1);
    inplane = (float *)exr_malloc(a, raw4 ? raw4 : 1);
    rec = (float *)exr_malloc(a, raw4 ? raw4 : 1);
    ebuf = (uint8_t *)exr_malloc(a, ebuf_cap ? ebuf_cap : 1);
    if (!out || !inplane || !rec || !ebuf) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }

    eps = ctx->eb1_epsilon;
    mode = EXR_EB1_REVERSIBLE;
    if (eps > 0.0f && (ctx->eb1_mode == EXR_EB1_ABS || ctx->eb1_mode == EXR_EB1_REL))
        mode = ctx->eb1_mode;

    w = out;
    wr_u32le(w, EB1X_MAGIC); w += 4;
    *w++ = (uint8_t)EB1X_VER; *w++ = (uint8_t)mode; wr_u16le(w, (unsigned)nch); w += 2;
    wr_u32le(w, (unsigned)width); w += 4;
    wr_u32le(w, (unsigned)num_lines); w += 4;
    wr_u32le(w, 0); w += 4; /* reserved */

    for (c = 0; c < (int32_t)nch; ++c) {
        size_t k, line;
        size_t clen = 0;
        uint8_t *clenp = w; w += 4; /* patch */
        /* extract channel c plane (sx=sy=1 FLOAT, canonical LE) */
        for (line = 0; line < num_lines; ++line) {
            const uint8_t *src = block + line * line_stride + (size_t)c * width * 4u;
            for (k = 0; k < width; ++k) inplane[line * width + k] = rd_f32le(src + k * 4u);
        }
        {
            float cerr = 0.0f;
        if (exr_eb1_compress_f32_ex(inplane, width, num_lines, (exr_eb1_mode)mode,
                                 eps, ebuf, ebuf_cap, &clen, rec, &cerr) != EXR_EB1_OK) {
            rc = EXR_ERROR_CORRUPT; goto done;
        }
        if (cerr > chunk_maxerr) chunk_maxerr = cerr;
        }
        if (clen > cap || (size_t)(w - out) + clen > cap) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
        memcpy(w, ebuf, clen); w += clen;
        wr_u32le(clenp, (unsigned)clen);
    }

    /* per-chunk maxerr_achieved in reserved header word (bits of float) */
    {
        unsigned mb = 0; memcpy(&mb, &chunk_maxerr, 4); wr_u32le(out + 16u, mb);
    }
    total = (size_t)(w - out);
#if !defined(EXR_NO_ZSTD) && !defined(EXR_ZSTD_DECODE_ONLY) && !defined(EXR_NO_EB1_ZSTD)
    /* optional zstd second-stage on the whole eb1 stream; pick smallest. */
    {
        exr_out_buf zb = {0};
        exr_result zrc = exr_zstd_compress(a, out, total, &zb);
        size_t zlen = zb.size;
        if (EXR_OK(zrc) && zb.data && zlen + 12u < total && total + 12u < n) {
            /* XB1Z + inner_len + zstd_len + zstd(XB1...) */
            uint8_t *o = (uint8_t *)exr_malloc(a, zlen + 12u);
            if (o) {
                wr_u32le(o, EB1X_MAGIC_Z);
                wr_u32le(o + 4u, (unsigned)total);   /* inner XB1 len */
                wr_u32le(o + 8u, (unsigned)zlen);    /* zstd len */
                memcpy(o + 12u, zb.data, zlen);
                exr_free(a, out); out = o; total = zlen + 12u;
            }
        }
        exr_free(a, zb.data);
    }
#endif
    /* store-raw-if-bigger */
    if (total >= n) { rc = raw_copy(a, block, n, out_data, out_size); goto done; }

    *out_data = out; *out_size = total; out = NULL; rc = EXR_SUCCESS;

done:
    exr_free(a, out); exr_free(a, inplane); exr_free(a, rec); exr_free(a, ebuf);
    return rc;
#endif
}

/* ---------------- decompress -------------------------------------- */

exr_result exr_eb1_decompress_block(const exr_codec_ctx *ctx, const uint8_t *src,
                                    size_t src_size, uint8_t *dst, size_t dst_size) {
    const exr_allocator *a;
    size_t num_lines, width, nch, plane, line_stride, raw4;
    size_t off = EB1X_HDR, total_need;
    unsigned nch_hdr;
    int32_t c;
    float *outplane = NULL, *rec = NULL;
    exr_result rc = EXR_ERROR_CORRUPT;

    if (!ctx || !src || !dst) return EXR_ERROR_INVALID_ARGUMENT;
    a = ctx->alloc;
    if (src_size < EB1X_HDR) return EXR_ERROR_CORRUPT;
    /* raw passthrough handled by caller (src_size==dst_size→memcpy); defensive */
    if (src_size == dst_size) { if (dst_size) memcpy(dst, src, dst_size); return EXR_SUCCESS; }

#if !defined(EXR_NO_ZSTD) && !defined(EXR_FREESTANDING)
    /* zstd-tail-wrapped XB1 (XB1Z + inner_len + zstd_len + zstd): inflate + recurse. */
    if (rd_u32le(src) == EB1X_MAGIC_Z) {
        size_t inner_len, zstd_len; uint8_t *un; exr_result rc; const exr_allocator *a = ctx->alloc;
        if (src_size < 12u) return EXR_ERROR_CORRUPT;
        inner_len = rd_u32le(src + 4u); zstd_len = rd_u32le(src + 8u);
        if (inner_len > (size_t)-1 || zstd_len > src_size - 12u) return EXR_ERROR_CORRUPT;
        if (12u + zstd_len > src_size) return EXR_ERROR_CORRUPT;
        un = (uint8_t *)exr_malloc(a, inner_len ? inner_len : 1);
        if (!un) return EXR_ERROR_OUT_OF_MEMORY;
        if (exr_zstd_decompress(a, src + 12u, zstd_len, un, inner_len) != EXR_SUCCESS) { exr_free(a, un); return EXR_ERROR_CORRUPT; }
        rc = exr_eb1_decompress_block(ctx, un, inner_len, dst, dst_size);
        exr_free(a, un);
        return rc;
    }
#endif

    if (rd_u32le(src) != EB1X_MAGIC || src[4] != EB1X_VER) return EXR_ERROR_CORRUPT;
    nch_hdr = rd_u16le(src + 6);
    width = rd_u32le(src + 8);
    num_lines = rd_u32le(src + 12);
    /* rd src+16 reserved */
    if (nch_hdr == 0 || width == 0 || num_lines == 0) return EXR_ERROR_CORRUPT;
    if ((size_t)nch_hdr != (size_t)ctx->num_channels) return EXR_ERROR_CORRUPT;
    if (width != (size_t)ctx->width || num_lines != (size_t)ctx->num_lines) return EXR_ERROR_CORRUPT;
    if (!eb1x_eligible(ctx)) return EXR_ERROR_CORRUPT;

    nch = nch_hdr;
    if (width && num_lines > ((size_t)-1) / width) return EXR_ERROR_CORRUPT;
    plane = width * num_lines;
    if (nch && plane > ((size_t)-1) / nch) return EXR_ERROR_CORRUPT;
    if (plane > ((size_t)-1) / 4u) return EXR_ERROR_CORRUPT;
    line_stride = nch * width * 4u;
    if (num_lines && line_stride > ((size_t)-1) / num_lines) return EXR_ERROR_CORRUPT;
    total_need = line_stride * num_lines;
    if (total_need != dst_size) return EXR_ERROR_CORRUPT;
    raw4 = plane * 4u;

    outplane = (float *)exr_malloc(a, raw4 ? raw4 : 1);
    rec = (float *)exr_malloc(a, raw4 ? raw4 : 1);
    if (!outplane || !rec) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }

    for (c = 0; c < (int32_t)nch; ++c) {
        size_t clen, k, line;
        if (off + 4u > src_size) { rc = EXR_ERROR_CORRUPT; goto done; }
        clen = rd_u32le(src + off); off += 4u;
        if (clen > src_size || off + clen > src_size) { rc = EXR_ERROR_CORRUPT; goto done; }
        if (exr_eb1_decompress_f32(src + off, clen, outplane, plane, NULL, NULL, rec) != EXR_EB1_OK) {
            rc = EXR_ERROR_CORRUPT; goto done;
        }
        off += clen;
        /* re-interleave canonical LE */
        for (line = 0; line < num_lines; ++line) {
            uint8_t *d = dst + line * line_stride + (size_t)c * width * 4u;
            for (k = 0; k < width; ++k) wr_f32le(d + k * 4u, outplane[line * width + k]);
        }
    }
    rc = EXR_SUCCESS;

done:
    exr_free(a, outplane); exr_free(a, rec);
    return rc;
}

/* Public-to-codec entry points (exr_codec.c dispatch). */
exr_result exr_eb1_compress(const exr_codec_ctx *ctx,
                            const uint8_t *__counted_by(n) block, size_t n,
                            exr_out_buf *out) {
    uint8_t *d = NULL;
    size_t sz = 0;
    exr_result rc;
    if (!out) return EXR_ERROR_INVALID_ARGUMENT;
    out->size = 0;
    out->status = EXR_SUCCESS;
    rc = exr_eb1_compress_block(ctx, block, n, &d, &sz);
    if (rc == EXR_SUCCESS) {
        out->data = d;
        out->size = sz;
    } else {
        if (d) exr_free(ctx ? ctx->alloc : NULL, d);
        out->status = rc;
    }
    return rc;
}

exr_result exr_eb1_decompress(const exr_codec_ctx *ctx,
                              const uint8_t *__counted_by(src_size) src,
                              size_t src_size,
                              uint8_t *__counted_by(dst_size) dst,
                              size_t dst_size) {
    return exr_eb1_decompress_block(ctx, src, src_size, dst, dst_size);
}

#endif /* EXR_NO_EB1 */
