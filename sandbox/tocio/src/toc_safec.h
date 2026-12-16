/*
 * tocio - audited Safe C views of the legacy structs.
 *
 * tocio.h and toc_internal.h are `safe_c legacy`: their pointer fields carry
 * no bounds. These helpers attach the documented element counts in one place
 * (op_list->ops holds count ops, a YAML map holds n_pairs keys and values,
 * a LUT1D holds length*channels floats, ...), so checked translation units
 * index them with bounds. None keeps a pointer. Include after toc_internal.h.
 * Strings from the legacy structs are NUL-terminated (the YAML parser and the
 * arena NUL-terminate every string they hand out).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_SAFEC_H_
#define TOCIO_SAFEC_H_

#include "../../../src/safec.h"
#include "toc_internal.h"
#include "toc_contracts.h"

/* Stock clang warns (-Wnullability-completeness) on a header that marks some
 * pointers _Nullable and leaves the rest unmarked; Safe C assumes non-null by
 * default, so this matches it. */
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* Checked size arithmetic (toc_internal.h has no ownership contract). */
__unsafe static inline int toc_sc_mul_ovf(size_t a, size_t b, size_t *out) {
    return toc_mul_ovf(a, b, out);
}
static inline int toc_sc_add_ovf(size_t a, size_t b, size_t *out) {
    if (a > SIZE_MAX - b) return 1;
    *out = a + b;
    return 0;
}

/* ---- strings --------------------------------------------------------------- */

/* A NUL-terminated string held in a legacy field or returned by a legacy
 * function. */
__unsafe static inline const char *_Nullable __null_terminated
toc_sc_str(const char *_Nullable s) {
    __unsafe { return __unsafe_forge_null_terminated(const char *, s); }
}
/* The same string with its length as bounds (s must be non-NULL). */
static inline const char *__counted_by(n)
toc_sc_span(const char *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const char *, s, n); }
}
/* Mutable bytes of a legacy buffer known to hold n bytes. */
static inline char *__counted_by(n)
toc_sc_span_mut(char *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(char *, s, n); }
}

/* ---- op lists -------------------------------------------------------------- */

/* list->ops holds list->count ops. */
__unsafe static inline toc_op *__counted_by(n)
toc_sc_ops(const toc_op_list *list, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(toc_op *, list->ops, n * sizeof(toc_op)); }
}
static inline size_t toc_sc_op_count(const toc_op_list *list) { return list->count; }

/* LUT sample arrays: LUT1D holds length*channels floats, LUT3D size^3*3.
 * Returns the element count, or 0 when the header is invalid or overflows. */
static inline size_t toc_sc_lut1d_count(const toc_lut1d *L) {
    size_t n;
    if (L->length <= 0 || L->channels <= 0) return 0;
    if (toc_sc_mul_ovf((size_t)L->length, (size_t)L->channels, &n)) return 0;
    return n;
}
static inline size_t toc_sc_lut3d_count(const toc_lut3d *L) {
    size_t n, s;
    if (L->size <= 0) return 0;
    s = (size_t)L->size;
    if (toc_sc_mul_ovf(s, s, &n) || toc_sc_mul_ovf(n, s, &n) || toc_sc_mul_ovf(n, 3u, &n))
        return 0;
    return n;
}
/* Pass n = toc_sc_lut1d_count(L) / toc_sc_lut3d_count(L). */
static inline const float *_Nullable __counted_by(n)
toc_sc_lut1d_data(const toc_lut1d *L, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const float *, L->data, L->data ? n * sizeof(float) : 0); }
}
static inline const float *_Nullable __counted_by(n)
toc_sc_lut3d_data(const toc_lut3d *L, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const float *, L->data, L->data ? n * sizeof(float) : 0); }
}
/* The ACES 2.0 blob of a TOC_OP_ACES_OUTPUT op (made by toc_aces2_init). */
__unsafe static inline const toc_aces2 *_Nullable toc_sc_aces2(const toc_op *op) {
    __unsafe { return (const toc_aces2 *)op->aces.t; }
}

/* ---- YAML nodes ------------------------------------------------------------ */

/* items[i] of a SEQ (n_items entries); NULL when out of range. */
__unsafe static inline const toc_node *_Nullable
toc_sc_node_item(const toc_node *n, size_t i) {
    if (!n->items || i >= n->n_items) return NULL;
    __unsafe {
        toc_node *__single *items = __unsafe_forge_bidi_indexable(
            toc_node *__single *, n->items, n->n_items * sizeof(toc_node *));
        return items[i];
    }
}
/* keys[i] / vals[i] of a MAP (n_pairs entries); NULL when out of range. */
__unsafe static inline const char *_Nullable __null_terminated
toc_sc_node_key(const toc_node *n, size_t i) {
    if (!n->keys || i >= n->n_pairs) return NULL;
    __unsafe {
        const char *__single *keys = __unsafe_forge_bidi_indexable(
            const char *__single *, n->keys, n->n_pairs * sizeof(const char *));
        return __unsafe_forge_null_terminated(const char *, keys[i]);
    }
}
__unsafe static inline const toc_node *_Nullable
toc_sc_node_val(const toc_node *n, size_t i) {
    if (!n->vals || i >= n->n_pairs) return NULL;
    __unsafe {
        toc_node *__single *vals = __unsafe_forge_bidi_indexable(
            toc_node *__single *, n->vals, n->n_pairs * sizeof(toc_node *));
        return vals[i];
    }
}
__unsafe static inline const char *_Nullable __null_terminated
toc_sc_node_scalar(const toc_node *n) {
    __unsafe { return __unsafe_forge_null_terminated(const char *, n->scalar); }
}
__unsafe static inline const char *_Nullable __null_terminated
toc_sc_node_tag(const toc_node *n) {
    __unsafe { return __unsafe_forge_null_terminated(const char *, n->tag); }
}

/* ---- allocation ------------------------------------------------------------ */

/* n floats from the allocator, or NULL. The caller frees it with toc_free
 * (or hands it to toc_op_list_own). */
__unsafe static inline float *_Nullable __counted_by(n)
toc_sc_alloc_f32(const toc_allocator *a, size_t n) {
    size_t bytes;
    if (toc_sc_mul_ovf(n, sizeof(float), &bytes)) return NULL;
    return __unsafe_forge_bidi_indexable(float *, (void *)(uintptr_t)toc_malloc(a, bytes ? bytes : 1), bytes);
}
/* n bytes from the allocator, or NULL. */
__unsafe static inline char *_Nullable __counted_by(n)
toc_sc_alloc_bytes(const toc_allocator *a, size_t n) {
    return __unsafe_forge_bidi_indexable(char *, (void *)(uintptr_t)toc_malloc(a, n ? n : 1), n);
}


/* String-builder field accessors (legacy toc_sb storage). */
static inline void toc_sc_sb_init(toc_sb *sb, const toc_allocator *a) {
    sb->alloc = a ? *a : *toc_default_allocator();
    sb->buf = NULL;
    sb->len = sb->cap = 0;
    sb->oom = 0;
}
__unsafe static inline char *__bidi_indexable toc_sc_sb_buffer(toc_sb *sb) {
    return __unsafe_forge_bidi_indexable(char *, sb->buf, sb->cap);
}
__unsafe static inline char *_Nullable __counted_by(cap) toc_sc_sb_alloc(toc_sb *sb, size_t cap) {
    (void)cap; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(char *, toc_malloc(&sb->alloc, cap), cap);
}
static inline char *_Nullable toc_sc_sb_buf_ptr(const toc_sb *sb) {
    return sb->buf;
}
__unsafe static inline void toc_sc_sb_set_buf(toc_sb *sb, char *_Nullable buf, size_t cap) {
    sb->buf = buf ? __unsafe_forge_bidi_indexable(char *, buf, cap) : NULL;
    sb->cap = cap;
}
__unsafe static inline void toc_sc_sb_free_buf(toc_sb *sb) {
    toc_free(&sb->alloc, sb->buf);
    sb->buf = NULL;
    sb->cap = 0;
}
__unsafe static inline char *_Nullable toc_sc_sb_take(toc_sb *sb, size_t *out_len) {
    char *b;
    if (sb->oom) return NULL;
    if (out_len) *out_len = sb->len;
    b = sb->buf;
    sb->buf = NULL;
    sb->len = sb->cap = 0;
    return b;
}
__unsafe static inline void toc_sc_sb_free(toc_sb *sb) {
    if (sb->buf) toc_free(&sb->alloc, sb->buf);
    sb->buf = NULL;
    sb->len = sb->cap = 0;
}
static inline size_t toc_sc_sb_len(const toc_sb *sb) {
    return sb->len;
}
static inline void toc_sc_sb_putc(toc_sb *sb, char c) {
    toc_sb_putc(sb, c);
}
static inline void toc_sc_sb_putn(toc_sb *sb, const char *__counted_by(n) s, size_t n) {
    toc_sb_putn(sb, s, n);
}
__unsafe static inline float *toc_sc_aces2_as_floats(toc_aces2 *blob) {
    return __unsafe_forge_single(float *, blob);
}
__unsafe static inline void toc_sc_free_aces2(const toc_allocator *a, toc_aces2 *blob) {
    toc_free(a, blob);
}
__unsafe static inline void *_Owned _Nullable toc_sc_void_owned(char *_Owned _Nullable p) {
    return __unsafe_forge_single(void *, p);
}
static inline void toc_sc_free_char(const toc_allocator *a, char *_Owned _Nullable p) {
    toc_free(a, toc_sc_void_owned(p));
}
__unsafe static inline const void *_Owned _Nullable toc_sc_aces2_as_void(const toc_aces2 *blob) {
    return __unsafe_forge_single(const void *, blob);
}
static inline uint8_t *__counted_by(n)
toc_sc_span_u8_v(void *_Nullable base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, base, n); }
}
static inline const uint8_t *__counted_by(n)
toc_sc_span_u8_c(const void *_Nullable base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, base, n); }
}




__unsafe static inline void toc_sc_free_floats(const toc_allocator *a, float *_Nullable p) {
    toc_free(a, p);
}
static inline toc_arena_block *_Nullable toc_sc_arena_head(const toc_arena *ar) {
    return ar->head;
}
static inline const toc_allocator *toc_sc_arena_alloc(const toc_arena *ar) {
    return &ar->alloc;
}
__unsafe static inline void toc_sc_arena_set_head(toc_arena *ar, toc_arena_block *_Nullable b) {
    ar->head = b;
}
__unsafe static inline toc_arena_block *toc_sc_block_from_raw(void *_Nullable raw) {
    return __unsafe_forge_single(toc_arena_block *, raw);
}
static inline toc_arena_block *_Nullable toc_sc_block_next(const toc_arena_block *b) {
    return b->next;
}
__unsafe static inline void toc_sc_block_set_next(toc_arena_block *b, toc_arena_block *_Nullable n) {
    b->next = n;
}
static inline size_t toc_sc_block_used(const toc_arena_block *b) {
    return b->used;
}
static inline void toc_sc_block_set_used(toc_arena_block *b, size_t n) {
    b->used = n;
}
static inline size_t toc_sc_block_cap(const toc_arena_block *b) {
    return b->cap;
}
static inline void toc_sc_block_set_cap(toc_arena_block *b, size_t n) {
    b->cap = n;
}
static inline toc_op *_Nullable toc_sc_op_list_ops_ptr(toc_op_list *list) {
    return list->ops;
}
__unsafe static inline void toc_sc_op_list_set_ops(toc_op_list *list, toc_op *ops) {
    list->ops = ops;
}
static inline size_t toc_sc_op_list_count(const toc_op_list *list) {
    return list->count;
}
static inline void toc_sc_op_list_set_count(toc_op_list *list, size_t n) {
    list->count = n;
}
static inline size_t toc_sc_op_list_cap(const toc_op_list *list) {
    return list->cap;
}
static inline void toc_sc_op_list_set_cap(toc_op_list *list, size_t n) {
    list->cap = n;
}
__unsafe static inline void *toc_sc_op_list_owned_ptr(toc_op_list *list) {
    return (void *)list->owned;
}
__unsafe static inline float *toc_sc_op_list_owned_at(toc_op_list *list, size_t i) {
    float **owned = __unsafe_forge_bidi_indexable(float **, list->owned, list->owned_cap * sizeof(float *));
    return owned[i];
}
__unsafe static inline void toc_sc_op_list_owned_set(toc_op_list *list, size_t i, float *data) {
    float **owned = __unsafe_forge_bidi_indexable(float **, list->owned, list->owned_cap * sizeof(float *));
    owned[i] = data;
}
__unsafe static inline void toc_sc_op_list_set_owned(toc_op_list *list, void *_Owned _Nullable owned) {
    list->owned = (float **)owned;
}
static inline size_t toc_sc_op_list_owned_count(const toc_op_list *list) {
    return list->owned_count;
}
static inline void toc_sc_op_list_set_owned_count(toc_op_list *list, size_t n) {
    list->owned_count = n;
}
static inline size_t toc_sc_op_list_owned_cap(const toc_op_list *list) {
    return list->owned_cap;
}
static inline void toc_sc_op_list_set_owned_cap(toc_op_list *list, size_t n) {
    list->owned_cap = n;
}
static inline const toc_allocator *toc_sc_op_list_alloc(const toc_op_list *list) {
    return &list->alloc;
}
static inline void toc_sc_arena_set_alloc(toc_arena *ar, const toc_allocator *a) {
    ar->alloc = *a;
}
__unsafe static inline void *toc_sc_block_data(toc_arena_block *b) {
    char *base = __unsafe_forge_bidi_indexable(char *, b, sizeof(*b) + 1);
    return __unsafe_forge_single(void *, base + sizeof(*b));
}
__unsafe static inline toc_op *toc_sc_ops_from_raw(void *_Nullable raw) {
    return __unsafe_forge_single(toc_op *, raw);
}
__unsafe static inline void *_Owned _Nullable toc_sc_owned_from_raw(void *_Nullable raw) {
    return __unsafe_forge_single(void *, raw);
}
__unsafe static inline void toc_sc_free_ptr(const toc_allocator *a, void *p) {
    toc_free(a, p);
}
__unsafe static inline void toc_sc_free_op_list(const toc_allocator *a, toc_op_list *_Nullable list) {
    toc_free(a, list);
}
__unsafe static inline void toc_sc_op_list_zero(toc_op_list *list) {
    memset(list, 0, sizeof(*list));
}

__unsafe static inline void toc_sc_free_block(const toc_allocator *a, toc_arena_block *b) {
    toc_free(a, b);
}
__unsafe static inline void toc_sc_free_ops_array(const toc_allocator *a, toc_op *_Nullable ops) {
    toc_free(a, ops);
}
__unsafe static inline void toc_sc_free_owned_array(const toc_allocator *a, void *owned) {
    toc_free(a, owned);
}
__unsafe static inline const uint8_t *__counted_by(n)
toc_sc_ops_bytes_c(const toc_op *ops, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const uint8_t *, ops, n);
}

__unsafe static inline char *_Owned _Nullable toc_sc_char_from_raw(void *_Owned _Nullable raw) {
    return __unsafe_forge_single(char *, raw);
}


__unsafe static inline void *_Owned _Nullable toc_sc_block_data_at(toc_arena_block *b, size_t off) {
    char *base = __unsafe_forge_bidi_indexable(char *, b, sizeof(*b) + off);
    return __unsafe_forge_single(void *, base + sizeof(*b) + off);
}

__unsafe static inline void toc_sc_zero_op(toc_op *op) {
    memset(op, 0, sizeof(*op));
}

__unsafe static inline toc_op *_Owned toc_sc_op_list_at(toc_op_list *list, size_t i) {
    toc_op *ops = __unsafe_forge_bidi_indexable(toc_op *, list->ops, list->cap * sizeof(toc_op));
    return &ops[i];
}

static inline const toc_node *_Nullable toc_sc_cfg_root(const toc_config *cfg) {
    return cfg->root;
}
__unsafe static inline void toc_sc_cfg_set_root(toc_config *cfg, toc_node *root) {
    cfg->root = root;
}
__unsafe static inline void toc_sc_cfg_zero(toc_config *cfg) {
    memset(cfg, 0, sizeof(*cfg));
}
static inline toc_config *_Owned _Nullable toc_sc_cfg_alloc_raw(const toc_allocator *a) {
    toc_config *_Owned _Nullable cfg;
    __unsafe { cfg = (toc_config *)toc_malloc(a, sizeof(toc_config)); }
    if (cfg) toc_sc_cfg_zero(cfg);
    return cfg;
}
__unsafe static inline void toc_sc_free_cfg(const toc_allocator *a, toc_config *cfg) {
    toc_free(a, cfg);
}
static inline const toc_allocator *toc_sc_cfg_alloc(const toc_config *cfg) {
    return &cfg->alloc;
}
__unsafe static inline const char *_Nullable __null_terminated
toc_sc_resolve_role(const toc_config *_Nullable cfg,
                    const char *_Nullable __null_terminated name) {
    const toc_node *roles, *r;
    if (!cfg || !name) return name;
    roles = toc_node_map_get(cfg->root, "roles");
    r = roles ? toc_node_map_get(roles, name) : NULL;
    if (r) {
        const char *cs = toc_node_scalar(r);
        if (cs) return __unsafe_forge_null_terminated(const char *, cs);
    }
    return name;
}
__unsafe static inline char *__bidi_indexable toc_sc_looks_bytes(const toc_node *lk, size_t pos) {
    char *__unsafe_indexable raw = (char *__unsafe_indexable)lk->scalar;
    size_t n = pos + toc_strlen(__unsafe_forge_null_terminated(const char *, raw + pos)) + 1;
    (void)n; /* only the forge consumes n without Safe C */
    return __unsafe_forge_bidi_indexable(char *, raw, n);
}

__unsafe static inline void toc_sc_lut1d_set_data(toc_lut1d *lut, const float *data) {
    lut->data = data;
}
__unsafe static inline void toc_sc_lut3d_set_data(toc_lut3d *lut, const float *data) {
    lut->data = data;
}

static inline int toc_sc_cfg_has_reader(const toc_config *cfg) {
    return cfg->reader != NULL;
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_SAFEC_H_ */


