/*
 * TinyEXR - audited trust primitives translation unit.
 *
 * These definitions are the irreducible trust base for the legacy pointer
 * contracts: allocator callbacks, raw pointer-array views, and bounded spans.
 * Checked translation units see the contracts declared in the trust headers
 * and the bodies here are the audited boundary, kept out of the strict Safe C
 * ratchet (like the *_api.c forwarders) and compiled as plain C by the Safe C
 * toolchain. Every signature stays ABI-compatible with checked callers: no
 * __bidi_indexable results; sized spans use __counted_by tied to a parameter
 * or a _View result struct.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#define EXR_TRUST_API_TU 1
#include "safec.h"
#include "exr_contracts.h"
#include "exr_safec_part.h"
#include <limits.h>
#ifndef EXR_FREESTANDING
#include <stdlib.h>
#endif
#include "exr_core_trust.h"
#include "exr_source_trust_types.h"
#include "exr_source_trust.h"
#include "exr_writer_trust.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* Audited byte spans for the allocator and string helpers below. */
static uint8_t *__counted_by(n) core_bytes(void *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, p, n); }
}
static const uint8_t *__counted_by(n) core_str_bytes(const char *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, s, n); }
}

#ifndef EXR_FREESTANDING
void *_Nullable default_alloc(void *user, size_t size) {
    __unsafe {
    (void)user;
    return malloc(size);

    }
}
void default_free(void *user, void *ptr) {
    __unsafe {
    (void)user;
    free(ptr);

    }
}
#endif

int exr_allocator_valid(const exr_allocator *a) {
    __unsafe {
    return a && a->alloc && a->free;

    }
}
void *_Owned _Nullable exr_malloc(const exr_allocator *a, size_t size) {
    __unsafe {
    if (!a || !a->alloc) return NULL;
    if (size == 0) size = 1;
    return a->alloc(a->user, size);

    }
}
void core_zero_job(void *vc, int i) {
    __unsafe {
    const core_zero_ctx *c = (const core_zero_ctx *)vc;
    size_t off = (size_t)i * CORE_ZERO_PIECE, n = c->total - off;
    memset(core_bytes(c->p, c->total) + off, 0,
           n < CORE_ZERO_PIECE ? n : CORE_ZERO_PIECE);

    }
}
void *_Owned _Nullable exr_calloc(const exr_allocator *a, size_t count, size_t size) {
    __unsafe {
    size_t total;
    void *__single p;
    if (!a || !a->alloc) return NULL;
    if (exr_sc_mul_ovf(count, size, &total)) return NULL;
    if (total == 0) total = 1;
#ifndef EXR_FREESTANDING
    /* calloc leaves fresh pages untouched, so a large output is faulted in by
     * the workers that fill it instead of zeroed serially here. */
    if (a->alloc == default_alloc) return calloc(total, 1);
#endif
    p = a->alloc(a->user, total);
    if (!p) return p;
    if (total >= CORE_ZERO_PARALLEL_MIN && exr_get_num_threads() > 1 &&
        total / CORE_ZERO_PIECE < INT_MAX) {
        core_zero_ctx c;
        c.p = core_bytes(p, total);
        c.total = total;
        exr_parallel_for(exr_get_num_threads(),
                         (int)((total - 1u) / CORE_ZERO_PIECE) + 1, core_zero_job,
                         &c);
    } else {
        memset(core_bytes(p, total), 0, total);
    }
    return p;

    }
}
void exr_free(const exr_allocator *a, void *_Owned _Nullable ptr) {
    __unsafe {
    if (a && a->free && ptr) a->free(a->user, ptr);

    }
}
char *_Nullable exr_strdup(const exr_allocator *a, const char *s) {
    __unsafe {
    size_t n;
    char *__single p;
    if (!a || !a->alloc) return NULL;
    if (!s) s = "";
    n = exr_strlen(s) + 1;
    p = (char *)a->alloc(a->user, n);
    if (p) memcpy(core_bytes(p, n), core_str_bytes(s, n), n);
    return p;

    }
}

/* ---- source batch trust helpers ---------------------------------------- */

source_operation *sp_op(exr_reader *r) {
    __unsafe {
    return (source_operation *)exr_sc_reader_operation(r);

    }
}

void sp_free_op(const exr_allocator *a, source_operation *op) {
    __unsafe {
    exr_free(a, op);

    }
}

exr_context *_Owned _Nullable sp_op_codec_context(const source_operation *op) {
    __unsafe {
    return (exr_context *_Owned _Nullable)op->codec_context;

    }
}

source_operation *_Owned _Nullable sp_alloc_op(const exr_allocator *a) {
    __unsafe {
    return (source_operation *)exr_calloc(a, 1, sizeof(source_operation));

    }
}

exr_result sp_store_op_header(exr_reader *r, int32_t part,
                              source_operation *_Owned _Nullable op) {
    exr_result rc;
    if (!op) return EXR_ERROR_OUT_OF_MEMORY;
    {
        exr_int_part *p = &r->parts[part];
        rc = exr_header_copy(&r->alloc, &op->output.header, &p->header);
        if (rc != EXR_SUCCESS) {
            exr_free(&r->alloc, op);
            return rc;
        }
    }
    r->read_operation = (void *)op;
    return EXR_SUCCESS;
}

exr_result sp_flat_planes_alloc_part(exr_reader *r, int32_t part,
                                     const exr_allocator *a,
                                     int32_t min_x, int32_t min_y,
                                     int32_t width, int32_t height) {
    exr_int_part *p = &r->parts[part];
    source_operation *op = (source_operation *)r->read_operation;
    return exr_flat_planes_alloc(a, &p->header, min_x, min_y, width, height,
                                 &op->output);
}

source_operation *sp_store_op(exr_reader *r,
                                                   source_operation *_Owned _Nullable __counted_by_or_null(1) op) {
    __unsafe {
    r->read_operation = (void *)op;
    return op;

    }
}

void sp_shadow_copy(const source_operation *op, exr_reader *out) {
    __unsafe {
    *out = *op->reader;

    }
}

void sp_job_recycle(source_operation *op, int i) {
    source_job *j = &op->jobs[i];
    exr_source_recycle(op->reader, j->data, j->size);
    (void)_Take(j->data);
    j->size = 0;
}

exr_result exr_sc_parse_one_header(exr_reader *r, size_t *pos) {
    exr_int_part *p = &r->parts[r->num_parts];
    return parse_one_header(r, r->mem, r->mem_size, pos, p);
}
exr_result exr_sc_interpret_header(exr_reader *r) {
    exr_int_part *p = &r->parts[r->num_parts];
    return interpret_header(r, p);
}
exr_result exr_sc_part_chunk_count(exr_reader *r, int32_t part_idx,
                                   uint32_t *out_count) {
    exr_int_part *p = &r->parts[part_idx];
    return part_chunk_count(r, p, out_count);
}
exr_result exr_sc_read_scanline_part(exr_reader *r, int32_t part_idx, exr_part *out) {
    exr_int_part *p = &r->parts[part_idx];
    return read_scanline_part(r, p, part_idx, out);
}
exr_result exr_sc_read_tiled_part(exr_reader *r, int32_t part_idx, exr_part *out) {
    exr_int_part *p = &r->parts[part_idx];
    return read_tiled_part(r, p, part_idx, out);
}
exr_result exr_sc_read_deep_scanline_part(exr_reader *r, int32_t part_idx, exr_part *out) {
    exr_int_part *p = &r->parts[part_idx];
    return exr_read_deep_scanline_part(r, p, part_idx, out);
}
exr_result exr_sc_read_deep_tiled_part(exr_reader *r, int32_t part_idx, exr_part *out) {
    exr_int_part *p = &r->parts[part_idx];
    return exr_read_deep_tiled_part(r, p, part_idx, out);
}
exr_result exr_sc_deep_decode_counts(exr_reader *r, int32_t part_idx, uint32_t idx,
                                     int bw, int bh, int is_tiled, int32_t *counts,
                                     uint64_t *out_total_samples) {
    exr_int_part *p = &r->parts[part_idx];
    return exr_deep_decode_counts_core(r, p, part_idx, idx, bw, bh, is_tiled,
                                       counts, out_total_samples);
}
exr_result exr_sc_deep_decode_samples(exr_reader *r, int32_t part_idx, uint32_t idx,
                                      int bw, int bh, int is_tiled,
                                      exr_buffer *chan_dst) {
    exr_int_part *p = &r->parts[part_idx];
    return exr_deep_decode_samples_core(r, p, part_idx, idx, bw, bh, is_tiled,
                                        chan_dst);
}

void chunk_drop(source_operation *op, exr_out_buf *_Empties chunk) {
    __unsafe {
    if (chunk->data) exr_source_recycle(op->reader, chunk->data, chunk->size);
    chunk->data = NULL;
    chunk->size = 0;

    }
}

void source_background(void *user, int unused) {
    __unsafe {
    source_operation *op = (source_operation *)user;
    (void)unused;
    for (;;) {
        int stop;
        op_lock(op);
        while (!op->stop && (!op->queue_open || op->queue_next >= op->batch_count))
            op_wait(op);
        stop = op->stop;
        op_unlock(op);
        if (stop) return;
        (void)source_work_one(op);
    }

    }
}

void source_producer(void *user) {
    __unsafe {
    source_operation *op = (source_operation *)user;
    op->result = source_drive(op);
    op_lock(op); op->stop = 1; op_notify(op); op_unlock(op);

    }
}

void sp_parallel_caller(source_operation *op) {
    __unsafe {
    exr_parallel_caller(op->batch_width, source_background, source_producer, op);

    }
}

exr_context *_Owned _Nullable
sp_create_context(const exr_allocator *a, exr_result *rc) {
    __unsafe {
    return exr_context_create(a, rc);

    }
}

/* ---- writer trust helpers ---------------------------------------------- */

const exr_allocator *_Nullable obuf_allocator(const obuf *b) {
    return b->a;
}

deep_block_out *_Unchecked __counted_by(n)
wr_trust_block_span(deep_block_out *_Unchecked _Nullable b, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(deep_block_out *, b, n * sizeof(deep_block_out));

    }
}

deep_block_out *__counted_by(n)
wr_trust_block_alloc(const exr_allocator *a, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(deep_block_out *, exr_calloc(a, n ? n : 1, sizeof(deep_block_out)), n * sizeof(deep_block_out));

    }
}

deep_block_out *wr_trust_block_at(
        deep_block_out *_Unchecked _Nullable b, size_t n, size_t i) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    deep_block_out *span = __unsafe_forge_bidi_indexable(deep_block_out *, b, n * sizeof(deep_block_out));
    return &span[i];

    }
}

deep_tile_enc_ctx *wr_trust_tile_ctx(void *vc) {
    __unsafe {
    return (deep_tile_enc_ctx *)vc;

    }
}

deep_sl_enc_ctx *wr_trust_sl_ctx(void *vc) {
    __unsafe {
    return (deep_sl_enc_ctx *)vc;

    }
}

writer_name *_Owned _Nullable
wr_trust_name_own(writer_name *_Unchecked _Nullable p) {
    __unsafe {
    return __unsafe_forge_single(writer_name *, p);

    }
}

writer_name *__counted_by(n)
wr_trust_alloc_names(const exr_allocator *a, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(writer_name *, exr_calloc(a, n ? n : 1, sizeof(writer_name)), n * sizeof(writer_name));

    }
}

const exr_channel *__counted_by(n)
wr_trust_st_sorted(const wr_part_state *st, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_channel *, st->sorted, n * sizeof(exr_channel));

    }
}

exr_channel *__counted_by(n)
wr_trust_st_sorted_mut(const wr_part_state *st, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_channel *, st->sorted, n * sizeof(exr_channel));

    }
}

uint64_t *__counted_by(n)
wr_trust_st_off(const wr_part_state *st, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(uint64_t *, st->off, n * sizeof(uint64_t));

    }
}

uint8_t *__counted_by(n)
wr_trust_st_written(const wr_part_state *st, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(uint8_t *, st->written, n);

    }
}

void wr_trust_st_set_order(wr_part_state *st,
                                                  int *_Owned _Nullable order) {
    __unsafe {
    st->order = (int *_Unchecked _Nullable)order;

    }
}

void wr_trust_st_set_sorted(wr_part_state *st,
                                                   exr_channel *_Owned _Nullable sorted) {
    __unsafe {
    st->sorted = (exr_channel *_Unchecked _Nullable)sorted;

    }
}

wr_part_state *_Unchecked _Nullable
wr_trust_alloc_states(const exr_allocator *a, size_t n) {
    __unsafe {
    return (wr_part_state *_Unchecked)exr_calloc(a, n ? n : 1, sizeof(wr_part_state));

    }
}

wr_part_state *wr_trust_state_at(const wr_states_arr *arr,
                                                        size_t n, size_t p) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    wr_part_state *span = __unsafe_forge_bidi_indexable(wr_part_state *, arr->v, n * sizeof(wr_part_state));
    return &span[p];

    }
}

wr_part_state *_Unchecked __counted_by(n)
wr_trust_states_span(wr_part_state *_Unchecked _Nullable raw, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(wr_part_state *, raw, n * sizeof(wr_part_state));

    }
}

exr_result wr_trust_state_tables(const exr_allocator *a,
                                                        wr_part_state *st,
                                                        int with_written) {
    __unsafe {
    st->off = __unsafe_forge_bidi_indexable(uint64_t *, exr_calloc(a, st->chunks ? st->chunks : 1, sizeof(uint64_t)), st->chunks * sizeof(uint64_t));
    if (!st->off) return EXR_ERROR_OUT_OF_MEMORY;
    if (with_written) {
        st->written = __unsafe_forge_bidi_indexable(uint8_t *, exr_calloc(a, st->chunks ? st->chunks : 1, 1), st->chunks);
        if (!st->written) return EXR_ERROR_OUT_OF_MEMORY;
    }
    return EXR_SUCCESS;

    }
}

exr_part *_Nullable __counted_by_or_null(n)
wr_trust_writer_parts(const exr_writer *w, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_part *, w->parts, n * sizeof(exr_part));

    }
}

exr_part *wr_trust_writer_part(const exr_writer *w, int p) {
    __unsafe {
    exr_part *span = __unsafe_forge_bidi_indexable(exr_part *, w->parts, w->cap * sizeof(exr_part));
    return &span[p];

    }
}

wr_part_state *wr_trust_writer_st(const exr_writer *w, int p) {
    __unsafe {
    wr_part_state *span = __unsafe_forge_bidi_indexable(wr_part_state *, w->st, w->num_parts * sizeof(wr_part_state));
    return &span[p];

    }
}

exr_result wr_trust_sink_seek(exr_writer *w, uint64_t pos) {
    __unsafe {
    return w->sink.seek(w->sink.user, pos);

    }
}

exr_result wr_trust_sink_write(exr_writer *w,
                                                      const void *_Nullable data, size_t n) {
    __unsafe {
    return w->sink.write(w->sink.user, data, n);

    }
}

exr_result wr_trust_writer_alloc_st(exr_writer *w) {
    __unsafe {
    w->st = __unsafe_forge_bidi_indexable(wr_part_state *, exr_calloc(&w->alloc, w->num_parts ? w->num_parts : 1, sizeof(wr_part_state)), w->num_parts * sizeof(wr_part_state));
    return w->st ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;

    }
}

void wr_trust_copy_parts(exr_writer *w, uintptr_t npaddr,
                                                int count) {
    __unsafe {
    exr_part *np = __unsafe_forge_bidi_indexable(exr_part *, (void *)npaddr,
                                                 (size_t)count * sizeof(exr_part));
    exr_part *old = __unsafe_forge_bidi_indexable(exr_part *, w->parts, w->cap * sizeof(exr_part));
    int i;
    for (i = 0; i < count; ++i) np[i] = old[i];

    }
}

void wr_trust_replace_parts(exr_writer *w, uintptr_t npaddr,
                                                   int ncap) {
    __unsafe {
    exr_free(&w->alloc, w->parts);
    w->parts = __unsafe_forge_single(exr_part *, (void *)npaddr);
    w->cap = ncap;

    }
}

exr_writer *_Owned _Nullable wr_trust_writer_new(
        const exr_allocator *alloc) {
    __unsafe {
    return __unsafe_forge_single(exr_writer *, exr_calloc(alloc, 1, sizeof(exr_writer)));

    }
}

void wr_trust_tile_enc_one(deep_tile_enc_ctx *c,
                                                  uint32_t idx) {
    __unsafe {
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
}

void wr_trust_sl_enc_one(deep_sl_enc_ctx *c, uint32_t ci) {
    __unsafe {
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
}

void wr_trust_parallel_tile(deep_tile_enc_ctx *ec,
                                                   int threads, int n) {
    __unsafe {
    exr_parallel_for(threads, n, wr_trust_tile_job, ec);

    }
}

void wr_trust_parallel_sl(deep_sl_enc_ctx *ec,
                                                 int threads, int n) {
    __unsafe {
    exr_parallel_for(threads, n, wr_trust_sl_job, ec);

    }
}

exr_result wr_trust_jph_gpu(
        const exr_codec_ctx *cx, const uint8_t *__counted_by(n) block, size_t n,
        exr_out_buf *gpu, const exr_writer *w) {
    __unsafe {
    return exr_jph_compress_gpu(cx, block, n, gpu, w->gpu_jph_fn,
                                w->gpu_jph_user);

    }
}

exr_result wr_trust_sink_close(exr_writer *w) {
    __unsafe {
    if (w->sink_open && w->sink.close) return w->sink.close(w->sink.user);
    return EXR_SUCCESS;

    }
}

exr_writer *wr_trust_own_writer(
        exr_writer *_Owned _Nullable w) {
    __unsafe {
    return w;

    }
}

void wr_trust_free_writer(exr_writer *w) {
    __unsafe {
    exr_free(&w->alloc, w);

    }
}

void wr_trust_free_parts(exr_writer *w) {
    __unsafe {
    exr_free(&w->alloc, w->parts);

    }
}

void wr_trust_free_blocks(const exr_allocator *a,
        deep_block_out *_Unchecked _Nullable o) {
    __unsafe {
    exr_free(a, o);

    }
}

void wr_trust_states_free(const exr_allocator *a,
        wr_part_state *_Unchecked _Nullable raw, int n) {
    __unsafe {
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
}

const int *wr_trust_st_order_c(const wr_part_state *st) {
    __unsafe {
    return __unsafe_forge_single(const int *, st->order);

    }
}

int wr_trust_writer_grow(exr_writer *w, int ncap) {
    __unsafe {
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
}

#if defined(EXR_USE_THREADS)
sl_enc_ctx *wr_trust_sl_enc_ctx(void *vc) {
    __unsafe {
    return (sl_enc_ctx *)vc;

    }
}

tl_enc_ctx *wr_trust_tl_enc_ctx(void *vc) {
    __unsafe {
    return (tl_enc_ctx *)vc;

    }
}

wr_asm_ctx *wr_trust_asm_ctx(void *vc) {
    __unsafe {
    return (wr_asm_ctx *)vc;

    }
}

wr_blob *_Unchecked __counted_by(n)
wr_trust_span_blobs(wr_blob *_Unchecked _Nullable p, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(wr_blob *, p, n * sizeof(wr_blob));

    }
}

wr_blob *_Owned _Nullable __counted_by(n)
wr_trust_alloc_blobs(const exr_allocator *a, size_t n) {
    __unsafe {
    return __unsafe_forge_bidi_indexable(wr_blob *, exr_calloc(a, n ? n : 1, sizeof(wr_blob)), n * sizeof(wr_blob));

    }
}

exr_result *_Owned _Nullable __counted_by(n)
wr_trust_alloc_results(const exr_allocator *a, size_t n) {
    __unsafe {
    return __unsafe_forge_bidi_indexable(exr_result *, exr_calloc(a, n ? n : 1, sizeof(exr_result)), n * sizeof(exr_result));

    }
}

void wr_trust_free_blobs(const exr_allocator *a, wr_blob *_Owned _Nullable p) {
    __unsafe {
    exr_free(a, p);

    }
}

void wr_trust_free_results(const exr_allocator *a, exr_result *_Owned _Nullable p) {
    __unsafe {
    exr_free(a, p);

    }
}

uint8_t *_Unchecked _Nullable wr_trust_alloc_block(const exr_allocator *a,
                                                   size_t n) {
    __unsafe {
    return (uint8_t *_Unchecked)exr_malloc(a, n ? n : 1);

    }
}

exr_result wr_trust_par_sl_enc_one(sl_enc_ctx *c, uint32_t ci) {
    __unsafe {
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
}

void wr_trust_par_sl_job(void *vc, int job) {
    __unsafe {
    sl_enc_ctx *c = (sl_enc_ctx *)vc;
    uint32_t ci = (uint32_t)job + (uint32_t)c->job_base;
    wr_trust_span_result(c->rc, c->n)[ci] = wr_trust_par_sl_enc_one(c, ci);

    }
}

exr_result wr_trust_par_tl_enc_one(tl_enc_ctx *c, uint32_t idx) {
    __unsafe {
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
}

void wr_trust_par_tl_job(void *vc, int job) {
    __unsafe {
    tl_enc_ctx *c = (tl_enc_ctx *)vc;
    uint32_t idx = (uint32_t)job + (uint32_t)c->job_base;
    wr_trust_span_result(c->rc, c->n)[idx] = wr_trust_par_tl_enc_one(c, idx);

    }
}

void wr_blobs_free(const exr_allocator *a,
                                   wr_blob *_Owned _Nullable raw, uint32_t n) {
    __unsafe {
    wr_blob *v = wr_trust_span_blobs(raw, n);
    uint32_t i;
    if (!raw) return;
    for (i = 0; i < n; ++i) wr_blob_free(a, &v[i]);
    exr_free(a, raw);

    }
}

void wr_asm_job(void *vc, int i) {
    __unsafe {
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
}

void wr_trust_run_asm_serial(wr_asm_ctx *c, int n) {
    __unsafe {
    int i;
    for (i = 0; i < n; ++i) wr_asm_job(c, i);

    }
}

void wr_trust_set_offset(uint64_t *_Unchecked _Nullable p,
                                               size_t n, uint32_t i, uint64_t v) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    uint64_t *span = __unsafe_forge_bidi_indexable(uint64_t *, p, n * sizeof(uint64_t));
    span[i] = v;

    }
}

void wr_trust_run_asm(wr_asm_ctx *c, int n) {
    __unsafe {
    exr_parallel_for(exr_get_num_threads(), n, wr_asm_job, c);

    }
}

void wr_trust_run_sl(sl_enc_ctx *c, int n) {
    __unsafe {
    exr_parallel_for(exr_get_num_threads(), n, wr_trust_par_sl_job, c);

    }
}

void wr_trust_run_tl(tl_enc_ctx *c, int n) {
    __unsafe {
    exr_parallel_for(exr_get_num_threads(), n, wr_trust_par_tl_job, c);

    }
}
#endif

/* ---- part/header trust helpers ----------------------------------------- */

const exr_channel *__counted_by(n)
exr_sc_channels(const exr_header *h, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const exr_channel *, h->channels, n * sizeof(exr_channel)); }

    }
}

exr_channel *__counted_by(n)
exr_sc_channels_mut(exr_header *h, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(exr_channel *, h->channels, n * sizeof(exr_channel)); }

    }
}

void *_Nullable exr_sc_part_image(const exr_part *p, int32_t c) {
    __unsafe {
    void *__single src = NULL;
    size_t n = exr_sc_num_channels(&p->header);
    if (c >= 0 && (size_t)c < n) {
        __unsafe {
            void *__single *imgs =
                __unsafe_forge_bidi_indexable(void *__single *, p->images, n * sizeof(void *));
            src = imgs[c];
        }
    }
    return src;

    }
}

const uint8_t *_Nullable __counted_by_or_null(bytes)
exr_sc_part_plane(const exr_part *p, int32_t c, size_t bytes) {
    __unsafe {
    const void *__single _Nullable src = exr_sc_part_image(p, c);
    (void)bytes; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, src, src ? bytes : 0); }

    }
}

void exr_sc_part_set_image(exr_part *p, int32_t c,
                                                  void *_Nullable plane) {
    __unsafe {
    size_t n = exr_sc_num_channels(&p->header);
    (void)n; /* bound only under Safe C */
    __unsafe {
        void *__single *imgs =
            __unsafe_forge_bidi_indexable(void *__single *, p->images, n * sizeof(void *));
        imgs[c] = plane;
    }

    }
}

void exr_sc_part_zero(exr_part *p) {
    __unsafe {
    memset(p, 0, sizeof(*p));

    }
}

exr_result exr_sc_spec_image_alloc(const exr_allocator *a,
                                                          exr_image *img, int32_t nch) {
    __unsafe {
    exr_part *part = (exr_part *)exr_calloc(a, 1, sizeof(exr_part));
    exr_channel *chans;
    void **images;
    if (!part) return EXR_ERROR_OUT_OF_MEMORY;
    chans = (exr_channel *)exr_calloc(a, (size_t)nch, sizeof(exr_channel));
    images = (void **)exr_calloc(a, (size_t)nch, sizeof(void *));
    if (!chans || !images) return EXR_ERROR_OUT_OF_MEMORY;
    img->parts = __unsafe_forge_bidi_indexable(exr_part *, part, sizeof(exr_part));
    img->num_parts = 1;
    part->header.channels = __unsafe_forge_bidi_indexable(
        exr_channel *, chans, (size_t)nch * sizeof(exr_channel));
    part->header.num_channels = nch;
    part->images = images;
    return EXR_SUCCESS;

    }
}

exr_sc_byte_view
exr_sc_attr_data(const exr_header *h, const char *_Noescape name, const char *type) {
    __unsafe {
    exr_sc_byte_view v;
    exr_attribute at;
    v.data = NULL;
    v.size = 0;
    if (exr_header_find_attribute(h, name, &at) != EXR_SUCCESS) return v;
    if (!at.type_name || exr_strcmp(at.type_name, type) != 0 || !at.data) return v;
    v.size = at.size;
    v.data = __unsafe_forge_bidi_indexable(const uint8_t *, at.data, at.size);
    return v;

    }
}

float *_Nullable __counted_by(n)
exr_sc_spec_alloc_plane(exr_part *part, const exr_allocator *a, int32_t c, size_t n) {
    __unsafe {
    float *plane = (float *)exr_malloc(a, n ? n * sizeof(float) : 1);
    if (!plane) return NULL;
    exr_sc_part_set_image(part, c, plane);
    return __unsafe_forge_bidi_indexable(float *, plane, n * sizeof(float));

    }
}

uint8_t *_Nullable __counted_by(bytes)
exr_sc_spec_alloc_plane_u8(exr_part *part, const exr_allocator *a, int32_t c,
                           size_t bytes) {
    __unsafe {
    uint8_t *plane = (uint8_t *)exr_malloc(a, bytes ? bytes : 1);
    if (!plane) return NULL;
    exr_sc_part_set_image(part, c, plane);
    return __unsafe_forge_bidi_indexable(uint8_t *, plane, bytes);

    }
}

void exr_sc_reader_set_mem(exr_reader *r, const uint8_t *_Nullable mem,
                                                  size_t size) {
    __unsafe {
    r->mem = mem ? __unsafe_forge_bidi_indexable(const uint8_t *, mem, size) : NULL;
    r->mem_size = size;

    }
}

int exr_sc_reader_pending_is_prefix(const exr_reader *r) {
    return r->have_pending && r->pending_buffer == &r->prefix;
}
int exr_sc_reader_range_is_pending(const exr_reader *r, int i) {
    return r->pending_buffer == &r->ranges[i];
}

static exr_input_buffer *sc_reader_buf(exr_reader *r, int idx) {
    return idx < 0 ? &r->prefix : &r->ranges[idx];
}
void exr_sc_reader_prefix_to_mem(exr_reader *r) {
    exr_sc_reader_set_mem(r, exr_sc_buffer_data(&r->prefix, r->prefix.capacity),
                          r->prefix.size);
}
exr_result exr_sc_reader_input_reserve(exr_reader *r, int idx, size_t n) {
    exr_input_buffer *b = sc_reader_buf(r, idx);
    uint8_t *_Owned _Nullable p;
    if (n <= b->capacity) return EXR_SUCCESS;
    if (r->have_pending && r->pending_buffer == b)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (idx < 0) {
        size_t cap = b->capacity ? b->capacity : 4096;
        uint64_t limit = exr_context_max_header_bytes(exr_sc_reader_context(r));
        while (cap < n && cap <= SIZE_MAX / 2) cap *= 2;
        if (cap < n) cap = n;
        if (limit && (uint64_t)cap > limit) cap = (size_t)limit;
        if ((uint64_t)cap > r->file_size) cap = (size_t)r->file_size;
        n = cap;
    }
    p = exr_malloc(&r->alloc, n ? n : 1);
    if (!p) return EXR_ERROR_OUT_OF_MEMORY;
    if (b->size) memcpy(p, b->data, b->size);
    exr_free(&r->alloc, (void *)b->data);
    b->data = p;
    b->capacity = n;
    return EXR_SUCCESS;
}
exr_result exr_sc_reader_input_fill(exr_reader *r, int idx, size_t n) {
    exr_input_buffer *b = sc_reader_buf(r, idx);
    exr_result rc;
    if (r->have_pending)
        return r->pending_buffer == b ? EXR_WOULD_BLOCK : EXR_ERROR_INVALID_ARGUMENT;
    if (b->offset > r->file_size || (uint64_t)n > r->file_size - b->offset)
        return EXR_ERROR_CORRUPT;
    rc = exr_sc_reader_input_reserve(r, idx, n ? n : 1);
    if (rc != EXR_SUCCESS) return rc;
    b = sc_reader_buf(r, idx);
    b->target = n;
    while (b->size < n) {
        size_t len = n - b->size;
        if (len > 65536u) len = 65536u;
        rc = exr_sc_reader_read(r, b->offset + b->size, len,
                                exr_sc_buffer_data(b, b->capacity) + b->size);
        if (rc == EXR_WOULD_BLOCK) {
            exr_sc_reader_set_pending(r, b, b->offset + b->size, len);
            return rc;
        }
        if (rc != EXR_SUCCESS) return rc;
        b->size += len;
    }
    return EXR_SUCCESS;
}

exr_int_part *__counted_by(n)
exr_sc_reader_parts(const exr_reader *r, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_int_part *, r->parts,
                                         n * sizeof(exr_int_part));

    }
}

void exr_sc_reader_set_pending(exr_reader *r,
                                                      exr_input_buffer *b,
                                                      uint64_t offset, size_t len) {
    __unsafe {
    r->have_pending = 1;
    r->pending_buffer = b;
    r->pending.offset = offset;
    r->pending.size = len;

    }
}

exr_result exr_sc_reader_read(exr_reader *r, uint64_t offset,
                                                     size_t len, uint8_t *buf) {
    __unsafe {
    return r->src.read(r->src.user, offset, len, buf);

    }
}

void exr_sc_buffer_store(exr_input_buffer *b,
                                                uint8_t *_Nullable __counted_by(size) data,
                                                size_t size) {
    __unsafe {
    memset(b, 0, sizeof(*b));
    b->data = data;
    b->capacity = size;

    }
}

void exr_sc_free_u8(const exr_allocator *a, uint8_t *_Nullable p) {
    __unsafe {
    exr_free(a, __unsafe_forge_single(void *, (void *)p));

    }
}

const uint8_t *__counted_by(n)
exr_sc_dp_cplane(const exr_part *p, int c, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    void *const *imgs = __unsafe_forge_bidi_indexable(
        void *const *, p->deep_images,
        exr_sc_num_channels(&p->header) * sizeof(void *));
    return __unsafe_forge_bidi_indexable(const uint8_t *, imgs[c], n);

    }
}

uint8_t *__counted_by(n)
exr_sc_dp_plane_c(const exr_part *p, int c, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    void *const *imgs = __unsafe_forge_bidi_indexable(
        void *const *, p->deep_images,
        exr_sc_num_channels(&p->header) * sizeof(void *));
    return __unsafe_forge_bidi_indexable(uint8_t *, imgs[c], n);

    }
}

uint8_t *__counted_by(n)
exr_sc_dp_plane(exr_part *p, int c, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    void **imgs = __unsafe_forge_bidi_indexable(
        void **, p->deep_images,
        exr_sc_num_channels(&p->header) * sizeof(void *));
    return __unsafe_forge_bidi_indexable(uint8_t *, imgs[c], n);

    }
}

int exr_sc_dp_alloc_plane(exr_part *out,
                                                const exr_allocator *a, int c,
                                                size_t bytes, int zero) {
    __unsafe {
    void **imgs = __unsafe_forge_bidi_indexable(
        void **, out->deep_images,
        exr_sc_num_channels(&out->header) * sizeof(void *));
    imgs[c] = zero ? exr_calloc(a, bytes ? bytes : 1, 1)
                   : exr_malloc(a, bytes ? bytes : 1);
    return imgs[c] != NULL;

    }
}

void exr_sc_layout_set_channels(exr_zstd_layout *l,
                                                       int32_t nch,
                                                       const exr_channel *__counted_by(nch) chs) {
    __unsafe {
    l->num_channels = nch;
    l->channels = chs;

    }
}

void exr_sc_layout_set_counts(exr_zstd_layout *l,
                                                     const int32_t *counts) {
    __unsafe {
    l->counts = counts;

    }
}

void exr_sc_layout_set_cum(exr_zstd_layout *l,
                                                  const uint8_t *cum) {
    __unsafe {
    l->cum = cum;

    }
}

void *exr_sc_dp_images_ptr(exr_part *p) {
    __unsafe {
    return p->deep_images;

    }
}

int exr_sc_dp_alloc_arrays(exr_part *out,
                                                  const exr_allocator *a,
                                                  size_t npix, int nch) {
    __unsafe {
    out->deep_sample_counts = __unsafe_forge_bidi_indexable(
        int32_t *, (int32_t *)exr_calloc(a, npix, sizeof(int32_t)),
        npix * sizeof(int32_t));
    out->width = out->width;
    out->height = out->height;
    out->deep_images =
        (void **)exr_calloc(a, nch ? (size_t)nch : 1, sizeof(void *));
    return out->deep_sample_counts && out->deep_images;

    }
}

void exr_sc_dp_level_free(const exr_allocator *a,
                                                 exr_part *level) {
    __unsafe {
    int c;
    if (!level) return;
    if (level->deep_images) {
        void **imgs = __unsafe_forge_bidi_indexable(
            void **, level->deep_images,
            exr_sc_num_channels(&level->header) * sizeof(void *));
        for (c = 0; c < level->header.num_channels; ++c) exr_free(a, imgs[c]);
        exr_free(a, level->deep_images);
    }
    exr_free(a, level->deep_sample_counts);
    level->deep_images = NULL;
    level->deep_sample_counts = NULL;
    level->width = level->width;
    level->height = level->height;

    }
}

exr_buffer *__counted_by(n)
exr_sc_dp_bufs(exr_buffer *p, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_buffer *, p, n * sizeof(exr_buffer));

    }
}

void *_Owned _Nullable exr_sc_plane_data(const exr_buffer *__counted_by(n) planes, size_t c,
                                               size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return planes[c].data;

    }
}

void exr_sc_plane_set_data(exr_buffer *__counted_by(n) planes, size_t c,
                                                  size_t n, uint8_t *_Owned _Nullable p) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    planes[c].data = p;

    }
}

uint8_t *__counted_by(n)
exr_sc_flat_plane_mut(exr_part *p, int32_t c, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    void **imgs = __unsafe_forge_bidi_indexable(
        void **, p->images, exr_sc_num_channels(&p->header) * sizeof(void *));
    return __unsafe_forge_bidi_indexable(uint8_t *, imgs[c], n);

    }
}

void exr_sc_part_move(exr_part *dst, exr_part *src) {
    __unsafe {
    *dst = *src;
    memset(src, 0, sizeof(*src));

    }
}

exr_buffer *__counted_by(n)
exr_sc_bufs(uint8_t *p, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_buffer *, p, n * sizeof(exr_buffer));

    }
}

exr_attr *__counted_by(n)
exr_sc_attr_items(const exr_attr_list *l, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_attr *, l->items, n * sizeof(exr_attr));

    }
}

void exr_sc_attr_items_free(const exr_allocator *a,
                                                   exr_attr_list *list) {
    __unsafe {
    exr_free(a, list->items);

    }
}

void exr_sc_attr_store_slot(exr_attr *slot,
                                                   uint8_t *_Owned _Nullable nm,
                                                   uint8_t *_Owned _Nullable tn,
                                                   uint8_t *_Owned _Nullable dt,
                                                   uint32_t size) {
    __unsafe {
    slot->name = nm ? __unsafe_forge_bidi_indexable(char *, nm, EXR_MAX_NAME) : NULL;
    slot->type_name = tn ? __unsafe_forge_bidi_indexable(char *, tn, EXR_MAX_NAME) : NULL;
    slot->data = dt;
    slot->size = size;

    }
}

void exr_sc_reader_free_mem(const exr_allocator *a,
                                                   exr_reader *r) {
    __unsafe {
    exr_free(a, __unsafe_forge_single(void *, (void *)(uintptr_t)r->mem));

    }
}

int exr_sc_reader_grow_parts(exr_reader *r, int32_t ncap) {
    __unsafe {
    exr_int_part *npb = (exr_int_part *)exr_calloc(&r->alloc, (size_t)ncap,
                                                   sizeof(exr_int_part));
    if (!npb) return 0;
    if (r->parts) {
        exr_int_part *__bidi_indexable dst = __unsafe_forge_bidi_indexable(
            exr_int_part *, npb, (size_t)ncap * sizeof(exr_int_part));
        const exr_int_part *src = exr_sc_reader_parts(r, (size_t)r->num_parts);
        int32_t k;
        for (k = 0; k < r->num_parts; ++k) dst[k] = src[k];
        exr_free(&r->alloc, r->parts);
    }
    r->parts = __unsafe_forge_bidi_indexable(exr_int_part *, npb,
                                             (size_t)ncap * sizeof(exr_int_part));
    r->parts_cap = ncap;
    return 1;

    }
}

void exr_sc_int_part_zero(exr_int_part *p) {
    __unsafe {
    memset(p, 0, sizeof(*p));

    }
}

int exr_sc_part_alloc_offsets(const exr_allocator *a, exr_int_part *p,
                                                     size_t n) {
    __unsafe {
    uint64_t *offs = (uint64_t *)exr_calloc(a, n, sizeof(uint64_t));
    if (!offs) return 0;
    p->offsets = __unsafe_forge_bidi_indexable(uint64_t *, offs, n * sizeof(uint64_t));
    p->num_chunks = (uint32_t)n;
    return 1;

    }
}

void exr_sc_reader_free_parts(const exr_allocator *a,
                                                     exr_reader *r) {
    __unsafe {
    exr_free(a, r->parts);

    }
}

void exr_sc_free_reader(const exr_allocator *a,
                                               exr_reader *r) {
    __unsafe {
    exr_free(a, r);

    }
}

void exr_sc_reader_close_source(exr_reader *r) {
    __unsafe {
    if (r->close_source) r->close_source(r->owned_source);

    }
}

uint8_t *__counted_by(n)
exr_sc_part_plane_mut(const exr_part *p, int32_t c, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    void **imgs = __unsafe_forge_bidi_indexable(
        void **, p->images, exr_sc_num_channels(&p->header) * sizeof(void *));
    return __unsafe_forge_bidi_indexable(uint8_t *, imgs[c], n);

    }
}

void exr_sc_free_attrs(const exr_allocator *a,
                                              exr_attr *_Owned _Nullable p) {
    __unsafe {
    exr_free(a, p);

    }
}

void exr_sc_free_void(const exr_allocator *a, const void *_Nullable p) {
    __unsafe {
    exr_free(a, __unsafe_forge_single(void *, (void *)p));

    }
}

void exr_sc_free_nt(const exr_allocator *a, const char *s) {
    __unsafe {
    exr_free(a, __unsafe_forge_single(void *, (void *)s));

    }
}

const void *_Nullable
exr_sc_part_images_cptr(const exr_part *p) {
    __unsafe {
    return p->images;

    }
}

void *exr_sc_img_at_c(const void *_Nullable base, size_t n, size_t c) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    void *const *imgs = __unsafe_forge_bidi_indexable(void *const *, base, n * sizeof(void *));
    return imgs[c];

    }
}

void exr_sc_img_set(const void *_Nullable base, size_t n, size_t c, void *_Nullable p) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    void **imgs = __unsafe_forge_bidi_indexable(void **, (void *)base, n * sizeof(void *));
    imgs[c] = p;

    }
}

const exr_const_buffer *__counted_by(n)
exr_sc_span_cbufs(const exr_const_buffer *p, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_const_buffer *, p, n * sizeof(exr_const_buffer));

    }
}

const exr_part *__counted_by(n)
exr_sc_span_parts_c(const exr_part *p, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_part *, p, n * sizeof(exr_part));

    }
}

const uint8_t *_Nullable
exr_sc_cbuf_data(const exr_const_buffer *p, size_t n, size_t c, size_t *out_size) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    const exr_const_buffer *v = __unsafe_forge_bidi_indexable(const exr_const_buffer *, p, n * sizeof(exr_const_buffer));
    *out_size = v[c].size;
    return v[c].data;

    }
}

void *exr_sc_cbuf_ptr(const exr_const_buffer *p, size_t n, size_t c) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    const exr_const_buffer *v = __unsafe_forge_bidi_indexable(const exr_const_buffer *, p, n * sizeof(exr_const_buffer));
    return (void *)v[c].data;

    }
}

uint8_t *_Unchecked _Nullable
exr_sc_unown_u8(uint8_t *_Owned _Nullable p) {
    __unsafe {
    return (uint8_t *_Unchecked)p;

    }
}

int32_t *exr_sc_i32_mut(const int32_t *p) {
    __unsafe {
    return __unsafe_forge_single(int32_t *, (uintptr_t)p);

    }
}

void *_Unchecked exr_sc_addr_void(uintptr_t a) {
    __unsafe {
    return __unsafe_forge_single(void *, a);

    }
}

const char *__null_terminated
exr_sc_nt(const char *s) {
    __unsafe {
    return __unsafe_forge_null_terminated(const char *, s);

    }
}

void *exr_sc_part_deep_images_ptr(const exr_part *p) {
    __unsafe {
    return (void *)p->deep_images;

    }
}

uint8_t *_Unchecked _Nullable
exr_sc_obuf_alloc(const exr_allocator *a, size_t n) {
    __unsafe {
    return (uint8_t *_Unchecked)exr_calloc(a, n ? n : 1, 1);

    }
}

const exr_attr *__counted_by(n)
exr_sc_header_attr_items(const exr_header *h, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_attr *, h->attrs->items, n * sizeof(exr_attr));

    }
}

const exr_channel *__counted_by(n)
exr_sc_span_channels_c(const void *_Nullable base, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_channel *, base, n * sizeof(exr_channel));

    }
}

exr_channel *__counted_by(n)
exr_sc_span_channels_mut(void *base, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_channel *, base, n * sizeof(exr_channel));

    }
}

void exr_sc_wr_deep_blk(exr_part *blk, const exr_header *h,
                                                int width, int height,
                                                void *_Nullable planes_v,
                                                const int32_t *counts,
                                                uint64_t total) {
    __unsafe {
    memset(blk, 0, sizeof(*blk));
    blk->header = *h;
    blk->width = width;
    blk->height = height;
    blk->is_deep = 1;
    blk->deep_sample_counts = __unsafe_forge_bidi_indexable(
        int32_t *, (int32_t *)(uintptr_t)counts,
        (size_t)width * (size_t)height * sizeof(int32_t));
    blk->deep_images = (void **)planes_v;
    blk->deep_total_samples = total;

    }
}

const char *__counted_by(EXR_MAX_NAME)
exr_sc_name_at(const void *base, size_t n, size_t idx) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    const char *tab = __unsafe_forge_bidi_indexable(
        const char *, base, n * EXR_MAX_NAME);
    return __unsafe_forge_bidi_indexable(const char *, tab + idx * EXR_MAX_NAME,
                                         EXR_MAX_NAME);

    }
}

void *_Unchecked _Nullable
exr_sc_unown_void(void *_Owned _Nullable p) {
    __unsafe {
    return (void *_Unchecked)p;

    }
}

int exr_sc_part_alloc_images(exr_part *pt,
                                                    const exr_allocator *a,
                                                    size_t nch) {
    __unsafe {
    (void)nch; /* bound only under Safe C */
    void **imgs = __unsafe_forge_bidi_indexable(void **, exr_calloc(a, nch ? nch : 1, sizeof(void *)), nch * sizeof(void *));
    pt->images = imgs;
    return imgs != NULL;

    }
}

uint8_t *_Owned _Nullable
exr_sc_own_u8(uint8_t *_Unchecked _Nullable p) {
    __unsafe {
    return __unsafe_forge_single(uint8_t *, p);

    }
}

int exr_sc_mip_lw(const exr_mip_pyramid *pyr, int L) {
    __unsafe {
    (void)L; /* bound only under Safe C */
    int *v = __unsafe_forge_bidi_indexable(int *, pyr->lw, pyr->num_levels * sizeof(int));
    return v[L];

    }
}

int exr_sc_mip_lh(const exr_mip_pyramid *pyr, int L) {
    __unsafe {
    int *v = __unsafe_forge_bidi_indexable(int *, pyr->lh, pyr->num_levels * sizeof(int));
    return v[L];

    }
}

void *exr_sc_mip_img_ptr(const exr_mip_pyramid *pyr, int L) {
    __unsafe {
    void **v = __unsafe_forge_bidi_indexable(void **, pyr->img, pyr->num_levels * sizeof(void *));
    return v[L];

    }
}

int exr_sc_rip_lw(const exr_ripmap_pyramid *pyr, int lx) {
    __unsafe {
    int *v = __unsafe_forge_bidi_indexable(int *, pyr->lw, pyr->num_x_levels * sizeof(int));
    return v[lx];

    }
}

int exr_sc_rip_lh(const exr_ripmap_pyramid *pyr, int ly) {
    __unsafe {
    int *v = __unsafe_forge_bidi_indexable(int *, pyr->lh, pyr->num_y_levels * sizeof(int));
    return v[ly];

    }
}

void *exr_sc_rip_img_ptr(const exr_ripmap_pyramid *pyr,
                                                int lx, int ly) {
    __unsafe {
    void **v = __unsafe_forge_bidi_indexable(void **, pyr->img, pyr->num_x_levels * pyr->num_y_levels * sizeof(void *));
    return v[lx * pyr->num_y_levels + ly];

    }
}

int exr_sc_sink_ok(const exr_data_sink *sink) {
    __unsafe {
    return sink && sink->write && sink->seek;

    }
}

uint64_t *_Unchecked _Nullable
exr_sc_unown_u64(uint64_t *_Owned _Nullable p) {
    __unsafe {
    return (uint64_t *_Unchecked)p;

    }
}

void exr_sc_free_unchecked(const exr_allocator *a,
                                                  const void *_Unchecked _Nullable p) {
    __unsafe {
    exr_free(a, (void *)p);

    }
}

const exr_channel *_Unchecked __counted_by(n)
exr_sc_span_channels_u(const exr_channel *_Unchecked _Nullable base, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_channel *, base, n * sizeof(exr_channel));

    }
}

void exr_sc_free_channels(const exr_allocator *a,
                                                 exr_channel *_Owned _Nullable p) {
    __unsafe {
    exr_free(a, p);

    }
}

void exr_sc_cx_init(exr_codec_ctx *cx,
        const exr_allocator *a, exr_context *_Nullable context,
        exr_compression comp, const exr_channel *_Unchecked _Nullable chs_raw,
        int32_t nch, int32_t x, int32_t y, int32_t w, int32_t nl) {
    __unsafe {
    const exr_channel *chs = __unsafe_forge_bidi_indexable(
        const exr_channel *, chs_raw, (size_t)nch * sizeof(exr_channel));
    cx->alloc = a;
    cx->context = context;
    cx->compression = comp;
    cx->num_channels = nch;
    cx->channels = chs;
    cx->x = x;
    cx->y = y;
    cx->width = w;
    cx->num_lines = nl;
    cx->jxl_mantissa_bits = 0;
    cx->jxl_distance = 0.0f;
    cx->threads = 1;

    }
}

exr_zstd_layout
exr_sc_zstd_layout_from_ctx(const exr_codec_ctx *ctx) {
    __unsafe {
    exr_zstd_layout l = {0};
    l.channels = ctx->channels;
    l.num_channels = ctx->num_channels;
    l.x = ctx->x;
    l.y = ctx->y;
    l.width = ctx->width;
    l.num_lines = ctx->num_lines;
    return l;

    }
}

void exr_sc_rd_ctx_init(exr_codec_ctx *ctx,
                                               const exr_reader *r,
                                               const exr_header *h, int32_t x,
                                               int32_t y, int32_t width,
                                               int32_t num_lines) {
    __unsafe {
    size_t n = exr_sc_num_channels(h);
    const exr_channel *chs = exr_sc_channels(h, n);
    ctx->alloc = &r->alloc;
    /* Without a caller context, codecs cache in the reader's own. */
    ctx->context = r->context ? r->context : r->codec_cache;
    ctx->compression = h->compression;
    ctx->num_channels = (int32_t)n;
    ctx->channels = chs;
    ctx->x = x;
    ctx->y = y;
    ctx->width = width;
    ctx->num_lines = num_lines;
    ctx->threads = r->codec_threads > 0 ? r->codec_threads : exr_get_num_threads();

    }
}

const void *exr_sc_ptr_add_c(const void *_Nullable __unsafe_indexable base, size_t off) {
    __unsafe {
    const uint8_t *b = __unsafe_forge_bidi_indexable(const uint8_t *, base, off + 1);
    return __unsafe_forge_single(const void *, b + off);

    }
}

void *exr_sc_ptr_add_mut(const void *_Nullable __unsafe_indexable base, size_t off) {
    __unsafe {
    uint8_t *b = __unsafe_forge_bidi_indexable(uint8_t *, base, off + 1);
    return __unsafe_forge_single(void *, b + off);

    }
}

void exr_sc_free_u8_idx(const exr_allocator *a,
    uint8_t *_Owned _Nullable __unsafe_indexable p) {
    __unsafe {
    exr_free(a, __unsafe_forge_single(void *, p));

    }
}

void exr_sc_free_sizes_idx(const exr_allocator *a,
    size_t *_Owned _Nullable __unsafe_indexable p) {
    __unsafe {
    exr_free(a, __unsafe_forge_single(void *, p));

    }
}

void exr_sc_reader_close(exr_reader *_Owned _Nullable r) {
    __unsafe {
    exr_reader_close(r);

    }
}

void exr_sc_attr_set_type_data(exr_attr *slot,
    uint8_t *_Owned _Nullable type_name, uint8_t *_Owned _Nullable data,
    uint32_t size) {
    __unsafe {
    slot->type_name = type_name ? __unsafe_forge_bidi_indexable(char *, type_name, EXR_MAX_NAME) : NULL;
    slot->data = data;
    slot->size = size;

    }
}

exr_attr_list *_Owned _Nullable
exr_sc_alloc_attr_list(const exr_allocator *a) {
    __unsafe {
    return __unsafe_forge_single(exr_attr_list *, exr_calloc(a, 1, sizeof(exr_attr_list)));

    }
}

void exr_sc_int_part_set_num_chunks(exr_int_part *p, uint32_t n) {
    __unsafe {
    p->offsets = __unsafe_forge_bidi_indexable(uint64_t *, p->offsets, (size_t)n * sizeof(uint64_t));
    p->num_chunks = n;

    }
}

void exr_sc_attr_to_view(const exr_attr *a, exr_attribute *out) {
    __unsafe {
    out->name = a->name;
    out->type_name = a->type_name;
    out->size = a->size;
    out->data = __unsafe_forge_bidi_indexable(const void *, a->data, a->size);

    }
}

void exr_sc_preview_set_pixels(exr_preview_image *out, const uint8_t *px) {
    __unsafe {
    out->pixels = px;

    }
}

void exr_sc_part_set_images_block(exr_part *p, uint8_t *_Owned _Nullable b) {
    __unsafe {
    p->images_block = b;

    }
}

void exr_sc_part_set_images(exr_part *p, void *imgs) {
    __unsafe {
    p->images = (void **)imgs;

    }
}

exr_part *__counted_by(n)
exr_sc_image_parts_span(exr_image *img, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_part *, img->parts, n * sizeof(exr_part));

    }
}

void exr_sc_image_set_parts(exr_image *img, exr_part *_Owned _Nullable parts,
                                            size_t nalloc, int32_t num_parts) {
    __unsafe {
    (void)nalloc; /* bound only under Safe C */
    __unsafe {
        img->parts = parts ? __unsafe_forge_bidi_indexable(
            exr_part *, parts, nalloc * sizeof(exr_part)) : NULL;
    }
    img->num_parts = num_parts;

    }
}

uint8_t *_Owned _Nullable
exr_sc_dup_str(const exr_allocator *a, const char *__null_terminated s) {
    __unsafe {
    return (uint8_t *)exr_strdup(a, s);

    }
}

void exr_sc_free_attr_list(const exr_allocator *a,
                                                  exr_attr_list *list) {
    __unsafe {
    exr_free(a, list);

    }
}

void exr_sc_free_channels_ptr(const exr_allocator *a,
                                                     exr_channel *_Nullable p) {
    __unsafe {
    exr_free(a, p);

    }
}

uint8_t *__counted_by(n * sizeof(exr_channel))
exr_sc_chan_bytes(exr_channel *__counted_by(n) chans, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(uint8_t *, chans, n * sizeof(exr_channel));

    }
}

void exr_sc_free_i32s(const exr_allocator *a,
                                             int32_t *_Nullable p) {
    __unsafe {
    exr_free(a, __unsafe_forge_single(void *, p));

    }
}

void exr_sc_free_parts_array(const exr_allocator *a,
                                                    exr_part *_Nullable p) {
    __unsafe {
    exr_free(a, p);

    }
}

const uint8_t *__counted_by(n * sizeof(exr_channel))
exr_sc_chan_bytes_c(const exr_channel *__counted_by(n) chans, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const uint8_t *, chans, n * sizeof(exr_channel));

    }
}

void exr_sc_free_attr_list_owned(const exr_allocator *a,
                                                        exr_attr_list *_Owned _Nullable list) {
    __unsafe {
    exr_free(a, list);

    }
}

void exr_sc_free_context(const exr_allocator *a,
                                                exr_context *_Owned _Nullable ctx) {
    __unsafe {
    exr_free(a, ctx);

    }
}

exr_reader *_Owned _Nullable
exr_sc_own_reader(exr_reader *r) {
    __unsafe {
    return __unsafe_forge_single(exr_reader *, r);

    }
}

exr_reader *_Owned _Nullable
exr_sc_own_reader_memory(const void *data, size_t size,
                         const exr_allocator *alloc, exr_result *status) {
    return exr_reader_open_memory_core(data, size, alloc, status);
}

const exr_channel *__counted_by(n)
exr_sc_header_channels_span(const exr_header *h, size_t n) {
    __unsafe {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_channel *, h->channels, n * sizeof(exr_channel));

    }
}

/* ---- pyramid helper template ------------------------------------------- */

#define MIP_PYRAMID_HELPERS(T, pfx)                                              \
    exr_result pfx##_alloc_tables(const exr_allocator *a, T *p,  \
                                                  size_t nlw, size_t nlh,        \
                                                  size_t nimg) {                 \
        __unsafe {                                                               \
            p->lw = (int *)exr_calloc(a, nlw, sizeof(int));                      \
            p->lh = (int *)exr_calloc(a, nlh, sizeof(int));                      \
            p->img = (void ***)exr_calloc(a, nimg, sizeof(void **));             \
        }                                                                        \
        return (p->lw && p->lh && p->img) ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY; \
    }                                                                            \
    int *__counted_by(n) pfx##_lw(const T *p, size_t n) {        \
        (void)n; /* bound only under Safe C */                                   \
        __unsafe { return __unsafe_forge_bidi_indexable(int *, p->lw, n * sizeof(int)); } \
    }                                                                            \
    int *__counted_by(n) pfx##_lh(const T *p, size_t n) {        \
        (void)n; /* bound only under Safe C */                                   \
        __unsafe { return __unsafe_forge_bidi_indexable(int *, p->lh, n * sizeof(int)); } \
    }                                                                            \
    exr_result pfx##_alloc_slot(const exr_allocator *a, T *p,    \
                                                size_t nimg, size_t i, size_t nch) { \
        void *__single slot = exr_calloc(a, nch ? nch : 1, sizeof(void *));      \
        (void)nimg; /* bound only under Safe C */                                \
        __unsafe {                                                               \
            void **__single *imgs = __unsafe_forge_bidi_indexable(               \
                void **__single *, p->img, nimg * sizeof(void **));              \
            imgs[i] = (void **)slot;                                             \
        }                                                                        \
        return slot ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;                     \
    }                                                                            \
    /* The slot's plane pointer for channel c, or NULL (slot or plane unset). */ \
    void *_Nullable pfx##_plane_ptr(const T *p, size_t nimg,     \
                                                    size_t i, size_t nch,        \
                                                    size_t c) {                  \
        void *__single r = NULL;                                                 \
        (void)nimg; (void)nch; /* bounds only under Safe C */                    \
        if (!p->img) return NULL;                                                \
        __unsafe {                                                               \
            void **__single *imgs = __unsafe_forge_bidi_indexable(               \
                void **__single *, p->img, nimg * sizeof(void **));              \
            void **__single raw = imgs[i];                                       \
            if (raw) {                                                           \
                void *__single *slot = __unsafe_forge_bidi_indexable(            \
                    void *__single *, raw, (nch ? nch : 1) * sizeof(void *));    \
                r = slot[c];                                                     \
            }                                                                    \
        }                                                                        \
        return r;                                                                \
    }                                                                            \
    uint8_t *_Nullable __counted_by_or_null(bytes)               \
    pfx##_plane(const T *p, size_t nimg, size_t i, size_t nch, size_t c,         \
                size_t bytes) {                                                  \
        void *__single r = pfx##_plane_ptr(p, nimg, i, nch, c);                  \
        (void)bytes; /* bound only under Safe C */                               \
        __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, r, r ? bytes : 0); } \
    }                                                                            \
    /* Allocate plane (i, c) into its slot (the pyramid then owns it). */        \
    uint8_t *_Nullable __counted_by_or_null(bytes)               \
    pfx##_alloc_plane(const exr_allocator *a, T *p, size_t nimg, size_t i,       \
                      size_t nch, size_t c, size_t bytes) {                      \
        void *__single plane = exr_malloc(a, bytes ? bytes : 1);                 \
        (void)nimg; (void)nch; /* bounds only under Safe C */                    \
        __unsafe {                                                               \
            void **__single *imgs = __unsafe_forge_bidi_indexable(               \
                void **__single *, p->img, nimg * sizeof(void **));              \
            void *__single *slot = __unsafe_forge_bidi_indexable(                \
                void *__single *, imgs[i], (nch ? nch : 1) * sizeof(void *));    \
            slot[c] = plane;                                                     \
            return __unsafe_forge_bidi_indexable(uint8_t *, plane, plane ? bytes : 0); \
        }                                                                        \
    }                                                                            \
    /* Free every allocated plane, slot and table, then zero the pyramid. */     \
    void pfx##_release(T *p, size_t nimg, size_t nch) {          \
        const exr_allocator *a = &p->alloc;                                      \
        size_t i, c;                                                             \
        if (p->img) {                                                            \
            for (i = 0; i < nimg; ++i) {                                         \
                void **__single *imgs = __unsafe_forge_bidi_indexable(           \
                    void **__single *, p->img, nimg * sizeof(void **));          \
                void **__single raw = imgs[i];                                   \
                if (!raw) continue;                                              \
                for (c = 0; c < nch; ++c)                                        \
                    exr_free(a, pfx##_plane_ptr(p, nimg, i, nch, c));            \
                exr_free(a, raw);                                                \
            }                                                                    \
            exr_free(a, p->img);                                                 \
        }                                                                        \
        exr_free(a, p->lw);                                                      \
        exr_free(a, p->lh);                                                      \
        *p = (T){0};                                                             \
    }

MIP_PYRAMID_HELPERS(exr_mip_pyramid, mip)
MIP_PYRAMID_HELPERS(exr_ripmap_pyramid, rip)
#undef MIP_PYRAMID_HELPERS

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
