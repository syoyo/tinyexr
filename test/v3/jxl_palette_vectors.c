/*
 * JPEG XL modular palette inverse vectors for the Lean model
 * (lean/Exr/JxlPalette.lean, lean/JxlPaletteCheck.lean).
 * Includes nanojpxl_modular.c and calls palette_inverse directly.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_modular.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    if (n == 0) { putchar('-'); return; }
    for (size_t i = 0; i < n; ++i) {
        putchar(d[p[i] >> 4]);
        putchar(d[p[i] & 15]);
    }
}
static uint64_t rng_state = 0xc0ac29b7c97c50ddULL;
static uint32_t rnd32(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}
static void put_i32(uint8_t *p, int32_t v) {
    uint32_t u = (uint32_t)v;
    p[0] = (uint8_t)(u & 255u);
    p[1] = (uint8_t)((u >> 8) & 255u);
    p[2] = (uint8_t)((u >> 16) & 255u);
    p[3] = (uint8_t)((u >> 24) & 255u);
}

static void emit_palette(uint32_t depth, uint32_t colours, uint32_t deltas,
                         uint32_t predictor, uint32_t width, uint32_t height,
                         uint32_t stride, uint32_t tableWidth,
                         const int32_t *table, size_t tableN,
                         const int32_t *indices, size_t indexN) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    int32_t *idt = (int32_t *)calloc(indexN, sizeof(int32_t));
    if (!idt) exit(1);
    memcpy(idt, indices, indexN * sizeof(int32_t));
    nj_channels cl;
    memset(&cl, 0, sizeof cl);
    cl.n = 2;
    cl.chans[0].data = (int32_t *)table;
    cl.chans[0].len = tableN;
    cl.chans[0].w = tableWidth;
    cl.chans[0].h = 1;
    cl.chans[0].stride = tableWidth;
    cl.chans[1].data = idt;
    cl.chans[1].len = indexN;
    cl.chans[1].w = width;
    cl.chans[1].h = height;
    cl.chans[1].stride = stride;
    nj_palette p;
    p.colours = colours; p.deltas = deltas; p.predictor = predictor;
    nj_wp_header wp;
    memset(&wp, 0, sizeof wp);
    nanojpxl_result r = palette_inverse(&ctx, &p, &wp, &cl, 0, depth);
    if (r != NANOJPXL_OK) { free(idt); return; }
    uint8_t sbuf[4 * 1024], ibuf[4 * 1024], obuf[4 * 1024];
    if (indexN > 1024) { free(idt); return; }
    for (size_t i = 0; i < tableN; ++i) put_i32(sbuf + 4 * i, table[i]);
    for (size_t i = 0; i < indexN; ++i) {
        put_i32(ibuf + 4 * i, indices[i]);
        put_i32(obuf + 4 * i, idt[i]);
    }
    printf("A %u %u %u %u %u %u %u %u ", depth, colours, deltas, predictor,
           width, height, stride, tableWidth);
    print_hex(sbuf, 4 * tableN);
    putchar(' ');
    print_hex(ibuf, 4 * indexN);
    putchar(' ');
    print_hex(obuf, 4 * indexN);
    putchar('\n');
    free(idt);
}

static int32_t rand_val(void) {
    int32_t r = (int32_t)(rnd32() % 401u) - 200;
    if ((rnd32() & 7u) == 0) r = (int32_t)(rnd32() % 65536u) - 32768;
    return r;
}
static int32_t rand_index(uint32_t size, uint32_t tableWidth) {
    uint32_t k = rnd32() % 12u;
    if (k == 0) return -1;
    if (k == 1) return -143;
    if (k == 2) return -200;
    if (k == 3) return (int32_t)size + 100;
    if (k == 4) return (int32_t)size + 1000;
    if (k == 5) return (int32_t)size;
    if (k == 6) return (int32_t)tableWidth + 2;
    if (k == 7) return (int32_t)(rnd32() % (tableWidth + size + 4u)) - 2;
    return (int32_t)(rnd32() % (size + 3u)) - 1;
}


static void emit_palette_sc(uint32_t depth, uint32_t colours, uint32_t deltas,
                            uint32_t width, uint32_t height, uint32_t stride,
                            uint32_t tableWidth, const nj_wp_header *wp,
                            const int32_t *table, size_t tableN,
                            const int32_t *indices, size_t indexN) {
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    int32_t *idt = (int32_t *)calloc(indexN, sizeof(int32_t));
    if (!idt) exit(1);
    memcpy(idt, indices, indexN * sizeof(int32_t));
    nj_channels cl;
    memset(&cl, 0, sizeof cl);
    cl.n = 2;
    cl.chans[0].data = (int32_t *)table;
    cl.chans[0].len = tableN;
    cl.chans[0].w = tableWidth;
    cl.chans[0].h = 1;
    cl.chans[0].stride = tableWidth;
    cl.chans[1].data = idt;
    cl.chans[1].len = indexN;
    cl.chans[1].w = width;
    cl.chans[1].h = height;
    cl.chans[1].stride = stride;
    nj_palette p;
    p.colours = colours; p.deltas = deltas; p.predictor = 6;
    nanojpxl_result r = palette_inverse(&ctx, &p, wp, &cl, 0, depth);
    if (r != NANOJPXL_OK) { free(idt); return; }
    uint8_t sbuf[4 * 1024], ibuf[4 * 1024], obuf[4 * 1024];
    if (indexN > 1024) { free(idt); return; }
    for (size_t i = 0; i < tableN; ++i) put_i32(sbuf + 4 * i, table[i]);
    for (size_t i = 0; i < indexN; ++i) {
        put_i32(ibuf + 4 * i, indices[i]);
        put_i32(obuf + 4 * i, idt[i]);
    }
    printf("S %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u ",
           depth, colours, deltas, 6u, width, height, stride, tableWidth,
           wp->p1, wp->p2, wp->p3a, wp->p3b, wp->p3c, wp->p3d, wp->p3e,
           wp->w0, wp->w1, wp->w2, wp->w3);
    print_hex(sbuf, 4 * tableN);
    putchar(' ');
    print_hex(ibuf, 4 * indexN);
    putchar(' ');
    print_hex(obuf, 4 * indexN);
    putchar('\n');
    free(idt);
}

int main(void) {
    static const uint32_t preds[] = {0,1,2,3,4,5,7,8,9,10,11,12,13};
    /* Fast clamp path cases. */
    for (int it = 0; it < 80; ++it) {
        uint32_t depth = (rnd32() & 1u) ? 16u : 24u;
        uint32_t tableWidth = 1 + (rnd32() % 6u);
        uint32_t colours = rnd32() % 7u;
        uint32_t deltas = 0;
        uint32_t predictor = 0;
        uint32_t width = 1 + (rnd32() % 6u);
        uint32_t height = 1 + (rnd32() % 5u);
        uint32_t stride = width + (rnd32() % 3u);
        uint32_t size = colours + deltas;
        size_t tableN = tableWidth > size ? tableWidth : size;
        if (tableN == 0) tableN = 1;
        int32_t table[64];
        for (size_t i = 0; i < tableN; ++i) table[i] = rand_val();
        size_t indexN = (size_t)stride * height;
        int32_t indices[1024];
        for (size_t i = 0; i < indexN; ++i)
            indices[i] = rand_index(size, tableWidth);
        if (rnd32() & 1u) { tableWidth = 0; } /* force general path? no, fast needs >0 */
        if (tableWidth == 0) tableWidth = 1;
        emit_palette(depth, colours, deltas, predictor, width, height, stride,
                     tableWidth, table, tableN, indices, indexN);
    }
    /* General path with all non-self-correcting predictors. */
    for (int it = 0; it < 120; ++it) {
        uint32_t depth = (rnd32() & 1u) ? 16u : 24u;
        uint32_t colours = 1 + (rnd32() % 6u);
        uint32_t deltas = rnd32() % (colours + 1u);
        uint32_t predictor = preds[rnd32() % 13u];
        uint32_t width = 1 + (rnd32() % 6u);
        uint32_t height = 1 + (rnd32() % 5u);
        uint32_t stride = width + (rnd32() % 3u);
        uint32_t size = colours + deltas;
        uint32_t tableWidth = size ? (1 + (rnd32() % (size + 2u))) : 1u;
        if (it % 17 == 0) { predictor = 0; deltas = colours ? 1 : 0; }
        if (it % 23 == 0) { predictor = 0; deltas = 0; tableWidth = 0; }
        size_t tableN = tableWidth > size ? tableWidth : size;
        if (tableN < size) tableN = size;
        if (tableN == 0) tableN = 1;
        int32_t table[64];
        for (size_t i = 0; i < tableN; ++i) table[i] = rand_val();
        size_t indexN = (size_t)stride * height;
        int32_t indices[1024];
        for (size_t i = 0; i < indexN; ++i)
            indices[i] = rand_index(size, tableWidth);
        emit_palette(depth, colours, deltas, predictor, width, height, stride,
                     tableWidth, table, tableN, indices, indexN);
    }
    /* Self-correcting/weighted predictor path. */
    for (int it = 0; it < 140; ++it) {
        uint32_t depth = (rnd32() & 1u) ? 16u : 24u;
        uint32_t colours = 1u + (rnd32() % 6u);
        uint32_t deltas = rnd32() % (colours + 1u);
        if (it % 19 == 0) deltas = colours + 1u;
        uint32_t width = 1u + (rnd32() % 6u);
        uint32_t height = 1u + (rnd32() % 4u);
        uint32_t stride = width + (rnd32() % 3u);
        uint32_t size = colours + deltas;
        uint32_t tableWidth = size ? (1u + (rnd32() % (size + 2u))) : 1u;
        size_t tableN = tableWidth > size ? tableWidth : size;
        if (tableN == 0) tableN = 1;
        int32_t table[64];
        for (size_t i = 0; i < tableN; ++i) table[i] = rand_val();
        size_t indexN = (size_t)stride * height;
        int32_t indices[1024];
        for (size_t i = 0; i < indexN; ++i) {
            indices[i] = rand_index(size, tableWidth);
            uint32_t k = rnd32() % 23u;
            if (k == 0) indices[i] = INT32_MIN;
            else if (k == 1) indices[i] = INT32_MAX;
            else if (k == 2) indices[i] = (int32_t)(rnd32() % 200000u) - 100000;
        }
        nj_wp_header wp;
        if (it % 4 == 0) {
            wp.p1 = 16; wp.p2 = 10; wp.p3a = 7; wp.p3b = 7; wp.p3c = 7;
            wp.p3d = 0; wp.p3e = 0;
            wp.w0 = 13; wp.w1 = 12; wp.w2 = 12; wp.w3 = 12;
        } else if (it % 13 == 0) {
            memset(&wp, 0, sizeof wp);
        } else {
            wp.p1 = rnd32() % 32u;
            wp.p2 = rnd32() % 32u;
            wp.p3a = rnd32() % 32u;
            wp.p3b = rnd32() % 32u;
            wp.p3c = rnd32() % 32u;
            wp.p3d = rnd32() % 32u;
            wp.p3e = rnd32() % 32u;
            wp.w0 = rnd32() % 16u;
            wp.w1 = rnd32() % 16u;
            wp.w2 = rnd32() % 16u;
            wp.w3 = rnd32() % 16u;
        }
        emit_palette_sc(depth, colours, deltas, width, height, stride,
                        tableWidth, &wp, table, tableN, indices, indexN);
    }
    return 0;
}
