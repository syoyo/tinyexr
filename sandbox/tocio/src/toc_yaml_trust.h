/*
 * tocio - YAML parser audited helpers.
 *
 * The parser state (yparser/yline) and the node-tree builders below
 * convert between the arena's void* allocations, uintptr_t pointer
 * arrays and the legacy toc_node fields; Safe C has no rule for those
 * conversions. Included only by toc_yaml.c. The rest of the parser is
 * checked code over the counted text span and line table.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_YAML_TRUST_H
#define TOCIO_YAML_TRUST_H

#include "../../../src/safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef struct {
    size_t off; /* first byte in the text */
    int len;
    int indent;
    int lineno;
} yline;

/* The text and line table are borrowed for one toc_yaml_parse_tree call;
 * they are read through the y_text / y_lines views. The arena is passed to
 * each builder function on its own (first, so the nodes they return borrow
 * from it, not from the parser state). */
typedef struct {
    const char *__unsafe_indexable _Unchecked text; /* tlen bytes */
    size_t tlen;
    yline *_Unchecked lines; /* cap entries, n in use */
    int cap;
    int n, i;
    int err_line;
    int depth; /* current block/flow nesting, bounded by TOC_YAML_MAX_DEPTH */
    toc_arena *_Unchecked _Nullable ar; /* the arena the tree is built in (helpers) */
} yparser;

/* ---- parser views and arena helpers (audited) ----------------------------- */

__unsafe static inline const char *__bidi_indexable y_text(const yparser *y) {
    return __unsafe_forge_bidi_indexable(const char *, y->text, y->tlen);
}
__unsafe static inline yline *__bidi_indexable y_lines(const yparser *y) {
    return __unsafe_forge_bidi_indexable(yline *, y->lines,
                                        (size_t)y->cap * sizeof(yline));
}

/* n bytes from the arena, or NULL. */
__unsafe static inline char *_Nullable __counted_by(n) y_alloc(toc_arena *ar, size_t n) {
    void *__single raw = toc_arena_alloc(ar, n);
    return __unsafe_forge_bidi_indexable(char *, raw, raw ? n : 0);
}

/* cap lines from the arena, or NULL. */
__unsafe static inline yline *_Nullable __counted_by(cap) y_lines_alloc(toc_arena *ar, size_t cap) {
    void *__single raw;
    size_t bytes;
    if (toc_mul_ovf(cap, sizeof(yline), &bytes)) return NULL;
    raw = toc_arena_alloc(ar, bytes);
    return __unsafe_forge_bidi_indexable(yline *, raw, raw ? bytes : 0);
}

/* A zeroed node from the arena, or NULL. */
__unsafe static inline toc_node *_Nullable node_new(toc_arena *ar, toc_node_kind k) {
    void *__single raw = toc_arena_alloc(ar, sizeof(toc_node));
    toc_node *n;
    if (!raw) return NULL;
    n = (toc_node *)raw;
    *n = (toc_node){0};
    n->kind = k;
    return n;
}

/* A NUL-terminated arena string as the node tree stores it. */
__unsafe static inline const char *__null_terminated y_str(const char *__counted_by(n) s, size_t n) {
    (void)n; /* bound only under Safe C; s[n - 1] is the terminator */
    return __unsafe_forge_null_terminated(const char *, s);
}

/* Node fields the parser sets (the tree is arena-owned; fields borrow). */
__unsafe static inline void node_set_scalar(toc_node *n, const char *_Nullable __null_terminated s) {
    n->scalar = s;
}
__unsafe static inline void node_set_tag(toc_node *n, const char *_Nullable __null_terminated t) {
    n->tag = t;
}

/* Arrays live in the arena (never freed individually), so growth must be
 * geometric: capacity is implicitly the next power of two >= n, and a new
 * array is taken only when n is 0 or a power of two. Total arena use stays
 * linear in the item count instead of quadratic. */
static inline int needs_grow(size_t n) { return n == 0 || (n & (n - 1)) == 0; }

/* The pointer array of the arena that holds slot n: `old` (which has more
 * than n slots when n is not 0 or a power of two), or a new one of 2n (1)
 * slots holding a copy of the n in use. 0 when out of memory. Arrays travel
 * as uintptr_t here: the three slot types are unrelated pointer types and
 * Safe C has no rule for converting between them and void *. */
__unsafe static inline uintptr_t grow_ptrs(toc_arena *ar, uintptr_t old, size_t n) {
    void *__single raw;
    size_t ncap = n ? n * 2 : 1, bytes;
    if (!needs_grow(n)) return old;
    if (toc_mul_ovf(ncap, sizeof(void *), &bytes)) return 0;
    raw = toc_arena_alloc(ar, bytes);
    if (!raw) return 0;
    if (n) {
        memcpy(__unsafe_forge_bidi_indexable(char *, raw, bytes),
               __unsafe_forge_bidi_indexable(const char *, (void *)old, n * sizeof(void *)),
               n * sizeof(void *));
    }
    return (uintptr_t)raw;
}
/* Store v in slot n of a pointer array that holds more than n slots. */
__unsafe static inline void ptrs_set(uintptr_t arr, size_t n, uintptr_t v) {
    void *__single *slots =
        __unsafe_forge_bidi_indexable(void *__single *, (void *)arr, (n + 1) * sizeof(void *));
    slots[n] = __unsafe_forge_single(void *, (void *)v);
}
static inline uintptr_t seq_items_addr(const toc_node *seq) {
    return (uintptr_t)seq->items;
}
static inline uintptr_t map_keys_addr(const toc_node *map) {
    return (uintptr_t)map->keys;
}
static inline uintptr_t map_vals_addr(const toc_node *map) {
    return (uintptr_t)map->vals;
}

__unsafe static inline void seq_set_items(toc_node *seq, uintptr_t items) {
    seq->items = __unsafe_forge_single(toc_node **, (void *)items);
}
__unsafe static inline void map_set_keys(toc_node *map, uintptr_t keys) {
    map->keys = __unsafe_forge_single(const char **, (void *)keys);
}
__unsafe static inline void map_set_vals(toc_node *map, uintptr_t vals) {
    map->vals = __unsafe_forge_single(toc_node **, (void *)vals);
}

/* Copy s[0..n) into the arena, NUL-terminated (toc_arena_strndup). */
static inline const char *_Nullable __null_terminated y_dup(toc_arena *ar,
                                                            const char *__counted_by(n) s,
                                                            size_t n) {
    char *out;
    if (n == SIZE_MAX) return NULL;
    out = y_alloc(ar, n + 1);
    if (!out) return NULL;
    __builtin_memcpy(out, s, n);
    out[n] = 0;
    return y_str(out, n + 1);
}
/* text[off .. off+n) into the arena. */
static inline const char *_Nullable __null_terminated y_dup_text(toc_arena *ar, const yparser *y,
                                                                 size_t off, size_t n) {
    return y_dup(ar, y_text(y) + off, n);
}

/* Copy a block scalar's text (built in `sb`) into the arena. */
__unsafe static inline const char *_Nullable __null_terminated sb_to_arena(toc_arena *ar,
                                                                           const toc_sb *sb) {
    if (!sb->buf) return y_dup(ar, "", 0);
    return y_dup(ar, __unsafe_forge_bidi_indexable(const char *, sb->buf, sb->len), sb->len);
}

/* A scalar node whose text is the block scalar in `sb`: the arena may grow
 * between the two allocations, so both are made here, in order. */
__unsafe static inline toc_node *_Nullable y_scalar_node(toc_arena *ar, toc_sb *sb,
                                                          const char *_Unchecked _Nullable tag) {
    const char *txt = sb_to_arena(ar, sb);
    toc_node *n = node_new(ar, TOC_NODE_SCALAR);
    if (!n) return NULL;
    n->scalar = txt;
    n->tag = tag;
    return n;
}



#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_YAML_TRUST_H */
