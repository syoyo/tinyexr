/*
 * TinyEXR - colorspace conversion, transfer functions, and 3D LUT (util
 * module).
 *
 * Primary-conversion matrices are published constants (Bradford-adapted across
 * whitepoints at runtime). Transfer functions use hand-rolled, libm-free
 * exp2/log2/pow so the whole module stays in the freestanding core. Scalar
 * matrix apply is the dispatched mat3 reference.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_contracts.h"
#include "exr_safec_helpers.h"
#include "exr_safec_part.h"

/* ============================================================================
 * Hand-rolled transcendentals live in src/exr_math.c now (frozen fast tier,
 * shared deps/math/exr_math_impl.h). The helpers below keep the historical
 * names used by the transfer functions; their op order is unchanged.
 * ========================================================================== */
static float util_lnf(float x) { return exr_util_log2f(x) * 0.6931471805599453f; }
static float util_expf(float x) { return exr_util_exp2f(x * 1.4426950408889634f); }

/* ============================================================================
 * 3x3 matrix apply (scalar reference for the dispatched mat3 kernel)
 * ========================================================================== */
void exr_mat3_scalar(float *__counted_by(px * (size_t)ch) dst,
                     const float *__counted_by(px * (size_t)ch) src, size_t px,
                     int ch, const float *__counted_by(9) m) {
    size_t i;
    if (ch < 3) {
        if (dst != src) memmove(dst, src, px * (size_t)ch * sizeof(float));
        return;
    }
    for (i = 0; i < px; ++i) {
        const float *s = src + i * (size_t)ch;
        float *d = dst + i * (size_t)ch;
        float r = s[0], g = s[1], b = s[2];
        d[0] = m[0] * r + m[1] * g + m[2] * b;
        d[1] = m[3] * r + m[4] * g + m[5] * b;
        d[2] = m[6] * r + m[7] * g + m[8] * b;
        if (ch == 4) d[3] = s[3];
    }
}

/* exr_simd is written once by exr_simd_init (exr_once) before any use. */
__unsafe static void color_mat3(float *__counted_by(px * (size_t)ch) dst,
                                const float *__counted_by(px * (size_t)ch) src,
                                size_t px, int ch, const float *__counted_by(9) m) {
    exr_simd.mat3(dst, src, px, ch, m);
}

/* __counted_by on the definition (not annotated on the public header): the
 * caller passes pixel_count*channels floats in src and dst. */
exr_result exr_color_apply_matrix(float *_Nullable __counted_by_or_null(pixel_count * (size_t)channels) dst,
                                  const float *_Nullable __counted_by_or_null(pixel_count * (size_t)channels) src,
                                  size_t pixel_count, int channels,
                                  const float m[_Nullable 9]) {
    if (!dst || !src || !m || channels < 1 || channels > 4)
        return EXR_ERROR_INVALID_ARGUMENT;
    exr_simd_init();
    color_mat3(dst, src, pixel_count, channels, m);
    return EXR_SUCCESS;
}

/* ============================================================================
 * Primary matrices (row-major). RGB<->XYZ in each space's own whitepoint.
 * ========================================================================== */
/* whitepoint id per space: 0 = D65, 1 = ACES ~D60. */
static const int g_white_id[5] = {0, 0, 1, 1, 0};
static const float g_white_xyz[2][3] = {
    {0.95047f, 1.0f, 1.08883f},        /* D65 */
    {0.952646f, 1.0f, 1.008825f}       /* ACES ~D60 */
};

static const float g_rgb2xyz[5][9] = {
    /* sRGB / Rec.709 (D65) */
    {0.4123907993f, 0.3575843394f, 0.1804807884f,
     0.2126390059f, 0.7151686788f, 0.0721923154f,
     0.0193308187f, 0.1191947798f, 0.9505321522f},
    /* Rec.2020 (D65) */
    {0.6369580483f, 0.1446169036f, 0.1688809752f,
     0.2627002120f, 0.6779980715f, 0.0593017165f,
     0.0000000000f, 0.0280726930f, 1.0609850577f},
    /* ACES AP0 (~D60) */
    {0.9525523959f, 0.0000000000f, 0.0000936786f,
     0.3439664498f, 0.7281660966f, -0.0721325464f,
     0.0000000000f, 0.0000000000f, 1.0088251844f},
    /* ACES AP1 / ACEScg (~D60) */
    {0.6624541811f, 0.1340042065f, 0.1561876870f,
     0.2722287168f, 0.6740817658f, 0.0536895174f,
     -0.0055746495f, 0.0040607335f, 1.0103391003f},
    /* XYZ (identity) */
    {1, 0, 0, 0, 1, 0, 0, 0, 1}};

static const float g_xyz2rgb[5][9] = {
    /* XYZ(D65) -> sRGB/Rec.709 */
    {3.2409699419f, -1.5373831776f, -0.4986107603f,
     -0.9692436363f, 1.8759675015f, 0.0415550574f,
     0.0556300797f, -0.2039769589f, 1.0569715142f},
    /* XYZ(D65) -> Rec.2020 */
    {1.7166511880f, -0.3556707838f, -0.2533662814f,
     -0.6666843518f, 1.6164812366f, 0.0157685458f,
     0.0176398574f, -0.0427706133f, 0.9421031212f},
    /* XYZ -> AP0 */
    {1.0498110175f, 0.0000000000f, -0.0000974845f,
     -0.4959030231f, 1.3733130458f, 0.0982400361f,
     0.0000000000f, 0.0000000000f, 0.9912520182f},
    /* XYZ -> AP1 */
    {1.6410233797f, -0.3248032942f, -0.2364246952f,
     -0.6636628587f, 1.6153315917f, 0.0167563477f,
     0.0117218943f, -0.0082844420f, 0.9883948585f},
    /* XYZ identity */
    {1, 0, 0, 0, 1, 0, 0, 0, 1}};

/* Bradford cone response and its inverse. */
static const float g_bradford[9] = {
    0.8951000f, 0.2664000f, -0.1614000f,
    -0.7502000f, 1.7135000f, 0.0367000f,
    0.0389000f, -0.0685000f, 1.0296000f};
static const float g_bradford_inv[9] = {
    0.9869929f, -0.1470543f, 0.1599627f,
    0.4323053f, 0.5183603f, 0.0492912f,
    -0.0085287f, 0.0400428f, 0.9684867f};

static void mat3_mul(const float *__counted_by(9) a, const float *__counted_by(9) b,
                     float *__counted_by(9) out) {
    int r, c, k;
    float tmp[9];
    for (r = 0; r < 3; ++r)
        for (c = 0; c < 3; ++c) {
            float s = 0.0f;
            for (k = 0; k < 3; ++k) s += a[r * 3 + k] * b[k * 3 + c];
            tmp[r * 3 + c] = s;
        }
    memcpy(out, tmp, sizeof(tmp));
}
static void mat3_vec(const float *__counted_by(9) m, const float *__counted_by(3) v,
                     float *__counted_by(3) out) {
    out[0] = m[0] * v[0] + m[1] * v[1] + m[2] * v[2];
    out[1] = m[3] * v[0] + m[4] * v[1] + m[5] * v[2];
    out[2] = m[6] * v[0] + m[7] * v[1] + m[8] * v[2];
}

/* Bradford adaptation matrix from white wf to white wt (both XYZ). */
static void adaptation(const float *__counted_by(3) wf, const float *__counted_by(3) wt,
                       float *__counted_by(9) out) {
    float cs[3], cd[3], d[9], tmp[9];
    int i;
    mat3_vec(g_bradford, wf, cs);
    mat3_vec(g_bradford, wt, cd);
    memset(d, 0, sizeof(d));
    for (i = 0; i < 3; ++i) d[i * 3 + i] = (cs[i] != 0.0f) ? cd[i] / cs[i] : 1.0f;
    mat3_mul(d, g_bradford, tmp);
    mat3_mul(g_bradford_inv, tmp, out);
}

exr_result exr_color_matrix(exr_colorspace from, exr_colorspace to,
                            float m[_Nullable 9]) {
    float adapt[9], tmp[9];
    if (!m || (int)from < 0 || (int)from > 4 || (int)to < 0 || (int)to > 4)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (from == to) {
        static const float I[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        memcpy(m, I, sizeof(I));
        return EXR_SUCCESS;
    }
    if (g_white_id[from] == g_white_id[to]) {
        mat3_mul(g_xyz2rgb[to], g_rgb2xyz[from], m);
        return EXR_SUCCESS;
    }
    adaptation(g_white_xyz[g_white_id[from]], g_white_xyz[g_white_id[to]],
               adapt);
    mat3_mul(adapt, g_rgb2xyz[from], tmp);
    mat3_mul(g_xyz2rgb[to], tmp, m);
    return EXR_SUCCESS;
}

/* ============================================================================
 * Luminance weights from CIE chromaticities (for Y/RY/BY reconstruction)
 * ========================================================================== */
/* Rec.709 / sRGB luminance weights (used when no chromaticities are present). */
static const float g_yw_rec709[3] = {0.2126f, 0.7152f, 0.0722f};

exr_result exr_luminance_weights(const float chroma[_Nullable 8], int present,
                                 float yw[_Nullable 3]) {
    /* Port of OpenEXR ImfChromaticities computeYw(): the Y (luminance) row of
     * the chromaticity-derived RGB->XYZ matrix (with Y(white)=1), normalised so
     * the three weights sum to 1. Falls back to Rec.709 when chromaticities are
     * absent or degenerate. Pure arithmetic, libm-free. */
    float rx, ry, gx, gy, bx, by, wx, wy;
    float X, Z, d, Sr, Sg, Sb, sum;
    if (!yw) return EXR_ERROR_INVALID_ARGUMENT;
    if (!present || !chroma) {
        yw[0] = g_yw_rec709[0]; yw[1] = g_yw_rec709[1]; yw[2] = g_yw_rec709[2];
        return EXR_SUCCESS;
    }
    rx = chroma[0]; ry = chroma[1];
    gx = chroma[2]; gy = chroma[3];
    bx = chroma[4]; by = chroma[5];
    wx = chroma[6]; wy = chroma[7];
    d = rx * (by - gy) + bx * (gy - ry) + gx * (ry - by);
    if (wy == 0.0f || d == 0.0f) {
        yw[0] = g_yw_rec709[0]; yw[1] = g_yw_rec709[1]; yw[2] = g_yw_rec709[2];
        return EXR_SUCCESS;
    }
    X = wx / wy;                  /* white X, with Y == 1 */
    Z = (1.0f - wx - wy) / wy;    /* white Z */
    Sr = (X * (by - gy) - gx * ((by - 1.0f) + by * (X + Z)) +
          bx * ((gy - 1.0f) + gy * (X + Z))) / d;
    Sg = (X * (ry - by) + rx * ((by - 1.0f) + by * (X + Z)) -
          bx * ((ry - 1.0f) + ry * (X + Z))) / d;
    Sb = (X * (gy - ry) - rx * ((gy - 1.0f) + gy * (X + Z)) +
          gx * ((ry - 1.0f) + ry * (X + Z))) / d;
    yw[0] = Sr * ry; yw[1] = Sg * gy; yw[2] = Sb * by;
    sum = yw[0] + yw[1] + yw[2];
    if (sum != 0.0f) { yw[0] /= sum; yw[1] /= sum; yw[2] /= sum; }
    return EXR_SUCCESS;
}

/* ============================================================================
 * Transfer functions
 * ========================================================================== */
static float nonneg(float x) { return (x > 0.0f) ? x : 0.0f; }

static float oetf_one(float L, exr_transfer tf) {
    switch (tf) {
        case EXR_TF_SRGB:
            L = nonneg(L);
            return L <= 0.0031308f ? 12.92f * L
                                   : 1.055f * exr_util_powf(L, 1.0f / 2.4f) -
                                         0.055f;
        case EXR_TF_GAMMA_22:
            return exr_util_powf(nonneg(L), 1.0f / 2.2f);
        case EXR_TF_GAMMA_24:
            return exr_util_powf(nonneg(L), 1.0f / 2.4f);
        case EXR_TF_REC709:
            L = nonneg(L);
            return L < 0.018f ? 4.5f * L
                              : 1.099f * exr_util_powf(L, 0.45f) - 0.099f;
        case EXR_TF_PQ: {
            float Lp, num, den;
            L = nonneg(L);
            Lp = exr_util_powf(L, 0.1593017578125f);
            num = 0.8359375f + 18.8515625f * Lp;
            den = 1.0f + 18.6875f * Lp;
            return exr_util_powf(num / den, 78.84375f);
        }
        case EXR_TF_HLG:
            L = nonneg(L);
            return L <= 1.0f / 12.0f
                       ? exr_util_sqrtf(3.0f * L)
                       : 0.17883277f * util_lnf(12.0f * L - 0.28466892f) +
                             0.55991073f;
        default: /* LINEAR */
            return L;
    }
}

static float eotf_one(float V, exr_transfer tf) {
    switch (tf) {
        case EXR_TF_SRGB:
            return V <= 0.04045f
                       ? V / 12.92f
                       : exr_util_powf((V + 0.055f) / 1.055f, 2.4f);
        case EXR_TF_GAMMA_22:
            return exr_util_powf(nonneg(V), 2.2f);
        case EXR_TF_GAMMA_24:
            return exr_util_powf(nonneg(V), 2.4f);
        case EXR_TF_REC709:
            return V < 0.081f
                       ? V / 4.5f
                       : exr_util_powf((V + 0.099f) / 1.099f, 1.0f / 0.45f);
        case EXR_TF_PQ: {
            float Vp, num, den;
            Vp = exr_util_powf(nonneg(V), 1.0f / 78.84375f);
            num = nonneg(Vp - 0.8359375f);
            den = 18.8515625f - 18.6875f * Vp;
            return exr_util_powf(num / den, 1.0f / 0.1593017578125f);
        }
        case EXR_TF_HLG:
            return V <= 0.5f
                       ? V * V / 3.0f
                       : (util_expf((V - 0.55991073f) / 0.17883277f) +
                          0.28466892f) /
                             12.0f;
        default:
            return V;
    }
}

exr_result exr_encode_transfer(float *_Nullable __counted_by_or_null(count) dst,
                               const float *_Nullable __counted_by_or_null(count) src,
                               size_t count, exr_transfer tf) {
    size_t i;
    if (!dst || !src) return EXR_ERROR_INVALID_ARGUMENT;
    if (tf == EXR_TF_LINEAR) {
        if (dst != src) memmove(dst, src, count * sizeof(float));
        return EXR_SUCCESS;
    }
    for (i = 0; i < count; ++i) dst[i] = oetf_one(src[i], tf);
    return EXR_SUCCESS;
}

exr_result exr_decode_transfer(float *_Nullable __counted_by_or_null(count) dst,
                               const float *_Nullable __counted_by_or_null(count) src,
                               size_t count, exr_transfer tf) {
    size_t i;
    if (!dst || !src) return EXR_ERROR_INVALID_ARGUMENT;
    if (tf == EXR_TF_LINEAR) {
        if (dst != src) memmove(dst, src, count * sizeof(float));
        return EXR_SUCCESS;
    }
    for (i = 0; i < count; ++i) dst[i] = eotf_one(src[i], tf);
    return EXR_SUCCESS;
}

/* ============================================================================
 * 3D LUT (trilinear + tetrahedral), R-fastest storage
 * ========================================================================== */
static float lerp(float a, float b, float t) { return a + (b - a) * t; }

/* lut->data holds size^3 RGB triples (documented exr_lut3d contract). */
__unsafe static const float *__counted_by(n) lut_data(const exr_lut3d *lut, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const float *, lut->data, n * sizeof(float)); }
}
__unsafe static int lut_has_data(const exr_lut3d *lut) { return lut->data != NULL; }

/* Offset of the RGB triple at lattice point (ir, ig, ib). */
static size_t lut_index(int n, int ir, int ig, int ib) {
    return (((size_t)ib * (size_t)n + (size_t)ig) * (size_t)n + (size_t)ir) * 3;
}

exr_result exr_lut3d_apply(float *_Nullable __counted_by_or_null(pixel_count * (size_t)channels) dst,
                           const float *_Nullable __counted_by_or_null(pixel_count * (size_t)channels) src,
                           size_t pixel_count, int channels,
                           const exr_lut3d *_Nullable lut, exr_lut_interp interp) {
    size_t i, n3;
    int N;
    if (!dst || !src || !lut || !lut_has_data(lut) || channels < 3 || channels > 4)
        return EXR_ERROR_INVALID_ARGUMENT;
    N = lut->size;
    if (N < 2) return EXR_ERROR_INVALID_ARGUMENT;
    n3 = (size_t)N * (size_t)N * (size_t)N * 3;
    const float *data = lut_data(lut, n3);

    for (i = 0; i < pixel_count; ++i) {
        const float *s = src + i * (size_t)channels;
        float *d = dst + i * (size_t)channels;
        float f[3];
        int ic[3], c;
        for (c = 0; c < 3; ++c) {
            float lo = lut->domain_min[c], hi = lut->domain_max[c];
            float den = (hi - lo);
            float u = (den != 0.0f) ? (s[c] - lo) / den : 0.0f;
            float g = u * (float)(N - 1);
            if (!(g > 0.0f)) g = 0.0f;
            if (g > (float)(N - 1)) g = (float)(N - 1);
            ic[c] = (int)g;
            if (ic[c] >= N - 1) ic[c] = N - 2;
            f[c] = g - (float)ic[c];
        }
        if (interp == EXR_LUT_TETRAHEDRAL) {
            /* 6-case barycentric over the cube cell. */
            float fr = f[0], fg = f[1], fb = f[2], out[3];
            int ir = ic[0], ig = ic[1], ib = ic[2], k;
            const float *c000 = data + lut_index(N, ir, ig, ib);
            const float *c111 = data + lut_index(N, ir + 1, ig + 1, ib + 1);
            const float *p100 = data + lut_index(N, ir + 1, ig, ib);
            const float *p010 = data + lut_index(N, ir, ig + 1, ib);
            const float *p001 = data + lut_index(N, ir, ig, ib + 1);
            const float *p110 = data + lut_index(N, ir + 1, ig + 1, ib);
            const float *p101 = data + lut_index(N, ir + 1, ig, ib + 1);
            const float *p011 = data + lut_index(N, ir, ig + 1, ib + 1);
            for (k = 0; k < 3; ++k) {
                float v;
                if (fr >= fg && fg >= fb)
                    v = c000[k] + fr * (p100[k] - c000[k]) +
                        fg * (p110[k] - p100[k]) + fb * (c111[k] - p110[k]);
                else if (fr >= fb && fb >= fg)
                    v = c000[k] + fr * (p100[k] - c000[k]) +
                        fb * (p101[k] - p100[k]) + fg * (c111[k] - p101[k]);
                else if (fb >= fr && fr >= fg)
                    v = c000[k] + fb * (p001[k] - c000[k]) +
                        fr * (p101[k] - p001[k]) + fg * (c111[k] - p101[k]);
                else if (fg >= fr && fr >= fb)
                    v = c000[k] + fg * (p010[k] - c000[k]) +
                        fr * (p110[k] - p010[k]) + fb * (c111[k] - p110[k]);
                else if (fg >= fb && fb >= fr)
                    v = c000[k] + fg * (p010[k] - c000[k]) +
                        fb * (p011[k] - p010[k]) + fr * (c111[k] - p011[k]);
                else /* fb >= fg >= fr */
                    v = c000[k] + fb * (p001[k] - c000[k]) +
                        fg * (p011[k] - p001[k]) + fr * (c111[k] - p011[k]);
                out[k] = v;
            }
            d[0] = out[0]; d[1] = out[1]; d[2] = out[2];
        } else { /* trilinear */
            size_t o[8];
            float c00[3], c01[3], c10[3], c11[3], c0[3], c1[3];
            int k;
            o[0] = lut_index(N, ic[0], ic[1], ic[2]);
            o[1] = lut_index(N, ic[0] + 1, ic[1], ic[2]);
            o[2] = lut_index(N, ic[0], ic[1] + 1, ic[2]);
            o[3] = lut_index(N, ic[0] + 1, ic[1] + 1, ic[2]);
            o[4] = lut_index(N, ic[0], ic[1], ic[2] + 1);
            o[5] = lut_index(N, ic[0] + 1, ic[1], ic[2] + 1);
            o[6] = lut_index(N, ic[0], ic[1] + 1, ic[2] + 1);
            o[7] = lut_index(N, ic[0] + 1, ic[1] + 1, ic[2] + 1);
            for (k = 0; k < 3; ++k) {
                c00[k] = lerp(data[o[0] + k], data[o[1] + k], f[0]);
                c01[k] = lerp(data[o[4] + k], data[o[5] + k], f[0]);
                c10[k] = lerp(data[o[2] + k], data[o[3] + k], f[0]);
                c11[k] = lerp(data[o[6] + k], data[o[7] + k], f[0]);
                c0[k] = lerp(c00[k], c10[k], f[1]);
                c1[k] = lerp(c01[k], c11[k], f[1]);
                d[k] = lerp(c0[k], c1[k], f[2]);
            }
        }
        if (channels == 4) d[3] = s[3];
    }
    return EXR_SUCCESS;
}

/* ============================================================================
 * .cube parser (libm-free; no strtod). Positions index the text span.
 * ========================================================================== */
static int is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
static int is_digit(char c) { return c >= '0' && c <= '9'; }

static int parse_float(const char *__counted_by(len) t, size_t len, size_t *pos,
                       float *out) {
    size_t p = *pos;
    int sign = 1, any = 0;
    double v = 0.0, frac = 0.0, scale = 1.0;
    int exp = 0, esign = 1, has_exp = 0;
    while (p < len && is_space(t[p])) ++p;
    if (p < len && (t[p] == '+' || t[p] == '-')) {
        if (t[p] == '-') sign = -1;
        ++p;
    }
    while (p < len && is_digit(t[p])) {
        v = v * 10.0 + (t[p] - '0');
        ++p;
        any = 1;
    }
    if (p < len && t[p] == '.') {
        ++p;
        while (p < len && is_digit(t[p])) {
            scale *= 10.0;
            frac = frac + (t[p] - '0') / scale;
            ++p;
            any = 1;
        }
    }
    if (!any) return 0;
    if (p < len && (t[p] == 'e' || t[p] == 'E')) {
        ++p;
        has_exp = 1;
        if (p < len && (t[p] == '+' || t[p] == '-')) {
            if (t[p] == '-') esign = -1;
            ++p;
        }
        while (p < len && is_digit(t[p])) {
            exp = exp * 10 + (t[p] - '0');
            ++p;
        }
    }
    v = (v + frac) * sign;
    if (has_exp) {
        int i;
        double m = 1.0;
        for (i = 0; i < exp; ++i) m *= 10.0;
        v = esign < 0 ? v / m : v * m;
    }
    *out = (float)v;
    *pos = p;
    return 1;
}

/* Match keyword `kw` (case-sensitive) at position p; on a match store the
 * position past it in *after and return 1. */
static int match_kw(const char *__counted_by(len) t, size_t len, size_t p,
                    const char *kw, size_t *after) {
    for (; *kw; ++kw, ++p)
        if (p >= len || t[p] != *kw) return 0;
    *after = p;
    return 1;
}

/* exr_lut3d_parse_cube (exr_color_api.c) forwards here: its float ** owner
 * out-parameter is outside strict Safe C. On success returns the owned sample
 * array; out->data is left for the wrapper to point at it. */
float *_Owned _Nullable exr_lut3d_parse_cube_new(const exr_allocator *_Nullable alloc,
                                                 const char *_Nullable __counted_by_or_null(len) text,
                                                 size_t len, exr_lut3d *_Nullable out,
                                                 exr_result *status) {
    size_t p = 0, kw = 0;
    int N = 0;
    size_t want = 0, got = 0;
    float dmin[3] = {0, 0, 0}, dmax[3] = {1, 1, 1};
    float *_Owned _Nullable data = NULL;
    const exr_allocator *_Nullable a = alloc ? alloc : exr_sc_default_allocator();
    *status = EXR_ERROR_INVALID_ARGUMENT;
    if (!a || !text || !out) return NULL;

    while (p < len) {
        /* skip leading whitespace */
        while (p < len && is_space(text[p])) ++p;
        if (p >= len) break;
        if (text[p] == '#') { /* comment to EOL */
            while (p < len && text[p] != '\n') ++p;
            continue;
        }
        if (match_kw(text, len, p, "TITLE", &kw)) {
            while (p < len && text[p] != '\n') ++p;
            continue;
        }
        if (match_kw(text, len, p, "LUT_1D_SIZE", &kw)) {
            exr_safec_free(a, data);
            *status = EXR_ERROR_UNSUPPORTED;
            return NULL;
        }
        if (match_kw(text, len, p, "LUT_3D_SIZE", &kw)) {
            float fn;
            p = kw;
            if (!parse_float(text, len, &p, &fn)) goto corrupt;
            N = (int)fn;
            if (N < 2 || N > 256) {
                exr_safec_free(a, data);
                *status = EXR_ERROR_UNSUPPORTED;
                return NULL;
            }
            if (exr_sc_mul_ovf((size_t)N * N, (size_t)N * 3, &want)) goto corrupt;
            /* A repeated size line replaces the earlier table. */
            exr_safec_free(a, _Take(data));
            data = exr_sc_alloc_f32(a, want);
            if (!data) { *status = EXR_ERROR_OUT_OF_MEMORY; return NULL; }
            got = 0;
            continue;
        }
        if (match_kw(text, len, p, "DOMAIN_MIN", &kw)) {
            p = kw;
            if (!parse_float(text, len, &p, &dmin[0]) ||
                !parse_float(text, len, &p, &dmin[1]) ||
                !parse_float(text, len, &p, &dmin[2]))
                goto corrupt;
            continue;
        }
        if (match_kw(text, len, p, "DOMAIN_MAX", &kw)) {
            p = kw;
            if (!parse_float(text, len, &p, &dmax[0]) ||
                !parse_float(text, len, &p, &dmax[1]) ||
                !parse_float(text, len, &p, &dmax[2]))
                goto corrupt;
            continue;
        }
        /* Otherwise a data triple (or stray token). */
        if (text[p] == '+' || text[p] == '-' || text[p] == '.' || is_digit(text[p])) {
            float r, g, b;
            if (!N || !data) goto corrupt;
            if (!parse_float(text, len, &p, &r) || !parse_float(text, len, &p, &g) ||
                !parse_float(text, len, &p, &b))
                goto corrupt;
            if (got + 3 > want) goto corrupt;
            data[got++] = r;
            data[got++] = g;
            data[got++] = b;
        } else {
            /* unknown keyword: skip line */
            while (p < len && text[p] != '\n') ++p;
        }
    }
    if (!data || got != want) goto corrupt;
    out->size = N;
    out->domain_min[0] = dmin[0]; out->domain_min[1] = dmin[1];
    out->domain_min[2] = dmin[2];
    out->domain_max[0] = dmax[0]; out->domain_max[1] = dmax[1];
    out->domain_max[2] = dmax[2];
    *status = EXR_SUCCESS;
    return data;
corrupt:
    exr_safec_free(a, data);
    *status = EXR_ERROR_CORRUPT;
    return NULL;
}
