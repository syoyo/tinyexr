/*
 * TinyEXR - core: allocator helpers, image lifetime, high-level load/save glue.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_reader_decls.h"
#include "exr_contracts.h"
#include <limits.h>
#define EXR_SC_CORE_TU 1 /* this TU defines exr_part_free / exr_default_allocator */
#include "exr_safec_part.h"

#ifndef EXR_FREESTANDING
#include <stdlib.h> /* malloc/free for the default allocator only */
#endif

/* ============================================================================
 * Result strings
 * ========================================================================== */

const char *exr_result_string(exr_result r) {
    switch (r) {
    case EXR_SUCCESS: return "success";
    case EXR_WOULD_BLOCK: return "would block (streaming)";
    case EXR_ERROR_INVALID_ARGUMENT: return "invalid argument";
    case EXR_ERROR_INVALID_FILE: return "invalid or unsupported EXR file";
    case EXR_ERROR_UNSUPPORTED: return "unsupported feature";
    case EXR_ERROR_OUT_OF_MEMORY: return "out of memory";
    case EXR_ERROR_IO: return "I/O error";
    case EXR_ERROR_CORRUPT: return "corrupt or malformed data";
    case EXR_ERROR_LIMIT_EXCEEDED: return "configured resource limit exceeded";
    }
    return "unknown error";
}

/* ============================================================================
 * Allocator
 * ========================================================================== */

#include "exr_core_trust.h"

#ifndef EXR_FREESTANDING
static const exr_allocator g_default_allocator = {NULL, default_alloc,
                                                  default_free};

const exr_allocator *_Static _Nullable exr_default_allocator(void) { return &g_default_allocator; }
#else
/* Freestanding: no libc allocator. Callers MUST supply an exr_allocator;
 * passing NULL degrades to a clean out-of-memory failure (see exr_malloc). */
const exr_allocator *_Static _Nullable exr_default_allocator(void) { return NULL; }
#endif


/* Safe C trust base: these primitives implement ownership over the void *
 * allocator interface and the legacy (pointer-array) image structs, so they
 * are marked __unsafe and audited by hand; callers see their contracts. */
/* Audited views: each forge's length is the allocation size the caller
 * established (attribute size, checked plane size, part/channel count). */
static uint8_t *__counted_by(n) core_bytes(void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, p, n); }
}
static const uint8_t *__counted_by(n) core_cbytes(const void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, p, n); }
}
static const uint8_t *__counted_by(n) core_str_bytes(const char *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, s, n); }
}
static exr_attr *__counted_by(n) core_items(const exr_attr_list *l, size_t n) {
    return exr_sc_attr_items(l, n);
}
static exr_part *__counted_by(n) core_parts(exr_image *img, size_t n) {
    return exr_sc_image_parts_span(img, n);
}
/* Pointer-array view of a legacy void ** field (a T ** return is rejected,
 * so this is a macro over an audited forge). */
#define core_ptrs(pp, n) \
    __unsafe_forge_bidi_indexable(void **, (pp), (n) * sizeof(void *))
/* Attribute name/type fields are NUL-terminated by construction (strdup /
 * reader parse); a and s are taken as raw pointers and re-typed as strings. */
static const uint8_t *__counted_by(n) core_attr_bytes(const exr_attribute *a, size_t n) {
    return exr_sc_attribute_bytes(a, n);
}
static uint32_t core_rd_u32(const uint8_t *__counted_by(4) p) { return exr_rd_u32(p); }
/* The preview view borrows the attribute's bytes (documented: valid while
 * the header is unchanged). */
static void core_preview_view(exr_preview_image *out, const uint8_t *px) {
    exr_sc_preview_set_pixels(out, px);
}
static int core_attr_is(const exr_attribute *a, const char *__null_terminated type) {
    return exr_sc_attribute_type_eq(a, type);
}
static size_t core_strlen(const char *__null_terminated s) {
    return exr_strlen(s);
}
static exr_int_part *__counted_by(n) core_rparts(const exr_reader *r, size_t n) {
    return exr_sc_reader_parts(r, n);
}

size_t exr_strlen(const char *__null_terminated _Noescape s) {
    size_t n = 0;
    const char *__unsafe_indexable p = (const char *__unsafe_indexable)s;
    if (!s) return 0;
    __unsafe {
        while (p[n]) ++n;
    }
    return n;
}

int exr_strcmp(const char *__null_terminated _Noescape a, const char *__null_terminated _Noescape b) {
    const char *__unsafe_indexable x = (const char *__unsafe_indexable)a;
    const char *__unsafe_indexable y = (const char *__unsafe_indexable)b;
    size_t i = 0;
    if (!a) return b ? -1 : 0;
    if (!b) return 1;
    __unsafe {
        while (x[i] && x[i] == y[i]) ++i;
        return (int)(unsigned char)x[i] - (int)(unsigned char)y[i];
    }
}

int exr_streq_counted(const char *__counted_by(n) s, size_t n,
                      const char *__null_terminated lit) {
    const char *__unsafe_indexable y = (const char *__unsafe_indexable)lit;
    size_t i = 0;
    if (!lit) return 0;
    __unsafe {
        while (i < n && y[i]) {
            if (s[i] != y[i]) return 0;
            ++i;
        }
        return i == n && y[i] == '\0';
    }
}


/* Zeroing a large block is mostly page faults: spread it over the workers. */




/* ============================================================================
 * Compression block geometry
 * ========================================================================== */

int exr_lines_per_block(exr_compression c) {
    switch (c) {
    case EXR_COMPRESSION_NONE:
    case EXR_COMPRESSION_RLE:
    case EXR_COMPRESSION_ZIPS: return 1;
    case EXR_COMPRESSION_ZIP:
    case EXR_COMPRESSION_PXR24: return 16;
    case EXR_COMPRESSION_PIZ:
    case EXR_COMPRESSION_B44:
    case EXR_COMPRESSION_B44A:
    case EXR_COMPRESSION_HTJ2K32:
    case EXR_COMPRESSION_ZSTD_LEGACY: return 32;
    case EXR_COMPRESSION_ZSTD: return 1;
    case EXR_COMPRESSION_JXL: return 256;
    case EXR_COMPRESSION_DWAA: return 32;
    case EXR_COMPRESSION_HTJ2K256:
    case EXR_COMPRESSION_DWAB: return 256;
    }
    return 1;
}

exr_result exr_block_uncompressed_size(const exr_channel *__counted_by(num_channels) channels,
                                       int32_t num_channels, int32_t x,
                                       int32_t y, int32_t width,
                                       int32_t num_lines, size_t *out_size) {
    size_t total = 0;
    int32_t line, c;
    if (width <= 0 || num_lines <= 0) {
        *out_size = 0;
        return EXR_SUCCESS;
    }
    if (!exr_valid_span(x, width) || !exr_valid_span(y, num_lines))
        return EXR_ERROR_CORRUPT;
    for (line = 0; line < num_lines; ++line) {
        int32_t yy = y + line;
        for (c = 0; c < num_channels; ++c) {
            const exr_channel *ch = &channels[c];
            int32_t ys = ch->y_sampling;
            int32_t xs = ch->x_sampling;
            int nx;
            size_t row;
            if (xs <= 0 || ys <= 0) return EXR_ERROR_CORRUPT;
            if ((yy % ys) != 0) continue;
            nx = exr_num_samples(x, (int64_t)x + width - 1, xs);
            if (nx < 0) nx = 0;
            if (exr_sc_mul_ovf((size_t)nx, exr_pixel_size(ch->pixel_type), &row))
                return EXR_ERROR_CORRUPT;
            if (exr_sc_add_ovf(total, row, &total)) return EXR_ERROR_CORRUPT;
        }
    }
    *out_size = total;
    return EXR_SUCCESS;
}

/* ============================================================================
 * Attribute list / header lifetime
 * ========================================================================== */

const exr_attr *_Nullable exr_attr_find(const exr_attr_list *_Nullable list,
                                       const char *name) {
    uint32_t i, n;
    exr_attr *items;
    if (!list) return NULL;
    n = exr_sc_attr_list_count_v(list);
    items = core_items(list, n);
    for (i = 0; i < n; ++i) {
        if (exr_sc_attr_name_eq(&items[i], name)) return &items[i];
    }
    return NULL;
}

void exr_attr_list_free(const exr_allocator *a, exr_attr_list *_Owned _Nullable list) {
    uint32_t i, n;
    exr_attr *items;
    if (!list) return;
    n = exr_sc_attr_list_count_v(list);
    items = core_items(list, n);
    for (i = 0; i < n; ++i) {
        exr_sc_free_void(a, __null_terminated_to_indexable(exr_sc_attr_name_ptr(&items[i])));
        exr_sc_free_void(a, __null_terminated_to_indexable(exr_sc_attr_type_ptr_mut(&items[i])));
        exr_sc_free_void(a, exr_sc_attr_data_ptr_mut(&items[i]));
    }
    exr_sc_attr_items_free(a, list);
    exr_sc_free_attr_list_owned(a, _Take(list));
}

static exr_attr_list *_Owned _Nullable attr_list_copy(const exr_allocator *a,
                                     const exr_attr_list *src) {
    exr_attr_list *_Owned _Nullable dst;
    uint32_t i, n;
    exr_attr *_Owned _Nullable items = NULL;
    const exr_attr *sitems;
    int failed = 0;
    if (!src) return NULL;
    n = exr_sc_attr_list_count_v(src);
    dst = exr_sc_alloc_attr_list(a);
    if (!dst) return NULL;
    items = exr_sc_alloc_attrs(a, n ? n : 1);
    if (!items) {
        exr_sc_free_attr_list_owned(a, _Take(dst));
        return NULL;
    }
    exr_sc_attr_list_set_items(dst, _Take(items), n ? n : 1);
    exr_sc_attr_list_set_capacity(dst, n);
    sitems = core_items(src, n);
    {
        exr_attr *ditems = core_items(dst, n);
        for (i = 0; i < n; ++i) {
            const exr_attr *s = &sitems[i];
            exr_attr *d = &ditems[i];
            uint8_t *_Owned _Nullable nm = exr_sc_dup_str(a, exr_sc_attr_name_nt(s));
            uint8_t *_Owned _Nullable tn = exr_sc_dup_str(a, exr_sc_attr_type_nt(s));
            uint32_t sz = exr_sc_attr_size_v(s);
            uint8_t *_Owned _Nullable dd = exr_safec_malloc_u8(a, sz ? sz : 1);
            if (!nm || !tn || !dd) {
                exr_safec_free(a, _Take(nm));
                exr_safec_free(a, _Take(tn));
                exr_safec_free(a, _Take(dd));
                failed = 1;
                break;
            }
            exr_sc_attr_store_slot(d, _Take(nm), _Take(tn), _Take(dd), sz);
            if (sz) {
                uint8_t *ddp = exr_sc_attr_data_ptr_mut(d);
                const uint8_t *sdp = exr_sc_attr_data_c(s);
                if (!ddp || !sdp) { failed = 1; break; }
                memcpy(core_bytes(ddp, sz), core_cbytes(sdp, sz), sz);
            }
        }
    }
    if (failed) {
        exr_sc_attr_list_abort(a, _Take(dst), i);
        return NULL;
    }
    exr_sc_attr_list_set_count(dst, n);
    return dst;
}

exr_result exr_header_copy(const exr_allocator *a, exr_header *dst,
                           const exr_header *src) {
    size_t nch = src->num_channels > 0 ? (size_t)src->num_channels : 0;
    const exr_channel *__counted_by(nch) sch;
    exr_channel *_Owned _Nullable chans = NULL;
    {
        size_t nch_tmp = nch;
        sch = exr_sc_header_channels_span(src, nch);
        nch = nch_tmp;
    }
    if (nch && sch) {
        size_t cb = nch * sizeof(exr_channel);
        chans = exr_sc_alloc_channels(a, nch);
        if (!chans) return EXR_ERROR_OUT_OF_MEMORY;
        memcpy(exr_sc_chan_bytes(chans, nch), exr_sc_chan_bytes_c(sch, nch), cb);
    }
    exr_sc_header_shallow_copy(dst, src);
    exr_sc_header_set_channels(dst, _Take(chans));
    exr_sc_header_set_attrs(dst, NULL);
    if (exr_sc_header_attrs_ptr(src)) {
        exr_attr_list *_Owned _Nullable copy = attr_list_copy(a, exr_sc_header_attrs_ptr(src));
        if (!copy) {
            exr_sc_free_channels_ptr(a, exr_sc_header_channels_ptr(dst));
            exr_sc_header_set_channels(dst, NULL);
            return EXR_ERROR_OUT_OF_MEMORY;
        }
        exr_sc_header_set_attrs(dst, _Take(copy));
    }
    return EXR_SUCCESS;
}

void exr_header_free(const exr_allocator *a, exr_header *hdr) {
    exr_attr_list *attrs;
    if (!hdr) return;
    exr_sc_free_channels_ptr(a, exr_sc_header_channels_ptr(hdr));
    exr_sc_header_set_channels(hdr, NULL);
    attrs = exr_sc_header_attrs_ptr(hdr);
    if (attrs) {
        exr_sc_free_attr_list_full(a, exr_sc_header_take_attrs(hdr));
    }
}

static size_t exr_bounded_strlen(const char *_Nullable s, size_t cap) {
    size_t n = 0;
    if (!s) return cap;
    while (n < cap && *s) { ++s; ++n; }
    return n;
}

/* Length of a fixed EXR_MAX_NAME name field (cap if unterminated). */
static size_t name_field_len(const char *__counted_by(cap) s, size_t cap) {
    size_t n = 0;
    while (n < cap && s[n]) ++n;
    return n;
}

static int exr_finite_f32(float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    return (u & UINT32_C(0x7f800000)) != UINT32_C(0x7f800000);
}

/* Attribute-list consistency (pointer fields of the legacy list). */
static exr_result validate_attrs(const exr_header *h, int *requires_long) {
    uint32_t k, n;
    const exr_attr_list *list = exr_sc_header_attrs_ptr(h);
    const exr_attr *items;
    if (!list) return EXR_SUCCESS;
    n = exr_sc_attr_list_count_v(list);
    if (!exr_sc_attr_has_items(list) || n > exr_sc_attr_list_capacity_v(list))
        return EXR_ERROR_CORRUPT;
    items = core_items(list, n);
    for (k = 0; k < n; ++k) {
        const exr_attr *at = &items[k];
        size_t nn, tn;
        if (!exr_sc_attr_name_ptr(at) || !exr_sc_attr_type_ptr_mut(at) ||
            (!exr_sc_attr_data_c(at) && exr_sc_attr_size_v(at)))
            return EXR_ERROR_CORRUPT;
        nn = core_strlen(exr_sc_attr_name_ptr(at));
        tn = core_strlen(exr_sc_attr_type_ptr_mut(at));
        if (nn > 31 || tn > 31) *requires_long = 1;
    }
    return EXR_SUCCESS;
}

exr_result exr_header_validate(const exr_header *h, int enforce_short_names,
                               int32_t *_Nullable out_width, int32_t *_Nullable out_height,
                               int *_Nullable out_requires_long_names) {
    int64_t w, height;
    int requires_long = 0;
    int32_t i;
    if (!h || h->num_channels <= 0 || h->num_channels > EXR_MAX_CHANNELS ||
        !exr_sc_has_channels(h))
        return EXR_ERROR_CORRUPT;
    if (h->part_type < EXR_PART_SCANLINE || h->part_type > EXR_PART_DEEP_TILED ||
        !exr_compression_known((int)h->compression) ||
        h->line_order < EXR_LINEORDER_INCREASING_Y ||
        h->line_order > EXR_LINEORDER_RANDOM_Y)
        return EXR_ERROR_CORRUPT;
    w = (int64_t)h->data_window.max_x - h->data_window.min_x + 1;
    height = (int64_t)h->data_window.max_y - h->data_window.min_y + 1;
    if (w <= 0 || height <= 0 || w > EXR_MAX_DIMENSION ||
        height > EXR_MAX_DIMENSION ||
        h->display_window.max_x < h->display_window.min_x ||
        h->display_window.max_y < h->display_window.min_y)
        return EXR_ERROR_CORRUPT;
    if (!exr_finite_f32(h->pixel_aspect_ratio) ||
        !exr_finite_f32(h->screen_window_center_x) ||
        !exr_finite_f32(h->screen_window_center_y) ||
        !exr_finite_f32(h->screen_window_width) ||
        h->pixel_aspect_ratio <= 0.0f || h->screen_window_width < 0.0f)
        return EXR_ERROR_CORRUPT;
    if (h->has_chromaticities) {
        for (i = 0; i < 8; ++i)
            if (!exr_finite_f32(h->chromaticities[i]))
                return EXR_ERROR_CORRUPT;
    }
    if (!!h->tiled != (h->part_type == EXR_PART_TILED ||
                       h->part_type == EXR_PART_DEEP_TILED))
        return EXR_ERROR_CORRUPT;
    if (h->tiled &&
        (h->tile_x_size == 0 || h->tile_y_size == 0 ||
         h->tile_x_size > EXR_MAX_DIMENSION || h->tile_y_size > EXR_MAX_DIMENSION ||
         h->level_mode < EXR_TILE_ONE_LEVEL ||
         h->level_mode > EXR_TILE_RIPMAP_LEVELS ||
         h->rounding_mode < EXR_TILE_ROUND_DOWN ||
         h->rounding_mode > EXR_TILE_ROUND_UP))
        return EXR_ERROR_CORRUPT;
    const exr_channel *chs = exr_sc_channels(h, exr_sc_num_channels(h));
    for (i = 0; i < h->num_channels; ++i) {
        const exr_channel *ch = &chs[i];
        size_t n = name_field_len(ch->name, EXR_MAX_NAME);
        if (n == 0 || n >= EXR_MAX_NAME ||
            ch->pixel_type < EXR_PIXEL_UINT || ch->pixel_type > EXR_PIXEL_FLOAT ||
            ch->x_sampling <= 0 || ch->y_sampling <= 0 || ch->p_linear > 1)
            return EXR_ERROR_CORRUPT;
        if (h->tiled && (ch->x_sampling != 1 || ch->y_sampling != 1))
            return EXR_ERROR_CORRUPT;
        if (n > 31) requires_long = 1;
    }
    {
        size_t n = name_field_len(h->name, EXR_MAX_NAME);
        if (n >= EXR_MAX_NAME) return EXR_ERROR_CORRUPT;
        if (n > 31) requires_long = 1;
    }
    if (validate_attrs(h, &requires_long) != EXR_SUCCESS) return EXR_ERROR_CORRUPT;
    if (enforce_short_names && requires_long) return EXR_ERROR_CORRUPT;
    if (out_width) *out_width = (int32_t)w;
    if (out_height) *out_height = (int32_t)height;
    if (out_requires_long_names) *out_requires_long_names = requires_long;
    return EXR_SUCCESS;
}

exr_result exr_header_crop(const exr_allocator *a, exr_header *h, exr_box2i crop) {
    uint8_t bytes[16];
    exr_result rc;
    if (exr_sc_header_has_attrs(h)) {
        exr_wr_i32(bytes, crop.min_x); exr_wr_i32(bytes + 4, crop.min_y);
        exr_wr_i32(bytes + 8, crop.max_x); exr_wr_i32(bytes + 12, crop.max_y);
        rc = exr_header_set_attribute(a, h, "dataWindow", "box2i", bytes, sizeof(bytes));
        if (rc != EXR_SUCCESS) return rc;
    }
    exr_sc_header_set_data_window(h, &crop);
    return EXR_SUCCESS;
}

/* ============================================================================
 * Public custom-attribute access
 * ========================================================================== */

static void attr_view(const exr_attr *a, exr_attribute *out) {
    exr_sc_attr_to_view(a, out);
}

int32_t exr_header_num_attributes(const exr_header *hdr) {
    const exr_attr_list *list;
    if (!hdr) return 0;
    list = exr_sc_header_attrs_ptr(hdr);
    if (!list) return 0;
    return (int32_t)exr_sc_attr_list_count_v(list);
}

exr_result exr_header_get_attribute(const exr_header *hdr, int32_t index,
                                    exr_attribute *out) {
    const exr_attr_list *list;
    if (!hdr || !out) return EXR_ERROR_INVALID_ARGUMENT;
    list = exr_sc_header_attrs_ptr(hdr);
    if (!list) return EXR_ERROR_INVALID_ARGUMENT;
    if (index < 0 || (uint32_t)index >= exr_sc_attr_list_count_v(list))
        return EXR_ERROR_INVALID_ARGUMENT;
    attr_view(&core_items(list, exr_sc_attr_list_count_v(list))[index], out);
    return EXR_SUCCESS;
}

exr_result exr_header_find_attribute(const exr_header *hdr, const char *name,
                                     exr_attribute *out) {
    const exr_attr *a;
    if (!hdr || !name || !out) return EXR_ERROR_INVALID_ARGUMENT;
    a = exr_sc_find_attr(hdr, name);
    if (!a) return EXR_ERROR_INVALID_ARGUMENT;
    attr_view(a, out);
    return EXR_SUCCESS;
}

exr_result exr_header_get_string_attribute(const exr_header *hdr,
                                            const char *name,
                                            char *_Nullable __counted_by_or_null(buf_size) buf,
                                            size_t buf_size, size_t *_Nullable out_len) {
    const exr_attr *a;
    uint32_t sz;
    if (!hdr || !name) return EXR_ERROR_INVALID_ARGUMENT;
    a = exr_sc_find_attr(hdr, name);
    if (!a) return EXR_ERROR_INVALID_ARGUMENT;
    sz = exr_sc_attr_size_v(a);
    if (out_len) *out_len = sz;
    if (buf && buf_size > 0) {
        size_t n = (sz < buf_size - 1) ? sz : buf_size - 1;
        if (n) {
            const uint8_t *sp = exr_sc_attr_data_c(a);
            if (sp) memcpy(buf, core_cbytes(sp, sz), n);
        }
        buf[n] = '\0';
    }
    return EXR_SUCCESS;
}

exr_result exr_header_set_attribute(const exr_allocator *_Nullable alloc, exr_header *hdr,
                                     const char *name, const char *type_name,
                                     const void *data, uint32_t size) {
    const exr_allocator *a = alloc ? alloc : exr_default_allocator();
    exr_attr_list *list;
    uint32_t i, n;
    size_t nn, tn;
    exr_attr *items;
    if (!a || !hdr || !name || !type_name || (size && !data))
        return EXR_ERROR_INVALID_ARGUMENT;
    if (!exr_allocator_valid(a)) return EXR_ERROR_INVALID_ARGUMENT;
    nn = exr_bounded_strlen(name, EXR_MAX_NAME);
    tn = exr_bounded_strlen(type_name, EXR_MAX_NAME);
    if (nn == 0 || nn >= EXR_MAX_NAME || tn == 0 || tn >= EXR_MAX_NAME)
        return EXR_ERROR_INVALID_ARGUMENT;

    list = exr_sc_header_attrs_ptr(hdr);
    if (!list) {
        exr_attr_list *_Owned _Nullable nl = exr_sc_alloc_attr_list(a);
        if (!nl) return EXR_ERROR_OUT_OF_MEMORY;
        exr_sc_header_set_attrs(hdr, _Take(nl));
        list = exr_sc_header_attrs_ptr(hdr);
        if (!list) return EXR_ERROR_OUT_OF_MEMORY;
    }

    /* Replace in place if an attribute of this name already exists. */
    n = exr_sc_attr_list_count_v(list);
    items = core_items(list, n);
    for (i = 0; i < n; ++i) {
        if (exr_sc_attr_name_eq(&items[i], name)) {
            uint8_t *_Owned _Nullable nt = exr_sc_dup_str(a, exr_sc_nt(type_name));
            uint8_t *_Owned _Nullable nd = exr_safec_malloc_u8(a, size ? size : 1);
            if (!nt || !nd) {
                exr_safec_free(a, nt);
                exr_safec_free(a, nd);
                return EXR_ERROR_OUT_OF_MEMORY;
            }
            memcpy(core_bytes(nt, tn + 1), core_str_bytes(type_name, tn + 1), tn + 1);
            if (size) memcpy(nd, core_cbytes(data, size), size);
            exr_sc_free_void(a, __null_terminated_to_indexable(exr_sc_attr_type_ptr_mut(&items[i])));
            exr_sc_free_void(a, exr_sc_attr_data_ptr_mut(&items[i]));
            exr_sc_attr_set_type_data(&items[i], _Take(nt), _Take(nd), size);
            return EXR_SUCCESS;
        }
    }
    return exr_attr_list_append(a, list, exr_sc_span_str_c(name, nn), nn,
                                exr_sc_span_str_c(type_name, tn), tn,
                                core_cbytes(data, size), size);
}

exr_result exr_header_set_string_attribute(const exr_allocator *_Nullable alloc,
                                           exr_header *hdr, const char *name,
                                           const char *value) {
    size_t n;
    if (!value) return EXR_ERROR_INVALID_ARGUMENT;
    n = exr_strlen(value);
    if (n > UINT32_MAX) return EXR_ERROR_INVALID_ARGUMENT;
    return exr_header_set_attribute(alloc, hdr, name, "string",
                                    core_str_bytes(value, n), (uint32_t)n);
}

exr_result exr_header_set_int_attribute(const exr_allocator *_Nullable alloc,
                                        exr_header *hdr, const char *name,
                                        int32_t value) {
    if (!name || !hdr) return EXR_ERROR_INVALID_ARGUMENT;
    return exr_header_set_attribute(alloc, hdr, name, "int", &value,
                                    sizeof(value));
}

exr_result exr_header_set_float_attribute(const exr_allocator *alloc,
                                          exr_header *hdr, const char *name,
                                          float value) {
    if (!name || !hdr) return EXR_ERROR_INVALID_ARGUMENT;
    return exr_header_set_attribute(alloc, hdr, name, "float", &value,
                                    sizeof(value));
}

exr_result exr_header_get_int_attribute(const exr_header *hdr,
                                        const char *name, int32_t *out) {
    exr_attribute a;
    if (!hdr || !name || !out) return EXR_ERROR_INVALID_ARGUMENT;
    if (!EXR_OK(exr_header_find_attribute(hdr, name, &a))) return EXR_ERROR_INVALID_ARGUMENT;
    if (!core_attr_is(&a, "int") || a.size != sizeof(int32_t))
        return EXR_ERROR_INVALID_ARGUMENT;
    memcpy(out, core_attr_bytes(&a, sizeof(int32_t)), sizeof(int32_t));
    return EXR_SUCCESS;
}

exr_result exr_header_get_float_attribute(const exr_header *hdr,
                                          const char *name, float *out) {
    exr_attribute a;
    if (!hdr || !name || !out) return EXR_ERROR_INVALID_ARGUMENT;
    if (!EXR_OK(exr_header_find_attribute(hdr, name, &a))) return EXR_ERROR_INVALID_ARGUMENT;
    if (!core_attr_is(&a, "float") || a.size != sizeof(float))
        return EXR_ERROR_INVALID_ARGUMENT;
    memcpy(out, core_attr_bytes(&a, sizeof(float)), sizeof(float));
    return EXR_SUCCESS;
}

exr_result exr_header_set_preview_image(const exr_allocator *alloc,
                                         exr_header *hdr,
                                         const exr_preview_image *preview) {
    const exr_allocator *a = alloc ? alloc : exr_default_allocator();
    uint8_t *_Owned _Nullable buf;
    size_t wh, total, pixel_bytes;
    const uint8_t *pixels;
    uint8_t *b;
    exr_result rc;
    if (!a || !hdr || !preview) return EXR_ERROR_INVALID_ARGUMENT;
    pixels = exr_sc_preview_pixels(preview);
    if (preview->width == 0 || preview->height == 0 || !pixels)
        return EXR_ERROR_INVALID_ARGUMENT;
    if ((uint64_t)preview->width * (uint64_t)preview->height > (1u << 24))
        return EXR_ERROR_INVALID_ARGUMENT;
    wh = (size_t)preview->width * (size_t)preview->height;
    pixel_bytes = wh * 4u;
    if (wh > (SIZE_MAX - 8) / 4u) return EXR_ERROR_INVALID_ARGUMENT;
    total = 8u + pixel_bytes;
    buf = exr_safec_malloc_u8(a, total);
    if (!buf) return EXR_ERROR_OUT_OF_MEMORY;
    /* XDR: little? OpenEXR writes high-byte-first for integers. */
    b = core_bytes(buf, total);
    exr_wr_u32(b, preview->width);
    exr_wr_u32(b + 4, preview->height);
    memcpy(b + 8, core_cbytes(pixels, pixel_bytes), pixel_bytes);
    rc = exr_header_set_attribute(alloc, hdr, "preview", "preview",
                                  b, (uint32_t)total);
    exr_safec_free(a, _Take(buf));
    return rc;
}

exr_result exr_header_get_preview_image(const exr_header *hdr,
                                        exr_preview_image *out) {
    exr_attribute a;
    uint32_t w, h;
    size_t needed;
    if (!hdr || !out) return EXR_ERROR_INVALID_ARGUMENT;
    if (!EXR_OK(exr_header_find_attribute(hdr, "preview", &a))) return EXR_ERROR_INVALID_ARGUMENT;
    if (!core_attr_is(&a, "preview") || a.size < 8u)
        return EXR_ERROR_INVALID_ARGUMENT;
    const uint8_t *d = core_attr_bytes(&a, a.size);
    w = core_rd_u32(d);
    h = core_rd_u32(d + 4);
    if (w == 0 || h == 0 || (uint64_t)w * h > (1u << 24))
        return EXR_ERROR_CORRUPT;
    needed = 8u + (size_t)w * h * 4u;
    if ((size_t)a.size != needed) return EXR_ERROR_CORRUPT;
    { const exr_preview_image z = {0}; *out = z; }
    out->width = w;
    out->height = h;
    core_preview_view(out, d + 8);
    return EXR_SUCCESS;
}

/* ============================================================================
 * Image lifetime
 * ========================================================================== */

/* Checked byte size of channel c over a rect: raw plane bytes and the padded
 * slot it occupies in a shared block (at least 1 byte, rounded up to 8). */
static exr_result flat_plane_bytes(const exr_header *h, int32_t c, int32_t x0,
                                   int32_t y0, int32_t width, int32_t height,
                                   size_t *bytes, size_t *slot) {
    const exr_channel *ch = &exr_sc_channels(h, exr_sc_num_channels(h))[c];
    int nx = exr_num_samples(x0, (int64_t)x0 + width - 1, ch->x_sampling);
    int ny = exr_num_samples(y0, (int64_t)y0 + height - 1, ch->y_sampling);
    size_t samples, b, s;
    if (nx < 0 || ny < 0 ||
        exr_sc_mul_ovf((size_t)nx, (size_t)ny, &samples) ||
        exr_sc_mul_ovf(samples, exr_pixel_size(ch->pixel_type), &b) ||
        exr_sc_add_ovf(b ? b : 1u, 7u, &s))
        return EXR_ERROR_CORRUPT;
    *bytes = b;
    *slot = s & ~(size_t)7u;
    return EXR_SUCCESS;
}

/* Byte size of flat plane c for a rect (the exact size exr_flat_planes_alloc
 * gives images[c]). */
exr_result exr_flat_plane_bytes(const exr_header *h, int32_t c, int32_t x0,
                                int32_t y0, int32_t width, int32_t height,
                                size_t *bytes) {
    size_t slot;
    if (!h || !bytes || c < 0 || c >= h->num_channels || !exr_sc_has_channels(h))
        return EXR_ERROR_CORRUPT;
    return flat_plane_bytes(h, c, x0, y0, width, height, bytes, &slot);
}

exr_result exr_flat_planes_size(const exr_header *h, int32_t x0, int32_t y0,
                                int32_t width, int32_t height, size_t *out) {
    size_t total, bytes, slot;
    int32_t c;
    exr_result rc;
    if (!h || !out || width <= 0 || height <= 0 || h->num_channels <= 0 ||
        !exr_sc_has_channels(h))
        return EXR_ERROR_CORRUPT;
    if (exr_sc_mul_ovf((size_t)h->num_channels, sizeof(void *), &total))
        return EXR_ERROR_CORRUPT;
    for (c = 0; c < h->num_channels; ++c) {
        rc = flat_plane_bytes(h, c, x0, y0, width, height, &bytes, &slot);
        if (rc != EXR_SUCCESS) return rc;
        if (exr_sc_add_ovf(total, slot, &total)) return EXR_ERROR_CORRUPT;
    }
    *out = total;
    return EXR_SUCCESS;
}

/* Allocate every flat channel plane of a rect.
 *
 * Modest images carve images[c] out of one zeroed images_block, which
 * exr_part_free releases once: allocation count stays independent of the
 * channel count and the allocator recycles one chunk across repeated loads.
 * Images above EXR_FLAT_PLANES_BLOCK_MAX keep per-channel planes so a load
 * never forces a single huge mapping. Every size is recomputed with checked
 * arithmetic, and block slots are bounds-checked against the block. */
exr_result exr_flat_planes_alloc(const exr_allocator *a, const exr_header *h,
                                 int32_t x0, int32_t y0, int32_t width,
                                 int32_t height, exr_part *out) {
    size_t total, off = 0, bytes, slot;
    int32_t c;
    exr_result rc;
    uint8_t *_Owned _Nullable imgs;
    const exr_allocator *aa = a ? a : exr_default_allocator();
    if (!aa || !out || exr_sc_part_images_cptr(out) || exr_sc_part_images_block_ptr(out))
        return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_flat_planes_size(h, x0, y0, width, height, &total);
    if (rc != EXR_SUCCESS) return rc;
    size_t planes = total - (size_t)h->num_channels * sizeof(void *);
    uint8_t *_Nullable __counted_by_or_null(planes) blk = NULL;
    imgs = exr_sc_alloc_void_bytes(aa, (size_t)h->num_channels * sizeof(void *));
    if (!imgs) return EXR_ERROR_OUT_OF_MEMORY;
    exr_sc_part_set_images(out, imgs);
    (void)_Take(imgs);
    if (planes <= EXR_FLAT_PLANES_BLOCK_MAX) {
        uint8_t *_Owned _Nullable block = exr_sc_alloc_void_bytes(aa, planes);
        if (!block) {
            exr_part_free(aa, out);
            return EXR_ERROR_OUT_OF_MEMORY;
        }
        {
            size_t planes_tmp = planes;
            void *__single bp;
            exr_sc_part_set_images_block(out, _Take(block));
            bp = out->images_block;
            if (!bp) {
                exr_part_free(aa, out);
                return EXR_ERROR_OUT_OF_MEMORY;
            }
            blk = core_bytes(bp, planes);
            planes = planes_tmp;
        }
    }
    for (c = 0; c < h->num_channels; ++c) {
        rc = flat_plane_bytes(h, c, x0, y0, width, height, &bytes, &slot);
        if (rc != EXR_SUCCESS) {
            exr_part_free(aa, out);
            return rc;
        }
        if (blk) {
            if (slot > planes - off) {
                exr_part_free(aa, out);
                return EXR_ERROR_CORRUPT;
            }
            exr_sc_img_set(exr_sc_part_images_cptr(out), (size_t)h->num_channels,
                           (size_t)c, blk + off);
            off += slot;
        } else {
            uint8_t *_Owned _Nullable plane =
                exr_sc_alloc_void_bytes(aa, bytes ? bytes : 1);
            if (!plane) {
                exr_part_free(aa, out);
                return EXR_ERROR_OUT_OF_MEMORY;
            }
            __unsafe {
            exr_sc_img_set(exr_sc_part_images_cptr(out), (size_t)h->num_channels,
                           (size_t)c, exr_sc_unown_void(_Take(plane)));
            }
        }
    }
    return EXR_SUCCESS;
}

void exr_part_free(const exr_allocator *a, exr_part *p) {
    int32_t c, nch;
    const exr_allocator *aa;
    if (!p) return;
    aa = a ? a : exr_default_allocator();
    if (!aa) return;
    nch = p->header.num_channels;
    if (exr_sc_part_images_cptr(p)) {
        const void *_Nullable __single blk = exr_sc_part_images_block_ptr(p);
        if (blk) {
            exr_sc_free_void(aa, blk);
        } else {
            for (c = 0; c < nch; ++c)
                exr_sc_free_void(aa, exr_sc_img_at_c(exr_sc_part_images_cptr(p), (size_t)(nch > 0 ? nch : 0), (size_t)c));
        }
        exr_sc_free_void(aa, exr_sc_part_images_cptr(p));
    }
    if (exr_sc_part_deep_images_ptr(p)) {
        for (c = 0; c < nch; ++c)
            exr_sc_free_void(aa, exr_sc_img_at_c(exr_sc_part_deep_images_ptr(p), (size_t)(nch > 0 ? nch : 0), (size_t)c));
        exr_sc_free_void(aa, exr_sc_part_deep_images_ptr(p));
    }
    exr_sc_free_i32s(aa, exr_sc_part_deep_counts_ptr(p));
    exr_header_free(aa, &p->header);
    exr_sc_part_zero(p);
}

void exr_image_free(exr_image *img) {
    int32_t i, np;
    const exr_allocator *a;
    exr_part *parts;
    if (!img) return;
    if (!exr_sc_image_parts_ptr(img)) {
        exr_sc_image_zero(img);
        return;
    }
    a = exr_sc_image_alloc(img);
    np = exr_sc_image_num_parts(img);
    parts = core_parts(img, np > 0 ? (size_t)np : 0);
    for (i = 0; i < np; ++i) exr_part_free(a, &parts[i]);
    exr_sc_free_parts_array(a, parts);
    exr_sc_image_zero(img);
}

/* ============================================================================
 * High-level load
 * ========================================================================== */

int exr_is_exr_memory(const void *data, size_t size) {
    if (!data || size < 4) return 0;
    return core_rd_u32(core_cbytes(data, 4)) == EXR_MAGIC;
}

/* The reader's context limit on materialized image bytes. */
static uint64_t core_max_image_bytes(const exr_reader *r) {
    return exr_context_max_image_bytes(exr_sc_reader_context(r));
}

/* out->parts: n zeroed parts, owned by the image. */
static int core_parts_alloc(exr_image *out, const exr_allocator *a,
                                     size_t n, int32_t num_parts) {
    exr_part *_Owned _Nullable parts = exr_sc_alloc_parts(a, n);
    if (!parts) return 0;
    exr_sc_image_set_parts(out, _Take(parts), n, num_parts);
    return 1;
}

exr_result exr_load_reader_core(exr_reader *r, const exr_allocator *a,
                                 exr_image *out) {
    int32_t np, i;
    exr_result rc;
    size_t materialized = 0;
    uint64_t limit;

    rc = exr_reader_parse(r);
    if (!EXR_OK(rc)) return rc;
    if (rc == EXR_WOULD_BLOCK) return EXR_ERROR_UNSUPPORTED;

    np = r->parsed ? r->num_parts : 0; /* exr_reader_num_parts */
    limit = core_max_image_bytes(r);
    for (i = 0; i < np; ++i) {
        const exr_int_part *p = &core_rparts(r, (size_t)np)[i];
        const exr_header *h = &p->header;
        size_t add = 0, ptr_bytes;
        if (exr_sc_mul_ovf((size_t)h->num_channels, sizeof(void *), &ptr_bytes))
            return EXR_ERROR_CORRUPT;
        add = ptr_bytes;
        if (h->part_type == EXR_PART_SCANLINE || h->part_type == EXR_PART_TILED) {
            rc = exr_flat_planes_size(h, h->data_window.min_x,
                                      h->data_window.min_y, p->width,
                                      p->height, &add);
            if (rc != EXR_SUCCESS) return rc;
        } else {
            size_t npix, count_bytes;
            if (exr_sc_mul_ovf((size_t)p->width, (size_t)p->height, &npix) ||
                exr_sc_mul_ovf(npix, sizeof(int32_t), &count_bytes) ||
                exr_sc_add_ovf(add, count_bytes, &add))
                return EXR_ERROR_CORRUPT;
        }
        if (exr_sc_add_ovf(materialized, add, &materialized))
            return EXR_ERROR_CORRUPT;
        if (limit && (uint64_t)materialized > limit)
            return EXR_ERROR_LIMIT_EXCEEDED;
    }
    out->alloc = *a;
    if (!core_parts_alloc(out, a, np ? (size_t)np : 1, np))
        return EXR_ERROR_OUT_OF_MEMORY;
    exr_part *parts = core_parts(out, np ? (size_t)np : 1);

    materialized = 0;
    for (i = 0; i < np; ++i) {
        size_t owned = 0, ptr_bytes;
        int c;
        if (limit) {
            if ((uint64_t)materialized >= limit) return EXR_ERROR_LIMIT_EXCEEDED;
            r->has_image_limit_override = 1;
            r->image_limit_override = limit - (uint64_t)materialized;
        }
        rc = exr_reader_read_part_core(r, i, &parts[i]);
        r->has_image_limit_override = 0;
        if (!EXR_OK(rc)) return rc;
        if (rc == EXR_WOULD_BLOCK) return EXR_ERROR_UNSUPPORTED;
        if (exr_sc_mul_ovf((size_t)parts[i].header.num_channels,
                        sizeof(void *), &ptr_bytes))
            return EXR_ERROR_CORRUPT;
        owned = ptr_bytes;
        if (parts[i].is_deep) {
            size_t npix, bytes;
            if (exr_sc_mul_ovf((size_t)parts[i].width,
                            (size_t)parts[i].height, &npix) ||
                exr_sc_mul_ovf(npix, sizeof(int32_t), &bytes) ||
                exr_sc_add_ovf(owned, bytes, &owned))
                return EXR_ERROR_CORRUPT;
            for (c = 0; c < parts[i].header.num_channels; ++c) {
                if (parts[i].deep_total_samples > (uint64_t)SIZE_MAX ||
                    exr_sc_mul_ovf((size_t)parts[i].deep_total_samples,
                                exr_pixel_size(exr_sc_channels(&parts[i].header, exr_sc_num_channels(&parts[i].header))[c].pixel_type),
                                &bytes) || exr_sc_add_ovf(owned, bytes, &owned))
                    return EXR_ERROR_CORRUPT;
            }
        } else {
            const exr_header *oh = &parts[i].header;
            rc = exr_flat_planes_size(oh, oh->data_window.min_x,
                                      oh->data_window.min_y,
                                      parts[i].width,
                                      parts[i].height, &owned);
            if (rc != EXR_SUCCESS) return rc;
        }
        if (exr_sc_add_ovf(materialized, owned, &materialized))
            return EXR_ERROR_CORRUPT;
        if (limit && (uint64_t)materialized > limit)
            return EXR_ERROR_LIMIT_EXCEEDED;
    }
    return EXR_SUCCESS;
}

exr_result exr_load_from_memory_ctx(exr_context *context, const void *data,
                                    size_t size, const exr_allocator *alloc,
                                    exr_image *out) {
    exr_reader *_Owned _Nullable r = NULL;
    exr_result rc;
    if (!data || !out) return EXR_ERROR_INVALID_ARGUMENT;
    if (!alloc) alloc = exr_default_allocator();
    if (!alloc) return EXR_ERROR_OUT_OF_MEMORY;
    exr_sc_image_zero(out);
    r = exr_sc_own_reader(exr_reader_open_memory_ctx_core(context, data, size, alloc, &rc));
    if (!EXR_OK(rc)) {
        if (r) exr_sc_reader_close(_Take(r));
        return rc;
    }
    if (!r) return EXR_ERROR_IO;
    rc = exr_load_reader_core(r, alloc, out);
    if (!EXR_OK(rc)) exr_image_free(out);
    exr_sc_reader_close(_Take(r));
    return rc;
}

exr_result exr_load_reader(exr_reader *r, const exr_allocator *a,
                                 exr_image *out) {
    return exr_load_reader_core(r, a, out);
}

exr_result exr_load_from_memory(const void *data, size_t size,
                                const exr_allocator *alloc, exr_image *out) {
    return exr_load_from_memory_ctx(NULL, data, size, alloc, out);
}

/* exr_load_from_file lives in src/exr_stdio.c (the only stdio translation unit). */
