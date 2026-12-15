/*
 * TinyEXR - mid-level writer + high-level save.
 *
 * Phase 8: scanline (single + multipart) output for NONE / RLE / ZIP / ZIPS.
 * Tiled and lossy-codec writing build on the same serializer.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_out_buf.h"
#include "exr_contracts.h"
#include "exr_safec_part.h"

/* ----------------------------------------------------------------------------
 * Audited Safe C views of the legacy part/header structs and the writer's
 * own per-part arrays. Each attaches the element count the allocation was
 * made with. None keeps a pointer. (No-ops without Safe C.)
 * -------------------------------------------------------------------------- */
static uint8_t *__counted_by(n) wr_bytes(void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, p, n); }
}
static const uint8_t *_Nullable __counted_by_or_null(n)
wr_cbytes(const void *_Nullable p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, p, n); }
}
/* Non-null-counted view: the caller has checked p != NULL when n > 0. */
static const uint8_t *__counted_by(n) wr_cbytes_nn(const void *_Nullable p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, p, n); }
}
__unsafe static exr_channel *_Owned _Nullable __counted_by(n) wr_alloc_channels(const exr_allocator *a, size_t n) {
    __unsafe { return __unsafe_forge_bidi_indexable(exr_channel *, exr_calloc(a, n ? n : 1, sizeof(exr_channel)), n * sizeof(exr_channel)); }
}

__unsafe static int *_Owned _Nullable __counted_by(n) wr_alloc_int(const exr_allocator *a, size_t n) {
    __unsafe { return __unsafe_forge_bidi_indexable(int *, exr_calloc(a, n ? n : 1, sizeof(int)), n * sizeof(int)); }
}
/* Compare two EXR_MAX_NAME channel/part name fields (NUL-terminated). */
static int wr_name_cmp(const char *__counted_by(EXR_MAX_NAME) x,
                       const char *__counted_by(EXR_MAX_NAME) y) {
    size_t i;
    for (i = 0; i < EXR_MAX_NAME; ++i) {
        unsigned char cx = (unsigned char)x[i], cy = (unsigned char)y[i];
        if (cx != cy) return cx < cy ? -1 : 1;
        if (cx == 0) return 0;
    }
    return 0;
}

/* Channel-order arrays (sort_channels output) hold h->num_channels ints. */
static const int *__counted_by(n) wr_order(const int *order, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const int *, order, n * sizeof(int)); }
}
/* A channel-plane pointer table (void *[num_channels]), passed by value
 * since Safe C has no rule for pointer-to-pointer parameters. */
typedef struct {
    const void *_Unchecked _Nullable v; /* void *const[num_channels] */
} wr_planes;

/* A flat part's plane table. */
__unsafe static void wr_part_planes(const exr_part *pt, wr_planes *v) {
    v->v = pt->images;
}

/* Plane c of a flat image whose rect is (x0, y0, w, hgt): images holds
 * h->num_channels planes, each sized exactly as exr_flat_plane_bytes says
 * (the caller-provided buffers of exr_part / exr_image follow that layout). */
__unsafe static const uint8_t *__bidi_indexable
wr_flat_plane(const exr_header *h, const wr_planes *images, int c, int32_t x0,
              int32_t y0, int32_t w, int32_t hgt) {
    size_t bytes = 0, n = exr_sc_num_channels(h);
    const void *__single src = NULL;
    if (c >= 0 && (size_t)c < n) {
        void *const *imgs =
            __unsafe_forge_bidi_indexable(void *const *, images->v, n * sizeof(void *));
        src = imgs[c];
    }
    if (!src || exr_flat_plane_bytes(h, c, x0, y0, w, hgt, &bytes) != EXR_SUCCESS)
        bytes = 0;
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, src, src ? bytes : 0); }
}
/* Plane c of a pyramid level image: an lw x lh grid sampled by the channel's
 * x/y sampling (exr_mip.c allocates exactly this). */
__unsafe static const uint8_t *__bidi_indexable
wr_level_plane(const exr_header *h, const wr_planes *level_img, int c, int lw, int lh) {
    size_t n = exr_sc_num_channels(h), bytes = 0, samples;
    const exr_channel *ch = &exr_sc_channels(h, n)[c];
    int xs = ch->x_sampling < 1 ? 1 : ch->x_sampling;
    int ys = ch->y_sampling < 1 ? 1 : ch->y_sampling;
    int gw = exr_num_samples(0, lw - 1, xs), gh = exr_num_samples(0, lh - 1, ys);
    void *const *imgs =
        __unsafe_forge_bidi_indexable(void *const *, level_img->v, n * sizeof(void *));
    const void *__single src = imgs[c];
    if (gw < 0 || gh < 0 || exr_mul_ovf((size_t)gw, (size_t)gh, &samples) ||
        exr_mul_ovf(samples, exr_pixel_size(ch->pixel_type), &bytes))
        bytes = 0;
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, src, src ? bytes : 0); }
}
/* Caller-provided block-local buffers: chan holds num_channels entries, each
 * data pointer valid for .size bytes (validate_*_buffers checked them). */
__unsafe static const uint8_t *__bidi_indexable
wr_chan_buf(const exr_const_buffer *chan, size_t nchan, int c) {
    (void)nchan; /* bound only under Safe C */
    const exr_const_buffer *v =
        __unsafe_forge_bidi_indexable(const exr_const_buffer *, chan, nchan * sizeof(exr_const_buffer));
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, v[c].data, v[c].data ? v[c].size : 0); }
}
/* Length of an EXR_MAX_NAME name field (bounded). */
static size_t wr_name_len(const char *__counted_by(EXR_MAX_NAME) nm) {
    size_t i = 0;
    while (i < EXR_MAX_NAME && nm[i]) ++i;
    return i;
}


/* ---- growable output buffer ---------------------------------------------- */

typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    uint8_t *_Unchecked _Nullable data; /* owned; cap bytes, len used */
    size_t len, cap;
    exr_result err;
    uint64_t limit;
    int count_only;
} obuf;

static const void *_Nullable obuf_data(const obuf *b) {
    __unsafe { return b->data; }
}
__unsafe static void obuf_free_data(obuf *b) {
    exr_free(b->a, b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

__unsafe static void ob_reserve(obuf *b, size_t extra) {
    size_t need;
    if (b->err) return;
    if (exr_add_ovf(b->len, extra, &need) ||
        (b->limit && (uint64_t)need > b->limit)) {
        b->err = EXR_ERROR_LIMIT_EXCEEDED; return;
    }
    if (b->count_only) return;
    if (need <= b->cap) return;
    {
        size_t ncap = b->cap ? b->cap : 256;
        uint8_t *nd;
        while (ncap < need) {
            if (ncap > (SIZE_MAX / 2)) { b->err = EXR_ERROR_OUT_OF_MEMORY; return; }
            ncap *= 2;
        }
        if (b->limit && (uint64_t)ncap > b->limit) ncap = (size_t)b->limit;
        nd = (uint8_t *)exr_malloc(b->a, ncap);
        if (!nd) { b->err = EXR_ERROR_OUT_OF_MEMORY; return; }
        if (b->data) {
            if (b->len) memcpy(wr_bytes(nd, b->len), wr_cbytes(b->data, b->len), b->len);
            exr_free(b->a, b->data);
        }
        b->data = nd;
        b->cap = ncap;
    }
}
/* Append n bytes from p (p may be NULL only for count-only buffers). */
static void ob_bytes(obuf *b, const void *__sized_by_or_null(n) p, size_t n) {
    ob_reserve(b, n);
    if (b->err) return;
    if (!b->count_only && n && p)
        __unsafe { memcpy(wr_bytes(b->data, b->cap) + b->len, p, n); }
    b->len += n;
}
static void ob_u8(obuf *b, uint8_t v) { ob_bytes(b, &v, 1); }
static void ob_u32(obuf *b, uint32_t v) {
    uint8_t t[4];
    exr_wr_u32(t, v);
    ob_bytes(b, t, 4);
}
static void ob_i32(obuf *b, int32_t v) { ob_u32(b, (uint32_t)v); }
static void ob_u64(obuf *b, uint64_t v) {
    uint8_t t[8];
    exr_wr_u64(t, v);
    ob_bytes(b, t, 8);
}
/* Append a NUL-terminated string including its NUL. */
static void ob_u8(obuf *b, uint8_t v);
/* Append a NUL-terminated string including its NUL. */
static void ob_cstr(obuf *b, const char *s) {
    size_t n = exr_strlen(s);
    const char *v = __null_terminated_to_indexable(s);
    ob_bytes(b, v, n);
    ob_u8(b, 0);
}
/* Append an EXR_MAX_NAME name field as a string (with NUL). */
static void ob_name(obuf *b, const char *__counted_by(EXR_MAX_NAME) nm) {
    ob_bytes(b, nm, wr_name_len(nm));
    ob_u8(b, 0);
}
/* Append a legacy NUL-terminated attribute string (name/type of exr_attr). */
__unsafe static void ob_legacy_str(obuf *b, const char *s) {
    ob_cstr(b, __unsafe_forge_null_terminated(const char *, s));
}

/* attribute: name\0 type\0 size(i32) data */
static void ob_attr(obuf *b, const char *name, const char *type,
                    const void *__sized_by_or_null(size) data, uint32_t size) {
    ob_cstr(b, name);
    ob_cstr(b, type);
    ob_i32(b, (int32_t)size);
    ob_bytes(b, data, size);
}

/* ---- channel sort -------------------------------------------------------- */

/* order holds h->num_channels entries. */
static exr_result sort_channels(const exr_allocator *a, const exr_header *h,
                                int *__counted_by(norder) order, size_t norder) {
    int i, n = h->num_channels;
    int *_Owned _Nullable tmp;
    size_t width;
    const exr_channel *chs = exr_sc_channels(h, exr_sc_num_channels(h));
    if ((size_t)(n > 0 ? n : 0) != norder) return EXR_ERROR_INVALID_ARGUMENT;
    for (i = 0; i < n; ++i) order[i] = i;
    tmp = wr_alloc_int(a, norder);
    if (!tmp) return EXR_ERROR_OUT_OF_MEMORY;
    for (width = 1; width < (size_t)n; width *= 2) {
        size_t base, k;
        for (base = 0; base < (size_t)n; base += width * 2) {
            size_t l = base, m = base + width, r = m + width, k = base;
            size_t le = m < (size_t)n ? m : (size_t)n;
            size_t re = r < (size_t)n ? r : (size_t)n;
            if (m > (size_t)n) m = (size_t)n;
            while (l < le && m < re) {
                if (wr_name_cmp(chs[order[l]].name, chs[order[m]].name) <= 0)
                    tmp[k++] = order[l++];
                else
                    tmp[k++] = order[m++];
            }
            while (l < le) tmp[k++] = order[l++];
            while (m < re) tmp[k++] = order[m++];
        }
        for (k = 0; k < (size_t)n; ++k) order[k] = tmp[k];
        if (width > (size_t)n / 2) break;
    }
    for (i = 1; i < n; ++i)
        if (wr_name_cmp(chs[order[i - 1]].name, chs[order[i]].name) == 0) {
            exr_safec_free(a, tmp); return EXR_ERROR_INVALID_ARGUMENT;
        }
    exr_safec_free(a, tmp);
    return EXR_SUCCESS;
}

/* ---- header serialization ------------------------------------------------ */

static const char *_Static part_type_string(exr_part_type t) {
    switch (t) {
    case EXR_PART_SCANLINE: return "scanlineimage";
    case EXR_PART_TILED: return "tiledimage";
    case EXR_PART_DEEP_SCANLINE: return "deepscanline";
    case EXR_PART_DEEP_TILED: return "deeptile";
    }
    return "scanlineimage";
}

static void write_box2i(obuf *b, const char *name, const exr_box2i *w) {
    uint8_t t[16];
    exr_wr_i32(t, w->min_x);
    exr_wr_i32(t + 4, w->min_y);
    exr_wr_i32(t + 8, w->max_x);
    exr_wr_i32(t + 12, w->max_y);
    ob_attr(b, name, "box2i", t, 16);
}

/* Standard attributes the writer emits itself; custom-attribute round-trip
 * skips these so they are never duplicated. */
static int is_reserved_attr_name(const char *name) {
    static const char *const reserved[] = {
        "channels",         "compression",      "dataWindow",
        "displayWindow",    "lineOrder",        "pixelAspectRatio",
        "chromaticities",    "screenWindowCenter", "screenWindowWidth", "tiles",
        "name",             "type",             "chunkCount",
        "version",          "maxSamplesPerPixel"};
    size_t i;
    for (i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i)
        if (exr_strcmp(name, reserved[i]) == 0) return 1;
    return 0;
}

/* A caller-attached attribute list (h->attrs->count entries), and the
 * per-attribute emit: name/type are NUL-terminated by construction. */
__unsafe static int wr_has_attrs(const exr_header *h) {
    return h->attrs != NULL;
}
__unsafe static uint32_t wr_attrs_count(const exr_header *h) {
    return h->attrs ? h->attrs->count : 0;
}
__unsafe static const exr_attr *__counted_by(n)
wr_attrs(const exr_header *h, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_attr *, h->attrs->items,
                                         n * sizeof(exr_attr));
}
__unsafe static int wr_attr_reserved(const exr_attr *at) {
    return is_reserved_attr_name(
        __unsafe_forge_null_terminated(const char *, at->name));
}
__unsafe static void wr_emit_legacy_attr(obuf *b, const exr_attr *at) {
    ob_legacy_str(b, at->name);
    ob_legacy_str(b, at->type_name);
    ob_i32(b, (int32_t)at->size);
    ob_bytes(b, wr_cbytes(at->data, at->size), at->size);
}

/* Old tinyexr ZSTD parts are rewritten in the OpenEXR layout. */
static exr_compression w_comp(exr_compression c) {
    return c == EXR_COMPRESSION_ZSTD_LEGACY ? EXR_COMPRESSION_ZSTD : c;
}

/* order (or NULL for header order) holds h->num_channels entries; part_name
 * is an EXR_MAX_NAME name field. */
static void write_header(obuf *b, const exr_header *h, const int *order,
                                  exr_compression comp, int multipart,
                                  uint32_t chunk_count, int32_t max_samples,
                                  const char *__counted_by(EXR_MAX_NAME) part_name) {
    size_t nch = exr_sc_num_channels(h);
    const exr_channel *chs = exr_sc_channels(h, nch);
    const int *ov = order ? wr_order(order, nch) : NULL;
    /* channels */
    {
        obuf cl = {0};
        int i;
        cl.a = b->a;
        cl.count_only = b->count_only;
        cl.limit = b->limit;
        for (i = 0; i < h->num_channels; ++i) {
            const exr_channel *c = &chs[ov ? ov[i] : i];
            uint8_t t[16];
            ob_name(&cl, c->name);
            exr_wr_i32(t, (int32_t)c->pixel_type);
            t[4] = c->p_linear;
            t[5] = t[6] = t[7] = 0;
            exr_wr_i32(t + 8, c->x_sampling);
            exr_wr_i32(t + 12, c->y_sampling);
            ob_bytes(&cl, t, 16);
        }
        ob_u8(&cl, 0); /* terminator */
        if (cl.err) { b->err = cl.err; }
        else if (obuf_data(&cl))
            ob_attr(b, "channels", "chlist",
                    wr_cbytes_nn(obuf_data(&cl), cl.len), (uint32_t)cl.len);
        else ob_attr(b, "channels", "chlist", wr_cbytes_nn("", 0), 0);
        obuf_free_data(&cl);
    }

    {
        uint8_t c8 = (uint8_t)comp;
        ob_attr(b, "compression", "compression", &c8, 1);
    }
    write_box2i(b, "dataWindow", &h->data_window);
    {
        exr_box2i dw = h->display_window;
        if (dw.max_x < dw.min_x || dw.max_y < dw.min_y) dw = h->data_window;
        write_box2i(b, "displayWindow", &dw);
    }
    {
        uint8_t lo = (uint8_t)h->line_order;
        ob_attr(b, "lineOrder", "lineOrder", &lo, 1);
    }
    {
        uint8_t t[4];
        exr_wr_f32(t, h->pixel_aspect_ratio != 0 ? h->pixel_aspect_ratio : 1.0f);
        ob_attr(b, "pixelAspectRatio", "float", t, 4);
    }
    if (h->has_chromaticities) {
        uint8_t t[32];
        int i;
        for (i = 0; i < 8; ++i) exr_wr_f32(t + (size_t)i * 4, h->chromaticities[i]);
        ob_attr(b, "chromaticities", "chromaticities", t, 32);
    }
    {
        uint8_t t[8];
        exr_wr_f32(t, h->screen_window_center_x);
        exr_wr_f32(t + 4, h->screen_window_center_y);
        ob_attr(b, "screenWindowCenter", "v2f", t, 8);
    }
    {
        uint8_t t[4];
        exr_wr_f32(t, h->screen_window_width != 0 ? h->screen_window_width : 1.0f);
        ob_attr(b, "screenWindowWidth", "float", t, 4);
    }
    if (h->tiled) {
        uint8_t t[9];
        exr_wr_u32(t, h->tile_x_size);
        exr_wr_u32(t + 4, h->tile_y_size);
        t[8] = (uint8_t)((h->level_mode & 0x0f) | ((h->rounding_mode & 0x0f) << 4));
        ob_attr(b, "tiles", "tiledesc", t, 9);
    }
    if (multipart) {
        const char *ty = part_type_string(h->part_type);
        ob_attr(b, "name", "string", part_name, (uint32_t)wr_name_len(part_name));
        ob_attr(b, "type", "string", __null_terminated_to_indexable(ty),
                (uint32_t)exr_strlen(ty));
        {
            uint8_t t[4];
            exr_wr_i32(t, (int32_t)chunk_count);
            ob_attr(b, "chunkCount", "int", t, 4);
        }
    }
    if (h->part_type == EXR_PART_DEEP_SCANLINE ||
        h->part_type == EXR_PART_DEEP_TILED) {
        uint8_t t[4];
        if (!multipart) {
            const char *ty = part_type_string(h->part_type);
            ob_attr(b, "type", "string", __null_terminated_to_indexable(ty),
                    (uint32_t)exr_strlen(ty));
        }
        exr_wr_i32(t, 1);
        ob_attr(b, "version", "int", t, 4); /* deep data version */
        exr_wr_i32(t, max_samples);
        ob_attr(b, "maxSamplesPerPixel", "int", t, 4);
    }
    /* Emit any custom attributes attached by the caller (e.g. spectral
     * metadata), skipping the standard ones written above. */
    if (wr_has_attrs(h)) {
        uint32_t i;
        const exr_attr *items = wr_attrs(h, wr_attrs_count(h));
        for (i = 0; i < wr_attrs_count(h); ++i) {
            const exr_attr *at = &items[i];
            if (wr_attr_reserved(at))
                continue;
            wr_emit_legacy_attr(b, at);
        }
    }
    ob_u8(b, 0); /* end of header */
}

/* ---- scanline gather ----------------------------------------------------- */

/* images: the part's flat planes over its data window (w x hgt). */
static void gather_scanline_block(const exr_header *h, const int *order_raw,
                                  const wr_planes *images, int w, int hgt, int y0,
                                  int nlines, uint8_t *__counted_by(block_size) block,
                                  size_t block_size) {
    (void)block_size; /* bound only under Safe C */
    int xmin = h->data_window.min_x, xmax = h->data_window.max_x;
    int ymin = h->data_window.min_y;
    size_t nch = exr_sc_num_channels(h);
    const exr_channel *chs = exr_sc_channels(h, nch);
    const int *order = wr_order(order_raw, nch);
    size_t off = 0;
    int line, oi;
    for (line = 0; line < nlines; ++line) {
        int yy = y0 + line;
        for (oi = 0; oi < h->num_channels; ++oi) {
            int c = order[oi];
            int xs = chs[c].x_sampling, ys = chs[c].y_sampling;
            size_t ps = exr_pixel_size(chs[c].pixel_type);
            int nx, cw, row;
            if ((yy % ys) != 0) continue;
            nx = exr_num_samples(xmin, xmax, xs);
            cw = nx;
            row = exr_num_samples(ymin, yy, ys) - 1;
            memcpy(block + off,
                   wr_flat_plane(h, images, c, xmin, ymin, w, hgt) + (size_t)row * cw * ps,
                   (size_t)nx * ps);
            off += (size_t)nx * ps;
        }
    }
}

static void gather_tile_block(const exr_header *h, const int *order_raw,
                              const wr_planes *images, int w, int hgt, int abs_x0,
                              int abs_y0, int tile_w, int tile_h,
                              uint8_t *__counted_by(block_size) block,
                              size_t block_size) {
    (void)block_size; /* bound only under Safe C */
    int xmin = h->data_window.min_x, xmax = h->data_window.max_x;
    int ymin = h->data_window.min_y;
    size_t nch = exr_sc_num_channels(h);
    const exr_channel *chs = exr_sc_channels(h, nch);
    const int *order = wr_order(order_raw, nch);
    size_t off = 0;
    int row, oi;
    for (row = 0; row < tile_h; ++row) {
        int yy = abs_y0 + row;
        for (oi = 0; oi < h->num_channels; ++oi) {
            int c = order[oi];
            int xs = chs[c].x_sampling, ys = chs[c].y_sampling;
            size_t ps = exr_pixel_size(chs[c].pixel_type);
            int tnx, cw, ch_row, ch_col;
            if ((yy % ys) != 0) continue;
            tnx = exr_num_samples(abs_x0, (int64_t)abs_x0 + tile_w - 1, xs);
            if (tnx <= 0) continue;
            cw = exr_num_samples(xmin, xmax, xs);
            ch_row = exr_num_samples(ymin, yy, ys) - 1;
            ch_col = exr_num_samples(xmin, (int64_t)abs_x0 - 1, xs);
            memcpy(block + off,
                   wr_flat_plane(h, images, c, xmin, ymin, w, hgt) +
                       ((size_t)ch_row * cw + ch_col) * ps,
                   (size_t)tnx * ps);
            off += (size_t)tnx * ps;
        }
    }
}

/* Gather a tile from a level image into the canonical block. level_img[c] is
 * the channel's sampled grid (exr_num_samples(0,lw-1,xs) wide). x0/y0 are the
 * tile's level-local pixel origin. */
static void gather_level_tile(const exr_header *h, const int *order_raw,
                              const wr_planes *level_img, int lw, int lh, int x0,
                              int y0, int tw, int th,
                              uint8_t *__counted_by(block_size) block,
                              size_t block_size) {
    (void)block_size; /* bound only under Safe C */
    size_t off = 0;
    int row, oi;
    size_t nch = exr_sc_num_channels(h);
    const exr_channel *chs = exr_sc_channels(h, nch);
    const int *order = wr_order(order_raw, nch);
    for (row = 0; row < th; ++row) {
        int yy = y0 + row;
        for (oi = 0; oi < h->num_channels; ++oi) {
            int c = order[oi];
            int xs = chs[c].x_sampling < 1 ? 1 : chs[c].x_sampling;
            int ys = chs[c].y_sampling < 1 ? 1 : chs[c].y_sampling;
            size_t ps = exr_pixel_size(chs[c].pixel_type);
            int gw, g0, cnt;
            if ((yy % ys) != 0) continue;
            gw = exr_num_samples(0, lw - 1, xs);    /* grid width */
            g0 = ((int)(((int64_t)x0 + xs - 1) / xs));              /* first sampled col idx */
            cnt = exr_num_samples(x0, (int64_t)x0 + tw - 1, xs);
            if (cnt > 0)
                memcpy(block + off,
                       wr_level_plane(h, level_img, c, lw, lh) +
                           ((size_t)(yy / ys) * gw + g0) * ps,
                       (size_t)cnt * ps);
            off += (size_t)cnt * ps;
        }
    }
}


/* Offset-table / on-disk chunk order for scan-line parts.
 *
 * For DECREASING_Y, OpenEXR writes (and validates) scan-line blocks from the
 * highest y down; the offset table entry for block `ci` still lives at index
 * `ci`, but the file order is reversed. Writing increasing-y chunks with a
 * DECREASING_Y line order makes OpenEXR reject the file ("Invalid chunk
 * index"), so the emit loops map write-step -> block index here. */
static uint32_t wr_scanline_block_index(exr_line_order order, uint32_t n,
                                        uint32_t step) {
    if (order == EXR_LINEORDER_DECREASING_Y && n > 0) return n - 1u - step;
    return step;
}

/* Typed views over allocations whose element count the caller tracks. Only
 * used inside __unsafe functions (the trust base of this file). */
#define WR_SPAN(T, p, n) \
    __unsafe_forge_bidi_indexable(T *, (p), (size_t)(n) * sizeof(T))
#define WR_ALLOC(T, a, n)                                                      \
    __unsafe_forge_bidi_indexable(                                             \
        T *, exr_calloc((a), (n) ? (size_t)(n) : 1, sizeof(T)),                \
        ((n) ? (size_t)(n) : 1) * sizeof(T))

/* Whether a caller's channel buffer has storage. */
__unsafe static int wr_cbuf_has_data(const exr_const_buffer *b) {
    return b->data != NULL;
}

/* A caller's per-channel buffer array (n entries). */
__unsafe static const exr_const_buffer *__counted_by(n)
wr_cbufs(const exr_const_buffer *p, size_t n) {
    (void)n; /* bound only under Safe C */
    return WR_SPAN(const exr_const_buffer, p, n);
}

/* A caller's per-pixel deep sample counts (n entries). */
static const int32_t *__counted_by(n)
wr_ccounts(const int32_t *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return WR_SPAN(const int32_t, p, n); }
}

/* Trust base for the streaming deep entry points: build the void* plane
 * array deep_encode expects from the caller's channel buffers, view the
 * caller's counts as a plain pointer for the block-local part, free a plane
 * array, and allocate a zeroed uint64 array as an owned counted span. */
/* Span accessors over legacy part fields (counts/names attach the sizes the
 * caller tracks). */
__unsafe static const exr_part *__counted_by(n)
wr_parts_span(const exr_part *parts, size_t n) {
    (void)n; /* bound only under Safe C */
    return WR_SPAN(const exr_part, parts, n);
}
__unsafe static int wr_pt_planes_present(const exr_part *pt, size_t nch) {
    void *const *imgs = WR_SPAN(void *const, pt->images, nch);
    size_t c;
    for (c = 0; c < nch; ++c)
        if (!imgs[c]) return 0;
    return 1;
}
__unsafe static int wr_pt_deep_planes_present(const exr_part *pt, size_t nch,
                                              size_t total) {
    void *const *dimgs = WR_SPAN(void *const, pt->deep_images, nch);
    size_t c;
    for (c = 0; c < nch; ++c)
        if (!dimgs[c] && total) return 0;
    return 1;
}
__unsafe static const int32_t *wr_pt_counts(const exr_part *pt) {
    return pt->deep_sample_counts;
}
__unsafe static int wr_pt_has_deep(const exr_part *pt) {
    return pt->deep_sample_counts != NULL && pt->deep_images != NULL;
}
static uint8_t *obuf_data_mut(obuf *b) {
    __unsafe { return b->data; }
}

typedef struct {
    void *_Unchecked _Nullable v; /* void *[channel_count]; owned with the array */
} wr_deep_arr;
__unsafe static exr_result wr_deep_planes(const exr_allocator *a,
                                          const exr_const_buffer *chan_samp,
                                          size_t channel_count, wr_deep_arr *out) {
    void **planes = WR_ALLOC(void *, a, channel_count);
    const exr_const_buffer *cs;
    size_t c;
    out->v = NULL;
    if (!planes) return EXR_ERROR_OUT_OF_MEMORY;
    cs = WR_SPAN(const exr_const_buffer, chan_samp, channel_count);
    for (c = 0; c < channel_count; ++c)
        planes[c] = __unsafe_forge_single(void *, (uintptr_t)cs[c].data);
    out->v = (void *_Unchecked)planes;
    return EXR_SUCCESS;
}
__unsafe static int32_t *wr_deep_counts(const int32_t *counts) {
    return __unsafe_forge_single(int32_t *, (uintptr_t)counts);
}
__unsafe static void wr_free_planes(const exr_allocator *a, const wr_deep_arr *planes) {
    exr_free(a, planes->v);
}
__unsafe static void wr_deep_blk(exr_part *blk, const exr_header *h, int width,
                                 int height, const wr_deep_arr *planes,
                                 const int32_t *counts, uint64_t total) {
    *blk = (exr_part){0};
    blk->header = *h;
    blk->width = width;
    blk->height = height;
    blk->is_deep = 1;
    blk->deep_sample_counts = wr_deep_counts(counts);
    blk->deep_images = (void **)planes->v;
    blk->deep_total_samples = total;
}
__unsafe static uint64_t *_Owned _Nullable __bidi_indexable
wr_u64_calloc(const exr_allocator *a, size_t n) {
    return WR_ALLOC(uint64_t, a, n);
}

/* A compressed payload owned by the writer (freed with exr_free). */
typedef struct {
    uint8_t *_Unchecked _Nullable data;
    size_t size;
} wr_blob;

__unsafe static uint8_t *_Unchecked _Nullable wr_unown(uint8_t *_Owned _Nullable p) {
    return (uint8_t *_Unchecked)p;
}

static void wr_take(wr_blob *dst, exr_out_buf *_Empties src) {
    dst->size = src->size;
    dst->data = wr_unown(_Take(src->data));
    src->size = 0;
}

__unsafe static void wr_blob_free(const exr_allocator *a, wr_blob *x) {
    exr_free(a, x->data);
    x->data = NULL;
    x->size = 0;
}

static void ob_blob(obuf *b, const wr_blob *x) {
    __unsafe { ob_bytes(b, wr_cbytes(x->data, x->size), x->size); }
}

/* Compress one canonical block into *out (out->data owned on success). */
static exr_result wr_compress(const exr_codec_ctx *cx,
                                       const uint8_t *__counted_by(n) block,
                                       size_t n, wr_blob *out) {
    exr_out_buf ob = {0};
    exr_result rc = exr_compress_block_owned(cx, block, n, &ob);
    wr_take(out, &ob);
    return rc;
}

/* Codec context for one block; chs holds nch entries. */
__unsafe static void wr_cx_init(exr_codec_ctx *cx, const exr_allocator *a,
                                exr_context *_Nullable context, exr_compression comp,
                                const exr_channel *_Unchecked _Nullable chs_raw,
                                int32_t nch, int32_t x, int32_t y, int32_t w,
                                int32_t nl) {
    const exr_channel *chs = WR_SPAN(const exr_channel, chs_raw, nch);
    cx->alloc = a;
    cx->context = context;
    cx->compression = comp;
    cx->num_channels = nch;
    cx->channels = chs;
    cx->x = x;
    cx->y = y;
    cx->width = w;
    cx->num_lines = nl;
    cx->jxl_mantissa_bits = 0; /* see wr_cx_options */
    cx->jxl_distance = 0.0f;
    cx->threads = 1;
}

#if defined(EXR_USE_THREADS)
/* Workers each of n chunks compressed at once may use inside its codec: the
 * threads the chunks leave idle, shared out. */
static int wr_inner_threads(uint32_t n) {
    int t = exr_get_num_threads();
    if (n == 0u || (uint32_t)t <= n) return 1;
    /* Rounded up: at most twice the threads run, and none sits idle. */
    return (int)(((uint32_t)t + n - 1u) / n);
}
#endif

/* The codec options a part's header carries. */
__unsafe static void wr_cx_options(exr_codec_ctx *cx, const exr_header *h) {
    int32_t bits = 0;
    if (cx->compression == EXR_COMPRESSION_JXL &&
        exr_header_get_int_attribute(h, EXR_ATTR_JXL_MANTISSA_BITS, &bits) ==
            EXR_SUCCESS)
        cx->jxl_mantissa_bits = bits;
    if (cx->compression == EXR_COMPRESSION_JXL) {
        float distance = 0.0f;
        if (exr_header_get_float_attribute(h, EXR_ATTR_JXL_DISTANCE,
                                           &distance) == EXR_SUCCESS &&
            distance > 0.0f)
            cx->jxl_distance = distance;
    }
}

/* Allocate an n-byte scratch block. */
#if defined(EXR_USE_THREADS) /* the parallel encoders keep _Unchecked blocks */
__unsafe static uint8_t *_Unchecked _Nullable wr_alloc_block(const exr_allocator *a,
                                                   size_t n) {
    return (uint8_t *_Unchecked)exr_malloc(a, n ? n : 1);
}
#endif

/* One compressed deep block (offset table + sample data) plus its result, so a
 * worker can produce it while the driver writes earlier blocks in order. */
typedef struct {
    wr_blob off, samp;
    uint64_t usamp;
    exr_result rc;
} deep_block_out;

__unsafe static void deep_blocks_free(const exr_allocator *a,
                                      deep_block_out *_Unchecked _Nullable o_raw,
                                      uint32_t n) {
    deep_block_out *o = WR_SPAN(deep_block_out, o_raw, n);
    uint32_t i;
    for (i = 0; i < n; ++i) {
        wr_blob_free(a, &o[i].off);
        wr_blob_free(a, &o[i].samp);
    }
    exr_free(a, o_raw);
}

static void deep_block_write(obuf *b, const deep_block_out *o) {
    ob_u64(b, (uint64_t)o->off.size);
    ob_u64(b, (uint64_t)o->samp.size);
    ob_u64(b, o->usamp);
    ob_blob(b, &o->off);
    ob_blob(b, &o->samp);
}

/* Parallel tile encode for one deep level. */
typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    exr_compression comp;
    const exr_part *_Unchecked _Nullable lvl;
    const uint64_t *_Unchecked _Nullable lpfx;
    int tx, ty, nxt;
    deep_block_out *_Unchecked _Nullable out;
    uint32_t nout;
} deep_tile_enc_ctx;

__unsafe static void deep_tile_enc_one(deep_tile_enc_ctx *c, uint32_t idx) {
    int txi = (int)(idx % (uint32_t)c->nxt), tyi = (int)(idx / (uint32_t)c->nxt);
    int x0 = txi * c->tx, y0 = tyi * c->ty;
    int tw = (c->tx < c->lvl->width - x0) ? c->tx : (c->lvl->width - x0);
    int th = (c->ty < c->lvl->height - y0) ? c->ty : (c->lvl->height - y0);
    deep_block_out *o = &WR_SPAN(deep_block_out, c->out, c->nout)[idx];
    exr_out_buf ob = {0}, sb = {0};
    uint64_t uoff = 0;
    o->rc = exr_deep_encode_tile_ob(c->a, c->comp, c->lvl, c->lpfx, x0, y0, tw,
                                    th, &ob, &uoff, &sb, &o->usamp);
    wr_take(&o->off, &ob);
    wr_take(&o->samp, &sb);
}

__unsafe static void deep_tile_enc_job(void *vc, int job) {
    deep_tile_enc_ctx *c = (deep_tile_enc_ctx *)vc;
    deep_tile_enc_one(c, (uint32_t)job + 1u); /* tile 0 done serially first */
}

/* Emit every tile of one deep level (lx,ly) to the output buffer. Tiles are
 * compressed in parallel into a scratch array, then written in row-major order
 * (the stream layout is byte-deterministic). offtab has noff entries. */
static uint64_t *__counted_by(n)
wr_offtab_span(uint64_t *_Nullable raw, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return WR_SPAN(uint64_t, raw, n); }
}
__unsafe static deep_block_out *__counted_by(n)
wr_alloc_block_out(const exr_allocator *a, size_t n) {
    (void)n; /* bound only under Safe C */
    return WR_ALLOC(deep_block_out, a, n);
}
__unsafe static void wr_deep_tile_parallel(deep_tile_enc_ctx *ec, int threads, int n) {
    exr_parallel_for(threads, n, deep_tile_enc_job, ec);
}

static exr_result emit_deep_tile_level(
    obuf *b, const exr_allocator *a, exr_compression comp, const exr_part *lvl,
    const uint64_t *lpfx, int p, int multipart, int lx, int ly,
    uint64_t *_Nullable offtab_raw, uint32_t noff, uint32_t *ci) {
    (void)noff; /* bound only under Safe C */
    int tx = (int)lvl->header.tile_x_size, ty = (int)lvl->header.tile_y_size;
    int nxt = exr_ceil_div_pos(lvl->width, tx);
    int nyt = exr_ceil_div_pos(lvl->height, ty);
    uint32_t ntiles = (uint32_t)nxt * (uint32_t)nyt, idx;
    uint64_t *offtab = wr_offtab_span(offtab_raw, noff);
    deep_block_out *out;
    deep_tile_enc_ctx ec;
    exr_result rc = EXR_SUCCESS;
    if (ntiles == 0) return EXR_SUCCESS;
    out = wr_alloc_block_out(a, ntiles);
    if (!out) return EXR_ERROR_OUT_OF_MEMORY;
    ec.a = a; ec.comp = comp; ec.lvl = lvl; ec.lpfx = lpfx;
    ec.tx = tx; ec.ty = ty; ec.nxt = nxt; ec.out = out; ec.nout = ntiles;
    exr_simd_init();
    deep_tile_enc_one(&ec, 0); /* warm codec lazy init */
    if (EXR_OK(out[0].rc) && ntiles > 1)
        wr_deep_tile_parallel(&ec, exr_get_num_threads(), (int)(ntiles - 1u));
    for (idx = 0; idx < ntiles; ++idx) {
        deep_block_out *o = &out[idx];
        int txi = (int)(idx % (uint32_t)nxt), tyi = (int)(idx / (uint32_t)nxt);
        if (!EXR_OK(o->rc)) { rc = o->rc; break; }
        offtab[(*ci)++] = (uint64_t)b->len;
        if (multipart) ob_i32(b, p);
        ob_i32(b, txi);
        ob_i32(b, tyi);
        ob_i32(b, lx);
        ob_i32(b, ly);
        deep_block_write(b, o);
        if (b->err) { rc = b->err; break; }
    }
    deep_blocks_free(a, out, ntiles);
    return rc;
}

/* Parallel scanline-block encode for a deep part. */
typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    exr_compression comp;
    const exr_part *_Unchecked _Nullable pt;
    const uint64_t *_Unchecked _Nullable prefix;
    int ymin, ymax, lpb;
    deep_block_out *_Unchecked _Nullable out;
    uint32_t nout;
} deep_sl_enc_ctx;

__unsafe static void deep_sl_enc_one(deep_sl_enc_ctx *c, uint32_t ci) {
    int y0 = c->ymin + (int)ci * c->lpb;
    int nlines = (c->lpb > c->ymax - y0 + 1) ? (c->ymax - y0 + 1) : c->lpb;
    deep_block_out *o = &WR_SPAN(deep_block_out, c->out, c->nout)[ci];
    exr_out_buf ob = {0}, sb = {0};
    uint64_t uoff = 0;
    o->rc = exr_deep_encode_block_ob(c->a, c->comp, c->pt, c->prefix, y0, nlines,
                                     &ob, &uoff, &sb, &o->usamp);
    wr_take(&o->off, &ob);
    wr_take(&o->samp, &sb);
}

__unsafe static void deep_sl_enc_job(void *vc, int job) {
    deep_sl_enc_ctx *c = (deep_sl_enc_ctx *)vc;
    deep_sl_enc_one(c, (uint32_t)job + 1u); /* block 0 done serially first */
}

__unsafe static void wr_deep_sl_parallel(deep_sl_enc_ctx *ec, int threads, int n) {
    exr_parallel_for(threads, n, deep_sl_enc_job, ec);
}

/* Compress every deep scanline block in parallel, then append them in order. */
static exr_result emit_deep_scanlines(
    obuf *b, const exr_allocator *a, exr_compression comp, const exr_part *pt,
    const uint64_t *prefix, int ymin, int ymax, int lpb, uint32_t nchunks,
    uint64_t *_Nullable offtab_raw, int p, int multipart) {
    uint64_t *offtab = wr_offtab_span(offtab_raw, nchunks);
    deep_block_out *out;
    deep_sl_enc_ctx ec;
    uint32_t ci;
    exr_result rc = EXR_SUCCESS;
    if (nchunks == 0) return EXR_SUCCESS;
    out = wr_alloc_block_out(a, nchunks);
    if (!out) return EXR_ERROR_OUT_OF_MEMORY;
    ec.a = a; ec.comp = comp; ec.pt = pt; ec.prefix = prefix;
    ec.ymin = ymin; ec.ymax = ymax; ec.lpb = lpb; ec.out = out; ec.nout = nchunks;
    exr_simd_init();
    deep_sl_enc_one(&ec, 0); /* warm codec lazy init */
    if (EXR_OK(out[0].rc) && nchunks > 1)
        wr_deep_sl_parallel(&ec, exr_get_num_threads(), (int)(nchunks - 1u));
    for (ci = 0; ci < nchunks; ++ci) {
        uint32_t bi = wr_scanline_block_index(pt->header.line_order, nchunks, ci);
        deep_block_out *o = &out[bi];
        int y0 = ymin + (int)bi * lpb;
        if (!EXR_OK(o->rc)) { rc = o->rc; break; }
        offtab[bi] = (uint64_t)b->len;
        if (multipart) ob_i32(b, p);
        ob_i32(b, y0);
        deep_block_write(b, o);
        if (b->err) { rc = b->err; break; }
    }
    deep_blocks_free(a, out, nchunks);
    return rc;
}

/* Prefix-sum a deep part's sample counts into a freshly allocated array
 * (*out_n entries). */
__unsafe static uint64_t *_Owned _Nullable __counted_by(*out_n)
deep_prefix(const exr_allocator *a, const exr_part *pt, size_t *out_n) {
    size_t npix, bytes, i;
    uint64_t acc = 0;
    uint64_t *pfx;
    const int32_t *counts;
    if (exr_sc_mul_ovf((size_t)pt->width, (size_t)pt->height, &npix) ||
        exr_sc_mul_ovf(npix ? npix : 1, sizeof(uint64_t), &bytes))
        return NULL;
    if (npix && !pt->deep_sample_counts) return NULL;
    *out_n = npix;
    pfx = WR_ALLOC(uint64_t, a, npix);
    if (!pfx) return NULL;
    counts = WR_SPAN(const int32_t, pt->deep_sample_counts, npix);
    for (i = 0; i < npix; ++i) { pfx[i] = acc; acc += (uint64_t)counts[i]; }
    return pfx;
}

/* ---- optional parallel block compression (phase 1 of two-phase encode) ---- */
#if defined(EXR_USE_THREADS)
/* Scanline: gather + compress chunk into payloads[ci]. */
typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    const exr_header *_Unchecked _Nullable h;
    const int *_Unchecked _Nullable order;
    const exr_channel *_Unchecked _Nullable sorted;
    const void *_Unchecked _Nullable images; /* void *const[num_channels] */
    int xmin, ymin, ymax, width, height, lpb;
    exr_compression comp;
    wr_blob *_Unchecked _Nullable payloads;
    exr_result *_Unchecked _Nullable rc;
    uint32_t n;
    int job_base; /* chunk index of job 0 (1 = chunk 0 done inline; 0 = all parallel) */
    int inner;    /* workers each chunk's codec may use */
} sl_enc_ctx;

__unsafe static exr_result encode_scanline_one(sl_enc_ctx *c, uint32_t ci) {
    int y0 = c->ymin + (int)ci * c->lpb;
    int nlines = (c->lpb > c->ymax - y0 + 1) ? (c->ymax - y0 + 1) : c->lpb;
    size_t blk_size;
    uint8_t *_Unchecked _Nullable block;
    exr_codec_ctx cx;
    exr_result rc = exr_sc_block_size(c->h, c->xmin, y0,
                                                c->width, nlines, &blk_size);
    if (!EXR_OK(rc)) return rc;
    block = wr_alloc_block(c->a, blk_size);
    if (!block) return EXR_ERROR_OUT_OF_MEMORY;
    gather_scanline_block(c->h, c->order, &(wr_planes){c->images}, c->width, c->height, y0,
                          nlines, wr_bytes(block, blk_size), blk_size);
    wr_cx_init(&cx, c->a, NULL, c->comp, c->sorted,
               c->h->num_channels, c->xmin, y0, c->width, nlines);
    wr_cx_options(&cx, c->h);
    cx.threads = c->inner;
    rc = wr_compress(&cx, wr_cbytes(block, blk_size), blk_size,
                     &WR_SPAN(wr_blob, c->payloads, c->n)[ci]);
    exr_free(c->a, block);
    return rc;
}

__unsafe static void encode_scanline_job(void *vc, int job) {
    sl_enc_ctx *c = (sl_enc_ctx *)vc;
    uint32_t ci = (uint32_t)job + (uint32_t)c->job_base;
    WR_SPAN(exr_result, c->rc, c->n)[ci] = encode_scanline_one(c, ci);
}

/* Simple single-level tiled: gather + compress tile idx. */
typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    const exr_header *_Unchecked _Nullable h;
    const int *_Unchecked _Nullable order;
    const exr_channel *_Unchecked _Nullable sorted;
    const void *_Unchecked _Nullable images; /* void *const[num_channels] */
    int xmin, ymin, width, height, tx, ty, nxt;
    exr_compression comp;
    wr_blob *_Unchecked _Nullable payloads;
    exr_result *_Unchecked _Nullable rc;
    uint32_t n;
    int job_base; /* tile index of job 0 (1 = tile 0 done inline; 0 = all parallel) */
    int inner;    /* workers each tile's codec may use */
} tl_enc_ctx;

__unsafe static exr_result encode_tile_one(tl_enc_ctx *c, uint32_t idx) {
    int txi = (int)(idx % (uint32_t)c->nxt);
    int tyi = (int)(idx / (uint32_t)c->nxt);
    int x0 = txi * c->tx, y0 = tyi * c->ty;
    int tile_w = (c->tx < c->width - x0) ? c->tx : (c->width - x0);
    int tile_h = (c->ty < c->height - y0) ? c->ty : (c->height - y0);
    int abs_x0 = c->xmin + x0, abs_y0 = c->ymin + y0;
    size_t blk_size;
    uint8_t *_Unchecked _Nullable block;
    exr_codec_ctx cx;
    exr_result rc = exr_sc_block_size(c->h, abs_x0,
                                                abs_y0, tile_w, tile_h,
                                                &blk_size);
    if (!EXR_OK(rc)) return rc;
    block = wr_alloc_block(c->a, blk_size);
    if (!block) return EXR_ERROR_OUT_OF_MEMORY;
    gather_tile_block(c->h, c->order, &(wr_planes){c->images}, c->width, c->height, abs_x0,
                      abs_y0, tile_w, tile_h, wr_bytes(block, blk_size),
                      blk_size);
    wr_cx_init(&cx, c->a, NULL, c->comp, c->sorted,
               c->h->num_channels, abs_x0, abs_y0, tile_w, tile_h);
    wr_cx_options(&cx, c->h);
    cx.threads = c->inner;
    rc = wr_compress(&cx, wr_cbytes(block, blk_size), blk_size,
                     &WR_SPAN(wr_blob, c->payloads, c->n)[idx]);
    exr_free(c->a, block);
    return rc;
}

__unsafe static void encode_tile_job(void *vc, int job) {
    tl_enc_ctx *c = (tl_enc_ctx *)vc;
    uint32_t idx = (uint32_t)job + (uint32_t)c->job_base;
    WR_SPAN(exr_result, c->rc, c->n)[idx] = encode_tile_one(c, idx);
}

/* Codecs whose first-use lazy global init is not thread-safe must have it warmed
 * on one thread before the workers run; then all chunks/tiles can be compressed
 * in parallel (no serial chunk 0). Currently only HTJ2K (the VLC/UVLC encode
 * tables). Returns 1 if warmed (=> caller may parallelize all jobs). */
static int encode_warmup_for_parallel(exr_compression comp) {
    if (comp == EXR_COMPRESSION_HTJ2K256 || comp == EXR_COMPRESSION_HTJ2K32) {
        /* Warm every process-global lazy init the workers could touch, on this
         * one thread, so the parallel encode only reads them (no data race):
         * the SIMD-tier cache, the SIMD function-pointer table, and the HTJ2K
         * VLC/UVLC encode tables. */
        exr_cpu_caps();
        exr_simd_init();
#ifndef EXR_NO_JPH
        exr_jph_warmup_encode_tables();
#endif
        return 1;
    }
    return 0;
}

__unsafe static void wr_blobs_free(const exr_allocator *a,
                                   wr_blob *_Unchecked _Nullable raw, uint32_t n) {
    wr_blob *v = WR_SPAN(wr_blob, raw, n);
    uint32_t i;
    if (!raw) return;
    for (i = 0; i < n; ++i) wr_blob_free(a, &v[i]);
    exr_free(a, raw);
}

/* Writing the compressed chunks into the output. Their sizes are known, so the
 * output is reserved once and the chunks are copied by the workers, which also
 * spreads the page faults of a large output across them. */
#define WR_ASM_PARALLEL_MIN ((size_t)1u << 20)

typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    uint8_t *_Unchecked _Nullable data; /* the reserved output */
    const uint64_t *_Unchecked _Nullable offsets;
    wr_blob *_Unchecked _Nullable payloads;
    int multipart, p;
    int nxt;       /* tiles per row; 0 for scanline chunks */
    int ymin, lpb; /* scanline chunks only */
    uint32_t n;    /* chunks: entries of offsets and payloads */
    size_t size;   /* bytes of data */
} wr_asm_ctx;

__unsafe static void wr_asm_job(void *vc, int i) {
    wr_asm_ctx *c = (wr_asm_ctx *)vc;
    wr_blob *pl = &WR_SPAN(wr_blob, c->payloads, c->n)[i];
    uint8_t *out = WR_SPAN(uint8_t, c->data, c->size);
    uint8_t *q = out + (size_t)WR_SPAN(const uint64_t, c->offsets, c->n)[i];
    if (c->multipart) { exr_wr_i32(q, c->p); q += 4; }
    if (c->nxt) {
        exr_wr_i32(q, i % c->nxt);
        exr_wr_i32(q + 4, i / c->nxt);
        exr_wr_i32(q + 8, 0); /* level x */
        exr_wr_i32(q + 12, 0); /* level y */
        q += 16;
    } else {
        exr_wr_i32(q, c->ymin + i * c->lpb);
        q += 4;
    }
    exr_wr_i32(q, (int32_t)pl->size);
    if (pl->size) memcpy(q + 4, wr_cbytes(pl->data, pl->size), pl->size);
    wr_blob_free(c->a, pl);
}

/* Reserve b up to `end`, then write the n chunks at their offsets. */
__unsafe static exr_result wr_assemble(obuf *b, wr_asm_ctx *c, uint32_t n,
                                       size_t end) {
    size_t total = end - b->len;
    uint32_t i;
    ob_reserve(b, total);
    if (b->err) return b->err;
    if (!b->count_only) {
        c->data = b->data;
        c->size = b->cap;
        c->n = n;
        if (total >= WR_ASM_PARALLEL_MIN)
            exr_parallel_for(exr_get_num_threads(), (int)n, wr_asm_job, c);
        else
            for (i = 0; i < n; ++i) wr_asm_job(c, (int)i);
    }
    b->len = end;
    return EXR_SUCCESS;
}

/* Two-phase scanline encode: compress all chunks in parallel into per-chunk
 * buffers, then write them to `b` in order (identical bytes to the serial path).
 * Sets *threaded=1 when the parallel path was taken (0 => caller runs serial). */
__unsafe static exr_result encode_parallel_scanline(
    const exr_allocator *a, const exr_header *h, const int *_Unchecked _Nullable order,
    const exr_channel *_Unchecked _Nullable sorted, const exr_part *pt, int xmin, int ymin, int ymax,
    int lpb, exr_compression comp, obuf *b, uint64_t *_Unchecked _Nullable offsets_raw,
    uint32_t n, int multipart, int p, int *threaded) {
    wr_blob *payloads = WR_ALLOC(wr_blob, a, n);
    exr_result *rcs = WR_ALLOC(exr_result, a, n);
    uint64_t *offsets = WR_SPAN(uint64_t, offsets_raw, n);
    exr_result rc = EXR_SUCCESS;
    uint32_t ci;
    if (!payloads || !rcs) {
        exr_free(a, payloads);
        exr_free(a, rcs);
        *threaded = 0;
        return EXR_SUCCESS; /* fall back to the serial path */
    }
    *threaded = 1;
    {
        sl_enc_ctx ec;
        ec.a = a; ec.h = h; ec.order = order; ec.sorted = sorted;
        ec.images = (void *const *)pt->images; ec.xmin = xmin; ec.ymin = ymin;
        ec.ymax = ymax; ec.width = pt->width; ec.height = pt->height;
        ec.lpb = lpb; ec.comp = comp; ec.inner = wr_inner_threads(n);
        ec.payloads = payloads; ec.rc = rcs; ec.n = n;
        if (encode_warmup_for_parallel(comp)) {
            /* Lazy inits warmed on this thread: compress every chunk in parallel
             * (no serial chunk 0), so scaling is not capped by one serial chunk. */
            ec.job_base = 0;
            exr_parallel_for(exr_get_num_threads(), (int)n,
                             encode_scanline_job, &ec);
        } else {
            /* Compress chunk 0 inline first to warm any lazy init the codec does,
             * then run the rest in parallel. */
            ec.job_base = 1;
            rcs[0] = encode_scanline_one(&ec, 0);
            if (EXR_OK(rcs[0]))
                exr_parallel_for(exr_get_num_threads(), (int)(n - 1),
                                 encode_scanline_job, &ec);
        }
    }
    for (ci = 0; ci < n; ++ci)
        if (!EXR_OK(rcs[ci])) { rc = rcs[ci]; break; }
    if (EXR_OK(rc)) {
        size_t end = b->len, hdr = multipart ? 12u : 8u;
        for (ci = 0; ci < n; ++ci) {
            uint32_t bi = wr_scanline_block_index(h->line_order, n, ci);
            offsets[bi] = (uint64_t)end;
            if (exr_add_ovf(end, hdr, &end) ||
                exr_add_ovf(end, payloads[bi].size, &end)) {
                rc = EXR_ERROR_LIMIT_EXCEEDED;
                break;
            }
        }
        if (EXR_OK(rc)) {
            wr_asm_ctx ac = {0};
            ac.a = a; ac.offsets = offsets; ac.payloads = payloads;
            ac.multipart = multipart; ac.p = p; ac.ymin = ymin; ac.lpb = lpb;
            rc = wr_assemble(b, &ac, n, end);
        }
    }
    wr_blobs_free(a, payloads, n);
    exr_free(a, rcs);
    return rc;
}

/* Two-phase single-level tiled encode (mirror of the scanline driver). */
__unsafe static exr_result encode_parallel_tiled(
    const exr_allocator *a, const exr_header *h, const int *_Unchecked _Nullable order,
    const exr_channel *_Unchecked _Nullable sorted, const exr_part *pt, int xmin, int ymin, int tx,
    int ty, int nxt, exr_compression comp, obuf *b,
    uint64_t *_Unchecked _Nullable offsets_raw, uint32_t n, int multipart, int p,
    int *threaded) {
    wr_blob *payloads = WR_ALLOC(wr_blob, a, n);
    exr_result *rcs = WR_ALLOC(exr_result, a, n);
    uint64_t *offsets = WR_SPAN(uint64_t, offsets_raw, n);
    exr_result rc = EXR_SUCCESS;
    uint32_t idx;
    if (!payloads || !rcs) {
        exr_free(a, payloads);
        exr_free(a, rcs);
        *threaded = 0;
        return EXR_SUCCESS;
    }
    *threaded = 1;
    {
        tl_enc_ctx ec;
        ec.a = a; ec.h = h; ec.order = order; ec.sorted = sorted;
        ec.images = (void *const *)pt->images; ec.xmin = xmin; ec.ymin = ymin;
        ec.width = pt->width; ec.height = pt->height; ec.tx = tx; ec.ty = ty;
        ec.nxt = nxt; ec.comp = comp; ec.inner = wr_inner_threads(n);
        ec.payloads = payloads; ec.rc = rcs; ec.n = n;
        if (encode_warmup_for_parallel(comp)) {
            ec.job_base = 0;
            exr_parallel_for(exr_get_num_threads(), (int)n,
                             encode_tile_job, &ec);
        } else {
            ec.job_base = 1;
            rcs[0] = encode_tile_one(&ec, 0); /* warm lazy inits */
            if (EXR_OK(rcs[0]))
                exr_parallel_for(exr_get_num_threads(), (int)(n - 1),
                                 encode_tile_job, &ec);
        }
    }
    for (idx = 0; idx < n; ++idx)
        if (!EXR_OK(rcs[idx])) { rc = rcs[idx]; break; }
    if (EXR_OK(rc)) {
        size_t end = b->len, hdr = multipart ? 24u : 20u;
        for (idx = 0; idx < n; ++idx) {
            offsets[idx] = (uint64_t)end;
            if (exr_add_ovf(end, hdr, &end) ||
                exr_add_ovf(end, payloads[idx].size, &end)) {
                rc = EXR_ERROR_LIMIT_EXCEEDED;
                break;
            }
        }
        if (EXR_OK(rc)) {
            wr_asm_ctx ac = {0};
            ac.a = a; ac.offsets = offsets; ac.payloads = payloads;
            ac.multipart = multipart; ac.p = p; ac.nxt = nxt;
            rc = wr_assemble(b, &ac, n, end);
        }
    }
    wr_blobs_free(a, payloads, n);
    exr_free(a, rcs);
    return rc;
}
#endif /* EXR_USE_THREADS */

static exr_result w_chunk_count(const exr_part *pt, exr_compression comp,
                                uint32_t *out);

typedef char writer_name[EXR_MAX_NAME];

__unsafe static writer_name *_Owned _Nullable wr_name_own(writer_name *_Unchecked _Nullable p) {
    return __unsafe_forge_single(writer_name *, p);
}
__unsafe static const char *__counted_by(EXR_MAX_NAME)
wr_name_field(const writer_name *names, size_t p, size_t n) {
    const writer_name *span = WR_SPAN(const writer_name, names, n);
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const char *, &span[p][0], EXR_MAX_NAME);
}
static const writer_name wr_empty_name = "";
static const writer_name wr_part0_name = "part0";

static void default_part_name(char *__counted_by(EXR_MAX_NAME) dst, unsigned n) {
    char digits[12];
    int k = 0, j;
    memcpy(dst, "part", 4);
    do { digits[k++] = (char)('0' + n % 10); n /= 10; } while (n);
    for (j = 0; j < k; ++j) dst[4 + j] = digits[k - j - 1];
    dst[4 + k] = 0;
}

/* Name of part p for write_header: the generated table (np entries) when
 * present, else the header's own name (fallback when it is empty). */
__unsafe static const char *__counted_by(EXR_MAX_NAME)
wr_part_name(const writer_name *_Unchecked _Nullable names, int np, int p,
             const exr_header *h, const char *__counted_by(EXR_MAX_NAME) fallback) {
    (void)np; /* bound only under Safe C */
    if (names) return WR_SPAN(const writer_name, names, np)[p];
    return h->name[0] ? h->name : fallback;
}

/* Count before allocating even the generated-name table. Placeholder names
 * give a lower bound; a second pass checks the final resolved names exactly. */
static exr_result writer_metadata_size(exr_context *ctx,
                                                const exr_allocator *a,
                                                const exr_part *__counted_by(np) parts,
                                                int np, int override,
                                                const writer_name *_Unchecked _Nullable names) {
    obuf count = {0};
    int p;
    count.a = a; count.count_only = 1;
    count.limit = exr_context_max_header_bytes(ctx);
    ob_u64(&count, 0);
    for (p = 0; p < np; ++p) {
        uint32_t nc;
        exr_result rc;
        exr_compression comp = w_comp(override < 0 ? parts[p].header.compression
                                                  : (exr_compression)override);
        rc = w_chunk_count(&parts[p], comp, &nc);
        if (rc != EXR_SUCCESS) return rc;
        write_header(&count, &parts[p].header, NULL, comp, np > 1, nc, 0,
                     wr_part_name(names, np, p, &parts[p].header, wr_part0_name));
        /* Offset entries contribute to metadata but are counted without a loop. */
        {
            size_t bytes;
            if (exr_sc_mul_ovf(nc, 8, &bytes)) count.err = EXR_ERROR_LIMIT_EXCEEDED;
            else ob_bytes(&count, NULL, bytes);
        }
    }
    if (np > 1) ob_u8(&count, 0);
    if (count.err || (exr_context_max_file_bytes(ctx) &&
        (uint64_t)count.len > exr_context_max_file_bytes(ctx))) {
        return count.err ? count.err : EXR_ERROR_LIMIT_EXCEEDED;
    }
    return EXR_SUCCESS;
}

/* Validate metadata size and resolve multipart names. Returns the generated
 * name table (np entries; NULL for a single part or on failure, see *rc),
 * freed with exr_free. */
__unsafe static void wr_free_names(const exr_allocator *a, writer_name *_Nullable names) {
    exr_free(a, names);
}

__unsafe static writer_name *_Nullable __counted_by(n) wr_alloc_names(const exr_allocator *a, size_t n) {
    return WR_ALLOC(writer_name, a, n);
}

static writer_name *_Unchecked _Nullable writer_preflight(
    exr_context *ctx, const exr_allocator *a, const exr_part *parts_in, int np,
    int override, exr_result *rc_out) {
    const exr_part *parts = wr_parts_span(parts_in, (size_t)np);
    size_t sz_np = np > 0 ? (size_t)np : 0;
    writer_name *_Nullable __counted_by(sz_np) names = NULL;
    exr_result rc;
    int p, j;
    unsigned candidate = 0;
    rc = writer_metadata_size(ctx, a, parts, np, override, NULL);
    *rc_out = rc;
    if (rc != EXR_SUCCESS) return NULL;
    if (np > 1) {
        {
            size_t sz_tmp = sz_np;
            names = wr_alloc_names(a, sz_np);
            sz_np = sz_tmp;
        }
        if (!names) { *rc_out = EXR_ERROR_OUT_OF_MEMORY; return NULL; }
        for (p = 0; p < np; ++p) {
            if (parts[p].header.name[0]) {
                for (j = 0; j < p; ++j)
                    if (wr_name_cmp(parts[p].header.name, parts[j].header.name) == 0) {
                        wr_free_names(a, names);
                        *rc_out = EXR_ERROR_INVALID_ARGUMENT;
                        return NULL;
                    }
                memcpy(names[p], parts[p].header.name, EXR_MAX_NAME);
            }
        }
        for (p = 0; p < np; ++p) if (!names[p][0]) {
            int collision;
            do {
                default_part_name(names[p], candidate++);
                collision = 0;
                for (j = 0; j < np; ++j)
                    if (j != p && wr_name_cmp(names[p], names[j]) == 0) {
                        collision = 1; break;
                    }
            } while (collision);
        }
    }
    rc = writer_metadata_size(ctx, a, parts, np, override, names);
    *rc_out = rc;
    if (rc != EXR_SUCCESS) { wr_free_names(a, names); return NULL; }
    return names;
}

static exr_result writer_image_bytes(const exr_header *h, int w, int height,
                                      int deep, uint64_t samples, size_t *out) {
    size_t total = 0, nch = exr_sc_num_channels(h);
    const exr_channel *chs = exr_sc_channels(h, nch);
    size_t c;
    if (deep && (exr_sc_mul_ovf((size_t)w, (size_t)height, &total) ||
                 exr_sc_mul_ovf(total, sizeof(int32_t), &total)))
        return EXR_ERROR_LIMIT_EXCEEDED;
    if (samples > SIZE_MAX) return EXR_ERROR_LIMIT_EXCEEDED;
    for (c = 0; c < nch; ++c) {
        size_t n = (size_t)samples, bytes;
        if (!deep && exr_sc_mul_ovf(
                (size_t)exr_num_samples(h->data_window.min_x,
                    (int64_t)h->data_window.min_x + w - 1, chs[c].x_sampling),
                (size_t)exr_num_samples(h->data_window.min_y,
                    (int64_t)h->data_window.min_y + height - 1, chs[c].y_sampling), &n))
            return EXR_ERROR_LIMIT_EXCEEDED;
        if (exr_sc_mul_ovf(n, exr_pixel_size(chs[c].pixel_type), &bytes) ||
            exr_sc_add_ovf(total, bytes, &total)) return EXR_ERROR_LIMIT_EXCEEDED;
    }
    *out = total;
    return EXR_SUCCESS;
}

/* ---- serialize a set of parts -------------------------------------------- */

/* Per-part encode state shared by serialize() and the streaming writer. The
 * arrays are exr_calloc'd: order/sorted hold max(nch,1) entries, off/written
 * max(chunks,1). */
typedef struct {
    int *_Unchecked _Nullable order;
    exr_channel *_Unchecked _Nullable sorted;
    uint64_t *_Unchecked _Nullable off;
    uint8_t *_Unchecked _Nullable written;
    uint32_t nch, chunks;
    uint64_t off_pos, max_pos;
    int32_t max;
} wr_part_state;

/* A part's channel write order (n = the header's channel count). */
static const int *__counted_by(n)
wr_st_order(const wr_part_state *st, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return WR_SPAN(const int, st->order, n); }
}
/* A part's sorted channel list (n = the header's channel count). */
__unsafe static const exr_channel *__counted_by(n)
wr_st_sorted(const wr_part_state *st, size_t n) {
    (void)n; /* bound only under Safe C */
    return WR_SPAN(exr_channel, st->sorted, n);
}
static int *__counted_by(n)
wr_st_order_mut(const wr_part_state *st, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return WR_SPAN(int, st->order, n); }
}
__unsafe static exr_channel *__counted_by(n)
wr_st_sorted_mut(const wr_part_state *st, size_t n) {
    (void)n; /* bound only under Safe C */
    return WR_SPAN(exr_channel, st->sorted, n);
}
__unsafe static void wr_free_ints(const exr_allocator *a, int *_Owned _Nullable p) {
    exr_free(a, p);
}
__unsafe static void wr_free_channels_ptr(const exr_allocator *a, exr_channel *_Owned _Nullable p) {
    exr_free(a, p);
}

/* A part's chunk offset table (st->chunks entries). */
__unsafe static uint64_t *__bidi_indexable wr_st_off(const wr_part_state *st) {
    return WR_SPAN(uint64_t, st->off, st->chunks);
}
/* The state array behind an accessor: Safe C cannot prove part/state spans
 * (allocated through the same allocator) disjoint at the init call, so the
 * array travels as an _Unchecked back-pointer, like wr_deep_arr. */
typedef struct {
    wr_part_state *_Unchecked _Nullable v;
} wr_states_arr;
__unsafe static void wr_st_set_order(wr_part_state *st, int *_Owned _Nullable order) {
    st->order = (int *_Unchecked _Nullable)order;
}
__unsafe static void wr_st_set_sorted(wr_part_state *st, exr_channel *_Owned _Nullable sorted) {
    st->sorted = (exr_channel *_Unchecked _Nullable)sorted;
}
__unsafe static void wr_states_new(const exr_allocator *a, size_t n, wr_states_arr *out) {
    out->v = WR_ALLOC(wr_part_state, a, n);
}
static wr_part_state *_Nullable wr_states_ptr(const wr_states_arr *arr) {
    __unsafe { return arr->v; }
}
__unsafe static wr_part_state *wr_state_at(const wr_states_arr *arr, size_t n, size_t p) {
    (void)n; /* bound only under Safe C */
    wr_part_state *span = WR_SPAN(wr_part_state, arr->v, n);
    return &span[p];
}

__unsafe static void wr_states_free(const exr_allocator *a,
                                    wr_part_state *_Unchecked _Nullable raw, int n) {
    wr_part_state *st = WR_SPAN(wr_part_state, raw, n);
    int p;
    if (!raw) return;
    for (p = 0; p < n; ++p) {
        exr_free(a, st[p].order);
        exr_free(a, st[p].sorted);
        exr_free(a, st[p].off);
        exr_free(a, st[p].written);
    }
    exr_free(a, raw);
}

static void wr_states_release(const exr_allocator *a, wr_states_arr *arr, int n) {
    wr_states_free(a, arr->v, n);
    arr->v = NULL;
}

/* Fill order/sorted/chunks for one part (arrays freed by wr_states_free). */
static exr_result wr_state_init(const exr_allocator *a,
                                         const exr_part *pt,
                                         exr_compression comp,
                                         wr_part_state *st) {
    const exr_header *h = &pt->header;
    size_t nch = exr_sc_num_channels(h);
    exr_channel *_Owned _Nullable __counted_by(nch) sorted;
    size_t c;
    const exr_channel *chs = exr_sc_channels(h, nch);
    int *_Owned _Nullable order;
    exr_result rc;
    st->nch = (uint32_t)nch;
    order = wr_alloc_int(a, nch);
    {
        size_t nch_tmp = nch;
        sorted = wr_alloc_channels(a, nch);
        nch = nch_tmp;
    }
    if (!order || !sorted) {
        wr_free_ints(a, order);
        wr_free_channels_ptr(a, sorted);
        return EXR_ERROR_OUT_OF_MEMORY;
    }
    wr_st_set_order(st, order);
    wr_st_set_sorted(st, sorted);
    rc = sort_channels(a, h, wr_st_order_mut(st, nch), nch);
    if (!EXR_OK(rc)) return rc;
    for (c = 0; c < nch; ++c) wr_st_sorted_mut(st, nch)[c] = chs[wr_st_order_mut(st, nch)[c]];
    return w_chunk_count(pt, comp, &st->chunks);
}

/* Serialize-side wrapper: Safe C's alias rule cannot prove the part and
 * state spans (both indexed by p) disjoint at this call. */
static exr_result wr_state_init_one(const exr_allocator *a,
                                    const exr_part *pt,
                                    exr_compression comp,
                                    wr_part_state *st) {
    return wr_state_init(a, pt, comp, st);
}

/* Allocate the offset table (and optionally the written flags) of st. */
__unsafe static exr_result wr_state_tables(const exr_allocator *a,
                                           wr_part_state *st, int with_written) {
    st->off = WR_ALLOC(uint64_t, a, st->chunks);
    if (!st->off) return EXR_ERROR_OUT_OF_MEMORY;
    if (with_written) {
        st->written = WR_ALLOC(uint8_t, a, st->chunks);
        if (!st->written) return EXR_ERROR_OUT_OF_MEMORY;
    }
    return EXR_SUCCESS;
}

static exr_result wr_state_tables_one(const exr_allocator *a, wr_part_state *st,
                                      int with_written) {
    return wr_state_tables(a, st, with_written);
}

__unsafe static uint8_t *_Owned _Nullable wr_own(uint8_t *_Unchecked _Nullable p) {
    return (uint8_t *_Owned _Nullable)p;
}

/* Gather + compress one flat block into *pl (owned by the caller). */
static exr_result wr_encode_flat(exr_context *_Nullable context,
                                          const exr_allocator *a,
                                          const exr_header *h,
                                          const wr_part_state *st,
                                          exr_compression comp, int x, int y,
                                          int bw, int bh, int is_level,
                                          const wr_planes *images, int iw, int ih,
                                          wr_blob *pl) {
    size_t blk_size;
    uint8_t *_Owned _Nullable block;
    exr_codec_ctx cx = {0};
    exr_result rc = is_level
        ? exr_block_uncompressed_size(wr_st_sorted(st, exr_sc_num_channels(h)),
                                      (int32_t)exr_sc_num_channels(h), x, y,
                                      bw, bh, &blk_size)
        : exr_sc_block_size(h, x, y, bw, bh, &blk_size);
    if (!EXR_OK(rc)) return rc;
    block = exr_safec_malloc_u8(a, blk_size ? blk_size : 1);
    if (!block) return EXR_ERROR_OUT_OF_MEMORY;
    if (is_level)
        gather_level_tile(h, wr_st_order(st, exr_sc_num_channels(h)), images, iw, ih, x, y, bw, bh,
                          block, blk_size);
    else if (h->tiled)
        gather_tile_block(h, wr_st_order(st, exr_sc_num_channels(h)), images, iw, ih, x, y, bw, bh,
                          block, blk_size);
    else
        gather_scanline_block(h, wr_st_order(st, exr_sc_num_channels(h)), images, iw, ih, y, bh,
                              block, blk_size);
    wr_cx_init(&cx, a, context, comp, st->sorted,
               h->num_channels, x, y, bw, bh);
    wr_cx_options(&cx, h);
    cx.threads = exr_get_num_threads(); /* chunks go one at a time here */
    rc = wr_compress(&cx, block, blk_size, pl);
    exr_safec_free(a, block);
    return rc;
}

/* Append one flat tile chunk (header fields + payload) and free the payload. */
static void wr_put_tile(obuf *b, int multipart, int p, int txi, int tyi,
                                 int lx, int ly, const exr_allocator *a,
                                 wr_blob *pl) {
    if (multipart) ob_i32(b, p);
    ob_i32(b, txi);
    ob_i32(b, tyi);
    ob_i32(b, lx);
    ob_i32(b, ly);
    ob_i32(b, (int32_t)pl->size);
    ob_blob(b, pl);
    wr_blob_free(a, pl);
}

/* Emit one level (lx,ly) of a deep tiled part; level (0,0) is pt itself. */
__unsafe static exr_result wr_emit_deep_level(obuf *b, const exr_allocator *a,
                                              exr_compression comp,
                                              const exr_part *pt,
                                              const uint64_t *prefix, int p,
                                              int multipart, int lx, int ly,
                                              int lw, int lh,
                                              const wr_part_state *st,
                                              uint32_t *ci) {
    exr_part lvl;
    uint64_t *_Unchecked _Nullable lpfx;
    size_t ln = 0;
    exr_result rc;
    if (lx == 0 && ly == 0)
        return emit_deep_tile_level(b, a, comp, pt, prefix, p, multipart, 0, 0,
                                    st->off, st->chunks, ci);
    rc = exr_deep_build_level(a, pt, prefix, lw, lh, &lvl);
    if (!EXR_OK(rc)) return rc;
    lpfx = (uint64_t *_Unchecked)deep_prefix(a, &lvl, &ln);
    if (!lpfx) rc = EXR_ERROR_OUT_OF_MEMORY;
    else {
        rc = emit_deep_tile_level(b, a, comp, &lvl, lpfx, p, multipart, lx, ly,
                                  st->off, st->chunks, ci);
        exr_free(a, lpfx);
    }
    exr_deep_level_free(a, &lvl);
    return rc;
}

static int wr_halve(int s, int up) {
    s = up ? (s + 1) / 2 : s / 2;
    return s < 1 ? 1 : s;
}

/* Emit every chunk of deep part pt (scanline or tiled, any level mode). */
static exr_result wr_emit_deep_part(obuf *b, const exr_allocator *a,
                                             exr_compression comp,
                                             const exr_part *pt, int p,
                                             int multipart,
                                             const wr_part_state *st) {
    const exr_header *h = &pt->header;
    size_t npfx = 0;
    uint64_t *_Owned _Nullable prefix = deep_prefix(a, pt, &npfx);
    exr_result rc = EXR_SUCCESS;
    if (!prefix) return EXR_ERROR_OUT_OF_MEMORY;
    if (h->tiled) {
        int up = (h->rounding_mode == EXR_TILE_ROUND_UP);
        uint32_t ci = 0;
        if (h->level_mode == EXR_TILE_MIPMAP_LEVELS) {
            int ww = pt->width, hh = pt->height, L = 0;
            for (;;) {
                rc = wr_emit_deep_level(b, a, comp, pt, prefix, p, multipart, L,
                                        L, ww, hh, st, &ci);
                if (!EXR_OK(rc) || (ww <= 1 && hh <= 1)) break;
                ww = wr_halve(ww, up);
                hh = wr_halve(hh, up);
                L++;
            }
        } else if (h->level_mode == EXR_TILE_RIPMAP_LEVELS) {
            int nxl = 0, nyl = 0, s, lx, ly;
            for (s = pt->width;;) { nxl++; if (s <= 1) break; s = wr_halve(s, up); }
            for (s = pt->height;;) { nyl++; if (s <= 1) break; s = wr_halve(s, up); }
            for (ly = 0; ly < nyl && EXR_OK(rc); ++ly) {
                for (lx = 0; lx < nxl && EXR_OK(rc); ++lx) {
                    int lw = pt->width, lh = pt->height, t;
                    for (t = 0; t < lx; ++t) lw = wr_halve(lw, up);
                    for (t = 0; t < ly; ++t) lh = wr_halve(lh, up);
                    rc = wr_emit_deep_level(b, a, comp, pt, prefix, p, multipart,
                                            lx, ly, lw, lh, st, &ci);
                }
            }
        } else {
            rc = wr_emit_deep_level(b, a, comp, pt, prefix, p, multipart, 0, 0,
                                    pt->width, pt->height, st, &ci);
        }
    } else {
        rc = emit_deep_scanlines(b, a, comp, pt, prefix, h->data_window.min_y,
                                 h->data_window.max_y, exr_lines_per_block(comp),
                                 st->chunks, wr_st_off(st), p, multipart);
    }
    exr_safec_free(a, prefix);
    return rc;
}

/* Emit every tile of a MIPMAP flat part. */
__unsafe static int wr_mip_lw(const exr_mip_pyramid *pyr, int L) {
    return WR_SPAN(int, pyr->lw, pyr->num_levels)[L];
}
__unsafe static int wr_mip_lh(const exr_mip_pyramid *pyr, int L) {
    return WR_SPAN(int, pyr->lh, pyr->num_levels)[L];
}
__unsafe static void wr_mip_img(const exr_mip_pyramid *pyr, int L, wr_planes *out) {
    out->v = __unsafe_forge_single(void *const *, WR_SPAN(void **, pyr->img, pyr->num_levels)[L]);
}

static exr_result wr_emit_mip_part(exr_context *context, obuf *b,
                                            const exr_allocator *a,
                                            exr_compression comp,
                                            const exr_part *pt, int p,
                                            int multipart,
                                            const wr_part_state *st) {
    const exr_header *h = &pt->header;
    int tx = (int)h->tile_x_size, ty = (int)h->tile_y_size;
    int L, txi, tyi;
    uint32_t ci = 0;
    uint64_t *off = wr_st_off(st);
    exr_mip_pyramid pyr;
    exr_result rc = exr_mip_generate(a, pt, h->rounding_mode == EXR_TILE_ROUND_UP,
                                     &pyr);
    if (!EXR_OK(rc)) return rc;
    for (L = 0; L < pyr.num_levels && EXR_OK(rc); ++L) {
        int lw = wr_mip_lw(&pyr, L);
        int lh = wr_mip_lh(&pyr, L);
        wr_planes limg;
        wr_mip_img(&pyr, L, &limg);
        int nxt = exr_ceil_div_pos(lw, tx);
        int nyt = exr_ceil_div_pos(lh, ty);
        for (tyi = 0; tyi < nyt && EXR_OK(rc); ++tyi) {
            for (txi = 0; txi < nxt; ++txi) {
                int x0 = txi * tx, y0 = tyi * ty;
                int tw = (tx < lw - x0) ? tx : (lw - x0);
                int th = (ty < lh - y0) ? ty : (lh - y0);
                wr_blob pl = {0};
                rc = wr_encode_flat(context, a, h, st, comp, x0, y0, tw, th, 1,
                                    &limg, lw, lh, &pl);
                if (!EXR_OK(rc)) break;
                if (ci >= st->chunks) { wr_blob_free(a, &pl); rc = EXR_ERROR_INVALID_ARGUMENT; break; }
                off[ci++] = (uint64_t)b->len;
                wr_put_tile(b, multipart, p, txi, tyi, L, L, a, &pl);
                if (b->err) { rc = b->err; break; }
            }
        }
    }
    exr_mip_free(&pyr);
    return rc;
}

/* Emit every tile of a RIPMAP flat part (ly outer, lx inner: reader order). */
__unsafe static int wr_rip_lw(const exr_ripmap_pyramid *pyr, int lx) {
    return WR_SPAN(int, pyr->lw, pyr->num_x_levels)[lx];
}
__unsafe static int wr_rip_lh(const exr_ripmap_pyramid *pyr, int ly) {
    return WR_SPAN(int, pyr->lh, pyr->num_y_levels)[ly];
}
__unsafe static void wr_rip_img(const exr_ripmap_pyramid *pyr, int lx, int ly, wr_planes *out) {
    out->v = __unsafe_forge_single(void *const *,
        WR_SPAN(void **, pyr->img, pyr->num_x_levels * pyr->num_y_levels)
            [lx * pyr->num_y_levels + ly]);
}

static exr_result wr_emit_rip_part(obuf *b, const exr_allocator *a,
                                            exr_compression comp,
                                            const exr_part *pt, int p,
                                            int multipart,
                                            const wr_part_state *st) {
    const exr_header *h = &pt->header;
    int tx = (int)h->tile_x_size, ty = (int)h->tile_y_size;
    int lx, ly, txi, tyi;
    uint32_t ci = 0;
    uint64_t *off = wr_st_off(st);
    exr_ripmap_pyramid pyr;
    exr_result rc = exr_ripmap_generate(
        a, pt, h->rounding_mode == EXR_TILE_ROUND_UP, &pyr);
    if (!EXR_OK(rc)) return rc;
    for (ly = 0; ly < pyr.num_y_levels && EXR_OK(rc); ++ly) {
        for (lx = 0; lx < pyr.num_x_levels && EXR_OK(rc); ++lx) {
            int lw = wr_rip_lw(&pyr, lx);
            int lh = wr_rip_lh(&pyr, ly);
            wr_planes limg;
            wr_rip_img(&pyr, lx, ly, &limg);
            int nxt = exr_ceil_div_pos(lw, tx);
            int nyt = exr_ceil_div_pos(lh, ty);
            for (tyi = 0; tyi < nyt && EXR_OK(rc); ++tyi) {
                for (txi = 0; txi < nxt; ++txi) {
                    int x0 = txi * tx, y0 = tyi * ty;
                    int tw = (tx < lw - x0) ? tx : (lw - x0);
                    int th = (ty < lh - y0) ? ty : (lh - y0);
                    wr_blob pl = {0};
                    rc = wr_encode_flat(NULL, a, h, st, comp, x0, y0, tw, th, 1,
                                        &limg, lw, lh, &pl);
                    if (!EXR_OK(rc)) break;
                    if (ci >= st->chunks) { wr_blob_free(a, &pl); rc = EXR_ERROR_INVALID_ARGUMENT; break; }
                    off[ci++] = (uint64_t)b->len;
                    wr_put_tile(b, multipart, p, txi, tyi, lx, ly, a, &pl);
                    if (b->err) { rc = b->err; break; }
                }
            }
        }
    }
    exr_ripmap_free(&pyr);
    return rc;
}

/* Emit a single-level flat part (tiled or scanline), threaded when possible. */
static exr_result wr_emit_flat_part(exr_context *context, obuf *b,
                                             const exr_allocator *a,
                                             exr_compression comp,
                                             const exr_part *pt, int p,
                                             int multipart,
                                             const wr_part_state *st) {
    const exr_header *h = &pt->header;
    int xmin = h->data_window.min_x, ymin = h->data_window.min_y;
    int ymax = h->data_window.max_y;
    wr_planes images;
    wr_part_planes(pt, &images);
    uint64_t *off = wr_st_off(st);
    int threaded = 0;
    exr_result rc = EXR_SUCCESS;
    if (h->tiled) {
        int tx = (int)h->tile_x_size, ty = (int)h->tile_y_size;
        int nxt = exr_ceil_div_pos(pt->width, tx);
        int nyt = exr_ceil_div_pos(pt->height, ty);
        int txi, tyi;
#if defined(EXR_USE_THREADS)
        if (exr_get_num_threads() > 1 && st->chunks > 1 &&
            st->chunks == (uint32_t)nxt * (uint32_t)nyt) {
            rc = encode_parallel_tiled(a, h, st->order, st->sorted, pt, xmin,
                                       ymin, tx, ty, nxt, comp, b, st->off,
                                       st->chunks, multipart, p, &threaded);
            if (threaded) return rc;
        }
#endif
        for (tyi = 0; tyi < nyt; ++tyi) {
            for (txi = 0; txi < nxt; ++txi) {
                uint32_t ci = (uint32_t)tyi * (uint32_t)nxt + (uint32_t)txi;
                int x0 = txi * tx, y0 = tyi * ty;
                int tile_w = (tx < pt->width - x0) ? tx : (pt->width - x0);
                int tile_h = (ty < pt->height - y0) ? ty : (pt->height - y0);
                wr_blob pl = {0};
                rc = wr_encode_flat(context, a, h, st, comp, xmin + x0,
                                    ymin + y0, tile_w, tile_h, 0, &images,
                                    pt->width, pt->height, &pl);
                if (!EXR_OK(rc)) return rc;
                if (ci >= st->chunks) { wr_blob_free(a, &pl); return EXR_ERROR_INVALID_ARGUMENT; }
                off[ci] = (uint64_t)b->len;
                wr_put_tile(b, multipart, p, txi, tyi, 0, 0, a, &pl);
                if (b->err) return b->err;
            }
        }
    } else {
        int lpb = exr_lines_per_block(comp);
        uint32_t ci;
#if defined(EXR_USE_THREADS)
        if (exr_get_num_threads() > 1 && st->chunks > 1) {
            rc = encode_parallel_scanline(a, h, st->order, st->sorted, pt, xmin,
                                          ymin, ymax, lpb, comp, b, st->off,
                                          st->chunks, multipart, p, &threaded);
            if (threaded) return rc;
        }
#endif
        for (ci = 0; ci < st->chunks; ++ci) {
            uint32_t bi = wr_scanline_block_index(h->line_order, st->chunks, ci);
            int y0 = ymin + (int)bi * lpb;
            int nlines = (lpb > ymax - y0 + 1) ? (ymax - y0 + 1) : lpb;
            wr_blob pl = {0};
            rc = wr_encode_flat(context, a, h, st, comp, xmin, y0, pt->width,
                                nlines, 0, &images, pt->width, pt->height, &pl);
            if (!EXR_OK(rc)) return rc;
            off[bi] = (uint64_t)b->len;
            if (multipart) ob_i32(b, p);
            ob_i32(b, y0);
            ob_i32(b, (int32_t)pl.size);
            ob_blob(b, &pl);
            wr_blob_free(a, &pl);
            if (b->err) return b->err;
        }
    }
    (void)threaded;
    return rc;
}

static exr_result serialize(exr_context *context, const exr_allocator *a,
                                     const exr_part *parts_in, int num_parts,
                                     int comp_override, exr_out_buf *result) {
    obuf b = {0};
    const exr_part *parts;
    writer_name *_Owned _Nullable names = NULL;
    wr_states_arr st = {NULL};
    size_t image_bytes = 0;
    int p;
    int multipart = (num_parts > 1);
    int any_tiled = 0, any_deep = 0;
    int any_long_names = 0;
    exr_result rc = EXR_SUCCESS;

    result->size = 0;
    result->status = EXR_SUCCESS;
    if (num_parts <= 0 || !parts_in || (comp_override != -1 && !exr_compression_known(comp_override)))
        return EXR_ERROR_INVALID_ARGUMENT;
    parts = wr_parts_span(parts_in, (size_t)num_parts);

    b.a = a;
    b.limit = exr_context_max_file_bytes(context);

    for (p = 0; p < num_parts; ++p) {
        const exr_part *pt = &parts[p];
        int32_t vw, vh;
        int needs_long = 0;
        size_t nch = exr_sc_num_channels(&pt->header);
        if (!EXR_OK(exr_header_validate(&pt->header, 0, &vw, &vh,
                                        &needs_long)) ||
            pt->width != vw || pt->height != vh)
            return EXR_ERROR_INVALID_ARGUMENT;
        if (!!pt->is_deep !=
            (pt->header.part_type == EXR_PART_DEEP_SCANLINE ||
             pt->header.part_type == EXR_PART_DEEP_TILED))
            return EXR_ERROR_INVALID_ARGUMENT;
        if (needs_long) any_long_names = 1;
        if (pt->header.part_type == EXR_PART_SCANLINE ||
            pt->header.part_type == EXR_PART_TILED) {
            if (!exr_sc_part_has_images(pt)) return EXR_ERROR_INVALID_ARGUMENT;
            if (!wr_pt_planes_present(pt, nch))
                return EXR_ERROR_INVALID_ARGUMENT;
        } else {
            size_t npix, i, total = 0;
            const int32_t *counts;
            if (!wr_pt_has_deep(pt) ||
                exr_sc_mul_ovf((size_t)vw, (size_t)vh, &npix))
                return EXR_ERROR_INVALID_ARGUMENT;
            counts = wr_ccounts(wr_pt_counts(pt), npix);
            for (i = 0; i < npix; ++i) {
                int32_t count = counts[i];
                if (count < 0 || exr_sc_add_ovf(total, (size_t)count, &total))
                    return EXR_ERROR_INVALID_ARGUMENT;
            }
            if ((uint64_t)total != pt->deep_total_samples)
                return EXR_ERROR_INVALID_ARGUMENT;
            if (!wr_pt_deep_planes_present(pt, nch, total))
                return EXR_ERROR_INVALID_ARGUMENT;
        }
        if (pt->header.tiled) {
            any_tiled = 1;
            /* ONE_LEVEL + MIPMAP + RIPMAP supported (flat and deep). */
            if (pt->header.tile_x_size == 0 || pt->header.tile_y_size == 0)
                return EXR_ERROR_INVALID_ARGUMENT;
        }
        if (pt->is_deep) any_deep = 1; /* deep tiled allowed (ONE_LEVEL) */
        {
            size_t bytes;
            rc = writer_image_bytes(&pt->header, vw, vh, pt->is_deep,
                                     pt->deep_total_samples, &bytes);
            if (rc != EXR_SUCCESS || exr_sc_add_ovf(image_bytes, bytes, &image_bytes))
                return EXR_ERROR_LIMIT_EXCEEDED;
            if (exr_context_max_image_bytes(context) &&
                (uint64_t)image_bytes > exr_context_max_image_bytes(context))
                return EXR_ERROR_LIMIT_EXCEEDED;
        }
    }

    names = wr_name_own(writer_preflight(context, a, parts_in, num_parts, comp_override, &rc));
    if (rc != EXR_SUCCESS) { exr_safec_free(a, names); return rc; }
    wr_states_new(a, (size_t)num_parts, &st);
    if (!wr_states_ptr(&st)) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
    for (p = 0; p < num_parts; ++p) {
        exr_compression comp = w_comp(comp_override >= 0
            ? (exr_compression)comp_override : parts[p].header.compression);
        rc = wr_state_init_one(a, &parts[p], comp, wr_state_at(&st, (size_t)num_parts, (size_t)p));
        if (!EXR_OK(rc)) goto done;
    }

    /* magic + version */
    ob_u32(&b, EXR_MAGIC);
    {
        uint32_t ver = EXR_VERSION_NUMBER;
        if (any_long_names) ver |= EXR_VERSION_FLAG_LONG_NAMES;
        if (multipart) ver |= EXR_VERSION_FLAG_MULTIPART;
        else if (any_tiled && !any_deep) ver |= EXR_VERSION_FLAG_TILED;
        if (any_deep) ver |= EXR_VERSION_FLAG_NON_IMAGE;
        ob_u32(&b, ver);
    }

    /* headers */
    for (p = 0; p < num_parts; ++p) {
        const exr_part *pt = &parts[p];
        exr_compression comp = w_comp(
            comp_override >= 0 ? (exr_compression)comp_override : pt->header.compression);
        int32_t max_samples = 0;
        if (pt->is_deep && wr_pt_counts(pt)) {
            size_t npix = (size_t)pt->width * pt->height, i;
            const int32_t *counts = wr_ccounts(wr_pt_counts(pt), npix);
            for (i = 0; i < npix; ++i)
                if (counts[i] > max_samples) max_samples = counts[i];
        }
        write_header(&b, &pt->header,
                     wr_st_order(wr_state_at(&st, (size_t)num_parts, (size_t)p), exr_sc_num_channels(&pt->header)), comp,
                     multipart, wr_state_at(&st, (size_t)num_parts, (size_t)p)->chunks, max_samples,
                     names ? wr_name_field(names, (size_t)p, (size_t)num_parts)
                           : wr_empty_name);
    }
    if (multipart) ob_u8(&b, 0); /* end of header list */

    {
        uint64_t meta = (uint64_t)b.len;
        uint64_t lim = exr_context_max_header_bytes(context);
        for (p = 0; p < num_parts; ++p) {
            uint64_t add = (uint64_t)wr_state_at(&st, (size_t)num_parts, (size_t)p)->chunks * UINT64_C(8);
            if (meta > UINT64_MAX - add) { rc = EXR_ERROR_LIMIT_EXCEEDED; goto done; }
            meta += add;
        }
        if (lim && meta > lim) { rc = EXR_ERROR_LIMIT_EXCEEDED; goto done; }
    }

    /* offset tables (reserve, backpatch later) */
    for (p = 0; p < num_parts; ++p) {
        uint32_t k;
        wr_state_at(&st, (size_t)num_parts, (size_t)p)->off_pos = b.len;
        rc = wr_state_tables(a, wr_state_at(&st, (size_t)num_parts, (size_t)p), 0);
        if (!EXR_OK(rc)) goto done;
        for (k = 0; k < wr_state_at(&st, (size_t)num_parts, (size_t)p)->chunks; ++k) ob_u64(&b, 0);
    }
    if (b.err) { rc = b.err; goto done; }

    /* Uncompressed chunks have a known size: take the whole output at once
     * rather than copying it again at every doubling. */
    {
        size_t need = image_bytes;
        for (p = 0; p < num_parts; ++p) {
            const exr_compression comp = w_comp(comp_override >= 0
                ? (exr_compression)comp_override : parts[p].header.compression);
            if (comp != EXR_COMPRESSION_NONE || parts[p].is_deep ||
                parts[p].header.tiled ||
                exr_add_ovf(need, (size_t)wr_state_at(&st, (size_t)num_parts, (size_t)p)->chunks * 12u, &need))
                break;
        }
        if (p == num_parts &&
            (!b.limit || (uint64_t)b.len + (uint64_t)need <= b.limit)) {
            ob_reserve(&b, need);
            if (b.err) { rc = b.err; goto done; }
        }
    }

    /* chunks */
    for (p = 0; p < num_parts; ++p) {
        const exr_part *pt = &parts[p];
        const exr_header *h = &pt->header;
        exr_compression comp = w_comp(
            comp_override >= 0 ? (exr_compression)comp_override : h->compression);
        if (pt->is_deep)
            rc = wr_emit_deep_part(&b, a, comp, pt, p, multipart, wr_state_at(&st, (size_t)num_parts, (size_t)p));
        else if (h->tiled && h->level_mode == EXR_TILE_MIPMAP_LEVELS)
            rc = wr_emit_mip_part(context, &b, a, comp, pt, p, multipart, wr_state_at(&st, (size_t)num_parts, (size_t)p));
        else if (h->tiled && h->level_mode == EXR_TILE_RIPMAP_LEVELS)
            rc = wr_emit_rip_part(&b, a, comp, pt, p, multipart, wr_state_at(&st, (size_t)num_parts, (size_t)p));
        else
            rc = wr_emit_flat_part(context, &b, a, comp, pt, p, multipart, wr_state_at(&st, (size_t)num_parts, (size_t)p));
        if (!EXR_OK(rc)) goto done;
    }

    if (b.err) { rc = b.err; goto done; }
    /* backpatch offset tables */
    {
        uint8_t *data = wr_bytes(obuf_data_mut(&b), b.len);
        for (p = 0; p < num_parts; ++p) {
            const uint64_t *off = wr_st_off(wr_state_at(&st, (size_t)num_parts, (size_t)p));
            uint32_t k;
            for (k = 0; k < wr_state_at(&st, (size_t)num_parts, (size_t)p)->chunks; ++k) {
                size_t pos = (size_t)wr_state_at(&st, (size_t)num_parts, (size_t)p)->off_pos + (size_t)k * 8;
                exr_wr_u64(&data[pos], off[k]);
            }
        }
    }

    (void)_Take(result->data);
    result->size = b.len;
    result->data = wr_own(b.data);
    b.data = NULL; /* ownership transferred */

done:
    wr_states_release(a, &st, num_parts);
    obuf_free_data(&b);
    exr_safec_free(a, names);
    result->status = rc;
    return rc;
}

/* ---- high-level save ----------------------------------------------------- */

/* Owning core of exr_save_to_memory(_ctx); the void ** wrappers live in
 * exr_writer_api.c. */
__unsafe exr_result exr_save_to_memory_ob(exr_context *context,
                                          const exr_allocator *alloc,
                                          const exr_image *img,
                                          exr_compression compression,
                                          exr_out_buf *out) {
    out->size = 0;
    out->status = EXR_SUCCESS;
    if (!img || img->num_parts <= 0) return EXR_ERROR_INVALID_ARGUMENT;
    if (!alloc) alloc = exr_default_allocator();
    if (!exr_allocator_valid(alloc)) return EXR_ERROR_INVALID_ARGUMENT;
    return serialize(context, alloc, img->parts, img->num_parts,
                     (int)compression, out);
}

/* exr_save_to_file lives in src/exr_stdio.c (the only stdio translation unit). */

/* ---- mid-level writer ---------------------------------------------------- */

struct exr_writer {
    exr_allocator alloc;
    exr_context *_Unchecked _Nullable context;
    exr_part *_Unchecked _Nullable parts; /* cap entries, num_parts used */
    int num_parts, cap;

    /* streaming-encode state (active between begin_stream and end_stream) */
    int streaming;
    writer_name *_Unchecked _Nullable snames; /* [num_parts] or NULL */
    exr_data_sink sink;
    int sink_open;        /* 1 once the writer owns the sink (call close once) */
    uint64_t pos;         /* current write offset */
    exr_compression scomp;
    int smultipart;
    wr_part_state *_Unchecked _Nullable st; /* [num_parts] order/sorted/offsets/flags */
    exr_result stream_error; /* first terminal streaming failure */
    /* Optional GPU HTJ2K block-encode hook (set by the GPU backend); used by
     * exr_writer_write_scanline_block_canon for HTJ2K parts. */
    exr_jph_gpu_block_encode_fn gpu_jph_fn;
    void *_Unchecked _Nullable gpu_jph_user;
};

/* Views of the writer's arrays (sizes tracked in the struct). */
__unsafe static exr_part *_Nullable __bidi_indexable wr_parts(const exr_writer *w) {
    return WR_SPAN(exr_part, w->parts, w->cap);
}
/* begin_stream pieces over the writer's _Unchecked fields. */
static writer_name *_Unchecked _Nullable
wr_preflight_of(exr_writer *w, exr_compression comp, exr_result *rc) {
    __unsafe {
        return writer_preflight(w->context, &w->alloc, w->parts, w->num_parts,
                                (int)comp, rc);
    }
}
__unsafe static exr_result wr_alloc_writer_st(exr_writer *w) {
    w->st = WR_ALLOC(wr_part_state, &w->alloc, w->num_parts);
    return w->st ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;
}
static const writer_name *wr_snames(const exr_writer *w) {
    __unsafe { return w->snames; }
}
__unsafe static exr_result wr_sink_seek(exr_writer *w, uint64_t pos) {
    return w->sink.seek(w->sink.user, pos);
}
__unsafe static exr_result wr_sink_write_raw(exr_writer *w,
                                             const uint8_t *_Nullable __counted_by_or_null(n) data,
                                             size_t n) {
    return w->sink.write(w->sink.user, data, n);
}

static exr_context *_Nullable wr_writer_context(const exr_writer *w) {
    __unsafe { return w->context; }
}
static exr_jph_gpu_block_encode_fn wr_gpu_fn(const exr_writer *w) {
    return w->gpu_jph_fn;
}
__unsafe static exr_result wr_jph_gpu(exr_codec_ctx *cx,
                                      const uint8_t *__counted_by(n) block, size_t n,
                                      exr_out_buf *gpu, const exr_writer *w) {
    return exr_jph_compress_gpu(cx, block, n, gpu, w->gpu_jph_fn, w->gpu_jph_user);
}


__unsafe static int wr_sink_ok(const exr_data_sink *sink) {
    return sink && sink->write && sink->seek;
}

/* The writer's context limit on file bytes (0: none). */
static uint64_t wr_file_limit(const exr_writer *w) {
    __unsafe { return exr_context_max_file_bytes(w->context); }
}
/* The writer's context limit on header bytes (0: none). */
static uint64_t wr_header_limit(const exr_writer *w) {
    __unsafe { return exr_context_max_header_bytes(w->context); }
}
/* The writer's context limit on image bytes (0: none). */
static uint64_t wr_image_limit(const exr_writer *w) {
    __unsafe { return exr_context_max_image_bytes(w->context); }
}
/* Part p (0 <= p < num_parts <= cap) of a writer. */
__unsafe static void wr_zero_part(exr_part *pt) {
    *pt = (exr_part){0};
}

__unsafe static exr_part *__counted_by(n)
wr_alloc_parts(const exr_allocator *a, size_t n) {
    (void)n; /* bound only under Safe C */
    return WR_ALLOC(exr_part, a, n);
}
__unsafe static void wr_copy_writer_parts(exr_writer *w, uintptr_t npaddr, int count) {
    exr_part *np = __unsafe_forge_bidi_indexable(exr_part *, (void *)npaddr,
                                                 (size_t)count * sizeof(exr_part));
    exr_part *old = wr_parts(w);
    int i;
    for (i = 0; i < count; ++i) np[i] = old[i];
}
__unsafe static void wr_writer_replace_parts(exr_writer *w, uintptr_t npaddr, int ncap) {
    exr_free(&w->alloc, w->parts);
    w->parts = __unsafe_forge_single(exr_part *, (void *)npaddr);
    w->cap = ncap;
}
__unsafe static int wr_alloc_part_images(exr_part *pt, const exr_allocator *a, size_t nch) {
    pt->images = WR_ALLOC(void *, a, nch);
    return pt->images != NULL;
}

__unsafe static exr_part *wr_part(const exr_writer *w, int p) {
    return &WR_SPAN(exr_part, w->parts, w->cap)[p];
}
static void wr_part_copy(const exr_part *pt, exr_part *out) {
    *out = *pt;
}
__unsafe static wr_part_state *wr_st(const exr_writer *w, int p) {
    return &WR_SPAN(wr_part_state, w->st, w->num_parts)[p];
}
__unsafe static uint64_t *__bidi_indexable wr_soff(const exr_writer *w, int p) {
    const wr_part_state *st = wr_st(w, p);
    return WR_SPAN(uint64_t, st->off, st->chunks);
}
__unsafe static uint8_t *__bidi_indexable wr_swritten(const exr_writer *w, int p) {
    const wr_part_state *st = wr_st(w, p);
    return WR_SPAN(uint8_t, st->written, st->chunks);
}

void exr_writer_set_gpu_jph_encoder(exr_writer *w,
                                    exr_jph_gpu_block_encode_fn fn, void *user) {
    if (!w) return;
    w->gpu_jph_fn = fn;
    w->gpu_jph_user = user;
}

/* Internal: the allocator a writer was created with (used by exr_stdio.c to free
 * buffers returned by exr_writer_finalize_to_memory). */
const exr_allocator *exr_writer_allocator(const exr_writer *w) {
    return &w->alloc;
}

/* Owning core of exr_writer_create(_ctx) (wrappers in exr_writer_api.c). */
__unsafe exr_writer *exr_writer_new(exr_context *context,
                                    const exr_allocator *alloc,
                                    exr_result *status) {
    exr_writer *w;
    *status = EXR_SUCCESS;
    if (!alloc) alloc = exr_default_allocator();
    if (!exr_allocator_valid(alloc)) {
        *status = EXR_ERROR_INVALID_ARGUMENT;
        return NULL;
    }
    w = __unsafe_forge_single(exr_writer *, exr_calloc(alloc, 1, sizeof(*w)));
    if (!w) {
        *status = EXR_ERROR_OUT_OF_MEMORY;
        return NULL;
    }
    w->alloc = *alloc;
    w->context = context;
    return w;
}

static exr_result stream_free_state(exr_writer *w);

__unsafe void exr_writer_destroy(exr_writer *w) {
    int p;
    exr_part *parts;
    if (!w) return;
    if (w->streaming || w->st) (void)stream_free_state(w);
    parts = wr_parts(w);
    for (p = 0; p < w->num_parts; ++p) {
        exr_free(&w->alloc, parts[p].images); /* pixels are caller-owned */
        exr_header_free(&w->alloc, &parts[p].header);
    }
    exr_free(&w->alloc, w->parts);
    exr_free(&w->alloc, w);
}

exr_result exr_writer_add_part(exr_writer *w, const exr_header *hdr,
                               int32_t *out_part) {
    exr_part *pt;
    exr_result rc;
    int32_t width, height;
    if (!w || !hdr) return EXR_ERROR_INVALID_ARGUMENT;
    if (!EXR_OK(exr_header_validate(hdr, 0, &width, &height, NULL)))
        return EXR_ERROR_INVALID_ARGUMENT;
    if (w->num_parts == w->cap) {
        int ncap;
        exr_part *np;
        if (w->cap >= EXR_MAX_PARTS) return EXR_ERROR_CORRUPT;
        ncap = w->cap ? w->cap * 2 : 2;
        if (ncap <= w->cap || ncap > EXR_MAX_PARTS) return EXR_ERROR_CORRUPT;
        np = wr_alloc_parts(&w->alloc, (size_t)ncap);
        if (!np) return EXR_ERROR_OUT_OF_MEMORY;
        {
            uintptr_t npaddr = (uintptr_t)np;
            if (w->parts) wr_copy_writer_parts(w, npaddr, w->num_parts);
            wr_writer_replace_parts(w, npaddr, ncap);
        }
    }
    pt = wr_part(w, w->num_parts);
    wr_zero_part(pt);
    rc = exr_header_copy(&w->alloc, &pt->header, hdr);
    if (!EXR_OK(rc)) return rc;
    pt->width = width;
    pt->height = height;
    if (!wr_alloc_part_images(pt, &w->alloc, exr_sc_num_channels(hdr))) {
        exr_header_free(&w->alloc, &pt->header);
        return EXR_ERROR_OUT_OF_MEMORY;
    }
    if (out_part) *out_part = w->num_parts;
    w->num_parts++;
    return EXR_SUCCESS;
}

__unsafe exr_result exr_writer_set_channel(exr_writer *w, int32_t part,
                                           const char *name, const void *pixels) {
    size_t c, nch;
    exr_part *pt;
    const exr_channel *chs;
    void **imgs;
    if (!w || !name || !pixels || part < 0 || part >= w->num_parts)
        return EXR_ERROR_INVALID_ARGUMENT;
    pt = wr_part(w, part);
    nch = exr_sc_num_channels(&pt->header);
    chs = exr_sc_channels(&pt->header, nch);
    imgs = WR_SPAN(void *, pt->images, nch);
    for (c = 0; c < nch; ++c)
        if (exr_strcmp(__unsafe_forge_null_terminated(const char *, chs[c].name),
                   __unsafe_forge_null_terminated(const char *, name)) == 0) {
            /* exr_part::images is non-const; the writer only reads it. */
            imgs[c] = __unsafe_forge_single(void *, (uintptr_t)pixels);
            return EXR_SUCCESS;
        }
    return EXR_ERROR_INVALID_ARGUMENT;
}

/* Owning core of exr_writer_finalize_to_memory (wrapper in exr_writer_api.c). */
exr_result exr_writer_finalize_ob(exr_writer *w, exr_out_buf *out) {
    out->size = 0;
    out->status = EXR_SUCCESS;
    __unsafe {
        return serialize(w->context, &w->alloc, w->parts, w->num_parts, -1, out);
    }
}

/* exr_writer_finalize_to_file lives in src/exr_stdio.c (the only stdio TU). */

/* ---- streaming (block-at-a-time) writer ---------------------------------- */

/* Deepness is carried by the header's part_type (the writer part is built from
 * a header alone, so exr_part::is_deep is not populated for streaming). */
static int header_is_deep(const exr_header *h) {
    return h->part_type == EXR_PART_DEEP_SCANLINE ||
           h->part_type == EXR_PART_DEEP_TILED;
}

/* Gather one block from caller-provided block-local planar channels into the
 * canonical block layout (per scanline, then per sorted channel). chan[c] holds
 * this block's samples for original channel c, row 0 = block top. */
static void gather_block_local(const exr_header *h,
                                        const int *__counted_by(norder) order,
                                        size_t norder,
                                        const exr_const_buffer *chan,
                                        size_t nchan, int x0, int y0, int w,
                                        int hgt,
                                        uint8_t *__counted_by(bsize) block,
                                        size_t bsize) {
    (void)bsize; (void)norder; /* bound only under Safe C */
    size_t nch = exr_sc_num_channels(h);
    const exr_channel *chs = exr_sc_channels(h, nch);
    size_t off = 0, oi;
    int line;
    for (line = 0; line < hgt; ++line) {
        int yy = y0 + line;
        for (oi = 0; oi < nch; ++oi) {
            int c = order[oi];
            int xs = chs[c].x_sampling, ys = chs[c].y_sampling;
            size_t ps = exr_pixel_size(chs[c].pixel_type), len;
            const uint8_t *src;
            int nx, row;
            if ((yy % ys) != 0) continue;
            nx = exr_num_samples(x0, (int64_t)x0 + w - 1, xs);
            if (nx <= 0) continue;
            row = exr_num_samples(y0, yy, ys) - 1;
            len = (size_t)nx * ps;
            src = wr_chan_buf(chan, nchan, c);
            memcpy(&block[off], &src[(size_t)row * len], len);
            off += len;
        }
    }
}

static exr_result validate_flat_buffers(const exr_header *h,
                                                 const exr_const_buffer *bufs_in,
                                                 size_t channel_count,
                                                 uint64_t limit, int x0, int y0,
                                                 int width, int height) {
    size_t nch = exr_sc_num_channels(h), c;
    const exr_channel *chs = exr_sc_channels(h, nch);
    const exr_const_buffer *bufs;
    size_t total = 0;
    if (!bufs_in || channel_count != nch)
        return EXR_ERROR_INVALID_ARGUMENT;
    bufs = wr_cbufs(bufs_in, nch);
    for (c = 0; c < nch; ++c) {
        int nx = exr_num_samples(x0, (int64_t)x0 + width - 1, chs[c].x_sampling);
        int ny = exr_num_samples(y0, (int64_t)y0 + height - 1, chs[c].y_sampling);
        size_t samples, bytes;
        if (nx < 0 || ny < 0 ||
            exr_sc_mul_ovf((size_t)nx, (size_t)ny, &samples) ||
            exr_sc_mul_ovf(samples, exr_pixel_size(chs[c].pixel_type), &bytes))
            return EXR_ERROR_CORRUPT;
        if (exr_sc_add_ovf(total, bytes, &total) || (limit && (uint64_t)total > limit))
            return EXR_ERROR_LIMIT_EXCEEDED;
        if (bufs[c].size < bytes || (!wr_cbuf_has_data(&bufs[c]) && bytes))
            return EXR_ERROR_INVALID_ARGUMENT;
    }
    return EXR_SUCCESS;
}

static exr_result validate_deep_buffers(const exr_header *h,
                                                 const int32_t *counts_in,
                                                 size_t npix,
                                                 size_t counts_capacity,
                                                 const exr_const_buffer *bufs_in,
                                                 size_t channel_count,
                                                 uint64_t limit,
                                                 uint64_t *out_total) {
    size_t nch = exr_sc_num_channels(h), c;
    const exr_channel *chs = exr_sc_channels(h, nch);
    const int32_t *counts;
    const exr_const_buffer *bufs;
    size_t i, total = 0, owned;
    if (exr_sc_mul_ovf(npix, sizeof(int32_t), &owned)) return EXR_ERROR_LIMIT_EXCEEDED;
    if (!counts_in || !bufs_in || counts_capacity < npix || channel_count != nch)
        return EXR_ERROR_INVALID_ARGUMENT;
    counts = wr_ccounts(counts_in, npix);
    bufs = wr_cbufs(bufs_in, nch);
    for (i = 0; i < npix; ++i) {
        if (counts[i] < 0 || exr_sc_add_ovf(total, (size_t)counts[i], &total))
            return EXR_ERROR_INVALID_ARGUMENT;
    }
    for (c = 0; c < nch; ++c) {
        size_t bytes;
        if (exr_sc_mul_ovf(total, exr_pixel_size(chs[c].pixel_type), &bytes))
            return EXR_ERROR_LIMIT_EXCEEDED;
        if (exr_sc_add_ovf(owned, bytes, &owned) || (limit && (uint64_t)owned > limit))
            return EXR_ERROR_LIMIT_EXCEEDED;
        if (bufs[c].size < bytes || (!wr_cbuf_has_data(&bufs[c]) && bytes))
            return EXR_ERROR_INVALID_ARGUMENT;
    }
    *out_total = (uint64_t)total;
    return EXR_SUCCESS;
}

static int w_num_levels_axis(int s, int up) {
    int n = 1;
    while (s > 1) { s = up ? (s + 1) / 2 : s / 2; if (s < 1) s = 1; n++; }
    return n;
}

/* Pixel dims and tile counts of level (lx,ly), mirroring tiled_level_size(). */
static exr_result w_level_dims(const exr_header *h, int W, int H, int lx, int ly,
                               int *lw, int *lh, int *nxt, int *nyt) {
    int up = (h->rounding_mode == EXR_TILE_ROUND_UP);
    int tx = (int)h->tile_x_size, ty = (int)h->tile_y_size, i;
    int w = W, hh = H;
    if (h->level_mode == EXR_TILE_MIPMAP_LEVELS) {
        for (i = 0; i < lx; ++i) {
            w = up ? (w + 1) / 2 : w / 2;
            hh = up ? (hh + 1) / 2 : hh / 2;
            if (w < 1) w = 1;
            if (hh < 1) hh = 1;
        }
    } else if (h->level_mode == EXR_TILE_RIPMAP_LEVELS) {
        for (i = 0; i < lx; ++i) { w = up ? (w + 1) / 2 : w / 2; if (w < 1) w = 1; }
        for (i = 0; i < ly; ++i) { hh = up ? (hh + 1) / 2 : hh / 2; if (hh < 1) hh = 1; }
    }
    if (tx <= 0 || ty <= 0 || w <= 0 || hh <= 0)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (lw) *lw = w;
    if (lh) *lh = hh;
    if (tx > 0 && nxt) *nxt = exr_ceil_div_pos(w, tx);
    if (nyt) *nyt = exr_ceil_div_pos(hh, ty);
    return EXR_SUCCESS;
}

/* Offset-table index of tile (tx,ty) at level (lx,ly); mirrors tile_index(). */
static exr_result w_tile_index(const exr_header *h, int W, int H, int tx, int ty,
                               int lx, int ly, uint32_t *out) {
    int up = (h->rounding_mode == EXR_TILE_ROUND_UP);
    uint32_t index = 0;
    int nxt, nyt;
    if (h->level_mode == EXR_TILE_MIPMAP_LEVELS) {
        int l, nlev = w_num_levels_axis(W > H ? W : H, up);
        if (lx != ly || lx < 0 || lx >= nlev) return EXR_ERROR_INVALID_ARGUMENT;
        for (l = 0; l < lx; ++l) {
            if (!EXR_OK(w_level_dims(h, W, H, l, l, NULL, NULL, &nxt, &nyt)))
                return EXR_ERROR_INVALID_ARGUMENT;
            index += (uint32_t)(nxt * nyt);
        }
        if (!EXR_OK(w_level_dims(h, W, H, lx, ly, NULL, NULL, &nxt, NULL)))
            return EXR_ERROR_INVALID_ARGUMENT;
        *out = index + (uint32_t)(ty * nxt + tx);
        return EXR_SUCCESS;
    }
    if (h->level_mode == EXR_TILE_RIPMAP_LEVELS) {
        int nxl = w_num_levels_axis(W, up), nyl = w_num_levels_axis(H, up), xx, yy;
        if (lx < 0 || lx >= nxl || ly < 0 || ly >= nyl)
            return EXR_ERROR_INVALID_ARGUMENT;
        for (yy = 0; yy < ly; ++yy)
            for (xx = 0; xx < nxl; ++xx) {
                if (!EXR_OK(w_level_dims(h, W, H, xx, yy, NULL, NULL,
                                         &nxt, &nyt)))
                    return EXR_ERROR_INVALID_ARGUMENT;
                index += (uint32_t)(nxt * nyt);
            }
        for (xx = 0; xx < lx; ++xx) {
            if (!EXR_OK(w_level_dims(h, W, H, xx, ly, NULL, NULL,
                                     &nxt, &nyt)))
                return EXR_ERROR_INVALID_ARGUMENT;
            index += (uint32_t)(nxt * nyt);
        }
        if (!EXR_OK(w_level_dims(h, W, H, lx, ly, NULL, NULL, &nxt, NULL)))
            return EXR_ERROR_INVALID_ARGUMENT;
        *out = index + (uint32_t)(ty * nxt + tx);
        return EXR_SUCCESS;
    }
    if (lx != 0 || ly != 0) return EXR_ERROR_INVALID_ARGUMENT;
    if (!EXR_OK(w_level_dims(h, W, H, 0, 0, NULL, NULL, &nxt, NULL)))
        return EXR_ERROR_INVALID_ARGUMENT;
    *out = (uint32_t)(ty * nxt + tx);
    return EXR_SUCCESS;
}

/* Chunk count of one part under compression `comp` (mirrors serialize()). */
static exr_result w_chunk_count(const exr_part *pt, exr_compression comp,
                                uint32_t *out) {
    const exr_header *h = &pt->header;
    if (h->tiled) {
        int tx = (int)h->tile_x_size, ty = (int)h->tile_y_size;
        int up = (h->rounding_mode == EXR_TILE_ROUND_UP);
        uint64_t result = 0;
        if (tx <= 0 || ty <= 0) return EXR_ERROR_INVALID_ARGUMENT;
        if (h->level_mode == EXR_TILE_MIPMAP_LEVELS) {
            int ww = pt->width, hh = pt->height;
            uint64_t total = 0;
            for (;;) {
                total += (uint32_t)exr_ceil_div_pos(ww, tx) *
                         (uint32_t)exr_ceil_div_pos(hh, ty);
                if (ww <= 1 && hh <= 1) break;
                ww = up ? (ww + 1) / 2 : ww / 2; if (ww < 1) ww = 1;
                hh = up ? (hh + 1) / 2 : hh / 2; if (hh < 1) hh = 1;
            }
            result = total;
        } else if (h->level_mode == EXR_TILE_RIPMAP_LEVELS) {
            uint64_t sx = 0, sy = 0;
            int s;
            for (s = pt->width;;) {
                sx += (uint32_t)exr_ceil_div_pos(s, tx);
                if (s <= 1) break;
                s = up ? (s + 1) / 2 : s / 2; if (s < 1) s = 1;
            }
            for (s = pt->height;;) {
                sy += (uint32_t)exr_ceil_div_pos(s, ty);
                if (s <= 1) break;
                s = up ? (s + 1) / 2 : s / 2; if (s < 1) s = 1;
            }
            result = sx * sy;
        } else {
            result = (uint64_t)exr_ceil_div_pos(pt->width, tx) *
                     (uint64_t)exr_ceil_div_pos(pt->height, ty);
        }
        if (result > UINT32_MAX) return EXR_ERROR_LIMIT_EXCEEDED;
        *out = (uint32_t)result;
    } else {
        int lpb = exr_lines_per_block(comp);
        *out = (uint32_t)(((int64_t)pt->height + lpb - 1) / lpb);
    }
    return EXR_SUCCESS;
}

static exr_result sink_write(exr_writer *w,
                             const uint8_t *_Nullable __counted_by_or_null(n) p,
                             size_t n) {
    exr_result rc;
    if (w->stream_error != EXR_SUCCESS) return w->stream_error;
    if (n == 0) return EXR_SUCCESS;
    if (w->pos > UINT64_MAX - (uint64_t)n ||
        (wr_file_limit(w) && w->pos + (uint64_t)n > wr_file_limit(w))) {
        w->stream_error = EXR_ERROR_LIMIT_EXCEEDED;
        return w->stream_error;
    }
    rc = wr_sink_write_raw(w, p, n);
    if (rc == EXR_SUCCESS) w->pos += n;
    else w->stream_error = (rc == EXR_WOULD_BLOCK) ? EXR_ERROR_IO : rc;
    rc = w->stream_error;
    return rc;
}

__unsafe static exr_result stream_free_state(exr_writer *w) {
    exr_result close_rc = EXR_SUCCESS;
    wr_states_free(&w->alloc, w->st, w->num_parts);
    w->st = NULL;
    exr_free(&w->alloc, w->snames);
    w->snames = NULL;
    w->streaming = 0;
    /* Release the sink once (e.g. fclose for the file-backed sink). Ownership
     * is taken only when begin_stream fully succeeds (sink_open == 1). */
    if (w->sink_open && w->sink.close) {
        close_rc = w->sink.close(w->sink.user);
        if (close_rc == EXR_WOULD_BLOCK) close_rc = EXR_ERROR_IO;
    }
    w->sink_open = 0;
    return close_rc;
}

/* Find maxSamplesPerPixel's 4-byte value offset within a serialized header. */
static int find_max_samples_pos(const uint8_t *__counted_by(len) hdr, size_t len,
                                size_t *rel) {
    /* Anchor on the full attribute prologue "maxSamplesPerPixel\0int\0" so a
     * stray substring inside some other attribute's value can't false-match. */
    static const char key[] = "maxSamplesPerPixel"; /* name (no NUL) */
    size_t klen = sizeof(key) - 1, need = klen + 1 + 4 + 4, i; /* +\0int\0 +size */
    if (len < need) return 0;
    for (i = 0; i + need <= len; ++i) {
        if (memcmp(hdr + i, key, klen) == 0 && hdr[i + klen] == 0 &&
            memcmp(hdr + i + klen + 1, "int", 3) == 0 && hdr[i + klen + 4] == 0) {
            *rel = i + klen + 1 + 4 + 4; /* name\0 + "int\0" + size(i32) -> value */
            return 1;
        }
    }
    return 0;
}

exr_result exr_writer_begin_stream(exr_writer *w, const exr_data_sink *sink,
                                   exr_compression comp) {
    int p, any_tiled = 0, any_deep = 0, any_long_names = 0;
    exr_result rc = EXR_SUCCESS;
    obuf pre = {0};
    uint64_t metadata_total = 8;

    if (!w || !wr_sink_ok(sink))
        return EXR_ERROR_INVALID_ARGUMENT;
    if (w->streaming || w->num_parts <= 0 || !exr_compression_known((int)comp))
        return EXR_ERROR_INVALID_ARGUMENT;

    w->snames = wr_preflight_of(w, w_comp(comp), &rc);
    if (rc != EXR_SUCCESS) return rc;
    w->sink = *sink;
    w->pos = 0;
    w->stream_error = EXR_SUCCESS;
    w->scomp = w_comp(comp);
    w->smultipart = (w->num_parts > 1);

    rc = wr_alloc_writer_st(w);
    if (rc != EXR_SUCCESS) goto fail;
    for (p = 0; p < w->num_parts; ++p) {
        const exr_part *pt = wr_part(w, p);
        int needs_long = 0;
        if (!EXR_OK(exr_header_validate(&pt->header, 0, NULL, NULL,
                                        &needs_long))) {
            rc = EXR_ERROR_INVALID_ARGUMENT; goto fail;
        }
        if (needs_long) any_long_names = 1;
        if (pt->header.tiled) {
            any_tiled = 1;
            if (pt->header.tile_x_size == 0 || pt->header.tile_y_size == 0) {
                rc = EXR_ERROR_INVALID_ARGUMENT; goto fail;
            }
        }
        if (header_is_deep(&pt->header)) any_deep = 1;
        {
            /* Copies break Safe C's shared-owner reachability (all arguments
             * otherwise reach w). */
            exr_allocator ac = w->alloc;
            exr_part ptc;
            wr_part_copy(pt, &ptc);
            rc = wr_state_init_one(&ac, &ptc, comp, wr_st(w, p));
            if (!EXR_OK(rc)) goto fail;
            rc = wr_state_tables_one(&ac, wr_st(w, p), 1);
        }
        if (!EXR_OK(rc)) goto fail;
    }

    /* magic + version */
    pre.a = &w->alloc;
    ob_u32(&pre, EXR_MAGIC);
    {
        uint32_t ver = EXR_VERSION_NUMBER;
        if (any_long_names) ver |= EXR_VERSION_FLAG_LONG_NAMES;
        if (w->smultipart) ver |= EXR_VERSION_FLAG_MULTIPART;
        else if (any_tiled && !any_deep) ver |= EXR_VERSION_FLAG_TILED;
        if (any_deep) ver |= EXR_VERSION_FLAG_NON_IMAGE;
        ob_u32(&pre, ver);
    }
    if (pre.err) { obuf_free_data(&pre); rc = EXR_ERROR_OUT_OF_MEMORY; goto fail; }
    rc = sink_write(w, wr_cbytes_nn(obuf_data(&pre), pre.len), pre.len);
    obuf_free_data(&pre);
    if (!EXR_OK(rc)) goto fail;

    /* part headers (maxSamplesPerPixel patched at end_stream for deep parts) */
    for (p = 0; p < w->num_parts; ++p) {
        const exr_part *pt = wr_part(w, p);
        obuf hp = {0};
        uint64_t base = w->pos;
        hp.a = &w->alloc;
        write_header(&hp, &pt->header, wr_st_order(wr_st(w, p), exr_sc_num_channels(&pt->header)), comp, w->smultipart,
                     wr_st(w, p)->chunks, 0,
                     wr_snames(w) ? wr_name_field(wr_snames(w), (size_t)p,
                                                   (size_t)w->num_parts)
                                  : wr_empty_name);
        if (hp.err) { obuf_free_data(&hp); rc = hp.err; goto fail; }
        if (header_is_deep(&pt->header)) {
            size_t rel;
            if (find_max_samples_pos(wr_cbytes_nn(obuf_data(&hp), hp.len), hp.len, &rel))
                wr_st(w, p)->max_pos = base + rel;
        }
        if (metadata_total > UINT64_MAX - (uint64_t)hp.len) {
            obuf_free_data(&hp); rc = EXR_ERROR_LIMIT_EXCEEDED; goto fail;
        }
        metadata_total += (uint64_t)hp.len;
        {
            uint64_t lim = wr_header_limit(w);
            if (lim && metadata_total > lim) {
                obuf_free_data(&hp); rc = EXR_ERROR_LIMIT_EXCEEDED; goto fail;
            }
        }
        rc = sink_write(w, wr_cbytes_nn(obuf_data(&hp), hp.len), hp.len);
        obuf_free_data(&hp);
        if (!EXR_OK(rc)) goto fail;
    }
    if (w->smultipart) {
        uint8_t z = 0;
        rc = sink_write(w, &z, 1);
        if (!EXR_OK(rc)) goto fail;
    }

    /* reserve (zeroed) offset tables */
    for (p = 0; p < w->num_parts; ++p) {
        size_t need = (size_t)wr_st(w, p)->chunks * 8;
        uint8_t *_Owned _Nullable zeros;
        wr_st(w, p)->off_pos = w->pos;
        if (metadata_total > UINT64_MAX - (uint64_t)need) {
            rc = EXR_ERROR_LIMIT_EXCEEDED; goto fail;
        }
        metadata_total += (uint64_t)need;
        {
            uint64_t lim = wr_header_limit(w);
            if (lim && metadata_total > lim) {
                rc = EXR_ERROR_LIMIT_EXCEEDED; goto fail;
            }
        }
        if (need == 0) continue;
        zeros = exr_safec_malloc_u8(&w->alloc, need);
        if (!zeros) { rc = EXR_ERROR_OUT_OF_MEMORY; goto fail; }
        rc = sink_write(w, zeros, need);
        exr_safec_free(&w->alloc, zeros);
        if (!EXR_OK(rc)) goto fail;
    }

    w->streaming = 1;
    w->sink_open = 1; /* writer now owns the sink; close it exactly once */
    return EXR_SUCCESS;

fail:
    /* sink_open is still 0: ownership has not transferred, so we do NOT close
     * the caller's sink here (the caller, e.g. begin_stream_file, owns it). */
    (void)stream_free_state(w);
    return rc;
}

/* exr_writer_begin_stream_file lives in src/exr_stdio.c (the only stdio TU). */

/* Emit one flat chunk: record its offset, write the chunk header + payload. */
static exr_result stream_emit_flat(exr_writer *w, int part, uint32_t ci,
                                   int tiled, int tx, int ty, int lx, int ly,
                                   int y0, const wr_blob *pl) {
    uint8_t hdr[24];
    size_t hl = 0;
    exr_result rc;
    if (pl->size > (size_t)INT32_MAX) return EXR_ERROR_LIMIT_EXCEEDED;
    wr_soff(w, part)[ci] = w->pos;
    if (w->smultipart) { exr_wr_i32(hdr + hl, part); hl += 4; }
    if (tiled) {
        exr_wr_i32(hdr + hl, tx); hl += 4;
        exr_wr_i32(hdr + hl, ty); hl += 4;
        exr_wr_i32(hdr + hl, lx); hl += 4;
        exr_wr_i32(hdr + hl, ly); hl += 4;
    } else {
        exr_wr_i32(hdr + hl, y0); hl += 4;
    }
    exr_wr_i32(hdr + hl, (int32_t)pl->size); hl += 4;
    rc = sink_write(w, hdr, hl);
    if (!EXR_OK(rc)) return rc;
    /* pl owns its payload (_Unchecked field, size beside it) */
    __unsafe { return sink_write(w, wr_cbytes(pl->data, pl->size), pl->size); }
}

exr_result exr_writer_write_scanline_block(exr_writer *w, int32_t part,
                                           int32_t y0,
                                           const exr_const_buffer *channel_rows,
                                           size_t channel_count) {
    const exr_part *pt;
    const exr_header *h;
    const exr_allocator *a;
    int ymin, ymax, lpb, nlines;
    uint32_t ci;
    size_t blk_size;
    uint8_t *_Owned _Nullable block;
    wr_blob pl = {0};
    exr_codec_ctx cx = {0};
    exr_result rc;

    if (!w || !channel_rows || !w->streaming) return EXR_ERROR_INVALID_ARGUMENT;
    if (w->stream_error != EXR_SUCCESS) return w->stream_error;
    if (part < 0 || part >= w->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    pt = wr_part(w, part);
    h = &pt->header;
    a = &w->alloc;
    if (h->tiled || header_is_deep(h)) return EXR_ERROR_INVALID_ARGUMENT;
    ymin = h->data_window.min_y;
    ymax = h->data_window.max_y;
    lpb = exr_lines_per_block(w->scomp);
    if (y0 < ymin || y0 > ymax || ((y0 - ymin) % lpb) != 0)
        return EXR_ERROR_INVALID_ARGUMENT;
    ci = (uint32_t)((y0 - ymin) / lpb);
    if (ci >= wr_st(w, part)->chunks) return EXR_ERROR_INVALID_ARGUMENT;
    if (wr_swritten(w, part)[ci]) return EXR_ERROR_INVALID_ARGUMENT;
    nlines = lpb;
    if (nlines > ymax - y0 + 1) nlines = ymax - y0 + 1;

    rc = validate_flat_buffers(h, channel_rows, channel_count, wr_image_limit(w),
                               h->data_window.min_x, y0, pt->width, nlines);
    if (!EXR_OK(rc)) return rc;

    rc = exr_sc_block_size(h, h->data_window.min_x, y0, pt->width, nlines,
                                     &blk_size);
    if (!EXR_OK(rc)) return rc;
    block = exr_safec_malloc_u8(a, blk_size ? blk_size : 1);
    if (!block) return EXR_ERROR_OUT_OF_MEMORY;
    gather_block_local(h, wr_st_order(wr_st(w, part), exr_sc_num_channels(h)),
                       exr_sc_num_channels(h), channel_rows, channel_count,
                       h->data_window.min_x, y0, pt->width, nlines,
                       block, blk_size);
    __unsafe { /* the sorted list is an _Unchecked field */
        wr_cx_init(&cx, a, w->context, w->scomp, wr_st(w, part)->sorted,
                   h->num_channels, h->data_window.min_x, y0, pt->width, nlines);
    }
    wr_cx_options(&cx, h);
    rc = wr_compress(&cx, block, blk_size, &pl);
    exr_safec_free(a, block);
    if (!EXR_OK(rc)) return rc;
    rc = stream_emit_flat(w, part, ci, 0, 0, 0, 0, 0, y0, &pl);
    if (rc == EXR_SUCCESS) wr_swritten(w, part)[ci] = 1;
    wr_blob_free(&w->alloc, &pl); /* w changed under stream_emit_flat */
    return rc;
}

/* Internal: stream one scanline block from an already-gathered canonical block
 * (per-scanline, then per-channel in sorted order). Used by the GPU backend,
 * which performs the planar->canonical gather on the device. `block` must be
 * exactly the size exr_block_uncompressed_size() reports for this block. */
exr_result exr_writer_write_scanline_block_canon(exr_writer *w, int32_t part,
                                                 int32_t y0, const uint8_t *block,
                                                 size_t block_size) {
    const exr_part *pt;
    const exr_header *h;
    const exr_allocator *a;
    int ymin, ymax, lpb, nlines;
    uint32_t ci;
    size_t blk_size;
    wr_blob pl = {0};
    exr_codec_ctx cx = {0};
    exr_result rc;

    if (!w || !block || !w->streaming) return EXR_ERROR_INVALID_ARGUMENT;
    if (w->stream_error != EXR_SUCCESS) return w->stream_error;
    if (part < 0 || part >= w->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    pt = wr_part(w, part);
    h = &pt->header;
    a = &w->alloc;
    if (h->tiled || header_is_deep(h)) return EXR_ERROR_INVALID_ARGUMENT;
    ymin = h->data_window.min_y;
    ymax = h->data_window.max_y;
    lpb = exr_lines_per_block(w->scomp);
    if (y0 < ymin || y0 > ymax || ((y0 - ymin) % lpb) != 0)
        return EXR_ERROR_INVALID_ARGUMENT;
    ci = (uint32_t)((y0 - ymin) / lpb);
    if (ci >= wr_st(w, part)->chunks) return EXR_ERROR_INVALID_ARGUMENT;
    if (wr_swritten(w, part)[ci]) return EXR_ERROR_INVALID_ARGUMENT;
    nlines = lpb;
    if (nlines > ymax - y0 + 1) nlines = ymax - y0 + 1;

    rc = exr_sc_block_size(h, h->data_window.min_x, y0, pt->width, nlines,
                                     &blk_size);
    if (!EXR_OK(rc)) return rc;
    if (block_size != blk_size) return EXR_ERROR_INVALID_ARGUMENT;
    if (wr_image_limit(w) &&
        blk_size > wr_image_limit(w)) return EXR_ERROR_LIMIT_EXCEEDED;
    wr_cx_init(&cx, a, wr_writer_context(w), w->scomp, wr_st(w, part)->sorted,
               h->num_channels, h->data_window.min_x, y0, pt->width, nlines);
    wr_cx_options(&cx, h);
    rc = EXR_ERROR_UNSUPPORTED;
#ifndef EXR_NO_JPH
    if (wr_gpu_fn(w) &&
        (w->scomp == EXR_COMPRESSION_HTJ2K256 ||
         w->scomp == EXR_COMPRESSION_HTJ2K32)) {
        exr_out_buf gpu = {0};
        rc = wr_jph_gpu(&cx, wr_cbytes_nn(block, blk_size), blk_size, &gpu, w);
        wr_take(&pl, &gpu);
    }
#endif
    if (rc == EXR_ERROR_UNSUPPORTED) /* not HTJ2K, or a non-i32 block: CPU path */
        rc = wr_compress(&cx, wr_cbytes_nn(block, blk_size), blk_size, &pl);
    if (!EXR_OK(rc)) return rc;
    rc = stream_emit_flat(w, part, ci, 0, 0, 0, 0, 0, y0, &pl);
    if (rc == EXR_SUCCESS) wr_swritten(w, part)[ci] = 1;
    wr_blob_free(&w->alloc, &pl); /* w changed under stream_emit_flat */
    return rc;
}

/* Internal: the sorted channel order the writer uses for `part` (maps sorted
 * output position -> header.channels index), so the GPU gather can build the
 * canonical block in the same order. Returns NULL if part is out of range. */
__unsafe const int *exr_writer_sorted_order(exr_writer *w, int32_t part) {
    if (!w || part < 0 || part >= w->num_parts) return NULL;
    return w->st ? __unsafe_forge_single(const int *, wr_st(w, part)->order) : NULL;
}

exr_result exr_writer_write_tile(exr_writer *w, int32_t part, int32_t tile_x,
                                 int32_t tile_y, int32_t level_x, int32_t level_y,
                                 const exr_const_buffer *channel_data,
                                 size_t channel_count) {
    const exr_part *pt;
    const exr_header *h;
    const exr_allocator *a;
    int lw, lh, nxt, nyt, tsx, tsy, x0l, y0l, tw, th, abs_x0, abs_y0;
    uint32_t ci;
    size_t blk_size;
    uint8_t *_Owned _Nullable block;
    wr_blob pl = {0};
    exr_codec_ctx cx = {0};
    exr_result rc;

    if (!w || !channel_data || !w->streaming) return EXR_ERROR_INVALID_ARGUMENT;
    if (w->stream_error != EXR_SUCCESS) return w->stream_error;
    if (part < 0 || part >= w->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    pt = wr_part(w, part);
    h = &pt->header;
    a = &w->alloc;
    if (!h->tiled || header_is_deep(h)) return EXR_ERROR_INVALID_ARGUMENT;
    rc = w_tile_index(h, pt->width, pt->height, tile_x, tile_y, level_x, level_y,
                      &ci);
    if (!EXR_OK(rc)) return rc;
    if (ci >= wr_st(w, part)->chunks) return EXR_ERROR_INVALID_ARGUMENT;
    if (wr_swritten(w, part)[ci]) return EXR_ERROR_INVALID_ARGUMENT;
    rc = w_level_dims(h, pt->width, pt->height, level_x, level_y,
                      &lw, &lh, &nxt, &nyt);
    if (!EXR_OK(rc)) return rc;
    if (tile_x < 0 || tile_x >= nxt || tile_y < 0 || tile_y >= nyt)
        return EXR_ERROR_INVALID_ARGUMENT;
    tsx = (int)h->tile_x_size;
    tsy = (int)h->tile_y_size;
    x0l = tile_x * tsx;
    y0l = tile_y * tsy;
    tw = (tsx < lw - x0l) ? tsx : (lw - x0l);
    th = (tsy < lh - y0l) ? tsy : (lh - y0l);
    abs_x0 = h->data_window.min_x + x0l;
    abs_y0 = h->data_window.min_y + y0l;

    rc = validate_flat_buffers(h, channel_data, channel_count, wr_image_limit(w), abs_x0, abs_y0,
                               tw, th);
    if (!EXR_OK(rc)) return rc;

    rc = exr_sc_block_size(h, abs_x0, abs_y0,
                                     tw, th, &blk_size);
    if (!EXR_OK(rc)) return rc;
    block = exr_safec_malloc_u8(a, blk_size ? blk_size : 1);
    if (!block) return EXR_ERROR_OUT_OF_MEMORY;
    gather_block_local(h, wr_st_order(wr_st(w, part), exr_sc_num_channels(h)),
                       exr_sc_num_channels(h), channel_data, channel_count,
                       abs_x0, abs_y0, tw, th, block,
                       blk_size);
    __unsafe { /* the sorted list is an _Unchecked field */
        wr_cx_init(&cx, a, w->context, w->scomp, wr_st(w, part)->sorted,
                   h->num_channels, abs_x0, abs_y0, tw, th);
    }
    wr_cx_options(&cx, h);
    rc = wr_compress(&cx, block, blk_size, &pl);
    exr_safec_free(a, block);
    if (!EXR_OK(rc)) return rc;
    rc = stream_emit_flat(w, part, ci, 1, tile_x, tile_y, level_x, level_y, 0,
                          &pl);
    if (rc == EXR_SUCCESS) wr_swritten(w, part)[ci] = 1;
    wr_blob_free(&w->alloc, &pl); /* w changed under stream_emit_flat */
    return rc;
}

/* Track the running max sample count for the deep header backpatch. */
static void stream_track_max(exr_writer *w, int part,
                                      const int32_t *__counted_by(n) counts,
                                      size_t n) {
    wr_part_state *st = wr_st(w, part);
    size_t i;
    for (i = 0; i < n; ++i)
        if (counts[i] > st->max) st->max = counts[i];
}

/* Emit one deep chunk (scanline or tile). */
static exr_result stream_emit_deep(exr_writer *w, int part, uint32_t ci,
                                   int tiled, int tx, int ty, int lx, int ly,
                                   int y0, const wr_blob *poff,
                                   const wr_blob *psamp, uint64_t usamp) {
    uint8_t hdr[44];
    size_t hl = 0;
    exr_result rc;
    wr_soff(w, part)[ci] = w->pos;
    if (w->smultipart) { exr_wr_i32(hdr + hl, part); hl += 4; }
    if (tiled) {
        exr_wr_i32(hdr + hl, tx); hl += 4;
        exr_wr_i32(hdr + hl, ty); hl += 4;
        exr_wr_i32(hdr + hl, lx); hl += 4;
        exr_wr_i32(hdr + hl, ly); hl += 4;
    } else {
        exr_wr_i32(hdr + hl, y0); hl += 4;
    }
    exr_wr_u64(hdr + hl, (uint64_t)poff->size); hl += 8;
    exr_wr_u64(hdr + hl, (uint64_t)psamp->size); hl += 8;
    exr_wr_u64(hdr + hl, usamp); hl += 8;
    rc = sink_write(w, hdr, hl);
    if (!EXR_OK(rc)) return rc;
    /* the blobs own their payloads (_Unchecked fields, sizes beside them) */
    __unsafe { rc = sink_write(w, wr_cbytes(poff->data, poff->size), poff->size); }
    if (!EXR_OK(rc)) return rc;
    __unsafe { return sink_write(w, wr_cbytes(psamp->data, psamp->size), psamp->size); }
}

exr_result exr_writer_write_deep_scanline_block(exr_writer *w, int32_t part,
                                                int32_t y0, const int32_t *counts,
                                                size_t counts_capacity,
                                                const exr_const_buffer *chan_samp,
                                                size_t channel_count) {
    const exr_part *pt;
    const exr_header *h;
    const exr_allocator *a;
    int ymin, ymax, lpb, nlines;
    uint32_t ci;
    exr_part blk;
    uint64_t *_Owned _Nullable __bidi_indexable prefix = NULL;
    wr_blob poff = {0}, psamp = {0};
    exr_out_buf ob = {0}, sb = {0};
    uint64_t uoff = 0, usamp = 0;
    uint64_t total_samples = 0;
    size_t npix_cv = 0;
    const int32_t *__counted_by(npix_cv) cv;
    wr_deep_arr planes = {NULL};
    exr_result rc;

    if (!w || !counts || !chan_samp || !w->streaming)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (w->stream_error != EXR_SUCCESS) return w->stream_error;
    if (part < 0 || part >= w->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    pt = wr_part(w, part);
    h = &pt->header;
    a = &w->alloc;
    if (h->tiled || !header_is_deep(h)) return EXR_ERROR_INVALID_ARGUMENT;
    ymin = h->data_window.min_y;
    ymax = h->data_window.max_y;
    lpb = exr_lines_per_block(w->scomp);
    if (y0 < ymin || y0 > ymax || ((y0 - ymin) % lpb) != 0)
        return EXR_ERROR_INVALID_ARGUMENT;
    ci = (uint32_t)((y0 - ymin) / lpb);
    if (ci >= wr_st(w, part)->chunks) return EXR_ERROR_INVALID_ARGUMENT;
    if (wr_swritten(w, part)[ci]) return EXR_ERROR_INVALID_ARGUMENT;
    nlines = lpb;
    if (nlines > ymax - y0 + 1) nlines = ymax - y0 + 1;

    {
        size_t npix;
        if (exr_sc_mul_ovf((size_t)pt->width, (size_t)nlines, &npix))
            return EXR_ERROR_LIMIT_EXCEEDED;
        rc = validate_deep_buffers(h, counts, npix, counts_capacity, chan_samp,
                                   channel_count, wr_image_limit(w), &total_samples);
        if (!EXR_OK(rc)) return rc;
        rc = wr_deep_planes(a, chan_samp, channel_count, &planes);
        if (!EXR_OK(rc)) return rc;
        cv = wr_ccounts(counts, npix);
        npix_cv = npix;
        (void)npix_cv; /* count for cv's span under Safe C */
    }

    /* a block-local deep part: full-width counts/samples for these scanlines */
    /* shallow; channels shared, not owned */
    wr_deep_blk(&blk, h, pt->width, nlines, &planes, counts, total_samples);
    blk.header.data_window.min_y = 0; /* so encode's row = y0-ymin maps block-local */

    {
        size_t npix, i;
        uint64_t acc = 0;
        size_t pbytes;
        if (exr_sc_mul_ovf((size_t)pt->width, (size_t)nlines, &npix)) {
            wr_free_planes(a, &planes); return EXR_ERROR_LIMIT_EXCEEDED;
        }
        if (exr_sc_mul_ovf(npix ? npix : 1, sizeof(uint64_t), &pbytes)) {
            wr_free_planes(a, &planes); return EXR_ERROR_LIMIT_EXCEEDED;
        }
        prefix = wr_u64_calloc(a, npix);
        if (!prefix) { wr_free_planes(a, &planes); return EXR_ERROR_OUT_OF_MEMORY; }
        for (i = 0; i < npix; ++i) {
            prefix[i] = acc;
            if (UINT64_MAX - acc < (uint64_t)cv[i]) {
                exr_safec_free(a, prefix); wr_free_planes(a, &planes);
                return EXR_ERROR_LIMIT_EXCEEDED;
            }
            acc += (uint64_t)cv[i];
        }
    }
    rc = exr_deep_encode_block_ob(a, w->scomp, &blk, prefix, 0, nlines, &ob,
                                  &uoff, &sb, &usamp);
    wr_take(&poff, &ob);
    wr_take(&psamp, &sb);
    exr_safec_free(a, prefix);
    wr_free_planes(a, &planes);
    if (!EXR_OK(rc)) { wr_blob_free(a, &poff); wr_blob_free(a, &psamp); return rc; }
    stream_track_max(w, part, cv, (size_t)pt->width * nlines);
    rc = stream_emit_deep(w, part, ci, 0, 0, 0, 0, 0, y0, &poff, &psamp,
                          usamp);
    if (rc == EXR_SUCCESS) wr_swritten(w, part)[ci] = 1;
    a = &w->alloc; /* stream_* took w: re-derive the borrow */
    wr_blob_free(a, &poff);
    wr_blob_free(a, &psamp);
    return rc;
}

exr_result exr_writer_write_deep_tile(exr_writer *w, int32_t part, int32_t tile_x,
                                      int32_t tile_y, int32_t level_x,
                                      int32_t level_y, const int32_t *counts,
                                      size_t counts_capacity,
                                      const exr_const_buffer *chan_samp,
                                      size_t channel_count) {
    const exr_part *pt;
    const exr_header *h;
    const exr_allocator *a;
    int lw, lh, nxt, nyt, tsx, tsy, x0l, y0l, tw, th;
    uint32_t ci;
    exr_part blk;
    uint64_t *_Owned _Nullable __bidi_indexable prefix = NULL;
    wr_blob poff = {0}, psamp = {0};
    exr_out_buf ob = {0}, sb = {0};
    uint64_t uoff = 0, usamp = 0;
    uint64_t total_samples = 0;
    size_t npix_cv = 0;
    const int32_t *__counted_by(npix_cv) cv;
    wr_deep_arr planes = {NULL};
    exr_result rc;

    if (!w || !counts || !chan_samp || !w->streaming)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (w->stream_error != EXR_SUCCESS) return w->stream_error;
    if (part < 0 || part >= w->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    pt = wr_part(w, part);
    h = &pt->header;
    a = &w->alloc;
    if (!h->tiled || !header_is_deep(h)) return EXR_ERROR_INVALID_ARGUMENT;
    rc = w_tile_index(h, pt->width, pt->height, tile_x, tile_y, level_x, level_y,
                      &ci);
    if (!EXR_OK(rc)) return rc;
    if (ci >= wr_st(w, part)->chunks) return EXR_ERROR_INVALID_ARGUMENT;
    if (wr_swritten(w, part)[ci]) return EXR_ERROR_INVALID_ARGUMENT;
    rc = w_level_dims(h, pt->width, pt->height, level_x, level_y,
                      &lw, &lh, &nxt, &nyt);
    if (!EXR_OK(rc)) return rc;
    if (tile_x < 0 || tile_x >= nxt || tile_y < 0 || tile_y >= nyt)
        return EXR_ERROR_INVALID_ARGUMENT;
    tsx = (int)h->tile_x_size;
    tsy = (int)h->tile_y_size;
    x0l = tile_x * tsx;
    y0l = tile_y * tsy;
    tw = (tsx < lw - x0l) ? tsx : (lw - x0l);
    th = (tsy < lh - y0l) ? tsy : (lh - y0l);

    {
        size_t npix;
        if (exr_sc_mul_ovf((size_t)tw, (size_t)th, &npix))
            return EXR_ERROR_LIMIT_EXCEEDED;
        rc = validate_deep_buffers(h, counts, npix, counts_capacity, chan_samp,
                                   channel_count, wr_image_limit(w), &total_samples);
        if (!EXR_OK(rc)) return rc;
        rc = wr_deep_planes(a, chan_samp, channel_count, &planes);
        if (!EXR_OK(rc)) return rc;
        cv = wr_ccounts(counts, npix);
        npix_cv = npix;
        (void)npix_cv; /* count for cv's span under Safe C */
    }

    wr_deep_blk(&blk, h, tw, th, &planes, counts, total_samples);

    {
        size_t npix, i;
        uint64_t acc = 0;
        size_t pbytes;
        if (exr_sc_mul_ovf((size_t)tw, (size_t)th, &npix)) {
            wr_free_planes(a, &planes); return EXR_ERROR_LIMIT_EXCEEDED;
        }
        if (exr_sc_mul_ovf(npix ? npix : 1, sizeof(uint64_t), &pbytes)) {
            wr_free_planes(a, &planes); return EXR_ERROR_LIMIT_EXCEEDED;
        }
        prefix = wr_u64_calloc(a, npix);
        if (!prefix) { wr_free_planes(a, &planes); return EXR_ERROR_OUT_OF_MEMORY; }
        for (i = 0; i < npix; ++i) {
            prefix[i] = acc;
            if (UINT64_MAX - acc < (uint64_t)cv[i]) {
                exr_safec_free(a, prefix); wr_free_planes(a, &planes);
                return EXR_ERROR_LIMIT_EXCEEDED;
            }
            acc += (uint64_t)cv[i];
        }
    }
    rc = exr_deep_encode_tile_ob(a, w->scomp, &blk, prefix, 0, 0, tw, th, &ob,
                                 &uoff, &sb, &usamp);
    wr_take(&poff, &ob);
    wr_take(&psamp, &sb);
    exr_safec_free(a, prefix);
    wr_free_planes(a, &planes);
    if (!EXR_OK(rc)) { wr_blob_free(a, &poff); wr_blob_free(a, &psamp); return rc; }
    stream_track_max(w, part, cv, (size_t)tw * th);
    rc = stream_emit_deep(w, part, ci, 1, tile_x, tile_y, level_x, level_y, 0,
                          &poff, &psamp, usamp);
    if (rc == EXR_SUCCESS) wr_swritten(w, part)[ci] = 1;
    a = &w->alloc; /* stream_* took w: re-derive the borrow */
    wr_blob_free(a, &poff);
    wr_blob_free(a, &psamp);
    return rc;
}

exr_result exr_writer_end_stream(exr_writer *w) {
    int p;
    exr_result rc = EXR_SUCCESS;
    if (!w || !w->streaming) return EXR_ERROR_INVALID_ARGUMENT;
    if (w->stream_error != EXR_SUCCESS) rc = w->stream_error;
    if (wr_file_limit(w) && w->pos > wr_file_limit(w)) rc = EXR_ERROR_LIMIT_EXCEEDED;
    for (p = 0; p < w->num_parts && rc == EXR_SUCCESS; ++p) {
        uint32_t k;
        for (k = 0; k < wr_st(w, p)->chunks; ++k)
            if (!wr_swritten(w, p)[k]) { rc = EXR_ERROR_INVALID_ARGUMENT; break; }
    }

    /* backpatch offset tables */
    for (p = 0; p < w->num_parts && EXR_OK(rc); ++p) {
        size_t need = (size_t)wr_st(w, p)->chunks * 8, k;
        uint8_t *_Owned _Nullable buf;
        if (need == 0) continue;
        buf = exr_safec_malloc_u8(&w->alloc, need);
        if (!buf) { rc = EXR_ERROR_OUT_OF_MEMORY; break; }
        for (k = 0; k < wr_st(w, p)->chunks; ++k)
            exr_wr_u64(buf + k * 8, wr_soff(w, p)[k]);
        rc = wr_sink_seek(w, wr_st(w, p)->off_pos);
        if (rc == EXR_SUCCESS) rc = wr_sink_write_raw(w, buf, need);
        if (rc == EXR_WOULD_BLOCK) rc = EXR_ERROR_IO;
        exr_safec_free(&w->alloc, buf);
    }

    /* backpatch deep maxSamplesPerPixel */
    for (p = 0; p < w->num_parts && EXR_OK(rc); ++p) {
        uint8_t t[4];
        if (!wr_st(w, p)->max_pos) continue;
        exr_wr_i32(t, wr_st(w, p)->max);
        rc = wr_sink_seek(w, wr_st(w, p)->max_pos);
        if (rc == EXR_SUCCESS) rc = wr_sink_write_raw(w, t, 4);
        if (rc == EXR_WOULD_BLOCK) rc = EXR_ERROR_IO;
    }

    {
        exr_result close_rc = stream_free_state(w);
        if (rc == EXR_SUCCESS && close_rc != EXR_SUCCESS) rc = close_rc;
    }
    return rc;
}
