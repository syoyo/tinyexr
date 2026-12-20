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

#include "exr_reader_decls.h"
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

exr_reader *exr_reader_open_memory_core(const void *data, size_t size,
                                        const exr_allocator *alloc,
                                        exr_result *status) {
    exr_reader *r = NULL;
    exr_result rc = exr_reader_open_memory(data, size, alloc, &r);
    if (status) *status = rc;
    return rc == EXR_SUCCESS ? r : NULL;
}

exr_reader *exr_reader_open_source_core(const exr_data_source *src,
                                        const exr_allocator *alloc,
                                        exr_result *status) {
    exr_reader *r = NULL;
    exr_result rc = exr_reader_open_source(src, alloc, &r);
    if (status) *status = rc;
    return rc == EXR_SUCCESS ? r : NULL;
}

exr_reader *exr_reader_open_memory_ctx_core(exr_context *context,
                                            const void *data, size_t size,
                                            const exr_allocator *alloc,
                                            exr_result *status) {
    exr_reader *r = NULL;
    exr_result rc = exr_reader_open_memory_ctx(context, data, size, alloc, &r);
    if (status) *status = rc;
    return rc == EXR_SUCCESS ? r : NULL;
}

/* Safe C type-identity tokens for the annotated core declarations in
 * exr_reader_decls.h: safecc-compiled definitions emit these 1-byte
 * weak objects themselves, but this plain TU must provide them for
 * the checked callers (stdio/spectral/core) to link. The hashes are
 * the Safe C type hashes of the current declarations; if a signature
 * changes, update or the link will say so. */
__attribute__((weak)) char exr_sc_shim_open_source_core
    __asm__("__safec_type_differs_or_defined_without_safe_c.exr_reader_open_source_core.CA04C906BD60D1E9");
__attribute__((weak)) char exr_sc_shim_open_memory_core
    __asm__("__safec_type_differs_or_defined_without_safe_c.exr_reader_open_memory_core.569DE4441042A1EE");
__attribute__((weak)) char exr_sc_shim_open_memory_ctx_core
    __asm__("__safec_type_differs_or_defined_without_safe_c.exr_reader_open_memory_ctx_core.1C56BFFEA02A6821");
__attribute__((weak)) char exr_sc_shim_parse_one_header
    __asm__("__safec_type_differs_or_defined_without_safe_c.exr_sc_parse_one_header.909C14E2EA9D8331");
__attribute__((weak)) char exr_sc_shim_interpret_header
    __asm__("__safec_type_differs_or_defined_without_safe_c.exr_sc_interpret_header.2057C04DA8D59CF9");
__attribute__((weak)) char exr_sc_shim_part_chunk_count
    __asm__("__safec_type_differs_or_defined_without_safe_c.exr_sc_part_chunk_count.ED0CDD067B3F99DE");
__attribute__((weak)) char exr_sc_shim_read_scanline_part
    __asm__("__safec_type_differs_or_defined_without_safe_c.exr_sc_read_scanline_part.7BF08C2F18A49392");
__attribute__((weak)) char exr_sc_shim_read_tiled_part
    __asm__("__safec_type_differs_or_defined_without_safe_c.exr_sc_read_tiled_part.7BF08C2F18A49392");
__attribute__((weak)) char exr_sc_shim_read_deep_scanline_part
    __asm__("__safec_type_differs_or_defined_without_safe_c.exr_sc_read_deep_scanline_part.7BF08C2F18A49392");
__attribute__((weak)) char exr_sc_shim_read_deep_tiled_part
    __asm__("__safec_type_differs_or_defined_without_safe_c.exr_sc_read_deep_tiled_part.7BF08C2F18A49392");
__attribute__((weak)) char exr_sc_shim_deep_decode_counts
    __asm__("__safec_type_differs_or_defined_without_safe_c.exr_sc_deep_decode_counts.9EBFDA2554CD1896");
__attribute__((weak)) char exr_sc_shim_deep_decode_samples
    __asm__("__safec_type_differs_or_defined_without_safe_c.exr_sc_deep_decode_samples.FC7A57525B580E27");
