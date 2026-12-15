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

__unsafe void exr_source_operation_free(exr_reader *r) {
    source_operation *op = (source_operation *)r->read_operation;
    int i;
    if (!op) return;
    for (i = 0; i < SOURCE_BATCH_CAP; ++i) {
        exr_free(&r->alloc, op->jobs[i].data);
        exr_free(&r->alloc, op->jobs[i].scratch);
    }
    exr_part_free(&r->alloc, &op->output);
    exr_free(&r->alloc, op->prefix);
    exr_wait_queue_free(&r->alloc, op->queue);
    exr_context_destroy(op->codec_context);
    exr_free(&r->alloc, op); r->read_operation = NULL;
}


/* ---- audited views (lengths are the sizes the operation allocated) ---- */
__unsafe static int32_t *__counted_by(n) op_counts(const source_operation *op, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, op->output.deep_sample_counts, n * sizeof(int32_t)); }
}
static uint64_t *__counted_by(n) op_prefix(const source_operation *op, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint64_t *, op->prefix, n * sizeof(uint64_t)); }
}
__unsafe static uint8_t *__counted_by(n) op_flat_plane(const source_operation *op, int c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
        void **imgs = __unsafe_forge_bidi_indexable(void **, op->output.images,
            (size_t)op->output.header.num_channels * sizeof(void *));
        return __unsafe_forge_bidi_indexable(uint8_t *, imgs[c], n);
    }
}
__unsafe static uint8_t *__counted_by(n) op_deep_plane(const source_operation *op, int c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
        void **imgs = __unsafe_forge_bidi_indexable(void **, op->output.deep_images,
            (size_t)op->output.header.num_channels * sizeof(void *));
        return __unsafe_forge_bidi_indexable(uint8_t *, imgs[c], n);
    }
}
__unsafe static exr_result op_alloc_deep_plane(source_operation *op, int c, size_t bytes) {
    void **imgs = __unsafe_forge_bidi_indexable(void **, op->output.deep_images,
        (size_t)op->output.header.num_channels * sizeof(void *));
    imgs[c] = exr_calloc(&op->reader->alloc, bytes ? bytes : 1, 1);
    return imgs[c] ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;
}
__unsafe static exr_result op_alloc_prefix(source_operation *op, size_t bytes) {
    op->prefix = (uint64_t *)exr_malloc(&op->reader->alloc, bytes);
    return op->prefix ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;
}
__unsafe static const uint8_t *__counted_by(n) buf_bytes(const exr_buffer *b, size_t n) {
    (void)n; /* bound only under Safe C: n <= b->size */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, b->data, n); }
}
static uint64_t op_image_limit(const source_operation *op) {
    uint64_t v;
    __unsafe { v = exr_reader_image_limit(op->reader); }
    return v;
}
/* The job takes the chunk bytes; job_recycle / the operation free return them. */
__unsafe static void job_take_chunk(source_job *j, exr_out_buf *_Empties chunk) {
    j->data = chunk->data;
    j->size = chunk->size;
    chunk->data = NULL;
    chunk->size = 0;
}
/* Return any chunk bytes a failed fetch left behind to the reader. */
__unsafe static void chunk_drop(source_operation *op, exr_out_buf *_Empties chunk) {
    if (chunk->data) exr_source_recycle(op->reader, chunk->data, chunk->size);
    chunk->data = NULL;
    chunk->size = 0;
}
__unsafe static void job_recycle(source_operation *op, int i) {
    source_job *j = &op->jobs[i];
    exr_source_recycle(op->reader, j->data, j->size);
    j->data = NULL;
    j->size = 0;
}
/* The wait queue lives for the operation; the reader frees nothing here. */
__unsafe static void op_lock(source_operation *op) { exr_wait_queue_lock(op->queue); }
__unsafe static void op_unlock(source_operation *op) { exr_wait_queue_unlock(op->queue); }
__unsafe static void op_notify(source_operation *op) { exr_wait_queue_notify(op->queue); }
__unsafe static void op_wait(source_operation *op) { exr_wait_queue_wait(op->queue); }
__unsafe static exr_result op_block_info(source_operation *op, uint32_t index, exr_block_info *bi) {
    return exr_reader_block_info(op->reader, op->part, index, bi);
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

__unsafe static exr_result source_init(exr_reader *r, int32_t part, int kind,
                              int32_t x, int32_t y, int32_t lx, int32_t ly) {
    source_operation *op;
    exr_int_part *p = &__unsafe_forge_bidi_indexable(exr_int_part *, r->parts,
        (size_t)r->num_parts * sizeof(exr_int_part))[part];
    exr_header *h = &p->header;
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
        rc = exr_reader_block_info(r, part, k, &bi);
        if (rc != EXR_SUCCESS) return rc;
        crop.min_x = bi.x0; crop.min_y = bi.y0;
        crop.max_x = bi.x0 + (bi.width - 1); crop.max_y = bi.y0 + (bi.height - 1);
        first = k; end = k + 1;
    }
    op = (source_operation *)exr_calloc(&r->alloc, 1, sizeof(*op));
    if (!op) return EXR_ERROR_OUT_OF_MEMORY;
    r->read_operation = op;
    op->reader = r; op->part = part; op->kind = kind;
    op->x = x; op->y = y; op->lx = lx; op->ly = ly;
    op->next = first; op->end = end;
    op->width = crop.max_x - crop.min_x + 1;
    op->height = crop.max_y - crop.min_y + 1;
    op->batch_width = exr_get_num_threads();
    if (op->batch_width < 1) op->batch_width = 1;
    if (op->batch_width > SOURCE_BATCH_CAP) op->batch_width = SOURCE_BATCH_CAP;
    if ((uint32_t)op->batch_width > end - first) op->batch_width = (int)(end - first);
    if (op->batch_width < 1) op->batch_width = 1;
    if (op->batch_width > 1) op->queue = exr_wait_queue_create(&r->alloc);
    if (!op->queue) op->batch_width = 1;
    /* Serial file/source reads otherwise rebuild PIZ's large Huffman tables
     * for every chunk. A private context reuses bounded codec scratch for this
     * operation without changing ownership of a caller-supplied context. */
    if (!r->context && h->compression == EXR_COMPRESSION_PIZ &&
        exr_get_num_threads() <= 1) {
        op->codec_context = exr_context_create(&r->alloc, &rc);
        if (rc != EXR_SUCCESS) return rc;
    }
    rc = exr_header_copy(&r->alloc, &op->output.header, h);
    if (rc != EXR_SUCCESS) return rc;
    rc = exr_header_crop(&r->alloc, &op->output.header, crop);
    if (rc != EXR_SUCCESS) return rc;
    op->output.width = op->width; op->output.height = op->height;
    op->output.is_deep = (uint8_t)deep;
    if (exr_sc_mul_ovf((size_t)op->width, (size_t)op->height, &npix) ||
        exr_sc_mul_ovf((size_t)h->num_channels, sizeof(void *), &ptrbytes))
        return EXR_ERROR_LIMIT_EXCEEDED;
    rc = source_owned(op, ptrbytes);
    if (rc != EXR_SUCCESS) return rc;
    if (deep) {
        size_t bytes;
        if (exr_sc_mul_ovf(npix, sizeof(int32_t), &bytes)) return EXR_ERROR_LIMIT_EXCEEDED;
        rc = source_owned(op, bytes);
        if (rc != EXR_SUCCESS) return rc;
        op->output.deep_sample_counts = (int32_t *)exr_calloc(&r->alloc, npix, sizeof(int32_t));
        op->output.deep_images = (void **)exr_calloc(&r->alloc, h->num_channels, sizeof(void *));
        if (!op->output.deep_sample_counts || !op->output.deep_images)
            return EXR_ERROR_OUT_OF_MEMORY;
    } else {
        /* Planes share one block when small enough (see exr_flat_planes_alloc).
         * The pointer array was charged above; charge the padded planes. */
        size_t total;
        rc = exr_flat_planes_size(h, crop.min_x, crop.min_y, op->width,
                                  op->height, &total);
        if (rc != EXR_SUCCESS) return EXR_ERROR_LIMIT_EXCEEDED;
        rc = source_owned(op, total - ptrbytes);
        if (rc != EXR_SUCCESS) return rc;
        rc = exr_flat_planes_alloc(&r->alloc, h, crop.min_x, crop.min_y,
                                   op->width, op->height, &op->output);
        if (rc != EXR_SUCCESS) return rc;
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
    const exr_channel *chs = exr_sc_channels(h, exr_sc_num_channels(h));
    if (bi->uncompressed_size > data_size) return EXR_ERROR_CORRUPT;
    for (line = 0; line < bi->height; ++line) {
        int yy = bi->y0 + line;
        for (c = 0; c < h->num_channels; ++c) {
            const exr_channel *v = &chs[c];
            int nx, cw, row, col;
            size_t bytes;
            if (yy % v->y_sampling) continue;
            nx = exr_num_samples(bi->x0, (int64_t)bi->x0 + bi->width - 1, v->x_sampling);
            if (exr_sc_mul_ovf((size_t)nx, exr_pixel_size(v->pixel_type), &bytes) ||
                off > bi->uncompressed_size || bytes > bi->uncompressed_size - off)
                return EXR_ERROR_CORRUPT;
            if (bytes && yy >= h->data_window.min_y && yy <= h->data_window.max_y) {
                cw = exr_num_samples(h->data_window.min_x, h->data_window.max_x, v->x_sampling);
                row = exr_num_samples(h->data_window.min_y, yy, v->y_sampling) - 1;
                col = exr_num_samples(h->data_window.min_x, (int64_t)bi->x0 - 1, v->x_sampling);
                if (row < 0 || col < 0 || col > cw || nx > cw - col) return EXR_ERROR_CORRUPT;
                {
                    size_t ps = exr_pixel_size(v->pixel_type);
                    int rows = exr_num_samples(h->data_window.min_y, h->data_window.max_y,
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

__unsafe static void source_job_run(source_operation *op, int index) {
    source_job *j = &op->jobs[index];
    exr_reader shadow = *op->reader;
    const exr_header *h = &op->output.header;
    const exr_allocator *a = &shadow.alloc;
    int c, yy, xx;
    size_t npix, k = 0;
    shadow.kind = EXR_SRC_CHUNK;
    if (op->codec_context) shadow.context = op->codec_context;
    shadow.mem = j->data; shadow.mem_size = j->size;
    {
        exr_int_part *sp = &__unsafe_forge_bidi_indexable(exr_int_part *, shadow.parts,
            (size_t)shadow.num_parts * sizeof(exr_int_part))[op->part];
        shadow.source_base = __unsafe_forge_bidi_indexable(uint64_t *, sp->offsets,
            (size_t)sp->num_chunks * sizeof(uint64_t))[j->index];
    }
    shadow.have_pending = 0; shadow.pending_buffer = NULL;
    if (!op->output.is_deep) {
        if (!j->scratch || j->scratch_size < j->bi.uncompressed_size) {
            exr_free(a, j->scratch);
            j->scratch_size = j->bi.uncompressed_size;
            j->scratch = (uint8_t *)exr_malloc(a, j->scratch_size ? j->scratch_size : 1);
            if (!j->scratch) { j->rc = EXR_ERROR_OUT_OF_MEMORY; return; }
        }
        j->rc = exr_reader_decode_block(&shadow, op->part, j->index, j->scratch, j->bi.uncompressed_size);
        if (j->rc == EXR_SUCCESS)
            j->rc = scatter_flat(op, j,
                __unsafe_forge_bidi_indexable(const uint8_t *, j->scratch, j->scratch_size),
                j->scratch_size);
        return;
    }
    if (exr_sc_mul_ovf((size_t)j->bi.width, (size_t)j->bi.height, &npix)) {
        j->rc = EXR_ERROR_LIMIT_EXCEEDED; return;
    }
    size_t opix = (size_t)op->width * (size_t)op->height; /* checked in source_init */
    int32_t *ocounts = op_counts(op, opix);
    const exr_channel *chs = exr_sc_channels(h, exr_sc_num_channels(h));
    if (op->pass == 0) {
        int32_t *counts = __unsafe_forge_bidi_indexable(int32_t *,
            exr_calloc(a, npix, sizeof(int32_t)), npix * sizeof(int32_t));
        if (!counts) { j->rc = EXR_ERROR_OUT_OF_MEMORY; return; }
        j->rc = exr_reader_decode_deep_counts(&shadow, op->part, j->index, counts, npix, &j->total);
        if (j->rc == EXR_SUCCESS) {
            for (yy = 0; yy < j->bi.height; ++yy)
                for (xx = 0; xx < j->bi.width; ++xx) {
                    size_t pixel = (size_t)(j->bi.y0 - h->data_window.min_y + yy) * op->width +
                                   (j->bi.x0 - h->data_window.min_x + xx);
                    ocounts[pixel] = counts[k++];
                }
        }
        exr_free(a, counts);
    } else {
        size_t nplanes = exr_sc_num_channels(h);
        exr_buffer *planes = __unsafe_forge_bidi_indexable(exr_buffer *,
            exr_calloc(a, nplanes, sizeof(exr_buffer)), nplanes * sizeof(exr_buffer));
        uint64_t total = 0, local = 0;
        if (!planes) { j->rc = EXR_ERROR_OUT_OF_MEMORY; return; }
        for (yy = 0; yy < j->bi.height; ++yy)
            for (xx = 0; xx < j->bi.width; ++xx) {
                size_t pixel = (size_t)(j->bi.y0 - h->data_window.min_y + yy) * op->width +
                               (j->bi.x0 - h->data_window.min_x + xx);
                total += (uint32_t)ocounts[pixel];
            }
        j->rc = EXR_SUCCESS;
        for (c = 0; c < h->num_channels; ++c) {
            if (total > SIZE_MAX || exr_sc_mul_ovf((size_t)total, exr_pixel_size(chs[c].pixel_type), &planes[c].size)) {
                j->rc = EXR_ERROR_LIMIT_EXCEEDED; break;
            }
            planes[c].data = exr_malloc(a, planes[c].size ? planes[c].size : 1);
            if (!planes[c].data) { j->rc = EXR_ERROR_OUT_OF_MEMORY; break; }
        }
        if (j->rc == EXR_SUCCESS)
            j->rc = exr_reader_decode_deep_samples(&shadow, op->part, j->index, planes, h->num_channels);
        if (j->rc == EXR_SUCCESS) {
            for (yy = 0; yy < j->bi.height; ++yy)
                for (xx = 0; xx < j->bi.width; ++xx) {
                    size_t pixel = (size_t)(j->bi.y0 - h->data_window.min_y + yy) * op->width +
                                   (j->bi.x0 - h->data_window.min_x + xx);
                    size_t count = (size_t)ocounts[pixel];
                    for (c = 0; c < h->num_channels; ++c) {
                        size_t ps = exr_pixel_size(chs[c].pixel_type);
                        size_t dbytes = (size_t)op->total * ps; /* checked in samples_init */
                        if (count)
                            memcpy(op_deep_plane(op, c, dbytes) + (size_t)op_prefix(op, opix)[pixel] * ps,
                                   buf_bytes(&planes[c], planes[c].size) + (size_t)local * ps,
                                   count * ps);
                    }
                    local += count;
                }
        }
        for (c = 0; c < h->num_channels; ++c) exr_free(a, planes[c].data);
        exr_free(a, planes);
    }
}

/* Claims and completion counters also publish the ordinary job/output fields. */
static int source_work_one(source_operation *op) {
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

__unsafe static void source_background(void *user, int unused) {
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

static exr_result source_drive(source_operation *op) {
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

__unsafe static void source_producer(void *user) {
    source_operation *op = (source_operation *)user;
    op->result = source_drive(op);
    op_lock(op); op->stop = 1; op_notify(op); op_unlock(op);
}

__unsafe exr_result exr_source_read_part(exr_reader *r, int32_t part, int kind,
                                int32_t x, int32_t y, int32_t lx, int32_t ly,
                                exr_part *out) {
    source_operation *op = (source_operation *)r->read_operation;
    exr_result rc;
    if (op && (op->part != part || op->kind != kind || op->x != x || op->y != y ||
               op->lx != lx || op->ly != ly)) return EXR_ERROR_INVALID_ARGUMENT;
    memset(out, 0, sizeof(*out));
    if (!op) {
        rc = source_init(r, part, kind, x, y, lx, ly);
        if (rc != EXR_SUCCESS) { exr_source_operation_free(r); return rc; }
        op = (source_operation *)r->read_operation;
    }
    rc = source_prefetch(op);
    if (rc != EXR_SUCCESS) {
        if (rc != EXR_WOULD_BLOCK) exr_source_operation_free(r);
        return rc;
    }
    op->stop = 0;
    exr_parallel_caller(op->batch_width, source_background, source_producer, op);
    rc = op->result;
    if (rc == EXR_SUCCESS) {
        *out = op->output; memset(&op->output, 0, sizeof(op->output));
    }
    if (rc != EXR_WOULD_BLOCK) exr_source_operation_free(r);
    return rc;
}
