/* Extended ZSTD chunk-layout vectors: arbitrary flat origin/sampling (G),
 * deep sample data with per-pixel counts (D), and the deep count table (B).
 * Format:
 *   G <w> <lines> <nch> <x> <y> <xs,ys,es>... <fmt> <flags> <frame> <n> <header> <src> <inner>
 *   D <w> <lines> <nch> <x> <y> <xs,ys,es>... <counts w*lines...> <fmt> <flags> <frame> <n> <header> <src> <inner>
 *   C <w> <lines> <nch> <x> <y> <xs,ys,es>... <cumulative i32 w*lines...> <fmt> <flags> <frame> <n> <header> <src> <inner>
 *   B <w> <lines> <fmt> <flags> <frame> <n> <header> <src> <inner>
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "exr_internal.h"
#include "exr_out_buf.h"

static uint64_t st = 0x243f6a8885a308d3ULL;
static uint32_t rnd(void) {
    uint64_t z = (st += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}

static void hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) { putchar(d[p[i] >> 4]); putchar(d[p[i] & 15]); }
}

static size_t nsamp(int x, int width, int s) {
    long long lo = x, hi = (long long)x + width - 1;
    if (s <= 0 || hi < lo) return 0;
    long long n = (s == 1) ? hi - lo + 1 : hi / s - (lo - 1) / s;
    return n > 0 ? (size_t)n : 0;
}

typedef struct edges {
    size_t n, half, four;
} edges;

static int compute_edges(const exr_zstd_layout *l, const int32_t *counts,
                         const uint8_t *cum, edges *e,
                         size_t *line_totals) {
    size_t half = 0, four = 0;
    e->n = 0; e->half = 0; e->four = 0;
    if (!l->channels) {
        e->n = (size_t)l->width * l->num_lines * 4;
        return e->n > 0;
    }
    for (int line = 0; line < l->num_lines; ++line) {
        size_t deep = 0;
        if (counts) {
            for (int x = 0; x < l->width; ++x) {
                int32_t v = counts[line * l->width + x];
                if (v < 0) return 0;
                deep += (size_t)v;
            }
            if (line_totals) line_totals[line] = deep;
        } else if (cum) {
            int32_t last = exr_rd_i32(cum + 4u * ((size_t)line * l->width + l->width - 1));
            if (last < 0) return 0;
            deep = (size_t)last;
            if (line_totals) line_totals[line] = deep;
        }
        for (int c = 0; c < l->num_channels; ++c) {
            const exr_channel *ch = &l->channels[c];
            size_t count = deep, bytes;
            unsigned es = (unsigned)exr_pixel_size(ch->pixel_type);
            if (!counts && !cum) {
                if (ch->x_sampling <= 0 || ch->y_sampling <= 0) return 0;
                if (((l->y + line) % ch->y_sampling) != 0) continue;
                count = nsamp(l->x, l->width, ch->x_sampling);
            }
            if (es != 2 && es != 4) return 0;
            bytes = count * es;
            if (es == 2) half += bytes; else four += bytes;
        }
    }
    e->half = half; e->four = four; e->n = half + four;
    return e->n > 0;
}

static size_t inner_size_for(size_t n, size_t half) {
    return n + (half ? 8u : 0u) + (n > half ? 8u : 0u);
}

static int emit(const char *head, const exr_zstd_layout *l, const int32_t *counts,
                const uint8_t *cum, const size_t *line_totals) {
    edges e;
    if (!compute_edges(l, counts, cum, &e, NULL)) return 0;
    if (e.n < 256) return 0;
    uint8_t *src = (uint8_t *)calloc(e.n, 1);
    if (!src) return 0;
    for (size_t i = 0; i < e.n; ++i)
        if ((i % 31) == 0) src[i] = (uint8_t)((i / 31 * 37u) & 255u);
    exr_out_buf out = {0};
    exr_result rc = exr_zstd_exr_compress(exr_default_allocator(), l, src, e.n, &out);
    if (!EXR_OK(rc) || !out.data || out.size >= e.n || out.size < 32) {
        exr_free(exr_default_allocator(), out.data);
        free(src);
        return 0;
    }
    uint32_t fmt = exr_rd_u32(out.data + 8), flags = exr_rd_u32(out.data + 12);
    size_t inner_size = inner_size_for(e.n, e.half);
    uint8_t *inner = (uint8_t *)calloc(inner_size, 1);
    uint8_t *dst = (uint8_t *)calloc(e.n, 1);
    if (!inner || !dst) return 0;
    rc = exr_zstd_decompress(exr_default_allocator(), out.data + 24, out.size - 24,
                             inner, inner_size);
    if (!EXR_OK(rc)) return 0;
    rc = exr_zstd_exr_decompress(exr_default_allocator(), l, out.data, out.size, dst, e.n);
    if (!EXR_OK(rc) || memcmp(src, dst, e.n) != 0) return 0;
    printf("%s", head);
    printf(" %u %u %zu %zu ", fmt, flags, (size_t)exr_rd_u64(out.data + 16), e.n);
    hex(out.data, 24); putchar(' ');
    hex(src, e.n); putchar(' ');
    hex(inner, inner_size); putchar('\n');
    (void)e.four; (void)line_totals;
    exr_free(exr_default_allocator(), out.data);
    free(src); free(inner); free(dst);
    return 1;
}

int main(void) {
    int gcount = 0, dcount = 0;
    /* G: arbitrary flat origin/sampling. */
    for (int it = 0; it < 500 && gcount < 60; ++it) {
        exr_channel ch[3];
        exr_zstd_layout l;
        int width = 24 + (int)(rnd() % 48);
        int lines = 2 + (int)(rnd() % 4);
        int nch = 1 + (int)(rnd() % 3);
        int x = -(int)(rnd() % 7) + 2;
        int y = -(int)(rnd() % 5) + 1;
        memset(ch, 0, sizeof(ch));
        for (int c = 0; c < nch; ++c) {
            char nm[8]; snprintf(nm, sizeof(nm), "c%d", c); strcpy(ch[c].name, nm);
            ch[c].x_sampling = 1 + (int)(rnd() % 3);
            ch[c].y_sampling = 1 + (int)(rnd() % 3);
            ch[c].pixel_type = rnd() % 2 ? EXR_PIXEL_HALF : EXR_PIXEL_FLOAT;
        }
        memset(&l, 0, sizeof(l));
        l.channels = ch; l.num_channels = nch;
        l.x = x; l.y = y; l.width = width; l.num_lines = lines;
        char head[160];
        int off = snprintf(head, sizeof(head), "G %d %d %d %d %d", width, lines, nch, x, y);
        for (int c = 0; c < nch; ++c)
            off += snprintf(head + off, sizeof(head) - (size_t)off, " %d %d %d",
                            ch[c].x_sampling, ch[c].y_sampling,
                            ch[c].pixel_type == EXR_PIXEL_HALF ? 2 : 4);
        if (emit(head, &l, NULL, NULL, NULL)) gcount++;
    }
    /* D: deep sample data with per-pixel counts. */
    for (int it = 0; it < 200 && dcount < 24; ++it) {
        exr_channel ch[2];
        exr_zstd_layout l;
        int width = 16 + (int)(rnd() % 24);
        int lines = 2 + (int)(rnd() % 3);
        int nch = 1 + (int)(rnd() % 2);
        int x = 0, y = 0;
        int32_t counts[64 * 4];
        for (int i = 0; i < width * lines; ++i) counts[i] = (int32_t)(rnd() % 4);
        memset(ch, 0, sizeof(ch));
        for (int c = 0; c < nch; ++c) {
            char nm[8]; snprintf(nm, sizeof(nm), "d%d", c); strcpy(ch[c].name, nm);
            ch[c].x_sampling = ch[c].y_sampling = 1;
            ch[c].pixel_type = rnd() % 2 ? EXR_PIXEL_HALF : EXR_PIXEL_FLOAT;
        }
        memset(&l, 0, sizeof(l));
        l.channels = ch; l.num_channels = nch;
        l.x = x; l.y = y; l.width = width; l.num_lines = lines;
        l.counts = counts; l.first = 0; l.stride = (size_t)width;
        char head[4096];
        int off = snprintf(head, sizeof(head), "D %d %d %d %d %d", width, lines, nch, x, y);
        for (int c = 0; c < nch; ++c)
            off += snprintf(head + off, sizeof(head) - (size_t)off, " %d %d %d",
                            ch[c].x_sampling, ch[c].y_sampling,
                            ch[c].pixel_type == EXR_PIXEL_HALF ? 2 : 4);
        for (int i = 0; i < width * lines; ++i)
            off += snprintf(head + off, sizeof(head) - (size_t)off, " %d", counts[i]);
        if (emit(head, &l, counts, NULL, NULL)) dcount++;
    }
    int ccount = 0;
    for (int it = 0; it < 200 && ccount < 12; ++it) {
        exr_channel ch[2];
        exr_zstd_layout l;
        int width = 16 + (int)(rnd() % 20);
        int lines = 2 + (int)(rnd() % 3);
        int nch = 1 + (int)(rnd() % 2);
        int32_t counts[64 * 4];
        uint8_t cum[64 * 4 * 4];
        memset(counts, 0, sizeof(counts));
        for (int line = 0; line < lines; ++line) {
            int32_t run = 0;
            for (int x = 0; x < width; ++x) {
                run += (int32_t)(rnd() % 4);
                counts[line * width + x] = run;
                exr_wr_i32(cum + 4u * ((size_t)line * width + x), run);
            }
        }
        memset(ch, 0, sizeof(ch));
        for (int c = 0; c < nch; ++c) {
            char nm[8]; snprintf(nm, sizeof(nm), "e%d", c); strcpy(ch[c].name, nm);
            ch[c].x_sampling = ch[c].y_sampling = 1;
            ch[c].pixel_type = rnd() % 2 ? EXR_PIXEL_HALF : EXR_PIXEL_FLOAT;
        }
        memset(&l, 0, sizeof(l));
        l.channels = ch; l.num_channels = nch;
        l.x = 0; l.y = 0; l.width = width; l.num_lines = lines;
        l.cum = cum;
        char head[4096];
        int off = snprintf(head, sizeof(head), "C %d %d %d %d %d", width, lines, nch, 0, 0);
        for (int c = 0; c < nch; ++c)
            off += snprintf(head + off, sizeof(head) - (size_t)off, " %d %d %d",
                            ch[c].x_sampling, ch[c].y_sampling,
                            ch[c].pixel_type == EXR_PIXEL_HALF ? 2 : 4);
        for (int i = 0; i < width * lines; ++i)
            off += snprintf(head + off, sizeof(head) - (size_t)off, " %d", counts[i]);
        if (emit(head, &l, NULL, cum, NULL)) ccount++;
    }
    int bcount = 0;
    for (int it = 0; it < 10 && bcount < 4; ++it) {
        exr_zstd_layout l;
        int width = 32 + (int)(rnd() % 32);
        int lines = 2 + (int)(rnd() % 3);
        memset(&l, 0, sizeof(l));
        l.channels = NULL; l.num_channels = 0;
        l.x = 0; l.y = 0; l.width = width; l.num_lines = lines;
        char head[128];
        snprintf(head, sizeof(head), "B %d %d", width, lines);
        if (emit(head, &l, NULL, NULL, NULL)) bcount++;
    }
    fprintf(stderr, "zstd_layout_vectors: G=%d D=%d C=%d B=%d\n", gcount, dcount, ccount, bcount);
    return (gcount >= 10 && dcount >= 5 && ccount >= 1 && bcount >= 1) ? 0 : 1;
}
