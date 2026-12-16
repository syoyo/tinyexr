/*
 * tir - audited Safe C views of the legacy structs.
 *
 * tir.h and tir_internal.h are `safe_c legacy`: their pointer fields
 * carry no bounds. These helpers attach the documented element counts
 * in one place (a tir__axis w table holds d*padded floats, a sampler
 * ring holds ring_cap*ring_stride floats, ...), so checked translation
 * units index them with bounds. None keeps a pointer. Include after
 * tir_internal.h.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TIR_SAFEC_H_
#define TIR_SAFEC_H_

#include "../../../src/safec.h"
#include <stdlib.h>
#include "tir_internal.h"
#include "tir_contracts.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* ---- counted spans over legacy buffers ------------------------------------ */

/* n typed elements of a legacy buffer known to hold n of them. */
static inline float *__counted_by(n)
tir_sc_f32_span(void *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, base, n * sizeof(float)); }
}
static inline const float *__counted_by(n)
tir_sc_f32_cspan(const void *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const float *, base, n * sizeof(float)); }
}
static inline int32_t *__counted_by(n)
tir_sc_i32_span(int32_t *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, base, n * sizeof(int32_t)); }
}
static inline const int32_t *__counted_by(n)
tir_sc_i32_cspan(const int32_t *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const int32_t *, base, n * sizeof(int32_t)); }
}
static inline uint8_t *__counted_by(n)
tir_sc_u8_span(void *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, base, n); }
}
static inline const uint8_t *__counted_by(n)
tir_sc_u8_cspan(const void *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, base, n); }
}
static inline uint16_t *__counted_by(n)
tir_sc_u16_span(void *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint16_t *, base, n * sizeof(uint16_t)); }
}
static inline const uint16_t *__counted_by(n)
tir_sc_u16_cspan(const void *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint16_t *, base, n * sizeof(uint16_t)); }
}
static inline double *__counted_by(n)
tir_sc_f64_span(double *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(double *, base, n * sizeof(double)); }
}

/* ---- axis tables (legacy tir__axis fields) --------------------------------- */

static inline int32_t *__counted_by(n)
tir_sc_axis_start(const tir__axis *ax, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, ax->start, n * sizeof(int32_t)); }
}
static inline int32_t *__counted_by(n)
tir_sc_axis_count(const tir__axis *ax, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, ax->count, n * sizeof(int32_t)); }
}
static inline float *__counted_by(n)
tir_sc_axis_w(const tir__axis *ax, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, ax->w, n * sizeof(float)); }
}
static inline int32_t *__counted_by(n)
tir_sc_axis_exc_idx(const tir__axis *ax, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, ax->exc_idx, n * sizeof(int32_t)); }
}
static inline float *__counted_by(n)
tir_sc_axis_exc_w(const tir__axis *ax, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, ax->exc_w, n * sizeof(float)); }
}
static inline int32_t *__counted_by(n)
tir_sc_axis_ar_start(const tir__axis *ax, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, ax->ar_start, n * sizeof(int32_t)); }
}
static inline int32_t *__counted_by(n)
tir_sc_axis_ar_count(const tir__axis *ax, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, ax->ar_count, n * sizeof(int32_t)); }
}

/* ---- sampler row buffers (legacy tir_sampler fields) ----------------------- */
/* The caller passes the element count the arena layout gave that buffer
 * (tir_core.c's axis_layout / arena_push). NULL buffers stay NULL. */

static inline float *__counted_by(n)
tir_sc_ring(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, s->ring, n * sizeof(float)); }
}
static inline float *__counted_by(n)
tir_sc_ring_mn(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, s->ring_mn, n * sizeof(float)); }
}
static inline float *__counted_by(n)
tir_sc_ring_mx(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, s->ring_mx, n * sizeof(float)); }
}
static inline int32_t *__counted_by(n)
tir_sc_srcy(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
    return __unsafe_forge_bidi_indexable(int32_t *, s->ring_srcy,
                                         n * sizeof(int32_t));
    }
}
static inline float *__counted_by(n)
tir_sc_decode_row(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
    return __unsafe_forge_bidi_indexable(float *, s->decode_row,
                                         n * sizeof(float));
    }
}
static inline float *__counted_by(n)
tir_sc_vstaging(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
    return __unsafe_forge_bidi_indexable(float *, s->vstaging,
                                         n * sizeof(float));
    }
}
static inline float *__counted_by(n)
tir_sc_staging(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, s->staging, n * sizeof(float)); }
}
static inline float *__counted_by(n)
tir_sc_stage_mn(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
    return __unsafe_forge_bidi_indexable(float *, s->stage_mn,
                                         n * sizeof(float));
    }
}
static inline float *__counted_by(n)
tir_sc_stage_mx(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
    return __unsafe_forge_bidi_indexable(float *, s->stage_mx,
                                         n * sizeof(float));
    }
}
static inline float *__counted_by(n)
tir_sc_stage_tmp(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
    return __unsafe_forge_bidi_indexable(float *, s->stage_tmp,
                                         n * sizeof(float));
    }
}
static inline float *__counted_by(n)
tir_sc_vs_mn(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, s->vs_mn, n * sizeof(float)); }
}
static inline float *__counted_by(n)
tir_sc_vs_mx(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, s->vs_mx, n * sizeof(float)); }
}
static inline float *__counted_by(n)
tir_sc_repwin(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, s->repwin, n * sizeof(float)); }
}
static inline float *__counted_by(n)
tir_sc_nlen_out(tir_sampler *s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
    return __unsafe_forge_bidi_indexable(float *, s->nlen_out,
                                         n * sizeof(float));
    }
}

/* Optional scratch buffers: present or absent, decided at create time. */
static inline int tir_sc_has_vstaging(const tir_sampler *s) {
    return s->vstaging != NULL;
}
static inline int tir_sc_has_ring_mn(const tir_sampler *s) {
    return s->ring_mn != NULL;
}
static inline int tir_sc_has_vs_mn(const tir_sampler *s) {
    return s->vs_mn != NULL;
}
static inline int tir_sc_has_nlen_out(const tir_sampler *s) {
    return s->nlen_out != NULL;
}

/* ---- image views (legacy tir_image_view fields) ----------------------------- */

__unsafe static inline void *_Nullable tir_sc_view_data(const tir_image_view *v) {
    return __unsafe_forge_single(void *, v->data);
}

/* ---- build scratch ---------------------------------------------------------- */

static inline double *_Owned _Nullable __counted_by(n)
tir_sc_f64_alloc(size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(double *, malloc(n * sizeof(double)), n * sizeof(double)); }
}
static inline void tir_sc_free_f64(double *_Owned _Nullable p) {
    free(p);
}
__unsafe static inline double *__counted_by(n)
tir_sc_f64_span_at(double *base, size_t off, size_t n) {
    (void)n; /* bound only under Safe C */
    char *b = __unsafe_forge_bidi_indexable(char *, base, (off + n) * sizeof(double));
    __unsafe { return __unsafe_forge_bidi_indexable(double *, b + off * sizeof(double), n * sizeof(double)); }
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TIR_SAFEC_H_ */
