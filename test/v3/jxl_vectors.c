/* JPEG XL lossless chunk framing/rounding vectors for lean/Exr/Jxl.lean.
 *
 * Format:
 *   J <version> <width> <lines> <ptype> <keep> <src_hex> <dec_hex> <chunk_hex>
 * ptype: 0 UINT, 1 HALF, 2 FLOAT. The chunk must be a compressed TJXL chunk
 * (raw fallback cases are skipped).
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "exr_internal.h"
#include "exr_codec_ctx.h"
#include "exr_out_buf.h"

static void hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        putchar(d[p[i] >> 4]);
        putchar(d[p[i] & 15]);
    }
}

static int one_case(int ptype, int keep) {
    enum { W = 128, H = 4 };
    const size_t es = ptype == 1 ? 2u : 4u;
    const size_t n = (size_t)W * H * es;
    exr_channel ch;
    exr_codec_ctx ctx;
    uint8_t *src = (uint8_t *)calloc(n, 1);
    uint8_t *dec = (uint8_t *)calloc(n, 1);
    exr_out_buf out = {0};
    exr_result rc;
    if (!src || !dec) return 0;
    memset(&ch, 0, sizeof(ch));
    strcpy(ch.name, "A");
    ch.pixel_type = (exr_pixel_type)ptype;
    ch.x_sampling = ch.y_sampling = 1;
    memset(&ctx, 0, sizeof(ctx));
    ctx.compression = EXR_COMPRESSION_JXL;
    ctx.channels = &ch;
    ctx.num_channels = 1;
    ctx.width = W;
    ctx.num_lines = H;
    ctx.jxl_mantissa_bits = keep;
    for (size_t i = 0; i < n; i += es) {
        uint32_t v;
        if (ptype == 0) {
            static const uint32_t pat[8] = {0, 1, 2, 7, 16, 255, 65537, 0x12345678u};
            v = pat[(i / es) % 8];
        } else if (ptype == 1) {
            v = 0x3c00u + (((uint32_t)(i / es) * 37u) & 0x3ffu);
            if (((i / es) % 11) == 0) v |= 0x8000u;
        } else {
            v = 0x3f800000u | (((uint32_t)(i / es) * 0x10203u) & 0x7fffffu);
            if (((i / es) % 11) == 0) v |= 0x80000000u;
        }
        if (es == 2) exr_wr_u16(src + i, (uint16_t)v);
        else exr_wr_u32(src + i, v);
    }
    rc = exr_jxl_compress(&ctx, src, n, &out);
    if (!EXR_OK(rc) || !out.data || out.size < 8 ||
        exr_rd_u32(out.data) != 0x4C584A54u) {
        exr_free(exr_default_allocator(), out.data);
        free(src); free(dec);
        return 0;
    }
    rc = exr_jxl_decompress(&ctx, out.data, out.size, dec, n);
    if (!EXR_OK(rc)) {
        exr_free(exr_default_allocator(), out.data);
        free(src); free(dec);
        return 0;
    }
    printf("J %u %d %d %d %d ", exr_rd_u32(out.data + 4), W, H, ptype, keep);
    hex(src, n); putchar(' ');
    hex(dec, n); putchar(' ');
    hex(out.data, out.size); putchar('\n');
    exr_free(exr_default_allocator(), out.data);
    free(src); free(dec);
    return 1;
}

int main(void) {
    static const int keeps[] = {0, 1, 5, 9, 10, 22, 23, 24};
    int count = 0;
    for (int pt = 0; pt < 3; ++pt)
        for (size_t k = 0; k < sizeof(keeps) / sizeof(keeps[0]); ++k)
            count += one_case(pt, keeps[k]);
    fprintf(stderr, "jxl_vectors: %d vectors\n", count);
    return count > 0 ? 0 : 1;
}
