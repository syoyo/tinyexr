/*
 * TinyEXR - mipmap pyramid generation for tiled writing.
 *
 * Generates downsampled levels (2x2 box filter) from the level-0 image so the
 * writer can emit MIPMAP_LEVELS tiled files. Only x/y sampling == 1 is handled
 * (subsampled mipmaps are uncommon).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_contracts.h"
#include "exr_safec_helpers.h"
#include "exr_safec_part.h"

/* ---- audited Safe C boundary -------------------------------------------- */
/* The pyramids (exr_internal.h, legacy) hold lw/lh tables and an img array of
 * per-level channel-pointer slots that the writer reads directly. These
 * helpers attach their allocated counts: img has nimg slots, each slot nch
 * plane pointers (at least one entry), each plane `bytes` bytes. */
#define MIP_PYRAMID_HELPERS(T, pfx)                                              \
    __unsafe static exr_result pfx##_alloc_tables(const exr_allocator *a, T *p,  \
                                                  size_t nlw, size_t nlh,        \
                                                  size_t nimg) {                 \
        p->lw = (int *)exr_calloc(a, nlw, sizeof(int));                          \
        p->lh = (int *)exr_calloc(a, nlh, sizeof(int));                          \
        p->img = (void ***)exr_calloc(a, nimg, sizeof(void **));                 \
        return (p->lw && p->lh && p->img) ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY; \
    }                                                                            \
    __unsafe static int *__counted_by(n) pfx##_lw(const T *p, size_t n) {        \
        (void)n; /* bound only under Safe C */                                   \
        __unsafe { return __unsafe_forge_bidi_indexable(int *, p->lw, n * sizeof(int)); } \
    }                                                                            \
    __unsafe static int *__counted_by(n) pfx##_lh(const T *p, size_t n) {        \
        (void)n; /* bound only under Safe C */                                   \
        __unsafe { return __unsafe_forge_bidi_indexable(int *, p->lh, n * sizeof(int)); } \
    }                                                                            \
    __unsafe static exr_result pfx##_alloc_slot(const exr_allocator *a, T *p,    \
                                                size_t nimg, size_t i, size_t nch) { \
        void *__single slot = exr_calloc(a, nch ? nch : 1, sizeof(void *));      \
        (void)nimg; /* bound only under Safe C */                                \
        __unsafe {                                                               \
            void **__single *imgs = __unsafe_forge_bidi_indexable(               \
                void **__single *, p->img, nimg * sizeof(void **));              \
            imgs[i] = (void **)slot;                                             \
        }                                                                        \
        return slot ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;                     \
    }                                                                            \
    /* The slot's plane pointer for channel c, or NULL (slot or plane unset). */ \
    __unsafe static void *_Nullable pfx##_plane_ptr(const T *p, size_t nimg,     \
                                                    size_t i, size_t nch,        \
                                                    size_t c) {                  \
        void *__single r = NULL;                                                 \
        (void)nimg; (void)nch; /* bounds only under Safe C */                    \
        if (!p->img) return NULL;                                                \
        __unsafe {                                                               \
            void **__single *imgs = __unsafe_forge_bidi_indexable(               \
                void **__single *, p->img, nimg * sizeof(void **));              \
            void **__single raw = imgs[i];                                       \
            if (raw) {                                                           \
                void *__single *slot = __unsafe_forge_bidi_indexable(            \
                    void *__single *, raw, (nch ? nch : 1) * sizeof(void *));    \
                r = slot[c];                                                     \
            }                                                                    \
        }                                                                        \
        return r;                                                                \
    }                                                                            \
    __unsafe static uint8_t *_Nullable __bidi_indexable                          \
    pfx##_plane(const T *p, size_t nimg, size_t i, size_t nch, size_t c,         \
                size_t bytes) {                                                  \
        void *__single r = pfx##_plane_ptr(p, nimg, i, nch, c);                  \
        (void)bytes; /* bound only under Safe C */                               \
        __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, r, r ? bytes : 0); } \
    }                                                                            \
    /* Allocate plane (i, c) into its slot (the pyramid then owns it). */        \
    __unsafe static uint8_t *_Nullable __bidi_indexable                          \
    pfx##_alloc_plane(const exr_allocator *a, T *p, size_t nimg, size_t i,       \
                      size_t nch, size_t c, size_t bytes) {                      \
        void *__single plane = exr_malloc(a, bytes ? bytes : 1);                 \
        (void)nimg; (void)nch; /* bounds only under Safe C */                    \
        __unsafe {                                                               \
            void **__single *imgs = __unsafe_forge_bidi_indexable(               \
                void **__single *, p->img, nimg * sizeof(void **));              \
            void *__single *slot = __unsafe_forge_bidi_indexable(                \
                void *__single *, imgs[i], (nch ? nch : 1) * sizeof(void *));    \
            slot[c] = plane;                                                     \
            return __unsafe_forge_bidi_indexable(uint8_t *, plane, plane ? bytes : 0); \
        }                                                                        \
    }                                                                            \
    /* Free every allocated plane, slot and table, then zero the pyramid. */     \
    __unsafe static void pfx##_release(T *p, size_t nimg, size_t nch) {          \
        const exr_allocator *a = &p->alloc;                                      \
        size_t i, c;                                                             \
        if (p->img) {                                                            \
            for (i = 0; i < nimg; ++i) {                                         \
                void **__single *imgs = __unsafe_forge_bidi_indexable(           \
                    void **__single *, p->img, nimg * sizeof(void **));          \
                void **__single raw = imgs[i];                                   \
                if (!raw) continue;                                              \
                for (c = 0; c < nch; ++c)                                        \
                    exr_free(a, pfx##_plane_ptr(p, nimg, i, nch, c));            \
                exr_free(a, raw);                                                \
            }                                                                    \
            exr_free(a, p->img);                                                 \
        }                                                                        \
        exr_free(a, p->lw);                                                      \
        exr_free(a, p->lh);                                                      \
        *p = (T){0};                                                             \
    }
MIP_PYRAMID_HELPERS(exr_mip_pyramid, mip)
MIP_PYRAMID_HELPERS(exr_ripmap_pyramid, rip)
#undef MIP_PYRAMID_HELPERS

static int level_dim_step(int s, int up) {
    int n = up ? (s + 1) / 2 : s / 2;
    return n < 1 ? 1 : n;
}

static size_t plane_bytes(int w, int h, size_t ps) {
    return (size_t)w * (size_t)h * ps;
}

/* Box downsample of one channel from (sw,sh) to (dw,dh) for the output rows
 * [y0,y1). Each destination pixel averages the source span
 * [x*sw/dw, (x+1)*sw/dw) x [y*sh/dh,...); handles 2x2 (mipmap) and separable
 * 2x1/1x2 (ripmap) uniformly. Output rows are disjoint, so the row range can be
 * split across threads. Samples are native-endian elements of pt. */
static void downsample_rows(const uint8_t *__counted_by(sbytes) src, size_t sbytes,
                            int sw, int sh, exr_pixel_type pt,
                            uint8_t *__counted_by(dbytes) dst, size_t dbytes,
                            int dw, int dh, int y0, int y1) {
    int x, y, sx, sy;
    (void)sbytes; (void)dbytes; /* bounds only under Safe C */
    for (y = y0; y < y1; ++y) {
        int sy0 = (int)((int64_t)y * sh / dh);
        int sy1 = (int)((int64_t)(y + 1) * sh / dh);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        for (x = 0; x < dw; ++x) {
            int sx0 = (int)((int64_t)x * sw / dw);
            int sx1 = (int)((int64_t)(x + 1) * sw / dw);
            size_t d = (size_t)y * dw + x;
            uint32_t count;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > sw) sx1 = sw;
            count = (uint32_t)(sx1 - sx0) * (uint32_t)(sy1 - sy0);
            if (pt == EXR_PIXEL_HALF) {
                float sum = 0.0f, avg;
                for (sy = sy0; sy < sy1; ++sy)
                    for (sx = sx0; sx < sx1; ++sx) {
                        float f;
                        exr_sc_half_to_float(&f, src + 2u * ((size_t)sy * sw + sx), 1);
                        sum += f;
                    }
                avg = sum / (float)count;
                exr_sc_float_to_half(dst + 2u * d, &avg, 1);
            } else if (pt == EXR_PIXEL_FLOAT) {
                float sum = 0.0f, avg;
                for (sy = sy0; sy < sy1; ++sy)
                    for (sx = sx0; sx < sx1; ++sx) {
                        float f;
                        memcpy(&f, src + 4u * ((size_t)sy * sw + sx), 4);
                        sum += f;
                    }
                avg = sum / (float)count;
                memcpy(dst + 4u * d, &avg, 4);
            } else { /* UINT */
                uint64_t sum = 0;
                uint32_t r;
                for (sy = sy0; sy < sy1; ++sy)
                    for (sx = sx0; sx < sx1; ++sx) {
                        uint32_t u;
                        memcpy(&u, src + 4u * ((size_t)sy * sw + sx), 4);
                        sum += u;
                    }
                r = (uint32_t)((sum + count / 2) / count);
                memcpy(dst + 4u * d, &r, 4);
            }
        }
    }
}

/* Row-range job for the parallel downsample. The worker callback passes this
 * through exr_parallel_for's void *, so it is handled only by the audited
 * __unsafe functions below; the row kernel itself is checked. */
typedef struct {
    const uint8_t *_Unchecked src; /* lives only for one exr_parallel_for */
    uint8_t *_Unchecked dst;
    size_t sbytes, dbytes;
    int sw, sh, dw, dh;
    exr_pixel_type pt;
    int chunk; /* rows per job */
} ds_ctx;

__unsafe static void ds_job(void *ctx, int job) {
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

__unsafe static void ds_parallel(int nt, int njobs,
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

/* Box downsample one channel; rows are split across worker threads when the
 * caller has enabled them and the output is tall enough to be worth it. */
static void downsample(const uint8_t *__counted_by(sbytes) src, size_t sbytes,
                       int sw, int sh, exr_pixel_type pt,
                       uint8_t *__counted_by(dbytes) dst, size_t dbytes,
                       int dw, int dh) {
    int nt = exr_get_num_threads();
    if (nt > 1 && dh >= 64) {
        int chunk = (dh + nt * 4 - 1) / (nt * 4); /* ~4 chunks per worker */
        int njobs;
        if (chunk < 1) chunk = 1;
        njobs = (dh + chunk - 1) / chunk;
        ds_parallel(nt, njobs, src, sbytes, sw, sh, pt, dst, dbytes, dw, dh, chunk);
    } else {
        downsample_rows(src, sbytes, sw, sh, pt, dst, dbytes, dw, dh, 0, dh);
    }
}

/* Zero an output pyramid before filling it (pointer fields become NULL). */
__unsafe static void mip_clear(exr_mip_pyramid *p) { *p = (exr_mip_pyramid){0}; }
__unsafe static void rip_clear(exr_ripmap_pyramid *p) { *p = (exr_ripmap_pyramid){0}; }

/* All channels must be full resolution. */
static int part_sampling_is_one(const exr_part *part, size_t nch) {
    const exr_channel *chans = exr_sc_channels(&part->header, nch);
    size_t c;
    for (c = 0; c < nch; ++c)
        if (chans[c].x_sampling != 1 || chans[c].y_sampling != 1) return 0;
    return 1;
}

exr_result exr_mip_generate(const exr_allocator *a, const exr_part *part,
                            int round_up, exr_mip_pyramid *out) {
    int w = part->width, h = part->height, nch = part->header.num_channels;
    int c, levels = 0, ww = w, hh = h, L;
    size_t unch = exr_sc_num_channels(&part->header), nl;
    exr_result rc = EXR_SUCCESS;

    mip_clear(out);
    out->alloc = *a;
    if (!part_sampling_is_one(part, unch)) return EXR_ERROR_UNSUPPORTED;
    out->num_channels = nch;

    for (;;) {
        levels++;
        if (ww <= 1 && hh <= 1) break;
        ww = level_dim_step(ww, round_up);
        hh = level_dim_step(hh, round_up);
    }
    out->num_levels = levels;
    nl = (size_t)levels;
    rc = mip_alloc_tables(a, out, nl, nl, nl);
    if (!EXR_OK(rc)) goto fail;
    int *lw = mip_lw(out, nl);
    int *lh = mip_lh(out, nl);
    const exr_channel *chans = exr_sc_channels(&part->header, unch);

    ww = w;
    hh = h;
    for (L = 0; L < levels; ++L) {
        lw[L] = ww;
        lh[L] = hh;
        rc = mip_alloc_slot(a, out, nl, (size_t)L, unch);
        if (!EXR_OK(rc)) goto fail;
        for (c = 0; c < nch; ++c) {
            const exr_channel *ch = &chans[c];
            int xs = ch->x_sampling < 1 ? 1 : ch->x_sampling;
            int ys = ch->y_sampling < 1 ? 1 : ch->y_sampling;
            size_t ps = exr_pixel_size(ch->pixel_type);
            int cw = exr_num_samples(0, ww - 1, xs); /* channel-grid dims */
            int chh = exr_num_samples(0, hh - 1, ys);
            size_t bytes;
            if (cw < 0 || chh < 0 ||
                exr_sc_mul_ovf((size_t)cw, (size_t)chh, &bytes) ||
                exr_sc_mul_ovf(bytes, ps, &bytes)) {
                rc = EXR_ERROR_CORRUPT; goto fail;
            }
            uint8_t *_Nullable dst = mip_alloc_plane(a, out, nl, (size_t)L, unch, (size_t)c, bytes);
            if (!dst) { rc = EXR_ERROR_OUT_OF_MEMORY; goto fail; }
            if (L == 0) {
                const uint8_t *_Nullable src = exr_sc_part_plane(part, c, bytes);
                if (!src) { rc = EXR_ERROR_INVALID_ARGUMENT; goto fail; }
                memcpy(dst, src, bytes);
            } else {
                int pcw = exr_num_samples(0, lw[L - 1] - 1, xs);
                int pch = exr_num_samples(0, lh[L - 1] - 1, ys);
                size_t pbytes = plane_bytes(pcw, pch, ps);
                const uint8_t *_Nullable prev =
                    mip_plane(out, nl, (size_t)(L - 1), unch, (size_t)c, pbytes);
                if (!prev) { rc = EXR_ERROR_INVALID_ARGUMENT; goto fail; }
                downsample(prev, pbytes, pcw, pch, ch->pixel_type, dst, bytes, cw, chh);
            }
        }
        if (ww <= 1 && hh <= 1) break;
        ww = level_dim_step(ww, round_up);
        hh = level_dim_step(hh, round_up);
    }
    return EXR_SUCCESS;

fail:
    exr_mip_free(out);
    return rc;
}

void exr_mip_free(exr_mip_pyramid *_Nullable pyr) {
    if (!pyr) return;
    mip_release(pyr, pyr->num_levels > 0 ? (size_t)pyr->num_levels : 0,
                pyr->num_channels > 0 ? (size_t)pyr->num_channels : 0);
}

static int dim_num_levels(int s, int up) {
    int n = 1;
    while (s > 1) { s = level_dim_step(s, up); n++; }
    return n;
}

exr_result exr_ripmap_generate(const exr_allocator *a, const exr_part *part,
                               int round_up, exr_ripmap_pyramid *out) {
    int w = part->width, h = part->height, nch = part->header.num_channels;
    int c, lx, ly, nxl, nyl, s;
    size_t unch = exr_sc_num_channels(&part->header), nimg;
    exr_result rc = EXR_SUCCESS;

    rip_clear(out);
    out->alloc = *a;
    if (!part_sampling_is_one(part, unch)) return EXR_ERROR_UNSUPPORTED;
    out->num_channels = nch;

    nxl = dim_num_levels(w, round_up);
    nyl = dim_num_levels(h, round_up);
    out->num_x_levels = nxl;
    out->num_y_levels = nyl;
    nimg = (size_t)nxl * (size_t)nyl;
    rc = rip_alloc_tables(a, out, (size_t)nxl, (size_t)nyl, nimg);
    if (!EXR_OK(rc)) goto fail;
    int *lw = rip_lw(out, (size_t)nxl);
    int *lh = rip_lh(out, (size_t)nyl);
    const exr_channel *chans = exr_sc_channels(&part->header, unch);
    for (lx = 0, s = w; lx < nxl; ++lx) { lw[lx] = s; s = level_dim_step(s, round_up); }
    for (ly = 0, s = h; ly < nyl; ++ly) { lh[ly] = s; s = level_dim_step(s, round_up); }

    /* Allocate every (lx,ly) level image. */
    for (lx = 0; lx < nxl; ++lx) {
        for (ly = 0; ly < nyl; ++ly) {
            size_t i = (size_t)lx * (size_t)nyl + (size_t)ly;
            rc = rip_alloc_slot(a, out, nimg, i, unch);
            if (!EXR_OK(rc)) goto fail;
            for (c = 0; c < nch; ++c) {
                const exr_channel *ch = &chans[c];
                int xs = ch->x_sampling < 1 ? 1 : ch->x_sampling;
                int ys = ch->y_sampling < 1 ? 1 : ch->y_sampling;
                size_t ps = exr_pixel_size(ch->pixel_type);
                int rw = exr_num_samples(0, lw[lx] - 1, xs);
                int rh = exr_num_samples(0, lh[ly] - 1, ys);
                size_t bytes;
                if (rw < 0 || rh < 0 ||
                    exr_sc_mul_ovf((size_t)rw, (size_t)rh, &bytes) ||
                    exr_sc_mul_ovf(bytes, ps, &bytes)) {
                    rc = EXR_ERROR_CORRUPT; goto fail;
                }
                if (!rip_alloc_plane(a, out, nimg, i, unch, (size_t)c, bytes)) {
                    rc = EXR_ERROR_OUT_OF_MEMORY; goto fail;
                }
            }
        }
    }
    /* Fill: (0,0) = level 0; x-chain at ly=0; then y-chain per lx. */
    for (c = 0; c < nch; ++c) {
        const exr_channel *ch = &chans[c];
        exr_pixel_type pt = ch->pixel_type;
        int xs = ch->x_sampling < 1 ? 1 : ch->x_sampling;
        int ys = ch->y_sampling < 1 ? 1 : ch->y_sampling;
        size_t ps = exr_pixel_size(pt);
        size_t uc = (size_t)c;
#define GW(d) exr_num_samples(0, (d) - 1, xs)
#define GH(d) exr_num_samples(0, (d) - 1, ys)
        {
            size_t bytes = plane_bytes(GW(w), GH(h), ps);
            uint8_t *_Nullable dst = rip_plane(out, nimg, 0, unch, uc, bytes);
            const uint8_t *_Nullable src = exr_sc_part_plane(part, c, bytes);
            if (!dst || !src) { rc = EXR_ERROR_INVALID_ARGUMENT; goto fail; }
            memcpy(dst, src, bytes);
        }
        for (lx = 1; lx < nxl; ++lx) {
            int sw = GW(lw[lx - 1]), sh = GH(lh[0]);
            int dw = GW(lw[lx]), dh = GH(lh[0]);
            size_t sb = plane_bytes(sw, sh, ps), db = plane_bytes(dw, dh, ps);
            const uint8_t *_Nullable src =
                rip_plane(out, nimg, (size_t)(lx - 1) * (size_t)nyl, unch, uc, sb);
            uint8_t *_Nullable dst = rip_plane(out, nimg, (size_t)lx * (size_t)nyl, unch, uc, db);
            if (!dst || !src) { rc = EXR_ERROR_INVALID_ARGUMENT; goto fail; }
            downsample(src, sb, sw, sh, pt, dst, db, dw, dh);
        }
        for (lx = 0; lx < nxl; ++lx)
            for (ly = 1; ly < nyl; ++ly) {
                int sw = GW(lw[lx]), sh = GH(lh[ly - 1]);
                int dw = GW(lw[lx]), dh = GH(lh[ly]);
                size_t sb = plane_bytes(sw, sh, ps), db = plane_bytes(dw, dh, ps);
                size_t base = (size_t)lx * (size_t)nyl;
                const uint8_t *_Nullable src =
                    rip_plane(out, nimg, base + (size_t)(ly - 1), unch, uc, sb);
                uint8_t *_Nullable dst = rip_plane(out, nimg, base + (size_t)ly, unch, uc, db);
                if (!dst || !src) { rc = EXR_ERROR_INVALID_ARGUMENT; goto fail; }
                downsample(src, sb, sw, sh, pt, dst, db, dw, dh);
            }
#undef GW
#undef GH
    }
    return EXR_SUCCESS;

fail:
    exr_ripmap_free(out);
    return rc;
}

void exr_ripmap_free(exr_ripmap_pyramid *_Nullable pyr) {
    size_t nimg = 0;
    if (!pyr) return;
    if (pyr->num_x_levels > 0 && pyr->num_y_levels > 0)
        nimg = (size_t)pyr->num_x_levels * (size_t)pyr->num_y_levels;
    rip_release(pyr, nimg, pyr->num_channels > 0 ? (size_t)pyr->num_channels : 0);
}
