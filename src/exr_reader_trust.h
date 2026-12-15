/*
 * TinyEXR - reader parallel-job trust helpers.
 *
 * The job callbacks and pool runners below are the reader's trust base
 * for decoded-chunk parallelism: they cast the void* job context and
 * index the per-chunk result array the caller sized with num_chunks.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_READER_TRUST_H
#define EXR_READER_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef struct {
    exr_reader *_Unchecked r;
    exr_int_part *_Unchecked p;
    int32_t part_idx;
    exr_part *_Unchecked out;
    exr_result *_Unchecked rc; /* per-chunk results, p->num_chunks entries */
} scanline_job_ctx;

typedef struct {
    exr_reader *_Unchecked r;
    exr_int_part *_Unchecked p;
    int32_t part_idx;
    exr_part *_Unchecked out;
    int nxt;
    exr_result *_Unchecked rc; /* p->num_chunks entries */
} tile_job_ctx;

exr_result decode_scanline_chunk(exr_reader *r, exr_int_part *p,
                                 int32_t part_idx, exr_part *out,
                                 uint32_t ci);
exr_result decode_tile_chunk(exr_reader *r, exr_int_part *p,
                             int32_t part_idx, exr_part *out, int nxt,
                             uint32_t idx);

__unsafe static inline void decode_scanline_job(void *vctx, int job) {
    __unsafe {
    scanline_job_ctx *jc = (scanline_job_ctx *)vctx;
    uint32_t ci = (uint32_t)job;
    __unsafe_forge_bidi_indexable(exr_result *, jc->rc,
                                  jc->p->num_chunks * sizeof(exr_result))[ci] =
        decode_scanline_chunk(jc->r, jc->p, jc->part_idx, jc->out, ci);
    }
}
/* Jobs 0..n-1 on the thread pool (c outlives the call). */
__unsafe static inline void rd_run_scanline_jobs(scanline_job_ctx *c, int n) {
    __unsafe {
    exr_parallel_for(exr_get_num_threads(), n, decode_scanline_job, c);
    }
}

__unsafe static inline void decode_tile_job(void *vctx, int job) {
    __unsafe {
    tile_job_ctx *jc = (tile_job_ctx *)vctx;
    uint32_t idx = (uint32_t)job;
    __unsafe_forge_bidi_indexable(exr_result *, jc->rc,
                                  jc->p->num_chunks * sizeof(exr_result))[idx] =
        decode_tile_chunk(jc->r, jc->p, jc->part_idx, jc->out, jc->nxt, idx);
    }
}
/* Jobs 0..n-1 on the thread pool (c outlives the call). */
__unsafe static inline void rd_run_tile_jobs(tile_job_ctx *c, int n) {
    __unsafe {
    exr_parallel_for(exr_get_num_threads(), n, decode_tile_job, c);
    }
}

#endif /* EXR_READER_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
