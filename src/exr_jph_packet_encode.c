/*
 * TinyEXR HTJ2K packet encode traversal and owned code-block bodies.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_packet_encode.h"
#include "exr_safec_helpers.h"

typedef struct {
    size_t size;
    uint8_t *_Owned _Nullable __counted_by_or_null(size) data;
    uint32_t lengths[2];
} JphEncodedCb;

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

static exr_result jph_encode_packet_band(const exr_allocator *a, const JphPlane *plane,
    JphBandGeom geometry, uint32_t col, uint32_t row, uint32_t kmax,
    JphGpuEncOutputs *_Nullable gpu, JphEncodedBand *band,
    JphBuffer_u32 *inclusion, JphBuffer_u32 *msbs, int *has_body) {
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
    uint32_t res, uint32_t num_decomps, uint32_t kmax, JphGpuEncOutputs *_Nullable gpu) {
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
                                    &bands[b], &inclusion, &msbs, &has_body);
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
