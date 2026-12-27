/*
 * tocio - LUT1D / LUT3D per-pixel apply (trilinear + tetrahedral) and the
 * fixed-function dispatch stub. LUT math mirrors src/exr_color.c.
 *
 * Reimplemented from OpenColorIO (BSD-3-Clause).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_lut.h"

static float lerpf(float a, float b, float t) { return a + (b - a) * t; }

/* __counted_by on the definitions (the toc_internal.h prototypes carry no
 * bounds): px holds ch floats, ch is 3 or 4 (callers pass 3 or 4). */
/* Binary16 truncation toward zero of |x| (magnitude floor), with overflow
 * clamped to the largest finite half (0x7bff). */
static unsigned half_magnitude_floor(float x) {
    uint32_t u = toc_float_bits(x) & 0x7fffffffu;
    unsigned ef = (u >> 23) & 0xffu;
    int e = (int)ef - 127;
    uint32_t mant = u & 0x7fffffu;
    if (ef == 0xffu || e > 15) return 0x7bffu;
    if (e >= -14) return (unsigned)((e + 15) << 10) | (mant >> 13);
    if (e < -25) return 0u;
    {
        unsigned shift = (unsigned)(-e - 1);
        if (shift > 23u) return 0u;
        return (mant | 0x800000u) >> shift;
    }
}

/* CLF halfDomain LUT1D: find the half-value bracket [h0, h1] around x and
 * linearly interpolate the corresponding table entries. */
static void lut1d_half_pixel(const toc_lut1d *L, const float *__counted_by(cnt) data,
                             size_t cnt, float *__counted_by(ch) px, int ch) {
    int c, n = ch < 3 ? ch : 3;
    size_t stride = (size_t)(L->channels == 1 ? 1 : 3);
    for (c = 0; c < n; ++c) {
        float x = px[c], v0, v1, t;
        unsigned h0, b0, b1;
        size_t i0, i1;
        if ((toc_float_bits(x) >> 31) != 0u) {
            h0 = half_magnitude_floor(-x);
            b0 = 0x8000u | h0;
            b1 = 0x8000u | (h0 < 0x7bffu ? h0 + 1u : h0);
        } else {
            h0 = half_magnitude_floor(x);
            b0 = h0;
            b1 = h0 < 0x7bffu ? h0 + 1u : h0;
        }
        i0 = (size_t)b0 * stride;
        i1 = (size_t)b1 * stride;
        if (i0 + stride > cnt || i1 + stride > cnt) continue;
        v0 = toc_half_bits_to_f32(b0);
        v1 = toc_half_bits_to_f32(b1);
        t = (v1 != v0) ? (x - v0) / (v1 - v0) : 0.0f;
        if (!(t > 0.0f)) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        px[c] = data[i0 + (size_t)c] + t * (data[i1 + (size_t)c] - data[i0 + (size_t)c]);
    }
}

/* CLF hueAdjust="dw3": preserve the input hue (the middle-channel fraction of
 * input chroma) in the LUT1D output. Order3 mirrors OpenColorIO's
 * Lut1DOpCPU.cpp table, including its strict `>` tie-breaking. */
static void hue_dw3_apply(const float in[3], float *__counted_by(ch) out, int ch) {
    int mx, md, mn;
    float orig_chroma, hue_factor, new_chroma;
    if (ch < 3) return;
    if (in[0] > in[1]) {
        if (in[1] > in[2]) { mx = 0; md = 1; mn = 2; }
        else if (in[0] > in[2]) { mx = 0; md = 2; mn = 1; }
        else { mx = 2; md = 0; mn = 1; }
    } else {
        if (in[1] > in[2]) {
            if (in[0] > in[2]) { mx = 1; md = 0; mn = 2; }
            else { mx = 1; md = 2; mn = 0; }
        } else { mx = 2; md = 1; mn = 0; }
    }
    orig_chroma = in[mx] - in[mn];
    hue_factor = (orig_chroma == 0.0f) ? 0.0f : (in[md] - in[mn]) / orig_chroma;
    new_chroma = out[mx] - out[mn];
    out[md] = hue_factor * new_chroma + out[mn];
}

void toc_lut1d_apply_pixel(const toc_op *op, float *__counted_by(ch) px, int ch) {
    const toc_lut1d *L = &op->lut1d;
    size_t cnt0 = toc_sc_lut1d_count(L);
    float in_rgb[3] = {0.0f, 0.0f, 0.0f};
    if (L->hue_adjust && ch >= 3) {
        in_rgb[0] = px[0];
        in_rgb[1] = px[1];
        in_rgb[2] = px[2];
    }
    if (op->kind == TOC_OP_LUT1D_HALF) {
        const float *_Nullable data = toc_sc_lut1d_data(L, cnt0);
        if (L->length < 2 || !data || cnt0 / (size_t)(L->channels == 1 ? 1 : 3) < 65536u)
            return;
        lut1d_half_pixel(L, data, cnt0, px, ch);
        if (L->hue_adjust) hue_dw3_apply(in_rgb, px, ch);
        return;
    }
    int N = L->length, c, n = ch < 3 ? ch : 3;
    float den = L->domain_max - L->domain_min;
    size_t cnt = toc_sc_lut1d_count(L);
    const float *_Nullable data = toc_sc_lut1d_data(L, cnt);
    if (N < 2 || !data) return;
    /* samples: length (channels==1) or length*3 interleaved */
    if (L->channels != 1 && cnt / 3u < (size_t)N) return;
    for (c = 0; c < n; ++c) {
        float u = (den != 0.0f) ? (px[c] - L->domain_min) / den : 0.0f;
        float g, f, a, b;
        int i;
        if (!(u > 0.0f)) u = 0.0f;
        if (u > 1.0f) u = 1.0f;
        g = u * (float)(N - 1);
        i = (int)g;
        if (i >= N - 1) i = N - 2;
        f = g - (float)i;
        if (L->channels == 1) {
            a = data[i];
            b = data[i + 1];
        } else {
            a = data[(size_t)i * 3 + (size_t)c];
            b = data[((size_t)i + 1) * 3 + (size_t)c];
        }
        px[c] = (L->interp == TOC_INTERP_NEAREST) ? (f < 0.5f ? a : b)
                                                  : lerpf(a, b, f);
    }
    if (L->hue_adjust) hue_dw3_apply(in_rgb, px, ch);
}

/* Index of the first float of cell (ir, ig, ib) in the N^3*3 sample array. */
static size_t cell(int N, int ir, int ig, int ib) {
    return (((size_t)ib * (size_t)N + (size_t)ig) * (size_t)N + (size_t)ir) * 3;
}

void toc_lut3d_apply_pixel(const toc_op *op, float *__counted_by(ch) px, int ch) {
    const toc_lut3d *L = &op->lut3d;
    int N = L->size, c;
    int ic[3];
    float f[3];
    size_t cnt = toc_sc_lut3d_count(L);
    const float *_Nullable d = toc_sc_lut3d_data(L, cnt);
    if (N < 2 || !d || ch < 3) return;
    for (c = 0; c < 3; ++c) {
        float den = L->domain_max[c] - L->domain_min[c];
        float u = (den != 0.0f) ? (px[c] - L->domain_min[c]) / den : 0.0f;
        float g;
        if (!(u > 0.0f)) u = 0.0f;
        if (u > 1.0f) u = 1.0f;
        g = u * (float)(N - 1);
        ic[c] = (int)g;
        if (ic[c] >= N - 1) ic[c] = N - 2;
        f[c] = g - (float)ic[c];
    }
    if (op->lut3d.interp == TOC_INTERP_TETRAHEDRAL) {
        int ir = ic[0], ig = ic[1], ib = ic[2], k;
        float fr = f[0], fg = f[1], fb = f[2];
        size_t c000 = cell(N, ir, ig, ib);
        size_t c111 = cell(N, ir + 1, ig + 1, ib + 1);
        size_t p100 = cell(N, ir + 1, ig, ib);
        size_t p010 = cell(N, ir, ig + 1, ib);
        size_t p001 = cell(N, ir, ig, ib + 1);
        size_t p110 = cell(N, ir + 1, ig + 1, ib);
        size_t p101 = cell(N, ir + 1, ig, ib + 1);
        size_t p011 = cell(N, ir, ig + 1, ib + 1);
        for (k = 0; k < 3; ++k) {
            size_t K = (size_t)k;
            float v;
            if (fr >= fg && fg >= fb)
                v = d[c000 + K] + fr * (d[p100 + K] - d[c000 + K]) +
                    fg * (d[p110 + K] - d[p100 + K]) + fb * (d[c111 + K] - d[p110 + K]);
            else if (fr >= fb && fb >= fg)
                v = d[c000 + K] + fr * (d[p100 + K] - d[c000 + K]) +
                    fb * (d[p101 + K] - d[p100 + K]) + fg * (d[c111 + K] - d[p101 + K]);
            else if (fb >= fr && fr >= fg)
                v = d[c000 + K] + fb * (d[p001 + K] - d[c000 + K]) +
                    fr * (d[p101 + K] - d[p001 + K]) + fg * (d[c111 + K] - d[p101 + K]);
            else if (fg >= fr && fr >= fb)
                v = d[c000 + K] + fg * (d[p010 + K] - d[c000 + K]) +
                    fr * (d[p110 + K] - d[p010 + K]) + fb * (d[c111 + K] - d[p110 + K]);
            else if (fg >= fb && fb >= fr)
                v = d[c000 + K] + fg * (d[p010 + K] - d[c000 + K]) +
                    fb * (d[p011 + K] - d[p010 + K]) + fr * (d[c111 + K] - d[p011 + K]);
            else
                v = d[c000 + K] + fb * (d[p001 + K] - d[c000 + K]) +
                    fg * (d[p011 + K] - d[p001 + K]) + fr * (d[c111 + K] - d[p011 + K]);
            px[k] = v;
        }
    } else { /* trilinear */
        size_t c0[8];
        float c00[3], c01[3], c10[3], c11[3], a[3], bb[3];
        int k;
        c0[0] = cell(N, ic[0], ic[1], ic[2]);
        c0[1] = cell(N, ic[0] + 1, ic[1], ic[2]);
        c0[2] = cell(N, ic[0], ic[1] + 1, ic[2]);
        c0[3] = cell(N, ic[0] + 1, ic[1] + 1, ic[2]);
        c0[4] = cell(N, ic[0], ic[1], ic[2] + 1);
        c0[5] = cell(N, ic[0] + 1, ic[1], ic[2] + 1);
        c0[6] = cell(N, ic[0], ic[1] + 1, ic[2] + 1);
        c0[7] = cell(N, ic[0] + 1, ic[1] + 1, ic[2] + 1);
        for (k = 0; k < 3; ++k) {
            size_t K = (size_t)k;
            c00[k] = lerpf(d[c0[0] + K], d[c0[1] + K], f[0]);
            c01[k] = lerpf(d[c0[4] + K], d[c0[5] + K], f[0]);
            c10[k] = lerpf(d[c0[2] + K], d[c0[3] + K], f[0]);
            c11[k] = lerpf(d[c0[6] + K], d[c0[7] + K], f[0]);
            a[k] = lerpf(c00[k], c10[k], f[1]);
            bb[k] = lerpf(c01[k], c11[k], f[1]);
            px[k] = lerpf(a[k], bb[k], f[2]);
        }
    }
}

/* toc_fixedfunc_apply_pixel is defined in toc_builtins.c. */
