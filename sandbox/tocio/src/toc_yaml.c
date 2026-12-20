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
#include "toc_yaml_trust.h"
#include <limits.h>

/* yline/yparser and the audited builders: toc_yaml_trust.h. */

/* Hostile-input bounds. Real OCIO configs nest well under 20 levels and are a
 * few hundred KiB; these keep recursion and line arithmetic (int) safe. */
#define TOC_YAML_MAX_DEPTH 128
#define TOC_YAML_MAX_BYTES ((size_t)64u << 20)

/* ---- parser views and arena helpers (audited) ----------------------------- */

/* Copy s[0..n) into the arena, NUL-terminated (toc_arena_strndup). */
/* text[off .. off+n) into the arena. */
static int node_has_scalar(const toc_node *n) { return toc_sc_node_scalar(n) != NULL; }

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

/* A scalar node holding text[off..off+len): the arena may grow between the
 * text copy and the node allocation, so both are made here, in order. */
__unsafe static toc_node *_Nullable y_scalar_node_text(toc_arena *ar, yparser *y,
                                                       size_t off, size_t len,
                                                       const char *_Unchecked _Nullable tag) {
    const char *__null_terminated str = unescape_scalar(ar, y, off, (int)len);
    toc_node *n;
    if (!str) return NULL;
    n = node_new(ar, TOC_NODE_SCALAR);
    if (!n) return NULL;
    n->scalar = str;
    n->tag = tag;
    return n;
}

/* The tag-only line: copy its tag, then parse the body (or make an empty
 * scalar) and attach the tag. Both allocations touch the arena, so the
 * sequence is audited here. */
static toc_node *_Nullable parse_block(toc_arena *ar, yparser *y, int indent);

__unsafe static toc_node *_Nullable y_tagged_block(toc_arena *ar, yparser *y,
                                                   int indent, size_t gt, size_t k) {
    const char *tag = y_dup_text(ar, y, gt, k);
    toc_node *node;
    ++y->i; /* consume the tag-only line */
    if (y->i < y->n && y_lines(y)[y->i].indent >= indent)
        node = parse_block(ar, y, y_lines(y)[y->i].indent);
    else
        node = node_new(ar, TOC_NODE_SCALAR);
    if (node) node->tag = tag;
    return node;
}

static toc_node *_Nullable parse_flow(toc_arena *ar, yparser *y, size_t *pp, size_t end);
/* One flow-map entry: parse the value, unescape the key text at [kp,ke), and
 * push the pair into m. Every step may grow the arena, so they stay together. */
__unsafe static int y_flow_pair(yparser *y, toc_node *_Unchecked _Nullable m,
                                size_t kp, size_t ke, size_t *pp, size_t end) {
    toc_arena *ar = __unsafe_forge_single(toc_arena *, y->ar);
    toc_node *mp = __unsafe_forge_single(toc_node *, m);
    toc_node *v = parse_flow(ar, y, pp, end);
    const char *key = unescape_scalar(ar, y, kp, (int)(ke - kp));
    if (!mp || !v || !key) return 0;
    return map_push(ar, mp, key, v);
}

/* Parse one block item (at indent) and append it to seq. */
__unsafe static int y_seq_add_block(yparser *y, toc_node *_Unchecked _Nullable seq, int indent) {
    toc_arena *ar = __unsafe_forge_single(toc_arena *, y->ar);
    toc_node *sp = __unsafe_forge_single(toc_node *, seq);
    toc_node *it = parse_block(ar, y, indent);
    if (!sp || !it) return 0;
    return seq_push(ar, sp, it);
}

/* Attach the block tag copied from [gt, gt+k) to n (the copy may grow the
 * arena after n was made). */
__unsafe static void y_apply_tag(yparser *y, toc_node *_Unchecked _Nullable n, size_t gt, size_t k) {
    toc_arena *ar = __unsafe_forge_single(toc_arena *, y->ar);
    toc_node *np = __unsafe_forge_single(toc_node *, n);
    if (np) np->tag = y_dup_text(ar, y, gt, k);
}

/* Push one map entry for the unchecked map. */
__unsafe static int y_map_push(yparser *y, toc_node *_Unchecked _Nullable map,
                               const char *__null_terminated key,
                               toc_node *_Unchecked _Nullable val) {
    toc_arena *ar = __unsafe_forge_single(toc_arena *, y->ar);
    toc_node *mp = __unsafe_forge_single(toc_node *, map);
    toc_node *vp = __unsafe_forge_single(toc_node *, val);
    if (!mp || !vp) return 0;
    return map_push(ar, mp, key, vp);
}

/* Attach the block tag copied from [gt, gt+k) to the unchecked seq. */
__unsafe static void y_seq_set_tag(yparser *y, toc_node *_Unchecked _Nullable seq,
                                   size_t gt, size_t k) {
    toc_arena *ar = __unsafe_forge_single(toc_arena *, y->ar);
    toc_node *sp = __unsafe_forge_single(toc_node *, seq);
    const char *tag = y_dup_text(ar, y, gt, k);
    if (sp) sp->tag = tag;
}

/* Append a fresh scalar node to the unchecked seq. */
__unsafe static int y_seq_add_scalar(yparser *y, toc_node *_Unchecked _Nullable seq) {
    toc_arena *ar = __unsafe_forge_single(toc_arena *, y->ar);
    toc_node *sp = __unsafe_forge_single(toc_node *, seq);
    toc_node *it = node_new(ar, TOC_NODE_SCALAR);
    if (!sp || !it) return 0;
    return seq_push(ar, sp, it);
}

/* One flow-sequence item: parse the value and append it to the unchecked seq. */
__unsafe static int y_flow_seq_item(yparser *y, toc_node *_Unchecked _Nullable s,
                                    size_t *pp, size_t end) {
    toc_arena *ar = __unsafe_forge_single(toc_arena *, y->ar);
    toc_node *sp = __unsafe_forge_single(toc_node *, s);
    toc_node *v = parse_flow(ar, y, pp, end);
    if (!sp || !v) return 0;
    return seq_push(ar, sp, v);
}

/* Parse a flow value at [p,end) and attach the block tag copied from
 * [gt, gt+k) (the copy may grow the arena after the parse). */
__unsafe static toc_node *_Nullable y_flow_tagged(toc_arena *ar, yparser *y,
                                                  size_t p, size_t end,
                                                  size_t gt, size_t k) {
    toc_node *v = parse_flow(ar, y, &p, end);
    const char *tag = y_dup_text(ar, y, gt, k);
    if (!v) return NULL;
    v->tag = tag;
    return v;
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
        toc_node *_Unchecked _Nullable m = node_new(ar, TOC_NODE_MAP);
        ++p;
        for (;;) {
            size_t ke, kp;
            p = flow_skip_ws(y, p, end);
            if (p < end && y_text(y)[p] == '}') { ++p; break; }
            kp = p;
            ke = flow_scalar_end(y, p, end);
            p = flow_skip_ws(y, ke, end);
            if (p < end && y_text(y)[p] == ':') ++p;
            if (!y_flow_pair(y, m, kp, ke, &p, end)) return NULL;
            p = flow_skip_ws(y, p, end);
            if (p < end && y_text(y)[p] == ',') { ++p; continue; }
            if (p < end && y_text(y)[p] == '}') { ++p; break; }
            if (p >= end) break;
            break; /* unexpected char: stop rather than spin (no forward progress) */
        }
        *pp = p;
        __unsafe { return m; }
    }
    if (y_text(y)[p] == '[') {
        toc_node *_Unchecked _Nullable s = node_new(ar, TOC_NODE_SEQ);
        ++p;
        for (;;) {
            p = flow_skip_ws(y, p, end);
            if (p < end && y_text(y)[p] == ']') { ++p; break; }
            if (!y_flow_seq_item(y, s, &p, end)) return NULL;
            p = flow_skip_ws(y, p, end);
            if (p < end && y_text(y)[p] == ',') { ++p; continue; }
            if (p < end && y_text(y)[p] == ']') { ++p; break; }
            if (p >= end) break;
            break; /* unexpected char: stop rather than spin (no forward progress) */
        }
        *pp = p;
        __unsafe { return s; }
    }
    {
        size_t e = flow_scalar_end(y, p, end);
        toc_node *sc = y_scalar_node_text(ar, y, p, e - p, NULL);
        if (!sc) return NULL; /* OOM: never leave a NULL scalar */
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
static int sb_oom(const toc_sb *sb) { return sb->oom; }
static void sb_line(toc_sb *sb, const char *__counted_by(n) s, size_t n) {
    toc_sc_sb_putn(sb, s, n);
    toc_sc_sb_putc(sb, '\n');
}

/* parse a value that may be inline (after a tag/colon) or a deeper block;
 * the inline text is text[inl .. inl+inl_len) */
static toc_node *_Nullable parse_inline_or_block(toc_arena *ar, yparser *y, size_t inl,
                                                 int inl_len, int child_indent) {
    /* trim leading ws on inline */
    while (inl_len > 0 && (y_text(y)[inl] == ' ' || y_text(y)[inl] == '\t')) { ++inl; --inl_len; }
    if (inl_len > 0) {
        char c0 = y_text(y)[inl];
        if (c0 == '&' || c0 == '*') { y->err_line = -1; return NULL; }
        if (c0 == '|' || c0 == '>') {
            /* block scalar: consume deeper lines, capture concatenated text */
            toc_node *sc = node_new(ar, TOC_NODE_SCALAR);
            toc_sb sb;
            toc_sc_sb_init(&sb, &ar->alloc);
            while (y->i < y->n && y_lines(y)[y->i].indent >= child_indent) {
                const yline *ln = &y_lines(y)[y->i];
                sb_line(&sb, y_text(y) + ln->off, (size_t)ln->len);
                ++y->i;
            }
            if (sc) sc = y_scalar_node(ar, &sb, NULL);
            /* OOM: fail, not truncate */
            if (sc && (!node_has_scalar(sc) || sb_oom(&sb))) sc = NULL;
            toc_sc_sb_free(&sb);
            return sc;
        }
        if (c0 == '{' || c0 == '[') {
            size_t p = inl;
            return parse_flow(ar, y, &p, inl + (size_t)inl_len);
        }
        return y_scalar_node_text(ar, y, inl, inl_len, NULL);
    }
    /* no inline value: the value is the block on following deeper lines */
    if (y->i < y->n && y_lines(y)[y->i].indent >= child_indent) {
        toc_node *child = parse_block(ar, y, y_lines(y)[y->i].indent);
        return child;
    }
    {
        /* empty value (e.g. "isdata:") -> empty scalar carrying the tag */
        toc_node *sc = node_new(ar, TOC_NODE_SCALAR);
        if (sc) node_set_scalar(sc, "");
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
    int have_tag = 0;
    size_t tag_gt = 0, tag_k = 0;
    /* A leading "!<Tag>" on a non-dash line: the tag applies to the block. If
     * the tag is the whole line, the block body is the following lines (same or
     * deeper indent); otherwise the remainder is the block's first line. */
    if (!line_is_dash(y, L) && L->len >= 2 && y_text(y)[L->off] == '!' &&
        y_text(y)[L->off + 1] == '<') {
        size_t gt = L->off + 2;
        int tl = L->len - 2, k = tag_len(y, gt, tl);
        size_t rest;
        int rest_len;
        tag_gt = gt; tag_k = (size_t)k; have_tag = 1;
        rest = gt + (size_t)(k < tl ? k + 1 : k);
        rest_len = (int)(L->off + (size_t)L->len - rest);
        while (rest_len > 0 && y_text(y)[rest] == ' ') { ++rest; --rest_len; }
        if (rest_len == 0) return y_tagged_block(ar, y, indent, gt, (size_t)k);
        if (y_text(y)[rest] == '{' || y_text(y)[rest] == '[') {
            toc_node *v = y_flow_tagged(ar, y, rest, rest + (size_t)rest_len,
                                       gt, (size_t)k);
            ++y->i;
            return v;
        }
        /* rewrite L to the remainder (same indent) and fall through */
        L->off = rest;
        L->len = rest_len;
    }
    if (line_is_dash(y, L)) {
        toc_node *_Unchecked _Nullable seq = node_new(ar, TOC_NODE_SEQ);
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
                    if (!y_seq_add_block(y, seq, y_lines(y)[y->i].indent))
                        return NULL;
                } else {
                    if (!y_seq_add_scalar(y, seq)) return NULL;
                }
            } else {
                /* rewrite this line as content at content_col, parse as block */
                d->off = rest;
                d->len = rest_len;
                d->indent = content_col;
                if (!y_seq_add_block(y, seq, content_col)) return NULL;
            }
        }
        if (have_tag) y_seq_set_tag(y, seq, tag_gt, tag_k);
        __unsafe { return seq; }
    }
    {
        int colon = find_colon(y, L->off, L->len);
        if (colon < 0) {
            /* a bare scalar line */
            toc_node *sc = y_scalar_node_text(ar, y, L->off, L->len, NULL);
            if (sc && have_tag) y_apply_tag(y, sc, tag_gt, tag_k);
            ++y->i;
            return (sc && node_has_scalar(sc)) ? sc : NULL;
        }
        /* mapping: collect all key: value lines at this indent */
        {
            toc_node *_Unchecked _Nullable map = node_new(ar, TOC_NODE_MAP);
            if (!map) return NULL;
            while (y->i < y->n && y_lines(y)[y->i].indent == indent &&
                   !line_is_dash(y, &y_lines(y)[y->i])) {
                yline *ln = &y_lines(y)[y->i];
                int cc = find_colon(y, ln->off, ln->len);
                const char *__null_terminated key;
                size_t val;
                int val_len;
                size_t tag_gt = 0, tag_k = 0;
                int have_vtag = 0;
                int child_indent = indent + 1;
                toc_node *_Unchecked _Nullable v;
                size_t key_off;
                if (cc < 0) break; /* not a map line */
                key_off = ln->off;
                val = ln->off + (size_t)cc + 1;
                val_len = ln->len - cc - 1;
                while (val_len > 0 && y_text(y)[val] == ' ') { ++val; --val_len; }
                /* tag on the value? */
                if (val_len >= 2 && y_text(y)[val] == '!' && y_text(y)[val + 1] == '<') {
                    size_t gt = val + 2;
                    int tl = val_len - 2, k = tag_len(y, gt, tl);
                    tag_gt = gt; tag_k = (size_t)k; have_vtag = 1;
                    val = gt + (size_t)(k < tl ? k + 1 : k);
                    val_len = (int)(ln->off + (size_t)ln->len - val);
                    while (val_len > 0 && y_text(y)[val] == ' ') { ++val; --val_len; }
                }
                ++y->i; /* consume the key line before reading children */
                if (y->i < y->n && y_lines(y)[y->i].indent > indent)
                    child_indent = y_lines(y)[y->i].indent;
                v = parse_inline_or_block(ar, y, val, val_len, child_indent);
                if (have_vtag) y_apply_tag(y, v, tag_gt, tag_k);
                /* after the parse: the arena may have grown */
                key = unescape_scalar(ar, y, key_off, cc);
                if (!key) return NULL; /* OOM: a NULL key would reach strcmp */
                if (!y_map_push(y, map, key, v)) return NULL;
            }
            if (have_tag) y_apply_tag(y, map, tag_gt, tag_k);
            __unsafe { return map; }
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
            y.lines = lines; /* the live table, read back through the view */
            y.cap = cap;
            nl = y_lines_alloc(ar, (size_t)ncap);
            if (!nl) { *rc = TOC_ERROR_OUT_OF_MEMORY; return NULL; }
            {
                const yline *old = y_lines(&y);
                int k;
                for (k = 0; k < count; ++k) nl[k] = old[k];
            }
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
    y.ar = ar;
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
        if (err_line) *err_line = y_lines(&y)[y.i].lineno;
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
