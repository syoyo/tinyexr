/*
 * nanojpxl - EXR chunk layer: stack the channel planes of a block into images
 * and back. Same layout as TinyEXR's src/exr_jxl.c.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_exr.h"
#include "nanojpxl_internal.h"

#define MAGIC 0x4C584A54u /* "TJXL" */
#define VERSION 2u
#define GROUPS 3
#define HEADER 8u
#define STREAM_PIXELS ((size_t)1 << 22)
/* Padding can inflate a strongly subsampled chunk; refuse more than this, so
 * a small chunk cannot demand a huge buffer. */
#define PAD_SLACK ((size_t)1 << 20)

typedef struct {
    size_t width, per; /* per: rows per stream */
    size_t rows[GROUPS];   /* of each image */
    size_t offset[GROUPS]; /* of each image in the buffer, in bytes */
    size_t image;          /* bytes of the buffer */
} geometry;

#define ALIGN16(n) (((n) + 15u) & ~(size_t)15u)

/* Where a channel goes in a chunk of the given version: which image, in how
 * many 16-bit planes (FLOAT in version 2 is one plane of floats). */
static int group_of(uint32_t version, int type) {
    return version == 1u ? 0 : type;
}
static size_t planes_of(uint32_t version, int type) {
    if (type == NANOJPXL_EXR_UINT) return 2u;
    return version == 1u && type == NANOJPXL_EXR_FLOAT ? 2u : 1u;
}
/* Bytes per image sample. */
static size_t sample_size(uint32_t version, int group) {
    return version != 1u && group == NANOJPXL_EXR_FLOAT ? 4u : 2u;
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
           (uint32_t)p[3] << 24;
}
static void wr16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void wr32(uint8_t *p, uint32_t v) {
    wr16(p, v);
    wr16(p + 2, v >> 16);
}

static int64_t floor_div(int64_t a, int64_t b) {
    int64_t q = a / b;
    return a % b < 0 ? q - 1 : q;
}

/* Samples of channel c on block line `line`. */
static size_t line_samples(const nanojpxl_exr_block *b, int32_t line,
                           int32_t c) {
    const nanojpxl_exr_channel *ch = &b->channels[c];
    const int64_t y = (int64_t)b->y + line;
    const int64_t x1 = (int64_t)b->x + b->width - 1;
    int64_t n;
    if (y % ch->y_sampling != 0) return 0;
    n = floor_div(x1, ch->x_sampling) -
        floor_div((int64_t)b->x - 1, ch->x_sampling);
    return n > 0 ? (size_t)n : 0;
}

static size_t channel_lines(const nanojpxl_exr_block *b, int32_t c,
                            size_t *total) {
    int32_t line;
    size_t lines = 0;
    *total = 0;
    for (line = 0; line < b->num_lines; ++line) {
        const size_t n = line_samples(b, line, c);
        if (!n) continue;
        ++lines;
        *total += n; /* at most width * num_lines, checked by measure() */
    }
    return lines;
}

/* The images of a block of n bytes. UNSUPPORTED: not coded. */
static nanojpxl_result measure(const nanojpxl_exr_block *b, size_t n,
                               uint32_t version, geometry *g) {
    int32_t c;
    int k;
    size_t block = 0, area, bytes, limit, padded = 0;
    if (!b || !b->channels || b->num_channels <= 0 || b->width <= 0 ||
        b->num_lines <= 0 || b->mantissa_bits < 0)
        return NANOJPXL_ERROR_INVALID_ARGUMENT;
    if (!nj_size_mul((size_t)b->width, (size_t)b->num_lines, &area) ||
        area > SIZE_MAX / 8)
        return NANOJPXL_ERROR_INVALID_ARGUMENT;
    for (k = 0; k < GROUPS; ++k) g->rows[k] = 0;
    for (c = 0; c < b->num_channels; ++c) {
        const nanojpxl_exr_channel *ch = &b->channels[c];
        size_t lines, total, add;
        if (ch->type < NANOJPXL_EXR_UINT || ch->type > NANOJPXL_EXR_FLOAT ||
            ch->x_sampling <= 0 || ch->y_sampling <= 0)
            return NANOJPXL_ERROR_INVALID_ARGUMENT;
        lines = channel_lines(b, c, &total);
        if (total > area) return NANOJPXL_ERROR_INVALID_ARGUMENT;
        add = lines * planes_of(version, ch->type);
        k = group_of(version, ch->type);
        if (g->rows[k] > SIZE_MAX - add)
            return NANOJPXL_ERROR_INVALID_ARGUMENT;
        g->rows[k] += add;
        add = total * (ch->type == NANOJPXL_EXR_HALF ? 2u : 4u);
        if (block > SIZE_MAX - add) return NANOJPXL_ERROR_INVALID_ARGUMENT;
        block += add;
    }
    if (block != n || n == 0) return NANOJPXL_ERROR_INVALID_ARGUMENT;
    g->width = (size_t)b->width;
    g->per = STREAM_PIXELS / g->width ? STREAM_PIXELS / g->width : 1u;
    g->image = 0;
    for (k = 0; k < GROUPS; ++k) {
        if (!nj_size_mul(g->rows[k], g->width, &area) ||
            !nj_size_mul(area, sample_size(version, k), &bytes) ||
            bytes > SIZE_MAX / 4)
            return NANOJPXL_ERROR_INVALID_ARGUMENT;
        padded += bytes;
        g->offset[k] = g->image;
        g->image += ALIGN16(bytes);
    }
    limit = n > (SIZE_MAX - PAD_SLACK) / 4 ? SIZE_MAX : n * 4 + PAD_SLACK;
    return padded > limit ? NANOJPXL_ERROR_UNSUPPORTED : NANOJPXL_OK;
}

typedef struct {
    size_t first, lines, filled;
} plane;

typedef struct {
    uint8_t *image;
    plane *planes;
    uint8_t *rest;
    size_t rest_size;
} layout;

/* Carve the images and the plane table out of the workspace. */
static nanojpxl_result carve(const nanojpxl_exr_block *b, const geometry *g,
                             uint32_t version, void *workspace,
                             size_t workspace_size, layout *l) {
    const size_t misalign = (size_t)(-(uintptr_t)workspace & 15u);
    const size_t table = ALIGN16((size_t)b->num_channels * sizeof(plane));
    uint8_t *p = (uint8_t *)workspace + misalign;
    size_t rows[GROUPS] = {0, 0, 0}, total;
    int32_t c;
    if (workspace_size < misalign || workspace_size - misalign < table ||
        workspace_size - misalign - table < g->image)
        return NANOJPXL_ERROR_WORKSPACE;
    l->planes = (plane *)(void *)p;
    l->image = p + table;
    l->rest = p + table + g->image;
    l->rest_size = workspace_size - misalign - table - g->image;
    for (c = 0; c < b->num_channels; ++c) {
        const size_t lines = channel_lines(b, c, &total);
        const int type = b->channels[c].type;
        const int k = group_of(version, type);
        l->planes[c].first = rows[k];
        l->planes[c].lines = lines;
        l->planes[c].filled = 0;
        rows[k] += lines * planes_of(version, type);
    }
    return NANOJPXL_OK;
}

/* Round a HALF or FLOAT bit pattern to a multiple of 1 << drop. */
static uint32_t quantise(uint32_t v, unsigned drop, uint32_t sign,
                         uint32_t inf) {
    const uint32_t mag = v & ~sign, mask = (1u << drop) - 1u;
    uint32_t r;
    if (mag >= inf) return v; /* infinity or NaN */
    r = (mag + (1u << (drop - 1u))) & ~mask;
    if (r >= inf) r = mag & ~mask;
    return (v & sign) | r;
}

/* Low bits of a sample to clear; 0 for none. */
static unsigned dropped_bits(const nanojpxl_exr_block *b, int type) {
    const int mantissa = type == NANOJPXL_EXR_HALF    ? 10
                         : type == NANOJPXL_EXR_FLOAT ? 23
                                                      : 0;
    if (b->mantissa_bits <= 0 || b->mantissa_bits >= mantissa) return 0;
    return (unsigned)(mantissa - b->mantissa_bits);
}

/* Copy between the packed block and the stacked planes. */
static void transform(const nanojpxl_exr_block *b, const geometry *g,
                      const layout *l, uint32_t version, const uint8_t *src,
                      uint8_t *dst) {
    int32_t line, c;
    size_t off = 0, i;
    for (line = 0; line < b->num_lines; ++line) {
        for (c = 0; c < b->num_channels; ++c) {
            const int type = b->channels[c].type;
            const int k = group_of(version, type);
            const size_t count = line_samples(b, line, c);
            const size_t step = type == NANOJPXL_EXR_HALF ? 2u : 4u;
            plane *p = &l->planes[c];
            uint8_t *image = l->image + g->offset[k];
            unsigned drop;
            size_t row;
            if (!count) continue;
            row = p->first + p->filled++;
            drop = src ? dropped_bits(b, type) : 0;
            if (type == NANOJPXL_EXR_HALF) {
                uint16_t *out = (uint16_t *)(void *)image + row * g->width;
                for (i = 0; i < count; ++i, off += step) {
                    if (src) {
                        uint32_t v = (uint32_t)(src[off] | src[off + 1] << 8);
                        if (drop) v = quantise(v, drop, 0x8000u, 0x7c00u);
                        out[i] = (uint16_t)v;
                    } else {
                        wr16(dst + off, out[i]);
                    }
                }
                if (src)
                    for (i = count; i < g->width; ++i) out[i] = out[count - 1];
            } else if (sample_size(version, k) == 4u) { /* float32 image */
                uint8_t *out = image + row * g->width * 4u;
                for (i = 0; i < count; ++i, off += step) {
                    uint32_t v;
                    if (src) {
                        v = rd32(src + off);
                        if (drop)
                            v = quantise(v, drop, 0x80000000u, 0x7f800000u);
                        nj_memcpy(out + i * 4u, &v, 4);
                    } else {
                        nj_memcpy(&v, out + i * 4u, 4);
                        wr32(dst + off, v);
                    }
                }
                if (src)
                    for (i = count; i < g->width; ++i)
                        nj_memcpy(out + i * 4u, out + (count - 1) * 4u, 4);
            } else { /* 32 bits as a high and a low plane */
                uint16_t *hi = (uint16_t *)(void *)image + row * g->width;
                uint16_t *lo = hi + p->lines * g->width;
                for (i = 0; i < count; ++i, off += step) {
                    if (src) {
                        uint32_t v = rd32(src + off);
                        if (drop)
                            v = quantise(v, drop, 0x80000000u, 0x7f800000u);
                        hi[i] = (uint16_t)(v >> 16);
                        lo[i] = (uint16_t)v;
                    } else {
                        wr32(dst + off, (uint32_t)hi[i] << 16 | lo[i]);
                    }
                }
                if (src)
                    for (i = count; i < g->width; ++i) {
                        hi[i] = hi[count - 1];
                        lo[i] = lo[count - 1];
                    }
            }
        }
    }
}

size_t nanojpxl_exr_workspace_size(const nanojpxl_exr_block *b, size_t n) {
    geometry g;
    size_t table, image = 0, decode, rows = 0;
    uint32_t version;
    int k;
    for (version = 1; version <= VERSION; ++version) { /* either can be read */
        if (measure(b, n, version, &g) != NANOJPXL_OK) return 0;
        if (g.image > image) image = g.image;
        for (k = 0; k < GROUPS; ++k)
            if (g.rows[k] > rows) rows = g.rows[k];
    }
    if (rows > g.per) rows = g.per;
    table = ALIGN16((size_t)b->num_channels * sizeof(plane));
    decode = nanojpxl_decode_workspace_size((uint32_t)g.width, (uint32_t)rows);
    if (!decode || image > SIZE_MAX - decode - table - 16) return 0;
    return 16 + table + image + decode;
}

/* One stream holding rows `row...` of image k. */
static nanojpxl_result encode_stream(const geometry *g, const layout *l, int k,
                                     size_t row, size_t rows, uint8_t *dst,
                                     size_t capacity, size_t *len) {
    const uint8_t *at = l->image + g->offset[k] +
                        row * g->width * sample_size(VERSION, k);
    const uint32_t w = (uint32_t)g->width, h = (uint32_t)rows;
    switch (k) {
        case NANOJPXL_EXR_HALF:
            return nanojpxl_encode_float16(
                dst, capacity, len, (const uint16_t *)(const void *)at, w, h,
                g->width);
        case NANOJPXL_EXR_FLOAT:
            return nanojpxl_encode_float32(dst, capacity, len,
                                           (const float *)(const void *)at, w,
                                           h, g->width);
        default:
            return nanojpxl_encode_gray16(dst, capacity, len,
                                          (const uint16_t *)(const void *)at, w,
                                          h, g->width);
    }
}

static nanojpxl_result decode_stream(const geometry *g, const layout *l,
                                     uint32_t version, int k, size_t row,
                                     size_t rows, const uint8_t *src,
                                     size_t len) {
    uint8_t *at = l->image + g->offset[k] +
                  row * g->width * sample_size(version, k);
    const uint32_t w = (uint32_t)g->width, h = (uint32_t)rows;
    if (version != 1u && k == NANOJPXL_EXR_HALF)
        return nanojpxl_decode_float16((uint16_t *)(void *)at, w, h, g->width,
                                       src, len, l->rest, l->rest_size);
    if (version != 1u && k == NANOJPXL_EXR_FLOAT)
        return nanojpxl_decode_float32((float *)(void *)at, w, h, g->width,
                                       src, len, l->rest, l->rest_size);
    return nanojpxl_decode_gray16((uint16_t *)(void *)at, w, h, g->width, src,
                                  len, l->rest, l->rest_size);
}

static nanojpxl_result store(const uint8_t *src, size_t n, void *dst,
                             size_t *dst_size) {
    nj_memcpy(dst, src, n);
    *dst_size = n;
    return NANOJPXL_OK;
}

nanojpxl_result nanojpxl_exr_compress(const nanojpxl_exr_block *b,
                                      const void *src, size_t n, void *dst,
                                      size_t dst_capacity, size_t *dst_size,
                                      void *workspace, size_t workspace_size) {
    geometry g;
    layout l;
    nanojpxl_result r;
    uint8_t *out = (uint8_t *)dst;
    size_t row, pos = HEADER;
    int k;
    if (!src || !dst || !dst_size || !workspace)
        return NANOJPXL_ERROR_INVALID_ARGUMENT;
    if (dst_capacity < n) return NANOJPXL_ERROR_DST_TOO_SMALL;
    r = measure(b, n, VERSION, &g);
    if (r == NANOJPXL_ERROR_UNSUPPORTED || (r == NANOJPXL_OK && n <= HEADER))
        return store((const uint8_t *)src, n, dst, dst_size);
    if (r != NANOJPXL_OK) return r;
    r = carve(b, &g, VERSION, workspace, workspace_size, &l);
    if (r != NANOJPXL_OK) return r;
    transform(b, &g, &l, VERSION, (const uint8_t *)src, NULL);
    wr32(out, MAGIC);
    wr32(out + 4, VERSION);
    for (k = 0; k < GROUPS; ++k) {
        for (row = 0; row < g.rows[k]; row += g.per) {
            const size_t rows =
                g.rows[k] - row < g.per ? g.rows[k] - row : g.per;
            size_t len;
            if (n - pos <= 4u)
                return store((const uint8_t *)src, n, dst, dst_size);
            /* the chunk has to end up smaller than the raw block */
            r = encode_stream(&g, &l, k, row, rows, out + pos + 4,
                              n - pos - 5u, &len);
            if (r != NANOJPXL_OK)
                return store((const uint8_t *)src, n, dst, dst_size);
            wr32(out + pos, (uint32_t)len);
            pos += 4 + len;
        }
    }
    *dst_size = pos;
    return NANOJPXL_OK;
}

nanojpxl_result nanojpxl_exr_decompress(const nanojpxl_exr_block *b,
                                        const void *src, size_t src_size,
                                        void *dst, size_t dst_size,
                                        void *workspace,
                                        size_t workspace_size) {
    const uint8_t *in = (const uint8_t *)src;
    geometry g;
    layout l;
    nanojpxl_result r;
    size_t row, pos = HEADER;
    uint32_t version;
    int k;
    if (!src || !dst || !workspace) return NANOJPXL_ERROR_INVALID_ARGUMENT;
    if (src_size < HEADER || rd32(in) != MAGIC) return NANOJPXL_ERROR_CORRUPT;
    version = rd32(in + 4);
    if (version != 1u && version != VERSION) return NANOJPXL_ERROR_CORRUPT;
    r = measure(b, dst_size, version, &g);
    if (r == NANOJPXL_ERROR_UNSUPPORTED) return NANOJPXL_ERROR_CORRUPT;
    if (r != NANOJPXL_OK) return r;
    r = carve(b, &g, version, workspace, workspace_size, &l);
    if (r != NANOJPXL_OK) return r;
    for (k = 0; k < GROUPS; ++k) {
        for (row = 0; row < g.rows[k]; row += g.per) {
            const size_t rows =
                g.rows[k] - row < g.per ? g.rows[k] - row : g.per;
            uint32_t len;
            if (src_size - pos < 4u) return NANOJPXL_ERROR_CORRUPT;
            len = rd32(in + pos);
            pos += 4;
            if (len > src_size - pos) return NANOJPXL_ERROR_CORRUPT;
            r = decode_stream(&g, &l, version, k, row, rows, in + pos, len);
            if (r != NANOJPXL_OK) return r;
            pos += len;
        }
    }
    if (pos != src_size) return NANOJPXL_ERROR_CORRUPT;
    transform(b, &g, &l, version, NULL, (uint8_t *)dst);
    return NANOJPXL_OK;
}
