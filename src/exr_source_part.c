/*
 * TinyEXR - resumable materialization over bounded source batches.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "safec.h"
#include "exr_out_buf.h"
#include "exr_contracts.h"
#include "exr_safec_part.h"

#define SOURCE_BATCH_CAP 64

/* Pointer fields are _Unchecked: the operation owns them manually across
 * resumable calls and worker threads (released by exr_source_operation_free),
 * and the audited op_* / job_* accessors below forge sized views. */
typedef struct source_job {
    uint8_t *_Unchecked _Nullable data;
    size_t size;
    uint8_t *_Unchecked _Nullable scratch;
    size_t scratch_size;
    uint32_t index;
    exr_block_info bi;
    exr_result rc;
    uint64_t total;
} source_job;

typedef struct source_operation {
    exr_part output;
    int32_t part, x, y, lx, ly;
    int kind, pass, width, height;
    int batch_width, batch_count;
    uint32_t next, end;
    size_t owned;
    uint64_t total;
    uint64_t *_Unchecked _Nullable prefix;
    source_job jobs[SOURCE_BATCH_CAP];
    exr_reader *_Unchecked reader;
    exr_context *_Unchecked _Nullable codec_context;
    exr_wait_queue *_Unchecked _Nullable queue;
    int queue_open, queue_next, queue_left, stop, warmed;
    exr_result result;
} source_operation;

#include "exr_source_trust.h"

static void sp_free_any(const exr_allocator *a, void *_Owned _Nullable p) {
    exr_safec_free(a, p);
}


static exr_wait_queue *sp_op_queue(const source_operation *op) {
    __unsafe { return op->queue; }
}
void exr_source_operation_free(exr_reader *r) {
    const exr_allocator *a = exr_sc_reader_alloc(r);
    source_operation *op = sp_op(r);
    int i;
    if (!op) return;
    for (i = 0; i < SOURCE_BATCH_CAP; ++i) {
        uint8_t *data = sp_job_take_data(&op->jobs[i]);
        uint8_t *scratch = sp_job_take_scratch(&op->jobs[i]);
        a = exr_sc_reader_alloc(r);
        sp_free_any(a, data);
        sp_free_any(exr_sc_reader_alloc(r), scratch);
    }
    exr_part_free(a, &op->output);
    {
        uint64_t *_Owned _Nullable pfx = sp_op_take_prefix(op);
        exr_safec_free(exr_sc_reader_alloc(r), pfx);
    }
    {
        const exr_allocator *a2 = exr_sc_reader_alloc(r);
        exr_wait_queue_free(a2, sp_op_queue(op));
    }
    {
        exr_context *_Owned _Nullable cc = sp_op_codec_context(op);
        exr_context_destroy_core(cc);
    }
    {
        exr_allocator ac = *exr_sc_reader_alloc(r);
        sp_free_op(&ac, op);
    }
    r->read_operation = NULL;
}


/* ---- audited views (lengths are the sizes the operation allocated) ---- */
static exr_int_part *sp_part(exr_reader *r, int32_t part) {
    return &exr_sc_reader_parts(r, (size_t)r->num_parts)[part];
}

static uint8_t *sp_job_data(const source_job *j) {
    __unsafe { return j->data; }
}
static void sp_set_shadow_mem(exr_reader *shadow, const source_job *j) {
    exr_sc_reader_set_mem(shadow, sp_job_data(j), j->size);
}
static exr_context *_Nullable sp_reader_context(const exr_reader *r) {
    return exr_sc_reader_context(r);
}
static void sp_set_shadow_ctx(exr_reader *shadow, const source_operation *op) {
    exr_context *_Owned _Nullable ctx = sp_op_codec_context(op);
    if (ctx) exr_sc_reader_set_context(shadow, ctx);
}
static uint64_t sp_chunk_offset(const exr_int_part *sp, uint32_t idx) {
    return exr_sc_part_offsets(sp, sp->num_chunks)[idx];
}
static uint8_t *_Owned _Nullable sp_alloc_u8(const exr_allocator *a, size_t n) {
    return exr_safec_malloc_u8(a, n);
}
static uint8_t *sp_job_scratch_ptr(const source_job *j) {
    __unsafe { return j->scratch; }
}
static void sp_job_copy(const source_job *j, source_job *out) {
    __unsafe { *out = *j; }
}
static void *_Owned _Nullable sp_plane_data(const exr_buffer *__counted_by(n) planes, size_t c, size_t n) {
    return exr_sc_plane_data(planes, c, n);
}
static void sp_set_plane_data(exr_buffer *__counted_by(n) planes, size_t c, size_t n,
                                       uint8_t *_Owned _Nullable p) {
    exr_sc_plane_set_data(planes, c, n, _Take(p));
}

static void sp_job_scratch_release(const exr_allocator *a, source_job *j) {
    sp_free_any(a, sp_job_take_scratch(j));
    j->scratch = NULL;
}
static int32_t *_Owned _Nullable __counted_by(n) sp_alloc_i32(const exr_allocator *a, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, exr_calloc(a, n, sizeof(int32_t)), n * sizeof(int32_t)); }
}
static uint8_t *_Owned _Nullable __counted_by(nbytes)
sp_alloc_planes(const exr_allocator *a, size_t nbytes) {
    (void)nbytes; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, exr_calloc(a, nbytes ? nbytes : 1, 1), nbytes); }
}
static const uint8_t *__counted_by(n)
sp_job_scratch_span(const source_job *j, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, sp_job_scratch_ptr(j), n); }
}

static int32_t *__counted_by(n) op_counts(const source_operation *op, size_t n) {
    return exr_sc_dp_counts_mut_c(&op->output, n);
}
static uint64_t *sp_op_prefix_ptr(const source_operation *op) {
    __unsafe { return op->prefix; }
}
static uint64_t *__counted_by(n) op_prefix(const source_operation *op, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint64_t *, sp_op_prefix_ptr(op), n * sizeof(uint64_t)); }
}
static uint8_t *__counted_by(n) op_flat_plane(source_operation *op, int c, size_t n) {
    return exr_sc_flat_plane_mut(&op->output, c, n);
}
static uint8_t *__counted_by(n) op_deep_plane(source_operation *op, int c, size_t n) {
    return exr_sc_dp_plane(&op->output, c, n);
}
static exr_reader *sp_op_reader(const source_operation *op) {
    __unsafe { return op->reader; }
}
static exr_result op_alloc_deep_plane(source_operation *op, int c, size_t bytes) {
    return exr_sc_dp_alloc_plane(&op->output, exr_sc_reader_alloc(sp_op_reader(op)), c, bytes, 0)
               ? EXR_SUCCESS
               : EXR_ERROR_OUT_OF_MEMORY;
}
static uint64_t *_Owned _Nullable __counted_by(n)
sp_alloc_u64(const exr_allocator *a, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint64_t *, exr_malloc(a, n * sizeof(uint64_t)), n * sizeof(uint64_t)); }
}


static exr_result op_alloc_prefix(source_operation *op, size_t bytes) {
    size_t ncb = bytes / sizeof(uint64_t);
    uint64_t *_Owned _Nullable __counted_by(ncb) p;
    {
        size_t ncb_tmp = ncb;
        p = sp_alloc_u64(exr_sc_reader_alloc(sp_op_reader(op)), ncb);
        ncb = ncb_tmp;
    }
    if (!p) return EXR_ERROR_OUT_OF_MEMORY;
    sp_op_set_prefix(op, _Take(p));
    return EXR_SUCCESS;
}
static const uint8_t *__counted_by(n) buf_bytes(const exr_buffer *b, size_t n) {
    return exr_sc_buffer_bytes(b, n);
}
static uint64_t op_image_limit(const source_operation *op) {
    uint64_t v;
    __unsafe { v = exr_reader_image_limit(op->reader); }
    return v;
}
/* The job takes the chunk bytes; job_recycle / the operation free return them. */
/* Return any chunk bytes a failed fetch left behind to the reader. */
static void sp_job_clear(source_job *j) {
    j->data = NULL;
    j->size = 0;
}

static void job_recycle(source_operation *op, int i) {
    source_job *j = &op->jobs[i];
    exr_source_recycle(sp_op_reader(op), sp_job_data(j), j->size);
    sp_job_clear(j);
}
/* The wait queue lives for the operation; the reader frees nothing here. */
void op_lock(source_operation *op) { exr_wait_queue_lock(sp_op_queue(op)); }
void op_unlock(source_operation *op) { exr_wait_queue_unlock(sp_op_queue(op)); }
void op_notify(source_operation *op) { exr_wait_queue_notify(sp_op_queue(op)); }
void op_wait(source_operation *op) { exr_wait_queue_wait(sp_op_queue(op)); }
static exr_result op_block_info(source_operation *op, uint32_t index, exr_block_info *bi) {
    __unsafe {
    return exr_reader_block_info_core(op->reader, op->part, index, bi);
    }
}
static exr_result op_chunk(source_operation *op, uint32_t index, int counts_only,
                           exr_out_buf *chunk) {
    exr_result rc;
    __unsafe { rc = exr_source_chunk(op->reader, op->part, index, counts_only, chunk); }
    return rc;
}

static exr_result source_owned(source_operation *op, size_t bytes) {
    size_t next;
    uint64_t limit = op_image_limit(op);
    if (exr_sc_add_ovf(op->owned, bytes, &next) || (limit && (uint64_t)next > limit))
        return EXR_ERROR_LIMIT_EXCEEDED;
    op->owned = next; return EXR_SUCCESS;
}

static exr_result source_init(exr_reader *r, int32_t part, int kind,
                              int32_t x, int32_t y, int32_t lx, int32_t ly) {
    source_operation *_Owned _Nullable op;
    exr_int_part *p = sp_part(r, part);
    exr_header *h = &p->header;
    size_t hnch = exr_sc_num_channels(h);
    int hdr_comp = h->compression;
    exr_result rc;
    size_t npix, ptrbytes;
    int deep = h->part_type == EXR_PART_DEEP_SCANLINE || h->part_type == EXR_PART_DEEP_TILED;
    exr_box2i crop = h->data_window;
    uint32_t first = 0, end = p->num_chunks;
    if (kind == 1) {
        int lpb = exr_lines_per_block(h->compression);
        if (y <= 0 || x < crop.min_y || (int64_t)x + y - 1 > crop.max_y)
            return EXR_ERROR_INVALID_ARGUMENT;
        crop.min_y = x; crop.max_y = x + (y - 1);
        first = (uint32_t)((x - h->data_window.min_y) / lpb);
        end = (uint32_t)((crop.max_y - h->data_window.min_y) / lpb) + 1;
    } else if (kind == 2) {
        exr_block_info bi;
        uint32_t k;
        rc = exr_reader_tile_index(p, x, y, lx, ly, &k);
        if (rc != EXR_SUCCESS) return rc;
        rc = exr_reader_block_info_core(r, part, k, &bi);
        if (rc != EXR_SUCCESS) return rc;
        crop.min_x = bi.x0; crop.min_y = bi.y0;
        crop.max_x = bi.x0 + (bi.width - 1); crop.max_y = bi.y0 + (bi.height - 1);
        first = k; end = k + 1;
    }
    op = sp_alloc_op(&r->alloc);
    if (!op) return EXR_ERROR_OUT_OF_MEMORY;
    source_operation *opb = sp_store_op(r, op);
    if (!opb) return EXR_ERROR_OUT_OF_MEMORY;
    opb->reader = r; opb->part = part; opb->kind = kind;
    opb->x = x; opb->y = y; opb->lx = lx; opb->ly = ly;
    opb->next = first; opb->end = end;
    opb->width = crop.max_x - crop.min_x + 1;
    opb->height = crop.max_y - crop.min_y + 1;
    opb->batch_width = exr_get_num_threads();
    if (opb->batch_width < 1) opb->batch_width = 1;
    if (opb->batch_width > SOURCE_BATCH_CAP) opb->batch_width = SOURCE_BATCH_CAP;
    if ((uint32_t)opb->batch_width > end - first) opb->batch_width = (int)(end - first);
    if (opb->batch_width < 1) opb->batch_width = 1;
    if (opb->batch_width > 1) opb->queue = exr_wait_queue_create(&r->alloc);
    if (!opb->queue) opb->batch_width = 1;
    /* Serial file/source reads otherwise rebuild PIZ's large Huffman tables
     * for every chunk. A private context reuses bounded codec scratch for this
     * operation without changing ownership of a caller-supplied context. */
    rc = exr_header_copy(&r->alloc, &opb->output.header, h);
    if (rc != EXR_SUCCESS) return rc;
    rc = exr_header_crop(&r->alloc, &opb->output.header, crop);
    if (rc != EXR_SUCCESS) return rc;
    {
        size_t h_nch = (size_t)h->num_channels;
        opb->output.width = opb->width; opb->output.height = opb->height;
        opb->output.deep_sample_counts = NULL;
        opb->output.is_deep = (uint8_t)deep;
        if (exr_sc_mul_ovf((size_t)opb->width, (size_t)opb->height, &npix) ||
            exr_sc_mul_ovf(h_nch, sizeof(void *), &ptrbytes))
            return EXR_ERROR_LIMIT_EXCEEDED;
    }
    rc = source_owned(opb, ptrbytes);
    if (rc != EXR_SUCCESS) return rc;
    if (deep) {
        size_t bytes;
        if (exr_sc_mul_ovf(npix, sizeof(int32_t), &bytes)) return EXR_ERROR_LIMIT_EXCEEDED;
        rc = source_owned(opb, bytes);
        if (rc != EXR_SUCCESS) return rc;
        if (!exr_sc_dp_alloc_arrays(&opb->output, &r->alloc, npix, (int)hnch))
            return EXR_ERROR_OUT_OF_MEMORY;
    } else {
        /* Planes share one block when small enough (see exr_flat_planes_alloc).
         * The pointer array was charged above; charge the padded planes. */
        size_t total;
        exr_header *h2 = &sp_part(r, part)->header;
        rc = exr_flat_planes_size(h2, crop.min_x, crop.min_y, opb->width,
                                  opb->height, &total);
        if (rc != EXR_SUCCESS) return EXR_ERROR_LIMIT_EXCEEDED;
        rc = source_owned(opb, total - ptrbytes);
        if (rc != EXR_SUCCESS) return rc;
        {
            exr_header *h3 = &sp_part(r, part)->header;
            rc = exr_flat_planes_alloc(&r->alloc, h3, crop.min_x, crop.min_y,
                                       opb->width, opb->height, &opb->output);
        }
        if (rc != EXR_SUCCESS) return rc;
    }
    if (!sp_reader_context(r) && hdr_comp == EXR_COMPRESSION_PIZ &&
        exr_get_num_threads() <= 1) {
        exr_context *_Owned _Nullable cc = sp_create_context(&r->alloc, &rc);
        if (!cc) return rc;
        sp_set_codec_context(opb, cc);
    }
    return EXR_SUCCESS;
}

static exr_result scatter_flat(source_operation *op, const source_job *j,
                                const uint8_t *__counted_by(data_size) data,
                                size_t data_size) {
    const exr_header *h = &op->output.header;
    const exr_block_info *bi = &j->bi;
    size_t off = 0;
    int line, c;
    const int32_t dw_min_x = h->data_window.min_x, dw_min_y = h->data_window.min_y,
                  dw_max_x = h->data_window.max_x, dw_max_y = h->data_window.max_y;
    const size_t hnch = exr_sc_num_channels(h);
    if (bi->uncompressed_size > data_size) return EXR_ERROR_CORRUPT;
    for (line = 0; line < bi->height; ++line) {
        int yy = bi->y0 + line;
        for (c = 0; c < (int)hnch; ++c) {
            const exr_channel *v = &exr_sc_channels(&op->output.header, hnch)[c];
            int nx, cw, row, col;
            size_t bytes;
            if (yy % v->y_sampling) continue;
            nx = exr_num_samples(bi->x0, (int64_t)bi->x0 + bi->width - 1, v->x_sampling);
            if (exr_sc_mul_ovf((size_t)nx, exr_pixel_size(v->pixel_type), &bytes) ||
                off > bi->uncompressed_size || bytes > bi->uncompressed_size - off)
                return EXR_ERROR_CORRUPT;
            if (bytes && yy >= dw_min_y && yy <= dw_max_y) {
                cw = exr_num_samples(dw_min_x, dw_max_x, v->x_sampling);
                row = exr_num_samples(dw_min_y, yy, v->y_sampling) - 1;
                col = exr_num_samples(dw_min_x, (int64_t)bi->x0 - 1, v->x_sampling);
                if (row < 0 || col < 0 || col > cw || nx > cw - col) return EXR_ERROR_CORRUPT;
                {
                    size_t ps = exr_pixel_size(v->pixel_type);
                    int rows = exr_num_samples(dw_min_y, dw_max_y,
                                               v->y_sampling);
                    size_t plane;
                    if (rows < 0 || exr_sc_mul_ovf((size_t)rows * (size_t)cw, ps, &plane))
                        return EXR_ERROR_CORRUPT;
                    uint8_t *dst = op_flat_plane(op, c, plane);
                    memcpy(dst + ((size_t)row * cw + col) * ps, data + off, bytes);
                }
            }
            off += bytes;
        }
    }
    return off == bi->uncompressed_size ? EXR_SUCCESS : EXR_ERROR_CORRUPT;
}

static void source_job_run(source_operation *op, int index) {
    source_job *j = &op->jobs[index];
    exr_reader shadow;
    sp_shadow_copy(op, &shadow);
    const exr_header *h = &op->output.header;
    const exr_allocator *a = &shadow.alloc;
    int c, yy, xx;
    size_t npix, k = 0;
    shadow.kind = EXR_SRC_CHUNK;
    sp_set_shadow_ctx(&shadow, op);
    sp_set_shadow_mem(&shadow, j);
    shadow.source_base = sp_chunk_offset(sp_part(&shadow, op->part), j->index);
    shadow.have_pending = 0; shadow.pending_buffer = NULL;
    if (!op->output.is_deep) {
        if (!j->scratch || j->scratch_size < j->bi.uncompressed_size) {
            sp_job_scratch_release(a, j);
            j->scratch_size = j->bi.uncompressed_size;
            sp_job_set_scratch(j, sp_alloc_u8(a, j->scratch_size ? j->scratch_size : 1));
            if (!j->scratch) { j->rc = EXR_ERROR_OUT_OF_MEMORY; return; }
        }
        j->rc = exr_reader_decode_block_core(&shadow, op->part, j->index, sp_job_scratch_ptr(j), j->bi.uncompressed_size);
        if (j->rc == EXR_SUCCESS)
            {
                source_job jc;
                const uint8_t *jdata;
                size_t jss;
                sp_job_copy(j, &jc);
                jss = jc.scratch_size;
                jdata = sp_job_scratch_span(&jc, jss);
                op->jobs[index].rc = scatter_flat(op, &jc, jdata, jss);
                jc.data = NULL;
                jc.scratch = NULL;
            }
        return;
    }
    if (exr_sc_mul_ovf((size_t)j->bi.width, (size_t)j->bi.height, &npix)) {
        j->rc = EXR_ERROR_LIMIT_EXCEEDED; return;
    }
    size_t opix = (size_t)op->width * (size_t)op->height; /* checked in source_init */
    const int32_t bw = j->bi.width, bh = j->bi.height, bx0 = j->bi.x0, by0 = j->bi.y0;
    const exr_channel *chs = exr_sc_channels(h, exr_sc_num_channels(h));
    const int32_t dw_min_x = h->data_window.min_x, dw_min_y = h->data_window.min_y;
    const size_t hnch = exr_sc_num_channels(h);
    int32_t *ocounts = op_counts(op, opix);
    if (op->pass == 0) {
        size_t ncnt = npix;
        int32_t *_Owned _Nullable __counted_by(ncnt) counts;
        {
            size_t ncnt_tmp = ncnt;
            counts = sp_alloc_i32(a, ncnt);
            ncnt = ncnt_tmp;
        }
        if (!counts) { j->rc = EXR_ERROR_OUT_OF_MEMORY; return; }
        j->rc = exr_reader_decode_deep_counts_core(&shadow, op->part, j->index, counts, npix, &j->total);
        if (j->rc == EXR_SUCCESS) {
            for (yy = 0; yy < bh; ++yy)
                for (xx = 0; xx < bw; ++xx) {
                    size_t pixel = (size_t)(by0 - dw_min_y + yy) * op->width +
                                   (bx0 - dw_min_x + xx);
                    ocounts[pixel] = counts[k++];
                }
        }
        sp_free_any(a, counts);
        {
            size_t ncnt_tmp = ncnt;
            counts = NULL;
            ncnt = ncnt_tmp;
        }
    } else {
        size_t nplanes = exr_sc_num_channels(h);
        size_t nbytes = nplanes * sizeof(exr_buffer);
        uint8_t *_Owned _Nullable planes = sp_alloc_planes(a, nbytes);
        uint64_t total = 0, local = 0;
        if (!planes) { j->rc = EXR_ERROR_OUT_OF_MEMORY; return; }
        for (yy = 0; yy < bh; ++yy)
            for (xx = 0; xx < bw; ++xx) {
                size_t pixel = (size_t)(by0 - dw_min_y + yy) * op->width +
                               (bx0 - dw_min_x + xx);
                total += (uint32_t)ocounts[pixel];
            }
        j->rc = EXR_SUCCESS;
        for (c = 0; c < (int)hnch; ++c) {
            if (total > SIZE_MAX || exr_sc_mul_ovf((size_t)total, exr_pixel_size(chs[c].pixel_type), &exr_sc_bufs(planes, nplanes)[c].size)) {
                j->rc = EXR_ERROR_LIMIT_EXCEEDED; break;
            }
            sp_set_plane_data(exr_sc_bufs(planes, nplanes), (size_t)c, nplanes, sp_alloc_u8(a, exr_sc_bufs(planes, nplanes)[c].size ? exr_sc_bufs(planes, nplanes)[c].size : 1));
            {
                void *__single pd = exr_sc_plane_data_ptr(exr_sc_bufs(planes, nplanes), (size_t)c, nplanes);
                if (!pd) { j->rc = EXR_ERROR_OUT_OF_MEMORY; break; }
            }
        }
        if (j->rc == EXR_SUCCESS)
            j->rc = exr_reader_decode_deep_samples_core(&shadow, op->part, j->index, exr_sc_bufs(planes, nplanes), h->num_channels);
        if (j->rc == EXR_SUCCESS) {
            for (yy = 0; yy < bh; ++yy)
                for (xx = 0; xx < bw; ++xx) {
                    size_t pixel = (size_t)(by0 - dw_min_y + yy) * op->width +
                                   (bx0 - dw_min_x + xx);
                    const int32_t *oc2 = op_counts(op, opix);
                    size_t count = (size_t)oc2[pixel];
                    for (c = 0; c < (int)hnch; ++c) {
                        size_t ps = exr_pixel_size(
                            exr_sc_channels(&op->output.header, hnch)[c].pixel_type);
                        size_t dbytes = (size_t)op->total * ps; /* checked in samples_init */
                        if (count)
                            memcpy(op_deep_plane(op, c, dbytes) + (size_t)op_prefix(op, opix)[pixel] * ps,
                                   buf_bytes(&exr_sc_bufs(planes, nplanes)[c], exr_sc_bufs(planes, nplanes)[c].size) + (size_t)local * ps,
                                   count * ps);
                    }
                    local += count;
                }
        }
        for (c = 0; c < (int)hnch; ++c) sp_free_any(a, sp_plane_data(exr_sc_bufs(planes, nplanes), (size_t)c, nplanes));
        sp_free_any(a, planes);
    }
}

/* Claims and completion counters also publish the ordinary job/output fields. */
int source_work_one(source_operation *op) {
    int index = -1;
    op_lock(op);
    if (op->queue_open && op->queue_next < op->batch_count)
        index = op->queue_next++;
    op_unlock(op);
    if (index < 0) return 0;
    source_job_run(op, index);
    op_lock(op);
    --op->queue_left;
    op_notify(op);
    op_unlock(op);
    return 1;
}


static exr_result source_samples_init(source_operation *op) {
    size_t n, bytes, i;
    int c;
    exr_result rc;
    if (op->total > SIZE_MAX || exr_sc_mul_ovf((size_t)op->width, (size_t)op->height, &n) ||
        exr_sc_mul_ovf(n, sizeof(uint64_t), &bytes)) return EXR_ERROR_LIMIT_EXCEEDED;
    rc = op_alloc_prefix(op, bytes);
    if (rc != EXR_SUCCESS) return rc;
    {
        uint64_t acc = 0;
        uint64_t *prefix = op_prefix(op, n);
        const int32_t *counts = op_counts(op, n);
        for (i = 0; i < n; ++i) {
            prefix[i] = acc; acc += (uint32_t)counts[i];
        }
        if (acc != op->total) return EXR_ERROR_CORRUPT;
    }
    for (c = 0; c < op->output.header.num_channels; ++c) {
        if (exr_sc_mul_ovf((size_t)op->total,
                           exr_pixel_size(exr_sc_channels(&op->output.header,
                               exr_sc_num_channels(&op->output.header))[c].pixel_type),
                           &bytes))
            return EXR_ERROR_LIMIT_EXCEEDED;
        rc = source_owned(op, bytes);
        if (rc != EXR_SUCCESS) return rc;
        rc = op_alloc_deep_plane(op, c, bytes);
        if (rc != EXR_SUCCESS) return rc;
    }
    op->output.deep_total_samples = op->total;
    op->next = 0; op->pass = 1;
    return EXR_SUCCESS;
}

static exr_result source_prefetch(source_operation *op) {
    exr_result rc;
    while (op->next < op->end && op->batch_count < op->batch_width) {
        source_job *j = &op->jobs[op->batch_count];
        exr_block_info bi;
        rc = op_block_info(op, op->next, &bi);
        j = &op->jobs[op->batch_count];
        j->bi = bi;
        if (rc != EXR_SUCCESS) return rc;
        if (op->kind == 0 && (j->bi.level_x || j->bi.level_y)) { ++op->next; continue; }
        j->index = op->next;
        exr_out_buf chunk = {0};
        rc = op_chunk(op, j->index, op->output.is_deep && op->pass == 0, &chunk);
        if (rc != EXR_SUCCESS) { /* WOULD_BLOCK or error: nothing to keep */
            chunk_drop(op, &chunk);
            return rc;
        }
        job_take_chunk(&op->jobs[op->batch_count], &chunk);
        ++op->batch_count; ++op->next;
    }
    return EXR_SUCCESS;
}

exr_result source_drive(source_operation *op) {
    exr_result rc = EXR_SUCCESS;
    int i;
    for (;;) {
        rc = source_prefetch(op);
        if (rc != EXR_SUCCESS) return rc;
        if (op->batch_count) {
            exr_simd_init();
            {
                int first = 0;
                if (!op->warmed) {
                    source_job_run(op, 0); op->warmed = 1; first = 1;
                    if (op->jobs[0].rc != EXR_SUCCESS) return op->jobs[0].rc;
                }
                op_lock(op);
                op->queue_next = first; op->queue_left = op->batch_count - first;
                op->queue_open = 1;
                op_notify(op);
                op_unlock(op);
                for (;;) {
                    int left;
                    op_lock(op); left = op->queue_left; op_unlock(op);
                    if (!left) break;
                    if (!source_work_one(op)) {
                        op_lock(op);
                        while (op->queue_left && op->queue_next >= op->batch_count)
                            op_wait(op);
                        op_unlock(op);
                    }
                }
                op_lock(op); op->queue_open = 0; op_unlock(op);
            }
            for (i = 0; i < op->batch_count; ++i) {
                source_job *j = &op->jobs[i];
                if (j->rc != EXR_SUCCESS) { rc = j->rc; goto fail; }
                if (op->output.is_deep && op->pass == 0) {
                    if (j->total > UINT64_MAX - op->total) { rc = EXR_ERROR_CORRUPT; goto fail; }
                    op->total += j->total;
                }
                job_recycle(op, i);
                j = &op->jobs[i];
                j->rc = EXR_SUCCESS; j->total = 0;
            }
            op->batch_count = 0;
        }
        if (op->next < op->end) continue;
        if (op->output.is_deep && op->pass == 0) {
            rc = source_samples_init(op);
            if (rc != EXR_SUCCESS) goto fail;
            continue;
        }
        return EXR_SUCCESS;
    }
fail:
    return rc;
}



exr_result exr_source_read_part(exr_reader *r, int32_t part, int kind,
                                int32_t x, int32_t y, int32_t lx, int32_t ly,
                                exr_part *out) {
    source_operation *op = sp_op(r);
    exr_result rc;
    if (op && (op->part != part || op->kind != kind || op->x != x || op->y != y ||
               op->lx != lx || op->ly != ly)) return EXR_ERROR_INVALID_ARGUMENT;
    exr_sc_part_zero(out);
    if (!op) {
        rc = source_init(r, part, kind, x, y, lx, ly);
        if (rc != EXR_SUCCESS) { exr_source_operation_free(r); return rc; }
        op = sp_op(r);
    }
    rc = source_prefetch(op);
    if (rc != EXR_SUCCESS) {
        if (rc != EXR_WOULD_BLOCK) exr_source_operation_free(r);
        return rc;
    }
    op->stop = 0;
    sp_parallel_caller(op);
    rc = op->result;
    if (rc == EXR_SUCCESS) {
        exr_sc_part_move(out, &op->output);
    }
    if (rc != EXR_WOULD_BLOCK) exr_source_operation_free(r);
    return rc;
}
