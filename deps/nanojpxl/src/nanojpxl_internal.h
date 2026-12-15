/*
 * nanojpxl - private declarations.
 *
 * Type definitions cut from jxldec (MIT, see LICENSE).
 *
 * Copyright (c) 2026 Krzysztof Kowalczyk (jxldec)
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: MIT
 */
#ifndef NANOJPXL_INTERNAL_H_
#define NANOJPXL_INTERNAL_H_

#include <stddef.h>
#include <stdint.h>

#include "nanojpxl.h"
#include "nanojpxl_safec.h"

/* Safe C (see nanojpxl_safec.h). Everything the decoder allocates lives in
 * one bump arena over the caller's workspace, which outlives the call; the
 * structs keep arena memory in `_Unchecked` fields with their element count
 * beside them, and checked code reads a field only through the span accessor
 * defined after its struct (NJ_SPAN_FN), so every access is bounds-checked.
 * The audited code is those accessors, the arena allocator and the typed
 * zeroing and bit-cast helpers below. */

#define NJ_MIN(a, b) ((a) < (b) ? (a) : (b))
#if defined(__GNUC__) || defined(__clang__)
#define NJ_INLINE_HINT inline __attribute__((always_inline))
#define NJ_UNUSED __attribute__((unused))
#else
#define NJ_INLINE_HINT inline
#define NJ_UNUSED
#endif

/* ASan builds put red zones between arena blocks and poison released ones, so
 * overruns inside the workspace are still caught. */
#if defined(__SANITIZE_ADDRESS__)
#define NJ_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define NJ_ASAN 1
#endif
#endif
/* Red zones between arena blocks need ASan's interface header; a toolchain
 * without it (Safe C's, whose bounds checks cover the arena) goes without. */
#if defined(NJ_ASAN) && defined(__has_include)
#if !__has_include(<sanitizer/asan_interface.h>)
#undef NJ_ASAN
#endif
#endif
#ifdef NJ_ASAN
#include <sanitizer/asan_interface.h>
#define NJ_REDZONE 32u
#define NJ_POISON(p, n) ASAN_POISON_MEMORY_REGION(p, n)
#define NJ_UNPOISON(p, n) ASAN_UNPOISON_MEMORY_REGION(p, n)
#else
#define NJ_REDZONE 0u
#define NJ_POISON(p, n) ((void)0)
#define NJ_UNPOISON(p, n) ((void)0)
#endif

/* The span of an arena-backed field `field` of struct S, `count` elements of
 * T (an expression over `s`). */
#define NJ_SPAN_FN(name, S, T, field, count)                                  \
    __unsafe NJ_UNUSED static inline T *__bidi_indexable name(const S *s) {  \
        return __unsafe_forge_bidi_indexable(T *, s->field,                   \
                                             (size_t)(count) * sizeof(T));    \
    }

/* Zero a whole struct of type T, a byte at a time (an assignment from {0}
 * can become a memset call, which the freestanding build does not have). */
#define NJ_ZERO_FN(name, T)                                                   \
    __unsafe NJ_UNUSED static inline void name(T *p) {                        \
        uint8_t *__bidi_indexable b =                                         \
            __unsafe_forge_bidi_indexable(uint8_t *, p, sizeof(T));           \
        size_t i;                                                             \
        for (i = 0; i < sizeof(T); ++i) b[i] = 0;                             \
    }

/* Copy a whole struct of type T that holds arena fields (the copy shares the
 * arena memory, which the arena owns). */
#define NJ_STRUCT_COPY_FN(name, T)                                            \
    NJ_UNUSED static inline void name(T *to, const T *from) {               \
        __unsafe { *to = *from; }                                             \
    }

/* The decoder context is a bump arena over the caller's workspace. */
typedef struct {
    uint8_t *_Unchecked __counted_by(cap) base;
    size_t cap, used;
    int out_of_memory;
} nj_ctx;

#define NJ_ERR(ctx, ...) ((void)(ctx))

static NJ_INLINE_HINT int32_t nj_gradient(int32_t n, int32_t w, int32_t nw) {
    const int32_t lo = n < w ? n : w;
    const int32_t hi = n < w ? w : n;
    const int32_t grad =
        (int32_t)((uint32_t)n + (uint32_t)w - (uint32_t)nw);
    const int32_t grad_hi = nw < lo ? hi : grad;
    return nw > hi ? lo : grad_hi;
}

/* Typed fills and copies over counted spans. */
#define NJ_COPY_FNS(suffix, T)                                                \
    NJ_UNUSED static inline void nj_copy_##suffix(T *__counted_by(n) d,       \
                                        const T *__counted_by(n) s,           \
                                        size_t n) {                           \
        size_t i;                                                             \
        for (i = 0; i < n; ++i) d[i] = s[i];                                  \
    }                                                                         \
    NJ_UNUSED static inline void nj_zero_##suffix(T *__counted_by(n) d,       \
                                                  size_t n) {                 \
        size_t i;                                                             \
        for (i = 0; i < n; ++i) d[i] = 0;                                     \
    }
NJ_COPY_FNS(u8, uint8_t)
NJ_COPY_FNS(u32, uint32_t)
NJ_COPY_FNS(i32, int32_t)
NJ_COPY_FNS(f32, float)
/* Overlapping byte move within one span: n bytes from `from` to `to`. */
static inline void nj_move_u8(uint8_t *__counted_by(len) b, size_t len,
                              size_t to, size_t from, size_t n) {
    size_t i;
    (void)len;
    if (to < from) {
        for (i = 0; i < n; ++i) b[to + i] = b[from + i];
    } else {
        for (i = n; i > 0; --i) b[to + i - 1] = b[from + i - 1];
    }
}

/* Byte views of the caller's buffers (NULL only with a size of 0). */
static inline uint8_t *__counted_by(n)
nj_dbytes(void *NJ_NULLABLE __sized_by(n) p, size_t n) {
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, p, n); }
}
static inline const uint8_t *__counted_by(n)
nj_dbytes_c(const void *NJ_NULLABLE __sized_by(n) p, size_t n) {
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, p, n); }
}

/* Bit casts between floats and their encodings. */
static inline uint32_t nj_f32_bits(float f) {
    union { float f; uint32_t u; } v;
    v.f = f;
    return v.u;
}
static inline float nj_bits_f32(uint32_t u) {
    union { float f; uint32_t u; } v;
    v.u = u;
    return v.f;
}

static inline int nj_size_mul(size_t a, size_t b, size_t *out) {
    if (b && a > SIZE_MAX / b) return 0;
    *out = a * b;
    return 1;
}

/* Arena allocation: `size` bytes, 16-byte aligned, or NULL with
 * out_of_memory set. The memory lives until the arena is released below it
 * or the call returns. */
static inline uint8_t *_Unchecked NJ_NULLABLE __counted_by(size)
nj_malloc_bytes(nj_ctx *ctx, size_t size) {
    size_t n;
    uint8_t *_Unchecked NJ_NULLABLE p;
    if (size > SIZE_MAX - 15u - NJ_REDZONE ||
        (n = ((size + 15u) & ~(size_t)15u) + NJ_REDZONE) >
            ctx->cap - ctx->used) {
        ctx->out_of_memory = 1;
        return NULL;
    }
    __unsafe { p = ctx->base + ctx->used; }
    ctx->used += n;
    NJ_UNPOISON(p, size);
    return p;
}
static inline void nj_release(nj_ctx *ctx, size_t mark) {
    NJ_POISON(ctx->base + mark, ctx->used - mark);
    ctx->used = mark;
}
/* count elements of T: nj_alloc_<suffix> zeroes them, nj_alloc_raw_<suffix>
 * leaves them as the arena had them. */
#define NJ_ALLOC_FNS(suffix, T)                                               \
    __unsafe NJ_UNUSED static inline T *_Unchecked NJ_NULLABLE              \
        nj_alloc_raw_##suffix(                                                \
        nj_ctx *ctx, size_t count) {                                          \
        size_t total;                                                         \
        if (!nj_size_mul(count, sizeof(T), &total)) {                         \
            ctx->out_of_memory = 1;                                           \
            return NULL;                                                      \
        }                                                                     \
        return (T *_Unchecked)(void *_Unchecked)nj_malloc_bytes(ctx, total); \
    }                                                                         \
    __unsafe NJ_UNUSED static inline T *_Unchecked NJ_NULLABLE              \
        nj_alloc_##suffix(                                                    \
        nj_ctx *ctx, size_t count) {                                          \
        T *_Unchecked NJ_NULLABLE p = nj_alloc_raw_##suffix(ctx, count);      \
        if (p) {                                                              \
            uint8_t *__bidi_indexable b = __unsafe_forge_bidi_indexable(     \
                uint8_t *, p, count * sizeof(T));                             \
            size_t i;                                                         \
            for (i = 0; i < count * sizeof(T); ++i) b[i] = 0;                 \
        }                                                                     \
        return p;                                                             \
    }
/* A buffer of T in the arena, nj_buf_<suffix>, with its span accessor
 * nj_<suffix>s and nj_buf_alloc_<suffix> (zeroed; -1 without memory). */
#define NJ_BUF_FNS(suffix, T)                                                 \
    NJ_ALLOC_FNS(suffix, T)                                                   \
    typedef struct {                                                          \
        T *_Unchecked NJ_NULLABLE data;                                       \
        size_t size;                                                          \
    } nj_buf_##suffix;                                                        \
    NJ_SPAN_FN(nj_##suffix##s, nj_buf_##suffix, T, data,                      \
               s->data ? s->size : 0)                                         \
    NJ_UNUSED static inline int nj_buf_alloc_##suffix(                       \
        nj_ctx *ctx, nj_buf_##suffix *b,                                      \
                                            size_t count) {                   \
        b->data = nj_alloc_##suffix(ctx, count);                              \
        b->size = b->data ? count : 0;                                        \
        return b->data ? 0 : -1;                                              \
    }                                                                         \
    NJ_UNUSED static inline int nj_buf_alloc_raw_##suffix(                    \
        nj_ctx *ctx, nj_buf_##suffix *b, size_t count) {                      \
        b->data = nj_alloc_raw_##suffix(ctx, count);                          \
        b->size = b->data ? count : 0;                                        \
        return b->data ? 0 : -1;                                              \
    }
NJ_BUF_FNS(u8, uint8_t)
NJ_BUF_FNS(u16, uint16_t)
NJ_BUF_FNS(u32, uint32_t)
NJ_BUF_FNS(i32, int32_t)
NJ_BUF_FNS(f32, float)
NJ_BUF_FNS(size, size_t)

static inline uint32_t nj_floor_log2_u64(uint64_t v) {
    uint32_t n = 0;
#if defined(__GNUC__) || defined(__clang__)
    n = 63u - (uint32_t)__builtin_clzll(v);
#else
    while (v > 1) { v >>= 1; n++; }
#endif
    return n;
}
static inline int32_t nj_unpack_signed(uint32_t u) {
    return (int32_t)((u >> 1) ^ (~(u & 1) + 1));
}

/* A bit reader over the whole codestream; a section is [byte_pos, end). */
typedef struct _View {
    const uint8_t *__counted_by(size) data;
    size_t size;
    size_t end;
    size_t byte_pos;
    uint64_t buf;
    int nbits;
    int err;
} nj_br;
#define NJ_BR_INIT(d, n) {(d), (n), (n), 0, 0, 0, 0}
/* A copy of reader b (a loop keeps it in registers), and its state put
 * back. */
#define NJ_BR_COPY(b)                                                         \
    {(b)->data, (b)->size, (b)->end, (b)->byte_pos, (b)->buf, (b)->nbits,    \
     (b)->err}
static inline void nj_br_store(nj_br *to, const nj_br *from) {
    to->byte_pos = from->byte_pos;
    to->buf = from->buf;
    to->nbits = from->nbits;
    to->err = from->err;
}

typedef struct {

    uint32_t bits;
} nj_pfx_entry;

typedef struct {
    nj_pfx_entry *_Unchecked NJ_NULLABLE root; /* 1 << root_bits entries */
    nj_pfx_entry *_Unchecked NJ_NULLABLE sub;  /* sub_len entries */
    int root_bits;
    uint32_t root_mask;
    uint32_t sub_len;
    int single_symbol;
} nj_pfx_hist;
NJ_SPAN_FN(nj_pfx_root, nj_pfx_hist, nj_pfx_entry, root,
           s->root ? (size_t)1 << s->root_bits : 0)
NJ_SPAN_FN(nj_pfx_sub, nj_pfx_hist, nj_pfx_entry, sub,
           s->sub ? s->sub_len : 0)

typedef struct {
    uint8_t alias_symbol;
    uint8_t alias_cutoff;
    uint16_t dist;
    uint16_t alias_offset;
    uint16_t alias_dist_xor;
} nj_ans_bucket;

typedef struct {
    nj_ans_bucket *_Unchecked NJ_NULLABLE buckets; /* nbuckets entries */
    uint32_t nbuckets;
    uint32_t log_bucket_size;
    uint32_t bucket_mask;
} nj_ans_hist;
NJ_SPAN_FN(nj_ans_buckets, nj_ans_hist, nj_ans_bucket, buckets,
           s->buckets ? s->nbuckets : 0)

typedef struct {
    uint32_t split_exponent;
    uint32_t split;
    uint32_t msb_in_token;
    uint32_t lsb_in_token;
} nj_int_config;

typedef struct {
    nj_ctx *_Unchecked NJ_NULLABLE ctx;
    uint8_t *_Unchecked NJ_NULLABLE clusters; /* num_dist */
    uint32_t num_dist;
    uint32_t num_clusters;
    nj_int_config *_Unchecked NJ_NULLABLE configs; /* num_clusters */
    int use_prefix;
    nj_pfx_hist *_Unchecked NJ_NULLABLE pfx; /* num_clusters, with prefix codes */
    nj_ans_hist *_Unchecked NJ_NULLABLE ans; /* num_clusters, with ANS */
    uint32_t state;

    int lz77_enabled;
    uint32_t min_symbol;
    uint32_t min_length;
    nj_int_config lz_len_conf;
    uint32_t *_Unchecked NJ_NULLABLE window; /* NJ_LZ77_WINDOW_SIZE */
    uint32_t num_to_copy;
    uint32_t copy_pos;
    uint32_t num_decoded;

    int err;
} nj_dec;
#define NJ_LZ77_WINDOW_SIZE (1u << 20)
#define NJ_LZ77_WINDOW_MASK (NJ_LZ77_WINDOW_SIZE - 1)
NJ_SPAN_FN(nj_dec_clusters, nj_dec, uint8_t, clusters,
           s->clusters ? s->num_dist : 0)
NJ_SPAN_FN(nj_dec_configs, nj_dec, nj_int_config, configs,
           s->configs ? s->num_clusters : 0)
NJ_SPAN_FN(nj_dec_pfx, nj_dec, nj_pfx_hist, pfx,
           s->pfx ? s->num_clusters : 0)
NJ_SPAN_FN(nj_dec_ans, nj_dec, nj_ans_hist, ans,
           s->ans ? s->num_clusters : 0)
NJ_SPAN_FN(nj_dec_window, nj_dec, uint32_t, window,
           s->window ? NJ_LZ77_WINDOW_SIZE : 0)
NJ_ZERO_FN(nj_dec_zero, nj_dec)
static inline void nj_dec_free(nj_dec *dec) { nj_dec_zero(dec); }
/* The arena a decoder allocates its LZ77 window from. */
__unsafe static inline nj_ctx *nj_dec_arena(const nj_dec *d) {
    return __unsafe_forge_single(nj_ctx *, d->ctx);
}

typedef struct {
    uint32_t p1, p2, p3a, p3b, p3c, p3d, p3e;
    uint32_t w0, w1, w2, w3;
} nj_wp_header;

typedef enum {
    NJ_PRED_ZERO = 0,
    NJ_PRED_WEST,
    NJ_PRED_NORTH,
    NJ_PRED_AVG_W_N,
    NJ_PRED_SELECT,
    NJ_PRED_GRADIENT,
    NJ_PRED_SELF_CORRECTING,
    NJ_PRED_NORTH_EAST,
    NJ_PRED_NORTH_WEST,
    NJ_PRED_WEST_WEST,
    NJ_PRED_AVG_W_NW,
    NJ_PRED_AVG_N_NW,
    NJ_PRED_AVG_N_NE,
    NJ_PRED_AVG_ALL
} nj_predictor;

typedef struct {
    int32_t property;
    int32_t value;
    uint32_t child;
} nj_ma_node;

typedef struct {
    int32_t offset;
    uint32_t multiplier;
    uint8_t cluster;
    uint8_t predictor;
} nj_ma_leaf;

typedef struct {
    int32_t property;
    union {
        struct {
            int32_t split0;
            int32_t split1, split2;
            uint32_t child;
            int16_t prop1, prop2;
        } dec;
        nj_ma_leaf leaf;
    } u;
} nj_ma_flat;

typedef struct {
    nj_ma_flat *_Unchecked NJ_NULLABLE flat; /* nflat */
    uint32_t nflat;

    nj_ma_node *_Unchecked NJ_NULLABLE raw; /* nraw */
    uint32_t nraw, root;
    nj_ma_leaf *_Unchecked NJ_NULLABLE leaves; /* nleaves */
    uint32_t nleaves;

    nj_dec dec;
    int valid;
} nj_ma_config;
NJ_SPAN_FN(nj_ma_flat_of, nj_ma_config, nj_ma_flat, flat,
           s->flat ? s->nflat : 0)
NJ_SPAN_FN(nj_ma_raw, nj_ma_config, nj_ma_node, raw, s->raw ? s->nraw : 0)
NJ_SPAN_FN(nj_ma_leaves, nj_ma_config, nj_ma_leaf, leaves,
           s->leaves ? s->nleaves : 0)
NJ_ZERO_FN(nj_ma_config_zero, nj_ma_config)

/* A channel: len samples at data, row y at data + y * stride. */
typedef struct {
    int32_t *_Unchecked NJ_NULLABLE data;
    size_t len;
    size_t stride;
    uint32_t w, h;
    int hshift, vshift;
    uint32_t ow, oh;
} nj_mchan;
NJ_SPAN_FN(nj_chan_data, nj_mchan, int32_t, data, s->data ? s->len : 0)
NJ_ZERO_FN(nj_mchan_zero, nj_mchan)
NJ_STRUCT_COPY_FN(nj_mchan_copy, nj_mchan)
/* chans[to] = chans[from]. */
static inline void nj_mchan_move(nj_mchan *__counted_by(n) chans, size_t n,
                                 size_t to, size_t from) {
    (void)n;
    __unsafe { chans[to] = chans[from]; }
}

typedef struct {
    int64_t prediction;
    int32_t max_error;
    int64_t subpred[4];
} nj_sc_result;

typedef struct {
    uint32_t width, x, y;
    int32_t *_Unchecked NJ_NULLABLE true_err_row;     /* row_cap */
    uint32_t *_Unchecked NJ_NULLABLE subpred_err_row; /* 4 * row_cap */
    uint32_t row_cap;
    nj_wp_header wp;
    int default_wp;
    int32_t true_err_w, true_err_nw, true_err_n, true_err_ne;
    uint32_t subpred_err_nw_ww[4], subpred_err_n_w[4], subpred_err_ne[4];
} nj_sc_pred;
NJ_SPAN_FN(nj_sc_true_err, nj_sc_pred, int32_t, true_err_row,
           s->true_err_row ? s->row_cap : 0)
NJ_SPAN_FN(nj_sc_subpred_err, nj_sc_pred, uint32_t, subpred_err_row,
           s->subpred_err_row ? (size_t)s->row_cap * 4 : 0)
NJ_STRUCT_COPY_FN(nj_sc_pred_copy, nj_sc_pred)

typedef struct {
    uint32_t width;
    int32_t *_Unchecked NJ_NULLABLE prev_row; /* row_cap */
    int32_t *_Unchecked NJ_NULLABLE curr_row; /* row_cap */
    uint32_t row_cap;
    uint32_t prev_len, curr_len;
    uint32_t x, y;
    int32_t w, n, nw, prev_grad;

    int use_sc;
    nj_sc_pred sc;

    /* channels whose properties the tree reads: chans[prev[i]] */
    const nj_mchan *_Unchecked NJ_NULLABLE chans; /* nchans */
    uint32_t nchans;
    uint32_t prev[5];
    uint32_t nprev;
} nj_pred_state;
NJ_SPAN_FN(nj_ps_prev_row, nj_pred_state, int32_t, prev_row,
           s->prev_row ? s->row_cap : 0)
NJ_SPAN_FN(nj_ps_curr_row, nj_pred_state, int32_t, curr_row,
           s->curr_row ? s->row_cap : 0)
NJ_SPAN_FN(nj_ps_chans, nj_pred_state, const nj_mchan, chans,
           s->chans ? s->nchans : 0)
NJ_ZERO_FN(nj_pred_state_zero, nj_pred_state)

typedef struct {
    int32_t cache[16];
    nj_sc_result sc;
    int has_sc;
} nj_props;
NJ_ZERO_FN(nj_props_zero, nj_props)


/* ---- bit reader ---- */
static inline size_t nj_br_bits_read(const nj_br *br) {
    return br->byte_pos * 8 - (size_t)br->nbits;
}
void nj_br_refill(nj_br *br);
void nj_br_skip(nj_br *br, size_t n);
int nj_br_bool(nj_br *br);
uint32_t nj_br_u32(nj_br *br, uint32_t c0, int n0, uint32_t c1, int n1,
                   uint32_t c2, int n2, uint32_t c3, int n3);
uint64_t nj_br_u64(nj_br *br);
uint32_t nj_br_enum(nj_br *br);
void nj_br_zero_pad_to_byte(nj_br *br);
float nj_br_f16(nj_br *br);
static NJ_INLINE_HINT uint32_t nj_br_peek(nj_br *br, int n) {
    if (br->nbits < n) nj_br_refill(br);
    if (n == 0) return 0;
    return (uint32_t)(br->buf & (((uint64_t)1 << n) - 1));
}
static NJ_INLINE_HINT void nj_br_consume(nj_br *br, int n) {
    if (br->nbits < n) {
        br->err = 1;
        br->buf = 0;
        br->nbits = 0;
        return;
    }
    br->nbits -= n;
    br->buf >>= n;
}
static NJ_INLINE_HINT uint32_t nj_br_read(nj_br *br, int n) {
    uint32_t v;
    if (n <= 0) return 0;
    v = nj_br_peek(br, n);
    nj_br_consume(br, n);
    return br->err ? 0 : v;
}

/* ---- entropy ---- */
/* One symbol of an ANS histogram (12-bit tables). */
static NJ_INLINE_HINT uint32_t nj_ans_read_symbol(const nj_ans_hist *h,
                                                    nj_br *br,
                                                    uint32_t *state) {
    uint32_t idx = *state & 0xfff;
    uint32_t i = idx >> h->log_bucket_size;
    uint32_t pos = idx & h->bucket_mask;
    const nj_ans_bucket *b = &nj_ans_buckets(h)[i];
    int map_to_alias = pos >= b->alias_cutoff;
    uint32_t symbol = map_to_alias ? b->alias_symbol : i;
    uint32_t offset = (map_to_alias ? b->alias_offset : 0) + pos;
    uint32_t dist = b->dist ^ (map_to_alias ? b->alias_dist_xor : 0);
    uint32_t next_state = (*state >> 12) * dist + offset;

    if (next_state < (1u << 16)) {
        next_state = (next_state << 16) | nj_br_peek(br, 16);
        nj_br_consume(br, 16);
    }
    *state = next_state;
    return symbol;
}

/* The integer behind a token: the token itself or token plus raw bits. */
static NJ_INLINE_HINT uint32_t nj_read_uint(nj_br *br, const nj_int_config *cfg,
                          uint32_t token) {
    uint32_t n, low_bits, msb, lsb;
    uint64_t rest, result;

    if (token < cfg->split) return token;
    msb = cfg->msb_in_token;
    lsb = cfg->lsb_in_token;
    n = (cfg->split_exponent - (msb + lsb) + ((token - cfg->split) >> (msb + lsb))) & 31;
    rest = nj_br_read(br, (int)n);
    low_bits = token & ((1u << lsb) - 1);
    token >>= lsb;
    token &= (1u << msb) - 1;
    token |= 1u << msb;
    result = (((uint64_t)token << n) | rest) << lsb | low_bits;
    return (uint32_t)result;
}

uint32_t nj_bitlen(uint32_t x);
int nj_dec_init(nj_ctx *ctx, nj_dec *dec, nj_br *br, uint32_t num_dist);
void nj_dec_begin(nj_dec *dec, nj_br *br);
uint32_t nj_dec_read(nj_dec *dec, nj_br *br, uint32_t ctx_idx);
uint32_t nj_dec_read_clustered(nj_dec *dec, nj_br *br, uint32_t cluster,
                               uint32_t dist_multiplier);
int nj_dec_finalize(nj_dec *dec);
int nj_dec_prepare(nj_dec *dec);

/* State of the gradient-only loop, carried across the channels of a stream. */
typedef struct {
    uint32_t last, copy, decoded;
} nj_rle;
/* True when a stream can be decoded by nj_dec_gradient: prefix codes and no
 * copy except of the previous value. */
int nj_dec_is_rle(const nj_dec *dec, uint32_t dist_multiplier);
/* A channel coded with the gradient predictor and offset 0. */
int nj_dec_gradient(nj_dec *dec, nj_br *br, uint32_t cluster,
                    uint32_t multiplier, nj_rle *state, nj_mchan *ch);
int nj_read_clusters(nj_ctx *ctx, nj_br *br, uint32_t num_dist,
                     uint8_t *__counted_by(num_dist) clusters,
                     uint32_t *num_clusters_out);
int nj_read_permutation(nj_ctx *ctx, nj_dec *dec, nj_br *br, uint32_t size,
                        uint32_t skip, uint32_t *__counted_by(size) out);

/* ---- container, headers, sections (nanojpxl_decode.c) ---- */
typedef struct {
    size_t off;     /* the codestream, when it is in one piece */
    uint32_t boxes; /* codestream boxes seen */
    size_t total;   /* their payload bytes: the codestream's size */
} nj_stream;
typedef struct {
    size_t *_Unchecked NJ_NULLABLE off; /* count */
    size_t *_Unchecked NJ_NULLABLE len; /* count */
    uint32_t count; /* 1: the frame is read straight through */
} nj_toc;
NJ_SPAN_FN(nj_toc_off, nj_toc, size_t, off, s->off ? s->count : 0)
NJ_SPAN_FN(nj_toc_len, nj_toc, size_t, len, s->len ? s->count : 0)
/* Find the codestream. With more than one box (s->boxes > 1) it is joined by
 * nj_join_stream into s->total bytes; otherwise it is at s->off. */
nanojpxl_result nj_open_stream(const uint8_t *__counted_by(len) d, size_t len,
                               nj_stream *s);
void nj_join_stream(const uint8_t *__counted_by(len) d, size_t len,
                    uint8_t *__counted_by(total) out, size_t total);

void nj_read_size(nj_br *br, uint32_t *width, uint32_t *height);
void nj_read_extensions(nj_br *br);
nanojpxl_result nj_read_toc(nj_ctx *ctx, nj_br *br, uint32_t count,
                            nj_toc *toc);
/* Point `br` at section i. */
nanojpxl_result nj_enter_section(nj_br *br, const nj_toc *toc, uint32_t i);

/* ---- Modular ---- */
typedef struct {
    uint32_t colours, deltas, predictor;
} nj_palette;

#define NJ_MAX_TRANSFORMS 4u

typedef struct {
    int use_global_tree;
    nj_wp_header wp;
    uint32_t ntransforms;
    nj_palette transforms[NJ_MAX_TRANSFORMS];
} nj_header;

typedef struct {
    nj_mchan chans[NJ_MAX_TRANSFORMS + 1u];
    uint8_t is_table[NJ_MAX_TRANSFORMS + 1u];
    uint32_t n;
} nj_channels;
NJ_ZERO_FN(nj_channels_zero, nj_channels)

/* Read a stream header, extend the channel list with palette tables and read
 * the local tree if the stream has one (h->use_global_tree says which tree
 * it uses: nj_stream_tree). */
nanojpxl_result nj_stream_setup(nj_ctx *ctx, nj_br *br,
                                const nj_ma_config *NJ_NULLABLE global,
                                nj_ma_config *local, nj_header *h,
                                nj_channels *cl);
/* Decode channels [0, n) of one stream. */
nanojpxl_result nj_decode_channels(nj_ctx *ctx, nj_br *br, nj_ma_config *ma,
                                   const nj_wp_header *wp, uint32_t stream,
                                   nj_mchan *__counted_by(n) chans,
                                   uint32_t n);
/* nj_decode_channels with the tree nj_stream_setup chose. */
nanojpxl_result nj_decode_stream(nj_ctx *ctx, nj_br *br, nj_ma_config *global,
                                 nj_ma_config *local, const nj_header *h,
                                 uint32_t stream,
                                 nj_mchan *__counted_by(n) chans, uint32_t n);
/* Read a whole stream of channels that may not use transforms, as VarDCT's
 * side streams are. `global` may be NULL. The arena must not be released
 * between streams that share the global tree: its window is kept. */
nanojpxl_result nj_decode_plain(nj_ctx *ctx, nj_br *br,
                                nj_ma_config *NJ_NULLABLE global,
                                uint32_t stream,
                                nj_mchan *__counted_by(n) chans, uint32_t n);
/* Undo the palettes of h on a decoded channel list; returns the image. */
nanojpxl_result nj_invert_transforms(nj_ctx *ctx, const nj_header *h,
                                     nj_channels *cl, uint32_t depth,
                                     nj_mchan *out);
int nj_ma_config_read(nj_ctx *ctx, nj_br *br, nj_ma_config *ma,
                      size_t node_limit);

/* The codec entry points with their spans, for the public wrappers and the
 * EXR layer. nj_encode: one of src and wide is NULL; each holds n samples,
 * row y at y * stride. nj_decode_any: dst16 holds uint16_t samples, or dst32
 * floats for NANOJPXL_FLOAT32, dst_len elements in all. */
nanojpxl_result nj_encode(uint8_t *__counted_by(dst_capacity) dst,
                          size_t dst_capacity, size_t *NJ_NULLABLE dst_size,
                          const uint16_t *NJ_NULLABLE __counted_by(n) src,
                          const float *NJ_NULLABLE __counted_by(n) wide,
                          size_t n, nanojpxl_sample_type type, uint32_t width,
                          uint32_t height, size_t stride);
nanojpxl_result nj_decode_any(
    uint16_t *NJ_NULLABLE __counted_by(dst_len) dst16,
    float *NJ_NULLABLE __counted_by(dst_len) dst32, size_t dst_len,
    nanojpxl_sample_type want, uint32_t width, uint32_t height, size_t stride,
    const void *NJ_NULLABLE __sized_by(src_size) src, size_t src_size,
    void *NJ_NULLABLE __sized_by(workspace_size) workspace,
    size_t workspace_size);

#endif /* NANOJPXL_INTERNAL_H_ */
