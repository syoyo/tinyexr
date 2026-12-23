/*
 * tir - public API: validation, option resolution, sampler lifecycle.
 *
 * A sampler owns its coefficient tables, ring buffers and scratch rows as
 * separate counted allocations from the caller's allocator, with all sizes
 * computed through overflow-checked arithmetic.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdlib.h>

#include "tir_internal.h"
#include "tir_contracts.h"

/* ---- result strings / allocator --------------------------------------------- */

const char *tir_result_string(tir_result r) {
    switch (r) {
        case TIR_SUCCESS:
            return "success";
        case TIR_WOULD_BLOCK:
            return "would block";
        case TIR_ERROR_INVALID_ARGUMENT:
            return "invalid argument";
        case TIR_ERROR_OUT_OF_MEMORY:
            return "out of memory";
        case TIR_ERROR_UNSUPPORTED:
            return "unsupported";
        case TIR_ERROR_TOO_LARGE:
            return "size overflow";
        case TIR_ERROR_NONFINITE:
            return "nonfinite pixels";
        case TIR_ERROR_ORDER:
            return "rows pushed out of order";
        default:
            return "unknown";
    }
}

/* ---- options ------------------------------------------------------------------ */

void tir_options_init(tir_options *opt) {
    if (!opt) return;
    tir__zero_options(opt);
    opt->filter_x = TIR_FILTER_AUTO;
    opt->filter_y = TIR_FILTER_AUTO;
    opt->edge_x = TIR_EDGE_CLAMP;
    opt->edge_y = TIR_EDGE_CLAMP;
    opt->filter_scale = 1.0f;
    opt->gaussian_sigma = 0.5f;
    opt->mode = TIR_MODE_GENERAL;
    opt->antiring = -1.0f; /* auto */
    opt->clamp_min = -TIR_INF_F;
    opt->clamp_max = TIR_INF_F;
    opt->nonfinite = TIR_NONFINITE_KEEP;
    opt->alpha = TIR_ALPHA_PREMULTIPLY;
    opt->normal_encoding = TIR_NORMAL_SNORM;
    opt->normal_renormalize = 1;
    opt->registration = TIR_REG_CELL_CENTERED;
}

static int filter_has_negative_lobes(tir_filter f) {
    return f == TIR_FILTER_MITCHELL || f == TIR_FILTER_CATMULL_ROM ||
           f == TIR_FILTER_LANCZOS2 || f == TIR_FILTER_LANCZOS3 ||
           f == TIR_FILTER_KAISER;
}

static tir_filter resolve_filter(tir_filter f, tir_mode mode, int is_down) {
    if (f != TIR_FILTER_AUTO) return f;
    switch (mode) {
        case TIR_MODE_NORMAL_MAP:
            return TIR_FILTER_TRIANGLE;
        case TIR_MODE_HEIGHTMAP:
            return is_down ? TIR_FILTER_BOX : TIR_FILTER_TRIANGLE;
        default:
            return TIR_FILTER_MITCHELL;
    }
}

/* Linear map from stored value to signed normal component: n = a*v + b. */
static void normal_map_coeffs(tir_normal_enc enc, tir_pixel_type t, float *a,
                              float *b) {
    *a = 1.0f;
    *b = 0.0f;
    switch (enc) {
        case TIR_NORMAL_SNORM:
            break;
        case TIR_NORMAL_UNORM:
            *a = 2.0f;
            *b = -1.0f;
            break;
        case TIR_NORMAL_UNORM_C127:
            *a = 2.0f;
            *b = (t == TIR_U8)    ? -254.0f / 255.0f
                 : (t == TIR_U16) ? -65534.0f / 65535.0f
                                  : -1.0f;
            break;
        case TIR_NORMAL_RG:
            if (t == TIR_U8 || t == TIR_U16) {
                *a = 2.0f;
                *b = -1.0f;
            }
            break;
    }
}

static tir_result validate_options(const tir_options *o) {
    if ((int)o->filter_x < 0 || o->filter_x > TIR_FILTER_KAISER ||
        (int)o->filter_y < 0 || o->filter_y > TIR_FILTER_KAISER)
        return TIR_ERROR_INVALID_ARGUMENT;
    if ((int)o->edge_x < 0 || o->edge_x > TIR_EDGE_WRAP || (int)o->edge_y < 0 ||
        o->edge_y > TIR_EDGE_WRAP)
        return TIR_ERROR_INVALID_ARGUMENT;
    if ((int)o->mode < 0 || o->mode > TIR_MODE_HEIGHTMAP)
        return TIR_ERROR_INVALID_ARGUMENT;
    if ((int)o->nonfinite < 0 || o->nonfinite > TIR_NONFINITE_ERROR)
        return TIR_ERROR_INVALID_ARGUMENT;
    if ((int)o->alpha < 0 || o->alpha > TIR_ALPHA_STRAIGHT)
        return TIR_ERROR_INVALID_ARGUMENT;
    if ((int)o->normal_encoding < 0 || o->normal_encoding > TIR_NORMAL_RG)
        return TIR_ERROR_INVALID_ARGUMENT;
    if ((int)o->registration < 0 || o->registration > TIR_REG_GRID_VERTEX)
        return TIR_ERROR_INVALID_ARGUMENT;
    if (!(o->filter_scale > 0.0f) || !tir__finite32(o->filter_scale) ||
        o->filter_scale > 64.0f)
        return TIR_ERROR_INVALID_ARGUMENT;
    if (!(o->gaussian_sigma > 0.0f) || !tir__finite32(o->gaussian_sigma) ||
        o->gaussian_sigma > 32.0f)
        return TIR_ERROR_INVALID_ARGUMENT;
    if (tir__isnan32(o->antiring) || o->antiring > 1.0f)
        return TIR_ERROR_INVALID_ARGUMENT;
    if (tir__isnan32(o->clamp_min) || tir__isnan32(o->clamp_max) ||
        o->clamp_min > o->clamp_max)
        return TIR_ERROR_INVALID_ARGUMENT;
    return TIR_SUCCESS;
}

/* ---- owned buffers ------------------------------------------------------------ */

static void axis_release(const tir_allocator *a, tir__axis *ax) {
    tir__free_i32(a, _Take(ax->start));
    tir__free_i32(a, _Take(ax->count));
    tir__free_f32(a, _Take(ax->w));
    tir__free_i32(a, _Take(ax->exc_idx));
    tir__free_f32(a, _Take(ax->exc_w));
    tir__free_i32(a, _Take(ax->ar_start));
    tir__free_i32(a, _Take(ax->ar_count));
}

static int axis_alloc(const tir_allocator *a, int d, const tir__axis_dims *dm,
                      tir__axis *ax) {
    size_t dn = (size_t)d;
    size_t wn, en;
    if (!tir__mul_ok(dn, (size_t)dm->padded, &wn)) return 0;
    if (!tir__mul_ok((size_t)dm->n_exc, (size_t)dm->taps, &en)) return 0;

    tir__free_i32(a, _Take(ax->start));
    tir__free_i32(a, _Take(ax->count));
    tir__free_f32(a, _Take(ax->w));
    tir__free_i32(a, _Take(ax->exc_idx));
    tir__free_f32(a, _Take(ax->exc_w));
    tir__free_i32(a, _Take(ax->ar_start));
    tir__free_i32(a, _Take(ax->ar_count));
    {
        int32_t *_Owned _Nullable p = tir__alloc_i32(a, dn);
        if (!p) return 0;
        _Set(ax->start, ax->start_n, p, dn);
    }
    {
        int32_t *_Owned _Nullable p = tir__alloc_i32(a, dn);
        if (!p) return 0;
        _Set(ax->count, ax->count_n, p, dn);
    }
    {
        float *_Owned _Nullable p = tir__alloc_f32(a, wn);
        if (!p) return 0;
        _Set(ax->w, ax->w_n, p, wn);
    }
    if (en) {
        int32_t *_Owned _Nullable p = tir__alloc_i32(a, en);
        if (!p) return 0;
        _Set(ax->exc_idx, ax->exc_idx_n, p, en);
        {
            float *_Owned _Nullable q = tir__alloc_f32(a, en);
            if (!q) return 0;
            _Set(ax->exc_w, ax->exc_w_n, q, en);
        }
    }
    {
        int32_t *_Owned _Nullable p = tir__alloc_i32(a, dn);
        if (!p) return 0;
        _Set(ax->ar_start, ax->ar_start_n, p, dn);
    }
    {
        int32_t *_Owned _Nullable p = tir__alloc_i32(a, dn);
        if (!p) return 0;
        _Set(ax->ar_count, ax->ar_count_n, p, dn);
    }
    return 1;
}

static void sampler_release(const tir_allocator *a, tir_sampler *_Owned _Nullable s) {
    if (!s) return;
    axis_release(a, &s->fx);
    axis_release(a, &s->fy);
    tir__free_f32(a, _Take(s->ring));
    tir__free_f32(a, _Take(s->ring_mn));
    tir__free_f32(a, _Take(s->ring_mx));
    tir__free_i32(a, _Take(s->ring_srcy));
    tir__free_f32(a, _Take(s->decode_row));
    tir__free_f32(a, _Take(s->staging));
    tir__free_f32(a, _Take(s->stage_mn));
    tir__free_f32(a, _Take(s->stage_mx));
    tir__free_f32(a, _Take(s->vstaging));
    tir__free_f32(a, _Take(s->vs_mn));
    tir__free_f32(a, _Take(s->vs_mx));
    tir__free_f32(a, _Take(s->stage_tmp));
    tir__free_f32(a, _Take(s->repwin));
    tir__free_sampler(a, s);
}

/* ---- sampler create ------------------------------------------------------------ */

tir_result tir__sampler_create(const tir_allocator *a, int src_w, int src_h,
                               int dst_w, int dst_h, int channels,
                               tir_pixel_type src_type, tir_pixel_type dst_type,
                               const tir_options *opt, tir_sampler_out *out) {
    tir_options o;
    tir__axis_params px, py;
    tir__axis_dims dx, dy;
    tir_result rc;
    int wc, premult, hicomp_ch, ring_cap, do_ar, v_first;
    int ok = 1;
    float ar_strength;
    size_t ring_stride;
    size_t ring_n = 0, srcy_n = 0, dec_n = 0, stg_n = 0, vs_n = 0, rep_n = 0,
           scratch_n = 0, dec_w = 0, win_max = 0;

    if (!out) return TIR_ERROR_INVALID_ARGUMENT;
    if (!a) a = tir__default_allocator();
    if (src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0)
        return TIR_ERROR_INVALID_ARGUMENT;
    if (src_w > TIR_MAX_DIMENSION || src_h > TIR_MAX_DIMENSION ||
        dst_w > TIR_MAX_DIMENSION || dst_h > TIR_MAX_DIMENSION)
        return TIR_ERROR_INVALID_ARGUMENT;
    if (channels < 1 || channels > 4) return TIR_ERROR_INVALID_ARGUMENT;
    if ((int)src_type < 0 || src_type > TIR_U16 || (int)dst_type < 0 ||
        dst_type > TIR_U16)
        return TIR_ERROR_INVALID_ARGUMENT;

    if (opt)
        o = *opt;
    else
        tir_options_init(&o);
    rc = validate_options(&o);
    if (!TIR_OK(rc)) return rc;

    /* -- resolve mode-dependent settings ---------------------------------- */
    wc = channels;
    if (o.mode == TIR_MODE_NORMAL_MAP) {
        if (o.normal_encoding == TIR_NORMAL_RG) {
            if (channels != 2) return TIR_ERROR_UNSUPPORTED;
            wc = 3;
        } else if (channels != 3) {
            return TIR_ERROR_UNSUPPORTED;
        }
    }
    o.filter_x = resolve_filter(o.filter_x, o.mode, dst_w < src_w);
    o.filter_y = resolve_filter(o.filter_y, o.mode, dst_h < src_h);
    if (o.antiring < 0.0f) {
        ar_strength = (o.mode == TIR_MODE_HEIGHTMAP &&
                       (filter_has_negative_lobes(o.filter_x) ||
                        filter_has_negative_lobes(o.filter_y)))
                          ? 1.0f
                          : 0.0f;
    } else {
        ar_strength = o.antiring;
    }
    o.antiring = ar_strength;
    do_ar = ar_strength > 0.0f;
    premult = (o.mode == TIR_MODE_GENERAL && channels == 4 &&
               o.alpha == TIR_ALPHA_PREMULTIPLY);
    hicomp_ch = 0;
    if (o.hicomp && o.mode != TIR_MODE_NORMAL_MAP)
        hicomp_ch = (channels == 4) ? 3 : wc;

    /* -- coefficient tables ------------------------------------------------ */
    px.s = src_w;
    px.d = dst_w;
    px.filter = o.filter_x;
    px.edge = o.edge_x;
    px.reg = o.registration;
    px.filter_scale = o.filter_scale;
    px.gaussian_sigma = o.gaussian_sigma;
    py = px;
    py.s = src_h;
    py.d = dst_h;
    py.filter = o.filter_y;
    py.edge = o.edge_y;
    rc = tir__axis_measure(&px, &dx);
    if (!TIR_OK(rc)) return rc;
    rc = tir__axis_measure(&py, &dy);
    if (!TIR_OK(rc)) return rc;

    ring_cap = dy.n_exc > 0 ? src_h : dy.taps;
    if (ring_cap < 1) ring_cap = 1;
    /* Pass order by multiply count: horizontal-first filters src_h rows in x
     * then dst rows in y; vertical-first blends dst_h source-width rows in y
     * then filters them in x. Worth 20-40% typically, ~3x when the resize is
     * strongly anisotropic. */
    {
        double h_cost = (double)src_h * dst_w * dx.taps +
                        (double)dst_h * dst_w * dy.taps;
        double v_cost = (double)dst_h * src_w * dy.taps +
                        (double)dst_h * dst_w * dx.taps;
        v_first = v_cost < h_cost;
    }
    /* +4 write slack for the 3-channel SIMD horizontal kernels; padded to
     * dodge 4K cache aliasing between ring entries */
    ring_stride = tir__align_up(
        (size_t)(v_first ? src_w : dst_w) * (size_t)wc + 4, 16);
    if ((ring_stride * sizeof(float)) % 4096 == 0) ring_stride += 16;

    /* -- per-buffer element counts (overflow-checked) ---------------------- */
    if (!tir__add_ok((size_t)src_w, (size_t)dx.padded, &dec_w)) ok = 0;
    if (ok && !tir__mul_ok((size_t)ring_cap, ring_stride, &ring_n)) ok = 0;
    if (ok && !tir__mul_ok(dec_w, (size_t)wc, &dec_n)) ok = 0;
    if (ok && (!tir__mul_ok((size_t)dst_w, (size_t)wc, &stg_n) ||
               !tir__add_ok(stg_n, 4u, &stg_n)))
        ok = 0;
    if (ok && !tir__mul_ok((size_t)src_w, (size_t)wc, &vs_n)) ok = 0;
    srcy_n = (size_t)ring_cap;
    rep_n = 0;
    if (ok && o.nonfinite == TIR_NONFINITE_REPAIR) {
        if (!tir__mul_ok((size_t)src_w, (size_t)channels, &rep_n) ||
            !tir__mul_ok(rep_n, 3u, &rep_n))
            ok = 0;
    }
    win_max = (size_t)(dx.win_max > dy.win_max ? dx.win_max : dy.win_max);
    if (ok && !tir__mul_ok(2u, win_max, &scratch_n)) ok = 0;
    if (!ok) return TIR_ERROR_TOO_LARGE;

    /* -- allocate sampler and its buffers ---------------------------------- */
    {
        tir_sampler *_Owned _Nullable s = tir__alloc_sampler(a);
        if (!s) return TIR_ERROR_OUT_OF_MEMORY;
        s->alloc = *a;
        s->opt = o;
        s->sw = src_w;
        s->sh = src_h;
        s->dw = dst_w;
        s->dh = dst_h;
        s->ch = channels;
        s->wc = wc;
        s->st = src_type;
        s->dt = dst_type;
        s->v_first = v_first;
        s->ring_cap = ring_cap;
        s->ring_stride = ring_stride;
        s->premult = premult;
        s->already_premult = (o.alpha == TIR_ALPHA_PREMULTIPLIED);
        s->hicomp_ch = hicomp_ch;
        s->ar_strength = ar_strength;
        /* highlight compression clamps negatives to 0 after expand -- but only
         * when it is actually applied (hicomp_ch != 0). Guarding on hicomp_ch
         * rather than the raw flag avoids clamping legitimately-signed data
         * (e.g. normal-map X/Y components, where hicomp is disabled). */
        s->clamp_lo = hicomp_ch && o.clamp_min < 0.0f ? 0.0f : o.clamp_min;
        s->clamp_hi = o.clamp_max;
        s->do_clamp = (s->clamp_lo > -TIR_INF_F) || (s->clamp_hi < TIR_INF_F);
        tir__set_nlen(s, &o);
        normal_map_coeffs(o.normal_encoding, src_type, &s->n_dec_a,
                          &s->n_dec_b);
        normal_map_coeffs(o.normal_encoding, dst_type, &s->n_enc_a,
                          &s->n_enc_b);

        if (!axis_alloc(a, dst_w, &dx, &s->fx) ||
            !axis_alloc(a, dst_h, &dy, &s->fy))
            goto oom;
        {
            float *_Owned _Nullable q = tir__alloc_f32(a, ring_n);
            if (!q) goto oom;
            tir__free_f32(a, _Take(s->ring));
            _Set(s->ring, s->ring_n, q, ring_n);
        }
        if (do_ar && !v_first) {
            float *_Owned _Nullable q = tir__alloc_f32(a, ring_n);
            if (!q) goto oom;
            tir__free_f32(a, _Take(s->ring_mn));
            _Set(s->ring_mn, s->ring_mn_n, q, ring_n);
            {
                float *_Owned _Nullable q2 = tir__alloc_f32(a, ring_n);
                if (!q2) goto oom;
                tir__free_f32(a, _Take(s->ring_mx));
                _Set(s->ring_mx, s->ring_mx_n, q2, ring_n);
            }
        }
        {
            int32_t *_Owned _Nullable q = tir__alloc_i32(a, srcy_n);
            if (!q) goto oom;
            tir__free_i32(a, _Take(s->ring_srcy));
            _Set(s->ring_srcy, s->srcy_n, q, srcy_n);
        }
        {
            float *_Owned _Nullable q = tir__alloc_f32(a, dec_n);
            if (!q) goto oom;
            tir__free_f32(a, _Take(s->decode_row));
            _Set(s->decode_row, s->decode_n, q, dec_n);
        }
        {
            float *_Owned _Nullable q = tir__alloc_f32(a, stg_n);
            if (!q) goto oom;
            tir__free_f32(a, _Take(s->staging));
            _Set(s->staging, s->staging_n, q, stg_n);
        }
        if (do_ar) {
            float *_Owned _Nullable q = tir__alloc_f32(a, stg_n);
            if (!q) goto oom;
            tir__free_f32(a, _Take(s->stage_mn));
            _Set(s->stage_mn, s->stage_mn_n, q, stg_n);
            {
                float *_Owned _Nullable q2 = tir__alloc_f32(a, stg_n);
                if (!q2) goto oom;
                tir__free_f32(a, _Take(s->stage_mx));
                _Set(s->stage_mx, s->stage_mx_n, q2, stg_n);
            }
        }
        if (v_first) {
            float *_Owned _Nullable q = tir__alloc_f32(a, dec_n);
            if (!q) goto oom;
            tir__free_f32(a, _Take(s->vstaging));
            _Set(s->vstaging, s->vstaging_n, q, dec_n);
            if (do_ar) {
                float *_Owned _Nullable q2 = tir__alloc_f32(a, vs_n);
                if (!q2) goto oom;
                tir__free_f32(a, _Take(s->vs_mn));
                _Set(s->vs_mn, s->vs_mn_n, q2, vs_n);
                {
                    float *_Owned _Nullable q3 = tir__alloc_f32(a, vs_n);
                    if (!q3) goto oom;
                    tir__free_f32(a, _Take(s->vs_mx));
                    _Set(s->vs_mx, s->vs_mx_n, q3, vs_n);
                }
                {
                    float *_Owned _Nullable q4 = tir__alloc_f32(a, stg_n);
                    if (!q4) goto oom;
                    tir__free_f32(a, _Take(s->stage_tmp));
                    _Set(s->stage_tmp, s->stage_tmp_n, q4, stg_n);
                }
            }
        }
        if (rep_n) {
            float *_Owned _Nullable q = tir__alloc_f32(a, rep_n);
            if (!q) goto oom;
            tir__free_f32(a, _Take(s->repwin));
            _Set(s->repwin, s->repwin_n, q, rep_n);
        }

        /* kernels: deterministic pins the scalar reference set */
        if (o.deterministic) {
            tir__kernels_set_scalar(&s->k);
        } else {
            tir__kernels_init();
            tir__kernel_copy(&s->k);
        }

        {
            double *_Owned _Nullable scratch = tir__alloc_f64(a, scratch_n);
            if (!scratch) goto oom;
            tir__axis_fill(&px, &dx, &s->fx, scratch, scratch_n);
            tir__axis_fill(&py, &dy, &s->fy, scratch, scratch_n);
            tir__free_f64(a, scratch);
        }

        tir__reset(s);
        {
            tir_sampler *_Owned _Nullable old = _Take(out->p);
            tir__discard_sampler(old);
        }
        out->p = s;
        return TIR_SUCCESS;

    oom:
        sampler_release(a, s);
        return TIR_ERROR_OUT_OF_MEMORY;
    }
}

/* ---- whole image ------------------------------------------------------------------ */

/* Produce destination rows [y0, y1). Band runs (y0 > 0) fast-forward the
 * push cursor to the first source row the band's window needs. */
tir_result tir__run_range(tir_sampler *s,
                          const uint8_t *__counted_by(src_bytes) src,
                          size_t src_bytes, size_t src_row_stride_bytes,
                          uint8_t *__counted_by(dst_bytes) dst,
                          size_t dst_bytes, size_t dst_row_stride_bytes,
                          int y0, int y1) {
    (void)src_bytes;
    (void)dst_bytes;
    if (!s || !s->fy.start) return TIR_ERROR_INVALID_ARGUMENT;
    tir__reset(s);
    s->cur_dst = y0;
    if (y0 > 0) {
        /* Fast-forward the push cursor only when the whole band lies inside the
         * contiguous "fast" range. Any exception output in the band (a WRAP or
         * REFLECT border) may reference an arbitrary source row -- e.g. a WRAP
         * bottom output wraps back to row 0 -- so those rows must be pushed;
         * start from row 0 in that case. (Bands with exceptions already buffer
         * the whole image, since n_exc>0 forces ring_cap = src_h.) */
        int band_fast = (y0 >= s->fy.fast_lo && y1 <= s->fy.fast_hi);
        int first = 0;
        if (band_fast) {
            /* start[] is NOT monotonic: an output whose center lands exactly
             * on an integer source row collapses to a single-tap window (the
             * off-integer taps of a windowed-sinc are exactly zero), spiking
             * its start above its neighbours'. Fast-forward to the minimum
             * start over the whole band so no row a later output needs is
             * skipped -- otherwise the band deadlocks (pull waits on a row the
             * push cursor stepped past). */
            int q;
            first = s->fy.start[y0];
            for (q = y0 + 1; q < y1; ++q)
                if (s->fy.start[q] < first) first = s->fy.start[q];
        }
        if (s->opt.nonfinite == TIR_NONFINITE_REPAIR && first > 0)
            first--; /* one extra row so the repair window is complete */
        s->rows_pushed = first;
        s->push_base = first;
    }
    while (s->cur_dst < y1) {
        int dy;
        _Slice(uint8_t, drow, dst,
               (size_t)s->cur_dst * dst_row_stride_bytes,
               dst_row_stride_bytes);
        tir_result rc = tir__pull_row(s, &dy, drow, drow_n);
        if (rc == TIR_WOULD_BLOCK) {
            _Slice(const uint8_t, srow, src,
                   (size_t)s->rows_pushed * src_row_stride_bytes,
                   src_row_stride_bytes);
            if (s->rows_pushed >= s->sh)
                return TIR_ERROR_INVALID_ARGUMENT; /* unreachable */
            rc = tir__push_row(s, s->rows_pushed, srow, srow_n);
            if (!TIR_OK(rc)) return rc;
            continue;
        }
        if (!TIR_OK(rc)) return rc;
        if (dy >= s->dh) break;
    }
    return TIR_SUCCESS;
}
