/*
 * TinyEXR - B44 / B44A codec (lossy 4x4 block, HALF channels only).
 *
 * The 4x4 block unpack and the exp/log perceptual tables follow the
 * well-tested decoder in the legacy single-header tinyexr (which matches
 * OpenEXR). Output is emitted in the canonical scanline-block layout so the
 * shared scatter step can place it.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_out_buf.h"
#include "exr_internal.h"
#include "exr_safec_helpers.h"
#if defined(_MSC_VER)
#include <intrin.h>
#endif

/* ---- perceptual tables (computed once, on first use) -----------------------
 * The two half-indexed tables (convertFromLinear / convertToLinear) are built
 * at runtime into .bss so no large precomputed array is baked into the object.
 * To keep the core freestanding (no <math.h>), exp/log are implemented here in
 * double precision; they reproduce libm's results bit-for-bit after the f2h
 * quantization for the entire half domain (verified vs libm over all 65536
 * entries; see the b44 table test in test_exr_v3.c).
 * ------------------------------------------------------------------------- */

/* Written by the elected initializer and read after its release store. */
__unsafe static uint16_t g_b44_exp_table[65536];
__unsafe static uint16_t g_b44_log_table[65536];
static exr_atomic_long g_b44_tables_ready = 0;

static float b44_h2f(uint16_t h) {
    union { uint32_t i; float f; } u;
    int s = (h >> 15) & 1, e = (h >> 10) & 0x1f, m = h & 0x3ff;
    if (e == 0) {
        if (m == 0) { u.i = (uint32_t)s << 31; return u.f; }
        {
            float f = (float)m / 1024.0f * (1.0f / 16384.0f);
            return s ? -f : f;
        }
    } else if (e == 31) {
        u.i = ((uint32_t)s << 31) | 0x7f800000u | ((uint32_t)m << 13);
        return u.f;
    }
    u.i = ((uint32_t)s << 31) | ((uint32_t)(e + 112) << 23) | ((uint32_t)m << 13);
    return u.f;
}

static uint16_t b44_f2h(float f) {
    union { uint32_t i; float f; } u;
    int s, e, m;
    u.f = f;
    s = (int)((u.i >> 31) & 1);
    e = (int)((u.i >> 23) & 0xff);
    m = (int)(u.i & 0x7fffff);
    if (e == 0) return (uint16_t)(s << 15);
    if (e == 255) return (uint16_t)((s << 15) | 0x7c00 | (m >> 13));
    if (e < 113) {
        if (e < 103) return (uint16_t)(s << 15);
        m = (m | 0x800000) >> (114 - e);
        return (uint16_t)((s << 15) | (m >> 13));
    }
    if (e > 142) return (uint16_t)((s << 15) | 0x7c00);
    return (uint16_t)((s << 15) | ((e - 112) << 10) | (m >> 13));
}

/* 2^k as a double (normal + subnormal range). The B44 table domain keeps k well
 * inside [-1022,1023]; the clamps just keep the bit math defined at the edges. */
static double b44_scale2(int k) {
    union { uint64_t b; double d; } u;
    if (k > 1023) k = 1023;
    if (k < -1074) return 0.0;
    if (k >= -1022) { u.b = (uint64_t)(k + 1023) << 52; return u.d; }
    u.b = (uint64_t)(k + 54 + 1023) << 52;
    return u.d * 0x1p-54;
}

/* exp(x): range-reduce x = k*ln2 + r, Taylor on r in [-ln2/2, ln2/2]. */
static double b44_exp(double x) {
    const double INV_LN2 = 1.4426950408889634;
    const double LN2_HI = 6.93145751953125e-1, LN2_LO = 1.42860682030941723212e-6;
    int k;
    double r, r2, p;
    if (x != x) return x; /* NaN */
    k = (int)(x * INV_LN2 + (x < 0 ? -0.5 : 0.5));
    r = (x - (double)k * LN2_HI) - (double)k * LN2_LO;
    r2 = r * r;
    p = r + r2 * (0.5 + r * (1.0 / 6 + r * (1.0 / 24 + r * (1.0 / 120 +
        r * (1.0 / 720 + r * (1.0 / 5040 + r * (1.0 / 40320 + r * (1.0 / 362880))))))));
    return (1.0 + p) * b44_scale2(k);
}

/* log(x), x > 0: x = m*2^e with m in [1,2); log via atanh series of (m-1)/(m+1). */
static double b44_log(double x) {
    union { uint64_t b; double d; } u;
    int e;
    double m, f, f2, s;
    const double LN2 = 0.6931471805599453;
    if (x <= 0.0) return -1.0e308; /* unreachable: caller guards x>0 */
    u.d = x;
    if (((u.b >> 52) & 0x7ff) == 0) { u.d = x * 0x1p54; e = -54; } else { e = 0; }
    e += (int)((u.b >> 52) & 0x7ff) - 1023;
    u.b = (u.b & 0x000fffffffffffffULL) | 0x3ff0000000000000ULL;
    m = u.d;
    if (m > 1.4142135623730951) { m *= 0.5; e++; }
    f = (m - 1.0) / (m + 1.0);
    f2 = f * f;
    s = f * (2.0 + f2 * (2.0 / 3 + f2 * (2.0 / 5 + f2 * (2.0 / 7 + f2 * (2.0 / 9 +
        f2 * (2.0 / 11 + f2 * (2.0 / 13)))))));
    return (double)e * LN2 + s;
}

__unsafe static void b44_init_tables(void) {
    int i;
    int owner = exr_once_begin(&g_b44_tables_ready);
    if (owner <= 0) {
        if (owner < 0) while (exr_once_load(&g_b44_tables_ready) != 2) {}
        return;
    }
    for (i = 0; i < 65536; ++i) {
        uint16_t x = (uint16_t)i;
        /* expTable: convertFromLinear (decode for p_linear channels) */
        if ((x & 0x7c00) == 0x7c00)
            g_b44_exp_table[i] = 0;
        else if (x >= 0x558c && x < 0x8000)
            g_b44_exp_table[i] = 0x7bff;
        else
            g_b44_exp_table[i] = b44_f2h((float)b44_exp((double)b44_h2f(x) / 8.0));
        /* logTable: convertToLinear */
        if ((x & 0x7c00) == 0x7c00) {
            g_b44_log_table[i] = 0;
        } else if (x > 0x8000) {
            g_b44_log_table[i] = 0;
        } else {
            float ff = b44_h2f(x);
            if (ff <= 0.0f)
                g_b44_log_table[i] = 0;
            else
                g_b44_log_table[i] = b44_f2h((float)(8.0 * b44_log((double)ff)));
        }
    }
    exr_once_finish(&g_b44_tables_ready);
}

/* Internal hook for the table-correctness test (forces init, returns tables). */
const uint16_t *__counted_by(65536) exr_b44_debug_table(int logarithmic) {
    b44_init_tables();
    if (logarithmic) return g_b44_log_table;
    return g_b44_exp_table;
}

/* ---- block unpack (matches OpenEXR unpack14 / unpack3) --------------------- */

static void b44_unpack14(uint16_t dst[16], const uint8_t s[14]) {
    uint16_t s0 = (uint16_t)(((uint16_t)s[0] << 8) | s[1]);
    unsigned shift = s[2] >> 2;
    unsigned bias = 0x20u << shift;
    uint16_t v[16];
#define ACC(prev, six) \
    (uint16_t)((uint32_t)(prev) + (uint32_t)((six) & 0x3fu) * (1u << shift) - bias)
    v[0] = s0;
    v[4] = ACC(v[0], (((uint32_t)s[2] << 4) | ((uint32_t)s[3] >> 4)));
    v[8] = ACC(v[4], (((uint32_t)s[3] << 2) | ((uint32_t)s[4] >> 6)));
    v[12] = ACC(v[8], (uint32_t)s[4]);
    v[1] = ACC(v[0], (uint32_t)(s[5] >> 2));
    v[5] = ACC(v[4], (((uint32_t)s[5] << 4) | ((uint32_t)s[6] >> 4)));
    v[9] = ACC(v[8], (((uint32_t)s[6] << 2) | ((uint32_t)s[7] >> 6)));
    v[13] = ACC(v[12], (uint32_t)s[7]);
    v[2] = ACC(v[1], (uint32_t)(s[8] >> 2));
    v[6] = ACC(v[5], (((uint32_t)s[8] << 4) | ((uint32_t)s[9] >> 4)));
    v[10] = ACC(v[9], (((uint32_t)s[9] << 2) | ((uint32_t)s[10] >> 6)));
    v[14] = ACC(v[13], (uint32_t)s[10]);
    v[3] = ACC(v[2], (uint32_t)(s[11] >> 2));
    v[7] = ACC(v[6], (((uint32_t)s[11] << 4) | ((uint32_t)s[12] >> 4)));
    v[11] = ACC(v[10], (((uint32_t)s[12] << 2) | ((uint32_t)s[13] >> 6)));
    v[15] = ACC(v[14], (uint32_t)s[13]);
#undef ACC
    {
        int i;
        for (i = 0; i < 16; ++i) {
            if (v[i] & 0x8000)
                dst[i] = (uint16_t)(v[i] & 0x7fff);
            else
                dst[i] = (uint16_t)(~v[i]);
        }
    }
}

static void b44_unpack3(uint16_t dst[16], const uint8_t s[3]) {
    uint16_t t = (uint16_t)(((uint16_t)s[0] << 8) | s[1]);
    uint16_t h = (t & 0x8000) ? (uint16_t)(t & 0x7fff) : (uint16_t)(~t);
    int i;
    for (i = 0; i < 16; ++i) dst[i] = h;
}

/* The channel layout holds offsets into one scratch allocation. */
typedef struct {
    size_t offset, width, height, stride, row_bytes, bytes, columns, rows, emitted;
    int sampling, half, linear;
} b44_channel;

__unsafe static b44_channel *_Owned _Nullable __counted_by(n)
b44_alloc_channels(const exr_allocator *a, size_t n) {
    size_t bytes;
    if (exr_mul_ovf(n, sizeof(b44_channel), &bytes)) return NULL;
    b44_channel *p = (b44_channel *)exr_calloc(a, n, sizeof(b44_channel));
    __unsafe {
        return __unsafe_forge_bidi_indexable(b44_channel *, p, bytes);
    }
}

__unsafe static exr_result b44_layout(const exr_codec_ctx *ctx,
    b44_channel *__counted_by(nc) layout, size_t nc, int decode,
    size_t canonical_size, size_t *scratch_size, size_t *packed_size) {
    int64_t xmax = (int64_t)ctx->x + ctx->width - 1;
    int64_t ymax = (int64_t)ctx->y + ctx->num_lines - 1;
    size_t total = 0, packed = 0, canonical = 0;
    int need_tables = 0;
    const exr_channel *channels;
    __unsafe {
        channels = __unsafe_forge_bidi_indexable(const exr_channel *, ctx->channels,
                                                   nc * sizeof(exr_channel));
    }
    for (size_t c = 0; c < nc; ++c) {
        const exr_channel *src = channels + c;
        b44_channel *ch = layout + c;
        size_t height, raw_bytes, contribution;
        if (src->x_sampling <= 0 || src->y_sampling <= 0) return EXR_ERROR_CORRUPT;
        ch->width = (size_t)exr_num_samples(ctx->x, xmax, src->x_sampling);
        ch->height = (size_t)exr_num_samples(ctx->y, ymax, src->y_sampling);
        ch->sampling = src->y_sampling;
        ch->half = src->pixel_type == EXR_PIXEL_HALF;
        ch->linear = src->p_linear;
        ch->offset = total;
        ch->emitted = 0;
        ch->columns = ch->width / 4 + (ch->width % 4 != 0);
        ch->rows = ch->height / 4 + (ch->height % 4 != 0);
        if (exr_mul_ovf(ch->width, ch->half ? 2 : 4, &ch->row_bytes) ||
            exr_mul_ovf(ch->row_bytes, ch->height, &raw_bytes) ||
            exr_add_ovf(canonical, raw_bytes, &canonical))
            return EXR_ERROR_CORRUPT;
        ch->stride = ch->row_bytes;
        height = ch->height;
        contribution = raw_bytes;
        if (ch->half) {
            size_t blocks;
            if (exr_mul_ovf(ch->columns, ch->rows, &blocks) ||
                exr_mul_ovf(blocks, 14, &contribution))
                return EXR_ERROR_CORRUPT;
            if (decode && (exr_mul_ovf(ch->columns, 8, &ch->stride) ||
                           exr_mul_ovf(ch->rows, 4, &height)))
                return EXR_ERROR_CORRUPT;
        }
        if (exr_mul_ovf(ch->stride, height, &ch->bytes) ||
            ((!decode || ch->half) && exr_add_ovf(total, ch->bytes, &total)) ||
            exr_add_ovf(packed, contribution, &packed))
            return EXR_ERROR_CORRUPT;
        if (ch->half && ch->linear) need_tables = 1;
    }
    if (canonical != canonical_size) return EXR_ERROR_CORRUPT;
    if (need_tables) b44_init_tables();
    *scratch_size = total;
    *packed_size = packed;
    return EXR_SUCCESS;
}

/* Move scanline rows between the canonical block and the channel planes.
 * On decode, non-HALF planes are already packed verbatim in encoded. */
static exr_result b44_reorder(const exr_codec_ctx *ctx,
    b44_channel *__counted_by(nc) layout, size_t nc,
    const uint8_t *__counted_by(in_size) input, size_t in_size,
    uint8_t *__counted_by(out_size) output, size_t out_size,
    const uint8_t *__counted_by_or_null(encoded_size) encoded, size_t encoded_size) {
    size_t pos = 0, n = encoded ? out_size : in_size;
    (void)encoded_size;
    for (int line = 0; line < ctx->num_lines; ++line) {
        int64_t y = (int64_t)ctx->y + line;
        for (size_t c = 0; c < nc; ++c) {
            b44_channel *ch = layout + c;
            if (y % ch->sampling != 0 || ch->row_bytes == 0) continue;
            if (ch->emitted >= ch->height || n - pos < ch->row_bytes)
                return EXR_ERROR_CORRUPT;
            size_t offset = ch->offset + ch->emitted++ * ch->stride;
            if (encoded && !ch->half) {
                memcpy(output + pos, encoded + offset, ch->row_bytes);
            } else if (encoded) {
                memcpy(output + pos, input + offset, ch->row_bytes);
            } else {
                memcpy(output + offset, input + pos, ch->row_bytes);
            }
            pos += ch->row_bytes;
        }
    }
    return pos == n ? EXR_SUCCESS : EXR_ERROR_CORRUPT;
}

exr_result exr_b44_decompress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size, int optimize_flat) {
    const exr_allocator *a = exr_safec_codec_allocator(ctx);
    if (ctx->num_channels <= 0 || ctx->width <= 0 || ctx->num_lines <= 0)
        return EXR_ERROR_CORRUPT;
    size_t nc = (size_t)ctx->num_channels, scratch_size, packed_size, pos = 0;
    b44_channel *_Owned _Nullable layout = b44_alloc_channels(a, nc);
    uint8_t *_Owned _Nullable scratch = NULL;
    exr_result rc;
    (void)optimize_flat; /* A marker in the stream identifies a flat block. */
    if (!layout) return EXR_ERROR_OUT_OF_MEMORY;
    rc = b44_layout(ctx, layout, nc, 1, dst_size, &scratch_size, &packed_size);
    if (!EXR_OK(rc)) goto done;
    scratch = exr_safec_malloc_u8(a, scratch_size ? scratch_size : 1);
    if (!scratch) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }

    for (size_t c = 0; c < nc; ++c) {
        b44_channel *ch = layout + c;
        if (!ch->half) {
            if (src_size - pos < ch->bytes) { rc = EXR_ERROR_CORRUPT; goto done; }
            ch->offset = pos;
            pos += ch->bytes;
            continue;
        }
        for (size_t by = 0; by < ch->rows; ++by) {
            for (size_t bx = 0; bx < ch->columns; ++bx) {
                uint16_t block[16];
                if (src_size - pos < 3) { rc = EXR_ERROR_CORRUPT; goto done; }
                if (src[pos + 2] >= (13 << 2)) {
                    b44_unpack3(block, src + pos);
                    pos += 3;
                } else {
                    if (src_size - pos < 14) { rc = EXR_ERROR_CORRUPT; goto done; }
                    b44_unpack14(block, src + pos);
                    pos += 14;
                }
                for (size_t dy = 0; dy < 4; ++dy) {
                    size_t offset = ch->offset + (by * 4 + dy) * ch->stride + bx * 8;
                    for (size_t dx = 0; dx < 4; ++dx) {
                        uint16_t v = block[dy * 4 + dx];
                        if (ch->linear) v = g_b44_exp_table[v];
                        exr_safec_wr_u16(scratch + offset + dx * 2, v);
                    }
                }
            }
        }
    }
    rc = b44_reorder(ctx, layout, nc, scratch, scratch_size, dst, dst_size, src, src_size);
done:
    exr_safec_free(a, scratch);
    exr_safec_free(a, layout);
    return rc;
}

/* ---- encode --------------------------------------------------------------- */

static int b44_shift_round(int x, int shift) {
    int a, b;
    x <<= 1;
    a = (1 << shift) - 1;
    shift += 1;
    b = (x >> shift) & 1;
    return (x + a + b) >> shift;
}

/* Pack a 4x4 block of HALF values into 14 bytes (or 3 for a flat block). */
static int b44_pack(uint8_t *__counted_by(14) out,
                    const uint16_t *__counted_by(16) blk, int flatfields) {
    int d[16], r[15], rMin, rMax, shift = -1, i;
    uint16_t t[16], tMax = 0;
    const int bias = 0x20;
    for (i = 0; i < 16; ++i) {
        if ((blk[i] & 0x7c00) == 0x7c00) t[i] = 0x8000;
        else if (blk[i] & 0x8000) t[i] = (uint16_t)~blk[i];
        else t[i] = (uint16_t)(blk[i] | 0x8000);
    }
    for (i = 0; i < 16; ++i) if (tMax < t[i]) tMax = t[i];
    /* Skip the shifts that cannot work. With D the largest difference between
     * two values that get differenced, a shift s with D >= 34 << s leaves some
     * |d[a] - d[b]| > D / 2^s - 1 >= 33, outside the 6-bit range. */
    {
        int widest = 0;
        for (i = 0; i < 12; ++i) { /* rows: three neighbours in each */
            int k = i + i / 3, delta = (int)t[k] - (int)t[k + 1];
            if (delta < 0) delta = -delta;
            if (widest < delta) widest = delta;
        }
        for (i = 0; i < 12; i += 4) { /* and down the first column */
            int delta = (int)t[i] - (int)t[i + 4];
            if (delta < 0) delta = -delta;
            if (widest < delta) widest = delta;
        }
        while ((widest >> (shift + 1)) >= 34) shift++;
    }
    do {
        shift += 1;
        for (i = 0; i < 16; ++i) d[i] = b44_shift_round(tMax - t[i], shift);
        r[0] = d[0] - d[4] + bias;   r[1] = d[4] - d[8] + bias;
        r[2] = d[8] - d[12] + bias;  r[3] = d[0] - d[1] + bias;
        r[4] = d[4] - d[5] + bias;   r[5] = d[8] - d[9] + bias;
        r[6] = d[12] - d[13] + bias; r[7] = d[1] - d[2] + bias;
        r[8] = d[5] - d[6] + bias;   r[9] = d[9] - d[10] + bias;
        r[10] = d[13] - d[14] + bias; r[11] = d[2] - d[3] + bias;
        r[12] = d[6] - d[7] + bias;  r[13] = d[10] - d[11] + bias;
        r[14] = d[14] - d[15] + bias;
        rMin = rMax = r[0];
        for (i = 1; i < 15; ++i) { if (rMin > r[i]) rMin = r[i]; if (rMax < r[i]) rMax = r[i]; }
    } while (rMin < 0 || rMax > 0x3f);

    if (rMin == bias && rMax == bias && flatfields) {
        out[0] = (uint8_t)(t[0] >> 8);
        out[1] = (uint8_t)t[0];
        out[2] = 0xfc;
        return 3;
    }
    t[0] = (uint16_t)(tMax - (uint16_t)(d[0] << shift)); /* exactmax */
    out[0] = (uint8_t)(t[0] >> 8);
    out[1] = (uint8_t)t[0];
    out[2] = (uint8_t)((shift << 2) | (r[0] >> 4));
    out[3] = (uint8_t)((r[0] << 4) | (r[1] >> 2));
    out[4] = (uint8_t)((r[1] << 6) | r[2]);
    out[5] = (uint8_t)((r[3] << 2) | (r[4] >> 4));
    out[6] = (uint8_t)((r[4] << 4) | (r[5] >> 2));
    out[7] = (uint8_t)((r[5] << 6) | r[6]);
    out[8] = (uint8_t)((r[7] << 2) | (r[8] >> 4));
    out[9] = (uint8_t)((r[8] << 4) | (r[9] >> 2));
    out[10] = (uint8_t)((r[9] << 6) | r[10]);
    out[11] = (uint8_t)((r[11] << 2) | (r[12] >> 4));
    out[12] = (uint8_t)((r[12] << 4) | (r[13] >> 2));
    out[13] = (uint8_t)((r[13] << 6) | r[14]);
    return 14;
}

exr_result exr_b44_compress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(n) block, size_t n, exr_out_buf *out, int optimize_flat) {
    const exr_allocator *a = exr_safec_codec_allocator(ctx);
    out->size = 0;
    if (ctx->num_channels <= 0 || ctx->width <= 0 || ctx->num_lines <= 0)
        return out->status = EXR_ERROR_CORRUPT;
    size_t nc = (size_t)ctx->num_channels, scratch_size, maxout, pos = 0;
    b44_channel *_Owned _Nullable layout = b44_alloc_channels(a, nc);
    uint8_t *_Owned _Nullable scratch = NULL, *_Owned _Nullable data = NULL;
    exr_result rc;
    if (!layout) return out->status = EXR_ERROR_OUT_OF_MEMORY;
    rc = b44_layout(ctx, layout, nc, 0, n, &scratch_size, &maxout);
    if (!EXR_OK(rc)) goto done;
    scratch = exr_safec_malloc_u8(a, scratch_size ? scratch_size : 1);
    data = exr_safec_malloc_u8(a, maxout ? maxout : 1);
    if (!scratch || !data) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
    rc = b44_reorder(ctx, layout, nc, block, n, scratch, scratch_size, NULL, 0);
    if (!EXR_OK(rc)) goto done;

    for (size_t c = 0; c < nc; ++c) {
        const b44_channel *ch = layout + c;
        if (!ch->half) {
            if (ch->bytes) memcpy(data + pos, scratch + ch->offset, ch->bytes);
            pos += ch->bytes;
            continue;
        }
        for (size_t by = 0; by < ch->rows; ++by) {
            for (size_t bx = 0; bx < ch->columns; ++bx) {
                uint16_t blk[16];
                for (size_t dy = 0; dy < 4; ++dy) {
                    size_t y = by * 4 + dy;
                    if (y >= ch->height) y = ch->height - 1;
                    size_t offset = ch->offset + y * ch->stride;
                    for (size_t dx = 0; dx < 4; ++dx) {
                        size_t x = bx * 4 + dx;
                        if (x >= ch->width) x = ch->width - 1;
                        uint16_t v = exr_safec_rd_u16(scratch + offset + x * 2);
                        blk[dy * 4 + dx] = ch->linear ? g_b44_log_table[v] : v;
                    }
                }
                pos += (size_t)b44_pack(data + pos, blk, optimize_flat);
            }
        }
    }

    if (pos >= n) {
        if (n) memcpy(data, block, n);
        pos = n;
    }
    (void)_Take(out->data);
    out->data = _Take(data);
    out->size = pos;
done:
    exr_safec_free(a, data);
    exr_safec_free(a, scratch);
    exr_safec_free(a, layout);
    return out->status = rc;
}
