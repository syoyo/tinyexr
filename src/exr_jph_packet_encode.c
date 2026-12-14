/*
 * TinyEXR HTJ2K packet encode traversal and owned code-block bodies.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_packet_encode.h"
#include "exr_safec_helpers.h"

typedef struct {
    size_t count;
    JphEncodedCb *_Owned _Nullable __counted_by_or_null(count) blocks;
} JphEncodedBand;

__unsafe static JphEncodedCb *_Owned _Nullable __counted_by(count)
jph_alloc_encoded_band(const exr_allocator *a, size_t count) {
    size_t bytes;
    if (exr_mul_ovf(count, sizeof(JphEncodedCb), &bytes)) return NULL;
    void *__single raw = exr_calloc(a, count, sizeof(JphEncodedCb));
    return __unsafe_forge_bidi_indexable(JphEncodedCb *, raw, bytes);
}

/* The nested body buffers must already have been freed. */
__unsafe static void jph_free_band_storage(const exr_allocator *a,
    JphEncodedCb *_Owned _Nullable blocks) {
    exr_free(a, blocks);
}

static void jph_free_encoded_band(const exr_allocator *a, JphEncodedBand *_Empties band) {
    JphEncodedCb *blocks = band->blocks;
    if (blocks) {
        for (size_t i = 0; i < band->count; ++i)
            exr_safec_free(a, _Take(blocks[i].data));
    }
    jph_free_band_storage(a, _Take(band->blocks));
    band->count = 0;
    band->blocks = NULL;
}

enum { JPH_PACKET_BLOCK_CAP = 65536u + 3072u + 2u };

/* Encode one code block into the band's scratch buffer, then keep an
 * exact-size copy: a band's blocks stay alive until its packet is written. */
static exr_result jph_encode_packet_block(const exr_allocator *a,
    const JphPlane *plane, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
    uint32_t kmax, JphGpuEncOutputs *_Nullable gpu, JphEncodedCb *block,
    uint32_t *missing, uint8_t *__counted_by(JPH_PACKET_BLOCK_CAP) buffer) {
    const size_t capacity = JPH_PACKET_BLOCK_CAP;
    if (block->data) return EXR_ERROR_INVALID_ARGUMENT;

    size_t size = 0;
    uint32_t lengths[2] = {0};
    *missing = kmax;
    exr_result rc;
    if (gpu) {
        rc = jph_copy_gpu_block(gpu, buffer, capacity, &size, missing, lengths);
    } else {
        rc = jph_encode_block(plane->d32.data ? NULL : plane->d64.data, plane->d32.data,
            plane->d32.data ? plane->d32.capacity : plane->d64.capacity, plane->w,
            x, y, width, height, kmax, missing, lengths, buffer, capacity, &size);
    }
    if (rc != EXR_SUCCESS || size == 0) return rc;
    if (size > capacity) return EXR_ERROR_CORRUPT;
    uint8_t *_Owned _Nullable copy = exr_safec_malloc_u8(a, size);
    if (!copy) return EXR_ERROR_OUT_OF_MEMORY;
    memcpy(copy, buffer, size);
    block->size = size;
    block->data = copy;
    block->lengths[0] = lengths[0];
    block->lengths[1] = lengths[1];
    return EXR_SUCCESS;
}

/* Move *src (its bytes included) into the empty *dst. */
__unsafe static void jph_move_encoded(JphEncodedCb *dst, JphEncodedCb *src) {
    *dst = *src;
    src->data = NULL;
    src->size = 0;
}

/* Move the next prepared block into *block. */
static exr_result jph_take_prepared(JphPreparedBlocks *prepared, JphEncodedCb *block,
                                    uint32_t *missing) {
    JphEncodedCb *list = prepared->blocks;
    size_t i = prepared->cursor;
    if (!list || i >= prepared->count || block->data) return EXR_ERROR_CORRUPT;
    JphEncodedCb *src = &list[i];
    prepared->cursor = i + 1u;
    *missing = src->missing;
    jph_move_encoded(block, src);
    return EXR_SUCCESS;
}

static exr_result jph_encode_packet_band(const exr_allocator *a, const JphPlane *plane,
    JphBandGeom geometry, uint32_t col, uint32_t row, uint32_t kmax,
    JphGpuEncOutputs *_Nullable gpu, JphPreparedBlocks *_Nullable prepared,
    JphEncodedBand *band, JphBuffer_u32 *inclusion, JphBuffer_u32 *msbs, int *has_body) {
    if (band->blocks) return EXR_ERROR_INVALID_ARGUMENT;
    size_t cbw = jph_divceil_u32(geometry.w, 128u), cbh = jph_divceil_u32(geometry.h, 32u);
    if (!cbw || !cbh || cbh > UINT32_MAX / cbw) return EXR_ERROR_CORRUPT;
    size_t count = cbw * cbh;
    JphEncodedCb *_Owned _Nullable blocks = jph_alloc_encoded_band(a, count);
    if (!blocks) return EXR_ERROR_OUT_OF_MEMORY;
    band->count = count;
    band->blocks = blocks;
    exr_result rc = jph_buffer_reserve_u32(a, inclusion, count);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_buffer_reserve_u32(a, msbs, count);
    if (rc != EXR_SUCCESS) return rc;

    uint32_t *inc = inclusion->data, *missing = msbs->data;
    JphEncodedCb *data = band->blocks;
    if (!inc || !missing || !data) return EXR_ERROR_OUT_OF_MEMORY;
    *has_body = 0;
    if (prepared) {
        for (size_t i = 0; i < count; ++i) {
            rc = jph_take_prepared(prepared, &data[i], &missing[i]);
            if (rc != EXR_SUCCESS) return rc;
            inc[i] = data[i].data ? 0u : 1u;
            if (!inc[i]) *has_body = 1;
        }
        return EXR_SUCCESS;
    }
    uint8_t *_Owned _Nullable scratch = exr_safec_malloc_u8(a, JPH_PACKET_BLOCK_CAP);
    if (!scratch) return EXR_ERROR_OUT_OF_MEMORY;
    for (size_t y = 0; y < cbh && rc == EXR_SUCCESS; ++y) {
        for (size_t x = 0; x < cbw; ++x) {
            uint32_t bx = (uint32_t)x * 128u;
            uint32_t by = (uint32_t)y * 32u;
            uint32_t width = geometry.w - bx, height = geometry.h - by;
            size_t i = y * cbw + x;
            if (width > 128u) width = 128u;
            if (height > 32u) height = 32u;
            rc = jph_encode_packet_block(a, plane, col + bx, row + by,
                                         width, height, kmax, gpu, &data[i], &missing[i],
                                         scratch);
            if (rc != EXR_SUCCESS) break;
            inc[i] = data[i].data ? 0u : 1u;
            if (!inc[i]) *has_body = 1;
        }
    }
    exr_safec_free(a, scratch);
    return rc;
}

static exr_result jph_write_packet_band_header(const exr_allocator *a, JphWriter *writer,
    JphPacketBits *bits, const JphEncodedBand *band, JphBandGeom geometry,
    const JphBuffer_u32 *inclusion, const JphBuffer_u32 *msbs) {
    uint32_t cbw = jph_divceil_u32(geometry.w, 128u), cbh = jph_divceil_u32(geometry.h, 32u);
    exr_jph_tag_tree inc_tree = {0}, mmsb_tree = {0};
    const uint32_t *inc = inclusion->data;
    const uint32_t *missing = msbs->data;
    const JphEncodedCb *blocks = band->blocks;
    if (!inc || !missing || !blocks) return EXR_ERROR_CORRUPT;

    exr_result rc = exr_jph_tag_tree_init(a, &inc_tree, cbw, cbh);
    if (rc != EXR_SUCCESS) goto done;
    rc = exr_jph_tag_tree_init(a, &mmsb_tree, cbw, cbh);
    if (rc != EXR_SUCCESS) goto done;
    rc = jph_tag_tree_build_values(&inc_tree, inc, band->count);
    if (rc != EXR_SUCCESS) goto done;
    rc = jph_tag_tree_build_values(&mmsb_tree, missing, band->count);
    if (rc != EXR_SUCCESS) goto done;
    for (uint32_t y = 0; y < cbh; ++y) {
        for (uint32_t x = 0; x < cbw; ++x) {
            size_t i = (size_t)y * cbw + x;
            rc = jph_packet_write_tag_tree_leaf(writer, bits, &inc_tree, x, y, 0);
            if (rc != EXR_SUCCESS) goto done;
            if (inc[i]) continue;
            rc = jph_packet_write_tag_tree_leaf(writer, bits, &mmsb_tree, x, y, 1);
            if (rc != EXR_SUCCESS) goto done;
            rc = jph_packet_put_bit(writer, bits, 0u);
            if (rc != EXR_SUCCESS) goto done;
            rc = jph_packet_write_pass_lengths(writer, bits,
                blocks[i].lengths[0], blocks[i].lengths[1], 1);
            if (rc != EXR_SUCCESS) goto done;
        }
    }

done:
    exr_jph_tag_tree_free(a, &inc_tree);
    exr_jph_tag_tree_free(a, &mmsb_tree);
    return rc;
}

exr_result jph_write_packet_for_component_res(const exr_allocator *a,
    JphWriter *writer, const JphPlane *plane, JphSize comp_size,
    uint32_t res, uint32_t num_decomps, uint32_t kmax, JphGpuEncOutputs *_Nullable gpu,
    JphPreparedBlocks *_Nullable prepared) {
    if (res > num_decomps || num_decomps > 32u ||
        comp_size.w != plane->w || comp_size.h != plane->h ||
        (!plane->d32.data && !plane->d64.data))
        return EXR_ERROR_INVALID_ARGUMENT;

    JphPacketBits bits = {0};
    JphEncodedBand bands[4] = {{0, NULL}, {0, NULL}, {0, NULL}, {0, NULL}};
    JphBandGeom geometry[4];
    JphBuffer_u32 inclusion = {0}, msbs = {0};
    uint32_t skipped = 0;
    int started = 0;
    exr_result rc = EXR_SUCCESS;

    jph_build_band_geoms_from_size(comp_size, num_decomps, res, geometry);
    for (uint32_t b = 0; b < 4u; ++b) {
        if (!geometry[b].exists) continue;
        uint32_t row, col;
        int has_body = 0;
        jph_band_offsets(comp_size, num_decomps, res, b, &row, &col);
        rc = jph_encode_packet_band(a, plane, geometry[b], col, row, kmax, gpu,
                                    prepared, &bands[b], &inclusion, &msbs, &has_body);
        if (rc != EXR_SUCCESS) goto done;
        if (!has_body) {
            if (started) {
                rc = jph_packet_put_bit(writer, &bits, 0);
                if (rc != EXR_SUCCESS) goto done;
            } else {
                skipped++;
            }
            continue;
        }
        if (!started) {
            rc = jph_packet_put_bit(writer, &bits, 1);
            if (rc != EXR_SUCCESS) goto done;
            rc = jph_packet_put_zeros(writer, &bits, skipped);
            if (rc != EXR_SUCCESS) goto done;
            started = 1;
        }
        rc = jph_write_packet_band_header(a, writer, &bits, &bands[b], geometry[b],
                                          &inclusion, &msbs);
        if (rc != EXR_SUCCESS) goto done;
    }
    if (!started) {
        rc = jph_packet_put_bit(writer, &bits, 0);
        if (rc != EXR_SUCCESS) goto done;
    }
    rc = jph_packet_writer_finish(writer, &bits);
    if (rc != EXR_SUCCESS) goto done;
    for (size_t b = 0; b < 4u; ++b) {
        const JphEncodedCb *blocks = bands[b].blocks;
        if (!blocks) continue;
        for (size_t i = 0; i < bands[b].count; ++i) {
            const uint8_t *data = blocks[i].data;
            if (!data) continue;
            rc = jph_writer_bytes(writer, data, blocks[i].size);
            if (rc != EXR_SUCCESS) goto done;
        }
    }

done:
    for (size_t b = 0; b < 4u; ++b) jph_free_encoded_band(a, &bands[b]);
    jph_buffer_free_u32(a, &inclusion);
    jph_buffer_free_u32(a, &msbs);
    return rc;
}

/* ------------------------------------------------------------------------
 * Code blocks encoded in parallel ahead of the packet writer.
 * ---------------------------------------------------------------------- */

typedef struct {
    uint32_t x, y, w, h;
    uint16_t plane;
    uint8_t kmax;
} JphBlockJob;

/* Visit the code blocks in packet order; with jobs, record each one. */
static exr_result jph_list_blocks(const JphPlane *__counted_by(count) planes, size_t count,
    const uint16_t *__counted_by(count) order, const uint8_t *__counted_by(count) kmax,
    uint32_t num_decomps, JphBlockJob *_Nullable __counted_by_or_null(cap) jobs,
    size_t cap, size_t *total) {
    size_t n = 0;
    for (uint32_t res = 0; res <= num_decomps; ++res) {
        for (size_t c = 0; c < count; ++c) {
            uint16_t pi = order[c];
            if (pi >= count) return EXR_ERROR_CORRUPT;
            const JphPlane *plane = &planes[pi];
            JphSize size = {plane->w, plane->h};
            JphBandGeom geometry[4];
            jph_build_band_geoms_from_size(size, num_decomps, res, geometry);
            for (uint32_t b = 0; b < 4u; ++b) {
                if (!geometry[b].exists) continue;
                uint32_t row, col;
                uint32_t cbw = jph_divceil_u32(geometry[b].w, 128u);
                uint32_t cbh = jph_divceil_u32(geometry[b].h, 32u);
                if (!cbw || !cbh) return EXR_ERROR_CORRUPT;
                jph_band_offsets(size, num_decomps, res, b, &row, &col);
                for (uint32_t y = 0; y < cbh; ++y) {
                    for (uint32_t x = 0; x < cbw; ++x) {
                        if (jobs) {
                            if (n >= cap) return EXR_ERROR_CORRUPT;
                            uint32_t bx = x * 128u, by = y * 32u;
                            uint32_t w = geometry[b].w - bx, h = geometry[b].h - by;
                            jobs[n].x = col + bx;
                            jobs[n].y = row + by;
                            jobs[n].w = w > 128u ? 128u : w;
                            jobs[n].h = h > 32u ? 32u : h;
                            jobs[n].plane = pi;
                            jobs[n].kmax = kmax[pi];
                        }
                        if (n == SIZE_MAX) return EXR_ERROR_CORRUPT;
                        ++n;
                    }
                }
            }
        }
    }
    *total = n;
    return EXR_SUCCESS;
}

typedef struct {
    const exr_allocator *_Unchecked a;
    const JphPlane *_Unchecked planes;
    size_t num_planes;
    const JphBlockJob *_Unchecked jobs;
    JphEncodedCb *_Unchecked out;
    size_t count, per_group, groups;
    exr_result *_Unchecked rcs; /* one per group */
} JphPrepareCtx;

/* Encode one group's consecutive blocks with one scratch buffer. */
static exr_result jph_prepare_group(const exr_allocator *a,
    const JphPlane *__counted_by(num_planes) planes, size_t num_planes,
    const JphBlockJob *__counted_by(count) jobs, JphEncodedCb *__counted_by(count) out,
    size_t count, size_t first, size_t end) {
    if (first > end || end > count) return EXR_ERROR_CORRUPT;
    uint8_t *_Owned _Nullable scratch = exr_safec_malloc_u8(a, JPH_PACKET_BLOCK_CAP);
    if (!scratch) return EXR_ERROR_OUT_OF_MEMORY;
    exr_result rc = EXR_SUCCESS;
    for (size_t i = first; i < end && rc == EXR_SUCCESS; ++i) {
        const JphBlockJob *job = &jobs[i];
        if (job->plane >= num_planes) { rc = EXR_ERROR_CORRUPT; break; }
        uint32_t missing = 0;
        rc = jph_encode_packet_block(a, &planes[job->plane], job->x, job->y, job->w,
                                     job->h, job->kmax, NULL, &out[i], &missing, scratch);
        out[i].missing = missing;
    }
    exr_safec_free(a, scratch);
    return rc;
}

__unsafe static void jph_prepare_job(void *vctx, int group) {
    JphPrepareCtx *c = (JphPrepareCtx *)vctx;
    size_t g = (size_t)group, first = g * c->per_group, end = first + c->per_group;
    if (end > c->count) end = c->count;
    __unsafe_forge_bidi_indexable(exr_result *, c->rcs, c->groups * sizeof(exr_result))[g] =
        jph_prepare_group(c->a,
            __unsafe_forge_bidi_indexable(const JphPlane *, c->planes,
                                          c->num_planes * sizeof(JphPlane)),
            c->num_planes,
            __unsafe_forge_bidi_indexable(const JphBlockJob *, c->jobs,
                                          c->count * sizeof(JphBlockJob)),
            __unsafe_forge_bidi_indexable(JphEncodedCb *, c->out,
                                          c->count * sizeof(JphEncodedCb)),
            c->count, first < c->count ? first : c->count, end);
}

__unsafe static JphBlockJob *_Owned _Nullable __counted_by(count)
jph_alloc_block_jobs(const exr_allocator *a, size_t count) {
    size_t bytes;
    if (exr_mul_ovf(count, sizeof(JphBlockJob), &bytes)) return NULL;
    void *__single raw = exr_calloc(a, count, sizeof(JphBlockJob));
    return __unsafe_forge_bidi_indexable(JphBlockJob *, raw, bytes);
}

__unsafe static exr_result *_Owned _Nullable __counted_by(count)
jph_alloc_results(const exr_allocator *a, size_t count) {
    size_t bytes;
    if (exr_mul_ovf(count, sizeof(exr_result), &bytes)) return NULL;
    void *__single raw = exr_calloc(a, count, sizeof(exr_result));
    return __unsafe_forge_bidi_indexable(exr_result *, raw, bytes);
}

__unsafe static void jph_free_plain(const exr_allocator *a, void *_Owned _Nullable p) {
    exr_free(a, p);
}

__unsafe static void jph_run_prepare(int threads, JphPrepareCtx *ctx) {
    exr_parallel_for(threads, (int)ctx->groups, jph_prepare_job, ctx);
}

exr_result jph_prepare_blocks(const exr_allocator *a,
    const JphPlane *__counted_by(count) planes, size_t count,
    const uint16_t *__counted_by(count) order, const uint8_t *__counted_by(count) kmax,
    uint32_t num_decomps, int threads, JphPreparedBlocks *out) {
    size_t total = 0;
    if (out->blocks || threads < 1) return EXR_ERROR_INVALID_ARGUMENT;
    exr_result rc = jph_list_blocks(planes, count, order, kmax, num_decomps, NULL, 0,
                                    &total);
    if (rc != EXR_SUCCESS || total == 0) return rc;
    if (total > (size_t)INT32_MAX) return EXR_ERROR_LIMIT_EXCEEDED;
    JphBlockJob *_Owned _Nullable jobs = jph_alloc_block_jobs(a, total);
    JphEncodedCb *_Owned _Nullable blocks = jph_alloc_encoded_band(a, total);
    if (!jobs || !blocks) {
        jph_free_plain(a, jobs);
        jph_free_band_storage(a, blocks);
        return EXR_ERROR_OUT_OF_MEMORY;
    }
    out->cursor = 0;
    jph_free_band_storage(a, _Take(out->blocks)); /* empty: checked above */
    out->count = total;
    out->blocks = blocks;
    rc = jph_list_blocks(planes, count, order, kmax, num_decomps, jobs, total, &total);
    if (rc == EXR_SUCCESS && total != out->count) rc = EXR_ERROR_CORRUPT;
    /* About four groups per worker balance uneven blocks; each group keeps
     * one scratch buffer. */
    size_t groups = (size_t)threads * 4u;
    if (groups > total) groups = total;
    size_t per = (total + groups - 1u) / groups;
    groups = (total + per - 1u) / per;
    exr_result *_Owned _Nullable rcs = NULL;
    if (rc == EXR_SUCCESS) {
        rcs = jph_alloc_results(a, groups);
        if (!rcs) rc = EXR_ERROR_OUT_OF_MEMORY;
    }
    if (rc == EXR_SUCCESS) {
        JphPrepareCtx ctx = {a, planes, count, jobs, out->blocks, total, per, groups, rcs};
        jph_run_prepare(threads, &ctx);
        exr_result *_Nullable results = rcs;
        if (!results) rc = EXR_ERROR_OUT_OF_MEMORY;
        else
            for (size_t g = 0; g < groups && rc == EXR_SUCCESS; ++g) rc = results[g];
    }
    jph_free_plain(a, rcs);
    jph_free_plain(a, jobs);
    if (rc != EXR_SUCCESS) jph_prepared_blocks_free(a, out);
    return rc;
}

void jph_prepared_blocks_free(const exr_allocator *a, JphPreparedBlocks *_Empties blocks) {
    JphEncodedCb *list = blocks->blocks;
    if (list) {
        for (size_t i = 0; i < blocks->count; ++i)
            exr_safec_free(a, _Take(list[i].data));
    }
    jph_free_band_storage(a, _Take(blocks->blocks));
    blocks->cursor = 0;
    blocks->count = 0;
    blocks->blocks = NULL;
}
