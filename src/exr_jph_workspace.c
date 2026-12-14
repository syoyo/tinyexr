/*
 * TinyEXR HTJ2K reusable typed buffer allocation.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_workspace.h"
#include "exr_safec_helpers.h"

__unsafe static int jph_buffer_size(size_t count, size_t element, size_t *bytes) {
    return exr_mul_ovf(count, element, bytes);
}

/* Only the allocator-to-element conversion crosses the legacy boundary. */
#define JPH_BUFFER_STORAGE(type, kind) \
    __unsafe static type *_Owned _Nullable __counted_by(count) \
    jph_alloc_##kind(const exr_allocator *a, size_t count, size_t bytes) { \
        (void)count; \
        type *p = (type *)exr_malloc(a, bytes); \
        __unsafe { return __unsafe_forge_bidi_indexable(type *, p, bytes); } \
    } \
    void jph_buffer_free_##kind(const exr_allocator *a, JphBuffer_##kind *_Empties buffer) { \
        exr_safec_free(a, _Take(buffer->data)); \
        buffer->capacity = 0; \
        buffer->data = NULL; \
    }

/* Growth discards scratch contents and preserves the old allocation on failure. */
#define JPH_BUFFER_IMPL(type, kind) \
    JPH_BUFFER_STORAGE(type, kind) \
    exr_result jph_buffer_reserve_##kind(const exr_allocator *a, \
        JphBuffer_##kind *buffer, size_t count) { \
        size_t bytes; \
        if (count <= buffer->capacity) return EXR_SUCCESS; \
        if (jph_buffer_size(count, sizeof(type), &bytes)) return EXR_ERROR_CORRUPT; \
        type *_Owned _Nullable replacement = jph_alloc_##kind(a, count, bytes); \
        if (!replacement) return EXR_ERROR_OUT_OF_MEMORY; \
        exr_safec_free(a, _Take(buffer->data)); \
        buffer->capacity = count; \
        buffer->data = replacement; \
        return EXR_SUCCESS; \
    }

JPH_BUFFER_IMPL(uint8_t, u8)
JPH_BUFFER_IMPL(uint16_t, u16)
JPH_BUFFER_IMPL(uint32_t, u32)
JPH_BUFFER_IMPL(uint64_t, u64)
JPH_BUFFER_IMPL(int32_t, i32)
JPH_BUFFER_IMPL(int64_t, i64)
JPH_BUFFER_IMPL(JphPrecinctState, precinct)
JPH_BUFFER_IMPL(size_t, offset)
JPH_BUFFER_STORAGE(exr_jph_cb_record, decode_record)
JPH_BUFFER_STORAGE(exr_jph_enc_record, encode_record)
#undef JPH_BUFFER_IMPL
#undef JPH_BUFFER_STORAGE

#define JPH_BUFFER_APPEND_IMPL(type, kind, initial) \
    exr_result jph_buffer_append_##kind(const exr_allocator *a, \
        JphBuffer_##kind *buffer, size_t used, size_t needed) { \
        if (used > buffer->capacity || needed < used) return EXR_ERROR_CORRUPT; \
        if (needed <= buffer->capacity) return EXR_SUCCESS; \
        size_t capacity = buffer->capacity < initial ? initial : buffer->capacity; \
        while (capacity < needed) { \
            if (capacity > SIZE_MAX / 2u) return EXR_ERROR_CORRUPT; \
            capacity *= 2u; \
        } \
        size_t bytes; \
        if (jph_buffer_size(capacity, sizeof(type), &bytes)) return EXR_ERROR_CORRUPT; \
        type *_Owned _Nullable replacement = jph_alloc_##kind(a, capacity, bytes); \
        if (!replacement) return EXR_ERROR_OUT_OF_MEMORY; \
        if (buffer->data) memcpy(replacement, buffer->data, used * sizeof(type)); \
        exr_safec_free(a, _Take(buffer->data)); \
        buffer->capacity = capacity; \
        buffer->data = replacement; \
        return EXR_SUCCESS; \
    }
JPH_BUFFER_APPEND_IMPL(exr_jph_cb_record, decode_record, 256u)
JPH_BUFFER_APPEND_IMPL(exr_jph_enc_record, encode_record, 256u)
JPH_BUFFER_APPEND_IMPL(int32_t, i32, 65536u)
#undef JPH_BUFFER_APPEND_IMPL

/* _Take carries ownership but loses the dependent bound. Restore the
 * initialized prefix of the same allocation at the plan boundary. */
#define JPH_BUFFER_TAKE_IMPL(type, kind) \
    __unsafe type *_Owned _Nullable __counted_by(count) \
    jph_buffer_take_##kind(JphBuffer_##kind *_Empties buffer, size_t count) { \
        (void)count; \
        size_t capacity = buffer->capacity; \
        (void)capacity; \
        type *data = _Take(buffer->data); \
        buffer->capacity = 0; \
        buffer->data = NULL; \
        return __unsafe_forge_bidi_indexable(type *, data, capacity * sizeof(type)); \
    }
JPH_BUFFER_TAKE_IMPL(exr_jph_cb_record, decode_record)
JPH_BUFFER_TAKE_IMPL(exr_jph_enc_record, encode_record)
JPH_BUFFER_TAKE_IMPL(int32_t, i32)
#undef JPH_BUFFER_TAKE_IMPL

void jph_decode_workspace_free(const exr_allocator *a, JphDecodeWorkspace *_Empties ws) {
    jph_buffer_free_u16(a, &ws->scratch);
    jph_buffer_free_u32(a, &ws->v_n32);
    jph_buffer_free_u32(a, &ws->buf32);
    jph_buffer_free_i32(a, &ws->inv53_temp32);
    jph_buffer_free_i32(a, &ws->inv53_ev32);
    jph_buffer_free_i32(a, &ws->inv53_od32);
    jph_buffer_free_i64(a, &ws->inv53_ev64);
    jph_buffer_free_i64(a, &ws->inv53_od64);
    jph_buffer_free_u64(a, &ws->magsgn_bits);
    jph_buffer_free_u64(a, &ws->sigprop_bits);
    jph_buffer_free_u8(a, &ws->magsgn_dbuf);
    jph_buffer_free_u16(a, &ws->scratch64);
    jph_buffer_free_u64(a, &ws->v_n64);
    jph_buffer_free_u64(a, &ws->signmag64);
}

exr_result jph_prepare_codeblock64(const exr_allocator *a, JphDecodeWorkspace *ws,
    size_t scratch_count, size_t v_n_count, size_t sample_count) {
    exr_result rc = jph_buffer_reserve_u16(a, &ws->scratch64, scratch_count);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_buffer_reserve_u64(a, &ws->v_n64, v_n_count);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_buffer_reserve_u64(a, &ws->signmag64, sample_count);
    if (rc != EXR_SUCCESS) return rc;
    if (ws->scratch64.data)
        memset(ws->scratch64.data, 0, scratch_count * sizeof(uint16_t));
    if (ws->v_n64.data)
        memset(ws->v_n64.data, 0, v_n_count * sizeof(uint64_t));
    return EXR_SUCCESS;
}

exr_result jph_prepare_codeblock32(const exr_allocator *a, JphDecodeWorkspace *ws,
    size_t scratch_count, size_t v_n_count, size_t sample_count,
    size_t magsgn_words, size_t sigprop_words, int clear) {
    exr_result rc = jph_buffer_reserve_u16(a, &ws->scratch, scratch_count);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_buffer_reserve_u32(a, &ws->v_n32, v_n_count);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_buffer_reserve_u32(a, &ws->buf32, sample_count);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_buffer_reserve_u64(a, &ws->magsgn_bits, magsgn_words);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_buffer_reserve_u64(a, &ws->sigprop_bits, sigprop_words);
    if (rc != EXR_SUCCESS || !clear) return rc;
    if (ws->scratch.data)
        memset(ws->scratch.data, 0, scratch_count * sizeof(uint16_t));
    if (ws->v_n32.data)
        memset(ws->v_n32.data, 0, v_n_count * sizeof(uint32_t));
    if (ws->buf32.data)
        memset(ws->buf32.data, 0, sample_count * sizeof(uint32_t));
    /* The bit reader writes every word it fetches and masks partial words. */
    return EXR_SUCCESS;
}

__unsafe static JphCodeblockSeg *_Owned _Nullable __counted_by(count)
jph_alloc_codeblocks(const exr_allocator *a, size_t count, size_t bytes) {
    (void)count;
    JphCodeblockSeg *items = (JphCodeblockSeg *)exr_malloc(a, bytes);
    __unsafe { return __unsafe_forge_bidi_indexable(JphCodeblockSeg *, items, bytes); }
}

__unsafe static void jph_free_codeblocks(const exr_allocator *a,
                                        JphCodeblockSeg *_Owned _Nullable items) {
    exr_free(a, items);
}

void jph_codeblock_list_free(const exr_allocator *a, JphCodeblockList *_Empties list) {
    jph_free_codeblocks(a, _Take(list->items));
    list->cap = 0;
    list->items = NULL;
    list->count = 0;
}

static exr_result jph_codeblock_list_grow(const exr_allocator *a,
    JphCodeblockList *list, size_t capacity) {
    size_t bytes;
    if (jph_buffer_size(capacity, sizeof(JphCodeblockSeg), &bytes))
        return EXR_ERROR_CORRUPT;
    JphCodeblockSeg *_Owned _Nullable items =
        jph_alloc_codeblocks(a, capacity, bytes);
    if (!items) return EXR_ERROR_OUT_OF_MEMORY;
    JphCodeblockSeg *old = list->items;
    if (old) {
        for (size_t i = 0; i < list->count; ++i) items[i] = old[i];
    }
    jph_free_codeblocks(a, _Take(list->items));
    list->cap = capacity;
    list->items = items;
    return EXR_SUCCESS;
}

exr_result jph_codeblock_list_append(const exr_allocator *a,
    JphCodeblockList *list, JphCodeblockSeg seg) {
    if (list->count >= list->cap) {
        size_t capacity = 16;
        if (list->cap && jph_buffer_size(list->cap, 2u, &capacity))
            return EXR_ERROR_CORRUPT;
        exr_result rc = jph_codeblock_list_grow(a, list, capacity);
        if (rc != EXR_SUCCESS) return rc;
    }
    JphCodeblockSeg *items = list->items;
    if (!items) return EXR_ERROR_CORRUPT;
    items[list->count++] = seg;
    return EXR_SUCCESS;
}

__unsafe static JphPlane *_Owned _Nullable __counted_by(count)
jph_alloc_planes(const exr_allocator *a, size_t count, size_t bytes) {
    (void)bytes;
    JphPlane *p = (JphPlane *)exr_calloc(a, count, sizeof(JphPlane));
    __unsafe { return __unsafe_forge_bidi_indexable(JphPlane *, p, bytes); }
}

/* The nested buffers have already been released by jph_planes_free. */
__unsafe static void jph_free_plane_storage(const exr_allocator *a,
                                            JphPlane *_Owned _Nullable data) {
    exr_free(a, data);
}

void jph_planes_free(const exr_allocator *a, JphPlanes *_Empties planes) {
    JphPlane *data = planes->data;
    if (data) {
        for (size_t i = 0; i < planes->count; ++i) {
            jph_buffer_free_i32(a, &data[i].d32);
            jph_buffer_free_i64(a, &data[i].d64);
        }
    }
    jph_free_plane_storage(a, _Take(planes->data));
    planes->count = 0;
    planes->data = NULL;
}

exr_result jph_planes_reserve(const exr_allocator *a, JphPlanes *planes, size_t count) {
    if (count == 0) return EXR_ERROR_INVALID_ARGUMENT;
    if (count == planes->count) return EXR_SUCCESS;
    size_t bytes;
    if (jph_buffer_size(count, sizeof(JphPlane), &bytes)) return EXR_ERROR_CORRUPT;
    JphPlane *_Owned _Nullable data = jph_alloc_planes(a, count, bytes);
    if (!data) return EXR_ERROR_OUT_OF_MEMORY;
    jph_planes_free(a, planes);
    planes->count = count;
    planes->data = data;
    return EXR_SUCCESS;
}

exr_result jph_plane_prepare(const exr_allocator *a, JphPlane *plane, JphSize size, int use_i32) {
    return jph_plane_prepare_ex(a, plane, size, use_i32, 1);
}

exr_result jph_plane_prepare_ex(const exr_allocator *a, JphPlane *plane, JphSize size,
                                int use_i32, int zero) {
    size_t count;
    if (jph_buffer_size(size.w, size.h, &count)) return EXR_ERROR_CORRUPT;
    if (count == 0) count = 1;
    /* Empty packets leave zero coefficients in place. Clear pixels from any
     * previous inverse wavelet transform before decoding a new block. */
    if (use_i32) {
        exr_result rc = jph_buffer_reserve_i32(a, &plane->d32, count);
        if (rc != EXR_SUCCESS) return rc;
        jph_buffer_free_i64(a, &plane->d64);
        int32_t *data = plane->d32.data;
        if (!data) return EXR_ERROR_OUT_OF_MEMORY;
        if (zero) memset(data, 0, count * sizeof(*data));
    } else {
        exr_result rc = jph_buffer_reserve_i64(a, &plane->d64, count);
        if (rc != EXR_SUCCESS) return rc;
        jph_buffer_free_i32(a, &plane->d32);
        int64_t *data = plane->d64.data;
        if (!data) return EXR_ERROR_OUT_OF_MEMORY;
        if (zero) memset(data, 0, count * sizeof(*data));
    }
    plane->w = size.w;
    plane->h = size.h;
    return EXR_SUCCESS;
}
