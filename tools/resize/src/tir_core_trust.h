/*
 * tir - audited arena carving for the sampler (tir_core.c).
 *
 * A sampler is one allocation: the struct itself, then both coefficient
 * tables, the ring buffers and every scratch row, laid out in whole bytes by
 * axis_layout / arena_push. Turning those offsets into typed pointers is a
 * retyping of positions inside the allocation, which Safe C cannot express,
 * so it happens here: the allocation is the counted byte span the allocator
 * returned, and every pointer handed out starts inside it.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TIR_CORE_TRUST_H_
#define TIR_CORE_TRUST_H_

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../../../src/safec.h"
#include "tir_contracts.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* Byte offsets of one axis' seven tables inside the arena (see axis_layout). */
typedef struct tir__axis_offs {
    size_t start, count, w, exc_idx, exc_w, ar_start, ar_count;
} tir__axis_offs;

/* Byte offsets of everything the checked layout code placed after the axis
 * tables, plus the flags that decide which scratch rows exist. */
typedef struct tir__arena_map {
    size_t ring, mn, mx, srcy, dec, stg, smn, smx, vstg, vmn, vmx, stmp, rep;
    tir__axis_offs fx, fy;
    int fx_exc, fy_exc, do_ar, v_first, nrep;
} tir__arena_map;

/* Zero a caller-provided option block (fields are written in after). */
__unsafe static inline void tir_core_options_zero(tir_options *opt) {
    memset(opt, 0, sizeof(*opt));
}

/* Carry the raw normal-length output pointer to its resolved slot. The
 * sampler is a _View, so the field is written through the arena memory it
 * was bound in, before any checked code uses it. */
__unsafe static inline void tir_core_set_nlen(void *mem, float *_Nullable p) {
    tir_sampler *s = (tir_sampler *)mem;
    s->nlen_out = p;
}
/* The legacy options struct's raw output pointer. */
__unsafe static inline float *_Nullable tir_core_nlen_opt(const tir_options *o) {
    return o->normal_length_out;
}

/* Install the kernel table into the sampler's arena slot (a _View field
 * write, so it goes through the arena memory). */
__unsafe static inline void tir_core_set_kernels(void *mem, int deterministic) {
    tir_sampler *s = (tir_sampler *)mem;
    if (deterministic) {
        tir__kernels_set_scalar(&s->k);
    } else {
        tir__kernels_init();
        s->k = tir__k;
    }
}

/* Allocator indirection: the legacy tir_allocator fields carry no ownership
 * contract, so the vtable calls are made here. */
__unsafe static inline void *tir_core_alloc(const tir_allocator *a, size_t n) {
    return a->alloc(a->user, n);
}
__unsafe static inline void tir_core_free_sampler(tir_sampler *s) {
    s->alloc.free(s->alloc.user, s);
}

/* Bind every pointer of a freshly allocated, zeroed arena. Runs before the
 * checked code fills in the scalar fields. */
__unsafe static inline tir_sampler *_Nullable
tir_core_bind_sampler(void *mem, size_t n, const tir__arena_map *m) {
    char *__bidi_indexable base;
    tir_sampler *s;
    (void)n; /* bound only under Safe C */
    if (!mem) return NULL;
    base = __unsafe_forge_bidi_indexable(char *, mem, n);
    s = __unsafe_forge_single(tir_sampler *, base);
    memset(s, 0, sizeof(*s));

    s->fx.start = __unsafe_forge_single(int32_t *, base + m->fx.start);
    s->fx.count = __unsafe_forge_single(int32_t *, base + m->fx.count);
    s->fx.w = __unsafe_forge_single(float *, base + m->fx.w);
    s->fx.exc_idx =
        m->fx_exc ? __unsafe_forge_single(int32_t *, base + m->fx.exc_idx)
                  : NULL;
    s->fx.exc_w =
        m->fx_exc ? __unsafe_forge_single(float *, base + m->fx.exc_w) : NULL;
    s->fx.ar_start =
        __unsafe_forge_single(int32_t *, base + m->fx.ar_start);
    s->fx.ar_count =
        __unsafe_forge_single(int32_t *, base + m->fx.ar_count);

    s->fy.start = __unsafe_forge_single(int32_t *, base + m->fy.start);
    s->fy.count = __unsafe_forge_single(int32_t *, base + m->fy.count);
    s->fy.w = __unsafe_forge_single(float *, base + m->fy.w);
    s->fy.exc_idx =
        m->fy_exc ? __unsafe_forge_single(int32_t *, base + m->fy.exc_idx)
                  : NULL;
    s->fy.exc_w =
        m->fy_exc ? __unsafe_forge_single(float *, base + m->fy.exc_w) : NULL;
    s->fy.ar_start =
        __unsafe_forge_single(int32_t *, base + m->fy.ar_start);
    s->fy.ar_count =
        __unsafe_forge_single(int32_t *, base + m->fy.ar_count);

    s->ring = __unsafe_forge_single(float *, base + m->ring);
    s->ring_mn = (m->do_ar && !m->v_first)
                     ? __unsafe_forge_single(float *, base + m->mn)
                     : NULL;
    s->ring_mx = (m->do_ar && !m->v_first)
                     ? __unsafe_forge_single(float *, base + m->mx)
                     : NULL;
    s->ring_srcy = __unsafe_forge_single(int32_t *, base + m->srcy);
    s->decode_row = __unsafe_forge_single(float *, base + m->dec);
    s->staging = __unsafe_forge_single(float *, base + m->stg);
    s->stage_mn =
        m->do_ar ? __unsafe_forge_single(float *, base + m->smn) : NULL;
    s->stage_mx =
        m->do_ar ? __unsafe_forge_single(float *, base + m->smx) : NULL;
    s->vstaging =
        m->v_first ? __unsafe_forge_single(float *, base + m->vstg) : NULL;
    s->vs_mn = (m->v_first && m->do_ar)
                   ? __unsafe_forge_single(float *, base + m->vmn)
                   : NULL;
    s->vs_mx = (m->v_first && m->do_ar)
                   ? __unsafe_forge_single(float *, base + m->vmx)
                   : NULL;
    s->stage_tmp = (m->v_first && m->do_ar)
                       ? __unsafe_forge_single(float *, base + m->stmp)
                       : NULL;
    s->repwin = m->nrep ? __unsafe_forge_single(float *, base + m->rep) : NULL;
    return s;
}

/* A scratch row of the arena that the axis fillers scribble on. */
__unsafe static inline double *tir_core_arena_f64(void *mem, size_t n,
                                                  size_t off) {
    (void)n; /* bound only under Safe C */
    char *base = __unsafe_forge_bidi_indexable(char *, mem, n);
    return __unsafe_forge_single(double *, base + off);
}

/* Reset the sampler through its arena memory (a _View's fields are written
 * only inside the trust helpers). */
__unsafe static inline void tir_core_reset(void *mem) {
    tir_sampler *s = (tir_sampler *)mem;
    tir__reset(s);
}

/* Fill both axis tables: the sampler's axis pointers and the scratch pointer
 * all come from the same arena, so the calls stay together here. */
__unsafe static inline void tir_core_fill_axes(void *mem, size_t total, size_t off_scratch,
                                               const tir__axis_params *px,
                                               const tir__axis_dims *dx,
                                               const tir__axis_params *py,
                                               const tir__axis_dims *dy) {
    tir_sampler *s = (tir_sampler *)mem;
    double *sc = tir_core_arena_f64(mem, total, off_scratch);
    tir__axis_fill(px, dx, &s->fx, sc);
    tir__axis_fill(py, dy, &s->fy, sc);
}


/* Row `off` of a caller-owned image buffer; `size` is the row's length. The
 * returned span covers that row (the caller's rows may be strided). */
__unsafe static inline void *tir_core_row_at(void *p, size_t off,
                                             size_t size) {
    (void)size; /* bound only under Safe C */
    char *base = __unsafe_forge_bidi_indexable(char *, p, off + size);
    return __unsafe_forge_single(void *, base + off);
}
__unsafe static inline const void *tir_core_row_at_c(const void *p, size_t off,
                                                     size_t size) {
    (void)size; /* bound only under Safe C */
    const char *base =
        __unsafe_forge_bidi_indexable(const char *, p, off + size);
    return __unsafe_forge_single(const void *, base + off);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TIR_CORE_TRUST_H_ */
