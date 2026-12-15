/*
 * TinyEXR - HTJ2K/JPH codec front end.
 *
 * This file implements the OpenEXR HTJ2K chunk wrapper, JPEG 2000 codestream
 * profile validation, and the HT block entropy decoder (cleanup pass). The
 * entropy decoder includes VLC/UVLC table generation, reverse/MEL/MagSgn
 * bitstream readers, quad-based VLC decoding, and coefficient reconstruction.
 * The scalar decoder handles the cleanup, significance propagation, and
 * magnitude refinement passes used by OpenEXR HTJ2K chunks. ARM builds add a
 * NEON two-quad cleanup fast path while retaining this scalar logic as the
 * reference implementation.
 *
 * Table derivation and decoder structure are derived from OpenJPH
 * (BSD-2-Clause, Aous Naman / Kakadu / UNSW). The VLC/UVLC tables match
 * ITU-T T.814 / JPEG 2000 Part 15.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_out_buf.h"
#include "exr_jph_profile.h"
#include "exr_jph_readers.h"
#include "exr_jph_entropy_reader.h"
#include "exr_jph_block.h"
#include "exr_jph_scalar.h"
#include "exr_jph_workspace.h"
#include "exr_jph_writer.h"
#include "exr_jph_packet_encode.h"
#include "exr_safec_helpers.h"

#include <limits.h>

typedef struct {
    JphBuffer_decode_record records;
    size_t count;
    size_t tile_offset;
    exr_jph_gpu_block_decode_fn _Nullable gpu_fn;
    void *_Unchecked _Nullable gpu_user;
} JphCollectState;

static exr_result jph_decode_codeblock(const exr_allocator *a, const JphProfile *jp,
    JphPlanes *planes, JphDecodeWorkspace *ws, const JphHtTables *htab,
    int use_avx2, const JphCodeblockSeg *seg,
    const uint8_t *__counted_by(size) data, size_t size);
static exr_result jph_collect_codeblock(const exr_allocator *a, const JphProfile *jp,
    const JphPlanes *planes, JphCollectState *collect, const JphCodeblockSeg *seg,
    size_t offset, size_t size);

typedef struct exr_jph_context_state {
    JphDecodeWorkspace decode_ws;
    JphPlanes planes;
    JphBuffer_precinct precincts;
    JphCodeblockList codeblocks;
    exr_jph_tag_tree inc_tree;
    exr_jph_tag_tree mmsb_tree;
    JphPlanes enc_planes;
    JphCodeblockList deferred; /* blocks decoded after the packets are parsed */
    /* int32 planes are not cleared up front: every decoded block stores its
     * whole area, and the packet parser zeroes the blocks it skips. */
    int lazy_zero;
    JphBuffer_i32 enc_temp;   /* forward wavelet temporary plane */
    JphBuffer_u8 enc_out;     /* codestream before its exact-size copy */
} JphContextState;

/* Safe C 0.5.14: these nested owning aggregates are zeroed through a
 * pointer (`= {0}` has no ownership rule there, and an owning struct cannot
 * be returned by value). */
__unsafe static inline void jph_context_state_init(JphContextState *s) {
    *s = (JphContextState){0};
}

/* Convert the legacy codec context's borrowed fields at the boundary. */
__unsafe static const exr_allocator *_Static jph_default_allocator(void) {
    static const exr_allocator empty = {0};
    const exr_allocator *a = exr_default_allocator();
    return a ? a : &empty;
}

static const exr_allocator *jph_allocator(const exr_allocator *_Nullable a) {
    return a ? a : jph_default_allocator();
}

static const exr_allocator *jph_cached_allocator(const exr_context *ctx) {
    return &ctx->alloc;
}

static const exr_channel *_Nullable __counted_by_or_null(count)
jph_channels(const exr_channel *_Nullable __counted_by_or_null(n) chs, int32_t n,
             size_t count) {
    if (n < 0 || (size_t)n != count) return NULL;
    return chs;
}

static int jph_add_ovf(size_t a, size_t b, size_t *sum) {
    return exr_add_ovf(a, b, sum);
}

static int jph_mul_ovf(size_t a, size_t b, size_t *product) {
    return exr_mul_ovf(a, b, product);
}

__unsafe static exr_result jph_uncompressed_size(
    const exr_channel *__counted_by(count) channels, int32_t count,
    JphPixelWindow window, size_t *size) {
    return exr_block_uncompressed_size(channels, count, window.x, window.y,
                                       window.width, window.lines, size);
}

static exr_result jph_validate_siz_component(const exr_codec_ctx *ctx,
                                             const JphProfile *jp,
                                             const uint16_t *__counted_by(map_count) map, size_t map_count,
                                             uint16_t c) {
    const exr_channel *ch;
    const JphComponent *components = jp->components;
    if (!components || c >= jp->csiz || c >= map_count) return EXR_ERROR_CORRUPT;
    uint16_t file_c = map[c];
    uint32_t bit_depth = (uint32_t)(components[c].ssiz & 0x7fu) + 1u;
    int is_signed = (components[c].ssiz & 0x80u) != 0;
    uint32_t want_bits, want_signed, recon_w, recon_h;

    const exr_channel *channels = jph_channels(ctx->channels, ctx->num_channels, map_count);
    if (!channels || file_c >= map_count) return EXR_ERROR_CORRUPT;
    ch = &channels[file_c];
    want_bits = (ch->pixel_type == EXR_PIXEL_HALF) ? 16u : 32u;
    want_signed = (ch->pixel_type == EXR_PIXEL_UINT) ? 0u : 1u;
    if (bit_depth != want_bits || (uint32_t)is_signed != want_signed)
        return EXR_ERROR_UNSUPPORTED;
    if (components[c].xrsiz == 0 || components[c].yrsiz == 0) return EXR_ERROR_CORRUPT;
    if ((int32_t)components[c].xrsiz != ch->x_sampling ||
        (int32_t)components[c].yrsiz != ch->y_sampling)
        return EXR_ERROR_UNSUPPORTED;

    recon_w = jph_divceil_u32(jp->xsiz, components[c].xrsiz) -
              jph_divceil_u32(jp->xosiz, components[c].xrsiz);
    recon_h = jph_divceil_u32(jp->ysiz, components[c].yrsiz) -
              jph_divceil_u32(jp->yosiz, components[c].yrsiz);
    {
        int32_t chunk_w = exr_num_samples(ctx->x,
                                           (int64_t)ctx->x + ctx->width - 1,
                                           ch->x_sampling);
        int32_t chunk_h = exr_num_samples(ctx->y,
                                           (int64_t)ctx->y + ctx->num_lines - 1,
                                           ch->y_sampling);
        if (chunk_w < 0 || chunk_h < 0) return EXR_ERROR_CORRUPT;
        if ((int32_t)recon_w != chunk_w || (int32_t)recon_h != chunk_h)
            return EXR_ERROR_CORRUPT;
    }
    return EXR_SUCCESS;
}



static uint32_t jph_band_quant_index(uint32_t res, uint32_t band) {
    return res ? (res - 1u) * 3u + band : 0u;
}

static exr_result jph_band_kmax(const JphProfile *jp, uint32_t comp,
                                uint32_t res, uint32_t band,
                                uint32_t *out_kmax) {
    uint32_t idx, expn, bits, count, guard;
    const uint8_t *exps;
    if (!jp || !out_kmax) return EXR_ERROR_CORRUPT;
    /* Per-component QCC overrides the default QCD when present. */
    if (jp->components && comp < (uint32_t)jp->csiz && jp->components[comp].qcc_count) {
        exps = jp->components[comp].qcc_exp;
        count = jp->components[comp].qcc_count;
        guard = jp->components[comp].qcc_guard_bits;
    } else {
        exps = jp->qcd_exp;
        count = jp->qcd_count;
        guard = jp->qcd_guard_bits;
    }
    if (count == 0) return EXR_ERROR_CORRUPT;
    idx = jph_band_quant_index(res, band);
    if (idx >= count) idx = count - 1u;
    expn = (uint32_t)(exps[idx] >> 3);
    bits = expn ? expn - 1u : 0u;
    *out_kmax = bits + guard;
    return EXR_SUCCESS;
}

static JphSize jph_component_size(const JphProfile *jp, uint32_t comp) {
    JphSize s = {0};
    const JphComponent *components = jp->components;
    if (!components || comp >= jp->csiz) return s;
    s.w = jph_divceil_u32(jp->xsiz, components[comp].xrsiz) -
          jph_divceil_u32(jp->xosiz, components[comp].xrsiz);
    s.h = jph_divceil_u32(jp->ysiz, components[comp].yrsiz) -
          jph_divceil_u32(jp->yosiz, components[comp].yrsiz);
    return s;
}


static exr_result jph_build_band_geoms(const JphProfile *jp, uint32_t comp,
                                       uint32_t res, JphBandGeom bands[4],
                                       JphSize *out_res_size) {
    JphSize comp_size = jph_component_size(jp, comp);
    JphSize rs = jph_resolution_size(comp_size, jp->num_decomps, res);
    uint32_t b;
    memset(bands, 0, sizeof(JphBandGeom) * 4u);
    if (out_res_size) *out_res_size = rs;

    if (res == 0u) {
        bands[0].w = rs.w;
        bands[0].h = rs.h;
        bands[0].cb_w = 128u;
        bands[0].cb_h = 32u;
        bands[0].exists = (rs.w != 0u && rs.h != 0u);
        return jph_band_kmax(jp, comp, 0, 0, &bands[0].kmax);
    }

    bands[1].w = rs.w >> 1u;
    bands[1].h = (rs.h + 1u) >> 1u;
    bands[2].w = (rs.w + 1u) >> 1u;
    bands[2].h = rs.h >> 1u;
    bands[3].w = rs.w >> 1u;
    bands[3].h = rs.h >> 1u;
    for (b = 1; b < 4; ++b) {
        bands[b].cb_w = 128u;
        bands[b].cb_h = 32u;
        bands[b].exists = (bands[b].w != 0u && bands[b].h != 0u);
        if (bands[b].exists) {
            exr_result rc = jph_band_kmax(jp, comp, res, b, &bands[b].kmax);
            if (rc != EXR_SUCCESS) return rc;
        }
    }
    return EXR_SUCCESS;
}

static uint32_t jph_subband_project(uint32_t v, uint32_t offset) {
    if (v <= offset) return 0;
    return (v - offset + 1u) >> 1u;
}

static exr_result jph_subband_origin(const JphCodeblockSeg *seg,
                                     const JphBandGeom *band,
                                     const JphPlane *plane,
                                     uint32_t num_decomps,
                                     uint32_t *out_row_off,
                                     uint32_t *out_col_off);

/* Zero the band area [x0,x1) x [y0,y1) of a code block the packet skips, in
 * an int32 plane that was not cleared up front. int64 planes are. */
static exr_result jph_zero_skipped_block(const JphProfile *jp, JphPlanes *planes,
    int lazy_zero, uint32_t comp, uint32_t res, uint32_t b, const JphBandGeom *band,
    JphSize rs, uint64_t x0, uint64_t y0, uint64_t x1, uint64_t y1) {
    JphPlane *list = planes->data;
    if (!lazy_zero) return EXR_SUCCESS;
    if (!list || comp >= planes->count) return EXR_ERROR_CORRUPT;
    JphPlane *plane = &list[comp];
    int32_t *d32 = plane->d32.data;
    if (!d32) return EXR_SUCCESS;
    if (x1 > band->w) x1 = band->w;
    if (y1 > band->h) y1 = band->h;
    if (x0 >= x1 || y0 >= y1) return EXR_SUCCESS;
    JphCodeblockSeg seg;
    memset(&seg, 0, sizeof(seg));
    seg.comp = comp;
    seg.res = res;
    seg.band = b;
    seg.x0 = (uint32_t)x0;
    seg.y0 = (uint32_t)y0;
    seg.width = (uint32_t)(x1 - x0);
    seg.height = (uint32_t)(y1 - y0);
    seg.band_geom = *band;
    if (res != 0u) {
        seg.plane_row_off = b >= 2u ? (rs.h + 1u) >> 1u : 0u;
        seg.plane_col_off = (b & 1u) ? (rs.w + 1u) >> 1u : 0u;
    }
    uint32_t row, col;
    exr_result rc = jph_subband_origin(&seg, band, plane, jp->num_decomps, &row, &col);
    if (rc != EXR_SUCCESS) return rc;
    for (uint32_t y = 0; y < seg.height; ++y) {
        size_t off = (size_t)(row + seg.y0 + y) * plane->w + (col + seg.x0);
        if (off > plane->d32.capacity || seg.width > plane->d32.capacity - off)
            return EXR_ERROR_CORRUPT;
        memset(d32 + off, 0, (size_t)seg.width * sizeof(int32_t));
    }
    return EXR_SUCCESS;
}

/* Every code block of bands b0..3 of this precinct, for an empty packet. */
static exr_result jph_zero_skipped_precinct(const JphProfile *jp, JphPlanes *planes,
    int lazy_zero, uint32_t comp, uint32_t res, uint32_t b0, const JphBandGeom *__counted_by(4) bands,
    const JphBandWindow *__counted_by(4) windows, JphSize rs) {
    for (uint32_t b = b0; b < 4u; ++b) {
        if (!bands[b].exists || !bands[b].cb_w || !bands[b].cb_h ||
            windows[b].bx1 <= windows[b].bx0 || windows[b].by1 <= windows[b].by0)
            continue;
        uint64_t x0 = (uint64_t)(windows[b].bx0 / bands[b].cb_w) * bands[b].cb_w;
        uint64_t y0 = (uint64_t)(windows[b].by0 / bands[b].cb_h) * bands[b].cb_h;
        uint64_t x1 = (uint64_t)jph_divceil_u32(windows[b].bx1, bands[b].cb_w) * bands[b].cb_w;
        uint64_t y1 = (uint64_t)jph_divceil_u32(windows[b].by1, bands[b].cb_h) * bands[b].cb_h;
        exr_result rc = jph_zero_skipped_block(jp, planes, lazy_zero, comp, res, b,
                                               &bands[b], rs, x0, y0, x1, y1);
        if (rc != EXR_SUCCESS) return rc;
    }
    return EXR_SUCCESS;
}

static exr_result jph_parse_precinct_packet(const exr_allocator *a,
                                            const JphProfile *jp,
                                            uint32_t comp, uint32_t res,
                                            uint32_t precinct_x,
                                            uint32_t precinct_y,
                                            exr_jph_bitreader *br,
                                            JphContextState *state,
                                            const JphHtTables *htab, int use_avx2,
                                            JphCollectState *_Nullable collect,
                                            int defer) {
    enum { JPH_PREC_LOG = 15 };
    JphBandGeom bands[4];
    JphBandWindow windows[4];
    JphSize rs = {0, 0};
    JphPrecinctState *precinct_state = NULL;
    JphCodeblockList *codeblocks = &state->codeblocks;
    int saw_nonempty_band = 0;
    int windows_cached = 0;
    uint32_t b;
    exr_result rc;

    state->codeblocks.count = 0;
    if (state->precincts.data) {
        precinct_state = state->precincts.data +
                         (size_t)comp * (jp->num_decomps + 1u) + res;
        if (precinct_state->bands_valid) {
            rs = precinct_state->res_size;
            memcpy(bands, precinct_state->bands, sizeof(bands));
        }
    }
    if (!precinct_state || !precinct_state->bands_valid) {
        rc = jph_build_band_geoms(jp, comp, res, bands, &rs);
        if (rc != EXR_SUCCESS) return rc;
        if (precinct_state) {
            precinct_state->res_size = rs;
            memcpy(precinct_state->bands, bands, sizeof(bands));
            precinct_state->bands_valid = 1u;
        }
    }

    if (precinct_state && precinct_state->windows_valid &&
        precinct_state->window_x == precinct_x &&
        precinct_state->window_y == precinct_y) {
        memcpy(windows, precinct_state->windows, sizeof(windows));
        windows_cached = 1;
    }
    if (!windows_cached) {
        for (b = 0; b < 4u; ++b) {
            JphBandWindow w = {0, 0, 0, 0};
            if (bands[b].exists) {
                uint32_t p0x = precinct_x << JPH_PREC_LOG;
                uint32_t p0y = precinct_y << JPH_PREC_LOG;
                uint32_t p1x = p0x + (1u << JPH_PREC_LOG);
                uint32_t p1y = p0y + (1u << JPH_PREC_LOG);
                if (p0x > rs.w) p0x = rs.w;
                if (p0y > rs.h) p0y = rs.h;
                if (p1x > rs.w) p1x = rs.w;
                if (p1y > rs.h) p1y = rs.h;
                if (res == 0u) {
                    w.bx0 = p0x;
                    w.bx1 = p1x;
                    w.by0 = p0y;
                    w.by1 = p1y;
                } else {
                    w.bx0 = jph_subband_project(p0x, b & 1u);
                    w.bx1 = jph_subband_project(p1x, b & 1u);
                    w.by0 = jph_subband_project(p0y, b >> 1u);
                    w.by1 = jph_subband_project(p1y, b >> 1u);
                }
                if (w.bx1 > bands[b].w) w.bx1 = bands[b].w;
                if (w.by1 > bands[b].h) w.by1 = bands[b].h;
            }
            windows[b] = w;
        }
        if (precinct_state) {
            memcpy(precinct_state->windows, windows, sizeof(windows));
            precinct_state->window_x = precinct_x;
            precinct_state->window_y = precinct_y;
            precinct_state->windows_valid = 1u;
        }
    }

    for (b = 0; b < 4; ++b) {
        uint32_t bx0, bx1, by0, by1;
        uint32_t cbx0, cbx1, cby0, cby1, cbw, cbh, x, y;
        exr_jph_tag_tree *inc_tree = &state->inc_tree;
        exr_jph_tag_tree *mmsb_tree = &state->mmsb_tree;

        if (!bands[b].exists) continue;
        bx0 = windows[b].bx0;
        bx1 = windows[b].bx1;
        by0 = windows[b].by0;
        by1 = windows[b].by1;
        if (bx1 <= bx0 || by1 <= by0) continue;

        cbx0 = bx0 / bands[b].cb_w;
        cbx1 = jph_divceil_u32(bx1, bands[b].cb_w);
        cby0 = by0 / bands[b].cb_h;
        cby1 = jph_divceil_u32(by1, bands[b].cb_h);
        cbw = cbx1 - cbx0;
        cbh = cby1 - cby0;
        if (cbw == 0u || cbh == 0u) continue;

        if (!saw_nonempty_band) {
            uint32_t packet_present = 0;
            rc = exr_jph_bitreader_read(br, 1, &packet_present);
            if (rc != EXR_SUCCESS) return rc;
            if (!packet_present) {
                rc = jph_zero_skipped_precinct(jp, &state->planes, state->lazy_zero, comp,
                                               res, b, bands, windows, rs);
                if (rc != EXR_SUCCESS) return rc;
                return jph_bitreader_terminate_packet(br);
            }
            saw_nonempty_band = 1;
        }

        rc = jph_tag_tree_prepare(a, inc_tree, cbw, cbh);
        if (rc != EXR_SUCCESS) goto band_done;
        rc = jph_tag_tree_prepare(a, mmsb_tree, cbw, cbh);
        if (rc != EXR_SUCCESS) goto band_done;

        for (y = 0; y < cbh; ++y) {
            for (x = 0; x < cbw; ++x) {
                uint32_t inc = 0, missing = 0, raw = 0, active = 0, groups = 0;
                uint32_t lengths[2] = {0, 0};
                uint32_t cb_global_x, cb_global_y;
                uint64_t cb_px0, cb_px1, cb_py0, cb_py1;
                JphCodeblockSeg seg;

                size_t path[EXR_JPH_TAGTREE_MAX_LEVELS];
                uint32_t xs[EXR_JPH_TAGTREE_MAX_LEVELS];
                uint32_t ys[EXR_JPH_TAGTREE_MAX_LEVELS];
                uint32_t level;

                /* Both trees have identical geometry. Build their shared
                 * root-to-leaf path once instead of deriving it twice. */
                xs[0] = x;
                ys[0] = y;
                for (level = 1u; level < inc_tree->num_levels; ++level) {
                    xs[level] = xs[level - 1u] >> 1u;
                    ys[level] = ys[level - 1u] >> 1u;
                }
                for (level = inc_tree->num_levels; level > 0u; --level) {
                    uint32_t li = level - 1u;
                    path[li] = inc_tree->offset[li] +
                               (size_t)ys[li] * inc_tree->width[li] + xs[li];
                }

                rc = jph_packet_tag_tree_decode_path(inc_tree, br, path, 1,
                                                     &inc);
                if (rc != EXR_SUCCESS) goto band_done;
                if (inc >= 1u) {
                    uint64_t sx0 = (uint64_t)(cbx0 + x) * bands[b].cb_w;
                    uint64_t sy0 = (uint64_t)(cby0 + y) * bands[b].cb_h;
                    rc = jph_zero_skipped_block(jp, &state->planes, state->lazy_zero, comp,
                                                res, b, &bands[b], rs, sx0,
                                                sy0, sx0 + bands[b].cb_w,
                                                sy0 + bands[b].cb_h);
                    if (rc != EXR_SUCCESS) goto band_done;
                    continue;
                }

                rc = jph_packet_tag_tree_decode_path(
                    mmsb_tree, br, path, bands[b].kmax + 1u, &missing);
                if (rc != EXR_SUCCESS) goto band_done;
                if (missing > bands[b].kmax) {
                    rc = EXR_ERROR_CORRUPT;
                    goto band_done;
                }
                rc = exr_jph_packet_read_pass_count(br, &raw, &active, &groups);
                (void)raw;
                if (rc != EXR_SUCCESS) goto band_done;
                if (groups > bands[b].kmax - missing) {
                    rc = EXR_ERROR_CORRUPT;
                    goto band_done;
                }
                rc = exr_jph_packet_read_pass_lengths(br, active, groups,
                                                      lengths);
                if (rc != EXR_SUCCESS) goto band_done;

                cb_global_x = cbx0 + x;
                cb_global_y = cby0 + y;
                cb_px0 = (uint64_t)cb_global_x * bands[b].cb_w;
                cb_py0 = (uint64_t)cb_global_y * bands[b].cb_h;
                cb_px1 = cb_px0 + bands[b].cb_w;
                cb_py1 = cb_py0 + bands[b].cb_h;
                if (cb_px0 >= bands[b].w || cb_py0 >= bands[b].h) {
                    rc = EXR_ERROR_CORRUPT;
                    goto band_done;
                }
                if (cb_px1 > bands[b].w) cb_px1 = bands[b].w;
                if (cb_py1 > bands[b].h) cb_py1 = bands[b].h;
                if (cb_px1 <= cb_px0 || cb_py1 <= cb_py0 ||
                    cb_px1 - cb_px0 > UINT32_MAX ||
                    cb_py1 - cb_py0 > UINT32_MAX) {
                    rc = EXR_ERROR_CORRUPT;
                    goto band_done;
                }
                seg.missing_msbs = missing;
                seg.active_passes = active;
                seg.length0 = lengths[0];
                seg.length1 = lengths[1];
                seg.comp = comp;
                seg.res = res;
                seg.band = b;
                seg.x0 = (uint32_t)cb_px0;
                seg.y0 = (uint32_t)cb_py0;
                seg.width = (uint32_t)(cb_px1 - cb_px0);

                seg.height = (uint32_t)(cb_py1 - cb_py0);
                seg.band_geom = bands[b];
                if (res == 0u) {
                    seg.plane_row_off = 0u;
                    seg.plane_col_off = 0u;
                } else if (b == 1u) {
                    seg.plane_row_off = 0u;
                    seg.plane_col_off = (rs.w + 1u) >> 1u;
                } else if (b == 2u) {
                    seg.plane_row_off = (rs.h + 1u) >> 1u;
                    seg.plane_col_off = 0u;
                } else {
                    seg.plane_row_off = (rs.h + 1u) >> 1u;
                    seg.plane_col_off = (rs.w + 1u) >> 1u;
                }
                rc = jph_codeblock_list_append(a, codeblocks, seg);
                if (rc != EXR_SUCCESS) goto band_done;
            }
        }

band_done:
        if (rc != EXR_SUCCESS) goto done;
    }

    if (!saw_nonempty_band) {
        uint32_t bit = 0;
        rc = exr_jph_bitreader_read(br, 1, &bit);
        if (rc != EXR_SUCCESS) goto done;
    }
    rc = jph_bitreader_terminate_packet(br);
    if (rc != EXR_SUCCESS) goto done;
    const JphCodeblockSeg *items = codeblocks->items;
    const uint8_t *data = br->data;
    if (codeblocks->count && (!items || !data || br->pos > br->size)) {
        rc = EXR_ERROR_CORRUPT;
        goto done;
    }
    for (size_t i = 0; items && data && i < codeblocks->count; ++i) {
        size_t total;
        const JphCodeblockSeg *seg = &items[i];
        if (jph_add_ovf((size_t)seg->length0, (size_t)seg->length1, &total)) {
            rc = EXR_ERROR_CORRUPT;
            goto done;
        }
        if ((br->size - br->pos) < total) {
            rc = EXR_ERROR_CORRUPT;
            goto done;
        }
        rc = jph_validate_ht_codeblock_segments(data + br->pos, total,
                                                seg->missing_msbs,
                                                seg->active_passes,
                                                seg->length0, seg->length1,
                                                seg->width, seg->height);
        if (rc != EXR_SUCCESS) goto done;
        if (collect) {
            rc = jph_collect_codeblock(a, jp, &state->planes, collect, seg, br->pos, total);
        } else if (defer) {
            JphCodeblockSeg later = *seg;
            later.data_offset = br->pos;
            later.data_size = total;
            rc = jph_codeblock_list_append(a, &state->deferred, later);
        } else
            rc = jph_decode_codeblock(a, jp, &state->planes, &state->decode_ws, htab, use_avx2, seg,
                                      data + br->pos, total);
        if (rc != EXR_SUCCESS) goto done;
        br->pos += total;
    }
    rc = EXR_SUCCESS;

done:
    return rc;
}

static exr_result jph_init_precinct_states(const JphProfile *jp,
                                           JphPrecinctState *__counted_by(count) states, size_t count) {
    enum { JPH_PREC_LOG = 15 };
    uint32_t c, r;
    if (!jp || !states || (size_t)jp->csiz * (jp->num_decomps + 1u) > count)
        return EXR_ERROR_INVALID_ARGUMENT;
    for (c = 0; c < jp->csiz; ++c) {
        JphSize comp_size = jph_component_size(jp, c);
        for (r = 0; r <= jp->num_decomps; ++r) {
            JphSize rs = jph_resolution_size(comp_size, jp->num_decomps, r);
            JphPrecinctState *st = states + (size_t)c * (jp->num_decomps + 1u) + r;
            st->num_w = jph_divceil_u32(rs.w, 1u << JPH_PREC_LOG);
            st->num_h = jph_divceil_u32(rs.h, 1u << JPH_PREC_LOG);
            st->cur_x = 0;
            st->cur_y = 0;
            st->bands_valid = 0u;
            st->windows_valid = 0u;
        }
    }
    return EXR_SUCCESS;
}

static int jph_precinct_top_left(const JphProfile *jp, uint32_t comp,
                                 uint32_t res, const JphPrecinctState *st,
                                 uint64_t *out_x, uint64_t *out_y) {
    enum { JPH_PREC_LOG = 15 };
    uint64_t down_x, down_y;
    const JphComponent *components = jp->components;
    if (!components || comp >= jp->csiz || res > jp->num_decomps) return 0;
    if (!st || st->cur_y >= st->num_h || st->cur_x >= st->num_w) return 0;
    down_x = (uint64_t)components[comp].xrsiz << (jp->num_decomps - res);
    down_y = (uint64_t)components[comp].yrsiz << (jp->num_decomps - res);
    *out_x = down_x * ((uint64_t)st->cur_x << JPH_PREC_LOG);
    *out_y = down_y * ((uint64_t)st->cur_y << JPH_PREC_LOG);
    return 1;
}

static void jph_advance_precinct(JphPrecinctState *st) {
    if (++st->cur_x >= st->num_w) {
        st->cur_x = 0;
        st->cur_y++;
    }
}

/* The legacy context keeps the idle states. Take one (NULL when there is
 * none) under its lock: chunk workers share the context. */
__unsafe static JphContextState *_Owned _Nullable jph_context_take(exr_context *ctx) {
    JphContextState *state = NULL;
    exr_input_lock(&ctx->jph_lock);
    if (ctx->jph_count > 0 && ctx->jph_count <= EXR_JPH_STATE_SLOTS) {
        state = ctx->jph_state[--ctx->jph_count];
        ctx->jph_state[ctx->jph_count] = NULL;
    }
    exr_input_unlock(&ctx->jph_lock);
    return state;
}


__unsafe static int jph_is_default_allocator(const exr_allocator *a) {
    const exr_allocator *d = exr_default_allocator();
    return d && a->alloc == d->alloc && a->free == d->free && a->user == d->user;
}

/* Where a codec call keeps its state: the process cache for a reader's own
 * context, else the context itself. */
__unsafe static exr_context *jph_cache_home(exr_context *ctx, const exr_allocator *a) {
    if (ctx->reader_owned && jph_is_default_allocator(a)) return exr_jph_shared_cache();
    return ctx;
}

/* The process cache for a save without a context, if the allocator allows. */
__unsafe static exr_context *_Nullable jph_save_cache(const exr_allocator *a) {
    return jph_is_default_allocator(a) ? exr_jph_shared_cache() : NULL;
}

__unsafe static int32_t jph_cache_limit(const exr_context *ctx) {
    if (ctx != exr_jph_shared_cache()) return EXR_JPH_STATE_SLOTS;
    int n = exr_get_num_threads();
    if (n < 1) n = 1;
    if (n > EXR_JPH_STATE_SLOTS) n = EXR_JPH_STATE_SLOTS;
    return (int32_t)n;
}

/* Context and codec allocators can be copies of the same callback pair.
 * Do not cache buffers whose owning allocator differs from the context. */
__unsafe static int jph_context_can_cache(const exr_context *ctx, const exr_allocator *a) {
    if (ctx == exr_jph_shared_cache()) return 1; /* chosen for the default allocator */
    return ctx->alloc.alloc == a->alloc && ctx->alloc.free == a->free &&
           ctx->alloc.user == a->user;
}

__unsafe static JphContextState *_Owned _Nullable jph_context_new(const exr_allocator *a) {
    return (JphContextState *)exr_calloc(a, 1, sizeof(JphContextState));
}

static JphContextState *_Owned _Nullable jph_context_acquire(exr_context *ctx,
    const exr_allocator *a) {
    JphContextState *_Owned _Nullable state = jph_context_take(ctx);
    if (state) return state;
    return jph_context_new(a);
}

/* Keep an idle state; hands it back when the list is full. */
__unsafe static JphContextState *_Owned _Nullable jph_context_give(
    exr_context *ctx, JphContextState *_Owned state) {
    JphContextState *rest = state;
    exr_input_lock(&ctx->jph_lock);
    if (ctx->jph_count >= 0 && ctx->jph_count < jph_cache_limit(ctx)) {
        ctx->jph_state[ctx->jph_count++] = state;
        rest = NULL;
    }
    exr_input_unlock(&ctx->jph_lock);
    return rest;
}

__unsafe static void jph_context_free_shell(const exr_allocator *a,
    JphContextState *_Owned state) {
    exr_free(a, state);
}

static void jph_context_clear(const exr_allocator *a, JphContextState *_Empties state) {
    jph_decode_workspace_free(a, &state->decode_ws);
    jph_planes_free(a, &state->planes);
    jph_planes_free(a, &state->enc_planes);
    jph_buffer_free_i32(a, &state->enc_temp);
    jph_buffer_free_u8(a, &state->enc_out);
    jph_buffer_free_precinct(a, &state->precincts);
    jph_codeblock_list_free(a, &state->codeblocks);
    jph_codeblock_list_free(a, &state->deferred);
    exr_jph_tag_tree_free(a, &state->inc_tree);
    exr_jph_tag_tree_free(a, &state->mmsb_tree);
}

void exr_jph_context_free(exr_context *ctx) {
    if (!ctx) return;
    const exr_allocator *a = jph_cached_allocator(ctx);
    for (;;) {
        JphContextState *_Owned _Nullable state = jph_context_take(ctx);
        if (!state) return;
        jph_context_clear(a, state);
        jph_context_free_shell(a, state);
    }
}

/* Return a state to the context, or free it when the context keeps enough. */
static void jph_context_restore(exr_context *ctx, const exr_allocator *a,
    JphContextState *_Owned state) {
    JphContextState *_Owned _Nullable rest = jph_context_give(ctx, state);
    if (rest) {
        jph_context_clear(a, rest);
        jph_context_free_shell(a, rest);
    }
}

/* A component of a HALF channel decodes into int32 coefficients, any other
 * into int64. With the color transform on, components 0..2 share one type
 * (int64 unless all three are HALF). */
static int jph_component_i32(const JphProfile *jp,
    const exr_channel *__counted_by(count) channels,
    const uint16_t *__counted_by(count) map, size_t count, size_t c) {
    if (jp->mc_trans && c < 3u && count >= 3u) {
        for (size_t k = 0; k < 3u; ++k)
            if (map[k] >= count || channels[map[k]].pixel_type != EXR_PIXEL_HALF)
                return 0;
        return 1;
    }
    return c < count && map[c] < count && channels[map[c]].pixel_type == EXR_PIXEL_HALF;
}

static exr_result jph_prepare_component_planes(const exr_allocator *a,
    const JphProfile *jp, const exr_channel *__counted_by(count) channels,
    const uint16_t *__counted_by(count) map, size_t count, JphPlanes *planes,
    int lazy_zero) {
    exr_result rc = jph_planes_reserve(a, planes, jp->csiz);
    if (rc != EXR_SUCCESS) return rc;
    JphPlane *list = planes->data;
    if (!list) return EXR_ERROR_OUT_OF_MEMORY;
    for (uint16_t c = 0; c < jp->csiz; ++c) {
        JphSize size = jph_component_size(jp, c);
        int i32 = jph_component_i32(jp, channels, map, count, c);
        rc = jph_plane_prepare_ex(a, &list[c], size, i32, !(i32 && lazy_zero));
        if (rc != EXR_SUCCESS) return rc;
#if defined(EXR_JPH_POISON_PLANES)
        /* Test builds: a sample the lazy zeroing misses shows up in the output. */
        if (i32 && lazy_zero && list[c].d32.data)
            for (size_t k = 0; k < list[c].d32.capacity; ++k) list[c].d32.data[k] = 0x5a5a5a5a;
#endif
    }
    return EXR_SUCCESS;
}

/* HALF channels get int32 planes (K_max 20); FLOAT and UINT get int64. */
static exr_result jph_prepare_encode_planes(const exr_codec_ctx *ctx,
    const exr_allocator *a, JphPlanes *planes) {
    if (ctx->num_channels <= 0 || ctx->num_channels > UINT16_MAX)
        return EXR_ERROR_INVALID_ARGUMENT;
    exr_result rc = jph_planes_reserve(a, planes, (size_t)ctx->num_channels);
    if (rc != EXR_SUCCESS) return rc;
    JphPlane *list = planes->data;
    if (!list) return EXR_ERROR_OUT_OF_MEMORY;
    const exr_channel *channels = jph_channels(ctx->channels, ctx->num_channels, (size_t)ctx->num_channels);
    if (!channels) return EXR_ERROR_INVALID_ARGUMENT;
    int64_t x_end = (int64_t)ctx->x + ctx->width - 1;
    int64_t y_end = (int64_t)ctx->y + ctx->num_lines - 1;
    for (int32_t c = 0; c < ctx->num_channels; ++c) {
        const exr_channel *channel = &channels[c];
        int xs = channel->x_sampling > 0 ? channel->x_sampling : 1;
        int ys = channel->y_sampling > 0 ? channel->y_sampling : 1;
        int w = exr_num_samples(ctx->x, x_end, xs);
        int h = exr_num_samples(ctx->y, y_end, ys);
        JphSize size = {(uint32_t)(w > 0 ? w : 1), (uint32_t)(h > 0 ? h : 1)};
        /* jph_pixels_to_planes writes every sample of a w x h plane; a
         * clamped empty one keeps its zero. */
        rc = jph_plane_prepare_ex(a, &list[c], size,
                                  channel->pixel_type == EXR_PIXEL_HALF,
                                  w <= 0 || h <= 0);
        if (rc != EXR_SUCCESS) return rc;
    }
    return EXR_SUCCESS;
}

/* ----------------------------------------------------------------------------
 * HT block entropy decoder.
 *
 * The HT block decoder implements the JPEG 2000 Part 15 (HTJ2K) tier-2
 * decoder, in particular the cleanup, significance propagation, and magnitude
 * refinement passes. The bulk of this section is a clean-room C11 port of
 * the corresponding decoders in OpenJPH (BSD-2-Clause). The OpenEXR profile
 * is restricted so a small, well-defined subset of the spec is needed; the
 * following features are intentionally not supported:
 *
 *   - > 3 coding passes
 *   - stripe-causal codeblock layout
 *   - non-reversible (irreversible) wavelet path
 *   - non-uniform quantizer steps
 *
 * Tables are derived at runtime from the spec-derived init logic in
 * jph_vlc_init_tables() / jph_uvlc_init_tables() and are the same numerical
 * content as the OpenJPH table0.h / table1.h generators, just computed once
 * at first use.
 *
 * Portions of this section are derived from OpenJPH (Aous Naman, Kakadu
 * Software Pty Ltd, University of New South Wales), BSD-2-Clause. See
 * src/exr_jph.c license header.
 * ------------------------------------------------------------------------- */

static const uint8_t jph_uvlc_dec[8] = {
    (uint8_t)(3u | (5u << 2) | (5u << 5)),  /* 000 */
    (uint8_t)(1u | (0u << 2) | (1u << 5)),  /* 001 */
    (uint8_t)(2u | (0u << 2) | (2u << 5)),  /* 010 */
    (uint8_t)(1u | (0u << 2) | (1u << 5)),  /* 011 */
    (uint8_t)(3u | (1u << 2) | (3u << 5)),  /* 100 */
    (uint8_t)(1u | (0u << 2) | (1u << 5)),  /* 101 */
    (uint8_t)(2u | (0u << 2) | (2u << 5)),  /* 110 */
    (uint8_t)(1u | (0u << 2) | (1u << 5))   /* 111 */
};

static void jph_uvlc_init_tables_impl(JphHtTables *t) {
    uint32_t i;
    for (i = 0; i < JPH_UVLC_TBL0_SIZE; ++i) {
        uint32_t mode = i >> 6;
        uint32_t vlc = i & 0x3Fu;

        if (mode == 0u) {
            t->uvlc_tbl0[i] = 0;
            t->uvlc_bias[i] = 0;
        } else if (mode <= 2u) {
            uint32_t d = jph_uvlc_dec[vlc & 0x7u];
            uint32_t total_prefix = d & 0x3u;
            uint32_t total_suffix = (d >> 2) & 0x7u;
            uint32_t u0_suffix_len = (mode == 1u) ? total_suffix : 0u;
            uint32_t u0 = (mode == 1u) ? (d >> 5) : 0u;
            uint32_t u1 = (mode == 1u) ? 0u : (d >> 5);
            t->uvlc_tbl0[i] = (uint16_t)(total_prefix |
                                         (total_suffix << 3) |
                                         (u0_suffix_len << 7) |
                                         (u0 << 10) |
                                         (u1 << 13));
            t->uvlc_bias[i] = 0;
        } else if (mode == 3u) {
            uint32_t d0 = jph_uvlc_dec[vlc & 0x7u];
            vlc >>= d0 & 0x3u;
            uint32_t d1 = jph_uvlc_dec[vlc & 0x7u];

            uint32_t total_prefix, u0_suffix_len, total_suffix, u0, u1;
            if ((d0 & 0x3u) == 3u) {
                total_prefix = (d0 & 0x3u) + 1u;
                u0_suffix_len = (d0 >> 2) & 0x7u;
                total_suffix = u0_suffix_len;
                u0 = d0 >> 5;
                u1 = (vlc & 1u) + 1u;
                t->uvlc_bias[i] = 4;
            } else {
                total_prefix = (d0 & 0x3u) + (d1 & 0x3u);
                u0_suffix_len = (d0 >> 2) & 0x7u;
                total_suffix = u0_suffix_len + ((d1 >> 2) & 0x7u);
                u0 = d0 >> 5;
                u1 = d1 >> 5;
                t->uvlc_bias[i] = 0;
            }
            t->uvlc_tbl0[i] = (uint16_t)(total_prefix |
                                         (total_suffix << 3) |
                                         (u0_suffix_len << 7) |
                                         (u0 << 10) |
                                         (u1 << 13));
        } else {
            uint32_t d0 = jph_uvlc_dec[vlc & 0x7u];
            vlc >>= d0 & 0x3u;
            uint32_t d1 = jph_uvlc_dec[vlc & 0x7u];

            uint32_t total_prefix = (d0 & 0x3u) + (d1 & 0x3u);
            uint32_t u0_suffix_len = (d0 >> 2) & 0x7u;
            uint32_t total_suffix = u0_suffix_len + ((d1 >> 2) & 0x7u);
            uint32_t u0 = (d0 >> 5) + 2u;
            uint32_t u1 = (d1 >> 5) + 2u;
            t->uvlc_tbl0[i] = (uint16_t)(total_prefix |
                                         (total_suffix << 3) |
                                         (u0_suffix_len << 7) |
                                         (u0 << 10) |
                                         (u1 << 13));
            t->uvlc_bias[i] = 10;
        }
    }
    for (i = 0; i < JPH_UVLC_TBL1_SIZE; ++i) {
        uint32_t mode = i >> 6;
        uint32_t vlc = i & 0x3Fu;

        if (mode == 0u) {
            t->uvlc_tbl1[i] = 0;
        } else if (mode <= 2u) {
            uint32_t d = jph_uvlc_dec[vlc & 0x7u];
            uint32_t total_prefix = d & 0x3u;
            uint32_t total_suffix = (d >> 2) & 0x7u;
            uint32_t u0_suffix_len = (mode == 1u) ? total_suffix : 0u;
            uint32_t u0 = (mode == 1u) ? (d >> 5) : 0u;
            uint32_t u1 = (mode == 1u) ? 0u : (d >> 5);
            t->uvlc_tbl1[i] = (uint16_t)(total_prefix |
                                         (total_suffix << 3) |
                                         (u0_suffix_len << 7) |
                                         (u0 << 10) |
                                         (u1 << 13));
        } else {
            uint32_t d0 = jph_uvlc_dec[vlc & 0x7u];
            vlc >>= d0 & 0x3u;
            uint32_t d1 = jph_uvlc_dec[vlc & 0x7u];

            uint32_t total_prefix = (d0 & 0x3u) + (d1 & 0x3u);
            uint32_t u0_suffix_len = (d0 >> 2) & 0x7u;
            uint32_t total_suffix = u0_suffix_len + ((d1 >> 2) & 0x7u);
            uint32_t u0 = d0 >> 5;
            uint32_t u1 = d1 >> 5;
            t->uvlc_tbl1[i] = (uint16_t)(total_prefix |
                                         (total_suffix << 3) |
                                         (u0_suffix_len << 7) |
                                         (u0 << 10) |
                                         (u1 << 13));
        }
    }
}

/* The VLC table entries are derived from ITU-T T.814 Tables A.20 / A.21 and
 * the corresponding open source implementation in OpenJPH's table0.h and
 * table1.h. The numerical content of those tables is reproduced here in
 * compact, unambiguous form. Each row is:
 *   c_q  rho  u_off  e_k  e_1  cwd  cwd_len
 * 7-bit codeword (lsb-aligned) with the indicated length, mapped to the
 * (rho, u_off, e_k, e_1) tuple in the (c_q) context.
 */
static const uint8_t jph_vlc_src_table0[][7] = {
#include "exr_jph_table0.inc"
};

static const uint8_t jph_vlc_src_table1[][7] = {
#include "exr_jph_table1.inc"
};

static void jph_vlc_init_tables_impl(JphHtTables *t) {
    size_t i, j;
    size_t tbl0_size = sizeof(jph_vlc_src_table0) /
                       sizeof(jph_vlc_src_table0[0]);
    size_t tbl1_size = sizeof(jph_vlc_src_table1) /
                       sizeof(jph_vlc_src_table1[0]);
    for (i = 0; i < JPH_VLC_TBL_SIZE; ++i) {
        uint32_t cwd = (uint32_t)(i & 0x7Fu);
        uint32_t c_q = (uint32_t)(i >> 7);
        for (j = 0; j < tbl0_size; ++j) {
            const uint8_t *e = jph_vlc_src_table0[j];
            if (e[0] == c_q) {
                uint32_t mask = (1u << e[6]) - 1u;
                if (e[5] == (cwd & mask)) {
                    t->vlc_tbl0[i] = (uint16_t)((e[1] << 4) | (e[2] << 3) |
                                                (e[3] << 12) | (e[4] << 8) |
                                                e[6]);
                    break;
                }
            }
        }
        for (j = 0; j < tbl1_size; ++j) {
            const uint8_t *e = jph_vlc_src_table1[j];
            if (e[0] == c_q) {
                uint32_t mask = (1u << e[6]) - 1u;
                if (e[5] == (cwd & mask)) {
                    t->vlc_tbl1[i] = (uint16_t)((e[1] << 4) | (e[2] << 3) |
                                                (e[3] << 12) | (e[4] << 8) |
                                                e[6]);
                    break;
                }
            }
        }
    }
}

/* Only the winning thread writes the tables. Readers acquire the published
 * state before taking a const reference. */
__unsafe const JphHtTables *_Static jph_ht_tables(void) {
    static exr_atomic_long state;
    static JphHtTables tables;
    if (exr_once_load(&state) != 2) {
        int owner = exr_once_begin(&state);
        if (owner > 0) {
            jph_vlc_init_tables_impl(&tables);
            jph_uvlc_init_tables_impl(&tables);
            exr_once_finish(&state);
        } else if (owner < 0) {
            while (exr_once_load(&state) != 2) { /* Bounded initialization. */ }
        }
    }
    return &tables;
}

static exr_result jph_decode_block(const JphCodeblockSeg *seg,
    const uint8_t *__counted_by(data_size) data, size_t data_size,
                                    const JphHtTables *htab,
                                    int64_t *__counted_by(out_count) out, size_t out_count, uint32_t out_stride,
                                    uint32_t kmax, const exr_allocator *a,
                                    JphDecodeWorkspace *ws) {
    int use_avx2 = 0;
#if defined(EXR_X86)
    use_avx2 = (exr_cpu_caps() & EXR_SIMD_AVX2) != 0;
#endif
    return jph_decode_block_coefficients(seg, data, data_size, htab, out, NULL, out_count, out_stride, kmax, a,
                                 ws, use_avx2);
}

static exr_result jph_decode_block_i32(const JphCodeblockSeg *seg,
    const uint8_t *__counted_by(data_size) data, size_t data_size,
                                       const JphHtTables *htab,
                                       int32_t *__counted_by(out_count) out, size_t out_count, uint32_t out_stride,
                                       uint32_t kmax, const exr_allocator *a,
                                       JphDecodeWorkspace *_Nullable ws, int use_avx2) {
    return jph_decode_block_coefficients(seg, data, data_size, htab, NULL, out, out_count, out_stride, kmax, a, ws,
                                 use_avx2);
}

/* Subband-to-component-plane coordinate mapping. */
static exr_result jph_subband_origin(const JphCodeblockSeg *seg,
                                     const JphBandGeom *band,
                                     const JphPlane *plane,
                                     uint32_t num_decomps,
                                     uint32_t *out_row_off,
                                     uint32_t *out_col_off) {
    uint32_t row_off, col_off;
    if (!seg || !band || !plane || !out_row_off || !out_col_off ||
        (!plane->d32.data && !plane->d64.data)) {
        return EXR_ERROR_INVALID_ARGUMENT;
    }
    if (seg->band_geom.exists && seg->band_geom.w == band->w &&
        seg->band_geom.h == band->h &&
        seg->band_geom.cb_w == band->cb_w &&
        seg->band_geom.cb_h == band->cb_h) {
        row_off = seg->plane_row_off;
        col_off = seg->plane_col_off;
        if (row_off > plane->h || col_off > plane->w ||
            seg->y0 > plane->h - row_off ||
            seg->height > plane->h - row_off - seg->y0 ||
            seg->x0 > plane->w - col_off ||
            seg->width > plane->w - col_off - seg->x0)
            return EXR_ERROR_CORRUPT;
        *out_row_off = row_off;
        *out_col_off = col_off;
        return EXR_SUCCESS;
    }
    if (seg->band == 0u) {
        if (seg->res != 0u) return EXR_ERROR_CORRUPT;
        row_off = 0u;
        col_off = 0u;
    } else {
        JphSize comp_size, rs;
        if (seg->res == 0u) return EXR_ERROR_CORRUPT;
        comp_size.w = plane->w;
        comp_size.h = plane->h;
        rs = jph_resolution_size(comp_size, num_decomps, seg->res);
        if (seg->band == 1u) {
            row_off = 0u;
            col_off = (rs.w + 1u) >> 1u;
        } else if (seg->band == 2u) {
            row_off = (rs.h + 1u) >> 1u;
            col_off = 0u;
        } else if (seg->band == 3u) {
            row_off = (rs.h + 1u) >> 1u;
            col_off = (rs.w + 1u) >> 1u;
        } else {
            return EXR_ERROR_CORRUPT;
        }
    }
    if (seg->x0 > band->w || seg->y0 > band->h) return EXR_ERROR_CORRUPT;
    if (seg->width > band->w - seg->x0) return EXR_ERROR_CORRUPT;
    if (seg->height > band->h - seg->y0) return EXR_ERROR_CORRUPT;
    if (row_off + seg->y0 > plane->h ||
        seg->height > plane->h - (row_off + seg->y0))
        return EXR_ERROR_CORRUPT;
    if (col_off + seg->x0 > plane->w ||
        seg->width > plane->w - (col_off + seg->x0))
        return EXR_ERROR_CORRUPT;

    *out_row_off = row_off;
    *out_col_off = col_off;
    return EXR_SUCCESS;
}

static exr_result jph_decode_codeblock(const exr_allocator *a, const JphProfile *jp,
    JphPlanes *planes, JphDecodeWorkspace *ws, const JphHtTables *htab,
    int use_avx2, const JphCodeblockSeg *seg,
    const uint8_t *__counted_by(size) data, size_t size) {
    JphPlane *list = planes->data;
    if (!list || seg->comp >= planes->count || !size ||
        !seg->width || seg->width > 128u || !seg->height || seg->height > 32u)
        return EXR_ERROR_CORRUPT;
    JphPlane *plane = &list[seg->comp];
    JphBandGeom bands[4];
    JphBandGeom band = seg->band_geom;
    if (seg->band >= 4u || !band.exists) {
        exr_result rc = jph_build_band_geoms(jp, seg->comp, seg->res, bands, NULL);
        if (rc != EXR_SUCCESS) return rc;
        if (seg->band >= 4u || !bands[seg->band].exists) return EXR_ERROR_CORRUPT;
        band = bands[seg->band];
    }
    if (seg->x0 > band.w || seg->y0 > band.h ||
        seg->width > band.w - seg->x0 || seg->height > band.h - seg->y0)
        return EXR_ERROR_CORRUPT;
    uint32_t row, col;
    exr_result rc = jph_subband_origin(seg, &band, plane, jp->num_decomps, &row, &col);
    if (rc != EXR_SUCCESS) return rc;
    size_t offset = (size_t)(row + seg->y0) * plane->w + (col + seg->x0);

    int32_t *d32 = plane->d32.data;
    if (d32 && seg->missing_msbs < 30u && band.kmax <= 30u) {
        if (offset >= plane->d32.capacity) return EXR_ERROR_CORRUPT;
        return jph_decode_block_i32(seg, data, size, htab, d32 + offset,
            plane->d32.capacity - offset, plane->w, band.kmax, a, ws, use_avx2);
    }
    int64_t *d64 = plane->d64.data;
    if (!d64 || offset >= plane->d64.capacity) return EXR_ERROR_CORRUPT;
    return jph_decode_block(seg, data, size, htab, d64 + offset,
        plane->d64.capacity - offset, plane->w, band.kmax, a, ws);
}

static exr_result jph_collect_codeblock(const exr_allocator *a, const JphProfile *jp,
    const JphPlanes *planes, JphCollectState *collect, const JphCodeblockSeg *seg,
    size_t offset, size_t size) {
    const JphPlane *list = planes->data;
    if (!list || seg->comp >= planes->count || !size ||
        !seg->width || seg->width > 128u || !seg->height || seg->height > 32u)
        return EXR_ERROR_CORRUPT;
    const JphPlane *plane = &list[seg->comp];
    JphBandGeom bands[4];
    JphBandGeom band = seg->band_geom;
    if (seg->band >= 4u || !band.exists) {
        exr_result rc = jph_build_band_geoms(jp, seg->comp, seg->res, bands, NULL);
        if (rc != EXR_SUCCESS) return rc;
        if (seg->band >= 4u || !bands[seg->band].exists) return EXR_ERROR_CORRUPT;
        band = bands[seg->band];
    }
    uint32_t row, col;
    exr_result rc = jph_subband_origin(seg, &band, plane, jp->num_decomps, &row, &col);
    if (rc != EXR_SUCCESS) return rc;
    size_t next;
    if (jph_add_ovf(collect->count, 1u, &next)) return EXR_ERROR_CORRUPT;
    rc = jph_buffer_append_decode_record(a, &collect->records, collect->count, next);
    if (rc != EXR_SUCCESS) return rc;
    exr_jph_cb_record *records = collect->records.data;
    if (!records) return EXR_ERROR_OUT_OF_MEMORY;
    records[collect->count] = (exr_jph_cb_record){
        .width = seg->width, .height = seg->height,
        .missing_msbs = seg->missing_msbs, .active_passes = seg->active_passes,
        .length0 = seg->length0, .length1 = seg->length1, .kmax = band.kmax,
        .comp = seg->comp, .res = seg->res, .band = seg->band,
        .x0 = seg->x0, .y0 = seg->y0,
        .dst_row = row + seg->y0, .dst_col = col + seg->x0,
        .plane_w = plane->w, .plane_h = plane->h,
        .data_offset = offset, .data_size = size,
        .i32_eligible = plane->d32.data && seg->missing_msbs < 30u && band.kmax <= 30u
    };
    collect->count = next;
    return EXR_SUCCESS;
}

static exr_result jph_parse_tile_packets(const exr_allocator *a,
                                         const JphProfile *jp,
    const uint8_t *__counted_by(tile_size) tile_data, size_t tile_size,
    JphContextState *state,
    int use_avx2, JphCollectState *_Nullable collect, int defer) {
    exr_jph_bitreader br;
    JphBuffer_precinct *buffer = &state->precincts;
    size_t state_count, state_bytes;
    uint32_t r;
    exr_result rc;

    if (jp->num_decomps > 31u || jp->tile_data_size != tile_size ||
        jph_mul_ovf((size_t)jp->csiz, (size_t)jp->num_decomps + 1u, &state_count) ||
        jph_mul_ovf(state_count, sizeof(JphPrecinctState), &state_bytes))
        return EXR_ERROR_CORRUPT;
    rc = jph_buffer_reserve_precinct(a, buffer, state_count);
    if (rc != EXR_SUCCESS) goto done;
    JphPrecinctState *states = buffer->data;
    if (!states) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
    memset(states, 0, state_bytes);
    const JphHtTables *htab = jph_ht_tables();
    rc = jph_init_precinct_states(jp, states, state_count);
    if (rc != EXR_SUCCESS) goto done;

    br = exr_jph_bitreader_make(tile_data, tile_size);
    for (r = 0; r <= jp->num_decomps; ++r) {
        while (1) {
            JphPrecinctState *current = state->precincts.data;
            if (!current) { rc = EXR_ERROR_CORRUPT; goto done; }
            uint32_t c, best_c = 0;
            uint64_t best_x = UINT64_MAX, best_y = UINT64_MAX;
            int found = 0;
            for (c = 0; c < jp->csiz; ++c) {
                JphPrecinctState *st =
                    current + (size_t)c * (jp->num_decomps + 1u) + r;
                uint64_t x = 0, y = 0;
                if (!jph_precinct_top_left(jp, c, r, st, &x, &y)) continue;
                if (!found || y < best_y || (y == best_y && x < best_x)) {
                    found = 1;
                    best_c = c;
                    best_x = x;
                    best_y = y;
                }
            }
            if (!found) break;
            if (br.pos >= br.size) { rc = EXR_ERROR_CORRUPT; goto done; }
            size_t index = (size_t)best_c * (jp->num_decomps + 1u) + r;
            uint32_t x = current[index].cur_x;
            uint32_t y = current[index].cur_y;
            rc = jph_parse_precinct_packet(a, jp, best_c, r, x, y,
                                           &br, state, htab, use_avx2, collect, defer);
            if (rc != EXR_SUCCESS) goto done;
            JphPrecinctState *updated = state->precincts.data;
            if (!updated) { rc = EXR_ERROR_CORRUPT; goto done; }
            jph_advance_precinct(&updated[index]);
        }
    }
    if (br.pos != br.size) rc = EXR_ERROR_CORRUPT;


done:
    return rc;
}

/* Use a borrowed plan at the legacy GPU callback boundary. The callback
 * reads the plan and writes only its counted coefficient destination. */
__unsafe static exr_result jph_call_gpu_decode(const JphCollectState *collect,
    const exr_jph_cb_record *_Nullable __counted_by_or_null(count) records, size_t count,
    const uint8_t *__counted_by(tile_size) tile_data, size_t tile_size, int components,
    const size_t *__counted_by(count) offsets,
    int32_t *__counted_by(total) coeffs, size_t total) {
    exr_jph_gpu_block_decode_fn fn = collect->gpu_fn;
    if (!fn) return EXR_ERROR_INVALID_ARGUMENT;
    exr_jph_cb_plan plan = {
        .records = (exr_jph_cb_record *)records, .num_records = count,
        .data = tile_data, .data_size = tile_size, .num_components = components
    };
    return fn(collect->gpu_user, &plan, offsets, total, coeffs);
}

static exr_result jph_decode_gpu_tiles(const exr_allocator *a, const JphProfile *jp,
    JphPlanes *planes, const uint8_t *__counted_by(tile_size) tile_data, size_t tile_size,
    JphCollectState *collect) {
    JphBuffer_offset offsets = {0};
    JphBuffer_i32 coeffs = {0};
    const exr_jph_cb_record *records = collect->records.data;
    JphPlane *list = planes->data;
    size_t count = collect->count, total = 0;
    if (!count) {
        size_t offset = 0;
        int32_t sample = 0;
        return jph_call_gpu_decode(collect, NULL, 0, tile_data, tile_size,
                                  jp->csiz, &offset, &sample, 0);
    }
    if (!records || !list) return EXR_ERROR_CORRUPT;
    exr_result rc = jph_buffer_reserve_offset(a, &offsets, count);
    if (rc != EXR_SUCCESS) goto done;
    size_t *off = offsets.data;
    if (!off) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
    for (size_t i = 0; i < count; ++i) {
        const exr_jph_cb_record *rec = &records[i];
        if (!rec->i32_eligible) { rc = EXR_ERROR_UNSUPPORTED; goto done; }
        off[i] = total;
        uint32_t stride = (rec->width + 7u) & ~7u;
        if (jph_add_ovf(total, (size_t)stride * rec->height, &total)) {
            rc = EXR_ERROR_CORRUPT;
            goto done;
        }
    }
    rc = jph_buffer_reserve_i32(a, &coeffs, total);
    if (rc != EXR_SUCCESS) goto done;
    int32_t *samples = coeffs.data;
    if (!samples) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
    memset(samples, 0, total * sizeof(*samples));
    rc = jph_call_gpu_decode(collect, records, count, tile_data, tile_size,
                              jp->csiz, off, samples, total);
    if (rc != EXR_SUCCESS) goto done;
    for (size_t i = 0; i < count; ++i) {
        const exr_jph_cb_record *rec = &records[i];
        if (rec->comp >= planes->count) { rc = EXR_ERROR_CORRUPT; goto done; }
        JphPlane *plane = &list[rec->comp];
        int32_t *plane_data = plane->d32.data;
        if (!plane_data) { rc = EXR_ERROR_UNSUPPORTED; goto done; }
        uint32_t stride = (rec->width + 7u) & ~7u;
        for (uint32_t y = 0; y < rec->height; ++y) {
            size_t dst = (size_t)(rec->dst_row + y) * plane->w + rec->dst_col;
            size_t src = off[i] + (size_t)y * stride;
            memcpy(plane_data + dst, samples + src, (size_t)rec->width * sizeof(int32_t));
        }
    }
done:
    jph_buffer_free_i32(a, &coeffs);
    jph_buffer_free_offset(a, &offsets);
    return rc;
}

/* ------------------------------------------------------------------------
 * Deferred code blocks decoded in parallel: they write disjoint parts of the
 * planes, so any order gives the same coefficients.
 * ---------------------------------------------------------------------- */

typedef struct {
    const exr_allocator *_Unchecked a;
    const JphProfile *_Unchecked jp;
    JphPlanes *_Unchecked planes;
    const JphHtTables *_Unchecked htab;
    int use_avx2;
    const uint8_t *_Unchecked tile;
    size_t tile_size;
    const JphCodeblockSeg *_Unchecked segs;
    size_t count, per_group, groups;
    exr_result *_Unchecked rcs; /* one per group */
} JphDeferCtx;

static exr_result jph_decode_deferred_group(const exr_allocator *a, const JphProfile *jp,
    JphPlanes *planes, const JphHtTables *htab, int use_avx2,
    const uint8_t *__counted_by(tile_size) tile, size_t tile_size,
    const JphCodeblockSeg *__counted_by(count) segs, size_t count, size_t first,
    size_t end) {
    if (first > end || end > count) return EXR_ERROR_CORRUPT;
    JphDecodeWorkspace ws;
    jph_decode_workspace_init(&ws);
    exr_result rc = EXR_SUCCESS;
    for (size_t i = first; i < end && rc == EXR_SUCCESS; ++i) {
        const JphCodeblockSeg *seg = &segs[i];
        if (seg->data_offset > tile_size || seg->data_size > tile_size - seg->data_offset) {
            rc = EXR_ERROR_CORRUPT;
            break;
        }
        rc = jph_decode_codeblock(a, jp, planes, &ws, htab, use_avx2, seg,
                                  tile + seg->data_offset, seg->data_size);
    }
    jph_decode_workspace_free(a, &ws);
    return rc;
}

__unsafe static void jph_decode_deferred_job(void *vctx, int group) {
    JphDeferCtx *c = (JphDeferCtx *)vctx;
    size_t g = (size_t)group, first = g * c->per_group, end = first + c->per_group;
    if (first > c->count) first = c->count;
    if (end > c->count) end = c->count;
    __unsafe_forge_bidi_indexable(exr_result *, c->rcs, c->groups * sizeof(exr_result))[g] =
        jph_decode_deferred_group(c->a, c->jp, c->planes, c->htab, c->use_avx2,
            __unsafe_forge_bidi_indexable(const uint8_t *, c->tile, c->tile_size),
            c->tile_size,
            __unsafe_forge_bidi_indexable(const JphCodeblockSeg *, c->segs,
                                          c->count * sizeof(JphCodeblockSeg)),
            c->count, first, end);
}

__unsafe static exr_result *_Owned _Nullable __counted_by(count)
jph_alloc_group_results(const exr_allocator *a, size_t count) {
    size_t bytes;
    if (jph_mul_ovf(count, sizeof(exr_result), &bytes)) return NULL;
    void *__single raw = exr_calloc(a, count, sizeof(exr_result));
    return __unsafe_forge_bidi_indexable(exr_result *, raw, bytes);
}

__unsafe static void jph_free_group_results(const exr_allocator *a,
                                            exr_result *_Owned _Nullable p) {
    exr_free(a, p);
}

__unsafe static void jph_run_deferred(int threads, JphDeferCtx *ctx) {
    exr_parallel_for(threads, (int)ctx->groups, jph_decode_deferred_job, ctx);
}

static exr_result jph_decode_deferred(const exr_allocator *a, const JphProfile *jp,
    JphPlanes *planes, int use_avx2,
    const uint8_t *__counted_by(tile_size) tile, size_t tile_size,
    const JphCodeblockList *list, int threads) {
    size_t count = list->count;
    const JphCodeblockSeg *segs = list->items;
    if (!count) return EXR_SUCCESS;
    if (!segs || count > list->cap || count > (size_t)INT32_MAX) return EXR_ERROR_CORRUPT;
    /* About four groups per worker balance uneven blocks. */
    size_t groups = (size_t)threads * 4u;
    if (groups > count) groups = count;
    size_t per = (count + groups - 1u) / groups;
    groups = (count + per - 1u) / per;
    exr_result *_Owned _Nullable rcs = jph_alloc_group_results(a, groups);
    exr_result *_Nullable results = rcs;
    exr_result rc = EXR_SUCCESS;
    if (!results) {
        rc = EXR_ERROR_OUT_OF_MEMORY;
    } else {
        JphDeferCtx ctx = {a, jp, planes, jph_ht_tables(), use_avx2, tile, tile_size,
                           segs, count, per, groups, results};
        jph_run_deferred(threads, &ctx);
        for (size_t g = 0; g < groups && rc == EXR_SUCCESS; ++g) rc = results[g];
    }
    jph_free_group_results(a, rcs);
    return rc;
}

/* Every channel HALF at full resolution, and every plane the window's size:
 * the chunk the fused finest-level stage handles. */
static int jph_full_half_window(JphPixelWindow window,
    const exr_channel *__counted_by(count) channels, size_t count, const JphPlanes *planes) {
    const JphPlane *data = planes->data;
    if (!data || planes->count != count || window.width <= 0 || window.lines <= 0) return 0;
    for (size_t c = 0; c < count; ++c) {
        if (channels[c].pixel_type != EXR_PIXEL_HALF || channels[c].x_sampling != 1 ||
            channels[c].y_sampling != 1 || data[c].w != (uint32_t)window.width ||
            data[c].h != (uint32_t)window.lines)
            return 0;
    }
    return 1;
}

static exr_result jph_decode_with_state(const exr_allocator *a, const JphProfile *jp,
    JphContextState *state, JphPixelWindow window,
    const exr_channel *__counted_by(count) channels,
    const uint16_t *__counted_by(count) map, size_t count,
    const uint8_t *__counted_by(tile_size) tile_data, size_t tile_size,
    uint8_t *_Nullable __counted_by_or_null(dst_size) dst, size_t dst_size,
    JphCollectState *_Nullable collect, int threads) {
    int use_avx2 = 0;
#if defined(EXR_X86)
    use_avx2 = (exr_cpu_caps() & EXR_SIMD_AVX2) != 0;
#endif
    state->lazy_zero = !collect;
    exr_result rc = jph_prepare_component_planes(a, jp, channels, map, count,
                                                 &state->planes, state->lazy_zero);
    if (rc != EXR_SUCCESS) return rc;
    /* With spare workers, the packets are parsed first and the code blocks
     * decoded side by side afterwards. */
    int defer = !collect && threads > 1;
    state->deferred.count = 0;
    rc = jph_parse_tile_packets(a, jp, tile_data, tile_size, state, use_avx2, collect,
                                defer);
    if (rc != EXR_SUCCESS) return rc;
    if (defer) {
        rc = jph_decode_deferred(a, jp, &state->planes, use_avx2, tile_data, tile_size,
                                 &state->deferred, threads);
        if (rc != EXR_SUCCESS) return rc;
    }
    if (collect) {
        if (!collect->gpu_fn) return EXR_SUCCESS;
        rc = jph_decode_gpu_tiles(a, jp, &state->planes, tile_data, tile_size, collect);
        if (rc != EXR_SUCCESS) return rc;
    }
    if (!collect && dst && jph_full_half_window(window, channels, count, &state->planes)) {
        rc = jph_inverse_fused_half(a, jp, &state->planes, &state->decode_ws, threads, map,
                                    count, dst, dst_size);
        if (rc != EXR_ERROR_UNSUPPORTED) return rc;
    }
    rc = jph_postprocess_component_planes(a, jp, &state->planes, &state->decode_ws,
                                          collect ? 1 : threads);
    if (rc != EXR_SUCCESS) return rc;
    JphPlane *data = state->planes.data;
    if (!data || !dst) return EXR_ERROR_CORRUPT;
    return jph_planes_to_pixels(window, channels, count, map, data, dst, dst_size);
}

static exr_result jph_decode_tile_payload(const exr_codec_ctx *ctx, const JphProfile *jp,
    const uint16_t *__counted_by(map_count) map, size_t map_count,
    const uint8_t *__counted_by(tile_size) tile_data, size_t tile_size,
    uint8_t *_Nullable __counted_by_or_null(dst_size) dst, size_t dst_size,
    JphCollectState *_Nullable collect) {
    if (!tile_size || jp->tile_data_size != tile_size ||
        jp->csiz != map_count || map_count != (size_t)ctx->num_channels)
        return EXR_ERROR_CORRUPT;
    if (!collect && !dst) return EXR_ERROR_INVALID_ARGUMENT;
    const exr_channel *channels = jph_channels(ctx->channels, ctx->num_channels, map_count);
    if (!channels) return EXR_ERROR_INVALID_ARGUMENT;
    size_t expected;
    JphPixelWindow window = {ctx->x, ctx->y, ctx->width, ctx->num_lines};
    exr_result rc = jph_uncompressed_size(channels, ctx->num_channels, window, &expected);
    if (rc != EXR_SUCCESS) return rc;
    if ((!collect || collect->gpu_fn) && expected != dst_size) return EXR_ERROR_CORRUPT;
    if (jp->mc_trans && ctx->num_channels < 3) return EXR_ERROR_CORRUPT;

    const exr_allocator *a = jph_allocator(ctx->alloc);
    exr_context *_Nullable context = ctx->context;
    if (context) context = jph_cache_home(context, a);
    if (context && jph_context_can_cache(context, a)) {
        JphContextState *_Owned _Nullable state = jph_context_acquire(context, a);
        if (!state) return EXR_ERROR_OUT_OF_MEMORY;
        rc = jph_decode_with_state(a, jp, state, window, channels, map, map_count,
                                    tile_data, tile_size, dst, dst_size, collect,
                                    ctx->threads);
        jph_context_restore(context, a, state);
        return rc;
    }
    JphContextState state;
    jph_context_state_init(&state);
    rc = jph_decode_with_state(a, jp, &state, window, channels, map, map_count,
                                tile_data, tile_size, dst, dst_size, collect,
                                ctx->threads);
    jph_context_clear(a, &state);
    return rc;
}

/* Join the tile-part bodies of a multi-part tile and decode them. */
static exr_result jph_decode_tile_parts(const exr_codec_ctx *ctx, const JphProfile *jp,
    const uint16_t *__counted_by(map_count) map, size_t map_count,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *_Nullable __counted_by_or_null(dst_size) dst, size_t dst_size) {
    const exr_allocator *a = jph_allocator(ctx->alloc);
    size_t total = 0, pos = 0;
    if (jp->num_parts > JPH_MAX_TILE_PARTS) return EXR_ERROR_CORRUPT;
    for (uint32_t i = 0; i < jp->num_parts; ++i) {
        const JphTilePart *part = &jp->parts[i];
        if (part->offset > src_size || part->size > src_size - part->offset ||
            jph_add_ovf(total, part->size, &total))
            return EXR_ERROR_CORRUPT;
    }
    if (total == 0 || total != jp->tile_data_size) return EXR_ERROR_CORRUPT;
    uint8_t *_Owned _Nullable joined = exr_safec_malloc_u8(a, total);
    if (!joined) return EXR_ERROR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < jp->num_parts; ++i) {
        const JphTilePart *part = &jp->parts[i];
        if (part->size) memcpy(joined + pos, src + part->offset, part->size);
        pos += part->size;
    }
    exr_result rc = jph_decode_tile_payload(ctx, jp, map, map_count, joined, total,
                                            dst, dst_size, NULL);
    exr_safec_free(a, joined);
    return rc;
}

static exr_result jph_validate_profile(const exr_codec_ctx *ctx,
                                       const uint16_t *__counted_by(map_count) map, size_t map_count,
                                       const uint8_t *__counted_by(src_size) src, size_t src_size,
                                       uint8_t *_Nullable __counted_by_or_null(dst_size) dst, size_t dst_size,
                                       JphCollectState *_Nullable collect) {
    const exr_allocator *a = jph_allocator(ctx->alloc);
    JphProfile jp = {0};
    exr_result rc = jph_parse_profile(a, src, src_size, &jp);

    if (rc != EXR_SUCCESS) goto done;
    uint16_t c;
    if (jp.csiz != (uint16_t)ctx->num_channels || jp.csiz != map_count) { rc = EXR_ERROR_CORRUPT; goto done; }
    if ((jp.rsiz & 0x4000u) == 0) { rc = EXR_ERROR_UNSUPPORTED; goto done; }
    if (jp.xosiz != 0u || jp.yosiz != 0u || jp.xtosiz != 0u || jp.ytosiz != 0u)
    { rc = EXR_ERROR_UNSUPPORTED; goto done; }
    /* Tile codestreams: xsiz/ysiz are the tile dimensions, not the full
     * image. ctx->width and ctx->num_lines describe this chunk's region. */
    if (jp.xsiz > (uint32_t)ctx->width || jp.ysiz > (uint32_t)ctx->num_lines) {
        rc = EXR_ERROR_CORRUPT; goto done;
    }
    if (jp.xtsiz != jp.xsiz || jp.ytsiz != jp.ysiz) {
        rc = EXR_ERROR_UNSUPPORTED; goto done;
    }
    for (c = 0; c < jp.csiz; ++c) {
        rc = jph_validate_siz_component(ctx, &jp, map, map_count, c);
        if (rc != EXR_SUCCESS) goto done;
    }
    if (jp.num_parts > 1u) {
        /* Several tile-parts (OpenEXR writes one per resolution): decode
         * their bodies joined in order. The GPU seam reads packets in place
         * from the chunk, so it takes single tile-parts only. */
        if (collect) { rc = EXR_ERROR_UNSUPPORTED; goto done; }
        rc = jph_decode_tile_parts(ctx, &jp, map, map_count, src, src_size, dst, dst_size);
        goto done;
    }
    if (jp.tile_offset > src_size || jp.tile_data_size > src_size - jp.tile_offset) {
        rc = EXR_ERROR_CORRUPT;
        goto done;
    }
    if (collect && jph_add_ovf(collect->tile_offset, jp.tile_offset, &collect->tile_offset)) {
        rc = EXR_ERROR_CORRUPT;
        goto done;
    }
    rc = jph_decode_tile_payload(ctx, &jp, map, map_count, src + jp.tile_offset, jp.tile_data_size, dst, dst_size, collect);

done:
    jph_profile_release(a, &jp);
    return rc;
}

static exr_result jph_decode_chunk(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *_Nullable __counted_by_or_null(dst_size) dst, size_t dst_size,
    JphCollectState *_Nullable collect) {
    JphChunkHeader header = {0};
    const exr_allocator *a = jph_allocator(ctx->alloc);
    exr_result rc = jph_parse_ht_header(a, ctx->num_channels, src, src_size, &header);
    if (rc == EXR_SUCCESS) {
        const uint16_t *map = header.map;
        if (!map || header.codestream_offset > src_size) {
            rc = EXR_ERROR_CORRUPT;
        } else {
            if (collect) collect->tile_offset = header.codestream_offset;
            rc = jph_validate_profile(ctx, map, header.count, src + header.codestream_offset,
                src_size - header.codestream_offset, dst, dst_size, collect);
        }
    }
    exr_safec_free(a, _Take(header.map));
    return rc;
}

exr_result exr_jph_decompress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size) {
    if (!ctx || !src || !dst) return EXR_ERROR_INVALID_ARGUMENT;
    return jph_decode_chunk(ctx, src, src_size, dst, dst_size, NULL);
}

exr_result exr_jph_collect_codeblocks(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size, exr_jph_cb_plan *out) {
    if (!ctx || !src || !out) return EXR_ERROR_INVALID_ARGUMENT;
    const exr_allocator *a = jph_allocator(ctx->alloc);
    JphCollectState collect = {0};
    if (out->records) return EXR_ERROR_INVALID_ARGUMENT;
    if (out->data) return EXR_ERROR_INVALID_ARGUMENT;
    out->num_records = 0;
    out->records = NULL;
    out->data_size = 0;
    out->data = NULL;
    out->num_components = 0;

    exr_result rc = jph_decode_chunk(ctx, src, src_size, NULL, 0, &collect);
    if (rc != EXR_SUCCESS) goto done;
    if (collect.count) {
        if (collect.tile_offset >= src_size) { rc = EXR_ERROR_CORRUPT; goto done; }
        size_t size = src_size - collect.tile_offset;
        uint8_t *_Owned _Nullable data = exr_safec_malloc_u8(a, size);
        if (!data) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
        memcpy(data, src + collect.tile_offset, size);
        out->data_size = size;
        out->data = data;
    }
    exr_jph_cb_record *_Owned _Nullable records =
        jph_buffer_take_decode_record(&collect.records, collect.count);
    out->num_records = collect.count;
    out->records = records;
    out->num_components = ctx->num_channels;
done:
    jph_buffer_free_decode_record(a, &collect.records);
    return rc;
}

__unsafe static void jph_free_plan_data(const exr_allocator *a,
    const uint8_t *_Owned _Nullable data) {
    exr_free(a, (void *)data);
}

void exr_jph_cb_plan_free(const exr_allocator *a, exr_jph_cb_plan *plan) {
    if (!plan) return;
    if (!a) a = jph_default_allocator();
    exr_safec_free(a, _Take(plan->records));
    jph_free_plan_data(a, _Take(plan->data));
    plan->num_records = 0;
    plan->records = NULL;
    plan->data_size = 0;
    plan->data = NULL;
    plan->num_components = 0;
}

exr_result exr_jph_decompress_gpu(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size,
    exr_jph_gpu_block_decode_fn fn, void *user) {
    if (!ctx || !src || !dst || !fn) return EXR_ERROR_INVALID_ARGUMENT;
    const exr_allocator *a = jph_allocator(ctx->alloc);
    JphCollectState collect = {.gpu_fn = fn, .gpu_user = user};
    exr_result rc = jph_decode_chunk(ctx, src, src_size, dst, dst_size, &collect);
    jph_buffer_free_decode_record(a, &collect.records);
    return rc;
}


exr_result exr_jph_decode_one_block_i32(const exr_jph_cb_record *rec,
                                        const uint8_t *__counted_by(data_size) data, size_t data_size,
                                        int32_t *__counted_by(out_count) out, size_t out_count,
                                        uint32_t out_stride, const exr_allocator *_Nullable a) {
    JphCodeblockSeg seg;
    if (!rec || !data || !out) return EXR_ERROR_INVALID_ARGUMENT;
    if (!a) a = jph_default_allocator();
    const JphHtTables *htab = jph_ht_tables();
    memset(&seg, 0, sizeof(seg));
    seg.comp = rec->comp;
    seg.res = rec->res;
    seg.band = rec->band;
    seg.x0 = rec->x0;
    seg.y0 = rec->y0;
    seg.missing_msbs = rec->missing_msbs;
    seg.active_passes = rec->active_passes;
    seg.length0 = rec->length0;
    seg.length1 = rec->length1;
    seg.width = rec->width;
    seg.height = rec->height;
    if (rec->data_offset > data_size || rec->data_size > data_size - rec->data_offset)
        return EXR_ERROR_CORRUPT;
    /* Scalar reference (use_avx2=0): bit-identical to the SIMD path and to the
     * GPU port, which mirrors the scalar reader/coder. */
    return jph_decode_block_i32(&seg, data + rec->data_offset, rec->data_size,
                                htab, out, out_count, out_stride, rec->kmax,
                                a, NULL, 0);
}

/* ----------------------------------------------------------------------------
 * Forward transforms (encode path).
 * ------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * VLC/UVLC encode tables (from OpenJPH block encoder, BSD-2-Clause).
 * ------------------------------------------------------------------------- */

static void jph_init_uvlc_enc_tables(JphEncodeTables *tables) {
    tables->uvlc[0] = (JphUvlcEnc){0,0,0,0,0,0};
    tables->uvlc[1] = (JphUvlcEnc){1,1,0,0,0,0};
    tables->uvlc[2] = (JphUvlcEnc){2,2,0,0,0,0};
    tables->uvlc[3] = (JphUvlcEnc){4,3,0,1,0,0};
    tables->uvlc[4] = (JphUvlcEnc){4,3,1,1,0,0};
    for (int i = 5; i < 33; ++i) {
        tables->uvlc[i] = (JphUvlcEnc){0,3,(uint8_t)(i-5),5,0,0};
    }
    for (int i = 33; i < 75; ++i) {
        tables->uvlc[i] = (JphUvlcEnc){0,3,(uint8_t)(28+(i-33)%4),5,(uint8_t)((i-33)/4),4};
    }
    /* Pair codewords for u_q < 33 (no extension bits), in the order
     * jph_encode_uvlc_pair concatenates them. */
    for (int initial = 0; initial < 2; ++initial) {
        for (int u0 = 0; u0 < (int)JPH_UVLC_PAIR_N; ++u0) {
            for (int u1 = 0; u1 < (int)JPH_UVLC_PAIR_N; ++u1) {
                const JphUvlcEnc *a = &tables->uvlc[u0], *b = &tables->uvlc[u1];
                uint32_t cwd = 0u, len = 0u;
                if (initial && u0 > 2 && u1 > 2) {
                    a = &tables->uvlc[u0 - 2];
                    b = &tables->uvlc[u1 - 2];
                } else if (initial && u0 > 2 && u1 > 0) {
                    cwd |= (uint32_t)a->pre << len; len += a->pre_len;
                    cwd |= (uint32_t)(u1 - 1) << len; len += 1u;
                    cwd |= (uint32_t)a->suf << len; len += a->suf_len;
                    tables->uvlc_pair[initial][u0 * (int)JPH_UVLC_PAIR_N + u1] =
                        (cwd << 5) | len;
                    continue;
                }
                cwd |= (uint32_t)a->pre << len; len += a->pre_len;
                cwd |= (uint32_t)b->pre << len; len += b->pre_len;
                cwd |= (uint32_t)a->suf << len; len += a->suf_len;
                cwd |= (uint32_t)b->suf << len; len += b->suf_len;
                tables->uvlc_pair[initial][u0 * (int)JPH_UVLC_PAIR_N + u1] =
                    (cwd << 5) | len;
            }
        }
    }
}

/* VLC encode tables: 2048 entries (c_q<<8 | rho<<4 | emb) → value (cwd<<8 | cwd_len<<4 | e_k) */
static int jph_popcount(int v) {
    v = v - ((v >> 1) & 0x55555555);
    v = (v & 0x33333333) + ((v >> 2) & 0x33333333);
    v = (v + (v >> 4)) & 0x0F0F0F0F;
    v = v + (v >> 8);
    v = v + (v >> 16);
    return v & 0x3F;
}

static void jph_init_vlc_enc_tables(JphEncodeTables *tables) {

    /* Build table 0 (initial row) */
    {
        size_t tbl_size = sizeof(jph_vlc_src_table0) / sizeof(jph_vlc_src_table0[0]);
        for (int i = 0; i < 2048; ++i) {
            int c_q = i >> 8, rho = (i >> 4) & 0xF, emb = i & 0xF;
            if (((emb & rho) != emb) || (rho == 0 && c_q == 0))
                continue;
            const uint8_t *best = NULL;
            if (emb) { /* u_off = 1 */
                int best_ones = -1;
                for (size_t j = 0; j < tbl_size; ++j) {
                    const uint8_t *e = jph_vlc_src_table0[j];
                    if (e[0] == (uint8_t)c_q && e[1] == (uint8_t)rho && e[2] == 1) {
                        if ((emb & e[3]) == e[4]) {
                            int ones = jph_popcount(e[3]);
                            if (ones >= best_ones) { best = e; best_ones = ones; }
                        }
                    }
                }
            } else { /* u_off = 0 */
                for (size_t j = 0; j < tbl_size; ++j) {
                    const uint8_t *e = jph_vlc_src_table0[j];
                    if (e[0] == (uint8_t)c_q && e[1] == (uint8_t)rho && e[2] == 0) {
                        best = e; break;
                    }
                }
            }
            if (best) {
                int cwd = best[5], cwd_len = best[6], e_k = best[3];
                tables->vlc0[i] = (uint16_t)((cwd << 8) | (cwd_len << 4) | e_k);
            }
        }
    }

    /* Build table 1 (non-initial row) */
    {
        size_t tbl_size = sizeof(jph_vlc_src_table1) / sizeof(jph_vlc_src_table1[0]);
        for (int i = 0; i < 2048; ++i) {
            int c_q = i >> 8, rho = (i >> 4) & 0xF, emb = i & 0xF;
            if (((emb & rho) != emb) || (rho == 0 && c_q == 0))
                continue;
            const uint8_t *best = NULL;
            if (emb) { /* u_off = 1 */
                int best_ones = -1;
                for (size_t j = 0; j < tbl_size; ++j) {
                    const uint8_t *e = jph_vlc_src_table1[j];
                    if (e[0] == (uint8_t)c_q && e[1] == (uint8_t)rho && e[2] == 1) {
                        if ((emb & e[3]) == e[4]) {
                            int ones = jph_popcount(e[3]);
                            if (ones >= best_ones) { best = e; best_ones = ones; }
                        }
                    }
                }
            } else {
                for (size_t j = 0; j < tbl_size; ++j) {
                    const uint8_t *e = jph_vlc_src_table1[j];
                    if (e[0] == (uint8_t)c_q && e[1] == (uint8_t)rho && e[2] == 0) {
                        best = e; break;
                    }
                }
            }
            if (best) {
                int cwd = best[5], cwd_len = best[6], e_k = best[3];
                tables->vlc1[i] = (uint16_t)((cwd << 8) | (cwd_len << 4) | e_k);
            }
        }
    }
}

/* Once published, the three tables are read-only for CPU and GPU callers. */
__unsafe const JphEncodeTables *_Static jph_encoder_tables(void) {
    static exr_atomic_long state;
    static JphEncodeTables tables;
    if (exr_once_load(&state) != 2) {
        int owner = exr_once_begin(&state);
        if (owner > 0) {
            jph_init_uvlc_enc_tables(&tables);
            jph_init_vlc_enc_tables(&tables);
            exr_once_finish(&state);
        } else if (owner < 0) {
            while (exr_once_load(&state) != 2) { /* Bounded initialization. */ }
        }
    }
    return &tables;
}

void exr_jph_warmup_encode_tables(void) {
    (void)jph_encoder_tables();
}

/* Match a bounded channel suffix against the fixed OpenEXR RGB names. */
static int jph_ci_equal(const char *__counted_by(len) name,
    const char *__counted_by(len) want, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        unsigned char value = (unsigned char)name[i];
        if (value >= 'A' && value <= 'Z') value += 'a' - 'A';
        if (value != (unsigned char)want[i]) return 0;
    }
    return 1;
}

typedef struct {
    int ri, gi, bi, prefix_index;
    size_t prefix_len;
} JphRgbParam;

/* Store the prefix by channel index. The channel names are fixed-size arrays
 * and the search preserves the short-name triplet's precedence. */
static int jph_make_channel_map(const exr_channel *__counted_by(count) channels,
    uint16_t *__counted_by(count) cs2f, size_t count) {
    JphRgbParam params[2] = {{-1, -1, -1, -1, 0}, {-1, -1, -1, -1, 0}};
    int found = -1;
    for (size_t i = 0; i < count; ++i) {
        const exr_channel *ch = &channels[i];
        size_t prefix = 0, suffix = 0, len = 0;
        for (; len < sizeof(ch->name) && ch->name[len]; ++len) {
            if (ch->name[len] == '.') { prefix = len; suffix = len + 1; }
        }
        for (int kind = 0; kind < 2; ++kind) {
            JphRgbParam *pp = &params[kind];
            if (pp->prefix_index >= 0) {
                const exr_channel *previous = &channels[pp->prefix_index];
                if (pp->prefix_len != prefix || memcmp(previous->name, ch->name, prefix) != 0)
                    continue;
            }
            size_t n = len - suffix;
            const char *part = ch->name + suffix;
            int red = kind ? n == 3 && jph_ci_equal(part, "red", 3)
                           : n == 1 && jph_ci_equal(part, "r", 1);
            int green = kind ? n == 5 && jph_ci_equal(part, "green", 5)
                             : n == 1 && jph_ci_equal(part, "g", 1);
            int blue = kind ? n == 4 && jph_ci_equal(part, "blue", 4)
                            : n == 1 && jph_ci_equal(part, "b", 1);
            if (red && pp->ri < 0) pp->ri = (int)i;
            else if (green && pp->gi < 0) pp->gi = (int)i;
            else if (blue && pp->bi < 0) pp->bi = (int)i;
            else continue;
            pp->prefix_index = (int)i;
            pp->prefix_len = prefix;
            break;
        }
    }

    for (int kind = 0; kind < 2; ++kind) {
        JphRgbParam *pp = &params[kind];
        if (pp->ri < 0 || pp->gi < 0 || pp->bi < 0) continue;
        const exr_channel *r = &channels[pp->ri];
        const exr_channel *g = &channels[pp->gi];
        const exr_channel *b = &channels[pp->bi];
        if (r->pixel_type == g->pixel_type && r->pixel_type == b->pixel_type &&
            r->x_sampling == g->x_sampling && r->x_sampling == b->x_sampling &&
            r->y_sampling == g->y_sampling && r->y_sampling == b->y_sampling) {
            found = kind;
            break;
        }
    }
    if (found < 0) {
        for (size_t i = 0; i < count; ++i) cs2f[i] = (uint16_t)i;
        return 0;
    }
    uint16_t ri = (uint16_t)params[found].ri;
    uint16_t gi = (uint16_t)params[found].gi;
    uint16_t bi = (uint16_t)params[found].bi;
    cs2f[0] = ri;
    cs2f[1] = gi;
    cs2f[2] = bi;
    size_t next = 3;
    for (size_t i = 0; i < count; ++i)
        if (i != ri && i != gi && i != bi) cs2f[next++] = (uint16_t)i;
    return 1;
}

typedef struct {
    JphBuffer_encode_record records;
    size_t count;
    JphBuffer_i32 coeffs;
    size_t coeff_count;
    exr_jph_gpu_block_encode_fn _Nullable gpu_enc_fn;
    void *_Unchecked _Nullable gpu_enc_user;
} JphEncCollect;

__unsafe static inline void jph_enc_collect_init(JphEncCollect *c) {
    *c = (JphEncCollect){0};
}

enum { JPH_GPU_ENCODE_STRIDE = 20480 };

struct JphGpuEncOutputs {
    size_t byte_count;
    uint8_t *_Owned _Nullable __counted_by_or_null(byte_count) bytes;
    JphBuffer_u32 missing, len0, lengths;
    size_t count, cursor;
};

exr_result jph_copy_gpu_block(JphGpuEncOutputs *batch,
    uint8_t *__counted_by(capacity) coded, size_t capacity, size_t *size,
    uint32_t *missing, uint32_t *__counted_by(2) lengths) {
    size_t i = batch->cursor;
    const uint32_t *sizes = batch->lengths.data;
    const uint32_t *msbs = batch->missing.data;
    const uint32_t *cleanup = batch->len0.data;
    const uint8_t *bytes = batch->bytes;
    if (i >= batch->count || !sizes || !msbs || !cleanup || !bytes)
        return EXR_ERROR_CORRUPT;
    size_t length = sizes[i];
    if (length > capacity || length > JPH_GPU_ENCODE_STRIDE ||
        i >= batch->byte_count / JPH_GPU_ENCODE_STRIDE)
        return EXR_ERROR_CORRUPT;
    if (length) memcpy(coded, bytes + i * JPH_GPU_ENCODE_STRIDE, length);
    *size = length;
    *missing = msbs[i];
    lengths[0] = cleanup[i];
    lengths[1] = 0;
    batch->cursor = i + 1;
    return EXR_SUCCESS;
}

static void jph_gpu_outputs_free(const exr_allocator *a, JphGpuEncOutputs *_Empties batch) {
    exr_safec_free(a, _Take(batch->bytes));
    batch->byte_count = 0;
    batch->bytes = NULL;
    jph_buffer_free_u32(a, &batch->missing);
    jph_buffer_free_u32(a, &batch->len0);
    jph_buffer_free_u32(a, &batch->lengths);
}

__unsafe static exr_result jph_call_gpu_encode(const JphEncCollect *collect,
    exr_jph_enc_record *__counted_by(count) records, size_t count,
    int32_t *__counted_by(coeff_count) coeffs, size_t coeff_count,
    uint8_t *__counted_by(buffer_count * JPH_GPU_ENCODE_STRIDE) bytes, size_t buffer_count,
    uint32_t *__counted_by(buffer_count) missing,
    uint32_t *__counted_by(buffer_count) len0,
    uint32_t *__counted_by(buffer_count) lengths) {
    (void)buffer_count;
    exr_jph_gpu_block_encode_fn fn = collect->gpu_enc_fn;
    if (!fn) return EXR_ERROR_INVALID_ARGUMENT;
    exr_jph_enc_plan plan = {
        .records = records, .num_records = count,
        .coeffs = coeffs, .coeff_count = coeff_count
    };
    return fn(collect->gpu_enc_user, &plan, bytes, JPH_GPU_ENCODE_STRIDE,
              missing, len0, lengths);
}

static exr_result jph_encode_gpu_batch(const exr_allocator *a,
    const JphEncCollect *collect, JphGpuEncOutputs *batch) {
    exr_jph_enc_record *records = collect->records.data;
    int32_t *coeffs = collect->coeffs.data;
    size_t count = collect->count, bytes;
    if (!count) return EXR_SUCCESS;
    if (!records || !coeffs) return EXR_ERROR_CORRUPT;
    for (size_t i = 0; i < count; ++i)
        if (!records[i].plane_is_i32 || records[i].kmax < 1u || records[i].kmax > 30u)
            return EXR_ERROR_UNSUPPORTED;
    if (jph_mul_ovf(count, JPH_GPU_ENCODE_STRIDE, &bytes)) return EXR_ERROR_CORRUPT;

    uint8_t *_Owned _Nullable data = exr_safec_malloc_u8(a, bytes);
    if (!data) return EXR_ERROR_OUT_OF_MEMORY;
    if (batch->bytes) {
        exr_safec_free(a, data);
        return EXR_ERROR_INVALID_ARGUMENT;
    }
    batch->byte_count = bytes;
    batch->bytes = data;
    batch->count = count;
    batch->cursor = 0;
    exr_result rc = jph_buffer_reserve_u32(a, &batch->missing, count);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_buffer_reserve_u32(a, &batch->len0, count);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_buffer_reserve_u32(a, &batch->lengths, count);
    if (rc != EXR_SUCCESS) return rc;
    uint32_t *missing = batch->missing.data;
    uint32_t *len0 = batch->len0.data;
    uint32_t *lengths = batch->lengths.data;
    uint8_t *out = batch->bytes;
    if (!out || !missing || !len0 || !lengths) return EXR_ERROR_OUT_OF_MEMORY;
    return jph_call_gpu_encode(collect, records, count, coeffs, collect->coeff_count,
                               out, count, missing, len0, lengths);
}

static void jph_enc_collect_free(const exr_allocator *a, JphEncCollect *_Empties collect) {
    jph_buffer_free_encode_record(a, &collect->records);
    jph_buffer_free_i32(a, &collect->coeffs);
}

static exr_result jph_enc_collect_block(const exr_allocator *a, JphEncCollect *ec,
    const JphPlane *pl, uint32_t x0, uint32_t y0, uint32_t width, uint32_t height,
    uint32_t kmax) {
    size_t next, needed, tile;
    if (x0 > pl->w || width > pl->w - x0 || y0 > pl->h || height > pl->h - y0 ||
        jph_mul_ovf(width, height, &tile) ||
        jph_add_ovf(ec->count, 1u, &next) || jph_add_ovf(ec->coeff_count, tile, &needed))
        return EXR_ERROR_CORRUPT;
    exr_result rc = jph_buffer_append_encode_record(a, &ec->records, ec->count, next);
    if (rc != EXR_SUCCESS) return rc;
    rc = jph_buffer_append_i32(a, &ec->coeffs, ec->coeff_count, needed);
    if (rc != EXR_SUCCESS) return rc;
    exr_jph_enc_record *records = ec->records.data;
    int32_t *coeffs = ec->coeffs.data;
    const int32_t *d32 = pl->d32.data;
    const int64_t *d64 = pl->d64.data;
    if (!records || !coeffs || (!d32 && !d64)) return EXR_ERROR_CORRUPT;

    records[ec->count] = (exr_jph_enc_record){
        .width = width, .height = height, .kmax = kmax,
        .plane_is_i32 = d32 != NULL, .coeff_offset = ec->coeff_count
    };
    /* The legacy plan records narrowed samples for CPU-only tiles too. */
    for (size_t y = 0; y < height; ++y) {
        size_t src = ((size_t)y0 + y) * pl->w + x0;
        size_t dst = ec->coeff_count + y * width;
        if (d32) {
            memcpy(coeffs + dst, d32 + src, width * sizeof(int32_t));
        } else if (d64) {
            for (size_t x = 0; x < width; ++x)
                coeffs[dst + x] = (int32_t)d64[src + x];
        }
    }
    ec->count = next;
    ec->coeff_count = needed;
    return EXR_SUCCESS;
}

static exr_result jph_collect_packet_blocks(const exr_allocator *a, const JphPlane *pl,
                                            JphSize comp_size, uint32_t res,
                                            uint32_t num_decomps, uint32_t kmax,
                                            JphEncCollect *ec) {
    JphBandGeom bands[4];
    int first_band, last_band, b;
    jph_build_band_geoms_from_size(comp_size, num_decomps, res, bands);
    first_band = (res == 0u) ? 0 : 1;
    last_band = (res == 0u) ? 0 : 3;
    for (b = first_band; b <= last_band; ++b) {
        uint32_t cbw, cbh, row_off = 0u, col_off = 0u, y, x;
        if (!bands[b].exists) continue;
        cbw = jph_divceil_u32(bands[b].w, 128u);
        cbh = jph_divceil_u32(bands[b].h, 32u);
        if (cbw == 0u || cbh == 0u) continue;
        jph_band_offsets(comp_size, num_decomps, res, (uint32_t)b, &row_off,
                         &col_off);
        for (y = 0u; y < cbh; ++y) {
            for (x = 0u; x < cbw; ++x) {
                uint32_t bx0 = x * 128u, by0 = y * 32u;
                uint32_t bwid = bands[b].w - bx0, bhgt = bands[b].h - by0;
                if (bwid > 128u) bwid = 128u;
                if (bhgt > 32u) bhgt = 32u;
                exr_result rc = jph_enc_collect_block(a, ec, pl, col_off + bx0,
                                                       row_off + by0, bwid, bhgt, kmax);
                if (rc != EXR_SUCCESS) return rc;
            }
        }
    }
    return EXR_SUCCESS;
}

/* ----------------------------------------------------------------------------
 * exr_jph_compress - main entry point.
 * ------------------------------------------------------------------------- */

static exr_result jph_compress_with_planes(const exr_codec_ctx *ctx,
                                    const uint8_t *__counted_by(n) block, size_t n,
                                    exr_out_buf *_Nullable out, JphEncCollect *_Nullable collect, JphPlanes *plane_set,
                                    JphBuffer_i32 *wavelet_temp, JphBuffer_u8 *codestream) {
    const exr_allocator *a;
    size_t buf_cap, buf_pos = 0;
    uint32_t c;
    exr_result rc;
    int mc_trans = 0;
    uint32_t wide_kmax = 33u;
    JphBuffer_u16 channel_map = {0};
    JphBuffer_u8 kmax_buf = {0};
    int is_rgb = 0;
    JphGpuEncOutputs gpu_out_storage = {0};
    JphPreparedBlocks prepared = {0};
    JphPreparedBlocks *prepared_ptr = NULL;
    JphGpuEncOutputs *gpu_out_ptr = NULL;

    if (!ctx || !block || (!collect && !out) ||
        ctx->num_channels <= 0 || ctx->num_channels > UINT16_MAX)
        return EXR_ERROR_INVALID_ARGUMENT;
    a = jph_allocator(ctx->alloc);
    size_t count = (size_t)ctx->num_channels;
    const exr_channel *channels = jph_channels(ctx->channels, ctx->num_channels, count);
    if (!channels) return EXR_ERROR_INVALID_ARGUMENT;

    for (c = 0; c < (uint32_t)ctx->num_channels; ++c) {
        const exr_channel *ch = &channels[c];
        if (ch->pixel_type != EXR_PIXEL_HALF &&
            ch->pixel_type != EXR_PIXEL_FLOAT &&
            ch->pixel_type != EXR_PIXEL_UINT) {
            return EXR_ERROR_UNSUPPORTED;
        }
        if (ch->x_sampling < 0 || ch->x_sampling > 255 ||
            ch->y_sampling < 0 || ch->y_sampling > 255) {
            return EXR_ERROR_INVALID_ARGUMENT;
        }
    }

    /* Detect an RGB triplet and build the codestream->file channel map so the
     * reversible color transform decorrelates R/G/B (codestream comps 0,1,2)
     * even when other channels (e.g. alpha) are present. */
    rc = jph_buffer_reserve_u16(a, &channel_map, count);
    if (rc != EXR_SUCCESS) goto done;
    uint16_t *cs2f = channel_map.data;
    if (!cs2f) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
    is_rgb = jph_make_channel_map(channels, cs2f, count);
    mc_trans = is_rgb;

    exr_jph_warmup_encode_tables();

    /* Each channel's K_max: 20 for HALF (int32 coefficients), at least 33
     * for FLOAT and UINT (int64), as OpenEXR writes them; the header gives
     * the wide ones a QCC. */
    rc = jph_buffer_reserve_u8(a, &kmax_buf, count);
    if (rc != EXR_SUCCESS) goto done;
    uint8_t *kmax = kmax_buf.data;
    if (!kmax) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }

    rc = jph_prepare_encode_planes(ctx, a, plane_set);
    if (rc != EXR_SUCCESS) goto done;

    JphPlane *planes = plane_set->data;
    if (!planes) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }

    JphPixelWindow window = {ctx->x, ctx->y, ctx->width, ctx->num_lines};
    rc = jph_pixels_to_planes(window, channels, count, planes, block, n);
    if (rc != EXR_SUCCESS) goto done;

    /* The int32 planes already hold NLT-mapped samples. */
    for (c = 0; c < (uint32_t)ctx->num_channels; ++c) {
        if (planes[c].d32.data || channels[c].pixel_type == EXR_PIXEL_UINT) continue;
        size_t samples = (size_t)planes[c].w * planes[c].h;
        rc = jph_apply_nlt_type3_i64(planes[c].d64.data, samples, 32u);
        if (rc != EXR_SUCCESS) goto done;
    }

    /* Forward RCT on the detected R/G/B planes (codestream comps 0,1,2 =
     * file channels cs2f[0..2]); the detection guarantees one type. */
    if (is_rgb) {
        uint16_t ri = cs2f[0], gi = cs2f[1], bi = cs2f[2];
        size_t cr = (size_t)planes[ri].w * planes[ri].h;
        if (planes[ri].d32.data)
            rc = exr_jph_forward_rct_i32(planes[ri].d32.data, planes[gi].d32.data,
                                         planes[bi].d32.data, cr);
        else
            rc = jph_forward_rct_i64(planes[ri].d64.data, planes[gi].d64.data,
                                     planes[bi].d64.data, cr);
        if (rc != EXR_SUCCESS) goto done;
    }

    uint64_t max_magnitude = 0;
    /* With spare workers, the int32 planes are transformed side by side. */
    int forward_done = 0;
    if (ctx->threads > 1 && count > 1) {
        rc = jph_forward_planes_i32_parallel(a, planes, count, 5, ctx->threads);
        if (rc != EXR_SUCCESS) goto done;
        forward_done = 1;
    }
    for (c = 0; c < (uint32_t)ctx->num_channels; ++c) {
        if (planes[c].d32.data) {
            if (forward_done) continue;
            rc = jph_forward_53_2d_i32_bounded_ws(a, planes[c].d32.data,
                                                  planes[c].w, planes[c].h, 5,
                                                  wavelet_temp);
            if (rc != EXR_SUCCESS) goto done;
            continue;
        }
        rc = jph_forward_53_2d_i64(a, planes[c].d64.data, planes[c].w,
                                   planes[c].h, 5);
        if (rc != EXR_SUCCESS) goto done;

        /* Color and wavelet transforms can produce coefficients whose
         * magnitude needs more than 33 bits. Size K_max before packing. */
        size_t samples;
        const int64_t *coefficients = planes[c].d64.data;
        if (!coefficients || jph_mul_ovf(planes[c].w, planes[c].h, &samples) ||
            samples > planes[c].d64.capacity) {
            rc = EXR_ERROR_CORRUPT;
            goto done;
        }
        for (size_t i = 0; i < samples; ++i) {
            uint64_t magnitude = jph_abs_i64_to_u64(coefficients[i]);
            if (magnitude > max_magnitude) max_magnitude = magnitude;
        }
    }
    {
        uint32_t required = 64u - (uint32_t)jph_clz64(max_magnitude);
        if (required > JPH_MAX_ENCODE_KMAX) {
            rc = EXR_ERROR_UNSUPPORTED;
            goto done;
        }
        if (required > wide_kmax) wide_kmax = required;
    }
    for (c = 0; c < (uint32_t)ctx->num_channels; ++c)
        kmax[c] = (uint8_t)(planes[c].d32.data ? 20u : wide_kmax);

    /* GPU encode seam: collect each code-block's coefficient tile + dims (in
     * res->comp->band->y->x order, matching the packet writer). */
    if (collect) {
        for (uint32_t res = 0u; res <= 5u; ++res) {
            for (c = 0; c < (uint32_t)ctx->num_channels; ++c) {
                JphPlane *pl = &planes[cs2f[c]];
                JphSize cs;
                cs.w = pl->w;
                cs.h = pl->h;
                rc = jph_collect_packet_blocks(a, pl, cs, res, 5u, kmax[cs2f[c]],
                                               collect);
                if (rc != EXR_SUCCESS) goto done;
            }
        }
        if (!collect->gpu_enc_fn) { rc = EXR_SUCCESS; goto done; }
        rc = jph_encode_gpu_batch(a, collect, &gpu_out_storage);
        if (rc != EXR_SUCCESS) goto done;
        gpu_out_ptr = &gpu_out_storage;
    }
    if (!out) { rc = EXR_ERROR_INVALID_ARGUMENT; goto done; }
    /* With spare workers, encode the code blocks in parallel first; the
     * packet writer then only assembles them. */
    if (!gpu_out_ptr && ctx->threads > 1) {
        rc = jph_prepare_blocks(a, planes, count, cs2f, kmax, 5u, ctx->threads,
                                &prepared);
        if (rc != EXR_SUCCESS) goto done;
        prepared_ptr = &prepared;
    }

    /* Estimate output buffer size */
    if (jph_mul_ovf(n ? n : 1u, 3u, &buf_cap) ||
        jph_add_ovf(buf_cap, 65536u, &buf_cap)) {
        rc = EXR_ERROR_CORRUPT;
        goto done;
    }
    rc = jph_buffer_reserve_u8(a, codestream, buf_cap);
    if (rc != EXR_SUCCESS) goto done;
    uint8_t *buf = codestream->data;
    if (!buf) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }

    {
        JphWriter writer = jph_writer_make(buf, buf_cap);
        size_t sot_offset;
        rc = jph_write_headers(&writer, (uint32_t)ctx->width, (uint32_t)ctx->num_lines,
                               channels, count, cs2f,
                               mc_trans, kmax, &sot_offset);
        if (rc != EXR_SUCCESS) goto done;

        for (uint32_t res = 0u; res <= 5u; ++res) {
            for (c = 0; c < (uint32_t)ctx->num_channels; ++c) {
                JphPlane *pl = &planes[cs2f[c]];
                JphSize cs;
                cs.w = pl->w;
                cs.h = pl->h;
                rc = jph_write_packet_for_component_res(a, &writer, pl, cs,
                                                        res, 5u, kmax[cs2f[c]],
                                                        gpu_out_ptr, prepared_ptr);
                if (rc != EXR_SUCCESS) goto done;
            }
        }

        if ((gpu_out_ptr && gpu_out_ptr->cursor != gpu_out_ptr->count) ||
            (prepared_ptr && prepared_ptr->cursor != prepared_ptr->count)) {
            rc = EXR_ERROR_CORRUPT;
            goto done;
        }
        rc = jph_finish_codestream(&writer, sot_offset);
        if (rc != EXR_SUCCESS) goto done;
        buf_pos = writer.pos;
    }

    {
        uint8_t *_Owned _Nullable final = exr_safec_malloc_u8(a, buf_pos);
        if (!final) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
        memcpy(final, buf, buf_pos);
        exr_safec_free(a, _Take(out->data));
        out->data = final;
        out->size = buf_pos;
    }

done:
    jph_buffer_free_u16(a, &channel_map);
    jph_buffer_free_u8(a, &kmax_buf);
    jph_gpu_outputs_free(a, &gpu_out_storage);
    jph_prepared_blocks_free(a, &prepared);
    return rc;
}

static exr_result jph_compress_impl(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(n) block, size_t n,
    exr_out_buf *_Nullable out, JphEncCollect *_Nullable collect) {
    const exr_allocator *a = jph_allocator(ctx->alloc);
    exr_context *_Nullable context = ctx->context;
    /* Saves without a context use the process cache, as loads do. */
    if (!context) context = jph_save_cache(a);
    if (context && jph_context_can_cache(context, a)) {
        JphContextState *_Owned _Nullable state = jph_context_acquire(context, a);
        if (!state) return EXR_ERROR_OUT_OF_MEMORY;
        exr_result rc = jph_compress_with_planes(ctx, block, n, out, collect,
            &state->enc_planes, &state->enc_temp, &state->enc_out);
        jph_context_restore(context, a, state);
        return rc;
    }
    JphPlanes planes = {0};
    JphBuffer_i32 temp = {0};
    JphBuffer_u8 codestream = {0};
    exr_result rc = jph_compress_with_planes(ctx, block, n, out, collect, &planes,
                                             &temp, &codestream);
    jph_planes_free(a, &planes);
    jph_buffer_free_i32(a, &temp);
    jph_buffer_free_u8(a, &codestream);
    return rc;
}

exr_result exr_jph_compress(const exr_codec_ctx *ctx, const uint8_t *__counted_by(n) block,
                            size_t n, exr_out_buf *out) {
    if (!ctx || !block || !out || out->data) return EXR_ERROR_INVALID_ARGUMENT;
    out->size = 0;
    return out->status = jph_compress_impl(ctx, block, n, out, NULL);
}

exr_result exr_jph_compress_gpu(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(n) block, size_t n, exr_out_buf *out,
    exr_jph_gpu_block_encode_fn fn, void *user) {
    if (!ctx || !block || !out || out->data || !fn)
        return EXR_ERROR_INVALID_ARGUMENT;
    const exr_allocator *a = jph_allocator(ctx->alloc);
    JphEncCollect collect;
    jph_enc_collect_init(&collect);
    collect.gpu_enc_fn = fn;
    collect.gpu_enc_user = user;
    out->size = 0;
    exr_result rc = jph_compress_impl(ctx, block, n, out, &collect);
    out->status = rc;
    jph_enc_collect_free(a, &collect);
    return rc;
}

exr_result exr_jph_collect_encode_blocks(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(n) block, size_t n, exr_jph_enc_plan *out) {
    if (!ctx || !block || !out) return EXR_ERROR_INVALID_ARGUMENT;
    if (out->records) return EXR_ERROR_INVALID_ARGUMENT;
    if (out->coeffs) return EXR_ERROR_INVALID_ARGUMENT;
    out->num_records = 0;
    out->records = NULL;
    out->coeff_count = 0;
    out->coeffs = NULL;
    const exr_allocator *a = jph_allocator(ctx->alloc);
    JphEncCollect collect;
    jph_enc_collect_init(&collect);
    exr_result rc = jph_compress_impl(ctx, block, n, NULL, &collect);
    if (rc != EXR_SUCCESS) {
        jph_enc_collect_free(a, &collect);
        return rc;
    }
    exr_jph_enc_record *_Owned _Nullable records =
        jph_buffer_take_encode_record(&collect.records, collect.count);
    int32_t *_Owned _Nullable coeffs = jph_buffer_take_i32(&collect.coeffs, collect.coeff_count);
    out->num_records = collect.count;
    out->records = records;
    out->coeff_count = collect.coeff_count;
    out->coeffs = coeffs;
    return EXR_SUCCESS;
}

void exr_jph_enc_plan_free(const exr_allocator *a, exr_jph_enc_plan *plan) {
    if (!plan) return;
    if (!a) a = jph_default_allocator();
    exr_safec_free(a, _Take(plan->records));
    exr_safec_free(a, _Take(plan->coeffs));
    plan->num_records = 0;
    plan->records = NULL;
    plan->coeff_count = 0;
    plan->coeffs = NULL;
}


exr_result exr_jph_encode_one_block_i32(const exr_jph_enc_record *rec,
                                        const int32_t *__counted_by(coeff_count) coeffs, size_t coeff_count,
                                        uint8_t *__counted_by(out_cap) out,
                                        size_t out_cap, uint32_t *out_missing,
                                        uint32_t *out_len0, size_t *out_size) {
    uint32_t lengths[2] = {0u, 0u};
    uint32_t missing = rec ? rec->kmax : 0u;
    exr_result rc;
    if (!rec || !coeffs || !out || !out_size) return EXR_ERROR_INVALID_ARGUMENT;
    rc = jph_encode_block(NULL, coeffs, coeff_count, rec->width, 0u, 0u, rec->width,
                          rec->height, rec->kmax, &missing, lengths, out,
                          out_cap, out_size);
    if (out_missing) *out_missing = missing;
    if (out_len0) *out_len0 = lengths[0];
    return rc;
}
