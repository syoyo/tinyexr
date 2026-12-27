/*
 * tocio - the grading curves (GradingTone, GradingRGBCurve, GradingHueCurve).
 *
 * All three come down to piecewise quadratics, so they share one op, TOC_OP_CURVE.
 * A curve is n segments of four floats, {x0, A, B, C} for
 *     y = (A * t + B) * t + C,  t = x - x0,
 * then the x where the last one ends. Past either end it goes on as a straight
 * line. No segments means the identity (or a gain of one).
 *
 * Reimplemented from OpenColorIO (BSD-3-Clause).
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_contracts.h"
#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_math.h"
#include "toc_grading.h"

#define CV_KNOTS 120                   /* in one transform, as in OpenColorIO */
_Static_assert(CV_KNOTS == TOC_CURVE_KNOTS, "CLF/YAML curve knot capacity mismatch");
_Static_assert(CV_KNOTS == TOC_CURVE_KNOTS, "CLF/YAML curve knot capacity mismatch");
#define CV_POINTS (CV_KNOTS + 2)       /* a periodic curve repeats two */
#define CV_FLOATS (4 * CV_KNOTS + 8)

static float cv_abs(float x) { return x < 0.0f ? -x : x; }
static float cv_max(float a, float b) { return a > b ? a : b; }
static float cv_min(float a, float b) { return a < b ? a : b; }
static float cv_clamp(float x, float lo, float hi) { return cv_max(lo, cv_min(x, hi)); }
static float cv_floor(float x) {
    float r;
    if (!(x > -8388608.0f && x < 8388608.0f)) return x;
    r = (float)(int)x;
    return r > x ? r - 1.0f : r;
}

/* ---- evaluation ---------------------------------------------------------- */
/* d holds the op's len floats and a curve's n segments start at o. */
static float cv_seg(const float *__counted_by(len) d, int len, int i, float t) {
    (void)len;
    return (d[i + 1] * t + d[i + 2]) * t + d[i + 3];
}
static float cv_fwd(const float *__counted_by(len) d, int len, int o, int n, float x,
                    float none) {
    int i = o, m = o + 4 * n;
    float t;
    if (n == 0) return none;
    if (x <= d[o]) return (x - d[o]) * d[o + 2] + d[o + 3];
    if (x >= d[m]) {
        t = d[m] - d[m - 4];
        return (x - d[m]) * (2.0f * d[m - 3] * t + d[m - 2]) + cv_seg(d, len, m - 4, t);
    }
    for (; i < m - 4; i += 4) if (x < d[i + 4]) break;
    return cv_seg(d, len, i, x - d[i]);
}
/* Solve segment i, with `add` * x added to it, for y. */
static float cv_solve(const float *__counted_by(len) d, int len, int i, float y, float add) {
    float b = d[i + 2] + add, c = d[i + 3] + add * d[i] - y;
    float q = b * b - 4.0f * d[i + 1] * c;
    (void)len;
    q = (q > 0.0f ? toc_sqrtf(q) : 0.0f) + b;
    if (cv_abs(q) < 1.0e-5f) return cv_abs(b) < 1.0e-5f ? d[i] : d[i] - c / b;
    return d[i] - 2.0f * c / q;
}
/* The inverse of a curve that never falls. */
static float cv_rev(const float *__counted_by(len) d, int len, int o, int n, float y) {
    int i = o, m = o + 4 * n;
    float t, s, e;
    if (n == 0) return y;
    if (y <= d[o + 3]) {
        s = d[o + 2];
        return cv_abs(s) < 1.0e-5f ? d[o] : (y - d[o + 3]) / s + d[o];
    }
    t = d[m] - d[m - 4];
    e = cv_seg(d, len, m - 4, t);
    if (y >= e) {
        s = 2.0f * d[m - 3] * t + d[m - 2];
        return cv_abs(s) < 1.0e-5f ? d[m] : (y - e) / s + d[m];
    }
    for (; i < m - 4; i += 4) if (y < d[i + 7]) break;
    return cv_solve(d, len, i, y, 0.0f);
}
/* The inverse of hue -> curve(hue) + add * hue, where hues wrap at one. */
static float cv_hue(const float *__counted_by(len) d, int len, int o, int n, float y,
                    float add) {
    int i = o, m = o + 4 * n;
    float s, e;
    if (n == 0) return y;
    s = d[o + 3] + add * d[o];
    e = cv_seg(d, len, m - 4, d[m] - d[m - 4]) + add * d[m];
    if (y < s) y = y - cv_floor(y - s);
    else if (y > e) y = y + cv_floor(e - y);
    for (; i < m - 4; i += 4) if (y < d[i + 7] + add * d[i + 4]) break;
    return cv_solve(d, len, i, y, add);
}

/* The log curve of the linear style: a line below LL_BREAK, stops from 0.18 above. */
#define LL_BREAK 0.0041318374f
#define LL_SLOPE 363.03461f
#define LL_SHIFT 0.00015784985f
#define LL_GRAY 0.17984215f
static float cv_lin_log(float x) {
    if (x < LL_BREAK) return x * LL_SLOPE - 7.0f;
    return toc_log2f((x - LL_SHIFT) / LL_GRAY);
}
static float cv_log_lin(float x) {
    if (x < -5.5f) return (x + 7.0f) / LL_SLOPE;
    return toc_exp2f(x) * LL_GRAY + LL_SHIFT;
}

/* The curves of a hue op, in order: hue-hue, hue-sat, hue-lum, lum-sat, sat-sat,
 * lum-lum, sat-lum, hue-fx. px is hue, saturation, luma. */
enum { HC_HH, HC_HS, HC_HL, HC_LS, HC_SS, HC_LL, HC_SL, HC_FX };
#define CV(c, x, none) cv_fwd(d, len, op->u.curve.off[c], op->u.curve.n[c], x, none)
static void hue_fwd(const toc_op *op, const float *__counted_by(len) d, int len,
                    float *__counted_by(3) px) {
    int lin = op->u.curve.mode == TOC_CURVE_HUE_LIN;
    float h = px[0], s = px[1], l = px[2], hs, hl, ls, sl;
    hs = cv_max(0.0f, CV(HC_HS, h, 1.0f));
    hl = cv_max(0.0f, CV(HC_HL, h, 1.0f));
    h = CV(HC_HH, h, h);
    s = cv_max(0.0f, CV(HC_SS, s, s));
    if (lin) l = cv_lin_log(l);
    ls = cv_max(0.0f, CV(HC_LS, l, 1.0f));
    s = s * (ls * hs);
    sl = cv_max(0.0f, CV(HC_SL, s, 1.0f));
    l = CV(HC_LL, l, l);
    if (lin) l = cv_log_lin(l);
    /* a grey has no hue: fade the hue's effect on luma with saturation */
    hl = 1.0f - (1.0f - hl) * cv_min(s, 1.0f);
    l = lin ? l * hl * sl : l + (hl + sl - 2.0f) * 0.1f;
    h = h - cv_floor(h);
    px[0] = h + CV(HC_FX, h, 0.0f);
    px[1] = s;
    px[2] = l;
}
static void hue_rev(const toc_op *op, const float *__counted_by(len) d, int len,
                    float *__counted_by(3) px) {
    int lin = op->u.curve.mode == TOC_CURVE_HUE_LIN;
    float h = px[0], s = px[1], l = px[2], hs, hl, ls, sl;
    h = cv_hue(d, len, op->u.curve.off[HC_FX], op->u.curve.n[HC_FX], h, 1.0f);
    h = cv_hue(d, len, op->u.curve.off[HC_HH], op->u.curve.n[HC_HH], h, 0.0f);
    h = h - cv_floor(h);
    hs = cv_max(0.0f, CV(HC_HS, h, 1.0f));
    hl = cv_max(0.0f, CV(HC_HL, h, 1.0f));
    s = cv_max(0.0f, s);
    sl = cv_max(0.0f, CV(HC_SL, s, 1.0f));
    hl = 1.0f - (1.0f - hl) * cv_min(s, 1.0f);
    l = lin ? l / cv_max(0.01f, hl * sl) : l - (hl + sl - 2.0f) * 0.1f;
    if (lin) l = cv_lin_log(l);
    l = cv_rev(d, len, op->u.curve.off[HC_LL], op->u.curve.n[HC_LL], l);
    ls = cv_max(0.0f, CV(HC_LS, l, 1.0f));
    if (lin) l = cv_log_lin(l);
    s = s / cv_max(0.01f, ls * hs);
    s = cv_max(0.0f, cv_rev(d, len, op->u.curve.off[HC_SS], op->u.curve.n[HC_SS], s));
    px[0] = h;
    px[1] = s;
    px[2] = l;
}
#undef CV

void toc_curve_apply_pixel(const toc_op *op, float *__counted_by(ch) px, int ch) {
    size_t cnt = toc_sc_lut1d_count(&op->lut1d);
    const float *_Nullable d = toc_sc_lut1d_data(&op->lut1d, cnt);
    int len = op->lut1d.length, c;
    if (!d || ch < 3 || (size_t)len != cnt) return;
    if (op->u.curve.mode != TOC_CURVE_RGB) {
        if (op->u.curve.rev[0]) hue_rev(op, d, len, px);
        else hue_fwd(op, d, len, px);
        return;
    }
    for (c = 0; c < 3; ++c) {
        int o = op->u.curve.off[c], n = op->u.curve.n[c];
        px[c] = op->u.curve.rev[c] ? cv_rev(d, len, o, n, px[c])
                                   : cv_fwd(d, len, o, n, px[c], px[c]);
    }
}

/* ---- building an op ------------------------------------------------------ */
typedef struct cv_op {
    float d[CV_FLOATS];
    int len, off[8], n[8], rev[3], full;
} cv_op;

static void cv_reset(cv_op *b) {
    int i;
    b->len = b->full = 0;
    for (i = 0; i < 8; ++i) b->off[i] = b->n[i] = 0;
    for (i = 0; i < 3; ++i) b->rev[i] = 0;
}
static void cv_put(cv_op *b, float v) {
    if (b->len >= CV_FLOATS) { b->full = 1; return; }
    b->d[b->len] = v;
    ++b->len;
}
/* Add a segment to curve c, the one being built. */
static void cv_add(cv_op *b, int c, float x, float qa, float qb, float qc) {
    if (b->n[c] == 0) b->off[c] = b->len;
    cv_put(b, x); cv_put(b, qa); cv_put(b, qb); cv_put(b, qc);
    ++b->n[c];
}
/* The segment from (x0,y0) to x1 along which the slope goes from m0 to m1. */
static void cv_ramp(cv_op *b, int c, float x0, float x1, float y0, float m0, float m1) {
    cv_add(b, c, x0, 0.5f * (m1 - m0) / (x1 - x0), m0, y0);
}
static toc_result cv_push(toc_op_list *list, const cv_op *b, int mode, int invert) {
    toc_allocator av = list->alloc; /* the array is handed to the list */
    size_t cnt = (size_t)b->len;
    float *_Nullable data;
    toc_op *op;
    int i;
    if (b->full) return TOC_ERROR_PARSE;
    if (b->len == 0) return TOC_SUCCESS; /* every curve is the identity */
    for (i = 0; i < b->len; ++i)
        if (!(b->d[i] - b->d[i] == 0.0f)) return TOC_ERROR_PARSE;
    data = toc_sc_alloc_f32(&av, cnt);
    if (!data) return TOC_ERROR_OUT_OF_MEMORY;
    for (i = 0; i < b->len; ++i) data[i] = b->d[i];
    if (!toc_op_list_own(list, data)) {
        toc_sc_free_floats(&list->alloc, data);
        return TOC_ERROR_OUT_OF_MEMORY;
    }
    op = toc_op_list_push(list, TOC_OP_CURVE);
    if (!op) return TOC_ERROR_OUT_OF_MEMORY;
    op->lut1d.length = b->len;
    op->lut1d.channels = 1;
    op->lut1d.domain_min = 0.0f;
    op->lut1d.domain_max = 1.0f;
    op->lut1d.interp = TOC_INTERP_LINEAR;
    toc_sc_lut1d_set_data(&op->lut1d, data);
    for (i = 0; i < 8; ++i) {
        op->u.curve.off[i] = b->off[i];
        op->u.curve.n[i] = b->n[i];
    }
    for (i = 0; i < 3; ++i) op->u.curve.rev[i] = b->rev[i] != (invert != 0);
    op->u.curve.mode = mode;
    return TOC_SUCCESS;
}

static toc_result push_lin_log(toc_op_list *list, int invert) {
    toc_op *op = toc_op_list_push(list, TOC_OP_LOG_CAMERA);
    int i;
    if (!op) return TOC_ERROR_OUT_OF_MEMORY;
    op->u.logcam.base = 2.0f;
    for (i = 0; i < 3; ++i) {
        op->u.logcam.log_slope[i] = 1.0f;
        op->u.logcam.log_offset[i] = 0.0f;
        op->u.logcam.lin_slope[i] = 1.0f / LL_GRAY;
        op->u.logcam.lin_offset[i] = -LL_SHIFT / LL_GRAY;
        op->u.logcam.lin_break[i] = LL_BREAK;
        op->u.logcam.linear_slope[i] = LL_SLOPE;
        op->u.logcam.linear_offset[i] = -7.0f;
    }
    op->u.logcam.inverse = invert;
    return TOC_SUCCESS;
}

/* 0 log (the default), 1 linear, 2 video, -1 none of them */
static int grading_style(const toc_node *node) {
    const char *s = toc_node_scalar(toc_node_map_get(node, "style"));
    if (!s || toc_style_is(s, "log")) return 0;
    return toc_style_is(s, "linear") ? 1 : toc_style_is(s, "video") ? 2 : -1;
}

/* ---- GradingTone --------------------------------------------------------- */
/* red, green, blue, master, start (or center), width (or pivot) */
typedef toc_tone_ctl tone_ctl;
enum { TN_BLACKS, TN_SHADOWS, TN_MIDTONES, TN_HIGHLIGHTS, TN_WHITES };
static const float TONE_DEF[3][5][2] = {
    {{0.4f, 0.4f}, {0.5f, 0.0f}, {0.4f, 0.6f}, {0.3f, 1.0f}, {0.4f, 0.5f}},
    {{0.0f, 4.0f}, {2.0f, -7.0f}, {0.0f, 8.0f}, {-2.0f, 9.0f}, {0.0f, 8.0f}},
    {{0.4f, 0.4f}, {0.6f, 0.0f}, {0.4f, 0.7f}, {0.2f, 1.0f}, {0.5f, 0.5f}}};

static int read_tone(const toc_node *node, const char *__null_terminated key, int which,
                     int style, tone_ctl *t) {
    const toc_node *_Nullable m = toc_node_map_get(node, key);
    int i, hs = which == TN_SHADOWS || which == TN_HIGHLIGHTS;
    for (i = 0; i < 4; ++i) t->v[i] = 1.0f;
    t->v[4] = TONE_DEF[style][which][0];
    t->v[5] = TONE_DEF[style][which][1];
    if (!m || toc_is_null_node(m)) return 1;
    if (m->kind != TOC_NODE_MAP) return 0;
    if (toc_read_vec(m, "rgb", t->v, 3) != 3 || !toc_read_scalar(m, "master", &t->v[3]) ||
        !toc_read_scalar(m, which == TN_MIDTONES ? "center" : "start", &t->v[4]) ||
        !toc_read_scalar(m, hs ? "pivot" : "width", &t->v[5]))
        return 0;
    return toc_tone_ctl_valid(which, t);
}

void toc_tone_defaults(int style, toc_tone_ctl *__counted_by(5) t) {
    int i, w;
    for (w = 0; w < 5; ++w) {
        for (i = 0; i < 4; ++i) t[w].v[i] = 1.0f;
        t[w].v[4] = TONE_DEF[style][w][0];
        t[w].v[5] = TONE_DEF[style][w][1];
    }
}

int toc_tone_ctl_valid(int which, const toc_tone_ctl *t) {
    int hs = which == TN_SHADOWS || which == TN_HIGHLIGHTS, i;
    float lo = hs ? 0.199999f : 0.099999f, hi = hs ? 1.800001f : 1.900001f;
    for (i = 0; i < 4; ++i)
        if (!(t->v[i] >= lo && t->v[i] <= hi)) return 0;
    if (which == TN_SHADOWS) return t->v[4] >= t->v[5] + 0.009999f;
    if (which == TN_HIGHLIGHTS) return t->v[4] <= t->v[5] - 0.009999f;
    return t->v[5] >= 0.009999f;
}

static void tone_mids(cv_op *b, int c, float adj, const tone_ctl *t, float bottom,
                      float top) {
    float width, center, x1, x2, x3, x4, m1, m2, m3, m4, y1, y2, y3, y4, area;
    if (adj == 1.0f) return;
    width = cv_clamp(t->v[5], 0.01f, (top - bottom) * 0.95f);
    center = cv_clamp(t->v[4], bottom + width * 0.51f, top - width * 0.51f);
    x1 = center - width * 0.5f;
    x4 = x1 + width;
    x2 = x1 + (x4 - x1) * 0.25f;
    x3 = x1 + (x4 - x1) * 0.75f;
    adj = (adj - 1.0f) * 0.9f;
    m1 = 1.0f + adj * 0.4f;
    m2 = 1.0f + adj;
    m3 = 1.0f - adj;
    m4 = 1.0f - adj * 0.4f;
    /* the slope nearer the far end is set so that the curve ends where it began */
    if (center <= (top + bottom) * 0.5f) {
        area = (x1 - bottom) * (m1 - 1.0f) * 0.5f +
               (x2 - x1) * ((m1 - 1.0f) + (m2 - m1) * 0.5f) +
               (center - x2) * (m2 - 1.0f) * 0.5f;
        m4 = (-0.5f * (top - x4) + (x4 - x3) * (0.5f * m3 - 1.0f) +
              (x3 - center) * (m3 - 1.0f) * 0.5f + area) / (-0.5f * (top - x3));
    } else {
        area = (top - x4) * (m4 - 1.0f) * 0.5f +
               (x4 - x3) * ((m4 - 1.0f) + (m3 - m4) * 0.5f) +
               (x3 - center) * (m3 - 1.0f) * 0.5f;
        m1 = (-0.5f * (x1 - bottom) + (x2 - x1) * (0.5f * m2 - 1.0f) +
              (center - x2) * (m2 - 1.0f) * 0.5f + area) / (-0.5f * (x2 - bottom));
    }
    y1 = bottom + (1.0f + m1) * (x1 - bottom) * 0.5f;
    y2 = y1 + (m1 + m2) * (x2 - x1) * 0.5f;
    y3 = y2 + (m2 + m3) * (x3 - x2) * 0.5f;
    y4 = y3 + (m3 + m4) * (x4 - x3) * 0.5f;
    cv_ramp(b, c, bottom, x1, bottom, 1.0f, m1);
    cv_ramp(b, c, x1, x2, y1, m1, m2);
    cv_ramp(b, c, x2, x3, y2, m2, m3);
    cv_ramp(b, c, x3, x4, y3, m3, m4);
    cv_ramp(b, c, x4, top, y4, m4, 1.0f);
    cv_put(b, top);
}

/* Highlights or shadows: bend between `lo` and `hi`, keeping both, to the slope `val`
 * at the outer end. A value above one is the inverse of its mirror image. */
static void tone_bend(cv_op *b, int c, float val, float lo, float hi, int shadow) {
    float x1 = lo + (hi - lo) * 0.5f, w = x1 - lo, v = hi - x1, m0 = 1.0f, m2 = 1.0f, y1;
    if (!shadow) val = 2.0f - val;
    if (val == 1.0f) return;
    b->rev[c] = val > 1.0f;
    val = cv_max(0.01f, val > 1.0f ? 2.0f - val : val);
    if (shadow) m0 = val; else m2 = val;
    y1 = (0.5f / (hi - lo)) *
         ((2.0f * lo + m0 * w) * v + (2.0f * hi - m2 * v) * w);
    cv_add(b, c, lo, (y1 - lo - m0 * w) / (w * w), m0, lo);
    cv_add(b, c, x1, (y1 - hi + m2 * v) / (v * v), (2.0f * hi - 2.0f * y1 - m2 * v) / v, y1);
    cv_put(b, hi);
}

/* Whites or blacks: change the slope to `val` over the range start..start+width, or
 * start-width..start. A steeper slope is a shallower one inverted, with the range
 * scaled by `gain` to stay put; for whites it then grows as a quadratic, which is
 * the second part. */
static void tone_end(cv_op *b, int c, float val, float start, float width, int black,
                     int part) {
    float test = black ? 2.0f - val : val, m, gain, w, a;
    if (test == 1.0f || (part == 1 && (black || test < 1.0f))) return;
    m = cv_max(0.01f, test < 1.0f ? test : 2.0f - test);
    gain = test < 1.0f ? 1.0f : (1.0f + m) * 0.5f;
    w = width / gain;
    if (part == 1) {
        float md = 1.0f / (1.0f + 0.99f * (m - 1.0f));
        float end = start + w;
        a = 0.5f * (1.0f / m - md) / (0.01f * width);
        cv_add(b, c, end, a * m * m, 1.0f, end);
        cv_put(b, end + 1.0e6f);
        return;
    }
    b->rev[c] = test > 1.0f;
    a = 0.5f * gain / width;
    if (black) cv_add(b, c, start - w, a * (1.0f - m), m, start - (1.0f + m) * w * 0.5f);
    else cv_add(b, c, start, a * (m - 1.0f), 1.0f, start);
    cv_put(b, black ? start : start + w);
}

static void tone_contrast(cv_op *b, float con, float top, float bottom, float pivot) {
    float x0, x1, x2, x3, y0, y3, m, w, center;
    if (con == 1.0f) return;
    con = con > 1.0f ? 1.0f / (1.8125f - 0.8125f * cv_min(con, 1.99f))
                     : 0.28125f + 0.71875f * cv_max(con, 0.01f);
    /* below the pivot, then above it: the slope returns to m at the ends */
    y3 = pivot - (pivot - bottom) * 0.25f;
    x3 = pivot - (pivot - y3) / con;
    m = 1.0f / con;
    w = (x3 - bottom) * 0.3f;
    center = (y3 - bottom - con * x3 + m * bottom) / (m - con);
    x1 = 2.0f * center - x3;
    if (x3 - x1 < w) {
        x1 = x3 - w;
        center = (x3 + x1) * 0.5f;
        m = (y3 - bottom - con * x3 + center * con) / (center - bottom);
    }
    cv_ramp(b, 0, x1, x3, y3 - (m + con) * (x3 - x1) * 0.5f, m, con);

    y0 = pivot + (top - pivot) * 0.25f;
    x0 = pivot + (y0 - pivot) / con;
    cv_add(b, 0, x3, 0.0f, con, y3);
    m = 1.0f / con;
    w = (top - x0) * 0.3f;
    center = (top - y0 - m * top + con * x0) / (con - m);
    x2 = 2.0f * center - x0;
    if (x2 - x0 < w) {
        x2 = x0 + w;
        center = (x2 + x0) * 0.5f;
        m = (top - y0 + con * x0 - center * con) / (top - center);
    }
    cv_ramp(b, 0, x0, x2, y0, con, m);
    cv_put(b, x2);
}

/* Where highlights or shadows move x to: the whites and blacks follow them. */
static float tone_moved(cv_op *b, float val, const tone_ctl *t, int shadow, float x) {
    cv_reset(b);
    tone_bend(b, 0, val, shadow ? t->v[5] : t->v[4], shadow ? t->v[4] : t->v[5], shadow);
    return b->rev[0] ? cv_rev(b->d, CV_FLOATS, b->off[0], b->n[0], x)
                     : cv_fwd(b->d, CV_FLOATS, b->off[0], b->n[0], x, x);
}

toc_result toc_lower_grading_tone(toc_op_list *list, const toc_node *node, int invert) {
    int style = grading_style(node), i;
    toc_tone_ctl t[5];
    float con = 1.0f;
    static const char *__null_terminated const key[5] = {
        "blacks", "shadows", "midtones", "highlights", "whites"};
    if (style < 0) return TOC_ERROR_UNSUPPORTED;
    toc_read_scalar(node, "s_contrast", &con);
    for (i = 0; i < 5; ++i)
        if (!read_tone(node, key[i], i, style, &t[i])) return TOC_ERROR_PARSE;
    return toc_lower_grading_tone_values(list, style, invert, t, con);
}

toc_result toc_lower_grading_tone_values(toc_op_list *list, int style, int invert,
                                         const toc_tone_ctl *__counted_by(5) t, float con) {
    toc_tone_ctl bl = t[0], sh = t[1], mid = t[2], hl = t[3], wh = t[4];
    int i, step, any = 0;
    float top, top_sc, bottom, pivot, ws, ww, bs, bw;
    cv_op b;
    toc_result rc = TOC_SUCCESS;
    if (!(con >= 0.009999f && con <= 1.990001f)) return TOC_ERROR_PARSE;
    for (i = 0; i < 5; ++i)
        if (!toc_tone_ctl_valid(i, &t[i])) return TOC_ERROR_PARSE;
    for (i = 0; i < 4; ++i)
        if (bl.v[i] != 1.0f || sh.v[i] != 1.0f || mid.v[i] != 1.0f ||
            hl.v[i] != 1.0f || wh.v[i] != 1.0f)
            any = 1;
    if (!any && con == 1.0f) return TOC_SUCCESS;
    top = style == 1 ? 7.5f : 1.0f;
    top_sc = style == 1 ? 6.5f : 1.0f;
    bottom = style == 1 ? -5.5f : 0.0f;
    pivot = style == 1 ? 0.0f : 0.4f;
    ws = tone_moved(&b, hl.v[3], &hl, 0, wh.v[4]);
    ww = tone_moved(&b, hl.v[3], &hl, 0, wh.v[4] + wh.v[5]) - ws;
    bs = tone_moved(&b, sh.v[3], &sh, 1, bl.v[4]);
    bw = bs - tone_moved(&b, sh.v[3], &sh, 1, bl.v[4] - bl.v[5]);

    if (style == 1) rc = push_lin_log(list, 0);
    /* Midtones, highlights, whites (two parts), shadows and blacks, each for the
     * three channels and then for the master, and the contrast. */
    for (step = 0; TOC_OK(rc) && step < 13; ++step) {
        static const int what[13] = {0, 0, 1, 1, 2, 3, 2, 3, 4, 4, 5, 5, 6};
        static const int is_master[13] = {0, 1, 0, 1, 0, 0, 1, 1, 0, 1, 0, 1, 1};
        int s = invert ? 12 - step : step, c, master = is_master[s];
        cv_reset(&b);
        for (c = 0; c < (master ? 1 : 3); ++c) {
            int k = master ? 3 : c;
            switch (what[s]) {
                case 0:
                    tone_mids(&b, c, cv_clamp(mid.v[k], 0.01f, 1.99f), &mid, bottom, top);
                    break;
                case 1: tone_bend(&b, c, hl.v[k], hl.v[4], hl.v[5], 0); break;
                case 2: tone_end(&b, c, wh.v[k], ws, ww, 0, 0); break;
                case 3: tone_end(&b, c, wh.v[k], ws, ww, 0, 1); break;
                case 4: tone_bend(&b, c, sh.v[k], sh.v[5], sh.v[4], 1); break;
                case 5: tone_end(&b, c, bl.v[k], bs, bw, 1, 0); break;
                default: tone_contrast(&b, con, top_sc, bottom, pivot); break;
            }
        }
        for (c = 1; master && c < 3; ++c) {
            b.off[c] = b.off[0]; b.n[c] = b.n[0]; b.rev[c] = b.rev[0];
        }
        rc = cv_push(list, &b, TOC_CURVE_RGB, invert);
    }
    if (TOC_OK(rc) && style == 1) rc = push_lin_log(list, 1);
    if (TOC_OK(rc)) rc = toc_push_clamp(list, 0, 0.0f, 1, 65504.0f);
    return rc;


}

/* ---- the splines of GradingRGBCurve and GradingHueCurve ------------------ */
typedef struct cv_points {
    int n;
    float x[CV_POINTS], y[CV_POINTS], s[CV_POINTS];
} cv_points;
/* SP_RGB and the diagonal ones rise; the others are gains about one, or for SP_SHIFT
 * a shift about zero. The three hue ones wrap from one to zero. */
enum { SP_RGB, SP_DIAGONAL, SP_HUE_HUE, SP_GAIN, SP_HUE_GAIN, SP_SHIFT };

/* Validate and fill `p` from control-point pairs and optional slopes.
 * p->n = 0 stands for the identity; *has_slopes tells whether slopes were given.
 * Shared by the YAML transform and the CLF GradingRGBCurve / GradingHueCurve nodes. */
static int read_points_values(const float *__counted_by(2 * CV_KNOTS + 1) cpts, int nc,
                              const float *__counted_by(CV_KNOTS + 1) sl, int ns,
                              int kind, cv_points *p, int *has_slopes) {
    int periodic = kind == SP_HUE_HUE || kind == SP_HUE_GAIN || kind == SP_SHIFT;
    int rises = kind <= SP_HUE_HUE, i, n, identity = 1;
    float last;
    p->n = 0;
    *has_slopes = 0;
    if (nc == 0) return ns == 0;
    if (nc < 4 || nc > 2 * CV_KNOTS || (nc & 1) != 0) return 0;
    n = nc / 2;
    for (i = 0; i < n; ++i) {
        p->x[i] = cpts[2 * i];
        p->y[i] = cpts[2 * i + 1];
        p->s[i] = 0.0f;
        if (p->y[i] != (rises ? p->x[i] : kind == SP_SHIFT ? 0.0f : 1.0f)) identity = 0;
    }
    if (ns) {
        if (ns != n) return 0;
        for (i = 0; i < n; ++i) {
            p->s[i] = sl[i];
            if (sl[i] != 0.0f) *has_slopes = 1;
        }
    }
    for (i = 1; i < n; ++i) if (!(p->x[i] >= p->x[i - 1])) return 0;
    if (kind == SP_HUE_HUE && !(p->x[0] >= 0.0f && p->x[n - 1] <= 1.0f)) return 0;
    if (rises) {
        last = kind == SP_HUE_HUE ? p->y[n - 1] - 1.0f : p->y[0];
        for (i = 0; i < n; ++i) {
            if (!(p->y[i] >= last)) return 0;
            last = p->y[i];
        }
    }
    if (periodic && n == 2 && cv_abs(1.0f - (p->x[1] - p->x[0])) < 1.0e-3f) return 0;
    if (!identity || *has_slopes) p->n = n;
    return 1;
}

static float secant(const cv_points *p, int i) {
    return (p->y[i + 1] - p->y[i]) / (p->x[i + 1] - p->x[i]);
}
/* Means of the slopes either side of each inner point, weighted by length, where
 * straight runs count as one piece. */
static void mean_slopes(cv_points *p) {
    float len[CV_POINTS];
    int n = p->n, i = 0, j, k;
    for (k = 0; k < n - 1; ++k) {
        float dx = p->x[k + 1] - p->x[k], dy = p->y[k + 1] - p->y[k];
        len[k] = toc_sqrtf(dx * dx + dy * dy);
    }
    for (;;) {
        float sum = len[i];
        j = i;
        while (j < n - 2 && cv_abs(secant(p, j + 1) - secant(p, j)) < 1.0e-6f) {
            sum = sum + len[j + 1];
            ++j;
        }
        for (k = i; k <= j; ++k) len[k] = sum;
        if (j >= n - 3) break;
        i = j + 1;
    }
    for (k = 1; k < n - 1; ++k)
        p->s[k] = (len[k] * secant(p, k) + len[k - 1] * secant(p, k - 1)) /
                  (len[k] + len[k - 1]);
    p->s[n - 1] = cv_max(0.01f, 0.5f * (3.0f * secant(p, n - 2) - p->s[n - 2]));
    p->s[0] = cv_max(0.01f, 0.5f * (3.0f * secant(p, 0) - p->s[1]));
}
/* The slopes of a hue curve; `flat` takes harmonic means, zero at extrema. */
static void hue_slopes(cv_points *p, int periodic, int flat) {
    int n = p->n, i;
    if (n == 2) {
        p->s[0] = p->s[1] = secant(p, 0);
        return;
    }
    if (flat) {
        for (i = 1; i < n - 1; ++i) {
            float a = secant(p, i), b = secant(p, i - 1), den = a + b;
            if (cv_abs(den) < 1.0e-3f) den = den < 0.0f ? -1.0e-3f : 1.0e-3f;
            p->s[i] = a * b <= 0.0f ? 0.0f : 2.0f * a * b / den;
        }
        p->s[n - 1] = 0.5f * (3.0f * secant(p, n - 2) - p->s[n - 2]);
        p->s[0] = 0.5f * (3.0f * secant(p, 0) - p->s[1]);
    } else {
        mean_slopes(p);
    }
    for (i = 0; i < n - 1; ++i) { /* keep the shape */
        float k = cv_abs(p->s[i]) > cv_abs(p->s[i + 1]) ? 0.8f : 0.2f;
        float m = p->s[i] + k * (p->s[i + 1] - p->s[i]);
        float f = m != 0.0f ? 1.5f * secant(p, i) / m : 1.0f;
        if (f < 1.0f) {
            p->s[i] = f * p->s[i];
            p->s[i + 1] = f * p->s[i + 1];
        }
    }
    if (periodic) {
        p->s[0] = p->s[n - 2];
        p->s[n - 1] = p->s[1];
    }
}

/* The knot between points i and i + 1 of an RGB curve. */
static float rgb_knot(const cv_points *p, int i) {
    float x0 = p->x[i], x1 = p->x[i + 1], dx = x1 - x0, sec = secant(p, i);
    float a = p->s[i] - sec, b = p->s[i + 1] - sec;
    if (a * b >= 0.0f) return (x0 + x1) * 0.5f;
    if (cv_abs(a) > cv_abs(b)) return x1 + a * dx / (p->s[i + 1] - p->s[i]);
    return x0 + b * dx / (p->s[i + 1] - p->s[i]);
}
static float mixf(float a, float b, float t) { return a + t * (b - a); }
/* The same for a hue curve. */
static float hue_knot(const cv_points *p, int i) {
    float x0 = p->x[i], dx = p->x[i + 1] - x0, sec = secant(p, i);
    float m0 = p->s[i], m1 = p->s[i + 1], mid = x0 + 0.5f * dx;
    float top = x0 + dx * 0.2f, bot = p->x[i + 1] - dx * 0.2f, mn, mx, al, hi, lo;
    if (sec < 0.0f) { m0 = -m0; m1 = -m1; sec = -sec; }
    mn = m0; mx = m1;
    if (m0 > m1) {
        float t = top;
        mx = m0; mn = m1; top = bot; bot = t;
    }
    al = cv_clamp(((mx - mn) / cv_max(0.01f, mx) - 0.05f) / 0.7f, 0.0f, 1.0f);
    top = mixf(mid, top, al);
    bot = mixf(mid, bot, al);
    hi = mn + 0.9f * (mx - mn);
    lo = mn + 0.1f * (mx - mn);
    if (sec >= mx * 4.0f) return mid;
    if (sec > mx * 1.1f) return mixf(top, mid, (sec - mx * 1.1f) / (mx * 4.0f - mx * 1.1f));
    if (sec >= hi) return top;
    if (sec > lo && hi != lo) return mixf(bot, top, (sec - lo) / (hi - lo));
    return bot;
}

/* Is one quadratic enough between points i and i + 1? */
static int one_piece(const cv_points *p, int i, int hue) {
    float e = cv_abs(p->s[i] + p->s[i + 1] - 2.0f * secant(p, i));
    return hue ? e <= 1.0e-5f : e < 1.0e-6f;
}
static void fit(cv_op *b, int c, const cv_points *p, int hue) {
    int i;
    for (i = 0; i < p->n - 1; ++i) {
        float x0 = p->x[i], x1 = p->x[i + 1], y0 = p->y[i], s0 = p->s[i], s1 = p->s[i + 1];
        float k, m;
        if (one_piece(p, i, hue)) {
            cv_ramp(b, c, x0, x1, y0, s0, s1);
            continue;
        }
        k = hue ? hue_knot(p, i) : rgb_knot(p, i);
        m = (2.0f * secant(p, i) - s1) + (s1 - s0) * (k - x0) / (x1 - x0);
        if (k > x0) cv_ramp(b, c, x0, k, y0, s0, m);
        if (k < x1) cv_ramp(b, c, k, x1, y0 + (s0 + m) * (k - x0) * 0.5f, m, s1);
        if (!(k > x0) && !(k < x1)) cv_put(b, k); /* NaN, which cv_push refuses */
    }
    cv_put(b, p->x[p->n - 1]);
}
/* Lower the slopes of an RGB curve where it would fall between two points. */
static void keep_rising(cv_points *p) {
    int i;
    /* slopes changed for one stretch count for the next, but its knot is the old one */
    float knot = rgb_knot(p, 0);
    int split = !one_piece(p, 0, 0);
    for (i = 0; i < p->n - 1; ++i) {
        float x0 = p->x[i], dx = p->x[i + 1] - x0, sec = secant(p, i);
        float a = (split ? knot : p->x[i + 1]) - x0, b = dx - a, mean, aim, f;
        if (i + 2 < p->n) {
            knot = rgb_knot(p, i + 1);
            split = !one_piece(p, i + 1, 0);
        }
        mean = (a * p->s[i] + b * p->s[i + 1]) / dx;
        if (!(2.0f * sec - mean < 0.0f)) continue;
        aim = cv_min(0.005f * (p->s[i] + p->s[i + 1]), sec);
        f = (2.0f * sec - aim) / mean;
        p->s[i] = p->s[i] * f;
        p->s[i + 1] = p->s[i + 1] * f;
    }
}
/* Wrap the points of a periodic curve into [0,1), sort them, and spread out those
 * that are too close. */
static void hue_points(cv_points *p, int periodic, int rises) {
    int n = p->n, i, j;
    float gap;
    for (i = 0; periodic && i < n; ++i) {
        float d = p->x[i] < 0.0f ? 1.0f : p->x[i] >= 1.0f ? -1.0f : 0.0f;
        p->x[i] = p->x[i] + d;
        if (rises) p->y[i] = p->y[i] + d;
    }
    for (i = 0; i < n; ++i) {
        int k = i;
        float t;
        for (j = i + 1; j < n; ++j) if (p->x[j] < p->x[k]) k = j;
        t = p->x[i]; p->x[i] = p->x[k]; p->x[k] = t;
        t = p->y[i]; p->y[i] = p->y[k]; p->y[k] = t;
    }
    gap = (p->x[n - 1] - p->x[0]) * 2.0e-3f;
    for (i = 1; i < n; ++i)
        if (p->x[i] - p->x[i - 1] < gap) p->x[i] = p->x[i - 1] + gap;
    gap = (p->y[n - 1] - p->y[0]) * 2.0e-3f;
    for (i = 1; rises && i < n; ++i)
        if (p->y[i] - p->y[i - 1] < gap) p->y[i] = p->y[i - 1] + gap;
    if (!periodic) return;
    for (i = n; i > 0; --i) {
        p->x[i] = p->x[i - 1]; p->y[i] = p->y[i - 1]; p->s[i] = p->s[i - 1];
    }
    p->x[0] = p->x[n] - 1.0f;
    p->y[0] = p->y[n] - (rises ? 1.0f : 0.0f);
    p->x[n + 1] = p->x[1] + 1.0f;
    p->y[n + 1] = p->y[1] + (rises ? 1.0f : 0.0f);
    p->s[0] = p->s[n + 1] = p->s[n]; /* both the last, as in OpenColorIO */
    p->n = n + 2;
}

static toc_result push_hsy(toc_op_list *list, int style, int inverse);

/* Add one curve to `b` from explicit values. */
static int add_spline_values(cv_op *b, int c, toc_curve_input in, int kind) {
    int slopes = 0, i;
    cv_points p;
    if (!read_points_values(in.pts, in.npts, in.slopes, in.nslopes, kind, &p, &slopes))
        return 0;
    if (p.n == 0) return 1;
    if (kind != SP_RGB) hue_points(&p,
        kind == SP_HUE_HUE || kind == SP_HUE_GAIN || kind == SP_SHIFT, kind <= SP_HUE_HUE);
    for (i = 0; i < p.n - 1; ++i) if (!(p.x[i + 1] > p.x[i])) return 0;
    if (kind != SP_RGB) {
        if (!slopes) hue_slopes(&p,
            kind == SP_HUE_HUE || kind == SP_HUE_GAIN || kind == SP_SHIFT,
            kind != SP_DIAGONAL);
    } else {
        if (!slopes) {
            if (p.n == 2) p.s[0] = p.s[1] = secant(&p, 0);
            else mean_slopes(&p);
        }
        keep_rising(&p);
    }
    fit(b, c, &p, kind != SP_RGB);
    return !b->full;
}

/* Shared lowering of the YAML and CLF GradingRGBCurve / GradingHueCurve paths. */
toc_result toc_lower_grading_rgb_values(toc_op_list *list, int style, int bypass_l2l,
                                        const toc_curve_input *__counted_by(4) c,
                                        int invert) {
    cv_op b, m;
    toc_result rc = TOC_SUCCESS;
    int log, i;
    if (style < 0) return TOC_ERROR_UNSUPPORTED;
    log = style == 1 && !bypass_l2l;
    cv_reset(&b);
    cv_reset(&m);
    for (i = 0; i < 3; ++i)
        if (!add_spline_values(&b, i, c[i], SP_RGB)) return TOC_ERROR_PARSE;
    if (!add_spline_values(&m, 0, c[3], SP_RGB)) return TOC_ERROR_PARSE;
    if (b.len + m.len > CV_FLOATS) return TOC_ERROR_PARSE;
    for (i = 1; i < 3; ++i) { m.off[i] = m.off[0]; m.n[i] = m.n[0]; }
    if (b.len + m.len == 0) return TOC_SUCCESS;
    if (log) rc = push_lin_log(list, 0);
    if (TOC_OK(rc) && invert) rc = cv_push(list, &m, TOC_CURVE_RGB, invert);
    if (TOC_OK(rc)) rc = cv_push(list, &b, TOC_CURVE_RGB, invert);
    if (TOC_OK(rc) && !invert) rc = cv_push(list, &m, TOC_CURVE_RGB, invert);
    if (TOC_OK(rc) && log) rc = push_lin_log(list, 1);
    return rc;
}

toc_result toc_lower_grading_hue_values(toc_op_list *list, int style, int no_hsy,
                                        const toc_curve_input *__counted_by(8) c,
                                        int invert) {
    static const int kind[8] = {SP_HUE_HUE, SP_HUE_GAIN, SP_HUE_GAIN, SP_GAIN,
                                SP_DIAGONAL, SP_DIAGONAL, SP_GAIN, SP_SHIFT};
    cv_op b;
    toc_result rc = TOC_SUCCESS;
    int i;
    if (style < 0) return TOC_ERROR_UNSUPPORTED;
    cv_reset(&b);
    for (i = 0; i < 8; ++i)
        if (!add_spline_values(&b, i, c[i], kind[i])) return TOC_ERROR_PARSE;
    if (b.len == 0) return TOC_SUCCESS;
    if (!no_hsy) rc = push_hsy(list, style, 0);
    if (TOC_OK(rc))
        rc = cv_push(list, &b, style == 1 ? TOC_CURVE_HUE_LIN : TOC_CURVE_HUE, invert);
    if (TOC_OK(rc) && !no_hsy) rc = push_hsy(list, style, 1);
    return rc;
}

toc_result toc_lower_grading_rgb(toc_op_list *list, const toc_node *node, int invert) {
    static const char *__null_terminated const key[4] = {"red", "green", "blue", "master"};
    const char *by = toc_node_scalar(toc_node_map_get(node, "lintolog_bypass"));
    toc_curve_input c[4];
    int style = grading_style(node), i;
    if (style < 0) return TOC_ERROR_UNSUPPORTED;
    for (i = 0; i < 4; ++i) {
        const toc_node *_Nullable m = toc_node_map_get(node, key[i]);
        c[i].npts = 0;
        c[i].nslopes = 0;
        if (m && !toc_is_null_node(m)) {
            if (m->kind != TOC_NODE_MAP) return TOC_ERROR_PARSE;
            c[i].npts = toc_read_vec(m, "control_points", c[i].pts, 2 * CV_KNOTS + 1);
            c[i].nslopes = toc_read_vec(m, "slopes", c[i].slopes, CV_KNOTS + 1);
            if (c[i].npts < 0 || c[i].npts > 2 * CV_KNOTS + 1 ||
                c[i].nslopes < 0 || c[i].nslopes > CV_KNOTS + 1) return TOC_ERROR_PARSE;
        }
    }
    return toc_lower_grading_rgb_values(list, style,
        by && toc_style_is(by, "true"), c, invert);
}

static toc_result push_hsy(toc_op_list *list, int style, int inverse) {
    toc_op *op = toc_op_list_push(list, TOC_OP_FIXEDFUNC);
    int i;
    if (!op) return TOC_ERROR_OUT_OF_MEMORY;
    op->u.fixedfunc.style = (style == 1 ? TOC_FF_RGB_TO_HSY_LIN : style == 2
                                ? TOC_FF_RGB_TO_HSY_VID : TOC_FF_RGB_TO_HSY_LOG) + inverse;
    for (i = 0; i < 14; ++i) op->u.fixedfunc.params[i] = 0.0f;
    op->u.fixedfunc.nparams = 0;
    return TOC_SUCCESS;
}

toc_result toc_lower_grading_hue(toc_op_list *list, const toc_node *node, int invert) {
    static const char *__null_terminated const key[8] = {
        "hue_hue", "hue_sat", "hue_lum", "lum_sat", "sat_sat", "lum_lum", "sat_lum", "hue_fx"};
    const char *hsy = toc_node_scalar(toc_node_map_get(node, "hsy_transform"));
    toc_curve_input c[8];
    int style = grading_style(node), i;
    if (style < 0) return TOC_ERROR_UNSUPPORTED;
    if (hsy && !toc_style_is(hsy, "none")) return TOC_ERROR_PARSE;
    for (i = 0; i < 8; ++i) {
        const toc_node *_Nullable m = toc_node_map_get(node, key[i]);
        c[i].npts = 0;
        c[i].nslopes = 0;
        if (m && !toc_is_null_node(m)) {
            if (m->kind != TOC_NODE_MAP) return TOC_ERROR_PARSE;
            c[i].npts = toc_read_vec(m, "control_points", c[i].pts, 2 * CV_KNOTS + 1);
            c[i].nslopes = toc_read_vec(m, "slopes", c[i].slopes, CV_KNOTS + 1);
            if (c[i].npts < 0 || c[i].npts > 2 * CV_KNOTS + 1 ||
                c[i].nslopes < 0 || c[i].nslopes > CV_KNOTS + 1) return TOC_ERROR_PARSE;
        }
    }
    return toc_lower_grading_hue_values(list, style, hsy != NULL, c, invert);
}
