/*
 * tocio - processor: config + endpoints -> flat op list. Composes a colorspace
 * conversion through the reference space, flattens GroupTransform, resolves
 * FileTransform via the file-reader hook, expands BuiltinTransform, and inverts
 * ops as required by direction.
 *
 * Reimplemented from OpenColorIO (BSD-3-Clause).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_processor.h"
#include "toc_config.h"
#include "toc_grading.h"
#include "toc_processor_trust.h"

/* ---- audited adapters over legacy (toc_internal.h) functions -------------
 * The legacy prototypes carry no ownership contract. None of these frees or
 * keeps its arguments; every pointer returned borrows from the first
 * argument (the YAML node tree / config arena, or the op list), and strings
 * from the node tree are NUL-terminated. */
static const toc_node *_Nullable pl_map_get(const toc_node *_Nullable n,
                                                     const char *__null_terminated key) {
        return toc_node_map_get(n, key);
}
static const char *_Nullable __null_terminated
pl_scalar(const toc_node *_Nullable n) {
        return toc_node_scalar(n);
}
static toc_op *_Nullable pl_push(toc_op_list *list, toc_op_kind kind) {
        return toc_op_list_push(list, kind);
}
static const char *_Nullable __null_terminated
pl_resolve_role(const toc_config *cfg, const char *_Nullable __null_terminated name) {
        return toc_cfg_resolve_role(cfg, name);
}
static const toc_node *_Nullable
pl_find_colorspace(const toc_config *cfg, const char *_Nullable __null_terminated name) {
        return toc_cfg_find_colorspace(cfg, name);
}
static int pl_is_data(const toc_node *cs) { return toc_cfg_is_data(cs); }
static int pl_in_display_section(const toc_config *cfg,
                                          const char *_Nullable __null_terminated name) {
        return toc_cfg_cs_in_display_section(cfg, name);
}
static const toc_node *_Nullable pl_cs_transform(const toc_node *cs, int want_to_ref,
                                                          int *out_invert) {
        return toc_cfg_cs_transform(cs, want_to_ref, out_invert);
}
static const toc_node *_Nullable
pl_find_view_transform(const toc_config *cfg, const char *__null_terminated name) {
        return toc_cfg_find_view_transform(cfg, name);
}
static const toc_node *_Nullable pl_default_view_transform(const toc_config *cfg) {
        return toc_cfg_default_view_transform(cfg);
}
static void pl_lut3d_apply_pixel(const toc_op *op, float px[4], int ch) {
        toc_lut3d_apply_pixel(op, px, ch);
}
static toc_result pl_builtin_expand(toc_op_list *list,
                                             const char *__null_terminated style, int invert) {
        return toc_builtin_expand(list, style, invert);
}
static toc_result pl_lower_fixedfunc(toc_op_list *list, const toc_node *node,
                                              int invert) {
        return toc_lower_fixedfunc(list, node, invert);
}

/* ---- scalar / vector parameter reads ------------------------------------- */
static int scalar_to_float(const char *_Nullable __null_terminated s, float *out) {
    if (!s) return 0;
    return toc_yaml_special_float(__null_terminated_to_indexable(s), toc_strlen(s), out) ||
           toc_scan_float(__null_terminated_to_indexable(s), toc_strlen(s), out) != 0;
}

/* Read up to maxn floats from a SEQ value, or broadcast a single SCALAR.
 * Returns the number written (0 if absent). */
int toc_read_vec(const toc_node *parent, const char *__null_terminated key,
                    float *__counted_by(maxn) out, int maxn) {
    const toc_node *v = pl_map_get(parent, key);
    int i;
    if (!v || toc_is_null_node(v)) return 0;
    if (v->kind == TOC_NODE_SEQ) {
        int n = (int)v->n_items < maxn ? (int)v->n_items : maxn;
        for (i = 0; i < n; ++i)
            if (!scalar_to_float(pl_scalar(toc_sc_node_item(v, (size_t)i)), &out[i]))
                out[i] = 0.0f;
        return n;
    }
    if (v->kind == TOC_NODE_SCALAR) {
        float f = 0.0f;
        scalar_to_float(pl_scalar(v), &f);
        for (i = 0; i < maxn; ++i) out[i] = f;
        return 1;
    }
    return 0;
}

int toc_read_scalar(const toc_node *parent, const char *__null_terminated key,
                       float *out) {
    const toc_node *v = pl_map_get(parent, key);
    if (!v || v->kind != TOC_NODE_SCALAR) return 0;
    return scalar_to_float(pl_scalar(v), out);
}

/* The same under either of two names. */
static int read_scalar2(const toc_node *parent, const char *__null_terminated name,
                        const char *__null_terminated alias, float *out) {
    return toc_read_scalar(parent, name, out) || toc_read_scalar(parent, alias, out);
}

/* Log/LogCamera params are named with snake_case in OCIO YAML configs
 * (log_side_slope) but camelCase in CLF/CTF (logSideSlope). Accept either. */
static int read_vec2(const toc_node *parent, const char *__null_terminated snake,
                     const char *__null_terminated camel,
                     float *__counted_by(maxn) out, int maxn) {
    int n = toc_read_vec(parent, snake, out, maxn);
    return n ? n : toc_read_vec(parent, camel, out, maxn);
}

/* ASCII case-insensitive compare of a YAML scalar with a lowercase word. */
int toc_style_is(const char *__null_terminated s,
                    const char *__null_terminated word) {
    for (; *s && *word; ++s, ++word) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != *word) return 0;
    }
    return *s == *word;
}

/* `style` of the exponent transforms: how negative values are handled, as the
 * op's mirror value. As in OCIO, a basic exponent clamps by default and has no
 * "linear"; a MonCurve extends linearly by default and only adds "mirror". */
static toc_result read_negative_style(const toc_node *node, int moncurve,
                                      int *out) {
    const char *s = pl_scalar(pl_map_get(node, "style"));
    *out = 0;
    if (!s || toc_style_is(s, moncurve ? "linear" : "clamp")) return TOC_SUCCESS;
    if (toc_style_is(s, "mirror")) { *out = 1; return TOC_SUCCESS; }
    if (!moncurve && toc_style_is(s, "pass_thru")) { *out = 2; return TOC_SUCCESS; }
    return TOC_ERROR_UNSUPPORTED;
}

static void matvec4(const float m[16] /*row-major*/, const float v[4], float out[4]) {
    int r;
    for (r = 0; r < 4; ++r)
        out[r] = m[r * 4 + 0] * v[0] + m[r * 4 + 1] * v[1] +
                 m[r * 4 + 2] * v[2] + m[r * 4 + 3] * v[3];
}

/* ---- MonCurve (ExponentWithLinear) forward params from (gamma,offset) ----- */


static void moncurve_params(float gamma, float offset, float *scale, float *off,
                            float *g, float *brk, float *slope) {
    double G = gamma < 1.000001 ? 1.000001 : gamma;
    double O = offset < 1e-6 ? 1e-6 : offset;
    double a = (G - 1.0) / O;
    double b = O * G / ((G - 1.0) * (1.0 + O));
    *g = (float)G;
    *scale = (float)(1.0 / (1.0 + O));
    *off = (float)(O / (1.0 + O));
    *brk = (float)(O / (G - 1.0));
    *slope = (float)(a * toc_powf((float)b, (float)G));
}

/* ---- shared op builders (YAML lowering and the CLF loader) --------------- */

#define TOC_RANGE_UNBOUNDED 3.4e38f

/* OCIO RangeOpData semantics on RGB; alpha passes through.
 *   both pairs : out = (in-minIn)*(maxOut-minOut)/(maxIn-minIn) + minOut,
 *                clamped to [minOut,maxOut] unless noclamp;
 *   min only   : out = max(in + (minOut-minIn), minOut);
 *   max only   : out = min(in + (maxOut-maxIn), maxOut). */
toc_result toc_push_range(toc_op_list *list, int has_min, float min_in,
                          float min_out, int has_max, float max_in,
                          float max_out, int noclamp) {
    float scale = 1.0f, offset;
    toc_op *op;
    int i, full = has_min && has_max;
    if (!has_min && !has_max) return TOC_ERROR_PARSE;
    if (full) {
        if (!(max_in > min_in)) return TOC_ERROR_PARSE;
        scale = (max_out - min_out) / (max_in - min_in);
        offset = min_out - min_in * scale;
    } else {
        offset = has_min ? min_out - min_in : max_out - max_in;
    }
    op = pl_push(list, TOC_OP_RANGE);
    if (!op) return TOC_ERROR_OUT_OF_MEMORY;
    for (i = 0; i < 3; ++i) {
        op->u.range.scale[i] = scale;
        op->u.range.offset[i] = offset;
        op->u.range.min[i] = has_min ? min_out : -TOC_RANGE_UNBOUNDED;
        op->u.range.max[i] = has_max ? max_out : TOC_RANGE_UNBOUNDED;
    }
    op->u.range.scale[3] = 1.0f;
    op->u.range.offset[3] = 0.0f;
    op->u.range.min[3] = -TOC_RANGE_UNBOUNDED;
    op->u.range.max[3] = TOC_RANGE_UNBOUNDED;
    op->u.range.clamp_lo = op->u.range.clamp_hi = !(noclamp && full);
    return TOC_SUCCESS;
}

/* MonCurve (OCIO GammaOpData MONCURVE[_MIRROR]) from per-channel gamma/offset;
 * the inverse is analytic (flag). */
toc_result toc_push_exp_linear(toc_op_list *list, const float gamma[4],
                               const float offset[4], int inverse, int mirror) {
    toc_op *op = pl_push(list, TOC_OP_EXP_LINEAR);
    int i;
    if (!op) return TOC_ERROR_OUT_OF_MEMORY;
    for (i = 0; i < 4; ++i)
        moncurve_params(gamma[i], offset[i], &op->u.exp_linear.scale[i],
                        &op->u.exp_linear.offset[i], &op->u.exp_linear.gamma[i],
                        &op->u.exp_linear.breakpoint[i], &op->u.exp_linear.slope[i]);
    op->u.exp_linear.inverse = inverse ? 1 : 0;
    op->u.exp_linear.mirror = mirror ? 1 : 0;
    return TOC_SUCCESS;
}

/* LogCamera (OCIO LogOpData camera style). Without an explicit linearSlope the
 * linear segment is derived for C1 continuity at the break; its offset always
 * gives C0 continuity. */
toc_result toc_push_logcam(toc_op_list *list, float base, const float ls[3],
                           const float lo[3], const float ns[3],
                           const float no[3], const float brk[3],
                           const float *_Nullable __counted_by_or_null(3) lslope, int inverse) {
    toc_op *op = pl_push(list, TOC_OP_LOG_CAMERA);
    int i;
    if (!op) return TOC_ERROR_OUT_OF_MEMORY;
    op->u.logcam.base = base;
    for (i = 0; i < 3; ++i) {
        float lnb = toc_log2f(base) * 0.6931471805599453f; /* ln(base) */
        float xb = ns[i] * brk[i] + no[i];
        float yb = ls[i] * (toc_log2f(xb > 0 ? xb : 1e-30f) / toc_log2f(base)) + lo[i];
        float lsl = lslope ? lslope[i]
                           : (ls[i] * ns[i] / ((xb != 0 ? xb : 1e-30f) * lnb));
        op->u.logcam.log_slope[i] = ls[i];
        op->u.logcam.log_offset[i] = lo[i];
        op->u.logcam.lin_slope[i] = ns[i];
        op->u.logcam.lin_offset[i] = no[i];
        op->u.logcam.lin_break[i] = brk[i];
        op->u.logcam.linear_slope[i] = lsl;
        op->u.logcam.linear_offset[i] = yb - lsl * brk[i]; /* C0 continuity */
    }
    op->u.logcam.inverse = inverse ? 1 : 0;
    return TOC_SUCCESS;
}

/* Saturation about Rec.709 luma, as a matrix (col-major). */
static toc_result push_saturation(toc_op_list *list, float sat) {
    static const float luma[3] = {0.2126f, 0.7152f, 0.0722f};
    toc_op *m = pl_push(list, TOC_OP_MATRIX);
    int i, j;
    if (!m) return TOC_ERROR_OUT_OF_MEMORY;
    __builtin_memset(m->u.matrix.m, 0, sizeof(m->u.matrix.m));
    __builtin_memset(m->u.matrix.off, 0, sizeof(m->u.matrix.off));
    for (i = 0; i < 3; ++i)
        for (j = 0; j < 3; ++j)
            m->u.matrix.m[j * 4 + i] = (i == j ? sat : 0.0f) + (1.0f - sat) * luma[j];
    m->u.matrix.m[15] = 1.0f;
    return TOC_SUCCESS;
}

/* RGB * s + o, clamped to 0..1 if `clamp`; alpha passes through. */
static toc_result push_slope_offset(toc_op_list *list, const float s[3],
                                    const float o[3], int clamp) {
    toc_op *r = pl_push(list, TOC_OP_RANGE);
    int i;
    if (!r) return TOC_ERROR_OUT_OF_MEMORY;
    for (i = 0; i < 4; ++i) {
        int rgb = i < 3;
        r->u.range.scale[i] = rgb ? s[i] : 1.0f;
        r->u.range.offset[i] = rgb ? o[i] : 0.0f;
        r->u.range.min[i] = rgb && clamp ? 0.0f : -TOC_RANGE_UNBOUNDED;
        r->u.range.max[i] = rgb && clamp ? 1.0f : TOC_RANGE_UNBOUNDED;
    }
    r->u.range.clamp_lo = r->u.range.clamp_hi = clamp;
    return TOC_SUCCESS;
}

/* Clamp RGB below, above or both. */
toc_result toc_push_clamp(toc_op_list *list, int has_lo, float lo, int has_hi, float hi) {
    toc_op *r = pl_push(list, TOC_OP_RANGE);
    int i;
    if (!r) return TOC_ERROR_OUT_OF_MEMORY;
    for (i = 0; i < 4; ++i) {
        r->u.range.scale[i] = 1.0f;
        r->u.range.offset[i] = 0.0f;
        r->u.range.min[i] = i < 3 && has_lo ? lo : -TOC_RANGE_UNBOUNDED;
        r->u.range.max[i] = i < 3 && has_hi ? hi : TOC_RANGE_UNBOUNDED;
    }
    r->u.range.clamp_lo = has_lo;
    r->u.range.clamp_hi = has_hi;
    return TOC_SUCCESS;
}

/* `negative` as in read_negative_style. */
static toc_result push_power(toc_op_list *list, const float p[3], int negative) {
    toc_op *e = pl_push(list, TOC_OP_EXPONENT);
    int i;
    if (!e) return TOC_ERROR_OUT_OF_MEMORY;
    for (i = 0; i < 3; ++i) e->u.exponent.e[i] = p[i];
    e->u.exponent.e[3] = 1.0f;
    e->u.exponent.mirror = negative;
    return TOC_SUCCESS;
}

/* OCIO's CDL reciprocal: divisors below 0.01 count as 0.01. */
static float cdl_rcp(float v) { return 1.0f / (v > 0.01f ? v : 0.01f); }

/* ASC CDL. Forward is one CDL op; the inverse is decomposed into basic ops
 * (inverse saturation -> inverse power -> inverse slope/offset) so every
 * backend supports it. With `clamp_val` OCIO clamps to 0..1 around each step;
 * without it, negative values skip the power. */
toc_result toc_push_cdl(toc_op_list *list, const float sl[3], const float of[3],
                        const float pw[3], float sat, int clamp_val, int invert) {
    toc_op *op;
    int i;
    if (invert) {
        float s[3], o[3], p[3];
        toc_result rc = TOC_SUCCESS;
        for (i = 0; i < 3; ++i) {
            s[i] = cdl_rcp(sl[i]);
            o[i] = -of[i] * s[i];
            p[i] = cdl_rcp(pw[i]);
        }
        if (clamp_val) rc = toc_push_range(list, 1, 0, 0, 1, 1, 1, 0);
        if (TOC_OK(rc)) rc = push_saturation(list, cdl_rcp(sat));
        if (TOC_OK(rc) && clamp_val) rc = toc_push_range(list, 1, 0, 0, 1, 1, 1, 0);
        if (TOC_OK(rc)) rc = push_power(list, p, clamp_val ? 0 : 2);
        if (TOC_OK(rc)) rc = push_slope_offset(list, s, o, clamp_val);
        return rc;
    }
    op = pl_push(list, TOC_OP_CDL);
    if (!op) return TOC_ERROR_OUT_OF_MEMORY;
    for (i = 0; i < 3; ++i) {
        op->u.cdl.slope[i] = sl[i];
        op->u.cdl.offset[i] = of[i];
        op->u.cdl.power[i] = pw[i];
    }
    op->u.cdl.saturation = sat;
    op->u.cdl.clamp = clamp_val;
    return TOC_SUCCESS;
}

/* `ocio_profile_version: 1` or 1.x. */
static int profile_is_v1(const toc_config *cfg) {
    const toc_node *_Nullable root = toc_sc_cfg_root(cfg);
    const char *_Nullable __null_terminated v =
        root ? pl_scalar(pl_map_get(root, "ocio_profile_version")) : NULL;
    if (!v || *v != '1') return 0;
    ++v;
    return *v == 0 || *v == '.';
}

/* The CDL of a version 1 config has no style: it clamps only below 0, and only
 * before the power. */
static toc_result push_cdl_v1(toc_op_list *list, const float sl[3], const float of[3],
                              const float pw[3], float sat, int invert) {
    float s[3], o[3], p[3];
    toc_result rc;
    int i;
    if (!invert) {
        rc = push_slope_offset(list, sl, of, 0);
        if (TOC_OK(rc)) rc = push_power(list, pw, 0);
        if (TOC_OK(rc)) rc = push_saturation(list, sat);
        return rc;
    }
    if (sat == 0.0f) return TOC_ERROR_NONINVERTIBLE;
    for (i = 0; i < 3; ++i) {
        if (sl[i] == 0.0f || pw[i] == 0.0f) return TOC_ERROR_NONINVERTIBLE;
        s[i] = 1.0f / sl[i];
        o[i] = -of[i] * s[i];
        p[i] = 1.0f / pw[i];
    }
    rc = push_saturation(list, 1.0f / sat);
    if (TOC_OK(rc)) rc = push_power(list, p, 0);
    if (TOC_OK(rc)) rc = push_slope_offset(list, s, o, 0);
    return rc;
}

/* ---- exposure/contrast, allocation, grading primary ----------------------- */

/* RGB * s + o steps, folded until something else has to follow. */
typedef struct affine { float s[3], o[3]; } affine;

static void affine_reset(affine *a) {
    int i;
    for (i = 0; i < 3; ++i) { a->s[i] = 1.0f; a->o[i] = 0.0f; }
}
static void affine_then(affine *a, const float s[3], const float o[3]) {
    int i;
    for (i = 0; i < 3; ++i) {
        a->s[i] = a->s[i] * s[i];
        a->o[i] = a->o[i] * s[i] + o[i];
    }
}
static toc_result affine_flush(toc_op_list *list, affine *a) {
    int i, identity = 1;
    toc_result rc = TOC_SUCCESS;
    for (i = 0; i < 3; ++i) if (a->s[i] != 1.0f || a->o[i] != 0.0f) identity = 0;
    if (!identity) rc = push_slope_offset(list, a->s, a->o, 0);
    affine_reset(a);
    return rc;
}
static void splat3(float v[3], float x) { v[0] = v[1] = v[2] = x; }

/* log2(RGB + offset), or its inverse. */
static toc_result push_log2(toc_op_list *list, float offset, int invert) {
    toc_op *op = pl_push(list, TOC_OP_LOG);
    int i;
    if (!op) return TOC_ERROR_OUT_OF_MEMORY;
    op->u.log.base = 2.0f;
    for (i = 0; i < 3; ++i) {
        op->u.log.log_slope[i] = op->u.log.lin_slope[i] = 1.0f;
        op->u.log.log_offset[i] = 0.0f;
        op->u.log.lin_offset[i] = offset;
    }
    op->u.log.inverse = invert;
    return TOC_SUCCESS;
}

/* The Fit of an allocation, and the log before it for lg2. */
static toc_result lower_allocation(toc_op_list *list, const toc_node *node, int invert) {
    const char *st = pl_scalar(pl_map_get(node, "allocation"));
    const toc_node *vars = pl_map_get(node, "vars");
    int lg2 = st && toc_style_is(st, "lg2"), n = 0;
    float v[3] = {0.0f, 1.0f, 0.0f}, s[3], o[3], span;
    toc_result rc;
    if (st && !lg2 && !toc_style_is(st, "uniform")) return TOC_ERROR_UNSUPPORTED;
    if (lg2) { v[0] = -10.0f; v[1] = 6.0f; }
    if (vars && vars->kind == TOC_NODE_SEQ && vars->n_items >= 2)
        n = toc_read_vec(node, "vars", v, 3);
    span = v[1] - v[0];
    if (span == 0.0f) return TOC_ERROR_PARSE;
    if (invert) { splat3(s, span); splat3(o, v[0]); }
    else { splat3(s, 1.0f / span); splat3(o, -v[0] / span); }
    if (n < 3) v[2] = 0.0f;
    if (!lg2) return push_slope_offset(list, s, o, 0);
    rc = invert ? push_slope_offset(list, s, o, 0) : push_log2(list, v[2], 0);
    if (!TOC_OK(rc)) return rc;
    return invert ? push_log2(list, v[2], 1) : push_slope_offset(list, s, o, 0);
}

/* Exposure/contrast: style 0 linear, 1 video, 2 log. OpenColorIO's dynamic
 * properties start from the same values, so a missing value only takes its
 * default. Both the YAML transform and the CLF node come here. */
toc_result toc_push_exposure_contrast(toc_op_list *list, int style, float exposure,
                                      float contrast, float gamma, float pivot,
                                      float step, float gray, int invert) {
    float s[3], o[3], p[3];
    toc_result rc;
    contrast = contrast * gamma;
    if (!(pivot > 0.001f)) pivot = 0.001f;
    splat3(o, 0.0f);
    if (style == 2) { /* log */
        pivot = toc_log2f(pivot / 0.18f) * step + gray;
        if (!(pivot > 0.0f)) pivot = 0.0f;
        exposure = exposure * step;
        if (invert) contrast = contrast != 0.0f ? 1.0f / contrast : 0.0f;
        if (!(contrast > 0.001f)) contrast = 0.001f;
        splat3(s, contrast);
        splat3(o, invert ? pivot - pivot * contrast - exposure
                         : (exposure - pivot) * contrast + pivot);
        return push_slope_offset(list, s, o, 0);
    }
    if (!(contrast > 0.001f)) contrast = 0.001f;
    if (style == 1) { /* video: both act on the light behind a 1/1.83 power */
        pivot = toc_powf(pivot, 0.54644808743169393f);
        exposure = exposure * 0.54644808743169393f;
    }
    exposure = toc_exp2f(exposure);
    if (contrast == 1.0f) {
        splat3(s, invert ? 1.0f / exposure : exposure);
        return push_slope_offset(list, s, o, 0);
    }
    splat3(s, invert ? 1.0f / pivot : exposure / pivot);
    splat3(p, invert ? 1.0f / contrast : contrast);
    rc = push_slope_offset(list, s, o, 0);
    if (TOC_OK(rc)) rc = push_power(list, p, 0);
    splat3(s, invert ? pivot / exposure : pivot);
    if (TOC_OK(rc)) rc = push_slope_offset(list, s, o, 0);
    return rc;
}

/* The YAML ExposureContrastTransform: its keys, then the builder above. */
static toc_result lower_exposure_contrast(toc_op_list *list, const toc_node *node,
                                          int invert) {
    const char *st = pl_scalar(pl_map_get(node, "style"));
    float exposure = 0.0f, contrast = 1.0f, gamma = 1.0f, pivot = 0.18f;
    float step = 0.088f, gray = 0.435f;
    int style = 0;
    if (st) {
        if (toc_style_is(st, "video")) style = 1;
        else if (toc_style_is(st, "log")) style = 2;
        else if (!toc_style_is(st, "linear")) return TOC_ERROR_UNSUPPORTED;
    }
    toc_read_scalar(node, "exposure", &exposure);
    toc_read_scalar(node, "contrast", &contrast);
    toc_read_scalar(node, "gamma", &gamma);
    toc_read_scalar(node, "pivot", &pivot);
    toc_read_scalar(node, "log_exposure_step", &step);
    toc_read_scalar(node, "log_midway_gray", &gray);
    return toc_push_exposure_contrast(list, style, exposure, contrast, gamma, pivot,
                                      step, gray, invert);
}

/* A grading control `{rgb: [r, g, b], master: m}`; both are required. */
static int read_rgbm(const toc_node *node, const char *__null_terminated key, float v[4]) {
    const toc_node *m = pl_map_get(node, key);
    if (!m || toc_is_null_node(m)) return 1;
    return toc_read_vec(m, "rgb", v, 3) == 3 && toc_read_scalar(m, "master", &v[3]);
}

/* Each style is the same five steps: add an offset, scale about a point, raise to a
 * power the distance from `base` in units of `span` (keeping its sign), saturate,
 * clamp. The inverse undoes them last to first. */
toc_result toc_lower_grading_primary_values(toc_op_list *list, int lin, int video, int invert,
    const float bright[_Nonnull 4], const float contrast[_Nonnull 4],
    const float gamma[_Nonnull 4], const float offset[_Nonnull 4],
    const float expo[_Nonnull 4], const float lift[_Nonnull 4],
    const float gain[_Nonnull 4], float sat, float pivot, float black, float white,
    int has_pivot, int has_lo, int has_hi, float lo, float hi) {
    float base, span, center;
    float off[3], scale[3], power[3], s[3], o[3];
    int powered = 0, i;
    affine a;
    toc_result rc = TOC_SUCCESS;

    (void)has_pivot;
    /* the bounds OCIO's validation sets */
    if (!(white - black >= 0.00999f) || (has_lo && has_hi && lo > hi)) return TOC_ERROR_PARSE;
    for (i = 0; i < 4; ++i)
        if (!((lin ? contrast[i] : gamma[i]) >= 0.00999f)) return TOC_ERROR_PARSE;

    base = lin ? 0.0f : black;
    span = lin ? 0.18f * toc_exp2f(pivot) : white - black;
    center = lin ? 0.0f : video ? black : 0.5f + pivot * 0.5f;
    for (i = 0; i < 3; ++i) {
        power[i] = lin ? contrast[3] * contrast[i] : 1.0f / (gamma[3] * gamma[i]);
        if (invert) power[i] = 1.0f / power[i];
        if (power[i] != 1.0f) powered = 1;
        if (lin) {
            off[i] = offset[3] + offset[i];
            scale[i] = toc_exp2f(expo[3] + expo[i]);
            if (invert) scale[i] = 1.0f / scale[i];
        } else if (video) {
            float g = gain[3] * gain[i], l = lift[3] + lift[i], den;
            den = white / (g == 0.0f ? 1.0f : g) + l - black;
            off[i] = offset[3] + offset[i] + l;
            scale[i] = invert ? den / span : span / (den == 0.0f ? 1.0f : den);
        } else {
            off[i] = (bright[3] + bright[i]) * 6.25f / 1023.0f;
            scale[i] = contrast[3] * contrast[i];
            if (invert) scale[i] = 1.0f / (scale[i] == 0.0f ? 1.0f : scale[i]);
        }
    }

    affine_reset(&a);
    if (invert) {
        if (has_lo || has_hi) rc = toc_push_clamp(list, has_lo, lo, has_hi, hi);
        sat = sat == 0.0f ? 1.0f : 1.0f / sat;
        if (TOC_OK(rc) && sat != 1.0f) rc = push_saturation(list, sat);
    } else {
        splat3(s, 1.0f);
        affine_then(&a, s, off);
        for (i = 0; i < 3; ++i) o[i] = center - center * scale[i];
        affine_then(&a, scale, o);
    }
    if (powered) {
        splat3(s, 1.0f / span);
        splat3(o, -base / span);
        affine_then(&a, s, o);
        if (TOC_OK(rc)) rc = affine_flush(list, &a);
        if (TOC_OK(rc)) rc = push_power(list, power, 1);
        splat3(s, span);
        splat3(o, base);
        affine_then(&a, s, o);
    }
    if (invert) {
        for (i = 0; i < 3; ++i) o[i] = center - center * scale[i];
        affine_then(&a, scale, o);
        splat3(s, 1.0f);
        for (i = 0; i < 3; ++i) o[i] = -off[i];
        affine_then(&a, s, o);
    }
    if (TOC_OK(rc)) rc = affine_flush(list, &a);
    if (!invert) {
        if (TOC_OK(rc) && sat != 1.0f) rc = push_saturation(list, sat);
        if (TOC_OK(rc) && (has_lo || has_hi)) rc = toc_push_clamp(list, has_lo, lo, has_hi, hi);
    }
    return rc;
}

static toc_result lower_grading_primary(toc_op_list *list, const toc_node *node, int invert) {
    const char *st = pl_scalar(pl_map_get(node, "style"));
    const toc_node *pv = pl_map_get(node, "pivot"), *cl = pl_map_get(node, "clamp");
    int lin = st && toc_style_is(st, "linear"), video = st && toc_style_is(st, "video");
    float bright[4] = {0, 0, 0, 0}, contrast[4] = {1, 1, 1, 1}, gamma[4] = {1, 1, 1, 1};
    float offset[4] = {0, 0, 0, 0}, expo[4] = {0, 0, 0, 0}, lift[4] = {0, 0, 0, 0};
    float gain[4] = {1, 1, 1, 1}, sat = 1.0f, pivot = lin ? 0.18f : -0.2f;
    float black = 0.0f, white = 1.0f, lo = 0.0f, hi = 0.0f;
    int has_lo = 0, has_hi = 0;
    if (st && !lin && !video && !toc_style_is(st, "log")) return TOC_ERROR_UNSUPPORTED;
    if (!read_rgbm(node, "brightness", bright) || !read_rgbm(node, "contrast", contrast) ||
        !read_rgbm(node, "gamma", gamma) || !read_rgbm(node, "offset", offset) ||
        !read_rgbm(node, "exposure", expo) || !read_rgbm(node, "lift", lift) ||
        !read_rgbm(node, "gain", gain))
        return TOC_ERROR_PARSE;
    toc_read_scalar(node, "saturation", &sat);
    if (pv) {
        toc_read_scalar(pv, "contrast", &pivot);
        toc_read_scalar(pv, "black", &black);
        toc_read_scalar(pv, "white", &white);
    }
    if (cl) {
        has_lo = toc_read_scalar(cl, "black", &lo);
        has_hi = toc_read_scalar(cl, "white", &hi);
    }
    if ((pv && pv->kind != TOC_NODE_MAP && !toc_is_null_node(pv)) ||
        (cl && cl->kind != TOC_NODE_MAP && !toc_is_null_node(cl)))
        return TOC_ERROR_PARSE;
    return toc_lower_grading_primary_values(list, lin, video, invert,
        bright, contrast, gamma, offset, expo, lift, gain, sat,
        pivot, black, white, pv != NULL && !toc_is_null_node(pv),
        has_lo, has_hi, lo, hi);
}

/* ---- lower a primitive transform into an op ------------------------------ */
toc_result toc_lower_transform(const toc_config *cfg, toc_op_list *list,
                               const toc_node *node, int invert) {
    const char *_Nullable __null_terminated tag = toc_sc_node_tag(node);
    toc_op *op;
    if (!tag) return TOC_SUCCESS;

    if (toc_strcmp(tag, "MatrixTransform") == 0) {
        float rm[16], off[4] = {0, 0, 0, 0};
        int i;
        float ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (toc_read_vec(node, "matrix", rm, 16) != 16) __builtin_memcpy(rm, ident, sizeof(rm));
        toc_read_vec(node, "offset", off, 4);
        if (invert) {
            float inv[16], noff[4], tmp[4];
            if (!toc_inv4x4(rm, inv)) return TOC_ERROR_NONINVERTIBLE;
            matvec4(inv, off, tmp);
            for (i = 0; i < 4; ++i) noff[i] = -tmp[i];
            __builtin_memcpy(rm, inv, sizeof(rm));
            __builtin_memcpy(off, noff, sizeof(off));
        }
        op = pl_push(list, TOC_OP_MATRIX);
        if (!op) return TOC_ERROR_OUT_OF_MEMORY;
        /* config matrix is row-major; interp uses col-major m[c*4+r] */
        for (i = 0; i < 4; ++i) {
            int j;
            for (j = 0; j < 4; ++j) op->u.matrix.m[j * 4 + i] = rm[i * 4 + j];
            op->u.matrix.off[i] = off[i];
        }
        return TOC_SUCCESS;
    }

    if (toc_strcmp(tag, "ExponentTransform") == 0) {
        float e[4] = {1, 1, 1, 1};
        int i, neg;
        toc_result rc = read_negative_style(node, 0, &neg);
        if (!TOC_OK(rc)) return rc;
        toc_read_vec(node, "value", e, 4);
        /* OCIO's GammaOpData::validateParameters rejects +/-inf (the bounds
         * 0.01..100), while NaN satisfies neither bound comparison. */
        for (i = 0; i < 4; ++i)
            if ((toc_float_bits(e[i]) & 0x7fffffffu) == 0x7f800000u)
                return TOC_ERROR_PARSE;
        op = pl_push(list, TOC_OP_EXPONENT);
        if (!op) return TOC_ERROR_OUT_OF_MEMORY;
        for (i = 0; i < 4; ++i)
            op->u.exponent.e[i] = invert ? (e[i] != 0.0f ? 1.0f / e[i] : 1.0f)
                                         : e[i];
        op->u.exponent.mirror = neg;
        return TOC_SUCCESS;
    }

    if (toc_strcmp(tag, "ExponentWithLinearTransform") == 0) {
        float gamma[4] = {1, 1, 1, 1}, offset[4] = {0, 0, 0, 0};
        int neg;
        toc_result rc = read_negative_style(node, 1, &neg);
        if (!TOC_OK(rc)) return rc;
        toc_read_vec(node, "gamma", gamma, 4);
        toc_read_vec(node, "offset", offset, 4);
        return toc_push_exp_linear(list, gamma, offset, invert, neg);
    }

    if (toc_strcmp(tag, "LogTransform") == 0 ||
        toc_strcmp(tag, "LogAffineTransform") == 0) {
        float base = 2.0f;
        float ls[3] = {1, 1, 1}, lo[3] = {0, 0, 0};
        float ns[3] = {1, 1, 1}, no[3] = {0, 0, 0};
        int i;
        toc_read_scalar(node, "base", &base);
        read_vec2(node, "log_side_slope", "logSideSlope", ls, 3);
        read_vec2(node, "log_side_offset", "logSideOffset", lo, 3);
        read_vec2(node, "lin_side_slope", "linSideSlope", ns, 3);
        read_vec2(node, "lin_side_offset", "linSideOffset", no, 3);
        op = pl_push(list, TOC_OP_LOG);
        if (!op) return TOC_ERROR_OUT_OF_MEMORY;
        op->u.log.base = base;
        for (i = 0; i < 3; ++i) {
            op->u.log.log_slope[i] = ls[i];
            op->u.log.log_offset[i] = lo[i];
            op->u.log.lin_slope[i] = ns[i];
            op->u.log.lin_offset[i] = no[i];
        }
        /* LogTransform forward is lin->log; "direction: inverse" => log->lin */
        op->u.log.inverse = invert ? 1 : 0;
        return TOC_SUCCESS;
    }

    if (toc_strcmp(tag, "LogCameraTransform") == 0) {
        float base = 2.0f;
        float ls[3] = {1, 1, 1}, lo[3] = {0, 0, 0};
        float ns[3] = {1, 1, 1}, no[3] = {0, 0, 0};
        float brk[3] = {0, 0, 0}, lslope[3];
        int has_lslope;
        toc_read_scalar(node, "base", &base);
        read_vec2(node, "log_side_slope", "logSideSlope", ls, 3);
        read_vec2(node, "log_side_offset", "logSideOffset", lo, 3);
        read_vec2(node, "lin_side_slope", "linSideSlope", ns, 3);
        read_vec2(node, "lin_side_offset", "linSideOffset", no, 3);
        if (read_vec2(node, "lin_side_break", "linSideBreak", brk, 3) == 0)
            return TOC_ERROR_PARSE; /* required */
        has_lslope = read_vec2(node, "linear_slope", "linearSlope", lslope, 3) != 0;
        return toc_push_logcam(list, base, ls, lo, ns, no, brk,
                               has_lslope ? lslope : NULL, invert);
    }

    if (toc_strcmp(tag, "CDLTransform") == 0) {
        float sl[3] = {1, 1, 1}, of[3] = {0, 0, 0}, pw[3] = {1, 1, 1};
        float sat = 1.0f;
        const char *_Nullable __null_terminated style;
        int i, clamp_val = 0; /* OCIO's default is noClamp */
        toc_read_vec(node, "slope", sl, 3);
        toc_read_vec(node, "offset", of, 3);
        toc_read_vec(node, "power", pw, 3);
        read_scalar2(node, "saturation", "sat", &sat);
        /* OCIO's CDLTransform::validate requires slope/power > 0 (NaN fails). */
        for (i = 0; i < 3; ++i)
            if ((toc_float_bits(sl[i]) & 0x7fffffffu) > 0x7f800000u ||
                (toc_float_bits(pw[i]) & 0x7fffffffu) > 0x7f800000u)
                return TOC_ERROR_PARSE;
        if ((toc_float_bits(sat) & 0x7fffffffu) > 0x7f800000u)
            return TOC_ERROR_PARSE;
        style = pl_scalar(pl_map_get(node, "style"));
        if (style) {
            if (toc_style_is(style, "asc")) clamp_val = 1;
            else if (!toc_style_is(style, "noclamp")) return TOC_ERROR_UNSUPPORTED;
        }
        if (profile_is_v1(cfg)) return push_cdl_v1(list, sl, of, pw, sat, invert);
        return toc_push_cdl(list, sl, of, pw, sat, clamp_val, invert);
    }

    if (toc_strcmp(tag, "RangeTransform") == 0) {
        float minIn = 0, maxIn = 0, minOut = 0, maxOut = 0;
        int hasIn = read_scalar2(node, "min_in_value", "minInValue", &minIn);
        int hasInH = read_scalar2(node, "max_in_value", "maxInValue", &maxIn);
        int hasOut = read_scalar2(node, "min_out_value", "minOutValue", &minOut);
        int hasOutH = read_scalar2(node, "max_out_value", "maxOutValue", &maxOut);
        const char *st = pl_scalar(pl_map_get(node, "style"));
        int noclamp = 0;
        toc_result rc;
        if (st) {
            if (toc_style_is(st, "noclamp")) noclamp = 1;
            else if (!toc_style_is(st, "clamp")) return TOC_ERROR_UNSUPPORTED;
        }
        if (hasIn != hasOut || hasInH != hasOutH) return TOC_ERROR_PARSE;
        rc = toc_push_range(list, hasIn, minIn, minOut, hasInH, maxIn, maxOut,
                            noclamp);
        if (TOC_OK(rc) && invert)
            return proc_invert_last(list);
        return rc;
    }

    if (toc_strcmp(tag, "AllocationTransform") == 0)
        return lower_allocation(list, node, invert);
    if (toc_strcmp(tag, "ExposureContrastTransform") == 0)
        return lower_exposure_contrast(list, node, invert);
    if (toc_strcmp(tag, "GradingPrimaryTransform") == 0)
        return lower_grading_primary(list, node, invert);
    if (toc_strcmp(tag, "GradingToneTransform") == 0)
        return toc_lower_grading_tone(list, node, invert);
    if (toc_strcmp(tag, "GradingRGBCurveTransform") == 0)
        return toc_lower_grading_rgb(list, node, invert);
    if (toc_strcmp(tag, "GradingHueCurveTransform") == 0)
        return toc_lower_grading_hue(list, node, invert);
    return TOC_ERROR_UNSUPPORTED;
}

/* ---- invert an already-lowered op in place ------------------------------- */
/* Free a float array from toc_sc_alloc_f32 (NULL is a no-op). */
static void proc_free_f32(toc_op_list *list, float *_Nullable p) {
    toc_sc_free_floats(&list->alloc, p);
}
/* Hand a toc_sc_alloc_f32 array to the list (freed with it). On failure the
 * array is freed here, so the caller owns nothing either way. */
static int proc_own_lut(toc_op_list *list, float *data) {
    if (toc_op_list_own(list, data)) return 1;
    toc_sc_free_floats(&list->alloc, data);
    return 0;
}
/* Point a LUT at samples the list owns (proc_own_lut). */
static void proc_set_lut1d_data(toc_lut1d *lut, const float *data) {
    toc_sc_lut1d_set_data(lut, data);
}
static void proc_set_lut3d_data(toc_lut3d *lut, const float *data) {
    toc_sc_lut3d_set_data(lut, data);
}

/* Entry count of a baked inverse LUT1D. OpenColorIO sizes its fast inverse LUT
 * from the forward LUT's file bit depth (8i -> 256, 10i -> 1024, 12i -> 4096,
 * 16i / 16f -> 65536) and uses a half-float sized domain for an extended-range
 * LUT (MakeFastLut1DFromInverse in Lut1DOpData.cpp). tocio keeps no bit depth
 * on the op, so the forward density stands in for it: a standard size is kept,
 * anything else gets OpenColorIO's 12i default (4096). */
static int lut1d_inv_length(const float *__counted_by(cnt) fwd, size_t cnt, int N) {
    size_t i;
    for (i = 0; i < cnt; ++i) {
        float v = fwd[i];
        if (v < -1e-5f || v > 1.0f + 1e-5f) return 65536; /* extended range */
    }
    if (N == 256 || N == 1024 || N == 4096 || N == 65536) return N;
    return 4096;
}

/* Inverse of one channel at output value t: clamp t to the channel's effective
 * (flat-spot free) range, binary search the monotone forward curve and
 * interpolate the input domain. Follows OpenColorIO's FindLutInv
 * (Lut1DOpCPU.cpp): the search runs over the increasing sequence f (or -f for
 * a decreasing channel) restricted to [start, end], and a flat spot leaves the
 * fractional part at 0 instead of dividing by zero. */
static float lut1d_inv_eval(const float *__counted_by(cnt) f, size_t cnt, int N,
                            int ch, int c, int increasing, int start, int end,
                            float dmin, float dmax, float t) {
    float v, s0, s1, frac;
    int lo, hi;
    (void)cnt;
    v = increasing ? t : -t;
    s0 = increasing ? f[(size_t)start * ch + c] : -f[(size_t)start * ch + c];
    s1 = increasing ? f[(size_t)end * ch + c] : -f[(size_t)end * ch + c];
    if (v < s0) v = s0;
    if (v > s1) v = s1;
    {   /* first index in [start, end] whose value is >= v */
        int a = start, b = end;
        while (a < b) {
            int mid = a + (b - a) / 2;
            float m = increasing ? f[(size_t)mid * ch + c] : -f[(size_t)mid * ch + c];
            if (m < v) a = mid + 1; else b = mid;
        }
        hi = a;
        lo = a;
        if (lo > start) --lo;
    }
    {
        float y0 = increasing ? f[(size_t)lo * ch + c] : -f[(size_t)lo * ch + c];
        float y1 = increasing ? f[(size_t)hi * ch + c] : -f[(size_t)hi * ch + c];
        frac = (y1 > y0) ? (v - y0) / (y1 - y0) : 0.0f;
    }
    return dmin + (dmax - dmin) * ((float)lo + frac) / (float)(N - 1);
}

/* Build the inverse of a monotonic LUT1D into newly-allocated owned storage.
 * Follows OpenColorIO's inverse preparation (initializeFromForward in
 * Lut1DOpData.cpp): a channel is increasing or decreasing by its ends,
 * reversals are flattened to keep the curve single-valued, and a flat spot at
 * either end narrows the effective domain to its centre. The inverse is sampled
 * on the common output box of all channels. A constant curve is not
 * invertible. */
static toc_result lut1d_invert(toc_op_list *_Nullable list, toc_lut1d *lut) {
    toc_allocator av; /* inv is handed to the list */
    int N = lut->length, ch = lut->channels, c, j, M;
    size_t cnt = toc_sc_lut1d_count(lut);
    const float *_Nullable fwd = toc_sc_lut1d_data(lut, cnt);
    float dmin = lut->domain_min, dmax = lut->domain_max;
    float omin = 1e30f, omax = -1e30f, *inv;
    float *_Nullable work = NULL;
    int inc[3], start[3], end[3];
    if (!list || ch < 1 || ch > 3 || N < 2 || (ch != 1 && ch != 3) || !fwd)
        return TOC_ERROR_NONINVERTIBLE;
    av = list->alloc;
    M = lut1d_inv_length(fwd, cnt, N);
    /* flatten reversals on a private copy: the forward array stays owned by
     * the list and must not change if this fails */
    work = toc_sc_alloc_f32(&av, cnt);
    if (!work) return TOC_ERROR_OUT_OF_MEMORY;
    for (j = 0; j < (int)cnt; ++j) work[j] = fwd[j];
    for (c = 0; c < ch; ++c) {
        int i;
        inc[c] = work[c] < work[(size_t)(N - 1) * ch + c]; /* flat: not increasing */
        {
            float prev = work[c];
            for (i = 1; i < N; ++i) {
                float v = work[(size_t)i * ch + c];
                if (inc[c] != (v > prev)) {
                    work[(size_t)i * ch + c] = prev; /* reversal: hold flat */
                } else {
                    prev = v;
                }
            }
        }
        {   /* effective domain: skip flat spots at the ends */
            int sd = 0, ed = N - 1;
            float ev = work[(size_t)ed * ch + c];
            while (ed > 0 && work[(size_t)(ed - 1) * ch + c] == ev) --ed;
            {
                float sv = work[c];
                while (sd < ed && work[(size_t)(sd + 1) * ch + c] == sv) ++sd;
            }
            start[c] = sd;
            end[c] = ed;
        }
        {
            float a = work[(size_t)start[c] * ch + c];
            float b = work[(size_t)end[c] * ch + c];
            if (a < omin) omin = a;
            if (b < omin) omin = b;
            if (a > omax) omax = a;
            if (b > omax) omax = b;
        }
    }
    if (!(omax > omin)) { /* flat / degenerate */
        proc_free_f32(list, work);
        return TOC_ERROR_NONINVERTIBLE;
    }
    inv = toc_sc_alloc_f32(&av, (size_t)M * (size_t)ch);
    if (!inv) {
        proc_free_f32(list, work);
        return TOC_ERROR_OUT_OF_MEMORY;
    }
    for (c = 0; c < ch; ++c)
        for (j = 0; j < M; ++j) {
            float t = omin + (omax - omin) * (float)j / (float)(M - 1);
            inv[(size_t)j * ch + c] = lut1d_inv_eval(work, cnt, N, ch, c, inc[c],
                                                     start[c], end[c],
                                                     dmin, dmax, t);
        }
    proc_free_f32(list, work);
    if (!proc_own_lut(list, inv)) return TOC_ERROR_OUT_OF_MEMORY;
    lut->length = M;
    proc_set_lut1d_data(lut, inv);
    lut->domain_min = omin;
    lut->domain_max = omax;
    lut->interp = TOC_INTERP_LINEAR;
    return TOC_SUCCESS;
}

/* Evaluate the forward LUT3D at an arbitrary input (reads the original op). */
static void lut3d_eval(const toc_op *op, const float in[3], float out[3]) {
    float p[4];
    p[0] = in[0]; p[1] = in[1]; p[2] = in[2]; p[3] = 1.0f;
    pl_lut3d_apply_pixel(op, p, 3);
    out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
}

/* Inverse grid size of a baked LUT3D. OpenColorIO's fast inverse always
 * samples the inverse on a 48^3 grid (MakeFastLut3DFromInverse in
 * Lut3DOpData.cpp), whatever the forward size. */
#define LUT3D_INV_GRID 48

/* Build the inverse of a LUT3D on a regular grid over the forward output box.
 * For each grid point y the input x with f(x)=y is found by Newton's method
 * (finite-difference Jacobian, solved via toc_inv4x4). The grid is walked in
 * red-fastest order and the previous solution seeds the next point: the
 * inverse is continuous, so the walk follows one branch and converges in a few
 * steps. Targets outside the achievable gamut keep the best point reached.
 * Runs once at processor-build time. */
static toc_result lut3d_invert(toc_op_list *_Nullable list, toc_op *op) {
    toc_lut3d *L = &op->lut3d;
    int N = L->size, M = LUT3D_INV_GRID, k, it;
    float idmin[3], idmax[3], omin[3], omax[3], eps[3];
    float *_Nullable inv = NULL;
    const float *_Nullable data = toc_sc_lut3d_data(L, toc_sc_lut3d_count(L));
    if (!list || N < 2 || !data) return TOC_ERROR_NONINVERTIBLE;
    toc_allocator av = list->alloc; /* the array is handed to or freed via list */
    for (k = 0; k < 3; ++k) {
        idmin[k] = L->domain_min[k];
        idmax[k] = L->domain_max[k];
        omin[k] = 1e30f;
        omax[k] = -1e30f;
        if (idmax[k] == idmin[k]) return TOC_ERROR_NONINVERTIBLE;
    }
    {   /* forward output bounding box */
        size_t cnt = (size_t)N * N * N, i;
        for (i = 0; i < cnt; ++i)
            for (k = 0; k < 3; ++k) {
                float v = data[i * 3 + k];
                if (v < omin[k]) omin[k] = v;
                if (v > omax[k]) omax[k] = v;
            }
    }
    for (k = 0; k < 3; ++k)
        if (!(omax[k] > omin[k])) return TOC_ERROR_NONINVERTIBLE;

    inv = toc_sc_alloc_f32(&av, (size_t)M * M * M * 3);
    if (!inv) return TOC_ERROR_OUT_OF_MEMORY;
    for (k = 0; k < 3; ++k)
        eps[k] = (idmax[k] - idmin[k]) / (float)(N - 1) * 0.125f;

    {   /* solve f(x)=y for every inverse grid point */
        int gr, gg, gb, gi = 0;
        float seed[3], tol2 = 0.0f;
        for (k = 0; k < 3; ++k) {
            float d = 1e-6f * (omax[k] - omin[k]);
            tol2 += d * d;
            seed[k] = 0.5f * (idmin[k] + idmax[k]);
        }
        for (gb = 0; gb < M; ++gb)
            for (gg = 0; gg < M; ++gg)
                for (gr = 0; gr < M; ++gr, ++gi) {
                    float y[3], x[3], bestx[3], bestr = 1e30f;
                    y[0] = omin[0] + (omax[0] - omin[0]) * (float)gr / (float)(M - 1);
                    y[1] = omin[1] + (omax[1] - omin[1]) * (float)gg / (float)(M - 1);
                    y[2] = omin[2] + (omax[2] - omin[2]) * (float)gb / (float)(M - 1);
                    if (gr == 0 && gi > 0) {
                        /* A row start is a full red range away from the last
                         * solution: seed from the nearest solved point one grid
                         * step back (in green, or in blue at a green edge). */
                        int back = (gb > 0) ? M * M : M;
                        seed[0] = inv[(size_t)(gi - back) * 3];
                        seed[1] = inv[(size_t)(gi - back) * 3 + 1];
                        seed[2] = inv[(size_t)(gi - back) * 3 + 2];
                    }
                    x[0] = seed[0]; x[1] = seed[1]; x[2] = seed[2];
                    bestx[0] = x[0]; bestx[1] = x[1]; bestx[2] = x[2];
                    for (it = 0; it < 12; ++it) {
                        float fx[3], r[3], rr, J[9], Mm[16], Mi[16], dxv[3];
                        lut3d_eval(op, x, fx);
                        r[0] = y[0] - fx[0]; r[1] = y[1] - fx[1]; r[2] = y[2] - fx[2];
                        rr = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
                        if (rr < bestr) {
                            bestr = rr;
                            bestx[0] = x[0]; bestx[1] = x[1]; bestx[2] = x[2];
                        }
                        if (rr <= tol2) break;
                        for (k = 0; k < 3; ++k) {
                            float xp[3], fp[3], d = eps[k];
                            float lo = idmin[k] < idmax[k] ? idmin[k] : idmax[k];
                            float hi = idmin[k] < idmax[k] ? idmax[k] : idmin[k];
                            xp[0] = x[0]; xp[1] = x[1]; xp[2] = x[2];
                            /* Step inside the box: the forward LUT clamps its
                             * input, so a step past an edge would flatten the
                             * difference quotient and make the Jacobian look
                             * singular. */
                            if (xp[k] + d > hi) { xp[k] -= d; d = -d; }
                            else xp[k] += d;
                            if (xp[k] < lo) xp[k] = lo;
                            lut3d_eval(op, xp, fp);
                            J[0 * 3 + k] = (fp[0] - fx[0]) / d;
                            J[1 * 3 + k] = (fp[1] - fx[1]) / d;
                            J[2 * 3 + k] = (fp[2] - fx[2]) / d;
                        }
                        __builtin_memset(Mm, 0, sizeof(Mm));
                        Mm[0] = J[0]; Mm[1] = J[1]; Mm[2] = J[2];
                        Mm[4] = J[3]; Mm[5] = J[4]; Mm[6] = J[5];
                        Mm[8] = J[6]; Mm[9] = J[7]; Mm[10] = J[8];
                        Mm[15] = 1.0f;
                        if (!toc_inv4x4(Mm, Mi)) break; /* singular: keep best */
                        dxv[0] = Mi[0] * r[0] + Mi[1] * r[1] + Mi[2] * r[2];
                        dxv[1] = Mi[4] * r[0] + Mi[5] * r[1] + Mi[6] * r[2];
                        dxv[2] = Mi[8] * r[0] + Mi[9] * r[1] + Mi[10] * r[2];
                        x[0] += dxv[0]; x[1] += dxv[1]; x[2] += dxv[2];
                        for (k = 0; k < 3; ++k) {
                            float lo = idmin[k] < idmax[k] ? idmin[k] : idmax[k];
                            float hi = idmin[k] < idmax[k] ? idmax[k] : idmin[k];
                            if (x[k] < lo) x[k] = lo;
                            if (x[k] > hi) x[k] = hi;
                        }
                    }
                    inv[gi * 3] = bestx[0]; inv[gi * 3 + 1] = bestx[1];
                    inv[gi * 3 + 2] = bestx[2];
                    seed[0] = bestx[0]; seed[1] = bestx[1]; seed[2] = bestx[2];
                }
    }
    if (!proc_own_lut(list, inv)) return TOC_ERROR_OUT_OF_MEMORY;
    L->size = M;
    L->data = NULL;
    proc_set_lut3d_data(L, inv);
    for (k = 0; k < 3; ++k) { L->domain_min[k] = omin[k]; L->domain_max[k] = omax[k]; }
    return TOC_SUCCESS;
}

toc_result toc_invert_op(toc_op_list *_Nullable list, toc_op *op) {
    int i;
    switch (op->kind) {
        case TOC_OP_RANGE: {
            float ns[4], no[4];
            for (i = 0; i < 4; ++i) {
                float s = op->u.range.scale[i];
                ns[i] = (s != 0.0f) ? 1.0f / s : 1.0f;
                no[i] = -op->u.range.offset[i] * ns[i];
            }
            for (i = 0; i < 4; ++i) {
                /* The inverse clamps to the forward *input* bounds: map the
                 * forward output bounds back through the inverse (unbounded
                 * sides stay unbounded). Clamp flags are unchanged. */
                float lo = op->u.range.min[i], hi = op->u.range.max[i];
                float a = lo <= -3.0e38f ? lo : lo * ns[i] + no[i];
                float b = hi >= 3.0e38f ? hi : hi * ns[i] + no[i];
                op->u.range.scale[i] = ns[i];
                op->u.range.offset[i] = no[i];
                op->u.range.min[i] = a < b ? a : b;
                op->u.range.max[i] = a < b ? b : a;
            }
            return TOC_SUCCESS;
        }
        case TOC_OP_EXPONENT:
            for (i = 0; i < 4; ++i)
                op->u.exponent.e[i] =
                    op->u.exponent.e[i] != 0.0f ? 1.0f / op->u.exponent.e[i]
                                                : 1.0f;
            return TOC_SUCCESS;
        case TOC_OP_EXP_LINEAR:
            op->u.exp_linear.inverse = !op->u.exp_linear.inverse;
            return TOC_SUCCESS;
        case TOC_OP_LOG:
            op->u.log.inverse = !op->u.log.inverse;
            return TOC_SUCCESS;
        case TOC_OP_LOG_CAMERA:
            op->u.logcam.inverse = !op->u.logcam.inverse;
            return TOC_SUCCESS;
        case TOC_OP_MATRIX: {
            /* m is stored col-major; invert via row-major round-trip */
            float rm[16], inv[16], off[4], tmp[4];
            int r, c;
            for (r = 0; r < 4; ++r)
                for (c = 0; c < 4; ++c) rm[r * 4 + c] = op->u.matrix.m[c * 4 + r];
            if (!toc_inv4x4(rm, inv)) return TOC_ERROR_NONINVERTIBLE;
            for (i = 0; i < 4; ++i) off[i] = op->u.matrix.off[i];
            matvec4(inv, off, tmp);
            for (r = 0; r < 4; ++r) {
                for (c = 0; c < 4; ++c)
                    op->u.matrix.m[c * 4 + r] = inv[r * 4 + c];
                op->u.matrix.off[r] = -tmp[r];
            }
            return TOC_SUCCESS;
        }
        case TOC_OP_FIXEDFUNC:
            /* every style is an even/odd forward/inverse pair, so toggling the
             * low bit selects the inverse (PQ<->lin, HSV<->RGB, glow fwd<->inv). */
            op->u.fixedfunc.style ^= 1;
            return TOC_SUCCESS;
        case TOC_OP_ACES_OUTPUT:
            op->aces.inverse = !op->aces.inverse;
            return TOC_SUCCESS;
        case TOC_OP_CURVE:
            for (i = 0; i < 3; ++i) op->u.curve.rev[i] = !op->u.curve.rev[i];
            return TOC_SUCCESS;
        case TOC_OP_CDL:
            /* ASC CDL is analytically invertible (saturation preserves luma). */
            op->u.cdl.inverse = !op->u.cdl.inverse;
            return TOC_SUCCESS;
        case TOC_OP_LUT1D:
            return lut1d_invert(list, &op->lut1d);
        case TOC_OP_LUT3D:
            return lut3d_invert(list, op);
        default:
            return TOC_ERROR_NONINVERTIBLE;
    }
}

/* ---- recursive walk ------------------------------------------------------ */
static const toc_node *_Nullable find_cs(const toc_config *, const char *__null_terminated);
static toc_result emit_convert(const toc_config *, toc_op_list *, const toc_node *_Nullable,
                               const toc_node *_Nullable, int);
static int count_looks(const toc_node *_Nullable);
static toc_result apply_looks(const toc_config *, toc_op_list *, const toc_node *_Nullable,
                              const toc_node *_Nullable, int);
static const toc_node *_Nullable looks_end_space(const toc_config *, const toc_node *, int);
static toc_result emit_display_view(const toc_config *, toc_op_list *,
                                    const char *__null_terminated,
                                    const char *__null_terminated,
                                    const char *__null_terminated, int, int, int);
static int read_bool(const toc_node *, const char *__null_terminated, int *);

/* Hostile-config bounds: transform references (ColorSpaceTransform naming
 * itself, mutually-referencing colorspaces) are cyclic or exponential without
 * them. Real configs nest a handful of levels and load a few LUTs. */
#define TOC_MAX_WALK_DEPTH 64
#define TOC_MAX_FILE_LOADS 256
#define TOC_MAX_VIEW_LOOKS 256
#define TOC_MAX_WALK_STEPS 100000

static toc_result walk_node(const toc_config *cfg, toc_op_list *list,
                            const toc_node *_Nullable node, int invert);

static int proc_has_reader(const toc_config *cfg) { return toc_sc_cfg_has_reader(cfg); }

/* Read a FileTransform's LUT through the config's file-reader hook and lower
 * it into `list`. The reader's buffer (allocated with cfg->alloc) is freed
 * here whatever the loader returns. */

static toc_result walk(const toc_config *cfg, toc_op_list *list,
                       const toc_node *_Nullable node, int invert) {
    toc_result rc;
    if (list->build_depth >= TOC_MAX_WALK_DEPTH) return TOC_ERROR_PARSE;
    if (++list->build_steps > TOC_MAX_WALK_STEPS) return TOC_ERROR_PARSE;
    ++list->build_depth;
    rc = walk_node(cfg, list, node, invert);
    --list->build_depth;
    return rc;
}

/* No value: an empty scalar or YAML's null. */
int toc_is_null_node(const toc_node *n) {
    const char *_Nullable __null_terminated s;
    if (n->kind != TOC_NODE_SCALAR) return 0;
    s = pl_scalar(n);
    return !s || toc_strcmp(s, "") == 0 || toc_strcmp(s, "~") == 0 ||
           toc_strcmp(s, "null") == 0;
}

/* ---- every number must be readable --------------------------------------- */
/* The keys whose values are numbers, lists of numbers, or a map of those. */
static const char *__null_terminated const NUMBER_KEYS[] = {
    "matrix", "offset", "value", "gamma", "base", "log_side_slope", "logSideSlope",
    "log_side_offset", "logSideOffset", "lin_side_slope", "linSideSlope", "lin_side_offset",
    "linSideOffset", "lin_side_break", "linSideBreak", "linear_slope", "linearSlope",
    "slope", "power", "saturation", "sat", "min_in_value", "minInValue", "max_in_value",
    "maxInValue", "min_out_value", "minOutValue", "max_out_value", "maxOutValue", "params",
    "vars", "exposure", "contrast", "pivot", "log_exposure_step", "log_midway_gray",
    "brightness", "lift", "gain", "clamp", "s_contrast", "blacks", "shadows", "midtones",
    "highlights", "whites", "red", "green", "blue", "hue_hue", "hue_sat", "hue_lum",
    "lum_sat", "sat_sat", "lum_lum", "sat_lum", "hue_fx", "rgb", "master", "black", "white",
    "start", "center", "width", "control_points", "slopes"};

static int is_blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

/* Is all of the scalar one decimal number? toc_scan_float stops at the first
 * character it cannot use. */
static int is_number(const toc_node *_Nullable n) {
    const char *s = pl_scalar(n);
    int digits = 0;
    if (!s) return 0;
    {
        float ignored;
        if (toc_yaml_special_float(__null_terminated_to_indexable(s), toc_strlen(s),
                                   &ignored)) return 1;
    }
    while (is_blank(*s)) ++s;
    if (*s == '+' || *s == '-') ++s;
    for (; *s >= '0' && *s <= '9'; ++s) digits = 1;
    if (*s == '.') for (++s; *s >= '0' && *s <= '9'; ++s) digits = 1;
    if (!digits) return 0;
    if (*s == 'e' || *s == 'E') {
        ++s;
        if (*s == '+' || *s == '-') ++s;
        if (!(*s >= '0' && *s <= '9')) return 0;
        while (*s >= '0' && *s <= '9') ++s;
    }
    while (is_blank(*s)) ++s;
    return *s == 0;
}
/* An unreadable number is an error, as in OpenColorIO: it must not count as zero or
 * leave the default in place. */
static int numbers_ok(const toc_node *node, int nested) {
    size_t i, k;
    for (i = 0; i < sizeof(NUMBER_KEYS) / sizeof(NUMBER_KEYS[0]); ++i) {
        const toc_node *_Nullable v = pl_map_get(node, NUMBER_KEYS[i]);
        if (!v || toc_is_null_node(v)) continue;
        if (v->kind == TOC_NODE_SCALAR && !is_number(v)) return 0;
        for (k = 0; v->kind == TOC_NODE_SEQ && k < v->n_items; ++k)
            if (!is_number(toc_sc_node_item(v, k))) return 0;
        if (v->kind == TOC_NODE_MAP && !nested && !numbers_ok(v, 1)) return 0;
    }
    return 1;
}

/* The shape each key must have, as in OpenColorIO: a list of `count` numbers (any
 * length if 0, none if 1), or one number for all channels where `one` is set. An
 * empty tag stands for every transform. */
static const struct {
    const char *_Static __null_terminated tag;
    const char *_Static __null_terminated key;
    int count, one;
} NUMBER_SHAPES[] = {
    {"MatrixTransform", "matrix", 16, 0},
    {"MatrixTransform", "offset", 4, 0},
    {"ExponentTransform", "value", 4, 1},
    {"ExponentWithLinearTransform", "gamma", 4, 1},
    {"ExponentWithLinearTransform", "offset", 4, 1},
    {"CDLTransform", "slope", 3, 0},
    {"CDLTransform", "offset", 3, 0},
    {"CDLTransform", "power", 3, 0},
    {"CDLTransform", "saturation", 1, 1},
    {"CDLTransform", "sat", 1, 1},
    {"AllocationTransform", "vars", 0, 0},
    {"", "log_side_slope", 3, 1},
    {"", "logSideSlope", 3, 1},
    {"", "log_side_offset", 3, 1},
    {"", "logSideOffset", 3, 1},
    {"", "lin_side_slope", 3, 1},
    {"", "linSideSlope", 3, 1},
    {"", "lin_side_offset", 3, 1},
    {"", "linSideOffset", 3, 1},
    {"", "lin_side_break", 3, 1},
    {"", "linSideBreak", 3, 1},
    {"", "linear_slope", 3, 1},
    {"", "linearSlope", 3, 1},
    {"", "base", 1, 1},
    {"", "min_in_value", 1, 1},
    {"", "minInValue", 1, 1},
    {"", "max_in_value", 1, 1},
    {"", "maxInValue", 1, 1},
    {"", "min_out_value", 1, 1},
    {"", "minOutValue", 1, 1},
    {"", "max_out_value", 1, 1},
    {"", "maxOutValue", 1, 1},
    {"ExposureContrastTransform", "exposure", 1, 1},
    {"ExposureContrastTransform", "log_exposure_step", 1, 1},
    {"ExposureContrastTransform", "log_midway_gray", 1, 1},
    {"ExposureContrastTransform", "contrast", 1, 1},
    {"ExposureContrastTransform", "gamma", 1, 1},
    {"ExposureContrastTransform", "pivot", 1, 1},
};
static int shapes_ok(const toc_node *node, const char *__null_terminated tag) {
    size_t i;
    for (i = 0; i < sizeof(NUMBER_SHAPES) / sizeof(NUMBER_SHAPES[0]); ++i) {
        const toc_node *_Nullable v;
        int count = NUMBER_SHAPES[i].count;
        if (toc_strcmp(NUMBER_SHAPES[i].tag, "") != 0 &&
            toc_strcmp(NUMBER_SHAPES[i].tag, tag) != 0) continue;
        v = pl_map_get(node, NUMBER_SHAPES[i].key);
        if (!v || toc_is_null_node(v)) continue;
        if (v->kind == TOC_NODE_SCALAR ? !NUMBER_SHAPES[i].one
                                       : (v->kind != TOC_NODE_SEQ || count == 1 ||
                                          (count && v->n_items != (size_t)count)))
            return 0;
    }
    return 1;
}

static toc_result walk_node(const toc_config *cfg, toc_op_list *list,
                            const toc_node *_Nullable node, int invert) {
    const char *_Nullable __null_terminated tag;
    const toc_node *dir;
    int dir_inv = invert;
    toc_result rc;
    if (!node) return TOC_SUCCESS;
    tag = toc_sc_node_tag(node);
    dir = pl_map_get(node, "direction");
    if (dir) {
        const char *_Nullable __null_terminated ds = pl_scalar(dir);
        if (ds && toc_strcmp(ds, "inverse") == 0) dir_inv = !dir_inv;
    }
    /* Anything else without a tag is not a transform: an error, as in OCIO,
     * rather than a silent identity. */
    if (!tag) return toc_is_null_node(node) ? TOC_SUCCESS : TOC_ERROR_PARSE;

    if (toc_strcmp(tag, "GroupTransform") == 0) {
        const toc_node *ch = pl_map_get(node, "children");
        size_t i;
        if (!ch || toc_is_null_node(ch)) return TOC_SUCCESS;
        if (ch->kind != TOC_NODE_SEQ) return TOC_ERROR_PARSE;
        if (!dir_inv) {
            for (i = 0; i < ch->n_items; ++i) {
                rc = walk(cfg, list, toc_sc_node_item(ch, i), 0);
                if (!TOC_OK(rc)) return rc;
            }
        } else {
            for (i = ch->n_items; i-- > 0;) {
                rc = walk(cfg, list, toc_sc_node_item(ch, i), 1);
                if (!TOC_OK(rc)) return rc;
            }
        }
        return TOC_SUCCESS;
    }
    if (toc_strcmp(tag, "ColorSpaceTransform") == 0) {
        const char *_Nullable __null_terminated sn = pl_scalar(pl_map_get(node, "src"));
        const char *_Nullable __null_terminated dn = pl_scalar(pl_map_get(node, "dst"));
        const char *_Nullable __null_terminated sname;
        const char *_Nullable __null_terminated dname;
        const toc_node *src, *dst, *nt_src, *nt_dst;
        toc_result rc;
        int bypass = 1;
        if (!sn || !dn || !read_bool(node, "data_bypass", &bypass)) return TOC_ERROR_PARSE;
        /* OCIO swaps src/dst before lookup, then applies srcNamed forward and
         * dstNamed inverse, ignoring the color space on that side. */
        sname = dir_inv ? dn : sn;
        dname = dir_inv ? sn : dn;
        src = find_cs(cfg, sname);
        dst = find_cs(cfg, dname);
        nt_src = src ? NULL : toc_cfg_find_named_transform(cfg, sname);
        nt_dst = dst ? NULL : toc_cfg_find_named_transform(cfg, dname);
        if ((!src && !nt_src) || (!dst && !nt_dst)) return TOC_ERROR_NOT_FOUND;
        if (nt_src || nt_dst) {
            if (nt_src) {
                rc = walk(cfg, list, pl_map_get(nt_src, "transform"), 0);
                if (!TOC_OK(rc)) return rc;
            }
            if (nt_dst) {
                rc = walk(cfg, list, pl_map_get(nt_dst, "transform"), 1);
                if (!TOC_OK(rc)) return rc;
            }
            return TOC_SUCCESS;
        }
        return emit_convert(cfg, list, src, dst, bypass);
    }
    if (toc_strcmp(tag, "LookTransform") == 0) {
        const char *_Nullable __null_terminated sn = pl_scalar(pl_map_get(node, "src"));
        const char *_Nullable __null_terminated dn = pl_scalar(pl_map_get(node, "dst"));
        const toc_node *src, *dst;
        const toc_node *lk = pl_map_get(node, "looks");
        if (!sn || !dn) return TOC_ERROR_PARSE;
        src = find_cs(cfg, sn);
        dst = find_cs(cfg, dn);
        if (!src || !dst) return TOC_ERROR_NOT_FOUND;
        if (dir_inv) { const toc_node *t = src; src = dst; dst = t; }
        rc = apply_looks(cfg, list, lk, src, dir_inv);
        if (!TOC_OK(rc)) return rc;
        if (lk && count_looks(lk)) src = looks_end_space(cfg, lk, dir_inv);
        return emit_convert(cfg, list, src, dst, 1);
    }
    if (toc_strcmp(tag, "DisplayViewTransform") == 0) {
        const char *_Nullable __null_terminated src = pl_scalar(pl_map_get(node, "src"));
        const char *_Nullable __null_terminated dpy = pl_scalar(pl_map_get(node, "display"));
        const char *_Nullable __null_terminated view = pl_scalar(pl_map_get(node, "view"));
        int no_looks = 0, bypass = 1;
        if (!src || !dpy || !view || !read_bool(node, "looks_bypass", &no_looks) ||
            !read_bool(node, "data_bypass", &bypass))
            return TOC_ERROR_PARSE;
        return emit_display_view(cfg, list, src, dpy, view, dir_inv, no_looks, bypass);
    }
    if (toc_strcmp(tag, "FileTransform") == 0) {
        const char *_Nullable __null_terminated src =
            pl_scalar(pl_map_get(node, "src"));
        if (!src) return TOC_ERROR_PARSE;
        if (!proc_has_reader(cfg)) return TOC_ERROR_IO;
        if (++list->build_files > TOC_MAX_FILE_LOADS) return TOC_ERROR_PARSE;
        {
            size_t first = list->count, k;
            const char *_Nullable __null_terminated in =
                pl_scalar(pl_map_get(node, "interpolation"));
            rc = proc_load_file(cfg, list, src, dir_inv);
            /* FileTransform interpolation overrides the file's default, as in
             * OCIO: nearest | linear | tetrahedral | best (3D tetrahedral). */
            if (TOC_OK(rc) && in && toc_strcmp(in, "default") != 0) {
                int nearest = toc_strcmp(in, "nearest") == 0;
                int tetra = toc_strcmp(in, "tetrahedral") == 0 || toc_strcmp(in, "best") == 0;
                toc_op *ops = toc_sc_ops(list, toc_sc_op_count(list));
                for (k = first; k < list->count; ++k) {
                    toc_op *o = &ops[k];
                    if (o->kind == TOC_OP_LUT1D)
                        o->lut1d.interp = nearest ? TOC_INTERP_NEAREST : TOC_INTERP_LINEAR;
                    else if (o->kind == TOC_OP_LUT3D)
                        /* no 3D nearest kernel (CPU or GPU): use trilinear */
                        o->lut3d.interp = tetra ? TOC_INTERP_TETRAHEDRAL
                                                  : TOC_INTERP_TRILINEAR;
                }
            }
        }
        return rc;
    }
    if (toc_strcmp(tag, "BuiltinTransform") == 0) {
        const char *_Nullable __null_terminated style =
            pl_scalar(pl_map_get(node, "style"));
        if (!style) return TOC_ERROR_PARSE;
        return pl_builtin_expand(list, style, dir_inv);
    }
    if (!numbers_ok(node, 0) || !shapes_ok(node, tag)) return TOC_ERROR_PARSE;
    if (toc_strcmp(tag, "FixedFunctionTransform") == 0) {
        return pl_lower_fixedfunc(list, node, dir_inv);
    }
    return toc_lower_transform(cfg, list, node, dir_inv);
}

/* The colorspace a name or role stands for. */
static const toc_node *_Nullable find_cs(const toc_config *cfg,
                                         const char *__null_terminated name) {
    return pl_find_colorspace(cfg, pl_resolve_role(cfg, name));
}

/* A colorspace to its reference space, or from it. With `bypass`, a data colorspace is
 * left alone. */
static toc_result emit_ref(const toc_config *cfg, toc_op_list *list, const toc_node *cs,
                           int to_ref, int bypass) {
    const toc_node *t;
    int needinv = 0;
    if (bypass && pl_is_data(cs)) return TOC_SUCCESS;
    t = pl_cs_transform(cs, to_ref, &needinv);
    if (!t) return TOC_SUCCESS;
    return walk(cfg, list, t, needinv);
}

/* Reference domain of a colorspace: 1 = display-referred, 0 = scene-referred. */
static int cs_ref_domain(const toc_config *cfg, const toc_node *cs) {
    if (pl_map_get(cs, "to_display_reference") ||
        pl_map_get(cs, "from_display_reference"))
        return 1;
    if (pl_map_get(cs, "to_scene_reference") ||
        pl_map_get(cs, "from_scene_reference") ||
        pl_map_get(cs, "to_reference") ||
        pl_map_get(cs, "from_reference"))
        return 0;
    /* No explicit transform (the colorspace *is* a reference): classify by the
     * section it was declared in. */
    return pl_in_display_section(cfg, pl_scalar(pl_map_get(cs, "name")));
}

/* The transform of a ViewTransform from its reference space to the display reference
 * (want_from), or back; *inv says it must be inverted. */
static const toc_node *_Nullable vt_transform(const toc_node *vt, int want_from, int *inv) {
    int k;
    for (k = 0; k < 2; ++k) {
        const toc_node *t;
        *inv = k;
        if (want_from != k) {
            t = pl_map_get(vt, "from_scene_reference");
            if (!t) t = pl_map_get(vt, "from_reference");
            if (!t) t = pl_map_get(vt, "from_display_reference");
        } else {
            t = pl_map_get(vt, "to_scene_reference");
            if (!t) t = pl_map_get(vt, "to_reference");
            if (!t) t = pl_map_get(vt, "to_display_reference");
        }
        if (t) return t;
    }
    return NULL;
}
/* Whether a ViewTransform starts from the display reference. */
static int vt_is_display(const toc_node *vt) {
    return pl_map_get(vt, "from_display_reference") != NULL ||
           pl_map_get(vt, "to_display_reference") != NULL;
}
static toc_result emit_vt(const toc_config *cfg, toc_op_list *list, const toc_node *vt,
                          int want_from) {
    int inv = 0;
    const toc_node *t = vt_transform(vt, want_from, &inv);
    if (!t) return TOC_ERROR_UNSUPPORTED;
    return walk(cfg, list, t, inv);
}
/* Between the scene and the display reference (or back), through the default view
 * transform. */
static toc_result emit_bridge(const toc_config *cfg, toc_op_list *list, int to_scene) {
    const toc_node *vt = pl_default_view_transform(cfg);
    if (!vt || vt_is_display(vt)) return TOC_ERROR_UNSUPPORTED;
    return emit_vt(cfg, list, vt, !to_scene);
}

/* One colorspace to another, as OpenColorIO's BuildColorSpaceOps: nothing to do if they
 * are the same one or, with `bypass`, if either holds data. NULL stands for the scene
 * reference itself. */
static toc_result emit_convert(const toc_config *cfg, toc_op_list *list,
                               const toc_node *_Nullable src,
                               const toc_node *_Nullable dst, int bypass) {
    int ds = src ? cs_ref_domain(cfg, src) : 0, dd = dst ? cs_ref_domain(cfg, dst) : 0;
    toc_result rc = TOC_SUCCESS;
    if (src == dst) return TOC_SUCCESS;
    if (bypass && ((src && pl_is_data(src)) || (dst && pl_is_data(dst)))) return TOC_SUCCESS;
    if (src) rc = emit_ref(cfg, list, src, 1, bypass);
    if (TOC_OK(rc) && ds != dd) rc = emit_bridge(cfg, list, ds);
    if (TOC_OK(rc) && dst) rc = emit_ref(cfg, list, dst, 0, bypass);
    return rc;
}

/* A boolean key; *out keeps its default when the key is absent. 0 = not a boolean. */
static int read_bool(const toc_node *node, const char *__null_terminated key, int *out) {
    const toc_node *v = pl_map_get(node, key);
    const char *_Nullable __null_terminated s;
    if (!v || toc_is_null_node(v)) return 1;
    s = pl_scalar(v);
    if (!s) return 0;
    if (toc_style_is(s, "true") || toc_style_is(s, "yes") || toc_style_is(s, "on") ||
        toc_style_is(s, "y")) { *out = 1; return 1; }
    if (toc_style_is(s, "false") || toc_style_is(s, "no") || toc_style_is(s, "off") ||
        toc_style_is(s, "n")) { *out = 0; return 1; }
    return 0;
}

/* Look token scanning over a byte span [start, start + len) of a `looks` scalar,
 * so a `|` option can be selected without building a temporary YAML node. */
static int view_looks_next_v(const toc_node *lk, size_t start, size_t len,
                             size_t *pos, size_t *tok_start, size_t *tok_len,
                             int *inverse) {
    const char *s = toc_sc_looks_bytes(lk, start + len);
    return toc_cfg_view_looks_next_in(s + start, len, pos, tok_start, tok_len, inverse);
}

static int count_looks_v(const toc_node *lk, size_t start, size_t len) {
    size_t pos = 0, ts = 0, tl = 0;
    int inv, k = 0;
    if (!lk || !len) return 0;
    while (k <= TOC_MAX_VIEW_LOOKS &&
           view_looks_next_v(lk, start, len, &pos, &ts, &tl, &inv))
        ++k;
    return k;
}

/* The look at `index` of a `looks` span, NULL if the config has none by that
 * name, and whether it is to be inverted (`-name`). */
static const toc_node *_Nullable look_at_v(const toc_config *cfg, const toc_node *lk,
                                           size_t start, size_t len, int index,
                                           int *inverse) {
    size_t pos = 0, ts = 0, tl = 0;
    const char *s = toc_sc_looks_bytes(lk, start + len);
    while (view_looks_next_v(lk, start, len, &pos, &ts, &tl, inverse))
        if (index-- == 0)
            return toc_cfg_find_look_span(cfg, s + start + ts, tl);
    return NULL;
}
/* The process space of a look, NULL for the scene reference if it names none; 0 = no
 * such colorspace. */
static const toc_node *_Nullable look_space(const toc_config *cfg, const toc_node *look,
                                            int *ok) {
    const char *_Nullable __null_terminated ps = pl_scalar(pl_map_get(look, "process_space"));
    const toc_node *cs;
    *ok = 1;
    if (!ps) return NULL;
    cs = find_cs(cfg, ps);
    *ok = cs != NULL;
    return cs;
}
static toc_op_list *_Owned _Nullable new_list(const toc_allocator *a);

/* Pick the first `|`-separated look option whose file dependencies load, as
 * OpenColorIO's BuildLookOps does: only missing-file (IO) errors try the next. */
static toc_result apply_looks_selected_v(const toc_config *cfg, toc_op_list *list,
                                         const toc_node *lk, size_t st, size_t ln,
                                         const toc_node *_Nullable start_cs, int invert);
static toc_result select_looks_option(const toc_config *cfg, const toc_node *lk,
                                      int invert, size_t *opt_start,
                                      size_t *opt_len) {
    const char *s = pl_scalar(lk);
    size_t n = s ? toc_strlen(s) : 0;
    size_t nopt = toc_cfg_looks_num_options(lk, n), o;
    *opt_start = 0;
    *opt_len = n;
    if (nopt <= 1) return TOC_SUCCESS;
    for (o = 0; o < nopt; ++o) {
        toc_op_list *_Owned _Nullable trial;
        toc_result rc;
        size_t st = 0, ln = 0;
        toc_cfg_looks_option(lk, n, o, &st, &ln);
        trial = new_list(&cfg->alloc);
        if (!trial) return TOC_ERROR_OUT_OF_MEMORY;
        rc = apply_looks_selected_v(cfg, trial, lk, st, ln, NULL, invert);
        proc_list_free(trial);
        if (TOC_OK(rc) || rc != TOC_ERROR_IO) {
            *opt_start = st;
            *opt_len = ln;
            return rc;
        }
    }
    return TOC_ERROR_IO;
}

static int count_looks(const toc_node *_Nullable lk) {
    size_t n = lk ? (pl_scalar(lk) ? toc_strlen(pl_scalar(lk)) : 0) : 0;
    return count_looks_v(lk, 0, n);
}

static const toc_node *_Nullable looks_end_space(const toc_config *cfg, const toc_node *lk,
                                                 int invert) {
    int inv = 0, ok;
    size_t st = 0, ln = 0;
    const toc_node *look;
    if (!TOC_OK(select_looks_option(cfg, lk, invert, &st, &ln))) return NULL;
    look = look_at_v(cfg, lk, st, ln, invert ? 0 : count_looks_v(lk, st, ln) - 1, &inv);
    return look ? look_space(cfg, look, &ok) : NULL;
}

/* Apply the looks in order, starting in colorspace `start_cs`; the inverse
 * runs them backwards. Each one converts to its process space first. */
static toc_result apply_looks_selected_v(const toc_config *cfg, toc_op_list *list,
                                         const toc_node *lk, size_t st, size_t ln,
                                         const toc_node *_Nullable start_cs, int invert) {
    int n = count_looks_v(lk, st, ln), i;
    if (!lk) return TOC_SUCCESS;
    if (n > TOC_MAX_VIEW_LOOKS) return TOC_ERROR_PARSE;
    for (i = 0; i < n; ++i) {
        int inv = 0, tinv = 0, ok;
        const toc_node *look = look_at_v(cfg, lk, st, ln,
                                         invert ? n - 1 - i : i, &inv);
        const toc_node *t, *u, *ps;
        toc_result rc;
        if (!look) return TOC_ERROR_NOT_FOUND;
        if (++list->build_steps > TOC_MAX_WALK_STEPS) return TOC_ERROR_PARSE;
        if (invert) inv = !inv;
        ps = look_space(cfg, look, &ok);
        if (!ok) return TOC_ERROR_NOT_FOUND;
        if (i == 0) {
            rc = emit_convert(cfg, list, start_cs, ps, 1);
        } else { /* from where the last look ended */
            int pinv = 0;
            const toc_node *prev = look_at_v(cfg, lk, st, ln,
                                             invert ? n - i : i - 1, &pinv);
            if (!prev) return TOC_ERROR_NOT_FOUND;
            rc = emit_convert(cfg, list, look_space(cfg, prev, &ok), ps, 1);
        }
        if (!TOC_OK(rc)) return rc;
        /* Without the transform for this direction, invert the other one. */
        t = pl_map_get(look, "transform");
        u = pl_map_get(look, "inverse_transform");
        if (t && toc_is_null_node(t)) t = NULL;
        if (u && toc_is_null_node(u)) u = NULL;
        if (inv) { const toc_node *w = t; t = u; u = w; }
        if (!t) { t = u; tinv = 1; }
        if (t) rc = walk(cfg, list, t, tinv);
        if (!TOC_OK(rc)) return rc;
    }
    return TOC_SUCCESS;
}

static toc_result apply_looks(const toc_config *cfg, toc_op_list *list,
                              const toc_node *_Nullable lk,
                              const toc_node *_Nullable start_cs, int invert) {
    size_t st = 0, ln = 0;
    toc_result rc;
    if (!lk) return TOC_SUCCESS;
    rc = select_looks_option(cfg, lk, invert, &st, &ln);
    if (!TOC_OK(rc)) return rc;
    return apply_looks_selected_v(cfg, list, lk, st, ln, start_cs, invert);
}

/* A fresh, empty op list from `a` (NULL when out of memory). */
static toc_op_list *_Owned _Nullable new_list(const toc_allocator *a) {
    toc_op_list *_Owned _Nullable l = new_list_raw(a);
    if (!l) return NULL;
    l->alloc = *a;
    return _Take(l);
}
static const toc_allocator *_Static proc_default_allocator(void) {
    return toc_default_allocator();
}
static const toc_node *_Nullable proc_cfg_root(const toc_config *cfg) {
    return toc_sc_cfg_root(cfg);
}

/* Whether matrix op b undoes matrix op a, to within float rounding. Pairs with
 * offsets are left alone. */
static int matrices_cancel(const toc_op *a, const toc_op *b) {
    int r, c, k;
    for (k = 0; k < 4; ++k)
        if (a->u.matrix.off[k] != 0.0f || b->u.matrix.off[k] != 0.0f) return 0;
    for (c = 0; c < 4; ++c)
        for (r = 0; r < 4; ++r) {
            double d = r == c ? -1.0 : 0.0;
            for (k = 0; k < 4; ++k)
                d += (double)b->u.matrix.m[k * 4 + r] *
                     (double)a->u.matrix.m[c * 4 + k];
            if (!(d <= 1e-6 && d >= -1e-6)) return 0;
        }
    return 1;
}

/* Drop neighbouring matrices that undo each other, as OCIO's optimizer does.
 * Every conversion goes through the reference space, so X -> ref -> X is common;
 * applying both rounds twice, and with channels many orders of magnitude apart
 * (ACEScct above 1) that error swamps the smaller ones. */
static void cancel_matrix_pairs(toc_op_list *list) {
    size_t i, w = 0, n = toc_sc_op_count(list);
    toc_op *ops;
    if (n < 2) return;
    ops = toc_sc_ops(list, n);
    for (i = 0; i < n; ++i) {
        if (w > 0 && ops[i].kind == TOC_OP_MATRIX &&
            ops[w - 1].kind == TOC_OP_MATRIX &&
            matrices_cancel(&ops[w - 1], &ops[i])) {
            --w;
            continue;
        }
        if (w != i) ops[w] = ops[i];
        ++w;
    }
    toc_sc_op_list_set_count(list, w);
}

toc_op_list *_Owned _Nullable toc_processor_colorspaces_new(
    const toc_config *cfg, const char *__null_terminated src,
    const char *__null_terminated dst, const toc_allocator *_Nullable a,
    toc_result *out_rc) {
    toc_op_list *_Owned _Nullable list;
    toc_result rc;
    list = new_list(a ? a : proc_default_allocator());
    if (!list) { *out_rc = TOC_ERROR_OUT_OF_MEMORY; return NULL; }
    {
        const toc_node *s = find_cs(cfg, src), *d = find_cs(cfg, dst);
        rc = s && d ? emit_convert(cfg, list, s, d, 1) : TOC_ERROR_NOT_FOUND;
    }
    *out_rc = rc;
    if (!TOC_OK(rc)) {
        proc_list_free(list);
        return NULL;
    }
    cancel_matrix_pairs(list);
    return list;
}

/* A display's view by name, through `shared_views` where it refers there. */
static const toc_node *_Nullable find_view(const toc_config *cfg,
                                           const char *__null_terminated display,
                                           const char *__null_terminated view) {
    const toc_node *_Nullable d, *_Nullable views, *_Nullable vnode;
    const toc_node *_Nullable root = proc_cfg_root(cfg);
    size_t i;
    d = pl_map_get(root, "displays");
    views = d ? pl_map_get(d, display) : NULL;
    if (!views || views->kind != TOC_NODE_SEQ) return NULL;
    vnode = NULL;
    for (i = 0; i < views->n_items && !vnode; ++i) {
        const toc_node *_Nullable it = toc_sc_node_item(views, i);
        if (!it) continue; /* never: i < n_items */
        if (it->kind == TOC_NODE_SEQ) {
            /* `!<Views> [name, ...]` references views defined in shared_views. */
            size_t j;
            for (j = 0; j < it->n_items; ++j) {
                const char *_Nullable __null_terminated nm =
                    pl_scalar(toc_sc_node_item(it, j));
                if (nm && toc_strcmp(nm, view) == 0) {
                    const toc_node *_Nullable sv = pl_map_get(root, "shared_views");
                    size_t k;
                    if (sv && sv->kind == TOC_NODE_SEQ)
                        for (k = 0; k < sv->n_items; ++k) {
                            const toc_node *_Nullable svk = toc_sc_node_item(sv, k);
                            const char *_Nullable __null_terminated svn = pl_scalar(
                                pl_map_get(svk, "name"));
                            if (svn && toc_strcmp(svn, view) == 0) {
                                vnode = svk;
                                break;
                            }
                        }
                    break;
                }
            }
        } else {
            const char *_Nullable __null_terminated vn =
                pl_scalar(pl_map_get(it, "name"));
            if (vn && toc_strcmp(vn, view) == 0) vnode = it;
        }
    }
    return vnode;
}

/* A colorspace to a view, or back, as OpenColorIO's BuildDisplayOps.
 * Simple view: src -> [looks] -> colorspace
 * With a view transform: src -> [looks] -> reference -> view transform -> [display_colorspace] */
static toc_result emit_display_view(const toc_config *cfg, toc_op_list *list,
                                    const char *__null_terminated src,
                                    const char *__null_terminated display,
                                    const char *__null_terminated view, int invert,
                                    int no_looks, int bypass) {
    const toc_node *vnode = find_view(cfg, display, view);
    const toc_node *cs = find_cs(cfg, src);
    const toc_node *vt = NULL, *nt_vt = NULL, *nt_dcs = NULL;
    const toc_node *looks, *cur, *dcs = NULL;
    const char *_Nullable __null_terminated name;
    const char *_Nullable __null_terminated vt_name;
    toc_result rc = TOC_SUCCESS;
    int dom, n;
    if (!vnode || !cs) return TOC_ERROR_NOT_FOUND;
    vt_name = pl_scalar(pl_map_get(vnode, "view_transform"));
    name = pl_scalar(pl_map_get(vnode, "colorspace"));
    if (!name && !vt_name) return TOC_ERROR_UNSUPPORTED;
    if (!name) name = pl_scalar(pl_map_get(vnode, "display_colorspace"));
    if (vt_name) {
        vt = pl_find_view_transform(cfg, vt_name);
        if (!vt) nt_vt = toc_cfg_find_named_transform(cfg, vt_name);
        if (!vt && !nt_vt) return TOC_ERROR_NOT_FOUND;
    }
    if (name) {
        /* the token means "the display's own colorspace" */
        if (toc_strcmp(name, "<USE_DISPLAY_NAME>") == 0) dcs = find_cs(cfg, display);
        else dcs = find_cs(cfg, name);
        if (!dcs && !vt && !nt_vt) {
            nt_dcs = toc_cfg_find_named_transform(cfg, name);
            if (!nt_dcs) return TOC_ERROR_NOT_FOUND;
        } else if (!dcs && (vt || nt_vt)) {
            return TOC_ERROR_NOT_FOUND;
        }
    }
    /* data is never color-managed */
    if (bypass && (pl_is_data(cs) || (dcs && pl_is_data(dcs)))) return TOC_SUCCESS;
    looks = no_looks ? NULL : pl_map_get(vnode, "looks");
    n = count_looks(looks);
    cur = cs;
    if (looks && n) cur = looks_end_space(cfg, looks, 0);
    dom = cur ? cs_ref_domain(cfg, cur) : 0;
    if (!invert) {
        rc = apply_looks(cfg, list, looks, cs, 0);
        if (!TOC_OK(rc)) return rc;
        if (!vt && !nt_vt)
            return nt_dcs ? walk(cfg, list, pl_map_get(nt_dcs, "transform"), 0)
                          : emit_convert(cfg, list, cur, dcs, bypass);
        if (nt_vt) {
            rc = walk(cfg, list, pl_map_get(nt_vt, "transform"), 0);
            if (TOC_OK(rc) && dcs) rc = emit_ref(cfg, list, dcs, 0, bypass);
            return rc;
        }
        if (cur) rc = emit_ref(cfg, list, cur, 1, bypass);
        if (TOC_OK(rc) && vt && dom != vt_is_display(vt)) rc = emit_bridge(cfg, list, dom);
        if (TOC_OK(rc) && vt) rc = emit_vt(cfg, list, vt, 1);
        if (TOC_OK(rc) && dcs) rc = emit_ref(cfg, list, dcs, 0, bypass);
        return rc;
    }
    if (!vt && !nt_vt) {
        rc = nt_dcs ? walk(cfg, list, pl_map_get(nt_dcs, "transform"), 1)
                    : emit_convert(cfg, list, dcs, cur, bypass);
    } else if (nt_vt) {
        if (dcs) rc = emit_ref(cfg, list, dcs, 1, bypass);
        if (TOC_OK(rc)) rc = walk(cfg, list, pl_map_get(nt_vt, "transform"), 1);
        if (TOC_OK(rc) && cur) rc = emit_ref(cfg, list, cur, 0, bypass);
    } else {
        if (dcs) rc = emit_ref(cfg, list, dcs, 1, bypass);
        if (TOC_OK(rc) && vt) rc = emit_vt(cfg, list, vt, 0);
        if (TOC_OK(rc) && vt && dom != vt_is_display(vt)) rc = emit_bridge(cfg, list, !dom);
        if (TOC_OK(rc) && cur) rc = emit_ref(cfg, list, cur, 0, bypass);
    }
    if (!TOC_OK(rc) || !looks || !n) return rc;
    rc = apply_looks(cfg, list, looks, cur, 1);
    if (!TOC_OK(rc)) return rc;
    return emit_convert(cfg, list, looks_end_space(cfg, looks, 1), cs, bypass);
}

toc_op_list *_Owned _Nullable toc_processor_display_view_new(
    const toc_config *cfg, const char *__null_terminated src_cs,
    const char *__null_terminated display, const char *__null_terminated view,
    const toc_allocator *_Nullable a, toc_result *out_rc) {
    toc_op_list *_Owned _Nullable list = new_list(a ? a : proc_default_allocator());
    toc_result rc;
    if (!list) { *out_rc = TOC_ERROR_OUT_OF_MEMORY; return NULL; }
    rc = emit_display_view(cfg, list, src_cs, display, view, 0, 0, 1);
    *out_rc = rc;
    if (!TOC_OK(rc)) {
        proc_list_free(list);
        return NULL;
    }
    cancel_matrix_pairs(list);
    return list;
}
