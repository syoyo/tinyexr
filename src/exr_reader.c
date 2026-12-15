/*
 * TinyEXR - mid-level reader: open, parse header(s), read pixels.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_contracts.h"
#include "exr_safec_part.h"

/* ----------------------------------------------------------------------------
 * Audited Safe C views of the legacy reader structs. exr_reader / exr_int_part /
 * exr_attr are declared in the legacy exr_internal.h, whose pointer fields
 * carry no bounds; these attach the documented element counts in one place.
 * None keeps a pointer. (No-ops without Safe C.)
 * -------------------------------------------------------------------------- */
static uint8_t *__counted_by(n) rd_bytes(void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, p, n); }
}
static const uint8_t *__counted_by(n) rd_cbytes(const void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, p, n); }
}
/* An empty block description. */
__unsafe static void rd_block_info_zero(exr_block_info *bi) {
    memset(bi, 0, sizeof(*bi));
}
/* The reader's context (NULL: defaults), for its limits. */
__unsafe static const exr_context *_Nullable rd_ctx(const exr_reader *r) {
    return r->context;
}
/* n bytes at a fetched range's source position. */
static const uint8_t *__counted_by(n)
rd_range_bytes(const exr_input_range *range, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, range->data, n); }
}
/* r->parts holds parts_cap slots, the first num_parts parsed. */
__unsafe static exr_int_part *__counted_by(n) rd_parts(const exr_reader *r, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(exr_int_part *, r->parts, n * sizeof(exr_int_part)); }
}
/* p->offsets holds p->num_chunks entries. */
__unsafe static uint64_t *__counted_by(n) rd_offsets(const exr_int_part *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint64_t *, p->offsets, n * sizeof(uint64_t)); }
}
/* Memory path: r->mem holds r->mem_size bytes (or is NULL with size 0). */
__unsafe static const uint8_t *__counted_by(n) rd_mem(const exr_reader *r, size_t n) {
    (void)n; /* bound only under Safe C: n == r->mem_size */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, r->mem, r->mem ? n : 0); }
}
__unsafe static void rd_free_mem(const exr_allocator *a, exr_reader *r) {
    exr_free(a, (void *)(uintptr_t)r->mem);
}
/* Fetch n bytes at file offset off as a sized view (reader-owned memory,
 * valid until the next fetch on this reader). NULL exactly when *rc is set,
 * so callers test the pointer (which Safe C then knows is non-null). */
static const uint8_t *_Nullable __counted_by_or_null(n)
rd_fetch(exr_reader *r, uint64_t off, size_t n, exr_result *rc) {
    exr_input_range range;
    *rc = exr_reader_fetch_range(r, off, n, &range);
    if (*rc != EXR_SUCCESS || !range.data) {
        if (*rc == EXR_SUCCESS) *rc = EXR_ERROR_CORRUPT;
        return NULL;
    }
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, range.data, n); }
}
/* l->items holds l->capacity slots, the first l->count in use. */
__unsafe static exr_attr *__counted_by(n) rd_items(const exr_attr_list *l, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(exr_attr *, l->items, n * sizeof(exr_attr)); }
}
__unsafe static int rd_has_items(const exr_attr_list *l) {
    return l->items != NULL;
}
/* at->data holds at->size bytes; callers check at->size >= n. */
__unsafe static const uint8_t *_Nullable rd_attr_ptr(const exr_attr *at) {
    return at ? at->data : NULL;
}
static const uint8_t *__counted_by(n) rd_attr_data(const exr_attr *at, size_t n) {
    const uint8_t *p = rd_attr_ptr(at);
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, p, n); }
}
/* Trust-base pieces of exr_attr_list_append: forge the destination span for
 * the slot copy, free the old slot array, store the new one, and fill a slot
 * with the owned name/type/data allocations. */
__unsafe static void attr_items_copy(exr_attr *dst, uint32_t ncap,
                                     const exr_attr *__counted_by(n) src, uint32_t n) {
    exr_attr *__bidi_indexable d =
        __unsafe_forge_bidi_indexable(exr_attr *, dst, ncap * sizeof(exr_attr));
    (void)ncap; /* bound only under Safe C */
    uint32_t k;
    for (k = 0; k < n; ++k) d[k] = src[k];
}
__unsafe static void attr_items_free(const exr_allocator *a, exr_attr_list *list) {
    exr_free(a, list->items);
}
__unsafe static void attr_list_set_items(exr_attr_list *list, exr_attr *items) {
    list->items = items;
}
__unsafe static void attr_store_slot(exr_attr *slot, uint8_t *_Owned _Nullable nm,
                                     uint8_t *_Owned _Nullable tn,
                                     uint8_t *_Owned _Nullable dt, uint32_t size) {
    slot->name = (char *)nm;
    slot->type_name = (char *)tn;
    slot->data = dt;
    slot->size = size;
}

/* Attribute name/type strings are NUL-terminated by construction. */
__unsafe static int rd_streq(const char *a, const char *b) {
    return exr_strcmp(__unsafe_forge_null_terminated(const char *, a),
                  __unsafe_forge_null_terminated(const char *, b)) == 0;
}
__unsafe static int rd_strcmp(const char *a, const char *b) {
    return exr_strcmp(__unsafe_forge_null_terminated(const char *, a),
                  __unsafe_forge_null_terminated(const char *, b));
}
/* EXR_MAX_NAME-sized, NUL-terminated part name fields. */
static int rd_name_eq(const char *__counted_by(EXR_MAX_NAME) a,
                      const char *__counted_by(EXR_MAX_NAME) b) {
    size_t i;
    for (i = 0; i < EXR_MAX_NAME; ++i) {
        if (a[i] != b[i]) return 0;
        if (a[i] == '\0') return 1;
    }
    return 1;
}
/* Channel c of header h (h->channels holds num_channels entries). */
static const exr_channel *rd_ch(const exr_header *h, int c) {
    return &exr_sc_channels(h, exr_sc_num_channels(h))[c];
}
/* Flat plane c of a part being read. Every reader path allocates the planes
 * with exr_flat_planes_alloc(out->header, out's data-window origin,
 * out->width, out->height), so the plane size is recomputed here from the
 * same geometry. */
__unsafe static uint8_t *__bidi_indexable rd_plane(const exr_part *out, int32_t c) {
    size_t bytes = 0;
    void *__single src = exr_sc_part_image(out, c);
    if (!src || exr_flat_plane_bytes(&out->header, c, out->header.data_window.min_x,
                                     out->header.data_window.min_y, out->width,
                                     out->height, &bytes) != EXR_SUCCESS)
        bytes = 0;
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, src, src ? bytes : 0); }
}
/* Codec context for one block of part header h. */
__unsafe static void rd_ctx_init(exr_codec_ctx *ctx, const exr_reader *r,
                                 const exr_header *h, int32_t x, int32_t y,
                                 int32_t width, int32_t num_lines) {
    size_t n = exr_sc_num_channels(h);
    const exr_channel *chs = exr_sc_channels(h, n);
    ctx->alloc = &r->alloc;
    /* Without a caller context, codecs cache in the reader's own. */
    ctx->context = r->context ? r->context : r->codec_cache;
    ctx->compression = h->compression;
    ctx->num_channels = (int32_t)n;
    ctx->channels = chs;
    ctx->x = x;
    ctx->y = y;
    ctx->width = width;
    ctx->num_lines = num_lines;
    ctx->threads = r->codec_threads > 0 ? r->codec_threads : exr_get_num_threads();
}

#if defined(EXR_USE_THREADS)
/* Workers each of n chunks decoded at once may use inside its codec: the
 * threads the chunks leave idle, shared out. */
static int rd_inner_threads(uint32_t n) {
    int t = exr_get_num_threads();
    if (n == 0u || (uint32_t)t <= n) return 1;
    /* Rounded up: at most twice the threads run, and none sits idle. */
    return (int)(((uint32_t)t + n - 1u) / n);
}
#endif
/* Owned int / exr_result scratch arrays (zeroed). */
__unsafe static int *_Owned _Nullable __counted_by(n) rd_alloc_int(const exr_allocator *a, size_t n) {
    __unsafe { return __unsafe_forge_bidi_indexable(int *, exr_calloc(a, n ? n : 1, sizeof(int)), n * sizeof(int)); }
}
#if defined(EXR_USE_THREADS)
__unsafe static exr_result *_Owned _Nullable __counted_by(n) rd_alloc_rc(const exr_allocator *a, size_t n) {
    __unsafe { return __unsafe_forge_bidi_indexable(exr_result *, exr_calloc(a, n ? n : 1, sizeof(exr_result)), n * sizeof(exr_result)); }
}
#endif


__unsafe uint64_t exr_reader_image_limit(const exr_reader *r) {
    if (r && r->has_image_limit_override) return r->image_limit_override;
    return exr_context_max_image_bytes(r ? r->context : NULL);
}


/* ============================================================================
 * Open / close (the exr_reader ** openers live in exr_reader_api.c)
 * ========================================================================== */

__unsafe void exr_reader_close(exr_reader *r) {
    const exr_allocator *a;
    int32_t i;
    if (!r) return;
    a = &r->alloc;
    if (r->parts) {
        for (i = 0; i < r->num_parts; ++i) {
            exr_int_part *p = &rd_parts(r, (size_t)r->num_parts)[i];
            exr_free(a, p->offsets);
            exr_free(a, p->level_width);
            exr_free(a, p->level_height);
            exr_free(a, p->level_x_tiles);
            exr_free(a, p->level_y_tiles);
            exr_header_free(a, &p->header);
        }
        exr_free(a, r->parts);
    }
    exr_source_operation_free(r);
    exr_source_free(r);
#ifndef EXR_NO_JPH
    exr_jph_context_free(&r->codec_context);
#endif
    exr_piz_context_free(&r->codec_context);
    if (r->close_source) r->close_source(r->owned_source);
    if (r->free_mem) rd_free_mem(a, r);
    exr_free(a, r);
}

__unsafe static void reader_free_parts(exr_reader *r) {
    const exr_allocator *a = &r->alloc;
    int32_t i;
    for (i = 0; i < r->num_parts; ++i) {
        exr_int_part *p = &rd_parts(r, (size_t)r->num_parts)[i];
        exr_free(a, p->offsets);
        exr_free(a, p->level_width);
        exr_free(a, p->level_height);
        exr_free(a, p->level_x_tiles);
        exr_free(a, p->level_y_tiles);
        exr_header_free(a, &p->header);
    }
    exr_free(a, r->parts);
    r->parts = NULL;
    r->num_parts = 0;
    r->parts_cap = 0;
}

/* ============================================================================
 * Random access
 * ========================================================================== */

/* ============================================================================
 * Header parsing helpers
 * ========================================================================== */

/* Header bytes are parsed from an explicit span (buf, size) and a position
 * index; nothing keeps a borrowed cursor. */
static int cur_need(size_t size, size_t pos, size_t n) {
    return (pos <= size) && (n <= size - pos);
}

/* Read a NUL-terminated string at *pos; returns its offset + length (excludes
 * NUL). */
static exr_result cur_string(const uint8_t *__counted_by(size) buf, size_t size,
                             size_t *pos, size_t *out_start, size_t *out_len) {
    size_t start = *pos;
    while (*pos < size && buf[*pos] != 0) (*pos)++;
    if (*pos >= size) return EXR_ERROR_CORRUPT; /* unterminated */
    *out_start = start;
    *out_len = *pos - start;
    (*pos)++; /* consume NUL */
    return EXR_SUCCESS;
}

/* Grows the legacy attribute array and stores fresh owned name/type/data
 * allocations into its slots (forge/free/store audited in the helpers above). */
exr_result exr_attr_list_append(const exr_allocator *a, exr_attr_list *list,
                                         const char *__counted_by(name_len) name,
                                         size_t name_len,
                                         const char *__counted_by(type_len) type,
                                         size_t type_len,
                                         const uint8_t *__counted_by(size) data,
                                         uint32_t size) {
    exr_attr *slot;
    uint8_t *_Owned _Nullable nm;
    uint8_t *_Owned _Nullable tn;
    uint8_t *_Owned _Nullable dt;
    if (list->count >= EXR_MAX_ATTRIBUTES) return EXR_ERROR_CORRUPT;
    if (list->count == list->capacity) {
        uint32_t ncap;
        exr_attr *ni;
        if (list->capacity >= EXR_MAX_ATTRIBUTES) return EXR_ERROR_CORRUPT;
        ncap = list->capacity ? list->capacity * 2 : 8;
        if (ncap <= list->capacity || ncap > EXR_MAX_ATTRIBUTES)
            return EXR_ERROR_CORRUPT;
        ni = exr_safec_calloc_attrs(a, ncap);
        if (!ni) return EXR_ERROR_OUT_OF_MEMORY;
        if (rd_has_items(list)) {
            attr_items_copy(ni, ncap, rd_items(list, list->count), list->count);
            attr_items_free(a, list);
        }
        attr_list_set_items(list, ni);
        list->capacity = ncap;
    }
    slot = &rd_items(list, list->capacity)[list->count];
    nm = exr_safec_malloc_u8(a, name_len + 1);
    tn = exr_safec_malloc_u8(a, type_len + 1);
    dt = exr_safec_malloc_u8(a, size ? size : 1);
    if (!nm || !tn || !dt) {
        exr_safec_free(a, nm);
        exr_safec_free(a, tn);
        exr_safec_free(a, dt);
        return EXR_ERROR_OUT_OF_MEMORY;
    }
    {
        uint8_t *nv = rd_bytes(nm, name_len + 1);
        uint8_t *tv = rd_bytes(tn, type_len + 1);
        if (name_len) memcpy(nv, name, name_len);
        nv[name_len] = 0;
        if (type_len) memcpy(tv, type, type_len);
        tv[type_len] = 0;
        if (size) memcpy(rd_bytes(dt, size), data, size);
    }
    attr_store_slot(slot, nm, tn, dt, size);
    list->count++;
    return EXR_SUCCESS;
}

/* Stable merge sort by name, then reject duplicates. */
__unsafe static exr_result attr_list_sort_unique(const exr_allocator *a,
                                                 exr_attr_list *list) {
    exr_attr *tmp_raw;
    exr_attr *__bidi_indexable tmp;
    exr_attr *items;
    size_t width, n = list->count;
    uint32_t i;
    if (n < 2) return EXR_SUCCESS;
    tmp_raw = (exr_attr *)exr_calloc(a, n, sizeof(exr_attr));
    if (!tmp_raw) return EXR_ERROR_OUT_OF_MEMORY;
    tmp = __unsafe_forge_bidi_indexable(exr_attr *, tmp_raw, n * sizeof(exr_attr));
    items = rd_items(list, n);
    for (width = 1; width < n; width *= 2) {
        size_t base, k2;
        for (base = 0; base < n; base += width * 2) {
            size_t l = base, m = base + width, k = base;
            size_t le = m < n ? m : n;
            size_t re = m + width < n ? m + width : n;
            if (m > n) m = n;
            while (l < le && m < re) {
                if (rd_strcmp(items[l].name, items[m].name) <= 0)
                    tmp[k++] = items[l++];
                else
                    tmp[k++] = items[m++];
            }
            while (l < le) tmp[k++] = items[l++];
            while (m < re) tmp[k++] = items[m++];
        }
        for (k2 = 0; k2 < n; ++k2) items[k2] = tmp[k2];
        if (width > n / 2) break;
    }
    for (i = 1; i < n; ++i) {
        if (rd_streq(items[i - 1].name, items[i].name)) {
            exr_free(a, tmp_raw); return EXR_ERROR_CORRUPT;
        }
    }
    exr_free(a, tmp_raw);
    return EXR_SUCCESS;
}

/* Parse one header's attribute list (until empty-name terminator) from
 * buf[*pos..size). */
static exr_result parse_one_header(exr_reader *r,
                                            const uint8_t *__counted_by(size) buf,
                                            size_t size, size_t *pos,
                                            exr_int_part *part) {
    const exr_allocator *a = &r->alloc;
    exr_attr_list *list;

    list = exr_safec_calloc_attr_list(a);
    if (!list) return EXR_ERROR_OUT_OF_MEMORY;
    exr_sc_part_set_attrs(part, list);

    for (;;) {
        size_t name_at, type_at, name_len, type_len;
        int32_t sz;
        exr_result rc;

        if (!cur_need(size, *pos, 1)) return EXR_ERROR_CORRUPT;
        if (buf[*pos] == 0) {
            (*pos)++; /* empty name -> end of header */
            break;
        }
        rc = cur_string(buf, size, pos, &name_at, &name_len);
        if (rc != EXR_SUCCESS) return rc;
        if (name_len >= EXR_MAX_NAME) return EXR_ERROR_CORRUPT;
        rc = cur_string(buf, size, pos, &type_at, &type_len);
        if (rc != EXR_SUCCESS) return rc;
        if (type_len >= EXR_MAX_NAME) return EXR_ERROR_CORRUPT;
        if (!cur_need(size, *pos, 4)) return EXR_ERROR_CORRUPT;
        sz = exr_rd_i32(buf + *pos);
        *pos += 4;
        if (sz < 0 || (uint32_t)sz > EXR_MAX_ATTR_SIZE) return EXR_ERROR_CORRUPT;
        if (!cur_need(size, *pos, (size_t)sz)) return EXR_ERROR_CORRUPT;
        {
            uint64_t lim = exr_context_max_header_bytes(rd_ctx(r));
            uint64_t next = (uint64_t)*pos + (uint64_t)(uint32_t)sz;
            if (next < (uint64_t)*pos || (lim && next > lim))
                return EXR_ERROR_LIMIT_EXCEEDED;
        }
        rc = exr_attr_list_append(a, list, (const char *)(buf + name_at), name_len,
                                  (const char *)(buf + type_at), type_len,
                                  buf + *pos, (uint32_t)sz);
        if (rc != EXR_SUCCESS) return rc;
        *pos += (size_t)sz;
        r->metadata_bytes = (uint64_t)*pos;
        {
            uint64_t lim = exr_context_max_header_bytes(rd_ctx(r));
            if (lim && r->metadata_bytes > lim)
                return EXR_ERROR_LIMIT_EXCEEDED;
        }
    }
    return attr_list_sort_unique(a, list);
}

__unsafe static int rd_attr_type_is(const exr_attr *_Nullable at, const char *__null_terminated type) {
    if (!at) return 0;
    return rd_streq(at->type_name, type) ? 1 : 0;
}
static int attr_schema(const exr_attr *_Nullable a, const char *__null_terminated type,
                       uint32_t size) {
    if (!a) return 0;
    if (!rd_attr_type_is(a, type)) return 0;
    return a->size == size ? 1 : 0;
}

/* Interpret the standard attributes into header fields. */
static exr_result interpret_header(exr_reader *r, exr_int_part *part) {
    const exr_allocator *a = &r->alloc;
    exr_header *h = &part->header;
    const exr_attr *at;
    /* Standard image attributes are mandatory and have exact wire schemas. */
    h->name[0] = '\0';

    /* channels */
    at = exr_sc_find_attr(h, "channels");
    if (!at || !rd_attr_type_is(at, "chlist")) return EXR_ERROR_CORRUPT;
    {
        exr_channel_list list = {0};
        exr_result rc = exr_parse_chlist(a, rd_attr_data(at, at->size), at->size, &list);
        if (rc != EXR_SUCCESS) { (void)_Take(list.channels); return rc; }
        h->channels = _Take(list.channels);
        h->num_channels = list.count;
    }

    at = exr_sc_find_attr(h, "compression");
    if (!at || !attr_schema(at, "compression", 1)) return EXR_ERROR_CORRUPT;
    {
        uint8_t comp_b;
        memcpy(&comp_b, rd_attr_data(at, 1), 1);
        if (!exr_compression_known(comp_b)) return EXR_ERROR_CORRUPT;
        h->compression = (exr_compression)comp_b;
    }

    at = exr_sc_find_attr(h, "dataWindow");
    if (at && attr_schema(at, "box2i", 16)) {
        h->data_window.min_x = exr_rd_i32(rd_attr_data(at, at->size));
        h->data_window.min_y = exr_rd_i32(rd_attr_data(at, at->size) + 4);
        h->data_window.max_x = exr_rd_i32(rd_attr_data(at, at->size) + 8);
        h->data_window.max_y = exr_rd_i32(rd_attr_data(at, at->size) + 12);
    }
    else return EXR_ERROR_CORRUPT;

    at = exr_sc_find_attr(h, "displayWindow");
    if (at && attr_schema(at, "box2i", 16)) {
        h->display_window.min_x = exr_rd_i32(rd_attr_data(at, at->size));
        h->display_window.min_y = exr_rd_i32(rd_attr_data(at, at->size) + 4);
        h->display_window.max_x = exr_rd_i32(rd_attr_data(at, at->size) + 8);
        h->display_window.max_y = exr_rd_i32(rd_attr_data(at, at->size) + 12);
    } else return EXR_ERROR_CORRUPT;

    at = exr_sc_find_attr(h, "lineOrder");
    if (!at || !attr_schema(at, "lineOrder", 1) || rd_attr_data(at, 1)[0] > 2)
        return EXR_ERROR_CORRUPT;
    h->line_order = (exr_line_order)rd_attr_data(at, 1)[0];

    at = exr_sc_find_attr(h, "pixelAspectRatio");
    if (!at || !attr_schema(at, "float", 4)) return EXR_ERROR_CORRUPT;
    h->pixel_aspect_ratio = exr_rd_f32(rd_attr_data(at, at->size));

    at = exr_sc_find_attr(h, "screenWindowCenter");
    if (at && attr_schema(at, "v2f", 8)) {
        h->screen_window_center_x = exr_rd_f32(rd_attr_data(at, at->size));
        h->screen_window_center_y = exr_rd_f32(rd_attr_data(at, at->size) + 4);
    } else return EXR_ERROR_CORRUPT;

    at = exr_sc_find_attr(h, "screenWindowWidth");
    if (!at || !attr_schema(at, "float", 4)) return EXR_ERROR_CORRUPT;
    h->screen_window_width = exr_rd_f32(rd_attr_data(at, at->size));

    /* chromaticities: 8 floats (red/green/blue/white xy). Used to derive
     * luminance weights for luminance-chroma (Y/RY/BY) reconstruction. */
    at = exr_sc_find_attr(h, "chromaticities");
    if (at && !attr_schema(at, "chromaticities", 32))
        return EXR_ERROR_CORRUPT;
    if (at) {
        int i;
        for (i = 0; i < 8; ++i)
            h->chromaticities[i] = exr_rd_f32(rd_attr_data(at, at->size) + (uint32_t)i * 4);
        h->has_chromaticities = 1;
    }

    /* tiles */
    at = exr_sc_find_attr(h, "tiles");
    if (at && !attr_schema(at, "tiledesc", 9)) return EXR_ERROR_CORRUPT;
    if (at) {
        h->tiled = 1;
        h->tile_x_size = exr_rd_u32(rd_attr_data(at, at->size));
        h->tile_y_size = exr_rd_u32(rd_attr_data(at, at->size) + 4);
        h->level_mode = (exr_tile_level_mode)(rd_attr_data(at, 9)[8] & 0x0f);
        h->rounding_mode = (exr_tile_rounding_mode)((rd_attr_data(at, 9)[8] >> 4) & 0x0f);
        if (h->level_mode > EXR_TILE_RIPMAP_LEVELS ||
            h->rounding_mode > EXR_TILE_ROUND_UP) return EXR_ERROR_CORRUPT;
    }

    /* name */
    at = exr_sc_find_attr(h, "name");
    if (at && !rd_attr_type_is(at, "string"))
        return EXR_ERROR_CORRUPT;
    if (at && at->size > 0) {
        uint32_t n = at->size;
        if (n >= EXR_MAX_NAME) return EXR_ERROR_CORRUPT;
        memcpy(h->name, rd_attr_data(at, n), n);
        h->name[n] = '\0';
    }

    /* part type: from "type" attribute, else from version flags */
    at = exr_sc_find_attr(h, "type");
    if (at && !rd_attr_type_is(at, "string"))
        return EXR_ERROR_CORRUPT;
    if (at && at->size > 0) {
        const uint8_t *t = rd_attr_data(at, at->size);
        size_t n = at->size;
        if (n == 13 && memcmp(t, "scanlineimage", 13) == 0)
            h->part_type = EXR_PART_SCANLINE;
        else if (n == 10 && memcmp(t, "tiledimage", 10) == 0) {
            h->part_type = EXR_PART_TILED;
            h->tiled = 1;
        } else if (n == 12 && memcmp(t, "deepscanline", 12) == 0)
            h->part_type = EXR_PART_DEEP_SCANLINE;
        else if (n == 8 && memcmp(t, "deeptile", 8) == 0) {
            h->part_type = EXR_PART_DEEP_TILED;
            h->tiled = 1;
        } else return EXR_ERROR_CORRUPT;
    } else {
        if (r->is_deep)
            h->part_type =
                h->tiled ? EXR_PART_DEEP_TILED : EXR_PART_DEEP_SCANLINE;
        else
            h->part_type = h->tiled ? EXR_PART_TILED : EXR_PART_SCANLINE;
    }

    if ((r->is_multipart || r->is_deep) &&
        !exr_sc_find_attr(h, "type"))
        return EXR_ERROR_CORRUPT;
    if (r->is_multipart && (!at || h->name[0] == '\0')) {
        /* `at` above is the type attribute; test name explicitly here. */
        const exr_attr *nm = exr_sc_find_attr(h, "name");
        if (!nm || nm->size == 0) return EXR_ERROR_CORRUPT;
    }
    if (!!h->tiled != (h->part_type == EXR_PART_TILED ||
                       h->part_type == EXR_PART_DEEP_TILED))
        return EXR_ERROR_CORRUPT;
    /* A tiled part (by its type, or a single-part file by the version's
     * tiled bit) needs its tile description, as in OpenEXR ("Tiled image has
     * no tile description attribute"). */
    if ((h->tiled || (r->is_tiled && !r->is_multipart)) &&
        !exr_sc_find_attr(h, "tiles"))
        return EXR_ERROR_CORRUPT;
    {
        const exr_attr *ms = exr_sc_find_attr(h, "maxSamplesPerPixel");
        if (ms && (!attr_schema(ms, "int", 4) ||
                   exr_rd_i32(rd_attr_data(ms, ms->size)) < 0))
            return EXR_ERROR_CORRUPT;
    }

    return exr_header_validate(h, !r->long_names, &part->width, &part->height,
                               NULL);
}

/* Dimensions and tile counts of one tile level. */
static exr_result tiled_level_size(const exr_int_part *p, int lx, int ly, int *w,
                                   int *h, int *nxt, int *nyt) {
    int lw = p->width, lh = p->height, i;
    int up = (p->header.rounding_mode == EXR_TILE_ROUND_UP);
    int tx = (int)p->header.tile_x_size, ty = (int)p->header.tile_y_size;
    if (p->header.level_mode == EXR_TILE_MIPMAP_LEVELS) {
        for (i = 0; i < lx; ++i) {
            lw = up ? (lw + 1) / 2 : lw / 2;
            lh = up ? (lh + 1) / 2 : lh / 2;
            if (lw < 1) lw = 1;
            if (lh < 1) lh = 1;
        }
    } else if (p->header.level_mode == EXR_TILE_RIPMAP_LEVELS) {
        for (i = 0; i < lx; ++i) { lw = up ? (lw + 1) / 2 : lw / 2; if (lw < 1) lw = 1; }
        for (i = 0; i < ly; ++i) { lh = up ? (lh + 1) / 2 : lh / 2; if (lh < 1) lh = 1; }
    }
    if (tx <= 0 || ty <= 0 || lw <= 0 || lh <= 0)
        return EXR_ERROR_CORRUPT;
    if (w) *w = lw;
    if (h) *h = lh;
    if (tx > 0 && nxt) *nxt = exr_ceil_div_pos(lw, tx);
    if (nyt) *nyt = exr_ceil_div_pos(lh, ty);
    return EXR_SUCCESS;
}

/* Total chunk count of a tiled part; also fills num_x/y_levels. */
static exr_result tiled_total_chunks(exr_int_part *p, uint32_t *out) {
    int up = (p->header.rounding_mode == EXR_TILE_ROUND_UP);
    int tx = (int)p->header.tile_x_size, ty = (int)p->header.tile_y_size;
    uint64_t total = 0;
    if (tx <= 0 || ty <= 0) return EXR_ERROR_CORRUPT;

    p->num_x_levels = 1;
    p->num_y_levels = 1;

    if (p->header.level_mode == EXR_TILE_ONE_LEVEL) {
        int nx = exr_ceil_div_pos(p->width, tx);
        int ny = exr_ceil_div_pos(p->height, ty);
        total = (uint64_t)nx * (uint64_t)ny;
    } else if (p->header.level_mode == EXR_TILE_MIPMAP_LEVELS) {
        int w = p->width, h = p->height, levels = 0;
        for (;;) {
            int nx = exr_ceil_div_pos(w, tx), ny = exr_ceil_div_pos(h, ty);
            total += (uint64_t)nx * (uint64_t)ny;
            levels++;
            if (w <= 1 && h <= 1) break;
            w = up ? (w + 1) / 2 : w / 2;
            h = up ? (h + 1) / 2 : h / 2;
            if (w < 1) w = 1;
            if (h < 1) h = 1;
        }
        p->num_x_levels = (int32_t)levels;
        p->num_y_levels = (int32_t)levels;
    } else { /* RIPMAP */
        int w = p->width, h = p->height, nxl = 1, nyl = 1, lx, ly;
        while (w > 1) { nxl++; w = up ? (w + 1) / 2 : w / 2; if (w < 1) w = 1; }
        while (h > 1) { nyl++; h = up ? (h + 1) / 2 : h / 2; if (h < 1) h = 1; }
        p->num_x_levels = (int32_t)nxl;
        p->num_y_levels = (int32_t)nyl;
        for (ly = 0; ly < nyl; ++ly)
            for (lx = 0; lx < nxl; ++lx) {
                int nxt, nyt;
                if (!EXR_OK(tiled_level_size(p, lx, ly, NULL, NULL,
                                             &nxt, &nyt)))
                    return EXR_ERROR_CORRUPT;
                total += (uint64_t)nxt * (uint64_t)nyt;
            }
    }
    if (total > 0xffffffffu) return EXR_ERROR_CORRUPT;
    *out = (uint32_t)total;
    return EXR_SUCCESS;
}

/* Number of chunks (offset-table entries) for a part. */
static exr_result part_chunk_count(exr_reader *r, exr_int_part *part,
                                   uint32_t *out_count) {
    const exr_header *h = &part->header;
    const exr_attr *cc = exr_sc_find_attr(h, "chunkCount");
    uint32_t expected;
    if (cc && !attr_schema(cc, "int", 4)) return EXR_ERROR_CORRUPT;
    if (h->part_type == EXR_PART_TILED || h->part_type == EXR_PART_DEEP_TILED) {
        /* Tiled offset tables always have an entry per tile across all levels;
         * compute it (and the level counts) directly. */
        exr_result rc = tiled_total_chunks(part, &expected);
        if (rc != EXR_SUCCESS) return rc;
        if (r->is_multipart && !cc)
            return EXR_ERROR_CORRUPT;
        if (cc && (exr_rd_i32(rd_attr_data(cc, 4)) < 0 ||
                   (uint32_t)exr_rd_i32(rd_attr_data(cc, 4)) != expected))
            return EXR_ERROR_CORRUPT;
        *out_count = expected;
        return EXR_SUCCESS;
    }
    if (h->part_type == EXR_PART_SCANLINE ||
        h->part_type == EXR_PART_DEEP_SCANLINE) {
        int lpb = exr_lines_per_block(h->compression);
        expected = (uint32_t)(((int64_t)part->height + lpb - 1) / lpb);
        if (r->is_multipart && !cc)
            return EXR_ERROR_CORRUPT;
        if (cc && (exr_rd_i32(rd_attr_data(cc, 4)) < 0 ||
                   (uint32_t)exr_rd_i32(rd_attr_data(cc, 4)) != expected))
            return EXR_ERROR_CORRUPT;
        *out_count = expected;
        return EXR_SUCCESS;
    }
    return EXR_ERROR_UNSUPPORTED;
}

/* r->parts grown to ncap slots (> parts_cap), the parsed ones moved over;
 * 0 when out of memory (r unchanged). */
__unsafe static int rd_grow_parts(exr_reader *r, int32_t ncap) {
    exr_int_part *npb = (exr_int_part *)exr_calloc(&r->alloc, (size_t)ncap,
                                                   sizeof(exr_int_part));
    if (!npb) return 0;
    if (r->parts) {
        exr_int_part *__bidi_indexable dst = __unsafe_forge_bidi_indexable(
            exr_int_part *, npb, (size_t)ncap * sizeof(exr_int_part));
        const exr_int_part *src = rd_parts(r, (size_t)r->num_parts);
        int32_t k;
        for (k = 0; k < r->num_parts; ++k) dst[k] = src[k];
        exr_free(&r->alloc, r->parts);
    }
    r->parts = npb;
    r->parts_cap = ncap;
    return 1;
}


/* Callback input: free the header prefix buffer once the headers are
 * parsed (r->mem pointed into it). */
__unsafe static void rd_drop_prefix(exr_reader *r) {
    exr_free(&r->alloc, r->prefix.data);
    r->prefix = (exr_input_buffer){0};
    r->mem = NULL; r->mem_size = 0;
}

/* An empty part slot. */
__unsafe static void rd_part_zero(exr_int_part *p) {
    memset(p, 0, sizeof(*p));
}

/* p->offsets: n zeroed entries owned by the part; 0 when out of memory. */
__unsafe static int rd_alloc_offsets(exr_reader *r, exr_int_part *p, size_t n) {
    p->offsets = (uint64_t *)exr_calloc(&r->alloc, n, sizeof(uint64_t));
    return p->offsets != NULL;
}

/* ============================================================================
 * Parse header (public)
 * ========================================================================== */

exr_result exr_reader_parse_header(exr_reader *r) {
    return exr_reader_parse(r);
}

exr_result exr_reader_parse(exr_reader *r) {
    size_t pos;
    uint32_t ver;
    int vnum;
    int32_t i;
    exr_result rc;

    if (!r) return EXR_ERROR_INVALID_ARGUMENT;
    if (r->parse_done) return r->parse_rc;
    if (r->kind == EXR_SRC_CALLBACK && r->parse_stage == 0) {
        rc = exr_source_headers(r);
        if (rc == EXR_WOULD_BLOCK) return rc;
        if (rc != EXR_SUCCESS) goto fail;
    }
    if (r->parse_stage != 0) goto offset_resume;

    if (r->mem_size < 8) { rc = EXR_ERROR_INVALID_FILE; goto fail; }
    if (exr_rd_u32(rd_mem(r, r->mem_size)) != EXR_MAGIC) {
        rc = EXR_ERROR_INVALID_FILE;
        goto fail;
    }
    ver = exr_rd_u32(rd_mem(r, r->mem_size) + 4);
    vnum = (int)(ver & 0xff);
    if (vnum < 1) { rc = EXR_ERROR_INVALID_FILE; goto fail; }
    if (vnum > EXR_VERSION_NUMBER) { rc = EXR_ERROR_UNSUPPORTED; goto fail; }
    if (ver & ~(UINT32_C(0xff) | EXR_VERSION_FLAG_TILED |
                EXR_VERSION_FLAG_LONG_NAMES | EXR_VERSION_FLAG_NON_IMAGE |
                EXR_VERSION_FLAG_MULTIPART)) {
        rc = EXR_ERROR_UNSUPPORTED; goto fail;
    }
    if ((ver & EXR_VERSION_FLAG_MULTIPART) &&
        (ver & EXR_VERSION_FLAG_TILED)) {
        rc = EXR_ERROR_CORRUPT; goto fail;
    }

    r->version_flags = ver;
    r->is_tiled = (ver & EXR_VERSION_FLAG_TILED) != 0;
    r->long_names = (ver & EXR_VERSION_FLAG_LONG_NAMES) != 0;
    r->is_deep = (ver & EXR_VERSION_FLAG_NON_IMAGE) != 0;
    r->is_multipart = (ver & EXR_VERSION_FLAG_MULTIPART) != 0;

    pos = 8;

    /* Parse part headers. */
    for (;;) {
        exr_int_part *np;
        if (r->is_multipart) {
            if (!cur_need(r->mem_size, pos, 1)) {
                rc = EXR_ERROR_CORRUPT;
                goto fail;
            }
            if (rd_mem(r, r->mem_size)[pos] == 0) {
                pos++; /* terminating empty header */
                break;
            }
        }
        if (r->num_parts >= EXR_MAX_PARTS) {
            rc = EXR_ERROR_CORRUPT;
            goto fail;
        }
        if (r->num_parts == r->parts_cap) {
            int32_t ncap;
            if (r->parts_cap >= (EXR_MAX_PARTS > 0 ? EXR_MAX_PARTS : 1024)) {
                rc = EXR_ERROR_CORRUPT;
                goto fail;
            }
            ncap = r->parts_cap ? r->parts_cap * 2 : 1;
            if (ncap <= r->parts_cap || ncap > EXR_MAX_PARTS) {
                rc = EXR_ERROR_CORRUPT;
                goto fail;
            }
            if (!rd_grow_parts(r, ncap)) {
                rc = EXR_ERROR_OUT_OF_MEMORY;
                goto fail;
            }
        }
        np = &rd_parts(r, (size_t)r->parts_cap)[r->num_parts];
        rd_part_zero(np);
        rc = parse_one_header(r, rd_mem(r, r->mem_size), r->mem_size, &pos, np);
        if (rc != EXR_SUCCESS) {
            r->num_parts++; /* so cleanup frees its attrs */
            goto fail;
        }
        rc = interpret_header(r, np);
        if (rc != EXR_SUCCESS) {
            r->num_parts++;
            goto fail;
        }
        r->num_parts++;
        if (!r->is_multipart) break;
    }

    if (r->num_parts == 0) {
        rc = EXR_ERROR_CORRUPT;
        goto fail;
    }

    if (r->is_multipart) {
        int32_t a, b;
        for (a = 0; a < r->num_parts; ++a)
            for (b = 0; b < a; ++b)
                if (rd_name_eq(rd_parts(r, (size_t)r->num_parts)[a].header.name,
                               rd_parts(r, (size_t)r->num_parts)[b].header.name)) {
                    rc = EXR_ERROR_CORRUPT; goto fail;
                }
    }

    r->header_end = pos;
    r->metadata_end = pos;
    r->parse_stage = 1;
offset_resume:
    if (r->parse_stage == 1) {
        for (i = 0; i < r->num_parts; ++i) {
            size_t bytes;
            rc = part_chunk_count(r, &rd_parts(r, (size_t)r->num_parts)[i], &rd_parts(r, (size_t)r->num_parts)[i].num_chunks);
            if (rc != EXR_SUCCESS) goto fail;
            if (exr_mul_ovf(rd_parts(r, (size_t)r->num_parts)[i].num_chunks, 8u, &bytes) ||
                exr_add_ovf(r->metadata_end, bytes, &r->metadata_end)) {
                rc = EXR_ERROR_CORRUPT; goto fail;
            }
        }
        if ((uint64_t)r->metadata_end > r->file_size) {
            rc = EXR_ERROR_CORRUPT; goto fail;
        }
        if (exr_context_max_header_bytes(rd_ctx(r)) &&
            r->metadata_end > exr_context_max_header_bytes(rd_ctx(r))) {
            rc = EXR_ERROR_LIMIT_EXCEEDED; goto fail;
        }
        r->parse_stage = 2;
    }
    if (r->kind == EXR_SRC_CALLBACK) {
        rc = exr_source_prefix(r, r->metadata_end);
        if (rc == EXR_WOULD_BLOCK) return rc;
        if (rc != EXR_SUCCESS) goto fail;
    }
    pos = r->header_end;
    /* Offset tables, in part order. */
    for (i = 0; i < r->num_parts; ++i) {
        exr_int_part *p = &rd_parts(r, (size_t)r->num_parts)[i];
        uint32_t n, k;
        size_t need;
        n = p->num_chunks;
        if (n > r->file_size / 8) {
            rc = EXR_ERROR_CORRUPT;
            goto fail;
        }
        if (exr_mul_ovf((size_t)n, 8u, &need)) {
            rc = EXR_ERROR_CORRUPT;
            goto fail;
        }
        if (!cur_need(r->mem_size, pos, need)) {
            rc = EXR_ERROR_CORRUPT;
            goto fail;
        }
        {
            uint64_t lim = exr_context_max_header_bytes(rd_ctx(r));
            uint64_t next = (uint64_t)pos + (uint64_t)need;
            if (next < (uint64_t)pos || (lim && next > lim)) {
                rc = EXR_ERROR_LIMIT_EXCEEDED; goto fail;
            }
            r->metadata_bytes = next;
        }
        if (!rd_alloc_offsets(r, p, n ? n : 1)) {
            rc = EXR_ERROR_OUT_OF_MEMORY;
            goto fail;
        }
        {
            uint64_t *ov = rd_offsets(p, n);
            const uint8_t *mv = rd_mem(r, r->mem_size);
            for (k = 0; k < n; ++k)
                ov[k] = exr_rd_u64(mv + pos + (size_t)k * 8);
        }
        p->num_chunks = n;
        pos += need;
    }

    for (i = 0; i < r->num_parts; ++i) {
        exr_int_part *p = &rd_parts(r, (size_t)r->num_parts)[i];
        uint32_t k;
        for (k = 0; k < p->num_chunks; ++k) {
            uint64_t off = rd_offsets(p, p->num_chunks)[k];
            if (off < (uint64_t)pos || off >= r->file_size) {
                rc = EXR_ERROR_CORRUPT; goto fail;
            }
        }
    }

    if (r->kind == EXR_SRC_CALLBACK) {
        rd_drop_prefix(r);
    }
    r->parsed = 1;
    r->parse_done = 1;
    r->parse_rc = EXR_SUCCESS;
    return EXR_SUCCESS;

fail:
    reader_free_parts(r);
    if (rc != EXR_WOULD_BLOCK) {
        r->parse_done = 1;
        r->parse_rc = rc;
    }
    return rc;
}

int32_t exr_reader_num_parts(const exr_reader *r) {
    return (r && r->parsed) ? r->num_parts : 0;
}

const exr_header *_Nullable exr_reader_part_header(const exr_reader *r, int32_t part) {
    if (!r || !r->parsed || part < 0 || part >= r->num_parts) return NULL;
    return &rd_parts(r, (size_t)r->num_parts)[part].header;
}

/* ============================================================================
 * Scanline read
 * ========================================================================== */

static int nsamp(int64_t lo, int64_t hi, int s) {
    return exr_num_samples(lo, hi, s);
}

static exr_result check_flat_output_limit(const exr_reader *r,
                                          const exr_header *h, int x0, int y0,
                                          int width, int height) {
    uint64_t limit = exr_reader_image_limit(r);
    size_t bytes;
    exr_result rc = exr_flat_planes_size(h, x0, y0, width, height, &bytes);
    if (rc != EXR_SUCCESS) return rc;
    if (limit && (uint64_t)bytes > limit) return EXR_ERROR_LIMIT_EXCEEDED;
    return EXR_SUCCESS;
}

/* Per-channel sampled width/height of a part's data window. */
static void channel_dims(const exr_header *h, int c, int *cw, int *ch_) {
    int xs = rd_ch(h, c)[0].x_sampling, ys = rd_ch(h, c)[0].y_sampling;
    *cw = nsamp(h->data_window.min_x, h->data_window.max_x, xs);
    *ch_ = nsamp(h->data_window.min_y, h->data_window.max_y, ys);
}

/* Scatter one decompressed scanline block into the planar channel buffers. */
static exr_result scatter_scanline_block(const exr_header *h, const exr_part *out,
                                         int32_t y0, int32_t nlines,
                                         const uint8_t *__counted_by(block_size) block,
                                         size_t block_size) {
    int xmin = h->data_window.min_x, xmax = h->data_window.max_x;
    int ymin = h->data_window.min_y;
    size_t off = 0;
    int line, c;
    for (line = 0; line < nlines; ++line) {
        int yy = y0 + line;
        for (c = 0; c < h->num_channels; ++c) {
            int xs = rd_ch(h, c)[0].x_sampling, ys = rd_ch(h, c)[0].y_sampling;
            size_t ps = exr_pixel_size(rd_ch(h, c)[0].pixel_type);
            int nx, row, cw, ch_;
            size_t bytes;
            if ((yy % ys) != 0) continue;
            nx = nsamp(xmin, xmax, xs);
            if (nx <= 0) continue;
            channel_dims(h, c, &cw, &ch_);
            row = nsamp(ymin, yy, ys) - 1;
            if (row < 0 || row >= ch_) return EXR_ERROR_CORRUPT;
            bytes = (size_t)nx * ps;
            if (off + bytes > block_size) return EXR_ERROR_CORRUPT;
            memcpy(rd_plane(out, c) + (size_t)row * (size_t)cw * ps,
                   block + off, bytes);
            off += bytes;
        }
    }
    return EXR_SUCCESS;
}

#if defined(EXR_USE_THREADS)
/* Decode a single scanline chunk into the (pre-allocated) output planes, using
 * a private scratch buffer. Self-contained so it can run on any worker thread;
 * chunks write disjoint output rows, so no locking is needed. */
static exr_result decode_scanline_chunk(exr_reader *r, exr_int_part *p,
                                        int32_t part_idx, exr_part *out,
                                        uint32_t ci) {
    const exr_allocator *a = &r->alloc;
    const exr_header *h = &p->header;
    int lpb = exr_lines_per_block(h->compression);
    int ymin = h->data_window.min_y, ymax = h->data_window.max_y;
    uint64_t off = rd_offsets(p, p->num_chunks)[ci];
    const uint8_t *hdr, *cdata;
    int32_t y0, data_size, nlines;
    size_t hdr_size = r->is_multipart ? 12 : 8;
    size_t want, dst_size;
    exr_codec_ctx ctx = {0};
    uint8_t *_Owned _Nullable block;
    exr_result rc;

    hdr = rd_fetch(r, off, hdr_size, &rc);
    if (!hdr) return rc;
    if (r->is_multipart) {
        if (exr_rd_i32(hdr) != part_idx) return EXR_ERROR_CORRUPT;
        hdr += 4;
    }
    y0 = exr_rd_i32(hdr);
    data_size = exr_rd_i32(hdr + 4);
    if (data_size < 0 || y0 < ymin || y0 > ymax ||
        (int64_t)y0 != (int64_t)ymin + (int64_t)ci * lpb)
        return EXR_ERROR_CORRUPT;
    nlines = lpb;
    if (nlines > ymax - y0 + 1) nlines = ymax - y0 + 1;

    rc = exr_sc_block_size(h, h->data_window.min_x, y0, p->width, nlines,
                                     &dst_size);
    if (rc != EXR_SUCCESS) return rc;
    if (exr_add_ovf((size_t)off, hdr_size, &want)) return EXR_ERROR_CORRUPT;
    cdata = rd_fetch(r, want, (size_t)data_size, &rc);
    if (!cdata) return rc;

    block = exr_safec_malloc_u8(a, dst_size);
    if (!block) return EXR_ERROR_OUT_OF_MEMORY;
    rd_ctx_init(&ctx, r, h, h->data_window.min_x, y0, p->width, nlines);
    rc = exr_decompress_block(&ctx, cdata, (size_t)data_size, block, dst_size);
    if (EXR_OK(rc))
        rc = scatter_scanline_block(h, out, y0, nlines, block, dst_size);
    exr_safec_free(a, block);
    return rc;
}

typedef struct {
    exr_reader *_Unchecked r;
    exr_int_part *_Unchecked p;
    int32_t part_idx;
    exr_part *_Unchecked out;
    exr_result *_Unchecked rc; /* per-chunk results, p->num_chunks entries */
} scanline_job_ctx;

__unsafe static void decode_scanline_job(void *vctx, int job) {
    scanline_job_ctx *jc = (scanline_job_ctx *)vctx;
    uint32_t ci = (uint32_t)job;
    __unsafe_forge_bidi_indexable(exr_result *, jc->rc,
                                  jc->p->num_chunks * sizeof(exr_result))[ci] =
        decode_scanline_chunk(jc->r, jc->p, jc->part_idx, jc->out, ci);
}
/* Jobs 0..n-1 on the thread pool (c outlives the call). */
__unsafe static void rd_run_scanline_jobs(scanline_job_ctx *c, int n) {
    exr_parallel_for(exr_get_num_threads(), n, decode_scanline_job, c);
}
#endif /* EXR_USE_THREADS */

static exr_result read_scanline_part(exr_reader *r, exr_int_part *p,
                                     int32_t part_idx, exr_part *out) {
    const exr_allocator *a = &r->alloc;
    const exr_header *h = &p->header;
    int lpb = exr_lines_per_block(h->compression);
    int ymin = h->data_window.min_y, ymax = h->data_window.max_y;
    uint8_t *_Owned _Nullable block = NULL;
    size_t block_cap = 0;
    exr_result rc = EXR_SUCCESS;
    uint32_t ci;

    /* allocate planar channel buffers from one block */
    rc = exr_flat_planes_alloc(a, h, h->data_window.min_x, h->data_window.min_y,
                           p->width, p->height, out);
    if (rc != EXR_SUCCESS) return rc;

#if defined(EXR_USE_THREADS)
    /* Parallel path: only for fully-in-memory sources (concurrent fetch is a
     * read-only pointer return) with more than one chunk. */
    if (exr_get_num_threads() > 1 && p->num_chunks > 1 &&
        r->kind == EXR_SRC_MEMORY) {
        exr_result *_Owned _Nullable rcs = rd_alloc_rc(a, p->num_chunks);
        if (rcs) {
            uint32_t k;
            exr_result first = EXR_SUCCESS;
            /* Lazy global tables are built once under exr_once, so every
             * chunk can go to the workers. */
            {
                scanline_job_ctx jc;
                jc.r = r; jc.p = p; jc.part_idx = part_idx; jc.out = out;
                jc.rc = rcs;
                r->codec_threads = rd_inner_threads(p->num_chunks);
                rd_run_scanline_jobs(&jc, (int)p->num_chunks);
                r->codec_threads = 0;
            }
            for (k = 0; k < p->num_chunks; ++k)
                if (!EXR_OK(rcs[k])) { first = rcs[k]; break; }
            exr_safec_free(a, rcs);
            return first;
        }
        /* allocation failed -> fall through to the serial path */
    }
#endif

    for (ci = 0; ci < p->num_chunks; ++ci) {
        uint64_t off = rd_offsets(p, p->num_chunks)[ci];
        const uint8_t *hdr;
        int32_t y0, data_size, nlines;
        size_t hdr_size = r->is_multipart ? 12 : 8; /* [part]+y+size */
        size_t want;
        const uint8_t *cdata;
        size_t dst_size;
        exr_codec_ctx ctx = {0};

        hdr = rd_fetch(r, off, hdr_size, &rc);
        if (!hdr) goto done;
        if (r->is_multipart) {
            if (exr_rd_i32(hdr) != part_idx) {
                rc = EXR_ERROR_CORRUPT;
                goto done;
            }
            hdr += 4;
        }
        y0 = exr_rd_i32(hdr);
        data_size = exr_rd_i32(hdr + 4);
        if (data_size < 0 || y0 < ymin || y0 > ymax ||
            (int64_t)y0 != (int64_t)ymin + (int64_t)ci * lpb) {
            rc = EXR_ERROR_CORRUPT;
            goto done;
        }
        nlines = lpb;
        if (nlines > ymax - y0 + 1) nlines = ymax - y0 + 1;

        rc = exr_sc_block_size(h, h->data_window.min_x, y0, p->width, nlines,
                               &dst_size);
        if (rc != EXR_SUCCESS) goto done;

        if (exr_add_ovf((size_t)off, hdr_size, &want)) {
            rc = EXR_ERROR_CORRUPT;
            goto done;
        }
        cdata = rd_fetch(r, want, (size_t)data_size, &rc);
        if (!cdata) goto done;

        if (!block || dst_size > block_cap) {
            exr_safec_free(a, block);
            block = exr_safec_malloc_u8(a, dst_size);
            if (!block) {
                rc = EXR_ERROR_OUT_OF_MEMORY;
                goto done;
            }
            block_cap = dst_size;
        }

        rd_ctx_init(&ctx, r, h, h->data_window.min_x, y0, p->width, nlines);
        rc = exr_decompress_block(&ctx, cdata, (size_t)data_size, block,
                                  dst_size);
        if (rc != EXR_SUCCESS) goto done;

        rc = scatter_scanline_block(h, out, y0, nlines, block, dst_size);
        if (rc != EXR_SUCCESS) goto done;
    }

done:
    exr_safec_free(a, block);
    return rc;
}

/* Scatter one decompressed tile block into the planar channel buffers. */
static exr_result scatter_tile_block(const exr_header *h, const exr_part *out,
                                     int abs_x0, int abs_y0, int tile_w,
                                     int tile_h,
                                     const uint8_t *__counted_by(block_size) block,
                                     size_t block_size) {
    int xmin = h->data_window.min_x, ymin = h->data_window.min_y;
    size_t off = 0;
    int row, c;
    for (row = 0; row < tile_h; ++row) {
        int yy = abs_y0 + row;
        for (c = 0; c < h->num_channels; ++c) {
            int xs = rd_ch(h, c)[0].x_sampling, ys = rd_ch(h, c)[0].y_sampling;
            size_t ps = exr_pixel_size(rd_ch(h, c)[0].pixel_type);
            int tnx, cw, ch_, ch_row, ch_col;
            size_t bytes;
            if ((yy % ys) != 0) continue;
            tnx = nsamp(abs_x0, (int64_t)abs_x0 + tile_w - 1, xs);
            if (tnx <= 0) continue;
            channel_dims(h, c, &cw, &ch_);
            ch_row = nsamp(ymin, yy, ys) - 1;
            ch_col = nsamp(xmin, (int64_t)abs_x0 - 1, xs);
            if (ch_row < 0 || ch_row >= ch_) return EXR_ERROR_CORRUPT;
            if (ch_col < 0 || ch_col + tnx > cw) return EXR_ERROR_CORRUPT;
            bytes = (size_t)tnx * ps;
            if (off + bytes > block_size) return EXR_ERROR_CORRUPT;
            memcpy(rd_plane(out, c) + ((size_t)ch_row * cw + ch_col) * ps,
                   block + off, bytes);
            off += bytes;
        }
    }
    return EXR_SUCCESS;
}

#if defined(EXR_USE_THREADS)
/* Decode a single level-0 tile (chunk index idx, grid width nxt) into the
 * output planes with a private scratch buffer; tiles write disjoint regions. */
static exr_result decode_tile_chunk(exr_reader *r, exr_int_part *p,
                                    int32_t part_idx, exr_part *out, int nxt,
                                    uint32_t idx) {
    const exr_allocator *a = &r->alloc;
    const exr_header *h = &p->header;
    int tx = (int)h->tile_x_size, ty = (int)h->tile_y_size;
    int txi = (int)(idx % (uint32_t)nxt);
    int tyi = (int)(idx / (uint32_t)nxt);
    uint64_t off = rd_offsets(p, p->num_chunks)[idx];
    const uint8_t *hdr, *cdata;
    size_t hdr_size = r->is_multipart ? 24 : 20;
    int32_t htx, hty, hlx, hly, dsize;
    int x0, y0, tile_w, tile_h, abs_x0, abs_y0;
    size_t dst_size, want;
    exr_codec_ctx ctx = {0};
    uint8_t *_Owned _Nullable block;
    exr_result rc;

    hdr = rd_fetch(r, off, hdr_size, &rc);
    if (!hdr) return rc;
    if (r->is_multipart) {
        if (exr_rd_i32(hdr) != part_idx) return EXR_ERROR_CORRUPT;
        hdr += 4;
    }
    htx = exr_rd_i32(hdr);
    hty = exr_rd_i32(hdr + 4);
    hlx = exr_rd_i32(hdr + 8);
    hly = exr_rd_i32(hdr + 12);
    dsize = exr_rd_i32(hdr + 16);
    if (hlx != 0 || hly != 0 || htx != txi || hty != tyi || dsize < 0)
        return EXR_ERROR_CORRUPT;
    x0 = txi * tx;
    y0 = tyi * ty;
    tile_w = (tx < p->width - x0) ? tx : (p->width - x0);
    tile_h = (ty < p->height - y0) ? ty : (p->height - y0);
    abs_x0 = h->data_window.min_x + x0;
    abs_y0 = h->data_window.min_y + y0;
    rc = exr_sc_block_size(h, abs_x0,
                                     abs_y0, tile_w, tile_h, &dst_size);
    if (rc != EXR_SUCCESS) return rc;
    if (exr_add_ovf((size_t)off, hdr_size, &want)) return EXR_ERROR_CORRUPT;
    cdata = rd_fetch(r, want, (size_t)dsize, &rc);
    if (!cdata) return rc;
    block = exr_safec_malloc_u8(a, dst_size);
    if (!block) return EXR_ERROR_OUT_OF_MEMORY;
    rd_ctx_init(&ctx, r, h, abs_x0, abs_y0, tile_w, tile_h);
    rc = exr_decompress_block(&ctx, cdata, (size_t)dsize, block, dst_size);
    if (EXR_OK(rc))
        rc = scatter_tile_block(h, out, abs_x0, abs_y0, tile_w, tile_h,
                                block, dst_size);
    exr_safec_free(a, block);
    return rc;
}

typedef struct {
    exr_reader *_Unchecked r;
    exr_int_part *_Unchecked p;
    int32_t part_idx;
    exr_part *_Unchecked out;
    int nxt;
    exr_result *_Unchecked rc; /* p->num_chunks entries */
} tile_job_ctx;

__unsafe static void decode_tile_job(void *vctx, int job) {
    tile_job_ctx *jc = (tile_job_ctx *)vctx;
    uint32_t idx = (uint32_t)job;
    __unsafe_forge_bidi_indexable(exr_result *, jc->rc,
                                  jc->p->num_chunks * sizeof(exr_result))[idx] =
        decode_tile_chunk(jc->r, jc->p, jc->part_idx, jc->out, jc->nxt, idx);
}
/* Jobs 0..n-1 on the thread pool (c outlives the call). */
__unsafe static void rd_run_tile_jobs(tile_job_ctx *c, int n) {
    exr_parallel_for(exr_get_num_threads(), n, decode_tile_job, c);
}
#endif /* EXR_USE_THREADS */

static exr_result read_tiled_part(exr_reader *r, exr_int_part *p,
                                  int32_t part_idx, exr_part *out) {
    const exr_allocator *a = &r->alloc;
    const exr_header *h = &p->header;
    int tx = (int)h->tile_x_size, ty = (int)h->tile_y_size;
    int nxt, nyt, txi, tyi;
    uint8_t *_Owned _Nullable block = NULL;
    size_t block_cap = 0;
    exr_result rc = EXR_SUCCESS;

    if (tx <= 0 || ty <= 0) return EXR_ERROR_CORRUPT;
    nxt = exr_ceil_div_pos(p->width, tx);
    nyt = exr_ceil_div_pos(p->height, ty);
    /* For ONE_LEVEL the chunk count must match the grid exactly. For
     * mipmap/ripmap the caller must use exr_reader_read_tile() for non-zero
     * levels; read_tiled_part reads only level 0. */
    if (h->level_mode == EXR_TILE_ONE_LEVEL &&
        p->num_chunks != (uint32_t)nxt * (uint32_t)nyt)
        return EXR_ERROR_CORRUPT;

    rc = exr_flat_planes_alloc(a, h, h->data_window.min_x, h->data_window.min_y,
                           p->width, p->height, out);
    if (rc != EXR_SUCCESS) return rc;

#if defined(EXR_USE_THREADS)
    /* Parallel path for single-level tiled, fully-in-memory sources only. */
    if (exr_get_num_threads() > 1 && p->num_chunks > 1 &&
        r->kind == EXR_SRC_MEMORY &&
        p->num_chunks == (uint32_t)nxt * (uint32_t)nyt) {
        exr_result *_Owned _Nullable rcs = rd_alloc_rc(a, p->num_chunks);
        if (rcs) {
            uint32_t k;
            exr_result first = EXR_SUCCESS;
            /* Lazy global tables are built once under exr_once, so every
             * tile can go to the workers. */
            {
                tile_job_ctx jc;
                jc.r = r; jc.p = p; jc.part_idx = part_idx; jc.out = out;
                jc.nxt = nxt; jc.rc = rcs;
                r->codec_threads = rd_inner_threads(p->num_chunks);
                rd_run_tile_jobs(&jc, (int)p->num_chunks);
                r->codec_threads = 0;
            }
            for (k = 0; k < p->num_chunks; ++k)
                if (!EXR_OK(rcs[k])) { first = rcs[k]; break; }
            exr_safec_free(a, rcs);
            return first;
        }
    }
#endif

    for (tyi = 0; tyi < nyt; ++tyi) {
        for (txi = 0; txi < nxt; ++txi) {
            uint32_t idx = (uint32_t)tyi * (uint32_t)nxt + (uint32_t)txi;
            uint64_t off;
            const uint8_t *hdr, *cdata;
            size_t hdr_size = r->is_multipart ? 24 : 20;
            int32_t htx, hty, hlx, hly, dsize;
            int x0, y0, tile_w, tile_h, abs_x0, abs_y0;
            size_t dst_size, want;
            exr_codec_ctx ctx = {0};

            if (idx >= p->num_chunks) { rc = EXR_ERROR_CORRUPT; goto done; }
            off = rd_offsets(p, p->num_chunks)[idx];
            hdr = rd_fetch(r, off, hdr_size, &rc);
            if (!hdr) goto done;
            if (r->is_multipart) {
                if (exr_rd_i32(hdr) != part_idx) { rc = EXR_ERROR_CORRUPT; goto done; }
                hdr += 4;
            }
            htx = exr_rd_i32(hdr);
            hty = exr_rd_i32(hdr + 4);
            hlx = exr_rd_i32(hdr + 8);
            hly = exr_rd_i32(hdr + 12);
            dsize = exr_rd_i32(hdr + 16);
            if (hlx != 0 || hly != 0 || htx != txi || hty != tyi || dsize < 0) {
                rc = EXR_ERROR_CORRUPT;
                goto done;
            }

            x0 = txi * tx;
            y0 = tyi * ty;
            tile_w = (tx < p->width - x0) ? tx : (p->width - x0);
            tile_h = (ty < p->height - y0) ? ty : (p->height - y0);
            abs_x0 = h->data_window.min_x + x0;
            abs_y0 = h->data_window.min_y + y0;

            rc = exr_sc_block_size(h, abs_x0, abs_y0, tile_w, tile_h,
                                             &dst_size);
            if (rc != EXR_SUCCESS) goto done;

            if (exr_add_ovf((size_t)off, hdr_size, &want)) { rc = EXR_ERROR_CORRUPT; goto done; }
            cdata = rd_fetch(r, want, (size_t)dsize, &rc);
            if (!cdata) goto done;

            if (!block || dst_size > block_cap) {
                exr_safec_free(a, block);
                block = exr_safec_malloc_u8(a, dst_size);
                if (!block) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
                block_cap = dst_size;
            }

            rd_ctx_init(&ctx, r, h, abs_x0, abs_y0, tile_w, tile_h);
            rc = exr_decompress_block(&ctx, cdata, (size_t)dsize, block, dst_size);
            if (rc != EXR_SUCCESS) goto done;

            rc = scatter_tile_block(h, out, abs_x0, abs_y0, tile_w,
                                    tile_h, block, dst_size);
            if (rc != EXR_SUCCESS) goto done;
        }
    }

done:
    exr_safec_free(a, block);
    return rc;
}

exr_result exr_reader_read_part(exr_reader *r, int32_t part, exr_part *out) {
    return exr_reader_read_part_core(r, part, out);
}

exr_result exr_reader_read_part_core(exr_reader *r, int32_t part,
                                              exr_part *out) {
    exr_int_part *p;
    exr_result rc;
    if (!r || !out) return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_reader_parse(r);
    if (rc != EXR_SUCCESS) return rc; /* propagate EXR_WOULD_BLOCK / error */
    if (part < 0 || part >= r->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    p = &rd_parts(r, (size_t)r->num_parts)[part];
    if (r->kind == EXR_SRC_CALLBACK)
        return exr_source_read_part(r, part, 0, 0, 0, 0, 0, out);

    if (p->header.part_type == EXR_PART_SCANLINE ||
        p->header.part_type == EXR_PART_TILED) {
        rc = check_flat_output_limit(r, &p->header,
                                     p->header.data_window.min_x,
                                     p->header.data_window.min_y,
                                     p->width, p->height);
        if (rc != EXR_SUCCESS) return rc;
    }

    exr_sc_part_zero(out);
    rc = exr_header_copy(&r->alloc, &out->header, &p->header);
    if (rc != EXR_SUCCESS) return rc;
    out->width = p->width;
    out->height = p->height;

    switch (p->header.part_type) {
    case EXR_PART_SCANLINE:
        rc = read_scanline_part(r, p, part, out);
        break;
    case EXR_PART_TILED:
        rc = read_tiled_part(r, p, part, out);
        break;
    case EXR_PART_DEEP_SCANLINE:
        rc = exr_read_deep_scanline_part(r, p, part, out);
        break;
    case EXR_PART_DEEP_TILED:
        rc = exr_read_deep_tiled_part(r, p, part, out);
        break;
    default:
        rc = EXR_ERROR_UNSUPPORTED;
        break;
    }
    if (rc != EXR_SUCCESS) exr_part_free(&r->alloc, out); /* on error, out owns nothing */
    return rc;
}

exr_result exr_reader_read_scanlines(exr_reader *r, int32_t part,
                                     int32_t y_start, int32_t y_count,
                                     exr_part *out) {
    exr_int_part *p;
    const exr_header *h;
    const exr_allocator *a;
    int lpb, ymin, ymax, y_end, c, blk, first_blk, last_blk;
    uint8_t *_Owned _Nullable block = NULL;
    size_t block_cap = 0;
    exr_result rc;

    if (!r || !out) return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_reader_parse(r);
    if (rc != EXR_SUCCESS) return rc;
    if (part < 0 || part >= r->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    p = &rd_parts(r, (size_t)r->num_parts)[part];
    h = &p->header;
    a = &r->alloc;
    if (h->part_type != EXR_PART_SCANLINE)
        return exr_reader_read_part(r, part, out); /* only scanline is partial */

    if (r->kind == EXR_SRC_CALLBACK)
        return exr_source_read_part(r, part, 1, y_start, y_count, 0, 0, out);
    ymin = h->data_window.min_y;
    ymax = h->data_window.max_y;
    if (y_count <= 0 || y_start < ymin ||
        (int64_t)y_start + y_count - 1 > ymax)
        return EXR_ERROR_INVALID_ARGUMENT;
    y_end = (int)((int64_t)y_start + y_count - 1);

    rc = check_flat_output_limit(r, h, h->data_window.min_x, y_start,
                                 p->width, y_count);
    if (rc != EXR_SUCCESS) return rc;

    exr_sc_part_zero(out);
    rc = exr_header_copy(a, &out->header, h);
    if (rc != EXR_SUCCESS) return rc;
    out->width = p->width;
    out->height = y_count;
    out->header.data_window.min_y = y_start;
    out->header.data_window.max_y = y_end;

    /* cw/ch per channel for use in the scatter loop below. */
    int *_Owned _Nullable chans = rd_alloc_int(a, exr_sc_num_channels(h));
    int *_Owned _Nullable cws = rd_alloc_int(a, exr_sc_num_channels(h));
    if (!chans || !cws) { rc = EXR_ERROR_OUT_OF_MEMORY; goto fail; }

    rc = exr_flat_planes_alloc(a, h, h->data_window.min_x, y_start, p->width,
                           y_count, out);
    if (rc != EXR_SUCCESS) goto fail;
    for (c = 0; c < h->num_channels; ++c) {
        int xs = rd_ch(h, c)[0].x_sampling, ys = rd_ch(h, c)[0].y_sampling;
        int cw = nsamp(h->data_window.min_x, h->data_window.max_x, xs);
        int ch = nsamp(y_start, y_end, ys);
        if (cw < 0) cw = 0;
        if (ch < 0) ch = 0;
        chans[c] = ch;
        cws[c] = cw;
    }

    lpb = exr_lines_per_block(h->compression);
    first_blk = (y_start - ymin) / lpb;
    last_blk = (y_end - ymin) / lpb;
    for (blk = first_blk; blk <= last_blk; ++blk) {
        uint64_t off;
        const uint8_t *hdr, *cdata;
        size_t hdr_size = r->is_multipart ? 12 : 8;
        int32_t y0, data_size, nlines, line;
        size_t dst_size, want, boff;
        exr_codec_ctx ctx = {0};

        if ((uint32_t)blk >= p->num_chunks) { rc = EXR_ERROR_CORRUPT; goto fail; }
        off = rd_offsets(p, p->num_chunks)[blk];
        hdr = rd_fetch(r, off, hdr_size, &rc);
        if (!hdr) goto fail;
        if (r->is_multipart) {
            if (exr_rd_i32(hdr) != part) { rc = EXR_ERROR_CORRUPT; goto fail; }
            hdr += 4;
        }
        y0 = exr_rd_i32(hdr);
        data_size = exr_rd_i32(hdr + 4);
        if (data_size < 0 || y0 < ymin || y0 > ymax ||
            (int64_t)y0 != (int64_t)ymin + (int64_t)blk * lpb) {
            rc = EXR_ERROR_CORRUPT; goto fail;
        }
        nlines = lpb;
        if (nlines > ymax - y0 + 1) nlines = ymax - y0 + 1;

        rc = exr_sc_block_size(h, h->data_window.min_x, y0, p->width,
                                         nlines, &dst_size);
        if (rc != EXR_SUCCESS) goto fail;
        if (exr_add_ovf((size_t)off, hdr_size, &want)) { rc = EXR_ERROR_CORRUPT; goto fail; }
        cdata = rd_fetch(r, want, (size_t)data_size, &rc);
        if (!cdata) goto fail;
        if (!block || dst_size > block_cap) {
            exr_safec_free(a, block);
            block = exr_safec_malloc_u8(a, dst_size);
            if (!block) { rc = EXR_ERROR_OUT_OF_MEMORY; goto fail; }
            block_cap = dst_size;
        }
        rd_ctx_init(&ctx, r, h, h->data_window.min_x, y0, p->width, nlines);
        rc = exr_decompress_block(&ctx, cdata, (size_t)data_size, block, dst_size);
        if (rc != EXR_SUCCESS) goto fail;

        /* scatter only rows within [y_start, y_end] into the output */
        boff = 0;
        for (line = 0; line < nlines; ++line) {
            int yy = y0 + line;
            for (c = 0; c < h->num_channels; ++c) {
                int xs = rd_ch(h, c)[0].x_sampling, ys = rd_ch(h, c)[0].y_sampling;
                size_t ps = exr_pixel_size(rd_ch(h, c)[0].pixel_type);
                int nx, cw, row;
                size_t bytes;
                if ((yy % ys) != 0) continue;
                nx = nsamp(h->data_window.min_x, h->data_window.max_x, xs);
                if (nx <= 0) continue;
                cw = nx;
                bytes = (size_t)nx * ps;
                if (boff + bytes > dst_size) { rc = EXR_ERROR_CORRUPT; goto fail; }
                if (yy >= y_start && yy <= y_end) {
                    row = nsamp(y_start, yy, ys) - 1;
                    if (row < 0 || row >= chans[c]) { rc = EXR_ERROR_CORRUPT; goto fail; }
                    memcpy(rd_plane(out, c) + (size_t)row * cw * ps,
                           block + boff, bytes);
                }
                boff += bytes;
            }
        }
    }
    rc = exr_header_crop(a, &out->header, out->header.data_window);
    if (rc != EXR_SUCCESS) goto fail;
    exr_safec_free(a, block);
    exr_safec_free(a, chans);
    exr_safec_free(a, cws);
    return EXR_SUCCESS;

fail:
    exr_safec_free(a, block);
    exr_safec_free(a, chans);
    exr_safec_free(a, cws);
    exr_part_free(a, out); /* on error, out owns nothing */
    return rc;
}

/* Offset-table index of a tile (tx,ty) at level (lx,ly). */
static uint32_t tile_index(const exr_int_part *p, int tx, int ty, int lx, int ly) {
    uint64_t index = 0;
    int l, nxt, nyt, mode = p->header.level_mode;
    if (mode == EXR_TILE_MIPMAP_LEVELS) {
        for (l = 0; l < lx; ++l) {
            if (!EXR_OK(tiled_level_size(p, l, l, NULL, NULL, &nxt, &nyt)))
                return (uint32_t)p->num_chunks;
            index += (uint64_t)nxt * (uint64_t)nyt;
        }
        if (!EXR_OK(tiled_level_size(p, lx, ly, NULL, NULL, &nxt, NULL)))
            return (uint32_t)p->num_chunks;
        index += (uint64_t)ty * (uint64_t)nxt + (uint64_t)tx;
    } else if (mode == EXR_TILE_RIPMAP_LEVELS) {
        int yy, xx;
        for (yy = 0; yy < ly; ++yy)
            for (xx = 0; xx < p->num_x_levels; ++xx) {
                if (!EXR_OK(tiled_level_size(p, xx, yy, NULL, NULL, &nxt, &nyt)))
                    return (uint32_t)p->num_chunks;
                index += (uint64_t)nxt * (uint64_t)nyt;
            }
        for (xx = 0; xx < lx; ++xx) {
            if (!EXR_OK(tiled_level_size(p, xx, ly, NULL, NULL, &nxt, &nyt)))
                return (uint32_t)p->num_chunks;
            index += (uint64_t)nxt * (uint64_t)nyt;
        }
        if (!EXR_OK(tiled_level_size(p, lx, ly, NULL, NULL, &nxt, NULL)))
            return (uint32_t)p->num_chunks;
        index += (uint64_t)ty * (uint64_t)nxt + (uint64_t)tx;
    } else {
        if (!EXR_OK(tiled_level_size(p, 0, 0, NULL, NULL, &nxt, NULL)))
            return (uint32_t)p->num_chunks;
        index = (uint64_t)ty * (uint64_t)nxt + (uint64_t)tx;
    }
    if (index >= (uint64_t)p->num_chunks) return (uint32_t)p->num_chunks;
    return (uint32_t)index;
}

exr_result exr_reader_tile_index(const exr_int_part *p, int tx, int ty,
                                  int lx, int ly, uint32_t *index) {
    int nxt, nyt;
    exr_result rc;
    if (!p || !index || !p->header.tiled || lx < 0 || ly < 0 ||
        lx >= p->num_x_levels || ly >= p->num_y_levels ||
        (p->header.level_mode == EXR_TILE_MIPMAP_LEVELS && lx != ly))
        return EXR_ERROR_INVALID_ARGUMENT;
    rc = tiled_level_size(p, lx, ly, NULL, NULL, &nxt, &nyt);
    if (rc != EXR_SUCCESS) return rc;
    if (tx < 0 || ty < 0 || tx >= nxt || ty >= nyt)
        return EXR_ERROR_INVALID_ARGUMENT;
    *index = tile_index(p, tx, ty, lx, ly);
    return *index < p->num_chunks ? EXR_SUCCESS : EXR_ERROR_CORRUPT;
}

exr_result exr_reader_read_tile(exr_reader *r, int32_t part, int32_t tile_x,
                                int32_t tile_y, int32_t level_x, int32_t level_y,
                                exr_part *out) {
    exr_int_part *p;
    const exr_header *h;
    const exr_allocator *a;
    int lw, lh, nxt, nyt, tw, th, abs_x0, abs_y0, c, line;
    int tx, ty;
    uint32_t idx;
    uint64_t off;
    const uint8_t *hdr, *cdata;
    size_t hdr_size, dst_size, want, boff;
    int32_t data_size;
    uint8_t *_Owned _Nullable block = NULL;
    exr_codec_ctx ctx = {0};
    exr_result rc;

    if (!r || !out) return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_reader_parse(r);
    if (rc != EXR_SUCCESS) return rc;
    if (part < 0 || part >= r->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    p = &rd_parts(r, (size_t)r->num_parts)[part];
    h = &p->header;
    a = &r->alloc;
    if (h->part_type != EXR_PART_TILED) return EXR_ERROR_INVALID_ARGUMENT;
    if (r->kind == EXR_SRC_CALLBACK)
        return exr_source_read_part(r, part, 2, tile_x, tile_y, level_x, level_y, out);
    if (level_x < 0 || level_x >= p->num_x_levels || level_y < 0 ||
        level_y >= p->num_y_levels)
        return EXR_ERROR_INVALID_ARGUMENT;

    rc = tiled_level_size(p, level_x, level_y, &lw, &lh, &nxt, &nyt);
    if (rc != EXR_SUCCESS) return rc;
    if (tile_x < 0 || tile_x >= nxt || tile_y < 0 || tile_y >= nyt)
        return EXR_ERROR_INVALID_ARGUMENT;
    tx = (int)h->tile_x_size;
    ty = (int)h->tile_y_size;
    tw = (tx < lw - tile_x * tx) ? tx : (lw - tile_x * tx);
    th = (ty < lh - tile_y * ty) ? ty : (lh - tile_y * ty);
    abs_x0 = h->data_window.min_x + tile_x * tx;
    abs_y0 = h->data_window.min_y + tile_y * ty;

    rc = check_flat_output_limit(r, h, abs_x0, abs_y0, tw, th);
    if (rc != EXR_SUCCESS) return rc;

    rc = exr_reader_tile_index(p, tile_x, tile_y, level_x, level_y, &idx);
    if (rc != EXR_SUCCESS) return rc;
    off = rd_offsets(p, p->num_chunks)[idx];
    hdr_size = r->is_multipart ? 24 : 20;
    hdr = rd_fetch(r, off, hdr_size, &rc);
    if (!hdr) return rc;
    if (r->is_multipart) {
        if (exr_rd_i32(hdr) != part) return EXR_ERROR_CORRUPT;
        hdr += 4;
    }
    if (exr_rd_i32(hdr) != tile_x || exr_rd_i32(hdr + 4) != tile_y ||
        exr_rd_i32(hdr + 8) != level_x || exr_rd_i32(hdr + 12) != level_y)
        return EXR_ERROR_CORRUPT;
    data_size = exr_rd_i32(hdr + 16);
    if (data_size < 0) return EXR_ERROR_CORRUPT;

    exr_sc_part_zero(out);
    rc = exr_header_copy(a, &out->header, h);
    if (rc != EXR_SUCCESS) return rc;
    out->width = tw;
    out->height = th;
    out->header.data_window.min_x = abs_x0;
    out->header.data_window.min_y = abs_y0;
    out->header.data_window.max_x = abs_x0 + (tw - 1);
    out->header.data_window.max_y = abs_y0 + (th - 1);
    rc = exr_flat_planes_alloc(a, h, abs_x0, abs_y0, tw, th, out);
    if (rc != EXR_SUCCESS) goto fail;

    rc = exr_sc_block_size(h, abs_x0, abs_y0,
                                     tw, th, &dst_size);
    if (rc != EXR_SUCCESS) goto fail;
    if (exr_add_ovf((size_t)off, hdr_size, &want)) { rc = EXR_ERROR_CORRUPT; goto fail; }
    cdata = rd_fetch(r, want, (size_t)data_size, &rc);
    if (!cdata) goto fail;
    block = exr_safec_malloc_u8(a, dst_size);
    if (!block) { rc = EXR_ERROR_OUT_OF_MEMORY; goto fail; }
    rd_ctx_init(&ctx, r, h, abs_x0, abs_y0, tw, th);
    rc = exr_decompress_block(&ctx, cdata, (size_t)data_size, block, dst_size);
    if (rc != EXR_SUCCESS) goto fail;

    /* scatter the tile block into the tile-sized output (origin 0,0) */
    boff = 0;
    for (line = 0; line < th; ++line) {
        int yy = abs_y0 + line;
        for (c = 0; c < h->num_channels; ++c) {
            int xs = rd_ch(h, c)[0].x_sampling, ys = rd_ch(h, c)[0].y_sampling;
            size_t ps = exr_pixel_size(rd_ch(h, c)[0].pixel_type);
            int nx, cw, row;
            size_t bytes;
            if ((yy % ys) != 0) continue;
            nx = nsamp(abs_x0, (int64_t)abs_x0 + tw - 1, xs);
            if (nx <= 0) continue;
            cw = nx;
            row = nsamp(abs_y0, yy, ys) - 1;
            bytes = (size_t)nx * ps;
            if (boff + bytes > dst_size) { rc = EXR_ERROR_CORRUPT; goto fail; }
            memcpy(rd_plane(out, c) + (size_t)row * cw * ps, block + boff,
                   bytes);
            boff += bytes;
        }
    }
    rc = exr_header_crop(a, &out->header, out->header.data_window);
    if (rc != EXR_SUCCESS) goto fail;
    exr_safec_free(a, block);
    return EXR_SUCCESS;

fail:
    exr_safec_free(a, block);
    exr_part_free(a, out); /* on error, out owns nothing */
    return rc;
}

/* ============================================================================
 * Streaming block I/O (bounded working memory)
 * ========================================================================== */

/* Inverse of tile_index(): map a tiled chunk `idx` to its (level,tile) coords
 * by walking the offset table in the same order tile_index() lays it out. */
static exr_result block_locate(const exr_int_part *p, uint32_t idx, int *out_lx,
                               int *out_ly, int *out_tx, int *out_ty) {
    int mode = p->header.level_mode;
    uint32_t base = 0;
    int nxt, nyt;
    if (mode == EXR_TILE_MIPMAP_LEVELS) {
        int l;
        for (l = 0; l < p->num_x_levels; ++l) {
            uint32_t cnt;
            if (!EXR_OK(tiled_level_size(p, l, l, NULL, NULL, &nxt, &nyt)))
                return EXR_ERROR_CORRUPT;
            cnt = (uint32_t)nxt * (uint32_t)nyt;
            if (idx < base + cnt) {
                uint32_t w = idx - base;
                *out_lx = l; *out_ly = l;
                *out_tx = (int)(w % (uint32_t)nxt);
                *out_ty = (int)(w / (uint32_t)nxt);
                return EXR_SUCCESS;
            }
            base += cnt;
        }
    } else if (mode == EXR_TILE_RIPMAP_LEVELS) {
        int lx, ly;
        for (ly = 0; ly < p->num_y_levels; ++ly)
            for (lx = 0; lx < p->num_x_levels; ++lx) {
                uint32_t cnt;
                if (!EXR_OK(tiled_level_size(p, lx, ly, NULL, NULL,
                                             &nxt, &nyt)))
                    return EXR_ERROR_CORRUPT;
                cnt = (uint32_t)nxt * (uint32_t)nyt;
                if (idx < base + cnt) {
                    uint32_t w = idx - base;
                    *out_lx = lx; *out_ly = ly;
                    *out_tx = (int)(w % (uint32_t)nxt);
                    *out_ty = (int)(w / (uint32_t)nxt);
                    return EXR_SUCCESS;
                }
                base += cnt;
            }
    } else { /* ONE_LEVEL */
        if (!EXR_OK(tiled_level_size(p, 0, 0, NULL, NULL, &nxt, &nyt)))
            return EXR_ERROR_CORRUPT;
        if (nxt <= 0) return EXR_ERROR_CORRUPT;
        *out_lx = 0; *out_ly = 0;
        *out_tx = (int)(idx % (uint32_t)nxt);
        *out_ty = (int)(idx / (uint32_t)nxt);
        return EXR_SUCCESS;
    }
    return EXR_ERROR_CORRUPT;
}

/* Block geometry for chunk `idx` (no pixel I/O). */
static exr_result block_geometry(const exr_int_part *p, uint32_t idx,
                                 exr_block_info *bi) {
    const exr_header *h = &p->header;
    int deep = (h->part_type == EXR_PART_DEEP_SCANLINE ||
                h->part_type == EXR_PART_DEEP_TILED);
    rd_block_info_zero(bi);
    bi->is_deep = (uint8_t)deep;
    if (idx >= p->num_chunks) return EXR_ERROR_INVALID_ARGUMENT;
    if (h->tiled) {
        int lx, ly, tx, ty, lw, lh, nxt, nyt, tsx, tsy, x0l, y0l, tw, th;
        exr_result rc = block_locate(p, idx, &lx, &ly, &tx, &ty);
        if (rc != EXR_SUCCESS) return rc;
        rc = tiled_level_size(p, lx, ly, &lw, &lh, &nxt, &nyt);
        if (rc != EXR_SUCCESS) return rc;
        tsx = (int)h->tile_x_size;
        tsy = (int)h->tile_y_size;
        if (tsx <= 0 || tsy <= 0) return EXR_ERROR_CORRUPT;
        x0l = tx * tsx;
        y0l = ty * tsy;
        tw = (tsx < lw - x0l) ? tsx : (lw - x0l);
        th = (tsy < lh - y0l) ? tsy : (lh - y0l);
        if (tw <= 0 || th <= 0) return EXR_ERROR_CORRUPT;
        bi->is_tiled = 1;
        bi->tile_x = tx; bi->tile_y = ty;
        bi->level_x = lx; bi->level_y = ly;
        bi->x0 = h->data_window.min_x + x0l;
        bi->y0 = h->data_window.min_y + y0l;
        bi->width = tw;
        bi->height = th;
    } else {
        int lpb = exr_lines_per_block(h->compression);
        int ymin = h->data_window.min_y, ymax = h->data_window.max_y;
        /* compute in 64-bit: idx*lpb can exceed INT_MAX for a crafted file with
         * a huge chunkCount, which would be signed-overflow UB in int. */
        int64_t y0_64 = (int64_t)ymin + (int64_t)idx * lpb;
        int y0, nlines;
        if (y0_64 > ymax) return EXR_ERROR_CORRUPT;
        y0 = (int)y0_64;
        nlines = lpb;
        if (nlines > ymax - y0 + 1) nlines = ymax - y0 + 1;
        bi->x0 = h->data_window.min_x;
        bi->y0 = y0;
        bi->width = p->width;
        bi->height = nlines;
    }
    if (!deep) {
        exr_result rc = exr_sc_block_size(h, bi->x0, bi->y0, bi->width, bi->height,
            &bi->uncompressed_size);
        if (rc != EXR_SUCCESS) return rc;
    }
    return EXR_SUCCESS;
}

/* Validate the identity before any scatter or sample allocation. */
/* hdr_raw is the chunk's leading header: [part i32 when multipart] then
 * y (scanline) or tile x/y/level x/y (tiled), as the caller fetched it. */
exr_result exr_reader_check_chunk(exr_reader *r, int32_t part, uint32_t index,
                                           const uint8_t *hdr_raw) {
    exr_block_info bi;
    exr_result rc;
    const uint8_t *hdr;
    if (!r || !hdr_raw || part < 0 || part >= r->num_parts)
        return EXR_ERROR_INVALID_ARGUMENT;
    rc = block_geometry(&rd_parts(r, (size_t)r->num_parts)[part], index, &bi);
    if (rc != EXR_SUCCESS) return rc;
    hdr = rd_cbytes(hdr_raw, (r->is_multipart ? 4u : 0u) + (bi.is_tiled ? 16u : 4u));
    if (r->is_multipart) {
        if (exr_rd_i32(hdr) != part) return EXR_ERROR_CORRUPT;
        hdr += 4;
    }
    if (!bi.is_tiled) return exr_rd_i32(hdr) == bi.y0 ? EXR_SUCCESS : EXR_ERROR_CORRUPT;
    return exr_rd_i32(hdr) == bi.tile_x && exr_rd_i32(hdr + 4) == bi.tile_y &&
           exr_rd_i32(hdr + 8) == bi.level_x && exr_rd_i32(hdr + 12) == bi.level_y
           ? EXR_SUCCESS : EXR_ERROR_CORRUPT;
}

exr_result exr_reader_num_blocks(exr_reader *r, int32_t part, uint32_t *out) {
    exr_result rc;
    if (!r || !out) return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_reader_parse(r);
    if (rc != EXR_SUCCESS) return rc;
    if (part < 0 || part >= r->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    *out = rd_parts(r, (size_t)r->num_parts)[part].num_chunks;
    return EXR_SUCCESS;
}

exr_result exr_reader_block_info_core(exr_reader *r, int32_t part, uint32_t idx,
                                    exr_block_info *out) {
    exr_result rc;
    if (!r || !out) return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_reader_parse(r);
    if (rc != EXR_SUCCESS) return rc;
    if (part < 0 || part >= r->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    rc = block_geometry(&rd_parts(r, (size_t)r->num_parts)[part], idx, out);
    out->part = part;
    return rc;
}

/* Internal: locate + fetch the raw compressed chunk bytes for block `idx`
 * (zero-copy for the memory reader; the returned pointer is valid until the next
 * reader fetch) and fill its codec context, WITHOUT decompressing. The GPU
 * backend uses this to run the reconstruction passes (predictor/deinterleave)
 * on the device for ZIP/ZIPS/RLE. May return EXR_WOULD_BLOCK in streaming mode. */
/* Core of exr_reader_block_raw (exr_reader_api.c): the chunk bytes are
 * returned through an exr_input_range instead of a `const uint8_t **`. */
exr_result exr_reader_block_raw_range(exr_reader *r, int32_t part, uint32_t idx,
                                               exr_block_info *out_bi,
                                               exr_input_range *out_cdata,
                                               size_t *out_csize,
                                               exr_codec_ctx *out_ctx) {
    exr_int_part *p;
    const exr_header *h;
    exr_block_info bi;
    exr_result rc;
    uint64_t off;
    const uint8_t *hdr, *cdata;
    size_t hdr_size;
    uint64_t want;
    int32_t data_size;

    /* out_ctx is a _View: it may not be tested whole, so callers must pass
     * non-null (the plain-C forwarder in exr_reader_api.c checks). */
    if (!r || !out_bi || !out_cdata || !out_csize)
        return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_reader_parse(r);
    if (rc != EXR_SUCCESS) return rc;
    if (part < 0 || part >= r->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    p = &rd_parts(r, (size_t)r->num_parts)[part];
    h = &p->header;
    if (h->part_type == EXR_PART_DEEP_SCANLINE ||
        h->part_type == EXR_PART_DEEP_TILED)
        return EXR_ERROR_INVALID_ARGUMENT; /* use the deep block API */
    rc = exr_source_select(r, part, idx);
    if (rc != EXR_SUCCESS) return rc;
    rc = block_geometry(p, idx, &bi);
    if (rc != EXR_SUCCESS) return rc;

    off = rd_offsets(p, p->num_chunks)[idx];
    if (h->tiled) {
        hdr_size = r->is_multipart ? 24 : 20;
        hdr = rd_fetch(r, off, hdr_size, &rc);
        if (!hdr) return rc;
        if (r->is_multipart) {
            if (exr_rd_i32(hdr) != part) return EXR_ERROR_CORRUPT;
            hdr += 4;
        }
        if (exr_rd_i32(hdr) != bi.tile_x || exr_rd_i32(hdr + 4) != bi.tile_y ||
            exr_rd_i32(hdr + 8) != bi.level_x ||
            exr_rd_i32(hdr + 12) != bi.level_y)
            return EXR_ERROR_CORRUPT;
        data_size = exr_rd_i32(hdr + 16);
    } else {
        hdr_size = r->is_multipart ? 12 : 8;
        hdr = rd_fetch(r, off, hdr_size, &rc);
        if (!hdr) return rc;
        if (r->is_multipart) {
            if (exr_rd_i32(hdr) != part) return EXR_ERROR_CORRUPT;
            hdr += 4;
        }
        if (exr_rd_i32(hdr) != bi.y0) return EXR_ERROR_CORRUPT;
        data_size = exr_rd_i32(hdr + 4);
    }
    if (data_size < 0) return EXR_ERROR_CORRUPT;
    if (off > UINT64_MAX - hdr_size) return EXR_ERROR_CORRUPT;
    want = off + hdr_size;
    cdata = rd_fetch(r, want, (size_t)data_size, &rc);
    if (!cdata) return rc;

    rd_ctx_init(out_ctx, r, h, bi.x0, bi.y0, bi.width, bi.height);

    *out_bi = bi;
    out_cdata->data = cdata;
    *out_csize = (size_t)data_size;
    return EXR_SUCCESS;
}

exr_result exr_reader_block_info(exr_reader *r, int32_t part, uint32_t idx,
                                 exr_block_info *out) {
    return exr_reader_block_info_core(r, part, idx, out);
}

exr_result exr_reader_decode_block_core(exr_reader *r, int32_t part, uint32_t idx,
                                            void *dst, size_t dst_size) {
    exr_block_info bi;
    exr_input_range cdata = {0};
    size_t csize;
    exr_codec_ctx ctx = {0};
    exr_result rc;

    if (!r || !dst) return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_reader_block_raw_range(r, part, idx, &bi, &cdata, &csize, &ctx);
    if (rc != EXR_SUCCESS) return rc; /* incl. EXR_WOULD_BLOCK (which is EXR_OK) */
    if (dst_size < bi.uncompressed_size) return EXR_ERROR_INVALID_ARGUMENT;
    return exr_decompress_block(&ctx, rd_range_bytes(&cdata, csize), csize,
                                rd_bytes(dst, bi.uncompressed_size),
                                bi.uncompressed_size);
}

exr_result exr_reader_decode_block(exr_reader *r, int32_t part, uint32_t idx,
                                   void *dst, size_t dst_size) {
    return exr_reader_decode_block_core(r, part, idx, dst, dst_size);
}

exr_result exr_block_extract_channel(const exr_header *h,
                                     const exr_block_info *bi, const void *block,
                                     size_t block_size, int32_t channel,
                                     void *dst, size_t dst_size) {
    const uint8_t *b;
    size_t off = 0;
    int line, c, x0, y0, w, hgt;
    if (!h || !bi || !block || !dst) return EXR_ERROR_INVALID_ARGUMENT;
    b = rd_cbytes(block, block_size);
    if (channel < 0 || channel >= h->num_channels)
        return EXR_ERROR_INVALID_ARGUMENT;
    x0 = bi->x0; y0 = bi->y0; w = bi->width; hgt = bi->height;
    if (!exr_sc_has_channels(h) || !exr_valid_span(x0, w) || !exr_valid_span(y0, hgt))
        return EXR_ERROR_INVALID_ARGUMENT;
    {
        const exr_channel *ch = &rd_ch(h, channel)[0];
        int nx = exr_num_samples(x0, (int64_t)x0 + w - 1, ch->x_sampling);
        int ny = exr_num_samples(y0, (int64_t)y0 + hgt - 1, ch->y_sampling);
        size_t samples, required;
        if (nx < 0 || ny < 0 ||
            exr_mul_ovf((size_t)nx, (size_t)ny, &samples) ||
            exr_mul_ovf(samples, exr_pixel_size(ch->pixel_type), &required))
            return EXR_ERROR_CORRUPT;
        if (dst_size < required) return EXR_ERROR_INVALID_ARGUMENT;
    }
    for (line = 0; line < hgt; ++line) {
        int yy = y0 + line;
        for (c = 0; c < h->num_channels; ++c) {
            int xs = rd_ch(h, c)[0].x_sampling, ys = rd_ch(h, c)[0].y_sampling;
            size_t ps = exr_pixel_size(rd_ch(h, c)[0].pixel_type);
            int nx, row;
            size_t bytes;
            if (xs < 1) xs = 1;
            if (ys < 1) ys = 1;
            if ((yy % ys) != 0) continue;
            nx = nsamp(x0, (int64_t)x0 + w - 1, xs);
            if (nx <= 0) continue;
            bytes = (size_t)nx * ps;
            if (off > block_size || bytes > block_size - off)
                return EXR_ERROR_CORRUPT;
            if (c == channel) {
                row = nsamp(y0, yy, ys) - 1;
                memcpy(rd_bytes(dst, dst_size) + (size_t)row * (size_t)nx * ps,
                       b + off, bytes);
            }
            off += bytes;
        }
    }
    return EXR_SUCCESS;
}

__unsafe exr_result exr_reader_decode_deep_counts_core(exr_reader *r, int32_t part,
                                         uint32_t idx, int32_t *counts,
                                         size_t counts_capacity,
                                         uint64_t *out_total_samples) {
    exr_int_part *p;
    exr_block_info bi;
    exr_result rc;
    size_t need;
    if (!r || !counts || !out_total_samples) return EXR_ERROR_INVALID_ARGUMENT;
    *out_total_samples = 0;
    rc = exr_reader_parse(r);
    if (rc != EXR_SUCCESS) return rc;
    if (part < 0 || part >= r->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    p = &rd_parts(r, (size_t)r->num_parts)[part];
    if (p->header.part_type != EXR_PART_DEEP_SCANLINE &&
        p->header.part_type != EXR_PART_DEEP_TILED)
        return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_source_select(r, part, idx);
    if (rc != EXR_SUCCESS) return rc;
    rc = block_geometry(p, idx, &bi);
    if (rc != EXR_SUCCESS) return rc;
    if (exr_mul_ovf((size_t)bi.width, (size_t)bi.height, &need))
        return EXR_ERROR_CORRUPT;
    if (counts_capacity < need) return EXR_ERROR_INVALID_ARGUMENT;
    return exr_deep_decode_counts(r, p, part, idx, bi.width, bi.height,
                                  bi.is_tiled, counts, out_total_samples);
}

exr_result exr_reader_decode_deep_counts(exr_reader *r, int32_t part,
                                         uint32_t idx, int32_t *counts,
                                         size_t counts_capacity,
                                         uint64_t *out_total_samples) {
    return exr_reader_decode_deep_counts_core(r, part, idx, counts, counts_capacity,
                                              out_total_samples);
}

__unsafe exr_result exr_reader_decode_deep_samples_core(exr_reader *r, int32_t part,
                                          uint32_t idx, exr_buffer *chan_dst,
                                          size_t channel_count) {
    exr_int_part *p;
    exr_block_info bi;
    exr_result rc;
    if (!r || !chan_dst) return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_reader_parse(r);
    if (rc != EXR_SUCCESS) return rc;
    if (part < 0 || part >= r->num_parts) return EXR_ERROR_INVALID_ARGUMENT;
    p = &rd_parts(r, (size_t)r->num_parts)[part];
    if (p->header.part_type != EXR_PART_DEEP_SCANLINE &&
        p->header.part_type != EXR_PART_DEEP_TILED)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (channel_count != (size_t)p->header.num_channels)
        return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_source_select(r, part, idx);
    if (rc != EXR_SUCCESS) return rc;
    rc = block_geometry(p, idx, &bi);
    if (rc != EXR_SUCCESS) return rc;
    return exr_deep_decode_samples(r, p, part, idx, bi.width, bi.height,
                                   bi.is_tiled, chan_dst);
}

exr_result exr_reader_decode_deep_samples(exr_reader *r, int32_t part,
                                          uint32_t idx, exr_buffer *chan_dst,
                                          size_t channel_count) {
    return exr_reader_decode_deep_samples_core(r, part, idx, chan_dst, channel_count);
}
