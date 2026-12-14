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
__unsafe static inline const float *_Nullable __counted_by(n)
toc_sc_lut1d_data(const toc_lut1d *L, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const float *, L->data, L->data ? n * sizeof(float) : 0); }
}
__unsafe static inline const float *_Nullable __counted_by(n)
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
    float *p = (float *)toc_malloc(a, bytes ? bytes : 1);
    __unsafe { return __unsafe_forge_bidi_indexable(float *, p, p ? bytes : 0); }
}
/* n bytes from the allocator, or NULL. */
__unsafe static inline char *_Nullable __counted_by(n)
toc_sc_alloc_bytes(const toc_allocator *a, size_t n) {
    char *p = (char *)toc_malloc(a, n ? n : 1);
    __unsafe { return __unsafe_forge_bidi_indexable(char *, p, p ? n : 0); }
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_SAFEC_H_ */
