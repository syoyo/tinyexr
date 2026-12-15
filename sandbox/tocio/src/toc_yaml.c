/*
 * tocio - freestanding YAML-subset parser -> generic node tree.
 *
 * Supports the subset OCIO configs use: block mappings (indentation), block
 * sequences ("- item"), inline flow maps {k: v} and seqs [a, b], plain and
 * quoted scalars, comments (#), node tags !<TypeName>, and block scalars (| >)
 * which are captured as a scalar. Anchors/aliases (& *), merge keys, and
 * multi-doc (---) are rejected with TOC_ERROR_PARSE. No libc/libm; no strtod.
 *
 * Strict Safe C: the text is one counted span walked with byte offsets (a
 * line is an offset + length, never a cursor). The node tree lives in the
 * arena; the few audited helpers that build it (node and string allocation,
 * pointer-array growth) are the __unsafe ones below. toc_yaml_parse itself
 * (`toc_node **` out) is a plain-C forwarder in toc_yaml_api.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "../../../src/safec.h"
#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_config.h"
#include <limits.h>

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
} yparser;

/* Hostile-input bounds. Real OCIO configs nest well under 20 levels and are a
 * few hundred KiB; these keep recursion and line arithmetic (int) safe. */
#define TOC_YAML_MAX_DEPTH 128
#define TOC_YAML_MAX_BYTES ((size_t)64u << 20)

/* ---- parser views and arena helpers (audited) ----------------------------- */

__unsafe static const char *__bidi_indexable y_text(const yparser *y) {
    __unsafe { return __unsafe_forge_bidi_indexable(const char *, y->text, y->tlen); }
}
__unsafe static yline *__bidi_indexable y_lines(const yparser *y) {
    __unsafe {
        return __unsafe_forge_bidi_indexable(yline *, y->lines,
                                             (size_t)y->cap * sizeof(yline));
    }
}

/* n bytes from the arena, or NULL. */
__unsafe static char *_Nullable __counted_by(n) y_alloc(toc_arena *ar, size_t n) {
    void *__single raw = toc_arena_alloc(ar, n);
    __unsafe { return __unsafe_forge_bidi_indexable(char *, raw, raw ? n : 0); }
}

/* cap lines from the arena, or NULL. */
__unsafe static yline *_Nullable __counted_by(cap) y_lines_alloc(toc_arena *ar, size_t cap) {
    void *__single raw;
    size_t bytes;
    if (toc_mul_ovf(cap, sizeof(yline), &bytes)) return NULL;
    raw = toc_arena_alloc(ar, bytes);
    __unsafe { return __unsafe_forge_bidi_indexable(yline *, raw, raw ? bytes : 0); }
}

/* A zeroed node from the arena, or NULL. */
__unsafe static toc_node *_Nullable node_new(toc_arena *ar, toc_node_kind k) {
    void *__single raw = toc_arena_alloc(ar, sizeof(toc_node));
    toc_node *n;
    if (!raw) return NULL;
    __unsafe {
        n = (toc_node *)raw;
        *n = (toc_node){0};
    }
    n->kind = k;
    return n;
}

/* A NUL-terminated arena string as the node tree stores it. */
__unsafe static const char *__null_terminated y_str(const char *__counted_by(n) s, size_t n) {
    (void)n; /* bound only under Safe C; s[n - 1] is the terminator */
    __unsafe { return __unsafe_forge_null_terminated(const char *, s); }
}

/* Copy s[0..n) into the arena, NUL-terminated (toc_arena_strndup). */
static const char *_Nullable __null_terminated y_dup(toc_arena *ar,
                                                     const char *__counted_by(n) s,
                                                     size_t n) {
    char *out;
    if (n == SIZE_MAX) return NULL;
    out = y_alloc(ar, n + 1);
    if (!out) return NULL;
    memcpy(out, s, n);
    out[n] = 0;
    return y_str(out, n + 1);
}
/* text[off .. off+n) into the arena. */
static const char *_Nullable __null_terminated y_dup_text(toc_arena *ar, const yparser *y,
                                                          size_t off, size_t n) {
    return y_dup(ar, y_text(y) + off, n);
}

/* Node fields the parser sets (the tree is arena-owned; fields borrow). */
__unsafe static void node_set_scalar(toc_node *n, const char *_Nullable __null_terminated s) {
    n->scalar = s;
}
__unsafe static void node_set_tag(toc_node *n, const char *_Nullable __null_terminated t) {
    n->tag = t;
}
static int node_has_scalar(const toc_node *n) { return toc_sc_node_scalar(n) != NULL; }

/* Arrays live in the arena (never freed individually), so growth must be
 * geometric: capacity is implicitly the next power of two >= n, and a new
 * array is taken only when n is 0 or a power of two. Total arena use stays
 * linear in the item count instead of quadratic. */
static int needs_grow(size_t n) { return n == 0 || (n & (n - 1)) == 0; }

/* The pointer array of the arena that holds slot n: `old` (which has more
 * than n slots when n is not 0 or a power of two), or a new one of 2n (1)
 * slots holding a copy of the n in use. 0 when out of memory. Arrays travel
 * as uintptr_t here: the three slot types are unrelated pointer types and
 * Safe C has no rule for converting between them and void *. */
__unsafe static uintptr_t grow_ptrs(toc_arena *ar, uintptr_t old, size_t n) {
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
__unsafe static void ptrs_set(uintptr_t arr, size_t n, uintptr_t v) {
    void *__single *slots =
        __unsafe_forge_bidi_indexable(void *__single *, (void *)arr, (n + 1) * sizeof(void *));
    slots[n] = __unsafe_forge_single(void *, (void *)v);
}
__unsafe static uintptr_t seq_items_addr(const toc_node *seq) {
    return (uintptr_t)seq->items;
}
__unsafe static uintptr_t map_keys_addr(const toc_node *map) {
    return (uintptr_t)map->keys;
}
__unsafe static uintptr_t map_vals_addr(const toc_node *map) {
    return (uintptr_t)map->vals;
}

__unsafe static void seq_set_items(toc_node *seq, uintptr_t items) {
    seq->items = __unsafe_forge_single(toc_node **, (void *)items);
}
__unsafe static void map_set_keys(toc_node *map, uintptr_t keys) {
    map->keys = __unsafe_forge_single(const char **, (void *)keys);
}
__unsafe static void map_set_vals(toc_node *map, uintptr_t vals) {
    map->vals = __unsafe_forge_single(toc_node **, (void *)vals);
}

static int seq_push(toc_arena *ar, toc_node *seq, toc_node *item) {
    uintptr_t items = grow_ptrs(ar, seq_items_addr(seq), seq->n_items);
    if (!items) return 0;
    seq_set_items(seq, items);
    ptrs_set(items, seq->n_items, (uintptr_t)item);
    seq->n_items++;
    return 1;
}

static int map_push(toc_arena *ar, toc_node *map,
                    const char *__null_terminated key, toc_node *val) {
    uintptr_t keys = grow_ptrs(ar, map_keys_addr(map), map->n_pairs);
    uintptr_t vals;
    if (!keys) return 0;
    vals = grow_ptrs(ar, map_vals_addr(map), map->n_pairs);
    if (!vals) return 0;
    map_set_keys(map, keys);
    map_set_vals(map, vals);
    ptrs_set(keys, map->n_pairs, (uintptr_t)key);
    ptrs_set(vals, map->n_pairs, (uintptr_t)val);
    map->n_pairs++;
    return 1;
}

/* ---- scalar helpers ------------------------------------------------------ */
/* text[s .. s+len): strips matching quotes and minimal escapes */
static const char *_Nullable __null_terminated unescape_scalar(toc_arena *ar, const yparser *y,
                                                               size_t s, int len) {
    const char *t = y_text(y);
    char *out;
    size_t cap;
    int i = 0, o = 0;
    /* trim trailing whitespace */
    while (len > 0 && (t[s + (size_t)len - 1] == ' ' || t[s + (size_t)len - 1] == '\t')) --len;
    cap = (size_t)len + 1;
    out = y_alloc(ar, cap);
    if (!out) return NULL;
    if (len >= 2 && t[s] == '"' && t[s + (size_t)len - 1] == '"') {
        for (i = 1; i < len - 1; ++i) {
            if (t[s + (size_t)i] == '\\' && i + 1 < len - 1) {
                char c = t[s + (size_t)++i];
                out[o++] = (c == 'n') ? '\n' : (c == 't') ? '\t' : c;
            } else {
                out[o++] = t[s + (size_t)i];
            }
        }
    } else if (len >= 2 && t[s] == '\'' && t[s + (size_t)len - 1] == '\'') {
        for (i = 1; i < len - 1; ++i) {
            if (t[s + (size_t)i] == '\'' && i + 1 < len - 1 && t[s + (size_t)i + 1] == '\'') {
                out[o++] = '\'';
                ++i;
            } else {
                out[o++] = t[s + (size_t)i];
            }
        }
    } else {
        for (i = 0; i < len; ++i) out[o++] = t[s + (size_t)i];
    }
    out[o] = 0;
    return y_str(out, cap);
}

/* ---- flow parser (single line): {k: v, ...}, [a, b], scalar ------------- */
/* Positions are offsets into y->text; `end` bounds the flow text. */
static size_t flow_skip_ws(const yparser *y, size_t p, size_t end) {
    while (p < end && (y_text(y)[p] == ' ' || y_text(y)[p] == '\t')) ++p;
    return p;
}

static toc_node *_Nullable parse_flow(toc_arena *ar, yparser *y, size_t *pp, size_t end);

/* read a flow scalar token until a delimiter (, } ]) or a key-separator ':'
 * honoring quotes. A ':' only separates when followed by whitespace, a flow
 * delimiter, or end-of-input; otherwise it is part of a plain scalar (e.g. the
 * namespaced alias "ocio:lin_ciexyzd65_display"). Mirrors find_colon's rule. */
static size_t flow_scalar_end(const yparser *y, size_t p, size_t end) {
    const char *t = y_text(y);
    if (p < end && (t[p] == '"' || t[p] == '\'')) {
        char q = t[p++];
        while (p < end && t[p] != q) {
            if (q == '"' && t[p] == '\\' && p + 1 < end) ++p;
            ++p;
        }
        if (p < end) ++p; /* closing quote */
        return p;
    }
    while (p < end && t[p] != ',' && t[p] != '}' && t[p] != ']') {
        if (t[p] == ':') {
            size_t n = p + 1;
            if (n >= end || t[n] == ' ' || t[n] == '\t' || t[n] == ',' ||
                t[n] == '}' || t[n] == ']')
                break; /* key/value separator */
        }
        ++p;
    }
    return p;
}

static toc_node *_Nullable parse_flow_inner(toc_arena *ar, yparser *y, size_t *pp,
                                            size_t end);

static toc_node *_Nullable parse_flow(toc_arena *ar, yparser *y, size_t *pp, size_t end) {
    toc_node *n;
    if (y->depth >= TOC_YAML_MAX_DEPTH) return NULL;
    ++y->depth;
    n = parse_flow_inner(ar, y, pp, end);
    --y->depth;
    return n;
}

static toc_node *_Nullable parse_flow_inner(toc_arena *ar, yparser *y, size_t *pp,
                                            size_t end) {
    size_t p = flow_skip_ws(y, *pp, end);
    if (p >= end) { *pp = p; return node_new(ar, TOC_NODE_SCALAR); }
    if (y_text(y)[p] == '{') {
        toc_node *m = node_new(ar, TOC_NODE_MAP);
        ++p;
        for (;;) {
            size_t ke;
            const char *__null_terminated key;
            toc_node *v;
            p = flow_skip_ws(y, p, end);
            if (p < end && y_text(y)[p] == '}') { ++p; break; }
            ke = flow_scalar_end(y, p, end);
            key = unescape_scalar(ar, y, p, (int)(ke - p));
            p = flow_skip_ws(y, ke, end);
            if (p < end && y_text(y)[p] == ':') ++p;
            v = parse_flow(ar, y, &p, end);
            if (!m || !key || !v || !map_push(ar, m, key, v)) return NULL;
            p = flow_skip_ws(y, p, end);
            if (p < end && y_text(y)[p] == ',') { ++p; continue; }
            if (p < end && y_text(y)[p] == '}') { ++p; break; }
            if (p >= end) break;
            break; /* unexpected char: stop rather than spin (no forward progress) */
        }
        *pp = p;
        return m;
    }
    if (y_text(y)[p] == '[') {
        toc_node *s = node_new(ar, TOC_NODE_SEQ);
        ++p;
        for (;;) {
            toc_node *v;
            p = flow_skip_ws(y, p, end);
            if (p < end && y_text(y)[p] == ']') { ++p; break; }
            v = parse_flow(ar, y, &p, end);
            if (!s || !v || !seq_push(ar, s, v)) return NULL;
            p = flow_skip_ws(y, p, end);
            if (p < end && y_text(y)[p] == ',') { ++p; continue; }
            if (p < end && y_text(y)[p] == ']') { ++p; break; }
            if (p >= end) break;
            break; /* unexpected char: stop rather than spin (no forward progress) */
        }
        *pp = p;
        return s;
    }
    {
        size_t e = flow_scalar_end(y, p, end);
        toc_node *sc = node_new(ar, TOC_NODE_SCALAR);
        const char *__null_terminated str;
        if (!sc) return NULL;
        str = unescape_scalar(ar, y, p, (int)(e - p));
        if (!str) return NULL; /* OOM: never leave a NULL scalar */
        node_set_scalar(sc, str);
        *pp = e;
        return sc;
    }
}

/* ---- block structure ----------------------------------------------------- */
/* colon index within text[s .. s+len), or -1 */
static int find_colon(const yparser *y, size_t s, int len) {
    const char *t = y_text(y);
    int i, q = 0;
    char qc = 0;
    for (i = 0; i < len; ++i) {
        char c = t[s + (size_t)i];
        if (q) {
            if (c == qc) q = 0;
            continue;
        }
        if (c == '"' || c == '\'') { q = 1; qc = c; continue; }
        if (c == '{' || c == '[') return -1; /* flow value, not a block key */
        if (c == ':' && (i + 1 >= len || t[s + (size_t)i + 1] == ' ')) return i;
    }
    return -1;
}

static int line_is_dash(const yparser *y, const yline *l) {
    return l->len >= 1 && y_text(y)[l->off] == '-' &&
           (l->len == 1 || y_text(y)[l->off + 1] == ' ');
}

static toc_node *_Nullable parse_block(toc_arena *ar, yparser *y, int indent);

/* Copy a block scalar's text (built in `sb`) into the arena. */
__unsafe static const char *_Nullable __null_terminated sb_to_arena(toc_arena *ar,
                                                                    const toc_sb *sb) {
    if (!sb->buf) return y_dup(ar, "", 0);
    return y_dup(ar, toc_sc_span(sb->buf, sb->len), sb->len);
}
static int sb_oom(const toc_sb *sb) { return sb->oom; }
__unsafe static void sb_line(toc_sb *sb, const char *__counted_by(n) s, size_t n) {
    toc_sb_putn(sb, s, n);
    toc_sb_putc(sb, '\n');
}
__unsafe static void sb_begin(toc_sb *sb, toc_arena *ar) { toc_sb_init(sb, &ar->alloc); }
__unsafe static void sb_end(toc_sb *sb) { toc_sb_free(sb); }

/* parse a value that may be inline (after a tag/colon) or a deeper block;
 * the inline text is text[inl .. inl+inl_len) */
static toc_node *_Nullable parse_inline_or_block(toc_arena *ar, yparser *y, size_t inl,
                                                 int inl_len,
                                                 const char *_Nullable __null_terminated tag,
                                                 int child_indent) {
    /* trim leading ws on inline */
    while (inl_len > 0 && (y_text(y)[inl] == ' ' || y_text(y)[inl] == '\t')) { ++inl; --inl_len; }
    if (inl_len > 0) {
        char c0 = y_text(y)[inl];
        if (c0 == '&' || c0 == '*') { y->err_line = -1; return NULL; }
        if (c0 == '|' || c0 == '>') {
            /* block scalar: consume deeper lines, capture concatenated text */
            toc_node *sc = node_new(ar, TOC_NODE_SCALAR);
            toc_sb sb;
            sb_begin(&sb, ar);
            while (y->i < y->n && y_lines(y)[y->i].indent >= child_indent) {
                const yline *ln = &y_lines(y)[y->i];
                sb_line(&sb, y_text(y) + ln->off, (size_t)ln->len);
                ++y->i;
            }
            if (sc) {
                node_set_scalar(sc, sb_to_arena(ar, &sb));
                node_set_tag(sc, tag);
            }
            if (sc && (!node_has_scalar(sc) || sb_oom(&sb))) sc = NULL; /* OOM: fail, not truncate */
            sb_end(&sb);
            return sc;
        }
        if (c0 == '{' || c0 == '[') {
            size_t p = inl;
            toc_node *v = parse_flow(ar, y, &p, inl + (size_t)inl_len);
            if (v) node_set_tag(v, tag);
            return v;
        }
        {
            toc_node *sc = node_new(ar, TOC_NODE_SCALAR);
            const char *__null_terminated str;
            if (!sc) return NULL;
            str = unescape_scalar(ar, y, inl, inl_len);
            if (!str) return NULL;
            node_set_scalar(sc, str);
            node_set_tag(sc, tag);
            return sc;
        }
    }
    /* no inline value: the value is the block on following deeper lines */
    if (y->i < y->n && y_lines(y)[y->i].indent >= child_indent) {
        toc_node *child = parse_block(ar, y, y_lines(y)[y->i].indent);
        if (child) node_set_tag(child, tag);
        return child;
    }
    {
        /* empty value (e.g. "isdata:") -> empty scalar carrying the tag */
        toc_node *sc = node_new(ar, TOC_NODE_SCALAR);
        if (sc) { node_set_scalar(sc, ""); node_set_tag(sc, tag); }
        return sc;
    }
}

static toc_node *_Nullable parse_block_inner(toc_arena *ar, yparser *y, int indent);

/* parse one block (map / seq / scalar) at the given indent */
static toc_node *_Nullable parse_block(toc_arena *ar, yparser *y, int indent) {
    toc_node *n;
    if (y->depth >= TOC_YAML_MAX_DEPTH || y->i >= y->n) return NULL;
    ++y->depth;
    n = parse_block_inner(ar, y, indent);
    --y->depth;
    return n;
}

/* Length of a "!<Tag>" tag body starting at text[gt] (tl bytes available). */
static int tag_len(const yparser *y, size_t gt, int tl) {
    int k = 0;
    while (k < tl && y_text(y)[gt + (size_t)k] != '>') ++k;
    return k;
}

static toc_node *_Nullable parse_block_inner(toc_arena *ar, yparser *y, int indent) {
    yline *L = &y_lines(y)[y->i];
    const char *__null_terminated blk_tag = NULL;
    /* A leading "!<Tag>" on a non-dash line: the tag applies to the block. If
     * the tag is the whole line, the block body is the following lines (same or
     * deeper indent); otherwise the remainder is the block's first line. */
    if (!line_is_dash(y, L) && L->len >= 2 && y_text(y)[L->off] == '!' &&
        y_text(y)[L->off + 1] == '<') {
        size_t gt = L->off + 2;
        int tl = L->len - 2, k = tag_len(y, gt, tl);
        size_t rest;
        int rest_len;
        blk_tag = y_dup_text(ar, y, gt, (size_t)k);
        rest = gt + (size_t)(k < tl ? k + 1 : k);
        rest_len = (int)(L->off + (size_t)L->len - rest);
        while (rest_len > 0 && y_text(y)[rest] == ' ') { ++rest; --rest_len; }
        if (rest_len == 0) {
            toc_node *node;
            ++y->i; /* consume the tag-only line */
            if (y->i < y->n && y_lines(y)[y->i].indent >= indent)
                node = parse_block(ar, y, y_lines(y)[y->i].indent);
            else
                node = node_new(ar, TOC_NODE_SCALAR);
            if (node) node_set_tag(node, blk_tag);
            return node;
        }
        if (y_text(y)[rest] == '{' || y_text(y)[rest] == '[') {
            size_t p = rest;
            toc_node *v = parse_flow(ar, y, &p, rest + (size_t)rest_len);
            if (v) node_set_tag(v, blk_tag);
            ++y->i;
            return v;
        }
        /* rewrite L to the remainder (same indent) and fall through */
        L->off = rest;
        L->len = rest_len;
    }
    if (line_is_dash(y, L)) {
        toc_node *seq = node_new(ar, TOC_NODE_SEQ);
        if (!seq) return NULL;
        while (y->i < y->n && y_lines(y)[y->i].indent == indent &&
               line_is_dash(y, &y_lines(y)[y->i])) {
            yline *d = &y_lines(y)[y->i];
            int dash_col = d->indent;
            int content_col;
            size_t rest = d->off + 1;
            int rest_len = d->len - 1;
            while (rest_len > 0 && y_text(y)[rest] == ' ') { ++rest; --rest_len; }
            content_col = dash_col + (int)(rest - d->off);
            if (rest_len == 0) {
                /* item block on following deeper lines */
                ++y->i;
                if (y->i < y->n && y_lines(y)[y->i].indent > dash_col) {
                    toc_node *it = parse_block(ar, y, y_lines(y)[y->i].indent);
                    if (!it || !seq_push(ar, seq, it)) return NULL;
                } else {
                    toc_node *it = node_new(ar, TOC_NODE_SCALAR);
                    if (!it || !seq_push(ar, seq, it)) return NULL;
                }
            } else {
                /* rewrite this line as content at content_col, parse as block */
                d->off = rest;
                d->len = rest_len;
                d->indent = content_col;
                {
                    toc_node *it = parse_block(ar, y, content_col);
                    if (!it || !seq_push(ar, seq, it)) return NULL;
                }
            }
        }
        if (blk_tag) node_set_tag(seq, blk_tag);
        return seq;
    }
    {
        int colon = find_colon(y, L->off, L->len);
        if (colon < 0) {
            /* a bare scalar line */
            toc_node *sc = node_new(ar, TOC_NODE_SCALAR);
            if (sc) {
                node_set_scalar(sc, unescape_scalar(ar, y, L->off, L->len));
                node_set_tag(sc, blk_tag);
            }
            ++y->i;
            return (sc && node_has_scalar(sc)) ? sc : NULL;
        }
        /* mapping: collect all key: value lines at this indent */
        {
            toc_node *map = node_new(ar, TOC_NODE_MAP);
            if (!map) return NULL;
            while (y->i < y->n && y_lines(y)[y->i].indent == indent &&
                   !line_is_dash(y, &y_lines(y)[y->i])) {
                yline *ln = &y_lines(y)[y->i];
                int cc = find_colon(y, ln->off, ln->len);
                const char *__null_terminated key;
                size_t val;
                int val_len;
                const char *__null_terminated tag = NULL;
                int child_indent = indent + 1;
                toc_node *v;
                if (cc < 0) break; /* not a map line */
                key = unescape_scalar(ar, y, ln->off, cc);
                if (!key) return NULL; /* OOM: a NULL key would reach strcmp */
                val = ln->off + (size_t)cc + 1;
                val_len = ln->len - cc - 1;
                while (val_len > 0 && y_text(y)[val] == ' ') { ++val; --val_len; }
                /* tag on the value? */
                if (val_len >= 2 && y_text(y)[val] == '!' && y_text(y)[val + 1] == '<') {
                    size_t gt = val + 2;
                    int tl = val_len - 2, k = tag_len(y, gt, tl);
                    tag = y_dup_text(ar, y, gt, (size_t)k);
                    val = gt + (size_t)(k < tl ? k + 1 : k);
                    val_len = (int)(ln->off + (size_t)ln->len - val);
                    while (val_len > 0 && y_text(y)[val] == ' ') { ++val; --val_len; }
                }
                ++y->i; /* consume the key line before reading children */
                if (y->i < y->n && y_lines(y)[y->i].indent > indent)
                    child_indent = y_lines(y)[y->i].indent;
                v = parse_inline_or_block(ar, y, val, val_len, tag, child_indent);
                if (!v || !map_push(ar, map, key, v)) return NULL;
            }
            if (blk_tag) node_set_tag(map, blk_tag);
            return map;
        }
    }
}

/* ---- preprocessing: split into significant lines -------------------------- */
/* comment start within text[s .. s+len), or len */
static int strip_comment(const char *__counted_by(tlen) t, size_t tlen, size_t s, int len) {
    int i, q = 0;
    char qc = 0;
    (void)tlen; /* bound only under Safe C */
    for (i = 0; i < len; ++i) {
        char c = t[s + (size_t)i];
        if (q) {
            if (c == qc) q = 0;
            continue;
        }
        if (c == '"' || c == '\'') { q = 1; qc = c; continue; }
        if (c == '#' && (i == 0 || t[s + (size_t)i - 1] == ' ' || t[s + (size_t)i - 1] == '\t'))
            return i;
    }
    return len;
}

toc_node *_Nullable toc_yaml_parse_tree(toc_arena *ar,
                                        const char *__counted_by(len) text,
                                        size_t len, toc_result *rc,
                                        int *_Nullable err_line) {
    yparser y;
    size_t p = 0;
    int cap = 64, ln = 0;
    yline *lines = y_lines_alloc(ar, (size_t)cap);
    int count = 0;
    toc_node *root;
    if (len > TOC_YAML_MAX_BYTES) { *rc = TOC_ERROR_PARSE; return NULL; }
    if (!lines) { *rc = TOC_ERROR_OUT_OF_MEMORY; return NULL; }
    while (p < len) {
        size_t bol = p;
        int indent = 0, l;
        while (p < len && text[p] != '\n') ++p;
        l = (int)(p - bol);
        if (p < len) ++p; /* skip newline */
        ++ln;
        /* compute indent; reject tabs in indentation */
        {
            size_t q = bol;
            while (q < bol + (size_t)l && (text[q] == ' ' || text[q] == '\t')) {
                if (text[q] == '\t') {
                    if (err_line) *err_line = ln;
                    *rc = TOC_ERROR_PARSE;
                    return NULL;
                }
                ++indent;
                ++q;
            }
            l -= (int)(q - bol);
            bol = q;
        }
        l = strip_comment(text, len, bol, l);
        while (l > 0 && (text[bol + (size_t)l - 1] == ' ' || text[bol + (size_t)l - 1] == '\t' ||
                         text[bol + (size_t)l - 1] == '\r'))
            --l;
        if (l == 0) continue; /* blank/comment-only */
        if (l == 3 && text[bol] == '-' && text[bol + 1] == '-' && text[bol + 2] == '-')
            continue; /* tolerate a single doc start */
        if (l >= 3 && text[bol] == '.' && text[bol + 1] == '.' && text[bol + 2] == '.') break;
        if (count == cap) {
            int ncap;
            yline *nl;
            if (cap > INT_MAX / 2) { *rc = TOC_ERROR_PARSE; return NULL; }
            ncap = cap * 2;
            nl = y_lines_alloc(ar, (size_t)ncap);
            if (!nl) { *rc = TOC_ERROR_OUT_OF_MEMORY; return NULL; }
            memcpy(nl, lines, (size_t)count * sizeof(yline));
            lines = nl;
            cap = ncap;
        }
        lines[count].off = bol;
        lines[count].len = l;
        lines[count].indent = indent;
        lines[count].lineno = ln;
        ++count;
    }
    y.text = text;
    y.tlen = len;
    y.lines = lines;
    y.cap = cap;
    y.n = count;
    y.i = 0;
    y.err_line = 0;
    y.depth = 0;
    if (count == 0) {
        root = node_new(ar, TOC_NODE_MAP);
        *rc = root ? TOC_SUCCESS : TOC_ERROR_OUT_OF_MEMORY;
        return root;
    }
    root = parse_block(ar, &y, lines[0].indent);
    if (!root) {
        if (err_line) *err_line = y.err_line ? y.err_line : -1;
        *rc = TOC_ERROR_PARSE;
        return NULL;
    }
    if (y.i != y.n) {
        /* trailing unparsed content (indentation inconsistency) */
        if (err_line) *err_line = lines[y.i].lineno;
        *rc = TOC_ERROR_PARSE;
        return NULL;
    }
    *rc = TOC_SUCCESS;
    return root;
}

/* ---- lookup helpers ------------------------------------------------------ */
const toc_node *_Nullable toc_yaml_map_get(const toc_node *_Nullable n,
                                           const char *_Nullable __null_terminated key) {
    size_t i;
    if (!n || n->kind != TOC_NODE_MAP) return NULL;
    for (i = 0; i < n->n_pairs; ++i)
        if (toc_strcmp(toc_sc_node_key(n, i), key) == 0) return toc_sc_node_val(n, i);
    return NULL;
}

const char *_Nullable __null_terminated toc_yaml_scalar(const toc_node *_Nullable n) {
    if (!n || n->kind != TOC_NODE_SCALAR) return NULL;
    return toc_sc_node_scalar(n);
}

const toc_node *_Nullable toc_node_map_get(const toc_node *_Nullable n,
                                           const char *_Nullable __null_terminated key) {
    return toc_yaml_map_get(n, key);
}

const char *_Nullable __null_terminated toc_node_scalar(const toc_node *_Nullable n) {
    return toc_yaml_scalar(n);
}
