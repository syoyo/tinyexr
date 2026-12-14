/*
 * tocio - CPU interpreter (scalar reference). Walks the op list applying each
 * op to interleaved float RGB(A). SSE2/AVX2 kernels (later) must match these.
 *
 * Op math reimplemented from OpenColorIO (BSD-3-Clause).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_lut.h"
#include "toc_interp.h"

/* The scalar matrix/range kernels here are the bit-exact reference the SIMD
 * tiers (SSE2/NEON) must reproduce. Disable FP contraction so the compiler
 * cannot fuse a*b+c into an FMA: on aarch64 it otherwise emits fmla here (and
 * in the NEON kernels), and the two contraction patterns diverge, breaking the
 * bit-exact parity test. x86-64 has no baseline packed FMA so it was unaffected.
 * The OFF state is enforced by -ffp-contract=no in the Makefile, so the pragma
 * is intentionally omitted here — GCC's C11 pedantic mode does not recognize it. */

static float clampf(float x, float lo, float hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

/* ---- per-pixel kernels (operate on up to 4 interleaved floats) ----------- */

static void k_matrix(const toc_op *op, float *__counted_by(ch) px, int ch) {
    const float *m = op->u.matrix.m, *o = op->u.matrix.off;
    float r = px[0], g = px[1], b = px[2];
    float a = (ch == 4) ? px[3] : 1.0f;
    px[0] = m[0] * r + m[4] * g + m[8] * b + m[12] * a + o[0];
    px[1] = m[1] * r + m[5] * g + m[9] * b + m[13] * a + o[1];
    px[2] = m[2] * r + m[6] * g + m[10] * b + m[14] * a + o[2];
    if (ch == 4) px[3] = m[3] * r + m[7] * g + m[11] * b + m[15] * a + o[3];
}

static void k_range(const toc_op *op, float *__counted_by(ch) px, int ch) {
    int c;
    for (c = 0; c < ch; ++c) {
        float v = px[c] * op->u.range.scale[c] + op->u.range.offset[c];
        if (op->u.range.clamp_lo && v < op->u.range.min[c]) v = op->u.range.min[c];
        if (op->u.range.clamp_hi && v > op->u.range.max[c]) v = op->u.range.max[c];
        px[c] = v;
    }
}

static void k_exponent(const toc_op *op, float *__counted_by(ch) px, int ch) {
    int c, mir = op->u.exponent.mirror;
    for (c = 0; c < ch; ++c) {
        float x = px[c];
        if (mir) {
            float s = x < 0.0f ? -1.0f : 1.0f;
            px[c] = s * toc_powf(x < 0.0f ? -x : x, op->u.exponent.e[c]);
        } else {
            px[c] = toc_powf(x > 0.0f ? x : 0.0f, op->u.exponent.e[c]);
        }
    }
}

static void k_exp_linear(const toc_op *op, float *__counted_by(ch) px, int ch) {
    int c, n = ch < 3 ? ch : 3, mir = op->u.exp_linear.mirror;
    for (c = 0; c < n; ++c) {
        float x = px[c], s = 1.0f;
        float scale = op->u.exp_linear.scale[c];
        float off = op->u.exp_linear.offset[c];
        float g = op->u.exp_linear.gamma[c];
        float brk = op->u.exp_linear.breakpoint[c];
        float slope = op->u.exp_linear.slope[c];
        if (mir && x < 0.0f) { s = -1.0f; x = -x; } /* odd extension for x<0 */
        if (!op->u.exp_linear.inverse) {
            px[c] = s * ((x > brk) ? toc_powf(x * scale + off, g) : x * slope);
        } else {
            float ybrk = brk * slope; /* y at the breakpoint */
            px[c] = s * ((x > ybrk) ? (toc_powf(x, 1.0f / g) - off) / scale
                                    : x / slope);
        }
    }
}

static void k_log(const toc_op *op, float *__counted_by(ch) px, int ch) {
    int c, n = ch < 3 ? ch : 3;
    float lb = toc_log2f(op->u.log.base);
    for (c = 0; c < n; ++c) {
        float x = px[c];
        if (!op->u.log.inverse) {
            /* lin -> log: ls * log_base(lns*x + lno) + lo */
            float a = op->u.log.lin_slope[c] * x + op->u.log.lin_offset[c];
            float l = toc_log2f(a > 0.0f ? a : 1.1754944e-38f) / lb;
            px[c] = op->u.log.log_slope[c] * l + op->u.log.log_offset[c];
        } else {
            /* log -> lin: (base^((y-lo)/ls) - lno) / lns */
            float e = (x - op->u.log.log_offset[c]) / op->u.log.log_slope[c];
            float p = toc_raisef(op->u.log.base, e);
            px[c] = (p - op->u.log.lin_offset[c]) / op->u.log.lin_slope[c];
        }
    }
}

static void k_cdl(const toc_op *op, float *__counted_by(ch) px, int ch) {
    float v[3];
    float luma;
    int c;
    const float *L = op->u.cdl.luma;
    float lr = L[0], lg = L[1], lb = L[2];
    if (lr == 0.0f && lg == 0.0f && lb == 0.0f) {
        lr = 0.2126f; lg = 0.7152f; lb = 0.0722f;
    }
    if (!op->u.cdl.inverse) {
        /* forward ASC CDL: slope/offset -> power -> saturation about luma. */
        for (c = 0; c < 3; ++c) {
            float x = px[c] * op->u.cdl.slope[c] + op->u.cdl.offset[c];
            if (op->u.cdl.clamp) x = clampf(x, 0.0f, 1.0f);
            if (x >= 0.0f) x = toc_powf(x, op->u.cdl.power[c]);
            /* else: leave negative as-is when not clamped */
            v[c] = x;
        }
        luma = lr * v[0] + lg * v[1] + lb * v[2];
        for (c = 0; c < 3; ++c) {
            float x = luma + op->u.cdl.saturation * (v[c] - luma);
            if (op->u.cdl.clamp) x = clampf(x, 0.0f, 1.0f);
            px[c] = x;
        }
    } else {
        /* inverse: saturation preserves luma, so luma = dot(out); undo in
         * reverse order (saturation -> power -> slope/offset). */
        float sat = op->u.cdl.saturation;
        luma = lr * px[0] + lg * px[1] + lb * px[2];
        for (c = 0; c < 3; ++c) {
            float x = luma + (sat != 0.0f ? (px[c] - luma) / sat : 0.0f);
            float s = op->u.cdl.slope[c];
            if (op->u.cdl.clamp) x = clampf(x, 0.0f, 1.0f);
            if (x >= 0.0f) x = toc_powf(x, 1.0f / op->u.cdl.power[c]);
            px[c] = (x - op->u.cdl.offset[c]) / (s != 0.0f ? s : 1.0f);
        }
    }
    (void)ch;
}

static void k_logcam(const toc_op *op, float *__counted_by(ch) px, int ch) {
    int c, n = ch < 3 ? ch : 3;
    float lb = toc_log2f(op->u.logcam.base);
    for (c = 0; c < n; ++c) {
        float x = px[c];
        if (!op->u.logcam.inverse) {
            /* lin -> log with a linear segment below the breakpoint */
            if (x <= op->u.logcam.lin_break[c]) {
                px[c] = op->u.logcam.linear_slope[c] * x +
                        op->u.logcam.linear_offset[c];
            } else {
                float a =
                    op->u.logcam.lin_slope[c] * x + op->u.logcam.lin_offset[c];
                float l = toc_log2f(a > 0.0f ? a : 1.1754944e-38f) / lb;
                px[c] = op->u.logcam.log_slope[c] * l +
                        op->u.logcam.log_offset[c];
            }
        } else {
            float ybrk = op->u.logcam.linear_slope[c] *
                             op->u.logcam.lin_break[c] +
                         op->u.logcam.linear_offset[c];
            if (x <= ybrk) {
                px[c] = (x - op->u.logcam.linear_offset[c]) /
                        op->u.logcam.linear_slope[c];
            } else {
                float e = (x - op->u.logcam.log_offset[c]) /
                          op->u.logcam.log_slope[c];
                float p = toc_raisef(op->u.logcam.base, e);
                px[c] =
                    (p - op->u.logcam.lin_offset[c]) / op->u.logcam.lin_slope[c];
            }
        }
    }
}

/* ---- scalar batch reference kernels (vtbl defaults) ---------------------- */
/* __counted_by on the definitions (the toc_internal.h prototypes carry no
 * bounds): m holds 16 floats, the 4-vectors 4, rgba npix*ch floats. */
void toc_matrix_batch_scalar(const float *__counted_by(16) m,
                             const float *__counted_by(4) off,
                             float *__counted_by(npix * (size_t)ch) rgba,
                             size_t npix, int ch) {
    toc_op tmp;
    size_t i;
    toc_interp_op_init(&tmp);
    tmp.kind = TOC_OP_MATRIX;
    memcpy(tmp.u.matrix.m, m, 16 * sizeof(float));
    memcpy(tmp.u.matrix.off, off, 4 * sizeof(float));
    for (i = 0; i < npix; ++i) k_matrix(&tmp, rgba + i * (size_t)ch, ch);
}
void toc_range_batch_scalar(const float *__counted_by(4) scale,
                            const float *__counted_by(4) offset,
                            const float *__counted_by(4) vmin,
                            const float *__counted_by(4) vmax, int clamp_lo,
                            int clamp_hi,
                            float *__counted_by(npix * (size_t)ch) rgba,
                            size_t npix, int ch) {
    toc_op tmp;
    size_t i;
    toc_interp_op_init(&tmp);
    tmp.kind = TOC_OP_RANGE;
    memcpy(tmp.u.range.scale, scale, 4 * sizeof(float));
    memcpy(tmp.u.range.offset, offset, 4 * sizeof(float));
    memcpy(tmp.u.range.min, vmin, 4 * sizeof(float));
    memcpy(tmp.u.range.max, vmax, 4 * sizeof(float));
    tmp.u.range.clamp_lo = clamp_lo;
    tmp.u.range.clamp_hi = clamp_hi;
    for (i = 0; i < npix; ++i) k_range(&tmp, rgba + i * (size_t)ch, ch);
}

/* Scalar batch references for the transcendental ops: the bit-exact source of
 * truth the NEON tier must reproduce. Each just walks the buffer per pixel. */
void toc_exponent_batch_scalar(const toc_op *op,
                               float *__counted_by(npix * (size_t)ch) rgba,
                               size_t npix, int ch) {
    size_t i;
    for (i = 0; i < npix; ++i) k_exponent(op, rgba + i * (size_t)ch, ch);
}
void toc_log_batch_scalar(const toc_op *op,
                          float *__counted_by(npix * (size_t)ch) rgba,
                          size_t npix, int ch) {
    size_t i;
    for (i = 0; i < npix; ++i) k_log(op, rgba + i * (size_t)ch, ch);
}
void toc_logcam_batch_scalar(const toc_op *op,
                             float *__counted_by(npix * (size_t)ch) rgba,
                             size_t npix, int ch) {
    size_t i;
    for (i = 0; i < npix; ++i) k_logcam(op, rgba + i * (size_t)ch, ch);
}
void toc_explin_batch_scalar(const toc_op *op,
                             float *__counted_by(npix * (size_t)ch) rgba,
                             size_t npix, int ch) {
    size_t i;
    for (i = 0; i < npix; ++i) k_exp_linear(op, rgba + i * (size_t)ch, ch);
}
void toc_cdl_batch_scalar(const toc_op *op,
                          float *__counted_by(npix * (size_t)ch) rgba,
                          size_t npix, int ch) {
    size_t i;
    for (i = 0; i < npix; ++i) k_cdl(op, rgba + i * (size_t)ch, ch);
}

/* ---- SIMD dispatch table ------------------------------------------------- */
/* toc_simd itself (scalar defaults) is defined in toc_interp_table.c. Audited:
 * the __unsafe functions below only store kernel addresses into it; every
 * kernel's definition carries the bounds its callers pass (m 16 floats, the
 * 4-vectors 4, rgba npix*ch), and the only caller is batch_op below. They run
 * from toc_simd_init / toc_simd_force, before the table is shared. */
__unsafe static void simd_set_scalar(void) {
    toc_simd.matrix = toc_matrix_batch_scalar;
    toc_simd.range = toc_range_batch_scalar;
    toc_simd.exponent = toc_exponent_batch_scalar;
    toc_simd.log_ = toc_log_batch_scalar;
    toc_simd.log_camera = toc_logcam_batch_scalar;
    toc_simd.exp_linear = toc_explin_batch_scalar;
    toc_simd.cdl = toc_cdl_batch_scalar;
}

/* level 1: SSE2 / NEON; level 2: AVX2 range when the CPU has it. */
__unsafe static void simd_set_level(int level) {
#if defined(TOC_X86)
    if (level >= 1) {
        toc_simd.matrix = toc_matrix_batch_sse2;
        toc_simd.range = toc_range_batch_sse2;
    }
    if (level >= 2 && toc_cpu_has_avx2()) toc_simd.range = toc_range_batch_avx2;
#elif defined(TOC_NEON)
    if (level >= 1) {
        toc_simd.matrix = toc_matrix_batch_neon;
        toc_simd.range = toc_range_batch_neon;
        toc_simd.exponent = toc_exponent_batch_neon;
        toc_simd.log_ = toc_log_batch_neon;
        toc_simd.log_camera = toc_logcam_batch_neon;
        toc_simd.exp_linear = toc_explin_batch_neon;
        toc_simd.cdl = toc_cdl_batch_neon;
    }
#else
    (void)level;
#endif
}

void toc_simd_force(int level) {
    simd_set_scalar();
    simd_set_level(level);
}

/* Set once by the first toc_apply; a later racing call stores the same
 * kernel addresses. */
__unsafe static int simd_done = 0;

void toc_simd_init(void) {
    if (simd_done) return;
    /* SSE2 (x86-64) / NEON (aarch64) are baseline; AVX2 range when present. */
    simd_set_level(2);
    simd_done = 1;
}

/* toc_aces2_apply_pixel (toc_aces2.c) has only its legacy prototype. Audited:
 * it reads/writes px[0..2] (callers pass ch 3 or 4) and frees nothing. */
__unsafe static void aces2_pixel(const toc_op *op, float *__counted_by(ch) px,
                                 int ch) {
    toc_aces2_apply_pixel(op, px, ch);
}

/* Apply one op to a single pixel (the JIT calls this for ops it does not
 * inline; also the per-pixel fallback for the batch path). px holds ch
 * floats. */
void toc_apply_op_pixel(const toc_op *op, float *__counted_by(ch) px, int ch) {
    switch (op->kind) {
        case TOC_OP_MATRIX: k_matrix(op, px, ch); break;
        case TOC_OP_RANGE: k_range(op, px, ch); break;
        case TOC_OP_EXPONENT: k_exponent(op, px, ch); break;
        case TOC_OP_EXP_LINEAR: k_exp_linear(op, px, ch); break;
        case TOC_OP_LOG: k_log(op, px, ch); break;
        case TOC_OP_LOG_CAMERA: k_logcam(op, px, ch); break;
        case TOC_OP_CDL: k_cdl(op, px, ch); break;
        case TOC_OP_LUT1D: toc_lut1d_apply_pixel(op, px, ch); break;
        case TOC_OP_LUT3D: toc_lut3d_apply_pixel(op, px, ch); break;
        case TOC_OP_FIXEDFUNC: toc_fixedfunc_apply_pixel(op, px, ch); break;
        case TOC_OP_ACES_OUTPUT: aces2_pixel(op, px, ch); break;
        case TOC_OP_NOOP:
        default: break;
    }
}

/* Calls through the dispatch table. Audited: each passes the bounds the
 * kernels' definitions declare (the op's 16/4-float arrays, rgba npix*ch). */
__unsafe static void simd_matrix(const toc_op *op,
                                 float *__counted_by(npix * (size_t)ch) rgba,
                                 size_t npix, int ch) {
    toc_simd.matrix(op->u.matrix.m, op->u.matrix.off, rgba, npix, ch);
}
__unsafe static void simd_range(const toc_op *op,
                                float *__counted_by(npix * (size_t)ch) rgba,
                                size_t npix, int ch) {
    toc_simd.range(op->u.range.scale, op->u.range.offset, op->u.range.min,
                   op->u.range.max, op->u.range.clamp_lo, op->u.range.clamp_hi,
                   rgba, npix, ch);
}
/* exponent / log / log_camera / exp_linear / cdl entry for op->kind. */
__unsafe static void simd_op(const toc_op *op,
                             float *__counted_by(npix * (size_t)ch) rgba,
                             size_t npix, int ch) {
    toc_op_batch_fn fn;
    switch (op->kind) {
        case TOC_OP_EXPONENT: fn = toc_simd.exponent; break;
        case TOC_OP_LOG: fn = toc_simd.log_; break;
        case TOC_OP_LOG_CAMERA: fn = toc_simd.log_camera; break;
        case TOC_OP_EXP_LINEAR: fn = toc_simd.exp_linear; break;
        case TOC_OP_CDL: fn = toc_simd.cdl; break;
        default: return;
    }
    fn(op, rgba, npix, ch);
}

/* Apply one op to the whole buffer (op-major; enables SIMD batch kernels). */
static void batch_op(const toc_op *op, float *__counted_by(npix * (size_t)ch) rgba,
                     size_t npix, int ch) {
    size_t i;
    switch (op->kind) {
        case TOC_OP_MATRIX: simd_matrix(op, rgba, npix, ch); return;
        case TOC_OP_RANGE: simd_range(op, rgba, npix, ch); return;
        /* mirror (odd-extension) exponent/MonCurve isn't in the SIMD kernels;
         * fall through to the per-pixel scalar path below. */
        case TOC_OP_EXPONENT:
            if (op->u.exponent.mirror) break;
            simd_op(op, rgba, npix, ch); return;
        case TOC_OP_LOG: simd_op(op, rgba, npix, ch); return;
        case TOC_OP_LOG_CAMERA: simd_op(op, rgba, npix, ch); return;
        case TOC_OP_EXP_LINEAR:
            if (op->u.exp_linear.mirror) break;
            simd_op(op, rgba, npix, ch); return;
        case TOC_OP_CDL: simd_op(op, rgba, npix, ch); return;
        default: break;
    }
    for (i = 0; i < npix; ++i) {
        float *px = rgba + i * (size_t)ch;
        switch (op->kind) {
            case TOC_OP_LUT1D: toc_lut1d_apply_pixel(op, px, ch); break;
            case TOC_OP_LUT3D: toc_lut3d_apply_pixel(op, px, ch); break;
            case TOC_OP_FIXEDFUNC: toc_fixedfunc_apply_pixel(op, px, ch); break;
            case TOC_OP_ACES_OUTPUT: aces2_pixel(op, px, ch); break;
            case TOC_OP_EXPONENT: k_exponent(op, px, ch); break; /* mirror path */
            case TOC_OP_EXP_LINEAR: k_exp_linear(op, px, ch); break;
            case TOC_OP_NOOP:
            default: break;
        }
    }
}

/* rgba holds pixel_count*channels floats (bounds on the definition only). */
toc_result toc_apply(const toc_op_list *_Nullable ops,
                     float *_Nullable __counted_by_or_null(pixel_count * (size_t)channels) rgba,
                     size_t pixel_count, int channels) {
    size_t k, n;
    if (!ops || !rgba || (channels != 3 && channels != 4))
        return TOC_ERROR_INVALID_ARGUMENT;
    toc_simd_init();
    n = toc_sc_op_count(ops);
    {
        const toc_op *list = toc_sc_ops(ops, n);
        for (k = 0; k < n; ++k)
            batch_op(&list[k], rgba, pixel_count, channels);
    }
    return TOC_SUCCESS;
}
