/*
 * tir - streaming ring-buffer resample engine (horizontal-first).
 *
 * push_row: convert -> scrub -> decode -> premult -> compress -> horizontal
 * pass into the ring (plus reduced-footprint min/max rows for anti-ringing).
 * pull_row: vertical pass over resident ring rows -> anti-ring clamp (once,
 * after both passes; ring rows are never clamped) -> expand -> unpremult ->
 * renormalize -> output clamp -> encode.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "tir_internal.h"
#include "tir_contracts.h"

/* Ring slot holding source row `src_y`; `base` is the whole ring. */
static const float *__bidi_indexable ring_row(const float *__bidi_indexable base,
                                              const tir_sampler *s, int src_y) {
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
    if (!s->ring_srcy || !s->decode_row) return;

    s->rows_pushed = 0;
    s->push_base = 0;
    s->cur_dst = 0;
    s->last_pending = 0;
    s->err_sticky = TIR_SUCCESS;
    ring_cap = s->ring_cap;
    for (i = 0; i < ring_cap; ++i) s->ring_srcy[i] = -1;
    /* zero the decode-row slack so padded horizontal taps read finite 0s */
    memset(s->decode_row + used, 0, (decn - used) * sizeof(float));
    if (s->vstaging) memset(s->vstaging + used, 0, (decn - used) * sizeof(float));
}

/* ---- horizontal helpers ----------------------------------------------------- */

/* Wrap-border exception outputs: scalar gather over explicit indices. */
static void h_exc_dot(const tir__axis *ax, int dw,
                      const float *__counted_by(src_n) src, size_t src_n,
                      float *__counted_by(dn) dst, size_t dn, int wc, int x) {
    int e = (x < ax->fast_lo) ? x : ax->fast_lo + (x - ax->fast_hi);
    size_t taps = (size_t)ax->taps;
    int c, t, cnt;
    const int32_t *__bidi_indexable idx;
    const float *__bidi_indexable ew;
    if (!ax->exc_idx || !ax->exc_w || !ax->count) return;
    idx = ax->exc_idx + (size_t)e * taps;
    ew = ax->exc_w + (size_t)e * taps;
    cnt = ax->count[x];
    (void)dw;
    (void)src_n;
    (void)dn; /* bound only under Safe C */
    for (c = 0; c < wc; ++c) {
        float acc = 0.0f;
        for (t = 0; t < cnt; ++t) {
            int32_t si = idx[t];
            acc += ew[t] * src[(size_t)si * (size_t)wc + c];
        }
        dst[(size_t)x * (size_t)wc + c] = acc;
    }
}

/* Horizontal pass: one filtering-domain source-width row -> dst-width row. */
static void h_pass(const tir_sampler *s, const float *__counted_by(src_n) src,
                   size_t src_n, float *__counted_by(out_n) out,
                   size_t out_n) {
    int x;
    const int32_t *__bidi_indexable start;
    const int32_t *__bidi_indexable cnt;
    const float *__bidi_indexable w;
    if (!s->fx.start || !s->fx.count || !s->fx.w) return;
    start = s->fx.start;
    cnt = s->fx.count;
    w = s->fx.w;
    for (x = 0; x < s->fx.fast_lo; ++x)
        h_exc_dot(&s->fx, s->dw, src, src_n, out, out_n, s->wc, x);
    s->k.h_dot[s->wc - 1](out, out_n, src, src_n, start, cnt, w, s->fx.w_n,
                          s->fx.padded, s->fx.fast_lo, s->fx.fast_hi, s->wc);
    for (x = s->fx.fast_hi; x < s->dw; ++x)
        h_exc_dot(&s->fx, s->dw, src, src_n, out, out_n, s->wc, x);
}

/* decode_row holds the final filtering-domain row: run the horizontal pass
 * into the ring slot for source row r (h-first), or park the raw row there
 * for the vertical-first pipeline. */
static void finalize_row(tir_sampler *s, int r) {
    int slot = r % s->ring_cap;
    size_t rowf = (size_t)s->dw * (size_t)s->wc;
    float *__bidi_indexable dec;
    float *__bidi_indexable ring;
    float *__bidi_indexable out;
    if (!s->decode_row || !s->ring || !s->ring_srcy) return;
    dec = s->decode_row;
    ring = s->ring;
    out = ring + (size_t)slot * s->ring_stride;

    if (s->opt.mode == TIR_MODE_NORMAL_MAP)
        tir__normal_decode_row(s->opt.normal_encoding, s->n_dec_a, s->n_dec_b,
                               s->sw, s->wc, dec, row_len(s));
    if (s->premult) s->k.premult4(dec, (size_t)s->sw);
    if (s->hicomp_ch)
        tir__rangecompress_row(dec, (size_t)s->sw, s->wc, s->hicomp_ch);

    if (s->v_first) {
        memcpy(out, dec, (size_t)s->sw * (size_t)s->wc * sizeof(float));
    } else {
        h_pass(s, dec, row_len(s), out, rowf + 4u);
        if (s->ring_mn && s->ring_mx && s->fx.ar_start && s->fx.ar_count) {
            float *__bidi_indexable mn =
                s->ring_mn + (size_t)slot * s->ring_stride;
            float *__bidi_indexable mx =
                s->ring_mx + (size_t)slot * s->ring_stride;
            /* anti-ring runs are contiguous for every output, borders incl. */
            s->k.h_minmax(mn, s->ring_stride,
                          mx, s->ring_stride, dec,
                          row_len(s), s->fx.ar_start, s->fx.ar_count, 0,
                          s->dw, s->wc);
        }
    }
    s->ring_srcy[slot] = r;
}

/* ---- push -------------------------------------------------------------------- */

/* REPAIR path: rebuild decode_row for source row r from the raw 3-row window
 * held in repwin, then run the horizontal pass. */
static void repair_finalize(tir_sampler *s, int r) {
    size_t nraw = (size_t)s->sw * (size_t)s->ch;
    float *__bidi_indexable rep;
    const float *__bidi_indexable prev;
    const float *__bidi_indexable cur;
    const float *__bidi_indexable next;
    if (!s->repwin || !s->decode_row) return;
    rep = s->repwin;
    prev = rep + (size_t)((r > 0 ? r - 1 : 0) % 3) * nraw;
    cur = rep + (size_t)(r % 3) * nraw;
    next = rep + (size_t)((r < s->sh - 1 ? r + 1 : r) % 3) * nraw;
    tir__nonfinite_repair(s->decode_row, prev, cur, next, s->sw, s->ch);
    finalize_row(s, r);
}

tir_result tir__push_row(tir_sampler *s, int src_y,
                         const uint8_t *__counted_by(src_row_bytes) src_row,
                         size_t src_row_bytes) {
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
        if (!s->ring_srcy || !s->fy.start) return TIR_ERROR_INVALID_ARGUMENT;
        {
            int old = s->ring_srcy[fin % s->ring_cap];
            if (old >= 0 &&
                old >= s->fy.start[s->cur_dst])
                return TIR_WOULD_BLOCK;
        }
    }

    if (repair) {
        if (!s->repwin) return TIR_ERROR_INVALID_ARGUMENT;
        dec = s->repwin + (size_t)(src_y % 3) * nraw;
    } else {
        if (!s->decode_row) return TIR_ERROR_INVALID_ARGUMENT;
        dec = s->decode_row;
    }
    tir__row_in(s, dec, src_row, nraw, src_row_bytes);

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
            if (fin == 0 || fin - 1 >= s->push_base) repair_finalize(s, fin);
        } else {
            finalize_row(s, fin);
        }
    }
    if (repair && src_y == s->sh - 1) s->last_pending = 1;
    s->rows_pushed = src_y + 1;
    return TIR_SUCCESS;
}

/* ---- pull -------------------------------------------------------------------- */

/* A required source row is ready when its ring slot holds it; the deferred
 * REPAIR last row is finalized on demand (when it is part of the current
 * pull window its slot can only hold a row older than the window start, so
 * eviction is always safe here). */
static int row_ready(tir_sampler *s, int r) {
    if (!s->ring_srcy) return 0;
    if (s->ring_srcy[r % s->ring_cap] == r) return 1;
    if (s->last_pending && r == s->sh - 1) {
        repair_finalize(s, r);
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

tir_result tir__pull_row(tir_sampler *s, int *out_dst_y,
                         uint8_t *__counted_by(dst_row_bytes) dst_row,
                         size_t dst_row_bytes) {
    int oy, t, count, is_fast, first = 0;
    const int32_t *__bidi_indexable rows_idx;
    const float *__bidi_indexable wt;
    size_t rowf;

    if (!s || !out_dst_y) return TIR_ERROR_INVALID_ARGUMENT;
    if (s->err_sticky < 0) return s->err_sticky;
    oy = s->cur_dst;
    if (oy >= s->dh) {
        *out_dst_y = s->dh;
        return TIR_SUCCESS;
    }
    if (!s->ring || !s->ring_srcy || !s->staging ||
        !s->fy.start || !s->fy.count || !s->fy.w)
        return TIR_ERROR_INVALID_ARGUMENT;
    rowf = (size_t)s->dw * (size_t)s->wc;
    is_fast = (oy >= s->fy.fast_lo && oy < s->fy.fast_hi);
    count = s->fy.count[oy];
    if (is_fast) {
        first = s->fy.start[oy];
        for (t = 0; t < count; ++t) {
            if (!row_ready(s, first + t)) {
                *out_dst_y = -1;
                return TIR_WOULD_BLOCK;
            }
        }
        wt = s->fy.w + (size_t)oy * (size_t)s->fy.padded;
        /* fast outputs use `first + t`; rows_idx is not read on this path */
        rows_idx = s->fy.start;
    } else {
        int e = (oy < s->fy.fast_lo) ? oy
                                     : s->fy.fast_lo + (oy - s->fy.fast_hi);
        size_t etaps = (size_t)s->fy.taps;
        if (!s->fy.exc_idx || !s->fy.exc_w)
            return TIR_ERROR_INVALID_ARGUMENT;
        for (t = 0; t < count; ++t) {
            int rr = s->fy.exc_idx[(size_t)e * etaps + (size_t)t];
            if (!row_ready(s, rr)) {
                *out_dst_y = -1;
                return TIR_WOULD_BLOCK;
            }
        }
        rows_idx = s->fy.exc_idx + (size_t)e * etaps;
        wt = s->fy.exc_w + (size_t)e * etaps;
    }
    if (!dst_row) return TIR_ERROR_INVALID_ARGUMENT;

    {
        /* vertical blend target: dst-width staging (h-first) or the
         * src-width vstaging that still needs the horizontal pass */
        const float *__bidi_indexable ring = s->ring;
        float *__bidi_indexable vdst;
        size_t vn;

        if (s->v_first) {
            if (!s->vstaging) return TIR_ERROR_INVALID_ARGUMENT;
            vdst = s->vstaging;
            vn = (size_t)s->sw * (size_t)s->wc;
        } else {
            vdst = s->staging;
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
        if (!s->vstaging) return TIR_ERROR_INVALID_ARGUMENT;
        {
            float *__bidi_indexable vs = s->vstaging;
            float *__bidi_indexable stg = s->staging;
            h_pass(s, vs, row_len(s), stg, rowf + 4u);
        }
        if (s->vs_mn && s->vs_mx && s->stage_mn && s->stage_mx &&
            s->stage_tmp && s->ar_strength > 0.0f &&
            s->fy.ar_start && s->fy.ar_count && s->fx.ar_start &&
            s->fx.ar_count) {
            /* min/max of the reduced 2D footprint, transposed order: raw
             * ring rows combine vertically, then reduce horizontally */
            int alo = s->fy.ar_start[oy];
            int acnt = s->fy.ar_count[oy];
            size_t vn = (size_t)s->sw * (size_t)s->wc;
            const float *__bidi_indexable ring = s->ring;
            float *__bidi_indexable vmn = s->vs_mn;
            float *__bidi_indexable vmx = s->vs_mx;
            float *__bidi_indexable smn = s->stage_mn;
            float *__bidi_indexable smx = s->stage_mx;
            float *__bidi_indexable stmp = s->stage_tmp;
            memcpy(vmn, ring_row(ring, s, alo), vn * sizeof(float));
            memcpy(vmx, vmn, vn * sizeof(float));
            for (t = 1; t < acnt; ++t) {
                const float *r = ring_row(ring, s, alo + t);
                s->k.minmax_combine(vmn, vmx, r, r, vn);
            }
            s->k.h_minmax(smn, rowf + 4u, stmp, rowf + 4u, vmn, vn,
                          s->fx.ar_start, s->fx.ar_count, 0, s->dw, s->wc);
            s->k.h_minmax(stmp, rowf + 4u, smx, rowf + 4u, vmx, vn,
                          s->fx.ar_start, s->fx.ar_count, 0, s->dw, s->wc);
            s->k.antiring_apply(s->staging, smn, smx, s->ar_strength, rowf);
        }
    } else if (s->ring_mn && s->ring_mx && s->stage_mn && s->stage_mx &&
               s->ar_strength > 0.0f && s->fy.ar_start && s->fy.ar_count) {
        int alo = s->fy.ar_start[oy];
        int acnt = s->fy.ar_count[oy];
        const float *__bidi_indexable mn = s->ring_mn;
        const float *__bidi_indexable mx = s->ring_mx;
        float *__bidi_indexable smn = s->stage_mn;
        float *__bidi_indexable smx = s->stage_mx;
        memcpy(smn, ring_row(mn, s, alo), rowf * sizeof(float));
        memcpy(smx, ring_row(mx, s, alo), rowf * sizeof(float));
        for (t = 1; t < acnt; ++t) {
            s->k.minmax_combine(smn, smx, ring_row(mn, s, alo + t),
                                ring_row(mx, s, alo + t), rowf);
        }
        s->k.antiring_apply(s->staging, smn, smx, s->ar_strength, rowf);
    }

    {
        if (s->hicomp_ch)
            tir__rangeexpand_row(s->staging, (size_t)s->dw, s->wc,
                                 s->hicomp_ch);
        if (s->premult) s->k.unpremult4(s->staging, (size_t)s->dw);
        if (s->opt.mode == TIR_MODE_NORMAL_MAP) {
            float *_Nullable nrow = tir__nlen_row(s, oy, s->dw);
            if (s->opt.normal_renormalize)
                s->k.normalize3(s->staging, nrow, (size_t)s->dw);
            else if (nrow)
                lengths_only(s->staging, nrow, (size_t)s->dw);
            tir__normal_encode_row(s->opt.normal_encoding, s->n_enc_a,
                                   s->n_enc_b, s->dw, s->wc, s->staging,
                                   (size_t)s->dw * (size_t)s->wc + 4u);
        }
    }
    {
        size_t nout = (size_t)s->dw * (size_t)s->ch;
        if (s->do_clamp)
            s->k.clamp_range(s->staging, s->clamp_lo, s->clamp_hi, nout);
        tir__row_out(s, dst_row, dst_row_bytes, s->staging, nout);
    }
    *out_dst_y = oy;
    s->cur_dst = oy + 1;
    return TIR_SUCCESS;
}
