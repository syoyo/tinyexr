/*
 * tocio - YAML parser state and tree-builder helpers.
 *
 * The parser state (yparser/yline) is a _View over the counted text span and
 * line table. The arena builders that convert raw arena memory into typed
 * pointers live in the plain-C toc_platform.c. Included only by toc_yaml.c.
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

/* The text and line table are borrowed for one toc_yaml_parse_tree call. */
typedef struct _View {
    const char *__counted_by(tlen) text;
    size_t tlen;
    yline *__counted_by(cap) lines;
    int cap;
    int n, i;
    int err_line;
    int depth; /* current block/flow nesting, bounded by TOC_YAML_MAX_DEPTH */
} yparser;

/* ---- parser views and arena helpers --------------------------------------- */

/* n bytes from the arena, or NULL. */
char *_Nullable __counted_by(n) y_alloc(const toc_arena *ar, size_t n);
/* cap lines from the arena, or NULL. */
yline *_Nullable __counted_by(cap) y_lines_alloc(const toc_arena *ar, size_t cap);
yline *_Nullable __counted_by(ncap) y_lines_grow(const toc_arena *ar,
                                                  const yline *__counted_by(cap) old,
                                                  size_t cap, size_t count, size_t ncap);
/* A zeroed node from the arena, or NULL. */
toc_node *_Nullable node_new(const toc_arena *ar, toc_node_kind k);
/* A NUL-terminated arena string as the node tree stores it. */
const char *_Nullable __null_terminated y_str(const char *__counted_by(n) s, size_t n);
/* Copy s[0..n) into the arena, NUL-terminated (toc_arena_strndup). */
const char *_Nullable __null_terminated sb_to_arena(const toc_arena *ar, const toc_sb *sb);
void node_set_scalar(const toc_node *n, const char *_Nullable s);
void node_set_tag(const toc_node *n, const char *_Nullable t);

/* Node fields the parser sets (the tree is arena-owned; fields borrow). */


/* Append one item to an arena-backed SEQ / map (arrays grow geometrically in
 * the arena). Return 1 on success, 0 on out of memory. */
int toc_yaml_seq_push(const toc_arena *ar, const toc_node *seq, const toc_node *item);
int toc_yaml_map_push(const toc_arena *ar, const toc_node *map,
                      const char *_Nullable __null_terminated key, const toc_node *val);

/* Copy s[0..n) into the arena, NUL-terminated (toc_arena_strndup). */
static inline const char *_Nullable __null_terminated y_dup(const toc_arena *ar,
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
static inline const char *_Nullable __null_terminated y_dup_text(const toc_arena *ar, const yparser *y,
                                                                 size_t off, size_t n) {
    return y_dup(ar, y->text + off, n);
}

/* A scalar node whose text is the block scalar in `sb`: the arena may grow
 * between the two allocations, so both are made here, in order. */
static inline toc_node *_Nullable y_scalar_node(const toc_arena *ar, const toc_sb *sb,
                                                const char *_Nullable __null_terminated tag) {
    const char *txt = sb_to_arena(ar, sb);
    toc_node *n = node_new(ar, TOC_NODE_SCALAR);
    if (!n) return NULL;
    node_set_scalar(n, txt);
    node_set_tag(n, tag);
    return n;
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_YAML_TRUST_H */
