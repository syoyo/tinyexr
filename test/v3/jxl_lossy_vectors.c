/* Lossy JPEG XL v3 colour framing vectors.
 *
 * Format:
 *   L <w> <lines> <nch> <nameHexByte> <ptype> <xs> <ys> ... <chunkHex>
 * Channels are listed in sorted name order as the codec context sees them.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "exr_internal.h"
#include "exr_codec_ctx.h"
#include "exr_out_buf.h"
#include "nanojpxl.h"

static void hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) { putchar(d[p[i] >> 4]); putchar(d[p[i] & 15]); }
}

static size_t row_bytes(const exr_channel *ch, int width) {
    size_t nx = (size_t)((width + ch->x_sampling - 1) / ch->x_sampling);
    return nx * (size_t)(ch->pixel_type == EXR_PIXEL_HALF ? 2 : 4);
}

static int one_case(int width, int lines, int nch, const char *names,
                    const exr_pixel_type *types, const int *xss, const int *yss,
                    float distance) {
    exr_channel ch[8];
    exr_codec_ctx ctx;
    exr_out_buf out = {0};
    uint8_t *src;
    size_t total = 0, at = 0;
    exr_result rc;
    memset(ch, 0, sizeof(ch));
    total = 0;
    for (int c = 0; c < nch; ++c) {
        ch[c].name[0] = names[c]; ch[c].name[1] = 0;
        ch[c].pixel_type = types[c];
        ch[c].x_sampling = xss[c];
        ch[c].y_sampling = yss[c];
    }
    for (int c = 0; c < nch; ++c)
        for (int l = 0; l < lines; ++l) {
            if ((l % yss[c]) != 0) continue;
            total += row_bytes(&ch[c], width);
        }
    src = (uint8_t *)calloc(total, 1);
    if (!src) return 0;
    for (int c = 0; c < nch; ++c)
        for (int l = 0; l < lines; ++l) {
            if ((l % yss[c]) != 0) continue;
            size_t nb = row_bytes(&ch[c], width);
            size_t nx = nb / (ch[c].pixel_type == EXR_PIXEL_HALF ? 2 : 4);
            for (size_t x = 0; x < nx; ++x) {
                float f = 0.3f + 0.1f * (float)c + 0.02f * (float)l +
                          0.01f * (float)x + 0.15f * (float)((x / 8) % 3);
                if (ch[c].pixel_type == EXR_PIXEL_HALF) {
                    uint16_t h; exr_float_to_half(&f, &h, 1);
                    exr_wr_u16(src + at + 2 * x, h);
                } else if (ch[c].pixel_type == EXR_PIXEL_FLOAT) {
                    exr_wr_f32(src + at + 4 * x, f);
                } else {
                    exr_wr_u32(src + at + 4 * x, (uint32_t)(x * 17 + l));
                }
            }
            at += nb;
        }
    memset(&ctx, 0, sizeof(ctx));
    ctx.compression = EXR_COMPRESSION_JXL;
    ctx.channels = ch;
    ctx.num_channels = nch;
    ctx.width = width;
    ctx.num_lines = lines;
    ctx.jxl_distance = distance;
    rc = exr_jxl_compress(&ctx, src, total, &out);
    if (!EXR_OK(rc) || !out.data || out.size < 24 ||
        exr_rd_u32(out.data) != 0x4C584A54u || exr_rd_u32(out.data + 4) != 3u) {
        fprintf(stderr, "skip nch=%d rc=%s size=%zu total=%zu magic=%08x ver=%u\n", nch, exr_result_string(rc), out.size, total, out.data && out.size>=8 ? exr_rd_u32(out.data) : 0, out.data && out.size>=8 ? exr_rd_u32(out.data+4) : 0);
        exr_free(exr_default_allocator(), out.data);
        free(src);
        return 0;
    }
    {
        uint8_t *dec = (uint8_t *)calloc(total, 1);
        exr_result drc = dec ? exr_jxl_decompress(&ctx, out.data, out.size, dec, total)
                             : EXR_ERROR_OUT_OF_MEMORY;
        free(dec);
        if (!EXR_OK(drc)) {
            fprintf(stderr, "lossy decode failed: %s\n", exr_result_string(drc));
            exr_free(exr_default_allocator(), out.data);
            free(src);
            return 0;
        }
    }
    printf("L %d %d %d", width, lines, nch);
    for (int c = 0; c < nch; ++c)
        printf(" %02x %d %d %d", (unsigned)(unsigned char)names[c],
               (int)types[c], xss[c], yss[c]);
    putchar(' ');
    hex(out.data, out.size);
    putchar('\n');
    exr_free(exr_default_allocator(), out.data);
    free(src);
    return 1;
}


static void put_u32_buf(uint8_t *buf, size_t *at, uint32_t v) {
    exr_wr_u32(buf + *at, v);
    *at += 4;
}

static int one_body2_case(int width, int lines, int nch, const char *names,
                          const exr_pixel_type *types, float distance) {
    exr_channel ch[8];
    exr_codec_ctx ctx;
    uint8_t *src = NULL, *all = NULL, *chunk = NULL, *dec = NULL;
    uint16_t *g0 = NULL, *g1 = NULL;
    float *g2 = NULL;
    exr_out_buf lossy = {0};
    uint8_t *s0 = NULL, *s1 = NULL, *s2 = NULL;
    size_t len0 = 0, len1 = 0, len2 = 0, total = 0, row_total = 0, off[8];
    size_t r0 = 0, r1 = 0, r2 = 0;
    int col[3], ncol = 0;
    int ret = 0;
    memset(ch, 0, sizeof(ch));
    for (int c = 0; c < nch; ++c) {
        ch[c].name[0] = names[c]; ch[c].name[1] = 0;
        ch[c].pixel_type = types[c];
        ch[c].x_sampling = ch[c].y_sampling = 1;
        size_t rb = (size_t)width * (types[c] == EXR_PIXEL_HALF ? 2u : 4u);
        off[c] = row_total;
        row_total += rb;
    }
    total = row_total * (size_t)lines;
    src = (uint8_t *)calloc(total, 1);
    if (!src) goto done;
    for (int l = 0; l < lines; ++l)
        for (int c = 0; c < nch; ++c) {
            size_t base = (size_t)l * row_total + off[c];
            for (int x = 0; x < width; ++x) {
                float f = 0.3f + 0.1f * (float)c + 0.02f * (float)l +
                          0.01f * (float)x + 0.15f * (float)((x / 8) % 3);
                if (types[c] == EXR_PIXEL_HALF) {
                    uint16_t h; exr_float_to_half(&f, &h, 1);
                    exr_wr_u16(src + base + 2u * (size_t)x, h);
                } else if (types[c] == EXR_PIXEL_FLOAT) {
                    exr_wr_f32(src + base + 4u * (size_t)x, f);
                } else {
                    exr_wr_u32(src + base + 4u * (size_t)x,
                               (uint32_t)((l * 31 + c * 17 + x) % 127));
                }
            }
        }
    {
        int r = -1, g = -1, b = -1, y = -1;
        for (int c = 0; c < nch; ++c) {
            if (types[c] != EXR_PIXEL_HALF && types[c] != EXR_PIXEL_FLOAT) continue;
            if (names[c] == 'R') r = c;
            else if (names[c] == 'G') g = c;
            else if (names[c] == 'B') b = c;
            else if (names[c] == 'Y') y = c;
        }
        if (r >= 0 && g >= 0 && b >= 0) { col[0]=r; col[1]=g; col[2]=b; ncol=3; }
        else if (y >= 0) { col[0]=y; ncol=1; }
    }
    if (ncol != 1 && ncol != 3) goto done;
    all = (uint8_t *)calloc((size_t)width * lines * (size_t)ncol * 4u, 1);
    if (!all) goto done;
    float *px = (float *)all;
    for (int l = 0; l < lines; ++l)
        for (int x = 0; x < width; ++x)
            for (int k = 0; k < ncol; ++k) {
                int c = col[k];
                uint8_t *at = src + (size_t)l * row_total + off[c];
                float f;
                if (types[c] == EXR_PIXEL_HALF) {
                    uint16_t h = exr_rd_u16(at + 2u * (size_t)x);
                    exr_half_to_float(&h, &f, 1);
                } else {
                    f = exr_rd_f32(at + 4u * (size_t)x);
                }
                px[((size_t)l * width + x) * ncol + k] = f;
            }
    exr_result rc = exr_jxl_encode_lossy(exr_default_allocator(), px,
        (uint32_t)width, (uint32_t)lines, (uint32_t)ncol, distance, &lossy);
    if (!EXR_OK(rc) || !lossy.data) goto done;
    g0 = (uint16_t *)calloc((size_t)width * lines * 2u * (size_t)nch, sizeof(uint16_t));
    g1 = (uint16_t *)calloc((size_t)width * lines * (size_t)nch, sizeof(uint16_t));
    g2 = (float *)calloc((size_t)width * lines * (size_t)nch, sizeof(float));
    if (!g0 || !g1 || !g2) goto done;
    for (int c = 0; c < nch; ++c) {
        int is_col = 0;
        for (int k = 0; k < ncol; ++k) if (col[k] == c) is_col = 1;
        if (is_col) continue;
        size_t es = types[c] == EXR_PIXEL_HALF ? 2u : 4u;
        for (int l = 0; l < lines; ++l) {
            uint8_t *at = src + (size_t)l * row_total + off[c];
            if (types[c] == EXR_PIXEL_UINT) {
                size_t start = r0;
                if (l == 0) r0 += 2u * (size_t)lines;
                for (int x = 0; x < width; ++x) {
                    uint32_t v = exr_rd_u32(at + 4u * (size_t)x);
                    g0[(start + (size_t)l) * width + (size_t)x] = (uint16_t)(v >> 16);
                    g0[(start + (size_t)lines + (size_t)l) * width + (size_t)x] = (uint16_t)v;
                }
            } else if (types[c] == EXR_PIXEL_HALF) {
                size_t start = r1;
                if (l == 0) r1 += (size_t)lines;
                for (int x = 0; x < width; ++x)
                    g1[(start + (size_t)l) * width + (size_t)x] = exr_rd_u16(at + 2u * (size_t)x);
            } else {
                size_t start = r2;
                if (l == 0) r2 += (size_t)lines;
                for (int x = 0; x < width; ++x)
                    g2[(start + (size_t)l) * width + (size_t)x] = exr_rd_f32(at + 4u * (size_t)x);
            }
        }
        (void)es;
    }
    if (r0) {
        size_t cap = nanojpxl_encode_bound((uint32_t)width, (uint32_t)r0);
        s0 = (uint8_t *)malloc(cap);
        if (!s0 || nanojpxl_encode_gray16(s0, cap, &len0, g0, (uint32_t)width,
                                           (uint32_t)r0, (size_t)width) != NANOJPXL_OK) goto done;
    }
    if (r1) {
        size_t cap = nanojpxl_encode_bound((uint32_t)width, (uint32_t)r1);
        s1 = (uint8_t *)malloc(cap);
        if (!s1 || nanojpxl_encode_float16(s1, cap, &len1, g1, (uint32_t)width,
                                            (uint32_t)r1, (size_t)width) != NANOJPXL_OK) goto done;
    }
    if (r2) {
        size_t cap = nanojpxl_encode_bound_float32((uint32_t)width, (uint32_t)r2);
        s2 = (uint8_t *)malloc(cap);
        if (!s2 || nanojpxl_encode_float32(s2, cap, &len2, g2, (uint32_t)width,
                                            (uint32_t)r2, (size_t)width) != NANOJPXL_OK) goto done;
    }
    {
        size_t cap = 32u + lossy.size + len0 + len1 + len2;
        size_t at = 0;
        chunk = (uint8_t *)malloc(cap);
        if (!chunk) goto done;
        put_u32_buf(chunk, &at, 0x4C584A54u);
        put_u32_buf(chunk, &at, 3u);
        put_u32_buf(chunk, &at, 2u);
        put_u32_buf(chunk, &at, (uint32_t)ncol);
        for (int k = 0; k < ncol; ++k) put_u32_buf(chunk, &at, (uint32_t)col[k]);
        put_u32_buf(chunk, &at, (uint32_t)lossy.size);
        memcpy(chunk + at, lossy.data, lossy.size); at += lossy.size;
        if (len0) { put_u32_buf(chunk,&at,(uint32_t)len0); memcpy(chunk+at,s0,len0); at+=len0; }
        if (len1) { put_u32_buf(chunk,&at,(uint32_t)len1); memcpy(chunk+at,s1,len1); at+=len1; }
        if (len2) { put_u32_buf(chunk,&at,(uint32_t)len2); memcpy(chunk+at,s2,len2); at+=len2; }
        memset(&ctx, 0, sizeof(ctx));
        ctx.compression = EXR_COMPRESSION_JXL;
        ctx.channels = ch; ctx.num_channels = nch;
        ctx.width = width; ctx.num_lines = lines;
        dec = (uint8_t *)calloc(total, 1);
        if (!dec || !EXR_OK(exr_jxl_decompress(&ctx, chunk, at, dec, total))) goto done;
        printf("L %d %d %d", width, lines, nch);
        for (int c = 0; c < nch; ++c)
            printf(" %02x %d 1 1", (unsigned)(unsigned char)names[c], (int)types[c]);
        putchar(' ');
        hex(chunk, at);
        putchar('\n');
        ret = 1;
    }
done:
    exr_free(exr_default_allocator(), lossy.data);
    free(src); free(all); free(chunk); free(dec);
    free(g0); free(g1); free(g2); free(s0); free(s1); free(s2);
    return ret;
}

int main(void) {
    static const exr_pixel_type t1[4] = {EXR_PIXEL_HALF, EXR_PIXEL_FLOAT, EXR_PIXEL_FLOAT, EXR_PIXEL_FLOAT};
    static const int one[4] = {1, 1, 1, 1};
    static const exr_pixel_type t2[2] = {EXR_PIXEL_FLOAT, EXR_PIXEL_HALF};
    static const exr_pixel_type t3[4] = {EXR_PIXEL_FLOAT, EXR_PIXEL_HALF, EXR_PIXEL_HALF, EXR_PIXEL_HALF};
    static const int ysub[4] = {2, 1, 1, 1};
    int n = 0;
    n += one_case(128, 4, 4, "ABGR", t1, one, one, 2.0f);
    n += one_case(128, 4, 2, "YZ", t2, one, one, 2.0f);
    n += one_case(128, 4, 4, "ABGR", t3, one, one, 3.0f);
    n += one_case(128, 4, 4, "ABGR", t1, one, ysub, 2.0f);
    {
        static const exr_pixel_type ty[3] = {EXR_PIXEL_HALF, EXR_PIXEL_FLOAT, EXR_PIXEL_UINT};
        static const exr_pixel_type tr[4] = {EXR_PIXEL_HALF, EXR_PIXEL_FLOAT, EXR_PIXEL_FLOAT, EXR_PIXEL_FLOAT};
        n += one_body2_case(128, 4, 3, "AYZ", ty, 2.0f);
        n += one_body2_case(128, 4, 4, "ABGR", tr, 2.0f);
    }
    fprintf(stderr, "jxl_lossy_vectors: %d vectors\n", n);
    return n > 0 ? 0 : 1;
}
