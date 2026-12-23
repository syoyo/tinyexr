/*
 * tir - public plain-C API forwarders.
 *
 * The public entry points hand out and accept opaque sampler pointers and
 * untyped row buffers, which strict Safe C rejects; this file keeps those
 * conversions at the boundary and forwards to the checked cores.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdlib.h>

#include "tir_internal.h"
#include "tir_contracts.h"

/* The default allocator's vtable: plain C so the (legacy, unannotated)
 * tir_allocator function-pointer types need no ownership contract. */
static void *tir__malloc_shim(void *user, size_t size) {
    (void)user;
    return malloc(size);
}
static void tir__free_shim(void *user, void *ptr) {
    (void)user;
    free(ptr);
}

const tir_allocator *tir__default_allocator(void) {
    static const tir_allocator a = {NULL, tir__malloc_shim, tir__free_shim};
    return &a;
}

tir_result tir_sampler_create(const tir_allocator *a, int src_w, int src_h,
                              int dst_w, int dst_h, int channels,
                              tir_pixel_type src_type, tir_pixel_type dst_type,
                              const tir_options *opt, tir_sampler *_Nullable *__single out) {
    tir_sampler_out o;
    tir_result rc;

    if (out) *out = NULL;
    if (!out) return TIR_ERROR_INVALID_ARGUMENT;
    o.p = NULL;
    rc = tir__sampler_create(a, src_w, src_h, dst_w, dst_h, channels, src_type,
                             dst_type, opt, &o);
    if (rc == TIR_SUCCESS) *out = o.p;
    return rc;
}

static void axis_free_plain(const tir_allocator *a, tir__axis *ax) {
    tir__free_i32(a, ax->start);
    tir__free_i32(a, ax->count);
    tir__free_f32(a, ax->w);
    tir__free_i32(a, ax->exc_idx);
    tir__free_f32(a, ax->exc_w);
    tir__free_i32(a, ax->ar_start);
    tir__free_i32(a, ax->ar_count);
}

void tir_sampler_destroy(tir_sampler *s) {
    const tir_allocator *a;
    if (!s) return;
    a = &s->alloc;
    axis_free_plain(a, &s->fx);
    axis_free_plain(a, &s->fy);
    tir__free_f32(a, s->ring);
    tir__free_f32(a, s->ring_mn);
    tir__free_f32(a, s->ring_mx);
    tir__free_i32(a, s->ring_srcy);
    tir__free_f32(a, s->decode_row);
    tir__free_f32(a, s->staging);
    tir__free_f32(a, s->stage_mn);
    tir__free_f32(a, s->stage_mx);
    tir__free_f32(a, s->vstaging);
    tir__free_f32(a, s->vs_mn);
    tir__free_f32(a, s->vs_mx);
    tir__free_f32(a, s->stage_tmp);
    tir__free_f32(a, s->repwin);
    tir__free_sampler(a, s);
}

static size_t row_bytes_in(const tir_sampler *s) {
    return (size_t)s->sw * (size_t)s->ch * tir__pixel_size(s->st);
}

static size_t row_bytes_out(const tir_sampler *s) {
    return (size_t)s->dw * (size_t)s->ch * tir__pixel_size(s->dt);
}

tir_result tir_sampler_reset(tir_sampler *s) {
    if (!s) return TIR_ERROR_INVALID_ARGUMENT;
    tir__reset(s);
    return TIR_SUCCESS;
}

tir_result tir_sampler_push_row(tir_sampler *s, int src_y,
                                const void *src_row) {
    size_t nbytes = 0;
    if (s && src_row) nbytes = row_bytes_in(s);
    return tir__push_row(s, src_y, (const uint8_t *)(const void *)src_row,
                         nbytes);
}

tir_result tir_sampler_pull_row(tir_sampler *s, int *out_dst_y,
                                void *dst_row) {
    size_t nbytes = 0;
    if (s && dst_row) nbytes = row_bytes_out(s);
    return tir__pull_row(s, out_dst_y, (uint8_t *)dst_row, nbytes);
}

tir_result tir_sampler_run(tir_sampler *s, const void *_Nullable src,
                           size_t src_row_stride_bytes,
                           void *_Nullable dst, size_t dst_row_stride_bytes) {
    size_t srow, drow, stotal, dtotal;
    if (!s || !src || !dst) return TIR_ERROR_INVALID_ARGUMENT;
    srow = row_bytes_in(s);
    drow = row_bytes_out(s);
    if (src_row_stride_bytes == 0) src_row_stride_bytes = srow;
    if (dst_row_stride_bytes == 0) dst_row_stride_bytes = drow;
    if (!tir__mul_ok((size_t)(s->sh - 1), src_row_stride_bytes, &stotal) ||
        !tir__add_ok(stotal, srow, &stotal) ||
        !tir__mul_ok((size_t)(s->dh - 1), dst_row_stride_bytes, &dtotal) ||
        !tir__add_ok(dtotal, drow, &dtotal))
        return TIR_ERROR_TOO_LARGE;
#if defined(TIR_ENABLE_THREADS)
    if (s->opt.num_threads > 1)
        return tir__run_threads(s, (const uint8_t *)src, stotal,
                                src_row_stride_bytes, (uint8_t *)dst, dtotal,
                                dst_row_stride_bytes, s->opt.num_threads);
#endif
    return tir__run_range(s, (const uint8_t *)src, stotal,
                          src_row_stride_bytes, (uint8_t *)dst, dtotal,
                          dst_row_stride_bytes, 0, s->dh);
}

tir_result tir_resize(const tir_allocator *a, const tir_image_view *src,
                      const tir_image_view *dst, const tir_options *opt) {
    tir_sampler_out o;
    tir_sampler *s;
    tir_result rc;
    if (!src || !dst || !src->data || !dst->data)
        return TIR_ERROR_INVALID_ARGUMENT;
    if (src->channels != dst->channels) return TIR_ERROR_INVALID_ARGUMENT;
    o.p = NULL;
    rc = tir__sampler_create(a, src->width, src->height, dst->width,
                             dst->height, src->channels, src->type, dst->type,
                             opt, &o);
    if (!TIR_OK(rc)) return rc;
    s = o.p;
    if (!s) return TIR_ERROR_OUT_OF_MEMORY;
    rc = tir_sampler_run(s, src->data, src->row_stride_bytes, dst->data,
                         dst->row_stride_bytes);
    tir_sampler_destroy(s);
    return rc;
}
