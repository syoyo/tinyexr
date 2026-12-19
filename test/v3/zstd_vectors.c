/* OpenEXR ZSTD chunk-layout vectors for the Lean model
 * (lean/Exr/ZstdExr.lean). Flat layout only: x/y origin 0, delta format 2.
 *
 * Format:
 *   Z <width> <lines> <nch> <xs,ys,es>... <format> <flags> <frame_size>
 *     <n> <header_hex> <src_hex> <inner_hex>
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "exr_internal.h"
#include "exr_out_buf.h"

static uint64_t st = 0x9e3779b97f4a7c15ULL;
static uint32_t rnd(void) {
    uint64_t z = (st += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}

static size_t count_x(int width, int xs) {
    return (size_t)((width + xs - 1) / xs);
}

static size_t layout_bytes(const exr_zstd_layout *l, size_t *half_out,
                           size_t *inner_out) {
    size_t half = 0, four = 0;
    for (int line = 0; line < l->num_lines; ++line)
        for (int c = 0; c < l->num_channels; ++c) {
            const exr_channel *ch = &l->channels[c];
            size_t n, bytes;
            if (((l->y + line) % ch->y_sampling) != 0) continue;
            n = count_x(l->width, ch->x_sampling);
            bytes = n * (size_t)(ch->pixel_type == EXR_PIXEL_HALF ? 2 : 4);
            if (ch->pixel_type == EXR_PIXEL_HALF) half += bytes;
            else four += bytes;
        }
    if (half_out) *half_out = half;
    if (inner_out)
        *inner_out = half + four + (half ? 8u : 0u) + (four ? 8u : 0u);
    return half + four;
}

static void hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        putchar(d[p[i] >> 4]);
        putchar(d[p[i] & 15]);
    }
}

int main(void) {
    int emitted = 0;
    for (int it = 0; it < 160 && emitted < 80; ++it) {
        exr_channel ch[3];
        exr_zstd_layout l;
        exr_out_buf out = {0};
        uint8_t *src = NULL, *inner = NULL, *dst = NULL;
        size_t n, half = 0, inner_size = 0;
        int width = 24 + (int)(rnd() % 72);
        int lines = 1 + (int)(rnd() % 5);
        int nch = 1 + (int)(rnd() % 3);
        exr_result rc;
        memset(ch, 0, sizeof(ch));
        for (int c = 0; c < nch; ++c) {
            char nm[8];
            snprintf(nm, sizeof(nm), "c%d", c);
            strcpy(ch[c].name, nm);
            ch[c].x_sampling = (int32_t)(1 + rnd() % 3);
            ch[c].y_sampling = (int32_t)(1 + rnd() % 3);
            ch[c].pixel_type = (exr_pixel_type)(rnd() % 2 == 0 ? EXR_PIXEL_HALF : EXR_PIXEL_FLOAT);
        }
        memset(&l, 0, sizeof(l));
        l.channels = ch;
        l.num_channels = nch;
        l.width = width;
        l.num_lines = lines;
        n = layout_bytes(&l, &half, &inner_size);
        if (n < 128) continue;
        src = (uint8_t *)calloc(n, 1);
        if (!src) return 1;
        for (size_t i = 0; i < n; ++i)
            if ((i % 19) == 0)
                src[i] = (uint8_t)(((i / 19) * 37u + (size_t)it * 11u) & 255u);
        rc = exr_zstd_exr_compress(exr_default_allocator(), &l, src, n, &out);
        if (!EXR_OK(rc) || !out.data || out.size >= n ||
            out.size < 24 + 4) {
            exr_free(exr_default_allocator(), out.data);
            free(src);
            continue;
        }
        if (exr_rd_u64(out.data) != 8248453963162350458ULL ||
            out.size != 24 + (size_t)exr_rd_u64(out.data + 16)) {
            fprintf(stderr, "bad header at case %d\n", it);
            return 1;
        }
        inner = (uint8_t *)calloc(inner_size, 1);
        dst = (uint8_t *)calloc(n, 1);
        if (!inner || !dst) return 1;
        rc = exr_zstd_decompress(exr_default_allocator(), out.data + 24, out.size - 24,
                                 inner, inner_size);
        if (!EXR_OK(rc)) {
            fprintf(stderr, "inner decompress failed at case %d: %s\n",
                    it, exr_result_string(rc));
            return 1;
        }
        rc = exr_zstd_exr_decompress(exr_default_allocator(), &l, out.data, out.size, dst, n);
        if (!EXR_OK(rc) || memcmp(src, dst, n) != 0) {
            fprintf(stderr, "roundtrip failed at case %d: %s\n", it,
                    exr_result_string(rc));
            return 1;
        }
        printf("Z %d %d %d", width, lines, nch);
        for (int c = 0; c < nch; ++c)
            printf(" %d %d %u", ch[c].x_sampling, ch[c].y_sampling,
                   ch[c].pixel_type == EXR_PIXEL_HALF ? 2u : 4u);
        printf(" %u %u %llu %zu ", exr_rd_u32(out.data + 8),
               exr_rd_u32(out.data + 12),
               (unsigned long long)exr_rd_u64(out.data + 16), n);
        hex(out.data, 24);
        putchar(' ');
        hex(src, n);
        putchar(' ');
        hex(inner, inner_size);
        putchar('\n');
        exr_free(exr_default_allocator(), out.data);
        free(src);
        free(inner);
        free(dst);
        emitted++;
    }
    fprintf(stderr, "zstd_vectors: %d vectors\n", emitted);
    return emitted == 80 ? 0 : 1;
}
