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

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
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
exr_result *__counted_by(n) dp_p2_rcs(const deep_p2_ctx *c, size_t n);
const uint64_t *__counted_by(n) dp_p2_offsets(const deep_p2_ctx *c, size_t n);
const uint64_t *__counted_by(n) dp_p2_starts(const deep_p2_ctx *c, size_t n);
const uint64_t *__counted_by(n) dp_p2_totals(const deep_p2_ctx *c, size_t n);
exr_result *__counted_by(n) dp_t2_rcs(const deep_t2_ctx *c, size_t n);
const uint64_t *__counted_by(n) dp_t2_offsets(const deep_t2_ctx *c, size_t n);
const uint64_t *__counted_by(n) dp_t2_prefix(const deep_t2_ctx *c, size_t n);

exr_reader *dp_p2_reader(const deep_p2_ctx *c);


const exr_header *dp_p2_header(const deep_p2_ctx *c);


exr_part *dp_p2_out(const deep_p2_ctx *c);


exr_reader *dp_t2_reader(const deep_t2_ctx *c);


const exr_header *dp_t2_header(const deep_t2_ctx *c);


exr_part *dp_t2_out(const deep_t2_ctx *c);


void deep_p2_job(void *vc, int job);


void deep_p2_parallel(deep_p2_ctx *c, int threads, int n);


void deep_t2_job(void *vc, int job);


void deep_t2_parallel(deep_t2_ctx *c, int threads, int n);


#endif /* EXR_DEEP_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
