/*
 * TinyEXR v3 - compressed spectral images: Fourier coefficients in HTJ2K.
 *
 * Transform after A. Fichet and C. Peters, "Compression of Spectral Images
 * using Spectral JPEG XL", JCGT 14(1), 2025, ported from its reference code
 * (spectral-compress, lib/common/moments.cpp + moments_image.cpp,
 * BSD-3-Clause, Copyright 2022-2023 Alban Fichet; see NOTICE):
 *
 *   phases  phi_i = pi (lambda_i - lambda_0)/(lambda_{n-1} - lambda_0) - pi
 *   c = A g  real Fourier moments of the piecewise-linear spectrum on
 *            [-pi, 0] (columns of A are the moments of unit vectors), so
 *   g = A^-1 c reconstructs every band exactly from exact coefficients.
 *   d_j = c_j / c_0 (0 when c_0 == 0), f_j = (d_j - min_j)/(max_j - min_j).
 *
 * Instead of one JPEG XL file per coefficient, the coefficient images are
 * stored as channels of one OpenEXR part, meant for the (lossless) HTJ2K
 * compression. Lossy controls: f_j quantised to b_j <= 14 bits, the integer
 * level stored as the raw 16-bit pattern of a HALF channel (a finite half; UINT
 * is avoided for HTJ2K interop with OpenEXR), with
 * b_j following the paper's sigmoid compression curve (eq. 5) from `ac_bits`
 * at j = 1 to `ac_bits_last` at j = n-1, instead of JPEG XL distance levels;
 * optional 2x2 subsampling of f_j; HALF or FLOAT c_0.
 *
 * Layout (tinyexr extension, version "1.0"):
 *   channels    fourier.<R>.c0000 (c_0), fourier.<R>.c0001.. (f_j), R = T or
 *               S0..S3
 *   attributes  spectralFourierVersion     string  "1.0"
 *               spectralFourierType        int     exr_spectrum_type
 *               spectralFourierWavelengths floatvector  n wavelengths (nm)
 *               spectralFourierRange.<R>   floatvector  min_1..min_{n-1},
 *                                                       max_1..max_{n-1}
 *               spectralFourierACBits      floatvector  bits b_1..b_{n-1}
 *                                          (absent: AC stored unquantised)
 *               emissiveUnits / polarisationHandedness as in spectral EXR
 * The part deliberately has no spectralLayoutVersion, so spectral-EXR readers
 * do not mistake coefficient channels for bands.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_internal.h"
#include "exr_safec_helpers.h"
#include "exr_safec_part.h"
#include "exr_math.h"

#define SF_PI 3.14159265358979323846
#define SF_MAX_BANDS 4096 /* matches the spectral loader's wavelength bound */


/* ------------------------------------------------ audited Safe C boundary */
/* As in exr_spectral.c: each helper attaches a documented element count to a
 * legacy struct pointer or forwards to one legacy API; none keeps a pointer. */

__unsafe static double *_Owned _Nullable __counted_by(n)
sf_alloc_f64(const exr_allocator *a, size_t n) {
    size_t bytes;
    if (exr_mul_ovf(n, sizeof(double), &bytes)) return NULL;
    double *p = (double *)exr_calloc(a, bytes ? bytes : 1, 1);
    __unsafe { return __unsafe_forge_bidi_indexable(double *, p, p ? bytes : 0); }
}
__unsafe static void sf_free(const exr_allocator *a, void *_Owned _Nullable p) {
    exr_free(a, p);
}
__unsafe static const float *_Nullable __bidi_indexable
sf_img_stokes(const exr_spectral_image *img, int s, size_t n) {
    const float *p = img->stokes[s];
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(const float *, p, p ? n * sizeof(float) : 0); }
}
__unsafe static const float *_Nullable __bidi_indexable
sf_img_wavelengths(const exr_spectral_image *img, size_t n) {
    const float *p = img->wavelengths;
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(const float *, p, p ? n * sizeof(float) : 0); }
}
__unsafe static float *_Nullable __bidi_indexable
sf_out_stokes(exr_spectral_image *img, int s, size_t n) {
    float *p = img->stokes[s];
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(float *, p, p ? n * sizeof(float) : 0); }
}
__unsafe static exr_result sf_alloc_out(const exr_allocator *a, exr_spectral_image *img,
                                        int nstokes, size_t cube, size_t nwl) {
    int s;
    img->wavelengths = (float *)exr_calloc(a, nwl ? nwl : 1, sizeof(float));
    if (!img->wavelengths) return EXR_ERROR_OUT_OF_MEMORY;
    for (s = 0; s < nstokes; ++s) {
        img->stokes[s] = (float *)exr_calloc(a, cube ? cube : 1, sizeof(float));
        if (!img->stokes[s]) return EXR_ERROR_OUT_OF_MEMORY;
    }
    return EXR_SUCCESS;
}
__unsafe static float *__bidi_indexable sf_out_wavelengths(exr_spectral_image *img, size_t n) {
    float *p = img->wavelengths;
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(float *, p, n * sizeof(float)); }
}

/* exr_image skeleton with one part and nch channels. */
__unsafe static exr_result sf_image_alloc(const exr_allocator *a, exr_image *img,
                                          int32_t nch) {
    exr_part *part;
    img->parts = (exr_part *)exr_calloc(a, 1, sizeof(exr_part));
    if (!img->parts) return EXR_ERROR_OUT_OF_MEMORY;
    img->num_parts = 1;
    part = &img->parts[0];
    part->header.channels = (exr_channel *)exr_calloc(a, (size_t)nch, sizeof(exr_channel));
    part->header.num_channels = nch;
    part->images = (void **)exr_calloc(a, (size_t)nch, sizeof(void *));
    if (!part->header.channels || !part->images) return EXR_ERROR_OUT_OF_MEMORY;
    return EXR_SUCCESS;
}
__unsafe static exr_part *sf_image_part0(exr_image *img) { return &img->parts[0]; }
__unsafe static void sf_image_free(exr_image *img) { exr_image_free(img); }
__unsafe static uint8_t *_Nullable __bidi_indexable
sf_alloc_plane(const exr_allocator *a, exr_part *part, int32_t c, size_t bytes) {
    uint8_t *__single plane = (uint8_t *)exr_malloc(a, bytes ? bytes : 1);
    exr_sc_part_set_image(part, c, plane);
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, plane, plane ? bytes : 0); }
}

__unsafe static exr_result sf_set_attr(const exr_allocator *_Nullable a, exr_header *h,
                                       const char *name, const char *type,
                                       const void *data, uint32_t size) {
    return exr_header_set_attribute(a, h, name, type, data, size);
}
__unsafe static exr_result sf_set_string(const exr_allocator *_Nullable a, exr_header *h,
                                         const char *name, const char *v) {
    return exr_header_set_string_attribute(a, h, name, v);
}
__unsafe static exr_result sf_set_int(const exr_allocator *_Nullable a, exr_header *h,
                                      const char *name, int32_t v) {
    return exr_header_set_int_attribute(a, h, name, v);
}
__unsafe static exr_result sf_get_int(const exr_header *h, const char *name, int32_t *v) {
    return exr_header_get_int_attribute(h, name, v);
}
__unsafe static exr_result sf_get_string(const exr_header *h, const char *name,
                                         char *__counted_by(n) buf, size_t n) {
    return exr_header_get_string_attribute(h, name, buf, n, NULL);
}
/* Raw payload of a named attribute, viewed as `size` bytes. */
__unsafe static const uint8_t *_Nullable __bidi_indexable
sf_find_attr(const exr_header *h, const char *name, const char *type, size_t *size) {
    exr_attribute at;
    *size = 0;
    if (exr_header_find_attribute(h, name, &at) != EXR_SUCCESS) return NULL;
    if (!at.type_name || exr_strcmp(at.type_name, type) != 0 || !at.data) return NULL;
    *size = at.size;
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, at.data, at.size); }
}

/* Little-endian float i of a byte span of n bytes. */
__unsafe static void sf_put_f32(uint8_t *__counted_by(n) buf, size_t n, size_t i, float v) {
    (void)n;
    exr_wr_f32(buf + 4 * i, v);
}
__unsafe static float sf_get_f32(const uint8_t *__counted_by(n) buf, size_t n, size_t i) {
    (void)n;
    return exr_rd_f32(buf + 4 * i);
}

/* ------------------------------------------------------------------ names */

static size_t sf_put(char *__counted_by(cap) out, size_t cap, size_t n,
                     const char *__counted_by(len) src, size_t len) {
    size_t i;
    for (i = 0; i < len && src[i] && n + 1 < cap; ++i) out[n++] = src[i];
    out[n] = '\0';
    return n;
}

static size_t sf_put_root(char *__counted_by(cap) out, size_t cap, size_t n, int root) {
    static const char roots[5][3] = {"T", "S0", "S1", "S2", "S3"};
    return sf_put(out, cap, n, roots[root], root == 0 ? 1u : 2u);
}

/* "fourier.<R>.cNNNN" */
static void sf_channel_name(char *__counted_by(cap) out, size_t cap, int root, int j) {
    static const char pre[] = "fourier.";
    size_t n;
    char num[6];
    num[0] = '.';
    num[1] = 'c';
    num[2] = (char)('0' + (j / 1000) % 10);
    num[3] = (char)('0' + (j / 100) % 10);
    num[4] = (char)('0' + (j / 10) % 10);
    num[5] = (char)('0' + j % 10);
    n = sf_put(out, cap, 0, pre, sizeof(pre) - 1);
    n = sf_put_root(out, cap, n, root);
    sf_put(out, cap, n, num, sizeof(num));
}

static void sf_range_name(char *__counted_by(cap) out, size_t cap, int root) {
    static const char pre[] = "spectralFourierRange.";
    size_t n = sf_put(out, cap, 0, pre, sizeof(pre) - 1);
    sf_put_root(out, cap, n, root);
}

/* ------------------------------------------------------------- transform */

static void sf_phases(const float *__counted_by(n) wl, size_t n, double *__counted_by(n) ph) {
    double lo = wl[0], hi = wl[n - 1];
    size_t i;
    for (i = 0; i < n; ++i) ph[i] = SF_PI * ((double)wl[i] - lo) / (hi - lo) - SF_PI;
}

/* compute_moments() of the reference code: real Fourier moments of the
 * piecewise-linear signal on [-pi, 0], with the end samples extended to the
 * interval bounds when the phases do not reach them. */
static void sf_moments(const double *__counted_by(n) ph, const double *__counted_by(n) sig,
                       size_t n, double *__counted_by(n) m) {
    size_t i, k, segs = n + 1;
    for (k = 0; k < n; ++k) m[k] = 0.0;
    for (i = 0; i < segs; ++i) {
        /* Segment i joins point i-1 and point i of the extended sequence
         * (-pi, sig[0]), ph/sig[0..n-1], (0, sig[n-1]). */
        double p0 = i == 0 ? -SF_PI : ph[i - 1];
        double s0 = i == 0 ? sig[0] : sig[i - 1];
        double p1 = i == n ? 0.0 : ph[i];
        double s1 = i == n ? sig[n - 1] : sig[i];
        double dp = p1 - p0, ds, grad, icpt;
        if (!(dp > 0.0)) continue; /* degenerate (end already at bound) */
        if (s0 == 0.0 && s1 == 0.0) continue; /* contributes nothing */
        ds = s1 - s0;
        grad = ds / dp;
        icpt = s0 - grad * p0;
        for (k = 1; k < n; ++k) {
            double kd = (double)k;
            double a = grad / (kd * kd);
            double b1 = icpt / kd + grad * p1 / kd;
            double b0 = icpt / kd + grad * p0 / kd;
            /* Re[(a + i b) e^{-i k p}] = a cos(kp) + b sin(kp) */
            m[k] += a * exr_math_cos(kd * p1) + b1 * exr_math_sin(kd * p1) -
                    (a * exr_math_cos(kd * p0) + b0 * exr_math_sin(kd * p0));
        }
        m[0] += ds * (p1 + p0) / 2.0 + s0 * dp - ds * p0;
    }
    for (k = 0; k < n; ++k) m[k] /= SF_PI;
}

/* A (row-major, c = A g): column i holds the moments of unit vector e_i. */
static void sf_basis(const double *__counted_by(n) ph, size_t n,
                     double *__counted_by(nn) A, size_t nn,
                     double *__counted_by(n) e, double *__counted_by(n) col) {
    size_t i, k;
    (void)nn;
    for (i = 0; i < n; ++i) {
        for (k = 0; k < n; ++k) e[k] = (k == i) ? 1.0 : 0.0;
        sf_moments(ph, e, n, col);
        for (k = 0; k < n; ++k) A[k * n + i] = col[k];
    }
}

/* In-place Gauss-Jordan inverse with partial pivoting; W is n*n scratch. */
static int sf_invert(double *__counted_by(nn) A, double *__counted_by(nn) W, size_t n,
                     size_t nn) {
    size_t i, j, k;
    (void)nn;
    for (i = 0; i < n; ++i)
        for (j = 0; j < n; ++j) W[i * n + j] = (i == j) ? 1.0 : 0.0;
    for (k = 0; k < n; ++k) {
        size_t piv = k;
        double best = exr_math_fabs64(A[k * n + k]), inv;
        for (i = k + 1; i < n; ++i) {
            double v = exr_math_fabs64(A[i * n + k]);
            if (v > best) {
                best = v;
                piv = i;
            }
        }
        if (!(best > 1e-300)) return 0;
        if (piv != k) {
            for (j = 0; j < n; ++j) {
                double t = A[k * n + j];
                A[k * n + j] = A[piv * n + j];
                A[piv * n + j] = t;
                t = W[k * n + j];
                W[k * n + j] = W[piv * n + j];
                W[piv * n + j] = t;
            }
        }
        inv = 1.0 / A[k * n + k];
        for (j = 0; j < n; ++j) {
            A[k * n + j] *= inv;
            W[k * n + j] *= inv;
        }
        for (i = 0; i < n; ++i) {
            double f;
            if (i == k) continue;
            f = A[i * n + k];
            if (f == 0.0) continue;
            for (j = 0; j < n; ++j) {
                A[i * n + j] -= f * A[k * n + j];
                W[i * n + j] -= f * W[k * n + j];
            }
        }
    }
    for (i = 0; i < n * n; ++i) A[i] = W[i];
    return 1;
}

/* Basis (inverse = 0: A; inverse = 1: A^-1) for the given wavelengths. */
static exr_result sf_make_basis(const exr_allocator *a, const float *__counted_by(n) wl,
                                size_t n, int inverse, double *__counted_by(nn) M,
                                size_t nn) {
    exr_result rc = EXR_SUCCESS;
    double *_Owned _Nullable ph = sf_alloc_f64(a, n);
    double *_Owned _Nullable e = sf_alloc_f64(a, n);
    double *_Owned _Nullable col = sf_alloc_f64(a, n);
    double *_Owned _Nullable W = sf_alloc_f64(a, inverse ? nn : 1);
    if (!ph || !e || !col || !W) {
        rc = EXR_ERROR_OUT_OF_MEMORY;
    } else {
        sf_phases(wl, n, ph);
        sf_basis(ph, n, M, nn, e, col);
        if (inverse && !sf_invert(M, W, n, nn)) rc = EXR_ERROR_INVALID_FILE;
    }
    sf_free(a, ph);
    sf_free(a, e);
    sf_free(a, col);
    sf_free(a, W);
    return rc;
}

/* Wavelengths must be finite, strictly increasing and n >= 2. */
static int sf_wavelengths_ok(const float *__counted_by(n) wl, size_t n) {
    size_t i;
    if (n < 2 || n > SF_MAX_BANDS) return 0;
    for (i = 0; i < n; ++i) {
        if (!(wl[i] >= 0.0f && wl[i] <= 1.0e7f)) return 0;
        if (i && !(wl[i] > wl[i - 1])) return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------- encoder */

void exr_spectral_fourier_default_params(exr_spectral_fourier_params *_Nullable p) {
    if (!p) return;
    p->dc_pixel_type = EXR_PIXEL_FLOAT;
    p->ac_bits = 12;
    p->ac_bits_last = 12;
    p->ac_subsample = 1;
}

/* acc = sum_k M[row][k] * planes[k] over all pixels (row of a matrix times
 * the band planes), plane-wise so the inner loop streams and vectorises. */
static void sf_row_plane(const double *__counted_by(nn) M, size_t n, size_t nn, size_t row,
                         const float *__counted_by(cn) planes, size_t cn, size_t npix,
                         double *__counted_by(npix) acc) {
    size_t k, px;
    (void)nn;
    (void)cn;
    for (px = 0; px < npix; ++px) acc[px] = 0.0;
    for (k = 0; k < n; ++k) {
        const double m = M[row * n + k];
        const float *pl = planes + k * npix;
        if (m == 0.0) continue;
        for (px = 0; px < npix; ++px) acc[px] += m * (double)pl[px];
    }
}

/* Bits for frequency j (1..n-1): the normalised sigmoid of Fichet & Peters
 * eq. (5), S(x) = 1/(1+e^-x), from ac_bits at j = 1 to ac_bits_last at n-1. */
static int sf_curve_bits(const exr_spectral_fourier_params *p, size_t j, size_t n) {
    double nd = (double)n, lo, hi, t, b;
    if (p->ac_bits_last == p->ac_bits || n < 3) return p->ac_bits;
    lo = 1.0 / (1.0 + exr_math_exp64(-(10.0 * (2.0 - nd) / nd - 1.0)));
    hi = 1.0 / (1.0 + exr_math_exp64(-(10.0 * (2.0 * (nd - 1.0) - nd) / nd - 1.0)));
    t = 1.0 / (1.0 + exr_math_exp64(-(10.0 * (2.0 * (double)j - nd) / nd - 1.0)));
    t = (t - lo) / (hi - lo);
    b = (double)p->ac_bits + t * (double)(p->ac_bits_last - p->ac_bits);
    return (int)exr_math_floor64(b + 0.5);
}

/* f in [0,1] -> integer level 0..2^bits-1 (round to nearest). */
static uint32_t sf_quant(float f, int bits) {
    double q = (double)((1u << bits) - 1u);
    double v = (double)f;
    if (!(v > 0.0)) v = 0.0;
    if (v > 1.0) v = 1.0;
    return (uint32_t)exr_math_floor64(v * q + 0.5);
}

/* Store one float plane as the channel's pixel type. */
static void sf_store_plane(uint8_t *__counted_by(bytes) dst, size_t bytes,
                           const float *__counted_by(n) src, size_t n, exr_pixel_type pt) {
    (void)bytes;
    if (pt == EXR_PIXEL_HALF)
        exr_sc_float_to_half(dst, src, n);
    else
        memcpy(dst, src, n * sizeof(float));
}

/* Encode one Stokes cube (root r) into channels [base, base + n). */
static exr_result sf_encode_root(const exr_allocator *a, exr_part *part, exr_header *h,
                                 int root, int32_t base, const float *__counted_by(cn) cube,
                                 size_t cn, const double *__counted_by(nn) A, size_t n,
                                 size_t nn, int32_t w, int32_t hgt,
                                 const exr_spectral_fourier_params *p, int sub) {
    exr_result rc = EXR_SUCCESS;
    size_t npix = (size_t)w * (size_t)hgt, px, j;
    int32_t sw = sub ? w / 2 : w, sh = sub ? hgt / 2 : hgt;
    size_t spix = (size_t)sw * (size_t)sh;
    double *_Owned _Nullable acc = sf_alloc_f64(a, npix);
    float *_Owned _Nullable dc = exr_sc_alloc_f32(a, npix);
    float *_Owned _Nullable fp = exr_sc_alloc_f32(a, npix);
    float *_Owned _Nullable rng = exr_sc_alloc_f32(a, 2 * n);
    if (!acc || !dc || !fp || !rng) {
        rc = EXR_ERROR_OUT_OF_MEMORY;
        goto done;
    }

    /* c_0 (mean) plane. */
    sf_row_plane(A, n, nn, 0, cube, cn, npix, acc);
    for (px = 0; px < npix; ++px) dc[px] = (float)acc[px];
    {
        size_t bytes = npix * (p->dc_pixel_type == EXR_PIXEL_HALF ? 2u : 4u);
        uint8_t *_Nullable dst = sf_alloc_plane(a, part, base, bytes);
        if (!dst) {
            rc = EXR_ERROR_OUT_OF_MEMORY;
            goto done;
        }
        sf_store_plane(dst, bytes, dc, npix, p->dc_pixel_type);
    }

    /* Per frequency: d_j = c_j / c_0, its range, then f_j in [0,1]
     * (2x2 box average when subsampled, then quantised). */
    for (j = 1; j < n; ++j) {
        exr_pixel_type pt = p->ac_bits > 0 ? EXR_PIXEL_HALF : EXR_PIXEL_FLOAT;
        int bits = sf_curve_bits(p, j, n);
        size_t bytes = spix * (pt == EXR_PIXEL_HALF ? 2u : 4u);
        double mn = 1e300, mx = -1e300, span;
        float lo, hi;
        uint8_t *_Nullable dst;
        size_t i;
        sf_row_plane(A, n, nn, j, cube, cn, npix, acc);
        for (px = 0; px < npix; ++px) {
            double d = dc[px] != 0.0f ? acc[px] / (double)dc[px] : 0.0;
            acc[px] = d;
            if (d < mn) mn = d;
            if (d > mx) mx = d;
        }
        /* Normalise with the bounds as stored (float). */
        lo = (float)mn;
        hi = (float)mx;
        if ((double)hi < mx) hi = hi + (hi - lo) * 1e-7f + 1e-30f;
        if ((double)lo > mn) lo = lo - (hi - lo) * 1e-7f - 1e-30f;
        rng[j - 1] = lo;
        rng[n - 1 + j - 1] = hi;
        span = (double)hi - (double)lo;
        for (px = 0; px < npix; ++px)
            fp[px] = (float)(span > 0.0 ? (acc[px] - (double)lo) / span : 0.0);
        if (sub) {
            int32_t x, y;
            for (y = 0; y < sh; ++y)
                for (x = 0; x < sw; ++x) {
                    size_t o = (size_t)(2 * y) * (size_t)w + (size_t)(2 * x);
                    fp[(size_t)y * (size_t)sw + (size_t)x] =
                        0.25f * (fp[o] + fp[o + 1] + fp[o + (size_t)w] + fp[o + (size_t)w + 1]);
                }
        }
        dst = sf_alloc_plane(a, part, base + (int32_t)j, bytes);
        if (!dst) {
            rc = EXR_ERROR_OUT_OF_MEMORY;
            goto done;
        }
        if (pt == EXR_PIXEL_HALF) {
            /* The level itself is the 16-bit half pattern (a finite, non-negative
             * half for bits <= 14), so HTJ2K sees the integer level directly. */
            for (i = 0; i < spix; ++i) {
                uint16_t v = (uint16_t)sf_quant(fp[i], bits);
                memcpy(dst + 2 * i, &v, 2);
            }
        } else {
            memcpy(dst, fp, spix * sizeof(float));
        }
    }

    {
        char name[64];
        uint32_t sz = (uint32_t)(2 * (n - 1) * sizeof(float));
        uint8_t *_Owned _Nullable buf = exr_safec_malloc_u8(a, sz);
        if (!buf) {
            rc = EXR_ERROR_OUT_OF_MEMORY;
            goto done;
        }
        for (j = 0; j < 2 * (n - 1); ++j) sf_put_f32(buf, sz, j, rng[j]);
        sf_range_name(name, sizeof(name), root);
        rc = sf_set_attr(a, h, name, "floatvector", buf, sz);
        exr_safec_free(a, buf);
    }

done:
    sf_free(a, acc);
    sf_free(a, dc);
    sf_free(a, fp);
    sf_free(a, rng);
    return rc;
}

exr_result exr_spectral_fourier_setup(const exr_allocator *_Nullable alloc0,
                                      const exr_spectral_image *_Nullable src,
                                      const exr_spectral_fourier_params *_Nullable params,
                                      exr_image *_Nullable out_img) {
    const exr_allocator *_Nullable a = alloc0 ? alloc0 : exr_sc_default_allocator();
    exr_spectral_fourier_params p;
    exr_image img = {0};
    exr_part *part;
    exr_header *h;
    int nstokes, s, sub;
    size_t n, nn, npix, cube, j;
    int32_t c, nch;
    exr_result rc;

    if (!out_img || !src || !a) return EXR_ERROR_INVALID_ARGUMENT;
    exr_spectral_fourier_default_params(&p);
    if (params) p = *params;
    if ((p.dc_pixel_type != EXR_PIXEL_HALF && p.dc_pixel_type != EXR_PIXEL_FLOAT) ||
        p.ac_bits < 0 || p.ac_bits > 14 || (p.ac_subsample != 1 && p.ac_subsample != 2) ||
        (p.ac_bits > 0 && (p.ac_bits_last < 1 || p.ac_bits_last > 14)))
        return EXR_ERROR_INVALID_ARGUMENT;
    if (src->type == EXR_SPECTRUM_NONE || src->width <= 0 || src->height <= 0 ||
        src->num_wavelengths < 2 || src->num_wavelengths > SF_MAX_BANDS)
        return EXR_ERROR_INVALID_ARGUMENT;
    n = (size_t)src->num_wavelengths;
    const float *_Nullable wl = sf_img_wavelengths(src, n);
    if (!wl || !sf_wavelengths_ok(wl, n)) return EXR_ERROR_INVALID_ARGUMENT;
    nstokes = src->type == EXR_SPECTRUM_POLARISED ? 4 : 1;
    if (exr_sc_mul_ovf((size_t)src->width, (size_t)src->height, &npix) ||
        exr_sc_mul_ovf(npix, n, &cube) || exr_sc_mul_ovf(n, n, &nn) ||
        exr_sc_mul_ovf(n, (size_t)nstokes, &j) || j > INT32_MAX)
        return EXR_ERROR_LIMIT_EXCEEDED;
    for (s = 0; s < nstokes; ++s)
        if (!sf_img_stokes(src, s, cube)) return EXR_ERROR_INVALID_ARGUMENT;
    /* OpenEXR needs the data window to be a multiple of the sampling. */
    sub = p.ac_subsample == 2 && src->width % 2 == 0 && src->height % 2 == 0;

    nch = (int32_t)(n * (size_t)nstokes);
    img.alloc = *a;
    rc = sf_image_alloc(a, &img, nch);
    if (!EXR_OK(rc)) goto fail;
    part = sf_image_part0(&img);
    h = &part->header;
    h->part_type = EXR_PART_SCANLINE;
    h->compression = EXR_COMPRESSION_HTJ2K256; /* overridden by save's comp arg */
    h->line_order = EXR_LINEORDER_INCREASING_Y;
    h->data_window.min_x = 0;
    h->data_window.min_y = 0;
    h->data_window.max_x = src->width - 1;
    h->data_window.max_y = src->height - 1;
    h->display_window = h->data_window;
    h->pixel_aspect_ratio = 1.0f;
    h->screen_window_width = 1.0f;
    part->width = src->width;
    part->height = src->height;

    {
        exr_channel *chans = exr_sc_channels_mut(h, (size_t)nch);
        for (s = 0; s < nstokes; ++s)
            for (j = 0; j < n; ++j) {
                exr_channel *ch = &chans[(size_t)s * n + j];
                int root = src->type == EXR_SPECTRUM_REFLECTIVE ? 0 : 1 + s;
                sf_channel_name(ch->name, sizeof(ch->name), root, (int)j);
                ch->pixel_type = j == 0 ? p.dc_pixel_type
                                        : (p.ac_bits > 0 ? EXR_PIXEL_HALF : EXR_PIXEL_FLOAT);
                ch->x_sampling = (j > 0 && sub) ? 2 : 1;
                ch->y_sampling = (j > 0 && sub) ? 2 : 1;
                ch->p_linear = 0;
            }
    }

    {
        double *_Owned _Nullable A = sf_alloc_f64(a, nn);
        if (!A) {
            rc = EXR_ERROR_OUT_OF_MEMORY;
            goto fail;
        }
        rc = sf_make_basis(a, wl, n, 0, A, nn);
        for (s = 0; s < nstokes && EXR_OK(rc); ++s) {
            int root = src->type == EXR_SPECTRUM_REFLECTIVE ? 0 : 1 + s;
            const float *_Nullable cb = sf_img_stokes(src, s, cube);
            if (!cb) {
                rc = EXR_ERROR_INVALID_ARGUMENT;
                break;
            }
            c = (int32_t)((size_t)s * n);
            rc = sf_encode_root(a, part, h, root, c, cb, cube, A, n, nn, src->width,
                                src->height, &p, sub);
        }
        sf_free(a, A);
        if (!EXR_OK(rc)) goto fail;
    }

    {
        uint32_t sz = (uint32_t)(n * sizeof(float));
        uint8_t *_Owned _Nullable buf = exr_safec_malloc_u8(a, sz);
        if (!buf) {
            rc = EXR_ERROR_OUT_OF_MEMORY;
            goto fail;
        }
        for (j = 0; j < n; ++j) sf_put_f32(buf, sz, j, wl[j]);
        rc = sf_set_attr(a, h, "spectralFourierWavelengths", "floatvector", buf, sz);
        exr_safec_free(a, buf);
        if (!EXR_OK(rc)) goto fail;
    }
    rc = sf_set_string(a, h, "spectralFourierVersion", EXR_SPECTRAL_FOURIER_VERSION);
    if (EXR_OK(rc)) rc = sf_set_int(a, h, "spectralFourierType", (int32_t)src->type);
    if (EXR_OK(rc) && p.ac_bits > 0) {
        uint32_t sz = (uint32_t)((n - 1) * sizeof(float));
        uint8_t *_Owned _Nullable buf = exr_safec_malloc_u8(a, sz);
        if (!buf) {
            rc = EXR_ERROR_OUT_OF_MEMORY;
        } else {
            for (j = 1; j < n; ++j) sf_put_f32(buf, sz, j - 1, (float)sf_curve_bits(&p, j, n));
            rc = sf_set_attr(a, h, "spectralFourierACBits", "floatvector", buf, sz);
            exr_safec_free(a, buf);
        }
    }
    if (EXR_OK(rc) && src->type != EXR_SPECTRUM_REFLECTIVE && src->units[0]) {
        char units[sizeof(src->units)];
        sf_put(units, sizeof(units), 0, src->units, sizeof(src->units));
        rc = sf_set_string(a, h, "emissiveUnits", units);
    }
    if (EXR_OK(rc) && src->type == EXR_SPECTRUM_POLARISED) {
        char hand[sizeof(src->handedness)];
        if (src->handedness[0])
            sf_put(hand, sizeof(hand), 0, src->handedness, sizeof(src->handedness));
        else
            sf_put(hand, sizeof(hand), 0, "left", 4);
        rc = sf_set_string(a, h, "polarisationHandedness", hand);
    }
    if (!EXR_OK(rc)) goto fail;

    *out_img = img;
    return EXR_SUCCESS;
fail:
    sf_image_free(&img);
    return rc;
}

/* ---------------------------------------------------------------- decoder */

int exr_is_spectral_fourier(const exr_header *_Nullable hdr) {
    char v[8];
    if (!hdr) return 0;
    return sf_get_string(hdr, "spectralFourierVersion", v, sizeof(v)) == EXR_SUCCESS;
}

static int sf_find_channel(const exr_header *h, const char *__counted_by(len) name,
                           size_t len) {
    size_t nc = exr_sc_num_channels(h), c, i;
    const exr_channel *chans = exr_sc_channels(h, nc);
    for (c = 0; c < nc; ++c) {
        const char *cn = chans[c].name;
        size_t cap = sizeof(chans[c].name);
        int eq = 1;
        for (i = 0; i < len && i < cap; ++i) {
            if (cn[i] != name[i]) { eq = 0; break; }
            if (!name[i]) break;
        }
        if (eq && i < len && i < cap) return (int)c;
    }
    return -1;
}

/* Stored samples -> float: raw-pattern levels (bits > 0), HALF or FLOAT. */
static void sf_convert(const uint8_t *__counted_by(bytes) src, size_t bytes, size_t unit,
                       int bits, float *__counted_by(cn) out, size_t cn) {
    (void)bytes;
    if (unit == 2 && bits > 0) {
        uint32_t q = (1u << bits) - 1u;
        size_t i;
        for (i = 0; i < cn; ++i) {
            uint16_t v;
            memcpy(&v, src + 2 * i, 2);
            out[i] = (float)((double)(v > q ? q : v) / (double)q);
        }
    } else if (unit == 2) {
        exr_sc_half_to_float(out, src, cn);
    } else {
        memcpy(out, src, cn * sizeof(float));
    }
}

/* Channel c expanded to a full-resolution float plane (bilinear when
 * subsampled, matching the 2x2 box average of the encoder). */
static exr_result sf_expand(const exr_part *part, int c, int bits,
                            float *__counted_by(npix) dst, size_t npix,
                            float *__counted_by(npix) tmp) {
    const exr_header *h = &part->header;
    size_t nc = exr_sc_num_channels(h);
    const exr_channel *chans = exr_sc_channels(h, nc);
    const exr_channel *ch = &chans[c];
    int32_t w = part->width, hgt = part->height;
    int xs = ch->x_sampling, ys = ch->y_sampling, x, y;
    int cw, chh;
    size_t cn, bytes, unit;
    /* bits > 0: HALF integer levels; bits == 0: plain HALF/FLOAT values. */
    if (bits < 0 || bits > 14 || (bits > 0 && ch->pixel_type != EXR_PIXEL_HALF) ||
        ch->pixel_type == EXR_PIXEL_UINT)
        return EXR_ERROR_INVALID_FILE;
    if (xs < 1 || ys < 1 || xs > 2 || ys > 2) return EXR_ERROR_INVALID_FILE;
    cw = exr_num_samples(h->data_window.min_x, h->data_window.max_x, xs);
    chh = exr_num_samples(h->data_window.min_y, h->data_window.max_y, ys);
    if (cw <= 0 || chh <= 0) return EXR_ERROR_INVALID_FILE;
    cn = (size_t)cw * (size_t)chh;
    if (cn > npix) return EXR_ERROR_INVALID_FILE;
    unit = ch->pixel_type == EXR_PIXEL_HALF ? 2u : 4u;
    bytes = cn * unit;
    const uint8_t *_Nullable src = exr_sc_part_plane(part, c, bytes);
    if (!src) return EXR_ERROR_INVALID_FILE;
    if (xs == 1 && ys == 1) {
        sf_convert(src, bytes, unit, bits, dst, cn);
        return EXR_SUCCESS;
    }
    sf_convert(src, bytes, unit, bits, tmp, cn);
    for (y = 0; y < hgt; ++y) {
        double fy = ((double)y + 0.5) / ys - 0.5;
        int y0 = (int)exr_math_floor64(fy), y1;
        double ty = fy - y0;
        if (y0 < 0) { y0 = 0; ty = 0.0; }
        y1 = y0 + 1 < chh ? y0 + 1 : chh - 1;
        if (y0 > chh - 1) y0 = chh - 1;
        for (x = 0; x < w; ++x) {
            double fx = ((double)x + 0.5) / xs - 0.5;
            int x0 = (int)exr_math_floor64(fx), x1;
            double tx = fx - x0, v;
            if (x0 < 0) { x0 = 0; tx = 0.0; }
            x1 = x0 + 1 < cw ? x0 + 1 : cw - 1;
            if (x0 > cw - 1) x0 = cw - 1;
            v = (1 - ty) * ((1 - tx) * tmp[(size_t)y0 * cw + x0] + tx * tmp[(size_t)y0 * cw + x1]) +
                ty * ((1 - tx) * tmp[(size_t)y1 * cw + x0] + tx * tmp[(size_t)y1 * cw + x1]);
            dst[(size_t)y * (size_t)w + (size_t)x] = (float)v;
        }
    }
    return EXR_SUCCESS;
}

exr_result exr_spectral_fourier_fill(const exr_allocator *a, const exr_part *part,
                                     uint64_t limit, exr_spectral_image *out) {
    const exr_header *h = &part->header;
    int32_t type = 0;
    int nstokes, s;
    size_t n, nn, npix, cube, total, sz, j, k = 0, px;
    exr_result rc;
    char name[64];

    if (part->is_deep || !exr_sc_part_has_images(part)) return EXR_ERROR_UNSUPPORTED;
    if (!exr_is_spectral_fourier(h)) return EXR_ERROR_UNSUPPORTED;
    if (sf_get_int(h, "spectralFourierType", &type) != EXR_SUCCESS ||
        (type != EXR_SPECTRUM_REFLECTIVE && type != EXR_SPECTRUM_EMISSIVE &&
         type != EXR_SPECTRUM_POLARISED))
        return EXR_ERROR_INVALID_FILE;
    size_t bsz = 0;
    const uint8_t *_Nullable braw = sf_find_attr(h, "spectralFourierACBits", "floatvector", &bsz);
    const uint8_t *_Nullable wraw = sf_find_attr(h, "spectralFourierWavelengths",
                                                 "floatvector", &sz);
    if (!wraw || sz % 4 != 0) return EXR_ERROR_INVALID_FILE;
    n = sz / 4;
    if (n < 2 || n > SF_MAX_BANDS) return EXR_ERROR_INVALID_FILE;
    nstokes = type == EXR_SPECTRUM_POLARISED ? 4 : 1;
    if (part->width <= 0 || part->height <= 0 ||
        exr_sc_mul_ovf((size_t)part->width, (size_t)part->height, &npix) ||
        exr_sc_mul_ovf(npix, n, &cube) || exr_sc_mul_ovf(n, n, &nn) ||
        exr_sc_mul_ovf(cube, sizeof(float) * (size_t)nstokes, &total) ||
        (limit && (uint64_t)total > limit))
        return EXR_ERROR_LIMIT_EXCEEDED;

    rc = sf_alloc_out(a, out, nstokes, cube, n);
    if (!EXR_OK(rc)) return rc;
    out->width = part->width;
    out->height = part->height;
    out->type = (exr_spectrum_type)type;
    out->num_wavelengths = (int32_t)n;
    {
        float *wl = sf_out_wavelengths(out, n);
        for (j = 0; j < n; ++j) wl[j] = sf_get_f32(wraw, sz, j);
        if (!sf_wavelengths_ok(wl, n)) return EXR_ERROR_INVALID_FILE;
    }

    double *_Owned _Nullable Ainv = sf_alloc_f64(a, nn);
    double *_Owned _Nullable accd = sf_alloc_f64(a, npix);
    float *_Owned _Nullable dc = exr_sc_alloc_f32(a, npix);
    float *_Owned _Nullable tmp = exr_sc_alloc_f32(a, npix);
    float *_Owned _Nullable ac = NULL;
    if (Ainv && exr_sc_mul_ovf(npix, n, &k) == 0) ac = exr_sc_alloc_f32(a, k);
    if (!Ainv || !accd || !dc || !tmp || !ac) {
        rc = EXR_ERROR_OUT_OF_MEMORY;
        goto done;
    }
    rc = sf_make_basis(a, sf_out_wavelengths(out, n), n, 1, Ainv, nn);

    for (s = 0; s < nstokes && EXR_OK(rc); ++s) {
        int root = type == EXR_SPECTRUM_REFLECTIVE ? 0 : 1 + s;
        size_t rsz;
        float *_Nullable dst = sf_out_stokes(out, s, cube);
        sf_range_name(name, sizeof(name), root);
        const uint8_t *_Nullable rraw = sf_find_attr(h, name, "floatvector", &rsz);
        if (!dst || !rraw || rsz != 2 * (n - 1) * 4) {
            rc = EXR_ERROR_INVALID_FILE;
            break;
        }
        /* c_0 into dc, f_j (denormalised to d_j) into ac[j*npix..]. */
        for (j = 0; j < n && EXR_OK(rc); ++j) {
            int ci;
            sf_channel_name(name, sizeof(name), root, (int)j);
            ci = sf_find_channel(h, name, sizeof(name));
            if (ci < 0) {
                rc = EXR_ERROR_INVALID_FILE;
                break;
            }
            if (j == 0) {
                rc = sf_expand(part, ci, 0, dc, npix, tmp);
            } else {
                float lo = sf_get_f32(rraw, rsz, j - 1);
                float hi = sf_get_f32(rraw, rsz, n - 1 + j - 1);
                float *plane = ac + j * npix;
                if (!(lo <= hi) || !(hi - lo < 1e30f)) {
                    rc = EXR_ERROR_INVALID_FILE;
                    break;
                }
                int bits = 0;
                if (braw) {
                    float fb = bsz == (n - 1) * 4 ? sf_get_f32(braw, bsz, j - 1) : 0.0f;
                    bits = (fb >= 1.0f && fb <= 14.0f) ? (int)fb : -1;
                }
                rc = sf_expand(part, ci, bits, plane,
                               npix, tmp);
                for (px = 0; px < npix && EXR_OK(rc); ++px)
                    plane[px] = (float)((double)plane[px] * ((double)hi - lo) + lo);
            }
        }
        if (!EXR_OK(rc)) break;
        /* c_j = d_j * c_0 in place (ac plane 0 := c_0), then g = A^-1 c. */
        for (px = 0; px < npix; ++px) ac[px] = dc[px];
        for (j = 1; j < n; ++j)
            for (px = 0; px < npix; ++px) ac[j * npix + px] *= dc[px];
        for (j = 0; j < n; ++j) {
            sf_row_plane(Ainv, n, nn, j, ac, k, npix, accd);
            for (px = 0; px < npix; ++px) dst[j * npix + px] = (float)accd[px];
        }
    }
    if (EXR_OK(rc)) {
        sf_get_string(h, "emissiveUnits", out->units, sizeof(out->units));
        sf_get_string(h, "polarisationHandedness", out->handedness,
                      sizeof(out->handedness));
    }

done:
    sf_free(a, Ainv);
    sf_free(a, accd);
    sf_free(a, dc);
    sf_free(a, tmp);
    sf_free(a, ac);
    return rc;
}
