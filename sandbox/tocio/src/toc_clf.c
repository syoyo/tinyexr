/*
 * tocio - CLF (Common LUT Format) loader: ACES-standard XML LUT format.
 *
 * Parses the XML-based Common LUT Format (SMPTE ST 2065-4 / Academy standard)
 * into a flat op list.  Supports Matrix, Range, Exponent, Log, LUT1D, LUT3D,
 * InverseLUT1D and InverseLUT3D process nodes (an inverse LUT is baked into a
 * forward LUT at load time).  Does NOT build a DOM tree — single-pass
 * streaming parser using a minimal XML subset reader.
 *
 * Reimplemented from the Academy CLF reference (BSD-3-Clause compatible).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "../../../src/safec.h"
#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_contracts.h"
#include "toc_lutfile.h"

/* ============================================================================
 * Minimal XML subset reader
 *
 * Flat cursor-based parser — no tree.  CLF nesting never exceeds 2 levels so
 * this is sufficient.  Supports: <tag>, key="val", <!-- comment -->, <?xml?>,
 * self-close, </close>.  The text is a (s, len) span read at index p.
 * ========================================================================== */

/* Invert the last op in place (an inverse LUT node is baked into the forward
 * LUT it was just pushed as). The op lives in the list, so re-fetching it by
 * index is the audited ownership boundary (see toc_builtins.c). */
static toc_result clf_invert_last(toc_op_list *list) {
    return toc_sc_invert_at(list, toc_sc_op_count(list) - 1u);
}

typedef struct _View xr {
    const char *__counted_by(len) s;
    size_t len;
    size_t p; /* 0 <= p <= len */
} xr;

/* skip whitespace + XML comments + processing instructions */
static void xs(xr *r) {
    for (;;) {
        while (r->p < r->len && (unsigned char)r->s[r->p] <= 0x20) ++r->p;
        /* <!-- ... --> */
        if (r->p + 3 < r->len && r->s[r->p] == '<' && r->s[r->p + 1] == '!' &&
            r->s[r->p + 2] == '-' && r->s[r->p + 3] == '-') {
            r->p += 4;
            while (r->p + 2 < r->len &&
                   !(r->s[r->p] == '-' && r->s[r->p + 1] == '-' && r->s[r->p + 2] == '>'))
                ++r->p;
            if (r->p + 2 < r->len) r->p += 3;
            continue;
        }
        /* <? ... ?> */
        if (r->p + 1 < r->len && r->s[r->p] == '<' && r->s[r->p + 1] == '?') {
            r->p += 2;
            /* bounded pair test: data need not be NUL-terminated */
            while (r->p + 1 < r->len && !(r->s[r->p] == '?' && r->s[r->p + 1] == '>'))
                ++r->p;
            r->p = (r->p + 1 < r->len) ? r->p + 2 : r->len;
            continue;
        }
        break;
    }
}

/* peek: is next char '<' after skipping? */
static int xat(xr *r) {
    xs(r);
    return r->p < r->len && r->s[r->p] == '<';
}

/* ---- NUL-terminated names in fixed buffers -------------------------------- */

/* Length of the NUL-terminated string in b[0..n) (n if unterminated). */
static size_t xlen(const char *__counted_by(n) b, size_t n) {
    size_t i = 0;
    while (i < n && b[i]) ++i;
    return i;
}

/* toc_strcmp(b + off, kw) == 0 for the string in b[0..n). */
static int xeq_at(const char *__counted_by(n) b, size_t n, size_t off,
                  const char *__null_terminated kw) {
    for (;;) {
        char k = *kw, ch = off < n ? b[off] : 0;
        if (ch != k) return 0;
        if (!k) return 1;
        ++off;
        ++kw;
    }
}
static int xeq(const char *__counted_by(n) b, size_t n, const char *__null_terminated kw) {
    return xeq_at(b, n, 0, kw);
}

/* Prefix test of b + off (the freestanding string shim has no n-limited
 * compare). */
static int clf_prefix(const char *__counted_by(n) b, size_t n, size_t off,
                      const char *__null_terminated pre) {
    for (; *pre; ++pre, ++off)
        if ((off < n ? b[off] : 0) != *pre) return 0;
    return 1;
}

/* read tag name at current position (just after '<').  returns 1 for opening
 * tag, 0 for closing tag or no tag.  On success, buf gets the name and r->p
 * points just past the name (before attrs).  On closing tag, buf="/" and
 * r->p points at the name chars (after '/'). */
static int xtag(xr *r, char *__counted_by(sz) buf, size_t sz) {
    size_t n = 0;
    /* Character data between elements (descriptions, stray text) carries
     * no op meaning here; value text is always read via xt() first. */
    xs(r);
    while (r->p < r->len && r->s[r->p] != '<') ++r->p;
    buf[0] = 0;
    if (!xat(r)) return 0;
    ++r->p; /* skip '<' */
    if (r->p >= r->len) return 0;
    if (r->s[r->p] == '/') {
        /* closing tag: consume '/' and read name into buf but return 0 */
        ++r->p;
        while (r->p < r->len && (unsigned char)r->s[r->p] > 0x20 && r->s[r->p] != '>' &&
               n + 1 < sz)
            buf[n++] = r->s[r->p++];
        buf[n] = 0;
        return 0;
    }
    while (r->p < r->len && (unsigned char)r->s[r->p] > 0x20 && r->s[r->p] != '>' &&
           r->s[r->p] != '/' && n + 1 < sz)
        buf[n++] = r->s[r->p++];
    buf[n] = 0;
    return n > 0;
}

/* read next attribute key="val".  returns 1 if found, 0 before '>'/'/>'. */
static int xa(xr *r, char *__counted_by(ksz) key, size_t ksz,
              char *__counted_by(vsz) val, size_t vsz) {
    size_t n = 0;
    /* val is only filled for a quoted value: always leave it terminated so
     * callers never read an unset buffer (e.g. dim= with no quotes) */
    val[0] = 0;
    key[0] = 0;
    xs(r);
    if (r->p >= r->len || r->s[r->p] == '>' || r->s[r->p] == '/') return 0;
    /* compare as unsigned: high (non-ASCII) bytes are name characters, and a
     * signed char would stop the scan without consuming anything */
    while (r->p < r->len && r->s[r->p] != '=' && (unsigned char)r->s[r->p] > 0x20 &&
           n + 1 < ksz)
        key[n++] = r->s[r->p++];
    key[n] = 0;
    if (r->p < r->len && r->s[r->p] == '=') ++r->p;
    else if (n == 0) ++r->p; /* always make progress: callers loop on xa() */
    xs(r);
    if (r->p < r->len && (r->s[r->p] == '"' || r->s[r->p] == '\'')) {
        char q = r->s[r->p++];
        n = 0;
        while (r->p < r->len && r->s[r->p] != q && n + 1 < vsz) val[n++] = r->s[r->p++];
        val[n] = 0;
        if (r->p < r->len) ++r->p;
    }
    return 1;
}

/* skip attributes and consume '>' (or '/>').  returns 1 if self-closing. */
static int xc(xr *r) {
    int selfc = 0;
    xs(r);
    while (r->p < r->len && r->s[r->p] != '>') {
        if (r->s[r->p] == '/') selfc = 1;
        ++r->p;
    }
    if (r->p < r->len) ++r->p; /* consume '>' */
    return selfc;
}

/* read text content (up to next '<').  sets *start / *end to the index span
 * within the source.  returns 1 if non-empty content exists. */
static int xt(xr *r, size_t *start, size_t *end) {
    xs(r);
    *start = r->p;
    while (r->p < r->len && r->s[r->p] != '<') ++r->p;
    *end = r->p;
    return *start < *end;
}

/* skip forward past the closing tag that follows (the `<` was already consumed
 * by xtag, positioning r->p at the name chars after `/`).  Returns 1 on
 * success, 0 if '>' was not found (truncated). */
static int xskip_close(xr *r) {
    while (r->p < r->len && r->s[r->p] != '>') ++r->p;
    if (r->p >= r->len) return 0;
    ++r->p;
    return 1;
}

/* After a child's value: consume its close tag ("</Array>" and the like). */
static void xend_child(xr *r) {
    if (xat(r)) {
        ++r->p;
        if (r->p < r->len && r->s[r->p] == '/') xskip_close(r);
    }
}

/* Skip the rest of an element whose opening tag name xtag just read: its
 * attributes, any text and child elements, and the matching close tag.
 * Without this an unknown child with text content (e.g. <Description>)
 * ended the parent's child loop early and the op was silently dropped. */
static void xskip_elem(xr *r, const char *__counted_by(tn) tag, size_t tn) {
    size_t tl = xlen(tag, tn);
    if (xc(r)) return; /* self-closing */
    while (r->p < r->len) {
        if (r->s[r->p] == '<' && r->p + 1 < r->len && r->s[r->p + 1] == '/' &&
            r->len - r->p >= tl + 2) {
            size_t i = 0, q = r->p + 2;
            while (i < tl && r->s[q + i] == tag[i]) ++i;
            if (i == tl && (q + tl == r->len || r->s[q + tl] == '>' ||
                            (unsigned char)r->s[q + tl] <= 0x20)) {
                r->p = q + tl;
                xskip_close(r);
                return;
            }
        }
        ++r->p;
    }
}

/* Largest code value of a CLF bit depth ("8i" .. "16i"; float depths are 1).
 * OCIO normalizes array values by these so the op works on [0,1] floats. */
static float clf_depth_scale(const char *__counted_by(n) v, size_t n) {
    if (xeq(v, n, "8i")) return 255.0f;
    if (xeq(v, n, "10i")) return 1023.0f;
    if (xeq(v, n, "12i")) return 4095.0f;
    if (xeq(v, n, "16i")) return 65535.0f;
    return 1.0f; /* 16f, 32f, absent */
}

/* read space-separated floats from text content into arr; returns count. */
static size_t xfloats(xr *r, float *__counted_by(max) arr, size_t max) {
    size_t s, e, n = 0;
    /* values may be interrupted by XML comments; xt() skips them */
    while (n < max && xt(r, &s, &e)) {
        while (s < e && n < max) {
            float v;
            size_t k = toc_scan_float(r->s + s, e - s, &v);
            if (!k) break; /* end of segment */
            s += k;
            arr[n++] = v;
        }
        while (s < e && (unsigned char)r->s[s] <= 0x20) ++s;
        if (s < e) return n; /* non-numeric text: stop (caller checks count) */
        if (!(r->p + 3 < r->len && r->s[r->p] == '<' && r->s[r->p + 1] == '!' &&
              r->s[r->p + 2] == '-' && r->s[r->p + 3] == '-'))
            break;
    }
    return n;
}

/* ---- legacy op builders (toc_processor.c) -------------------------------- */

static toc_result clf_push_exp_linear(toc_op_list *list, const float *__counted_by(4) g,
                                               const float *__counted_by(4) o, int rev,
                                               int mirror) {
    return toc_push_exp_linear(list, g, o, rev, mirror);
}
/* lslope: 3 floats, or NULL for none. */
static toc_result clf_push_logcam(toc_op_list *list, float base,
                                           const float *__counted_by(3) ls,
                                           const float *__counted_by(3) lo,
                                           const float *__counted_by(3) ns,
                                           const float *__counted_by(3) no,
                                           const float *__counted_by(3) brk,
                                           const float *_Nullable __counted_by_or_null(3) lslope,
                                           int inverse) {
    return toc_push_logcam(list, base, ls, lo, ns, no, brk, lslope, inverse);
}
static toc_result clf_push_cdl(toc_op_list *list, const float *__counted_by(3) sl,
                                        const float *__counted_by(3) of,
                                        const float *__counted_by(3) pw, float sat,
                                        int clamp_val, int invert) {
    return toc_push_cdl(list, sl, of, pw, sat, clamp_val, invert);
}

/* ============================================================================
 * CLF process-node handlers.
 * Each is called with position just after > of the opening <tag> (attributes
 * consumed).  The handler reads children, creates an op, and returns with
 * r->p past the closing </tag>.
 * ========================================================================== */

/* Parse a dim="a b c d" attribute value (the string in val[0..vn)) into
 * dims[] (at most 4). */
static int clf_dims(const char *__counted_by(vn) val, size_t vn, int *__counted_by(4) dims) {
    size_t vl = xlen(val, vn), vp = 0;
    int nd = 0;
    while (vp < vl && nd < 4) {
        long d;
        size_t before = vp, k = toc_scan_int(val + vp, vl - vp, &d);
        if (k) {
            vp += k;
            if (d > 0 && d <= (1L << 20)) dims[nd++] = (int)d;
        }
        while (vp < vl && (val[vp] == ' ' || val[vp] == '\t' || val[vp] == '\n' ||
                           val[vp] == '\r'))
            ++vp;
        if (vp == before) break; /* unparsable: no progress */
    }
    return nd;
}

/* --- <Matrix> ------------------------------------------------------------- */
static toc_result clf_matrix(toc_op_list *list, xr *r, float in_s, float out_s) {
    float m[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    float off[4] = {0,0,0,0};
    char tag[64];
    int i;
    while (xtag(r, tag, sizeof(tag))) {
        if (xeq(tag, sizeof(tag), "Array")) {
            char key[64], val[64];
            int dims[4] = {0, 0, 0, 0}, nd = 0, rows = 0, cols = 0;
            while (xa(r, key, sizeof(key), val, sizeof(val)))
                if (xeq(key, sizeof(key), "dim")) nd = clf_dims(val, sizeof(val), dims);
            xc(r); /* consume > */
            /* Shapes OpenColorIO accepts: CLF v3 "R C" with 3x3, 3x4, 4x4,
             * 4x5 (last column = offset); legacy "3 3 3" and "4 4 3" (3x4). */
            if (nd == 2) { rows = dims[0]; cols = dims[1]; }
            else if (nd == 3 && dims[2] == 3 && dims[0] == dims[1]) {
                rows = 3; cols = dims[0];
            }
            if (!((rows == 3 && (cols == 3 || cols == 4)) ||
                  (rows == 4 && (cols == 4 || cols == 5))))
                return TOC_ERROR_UNSUPPORTED;
            {
                float buf[20];
                size_t nf = xfloats(r, buf, (size_t)(rows * cols));
                int j;
                if (nf != (size_t)(rows * cols)) return TOC_ERROR_PARSE;
                /* Array is row-major; tocio stores m column-major m[c*4+r]. */
                /* bit depths: out = M*in in code values, so normalize by
                 * in/out maxima (offsets by the out maximum), as OCIO does */
                for (i = 0; i < rows; ++i) {
                    for (j = 0; j < rows; ++j)
                        m[j * 4 + i] = buf[i * cols + j] * in_s / out_s;
                    if (cols > rows) off[i] = buf[i * cols + rows] / out_s;
                }
            }
            xend_child(r); /* skip </Array> */
        } else if (xeq(tag, sizeof(tag), "Offset")) {
            xc(r);
            xfloats(r, off, 4);
            xend_child(r);
        } else {
            xskip_elem(r, tag, sizeof(tag));
        }
    }
    /* consume </Matrix> (xtag already saw '<' + '/' + "Matrix") */
    if (!xskip_close(r)) return TOC_ERROR_PARSE;
    {
        toc_op *_Nullable op = toc_lutfile_push(list, TOC_OP_MATRIX);
        if (!op) return TOC_ERROR_OUT_OF_MEMORY;
        for (i = 0; i < 16; ++i) op->u.matrix.m[i] = m[i];
        for (i = 0; i < 4; ++i) op->u.matrix.off[i] = off[i];
    }
    return TOC_SUCCESS;
}

/* --- <Range> --------------------------------------------------------------- */
/* OCIO RangeOpData semantics on RGB (alpha untouched):
 *   both pairs : out = (in - minIn) * (maxOut-minOut)/(maxIn-minIn) + minOut,
 *                clamped to [minOut, maxOut] unless style="noClamp";
 *   min only   : out = max(in + (minOut - minIn), minOut);
 *   max only   : out = min(in + (maxOut - maxIn), maxOut). */
static toc_result clf_range(toc_op_list *list, xr *r, float in_s, float out_s,
                            int noclamp) {
    float min_in = 0.0f, max_in = 0.0f, min_out = 0.0f, max_out = 0.0f;
    int has_min_in = 0, has_max_in = 0, has_min_out = 0, has_max_out = 0;
    char tag[64];
    while (xtag(r, tag, sizeof(tag))) {
        float v = 0.0f;
        int got = 0;
        if (!xeq(tag, sizeof(tag), "minInValue") && !xeq(tag, sizeof(tag), "maxInValue") &&
            !xeq(tag, sizeof(tag), "minOutValue") && !xeq(tag, sizeof(tag), "maxOutValue")) {
            xskip_elem(r, tag, sizeof(tag));
            continue;
        }
        if (xc(r)) return TOC_ERROR_PARSE;
        {
            size_t s, e;
            if (xt(r, &s, &e)) got = toc_scan_float(r->s + s, e - s, &v) != 0;
        }
        xend_child(r);
        if (!got) return TOC_ERROR_PARSE;
        if (tag[3] == 'I') v /= in_s; else v /= out_s; /* bit-depth normalize */
        if (xeq(tag, sizeof(tag), "minInValue")) { min_in = v; has_min_in = 1; }
        else if (xeq(tag, sizeof(tag), "maxInValue")) { max_in = v; has_max_in = 1; }
        else if (xeq(tag, sizeof(tag), "minOutValue")) { min_out = v; has_min_out = 1; }
        else { max_out = v; has_max_out = 1; }
    }
    if (!xskip_close(r)) return TOC_ERROR_PARSE;
    /* each pair is all-or-nothing, and at least one pair is required */
    if (has_min_in != has_min_out || has_max_in != has_max_out ||
        (!has_min_in && !has_max_in))
        return TOC_ERROR_PARSE;
    {
        toc_op *_Nullable op = toc_lutfile_push(list, TOC_OP_RANGE);
        float scale = 1.0f, offset;
        int i;
        if (!op) return TOC_ERROR_OUT_OF_MEMORY;
        if (has_min_in && has_max_in) {
            if (!(max_in > min_in)) return TOC_ERROR_PARSE;
            scale = (max_out - min_out) / (max_in - min_in);
            offset = min_out - min_in * scale;
        } else if (has_min_in) {
            offset = min_out - min_in;
        } else {
            offset = max_out - max_in;
        }
        for (i = 0; i < 3; ++i) {
            op->u.range.scale[i] = scale;
            op->u.range.offset[i] = offset;
            op->u.range.min[i] = has_min_out ? min_out : -3.4e38f;
            op->u.range.max[i] = has_max_out ? max_out : 3.4e38f;
        }
        op->u.range.scale[3] = 1.0f; /* alpha passes through */
        op->u.range.offset[3] = 0.0f;
        op->u.range.min[3] = -3.4e38f;
        op->u.range.max[3] = 3.4e38f;
        /* noClamp only applies when both pairs define a full mapping */
        op->u.range.clamp_lo = !(noclamp && has_min_in && has_max_in);
        op->u.range.clamp_hi = op->u.range.clamp_lo;
    }
    return TOC_SUCCESS;
}

/* Per-channel parameter element (<ExponentParams>/<LogParams>): attributes
 * name="value", optional channel="R|G|B" (absent = all three channels). */
typedef struct {
    const char *_Static __null_terminated name; /* a literal */
    float v[3];
    int set;
} clf_param;

static void clf_read_params(xr *r, const char *__counted_by(tn) tag, size_t tn,
                            clf_param *__counted_by(np) p, size_t np) {
    char key[64], val[64];
    float tmp[16];
    int has[16], ch = -1;
    size_t i;
    for (i = 0; i < np && i < 16; ++i) has[i] = 0;
    while (xa(r, key, sizeof(key), val, sizeof(val))) {
        if (xeq(key, sizeof(key), "channel")) {
            ch = val[0] == 'R' ? 0 : val[0] == 'G' ? 1 : val[0] == 'B' ? 2 : -2;
            continue;
        }
        for (i = 0; i < np && i < 16; ++i)
            if (xeq(key, sizeof(key), p[i].name))
                has[i] = toc_scan_float(val, xlen(val, sizeof(val)), &tmp[i]) != 0;
    }
    xskip_elem(r, tag, tn);
    if (ch == -2) return; /* e.g. channel="A": not an RGB parameter */
    for (i = 0; i < np && i < 16; ++i) {
        int c;
        if (!has[i]) continue;
        for (c = 0; c < 3; ++c)
            if (ch < 0 || ch == c) p[i].v[c] = tmp[i];
        p[i].set = 1;
    }
}

/* --- <Exponent> ------------------------------------------------------------ */
/* CLF v3 / OCIO GammaOpData styles: basic{,Mirror,PassThru}{Fwd,Rev} and
 * monCurve{,Mirror}{Fwd,Rev}.
 * style is the string in style[0..sn). */
static toc_result clf_exponent(toc_op_list *list, xr *r,
                               const char *__counted_by(sn) style, size_t sn) {
    clf_param p[2] = {{"exponent", {1, 1, 1}, 0}, {"offset", {0, 0, 0}, 0}};
    int mon = 0, mirror = 0, rev = 0, i;
    size_t so = 0; /* style read offset */
    char tag[64];
    if (clf_prefix(style, sn, so, "monCurve")) { mon = 1; so += 8; }
    else if (clf_prefix(style, sn, so, "basic")) so += 5;
    else return TOC_ERROR_UNSUPPORTED;
    if (clf_prefix(style, sn, so, "Mirror")) { mirror = 1; so += 6; }
    else if (!mon && clf_prefix(style, sn, so, "PassThru")) { mirror = 2; so += 8; }
    if (xeq_at(style, sn, so, "Rev")) rev = 1;
    else if (!xeq_at(style, sn, so, "Fwd")) return TOC_ERROR_UNSUPPORTED;
    while (xtag(r, tag, sizeof(tag))) {
        if (xeq(tag, sizeof(tag), "ExponentParams")) clf_read_params(r, tag, sizeof(tag), p, 2);
        else xskip_elem(r, tag, sizeof(tag));
    }
    if (!xskip_close(r)) return TOC_ERROR_PARSE;
    if (!p[0].set) return TOC_ERROR_PARSE;
    if (mon) {
        float g[4], o[4];
        for (i = 0; i < 3; ++i) { g[i] = p[0].v[i]; o[i] = p[1].v[i]; }
        g[3] = 1.0f; o[3] = 0.0f;
        if (!p[1].set) return TOC_ERROR_PARSE; /* monCurve needs an offset */
        return clf_push_exp_linear(list, g, o, rev, mirror);
    }
    {
        toc_op *_Nullable op = toc_lutfile_push(list, TOC_OP_EXPONENT);
        if (!op) return TOC_ERROR_OUT_OF_MEMORY;
        for (i = 0; i < 3; ++i) {
            float e = p[0].v[i];
            op->u.exponent.e[i] = rev ? (e != 0.0f ? 1.0f / e : 1.0f) : e;
        }
        op->u.exponent.e[3] = 1.0f; /* alpha untouched */
        op->u.exponent.mirror = mirror;
    }
    return TOC_SUCCESS;
}

/* --- <Log> ----------------------------------------------------------------- */
/* CLF v3 styles: log10, log2, antiLog10, antiLog2, linToLog, logToLin,
 * cameraLinToLog, cameraLogToLin (LogParams attributes). */
static toc_result clf_log(toc_op_list *list, xr *r, const char *__counted_by(sn) style,
                          size_t sn, int empty) {
    clf_param p[7] = {{"base", {2, 2, 2}, 0},          {"logSideSlope", {1, 1, 1}, 0},
                      {"logSideOffset", {0, 0, 0}, 0}, {"linSideSlope", {1, 1, 1}, 0},
                      {"linSideOffset", {0, 0, 0}, 0}, {"linSideBreak", {0, 0, 0}, 0},
                      {"linearSlope", {0, 0, 0}, 0}};
    int inverse = 0, camera = 0, simple = 0, i;
    float base = 2.0f;
    char tag[64];
    if (xeq(style, sn, "log10")) { simple = 1; base = 10.0f; }
    else if (xeq(style, sn, "log2")) { simple = 1; }
    else if (xeq(style, sn, "antiLog10")) { simple = 1; base = 10.0f; inverse = 1; }
    else if (xeq(style, sn, "antiLog2")) { simple = 1; inverse = 1; }
    else if (xeq(style, sn, "linToLog")) { }
    else if (xeq(style, sn, "logToLin")) { inverse = 1; }
    else if (xeq(style, sn, "cameraLinToLog")) { camera = 1; }
    else if (xeq(style, sn, "cameraLogToLin")) { camera = 1; inverse = 1; }
    else return TOC_ERROR_UNSUPPORTED;
    if (!empty) { /* <Log style="log10"/> needs no LogParams */
        while (xtag(r, tag, sizeof(tag))) {
            if (xeq(tag, sizeof(tag), "LogParams")) clf_read_params(r, tag, sizeof(tag), p, 7);
            else xskip_elem(r, tag, sizeof(tag));
        }
        if (!xskip_close(r)) return TOC_ERROR_PARSE;
    }
    if (!simple) {
        /* one base for all channels (OCIO stores a single base) */
        base = p[0].v[0];
        if (!(base > 0.0f) || base == 1.0f) return TOC_ERROR_PARSE;
    }
    if (camera) {
        if (!p[5].set) return TOC_ERROR_PARSE; /* linSideBreak required */
        return clf_push_logcam(list, base, p[1].v, p[2].v, p[3].v, p[4].v, p[5].v,
                               p[6].set ? p[6].v : NULL, inverse);
    }
    {
        toc_op *_Nullable op = toc_lutfile_push(list, TOC_OP_LOG);
        if (!op) return TOC_ERROR_OUT_OF_MEMORY;
        op->u.log.base = base;
        op->u.log.inverse = inverse;
        for (i = 0; i < 3; ++i) {
            op->u.log.log_slope[i] = simple ? 1.0f : p[1].v[i];
            op->u.log.log_offset[i] = simple ? 0.0f : p[2].v[i];
            op->u.log.lin_slope[i] = simple ? 1.0f : p[3].v[i];
            op->u.log.lin_offset[i] = simple ? 0.0f : p[4].v[i];
        }
    }
    return TOC_SUCCESS;
}

/* --- <ASC_CDL> ------------------------------------------------------------- */
/* style Fwd (default) | Rev | FwdNoClamp | RevNoClamp; SOPNode Slope/Offset/
 * Power and SatNode Saturation, each optional with identity defaults. */
static toc_result clf_cdl(toc_op_list *list, xr *r, const char *__counted_by(sn) style,
                          size_t sn) {
    float sl[3] = {1, 1, 1}, of[3] = {0, 0, 0}, pw[3] = {1, 1, 1}, sat[1] = {1.0f};
    int inverse, clamp_val;
    char tag[64];
    if (!style[0] || xeq(style, sn, "Fwd")) { inverse = 0; clamp_val = 1; }
    else if (xeq(style, sn, "Rev")) { inverse = 1; clamp_val = 1; }
    else if (xeq(style, sn, "FwdNoClamp")) { inverse = 0; clamp_val = 0; }
    else if (xeq(style, sn, "RevNoClamp")) { inverse = 1; clamp_val = 0; }
    else return TOC_ERROR_UNSUPPORTED;
    while (xtag(r, tag, sizeof(tag))) {
        if (xeq(tag, sizeof(tag), "SOPNode") || xeq(tag, sizeof(tag), "SatNode")) {
            char t2[64];
            if (xc(r)) continue;
            while (xtag(r, t2, sizeof(t2))) {
                /* 0 Slope, 1 Offset, 2 Power, 3 Saturation, -1 other */
                int which = xeq(t2, sizeof(t2), "Slope") ? 0
                          : xeq(t2, sizeof(t2), "Offset") ? 1
                          : xeq(t2, sizeof(t2), "Power") ? 2
                          : xeq(t2, sizeof(t2), "Saturation") ? 3 : -1;
                size_t want = which == 3 ? 1 : 3, got;
                if (which < 0) { xskip_elem(r, t2, sizeof(t2)); continue; }
                if (xc(r)) return TOC_ERROR_PARSE;
                got = which == 0 ? xfloats(r, sl, 3)
                    : which == 1 ? xfloats(r, of, 3)
                    : which == 2 ? xfloats(r, pw, 3) : xfloats(r, sat, 1);
                if (got != want) return TOC_ERROR_PARSE;
                xend_child(r);
            }
            xskip_close(r); /* </SOPNode> / </SatNode> */
        } else {
            xskip_elem(r, tag, sizeof(tag));
        }
    }
    if (!xskip_close(r)) return TOC_ERROR_PARSE;
    return clf_push_cdl(list, sl, of, pw, sat[0], clamp_val, inverse);
}

/* Read the attributes of an <Array> child into dims (returns their count)
 * and consume its '>'. */
static int clf_array_dims(xr *r, int *__counted_by(4) dims) {
    char key[64], val[64];
    int nd = 0;
    while (xa(r, key, sizeof(key), val, sizeof(val)))
        if (xeq(key, sizeof(key), "dim")) nd = clf_dims(val, sizeof(val), dims);
    xc(r);
    return nd;
}

/* --- <LUT1D> / <InverseLUT1D> ---------------------------------------------- */
/* scale normalizes the array: outBitDepth for a forward LUT, inBitDepth for an
 * inverse one (OpenColorIO's CTF reader scales an inverse LUT array by its
 * input bit depth). invert builds the forward LUT and then bakes its inverse in
 * place with toc_invert_op. */
static toc_result clf_lut1d(toc_op_list *list, xr *r, float scale, int invert) {
    toc_allocator av = list->alloc; /* data is handed to the list */
    int length = 0, channels = 3;
    float *_Nullable data = NULL;
    char tag[64];
    while (xtag(r, tag, sizeof(tag))) {
        if (xeq(tag, sizeof(tag), "Array")) {
            int dims[4] = {0,0,0,0}, nd = clf_array_dims(r, dims);
            if (data) goto parse_fail; /* one Array per LUT1D */
            /* CLF: dim="length components", components 1 or 3 (as OCIO). */
            if (nd != 2) return TOC_ERROR_UNSUPPORTED;
            length = dims[0];
            channels = dims[1];
            if ((channels != 1 && channels != 3) || length < 2 || length > (1 << 20))
                return TOC_ERROR_PARSE;
            if (length < 2 ||
                !((size_t)length * (size_t)channels <= (r->len - r->p) / 2 + 1))
                return TOC_ERROR_PARSE; /* toc_values_fit */
            data = toc_sc_alloc_f32(&av, (size_t)length * 3);
            if (!data) return TOC_ERROR_OUT_OF_MEMORY;
            {
                size_t total = (size_t)length * (size_t)channels, n, i, c;
                size_t nch = (size_t)channels;
                float *_Nullable tmp = toc_sc_alloc_f32(&list->alloc, total);
                if (!tmp) { toc_lutfile_free(&list->alloc, data); return TOC_ERROR_OUT_OF_MEMORY; }
                n = xfloats(r, tmp, total);
                /* every channel of every entry must be present: the copy
                 * below reads all length*channels values */
                if (n != total) {
                    toc_lutfile_free(&list->alloc, tmp);
                    toc_lutfile_free(&list->alloc, data);
                    return TOC_ERROR_PARSE;
                }
                /* LUT values are out-bit-depth code values */
                for (i = 0; i < (size_t)length; ++i) {
                    for (c = 0; c < 3; ++c)
                        data[i * 3 + c] =
                            ((c < nch) ? tmp[i * nch + c]
                                       : tmp[i * nch + nch - 1]) / scale;
                }
                toc_lutfile_free(&list->alloc, tmp);
            }
            xend_child(r); /* </Array> */
        } else {
            xskip_elem(r, tag, sizeof(tag));
        }
    }
    if (!xskip_close(r)) goto parse_fail; /* </LUT1D> */
    if (!data) return TOC_ERROR_PARSE;
    if (!toc_lutfile_own(list, data)) { toc_lutfile_free(&list->alloc, data); return TOC_ERROR_OUT_OF_MEMORY; }
    {
        toc_op *_Nullable op = toc_lutfile_push(list, TOC_OP_LUT1D);
        if (!op) return TOC_ERROR_OUT_OF_MEMORY;
        op->lut1d.length = length;
        op->lut1d.channels = 3;
        toc_lutfile_set_lut1d(op, data);
        op->lut1d.domain_min = 0.0f;
        op->lut1d.domain_max = 1.0f;
        op->lut1d.interp = TOC_INTERP_LINEAR;
        if (invert) return clf_invert_last(list);
    }
    return TOC_SUCCESS;
parse_fail:
    toc_lutfile_free(&list->alloc, data);
    return TOC_ERROR_PARSE;
}

/* --- <LUT3D> / <InverseLUT3D> ---------------------------------------------- */
static toc_result clf_lut3d(toc_op_list *list, xr *r, int interp, float scale,
                            int invert) {
    toc_allocator av = list->alloc; /* data is handed to the list */
    int size = 0;
    float *_Nullable data = NULL;
    char tag[64];
    while (xtag(r, tag, sizeof(tag))) {
        if (xeq(tag, sizeof(tag), "Array")) {
            int dims[4] = {0,0,0,0}, nd = clf_array_dims(r, dims);
            if (data) goto parse_fail; /* one Array per LUT3D */
            /* CLF (SMPTE ST 2136-1 / Academy CLF v3): dim="N N N 3", as
             * OpenColorIO's CTF reader requires. */
            if (nd != 4 || dims[3] != 3) return TOC_ERROR_UNSUPPORTED;
            size = dims[0];
            if (dims[1] != size || dims[2] != size || size < 2 || size > 256 ||
                !((size_t)size * size * size * 3 <= (r->len - r->p) / 2 + 1))
                return TOC_ERROR_PARSE; /* toc_values_fit */
            {
                size_t n3 = (size_t)size * size * size, N = (size_t)size;
                size_t ir, ig, ib, need = n3 * 3, got;
                /* CLF stores entries blue-fastest (red slowest); tocio's LUT3D
                 * layout is red-fastest ((b*N+g)*N+r), so transpose. */
                float *_Nullable file = toc_sc_alloc_f32(&list->alloc, need);
                if (!file) return TOC_ERROR_OUT_OF_MEMORY;
                got = xfloats(r, file, need);
                if (got != need) { toc_lutfile_free(&list->alloc, file); return TOC_ERROR_PARSE; }
                data = toc_sc_alloc_f32(&av, need);
                if (!data) { toc_lutfile_free(&list->alloc, file); return TOC_ERROR_OUT_OF_MEMORY; }
                for (ir = 0; ir < N; ++ir)
                    for (ig = 0; ig < N; ++ig)
                        for (ib = 0; ib < N; ++ib) {
                            size_t si = ((ir * N + ig) * N + ib) * 3;
                            size_t di = ((ib * N + ig) * N + ir) * 3;
                            data[di + 0] = file[si + 0] / scale;
                            data[di + 1] = file[si + 1] / scale;
                            data[di + 2] = file[si + 2] / scale;
                        }
                toc_lutfile_free(&list->alloc, file);
            }
            xend_child(r);
        } else {
            xskip_elem(r, tag, sizeof(tag));
        }
    }
    if (!xskip_close(r)) goto parse_fail; /* </LUT3D> */
    if (!data) return TOC_ERROR_PARSE;
    if (!toc_lutfile_own(list, data)) { toc_lutfile_free(&list->alloc, data); return TOC_ERROR_OUT_OF_MEMORY; }
    {
        toc_op *_Nullable op = toc_lutfile_push(list, TOC_OP_LUT3D);
        if (!op) return TOC_ERROR_OUT_OF_MEMORY;
        op->lut3d.size = size;
        toc_lutfile_set_lut3d(op, data);
        op->lut3d.domain_min[0] = op->lut3d.domain_min[1] =
            op->lut3d.domain_min[2] = 0.0f;
        op->lut3d.domain_max[0] = op->lut3d.domain_max[1] =
            op->lut3d.domain_max[2] = 1.0f;
        op->lut3d.interp = interp;
        if (invert) return clf_invert_last(list);
    }
    return TOC_SUCCESS;
parse_fail:
    toc_lutfile_free(&list->alloc, data);
    return TOC_ERROR_PARSE;
}

/* --- <FixedFunction> ------------------------------------------------------ */
/* style="RedMod03Fwd" (OpenColorIO's own names) and an optional space-separated
 * params="0.85 0.03" lower to the fixed-function op that a BuiltinTransform
 * uses. OpenColorIO accepts no other attribute on this node. */
static toc_result clf_fixedfunction(toc_op_list *list, xr *r) {
    char key[64], val[256], tag[64];
    float v[14];
    size_t np = 0;
    int id = -1, selfc;
    while (xa(r, key, sizeof(key), val, sizeof(val))) {
        if (xeq(key, sizeof(key), "style")) {
            id = toc_ff_style_for_clf(val, xlen(val, sizeof(val)));
            if (id < 0) return TOC_ERROR_UNSUPPORTED;
        } else if (xeq(key, sizeof(key), "params")) {
            size_t vp = 0, vl = xlen(val, sizeof(val));
            while (vp < vl) {
                float f;
                size_t k;
                while (vp < vl && (unsigned char)val[vp] <= 0x20) ++vp;
                if (vp >= vl) break;
                if (np == 14) return TOC_ERROR_PARSE; /* more than any style takes */
                k = toc_scan_float(val + vp, vl - vp, &f);
                if (!k) return TOC_ERROR_PARSE; /* not a number list */
                v[np++] = f;
                vp += k;
            }
        }
    }
    if (id < 0) return TOC_ERROR_PARSE; /* no style: OpenColorIO errors too */
    selfc = xc(r);
    if (!selfc) {
        /* Description / DynamicParameter carry no op meaning here */
        while (xtag(r, tag, sizeof(tag))) xskip_elem(r, tag, sizeof(tag));
        if (!xskip_close(r)) return TOC_ERROR_PARSE;
    }
    return toc_push_fixedfunc(list, id, np ? v : NULL, np);
}

/* ============================================================================
 * Top-level CLF entry point
 * ========================================================================== */

toc_result toc_clf_load(toc_op_list *list, const char *__counted_by(len) data, size_t len) {
    xr r = {data, len, 0};
    char tag[64], key[64], val[64];
    /* find <ProcessList> */
    while (xtag(&r, tag, sizeof(tag))) {
        if (xeq(tag, sizeof(tag), "ProcessList")) break;
        xc(&r); /* skip unknown top-level tags */
    }
    if (!xeq(tag, sizeof(tag), "ProcessList")) return TOC_ERROR_PARSE;
    /* consume ProcessList attributes */
    while (xa(&r, key, sizeof(key), val, sizeof(val))) {}
    xc(&r); /* consume > */
    /* iterate process nodes */
    {
        size_t _maxit = len + 1;
        while (xtag(&r, tag, sizeof(tag)) && _maxit--) {
            toc_result rc = TOC_SUCCESS;
            if (xeq(tag, sizeof(tag), "InputDescriptor") ||
                xeq(tag, sizeof(tag), "OutputDescriptor") ||
                xeq(tag, sizeof(tag), "Description")) {
                xskip_elem(&r, tag, sizeof(tag));
                continue;
            }
            if (xeq(tag, sizeof(tag), "ExposureContrast") ||
                xeq(tag, sizeof(tag), "ACES") ||
                clf_prefix(tag, sizeof(tag), 0, "Grading") || xeq(tag, sizeof(tag), "Function") ||
                xeq(tag, sizeof(tag), "Reference") || xeq(tag, sizeof(tag), "Gamma")) {
                /* real process nodes tocio does not implement: fail loudly
                 * rather than silently dropping a transform step */
                return TOC_ERROR_UNSUPPORTED;
            }
            if (xeq(tag, sizeof(tag), "FixedFunction")) {
                rc = clf_fixedfunction(list, &r);
            } else if (xeq(tag, sizeof(tag), "Matrix") || xeq(tag, sizeof(tag), "Range") ||
                xeq(tag, sizeof(tag), "Exponent") || xeq(tag, sizeof(tag), "Log") ||
                xeq(tag, sizeof(tag), "LUT1D") || xeq(tag, sizeof(tag), "LUT3D") ||
                xeq(tag, sizeof(tag), "InverseLUT1D") ||
                xeq(tag, sizeof(tag), "InverseLUT3D") ||
                xeq(tag, sizeof(tag), "ASC_CDL")) {
                /* Op attributes: bit depths for Matrix/Range/LUT value
                 * normalization; LUT3D interpolation "trilinear" (default)
                 * or "tetrahedral". */
                float in_s = 1.0f, out_s = 1.0f;
                int interp = TOC_INTERP_TRILINEAR, noclamp = 0, halfdom = 0, empty;
                int hueadj = 0, is_inv, is_l1;
                is_inv = xeq(tag, sizeof(tag), "InverseLUT1D") ||
                         xeq(tag, sizeof(tag), "InverseLUT3D");
                is_l1 = xeq(tag, sizeof(tag), "LUT1D") ||
                        xeq(tag, sizeof(tag), "InverseLUT1D");
                char style[64];
                style[0] = 0;
                while (xa(&r, key, sizeof(key), val, sizeof(val))) {
                    if (xeq(key, sizeof(key), "style")) {
                        size_t vl = xlen(val, sizeof(val)), i;
                        if (vl >= sizeof(style)) vl = sizeof(style) - 1;
                        for (i = 0; i < vl; ++i) style[i] = val[i];
                        style[vl] = 0;
                        if (xeq(val, sizeof(val), "noClamp")) noclamp = 1;
                    }
                    /* halfDomain/rawHalfs LUT1D index by half-float bit
                     * pattern: no tocio kernel, so fail loudly */
                    if ((xeq(key, sizeof(key), "halfDomain") ||
                         xeq(key, sizeof(key), "rawHalfs")) &&
                        xeq(val, sizeof(val), "true"))
                        halfdom = 1;
                    /* hueAdjust (dw3) changes how a LUT1D is evaluated:
                     * no kernel for it, so fail loudly */
                    if (xeq(key, sizeof(key), "hueAdjust")) hueadj = 1;
                    if (xeq(key, sizeof(key), "inBitDepth"))
                        in_s = clf_depth_scale(val, sizeof(val));
                    else if (xeq(key, sizeof(key), "outBitDepth"))
                        out_s = clf_depth_scale(val, sizeof(val));
                    else if (xeq(key, sizeof(key), "interpolation") &&
                             xeq(val, sizeof(val), "tetrahedral"))
                        interp = TOC_INTERP_TETRAHEDRAL;
                }
                empty = xc(&r);
                if (is_l1 && (halfdom || hueadj)) {
                    rc = TOC_ERROR_UNSUPPORTED;
                } else if (empty && tag[1] == 'o') {
                    rc = clf_log(list, &r, style, sizeof(style), 1);
                } else if (empty) {
                    rc = TOC_ERROR_PARSE; /* other ops need content */
                } else if (tag[0] == 'M') rc = clf_matrix(list, &r, in_s, out_s);
                else if (tag[0] == 'R') rc = clf_range(list, &r, in_s, out_s, noclamp);
                else if (tag[0] == 'E') rc = clf_exponent(list, &r, style, sizeof(style));
                else if (tag[1] == 'o') rc = clf_log(list, &r, style, sizeof(style), 0);
                else if (tag[0] == 'A') rc = clf_cdl(list, &r, style, sizeof(style));
                else if (is_l1) rc = clf_lut1d(list, &r, is_inv ? in_s : out_s, is_inv);
                else rc = clf_lut3d(list, &r, interp, is_inv ? in_s : out_s, is_inv);
            }
            else {
                /* unknown node: skip entire element (content + closing tag) */
                char skip_tag[64];
                size_t stn = xlen(tag, sizeof(tag)), i;
                int sc;
                if (stn >= sizeof(skip_tag)) stn = sizeof(skip_tag) - 1;
                for (i = 0; i < stn; ++i) skip_tag[i] = tag[i];
                skip_tag[stn] = 0;
                sc = xc(&r);
                if (!sc) {
                    size_t _maxit2 = (r.len - r.p) + 1;
                    while (r.p < r.len) {
                        char ct[64];
                        if (!_maxit2--) return TOC_ERROR_PARSE;
                        if (xtag(&r, ct, sizeof(ct))) {
                            xc(&r);
                        } else {
                            /* toc_strcmp(ct, skip_tag) == 0 */
                            size_t k = 0;
                            while (k < sizeof(ct) && ct[k] == skip_tag[k] && ct[k]) ++k;
                            if (k < sizeof(ct) && ct[k] == skip_tag[k]) {
                                if (r.p < r.len) ++r.p;
                                break;
                            }
                            if (r.p < r.len) ++r.p;
                        }
                    }
                }
            }
            if (!TOC_OK(rc)) return rc;
        }
    }
    return TOC_SUCCESS;
}

toc_result toc_load_clf(toc_op_list *list, const char *_Nullable __counted_by_or_null(len) data,
                        size_t len) {
    if (!data) return toc_clf_load(list, "", 0); /* no text: empty */
    return toc_clf_load(list, data, len);
}
