/*
 * TinyEXR - reader entry points whose signatures take `T **` (plain C).
 *
 * Safe C (-fsafe-c) rejects every `T **` parameter, so the public openers
 * that hand back an exr_reader through `exr_reader **` and the raw-chunk
 * accessor that returns `const uint8_t **` live here, outside the strict
 * ratchet. exr_reader_block_raw forwards to exr_reader_block_raw_range in
 * exr_reader.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_internal.h"

/* Plain C: a process-wide mutable object, guarded by its jph_lock. */
static exr_context exr_jph_shared;

exr_context *exr_jph_shared_cache(void) { return &exr_jph_shared; }

exr_result exr_reader_open_memory_ctx(exr_context *context, const void *data,
                                      size_t size, const exr_allocator *alloc,
                                      exr_reader **out) {
    exr_reader *r;
    if (!data || !out) return EXR_ERROR_INVALID_ARGUMENT;
    *out = NULL;
    if (!alloc) alloc = exr_default_allocator();
    if (!exr_allocator_valid(alloc)) return EXR_ERROR_INVALID_ARGUMENT;
    {
        uint64_t lim = exr_context_max_file_bytes(context);
        if (lim && (uint64_t)size > lim) return EXR_ERROR_LIMIT_EXCEEDED;
    }
    r = (exr_reader *)exr_calloc(alloc, 1, sizeof(*r));
    if (!r) return EXR_ERROR_OUT_OF_MEMORY;
    r->alloc = *alloc;
    r->context = context;
    r->codec_context.alloc = r->alloc;
    r->codec_cache = &r->codec_context;
    r->codec_context.reader_owned = 1;
    r->kind = EXR_SRC_MEMORY;
    r->mem = (const uint8_t *)data;
    r->mem_size = size;
    r->file_size = (uint64_t)size;
    r->free_mem = 0;
    *out = r;
    return EXR_SUCCESS;
}

exr_result exr_reader_open_memory(const void *data, size_t size,
                                  const exr_allocator *alloc, exr_reader **out) {
    return exr_reader_open_memory_ctx(NULL, data, size, alloc, out);
}

exr_result exr_reader_open_source_ctx(exr_context *context,
                                      const exr_data_source *src,
                                      const exr_allocator *alloc,
                                      exr_reader **out) {
    exr_reader *r;
    if (!src || !src->read || !out) return EXR_ERROR_INVALID_ARGUMENT;
    *out = NULL;
    if (!alloc) alloc = exr_default_allocator();
    if (!exr_allocator_valid(alloc)) return EXR_ERROR_INVALID_ARGUMENT;

    if (src->total_size == 0) return EXR_ERROR_UNSUPPORTED;
    {
        uint64_t lim = exr_context_max_file_bytes(context);
        if (lim && src->total_size > lim) return EXR_ERROR_LIMIT_EXCEEDED;
    }
    r = (exr_reader *)exr_calloc(alloc, 1, sizeof(*r));
    if (!r) return EXR_ERROR_OUT_OF_MEMORY;
    r->alloc = *alloc;
    r->context = context;
    r->codec_context.alloc = r->alloc;
    r->codec_cache = &r->codec_context;
    r->codec_context.reader_owned = 1;
    r->kind = EXR_SRC_CALLBACK;
    r->src = *src;
    r->file_size = src->total_size;
    *out = r;
    return EXR_SUCCESS;
}

exr_result exr_reader_open_source(const exr_data_source *src,
                                  const exr_allocator *alloc, exr_reader **out) {
    return exr_reader_open_source_ctx(NULL, src, alloc, out);
}

exr_result exr_reader_block_raw(exr_reader *r, int32_t part, uint32_t idx,
                                exr_block_info *out_bi, const uint8_t **out_cdata,
                                size_t *out_csize, exr_codec_ctx *out_ctx) {
    exr_input_range range = {0};
    exr_result rc;
    if (!out_cdata || !out_ctx) return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_reader_block_raw_range(r, part, idx, out_bi, &range, out_csize,
                                    out_ctx);
    if (rc == EXR_SUCCESS) *out_cdata = range.data;
    return rc;
}
