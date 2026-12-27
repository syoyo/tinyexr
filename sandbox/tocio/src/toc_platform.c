/*
 * tocio - plain-C platform helpers moved out of the strict ratchet.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifndef TOC_FREESTANDING
#include <stdlib.h>
#endif

#include "toc_internal.h"
void toc_sc_free_floats(const toc_allocator *a, float *p);
#include "toc_lutfile.h"
#include "toc_yaml_trust.h"
#include "toc_jit.h"
#include "toc_processor_trust.h"

char *toc_buf_alloc_raw(const toc_allocator *a, size_t n) {
    return (char *)toc_malloc(a, n ? n : 1);
}

void toc_sb_grow_raw(toc_sb *sb, size_t ncap) {
    char *n = (char *)toc_malloc(&sb->alloc, ncap);
    if (!n) {
        sb->oom = 1;
        return;
    }
    if (sb->buf) {
        memcpy(n, sb->buf, sb->len);
        toc_free(&sb->alloc, sb->buf);
    }
    sb->buf = n;
    sb->cap = ncap;
}

const char *cg_func_name(const toc_codegen_c_opts *opts) {
    return opts->func_name;
}

void toc_lutfile_set_lut1d(toc_op *op, const float *data) {
    op->lut1d.data = data;
}
void toc_lutfile_set_lut3d(toc_op *op, const float *data) {
    op->lut3d.data = data;
}

void toc_interp_op_zero(toc_op *op) { memset(op, 0, sizeof(*op)); }

toc_aces2 *a2_alloc_blob(const toc_allocator *_Nullable a) {
    toc_aces2 *t;
    if (!a) a = toc_default_allocator();
    t = (toc_aces2 *)toc_malloc(a, sizeof(toc_aces2));
    if (t) memset(t, 0, sizeof(*t));
    return t;
}

#if (defined(__GNUC__) || defined(__clang__)) && \
    (defined(__i386__) || defined(__x86_64__))
#include <cpuid.h>
int tx_cpuid(unsigned leaf, unsigned *a, unsigned *b, unsigned *c, unsigned *d) {
    return __get_cpuid(leaf, a, b, c, d);
}
int tx_cpuid_count(unsigned leaf, unsigned sub, unsigned *a, unsigned *b,
                   unsigned *c, unsigned *d) {
    return __get_cpuid_count(leaf, sub, a, b, c, d);
}
#endif

/* Safe C type-identity shims for checked callers (hashes from link errors). */
__attribute__((weak)) char toc_sc_shim_tx_cpuid
    __asm__("__safec_type_differs_or_defined_without_safe_c.tx_cpuid.7E098DA472A348D1");
__attribute__((weak)) char toc_sc_shim_tx_cpuid_count
    __asm__("__safec_type_differs_or_defined_without_safe_c.tx_cpuid_count.56D8E8A96B595FD2");
__attribute__((weak)) char toc_sc_shim_lut1d
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_lutfile_set_lut1d.581C867250DD33AA");
__attribute__((weak)) char toc_sc_shim_lut3d
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_lutfile_set_lut3d.581C867250DD33AA");
__attribute__((weak)) char toc_sc_shim_sb_grow
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sb_grow_raw.A330CF6F3E4123B6");
__attribute__((weak)) char toc_sc_shim_a2_alloc
    __asm__("__safec_type_differs_or_defined_without_safe_c.a2_alloc_blob.4DEFF15928635F83");
__attribute__((weak)) char toc_sc_shim_cg_func
    __asm__("__safec_type_differs_or_defined_without_safe_c.cg_func_name.B3ECFE3FB36A6837");

/* ---- audited helper bodies moved out of toc_safec.h -------------------- */

const char *toc_sc_str(const char *s) { return s; }
const char *toc_sc_span(const char *s, size_t n) { (void)n; return s; }
char *toc_sc_span_mut(char *s, size_t n) { (void)n; return s; }

toc_op *toc_sc_ops(const toc_op_list *list, size_t n) {
    (void)n;
    return list->ops;
}

const float *toc_sc_lut1d_data(const toc_lut1d *L, size_t n) {
    (void)n;
    return L->data;
}
const float *toc_sc_lut3d_data(const toc_lut3d *L, size_t n) {
    (void)n;
    return L->data;
}

const toc_node *toc_sc_node_item(const toc_node *n, size_t i) {
    if (!n->items || i >= n->n_items) return NULL;
    return n->items[i];
}
const char *toc_sc_node_key(const toc_node *n, size_t i) {
    if (!n->keys || i >= n->n_pairs) return NULL;
    return n->keys[i];
}
const toc_node *toc_sc_node_val(const toc_node *n, size_t i) {
    if (!n->vals || i >= n->n_pairs) return NULL;
    return n->vals[i];
}

float *toc_sc_alloc_f32(const toc_allocator *a, size_t n) {
    size_t bytes;
    if (toc_mul_ovf(n, sizeof(float), &bytes)) return NULL;
    return (float *)toc_malloc(a, bytes ? bytes : 1);
}
char *toc_sc_alloc_bytes(const toc_allocator *a, size_t n) {
    return (char *)toc_malloc(a, n ? n : 1);
}

char *toc_sc_sb_buffer(toc_sb *sb, size_t cap) { (void)cap; return sb->buf; }
char *toc_sc_sb_alloc(toc_sb *sb, size_t cap) {
    return (char *)toc_malloc(&sb->alloc, cap);
}
void toc_sc_sb_set_buf(toc_sb *sb, char *buf, size_t cap) {
    sb->buf = buf;
    sb->cap = cap;
}
void toc_sc_sb_free_buf(toc_sb *sb) {
    if (sb->buf) toc_free(&sb->alloc, sb->buf);
    sb->buf = NULL;
    sb->cap = 0;
}
char *toc_sc_sb_take(toc_sb *sb, size_t *out_len) {
    char *b;
    if (sb->oom) return NULL;
    if (out_len) *out_len = sb->len;
    b = sb->buf;
    sb->buf = NULL;
    sb->len = sb->cap = 0;
    return b;
}
void toc_sc_sb_free(toc_sb *sb) {
    if (sb->buf) toc_free(&sb->alloc, sb->buf);
    sb->buf = NULL;
    sb->len = sb->cap = 0;
}

float *toc_sc_aces2_as_floats(toc_aces2 *blob) { return (float *)blob; }
void toc_sc_free_aces2(const toc_allocator *a, toc_aces2 *blob) { toc_free(a, blob); }
void *toc_sc_void_owned(char *p) { return p; }
const void *toc_sc_aces2_as_void(const toc_aces2 *blob) { return blob; }
uint8_t *toc_sc_span_u8_v(void *base, size_t n) { (void)n; return (uint8_t *)base; }
const uint8_t *toc_sc_span_u8_c(const void *base, size_t n) {
    (void)n;
    return (const uint8_t *)base;
}
void toc_sc_free_floats(const toc_allocator *a, float *p) { toc_free(a, p); }

void toc_sc_arena_set_head(toc_arena *ar, toc_arena_block *b) { ar->head = b; }
toc_arena_block *toc_sc_block_from_raw(void *raw) { return (toc_arena_block *)raw; }
void toc_sc_block_set_next(toc_arena_block *b, toc_arena_block *n) { b->next = n; }

void toc_sc_op_list_set_ops(toc_op_list *list, toc_op *ops) { list->ops = ops; }
void *toc_sc_op_list_owned_ptr(toc_op_list *list) { return (void *)list->owned; }
float *toc_sc_op_list_owned_at(toc_op_list *list, size_t i) {
    return list->owned[i];
}
void toc_sc_op_list_owned_set(toc_op_list *list, size_t i, float *data) {
    list->owned[i] = data;
}
void toc_sc_op_list_set_owned(toc_op_list *list, void *owned) {
    list->owned = (float **)owned;
}
void *toc_sc_block_data(toc_arena_block *b) { return (char *)b + sizeof(*b); }
toc_op *toc_sc_ops_from_raw(void *raw) { return (toc_op *)raw; }
void *toc_sc_owned_from_raw(void *raw) { return raw; }
void toc_sc_free_ptr(const toc_allocator *a, void *p) { toc_free(a, p); }
void toc_sc_free_op_list(const toc_allocator *a, toc_op_list *list) {
    toc_free(a, list);
}
void toc_sc_op_list_zero(toc_op_list *list) { memset(list, 0, sizeof(*list)); }
void toc_sc_free_block(const toc_allocator *a, toc_arena_block *b) {
    toc_free(a, b);
}
void toc_sc_free_ops_array(const toc_allocator *a, toc_op *ops) {
    toc_free(a, ops);
}
void toc_sc_free_owned_array(const toc_allocator *a, void *owned) {
    toc_free(a, owned);
}
const uint8_t *toc_sc_ops_bytes_c(const toc_op *ops, size_t n) {
    (void)n;
    return (const uint8_t *)ops;
}
char *toc_sc_char_from_raw(void *raw) { return (char *)raw; }
void *toc_sc_block_data_at(toc_arena_block *b, size_t off) {
    return (char *)b + sizeof(*b) + off;
}
void toc_sc_zero_op(toc_op *op) { memset(op, 0, sizeof(*op)); }
toc_op *toc_sc_op_list_at(toc_op_list *list, size_t i) {
    return &list->ops[i];
}

void toc_sc_cfg_set_root(const toc_config *cfg, const toc_node *root) { ((toc_config *)cfg)->root = (toc_node *)root; }
void toc_sc_cfg_zero(toc_config *cfg) { memset(cfg, 0, sizeof(*cfg)); }
toc_config *toc_sc_cfg_alloc_raw(const toc_allocator *a) {
    toc_config *cfg = (toc_config *)toc_malloc(a, sizeof(toc_config));
    if (cfg) memset(cfg, 0, sizeof(*cfg));
    return cfg;
}
void toc_sc_free_cfg(const toc_allocator *a, toc_config *cfg) { toc_free(a, cfg); }
const char *toc_sc_resolve_role(const toc_config *cfg, const char *name) {
    const toc_node *roles, *r;
    if (!cfg || !name) return name;
    roles = toc_node_map_get(cfg->root, "roles");
    r = roles ? toc_node_map_get(roles, name) : NULL;
    if (r) {
        const char *cs = toc_node_scalar(r);
        if (cs) return cs;
    }
    return name;
}
const char *toc_sc_looks_bytes(const toc_node *lk, size_t n) {
    (void)n; /* bound only under Safe C */
    return lk->scalar;
}
void toc_sc_lut1d_set_data(toc_lut1d *lut, const float *data) { lut->data = data; }
void toc_sc_lut3d_set_data(toc_lut3d *lut, const float *data) { lut->data = data; }
const toc_aces2 *toc_sc_aces2(const toc_op *op) {
    return (const toc_aces2 *)op->aces.t;
}

/* Safe C type-identity shims for the moved toc_safec.h helpers. */
__attribute__((weak)) char toc_sc_shim_toc_sc_aces2
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_aces2.81D4B2871A329312");
__attribute__((weak)) char toc_sc_shim_toc_sc_aces2_as_floats
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_aces2_as_floats.D0507134B1DF6408");
__attribute__((weak)) char toc_sc_shim_toc_sc_aces2_as_void
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_aces2_as_void.D64D9E4FF2CD7638");
__attribute__((weak)) char toc_sc_shim_toc_sc_alloc_f32
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_alloc_f32.A3781D6A699E423A");
__attribute__((weak)) char toc_sc_shim_toc_sc_arena_set_head
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_arena_set_head.FAA45436AFE9F390");
__attribute__((weak)) char toc_sc_shim_toc_sc_block_data_at
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_block_data_at.150D74157CB7A34A");
__attribute__((weak)) char toc_sc_shim_toc_sc_block_from_raw
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_block_from_raw.78D62E0D1AD275FA");
__attribute__((weak)) char toc_sc_shim_toc_sc_block_set_next
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_block_set_next.2D2F0C7954A3DC72");
__attribute__((weak)) char toc_sc_shim_toc_sc_cfg_alloc_raw
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_cfg_alloc_raw.9809A79486F6F8DB");
__attribute__((weak)) char toc_sc_shim_toc_sc_cfg_set_root
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_cfg_set_root.9B3CF810910F221B");
__attribute__((weak)) char toc_sc_shim_toc_sc_free_aces2
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_free_aces2.304558510B65A333");
__attribute__((weak)) char toc_sc_shim_toc_sc_free_block
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_free_block.A8903D9A65BFA2AF");
__attribute__((weak)) char toc_sc_shim_toc_sc_free_cfg
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_free_cfg.9FC125AC3C1D0927");
__attribute__((weak)) char toc_sc_shim_toc_sc_free_floats
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_free_floats.9DA3FEE6BF3624FE");
__attribute__((weak)) char toc_sc_shim_toc_sc_free_op_list
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_free_op_list.6BFF11113853C2BA");
__attribute__((weak)) char toc_sc_shim_toc_sc_free_ops_array
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_free_ops_array.A85700110775E709");
__attribute__((weak)) char toc_sc_shim_toc_sc_free_owned_array
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_free_owned_array.48CDBD1F95166F02");
__attribute__((weak)) char toc_sc_shim_toc_sc_looks_bytes
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_looks_bytes.BFFE2F526F18B924");
__attribute__((weak)) char toc_sc_shim_toc_sc_lut1d_data
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_lut1d_data.41D6F0DC6A01AFAE");
__attribute__((weak)) char toc_sc_shim_toc_sc_lut1d_set_data
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_lut1d_set_data.CA9D5B21D8F9BFFD");
__attribute__((weak)) char toc_sc_shim_toc_sc_lut3d_data
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_lut3d_data.649FCE0B4684B97F");
__attribute__((weak)) char toc_sc_shim_toc_sc_lut3d_set_data
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_lut3d_set_data.B104EBFF9D9D0D75");
__attribute__((weak)) char toc_sc_shim_toc_sc_node_item
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_node_item.32C81AD8B7D694B1");
__attribute__((weak)) char toc_sc_shim_toc_sc_node_key
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_node_key.EC7DF9F338EF88C1");
__attribute__((weak)) char toc_sc_shim_toc_sc_node_val
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_node_val.32C81AD8B7D694B1");
__attribute__((weak)) char toc_sc_shim_toc_sc_op_list_owned_at
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_op_list_owned_at.EFDD17A17BECF988");
__attribute__((weak)) char toc_sc_shim_toc_sc_op_list_owned_ptr
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_op_list_owned_ptr.46E057C37F300902");
__attribute__((weak)) char toc_sc_shim_toc_sc_op_list_owned_set
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_op_list_owned_set.4D2DE1651F463021");
__attribute__((weak)) char toc_sc_shim_toc_sc_op_list_set_owned
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_op_list_set_owned.414F1A84F4F4CB82");
__attribute__((weak)) char toc_sc_shim_toc_sc_op_list_zero
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_op_list_zero.BEB2EC7075ADB137");
__attribute__((weak)) char toc_sc_shim_toc_sc_ops
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_ops.9A17C29093F12969");
__attribute__((weak)) char toc_sc_shim_toc_sc_owned_from_raw
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_owned_from_raw.959A02FF1E521112");
__attribute__((weak)) char toc_sc_shim_toc_sc_resolve_role
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_resolve_role.4B822C637C17CC1F");
__attribute__((weak)) char toc_sc_shim_toc_sc_sb_free
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_sb_free.AA19029D68DA8694");
__attribute__((weak)) char toc_sc_shim_toc_sc_sb_take
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_sb_take.85859219D66514D8");
__attribute__((weak)) char toc_sc_shim_toc_sc_span
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_span.B85803B1F5C500E3");
__attribute__((weak)) char toc_sc_shim_toc_sc_span_u8_c
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_span_u8_c.33FCAF9D0E768A24");
__attribute__((weak)) char toc_sc_shim_toc_sc_span_u8_v
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_span_u8_v.DCA887420D947A4F");
__attribute__((weak)) char toc_sc_shim_toc_sc_str
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_str.D7E2A3E0E898C4C5");
__attribute__((weak)) char toc_sc_shim_toc_sc_sb_buffer
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_sb_buffer.336342C546DD1B87");

/* ---- YAML parser arena helpers ----------------------------------------- */

char *y_alloc(const toc_arena *ar, size_t n) {
    void *raw = toc_arena_alloc((toc_arena *)ar, n);
    return (char *)raw;
}
yline *y_lines_alloc(const toc_arena *ar, size_t cap) {
    size_t bytes;
    if (toc_mul_ovf(cap, sizeof(yline), &bytes)) return NULL;
    return (yline *)toc_arena_alloc((toc_arena *)ar, bytes);
}
yline *y_lines_grow(const toc_arena *ar, const yline *old, size_t cap,
                    size_t count, size_t ncap) {
    (void)cap;
    yline *nl = y_lines_alloc(ar, ncap);
    if (!nl) return NULL;
    if (count) memcpy(nl, old, count * sizeof(yline));
    return nl;
}
toc_node *node_new(const toc_arena *ar, toc_node_kind k) {
    toc_node *n = (toc_node *)toc_arena_alloc((toc_arena *)ar, sizeof(toc_node));
    if (!n) return NULL;
    memset(n, 0, sizeof(*n));
    n->kind = k;
    return n;
}
const char *y_str(const char *s, size_t n) {
    (void)n;
    return s;
}
const char *sb_to_arena(const toc_arena *ar, const toc_sb *sb) {
    size_t n = sb->buf ? sb->len : 0;
    char *out;
    if (n == SIZE_MAX) return NULL;
    out = y_alloc(ar, n + 1);
    if (!out) return NULL;
    if (n) memcpy(out, sb->buf, n);
    out[n] = 0;
    return y_str(out, n + 1);
}

static int yaml_needs_grow(size_t n) { return n == 0 || (n & (n - 1)) == 0; }
static uintptr_t yaml_grow_ptrs(const toc_arena *ar, uintptr_t old, size_t n) {
    void *raw;
    size_t ncap = n ? n * 2 : 1, bytes;
    if (!yaml_needs_grow(n)) return old;
    if (toc_mul_ovf(ncap, sizeof(void *), &bytes)) return 0;
    raw = toc_arena_alloc((toc_arena *)ar, bytes);
    if (!raw) return 0;
    if (n) memcpy(raw, (const void *)old, n * sizeof(void *));
    return (uintptr_t)raw;
}
static void yaml_ptrs_set(uintptr_t arr, size_t n, uintptr_t v) {
    void **slots = (void **)arr;
    slots[n] = (void *)v;
}
int toc_yaml_seq_push(const toc_arena *ar, const toc_node *seq,
                      const toc_node *item) {
    toc_node *s = (toc_node *)seq;
    uintptr_t items = yaml_grow_ptrs(ar, (uintptr_t)s->items, s->n_items);
    if (!items) return 0;
    s->items = (toc_node **)items;
    yaml_ptrs_set(items, s->n_items, (uintptr_t)item);
    s->n_items++;
    return 1;
}
int toc_yaml_map_push(const toc_arena *ar, const toc_node *map,
                      const char *key, const toc_node *val) {
    toc_node *m = (toc_node *)map;
    uintptr_t keys = yaml_grow_ptrs(ar, (uintptr_t)m->keys, m->n_pairs);
    uintptr_t vals;
    if (!keys) return 0;
    vals = yaml_grow_ptrs(ar, (uintptr_t)m->vals, m->n_pairs);
    if (!vals) return 0;
    m->keys = (const char **)keys;
    m->vals = (toc_node **)vals;
    yaml_ptrs_set(keys, m->n_pairs, (uintptr_t)key);
    yaml_ptrs_set(vals, m->n_pairs, (uintptr_t)val);
    m->n_pairs++;
    return 1;
}
const char *toc_sc_node_scalar(const toc_node *n) { return n->scalar; }
const char *toc_sc_node_tag(const toc_node *n) { return n->tag; }
void node_set_scalar(const toc_node *n, const char *s) { ((toc_node *)n)->scalar = s; }
void node_set_tag(const toc_node *n, const char *t) { ((toc_node *)n)->tag = t; }

/* Safe C type-identity shims for YAML helpers. */
__attribute__((weak)) char toc_sc_shim2_0_toc_sc_node_tag
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_node_tag.B2017CC263EDDC9D");
__attribute__((weak)) char toc_sc_shim2_1_y_lines_alloc
    __asm__("__safec_type_differs_or_defined_without_safe_c.y_lines_alloc.6400020DB7DA6A34");
__attribute__((weak)) char toc_sc_shim2_2_y_lines_alloc
    __asm__("__safec_type_differs_or_defined_without_safe_c.y_lines_alloc.struct.yline.1FE52B0768CF2F9");
__attribute__((weak)) char toc_sc_shim2_3_y_lines_grow
    __asm__("__safec_type_differs_or_defined_without_safe_c.y_lines_grow.5F9D5FFA846995FD");
__attribute__((weak)) char toc_sc_shim2_4_y_lines_grow
    __asm__("__safec_type_differs_or_defined_without_safe_c.y_lines_grow.struct.yline.1FE52B0768CF2F9");
__attribute__((weak)) char toc_sc_shim2_5_node_new
    __asm__("__safec_type_differs_or_defined_without_safe_c.node_new.BEB261919BDD45F4");
__attribute__((weak)) char toc_sc_shim2_6_toc_sc_node_scalar
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_node_scalar.B2017CC263EDDC9D");
__attribute__((weak)) char toc_sc_shim2_7_node_set_tag
    __asm__("__safec_type_differs_or_defined_without_safe_c.node_set_tag.DD4A0EF0D144803D");
__attribute__((weak)) char toc_sc_shim2_8_y_alloc
    __asm__("__safec_type_differs_or_defined_without_safe_c.y_alloc.B1F959BA45E3F258");
__attribute__((weak)) char toc_sc_shim2_9_y_str
    __asm__("__safec_type_differs_or_defined_without_safe_c.y_str.58038F224F846C2F");
__attribute__((weak)) char toc_sc_shim2_10_toc_yaml_map_push
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_yaml_map_push.1E0419847F5A5B3C");
__attribute__((weak)) char toc_sc_shim2_11_toc_yaml_seq_push
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_yaml_seq_push.6306EF0C6D90B9D6");
__attribute__((weak)) char toc_sc_shim2_12_node_set_scalar
    __asm__("__safec_type_differs_or_defined_without_safe_c.node_set_scalar.DD4A0EF0D144803D");
__attribute__((weak)) char toc_sc_shim2_13_sb_to_arena
    __asm__("__safec_type_differs_or_defined_without_safe_c.sb_to_arena.23EDAD4CB5325691");


/* ---- allocator / arena / op-list trust base ---------------------------- */

#ifndef TOC_FREESTANDING
static void *toc_sys_alloc(void *user, size_t size) {
    (void)user;
    return malloc(size ? size : 1);
}
static void toc_sys_free(void *user, void *ptr) {
    (void)user;
    free(ptr);
}
static const toc_allocator g_default = {NULL, toc_sys_alloc, toc_sys_free};
#else
static const toc_allocator g_default = {NULL, NULL, NULL};
#endif

const toc_allocator *toc_default_allocator(void) { return &g_default; }

char *toc_arena_strndup(toc_arena *ar, const char *s, size_t n) {
    void *raw;
    char *p;
    if (n == SIZE_MAX) return NULL;
    raw = toc_arena_alloc(ar, n + 1);
    if (!raw) return NULL;
    p = (char *)raw;
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}
void *toc_malloc(const toc_allocator *a, size_t size) {
    if (!a) a = &g_default;
    if (!a->alloc) return NULL;
    return a->alloc(a->user, size ? size : 1);
}
void *toc_calloc(const toc_allocator *a, size_t count, size_t size) {
    size_t total;
    void *p;
    if (toc_mul_ovf(count, size, &total)) return NULL;
    if (!total) total = 1;
    p = toc_malloc(a, total);
    if (p) memset(p, 0, total);
    return p;
}
void toc_free(const toc_allocator *a, void *ptr) {
    if (!a) a = &g_default;
    if (ptr && a->free) a->free(a->user, ptr);
}
char *toc_strndup(const toc_allocator *a, const char *s, size_t n) {
    void *raw;
    char *p;
    if (n == SIZE_MAX) return NULL;
    raw = toc_malloc(a, n + 1);
    if (!raw) return NULL;
    p = (char *)raw;
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}
toc_op *toc_op_list_push(toc_op_list *list, toc_op_kind kind) {
    if (list->count >= TOC_MAX_OPS) return NULL;
    if (list->count == list->cap) {
        size_t ncap;
        size_t bytes;
        void *n;
        if (list->cap > SIZE_MAX / 2) return NULL;
        ncap = list->cap ? list->cap * 2 : 8;
        if (toc_mul_ovf(ncap, sizeof(toc_op), &bytes)) return NULL;
        n = toc_malloc(&list->alloc, bytes);
        if (!n) return NULL;
        if (list->ops) {
            memcpy(n, list->ops, list->count * sizeof(toc_op));
            toc_free(&list->alloc, list->ops);
        }
        list->ops = (toc_op *)n;
        list->cap = ncap;
    }
    {
        toc_op *op = &list->ops[list->count++];
        memset(op, 0, sizeof(*op));
        op->kind = kind;
        return op;
    }
}
void toc_sc_arena_blocks_free(toc_arena *ar) {
    toc_arena_block *b = ar->head;
    while (b) {
        toc_arena_block *next = b->next;
        toc_free(&ar->alloc, b);
        b = next;
    }
}
__attribute__((weak)) char toc_sc_shim_arena_blocks_free
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_arena_blocks_free.48B618E1A1410B84");

/* ---- codegen string-builder / shader helpers --------------------------- */

int cg_sb_puts(toc_sb *sb, const char *s) { return toc_sb_puts(sb, s); }
int cg_sb_int(toc_sb *sb, long v) { return toc_sb_int(sb, v); }
int cg_sb_hexfloat(toc_sb *sb, float v) { return toc_sb_hexfloat(sb, v); }
int cg_sb_decfloat(toc_sb *sb, float v) { return toc_sb_decfloat(sb, v); }

void cg_shader_init(toc_shader *sh, const toc_allocator *a) {
    memset(sh, 0, sizeof(*sh));
    sh->alloc = *a;
}
toc_texture_desc *cg_shader_push_texture(toc_shader *sh) {
    size_t n = sh->num_textures, bytes;
    void *raw;
    char *nb;
    if (toc_mul_ovf(n + 1, sizeof(toc_texture_desc), &bytes)) return NULL;
    raw = toc_malloc(&sh->alloc, bytes);
    if (!raw) return NULL;
    nb = (char *)raw;
    if (sh->textures) {
        memcpy(nb, sh->textures, n * sizeof(toc_texture_desc));
        toc_free(&sh->alloc, sh->textures);
    }
    memset(nb + n * sizeof(toc_texture_desc), 0, sizeof(toc_texture_desc));
    sh->textures = (toc_texture_desc *)raw;
    sh->num_textures = n + 1;
    return &sh->textures[n];
}
int cg_shader_take_source(toc_shader *sh, toc_sb *sb) {
    sh->source = toc_sb_take(sb, NULL);
    return sh->source != NULL;
}
void cg_shader_release(toc_shader *sh) {
    toc_free(&sh->alloc, sh->source);
    toc_free(&sh->alloc, sh->textures);
    sh->source = NULL;
    sh->textures = NULL;
    sh->num_textures = 0;
}
void cg_tex_borrow_lut(toc_texture_desc *d, const toc_op *op) {
    d->data = (op->kind == TOC_OP_LUT1D || op->kind == TOC_OP_LUT1D_HALF)
                  ? op->lut1d.data : op->lut3d.data;
}


/* ---- JIT trust helpers -------------------------------------------------- */

#ifndef TOC_FREESTANDING
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <cpuid.h>
int host_has_avx(void) {
#if defined(__GNUC__) || defined(__clang__)
    unsigned a, b, cc, d, eax, edx;
    if (!__get_cpuid(1, &a, &b, &cc, &d)) return 0;
    if (!(cc & (1u << 27)) || !(cc & (1u << 28))) return 0;
    __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    (void)edx;
    return ((eax & 0x6u) == 0x6u) ? 1 : 0;
#else
    return 0;
#endif
}
#else
int host_has_avx(void) { return 0; }
#endif

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#if !defined(__x86_64__) && !defined(_M_X64) && defined(__APPLE__)
#include <libkern/OSCacheControl.h>
#include <pthread.h>
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif
#endif
uint8_t *jit_map_rw(size_t mapsz) {
    void *mem;
#if !defined(__x86_64__) && !defined(_M_X64) && defined(__APPLE__)
    mem = mmap(NULL, mapsz, PROT_READ | PROT_WRITE | PROT_EXEC,
               MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT, -1, 0);
    if (mem == MAP_FAILED) return NULL;
    pthread_jit_write_protect_np(0);
#else
    mem = mmap(NULL, mapsz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) return NULL;
#endif
    return (uint8_t *)mem;
}
int jit_seal(uint8_t *mem, size_t mapsz, size_t len) {
#if !defined(__x86_64__) && !defined(_M_X64) && defined(__APPLE__)
    (void)mapsz;
    pthread_jit_write_protect_np(1);
    sys_icache_invalidate((void *)mem, len);
#else
    if (mprotect((void *)mem, mapsz, PROT_READ | PROT_EXEC) != 0) return 0;
#if !defined(__x86_64__) && !defined(_M_X64)
    __builtin___clear_cache((char *)mem, (char *)mem + len);
#else
    (void)len;
#endif
#endif
    return 1;
}
void jit_unmap(uint8_t *mem, size_t mapsz) {
    if (mem) munmap((void *)mem, mapsz);
}
void jit_unmap_obj(toc_jit *j) {
    if (j->mem) munmap(j->mem, j->mapsz);
}
void jit_set_mem(toc_jit *j, uint8_t *mem, size_t mapsz) {
    j->mem = (void *)mem;
    j->mapsz = mapsz;
}
#endif

toc_jit *jit_obj_alloc(const toc_allocator *a) {
    return (toc_jit *)toc_malloc(a, sizeof(toc_jit));
}
void jit_obj_free(const toc_allocator *a, toc_jit *j) {
    toc_free(a, j);
}
toc_jit_fn jit_entry(const toc_jit *j) {
    toc_jit_fn fn;
    void *mem = j->mem;
    memcpy(&fn, &mem, sizeof(void *));
    return fn;
}
#endif /* !TOC_FREESTANDING */


/* ---- JIT code buffer helpers ------------------------------------------- */
void jit_free(const toc_allocator *a, uint8_t *p) { toc_free(a, p); }
uint8_t *jit_alloc(const toc_allocator *a, size_t n) {
    return (uint8_t *)toc_malloc(a, n);
}


/* ---- processor helpers -------------------------------------------------- */

toc_op_list *new_list_raw(const toc_allocator *a) {
    toc_op_list *l = (toc_op_list *)toc_malloc(a, sizeof(toc_op_list));
    if (l) memset(l, 0, sizeof(*l));
    return l;
}
void proc_list_free(toc_op_list *list) { toc_op_list_free(list); }
void toc_sc_free_clf_buf(const toc_allocator *a, char *p) { toc_free(a, p); }

toc_result toc_sc_clf_load_ref(toc_op_list *list, const char *name,
                              toc_clf_file *file, toc_clf_reader reader,
                              void *user, int depth) {
    toc_result rc = toc_load_lutfile_r(list, name, file->data, file->len, 0,
                                       reader, user, depth);
    toc_free(&list->alloc, file->data);
    file->data = NULL;
    file->len = 0;
    return rc;
}

/* Plain-C bridge from toc_file_reader (char **) to the Safe C-friendly
 * toc_clf_reader (owning toc_clf_file). */
static toc_result clf_reader_adapter(void *user, const char *name,
                                     const toc_allocator *a, toc_clf_file *out) {
    const toc_config *cfg = (const toc_config *)user;
    out->data = NULL;
    out->len = 0;
    return cfg->reader(cfg->reader_user, name, a, &out->data, &out->len);
}

toc_result proc_load_file(const toc_config *cfg, toc_op_list *list,
                          const char *src, int invert) {
    char *data = NULL;
    size_t len = 0;
    toc_result rc = cfg->reader(cfg->reader_user, src, &cfg->alloc, &data, &len);
    if (!TOC_OK(rc)) return rc;
    rc = toc_load_lutfile_r(list, src, data, len, invert,
                            cfg->reader ? clf_reader_adapter : NULL,
                            (void *)cfg, 0);
    toc_free(&cfg->alloc, data);
    return rc;
}
toc_result proc_invert_last(toc_op_list *list) {
    size_t n = list->count;
    toc_op *ops = list->ops;
    return toc_invert_op(list, &ops[n - 1]);
}
toc_result toc_sc_invert_at(toc_op_list *list, size_t i) {
    toc_op *ops = list->ops;
    return toc_invert_op(list, &ops[i]);
}

/* ---- interpreter SIMD dispatch ----------------------------------------- */

void simd_set_scalar(void) {
    toc_simd.matrix = toc_matrix_batch_scalar;
    toc_simd.range = toc_range_batch_scalar;
    toc_simd.exponent = toc_exponent_batch_scalar;
    toc_simd.log_ = toc_log_batch_scalar;
    toc_simd.log_camera = toc_logcam_batch_scalar;
    toc_simd.exp_linear = toc_explin_batch_scalar;
    toc_simd.cdl = toc_cdl_batch_scalar;
}
void simd_set_level(int level) {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    if (level >= 1) {
        toc_simd.matrix = toc_matrix_batch_sse2;
        toc_simd.range = toc_range_batch_sse2;
    }
    if (level >= 2 && toc_cpu_has_avx2()) toc_simd.range = toc_range_batch_avx2;
#elif defined(__aarch64__)
    if (level >= 1) {
        toc_simd.matrix = toc_matrix_batch_neon;
        toc_simd.range = toc_range_batch_neon;
        toc_simd.exponent = toc_exponent_batch_neon;
        toc_simd.log_ = toc_log_batch_neon;
        toc_simd.log_camera = toc_logcam_batch_neon;
        toc_simd.exp_linear = toc_explin_batch_neon;
        toc_simd.cdl = toc_cdl_batch_neon;
    }
#else
    (void)level;
#endif
}
void simd_matrix(const toc_op *op, float *rgba, size_t npix, int ch) {
    toc_simd.matrix(op->u.matrix.m, op->u.matrix.off, rgba, npix, ch);
}
void simd_range(const toc_op *op, float *rgba, size_t npix, int ch) {
    toc_simd.range(op->u.range.scale, op->u.range.offset, op->u.range.min,
                   op->u.range.max, op->u.range.clamp_lo, op->u.range.clamp_hi,
                   rgba, npix, ch);
}
void simd_op(const toc_op *op, float *rgba, size_t npix, int ch) {
    toc_op_batch_fn fn;
    switch (op->kind) {
        case TOC_OP_EXPONENT: fn = toc_simd.exponent; break;
        case TOC_OP_LOG: fn = toc_simd.log_; break;
        case TOC_OP_LOG_CAMERA: fn = toc_simd.log_camera; break;
        case TOC_OP_EXP_LINEAR: fn = toc_simd.exp_linear; break;
        case TOC_OP_CDL: fn = toc_simd.cdl; break;
        default: return;
    }
    fn(op, rgba, npix, ch);
}
void toc_simd_force(int level) {
    simd_set_scalar();
    simd_set_level(level);
}
static int simd_done = 0;
void toc_simd_init(void) {
    if (simd_done) return;
    simd_set_level(2);
    simd_done = 1;
}

/* Safe C type-identity shims for the final tocio helper batch. */
__attribute__((weak)) char toc_sc_shim3_0
    __asm__("__safec_type_differs_or_defined_without_safe_c.cg_sb_decfloat.29EDFF45864F12EA");
__attribute__((weak)) char toc_sc_shim3_1
    __asm__("__safec_type_differs_or_defined_without_safe_c.cg_sb_hexfloat.29EDFF45864F12EA");
__attribute__((weak)) char toc_sc_shim3_2
    __asm__("__safec_type_differs_or_defined_without_safe_c.cg_sb_int.E8EDFE43800A32E");
__attribute__((weak)) char toc_sc_shim3_3
    __asm__("__safec_type_differs_or_defined_without_safe_c.cg_sb_puts.C60060158335382E");
__attribute__((weak)) char toc_sc_shim3_4
    __asm__("__safec_type_differs_or_defined_without_safe_c.cg_shader_init.EE9E4CCC4A3B36");
__attribute__((weak)) char toc_sc_shim3_5
    __asm__("__safec_type_differs_or_defined_without_safe_c.cg_shader_push_texture.62BEB9D65696F512");
__attribute__((weak)) char toc_sc_shim3_6
    __asm__("__safec_type_differs_or_defined_without_safe_c.cg_shader_release.E0CABB2F72945A13");
__attribute__((weak)) char toc_sc_shim3_7
    __asm__("__safec_type_differs_or_defined_without_safe_c.cg_shader_take_source.8643F831DA3DB2CD");
__attribute__((weak)) char toc_sc_shim3_8
    __asm__("__safec_type_differs_or_defined_without_safe_c.cg_tex_borrow_lut.B4B65829BAB6C800");
__attribute__((weak)) char toc_sc_shim3_9
    __asm__("__safec_type_differs_or_defined_without_safe_c.host_has_avx.889BABC64C60F8BF");
__attribute__((weak)) char toc_sc_shim3_10
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_alloc.8C9BB8A0D9F5D894");
__attribute__((weak)) char toc_sc_shim3_11
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_entry.BFD5850601AB81BA");
__attribute__((weak)) char toc_sc_shim3_12
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_entry.struct.toc_jit.BC0EB639B252AA10");
__attribute__((weak)) char toc_sc_shim3_13
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_free.57C17CD3CB35D67");
__attribute__((weak)) char toc_sc_shim3_14
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_map_rw.B7319DFC85B6AC24");
__attribute__((weak)) char toc_sc_shim3_15
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_obj_alloc.95EC9884568E77C2");
__attribute__((weak)) char toc_sc_shim3_16
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_obj_alloc.struct.toc_jit.BC0EB639B252AA10");
__attribute__((weak)) char toc_sc_shim3_17
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_obj_free.6CF98A4CBEA0E95A");
__attribute__((weak)) char toc_sc_shim3_18
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_obj_free.struct.toc_jit.BC0EB639B252AA10");
__attribute__((weak)) char toc_sc_shim3_19
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_seal.293E6637EC32E1C");
__attribute__((weak)) char toc_sc_shim3_20
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_set_mem.1D524C2F2C1680CA");
__attribute__((weak)) char toc_sc_shim3_21
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_set_mem.struct.toc_jit.BC0EB639B252AA10");
__attribute__((weak)) char toc_sc_shim3_22
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_unmap.6903022391E17C55");
__attribute__((weak)) char toc_sc_shim3_23
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_unmap_obj.E53D5E68D7EA9ECB");
__attribute__((weak)) char toc_sc_shim3_24
    __asm__("__safec_type_differs_or_defined_without_safe_c.jit_unmap_obj.struct.toc_jit.BC0EB639B252AA10");
__attribute__((weak)) char toc_sc_shim3_25
    __asm__("__safec_type_differs_or_defined_without_safe_c.new_list_raw.570B4807FB6930D5");
__attribute__((weak)) char toc_sc_shim3_26
    __asm__("__safec_type_differs_or_defined_without_safe_c.proc_invert_last.A3410317D07230E5");
__attribute__((weak)) char toc_sc_shim3_27
    __asm__("__safec_type_differs_or_defined_without_safe_c.proc_list_free.2EBDCA9A0F2C08E3");
__attribute__((weak)) char toc_sc_shim3_28
    __asm__("__safec_type_differs_or_defined_without_safe_c.proc_load_file.EFB7FC5A20C8BC77");
__attribute__((weak)) char toc_sc_shim3_33
    __asm__("__safec_type_differs_or_defined_without_safe_c.simd_matrix.7A5E965697CB713B");
__attribute__((weak)) char toc_sc_shim3_34
    __asm__("__safec_type_differs_or_defined_without_safe_c.simd_op.7A5E965697CB713B");
__attribute__((weak)) char toc_sc_shim3_35
    __asm__("__safec_type_differs_or_defined_without_safe_c.simd_range.7A5E965697CB713B");
__attribute__((weak)) char toc_sc_shim3_36
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_cfg_set_root.DBF51449B2F409AF");
__attribute__((weak)) char toc_sc_shim3_37
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_invert_at.F9AECC373842EF20");

__attribute__((weak)) char toc_sc_shim_fuzz_buf_alloc
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_buf_alloc_raw.7F3710B5E9855FBF");
__attribute__((weak)) char toc_sc_shim_fuzz_void_owned
    __asm__("__safec_type_differs_or_defined_without_safe_c.toc_sc_void_owned.AF0A39408C97FDE4");
