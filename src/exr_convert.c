/*
 * TinyEXR - pixel-format conversion helpers + exr_part <-> interleaved-float
 * bridges (util module).
 *
 * Canonical working format is float32. half<->float reuses the existing F16C
 * dispatch; integer<->float goes through the util SIMD kernels (scalar
 * reference here is the source of truth). Everything is libm-free.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_contracts.h"
#include "exr_safec_helpers.h"
#include "exr_safec_part.h"

/* Round-to-nearest-even of a value already clamped to [0, ~2^22] via the
 * add/sub-magic trick (uses the default IEEE rounding mode, no libm). Matches
 * the hardware _mm_cvtps_epi32 / vcvtnq used by the SIMD kernels. */
#define EXR_ROUND_MAGIC 12582912.0f /* 2^23 + 2^22 */

/* ============================================================================
 * Audited Safe C boundary helpers
 * ========================================================================== */

/* Public void* pixel buffers hold `count` samples of their pixel type
 * (documented API contract). Attach that size once. */
__unsafe static float *__bidi_indexable cv_f32(void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, p, n * sizeof(float)); }
}
__unsafe static const float *__bidi_indexable cv_cf32(const void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const float *, p, n * sizeof(float)); }
}
__unsafe static uint32_t *__bidi_indexable cv_u32(void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint32_t *, p, n * sizeof(uint32_t)); }
}
__unsafe static const uint32_t *__bidi_indexable cv_cu32(const void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint32_t *, p, n * sizeof(uint32_t)); }
}
__unsafe static uint8_t *__bidi_indexable cv_bytes(void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, p, n); }
}
__unsafe static const uint8_t *__bidi_indexable cv_cbytes(const void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, p, n); }
}

/* Owned float scratch; the allocator promises suitably aligned storage. */
__unsafe static float *_Owned _Nullable __counted_by(n)
cv_alloc_f32(const exr_allocator *a, size_t n) {
    float *p = (float *)exr_malloc(a, n ? n * sizeof(float) : 1);
    __unsafe { return __unsafe_forge_bidi_indexable(float *, p, p ? n * sizeof(float) : 0); }
}

/* exr_simd is written once by exr_simd_init (exr_once) before any use. */
__unsafe static void cv_u8_to_f32(float *__counted_by(n) dst,
                                  const uint8_t *__counted_by(n) src, size_t n,
                                  float scale) {
    exr_simd.u8_to_f32(dst, src, n, scale);
}
__unsafe static void cv_u16_to_f32(float *__counted_by(n) dst,
                                   const uint16_t *__counted_by(n) src, size_t n,
                                   float scale) {
    exr_simd.u16_to_f32(dst, src, n, scale);
}
__unsafe static void cv_f32_to_u8(uint8_t *__counted_by(n) dst,
                                  const float *__counted_by(n) src, size_t n,
                                  float scale) {
    exr_simd.f32_to_u8(dst, src, n, scale);
}
__unsafe static void cv_f32_to_u16(uint16_t *__counted_by(n) dst,
                                   const float *__counted_by(n) src, size_t n,
                                   float scale) {
    exr_simd.f32_to_u16(dst, src, n, scale);
}

/* Legacy exr_color.c call; chroma is the header's 8-float array. */
__unsafe static exr_result cv_luminance_weights(const exr_header *h,
                                                float *__counted_by(3) yw) {
    return exr_luminance_weights(h->chromaticities, h->has_chromaticities, yw);
}

/* Zero a caller's output part (its pointer fields become NULL). */
__unsafe static void cv_part_clear(exr_part *p) { *p = (exr_part){0}; }

/* Allocate the channel and image arrays of an empty flat part. */
__unsafe static exr_result cv_part_alloc_arrays(const exr_allocator *a, exr_part *p,
                                                int channels) {
    p->header.channels =
        (exr_channel *)exr_calloc(a, (size_t)channels, sizeof(exr_channel));
    p->images = (void **)exr_calloc(a, (size_t)channels, sizeof(void *));
    return (p->header.channels && p->images) ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;
}
/* Allocate images[c] (owned by the part from here). */
__unsafe static void *_Nullable cv_part_alloc_image(const exr_allocator *a, exr_part *p,
                                                    int32_t c, size_t bytes) {
    void *__single plane = exr_malloc(a, bytes ? bytes : 1);
    exr_sc_part_set_image(p, c, plane);
    return plane;
}

/* ============================================================================
 * Scalar reference kernels (vtbl defaults)
 * ========================================================================== */

void exr_u8_to_f32_scalar(float *__counted_by(n) dst,
                          const uint8_t *__counted_by(n) src, size_t n,
                          float scale) {
    size_t i;
    for (i = 0; i < n; ++i) dst[i] = (float)src[i] * scale;
}

void exr_u16_to_f32_scalar(float *__counted_by(n) dst,
                           const uint16_t *__counted_by(n) src, size_t n,
                           float scale) {
    size_t i;
    for (i = 0; i < n; ++i) dst[i] = (float)src[i] * scale;
}

void exr_f32_to_u8_scalar(uint8_t *__counted_by(n) dst,
                          const float *__counted_by(n) src, size_t n,
                          float scale) {
    size_t i;
    for (i = 0; i < n; ++i) {
        float v = src[i] * scale;
        if (!(v > 0.0f)) v = 0.0f; /* clamps negatives and NaN to 0 */
        if (v > 255.0f) v = 255.0f;
        v = (v + EXR_ROUND_MAGIC) - EXR_ROUND_MAGIC; /* round half to even */
        dst[i] = (uint8_t)v;
    }
}

void exr_f32_to_u16_scalar(uint16_t *__counted_by(n) dst,
                           const float *__counted_by(n) src, size_t n,
                           float scale) {
    size_t i;
    for (i = 0; i < n; ++i) {
        float v = src[i] * scale;
        if (!(v > 0.0f)) v = 0.0f;
        if (v > 65535.0f) v = 65535.0f;
        v = (v + EXR_ROUND_MAGIC) - EXR_ROUND_MAGIC;
        dst[i] = (uint16_t)v;
    }
}

/* ============================================================================
 * Public integer<->float helpers (runtime SIMD-dispatched)
 * ========================================================================== */

void exr_u8_to_float(const uint8_t *__counted_by(n) src, float *__counted_by(n) dst,
                     size_t n, int normalized) {
    exr_simd_init();
    cv_u8_to_f32(dst, src, n, normalized ? (1.0f / 255.0f) : 1.0f);
}
void exr_u16_to_float(const uint16_t *__counted_by(n) src, float *__counted_by(n) dst,
                      size_t n, int normalized) {
    exr_simd_init();
    cv_u16_to_f32(dst, src, n, normalized ? (1.0f / 65535.0f) : 1.0f);
}
void exr_float_to_u8(const float *__counted_by(n) src, uint8_t *__counted_by(n) dst,
                     size_t n, int normalized) {
    exr_simd_init();
    cv_f32_to_u8(dst, src, n, normalized ? 255.0f : 1.0f);
}
void exr_float_to_u16(const float *__counted_by(n) src, uint16_t *__counted_by(n) dst,
                      size_t n, int normalized) {
    exr_simd_init();
    cv_f32_to_u16(dst, src, n, normalized ? 65535.0f : 1.0f);
}

/* ============================================================================
 * uint32 helpers (kept scalar: normalized needs double precision and the
 * float->uint32 convert does not vectorize cleanly past 2^31)
 * ========================================================================== */

static void u32_to_float(const uint32_t *__counted_by(n) src,
                         float *__counted_by(n) dst, size_t n, int norm) {
    size_t i;
    if (norm) {
        const double inv = 1.0 / 4294967295.0;
        for (i = 0; i < n; ++i) dst[i] = (float)((double)src[i] * inv);
    } else {
        for (i = 0; i < n; ++i) dst[i] = (float)src[i]; /* lossy > 2^24 */
    }
}

static void float_to_u32(const float *__counted_by(n) src,
                         uint32_t *__counted_by(n) dst, size_t n, int norm) {
    size_t i;
    const double scale = norm ? 4294967295.0 : 1.0;
    for (i = 0; i < n; ++i) {
        double v = (double)src[i] * scale;
        if (!(v > 0.0)) v = 0.0; /* negatives + NaN -> 0 */
        if (v > 4294967295.0) v = 4294967295.0;
        /* round half to even in double, then truncate */
        {
            double f = v - (double)(uint32_t)v; /* fractional part [0,1) */
            uint32_t u = (uint32_t)v;
            if (f > 0.5 || (f == 0.5 && (u & 1u))) u += 1u;
            dst[i] = u;
        }
    }
}

/* ============================================================================
 * Generic any-to-any conversion
 * ========================================================================== */

exr_result exr_convert_pixels(void *_Nullable dst_in, exr_pixel_type dst_type,
                              const void *_Nullable src_in, exr_pixel_type src_type,
                              size_t count, exr_convert_mode mode) {
    int norm = (mode == EXR_CONVERT_NORMALIZED);
    size_t sbytes, dbytes;
    if (!dst_in || !src_in) return EXR_ERROR_INVALID_ARGUMENT;
    if (count == 0) return EXR_SUCCESS;
    if (exr_sc_mul_ovf(count, exr_pixel_size(src_type), &sbytes) ||
        exr_sc_mul_ovf(count, exr_pixel_size(dst_type), &dbytes))
        return EXR_ERROR_INVALID_ARGUMENT; /* no such buffer can exist */
    uint8_t *dst = cv_bytes(dst_in, dbytes);
    const uint8_t *src = cv_cbytes(src_in, sbytes);

    if (src_type == dst_type) {
        memcpy(dst, src, sbytes);
        return EXR_SUCCESS;
    }

    /* Fast direct paths that avoid a float scratch buffer. */
    if (src_type == EXR_PIXEL_HALF && dst_type == EXR_PIXEL_FLOAT) {
        exr_sc_half_to_float(cv_f32(dst_in, count), src, count);
        return EXR_SUCCESS;
    }
    if (src_type == EXR_PIXEL_FLOAT && dst_type == EXR_PIXEL_HALF) {
        exr_sc_float_to_half(dst, cv_cf32(src_in, count), count);
        return EXR_SUCCESS;
    }
    if (src_type == EXR_PIXEL_UINT && dst_type == EXR_PIXEL_FLOAT) {
        u32_to_float(cv_cu32(src_in, count), cv_f32(dst_in, count), count, norm);
        return EXR_SUCCESS;
    }
    if (src_type == EXR_PIXEL_FLOAT && dst_type == EXR_PIXEL_UINT) {
        float_to_u32(cv_cf32(src_in, count), cv_u32(dst_in, count), count, norm);
        return EXR_SUCCESS;
    }

    /* HALF <-> UINT: widen to float in modest chunks, then narrow. */
    {
        float tmp[256];
        size_t off = 0;
        while (off < count) {
            size_t k = count - off;
            if (k > 256) k = 256;
            if (src_type == EXR_PIXEL_HALF)
                exr_sc_half_to_float(tmp, src + 2u * off, k);
            else /* src UINT */
                u32_to_float(cv_cu32(src_in, count) + off, tmp, k, norm);

            if (dst_type == EXR_PIXEL_HALF)
                exr_sc_float_to_half(dst + 2u * off, tmp, k);
            else /* dst UINT */
                float_to_u32(tmp, cv_u32(dst_in, count) + off, k, norm);
            off += k;
        }
    }
    return EXR_SUCCESS;
}

/* ============================================================================
 * exr_part <-> interleaved float bridges
 * ========================================================================== */

/* Widen one source sample of arbitrary EXR type at linear index `idx`. */
static float load_sample(const uint8_t *__counted_by(bytes) plane, size_t bytes,
                         exr_pixel_type t, size_t idx) {
    (void)bytes; /* bound only under Safe C */
    switch (t) {
        case EXR_PIXEL_HALF: {
            float f;
            exr_sc_half_to_float(&f, plane + 2u * idx, 1);
            return f;
        }
        case EXR_PIXEL_FLOAT: {
            float f;
            memcpy(&f, plane + 4u * idx, 4);
            return f;
        }
        default: { /* UINT */
            uint32_t u;
            memcpy(&u, plane + 4u * idx, 4);
            return (float)u;
        }
    }
}

/* Plane dimensions and sample anchors refer to absolute EXR coordinates. */
static exr_result part_plane_grid(const exr_part *p, int c, int *cw, int *ch) {
    const exr_channel *chans = exr_sc_channels(&p->header, exr_sc_num_channels(&p->header));
    const exr_channel *v = &chans[c];
    int64_t x1 = (int64_t)p->header.data_window.min_x + p->width - 1;
    int64_t y1 = (int64_t)p->header.data_window.min_y + p->height - 1;
    if (p->width <= 0 || p->height <= 0 || v->x_sampling <= 0 ||
        v->y_sampling <= 0 || x1 > INT32_MAX || y1 > INT32_MAX)
        return EXR_ERROR_INVALID_ARGUMENT;
    *cw = exr_num_samples(p->header.data_window.min_x, x1, v->x_sampling);
    *ch = exr_num_samples(p->header.data_window.min_y, y1, v->y_sampling);
    if (!*cw || !*ch) return EXR_ERROR_UNSUPPORTED;
    if (!exr_sc_part_image(p, c)) return EXR_ERROR_INVALID_ARGUMENT;
    return EXR_SUCCESS;
}

/* Bytes of the cw x ch plane of channel ch (validated by part_plane_grid). */
static size_t plane_bytes_of(const exr_channel *ch, int cw, int chh) {
    return (size_t)cw * (size_t)chh * exr_pixel_size(ch->pixel_type);
}

static int sampled_index(int origin, int pos, int step, int count) {
    int64_t first = -exr_floordiv(-(int64_t)origin, step) * step;
    int64_t i = exr_floordiv((int64_t)origin + pos - first, step);
    return i < 0 ? 0 : i >= count ? count - 1 : (int)i;
}

/* Owning core of exr_part_to_rgba_float (exr_convert_api.c holds the public
 * float ** wrapper, outside strict Safe C). */
float *_Owned _Nullable exr_part_to_rgba_float_new(const exr_allocator *_Nullable alloc,
                                                   const exr_part *_Nullable part,
                                                   int *out_width, int *out_height,
                                                   int *out_channels,
                                                   exr_result *status) {
    int w, h, nch, c, x, y;
    size_t total;
    const exr_allocator *_Nullable a = alloc ? alloc : exr_sc_default_allocator();
    *status = EXR_ERROR_INVALID_ARGUMENT;
    if (!a || !part || part->is_deep || !exr_sc_part_has_images(part) ||
        !exr_sc_has_channels(&part->header))
        return NULL;
    w = part->width;
    h = part->height;
    nch = part->header.num_channels;
    if (w <= 0 || h <= 0 || nch <= 0) return NULL;
    if (exr_sc_mul_ovf((size_t)w, (size_t)h, &total) ||
        exr_sc_mul_ovf(total, (size_t)nch, &total) ||
        exr_sc_mul_ovf(total, sizeof(float), &total)) {
        *status = EXR_ERROR_CORRUPT;
        return NULL;
    }

    for (c = 0; c < nch; ++c) {
        int cw, ch;
        exr_result rc = part_plane_grid(part, c, &cw, &ch);
        if (rc != EXR_SUCCESS) { *status = rc; return NULL; }
    }
    float *_Owned _Nullable buf = cv_alloc_f32(a, total / sizeof(float));
    if (!buf) { *status = EXR_ERROR_OUT_OF_MEMORY; return NULL; }

    const exr_channel *chans = exr_sc_channels(&part->header, (size_t)nch);
    for (c = 0; c < nch; ++c) {
        const exr_channel *ch = &chans[c];
        int xs = ch->x_sampling < 1 ? 1 : ch->x_sampling;
        int ys = ch->y_sampling < 1 ? 1 : ch->y_sampling;
        int cw, chh;
        (void)part_plane_grid(part, c, &cw, &chh);
        size_t pbytes = plane_bytes_of(ch, cw, chh);
        const uint8_t *_Nullable plane = exr_sc_part_plane(part, c, pbytes);
        if (!plane) continue; /* checked by part_plane_grid */
        for (y = 0; y < h; ++y) {
            int cy = sampled_index(part->header.data_window.min_y, y, ys, chh);
            for (x = 0; x < w; ++x) {
                int cx = sampled_index(part->header.data_window.min_x, x, xs, cw);
                size_t sidx = (size_t)cy * (size_t)cw + (size_t)cx;
                buf[((size_t)y * w + x) * nch + c] =
                    load_sample(plane, pbytes, ch->pixel_type, sidx);
            }
        }
    }
    *out_width = w;
    *out_height = h;
    *out_channels = nch;
    *status = EXR_SUCCESS;
    return buf;
}

/* ============================================================================
 * Luminance-chroma (Y / RY / BY) -> RGBA reconstruction
 * ========================================================================== */

/* The channel's NUL-terminated name equals the literal `lit`. */
static int name_is(const exr_channel *ch, const char *lit) {
    size_t i;
    for (i = 0;; ++i, ++lit) {
        char want = *lit;
        char have = i < sizeof(ch->name) ? ch->name[i] : '\0';
        if (want != have) return 0;
        if (!want) return 1;
    }
}

int exr_part_is_luminance_chroma(const exr_part *_Nullable part) {
    int has_y = 0, has_ry = 0, has_by = 0, has_rgb = 0;
    size_t c, nc;
    if (!part || part->is_deep || !exr_sc_part_has_images(part) ||
        !exr_sc_has_channels(&part->header))
        return 0;
    nc = exr_sc_num_channels(&part->header);
    const exr_channel *chans = exr_sc_channels(&part->header, nc);
    for (c = 0; c < nc; ++c) {
        const exr_channel *n = &chans[c];
        if (name_is(n, "Y"))
            has_y = 1;
        else if (name_is(n, "RY"))
            has_ry = 1;
        else if (name_is(n, "BY"))
            has_by = 1;
        else if (name_is(n, "R") || name_is(n, "G") || name_is(n, "B"))
            has_rgb = 1;
    }
    return has_y && has_ry && has_by && !has_rgb;
}

/* Separable linear (bilinear) upsample of a cw x ch subsampled plane to w x h.
 * Chroma sample (cx,cy) sits at full-res pixel (cx*xs, cy*ys). OpenEXR uses a
 * sharper 13-tap reconstruction filter (ImfRgbaYca); bilinear is chosen here
 * for simplicity and to stay libm-free, and is visually equivalent on the
 * smoothly-varying chroma these images carry. */
static void yc_upsample_plane(const exr_part *part, int c,
                              float *__counted_by(npx) out, size_t npx) {
    const exr_channel *chans = exr_sc_channels(&part->header, exr_sc_num_channels(&part->header));
    const exr_channel *v = &chans[c];
    int cw, ch, x, y;
    int64_t firstx = -exr_floordiv(-(int64_t)part->header.data_window.min_x,
                                  v->x_sampling) * v->x_sampling;
    int64_t firsty = -exr_floordiv(-(int64_t)part->header.data_window.min_y,
                                  v->y_sampling) * v->y_sampling;
    (void)npx; /* bound only under Safe C */
    (void)part_plane_grid(part, c, &cw, &ch);
    size_t pbytes = plane_bytes_of(v, cw, ch);
    const uint8_t *_Nullable plane = exr_sc_part_plane(part, c, pbytes);
    if (!plane) return; /* checked by part_plane_grid */
    for (y = 0; y < part->height; ++y) {
        int64_t py = (int64_t)part->header.data_window.min_y + y - firsty;
        int gy = sampled_index(part->header.data_window.min_y, y, v->y_sampling, ch);
        int gy1 = gy + 1 < ch ? gy + 1 : gy;
        float fy = py < 0 ? 0.0f : (float)(py % v->y_sampling) / v->y_sampling;
        for (x = 0; x < part->width; ++x) {
            int64_t px = (int64_t)part->header.data_window.min_x + x - firstx;
            int gx = sampled_index(part->header.data_window.min_x, x, v->x_sampling, cw);
            int gx1 = gx + 1 < cw ? gx + 1 : gx;
            float fx = px < 0 ? 0.0f : (float)(px % v->x_sampling) / v->x_sampling;
            float a = load_sample(plane, pbytes, v->pixel_type, (size_t)gy * cw + gx);
            float b = load_sample(plane, pbytes, v->pixel_type, (size_t)gy * cw + gx1);
            float d = load_sample(plane, pbytes, v->pixel_type, (size_t)gy1 * cw + gx);
            float e = load_sample(plane, pbytes, v->pixel_type, (size_t)gy1 * cw + gx1);
            float top = a + (b - a) * fx, bot = d + (e - d) * fx;
            out[(size_t)y * part->width + x] = top + (bot - top) * fy;
        }
    }
}

/* Owning core of exr_part_yc_to_rgba_float (public wrapper in
 * exr_convert_api.c). */
float *_Owned _Nullable exr_part_yc_to_rgba_float_new(const exr_allocator *_Nullable alloc,
                                                      const exr_part *_Nullable part,
                                                      int *out_width, int *out_height,
                                                      exr_result *status) {
    int w, h, x, y;
    int yi = -1, ryi = -1, byi = -1, ai = -1;
    float yw[3];
    size_t npx, total, c, nc;
    exr_result rc = EXR_SUCCESS;
    const exr_allocator *_Nullable a = alloc ? alloc : exr_sc_default_allocator();
    *status = EXR_ERROR_INVALID_ARGUMENT;
    if (!a || !part) return NULL;
    if (!exr_part_is_luminance_chroma(part)) return NULL;
    w = part->width;
    h = part->height;
    if (w <= 0 || h <= 0) return NULL;

    nc = exr_sc_num_channels(&part->header);
    const exr_channel *chans = exr_sc_channels(&part->header, nc);
    for (c = 0; c < nc; ++c) {
        const exr_channel *n = &chans[c];
        if (name_is(n, "Y"))
            yi = (int)c;
        else if (name_is(n, "RY"))
            ryi = (int)c;
        else if (name_is(n, "BY"))
            byi = (int)c;
        else if (name_is(n, "A"))
            ai = (int)c;
    }
    if (yi < 0 || ryi < 0 || byi < 0) return NULL;

    for (c = 0; c < nc; ++c) {
        int cw, ch, ci = (int)c;
        if (ci != yi && ci != ryi && ci != byi && ci != ai) continue;
        rc = part_plane_grid(part, ci, &cw, &ch);
        if (rc != EXR_SUCCESS) { *status = rc; return NULL; }
    }
    cv_luminance_weights(&part->header, yw);
    if (yw[1] == 0.0f) { *status = EXR_ERROR_CORRUPT; return NULL; } /* would divide by zero */

    if (exr_sc_mul_ovf((size_t)w, (size_t)h, &npx) ||
        exr_sc_mul_ovf(npx, sizeof(float) * 4, &total)) {
        *status = EXR_ERROR_CORRUPT; /* guards npx (and npx*4 for the chroma planes) */
        return NULL;
    }
    float *_Owned _Nullable buf = cv_alloc_f32(a, npx * 4);
    float *_Owned _Nullable ry_full = cv_alloc_f32(a, npx);
    float *_Owned _Nullable by_full = cv_alloc_f32(a, npx);
    if (!buf || !ry_full || !by_full) {
        exr_safec_free(a, ry_full);
        exr_safec_free(a, by_full);
        exr_safec_free(a, buf);
        *status = EXR_ERROR_OUT_OF_MEMORY;
        return NULL;
    }

    yc_upsample_plane(part, ryi, ry_full, npx);
    yc_upsample_plane(part, byi, by_full, npx);

    /* Convert Y + reconstructed chroma to RGB(A). */
    {
        const exr_channel *cy = &chans[yi];
        int yxs = cy->x_sampling < 1 ? 1 : cy->x_sampling;
        int yys = cy->y_sampling < 1 ? 1 : cy->y_sampling;
        int ycw, ych;
        (void)part_plane_grid(part, yi, &ycw, &ych);
        size_t ybytes = plane_bytes_of(cy, ycw, ych);
        const uint8_t *_Nullable yplane = exr_sc_part_plane(part, yi, ybytes);
        exr_pixel_type aty = (ai >= 0) ? chans[ai].pixel_type : EXR_PIXEL_HALF;
        int axs = 1, ays = 1, acw = w, ach = h;
        size_t abytes = 0;
        const uint8_t *_Nullable aplane = NULL;
        if (ai >= 0) {
            const exr_channel *ca = &chans[ai];
            axs = ca->x_sampling < 1 ? 1 : ca->x_sampling;
            ays = ca->y_sampling < 1 ? 1 : ca->y_sampling;
            (void)part_plane_grid(part, ai, &acw, &ach);
            abytes = plane_bytes_of(ca, acw, ach);
            aplane = exr_sc_part_plane(part, ai, abytes);
        }
        if (yplane) {
            for (y = 0; y < h; ++y) {
                int ycy = sampled_index(part->header.data_window.min_y, y, yys, ych);
                for (x = 0; x < w; ++x) {
                    size_t p = (size_t)y * (size_t)w + (size_t)x;
                    float Y = load_sample(yplane, ybytes, cy->pixel_type,
                                          (size_t)ycy * ycw + sampled_index(part->header.data_window.min_x, x, yxs, ycw));
                    float RY = ry_full[p];
                    float BY = by_full[p];
                    float r = (RY + 1.0f) * Y;
                    float b = (BY + 1.0f) * Y;
                    float g = (Y - r * yw[0] - b * yw[2]) / yw[1];
                    float A = 1.0f;
                    if (aplane)
                        A = load_sample(aplane, abytes, aty,
                                        (size_t)sampled_index(part->header.data_window.min_y, y, ays, ach) * acw +
                                        sampled_index(part->header.data_window.min_x, x, axs, acw));
                    buf[p * 4 + 0] = r;
                    buf[p * 4 + 1] = g;
                    buf[p * 4 + 2] = b;
                    buf[p * 4 + 3] = A;
                }
            }
        }
    }

    exr_safec_free(a, ry_full);
    exr_safec_free(a, by_full);
    *out_width = w;
    *out_height = h;
    *status = EXR_SUCCESS;
    return buf;
}

exr_result exr_rgba_float_to_part(const exr_allocator *_Nullable alloc,
                                  const float *_Nullable rgba_in, int width,
                                  int height, int channels,
                                  exr_pixel_type dst_type, exr_part *_Nullable out) {
    static const char names[4][4][2] = {
        {"Y"}, {"R", "G"}, {"R", "G", "B"}, {"R", "G", "B", "A"}};
    size_t npx, plane_bytes, total, i;
    int c;
    exr_result rc = EXR_SUCCESS;
    const exr_allocator *_Nullable a = alloc ? alloc : exr_sc_default_allocator();
    if (!a || !rgba_in || !out || width <= 0 || height <= 0 || channels < 1 ||
        channels > 4)
        return EXR_ERROR_INVALID_ARGUMENT;
    npx = (size_t)width * (size_t)height;
    if (exr_sc_mul_ovf(npx, (size_t)channels, &total))
        return EXR_ERROR_INVALID_ARGUMENT;
    /* Caller contract: width*height*channels interleaved floats. */
    const float *rgba = cv_cf32(rgba_in, total);

    cv_part_clear(out);
    out->width = width;
    out->height = height;
    out->header.part_type = EXR_PART_SCANLINE;
    out->header.compression = EXR_COMPRESSION_ZIP;
    out->header.num_channels = channels;
    out->header.data_window.min_x = 0;
    out->header.data_window.min_y = 0;
    out->header.data_window.max_x = width - 1;
    out->header.data_window.max_y = height - 1;
    out->header.display_window = out->header.data_window;
    out->header.pixel_aspect_ratio = 1.0f;
    out->header.screen_window_width = 1.0f;

    rc = cv_part_alloc_arrays(a, out, channels);
    if (!EXR_OK(rc)) goto fail;
    plane_bytes = npx * exr_pixel_size(dst_type);
    exr_channel *chans = exr_sc_channels_mut(&out->header, (size_t)channels);
    for (c = 0; c < channels; ++c) {
        exr_channel *ch = &chans[c];
        ch->name[0] = names[channels - 1][c][0];
        ch->name[1] = '\0';
        ch->pixel_type = dst_type;
        ch->x_sampling = 1;
        ch->y_sampling = 1;
        if (!cv_part_alloc_image(a, out, c, plane_bytes)) {
            rc = EXR_ERROR_OUT_OF_MEMORY;
            goto fail;
        }
    }
    /* Deinterleave + narrow each channel. */
    {
        float *_Owned _Nullable scratch = cv_alloc_f32(a, npx);
        if (!scratch) {
            rc = EXR_ERROR_OUT_OF_MEMORY;
            goto fail;
        }
        for (c = 0; c < channels; ++c) {
            for (i = 0; i < npx; ++i)
                scratch[i] = rgba[i * (size_t)channels + (size_t)c];
            rc = exr_convert_pixels(exr_sc_part_image(out, c), dst_type, scratch,
                                    EXR_PIXEL_FLOAT, npx, EXR_CONVERT_RAW);
            if (!EXR_OK(rc)) break;
        }
        exr_safec_free(a, scratch);
        if (!EXR_OK(rc)) goto fail;
    }
    return EXR_SUCCESS;

fail:
    exr_sc_part_free(a, out);
    return rc;
}
