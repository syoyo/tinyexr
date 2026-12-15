/*
 * TinyEXR - writer-local types and audited accessors.
 *
 * The wr_*_trust helpers below are the writer's trust base: small
 * whole-__unsafe views over the writer's own _Unchecked arrays and
 * structs (element counts tracked by the caller). Checked code in
 * exr_writer.c calls them instead of forging spans itself.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_WRITER_TRUST_H
#define EXR_WRITER_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef struct {
    const void *_Unchecked _Nullable v; /* void *const[num_channels] */
} wr_planes;

typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    uint8_t *_Unchecked _Nullable data; /* owned; cap bytes, len used */
    size_t len, cap;
    exr_result err;
    uint64_t limit;
    int count_only;
} obuf;

typedef struct {
    void *_Unchecked _Nullable v; /* void *[channel_count]; owned with the array */
} wr_deep_arr;

typedef struct {
    uint8_t *_Unchecked _Nullable data;
    size_t size;
} wr_blob;

typedef struct {
    wr_blob off, samp;
    uint64_t usamp;
    exr_result rc;
} deep_block_out;

typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    exr_compression comp;
    const exr_part *_Unchecked _Nullable lvl;
    const uint64_t *_Unchecked _Nullable lpfx;
    int tx, ty, nxt;
    deep_block_out *_Unchecked _Nullable out;
    uint32_t nout;
} deep_tile_enc_ctx;

typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    exr_compression comp;
    const exr_part *_Unchecked _Nullable pt;
    const uint64_t *_Unchecked _Nullable prefix;
    int ymin, ymax, lpb;
    deep_block_out *_Unchecked _Nullable out;
    uint32_t nout;
} deep_sl_enc_ctx;

#if defined(EXR_USE_THREADS)
typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    const exr_header *_Unchecked _Nullable h;
    const int *_Unchecked _Nullable order;
    const exr_channel *_Unchecked _Nullable sorted;
    const void *_Unchecked _Nullable images; /* void *const[num_channels] */
    int xmin, ymin, ymax, width, height, lpb;
    exr_compression comp;
    wr_blob *_Unchecked _Nullable payloads;
    exr_result *_Unchecked _Nullable rc;
    uint32_t n;
    int job_base; /* chunk index of job 0 (1 = chunk 0 done inline; 0 = all parallel) */
    int inner;    /* workers each chunk's codec may use */
} sl_enc_ctx;

typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    const exr_header *_Unchecked _Nullable h;
    const int *_Unchecked _Nullable order;
    const exr_channel *_Unchecked _Nullable sorted;
    const void *_Unchecked _Nullable images; /* void *const[num_channels] */
    int xmin, ymin, width, height, tx, ty, nxt;
    exr_compression comp;
    wr_blob *_Unchecked _Nullable payloads;
    exr_result *_Unchecked _Nullable rc;
    uint32_t n;
    int job_base; /* tile index of job 0 (1 = tile 0 done inline; 0 = all parallel) */
    int inner;    /* workers each tile's codec may use */
} tl_enc_ctx;

typedef struct {
    const exr_allocator *_Unchecked _Nullable a;
    uint8_t *_Unchecked _Nullable data; /* the reserved output */
    const uint64_t *_Unchecked _Nullable offsets;
    wr_blob *_Unchecked _Nullable payloads;
    int multipart, p;
    int nxt;       /* tiles per row; 0 for scanline chunks */
    int ymin, lpb; /* scanline chunks only */
    uint32_t n;    /* chunks: entries of offsets and payloads */
    size_t size;   /* bytes of data */
} wr_asm_ctx;

#endif

typedef char writer_name[EXR_MAX_NAME];

typedef struct {
    int *_Unchecked _Nullable order;
    exr_channel *_Unchecked _Nullable sorted;
    uint64_t *_Unchecked _Nullable off;
    uint8_t *_Unchecked _Nullable written;
    uint32_t nch, chunks;
    uint64_t off_pos, max_pos;
    int32_t max;
} wr_part_state;

typedef struct {
    wr_part_state *_Unchecked _Nullable v;
} wr_states_arr;

struct exr_writer {
    exr_allocator alloc;
    exr_context *_Unchecked _Nullable context;
    exr_part *_Unchecked _Nullable parts; /* cap entries, num_parts used */
    int num_parts, cap;

    /* streaming-encode state (active between begin_stream and end_stream) */
    int streaming;
    writer_name *_Unchecked _Nullable snames; /* [num_parts] or NULL */
    exr_data_sink sink;
    int sink_open;        /* 1 once the writer owns the sink (call close once) */
    uint64_t pos;         /* current write offset */
    exr_compression scomp;
    int smultipart;
    wr_part_state *_Unchecked _Nullable st; /* [num_parts] order/sorted/offsets/flags */
    exr_result stream_error; /* first terminal streaming failure */
    /* Optional GPU HTJ2K block-encode hook (set by the GPU backend); used by
     * exr_writer_write_scanline_block_canon for HTJ2K parts. */
    exr_jph_gpu_block_encode_fn gpu_jph_fn;
    void *_Unchecked _Nullable gpu_jph_user;
};


/* Deep parallel-block views (counts tracked by the caller). */
__unsafe static inline deep_block_out *_Unchecked __counted_by(n)
wr_trust_block_span(deep_block_out *_Unchecked _Nullable b, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(deep_block_out *, b, n * sizeof(deep_block_out));
}
__unsafe static inline deep_block_out *__counted_by(n)
wr_trust_block_alloc(const exr_allocator *a, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(deep_block_out *, exr_calloc(a, n ? n : 1, sizeof(deep_block_out)), n * sizeof(deep_block_out));
}
__unsafe static inline deep_block_out *wr_trust_block_at(
        deep_block_out *_Unchecked _Nullable b, size_t n, size_t i) {
    (void)n; /* bound only under Safe C */
    deep_block_out *span = __unsafe_forge_bidi_indexable(deep_block_out *, b, n * sizeof(deep_block_out));
    return &span[i];
}
__unsafe static inline deep_tile_enc_ctx *wr_trust_tile_ctx(void *vc) {
    return (deep_tile_enc_ctx *)vc;
}
__unsafe static inline deep_sl_enc_ctx *wr_trust_sl_ctx(void *vc) {
    return (deep_sl_enc_ctx *)vc;
}

/* Generated part-name table views. */
__unsafe static inline writer_name *_Owned _Nullable
wr_trust_name_own(writer_name *_Unchecked _Nullable p) {
    return __unsafe_forge_single(writer_name *, p);
}
__unsafe static inline writer_name *__counted_by(n)
wr_trust_alloc_names(const exr_allocator *a, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(writer_name *, exr_calloc(a, n ? n : 1, sizeof(writer_name)), n * sizeof(writer_name));
}

/* Per-part encode-state views. */
__unsafe static inline const exr_channel *__counted_by(n)
wr_trust_st_sorted(const wr_part_state *st, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_channel *, st->sorted, n * sizeof(exr_channel));
}
__unsafe static inline exr_channel *__counted_by(n)
wr_trust_st_sorted_mut(const wr_part_state *st, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_channel *, st->sorted, n * sizeof(exr_channel));
}
static inline int *__counted_by(n)
wr_trust_st_order_mut(const wr_part_state *st, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int *, st->order, n * sizeof(int)); }
}
__unsafe static inline uint64_t *__bidi_indexable
wr_trust_st_off(const wr_part_state *st) {
    return __unsafe_forge_bidi_indexable(uint64_t *, st->off, st->chunks * sizeof(uint64_t));
}
__unsafe static inline uint8_t *__bidi_indexable
wr_trust_st_written(const wr_part_state *st) {
    return __unsafe_forge_bidi_indexable(uint8_t *, st->written, st->chunks);
}
__unsafe static inline void wr_trust_st_set_order(wr_part_state *st,
                                                  int *_Owned _Nullable order) {
    st->order = (int *_Unchecked _Nullable)order;
}
__unsafe static inline void wr_trust_st_set_sorted(wr_part_state *st,
                                                   exr_channel *_Owned _Nullable sorted) {
    st->sorted = (exr_channel *_Unchecked _Nullable)sorted;
}
__unsafe static inline wr_part_state *_Unchecked _Nullable
wr_trust_alloc_states(const exr_allocator *a, size_t n) {
    return (wr_part_state *_Unchecked)exr_calloc(a, n ? n : 1, sizeof(wr_part_state));
}
__unsafe static inline wr_part_state *wr_trust_state_at(const wr_states_arr *arr,
                                                        size_t n, size_t p) {
    (void)n; /* bound only under Safe C */
    wr_part_state *span = __unsafe_forge_bidi_indexable(wr_part_state *, arr->v, n * sizeof(wr_part_state));
    return &span[p];
}
__unsafe static inline wr_part_state *_Unchecked __counted_by(n)
wr_trust_states_span(wr_part_state *_Unchecked _Nullable raw, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(wr_part_state *, raw, n * sizeof(wr_part_state));
}
__unsafe static inline exr_result wr_trust_state_tables(const exr_allocator *a,
                                                        wr_part_state *st,
                                                        int with_written) {
    st->off = __unsafe_forge_bidi_indexable(uint64_t *, exr_calloc(a, st->chunks ? st->chunks : 1, sizeof(uint64_t)), st->chunks * sizeof(uint64_t));
    if (!st->off) return EXR_ERROR_OUT_OF_MEMORY;
    if (with_written) {
        st->written = __unsafe_forge_bidi_indexable(uint8_t *, exr_calloc(a, st->chunks ? st->chunks : 1, 1), st->chunks);
        if (!st->written) return EXR_ERROR_OUT_OF_MEMORY;
    }
    return EXR_SUCCESS;
}

/* Writer-object views (part/state arrays sized by num_parts/cap). */
__unsafe static inline exr_part *_Nullable __bidi_indexable
wr_trust_writer_parts(const exr_writer *w) {
    return __unsafe_forge_bidi_indexable(exr_part *, w->parts, w->cap * sizeof(exr_part));
}
__unsafe static inline exr_part *wr_trust_writer_part(const exr_writer *w, int p) {
    exr_part *span = __unsafe_forge_bidi_indexable(exr_part *, w->parts, w->cap * sizeof(exr_part));
    return &span[p];
}
__unsafe static inline wr_part_state *wr_trust_writer_st(const exr_writer *w, int p) {
    wr_part_state *span = __unsafe_forge_bidi_indexable(wr_part_state *, w->st, w->num_parts * sizeof(wr_part_state));
    return &span[p];
}
__unsafe static inline exr_result wr_trust_sink_seek(exr_writer *w, uint64_t pos) {
    return w->sink.seek(w->sink.user, pos);
}
__unsafe static inline exr_result wr_trust_sink_write(exr_writer *w,
                                                      const void *_Nullable data, size_t n) {
    return w->sink.write(w->sink.user, data, n);
}
__unsafe static inline exr_result wr_trust_writer_alloc_st(exr_writer *w) {
    w->st = __unsafe_forge_bidi_indexable(wr_part_state *, exr_calloc(&w->alloc, w->num_parts ? w->num_parts : 1, sizeof(wr_part_state)), w->num_parts * sizeof(wr_part_state));
    return w->st ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;
}
__unsafe static inline void wr_trust_copy_parts(exr_writer *w, uintptr_t npaddr,
                                                int count) {
    exr_part *np = __unsafe_forge_bidi_indexable(exr_part *, (void *)npaddr,
                                                 (size_t)count * sizeof(exr_part));
    exr_part *old = __unsafe_forge_bidi_indexable(exr_part *, w->parts, w->cap * sizeof(exr_part));
    int i;
    for (i = 0; i < count; ++i) np[i] = old[i];
}
__unsafe static inline void wr_trust_replace_parts(exr_writer *w, uintptr_t npaddr,
                                                   int ncap) {
    exr_free(&w->alloc, w->parts);
    w->parts = __unsafe_forge_single(exr_part *, (void *)npaddr);
    w->cap = ncap;
}
__unsafe static inline exr_writer *_Owned _Nullable wr_trust_writer_new(
        const exr_allocator *alloc) {
    return __unsafe_forge_single(exr_writer *, exr_calloc(alloc, 1, sizeof(exr_writer)));
}
static void wr_take(wr_blob *dst, exr_out_buf *_Empties src);
__unsafe static inline void wr_trust_tile_enc_one(deep_tile_enc_ctx *c,
                                                  uint32_t idx) {
    int txi = (int)(idx % (uint32_t)c->nxt), tyi = (int)(idx / (uint32_t)c->nxt);
    int x0 = txi * c->tx, y0 = tyi * c->ty;
    int tw = (c->tx < c->lvl->width - x0) ? c->tx : (c->lvl->width - x0);
    int th = (c->ty < c->lvl->height - y0) ? c->ty : (c->lvl->height - y0);
    deep_block_out *o = wr_trust_block_at(c->out, c->nout, idx);
    exr_out_buf ob = {0}, sb = {0};
    uint64_t uoff = 0;
    o->rc = exr_deep_encode_tile_ob(c->a, c->comp, c->lvl, c->lpfx, x0, y0, tw,
                                    th, &ob, &uoff, &sb, &o->usamp);
    wr_take(&o->off, &ob);
    wr_take(&o->samp, &sb);
}
__unsafe static inline void wr_trust_sl_enc_one(deep_sl_enc_ctx *c, uint32_t ci) {
    int y0 = c->ymin + (int)ci * c->lpb;
    int nlines = (c->lpb > c->ymax - y0 + 1) ? (c->ymax - y0 + 1) : c->lpb;
    deep_block_out *o = wr_trust_block_at(c->out, c->nout, ci);
    exr_out_buf ob = {0}, sb = {0};
    uint64_t uoff = 0;
    o->rc = exr_deep_encode_block_ob(c->a, c->comp, c->pt, c->prefix, y0, nlines,
                                     &ob, &uoff, &sb, &o->usamp);
    wr_take(&o->off, &ob);
    wr_take(&o->samp, &sb);
}
static inline void wr_trust_tile_job(void *vc, int job) {
    wr_trust_tile_enc_one(wr_trust_tile_ctx(vc), (uint32_t)job + 1u);
}
static inline void wr_trust_sl_job(void *vc, int job) {
    wr_trust_sl_enc_one(wr_trust_sl_ctx(vc), (uint32_t)job + 1u);
}
__unsafe static inline void wr_trust_parallel_tile(deep_tile_enc_ctx *ec,
                                                   int threads, int n) {
    exr_parallel_for(threads, n, wr_trust_tile_job, ec);
}
__unsafe static inline void wr_trust_parallel_sl(deep_sl_enc_ctx *ec,
                                                 int threads, int n) {
    exr_parallel_for(threads, n, wr_trust_sl_job, ec);
}
__unsafe static inline exr_result wr_trust_jph_gpu(
        const exr_codec_ctx *cx, const uint8_t *__counted_by(n) block, size_t n,
        exr_out_buf *gpu, const exr_writer *w) {
    return exr_jph_compress_gpu(cx, block, n, gpu, w->gpu_jph_fn,
                                w->gpu_jph_user);
}
__unsafe static inline exr_result wr_trust_sink_close(exr_writer *w) {
    if (w->sink_open && w->sink.close) return w->sink.close(w->sink.user);
    return EXR_SUCCESS;
}
__unsafe static inline exr_writer *wr_trust_own_writer(
        exr_writer *_Owned _Nullable w) {
    return w;
}
__unsafe static inline void wr_trust_free_writer(exr_writer *w) {
    exr_free(&w->alloc, w);
}
__unsafe static inline void wr_trust_free_parts(exr_writer *w) {
    exr_free(&w->alloc, w->parts);
}
__unsafe static inline void wr_trust_free_blocks(const exr_allocator *a,
        deep_block_out *_Unchecked _Nullable o) {
    exr_free(a, o);
}
__unsafe static inline void wr_trust_states_free(const exr_allocator *a,
        wr_part_state *_Unchecked _Nullable raw, int n) {
    wr_part_state *st = __unsafe_forge_bidi_indexable(wr_part_state *, raw, (size_t)n * sizeof(wr_part_state));
    int p;
    if (!raw) return;
    for (p = 0; p < n; ++p) {
        exr_free(a, st[p].order);
        exr_free(a, st[p].sorted);
        exr_free(a, st[p].off);
        exr_free(a, st[p].written);
    }
    exr_free(a, raw);
}
static inline exr_jph_gpu_block_encode_fn
wr_trust_gpu_fn(const exr_writer *w) {
    return w->gpu_jph_fn;
}
__unsafe static inline const int *wr_trust_st_order_c(const wr_part_state *st) {
    return __unsafe_forge_single(const int *, st->order);
}

__unsafe static inline int wr_trust_writer_grow(exr_writer *w, int ncap) {
    exr_part *np = __unsafe_forge_bidi_indexable(
        exr_part *, exr_calloc(&w->alloc, (size_t)ncap, sizeof(exr_part)),
        (size_t)ncap * sizeof(exr_part));
    if (!np) return 0;
    if (w->parts) {
        exr_part *old = __unsafe_forge_bidi_indexable(exr_part *, w->parts, w->cap * sizeof(exr_part));
        int i;
        for (i = 0; i < w->num_parts; ++i) np[i] = old[i];
        exr_free(&w->alloc, w->parts);
    }
    w->parts = np;
    w->cap = ncap;
    return 1;
}

#if defined(EXR_USE_THREADS)
__unsafe static inline sl_enc_ctx *wr_trust_sl_enc_ctx(void *vc) {
    return (sl_enc_ctx *)vc;
}
__unsafe static inline tl_enc_ctx *wr_trust_tl_enc_ctx(void *vc) {
    return (tl_enc_ctx *)vc;
}
__unsafe static inline wr_asm_ctx *wr_trust_asm_ctx(void *vc) {
    return (wr_asm_ctx *)vc;
}
__unsafe static inline wr_blob *_Unchecked __counted_by(n)
wr_trust_span_blobs(wr_blob *_Unchecked _Nullable p, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(wr_blob *, p, n * sizeof(wr_blob));
}
static inline exr_result *_Unchecked __counted_by(n)
wr_trust_span_result(exr_result *_Unchecked _Nullable p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(exr_result *, p, n * sizeof(exr_result)); }
}
static inline uint8_t *_Unchecked __counted_by(n)
wr_trust_span_asm_data(uint8_t *_Unchecked _Nullable p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, p, n * sizeof(uint8_t)); }
}
static inline uint64_t *_Unchecked __counted_by(n)
wr_trust_span_asm_offsets(uint64_t *_Unchecked _Nullable p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint64_t *, p, n * sizeof(uint64_t)); }
}

void gather_scanline_block(const exr_header *h, const int *order_raw,
                           const wr_planes *images, int w, int hgt, int y0,
                           int nlines, uint8_t *__counted_by(block_size) block,
                           size_t block_size);
void gather_tile_block(const exr_header *h, const int *order_raw,
                       const wr_planes *images, int w, int hgt, int abs_x0,
                       int abs_y0, int tile_w, int tile_h,
                       uint8_t *__counted_by(block_size) block,
                       size_t block_size);
exr_result wr_compress(const exr_codec_ctx *cx,
                       const uint8_t *__counted_by(n) block, size_t n,
                       wr_blob *out);
void wr_cx_init(exr_codec_ctx *cx, const exr_allocator *a,
                exr_context *_Nullable context, exr_compression comp,
                const exr_channel *_Unchecked _Nullable chs_raw,
                int32_t nch, int32_t x, int32_t y, int32_t w, int32_t nl);
void wr_cx_options(exr_codec_ctx *cx, const exr_header *h);
uint8_t *__counted_by(n) wr_bytes(void *p, size_t n);
const uint8_t *_Nullable __counted_by_or_null(n) wr_cbytes(const void *_Nullable p,
                                                          size_t n);
void wr_blob_free(const exr_allocator *a, wr_blob *x);
__unsafe static inline wr_blob *_Owned __bidi_indexable
wr_trust_alloc_blobs(const exr_allocator *a, size_t n) {
    return __unsafe_forge_bidi_indexable(wr_blob *, exr_calloc(a, n ? n : 1, sizeof(wr_blob)), n * sizeof(wr_blob));
}
__unsafe static inline exr_result *_Owned __bidi_indexable
wr_trust_alloc_results(const exr_allocator *a, size_t n) {
    return __unsafe_forge_bidi_indexable(exr_result *, exr_calloc(a, n ? n : 1, sizeof(exr_result)), n * sizeof(exr_result));
}
__unsafe static inline void wr_trust_free_blobs(const exr_allocator *a, wr_blob *_Owned _Nullable p) {
    exr_free(a, p);
}
__unsafe static inline void wr_trust_free_results(const exr_allocator *a, exr_result *_Owned _Nullable p) {
    exr_free(a, p);
}
__unsafe static inline uint8_t *_Unchecked _Nullable wr_trust_alloc_block(const exr_allocator *a,
                                                   size_t n) {
    return (uint8_t *_Unchecked)exr_malloc(a, n ? n : 1);
}

__unsafe static inline exr_result wr_trust_par_sl_enc_one(sl_enc_ctx *c, uint32_t ci) {
    int y0 = c->ymin + (int)ci * c->lpb;
    int nlines = (c->lpb > c->ymax - y0 + 1) ? (c->ymax - y0 + 1) : c->lpb;
    size_t blk_size;
    uint8_t *_Unchecked _Nullable block;
    exr_codec_ctx cx;
    exr_result rc = exr_sc_block_size(c->h, c->xmin, y0,
                                                c->width, nlines, &blk_size);
    if (!EXR_OK(rc)) return rc;
    block = wr_trust_alloc_block(c->a, blk_size);
    if (!block) return EXR_ERROR_OUT_OF_MEMORY;
    gather_scanline_block(c->h, c->order, &(wr_planes){c->images}, c->width, c->height, y0,
                          nlines, wr_bytes(block, blk_size), blk_size);
    wr_cx_init(&cx, c->a, NULL, c->comp, c->sorted,
               c->h->num_channels, c->xmin, y0, c->width, nlines);
    wr_cx_options(&cx, c->h);
    cx.threads = c->inner;
    rc = wr_compress(&cx, wr_cbytes(block, blk_size), blk_size,
                     &wr_trust_span_blobs(c->payloads, c->n)[ci]);
    exr_free(c->a, block);
    return rc;
}

__unsafe static inline void wr_trust_par_sl_job(void *vc, int job) {
    sl_enc_ctx *c = (sl_enc_ctx *)vc;
    uint32_t ci = (uint32_t)job + (uint32_t)c->job_base;
    wr_trust_span_result(c->rc, c->n)[ci] = wr_trust_par_sl_enc_one(c, ci);
}

__unsafe static inline exr_result wr_trust_par_tl_enc_one(tl_enc_ctx *c, uint32_t idx) {
    int txi = (int)(idx % (uint32_t)c->nxt);
    int tyi = (int)(idx / (uint32_t)c->nxt);
    int x0 = txi * c->tx, y0 = tyi * c->ty;
    int tile_w = (c->tx < c->width - x0) ? c->tx : (c->width - x0);
    int tile_h = (c->ty < c->height - y0) ? c->ty : (c->height - y0);
    int abs_x0 = c->xmin + x0, abs_y0 = c->ymin + y0;
    size_t blk_size;
    uint8_t *_Unchecked _Nullable block;
    exr_codec_ctx cx;
    exr_result rc = exr_sc_block_size(c->h, abs_x0,
                                                abs_y0, tile_w, tile_h,
                                                &blk_size);
    if (!EXR_OK(rc)) return rc;
    block = wr_trust_alloc_block(c->a, blk_size);
    if (!block) return EXR_ERROR_OUT_OF_MEMORY;
    gather_tile_block(c->h, c->order, &(wr_planes){c->images}, c->width, c->height, abs_x0,
                      abs_y0, tile_w, tile_h, wr_bytes(block, blk_size),
                      blk_size);
    wr_cx_init(&cx, c->a, NULL, c->comp, c->sorted,
               c->h->num_channels, abs_x0, abs_y0, tile_w, tile_h);
    wr_cx_options(&cx, c->h);
    cx.threads = c->inner;
    rc = wr_compress(&cx, wr_cbytes(block, blk_size), blk_size,
                     &wr_trust_span_blobs(c->payloads, c->n)[idx]);
    exr_free(c->a, block);
    return rc;
}

__unsafe static inline void wr_trust_par_tl_job(void *vc, int job) {
    tl_enc_ctx *c = (tl_enc_ctx *)vc;
    uint32_t idx = (uint32_t)job + (uint32_t)c->job_base;
    wr_trust_span_result(c->rc, c->n)[idx] = wr_trust_par_tl_enc_one(c, idx);
}

__unsafe static inline void wr_blobs_free(const exr_allocator *a,
                                   wr_blob *_Owned _Nullable raw, uint32_t n) {
    wr_blob *v = wr_trust_span_blobs(raw, n);
    uint32_t i;
    if (!raw) return;
    for (i = 0; i < n; ++i) wr_blob_free(a, &v[i]);
    exr_free(a, raw);
}

__unsafe static inline void wr_asm_job(void *vc, int i) {
    wr_asm_ctx *c = (wr_asm_ctx *)vc;
    wr_blob *pl = &wr_trust_span_blobs(c->payloads, c->n)[i];
    uint8_t *out = wr_trust_span_asm_data(c->data, c->size);
    uint8_t *q = out + (size_t)wr_trust_span_asm_offsets(c->offsets, c->n)[i];
    if (c->multipart) { exr_wr_i32(q, c->p); q += 4; }
    if (c->nxt) {
        exr_wr_i32(q, i % c->nxt);
        exr_wr_i32(q + 4, i / c->nxt);
        exr_wr_i32(q + 8, 0); /* level x */
        exr_wr_i32(q + 12, 0); /* level y */
        q += 16;
    } else {
        exr_wr_i32(q, c->ymin + i * c->lpb);
        q += 4;
    }
    exr_wr_i32(q, (int32_t)pl->size);
    if (pl->size) memcpy(q + 4, wr_cbytes(pl->data, pl->size), pl->size);
    wr_blob_free(c->a, pl);
}

__unsafe static inline void wr_trust_run_asm_serial(wr_asm_ctx *c, int n) {
    int i;
    for (i = 0; i < n; ++i) wr_asm_job(c, i);
}
__unsafe static inline void wr_trust_set_offset(uint64_t *_Unchecked _Nullable p,
                                               size_t n, uint32_t i, uint64_t v) {
    (void)n; /* bound only under Safe C */
    uint64_t *span = __unsafe_forge_bidi_indexable(uint64_t *, p, n * sizeof(uint64_t));
    span[i] = v;
}
__unsafe static inline void wr_trust_run_asm(wr_asm_ctx *c, int n) {
    exr_parallel_for(exr_get_num_threads(), n, wr_asm_job, c);
}
__unsafe static inline void wr_trust_run_sl(sl_enc_ctx *c, int n) {
    exr_parallel_for(exr_get_num_threads(), n, wr_trust_par_sl_job, c);
}
__unsafe static inline void wr_trust_run_tl(tl_enc_ctx *c, int n) {
    exr_parallel_for(exr_get_num_threads(), n, wr_trust_par_tl_job, c);
}
#endif

#endif /* EXR_WRITER_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
