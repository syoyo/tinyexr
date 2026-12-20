/*
 * tir - streaming ring-buffer resample engine (horizontal-first).
 *
 * push_row: convert -> scrub -> decode -> premult -> compress -> horizontal
 * pass into the ring (plus reduced-footprint min/max rows for anti-ringing).
 * pull_row: vertical pass over resident ring rows -> anti-ring clamp (once,
 * after both passes; ring rows are never clamped) -> expand -> unpremult ->
 * renormalize -> output clamp -> encode.
 *
 * Every arena buffer is reached through the counted views in tir_safec.h;
 * the sampler's own layout is the contract.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "tir_internal.h"
#include "tir_safec.h"

/* Ring slot holding source row `src_y`; `base` is the whole ring. */
static const float *__bidi_indexable ring_row(const float *__bidi_indexable base,
                                              tir_sampler *s, int src_y) {
    return base + (size_t)(src_y % s->ring_cap) * s->ring_stride;
}

/* Floats per filtering-domain row (decode_row / vstaging). */
static size_t row_len(const tir_sampler *s) {
    return ((size_t)s->sw + (size_t)s->fx.padded) * (size_t)s->wc;
}

void tir__reset(tir_sampler *s) {
    int i, ring_cap;
    size_t decn = row_len(s);
    size_t used = (size_t)s->sw * (size_t)s->wc;

    s->rows_pushed = 0;
    s->push_base = 0;
    s->cur_dst = 0;
    s->last_pending = 0;
    s->err_sticky = TIR_SUCCESS;
    ring_cap = s->ring_cap;
    for (i = 0; i < ring_cap; ++i) tir_sc_srcy(s, (size_t)ring_cap)[i] = -1;
    /* zero the decode-row slack so padded horizontal taps read finite 0s */
    memset(tir_sc_decode_row(s, decn) + used, 0, (decn - used) * sizeof(float));
    if (tir_sc_has_vstaging(s))
        memset(tir_sc_vstaging(s, decn) + used, 0, (decn - used) * sizeof(float));
}

/* ---- horizontal helpers ----------------------------------------------------- */

/* Wrap-border exception outputs: scalar gather over explicit indices. */
static void h_exc_dot(const tir__axis *ax, int dw,
                      const float *__unsafe_indexable src,
                      float *__counted_by(dn) dst, size_t dn, int wc, int x) {
    int e = (x < ax->fast_lo) ? x : ax->fast_lo + (x - ax->fast_hi);
    size_t taps = (size_t)ax->taps;
    size_t nex = (size_t)ax->n_exc * taps;
    const int32_t *__bidi_indexable idx =
        tir_sc_axis_exc_idx(ax, nex) + (size_t)e * taps;
    const float *__bidi_indexable ew =
        tir_sc_axis_exc_w(ax, nex) + (size_t)e * taps;
    int c, t, cnt = tir_sc_axis_count(ax, (size_t)dw)[x];
    (void)dn; /* bound only under Safe C */
    for (c = 0; c < wc; ++c) {
        float acc = 0.0f;
        for (t = 0; t < cnt; ++t) {
            int32_t si = idx[t];
            /* the (index, weight) pairs are the caller's run table; every
             * index lands inside the source row the caller sized */
            __unsafe { acc += ew[t] * src[(size_t)si * (size_t)wc + c]; }
        }
        dst[(size_t)x * (size_t)wc + c] = acc;
    }
}

/* Convert one raw source row into f32 at dst. */
static void convert_in(tir_sampler *s, float *__counted_by(n) dst,
                       const void *src, size_t n) {
    switch (s->st) {
        case TIR_F32:
            memcpy(dst, tir_sc_u8_cspan(src, n * sizeof(float)),
                   n * sizeof(float));
            break;
        case TIR_F16:
            s->k.f16_to_f32(dst, tir_sc_u16_cspan(src, n), n);
            break;
        case TIR_U8:
            s->k.u8_to_f32(dst, tir_sc_u8_cspan(src, n), n);
            break;
        default:
            s->k.u16_to_f32(dst, tir_sc_u16_cspan(src, n), n);
            break;
    }
}

static void convert_out(tir_sampler *s, void *dst, const float *__counted_by(n) src,
                        size_t n) {
    switch (s->dt) {
        case TIR_F32:
            memcpy(tir_sc_u8_span(dst, n * sizeof(float)), src,
                   n * sizeof(float));
            break;
        case TIR_F16:
            s->k.f32_to_f16(tir_sc_u16_span(dst, n), src, n);
            break;
        case TIR_U8:
            s->k.f32_to_u8(tir_sc_u8_span(dst, n), src, n);
            break;
        default:
            s->k.f32_to_u16(tir_sc_u16_span(dst, n), src, n);
            break;
    }
}

/* Horizontal pass: one filtering-domain source-width row -> dst-width row. */
static void h_pass(tir_sampler *s, const float *__unsafe_indexable src,
                   float *__counted_by(n) out, size_t n) {
    int x;
    (void)n; /* bound only under Safe C */
    for (x = 0; x < s->fx.fast_lo; ++x)
        h_exc_dot(&s->fx, s->dw, src, out, n, s->wc, x);
    s->k.h_dot[s->wc - 1](out, src,
                          tir_sc_axis_start(&s->fx, (size_t)s->dw),
                          tir_sc_axis_count(&s->fx, (size_t)s->dw),
                          tir_sc_axis_w(&s->fx, (size_t)s->dw *
                                                   (size_t)s->fx.padded),
                          s->fx.padded, s->fx.fast_lo, s->fx.fast_hi, s->wc);
    for (x = s->fx.fast_hi; x < s->dw; ++x)
        h_exc_dot(&s->fx, s->dw, src, out, n, s->wc, x);
}

/* decode_row holds the final filtering-domain row: run the horizontal pass
 * into the ring slot for source row r (h-first), or park the raw row there
 * for the vertical-first pipeline. */
/* The row finalize touches several arena pointers of the sampler in turn;
 * Safe C tracks each as owned by s, so the sequence stays audited here. */
__unsafe static void tir_row_finalize_all(tir_sampler *s, int r) {
    int slot = r % s->ring_cap;
    size_t nring = (size_t)s->ring_cap * s->ring_stride;
    size_t rowf = (size_t)s->dw * (size_t)s->wc;
    float *__bidi_indexable dec = tir_sc_decode_row(s, row_len(s));
    float *__bidi_indexable ring = tir_sc_ring(s, nring);
    float *__bidi_indexable out = ring + (size_t)slot * s->ring_stride;

    if (s->opt.mode == TIR_MODE_NORMAL_MAP) tir__normal_decode_row(s, dec);
    if (s->premult) s->k.premult4(dec, (size_t)s->sw);
    if (s->hicomp_ch)
        tir__rangecompress_row(dec, (size_t)s->sw, s->wc, s->hicomp_ch);

    if (s->v_first) {
        memcpy(out, dec, (size_t)s->sw * (size_t)s->wc * sizeof(float));
    } else {
        h_pass(s, (const float *__unsafe_indexable)dec, out, rowf);
        if (tir_sc_has_ring_mn(s)) {
            float *__bidi_indexable mn =
                tir_sc_ring_mn(s, nring) + (size_t)slot * s->ring_stride;
            float *__bidi_indexable mx =
                tir_sc_ring_mx(s, nring) + (size_t)slot * s->ring_stride;
            /* anti-ring runs are contiguous for every output, borders incl. */
            s->k.h_minmax(mn, mx, (const float *__unsafe_indexable)dec,
                          tir_sc_axis_ar_start(&s->fx, (size_t)s->dw),
                          tir_sc_axis_ar_count(&s->fx, (size_t)s->dw), 0,
                          s->dw, s->wc);
        }
    }
    tir_sc_srcy(s, (size_t)s->ring_cap)[slot] = r;
}
static void finalize_row(tir_sampler *s, int r) {
    tir_row_finalize_all(s, r);
}


/* ---- push -------------------------------------------------------------------- */

/* REPAIR path: rebuild decode_row for source row r from the raw 3-row window
 * held in repwin, then run the horizontal pass. */
__unsafe static void tir_repair_finalize_all(tir_sampler *s, int r) {
    size_t nraw = (size_t)s->sw * (size_t)s->ch;
    float *__bidi_indexable rep = tir_sc_repwin(s, 3u * nraw);
    const float *__bidi_indexable prev =
        rep + (size_t)((r > 0 ? r - 1 : 0) % 3) * nraw;
    const float *__bidi_indexable cur = rep + (size_t)(r % 3) * nraw;
    const float *__bidi_indexable next =
        rep + (size_t)((r < s->sh - 1 ? r + 1 : r) % 3) * nraw;
    tir__nonfinite_repair(tir_sc_decode_row(s, row_len(s)), prev, cur, next,
                          s->sw, s->ch);
    finalize_row(s, r);
}
static void finalize_from_repwin(tir_sampler *s, int r) {
    tir_repair_finalize_all(s, r);
}


__unsafe static tir_result tir_push_row_all(tir_sampler *s, int src_y,
                                          const void *src_row) {
    int fin = -1, repair;
    size_t nraw;
    float *__bidi_indexable dec;

    if (!s || !src_row) return TIR_ERROR_INVALID_ARGUMENT;
    if (s->err_sticky < 0) return s->err_sticky;
    if (src_y < 0 || src_y >= s->sh) return TIR_ERROR_INVALID_ARGUMENT;
    if (src_y != s->rows_pushed) return TIR_ERROR_ORDER;
    repair = (s->opt.nonfinite == TIR_NONFINITE_REPAIR);
    nraw = (size_t)s->sw * (size_t)s->ch;

    /* REPAIR needs one row of lookahead: pushing y finalizes y-1; the very
     * last row is deferred until a pull needs it (its ring slot is then
     * guaranteed evictable, which is not true at push time). */
    fin = repair ? src_y - 1 : src_y;

    /* Refuse to evict a ring row the next pull still needs: the caller must
     * drain pull_row first. Impossible when the ring holds the full image
     * (wrap-y), where slots are unique. */
    if (fin >= 0 && s->ring_cap < s->sh && s->cur_dst < s->dh) {
        int old = tir_sc_srcy(s, (size_t)s->ring_cap)[fin % s->ring_cap];
        if (old >= 0 &&
            old >= tir_sc_axis_start(&s->fy, (size_t)s->dh)[s->cur_dst])
            return TIR_WOULD_BLOCK;
    }

    dec = repair ? tir_sc_repwin(s, 3u * nraw) + (size_t)(src_y % 3) * nraw
                 : tir_sc_decode_row(s, row_len(s));
    convert_in(s, dec, src_row, nraw);

    if (s->opt.nonfinite == TIR_NONFINITE_ERROR) {
        if (tir__row_has_nonfinite(dec, nraw)) {
            s->err_sticky = TIR_ERROR_NONFINITE;
            return s->err_sticky;
        }
    } else if (s->opt.nonfinite == TIR_NONFINITE_ZERO) {
        tir__nonfinite_zero(dec, nraw);
    }

    if (fin >= 0) {
        if (repair) {
            /* band runs start mid-image: the row before push_base has no
             * predecessor in repwin (and is not needed) - skip it */
            if (fin == 0 || fin - 1 >= s->push_base)
                finalize_from_repwin(s, fin);
        } else {
            finalize_row(s, fin);
        }
    }
    if (repair && src_y == s->sh - 1) s->last_pending = 1;
    s->rows_pushed = src_y + 1;
    return TIR_SUCCESS;
}
tir_result tir__push_row(tir_sampler *s, int src_y, const void *src_row) {
    return tir_push_row_all(s, src_y, src_row);
}


/* ---- pull -------------------------------------------------------------------- */

/* A required source row is ready when its ring slot holds it; the deferred
 * REPAIR last row is finalized on demand (when it is part of the current
 * pull window its slot can only hold a row older than the window start, so
 * eviction is always safe here). */
static int row_ready(tir_sampler *s, int r) {
    if (tir_sc_srcy(s, (size_t)s->ring_cap)[r % s->ring_cap] == r) return 1;
    if (s->last_pending && r == s->sh - 1) {
        finalize_from_repwin(s, r);
        s->last_pending = 0;
        return 1;
    }
    return 0;
}

/* Pre-normalization |N| for normal_length_out when renormalize is off. */
static void lengths_only(const float *__counted_by(3 * npix) xyz,
                         float *__counted_by(npix) len, size_t npix) {
    size_t i;
    for (i = 0; i < npix; ++i) {
        float x = xyz[i * 3 + 0], y = xyz[i * 3 + 1], z = xyz[i * 3 + 2];
        len[i] = tir_math_sqrtf_exact(x * x + y * y + z * z);
    }
}

__unsafe tir_result tir__pull_row(tir_sampler *s, int *out_dst_y, void *dst_row) {
    int oy, t, count, is_fast;
    const int32_t *__bidi_indexable rows_idx;
    const float *__bidi_indexable wt;
    size_t dh, rowf, nring;

    if (!s || !out_dst_y) return TIR_ERROR_INVALID_ARGUMENT;
    if (s->err_sticky < 0) return s->err_sticky;
    oy = s->cur_dst;
    if (oy >= s->dh) {
        *out_dst_y = s->dh;
        return TIR_SUCCESS;
    }
    dh = (size_t)s->dh;
    rowf = (size_t)s->dw * (size_t)s->wc;
    nring = (size_t)s->ring_cap * s->ring_stride;
    is_fast = (oy >= s->fy.fast_lo && oy < s->fy.fast_hi);
    count = tir_sc_axis_count(&s->fy, dh)[oy];
    if (is_fast) {
        int first = tir_sc_axis_start(&s->fy, dh)[oy];
        size_t etaps = (size_t)s->fy.taps;
        for (t = 0; t < count; ++t) {
            if (!row_ready(s, first + t)) {
                *out_dst_y = -1;
                return TIR_WOULD_BLOCK;
            }
        }
        wt = tir_sc_axis_w(&s->fy, dh * (size_t)s->fy.padded) +
             (size_t)oy * (size_t)s->fy.padded;
        rows_idx = tir_sc_axis_exc_idx(&s->fy, (size_t)s->fy.n_exc * etaps);
    } else {
        int e = (oy < s->fy.fast_lo) ? oy
                                     : s->fy.fast_lo + (oy - s->fy.fast_hi);
        size_t etaps = (size_t)s->fy.taps;
        size_t nex = (size_t)s->fy.n_exc * etaps;
        rows_idx = tir_sc_axis_exc_idx(&s->fy, nex) + (size_t)e * etaps;
        wt = tir_sc_axis_exc_w(&s->fy, nex) + (size_t)e * etaps;
        for (t = 0; t < count; ++t) {
            if (!row_ready(s, rows_idx[t])) {
                *out_dst_y = -1;
                return TIR_WOULD_BLOCK;
            }
        }
    }
    if (!dst_row) return TIR_ERROR_INVALID_ARGUMENT;

    {
        /* vertical blend target: dst-width staging (h-first) or the
         * src-width vstaging that still needs the horizontal pass */
        float *__bidi_indexable ring = tir_sc_ring(s, nring);
        float *__bidi_indexable vdst;
        size_t vn;
        int first = is_fast ? tir_sc_axis_start(&s->fy, dh)[oy] : 0;

        if (s->v_first) {
            vdst = tir_sc_vstaging(s, row_len(s));
            vn = (size_t)s->sw * (size_t)s->wc;
        } else {
            vdst = tir_sc_staging(s, rowf + 4);
            vn = rowf;
        }
#define TIR__VROW(T) \
    ring_row(ring, s, is_fast ? first + (T) : rows_idx[T])
        s->k.v_mul(vdst, TIR__VROW(0), wt[0], vn);
        t = 1;
        while (t + 4 <= count) {
            s->k.v_fma4(vdst, TIR__VROW(t + 0), TIR__VROW(t + 1),
                        TIR__VROW(t + 2), TIR__VROW(t + 3), wt[t + 0],
                        wt[t + 1], wt[t + 2], wt[t + 3], vn);
            t += 4;
        }
        for (; t < count; ++t) s->k.v_fma(vdst, TIR__VROW(t), wt[t], vn);
#undef TIR__VROW
    }

    if (s->v_first) {
        float *__bidi_indexable vs = tir_sc_vstaging(s, row_len(s));
        float *__bidi_indexable stg = tir_sc_staging(s, rowf + 4);
        h_pass(s, (const float *__unsafe_indexable)vs, stg, rowf);
        if (tir_sc_has_vs_mn(s) && s->ar_strength > 0.0f) {
            /* min/max of the reduced 2D footprint, transposed order: raw
             * ring rows combine vertically, then reduce horizontally */
            int alo = tir_sc_axis_ar_start(&s->fy, dh)[oy];
            int acnt = tir_sc_axis_ar_count(&s->fy, dh)[oy];
            size_t vn = (size_t)s->sw * (size_t)s->wc;
            const float *__bidi_indexable ring = tir_sc_ring(s, nring);
            float *__bidi_indexable vmn = tir_sc_vs_mn(s, vn);
            float *__bidi_indexable vmx = tir_sc_vs_mx(s, vn);
            float *__bidi_indexable smn = tir_sc_stage_mn(s, rowf + 4);
            float *__bidi_indexable smx = tir_sc_stage_mx(s, rowf + 4);
            float *__bidi_indexable stmp = tir_sc_stage_tmp(s, rowf + 4);
            memcpy(vmn, ring_row(ring, s, alo), vn * sizeof(float));
            memcpy(vmx, vmn, vn * sizeof(float));
            for (t = 1; t < acnt; ++t) {
                const float *r = ring_row(ring, s, alo + t);
                s->k.minmax_combine(vmn, vmx, r, r, vn);
            }
            s->k.h_minmax(smn, stmp, (const float *__unsafe_indexable)vmn,
                          tir_sc_axis_ar_start(&s->fx, (size_t)s->dw),
                          tir_sc_axis_ar_count(&s->fx, (size_t)s->dw), 0,
                          s->dw, s->wc);
            s->k.h_minmax(stmp, smx, (const float *__unsafe_indexable)vmx,
                          tir_sc_axis_ar_start(&s->fx, (size_t)s->dw),
                          tir_sc_axis_ar_count(&s->fx, (size_t)s->dw), 0,
                          s->dw, s->wc);
            s->k.antiring_apply(stg, smn, smx, s->ar_strength, rowf);
        }
    } else if (tir_sc_has_ring_mn(s) && s->ar_strength > 0.0f) {
        int alo = tir_sc_axis_ar_start(&s->fy, dh)[oy];
        int acnt = tir_sc_axis_ar_count(&s->fy, dh)[oy];
        float *__bidi_indexable mn = tir_sc_ring_mn(s, nring);
        float *__bidi_indexable mx = tir_sc_ring_mx(s, nring);
        float *__bidi_indexable smn = tir_sc_stage_mn(s, rowf + 4);
        float *__bidi_indexable smx = tir_sc_stage_mx(s, rowf + 4);
        memcpy(smn, ring_row(mn, s, alo), rowf * sizeof(float));
        memcpy(smx, ring_row(mx, s, alo), rowf * sizeof(float));
        for (t = 1; t < acnt; ++t) {
            s->k.minmax_combine(smn, smx, ring_row(mn, s, alo + t),
                                ring_row(mx, s, alo + t), rowf);
        }
        s->k.antiring_apply(tir_sc_staging(s, rowf + 4), smn, smx,
                            s->ar_strength, rowf);
    }

    {
        float *__bidi_indexable stg = tir_sc_staging(s, rowf + 4);
        if (s->hicomp_ch)
            tir__rangeexpand_row(stg, (size_t)s->dw, s->wc, s->hicomp_ch);
        if (s->premult) s->k.unpremult4(stg, (size_t)s->dw);
        if (s->opt.mode == TIR_MODE_NORMAL_MAP) {
            float *__bidi_indexable nlen =
                tir_sc_nlen_out(s, (size_t)s->dh * (size_t)s->dw);
            if (s->opt.normal_renormalize)
                s->k.normalize3(stg,
                                tir_sc_has_nlen_out(s)
                                    ? nlen + (size_t)oy * (size_t)s->dw
                                    : NULL,
                                (size_t)s->dw);
            else if (tir_sc_has_nlen_out(s))
                lengths_only(stg, nlen + (size_t)oy * (size_t)s->dw,
                             (size_t)s->dw);
            tir__normal_encode_row(s, stg);
        }
    }
    {
        size_t nout = (size_t)s->dw * (size_t)s->ch;
        float *__bidi_indexable stg = tir_sc_staging(s, rowf + 4);
        if (s->do_clamp)
            s->k.clamp_range(stg, s->clamp_lo, s->clamp_hi, nout);
        convert_out(s, dst_row, stg, nout);
    }
    *out_dst_y = oy;
    s->cur_dst = oy + 1;
    return TIR_SUCCESS;
}
