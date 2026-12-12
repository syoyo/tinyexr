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
#ifdef NJ_ASAN
#include <sanitizer/asan_interface.h>
#define NJ_REDZONE 32u
#define NJ_POISON(p, n) ASAN_POISON_MEMORY_REGION(p, n)
#define NJ_UNPOISON(p, n) ASAN_UNPOISON_MEMORY_REGION(p, n)
#else
#define NJ_REDZONE 0u
#define NJ_POISON(p, n) ((void)(p), (void)(n))
#define NJ_UNPOISON(p, n) ((void)(p), (void)(n))
#endif

/* The decoder context is a bump arena over the caller's workspace. */
typedef struct {
    uint8_t *base;
    size_t cap, used;
    int out_of_memory;
} nj_ctx;

#define NJ_ERR(ctx, ...) ((void)(ctx))

static inline void nj_memset(void *d, int v, size_t n) {
    uint8_t *p = (uint8_t *)d;
    while (n--) *p++ = (uint8_t)v;
}
static inline void nj_memcpy(void *d, const void *s, size_t n) {
    uint8_t *p = (uint8_t *)d;
    const uint8_t *q = (const uint8_t *)s;
    while (n--) *p++ = *q++;
}
static inline void nj_memmove(void *d, const void *s, size_t n) {
    uint8_t *p = (uint8_t *)d;
    const uint8_t *q = (const uint8_t *)s;
    if (p < q) {
        while (n--) *p++ = *q++;
    } else {
        while (n--) p[n] = q[n];
    }
}
static inline int nj_size_mul(size_t a, size_t b, size_t *out) {
    if (b && a > SIZE_MAX / b) return 0;
    *out = a * b;
    return 1;
}
static inline void *nj_malloc(nj_ctx *ctx, size_t size) {
    size_t n;
    uint8_t *p;
    if (size > SIZE_MAX - 15u - NJ_REDZONE ||
        (n = ((size + 15u) & ~(size_t)15u) + NJ_REDZONE) >
            ctx->cap - ctx->used) {
        ctx->out_of_memory = 1;
        return NULL;
    }
    p = ctx->base + ctx->used;
    ctx->used += n;
    NJ_UNPOISON(p, size);
    return p;
}
static inline void nj_release(nj_ctx *ctx, size_t mark) {
    NJ_POISON(ctx->base + mark, ctx->used - mark);
    ctx->used = mark;
}
static inline void *nj_calloc(nj_ctx *ctx, size_t count, size_t size) {
    size_t total;
    void *p;
    if (!nj_size_mul(count, size, &total)) {
        ctx->out_of_memory = 1;
        return NULL;
    }
    p = nj_malloc(ctx, total);
    if (p) nj_memset(p, 0, total);
    return p;
}
/* Memory is released by resetting the arena to an earlier mark. */
static inline void nj_free(nj_ctx *ctx, void *p) {
    (void)ctx;
    (void)p;
}
static inline void *nj_realloc_array(nj_ctx *ctx, void *ptr, size_t old_count,
                                     size_t new_count, size_t size) {
    void *p = nj_calloc(ctx, new_count, size);
    if (p && ptr) nj_memcpy(p, ptr, old_count * size);
    return p;
}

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

typedef struct {
    const uint8_t *data;
    size_t len;
    size_t byte_pos;
    uint64_t buf;
    int nbits;
    int err;
} nj_br;

typedef struct {

    uint32_t bits;
} nj_pfx_entry;

typedef struct {
    nj_pfx_entry *root;
    nj_pfx_entry *sub;
    int root_bits;
    uint32_t root_mask;
    int single_symbol;
} nj_pfx_hist;

typedef struct {
    uint8_t alias_symbol;
    uint8_t alias_cutoff;
    uint16_t dist;
    uint16_t alias_offset;
    uint16_t alias_dist_xor;
} nj_ans_bucket;

typedef struct {
    nj_ans_bucket *buckets;
    uint32_t log_bucket_size;
    uint32_t bucket_mask;
} nj_ans_hist;

typedef struct {
    uint32_t split_exponent;
    uint32_t split;
    uint32_t msb_in_token;
    uint32_t lsb_in_token;
} nj_int_config;

typedef struct {
    nj_ctx *ctx;
    uint8_t *clusters;
    uint32_t num_dist;
    uint32_t num_clusters;
    nj_int_config *configs;
    int use_prefix;
    nj_pfx_hist *pfx;
    nj_ans_hist *ans;
    uint32_t state;

    int lz77_enabled;
    uint32_t min_symbol;
    uint32_t min_length;
    nj_int_config lz_len_conf;
    uint32_t *window;
    uint32_t num_to_copy;
    uint32_t copy_pos;
    uint32_t num_decoded;

    int err;
} nj_dec;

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
    nj_ma_flat *flat;
    uint32_t nflat;

    nj_ma_node *raw;
    uint32_t nraw, root;
    nj_ma_leaf *leaves;

    const nj_ma_leaf **wp_lut;
    uint8_t *wp_cluster_lut;
    nj_dec dec;
    int valid;
} nj_ma_config;

typedef struct {
    int32_t *data;
    size_t stride;
    uint32_t w, h;
    int hshift, vshift;
    uint32_t ow, oh;
} nj_mchan;

typedef struct {
    int64_t prediction;
    int32_t max_error;
    int64_t subpred[4];
} nj_sc_result;

typedef struct {
    uint32_t width, x, y;
    int32_t *true_err_row;
    uint32_t *subpred_err_row;
    nj_wp_header wp;
    int default_wp;
    int32_t true_err_w, true_err_nw, true_err_n, true_err_ne;
    uint32_t subpred_err_nw_ww[4], subpred_err_n_w[4], subpred_err_ne[4];
} nj_sc_pred;

typedef struct {
    uint32_t width;
    int32_t *prev_row;
    int32_t *curr_row;
    uint32_t prev_len, curr_len;
    uint32_t x, y;
    int32_t w, n, nw, prev_grad;

    int use_sc;
    nj_sc_pred sc;

    const nj_mchan **prev_chans;
    uint32_t nprev;
} nj_pred_state;

typedef struct {
    int32_t cache[16];
    nj_sc_result sc;
    int has_sc;
} nj_props;


/* ---- bit reader ---- */
static inline size_t nj_br_bits_read(const nj_br *br) {
    return br->byte_pos * 8 - (size_t)br->nbits;
}
void nj_br_init(nj_br *br, const uint8_t *data, size_t len);
void nj_br_refill(nj_br *br);
void nj_br_skip(nj_br *br, size_t n);
int nj_br_bool(nj_br *br);
uint32_t nj_br_u32(nj_br *br, uint32_t c0, int n0, uint32_t c1, int n1,
                   uint32_t c2, int n2, uint32_t c3, int n3);
uint64_t nj_br_u64(nj_br *br);
uint32_t nj_br_enum(nj_br *br);
void nj_br_zero_pad_to_byte(nj_br *br);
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
uint32_t nj_bitlen(uint32_t x);
int nj_dec_init(nj_ctx *ctx, nj_dec *dec, nj_br *br, uint32_t num_dist);
void nj_dec_begin(nj_dec *dec, nj_br *br);
uint32_t nj_dec_read(nj_dec *dec, nj_br *br, uint32_t ctx_idx);
uint32_t nj_dec_read_clustered(nj_dec *dec, nj_br *br, uint32_t cluster,
                               uint32_t dist_multiplier);
int nj_dec_finalize(nj_dec *dec);
int nj_dec_prepare(nj_dec *dec);
int nj_read_clusters(nj_ctx *ctx, nj_br *br, uint32_t num_dist,
                     uint8_t *clusters, uint32_t *num_clusters_out);
int nj_read_permutation(nj_ctx *ctx, nj_dec *dec, nj_br *br, uint32_t size,
                        uint32_t skip, uint32_t *out);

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

/* Read a stream header, extend the channel list with palette tables and pick
 * the tree (reading a local one if the stream has it). */
nanojpxl_result nj_stream_setup(nj_ctx *ctx, nj_br *br, nj_ma_config *global,
                                nj_ma_config *local, nj_header *h,
                                nj_channels *cl, nj_ma_config **tree);
/* Decode channels [0, n) of one stream. */
nanojpxl_result nj_decode_channels(nj_ctx *ctx, nj_br *br, nj_ma_config *ma,
                                   const nj_wp_header *wp, uint32_t stream,
                                   nj_mchan *chans, uint32_t n);
/* Undo the palettes of h on a decoded channel list; returns the image. */
nanojpxl_result nj_invert_transforms(nj_ctx *ctx, const nj_header *h,
                                     nj_channels *cl, nj_mchan *out);
int nj_ma_config_read(nj_ctx *ctx, nj_br *br, nj_ma_config *ma,
                      size_t node_limit);

#endif /* NANOJPXL_INTERNAL_H_ */
