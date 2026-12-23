/*
 * TinyEXR - writer-local types and audited accessors.
 *
 * The wr_*_trust declarations below are the writer's trust base: small
 * bounded views over the writer's own _Unchecked arrays and structs
 * (element counts tracked by the caller). The audited pointer operations
 * live in the plain-C trust module (exr_trust_api.c); checked code in
 * exr_writer.c sees these contracts instead of forging spans itself.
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

/* The allocator an obuf was made with (NULL until it is set). */
const exr_allocator *_Nullable obuf_allocator(const obuf *b);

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

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

deep_block_out *_Unchecked __counted_by(n)
wr_trust_block_span(deep_block_out *_Unchecked _Nullable b, size_t n);
deep_block_out *__counted_by(n)
wr_trust_block_alloc(const exr_allocator *a, size_t n);
deep_block_out *wr_trust_block_at(
        deep_block_out *_Unchecked _Nullable b, size_t n, size_t i);
deep_tile_enc_ctx *wr_trust_tile_ctx(void *vc);
deep_sl_enc_ctx *wr_trust_sl_ctx(void *vc);
writer_name *_Owned _Nullable
wr_trust_name_own(writer_name *_Unchecked _Nullable p);
writer_name *__counted_by(n)
wr_trust_alloc_names(const exr_allocator *a, size_t n);
const exr_channel *__counted_by(n)
wr_trust_st_sorted(const wr_part_state *st, size_t n);
exr_channel *__counted_by(n)
wr_trust_st_sorted_mut(const wr_part_state *st, size_t n);
uint64_t *__counted_by(n)
wr_trust_st_off(const wr_part_state *st, size_t n);
uint8_t *__counted_by(n)
wr_trust_st_written(const wr_part_state *st, size_t n);
void wr_trust_st_set_order(wr_part_state *st,
                                                  int *_Owned _Nullable order);
void wr_trust_st_set_sorted(wr_part_state *st,
                                                   exr_channel *_Owned _Nullable sorted);
wr_part_state *_Unchecked _Nullable
wr_trust_alloc_states(const exr_allocator *a, size_t n);
wr_part_state *wr_trust_state_at(const wr_states_arr *arr,
                                                        size_t n, size_t p);
wr_part_state *_Unchecked __counted_by(n)
wr_trust_states_span(wr_part_state *_Unchecked _Nullable raw, size_t n);
exr_result wr_trust_state_tables(const exr_allocator *a,
                                                        wr_part_state *st,
                                                        int with_written);
exr_part *_Nullable __counted_by_or_null(n)
wr_trust_writer_parts(const exr_writer *w, size_t n);
exr_part *wr_trust_writer_part(const exr_writer *w, int p);
wr_part_state *wr_trust_writer_st(const exr_writer *w, int p);
exr_result wr_trust_sink_seek(exr_writer *w, uint64_t pos);
exr_result wr_trust_sink_write(exr_writer *w,
                                                      const void *_Nullable data, size_t n);
exr_result wr_trust_writer_alloc_st(exr_writer *w);
void wr_trust_copy_parts(exr_writer *w, uintptr_t npaddr,
                                                int count);
void wr_trust_replace_parts(exr_writer *w, uintptr_t npaddr,
                                                   int ncap);
exr_writer *_Owned _Nullable wr_trust_writer_new(
        const exr_allocator *alloc);
void wr_trust_tile_enc_one(deep_tile_enc_ctx *c,
                                                  uint32_t idx);
void wr_trust_sl_enc_one(deep_sl_enc_ctx *c, uint32_t ci);
void wr_trust_parallel_tile(deep_tile_enc_ctx *ec,
                                                   int threads, int n);
void wr_trust_parallel_sl(deep_sl_enc_ctx *ec,
                                                 int threads, int n);
exr_result wr_trust_jph_gpu(
        const exr_codec_ctx *cx, const uint8_t *__counted_by(n) block, size_t n,
        exr_out_buf *gpu, const exr_writer *w);
exr_result wr_trust_sink_close(exr_writer *w);
exr_writer *wr_trust_own_writer(
        exr_writer *_Owned _Nullable w);
void wr_trust_free_writer(exr_writer *w);
void wr_trust_free_parts(exr_writer *w);
void wr_trust_free_blocks(const exr_allocator *a,
        deep_block_out *_Unchecked _Nullable o);
void wr_trust_states_free(const exr_allocator *a,
        wr_part_state *_Unchecked _Nullable raw, int n);
const int *wr_trust_st_order_c(const wr_part_state *st);
int wr_trust_writer_grow(exr_writer *w, int ncap);
#if defined(EXR_USE_THREADS)
sl_enc_ctx *wr_trust_sl_enc_ctx(void *vc);
tl_enc_ctx *wr_trust_tl_enc_ctx(void *vc);
wr_asm_ctx *wr_trust_asm_ctx(void *vc);
wr_blob *_Unchecked __counted_by(n)
wr_trust_span_blobs(wr_blob *_Unchecked _Nullable p, size_t n);
wr_blob *_Owned _Nullable __counted_by(n)
wr_trust_alloc_blobs(const exr_allocator *a, size_t n);
exr_result *_Owned _Nullable __counted_by(n)
wr_trust_alloc_results(const exr_allocator *a, size_t n);
void wr_trust_free_blobs(const exr_allocator *a, wr_blob *_Owned _Nullable p);
void wr_trust_free_results(const exr_allocator *a, exr_result *_Owned _Nullable p);
uint8_t *_Unchecked _Nullable wr_trust_alloc_block(const exr_allocator *a,
                                                   size_t n);
exr_result wr_trust_par_sl_enc_one(sl_enc_ctx *c, uint32_t ci);
void wr_trust_par_sl_job(void *vc, int job);
exr_result wr_trust_par_tl_enc_one(tl_enc_ctx *c, uint32_t idx);
void wr_trust_par_tl_job(void *vc, int job);
void wr_blobs_free(const exr_allocator *a,
                                   wr_blob *_Owned _Nullable raw, uint32_t n);
void wr_asm_job(void *vc, int i);
void wr_trust_run_asm_serial(wr_asm_ctx *c, int n);
void wr_trust_set_offset(uint64_t *_Unchecked _Nullable p,
                                               size_t n, uint32_t i, uint64_t v);
void wr_trust_run_asm(wr_asm_ctx *c, int n);
void wr_trust_run_sl(sl_enc_ctx *c, int n);
void wr_trust_run_tl(tl_enc_ctx *c, int n);
#endif

/* Deep parallel-block views (counts tracked by the caller). */

/* Generated part-name table views. */

/* Per-part encode-state views. */

int *__counted_by(n)
wr_trust_st_order_mut(const wr_part_state *st, size_t n);


/* Writer-object views (part/state arrays sized by num_parts/cap). */

void wr_take(wr_blob *dst, exr_out_buf *_Empties src);
exr_result serialize(exr_context *context, const exr_allocator *a,
                     const exr_part *parts_in, int num_parts,
                     int comp_override, exr_out_buf *result);
writer_name *_Unchecked _Nullable writer_preflight(
    exr_context *ctx, const exr_allocator *a, const exr_part *parts_in, int np,
    int override, exr_result *rc_out);
/* Readable bytes of plane c, 0 when it is absent: a part's flat plane over its
 * rect, or a pyramid level image's lw x lh grid (exr_mip.c allocates exactly
 * that). wr_trust_plane then views that many bytes. */
size_t wr_trust_flat_plane_size(const exr_header *h, const wr_planes *images,
                                int c, int32_t x0, int32_t y0, int32_t w,
                                int32_t hgt);
size_t wr_trust_level_plane_size(const exr_header *h, const wr_planes *level_img,
                                 int c, int lw, int lh);
const uint8_t *__counted_by(bytes)
wr_trust_plane(const wr_planes *images, size_t n, int c, size_t bytes);
const void *_Nullable wr_trust_obuf_data(const obuf *b);
uint8_t *wr_trust_obuf_data_mut(obuf *b);
void wr_trust_ob_reserve(obuf *b, size_t extra);
void wr_trust_ob_bytes(obuf *b, const void *_Nullable __sized_by_or_null(n) p, size_t n);
void wr_trust_ob_blob(obuf *b, const wr_blob *x);
void wr_trust_free_planes(const exr_allocator *a, const wr_deep_arr *planes);
void wr_trust_deep_blk(exr_part *blk, const exr_header *h, int width,
                       int height, const wr_deep_arr *planes,
                       const int32_t *counts, uint64_t total);
uint64_t *__counted_by(n) wr_trust_offtab_span(uint64_t *_Nullable raw, size_t n);
void wr_trust_deep_blocks_free(const exr_allocator *a,
    deep_block_out *_Unchecked _Nullable o_raw, uint32_t n);
void wr_trust_part_name(char *__counted_by(EXR_MAX_NAME) dst,
                        const char *__counted_by(EXR_MAX_NAME) fallback,
                        const writer_name *_Unchecked _Nullable names,
                        int np, int p, const exr_header *h);
wr_part_state *_Nullable wr_trust_states_ptr(const wr_states_arr *arr);
exr_context *_Nullable wr_trust_writer_context(const exr_writer *w);
const writer_name *_Nullable wr_trust_writer_snames(const exr_writer *w);
void wr_trust_writer_init(exr_writer *w, exr_context *_Nullable context,
                          const exr_allocator *alloc);
writer_name *_Unchecked _Nullable wr_trust_preflight_of(
    exr_writer *w, exr_compression comp, exr_result *rc);
exr_result wr_trust_stream_free_state(exr_writer *w);
exr_result wr_trust_serialize_ob(exr_writer *w, exr_out_buf *out);
const uint8_t *_Nullable __counted_by_or_null(n)
wr_trust_blob_cbytes(const wr_blob *x, size_t n);
const int *_Nullable wr_trust_sorted_order(const exr_writer *w, int32_t part);
void wr_blob_free(const exr_allocator *a, wr_blob *x);

static inline void wr_trust_tile_job(void *vc, int job) {
    wr_trust_tile_enc_one(wr_trust_tile_ctx(vc), (uint32_t)job + 1u);
}
static inline void wr_trust_sl_job(void *vc, int job) {
    wr_trust_sl_enc_one(wr_trust_sl_ctx(vc), (uint32_t)job + 1u);
}

static inline exr_jph_gpu_block_encode_fn
wr_trust_gpu_fn(const exr_writer *w) {
    return w->gpu_jph_fn;
}

#if defined(EXR_USE_THREADS)

exr_result *_Unchecked __counted_by(n)
wr_trust_span_result(exr_result *_Unchecked _Nullable p, size_t n);

uint8_t *_Unchecked __counted_by(n)
wr_trust_span_asm_data(uint8_t *_Unchecked _Nullable p, size_t n);

uint64_t *_Unchecked __counted_by(n)
wr_trust_span_asm_offsets(uint64_t *_Unchecked _Nullable p, size_t n);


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

#endif

#endif /* EXR_WRITER_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
