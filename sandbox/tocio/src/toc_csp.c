/*
 * tocio - Cinespace / Rising Sun Research CSP LUT loader (.csp, "CSPLUTV100").
 *
 * Follows OpenColorIO's FileFormatCSP reader:
 *
 *   CSPLUTV100
 *   1D | 3D
 *   [BEGIN METADATA ... END METADATA]
 *   <R prelut: count, then `count` input values, then `count` output values>
 *   <G prelut>  <B prelut>          (count < 2 = identity channel)
 *   1D: <n> then n lines "r g b"
 *   3D: <n n n> then n^3 lines "r g b", red fastest
 *
 * Blank lines are ignored. A non-identity prelut becomes, as in OCIO, a
 * per-channel scale/offset mapping [first input, last input] to [0,1] (no
 * clamp) followed by a 65536-entry linear LUT1D sampled from the prelut's
 * cubic spline (the Rising Sun interpolator, ported below).
 *
 * Reimplemented from the OpenColorIO CSP file format (BSD-3-Clause).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "../../../src/safec.h"
#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_lutfile.h"

#define CSP_PRELUT_SAMPLES 65536 /* OCIO NUM_PRELUT_SAMPLES */
#define CSP_MAX_1D (1 << 20)     /* OCIO Max1DLUTLength */
#define CSP_MAX_3D 129           /* OCIO Max3DLUTLength */
#define CSP_MAX_PRELUT 65536

/* ---- line reader ---------------------------------------------------------- */

/* The input text and the read position p (0 <= p <= len). */
typedef struct _View csp_cur {
    const char *__counted_by(len) s;
    size_t len;
    size_t p;
} csp_cur;

static int csp_ws(char c) { return c == ' ' || c == '\t' || c == '\r'; }
static int csp_trim(char c) { return csp_ws(c) || c == '\v' || c == '\f'; }

/* Next non-blank line, trimmed: s[*ls..*le). Returns 0 at end of input. */
static int csp_line(csp_cur *c, size_t *ls, size_t *le) {
    while (c->p < c->len) {
        size_t s = c->p, e;
        while (c->p < c->len && c->s[c->p] != '\n') ++c->p;
        e = c->p;
        if (c->p < c->len) ++c->p; /* newline */
        while (s < e && csp_trim(c->s[s])) ++s;
        while (e > s && csp_trim(c->s[e - 1])) --e;
        if (s < e) { *ls = s; *le = e; return 1; }
    }
    return 0;
}

/* Case-insensitive prefix test on the trimmed line s[ls..le). */
static int csp_starts(const csp_cur *c, size_t ls, size_t le,
                      const char *__null_terminated pre) {
    for (; *pre; ++pre, ++ls) {
        char a, b = *pre;
        if (ls >= le) return 0;
        a = c->s[ls];
        if (a >= 'a' && a <= 'z') a = (char)(a - 32);
        if (a != b) return 0;
    }
    return 1;
}

/* Can `count` numbers fit in the text from index from on (toc_values_fit)? */
static int csp_values_fit(size_t count, const csp_cur *c, size_t from) {
    size_t avail = from < c->len ? c->len - from : 0;
    return count <= avail / 2 + 1;
}

/* Parse exactly `want` numbers from s[ls..le) (whole line, nothing left over). */
static int csp_floats(const csp_cur *c, size_t ls, size_t le,
                      float *__counted_by(want) out, size_t want) {
    size_t n = 0;
    while (n < want) {
        size_t k = toc_scan_float(c->s + ls, le - ls, &out[n]);
        if (!k) return 0;
        ls += k;
        ++n;
    }
    while (ls < le && csp_ws(c->s[ls])) ++ls;
    return ls == le;
}

static int csp_ints(const csp_cur *c, size_t ls, size_t le,
                    long *__counted_by(want) out, size_t want) {
    size_t n = 0;
    while (n < want) {
        size_t k = toc_scan_int(c->s + ls, le - ls, &out[n]);
        if (!k) return 0;
        ls += k;
        ++n;
    }
    while (ls < le && csp_ws(c->s[ls])) ++ls;
    return ls == le;
}

/* ---- Rising Sun cubic prelut interpolator (OCIO rsr_Interpolator1D) ------- */

/* Fit the spline through (st[i], va[i]), i < n (n >= 2): params receives
 * 5*(n-1) floats, per segment 1/delta, a, b, c, d. */
static int csp_spline_build(const float *__counted_by(n) st,
                            const float *__counted_by(n) va, size_t n,
                            float *__counted_by(np) params, size_t np) {
    size_t i;
    for (i = 0; i + 1 < n; ++i)
        if (!(st[i + 1] > st[i])) return 0; /* inputs must strictly increase */
    if (np < 5 * (n - 1)) return 0;
    if (n == 2) {
        params[0] = 1.0f / (st[1] - st[0]);
        params[1] = va[0];
        params[2] = va[1] - va[0];
        params[3] = 0.0f;
        params[4] = 0.0f;
        return 1;
    }
    for (i = 0; i < n - 1; ++i) {
        float f0 = va[i], f1 = va[i + 1], *p = params + 5 * i;
        float delta = st[i + 1] - st[i];
        p[0] = 1.0f / delta;
        if (i == 0) {
            float delta2 = (st[i + 2] - st[i + 1]) / delta;
            float dfdx1 = (va[i + 2] - f0) / (1.0f + delta2);
            p[1] = f0;
            p[2] = -2.0f * f0 + 2.0f * f1 - dfdx1;
            p[3] = f0 - f1 + dfdx1;
            p[4] = 0.0f;
        } else if (i == n - 2) {
            float delta1 = (st[i] - st[i - 1]) / delta;
            float dfdx0 = (f1 - va[i - 1]) / (1.0f + delta1);
            p[1] = f0;
            p[2] = dfdx0;
            p[3] = -f0 + f1 - dfdx0;
            p[4] = 0.0f;
        } else {
            float delta1 = (st[i] - st[i - 1]) / delta;
            float delta2 = (st[i + 2] - st[i + 1]) / delta;
            float dfdx0 = (f1 - va[i - 1]) / (1.0f + delta1);
            float dfdx1 = (va[i + 2] - f0) / (1.0f + delta2);
            p[1] = f0;
            p[2] = dfdx0;
            p[3] = -3.0f * f0 - 2.0f * dfdx0 + 3.0f * f1 - dfdx1;
            p[4] = 2.0f * f0 + dfdx0 - 2.0f * f1 + dfdx1;
        }
    }
    return 1;
}

/* Evaluate the spline built over st[0..n) (minv/maxv = first/last value). */
static float csp_spline_eval(const float *__counted_by(n) st, size_t n,
                             const float *__counted_by(np) params, size_t np,
                             float minv, float maxv, float x) {
    size_t lo = 0, hi = n - 1;
    const float *p;
    float z;
    (void)np; /* bound only under Safe C */
    if (x != x) return x;
    if (x < st[0]) return minv;
    if (x > st[n - 1]) return maxv;
    while (hi - lo > 1) { /* segment containing x (iterative refineSegment) */
        size_t mid = (lo + hi) / 2;
        if (x < st[mid]) hi = mid; else lo = mid;
    }
    p = params + 5 * lo;
    z = (x - st[lo]) * p[0];
    return p[1] + z * (p[2] + z * (p[3] + p[4] * z));
}

/* OCIO EqualWithRelError over the whole prelut. */


static int csp_identity(const float *__counted_by(n) in,
                        const float *__counted_by(n) out, size_t n) {
    size_t i;
    for (i = 0; i < n; ++i) {
        float d = in[i] > out[i] ? in[i] - out[i] : out[i] - in[i];
        float m = in[i] > 0.0f ? in[i] : -in[i];
        if (!(d <= 1e-6f * m)) return 0;
    }
    return 1;
}

/* ---- loader --------------------------------------------------------------- */

toc_result toc_csp_load(toc_op_list *list, const char *__counted_by(len) data, size_t len) {
    csp_cur c = {data, len, 0};
    size_t ls = 0, le = 0;
    float *_Nullable pin0 = NULL, *_Nullable pin1 = NULL, *_Nullable pin2 = NULL;
    float *_Nullable pout0 = NULL, *_Nullable pout1 = NULL, *_Nullable pout2 = NULL;
    size_t pn[3] = {0, 0, 0};
    int use_pre = 0, is3d, ch;
    toc_allocator av = list->alloc; /* arrays handed to the list */
    float *_Nullable lut = NULL, *_Nullable pre = NULL, *_Nullable params = NULL;
    long n1 = 0;
    toc_result rc = TOC_ERROR_PARSE;

    if (!csp_line(&c, &ls, &le) || !csp_starts(&c, ls, le, "CSPLUTV100"))
        return TOC_ERROR_PARSE;
    if (!csp_line(&c, &ls, &le)) return TOC_ERROR_PARSE;
    if (csp_starts(&c, ls, le, "3D")) is3d = 1;
    else if (csp_starts(&c, ls, le, "1D")) is3d = 0;
    else return TOC_ERROR_UNSUPPORTED;

    if (!csp_line(&c, &ls, &le)) return TOC_ERROR_PARSE;
    if (csp_starts(&c, ls, le, "BEGIN METADATA")) {
        do {
            if (!csp_line(&c, &ls, &le)) return TOC_ERROR_PARSE;
        } while (!csp_starts(&c, ls, le, "END METADATA"));
        if (!csp_line(&c, &ls, &le)) return TOC_ERROR_PARSE;
    }

    /* preluts: the count line for channel 0 is already in [ls, le) */
    for (ch = 0; ch < 3; ++ch) {
        long cnt;
        if (ch > 0 && !csp_line(&c, &ls, &le)) goto fail;
        if (!csp_ints(&c, ls, le, &cnt, 1) || cnt < 0 || cnt > CSP_MAX_PRELUT) goto fail;
        if (cnt >= 2) {
            size_t s2 = 0, e2 = 0, n = (size_t)cnt;
            float *_Nullable in, *_Nullable out;
            if (!csp_values_fit(n * 2, &c, ls)) goto fail;
            in = toc_sc_alloc_f32(&av, n);
            out = toc_sc_alloc_f32(&av, n);
            /* the channel's slots own both arrays from here on */
            if (ch == 0) { pin0 = in; pout0 = out; }
            else if (ch == 1) { pin1 = in; pout1 = out; }
            else { pin2 = in; pout2 = out; }
            if (!in || !out) { rc = TOC_ERROR_OUT_OF_MEMORY; goto fail; }
            if (!csp_line(&c, &s2, &e2) || !csp_floats(&c, s2, e2, in, n) ||
                !csp_line(&c, &s2, &e2) || !csp_floats(&c, s2, e2, out, n))
                goto fail;
            pn[ch] = n;
            if (!csp_identity(in, out, n)) use_pre = 1;
        }
    }

    /* LUT body */
    if (!csp_line(&c, &ls, &le)) goto fail;
    if (is3d) {
        long dims[3];
        size_t n3, i;
        if (!csp_ints(&c, ls, le, dims, 3) || dims[0] != dims[1] || dims[0] != dims[2] ||
            dims[0] < 2 || dims[0] > CSP_MAX_3D)
            goto fail;
        n1 = dims[0];
        n3 = (size_t)n1 * (size_t)n1 * (size_t)n1;
        if (!csp_values_fit(n3 * 3, &c, c.p)) goto fail;
        lut = toc_sc_alloc_f32(&av, n3 * 3);
        if (!lut) { rc = TOC_ERROR_OUT_OF_MEMORY; goto fail; }
        /* CSP is red fastest, which is tocio's LUT3D layout ((b*N+g)*N+r) */
        for (i = 0; i < n3; ++i)
            if (!csp_line(&c, &ls, &le) || !csp_floats(&c, ls, le, lut + i * 3, 3)) goto fail;
    } else {
        size_t i;
        if (!csp_ints(&c, ls, le, &n1, 1) || n1 < 2 || n1 > CSP_MAX_1D) goto fail;
        if (!csp_values_fit((size_t)n1 * 3, &c, c.p)) goto fail;
        lut = toc_sc_alloc_f32(&av, (size_t)n1 * 3);
        if (!lut) { rc = TOC_ERROR_OUT_OF_MEMORY; goto fail; }
        for (i = 0; i < (size_t)n1; ++i)
            if (!csp_line(&c, &ls, &le) || !csp_floats(&c, ls, le, lut + i * 3, 3))
                goto fail;
    }

    /* prelut: [min,max] -> [0,1] scale/offset, then a resampled LUT1D */
    if (use_pre) {
        static const float ident[2] = {0.0f, 1.0f};
        float lo[3], hi[3];
        toc_op *_Nullable op;
        size_t i, np = (size_t)5 * CSP_MAX_PRELUT;
        pre = toc_sc_alloc_f32(&av, (size_t)CSP_PRELUT_SAMPLES * 3);
        params = toc_sc_alloc_f32(&list->alloc, np);
        if (!pre || !params) { rc = TOC_ERROR_OUT_OF_MEMORY; goto fail; }
        for (ch = 0; ch < 3; ++ch) {
            const float *_Nullable cin = ch == 0 ? pin0 : ch == 1 ? pin1 : pin2;
            const float *_Nullable cout = ch == 0 ? pout0 : ch == 1 ? pout1 : pout2;
            const float *st = ident, *va = ident;
            size_t n = 2;
            if (pn[ch] && cin && cout) { st = cin; va = cout; n = pn[ch]; }
            if (!csp_spline_build(st, va, n, params, np)) goto fail;
            lo[ch] = st[0];
            hi[ch] = st[n - 1];
            for (i = 0; i < CSP_PRELUT_SAMPLES; ++i) {
                float t = (float)i / (float)(CSP_PRELUT_SAMPLES - 1);
                pre[i * 3 + (size_t)ch] = csp_spline_eval(st, n, params, np, va[0], va[n - 1],
                                                          (hi[ch] - lo[ch]) * t + lo[ch]);
            }
        }
        toc_lutfile_free(&list->alloc, params);
        params = NULL;
        op = toc_lutfile_push(list, TOC_OP_MATRIX);
        if (!op) { rc = TOC_ERROR_OUT_OF_MEMORY; goto fail; }
        for (i = 0; i < 16; ++i) op->u.matrix.m[i] = 0.0f;
        for (i = 0; i < 4; ++i) op->u.matrix.off[i] = 0.0f;
        for (ch = 0; ch < 3; ++ch) {
            float s = 1.0f / (hi[ch] - lo[ch]);
            op->u.matrix.m[ch * 4 + ch] = s;
            op->u.matrix.off[ch] = -lo[ch] * s;
        }
        op->u.matrix.m[15] = 1.0f;
        if (!toc_lutfile_own(list, pre)) { rc = TOC_ERROR_OUT_OF_MEMORY; goto fail; }
        op = toc_lutfile_push(list, TOC_OP_LUT1D);
        if (!op) { pre = NULL; rc = TOC_ERROR_OUT_OF_MEMORY; goto fail; }
        op->lut1d.length = CSP_PRELUT_SAMPLES;
        op->lut1d.channels = 3;
        toc_lutfile_set_lut1d(op, pre);
        op->lut1d.domain_min = 0.0f;
        op->lut1d.domain_max = 1.0f;
        op->lut1d.interp = TOC_INTERP_LINEAR;
        pre = NULL; /* owned by the list */
    }

    if (!lut || !toc_lutfile_own(list, lut)) {
        rc = TOC_ERROR_OUT_OF_MEMORY; goto fail;
    }
    {
        float *owned = lut;
        toc_op *_Nullable op = toc_lutfile_push(list, is3d ? TOC_OP_LUT3D : TOC_OP_LUT1D);
        lut = NULL; /* owned by the list */
        if (!op) { rc = TOC_ERROR_OUT_OF_MEMORY; goto fail; }
        if (is3d) {
            op->lut3d.size = (int)n1;
            toc_lutfile_set_lut3d(op, owned);
            op->lut3d.domain_min[0] = op->lut3d.domain_min[1] =
                op->lut3d.domain_min[2] = 0.0f;
            op->lut3d.domain_max[0] = op->lut3d.domain_max[1] =
                op->lut3d.domain_max[2] = 1.0f;
            op->lut3d.interp = TOC_INTERP_TRILINEAR; /* OCIO default */
        } else {
            op->lut1d.length = (int)n1;
            op->lut1d.channels = 3;
            toc_lutfile_set_lut1d(op, owned);
            op->lut1d.domain_min = 0.0f;
            op->lut1d.domain_max = 1.0f;
            op->lut1d.interp = TOC_INTERP_LINEAR;
        }
    }
    rc = TOC_SUCCESS;

fail:
    toc_lutfile_free(&list->alloc, pin0);
    toc_lutfile_free(&list->alloc, pout0);
    toc_lutfile_free(&list->alloc, pin1);
    toc_lutfile_free(&list->alloc, pout1);
    toc_lutfile_free(&list->alloc, pin2);
    toc_lutfile_free(&list->alloc, pout2);
    toc_lutfile_free(&list->alloc, params);
    toc_lutfile_free(&list->alloc, pre);
    toc_lutfile_free(&list->alloc, lut);
    return rc;
}

toc_result toc_load_csp(toc_op_list *list, const char *_Nullable __counted_by_or_null(len) data,
                        size_t len) {
    if (!data) return toc_csp_load(list, "", 0); /* no text: empty */
    return toc_csp_load(list, data, len);
}
