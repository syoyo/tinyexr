/*
 * TinyEXR - separable HDR resize / resampling (util module).
 *
 * Linear-light float resampling with box / triangle / cubic kernels. The core
 * is a streaming resizer holding only a sliding window of horizontally-resampled
 * source rows (O(filter_support * dst_w) memory, independent of height). The
 * whole-image entry point wraps the same streaming core so the two paths are
 * bit-identical. The hot vertical accumulation uses the dispatched axpy kernel.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_internal.h"
#include "exr_safec_helpers.h"

/* Scalar reference for the dispatched vertical-accumulation kernel. */
void exr_axpy_scalar(float *__counted_by(n) acc, const float *__counted_by(n) x,
                     float w, size_t n) {
    size_t i;
    for (i = 0; i < n; ++i) acc[i] += x[i] * w;
}

/* ---- libm-free floor/ceil to int ----------------------------------------- */
static int ifloor(float x) {
    int i = (int)x;
    return (x < 0.0f && (float)i != x) ? i - 1 : i;
}
static int iceil(float x) {
    int i = (int)x;
    return (x > 0.0f && (float)i != x) ? i + 1 : i;
}

/* ---- filter kernels (pure arithmetic, no transcendentals) ---------------- */
static float kern_cubic(float a, float B, float C) {
    if (a < 1.0f)
        return ((12.0f - 9.0f * B - 6.0f * C) * a * a * a +
                (-18.0f + 12.0f * B + 6.0f * C) * a * a + (6.0f - 2.0f * B)) /
               6.0f;
    if (a < 2.0f)
        return ((-B - 6.0f * C) * a * a * a + (6.0f * B + 30.0f * C) * a * a +
                (-12.0f * B - 48.0f * C) * a + (8.0f * B + 24.0f * C)) /
               6.0f;
    return 0.0f;
}

static float kern_weight(exr_resize_filter f, float t) {
    float a = t < 0.0f ? -t : t;
    switch (f) {
        case EXR_RESIZE_BOX:
            return a <= 0.5f ? 1.0f : 0.0f;
        case EXR_RESIZE_TRIANGLE:
            return a < 1.0f ? 1.0f - a : 0.0f;
        case EXR_RESIZE_CATMULL_ROM:
            return kern_cubic(a, 0.0f, 0.5f);
        default: /* EXR_RESIZE_MITCHELL */
            return kern_cubic(a, 1.0f / 3.0f, 1.0f / 3.0f);
    }
}

static float filter_radius(exr_resize_filter f) {
    if (f == EXR_RESIZE_BOX) return 0.5f;
    if (f == EXR_RESIZE_TRIANGLE) return 1.0f;
    return 2.0f;
}

static int edge_idx(int j, int n, exr_edge_mode m) {
    if (n == 1) return 0;
    if (j >= 0 && j < n) return j;
    if (m == EXR_EDGE_CLAMP) return j < 0 ? 0 : n - 1;
    if (m == EXR_EDGE_WRAP) {
        j %= n;
        if (j < 0) j += n;
        return j;
    }
    { /* reflect without repeating the edge sample (period 2n-2) */
        int p = 2 * n - 2;
        j %= p;
        if (j < 0) j += p;
        return j < n ? j : p - j;
    }
}

/* ---- audited Safe C boundary helpers ------------------------------------ */
/* The allocator promises suitably aligned storage. Keep byte-to-element
 * conversions here and expose the checked element count to the caller. */
#define RESIZE_ALLOCATOR(type, name) \
    __unsafe static type *_Owned _Nullable __counted_by(n) \
    resize_alloc_##name(const exr_allocator *a, size_t n) { \
        size_t bytes; \
        if (exr_mul_ovf(n, sizeof(type), &bytes)) return NULL; \
        type *p = (type *)exr_calloc(a, n ? n : 1, sizeof(type)); \
        __unsafe { return __unsafe_forge_bidi_indexable(type *, p, bytes); } \
    }
RESIZE_ALLOCATOR(int, int)
RESIZE_ALLOCATOR(size_t, size)
RESIZE_ALLOCATOR(float, f32)
#undef RESIZE_ALLOCATOR

/* Public rows and images are sized by the caller's documented contract
 * (width * channels samples of io_type per row; height rows of row_stride).
 * These helpers attach that computed size to the caller's pointer once. */
/* Checked size arithmetic (exr_internal.h has no ownership contract). */
__unsafe static int resize_mul_ovf(size_t a, size_t b, size_t *out) {
    return exr_mul_ovf(a, b, out);
}
__unsafe static int resize_add_ovf(size_t a, size_t b, size_t *out) {
    return exr_add_ovf(a, b, out);
}

__unsafe static const uint8_t *__bidi_indexable resize_cbytes(const void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, p, n); }
}
__unsafe static uint8_t *__bidi_indexable resize_bytes(void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, p, n); }
}
__unsafe static const float *__bidi_indexable resize_cfloats(const float *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const float *, p, n * sizeof(float)); }
}
__unsafe static float *__bidi_indexable resize_floats(float *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, p, n * sizeof(float)); }
}

/* exr_half.c conversions over native-endian uint16 storage held as bytes. */
__unsafe static void resize_half_to_float(float *__counted_by(n) dst,
                                          const uint8_t *__counted_by(2 * n) src,
                                          size_t n) {
    exr_half_to_float((const uint16_t *)src, dst, n);
}
__unsafe static void resize_float_to_half(uint8_t *__counted_by(2 * n) dst,
                                          const float *__counted_by(n) src,
                                          size_t n) {
    exr_float_to_half(src, (uint16_t *)dst, n);
}

/* exr_simd is written once by exr_simd_init (exr_once) before any use. */
__unsafe static void resize_axpy(float *__counted_by(n) acc,
                                 const float *__counted_by(n) x, float w,
                                 size_t n) {
    exr_simd.axpy(acc, x, w, n);
}

static void resize_simd_init(void) { exr_simd_init(); }

__unsafe static const exr_allocator *_Static _Nullable resize_default_allocator(void) {
    return exr_default_allocator();
}

/* ---- per-axis contributor table (contiguous mapped runs) ----------------- */
typedef struct {
    int *_Owned _Nullable __bidi_indexable first;   /* [dst] first mapped source index */
    int *_Owned _Nullable __bidi_indexable n;       /* [dst] contiguous run length */
    size_t *_Owned _Nullable __bidi_indexable woff; /* [dst] offset into w */
    float *_Owned _Nullable __bidi_indexable w;     /* packed run weights */
    int dst;
    int max_n;
} axisfilter;

/* Safe C does not infer the empty aggregate after the individual field moves. */
__unsafe static void axisfilter_free(const exr_allocator *a, axisfilter *_Empties f) {
    exr_safec_free(a, _Take(f->first));
    exr_safec_free(a, _Take(f->n));
    exr_safec_free(a, _Take(f->woff));
    exr_safec_free(a, _Take(f->w));
    f->dst = 0;
    f->max_n = 0;
}

/* Compute the contiguous mapped run [first, first+n) for output index i. */
static void window_for(int s, int d, int i, exr_resize_filter filt,
                       exr_edge_mode edge, float support, float invscale,
                       int *out_first, int *out_n) {
    float center = ((float)i + 0.5f) * ((float)s / (float)d) - 0.5f;
    int lo = iceil(center - support), hi = ifloor(center + support);
    int lo_m = s, hi_m = -1, t;
    if (hi < lo) hi = lo;
    (void)filt;
    (void)invscale;
    for (t = lo; t <= hi; ++t) {
        int mi = edge_idx(t, s, edge);
        if (mi < lo_m) lo_m = mi;
        if (mi > hi_m) hi_m = mi;
    }
    if (hi_m < lo_m) { lo_m = 0; hi_m = 0; }
    *out_first = lo_m;
    *out_n = hi_m - lo_m + 1;
}

static exr_result axisfilter_build(const exr_allocator *a, int s, int d,
                                   exr_resize_filter filt, exr_edge_mode edge,
                                   axisfilter *out) {
    float fscale = (d < s) ? (float)s / (float)d : 1.0f;
    float support = filter_radius(filt) * fscale;
    float invscale = 1.0f / fscale;
    int i;
    size_t total = 0;
    axisfilter_free(a, out); /* callers pass an empty table */
    out->dst = d;
    out->max_n = 0;
    out->first = resize_alloc_int(a, (size_t)d);
    out->n = resize_alloc_int(a, (size_t)d);
    out->woff = resize_alloc_size(a, (size_t)d);
    if (!out->first || !out->n || !out->woff) goto oom;

    for (i = 0; i < d; ++i) {
        int first, n;
        window_for(s, d, i, filt, edge, support, invscale, &first, &n);
        out->first[i] = first;
        out->n[i] = n;
        out->woff[i] = total;
        if (n > out->max_n) out->max_n = n;
        total += (size_t)n;
    }
    out->w = resize_alloc_f32(a, total ? total : 1);
    if (!out->w) goto oom;

    for (i = 0; i < d; ++i) {
        float center = ((float)i + 0.5f) * ((float)s / (float)d) - 0.5f;
        int lo = iceil(center - support), hi = ifloor(center + support), t;
        float *w = out->w + out->woff[i];
        int first = out->first[i], n = out->n[i];
        float sum = 0.0f;
        if (hi < lo) hi = lo;
        for (t = lo; t <= hi; ++t) {
            int mi = edge_idx(t, s, edge);
            float wt = kern_weight(filt, (center - (float)t) * invscale);
            if (mi >= first && mi < first + n) w[mi - first] += wt;
        }
        for (t = 0; t < n; ++t) sum += w[t];
        if (sum == 0.0f) {
            w[0] = 1.0f;
        } else {
            float inv = 1.0f / sum;
            for (t = 0; t < n; ++t) w[t] *= inv;
        }
    }
    return EXR_SUCCESS;
oom:
    axisfilter_free(a, out);
    return EXR_ERROR_OUT_OF_MEMORY;
}

/* ---- pixel widen / narrow for the streaming io_type ---------------------- */
static size_t io_bytes(exr_pixel_type t) { return t == EXR_PIXEL_HALF ? 2u : 4u; }

static void widen_row(float *__counted_by(count) dst,
                      const uint8_t *__counted_by(bytes) src, size_t bytes,
                      size_t count, exr_pixel_type t) {
    (void)bytes; /* bounds only under Safe C */
    if (t == EXR_PIXEL_FLOAT) {
        memcpy(dst, src, count * sizeof(float));
    } else if (t == EXR_PIXEL_HALF) {
        resize_half_to_float(dst, src, count);
    } else {
        size_t i;
        for (i = 0; i < count; ++i) {
            uint32_t u;
            memcpy(&u, src + 4u * i, 4);
            dst[i] = (float)u;
        }
    }
}
static void narrow_row(uint8_t *__counted_by(bytes) dst, size_t bytes,
                       const float *__counted_by(count) src, size_t count,
                       exr_pixel_type t) {
    (void)bytes; /* bounds only under Safe C */
    if (t == EXR_PIXEL_FLOAT) {
        memcpy(dst, src, count * sizeof(float));
    } else if (t == EXR_PIXEL_HALF) {
        resize_float_to_half(dst, src, count);
    } else {
        size_t i;
        for (i = 0; i < count; ++i) {
            double v = (double)src[i];
            if (!(v > 0.0)) v = 0.0;
            if (v > 4294967295.0) v = 4294967295.0;
            {
                uint32_t k = (uint32_t)v;
                double f = v - (double)k;
                if (f > 0.5 || (f == 0.5 && (k & 1u))) k += 1u;
                memcpy(dst + 4u * i, &k, 4);
            }
        }
    }
}

/* ============================================================================
 * Streaming resizer
 * ========================================================================== */
struct exr_resizer {
    exr_allocator alloc;
    int sw, sh, dw, dh, channels;
    exr_pixel_type io_type;
    axisfilter fx, fy;
    /* ring of horizontally-resampled source rows, slot i at [i*rowf, +rowf) */
    int ring_cap;
    size_t rowf;    /* dw*channels floats per ring row */
    float *_Owned _Nullable __bidi_indexable ring;      /* [ring_cap*rowf] */
    int *_Owned _Nullable __bidi_indexable ring_srcy;   /* [ring_cap], -1 empty */
    int next_src;   /* expected next src_y (must be >= this value) */
    float *_Owned _Nullable __bidi_indexable srcf;      /* sw*channels widen scratch */
    float *_Owned _Nullable __bidi_indexable accum;     /* dw*channels vertical scratch */
    int cur_dst;
};

/* The custom allocator's result is a single zeroed resizer object. */
__unsafe static exr_resizer *_Owned _Nullable resizer_allocate(const exr_allocator *a) {
    return (exr_resizer *)exr_calloc(a, 1, sizeof(exr_resizer));
}

__unsafe void exr_resizer_destroy(exr_resizer *_Owned _Nullable r) {
    exr_allocator a;
    if (!r) return;
    a = r->alloc;
    axisfilter_free(&a, &r->fx);
    axisfilter_free(&a, &r->fy);
    exr_safec_free(&a, _Take(r->ring));
    exr_safec_free(&a, _Take(r->ring_srcy));
    exr_safec_free(&a, _Take(r->srcf));
    exr_safec_free(&a, _Take(r->accum));
    exr_safec_free(&a, r);
}

/* exr_resizer_create (exr_resize_api.c) forwards here: its T ** out-parameter
 * is outside strict Safe C. */
exr_resizer *_Owned _Nullable exr_resizer_new(const exr_allocator *_Nullable alloc,
                                              int sw, int sh, int dw, int dh,
                                              int channels, exr_pixel_type io_type,
                                              exr_resize_filter filter,
                                              exr_edge_mode edge,
                                              exr_result *status) {
    const exr_allocator *_Nullable a = alloc ? alloc : resize_default_allocator();
    exr_result rc;
    int i;
    size_t ring_n;
    *status = EXR_SUCCESS;
    if (!a || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 || channels < 1 ||
        channels > 4) {
        *status = EXR_ERROR_INVALID_ARGUMENT;
        return NULL;
    }
    if (sw > EXR_MAX_DIMENSION || sh > EXR_MAX_DIMENSION ||
        dw > EXR_MAX_DIMENSION || dh > EXR_MAX_DIMENSION) {
        *status = EXR_ERROR_INVALID_ARGUMENT;
        return NULL;
    }

    resize_simd_init();
    exr_resizer *_Owned _Nullable r = resizer_allocate(a);
    if (!r) {
        *status = EXR_ERROR_OUT_OF_MEMORY;
        return NULL;
    }
    r->alloc = *a;
    r->sw = sw; r->sh = sh; r->dw = dw; r->dh = dh;
    r->channels = channels;
    r->io_type = io_type;
    r->cur_dst = 0;
    r->next_src = 0;

    rc = axisfilter_build(a, sw, dw, filter, edge, &r->fx);
    if (!EXR_OK(rc)) goto fail;
    rc = axisfilter_build(a, sh, dh, filter, edge, &r->fy);
    if (!EXR_OK(rc)) goto fail;

    r->ring_cap = r->fy.max_n;
    if (r->ring_cap < 1) r->ring_cap = 1;
    r->rowf = (size_t)dw * (size_t)channels;
    if (resize_mul_ovf((size_t)r->ring_cap, r->rowf, &ring_n)) {
        rc = EXR_ERROR_OUT_OF_MEMORY;
        goto fail;
    }
    r->ring = resize_alloc_f32(a, ring_n);
    r->ring_srcy = resize_alloc_int(a, (size_t)r->ring_cap);
    r->srcf = resize_alloc_f32(a, (size_t)sw * (size_t)channels);
    r->accum = resize_alloc_f32(a, r->rowf);
    if (!r->ring || !r->ring_srcy || !r->srcf || !r->accum) {
        rc = EXR_ERROR_OUT_OF_MEMORY;
        goto fail;
    }
    for (i = 0; i < r->ring_cap; ++i) r->ring_srcy[i] = -1;
    return r;
fail:
    exr_resizer_destroy(r);
    *status = rc;
    return NULL;
}

/* Horizontal-resample one widened source row into ring slot for src_y. */
static void hresample(exr_resizer *r, int src_y) {
    int ch = r->channels, ox, c, t;
    int slot = src_y % r->ring_cap;
    /* Borrow the owned tables; exr_resizer_new sets all of them. */
    const float *_Nullable fw = r->fx.w;
    const size_t *_Nullable fwoff = r->fx.woff;
    const int *_Nullable ffirst = r->fx.first, *_Nullable fn = r->fx.n;
    float *_Nullable ring = r->ring;
    int *_Nullable srcy = r->ring_srcy;
    const float *_Nullable srcf = r->srcf;
    if (!fw || !fwoff || !ffirst || !fn || !ring || !srcy || !srcf) return;
    float *row = ring + (size_t)slot * r->rowf;
    for (ox = 0; ox < r->dw; ++ox) {
        const float *w = fw + fwoff[ox];
        int first = ffirst[ox], n = fn[ox];
        for (c = 0; c < ch; ++c) {
            float acc = 0.0f;
            for (t = 0; t < n; ++t)
                acc += w[t] * srcf[(size_t)(first + t) * ch + c];
            row[(size_t)ox * ch + c] = acc;
        }
    }
    srcy[slot] = src_y;
}

static exr_result resizer_push(exr_resizer *r, int src_y,
                               const uint8_t *__counted_by(bytes) src_row,
                               size_t bytes) {
    size_t count = (size_t)r->sw * (size_t)r->channels;
    float *_Nullable srcf = r->srcf;
    if (!srcf) return EXR_ERROR_INVALID_ARGUMENT;
    if (src_y < 0 || src_y >= r->sh) return EXR_ERROR_INVALID_ARGUMENT;
    if (src_y < r->next_src) return EXR_ERROR_INVALID_ARGUMENT;
    r->next_src = src_y + 1;
    widen_row(srcf, src_row, bytes, count, r->io_type);
    hresample(r, src_y);
    return EXR_SUCCESS;
}

/* Returns EXR_WOULD_BLOCK (and *out_dst_y = -1) until the rows the next output
 * row needs are resident; dst_row may be NULL only to probe that. */
static exr_result resizer_pull(exr_resizer *r, int *out_dst_y,
                               uint8_t *_Nullable __counted_by(bytes) dst_row,
                               size_t bytes) {
    int first, n, t, oy;
    size_t rowf = r->rowf;
    /* Borrow the owned tables; exr_resizer_new sets all of them. */
    const float *_Nullable fw = r->fy.w;
    const size_t *_Nullable fwoff = r->fy.woff;
    const int *_Nullable ffirst = r->fy.first, *_Nullable fn = r->fy.n;
    const float *_Nullable ring = r->ring;
    const int *_Nullable srcy = r->ring_srcy;
    float *_Nullable accum = r->accum;
    if (!fw || !fwoff || !ffirst || !fn || !ring || !srcy || !accum)
        return EXR_ERROR_INVALID_ARGUMENT;
    oy = r->cur_dst;
    if (oy >= r->dh) { *out_dst_y = r->dh; return EXR_SUCCESS; }
    first = ffirst[oy];
    n = fn[oy];
    /* All required source rows must be resident; else ask for more. */
    for (t = 0; t < n; ++t) {
        int sy = first + t;
        if (srcy[sy % r->ring_cap] != sy) {
            *out_dst_y = -1;
            return EXR_WOULD_BLOCK;
        }
    }
    if (!dst_row) return EXR_ERROR_INVALID_ARGUMENT;
    memset(accum, 0, rowf * sizeof(float));
    {
        const float *w = fw + fwoff[oy];
        for (t = 0; t < n; ++t) {
            const float *src = ring + (size_t)((first + t) % r->ring_cap) * rowf;
            resize_axpy(accum, src, w[t], rowf);
        }
    }
    narrow_row(dst_row, bytes, accum, rowf, r->io_type);
    *out_dst_y = oy;
    r->cur_dst = oy + 1;
    return EXR_SUCCESS;
}

exr_result exr_resizer_push_row(exr_resizer *_Nullable r, int src_y,
                                const void *_Nullable src_row) {
    if (!r || !src_row) return EXR_ERROR_INVALID_ARGUMENT;
    {
        size_t bytes = (size_t)r->sw * (size_t)r->channels * io_bytes(r->io_type);
        return resizer_push(r, src_y, resize_cbytes(src_row, bytes), bytes);
    }
}

exr_result exr_resizer_pull_row(exr_resizer *_Nullable r, int *_Nullable out_dst_y,
                                void *_Nullable dst_row) {
    if (!r || !out_dst_y) return EXR_ERROR_INVALID_ARGUMENT;
    if (!dst_row) return resizer_pull(r, out_dst_y, NULL, 0);
    {
        size_t bytes = r->rowf * io_bytes(r->io_type);
        return resizer_pull(r, out_dst_y, resize_bytes(dst_row, bytes), bytes);
    }
}

/* Span of a strided image: (h-1)*stride + row elements; 0 on overflow. */
static int image_span(int h, size_t stride, size_t row, size_t *out) {
    size_t body;
    if (h <= 0) { *out = 0; return 1; }
    if (resize_mul_ovf((size_t)(h - 1), stride, &body)) return 0;
    return !resize_add_ovf(body, row, out);
}

/* ============================================================================
 * Whole-image entry (wraps the streaming core; handles strides + premult)
 * ========================================================================== */
exr_result exr_resize_float(const exr_allocator *_Nullable alloc,
                            const float *_Nullable src_in, int src_w,
                            int src_h, size_t src_row_stride,
                            float *_Nullable dst_in, int dst_w, int dst_h,
                            size_t dst_row_stride, int channels,
                            exr_resize_filter filter, exr_edge_mode edge,
                            int alpha_channel) {
    exr_result rc = EXR_SUCCESS;
    int sy = 0, ch = channels, premult = (alpha_channel >= 0 &&
                                          alpha_channel < channels);
    size_t tightS, tightD, src_n, dst_n;
    const exr_allocator *_Nullable a = alloc ? alloc : resize_default_allocator();
    if (!a || !src_in || !dst_in || channels < 1 || channels > 4)
        return EXR_ERROR_INVALID_ARGUMENT;
    tightS = (size_t)src_w * ch;
    tightD = (size_t)dst_w * ch;
    if (src_row_stride == 0) src_row_stride = tightS;
    if (dst_row_stride == 0) dst_row_stride = tightD;

    exr_resizer *_Owned _Nullable r =
        exr_resizer_new(a, src_w, src_h, dst_w, dst_h, channels,
                        EXR_PIXEL_FLOAT, filter, edge, &rc);
    if (!r) return rc;
    /* Dimensions are validated now: the caller's images span these sizes. */
    if (!image_span(src_h, src_row_stride, tightS, &src_n) ||
        !image_span(dst_h, dst_row_stride, tightD, &dst_n)) {
        exr_resizer_destroy(r);
        return EXR_ERROR_INVALID_ARGUMENT;
    }
    const float *src = resize_cfloats(src_in, src_n);
    float *dst = resize_floats(dst_in, dst_n);

    /* scratch row big enough for either a src or dst tight row */
    size_t rowbuf_n = tightS > tightD ? tightS : tightD;
    float *_Owned _Nullable rowbuf = resize_alloc_f32(a, rowbuf_n);
    if (!rowbuf) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }

    for (;;) {
        int dy;
        rc = resizer_pull(r, &dy, (uint8_t *)rowbuf, tightD * sizeof(float));
        if (rc == EXR_WOULD_BLOCK) {
            const float *srow;
            int x, c;
            if (sy >= src_h) { rc = EXR_ERROR_CORRUPT; goto done; } /* unreachable */
            srow = src + (size_t)sy * src_row_stride;
            if (premult) {
                for (x = 0; x < src_w; ++x) {
                    float al = srow[(size_t)x * ch + alpha_channel];
                    for (c = 0; c < ch; ++c)
                        rowbuf[(size_t)x * ch + c] =
                            (c == alpha_channel) ? al
                                                 : srow[(size_t)x * ch + c] * al;
                }
                rc = resizer_push(r, sy, (const uint8_t *)rowbuf,
                                  tightS * sizeof(float));
            } else {
                rc = resizer_push(r, sy, (const uint8_t *)srow,
                                  tightS * sizeof(float));
            }
            if (!EXR_OK(rc)) goto done;
            sy++;
            continue;
        }
        if (!EXR_OK(rc)) goto done;
        if (dy >= dst_h) break; /* finished */
        /* rowbuf holds the dst row (tight); un-premultiply + scatter. */
        {
            float *drow = dst + (size_t)dy * dst_row_stride;
            int x, c;
            for (x = 0; x < dst_w; ++x) {
                if (premult) {
                    float al = rowbuf[(size_t)x * ch + alpha_channel];
                    float inv = (al != 0.0f) ? 1.0f / al : 0.0f;
                    for (c = 0; c < ch; ++c)
                        drow[(size_t)x * ch + c] =
                            (c == alpha_channel)
                                ? al
                                : rowbuf[(size_t)x * ch + c] * inv;
                } else {
                    for (c = 0; c < ch; ++c)
                        drow[(size_t)x * ch + c] = rowbuf[(size_t)x * ch + c];
                }
            }
        }
    }
    rc = EXR_SUCCESS;
done:
    exr_safec_free(a, rowbuf);
    exr_resizer_destroy(r);
    return rc;
}
