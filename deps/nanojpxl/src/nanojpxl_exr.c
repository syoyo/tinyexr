/*
 * nanojpxl - EXR chunk layer: stack the channel planes of a block into one
 * 16-bit image and back. Same layout as TinyEXR's src/exr_jxl.c.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_exr.h"
#include "nanojpxl_internal.h"

#define MAGIC 0x4C584A54u /* "TJXL" */
#define VERSION 1u
#define HEADER 8u
#define STREAM_PIXELS ((size_t)1 << 22)
/* Padding can inflate a strongly subsampled chunk; refuse more than this, so
 * a small chunk cannot demand a huge buffer. */
#define PAD_SLACK ((size_t)1 << 20)

typedef struct {
    size_t width, rows;
    size_t per; /* rows per stream */
} geometry;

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

/* The stacked image of a block of n bytes. UNSUPPORTED: not coded. */
static nanojpxl_result measure(const nanojpxl_exr_block *b, size_t n,
                               geometry *g) {
    int32_t c;
    size_t rows = 0, block = 0, area, bytes, limit;
    if (!b || !b->channels || b->num_channels <= 0 || b->width <= 0 ||
        b->num_lines <= 0)
        return NANOJPXL_ERROR_INVALID_ARGUMENT;
    if (!nj_size_mul((size_t)b->width, (size_t)b->num_lines, &area) ||
        area > SIZE_MAX / 8)
        return NANOJPXL_ERROR_INVALID_ARGUMENT;
    for (c = 0; c < b->num_channels; ++c) {
        const nanojpxl_exr_channel *ch = &b->channels[c];
        const size_t halves = ch->wide ? 2u : 1u;
        size_t lines, total, add;
        if (ch->x_sampling <= 0 || ch->y_sampling <= 0)
            return NANOJPXL_ERROR_INVALID_ARGUMENT;
        lines = channel_lines(b, c, &total);
        if (total > area) return NANOJPXL_ERROR_INVALID_ARGUMENT;
        add = lines * halves;
        if (rows > SIZE_MAX - add) return NANOJPXL_ERROR_INVALID_ARGUMENT;
        rows += add;
        add = total * 2u * halves;
        if (block > SIZE_MAX - add) return NANOJPXL_ERROR_INVALID_ARGUMENT;
        block += add;
    }
    if (block != n || n == 0) return NANOJPXL_ERROR_INVALID_ARGUMENT;
    g->width = (size_t)b->width;
    g->rows = rows;
    g->per = STREAM_PIXELS / g->width ? STREAM_PIXELS / g->width : 1u;
    if (!nj_size_mul(rows, g->width, &area) || !nj_size_mul(area, 2, &bytes))
        return NANOJPXL_ERROR_INVALID_ARGUMENT;
    limit = n > (SIZE_MAX - PAD_SLACK) / 4 ? SIZE_MAX : n * 4 + PAD_SLACK;
    return bytes > limit ? NANOJPXL_ERROR_UNSUPPORTED : NANOJPXL_OK;
}

typedef struct {
    size_t first, lines, filled;
} plane;

typedef struct {
    uint16_t *px;
    plane *planes;
    uint8_t *rest;
    size_t rest_size;
} layout;

#define ALIGN16(n) (((n) + 15u) & ~(size_t)15u)

/* Carve the image and the plane table out of the workspace. */
static nanojpxl_result carve(const nanojpxl_exr_block *b, const geometry *g,
                             void *workspace, size_t workspace_size,
                             layout *l) {
    const size_t misalign = (size_t)(-(uintptr_t)workspace & 15u);
    const size_t table = ALIGN16((size_t)b->num_channels * sizeof(plane));
    const size_t image = ALIGN16(g->rows * g->width * 2u);
    uint8_t *p = (uint8_t *)workspace + misalign;
    size_t rows = 0, total;
    int32_t c;
    if (workspace_size < misalign || workspace_size - misalign < table ||
        workspace_size - misalign - table < image)
        return NANOJPXL_ERROR_WORKSPACE;
    l->planes = (plane *)(void *)p;
    l->px = (uint16_t *)(void *)(p + table);
    l->rest = p + table + image;
    l->rest_size = workspace_size - misalign - table - image;
    for (c = 0; c < b->num_channels; ++c) {
        const size_t lines = channel_lines(b, c, &total);
        l->planes[c].first = rows;
        l->planes[c].lines = lines;
        l->planes[c].filled = 0;
        rows += lines * (b->channels[c].wide ? 2u : 1u);
    }
    return NANOJPXL_OK;
}

/* Copy between the packed block and the stacked planes. */
static void transform(const nanojpxl_exr_block *b, const geometry *g,
                      const layout *l, const uint8_t *src, uint8_t *dst) {
    int32_t line, c;
    size_t off = 0, i;
    for (line = 0; line < b->num_lines; ++line) {
        for (c = 0; c < b->num_channels; ++c) {
            const int wide = b->channels[c].wide;
            const size_t count = line_samples(b, line, c);
            plane *p = &l->planes[c];
            uint16_t *hi, *lo;
            size_t row;
            if (!count) continue;
            row = p->first + p->filled++;
            hi = l->px + row * g->width;
            lo = wide ? l->px + (row + p->lines) * g->width : hi;
            if (src) {
                for (i = 0; i < count; ++i, off += wide ? 4u : 2u) {
                    const uint8_t *s = src + off;
                    const uint16_t first = (uint16_t)(s[0] | s[1] << 8);
                    if (wide) {
                        hi[i] = (uint16_t)(s[2] | s[3] << 8);
                        lo[i] = first;
                    } else {
                        hi[i] = first;
                    }
                }
                for (i = count; i < g->width; ++i) {
                    hi[i] = hi[count - 1];
                    if (wide) lo[i] = lo[count - 1];
                }
            } else {
                for (i = 0; i < count; ++i, off += wide ? 4u : 2u) {
                    if (wide)
                        wr32(dst + off, (uint32_t)hi[i] << 16 | lo[i]);
                    else
                        wr16(dst + off, hi[i]);
                }
            }
        }
    }
}

size_t nanojpxl_exr_workspace_size(const nanojpxl_exr_block *b, size_t n) {
    geometry g;
    size_t table, image, decode, rows;
    if (measure(b, n, &g) != NANOJPXL_OK) return 0;
    rows = g.rows < g.per ? g.rows : g.per;
    table = ALIGN16((size_t)b->num_channels * sizeof(plane));
    image = ALIGN16(g.rows * g.width * 2u);
    decode = nanojpxl_decode_workspace_size((uint32_t)g.width, (uint32_t)rows);
    if (!decode || image > SIZE_MAX - decode - table - 16) return 0;
    return 16 + table + image + decode;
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
    if (!src || !dst || !dst_size || !workspace)
        return NANOJPXL_ERROR_INVALID_ARGUMENT;
    if (dst_capacity < n) return NANOJPXL_ERROR_DST_TOO_SMALL;
    r = measure(b, n, &g);
    if (r == NANOJPXL_ERROR_UNSUPPORTED || (r == NANOJPXL_OK && n <= HEADER))
        return store((const uint8_t *)src, n, dst, dst_size);
    if (r != NANOJPXL_OK) return r;
    r = carve(b, &g, workspace, workspace_size, &l);
    if (r != NANOJPXL_OK) return r;
    transform(b, &g, &l, (const uint8_t *)src, NULL);
    wr32(out, MAGIC);
    wr32(out + 4, VERSION);
    for (row = 0; row < g.rows; row += g.per) {
        const size_t rows = g.rows - row < g.per ? g.rows - row : g.per;
        size_t len;
        if (n - pos <= 4u)
            return store((const uint8_t *)src, n, dst, dst_size);
        /* the chunk has to end up smaller than the raw block */
        r = nanojpxl_encode_gray16(out + pos + 4, n - pos - 5u, &len,
                                   l.px + row * g.width, (uint32_t)g.width,
                                   (uint32_t)rows, g.width);
        if (r != NANOJPXL_OK)
            return store((const uint8_t *)src, n, dst, dst_size);
        wr32(out + pos, (uint32_t)len);
        pos += 4 + len;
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
    if (!src || !dst || !workspace) return NANOJPXL_ERROR_INVALID_ARGUMENT;
    if (src_size < HEADER || rd32(in) != MAGIC || rd32(in + 4) != VERSION)
        return NANOJPXL_ERROR_CORRUPT;
    r = measure(b, dst_size, &g);
    if (r == NANOJPXL_ERROR_UNSUPPORTED) return NANOJPXL_ERROR_CORRUPT;
    if (r != NANOJPXL_OK) return r;
    r = carve(b, &g, workspace, workspace_size, &l);
    if (r != NANOJPXL_OK) return r;
    for (row = 0; row < g.rows; row += g.per) {
        const size_t rows = g.rows - row < g.per ? g.rows - row : g.per;
        uint32_t len;
        if (src_size - pos < 4u) return NANOJPXL_ERROR_CORRUPT;
        len = rd32(in + pos);
        pos += 4;
        if (len > src_size - pos) return NANOJPXL_ERROR_CORRUPT;
        r = nanojpxl_decode_gray16(l.px + row * g.width, (uint32_t)g.width,
                                   (uint32_t)rows, g.width, in + pos, len,
                                   l.rest, l.rest_size);
        if (r != NANOJPXL_OK) return r;
        pos += len;
    }
    if (pos != src_size) return NANOJPXL_ERROR_CORRUPT;
    transform(b, &g, &l, NULL, (uint8_t *)dst);
    return NANOJPXL_OK;
}
