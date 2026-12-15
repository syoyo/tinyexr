/*
 * TinyEXR - deep scanline images (read).
 *
 * Each deep scanline chunk stores a compressed per-pixel offset table
 * (cumulative sample counts, row-major within the block) followed by compressed
 * channel-planar sample data. We expand into per-pixel counts and per-channel
 * contiguous sample arrays.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_out_buf.h"
#include "exr_contracts.h"
#include "exr_safec_helpers.h"
#include "exr_safec_part.h"

/* ---- audited views of the legacy deep part arrays ------------------------
 * Lengths are the sizes the arrays were allocated with: width*height counts,
 * deep_total_samples*pixel_size bytes per plane, width*height prefix entries. */
__unsafe static const int32_t *__counted_by(n) dp_counts(const exr_part *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const int32_t *, p->deep_sample_counts, n * sizeof(int32_t)); }
}
__unsafe static int32_t *__counted_by(n) dp_counts_mut(exr_part *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, p->deep_sample_counts, n * sizeof(int32_t)); }
}
__unsafe static const uint8_t *__counted_by(n) dp_cplane(const exr_part *p, int c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
        void *const *imgs = __unsafe_forge_bidi_indexable(void *const *, p->deep_images,
            exr_sc_num_channels(&p->header) * sizeof(void *));
        return __unsafe_forge_bidi_indexable(const uint8_t *, imgs[c], n);
    }
}
__unsafe static uint8_t *__counted_by(n) dp_plane(exr_part *p, int c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
        void **imgs = __unsafe_forge_bidi_indexable(void **, p->deep_images,
            exr_sc_num_channels(&p->header) * sizeof(void *));
        return __unsafe_forge_bidi_indexable(uint8_t *, imgs[c], n);
    }
}
/* View of an owned compressed buffer whose size the codec reported. */
static const uint8_t *__counted_by(n) dp_bytes(const uint8_t *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, p, n); }
}
static const uint64_t *__counted_by(n) dp_u64(const uint64_t *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint64_t *, p, n * sizeof(uint64_t)); }
}
/* Fetch n bytes at file offset off as a sized view (reader-owned memory,
 * valid until the next fetch on this reader). */
__unsafe static const uint8_t *_Nullable __counted_by_or_null(n)
dp_fetch(exr_reader *r, uint64_t off, size_t n, exr_result *rc) {
    const uint8_t *__single p = NULL;
    *rc = exr_reader_fetch(r, off, n, NULL, &p);
    if (*rc != EXR_SUCCESS || !p) return NULL;
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, p, n); }
}
/* Chunk-table view of a part. */
__unsafe static const uint64_t *__counted_by(n) dp_offsets(const exr_int_part *p, size_t n) {
    (void)n; /* bound only under Safe C: n == p->num_chunks */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint64_t *, p->offsets, n * sizeof(uint64_t)); }
}
/* First n bytes of an owned scratch buffer of capacity cap (n <= cap). */
static uint8_t *__counted_by(n) dp_head(uint8_t *__counted_by(cap) p, size_t cap, size_t n) {
    (void)cap; (void)n; /* bounds only under Safe C (checked n <= cap) */
    return p;
}
/* Zeroed plane c (original reader semantics: calloc). */
__unsafe static exr_result dp_alloc_plane_zero(const exr_allocator *a, exr_part *out,
                                               int c, size_t bytes) {
    void **imgs = __unsafe_forge_bidi_indexable(void **, out->deep_images,
        exr_sc_num_channels(&out->header) * sizeof(void *));
    imgs[c] = exr_calloc(a, bytes ? bytes : 1, 1);
    return imgs[c] ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;
}
/* Shallow header share for a temporary level (channels stay src-owned). */
static void dp_share_header(exr_part *out, const exr_part *src) {
    out->header = src->header;
}
/* Allocate the level's count array and plane-pointer array. */
__unsafe static exr_result dp_alloc_arrays(const exr_allocator *a, exr_part *out,
                                           size_t npix, int nch) {
    out->deep_sample_counts = (int32_t *)exr_calloc(a, npix, sizeof(int32_t));
    out->deep_images = (void **)exr_calloc(a, nch ? (size_t)nch : 1, sizeof(void *));
    return (out->deep_sample_counts && out->deep_images) ? EXR_SUCCESS
                                                          : EXR_ERROR_OUT_OF_MEMORY;
}
__unsafe static exr_result dp_alloc_plane(const exr_allocator *a, exr_part *out,
                                          int c, size_t bytes) {
    void **imgs = __unsafe_forge_bidi_indexable(void **, out->deep_images,
        exr_sc_num_channels(&out->header) * sizeof(void *));
    imgs[c] = exr_malloc(a, bytes ? bytes : 1);
    return imgs[c] ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;
}


/* Little-endian field access and codec entry points (legacy declarations). */
static uint64_t dp_rd_u64(const uint8_t *__counted_by(8) p) { return exr_rd_u64(p); }
static int32_t dp_rd_i32(const uint8_t *__counted_by(4) p) { return exr_rd_i32(p); }
static void dp_wr_i32(uint8_t *__counted_by(4) p, int32_t v) { exr_wr_i32(p, v); }
static exr_result dp_rle_decompress(const exr_allocator *a,
    const uint8_t *__counted_by(n) src, size_t n, uint8_t *__counted_by(m) dst, size_t m) {
    return exr_rle_decompress(a, src, n, dst, m);
}
static exr_result dp_zip_decompress(const exr_allocator *a,
    const uint8_t *__counted_by(n) src, size_t n, uint8_t *__counted_by(m) dst, size_t m) {
    return exr_zip_decompress(a, src, n, dst, m);
}
static exr_result dp_rle_compress(const exr_allocator *a,
    const uint8_t *__counted_by(n) src, size_t n, exr_out_buf *out) {
    return exr_rle_compress(a, src, n, out);
}
static exr_result dp_zip_compress(const exr_allocator *a,
    const uint8_t *__counted_by(n) src, size_t n, exr_out_buf *out) {
    return exr_zip_compress(a, src, n, out);
}
#ifndef EXR_NO_ZSTD
static exr_result dp_zstd_decompress(const exr_allocator *a,
    const uint8_t *__counted_by(n) src, size_t n, uint8_t *__counted_by(m) dst, size_t m) {
    return exr_zstd_decompress(a, src, n, dst, m);
}
static exr_result dp_zstd_exr_compress(const exr_allocator *a,
    exr_zstd_layout l, const uint8_t *__counted_by(n) src, size_t n, exr_out_buf *out) {
    return exr_zstd_exr_compress(a, &l, src, n, out);
}
static exr_result dp_zstd_exr_decompress(const exr_allocator *a,
    exr_zstd_layout l, const uint8_t *__counted_by(n) src, size_t n,
    uint8_t *__counted_by(m) dst, size_t m) {
    return exr_zstd_exr_decompress(a, &l, src, n, dst, m);
}
#endif

/* Row layouts for the ZSTD chunk format: the sample-count table, or sample
 * data with counts taken from a per-pixel array or the cumulative table. */
static exr_zstd_layout dp_layout_table(int width, int lines) {
    exr_zstd_layout l = {0};
    l.width = width;
    l.num_lines = lines;
    return l;
}
__unsafe static exr_zstd_layout dp_layout_counts(const exr_header *h, int width,
                                                 int lines, const int32_t *counts,
                                                 size_t first, size_t stride) {
    exr_zstd_layout l = dp_layout_table(width, lines);
    l.channels = exr_sc_channels(h, exr_sc_num_channels(h));
    l.num_channels = h->num_channels;
    l.counts = counts;
    l.first = first; /* the rectangle's first pixel */
    l.stride = stride;
    return l;
}
__unsafe static exr_zstd_layout dp_layout_cum(const exr_header *h, int width,
                                              int lines, const uint8_t *cum) {
    exr_zstd_layout l = dp_layout_table(width, lines);
    l.channels = exr_sc_channels(h, exr_sc_num_channels(h));
    l.num_channels = h->num_channels;
    l.cum = cum;
    return l;
}

/* Decompress deep payload (offset table or sample data) into dst[unpacked]. */
static exr_result deep_decompress(const exr_allocator *a, exr_compression comp,
                                  exr_zstd_layout layout,
                                  const uint8_t *__counted_by(src_size) src,
                                  size_t src_size,
                                  uint8_t *__counted_by(unpacked) dst,
                                  size_t unpacked) {
    (void)layout; /* unused without zstd */
    if (unpacked == 0) return EXR_SUCCESS;
    if (src_size == unpacked) { /* stored uncompressed */
        memcpy(dst, src, unpacked);
        return EXR_SUCCESS;
    }
    switch (comp) {
    case EXR_COMPRESSION_NONE:
    case EXR_COMPRESSION_HTJ2K32:
    case EXR_COMPRESSION_HTJ2K256:
        return EXR_ERROR_CORRUPT;
    case EXR_COMPRESSION_RLE:
        return dp_rle_decompress(a, src, src_size, dst, unpacked);
    case EXR_COMPRESSION_ZIP:
    case EXR_COMPRESSION_ZIPS:
        return dp_zip_decompress(a, src, src_size, dst, unpacked);
    case EXR_COMPRESSION_ZSTD:
#ifdef EXR_NO_ZSTD
        return EXR_ERROR_UNSUPPORTED;
#else
        return dp_zstd_exr_decompress(a, layout, src, src_size, dst, unpacked);
#endif
    case EXR_COMPRESSION_ZSTD_LEGACY:
#ifdef EXR_NO_ZSTD
        return EXR_ERROR_UNSUPPORTED;
#else
        return dp_zstd_decompress(a, src, src_size, dst, unpacked);
#endif
    default:
        /* PIZ/PXR24/B44/B44A/DWA are not permitted for deep data by the EXR
         * spec (lossy / fixed-layout codecs); reject them. */
        return EXR_ERROR_UNSUPPORTED;
    }
}

/* OpenEXR's legacy deep-tile writer stores a full nominal tile's count-table
 * bytes when compression falls back to raw data, including on edge tiles.
 * Counts for real pixels are packed first; the unused tail is padding. */
static exr_result deep_decompress_counts(const exr_allocator *a,
                                         const exr_header *h, int tiled,
                                         int width, int lines,
                                         const uint8_t *__counted_by(src_size) src,
                                         size_t src_size,
                                         uint8_t *__counted_by(unpacked) dst,
                                         size_t unpacked) {
    if (tiled) {
        size_t full;
        if (exr_sc_mul_ovf((size_t)h->tile_x_size, (size_t)h->tile_y_size, &full) ||
            exr_sc_mul_ovf(full, sizeof(int32_t), &full) || full < unpacked)
            return EXR_ERROR_CORRUPT;
        if (src_size == full) {
            if (unpacked) memcpy(dst, src, unpacked);
            return EXR_SUCCESS;
        }
    }
    return deep_decompress(a, h->compression, dp_layout_table(width, lines), src,
                           src_size, dst, unpacked);
}

/* Pass-2 (sample data) decompress + scatter for one deep scanline chunk. Each
 * chunk writes a disjoint [start, start+total) sample range of every channel
 * plane, so chunks run in parallel. The offset table (pass 1) has already filled
 * starts[]/totals[]; here we only touch the read-only file buffer (concurrent
 * fetch is safe) and a private scratch buffer. */
/* A part's chunk offset table, for the job contexts below (which keep it
 * as an _Unchecked borrow for the duration of the pass). */
__unsafe static const uint64_t *_Unchecked dp_part_offsets(const exr_int_part *p) {
    return p->offsets;
}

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

__unsafe static exr_reader *dp_p2_reader(const deep_p2_ctx *c) {
    return __unsafe_forge_single(exr_reader *, c->r);
}
__unsafe static const exr_header *dp_p2_header(const deep_p2_ctx *c) {
    return __unsafe_forge_single(const exr_header *, c->h);
}
__unsafe static exr_part *dp_p2_out(const deep_p2_ctx *c) {
    return __unsafe_forge_single(exr_part *, c->out);
}
static exr_result *__counted_by(n)
dp_p2_rcs(const deep_p2_ctx *c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(exr_result *, c->rcs,
                                         n * sizeof(exr_result)); }
}

static const uint64_t *__counted_by(n)
dp_p2_offsets(const deep_p2_ctx *c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint64_t *, c->offsets, n * sizeof(uint64_t)); }
}
static const uint64_t *__counted_by(n)
dp_p2_starts(const deep_p2_ctx *c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint64_t *, c->starts, n * sizeof(uint64_t)); }
}
static const uint64_t *__counted_by(n)
dp_p2_totals(const deep_p2_ctx *c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint64_t *, c->totals, n * sizeof(uint64_t)); }
}

static void deep_p2_one(deep_p2_ctx *c, uint32_t ci) {
    exr_reader *r = dp_p2_reader(c);
    const exr_header *h = dp_p2_header(c);
    exr_part *out = dp_p2_out(c);
    const exr_allocator *a = &r->alloc;
    const uint64_t *offsets = dp_p2_offsets(c, c->nchunks);
    const uint64_t *starts = dp_p2_starts(c, c->nchunks);
    const uint64_t *totals = dp_p2_totals(c, c->nchunks);
    exr_result *rcs = dp_p2_rcs(c, c->nchunks);
    const exr_channel *chs = exr_sc_channels(h, exr_sc_num_channels(h));
    uint64_t off = offsets[ci];
    size_t hsz = c->is_multipart ? 32 : 28;
    uint64_t pots, psds, usds, start = starts[ci], total = totals[ci];
    exr_result rc = EXR_SUCCESS;
    int cc;
    size_t soff = 0;
    const uint8_t *hdr = dp_fetch(r, off, hsz, &rc);
    if (!hdr) { rcs[ci] = rc != EXR_SUCCESS ? rc : EXR_ERROR_IO; return; }
    if (c->is_multipart) hdr += 4;
    pots = dp_rd_u64(hdr + 4);
    psds = dp_rd_u64(hdr + 12);
    usds = dp_rd_u64(hdr + 20);
    if (usds != total * c->sample_size) { rcs[ci] = EXR_ERROR_CORRUPT; return; }
    /* The chunk's lines, for the row layout (pass 1 validated y). */
    int width = out->width, lines = exr_lines_per_block(h->compression);
    int y = dp_rd_i32(hdr) - h->data_window.min_y;
    if (width <= 0 || y < 0 || y >= out->height) { rcs[ci] = EXR_ERROR_CORRUPT; return; }
    if (lines > out->height - y) lines = out->height - y;
    const int32_t *counts = dp_counts(out, (size_t)width * (size_t)out->height);
    uint8_t *_Owned _Nullable sbuf = exr_safec_malloc_u8(a, (size_t)usds ? (size_t)usds : 1);
    if (!sbuf) { rcs[ci] = EXR_ERROR_OUT_OF_MEMORY; return; }
    const uint8_t *packed = dp_fetch(r, off + hsz + pots, (size_t)psds, &rc);
    if (!packed && rc == EXR_SUCCESS) rc = EXR_ERROR_IO;
    if (rc == EXR_SUCCESS && packed)
        rc = deep_decompress(a, h->compression,
                             dp_layout_counts(h, width, lines, counts,
                                 (size_t)y * (size_t)width,
                                 (size_t)width),
                             packed, (size_t)psds, sbuf, (size_t)usds);
    if (rc == EXR_SUCCESS) {
        for (cc = 0; cc < c->nch; ++cc) {
            size_t ps = exr_pixel_size(chs[cc].pixel_type);
            size_t cb = (size_t)total * ps;
            uint8_t *plane = dp_plane(out, cc, (size_t)out->deep_total_samples * ps);
            if (cb) memcpy(plane + start * ps, sbuf + soff, cb);
            soff += cb;
        }
    }
    exr_safec_free(a, sbuf);
    rcs[ci] = rc;
}

__unsafe static void deep_p2_job(void *vc, int job) {
    deep_p2_ctx *c = (deep_p2_ctx *)vc;
    deep_p2_one(c, (uint32_t)job + 1u); /* chunk 0 done serially first */
}
/* Chunks 1..n on the thread pool (c outlives the call). */
__unsafe static void deep_p2_run(deep_p2_ctx *c, int n) {
    exr_parallel_for(exr_get_num_threads(), n, deep_p2_job, c);
}

/* Typed owning arrays for per-chunk scratch (sizes checked by the caller). */
__unsafe static uint64_t *_Owned _Nullable __counted_by(n)
dp_alloc_u64(const exr_allocator *a, size_t n) {
    __unsafe { return __unsafe_forge_bidi_indexable(uint64_t *,
        exr_calloc(a, n ? n : 1, sizeof(uint64_t)), n * sizeof(uint64_t)); }
}
__unsafe static exr_result *_Owned _Nullable __counted_by(n)
dp_alloc_rc(const exr_allocator *a, size_t n) {
    __unsafe { return __unsafe_forge_bidi_indexable(exr_result *,
        exr_calloc(a, n ? n : 1, sizeof(exr_result)), n * sizeof(exr_result)); }
}

exr_result exr_read_deep_scanline_part(exr_reader *r, exr_int_part *p,
                                       int32_t part_idx, exr_part *out) {
    const exr_allocator *a = &r->alloc;
    const exr_header *h = &p->header;
    const exr_channel *chs = exr_sc_channels(h, exr_sc_num_channels(h));
    int width = p->width, height = p->height, nch = h->num_channels;
    int ymin = h->data_window.min_y, ymax = h->data_window.max_y;
    int lpb = exr_lines_per_block(h->compression);
    size_t sample_size = 0, npix = 0;
    int c;
    uint32_t ci;
    uint8_t *_Owned _Nullable otab = NULL; /* per-chunk offset table scratch */
    size_t otab_cap = 0;
    size_t total = 0, owned_bytes = 0;
    size_t nc = p->num_chunks ? p->num_chunks : 1;
    uint64_t *_Owned _Nullable starts = NULL, *_Owned _Nullable totals = NULL;
    exr_result *_Owned _Nullable rcs = NULL; /* per-chunk pass-2 result */
    exr_result rc = EXR_SUCCESS;

    for (c = 0; c < nch; ++c) {
        size_t next;
        if (exr_add_ovf(sample_size, exr_pixel_size(chs[c].pixel_type), &next))
            return EXR_ERROR_CORRUPT;
        sample_size = next;
    }
    if (sample_size == 0 || width <= 0 || height <= 0)
        return EXR_ERROR_CORRUPT;

    out->is_deep = 1;
    {
        size_t count_bytes, ptr_bytes;
        uint64_t limit = exr_reader_image_limit(r);
        if (exr_mul_ovf((size_t)width, (size_t)height, &npix) ||
            exr_mul_ovf(npix, sizeof(int32_t), &count_bytes) ||
            exr_mul_ovf((size_t)nch, sizeof(void *), &ptr_bytes) ||
            exr_add_ovf(count_bytes, ptr_bytes, &owned_bytes))
            return EXR_ERROR_CORRUPT;
        if (limit && (uint64_t)owned_bytes > limit)
            return EXR_ERROR_LIMIT_EXCEEDED;
    }
    rc = dp_alloc_arrays(a, out, npix, nch);
    starts = dp_alloc_u64(a, nc);
    totals = dp_alloc_u64(a, nc);
    rcs = dp_alloc_rc(a, nc);
    if (rc != EXR_SUCCESS || !starts || !totals || !rcs) {
        rc = EXR_ERROR_OUT_OF_MEMORY;
        goto done;
    }
    int32_t *ocounts = dp_counts_mut(out, npix);
    const uint64_t *offsets = dp_offsets(p, p->num_chunks);

    /* Pass 1: read every chunk's offset table -> per-pixel counts + total. */
    for (ci = 0; ci < p->num_chunks; ++ci) {
        uint64_t off = offsets[ci];
        size_t hsz = r->is_multipart ? 32 : 28;
        int32_t y0, nlines, r2, x;
        uint64_t pos, pots, prev;
        size_t need, otab_bytes;

        const uint8_t *hdr = dp_fetch(r, off, hsz, &rc);
        if (!hdr) { if (rc == EXR_SUCCESS) rc = EXR_ERROR_IO; goto done; }
        if (r->is_multipart) {
            if (dp_rd_i32(hdr) != part_idx) { rc = EXR_ERROR_CORRUPT; goto done; }
            hdr += 4;
        }
        y0 = dp_rd_i32(hdr);
        pots = dp_rd_u64(hdr + 4);
        if (y0 < ymin || y0 > ymax ||
            (int64_t)y0 != (int64_t)ymin + (int64_t)ci * lpb) {
            rc = EXR_ERROR_CORRUPT; goto done;
        }
        nlines = lpb;
        if (nlines > ymax - y0 + 1) nlines = ymax - y0 + 1;

        if (exr_mul_ovf((size_t)width, (size_t)nlines, &need) ||
            exr_mul_ovf(need, sizeof(int32_t), &otab_bytes)) {
            rc = EXR_ERROR_CORRUPT;
            goto done;
        }
        if (need > otab_cap) {
            exr_safec_free(a, _Take(otab));
            otab = exr_safec_malloc_u8(a, otab_bytes);
            if (!otab) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
            otab_cap = need;
        }
        if (!otab) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; } /* need == 0 */
        pos = off + hsz;
        const uint8_t *packed = dp_fetch(r, pos, (size_t)pots, &rc);
        if (!packed) { if (rc == EXR_SUCCESS) rc = EXR_ERROR_IO; goto done; }
        rc = deep_decompress(a, h->compression, dp_layout_table(width, nlines),
                             packed, (size_t)pots,
                             dp_head(otab, otab_cap * sizeof(int32_t), otab_bytes),
                             otab_bytes);
        if (rc != EXR_SUCCESS) goto done;

        prev = 0;
        for (r2 = 0; r2 < nlines; ++r2) {
            int row = y0 - ymin + r2;
            for (x = 0; x < width; ++x) {
                int32_t cum = dp_rd_i32(otab + 4 * ((size_t)r2 * width + x));
                int64_t cnt = (int64_t)cum - (int64_t)prev;
                if (cnt < 0) { rc = EXR_ERROR_CORRUPT; goto done; }
                ocounts[(size_t)row * width + x] = (int32_t)cnt;
                prev = (uint64_t)cum;
            }
        }
        starts[ci] = (uint64_t)total; /* sample index for this chunk */
        totals[ci] = prev;   /* this chunk's sample count */
        if (prev > (uint64_t)SIZE_MAX ||
            exr_add_ovf(total, (size_t)prev, &total)) {
            rc = EXR_ERROR_CORRUPT;
            goto done;
        }
    }

    out->deep_total_samples = (uint64_t)total;
    for (c = 0; c < nch; ++c) {
        size_t bytes, next_owned;
        uint64_t limit = exr_reader_image_limit(r);
        if (exr_mul_ovf(total, exr_pixel_size(chs[c].pixel_type), &bytes) ||
            exr_add_ovf(owned_bytes, bytes, &next_owned)) {
            rc = EXR_ERROR_CORRUPT;
            goto done;
        }
        if (limit && (uint64_t)next_owned > limit) {
            rc = EXR_ERROR_LIMIT_EXCEEDED;
            goto done;
        }
        owned_bytes = next_owned;
        rc = dp_alloc_plane_zero(a, out, c, bytes);
        if (rc != EXR_SUCCESS) goto done;
    }

    /* Pass 2: decompress each chunk's sample data and scatter it into the
     * channel planes. Chunks own disjoint [start,start+total) sample ranges
     * (computed in pass 1), so they run in parallel with private scratch. */
    {
        deep_p2_ctx pc;
        pc.r = r; pc.h = h; pc.offsets = dp_part_offsets(p); pc.starts = starts;
        pc.totals = totals; pc.out = out; pc.rcs = rcs;
        pc.sample_size = sample_size; pc.is_multipart = r->is_multipart;
        pc.nch = nch; pc.nchunks = p->num_chunks;
        if (p->num_chunks > 0) {
            exr_simd_init();          /* warm the half/predictor vtbl */
            deep_p2_one(&pc, 0);      /* chunk 0 serially (warm codec lazy init) */
            if (EXR_OK(rcs[0]))
                deep_p2_run(&pc, (int)(p->num_chunks - 1u));
            for (ci = 0; ci < p->num_chunks; ++ci)
                if (!EXR_OK(rcs[ci])) { rc = rcs[ci]; goto done; }
        }
    }

done:
    exr_safec_free(a, otab);
    exr_safec_free(a, starts);
    exr_safec_free(a, totals);
    exr_safec_free(a, rcs);
    return rc;
}

/* ---- deep block streaming decode (one chunk, block-local) ----------------- */

static size_t deep_chunk_hdr_size(const exr_reader *r, int is_tiled) {
    if (is_tiled) return r->is_multipart ? 44 : 40;
    return r->is_multipart ? 32 : 28;
}

static int32_t *__counted_by(n) dp_i32_view(int32_t *p, size_t n) {
    (void)n; /* bound only under Safe C: caller passes bw*bh counts */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, p, n * sizeof(int32_t)); }
}
__unsafe static exr_buffer *__counted_by(n) dp_bufs(exr_buffer *p, size_t n) {
    (void)n; /* bound only under Safe C: one buffer per channel */
    __unsafe { return __unsafe_forge_bidi_indexable(exr_buffer *, p, n * sizeof(exr_buffer)); }
}
__unsafe static uint8_t *__counted_by(n) dp_buf_bytes(const exr_buffer *b, size_t n) {
    (void)n; /* bound only under Safe C: n <= b->size (checked) */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, b->data, n); }
}
__unsafe static int dp_buf_has_data(const exr_buffer *b) { return b->data != NULL; }
static exr_result dp_check_chunk(exr_reader *r, int32_t part_idx, uint32_t idx,
                                          const uint8_t *hdr) {
    return exr_reader_check_chunk(r, part_idx, idx, hdr);
}

/* Fetch + validate a deep chunk header; returns the view past the multipart
 * part index (hsz - 4 bytes when multipart). */
static const uint8_t *_Nullable __bidi_indexable
dp_chunk_header(exr_reader *r, exr_int_part *p, int32_t part_idx, uint32_t idx,
                int is_tiled, size_t *hsz_out, exr_result *rc) {
    size_t hsz = deep_chunk_hdr_size(r, is_tiled);
    const uint64_t *offsets = dp_offsets(p, p->num_chunks);
    const uint8_t *hdr = dp_fetch(r, offsets[idx], hsz, rc);
    *hsz_out = hsz;
    if (!hdr) { if (*rc == EXR_SUCCESS) *rc = EXR_ERROR_IO; return NULL; }
    *rc = dp_check_chunk(r, part_idx, idx, hdr);
    if (*rc != EXR_SUCCESS) return NULL;
    if (r->is_multipart) {
        if (dp_rd_i32(hdr) != part_idx) { *rc = EXR_ERROR_CORRUPT; return NULL; }
        hdr += 4;
    }
    return hdr;
}

exr_result exr_deep_decode_counts(exr_reader *r, exr_int_part *p,
                                  int32_t part_idx, uint32_t idx, int bw, int bh,
                                  int is_tiled, int32_t *counts_ptr,
                                  uint64_t *out_total_samples) {
    const exr_allocator *a = &r->alloc;
    const exr_header *h = &p->header;
    uint64_t off, pots;
    size_t hsz, need, bytes, i, total = 0;
    uint64_t packed_pos;
    exr_result rc = EXR_SUCCESS;

    if (idx >= p->num_chunks) return EXR_ERROR_INVALID_ARGUMENT;
    if (bw < 0 || bh < 0) return EXR_ERROR_CORRUPT;
    off = dp_offsets(p, p->num_chunks)[idx];
    const uint8_t *hdr = dp_chunk_header(r, p, part_idx, idx, is_tiled, &hsz, &rc);
    if (!hdr) return rc;
    pots = is_tiled ? dp_rd_u64(hdr + 16) : dp_rd_u64(hdr + 4);

    if (exr_sc_mul_ovf((size_t)bw, (size_t)bh, &need) ||
        exr_sc_mul_ovf(need ? need : 1, sizeof(int32_t), &bytes))
        return EXR_ERROR_CORRUPT;
    int32_t *counts = dp_i32_view(counts_ptr, need);
    if (pots > (uint64_t)SIZE_MAX || off > UINT64_MAX - (uint64_t)hsz)
        return EXR_ERROR_CORRUPT;
    uint8_t *_Owned _Nullable otab = exr_safec_malloc_u8(a, bytes);
    if (!otab) return EXR_ERROR_OUT_OF_MEMORY;
    packed_pos = off + (uint64_t)hsz;
    const uint8_t *packed = dp_fetch(r, packed_pos, (size_t)pots, &rc);
    if (!packed) {
        exr_safec_free(a, otab);
        return rc != EXR_SUCCESS ? rc : EXR_ERROR_IO;
    }
    rc = deep_decompress_counts(a, h, is_tiled, bw, bh, packed, (size_t)pots,
                                otab, bytes);
    if (rc != EXR_SUCCESS) { exr_safec_free(a, otab); return rc; }
    /* Offset table is cumulative per row (resets each row); for scanline blocks
     * bh == 1 so this is identical to a flat cumulative scan. */
    {
    int64_t rp = 0;
    for (i = 0; i < (size_t)bh; ++i) {
        if (is_tiled) rp = 0;
        size_t x;
        for (x = 0; x < (size_t)bw; ++x) {
            size_t k = i * (size_t)bw + x;
            int64_t cum = dp_rd_i32(otab + 4 * k), cnt = cum - rp;
            if (cnt < 0 || exr_sc_add_ovf(total, (size_t)cnt, &total)) {
                exr_safec_free(a, otab);
                return EXR_ERROR_CORRUPT;
            }
            counts[k] = (int32_t)cnt;
            rp = cum;
        }
    }
    }
    *out_total_samples = (uint64_t)total;
    exr_safec_free(a, otab);
    return EXR_SUCCESS;
}

exr_result exr_deep_decode_samples(exr_reader *r, exr_int_part *p,
                                   int32_t part_idx, uint32_t idx, int bw, int bh,
                                   int is_tiled, exr_buffer *chan_dst_ptr) {
    const exr_allocator *a = &r->alloc;
    const exr_header *h = &p->header;
    const exr_channel *chs = exr_sc_channels(h, exr_sc_num_channels(h));
    int nch = h->num_channels, c;
    uint64_t off, pots, psds, usds;
    size_t hsz, need, otab_bytes, sample_size = 0, soff, total = 0;
    uint64_t packed_pos;
    uint8_t *_Owned _Nullable otab = NULL;
    uint8_t *_Owned _Nullable sbuf = NULL;
    exr_result rc = EXR_SUCCESS;

    if (idx >= p->num_chunks) return EXR_ERROR_INVALID_ARGUMENT;
    if (bw < 0 || bh < 0) return EXR_ERROR_CORRUPT;
    exr_buffer *chan_dst = dp_bufs(chan_dst_ptr, exr_sc_num_channels(h));
    for (c = 0; c < nch; ++c) {
        size_t next;
        if (exr_sc_add_ovf(sample_size, exr_pixel_size(chs[c].pixel_type), &next))
            return EXR_ERROR_CORRUPT;
        sample_size = next;
    }
    off = dp_offsets(p, p->num_chunks)[idx];
    const uint8_t *hdr = dp_chunk_header(r, p, part_idx, idx, is_tiled, &hsz, &rc);
    if (!hdr) return rc;
    if (is_tiled) {
        pots = dp_rd_u64(hdr + 16);
        psds = dp_rd_u64(hdr + 24);
        usds = dp_rd_u64(hdr + 32);
    } else {
        pots = dp_rd_u64(hdr + 4);
        psds = dp_rd_u64(hdr + 12);
        usds = dp_rd_u64(hdr + 20);
    }

    /* The offset table is cumulative per row, so the block's total sample count
     * is the sum of each row's last cumulative entry (not the table's last). */
    if (exr_sc_mul_ovf((size_t)bw, (size_t)bh, &need) ||
        exr_sc_mul_ovf(need ? need : 1, sizeof(int32_t), &otab_bytes))
        return EXR_ERROR_CORRUPT;
    if (pots > (uint64_t)SIZE_MAX || psds > (uint64_t)SIZE_MAX ||
        usds > (uint64_t)SIZE_MAX || off > UINT64_MAX - (uint64_t)hsz)
        return EXR_ERROR_CORRUPT;
    otab = exr_safec_malloc_u8(a, otab_bytes);
    if (!otab) return EXR_ERROR_OUT_OF_MEMORY;
    packed_pos = off + (uint64_t)hsz;
    {
        const uint8_t *packed = dp_fetch(r, packed_pos, (size_t)pots, &rc);
        if (!packed) { if (rc == EXR_SUCCESS) rc = EXR_ERROR_IO; goto done; }
        rc = deep_decompress_counts(a, h, is_tiled, bw, bh, packed, (size_t)pots,
                                    otab, otab_bytes);
        if (rc != EXR_SUCCESS) goto done;
    }
    if (bw > 0) {
        int row;
        int32_t last = 0;
        for (row = 0; row < bh; ++row) {
            if (is_tiled) last = 0;
            int x;
            for (x = 0; x < bw; ++x) {
                int32_t cur = dp_rd_i32(otab + 4 * ((size_t)row * (size_t)bw + (size_t)x));
                if (cur < last) { rc = EXR_ERROR_CORRUPT; goto done; }
                last = cur;
            }
            if (is_tiled && exr_sc_add_ovf(total, (size_t)last, &total)) {
                rc = EXR_ERROR_CORRUPT; goto done;
            }
        }
        if (!is_tiled) total = (size_t)last;
    }
    {
        size_t expected;
        if (exr_sc_mul_ovf(total, sample_size, &expected) ||
            usds != (uint64_t)expected) {
            rc = EXR_ERROR_CORRUPT; goto done;
        }
    }

    for (c = 0; c < nch; ++c) {
        size_t required;
        if (exr_sc_mul_ovf(total, exr_pixel_size(chs[c].pixel_type), &required)) {
            rc = EXR_ERROR_CORRUPT; goto done;
        }
        if (chan_dst[c].size < required || (!dp_buf_has_data(&chan_dst[c]) && required)) {
            rc = EXR_ERROR_INVALID_ARGUMENT; goto done;
        }
    }

    sbuf = exr_safec_malloc_u8(a, (size_t)usds ? (size_t)usds : 1);
    if (!sbuf) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
    if (packed_pos > UINT64_MAX - pots) { rc = EXR_ERROR_CORRUPT; goto done; }
    {
        const uint8_t *packed = dp_fetch(r, packed_pos + pots, (size_t)psds, &rc);
        if (!packed) { if (rc == EXR_SUCCESS) rc = EXR_ERROR_IO; goto done; }
        rc = deep_decompress(a, h->compression,
                             dp_layout_cum(h, bw, bh, otab), packed,
                             (size_t)psds,
                             dp_head(sbuf, (size_t)usds ? (size_t)usds : 1, (size_t)usds),
                             (size_t)usds);
        if (rc != EXR_SUCCESS) goto done;
    }
    /* Sample data is channel-planar per scanline row (each row of the block is
     * an independent deep scanline). Scatter row by row so the per-channel
     * output stays in pixel row-major order. For scanline blocks bh == 1. */
    soff = 0;
    if (!is_tiled) {
        for (c = 0; c < nch; ++c) {
            size_t bytes = total * exr_pixel_size(chs[c].pixel_type);
            if (bytes) memcpy(dp_buf_bytes(&chan_dst[c], bytes), sbuf + soff, bytes);
            soff += bytes;
        }
        goto done;
    }
    {
        int row;
        uint64_t dest = 0; /* output sample offset (shared across channels) */
        for (row = 0; row < bh; ++row) {
            uint64_t rt = (bw > 0)
                ? (uint64_t)dp_rd_i32(otab + 4 * ((size_t)row * (size_t)bw + (size_t)(bw - 1)))
                : 0;
            for (c = 0; c < nch; ++c) {
                size_t ps = exr_pixel_size(chs[c].pixel_type);
                size_t cb = (size_t)rt * ps;
                if (cb) {
                    if (!dp_buf_has_data(&chan_dst[c])) { rc = EXR_ERROR_INVALID_ARGUMENT; goto done; }
                    memcpy(dp_buf_bytes(&chan_dst[c], chan_dst[c].size) + dest * ps,
                           sbuf + soff, cb);
                }
                soff += cb;
            }
            dest += rt;
        }
    }

done:
    exr_safec_free(a, otab);
    exr_safec_free(a, sbuf);
    return rc;
}

/* ---- deep scanline write -------------------------------------------------- */

static exr_result deep_compress(const exr_allocator *a, exr_compression comp,
                                exr_zstd_layout layout,
                                const uint8_t *__counted_by(n) src, size_t n,
                                exr_out_buf *out) {
    (void)layout; /* unused without zstd */
    switch (comp) {
    case EXR_COMPRESSION_NONE:
    case EXR_COMPRESSION_HTJ2K32:
    case EXR_COMPRESSION_HTJ2K256: {
        uint8_t *_Owned _Nullable buf = exr_safec_malloc_u8(a, n ? n : 1);
        if (!buf) return EXR_ERROR_OUT_OF_MEMORY;
        if (n) memcpy(buf, src, n);
        exr_safec_free(a, _Take(out->data));
        out->data = buf;
        out->size = n;
        return EXR_SUCCESS;
    }
    case EXR_COMPRESSION_RLE:
        return dp_rle_compress(a, src, n, out);
    case EXR_COMPRESSION_ZIP:
    case EXR_COMPRESSION_ZIPS:
        return dp_zip_compress(a, src, n, out);
    case EXR_COMPRESSION_ZSTD:
#ifdef EXR_NO_ZSTD
        return EXR_ERROR_UNSUPPORTED;
#else
        return dp_zstd_exr_compress(a, layout, src, n, out);
#endif
    default:
        return EXR_ERROR_UNSUPPORTED;
    }
}

/* Sample data of one pixel rectangle, channel-planar, gathered from the
 * part's planes through prefix[]. Returns the owned gather buffer. */
static uint8_t *_Owned _Nullable __counted_by(usamp)
deep_gather(const exr_allocator *a, const exr_part *part,
            const uint64_t *__counted_by(npix) pfx,
            const int32_t *__counted_by(npix) counts, size_t npix,
            int x0, int y0, int w, int h, size_t usamp, exr_result *rc) {
    const exr_channel *chs = exr_sc_channels(&part->header, exr_sc_num_channels(&part->header));
    int nch = part->header.num_channels, c, rr, x;
    size_t so = 0;
    (void)npix; /* bound only under Safe C */
    uint8_t *_Owned _Nullable sd = exr_safec_malloc_u8(a, usamp ? usamp : 1);
    *rc = EXR_ERROR_OUT_OF_MEMORY;
    if (!sd) return NULL;
    for (c = 0; c < nch; ++c) {
        size_t ps = exr_pixel_size(chs[c].pixel_type), plane;
        if (exr_sc_mul_ovf((size_t)part->deep_total_samples, ps, &plane)) {
            exr_safec_free(a, sd);
            *rc = EXR_ERROR_CORRUPT;
            return NULL;
        }
        const uint8_t *src = dp_cplane(part, c, plane);
        for (rr = 0; rr < h; ++rr)
            for (x = 0; x < w; ++x) {
                size_t pix = (size_t)(y0 + rr) * (size_t)part->width + (size_t)(x0 + x);
                size_t cb = (size_t)counts[pix] * ps;
                if (cb) memcpy(sd + so, src + (size_t)pfx[pix] * ps, cb);
                so += cb;
            }
    }
    *rc = EXR_SUCCESS;
    return sd;
}

/* Owning core of exr_deep_encode_block (exr_deep_api.c holds the uint8_t **
 * wrapper). On failure both outputs own nothing. */
exr_result exr_deep_encode_block_ob(const exr_allocator *a, exr_compression comp,
                                    const exr_part *part, const uint64_t *prefix,
                                    int y0, int nlines, exr_out_buf *off,
                                    uint64_t *unpacked_off_size, exr_out_buf *samp,
                                    uint64_t *unpacked_samp_size) {
    const exr_header *h = &part->header;
    const exr_channel *chs = exr_sc_channels(h, exr_sc_num_channels(h));
    int width = part->width, ymin = h->data_window.min_y, nch = h->num_channels;
    size_t sample_size = 0, notab, usamp, npix;
    uint64_t cum = 0;
    int r2, x, c;
    exr_result rc;

    for (c = 0; c < nch; ++c) {
        size_t next;
        if (exr_sc_add_ovf(sample_size, exr_pixel_size(chs[c].pixel_type), &next))
            return EXR_ERROR_CORRUPT;
        sample_size = next;
    }
    if (width < 0 || part->height < 0 ||
        exr_sc_mul_ovf((size_t)width, (size_t)part->height, &npix))
        return EXR_ERROR_CORRUPT;
    const int32_t *counts = dp_counts(part, npix);
    const uint64_t *pfx = dp_u64(prefix, npix);

    /* offset table (cumulative within the block, row-major) */
    if (exr_sc_mul_ovf((size_t)width, (size_t)nlines, &notab) ||
        exr_sc_mul_ovf(notab, sizeof(int32_t), &usamp))
        return EXR_ERROR_CORRUPT;
    uint8_t *_Owned _Nullable otab = exr_safec_malloc_u8(a, usamp ? usamp : 1);
    if (!otab) return EXR_ERROR_OUT_OF_MEMORY;
    for (r2 = 0; r2 < nlines; ++r2) {
        int row = y0 - ymin + r2;
        for (x = 0; x < width; ++x) {
            int32_t cnt = counts[(size_t)row * width + x];
            if (cnt < 0 || cum > (uint64_t)INT32_MAX - (uint64_t)cnt) {
                exr_safec_free(a, otab);
                return EXR_ERROR_INVALID_ARGUMENT;
            }
            cum += (uint64_t)cnt;
            dp_wr_i32(otab + 4 * ((size_t)r2 * width + x), (int32_t)cum);
        }
    }
    *unpacked_off_size = (uint64_t)usamp;
    rc = deep_compress(a, comp, dp_layout_table(width, nlines), otab, usamp, off);
    exr_safec_free(a, otab);
    if (rc != EXR_SUCCESS) return rc;

    /* sample data (channel-planar over the block's pixels) */
    if (cum > (uint64_t)SIZE_MAX || exr_sc_mul_ovf((size_t)cum, sample_size, &usamp)) {
        exr_safec_free(a, _Take(off->data));
        return EXR_ERROR_CORRUPT;
    }
    uint8_t *_Owned _Nullable sd =
        deep_gather(a, part, pfx, counts, npix, 0, y0 - ymin, width, nlines, usamp, &rc);
    if (sd) {
        *unpacked_samp_size = usamp;
        rc = deep_compress(a, comp,
                           dp_layout_counts(h, width, nlines, counts,
                               (size_t)(y0 - ymin) * (size_t)width,
                               (size_t)width),
                           sd, usamp, samp);
    }
    exr_safec_free(a, sd);
    if (rc != EXR_SUCCESS) exr_safec_free(a, _Take(off->data));
    return rc;
}

/* ---- deep tiled read (ONE_LEVEL / level 0) -------------------------------- */

/* Pass-2 (sample data) decompress + scatter for one deep tile. The scatter
 * target is the read-only global prefix[] sample offset; tiles cover disjoint
 * pixels, so they run in parallel with a private scratch buffer. */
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

__unsafe static exr_reader *dp_t2_reader(const deep_t2_ctx *c) {
    return __unsafe_forge_single(exr_reader *, c->r);
}
__unsafe static const exr_header *dp_t2_header(const deep_t2_ctx *c) {
    return __unsafe_forge_single(const exr_header *, c->h);
}
__unsafe static exr_part *dp_t2_out(const deep_t2_ctx *c) {
    return __unsafe_forge_single(exr_part *, c->out);
}
static exr_result *__counted_by(n)
dp_t2_rcs(const deep_t2_ctx *c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(exr_result *, c->rcs,
                                         n * sizeof(exr_result)); }
}

static const uint64_t *__counted_by(n)
dp_t2_offsets(const deep_t2_ctx *c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint64_t *, c->offsets, n * sizeof(uint64_t)); }
}
static const uint64_t *__counted_by(n)
dp_t2_prefix(const deep_t2_ctx *c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint64_t *, c->prefix, n * sizeof(uint64_t)); }
}

static void deep_t2_one(deep_t2_ctx *c, uint32_t idx) {
    exr_reader *r = dp_t2_reader(c);
    const exr_header *h = dp_t2_header(c);
    exr_part *out = dp_t2_out(c);
    const exr_allocator *a = &r->alloc;
    const uint64_t *offsets = dp_t2_offsets(c, c->nchunks);
    const uint64_t *prefix = dp_t2_prefix(c, c->npix);
    const int32_t *counts = dp_counts(out, c->npix);
    exr_result *rcs = dp_t2_rcs(c, c->nchunks);
    const exr_channel *chs = exr_sc_channels(h, exr_sc_num_channels(h));
    int txi = (int)(idx % (uint32_t)c->nxt), tyi = (int)(idx / (uint32_t)c->nxt);
    int tw = (c->tx < c->width - txi * c->tx) ? c->tx : (c->width - txi * c->tx);
    int th = (c->ty < c->height - tyi * c->ty) ? c->ty : (c->height - tyi * c->ty);
    size_t hsz = c->is_multipart ? 44 : 40;
    uint64_t off = offsets[idx], pots, psds, usds;
    exr_result rc = EXR_SUCCESS;
    int rr, x, cc;
    size_t soff = 0, tile_total = 0;
    const uint8_t *hdr = dp_fetch(r, off, hsz, &rc);
    if (!hdr) { rcs[idx] = rc != EXR_SUCCESS ? rc : EXR_ERROR_IO; return; }
    if (c->is_multipart) hdr += 4;
    pots = dp_rd_u64(hdr + 16);
    psds = dp_rd_u64(hdr + 24);
    usds = dp_rd_u64(hdr + 32);
    for (rr = 0; rr < th; ++rr)
        for (x = 0; x < tw; ++x) {
            int32_t count = counts[(size_t)(tyi * c->ty + rr) * c->width +
                                   (txi * c->tx + x)];
            if (count < 0 || exr_add_ovf(tile_total, (size_t)count, &tile_total)) {
                rcs[idx] = EXR_ERROR_CORRUPT; return;
            }
        }
    {
        size_t expected;
        if (exr_mul_ovf(tile_total, c->sample_size, &expected) ||
            usds != (uint64_t)expected) {
            rcs[idx] = EXR_ERROR_CORRUPT; return;
        }
    }
    uint8_t *_Owned _Nullable sbuf = exr_safec_malloc_u8(a, (size_t)usds ? (size_t)usds : 1);
    if (!sbuf) { rcs[idx] = EXR_ERROR_OUT_OF_MEMORY; return; }
    const uint8_t *packed = dp_fetch(r, off + hsz + pots, (size_t)psds, &rc);
    if (!packed && rc == EXR_SUCCESS) rc = EXR_ERROR_IO;
    if (rc == EXR_SUCCESS && packed)
        rc = deep_decompress(a, h->compression,
                             dp_layout_counts(h, tw, th, counts,
                                 (size_t)(tyi * c->ty) * (size_t)c->width +
                                     (size_t)(txi * c->tx),
                                 (size_t)c->width),
                             packed, (size_t)psds,
                             dp_head(sbuf, (size_t)usds ? (size_t)usds : 1, (size_t)usds),
                             (size_t)usds);
    if (rc == EXR_SUCCESS) {
        for (rr = 0; rr < th; ++rr) {
            for (cc = 0; cc < c->nch; ++cc) {
                size_t ps = exr_pixel_size(chs[cc].pixel_type);
                uint8_t *plane = dp_plane(out, cc, (size_t)out->deep_total_samples * ps);
                size_t local = 0;
                for (x = 0; x < tw; ++x) {
                    size_t pix = (size_t)(tyi * c->ty + rr) * c->width +
                                 (txi * c->tx + x);
                    int cnt = counts[pix];
                    if (cnt)
                        memcpy(plane + prefix[pix] * ps, sbuf + soff + local * ps,
                               (size_t)cnt * ps);
                    local += (size_t)cnt;
                }
                soff += local * ps;
            }
        }
    }
    exr_safec_free(a, sbuf);
    rcs[idx] = rc;
}

__unsafe static void deep_t2_job(void *vc, int job) {
    deep_t2_ctx *c = (deep_t2_ctx *)vc;
    deep_t2_one(c, (uint32_t)job + 1u); /* tile 0 done serially first */
}
/* Tiles 1..n on the thread pool (c outlives the call). */
__unsafe static void deep_t2_run(deep_t2_ctx *c, int n) {
    exr_parallel_for(exr_get_num_threads(), n, deep_t2_job, c);
}

exr_result exr_read_deep_tiled_part(exr_reader *r, exr_int_part *p,
                                    int32_t part_idx, exr_part *out) {
    const exr_allocator *a = &r->alloc;
    const exr_header *h = &p->header;
    const exr_channel *chs = exr_sc_channels(h, exr_sc_num_channels(h));
    int width = p->width, height = p->height, nch = h->num_channels;
    int tx = (int)h->tile_x_size, ty = (int)h->tile_y_size;
    int nxt, nyt, txi, tyi, c;
    size_t sample_size = 0, npix;
    size_t total = 0, owned_bytes = 0;
    uint64_t *_Owned _Nullable prefix = NULL;
    uint8_t *_Owned _Nullable otab = NULL;
    size_t otab_cap = 0;
    exr_result *_Owned _Nullable rcs = NULL; /* per-tile pass-2 result */
    exr_result rc = EXR_SUCCESS;

    if (tx <= 0 || ty <= 0 || width <= 0 || height <= 0) return EXR_ERROR_CORRUPT;
    nxt = exr_ceil_div_pos(width, tx);
    nyt = exr_ceil_div_pos(height, ty);
    for (c = 0; c < nch; ++c) {
        size_t next;
        if (exr_add_ovf(sample_size, exr_pixel_size(chs[c].pixel_type), &next))
            return EXR_ERROR_CORRUPT;
        sample_size = next;
    }
    if (sample_size == 0) return EXR_ERROR_CORRUPT;
    {
        size_t prefix_bytes, count_bytes, ptr_bytes;
        uint64_t limit = exr_reader_image_limit(r);
        if (exr_mul_ovf((size_t)width, (size_t)height, &npix) ||
            exr_mul_ovf(npix, sizeof(uint64_t), &prefix_bytes) ||
            exr_mul_ovf(npix, sizeof(int32_t), &count_bytes) ||
            exr_mul_ovf((size_t)nch, sizeof(void *), &ptr_bytes) ||
            exr_add_ovf(count_bytes, ptr_bytes, &owned_bytes))
            return EXR_ERROR_CORRUPT;
        if (limit && (uint64_t)owned_bytes > limit)
            return EXR_ERROR_LIMIT_EXCEEDED;
        prefix = dp_alloc_u64(a, npix);
    }

    out->is_deep = 1;
    rc = dp_alloc_arrays(a, out, npix, nch);
    rcs = dp_alloc_rc(a, p->num_chunks ? p->num_chunks : 1);
    if (rc != EXR_SUCCESS || !prefix || !rcs) {
        rc = EXR_ERROR_OUT_OF_MEMORY;
        goto done;
    }
    int32_t *ocounts = dp_counts_mut(out, npix);
    const uint64_t *offsets = dp_offsets(p, p->num_chunks);

    /* Pass 1: tile offset tables -> per-pixel counts. */
    for (tyi = 0; tyi < nyt; ++tyi) {
        for (txi = 0; txi < nxt; ++txi) {
            uint32_t idx = (uint32_t)tyi * nxt + txi;
            uint64_t off, pots;
            size_t hsz = r->is_multipart ? 44 : 40;
            int tw = (tx < width - txi * tx) ? tx : (width - txi * tx);
            int th = (ty < height - tyi * ty) ? ty : (height - tyi * ty);
            size_t need, otab_bytes;
            int rr, x;

            if (idx >= p->num_chunks) { rc = EXR_ERROR_CORRUPT; goto done; }
            off = offsets[idx];
            const uint8_t *hdr = dp_fetch(r, off, hsz, &rc);
            if (!hdr) { if (rc == EXR_SUCCESS) rc = EXR_ERROR_IO; goto done; }
            if (r->is_multipart) {
                if (dp_rd_i32(hdr) != part_idx) { rc = EXR_ERROR_CORRUPT; goto done; }
                hdr += 4;
            }
            if (dp_rd_i32(hdr) != txi || dp_rd_i32(hdr + 4) != tyi ||
                dp_rd_i32(hdr + 8) != 0 || dp_rd_i32(hdr + 12) != 0) {
                rc = EXR_ERROR_CORRUPT;
                goto done;
            }
            pots = dp_rd_u64(hdr + 16);
            if (exr_mul_ovf((size_t)tw, (size_t)th, &need) ||
                exr_mul_ovf(need, sizeof(int32_t), &otab_bytes)) {
                rc = EXR_ERROR_CORRUPT; goto done;
            }
            if (need > otab_cap) {
                exr_safec_free(a, _Take(otab));
                otab = exr_safec_malloc_u8(a, otab_bytes);
                if (!otab) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
                otab_cap = need;
            }
            if (!otab) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; } /* need == 0 */
            const uint8_t *packed = dp_fetch(r, off + hsz, (size_t)pots, &rc);
            if (!packed) { if (rc == EXR_SUCCESS) rc = EXR_ERROR_IO; goto done; }
            rc = deep_decompress_counts(a, h, 1, tw, th, packed, (size_t)pots,
                                        dp_head(otab, otab_cap * sizeof(int32_t), otab_bytes),
                                        otab_bytes);
            if (rc != EXR_SUCCESS) goto done;
            /* The sample-count table is cumulative per scanline row (it resets
             * at the start of each row of the tile), matching OpenEXR. */
            for (rr = 0; rr < th; ++rr) {
                uint64_t prev = 0;
                for (x = 0; x < tw; ++x) {
                    int32_t cum = dp_rd_i32(otab + 4 * ((size_t)rr * tw + x));
                    int64_t cnt = (int64_t)cum - (int64_t)prev;
                    size_t pix = (size_t)(tyi * ty + rr) * width + (txi * tx + x);
                    /* The offset table is attacker-controlled (stored verbatim
                     * for NONE); a non-monotonic row would yield negative
                     * counts -> wrapped prefix sums and heap OOB in pass 2. */
                    if (cnt < 0) { rc = EXR_ERROR_CORRUPT; goto done; }
                    ocounts[pix] = (int32_t)cnt;
                    prev = (uint64_t)cum;
                }
                if (prev > (uint64_t)SIZE_MAX ||
                    exr_add_ovf(total, (size_t)prev, &total)) {
                    rc = EXR_ERROR_CORRUPT;
                    goto done;
                }
            }
        }
    }

    { size_t i, acc = 0;
      for (i = 0; i < npix; ++i) {
          size_t next;
          prefix[i] = (uint64_t)acc;
          if (exr_add_ovf(acc, (size_t)ocounts[i], &next)) {
              rc = EXR_ERROR_CORRUPT; goto done;
          }
          acc = next;
      }
      if (acc != total) { rc = EXR_ERROR_CORRUPT; goto done; }
    }
    out->deep_total_samples = (uint64_t)total;
    for (c = 0; c < nch; ++c) {
        size_t bytes, next_owned;
        uint64_t limit = exr_reader_image_limit(r);
        if (exr_mul_ovf(total, exr_pixel_size(chs[c].pixel_type), &bytes) ||
            exr_add_ovf(owned_bytes, bytes, &next_owned)) {
            rc = EXR_ERROR_CORRUPT; goto done;
        }
        if (limit && (uint64_t)next_owned > limit) {
            rc = EXR_ERROR_LIMIT_EXCEEDED; goto done;
        }
        owned_bytes = next_owned;
        rc = dp_alloc_plane_zero(a, out, c, bytes);
        if (rc != EXR_SUCCESS) goto done;
    }
    /* Pass 2: decompress each tile's sample data and scatter it through the
     * global prefix[] offsets. Tiles cover disjoint pixels, so they run in
     * parallel with private scratch. */
    {
        uint32_t ntiles = (uint32_t)nxt * (uint32_t)nyt, ti;
        deep_t2_ctx tc;
        tc.r = r; tc.h = h; tc.offsets = dp_part_offsets(p);
        tc.prefix = prefix; tc.out = out; tc.rcs = rcs;
        tc.sample_size = sample_size; tc.is_multipart = r->is_multipart;
        tc.nch = nch; tc.width = width; tc.height = height;
        tc.tx = tx; tc.ty = ty; tc.nxt = nxt;
        tc.nchunks = p->num_chunks; tc.npix = npix;
        if (ntiles > p->num_chunks) { rc = EXR_ERROR_CORRUPT; goto done; }
        if (ntiles > 0) {
            exr_simd_init();         /* warm the half/predictor vtbl */
            deep_t2_one(&tc, 0);     /* tile 0 serially (warm codec lazy init) */
            if (EXR_OK(rcs[0]))
                deep_t2_run(&tc, (int)(ntiles - 1u));
            for (ti = 0; ti < ntiles; ++ti)
                if (!EXR_OK(rcs[ti])) { rc = rcs[ti]; goto done; }
        }
    }

done:
    exr_safec_free(a, otab);
    exr_safec_free(a, prefix);
    exr_safec_free(a, rcs);
    return rc;
}

/* Owning core of exr_deep_encode_tile (wrapper in exr_deep_api.c). */
exr_result exr_deep_encode_tile_ob(const exr_allocator *a, exr_compression comp,
                                   const exr_part *part, const uint64_t *prefix,
                                   int x0, int y0, int tile_w, int tile_h,
                                   exr_out_buf *off, uint64_t *unpacked_off_size,
                                   exr_out_buf *samp, uint64_t *unpacked_samp_size) {
    const exr_header *h = &part->header;
    const exr_channel *chs = exr_sc_channels(h, exr_sc_num_channels(h));
    int width = part->width, nch = h->num_channels;
    size_t sample_size = 0, notab, usamp, npix;
    uint64_t cum = 0;
    int rr, x, c;
    exr_result rc;

    for (c = 0; c < nch; ++c) {
        size_t next;
        if (exr_sc_add_ovf(sample_size, exr_pixel_size(chs[c].pixel_type), &next))
            return EXR_ERROR_CORRUPT;
        sample_size = next;
    }
    if (width < 0 || part->height < 0 ||
        exr_sc_mul_ovf((size_t)width, (size_t)part->height, &npix))
        return EXR_ERROR_CORRUPT;
    const int32_t *counts = dp_counts(part, npix);
    const uint64_t *pfx = dp_u64(prefix, npix);

    if (exr_sc_mul_ovf((size_t)tile_w, (size_t)tile_h, &notab) ||
        exr_sc_mul_ovf(notab, sizeof(int32_t), &usamp))
        return EXR_ERROR_CORRUPT;
    uint8_t *_Owned _Nullable otab = exr_safec_malloc_u8(a, usamp ? usamp : 1);
    if (!otab) return EXR_ERROR_OUT_OF_MEMORY;
    /* Offset table is cumulative per scanline row (resets each row), matching
     * OpenEXR; `cum` separately tracks the tile's grand total for the sample
     * buffer size below. */
    for (rr = 0; rr < tile_h; ++rr) {
        uint64_t rowcum = 0;
        for (x = 0; x < tile_w; ++x) {
            int32_t signed_cnt = counts[(size_t)(y0 + rr) * width + (x0 + x)];
            uint64_t cnt;
            if (signed_cnt < 0) { exr_safec_free(a, otab); return EXR_ERROR_INVALID_ARGUMENT; }
            cnt = (uint64_t)signed_cnt;
            if (rowcum > (uint64_t)INT32_MAX - cnt || cum > UINT64_MAX - cnt) {
                exr_safec_free(a, otab);
                return EXR_ERROR_INVALID_ARGUMENT;
            }
            rowcum += cnt;
            cum += cnt;
            dp_wr_i32(otab + 4 * ((size_t)rr * tile_w + x), (int32_t)rowcum);
        }
    }
    *unpacked_off_size = (uint64_t)usamp;
    rc = deep_compress(a, comp, dp_layout_table(tile_w, tile_h), otab, usamp, off);
    exr_safec_free(a, otab);
    if (rc != EXR_SUCCESS) return rc;
    if (off->size == usamp) {
        /* Raw fallback: pad the count table to a full nominal tile, as
         * OpenEXR's legacy deep-tile writer does on edge tiles. */
        size_t full;
        if (exr_sc_mul_ovf((size_t)h->tile_x_size, (size_t)h->tile_y_size, &full) ||
            exr_sc_mul_ovf(full, sizeof(int32_t), &full) || full < usamp) {
            exr_safec_free(a, _Take(off->data));
            return EXR_ERROR_CORRUPT;
        }
        if (full > usamp) {
            uint8_t *_Owned _Nullable padded = exr_safec_malloc_u8(a, full);
            if (!padded) {
                exr_safec_free(a, _Take(off->data));
                return EXR_ERROR_OUT_OF_MEMORY;
            }
            memset(padded, 0, full);
            uint8_t *_Owned _Nullable old = _Take(off->data);
            if (usamp && old) memcpy(padded, dp_bytes(old, usamp), usamp);
            exr_safec_free(a, old);
            off->data = padded;
            off->size = full;
        }
    }

    if (cum > (uint64_t)SIZE_MAX || exr_sc_mul_ovf((size_t)cum, sample_size, &usamp)) {
        exr_safec_free(a, _Take(off->data));
        return EXR_ERROR_CORRUPT;
    }
    uint8_t *_Owned _Nullable sd =
        deep_gather(a, part, pfx, counts, npix, x0, y0, tile_w, tile_h, usamp, &rc);
    if (sd) {
        *unpacked_samp_size = usamp;
        rc = deep_compress(a, comp,
                           dp_layout_counts(h, tile_w, tile_h, counts,
                               (size_t)y0 * (size_t)width + (size_t)x0,
                               (size_t)width),
                           sd, usamp, samp);
    }
    exr_safec_free(a, sd);
    if (rc != EXR_SUCCESS) exr_safec_free(a, _Take(off->data));
    return rc;
}

/* ---- deep mip/ripmap level generation (point subsample) ------------------- */

exr_result exr_deep_build_level(const exr_allocator *a, const exr_part *src,
                                const uint64_t *src_prefix, int lw, int lh,
                                exr_part *out) {
    int W = src->width, H = src->height, nch = src->header.num_channels, c, x, y;
    size_t npix, snpix;
    size_t total = 0;
    exr_result rc;

    { const exr_part z = {0}; *out = z; }
    if (lw <= 0 || lh <= 0 || W <= 0 || H <= 0 ||
        exr_sc_mul_ovf((size_t)lw, (size_t)lh, &npix) ||
        exr_sc_mul_ovf((size_t)W, (size_t)H, &snpix))
        return EXR_ERROR_CORRUPT;
    dp_share_header(out, src); /* shallow: channels shared, not owned */
    out->width = lw;
    out->height = lh;
    out->is_deep = 1;
    rc = dp_alloc_arrays(a, out, npix, nch);
    if (rc != EXR_SUCCESS) goto fail;
    const int32_t *scounts = dp_counts(src, snpix);
    const uint64_t *spfx = dp_u64(src_prefix, snpix);
    int32_t *ocounts = dp_counts_mut(out, npix);
    const exr_channel *chs = exr_sc_channels(&src->header, exr_sc_num_channels(&src->header));
    for (y = 0; y < lh; ++y) {
        int sy = (int)((int64_t)y * H / lh);
        if (sy >= H) sy = H - 1;
        for (x = 0; x < lw; ++x) {
            int sx = (int)((int64_t)x * W / lw), cnt;
            if (sx >= W) sx = W - 1;
            cnt = scounts[(size_t)sy * W + sx];
            if (cnt < 0 || exr_sc_add_ovf(total, (size_t)cnt, &total)) {
                rc = EXR_ERROR_CORRUPT; goto fail;
            }
            ocounts[(size_t)y * lw + x] = cnt;
        }
    }
    out->deep_total_samples = (uint64_t)total;
    for (c = 0; c < nch; ++c) {
        size_t ps = exr_pixel_size(chs[c].pixel_type);
        size_t off = 0, bytes, sbytes;
        if (exr_sc_mul_ovf(total, ps, &bytes) ||
            exr_sc_mul_ovf((size_t)src->deep_total_samples, ps, &sbytes)) {
            rc = EXR_ERROR_CORRUPT; goto fail;
        }
        rc = dp_alloc_plane(a, out, c, bytes);
        if (rc != EXR_SUCCESS) goto fail;
        uint8_t *dst = dp_plane(out, c, bytes);
        const uint8_t *sp = dp_cplane(src, c, sbytes);
        for (y = 0; y < lh; ++y) {
            int sy = (int)((int64_t)y * H / lh);
            if (sy >= H) sy = H - 1;
            for (x = 0; x < lw; ++x) {
                int sx = (int)((int64_t)x * W / lw), cnt;
                if (sx >= W) sx = W - 1;
                cnt = ocounts[(size_t)y * lw + x];
                if (cnt)
                    memcpy(dst + off * ps,
                           sp + (size_t)spfx[(size_t)sy * W + sx] * ps,
                           (size_t)cnt * ps);
                off += (size_t)cnt;
            }
        }
    }
    return EXR_SUCCESS;

fail:
    exr_deep_level_free(a, out);
    return rc;
}

/* Releases the level's deep arrays (pointer-array struct: audited). */
__unsafe void exr_deep_level_free(const exr_allocator *a, exr_part *level) {
    int c;
    if (!level) return;
    if (level->deep_images) {
        void **imgs = __unsafe_forge_bidi_indexable(void **, level->deep_images,
            exr_sc_num_channels(&level->header) * sizeof(void *));
        for (c = 0; c < level->header.num_channels; ++c)
            exr_free(a, imgs[c]);
        exr_free(a, level->deep_images);
    }
    exr_free(a, level->deep_sample_counts);
    /* header is shared with the source — do not free it */
    level->deep_images = NULL;
    level->deep_sample_counts = NULL;
}
