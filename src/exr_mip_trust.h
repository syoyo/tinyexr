/*
 * TinyEXR - mip downsample parallel-job trust helpers.
 *
 * ds_job/ds_parallel cast the void* job context for exr_parallel_for and
 * forge the counted row spans the caller sized; the row kernel itself
 * (downsample_rows in exr_mip.c) is checked.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_MIP_TRUST_H
#define EXR_MIP_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

void downsample_rows(const uint8_t *__counted_by(sbytes) src, size_t sbytes,
                     int sw, int sh, exr_pixel_type pt,
                     uint8_t *__counted_by(dbytes) dst, size_t dbytes,
                     int dw, int dh, int y0, int y1);

typedef struct {
    const uint8_t *_Unchecked src; /* lives only for one exr_parallel_for */
    uint8_t *_Unchecked dst;
    size_t sbytes, dbytes;
    int sw, sh, dw, dh;
    exr_pixel_type pt;
    int chunk; /* rows per job */
} ds_ctx;

__unsafe static inline void ds_job(void *ctx, int job) {
    ds_ctx *d = (ds_ctx *)ctx;
    int y0 = job * d->chunk;
    int y1 = y0 + d->chunk;
    if (y1 > d->dh) y1 = d->dh;
    __unsafe {
        downsample_rows(__unsafe_forge_bidi_indexable(const uint8_t *, d->src, d->sbytes),
                        d->sbytes, d->sw, d->sh, d->pt,
                        __unsafe_forge_bidi_indexable(uint8_t *, d->dst, d->dbytes),
                        d->dbytes, d->dw, d->dh, y0, y1);
    }
}

__unsafe static inline void ds_parallel(int nt, int njobs,
                                 const uint8_t *__counted_by(sbytes) src, size_t sbytes,
                                 int sw, int sh, exr_pixel_type pt,
                                 uint8_t *__counted_by(dbytes) dst, size_t dbytes,
                                 int dw, int dh, int chunk) {
    ds_ctx d;
    d.src = src; d.dst = dst; d.sbytes = sbytes; d.dbytes = dbytes;
    d.sw = sw; d.sh = sh; d.dw = dw; d.dh = dh;
    d.pt = pt; d.chunk = chunk;
    exr_simd_init();                  /* warm half<->float before threads */
    exr_parallel_for(nt, njobs, ds_job, &d);
}

#endif /* EXR_MIP_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
