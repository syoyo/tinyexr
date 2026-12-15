/*
 * TinyEXR - deep pass-2 parallel job trust helpers.
 *
 * The job callbacks cast the void* context and the field accessors
 * forge the _Unchecked ctx borrows back to plain pointers; the per-chunk
 * workers (deep_p2_one/deep_t2_one in exr_deep.c) are checked.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_DEEP_TRUST_H
#define EXR_DEEP_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef struct {
    exr_reader *_Unchecked r;
    const exr_header *_Unchecked h;
    const uint64_t *_Unchecked offsets; /* p->offsets */
    const uint64_t *_Unchecked starts;  /* per-chunk sample start index */
    const uint64_t *_Unchecked totals;  /* per-chunk sample count */
    exr_part *_Unchecked out;
    exr_result *_Unchecked rcs;
    size_t sample_size, nchunks;
    int is_multipart, nch;
} deep_p2_ctx;

typedef struct {
    exr_reader *_Unchecked r;
    const exr_header *_Unchecked h;
    const uint64_t *_Unchecked offsets;     /* p->offsets */
    const uint64_t *_Unchecked prefix;      /* global per-pixel sample offset */
    exr_part *_Unchecked out;
    exr_result *_Unchecked rcs;
    size_t sample_size, nchunks, npix;
    int is_multipart, nch, width, height, tx, ty, nxt;
} deep_t2_ctx;

void deep_p2_one(deep_p2_ctx *c, uint32_t ci);
void deep_t2_one(deep_t2_ctx *c, uint32_t idx);

__unsafe static inline exr_reader *dp_p2_reader(const deep_p2_ctx *c) {
    return __unsafe_forge_single(exr_reader *, c->r);
}

__unsafe static inline const exr_header *dp_p2_header(const deep_p2_ctx *c) {
    return __unsafe_forge_single(const exr_header *, c->h);
}

__unsafe static inline exr_part *dp_p2_out(const deep_p2_ctx *c) {
    return __unsafe_forge_single(exr_part *, c->out);
}

__unsafe static inline exr_reader *dp_t2_reader(const deep_t2_ctx *c) {
    return __unsafe_forge_single(exr_reader *, c->r);
}

__unsafe static inline const exr_header *dp_t2_header(const deep_t2_ctx *c) {
    return __unsafe_forge_single(const exr_header *, c->h);
}

__unsafe static inline exr_part *dp_t2_out(const deep_t2_ctx *c) {
    return __unsafe_forge_single(exr_part *, c->out);
}

__unsafe static inline void deep_p2_job(void *vc, int job) {
    deep_p2_ctx *c = (deep_p2_ctx *)vc;
    deep_p2_one(c, (uint32_t)job + 1u); /* chunk 0 done serially first */
}

__unsafe static inline void deep_p2_parallel(deep_p2_ctx *c, int threads, int n) {
    exr_parallel_for(threads, n, deep_p2_job, c);
}

__unsafe static inline void deep_t2_job(void *vc, int job) {
    deep_t2_ctx *c = (deep_t2_ctx *)vc;
    deep_t2_one(c, (uint32_t)job + 1u); /* tile 0 done serially first */
}

__unsafe static inline void deep_t2_parallel(deep_t2_ctx *c, int threads, int n) {
    exr_parallel_for(threads, n, deep_t2_job, c);
}

#endif /* EXR_DEEP_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
