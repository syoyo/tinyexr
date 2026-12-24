/*
 * tocio - ACES BuiltinTransform expansion + FixedFunctionTransform lowering.
 *
 * All OCIO FixedFunction styles are implemented: ACES glow/red-mod/dark-to-dim/
 * gamut-comp + Rec.2100 surround + RGB/HSV + XYZ/xyY/uvY/LUV conversions.
 * Unrecognized styles return TOC_ERROR_UNSUPPORTED (loud, never silent).
 *
 * Constants and curves reimplemented from OpenColorIO / ACES (BSD-3-Clause).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_grading.h"
#include "toc_aces1_tables.h"

/* Freestanding atan2f, about 1e-5 rad (same polynomial as toc_aces2.c). */
static float ff_atan2f(float y, float x) {
    float ax = x < 0.0f ? -x : x, ay = y < 0.0f ? -y : y;
    float a, r, a2;
    int q = 0;
    if (ax + ay == 0.0f) return 0.0f;
    a = (ay < ax) ? y / x : x / y;
    if (ay < ax) q = 0; else q = 2;
    if (x < 0.0f && ay < ax) q = 1;
    if (y < 0.0f && ay >= ax) q = 3;
    a2 = a * a;
    r = a * (0.99997726f + a2 * (-0.33262347f + a2 * (0.19354346f +
        a2 * (-0.11643287f + a2 * (0.05265332f + a2 * (-0.0117212f))))));
    switch (q) {
        case 1: r = (r < 0.0f ? -3.141592653589793f : 3.141592653589793f) + r; break;
        case 2: r = 1.5707963267948966f - r; break;
        case 3: r = -1.5707963267948966f - r; break;
    }
    return r;
}

static inline float ff_copysignf(float x, float y) {
    uint32_t ux, uy;
    __builtin_memcpy(&ux, &x, sizeof(ux));
    __builtin_memcpy(&uy, &y, sizeof(uy));
    ux = (ux & 0x7fffffffu) | (uy & 0x80000000u);
    __builtin_memcpy(&x, &ux, sizeof(x));
    return x;
}

static inline float ff_fabsf(float x) {
    uint32_t u;
    __builtin_memcpy(&u, &x, sizeof(u));
    u &= 0x7fffffffu;
    __builtin_memcpy(&x, &u, sizeof(x));
    return x;
}

static inline float ff_floorf(float x) {
    float r;
    if (!(x > -8388608.0f && x < 8388608.0f)) return x; /* an integer, or not finite */
    r = (float)(int)x;
    return (r > x) ? r - 1.0f : r;
}

static inline float ff_fmaxf(float a, float b) { return a > b ? a : b; }
static inline float ff_fminf(float a, float b) { return a < b ? a : b; }
static inline float ff_clampf(float x, float lo, float hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

/* ---- Legacy entry points (toc_internal.h has no ownership contracts) ----- */
/* Each wrapper only forwards: the op list / YAML tree own everything returned. */
static toc_op *_Nullable bi_push(toc_op_list *list, toc_op_kind kind) {
    return toc_op_list_push(list, kind);
}
/* Invert ops[i] in place (i < list->count). The op lives in the list, so
 * re-fetching it alongside the list is the audited ownership boundary. */
static toc_result bi_invert_op(toc_op_list *list, size_t i) {
    return toc_sc_invert_at(list, i);
}
static const toc_node *_Nullable bi_map_get(const toc_node *_Nullable n,
                                                     const char *key) {
    return toc_node_map_get(n, key);
}
static const char *_Nullable __null_terminated
bi_scalar(const toc_node *_Nullable n) {
    return toc_sc_str(toc_node_scalar(n));
}
/* Build the ACES 2.0 blob, hand it to the op list's owned[] array and push the
 * TOC_OP_ACES_OUTPUT op reading it (blob freed if unowned). Primaries that cannot
 * be used are a TOC_ERROR_PARSE. */
static toc_result bi_push_aces2_stage(toc_op_list *list, float peak, const float lim[8],
                                      int stage, int inverse) {
    toc_op *op;
    toc_allocator av = list->alloc;
    int bad = 0;
    toc_aces2 *blob = toc_aces2_init(&av, peak, lim, stage, &bad);
    if (!blob || bad || !toc_op_list_own(list, toc_sc_aces2_as_floats(blob))) {
        if (blob) toc_sc_free_aces2(&list->alloc, blob);
        return bad ? TOC_ERROR_PARSE : TOC_ERROR_OUT_OF_MEMORY;
    }
    op = toc_op_list_push(list, TOC_OP_ACES_OUTPUT);
    if (!op) return TOC_ERROR_OUT_OF_MEMORY;
    op->aces.t = toc_sc_aces2_as_void(blob);
    op->aces.inverse = inverse;
    op->aces.stage = stage;
    return TOC_SUCCESS;
}
static int bi_push_aces2(toc_op_list *list, float peak, const float lim[8]) {
    return TOC_OK(bi_push_aces2_stage(list, peak, lim, TOC_ACES2_OUTPUT, 0));
}

/* ---- Bump-arena helpers for the node interface --------------------------- */
/* ---- ACES AP matrices + builtin transform expansion (unchanged) ---------- */
static const float AP1_TO_AP0[9] = {
    0.6954522414f, 0.1406786965f, 0.1638690622f,
    0.0447945634f, 0.8596711185f, 0.0955343182f,
    -0.0055258826f, 0.0040252103f, 1.0015006723f};
static const float AP0_TO_AP1[9] = {
    1.4514393161f, -0.2365107469f, -0.2149285693f,
    -0.0765537734f, 1.1762296998f, -0.0996759264f,
    0.0083161484f, -0.0060324498f, 0.9977163014f};

static toc_op *_Nullable push_mat3(toc_op_list *list, const float rm3[9]) {
    toc_op *_Nullable op = bi_push(list, TOC_OP_MATRIX);
    int r, c;
    if (!op) return NULL;
    for (r = 0; r < 4; ++r)
        for (c = 0; c < 4; ++c)
            op->u.matrix.m[c * 4 + r] =
                (r < 3 && c < 3) ? rm3[r * 3 + c] : (r == c ? 1.0f : 0.0f);
    return op;
}

static toc_op *_Nullable push_acescct_log(toc_op_list *list, int log_to_lin) {
    toc_op *_Nullable op = bi_push(list, TOC_OP_LOG_CAMERA);
    int i;
    if (!op) return NULL;
    op->u.logcam.base = 2.0f;
    for (i = 0; i < 3; ++i) {
        op->u.logcam.log_slope[i] = 1.0f / 17.52f;
        op->u.logcam.log_offset[i] = 9.72f / 17.52f;
        op->u.logcam.lin_slope[i] = 1.0f;
        op->u.logcam.lin_offset[i] = 0.0f;
        op->u.logcam.lin_break[i] = 0.0078125f;
        op->u.logcam.linear_slope[i] = 10.5402377416545f;
        op->u.logcam.linear_offset[i] = 0.0729055341958355f;
    }
    op->u.logcam.inverse = log_to_lin ? 1 : 0;
    return op;
}

/* ===========================================================================
 * Colorimetry: derive linear RGB<->RGB / RGB<->CIE-XYZ matrices from primaries
 * + white point, with Bradford chromatic adaptation. All pure float arithmetic
 * (freestanding-safe). Lets the builtin expander synthesize conversions between
 * sRGB/Rec.709, Display-P3, DCI-P3, Rec.2020/2100, Adobe RGB, ACEScg (AP1),
 * ACES2065-1 (AP0) and CIE-XYZ-D65 without baking every matrix by hand.
 * ========================================================================= */

/* row-major 3x3 */
static void mat3_mul(const float a[9], const float b[9], float o[9]) {
    int r, c, k;
    for (r = 0; r < 3; ++r)
        for (c = 0; c < 3; ++c) {
            float s = 0.0f;
            for (k = 0; k < 3; ++k) s += a[r * 3 + k] * b[k * 3 + c];
            o[r * 3 + c] = s;
        }
}
static void mat3_vec(const float m[9], const float v[3], float o[3]) {
    int r;
    for (r = 0; r < 3; ++r)
        o[r] = m[r * 3 + 0] * v[0] + m[r * 3 + 1] * v[1] + m[r * 3 + 2] * v[2];
}
static int mat3_inv(const float m[9], float o[9]) {
    float det;
    float c00 = m[4] * m[8] - m[5] * m[7];
    float c01 = m[5] * m[6] - m[3] * m[8];
    float c02 = m[3] * m[7] - m[4] * m[6];
    det = m[0] * c00 + m[1] * c01 + m[2] * c02;
    if (det == 0.0f) return 0;
    det = 1.0f / det;
    o[0] = c00 * det;
    o[1] = (m[2] * m[7] - m[1] * m[8]) * det;
    o[2] = (m[1] * m[5] - m[2] * m[4]) * det;
    o[3] = c01 * det;
    o[4] = (m[0] * m[8] - m[2] * m[6]) * det;
    o[5] = (m[2] * m[3] - m[0] * m[5]) * det;
    o[6] = c02 * det;
    o[7] = (m[1] * m[6] - m[0] * m[7]) * det;
    o[8] = (m[0] * m[4] - m[1] * m[3]) * det;
    return 1;
}

/* xy -> XYZ at unit luminance (Y=1). */
static void xy_to_xyz(float x, float y, float o[3]) {
    o[0] = x / y;
    o[1] = 1.0f;
    o[2] = (1.0f - x - y) / y;
}

/* A linear RGB encoding: R/G/B chromaticities + white (xy). is_xyz marks the
 * CIE-XYZ-D65 pseudo-space (identity NPM, D65 white). */
typedef struct {
    float rx, ry, gx, gy, bx, by, wx, wy;
    int is_xyz;
} toc_cspace;

/* RGB->XYZ normalized primary matrix (NPM) for `cs`. */
static int cspace_npm(const toc_cspace *cs, float M[9]) {
    float C[9], Cinv[9], W[3], S[3], pr[3], pg[3], pb[3];
    if (cs->is_xyz) {
        int i;
        for (i = 0; i < 9; ++i) M[i] = (i % 4 == 0) ? 1.0f : 0.0f;
        return 1;
    }
    xy_to_xyz(cs->rx, cs->ry, pr);
    xy_to_xyz(cs->gx, cs->gy, pg);
    xy_to_xyz(cs->bx, cs->by, pb);
    C[0] = pr[0]; C[1] = pg[0]; C[2] = pb[0]; /* columns = primaries */
    C[3] = pr[1]; C[4] = pg[1]; C[5] = pb[1];
    C[6] = pr[2]; C[7] = pg[2]; C[8] = pb[2];
    xy_to_xyz(cs->wx, cs->wy, W);
    if (!mat3_inv(C, Cinv)) return 0;
    mat3_vec(Cinv, W, S); /* per-primary scale so RGB(1,1,1) -> white */
    M[0] = C[0] * S[0]; M[1] = C[1] * S[1]; M[2] = C[2] * S[2];
    M[3] = C[3] * S[0]; M[4] = C[4] * S[1]; M[5] = C[5] * S[2];
    M[6] = C[6] * S[0]; M[7] = C[7] * S[1]; M[8] = C[8] * S[2];
    return 1;
}

/* Bradford chromatic adaptation from white ws(xy) to wd(xy). */
static void bradford_cat(float wsx, float wsy, float wdx, float wdy, float M[9]) {
    static const float B[9] = {0.8951f,  0.2664f,  -0.1614f,
                               -0.7502f, 1.7135f,  0.0367f,
                               0.0389f,  -0.0685f, 1.0296f};
    float Binv[9], Ws[3], Wd[3], cs[3], cd[3], D[9], t[9];
    int i;
    mat3_inv(B, Binv);
    xy_to_xyz(wsx, wsy, Ws);
    xy_to_xyz(wdx, wdy, Wd);
    mat3_vec(B, Ws, cs);
    mat3_vec(B, Wd, cd);
    for (i = 0; i < 9; ++i) D[i] = 0.0f;
    D[0] = cd[0] / cs[0];
    D[4] = cd[1] / cs[1];
    D[8] = cd[2] / cs[2];
    mat3_mul(D, B, t);
    mat3_mul(Binv, t, M); /* Binv * D * B */
}

/* M (row-major) = linear src -> linear dst, Bradford-adapting the white. */
static int cspace_convert(const toc_cspace *s, const toc_cspace *d, float M[9]) {
    float Ms[9], Md[9], Mdinv[9];
    int same_w = (s->wx == d->wx && s->wy == d->wy);
    if (!cspace_npm(s, Ms) || !cspace_npm(d, Md) || !mat3_inv(Md, Mdinv))
        return 0;
    if (same_w) {
        mat3_mul(Mdinv, Ms, M);
    } else {
        float cat[9], a[9];
        bradford_cat(s->wx, s->wy, d->wx, d->wy, cat);
        mat3_mul(cat, Ms, a);  /* adapt src XYZ to dst white */
        mat3_mul(Mdinv, a, M);
    }
    return 1;
}

/* White points (xy). */
#define TOC_WP_D65 0.3127f, 0.3290f
#define TOC_WP_D60 0.32168f, 0.33767f /* ACES */
#define TOC_WP_DCI 0.314f, 0.351f

/* Named linear color spaces. Aliases share an entry. */
static const struct { const char *_Static name; toc_cspace cs; } TOC_CSPACES[] = {
    {"Linear-sRGB",   {0.640f, 0.330f, 0.300f, 0.600f, 0.150f, 0.060f, TOC_WP_D65, 0}},
    {"Linear-Rec709", {0.640f, 0.330f, 0.300f, 0.600f, 0.150f, 0.060f, TOC_WP_D65, 0}},
    {"Linear-P3-D65", {0.680f, 0.320f, 0.265f, 0.690f, 0.150f, 0.060f, TOC_WP_D65, 0}},
    {"Linear-Display-P3", {0.680f, 0.320f, 0.265f, 0.690f, 0.150f, 0.060f, TOC_WP_D65, 0}},
    {"Linear-P3-DCI", {0.680f, 0.320f, 0.265f, 0.690f, 0.150f, 0.060f, TOC_WP_DCI, 0}},
    {"Linear-DCI-P3", {0.680f, 0.320f, 0.265f, 0.690f, 0.150f, 0.060f, TOC_WP_DCI, 0}},
    {"Linear-P3-D60", {0.680f, 0.320f, 0.265f, 0.690f, 0.150f, 0.060f, TOC_WP_D60, 0}},
    {"Linear-Rec2020", {0.708f, 0.292f, 0.170f, 0.797f, 0.131f, 0.046f, TOC_WP_D65, 0}},
    {"Linear-Rec2100", {0.708f, 0.292f, 0.170f, 0.797f, 0.131f, 0.046f, TOC_WP_D65, 0}},
    {"Linear-AdobeRGB", {0.640f, 0.330f, 0.210f, 0.710f, 0.150f, 0.060f, TOC_WP_D65, 0}},
    {"ACEScg",      {0.713f, 0.293f, 0.165f, 0.830f, 0.128f, 0.044f, TOC_WP_D60, 0}},
    {"Linear-AP1",  {0.713f, 0.293f, 0.165f, 0.830f, 0.128f, 0.044f, TOC_WP_D60, 0}},
    {"ACES2065-1",  {0.7347f, 0.2653f, 0.0f, 1.0f, 0.0001f, -0.077f, TOC_WP_D60, 0}},
    {"Linear-AP0",  {0.7347f, 0.2653f, 0.0f, 1.0f, 0.0001f, -0.077f, TOC_WP_D60, 0}},
    {"CIE-XYZ-D65", {0, 0, 0, 0, 0, 0, TOC_WP_D65, 1}},
};

/* s[0..n) equals the NUL-terminated string z. */
static int span_eq_z(const char *__counted_by(n) s, size_t n, const char *z) {
    size_t zl = toc_strlen(z);
    const char *__bidi_indexable zb;
    size_t i;
    if (zl != n) return 0;
    zb = __null_terminated_to_indexable(z);
    for (i = 0; i < n; ++i)
        if (zb[i] != s[i]) return 0;
    return 1;
}

static const toc_cspace *_Nullable cspace_lookup(const char *__counted_by(len) name,
                                                 size_t len) {
    size_t i;
    for (i = 0; i < sizeof(TOC_CSPACES) / sizeof(TOC_CSPACES[0]); ++i)
        if (span_eq_z(name, len, TOC_CSPACES[i].name))
            return &TOC_CSPACES[i].cs;
    return NULL;
}

/* von Kries chromatic adaptation ws(xy)->wd(xy) with cone-response matrix C. */
static void vk_cat(const float C[9], float wsx, float wsy, float wdx, float wdy,
                   float M[9]) {
    float Cinv[9], Ws[3], Wd[3], cs[3], cd[3], D[9], t[9];
    int i;
    mat3_inv(C, Cinv);
    xy_to_xyz(wsx, wsy, Ws);
    xy_to_xyz(wdx, wdy, Wd);
    mat3_vec(C, Ws, cs);
    mat3_vec(C, Wd, cd);
    for (i = 0; i < 9; ++i) D[i] = 0.0f;
    D[0] = cd[0] / cs[0];
    D[4] = cd[1] / cs[1];
    D[8] = cd[2] / cs[2];
    mat3_mul(D, C, t);
    mat3_mul(Cinv, t, M); /* Cinv * D * C */
}

/* Camera-gamut RGB -> ACES AP0 matrix (row-major), adapting the camera white to
 * AP0's D60 with CAT02 (cat02=1) or Bradford (cat02=0), matching OCIO's
 * build_conversion_matrix(camera, AP0, ADAPTATION_*). */
static int cam_to_ap0(const float cam[8], int cat02, float M[9]) {
    static const float BRAD[9] = {0.8951f,  0.2664f,  -0.1614f,
                                  -0.7502f, 1.7135f,  0.0367f,
                                  0.0389f,  -0.0685f, 1.0296f};
    static const float CAT02[9] = {0.7328f,  0.4296f, -0.1624f,
                                   -0.7036f, 1.6975f, 0.0061f,
                                   0.0030f,  0.0136f, 0.9834f};
    toc_cspace c;
    const toc_cspace *ap0 = cspace_lookup("Linear-AP0", 10);
    float Mc[9], Map0[9], Mai[9], cat[9], a[9];
    if (!ap0) return 0;
    c.rx = cam[0]; c.ry = cam[1]; c.gx = cam[2]; c.gy = cam[3];
    c.bx = cam[4]; c.by = cam[5]; c.wx = cam[6]; c.wy = cam[7];
    c.is_xyz = 0;
    if (!cspace_npm(&c, Mc) || !cspace_npm(ap0, Map0) || !mat3_inv(Map0, Mai))
        return 0;
    vk_cat(cat02 ? CAT02 : BRAD, c.wx, c.wy, ap0->wx, ap0->wy, cat);
    mat3_mul(cat, Mc, a);  /* adapt camera XYZ to AP0 white */
    mat3_mul(Mai, a, M);   /* XYZ(AP0 white) -> AP0 RGB */
    return 1;
}

/* Try "<A>_to_<B>" as a linear color-space conversion; push a matrix op. Returns
 * 1 if handled (matrix pushed or OOM via *rc), 0 if the names are unknown. */
/* Index of the first "_to_" in s[0..n) (no libc strstr), or n if none. */
static size_t find_to(const char *__counted_by(n) s, size_t n) {
    size_t i;
    for (i = 0; i + 3 < n; ++i)
        if (s[i] == '_' && s[i + 1] == 't' && s[i + 2] == 'o' && s[i + 3] == '_')
            return i;
    return n;
}
/* Push the linear src->dst conversion matrix (names from the cspace table). */
static int push_cspace_span(toc_op_list *list, const char *__counted_by(sn) src,
                            size_t sn, const char *__counted_by(dn) dst, size_t dn,
                            toc_result *rc) {
    const toc_cspace *_Nullable s = cspace_lookup(src, sn);
    const toc_cspace *_Nullable d = cspace_lookup(dst, dn);
    float M[9];
    if (!s || !d || !cspace_convert(s, d, M)) { *rc = TOC_ERROR_UNSUPPORTED; return 0; }
    if (!push_mat3(list, M)) *rc = TOC_ERROR_OUT_OF_MEMORY;
    return TOC_OK(*rc);
}
static int push_cspace_named(toc_op_list *list, const char *src, const char *dst,
                             toc_result *rc) {
    return push_cspace_span(list, __null_terminated_to_indexable(src), toc_strlen(src),
                            __null_terminated_to_indexable(dst), toc_strlen(dst), rc);
}
static int push_cspace_convert(toc_op_list *list, const char *style,
                               toc_result *rc) {
    size_t len = toc_strlen(style);
    const char *sp = __null_terminated_to_indexable(style);
    size_t n = find_to(sp, len), rest;
    if (n == len) return 0;
    if (n >= 48) return 0; /* source name buffer limit */
    rest = len - n - 4;
    if (!cspace_lookup(sp, n) || !cspace_lookup(sp + n + 4, rest))
        return 0;
    push_cspace_span(list, sp, n, sp + n + 4, rest, rc);
    return 1;
}

/* ---- display transfer functions (linear <-> display-encoded) ------------- */
/* OCIO MonCurve (GammaOpData MONCURVE) from (gamma, offset): forward op is the
 * EOTF (encoded->linear); encode=1 emits the inverse (linear->encoded). Matches
 * sRGB / Display-P3 display encodings (gamma 2.4, offset 0.055). */
static toc_op *_Nullable push_moncurve(toc_op_list *list, float gamma, float offset,
                             int encode, int mirror) {
    toc_op *_Nullable op = bi_push(list, TOC_OP_EXP_LINEAR);
    double G = gamma < 1.000001f ? 1.000001 : (double)gamma;
    double O = offset < 1e-6f ? 1e-6 : (double)offset;
    double a = (G - 1.0) / O;
    double b = O * G / ((G - 1.0) * (1.0 + O));
    float scale = (float)(1.0 / (1.0 + O));
    float off = (float)(O / (1.0 + O));
    float brk = (float)(O / (G - 1.0));
    float slope = (float)(a * toc_powf((float)b, (float)G));
    int i;
    if (!op) return NULL;
    for (i = 0; i < 4; ++i) {
        op->u.exp_linear.scale[i] = scale;
        op->u.exp_linear.offset[i] = off;
        op->u.exp_linear.gamma[i] = (float)G;
        op->u.exp_linear.breakpoint[i] = brk;
        op->u.exp_linear.slope[i] = slope;
    }
    op->u.exp_linear.inverse = encode ? 1 : 0;
    op->u.exp_linear.mirror = mirror;
    return op;
}
/* Pure-power EOTF (gamma): forward op = display->linear (pow(x,g)); encode emits
 * linear->display (pow(x,1/g)). Alpha unchanged. */
static toc_op *_Nullable push_gamma(toc_op_list *list, float g, int encode, int mirror) {
    toc_op *_Nullable op = bi_push(list, TOC_OP_EXPONENT);
    int i;
    float e = encode ? 1.0f / g : g;
    if (!op) return NULL;
    for (i = 0; i < 4; ++i) op->u.exponent.e[i] = (i < 3) ? e : 1.0f;
    op->u.exponent.mirror = mirror;
    return op;
}
static toc_op *_Nullable push_ff_style(toc_op_list *list, int style) {
    toc_op *_Nullable op = bi_push(list, TOC_OP_FIXEDFUNC);
    if (!op) return NULL;
    op->u.fixedfunc.style = style;
    op->u.fixedfunc.nparams = 0;
    return op;
}

/* True if s[0..ls) ends with `suf`. */
static int ends_with(const char *__counted_by(ls) s, size_t ls, const char *suf) {
    size_t lf = toc_strlen(suf);
    const char *__bidi_indexable zb;
    size_t i;
    if (ls < lf) return 0;
    zb = __null_terminated_to_indexable(suf);
    for (i = 0; i < lf; ++i)
        if (zb[i] != s[ls - lf + i]) return 0;
    return 1;
}

static toc_op *_Nullable push_scale3(toc_op_list *list, float s); /* defined below */
static toc_op *_Nullable push_range_clamp(toc_op_list *list, float lo, float hi);

/* OCIO's HLG OETF: peak at 3 where TOC_FF_LIN_TO_HLG has it at 1, and a
 * half-domain table, so linear values end at +-65504 in both directions. */
static int push_hlg_oetf(toc_op_list *list) {
    toc_op *_Nullable op = push_range_clamp(list, -65504.0f / 3.0f, 65504.0f / 3.0f);
    int c;
    if (!op) return 0;
    for (c = 0; c < 3; ++c) op->u.range.scale[c] = 1.0f / 3.0f;
    return push_ff_style(list, TOC_FF_LIN_TO_HLG) != NULL;
}

/* XYZ-D65 display light in Rec.2020 primaries (1.0 = 100 nits) -> HLG signal of
 * a 1000 nit display: normalize, undo the 1.2 system gamma, encode. */
static int push_hlg_1000nit(toc_op_list *list) {
    toc_op *_Nullable op;
    if (!push_scale3(list, 0.37371928188f)) return 0; /* 100 * 3^1.2 / 1000 */
    op = push_ff_style(list, TOC_FF_REC2100_SURROUND);
    if (!op) return 0;
    op->u.fixedfunc.params[0] = 1.0f / 1.2f;
    op->u.fixedfunc.nparams = 1;
    return push_hlg_oetf(list);
}

/* Try a composed display output transform. Accepts the OCIO v2 builtin names
 * ("DISPLAY - CIE-XYZ-D65_to_<display>[ - MIRROR NEGS]") and the bare
 * "CIE-XYZ-D65_to_<display>" form: a primaries matrix then the display transfer
 * function encode (MonCurve / pure gamma / PQ / HLG). Returns 1 if handled.
 * kind: 0=MonCurve(g,off), 1=pure gamma(g), 2=PQ, 3=HLG curve alone,
 * 6=HLG for a 1000 nit display (system gamma included). */
static int push_display_xform(toc_op_list *list, const char *style,
                              toc_result *rc) {
    /* amir=1: OCIO encodes this display with MONCURVE_MIRROR even without the
     * "- MIRROR NEGS" suffix (Display-P3). kind 4 = scale(48/52.37)+gamma 2.6 over
     * XYZ (DCDM); kind 5 = PQ over XYZ (ST2084-DCDM); both keep XYZ (identity). */
    static const struct {
        const char *_Static name, *_Static prim; int kind; float g, off; int amir;
    } d[] = {
        {"CIE-XYZ-D65_to_sRGB",              "Linear-sRGB",       0, 2.4f, 0.055f, 0},
        {"CIE-XYZ-D65_to_DisplayP3",         "Linear-Display-P3", 0, 2.4f, 0.055f, 1},
        {"CIE-XYZ-D65_to_Display-P3",        "Linear-Display-P3", 0, 2.4f, 0.055f, 1},
        {"CIE-XYZ-D65_to_DisplayP3-HDR",     "Linear-Display-P3", 0, 2.4f, 0.055f, 1},
        {"CIE-XYZ-D65_to_G2.2-REC.709",      "Linear-Rec709",     1, 2.2f, 0.0f, 0},
        {"CIE-XYZ-D65_to_G2.6-P3-D65",       "Linear-P3-D65",     1, 2.6f, 0.0f, 0},
        {"CIE-XYZ-D65_to_DCI-P3",            "Linear-DCI-P3",     1, 2.6f, 0.0f, 0},
        {"CIE-XYZ-D65_to_G2.6-P3-DCI-BFD",   "Linear-P3-DCI",     1, 2.6f, 0.0f, 0},
        {"CIE-XYZ-D65_to_G2.6-P3-D60-BFD",   "Linear-P3-D60",     1, 2.6f, 0.0f, 0},
        {"CIE-XYZ-D65_to_REC.1886-REC.709",  "Linear-Rec709",     1, 2.4f, 0.0f, 0},
        {"CIE-XYZ-D65_to_Rec.1886-Rec.709",  "Linear-Rec709",     1, 2.4f, 0.0f, 0},
        {"CIE-XYZ-D65_to_REC.1886-REC.2020", "Linear-Rec2020",    1, 2.4f, 0.0f, 0},
        {"CIE-XYZ-D65_to_REC.2100-PQ",       "Linear-Rec2020",    2, 0.0f, 0.0f, 0},
        {"CIE-XYZ-D65_to_Rec.2100-PQ",       "Linear-Rec2020",    2, 0.0f, 0.0f, 0},
        {"CIE-XYZ-D65_to_ST2084-P3-D65",     "Linear-P3-D65",     2, 0.0f, 0.0f, 0},
        {"CIE-XYZ-D65_to_Rec.2100-HLG",      "Linear-Rec2020",    3, 0.0f, 0.0f, 0},
        {"CIE-XYZ-D65_to_REC.2100-HLG-1000nit", "Linear-Rec2020", 6, 0.0f, 0.0f, 0},
        {"CIE-XYZ-D65_to_DCDM-D65",          "CIE-XYZ-D65",       4, 2.6f, 0.0f, 0},
        {"CIE-XYZ-D65_to_ST2084-DCDM-D65",   "CIE-XYZ-D65",       5, 0.0f, 0.0f, 0},
    };
    size_t slen = toc_strlen(style);
    const char *sp = __null_terminated_to_indexable(style);
    size_t off = 0, i, n;
    int mir = 0; /* "- MIRROR NEGS": odd-extend the encode for negatives */
    /* strip optional "DISPLAY - " prefix and " - MIRROR NEGS" suffix (the
     * suffix only for names that fit the historical 128-byte buffer) */
    if (slen >= 10 && sp[0] == 'D' && sp[1] == 'I' && sp[2] == 'S' && sp[3] == 'P' &&
        sp[4] == 'L' && sp[5] == 'A' && sp[6] == 'Y' && sp[7] == ' ' && sp[8] == '-' &&
        sp[9] == ' ')
        off = 10;
    n = slen - off;
    if (n < 128 && ends_with(sp + off, n, " - MIRROR NEGS")) { n -= 14; mir = 1; }
    for (i = 0; i < sizeof(d) / sizeof(d[0]); ++i) {
        int m;
        if (!span_eq_z(sp + off, n, d[i].name)) continue;
        m = mir || d[i].amir;
        if (!push_cspace_named(list, "CIE-XYZ-D65", d[i].prim, rc)) return 1;
        if (d[i].kind == 0 && !push_moncurve(list, d[i].g, d[i].off, 1, m))
            *rc = TOC_ERROR_OUT_OF_MEMORY;
        else if (d[i].kind == 1 && !push_gamma(list, d[i].g, 1, m))
            *rc = TOC_ERROR_OUT_OF_MEMORY;
        else if (d[i].kind == 2 && !push_ff_style(list, TOC_FF_LIN_TO_PQ))
            *rc = TOC_ERROR_OUT_OF_MEMORY;
        else if (d[i].kind == 3 && !push_ff_style(list, TOC_FF_LIN_TO_HLG))
            *rc = TOC_ERROR_OUT_OF_MEMORY;
        else if (d[i].kind == 4) { /* DCDM: scale(48/52.37) + gamma 2.6 over XYZ */
            if (!push_scale3(list, 48.0f / 52.37f) ||
                !push_gamma(list, d[i].g, 1, 0))
                *rc = TOC_ERROR_OUT_OF_MEMORY;
        } else if (d[i].kind == 5 && !push_ff_style(list, TOC_FF_LIN_TO_PQ)) {
            *rc = TOC_ERROR_OUT_OF_MEMORY; /* ST2084-DCDM: PQ over XYZ */
        } else if (d[i].kind == 6 && !push_hlg_1000nit(list)) {
            *rc = TOC_ERROR_OUT_OF_MEMORY;
        }
        return 1;
    }
    return 0;
}

/* ---- ACES 2.0 output transform expansion -------------------------------- */
/* {rx,ry, gx,gy, bx,by, wx,wy}. The D60 variants share the D65 versions'
 * primaries but adopt the ACES D60 white (0.32168, 0.33767) for "simulating D60
 * white" output transforms. CIE-XYZ illuminant E (identity primaries, white E)
 * is an encoding target for the DCDM/XYZ-E outputs. */
static const float ACES2_REC709[8]      = {0.640f, 0.330f, 0.300f, 0.600f,
                                           0.150f, 0.060f, 0.3127f, 0.3290f};
static const float ACES2_P3D65[8]       = {0.680f, 0.320f, 0.265f, 0.690f,
                                           0.150f, 0.060f, 0.3127f, 0.3290f};
static const float ACES2_REC2020[8]     = {0.708f, 0.292f, 0.170f, 0.797f,
                                           0.131f, 0.046f, 0.3127f, 0.3290f};
static const float ACES2_REC709_D60[8]  = {0.640f, 0.330f, 0.300f, 0.600f,
                                           0.150f, 0.060f, 0.32168f, 0.33767f};
static const float ACES2_P3_D60[8]      = {0.680f, 0.320f, 0.265f, 0.690f,
                                           0.150f, 0.060f, 0.32168f, 0.33767f};
static const float ACES2_REC2020_D60[8] = {0.708f, 0.292f, 0.170f, 0.797f,
                                           0.131f, 0.046f, 0.32168f, 0.33767f};
static const float ACES2_XYZ_E[8]       = {1.0f, 0.0f, 0.0f, 1.0f,
                                           0.0f, 0.0f, 1.0f/3.0f, 1.0f/3.0f};

/* RGB->XYZ matrix (row-major) for primaries `p`, white = the space's own (no
 * chromatic adaptation) -- i.e. OCIO build_conversion_matrix_to_XYZ_D65 with
 * ADAPTATION_NONE. Mirrors OCIO's rgb2xyz_from_xy: each column carries the
 * primary chromaticity (x, y, z=1-x-y) and per-primary gains are solved from
 * the white point, so it stays well-conditioned even when a primary has y==0
 * (CIE-XYZ illuminant-E's blue). */
static int aces2_rgb2xyz(const float p[8], float M[9]) {
    float C[9], Cinv[9], W[3], g[3];
    int i, j;
    for (i = 0; i < 3; ++i) {
        C[0 + i] = p[i * 2];                          /* x  (column = primary) */
        C[3 + i] = p[i * 2 + 1];                      /* y */
        C[6 + i] = 1.0f - p[i * 2] - p[i * 2 + 1];    /* z = 1 - x - y */
    }
    if (!mat3_inv(C, Cinv)) return 0;
    W[0] = p[6] / p[7];
    W[1] = 1.0f;
    W[2] = (1.0f - p[6] - p[7]) / p[7];
    for (i = 0; i < 3; ++i)
        g[i] = Cinv[i * 3 + 0] * W[0] + Cinv[i * 3 + 1] * W[1] +
               Cinv[i * 3 + 2] * W[2];
    for (j = 0; j < 3; ++j)
        for (i = 0; i < 3; ++i) M[j * 3 + i] = g[i] * C[j * 3 + i];
    return 1;
}

static toc_op *_Nullable push_range_clamp(toc_op_list *list, float lo, float hi) {
    toc_op *_Nullable op = bi_push(list, TOC_OP_RANGE);
    int c;
    if (!op) return NULL;
    for (c = 0; c < 4; ++c) {
        op->u.range.scale[c] = 1.0f;
        op->u.range.offset[c] = 0.0f;
        op->u.range.min[c] = c < 3 ? lo : -3.4e38f; /* alpha is not clamped */
        op->u.range.max[c] = c < 3 ? hi : 3.4e38f;
    }
    op->u.range.clamp_lo = op->u.range.clamp_hi = 1;
    return op;
}
static toc_op *_Nullable push_scale3(toc_op_list *list, float s) {
    toc_op *_Nullable op = bi_push(list, TOC_OP_RANGE);
    int c;
    if (!op) return NULL;
    for (c = 0; c < 4; ++c) {
        op->u.range.scale[c] = (c < 3) ? s : 1.0f;
        op->u.range.offset[c] = 0.0f;
        op->u.range.min[c] = 0.0f;
        op->u.range.max[c] = 1.0f;
    }
    op->u.range.clamp_lo = op->u.range.clamp_hi = 0; /* no clamp */
    return op;
}

/* "White point simulation" scale for the D60-sim outputs: OCIO scales RGB by
 * 1/max(channel) of the limiting white (1,1,1) carried through the limiting->
 * encoding primaries matrix (no adaptation), so the simulated white lands at or
 * below the encoding peak. Returns 1 on success (or *rc set on OOM). */
static int push_scale_white(toc_op_list *list, const float lim[8],
                            const float enc[8], toc_result *rc) {
    float Mlim[9], Menc[9], Mencinv[9], wxyz[3], wrgb[3];
    static const float ones[3] = {1.0f, 1.0f, 1.0f};
    float mx;
    if (!aces2_rgb2xyz(lim, Mlim) || !aces2_rgb2xyz(enc, Menc) ||
        !mat3_inv(Menc, Mencinv)) {
        *rc = TOC_ERROR_UNSUPPORTED;
        return 0;
    }
    mat3_vec(Mlim, ones, wxyz);   /* limiting white in XYZ */
    mat3_vec(Mencinv, wxyz, wrgb); /* ... expressed in encoding RGB */
    mx = wrgb[0] > wrgb[1] ? wrgb[0] : wrgb[1];
    if (wrgb[2] > mx) mx = wrgb[2];
    if (!push_scale3(list, 1.0f / mx)) { *rc = TOC_ERROR_OUT_OF_MEMORY; return 0; }
    return 1;
}

/* Build the OCIO ACES 2.0 output-transform op chain (ACES2065-1 -> CIE-XYZ-D65)
 * for a known builtin variant. Returns 1 if `style` named a supported variant
 * (op chain built, or *rc set on OOM), 0 if not an ACES-OUTPUT style. */
static int push_aces_output(toc_op_list *list, const char *style, toc_result *rc) {
    /* lim: limiting primaries (drive both the tonescale/gamut fixed function and
     * the final RGB->XYZ matrix). enc: encoding primaries used by the D60 white-
     * point simulation scale, or NULL when there is no white-point scale. */
    static const struct {
        const char *_Static name;
        float peak;
        const float (*_Static lim)[8];
        const float (*_Static _Nullable enc)[8];
        float lscale;
    } V[] = {
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - SDR-100nit-REC709_2.0",
         100.0f, &ACES2_REC709, NULL, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - SDR-100nit-P3-D65_2.0",
         100.0f, &ACES2_P3D65, NULL, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-500nit-P3-D65_2.0",
         500.0f, &ACES2_P3D65, NULL, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-1000nit-P3-D65_2.0",
         1000.0f, &ACES2_P3D65, NULL, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-1000nit-REC2020_2.0",
         1000.0f, &ACES2_REC2020, NULL, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-108nit-P3-D65_2.0",
         225.0f, &ACES2_P3D65, NULL, 0.48f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-300nit-P3-D65_2.0",
         625.0f, &ACES2_P3D65, NULL, 0.48f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-2000nit-P3-D65_2.0",
         2000.0f, &ACES2_P3D65, NULL, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-4000nit-P3-D65_2.0",
         4000.0f, &ACES2_P3D65, NULL, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-500nit-REC2020_2.0",
         500.0f, &ACES2_REC2020, NULL, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-2000nit-REC2020_2.0",
         2000.0f, &ACES2_REC2020, NULL, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-4000nit-REC2020_2.0",
         4000.0f, &ACES2_REC2020, NULL, 1.0f},
        /* D60 white-point simulation: limiting primaries adopt the D60 white and
         * the simulated white is scaled into the encoding gamut (scale_white). */
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - SDR-100nit-REC709-D60-in-REC709-D65_2.0",
         100.0f, &ACES2_REC709_D60, &ACES2_REC709, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - SDR-100nit-REC709-D60-in-P3-D65_2.0",
         100.0f, &ACES2_REC709_D60, &ACES2_P3D65, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - SDR-100nit-REC709-D60-in-REC2020-D65_2.0",
         100.0f, &ACES2_REC709_D60, &ACES2_REC2020, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - SDR-100nit-P3-D60-in-P3-D65_2.0",
         100.0f, &ACES2_P3_D60, &ACES2_P3D65, 1.0f},
        /* XYZ-E encoding: no white-point scale for the 100 nit SDR variant. */
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - SDR-100nit-P3-D60-in-XYZ-E_2.0",
         100.0f, &ACES2_P3_D60, NULL, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-108nit-P3-D60-in-P3-D65_2.0",
         225.0f, &ACES2_P3_D60, &ACES2_P3D65, 0.48f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-300nit-P3-D60-in-XYZ-E_2.0",
         625.0f, &ACES2_P3_D60, &ACES2_XYZ_E, 0.48f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-500nit-P3-D60-in-P3-D65_2.0",
         500.0f, &ACES2_P3_D60, &ACES2_P3D65, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-1000nit-P3-D60-in-P3-D65_2.0",
         1000.0f, &ACES2_P3_D60, &ACES2_P3D65, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-2000nit-P3-D60-in-P3-D65_2.0",
         2000.0f, &ACES2_P3_D60, &ACES2_P3D65, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-4000nit-P3-D60-in-P3-D65_2.0",
         4000.0f, &ACES2_P3_D60, &ACES2_P3D65, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-500nit-P3-D60-in-REC2020-D65_2.0",
         500.0f, &ACES2_P3_D60, &ACES2_REC2020, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-1000nit-P3-D60-in-REC2020-D65_2.0",
         1000.0f, &ACES2_P3_D60, &ACES2_REC2020, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-2000nit-P3-D60-in-REC2020-D65_2.0",
         2000.0f, &ACES2_P3_D60, &ACES2_REC2020, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-4000nit-P3-D60-in-REC2020-D65_2.0",
         4000.0f, &ACES2_P3_D60, &ACES2_REC2020, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-500nit-REC2020-D60-in-REC2020-D65_2.0",
         500.0f, &ACES2_REC2020_D60, &ACES2_REC2020, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-1000nit-REC2020-D60-in-REC2020-D65_2.0",
         1000.0f, &ACES2_REC2020_D60, &ACES2_REC2020, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-2000nit-REC2020-D60-in-REC2020-D65_2.0",
         2000.0f, &ACES2_REC2020_D60, &ACES2_REC2020, 1.0f},
        {"ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - HDR-4000nit-REC2020-D60-in-REC2020-D65_2.0",
         4000.0f, &ACES2_REC2020_D60, &ACES2_REC2020, 1.0f},
    };
    size_t i;
    for (i = 0; i < sizeof(V) / sizeof(V[0]); ++i) {
        float U;
        if (toc_strcmp(style, V[i].name) != 0) continue;
        /* upperBound = 8*(128 + 768*log(peak/100)/log(100)) */
        U = 8.0f * (128.0f + 768.0f *
                    (toc_log2f(V[i].peak / 100.0f) / toc_log2f(100.0f)));
        if (!push_mat3(list, AP0_TO_AP1) || !push_range_clamp(list, 0.0f, U) ||
            !push_mat3(list, AP1_TO_AP0)) {
            *rc = TOC_ERROR_OUT_OF_MEMORY;
            return 1;
        }
        if (!bi_push_aces2(list, V[i].peak, *V[i].lim)) {
            *rc = TOC_ERROR_OUT_OF_MEMORY;
            return 1;
        }
        if (!push_range_clamp(list, 0.0f, V[i].peak / 100.0f)) {
            *rc = TOC_ERROR_OUT_OF_MEMORY;
            return 1;
        }
        if (V[i].enc && !push_scale_white(list, *V[i].lim, *V[i].enc, rc))
            return 1;
        if (V[i].lscale != 1.0f && !push_scale3(list, V[i].lscale)) {
            *rc = TOC_ERROR_OUT_OF_MEMORY;
            return 1;
        }
        /* matrixToXYZ = limiting primaries -> CIE-XYZ-D65 with no adaptation
         * (so a D60-sim's limiting white stays unadapted -- the simulation). */
        {
            float M[9];
            if (!aces2_rgb2xyz(*V[i].lim, M) || !push_mat3(list, M))
                *rc = TOC_ERROR_OUT_OF_MEMORY;
        }
        return 1;
    }
    return 0;
}

/* The ACEScc code values OCIO's table covers: -5.7e-7 (black is -0.3584) to
 * 96618. */
#define ACESCC_MIN -0.36f
#define ACESCC_MAX 1.5f
/* Push a camera LogCamera curve as log->lin (decode), computing the linear
 * segment for C0 continuity exactly like toc_lower_transform's LogCamera path. */
static toc_op *_Nullable push_camera_logcam(toc_op_list *list, float base, float ls,
                                  float lo, float ns, float no, float brk,
                                  int has_lslope, float lslope) {
    toc_op *_Nullable op = bi_push(list, TOC_OP_LOG_CAMERA);
    float lnb = toc_log2f(base) * 0.6931471805599453f; /* ln(base) */
    float xb = ns * brk + no;
    float yb = ls * (toc_log2f(xb > 0.0f ? xb : 1e-30f) / toc_log2f(base)) + lo;
    float lsl = has_lslope ? lslope
                           : (ls * ns / ((xb != 0.0f ? xb : 1e-30f) * lnb));
    int i;
    if (!op) return NULL;
    op->u.logcam.base = base;
    for (i = 0; i < 3; ++i) {
        op->u.logcam.log_slope[i] = ls;
        op->u.logcam.log_offset[i] = lo;
        op->u.logcam.lin_slope[i] = ns;
        op->u.logcam.lin_offset[i] = no;
        op->u.logcam.lin_break[i] = brk;
        op->u.logcam.linear_slope[i] = lsl;
        op->u.logcam.linear_offset[i] = yb - lsl * brk;
    }
    op->u.logcam.inverse = 1; /* log -> lin */
    return op;
}

/* Camera "<X>_to_ACES2065-1" builtins: LogCamera decode + gamut->AP0 matrix.
 * (Canon, Apple and ADX: push_log_curve.) Returns 1 if `style` named a supported
 * camera builtin, 0 otherwise. */
static int push_camera(toc_op_list *list, const char *style, toc_result *rc) {
    /* Sony Venice gamuts use OCIO's explicit camera->AP0 matrices (row-major). */
    static const float SVEN[9] = {
        0.7933297411f, 0.0890786256f, 0.1175916333f,
        0.0155810585f, 1.0327123069f, -0.0482933654f,
        -0.0188647478f, 0.0127694121f, 1.0060953358f};
    static const float SVENC[9] = {
        0.6742570921f, 0.2205717359f, 0.1051711720f,
        -0.0093136061f, 1.1059588614f, -0.0966452553f,
        -0.0382090673f, -0.0179383766f, 1.0561474439f};
    static const struct {
        const char *_Static name;
        float prim[8];
        const float (*_Static _Nullable mat)[9]; /* explicit matrix, or NULL to derive from prim */
        int cat02;        /* when deriving: 1 = CAT02, 0 = Bradford */
        float base, ls, lo, ns, no, brk;
        int has_lslope;
        float lslope;
    } C[] = {
        {"ARRI_ALEXA-LOGC-EI800-AWG_to_ACES2065-1",
         {0.684f, 0.313f, 0.221f, 0.848f, 0.0861f, -0.102f, 0.3127f, 0.329f},
         NULL, 1, 10.0f, 0.2471896383f, 0.3855369987f, 1.0f / 0.18f,
         0.0522722750f, 0.0105909905f, 0, 0.0f},
        {"ARRI_LOGC4_to_ACES2065-1",
         {0.7347f, 0.2653f, 0.1424f, 0.8576f, 0.0991f, -0.0308f, 0.3127f, 0.329f},
         NULL, 1, 2.0f, 0.0647954196341293f, -0.295908392682586f,
         2231.82630906769f, 64.0f, -0.0180569961199113f, 0, 0.0f},
        {"SONY_SLOG3-SGAMUT3_to_ACES2065-1",
         {0.730f, 0.280f, 0.140f, 0.855f, 0.100f, -0.050f, 0.3127f, 0.329f},
         NULL, 1, 10.0f, 261.5f / 1023.0f, 420.0f / 1023.0f, 1.0f / 0.19f,
         0.01f / 0.19f, 0.01125f, 1, 6.62292117f},
        {"SONY_SLOG3-SGAMUT3.CINE_to_ACES2065-1",
         {0.766f, 0.275f, 0.225f, 0.800f, 0.089f, -0.087f, 0.3127f, 0.329f},
         NULL, 1, 10.0f, 261.5f / 1023.0f, 420.0f / 1023.0f, 1.0f / 0.19f,
         0.01f / 0.19f, 0.01125f, 1, 6.62292117f},
        {"SONY_SLOG3-SGAMUT3-VENICE_to_ACES2065-1",
         {0}, &SVEN, 0, 10.0f, 261.5f / 1023.0f, 420.0f / 1023.0f, 1.0f / 0.19f,
         0.01f / 0.19f, 0.01125f, 1, 6.62292117f},
        {"SONY_SLOG3-SGAMUT3.CINE-VENICE_to_ACES2065-1",
         {0}, &SVENC, 0, 10.0f, 261.5f / 1023.0f, 420.0f / 1023.0f, 1.0f / 0.19f,
         0.01f / 0.19f, 0.01125f, 1, 6.62292117f},
        {"RED_LOG3G10-RWG_to_ACES2065-1",
         {0.780308f, 0.304253f, 0.121595f, 1.493994f, 0.095612f, -0.084589f,
          0.3127f, 0.329f},
         NULL, 0, 10.0f, 0.224282f, 0.0f, 155.975327f,
         0.01f * 155.975327f + 1.0f, -0.01f, 0, 0.0f},
        {"PANASONIC_VLOG-VGAMUT_to_ACES2065-1",
         {0.730f, 0.280f, 0.165f, 0.840f, 0.100f, -0.030f, 0.3127f, 0.329f},
         NULL, 0, 10.0f, 0.241514f, 0.598206f, 1.0f, 0.00873f, 0.01f, 0, 0.0f},
    };
    size_t i;
    for (i = 0; i < sizeof(C) / sizeof(C[0]); ++i) {
        if (toc_strcmp(style, C[i].name) != 0) continue;
        if (!push_camera_logcam(list, C[i].base, C[i].ls, C[i].lo, C[i].ns,
                                C[i].no, C[i].brk, C[i].has_lslope, C[i].lslope)) {
            *rc = TOC_ERROR_OUT_OF_MEMORY;
            return 1;
        }
        if (C[i].mat) {
            if (!push_mat3(list, *C[i].mat)) *rc = TOC_ERROR_OUT_OF_MEMORY;
        } else {
            float M[9];
            if (!cam_to_ap0(C[i].prim, C[i].cat02, M) || !push_mat3(list, M))
                *rc = TOC_ERROR_OUT_OF_MEMORY;
        }
        return 1;
    }
    return 0;
}

/* Builtins whose curve is a fixed function: Apple Log, Canon Log 2 / 3 and ADX,
 * each as "<X>_to_ACES2065-1" and, but for ADX, "CURVE - <X>_to_LINEAR". */
static int push_log_curve(toc_op_list *list, const char *style, toc_result *rc) {
    static const float REC2020[8] = {0.708f, 0.292f, 0.170f, 0.797f,
                                     0.131f, 0.046f, 0.3127f, 0.329f};
    static const float CGAMUT[8] = {0.740f, 0.270f, 0.170f, 1.140f,
                                    0.080f, -0.100f, 0.3127f, 0.329f};
    /* Channel dependent -> independent density; exposure -> ACES. */
    static const float CDD_TO_CID[9] = {0.75573f, 0.22197f, 0.02230f,
                                        0.05901f, 0.96928f, -0.02829f,
                                        0.16134f, 0.07406f, 0.76460f};
    static const float EXP_TO_AP0[9] = {0.72286f, 0.12630f, 0.15084f,
                                        0.11923f, 0.76418f, 0.11659f,
                                        0.01427f, 0.08213f, 0.90359f};
    static const struct {
        const char *_Static name;
        int ff;
        const float (*_Static _Nullable prim)[8]; /* NULL: the curve alone */
        int cat02;
        int unit;    /* OCIO's table covers code values 0..1 only */
        float dens;  /* ADX: density per unit of code value, else 0 */
    } L[] = {
        {"APPLE_LOG_to_ACES2065-1", TOC_FF_APPLE_LOG_TO_LIN, &REC2020, 0, 0, 0.0f},
        {"CURVE - APPLE_LOG_to_LINEAR", TOC_FF_APPLE_LOG_TO_LIN, NULL, 0, 0, 0.0f},
        {"CANON_CLOG2-CGAMUT_to_ACES2065-1", TOC_FF_CANON_LOG2_TO_LIN, &CGAMUT, 1, 1, 0.0f},
        {"CURVE - CANON_CLOG2_to_LINEAR", TOC_FF_CANON_LOG2_TO_LIN, NULL, 0, 1, 0.0f},
        {"CANON_CLOG3-CGAMUT_to_ACES2065-1", TOC_FF_CANON_LOG3_TO_LIN, &CGAMUT, 1, 1, 0.0f},
        {"CURVE - CANON_CLOG3_to_LINEAR", TOC_FF_CANON_LOG3_TO_LIN, NULL, 0, 1, 0.0f},
        {"ADX10_to_ACES2065-1", TOC_FF_ADX_TO_LIN, NULL, 0, 0, 1023.0f / 500.0f},
        {"ADX16_to_ACES2065-1", TOC_FF_ADX_TO_LIN, NULL, 0, 0, 65535.0f / 8000.0f},
    };
    size_t i;
    int c, ok;
    for (i = 0; i < sizeof(L) / sizeof(L[0]); ++i) {
        float M[9];
        if (toc_strcmp(style, L[i].name) != 0) continue;
        ok = 1;
        if (L[i].dens != 0.0f) {
            /* Code value -> density (d*x - 0.19) and CDD_TO_CID in one matrix;
             * its rows sum to 1, so the offset stays the same. */
            toc_op *_Nullable op;
            for (c = 0; c < 9; ++c) M[c] = CDD_TO_CID[c] * L[i].dens;
            op = push_mat3(list, M);
            if (op)
                for (c = 0; c < 3; ++c) op->u.matrix.off[c] = -0.19f;
            else
                ok = 0;
        }
        if (ok && L[i].unit) ok = push_range_clamp(list, 0.0f, 1.0f) != NULL;
        if (ok) ok = push_ff_style(list, L[i].ff) != NULL;
        if (ok && L[i].dens != 0.0f) ok = push_mat3(list, EXP_TO_AP0) != NULL;
        if (ok && L[i].prim)
            ok = cam_to_ap0(*L[i].prim, L[i].cat02, M) && push_mat3(list, M);
        if (!ok) *rc = TOC_ERROR_OUT_OF_MEMORY;
        return 1;
    }
    return 0;
}

/* ACESproxy: 10-bit legal range -> log2 exposure -> linear AP1 -> AP0. */
static int push_acesproxy(toc_op_list *list) {
    toc_op *_Nullable op = bi_push(list, TOC_OP_RANGE);
    int c;
    if (!op) return 0;
    for (c = 0; c < 4; ++c) {
        op->u.range.scale[c] = c < 3 ? 1023.0f / 50.0f : 1.0f;
        op->u.range.offset[c] = c < 3 ? -425.0f / 50.0f - 2.5f : 0.0f;
        op->u.range.min[c] = c < 3 ? (64.0f - 425.0f) / 50.0f - 2.5f : -3.4e38f;
        op->u.range.max[c] = c < 3 ? (940.0f - 425.0f) / 50.0f - 2.5f : 3.4e38f;
    }
    op->u.range.clamp_lo = op->u.range.clamp_hi = 1;
    op = bi_push(list, TOC_OP_LOG);
    if (!op) return 0;
    op->u.log.base = 2.0f;
    for (c = 0; c < 3; ++c) {
        op->u.log.log_slope[c] = op->u.log.lin_slope[c] = 1.0f;
        op->u.log.log_offset[c] = op->u.log.lin_offset[c] = 0.0f;
    }
    op->u.log.inverse = 1;
    return push_mat3(list, AP1_TO_AP0) != NULL;
}

/* REDLogFilm: the Cineon curve (white 685, black 95, gamma 0.6) -> RWG -> AP0. */
static int push_redlogfilm(toc_op_list *list) {
    static const float RWG[8] = {0.780308f, 0.304253f, 0.121595f, 1.493994f,
                                 0.095612f, -0.084589f, 0.3127f, 0.329f};
    toc_op *_Nullable op = bi_push(list, TOC_OP_LOG);
    float M[9], black;
    int c;
    if (!op) return 0;
    black = toc_exp2f(3.41f * (95.0f - 685.0f) / 1023.0f * 3.32192809f);
    op->u.log.base = 10.0f;
    for (c = 0; c < 3; ++c) {
        op->u.log.log_slope[c] = 1.0f / 3.41f; /* 0.6 / (0.002 * 1023) */
        op->u.log.log_offset[c] = 685.0f / 1023.0f;
        op->u.log.lin_slope[c] = 1.0f - black;
        op->u.log.lin_offset[c] = black;
    }
    op->u.log.inverse = 1;
    return cam_to_ap0(RWG, 0, M) && push_mat3(list, M);
}

/* ---- ACES 1.x output transforms ------------------------------------------ */
/* Clamp RGB on one side only. */
static int push_clamp_one(toc_op_list *list, float v, int upper) {
    toc_op *_Nullable op = push_range_clamp(list, upper ? -3.4e38f : v,
                                            upper ? v : 3.4e38f);
    if (!op) return 0;
    op->u.range.clamp_lo = !upper;
    op->u.range.clamp_hi = upper;
    return 1;
}
static int push_ff_1(toc_op_list *list, int style, float p) {
    toc_op *_Nullable op = push_ff_style(list, style);
    if (!op) return 0;
    op->u.fixedfunc.params[0] = p;
    op->u.fixedfunc.nparams = 1;
    return 1;
}
static int push_a1_glow(toc_op_list *list) {
    toc_op *_Nullable op = push_ff_style(list, TOC_FF_ACES_GLOW10);
    if (!op) return 0;
    op->u.fixedfunc.params[0] = 0.05f;
    op->u.fixedfunc.params[1] = 0.08f;
    op->u.fixedfunc.nparams = 2;
    return 1;
}
/* nits -> 0..1 between the curve's black and peak luminance */
static int push_a1_nits(toc_op_list *list, float black, float peak) {
    toc_op *_Nullable op = push_scale3(list, 1.0f / (peak - black));
    int c;
    if (!op) return 0;
    for (c = 0; c < 3; ++c) op->u.range.offset[c] = -black / (peak - black);
    return 1;
}
/* Bradford adaptation of XYZ between two whites */
static int push_a1_cat(toc_op_list *list, float sx, float sy, float dx, float dy) {
    float M[9];
    bradford_cat(sx, sy, dx, dy, M);
    return push_mat3(list, M) != NULL;
}
/* AP1 -> XYZ-D65: adapted from D60, or as is to simulate the D60 white */
static int push_a1_to_xyz(toc_op_list *list, int adapt) {
    static const float AP1P[8] = {0.713f, 0.293f, 0.165f, 0.830f,
                                  0.128f, 0.044f, 0.32168f, 0.33767f};
    float M[9];
    return aces2_rgb2xyz(AP1P, M) && push_mat3(list, M) &&
           (!adapt || push_a1_cat(list, TOC_WP_D60, TOC_WP_D65));
}
/* Clamp to a display gamut on the way to XYZ-D65. The SDR transforms adapt the
 * white before the clamp, the HDR ones after it. */
static int push_a1_limit(toc_op_list *list, const float lim[8], int hdr) {
    float P[9], Pinv[9], M[9], A[9], cat[9], cA[9];
    static const float AP1P[8] = {0.713f, 0.293f, 0.165f, 0.830f,
                                  0.128f, 0.044f, 0.32168f, 0.33767f};
    if (!aces2_rgb2xyz(lim, P) || !mat3_inv(P, Pinv) || !aces2_rgb2xyz(AP1P, A))
        return 0;
    if (!hdr) {
        bradford_cat(TOC_WP_D60, TOC_WP_D65, cat);
        mat3_mul(cat, A, cA);
        mat3_mul(Pinv, cA, M);
    } else {
        mat3_mul(Pinv, A, M);
    }
    return push_mat3(list, M) && push_range_clamp(list, 0.0f, 1.0f) &&
           push_mat3(list, P) &&
           (!hdr || push_a1_cat(list, TOC_WP_D60, TOC_WP_D65));
}
/* Returns 1 if `style` named an ACES 1.x output transform (*rc set on OOM). */
static int push_aces1_output(toc_op_list *list, const char *style, toc_result *rc) {
    static const float RRT_SAT[9] = {
        0.970889148671f, 0.026963270632f, 0.002147580696f,
        0.010889148671f, 0.986963270632f, 0.002147580696f,
        0.010889148671f, 0.026963270632f, 0.962147580696f};
    static const float ODT_SAT[9] = {
        0.949056010175f, 0.047185723607f, 0.003758266219f,
        0.019056010175f, 0.977185723607f, 0.003758266219f,
        0.019056010175f, 0.047185723607f, 0.933758266219f};
    static const struct {
        const char *_Static name;
        float peak;  /* nits; 48 for every SDR transform */
        int video;   /* dim-surround adjustment */
        const float (*_Static _Nullable lim)[8];
        int d60;     /* keep the D60 white */
        float roll, white, scale; /* white simulation: roll-off, clamp, scale */
        int dci;     /* the display's white is DCI's */
    } T[] = {
        {"SDR-CINEMA_1.0", 48.0f, 0, NULL, 0, 0.0f, 0.0f, 0.0f, 0},
        {"SDR-VIDEO_1.0", 48.0f, 1, NULL, 0, 0.0f, 0.0f, 0.0f, 0},
        {"SDR-CINEMA-REC709lim_1.1", 48.0f, 0, &ACES2_REC709, 0, 0.0f, 0.0f, 0.0f, 0},
        {"SDR-VIDEO-REC709lim_1.1", 48.0f, 1, &ACES2_REC709, 0, 0.0f, 0.0f, 0.0f, 0},
        {"SDR-VIDEO-P3lim_1.1", 48.0f, 1, &ACES2_P3D65, 0, 0.0f, 0.0f, 0.0f, 0},
        {"SDR-CINEMA-D60sim-D65_1.1", 48.0f, 0, NULL, 1, 0.0f, 1.0f, 0.964f, 0},
        {"SDR-VIDEO-D60sim-D65_1.0", 48.0f, 1, NULL, 1, 0.0f, 1.0f, 0.955f, 0},
        {"SDR-CINEMA-D60sim-DCI_1.0", 48.0f, 0, NULL, 1, 0.918f, 0.918f, 0.96f, 1},
        {"SDR-CINEMA-D65sim-DCI_1.1", 48.0f, 0, NULL, 0, 0.908f, 0.908f, 0.9575f, 1},
        {"HDR-VIDEO-1000nit-15nit-REC2020lim_1.1", 1000.0f, 0, &ACES2_REC2020, 0, 0.0f, 0.0f, 0.0f, 0},
        {"HDR-VIDEO-1000nit-15nit-P3lim_1.1", 1000.0f, 0, &ACES2_P3D65, 0, 0.0f, 0.0f, 0.0f, 0},
        {"HDR-VIDEO-2000nit-15nit-REC2020lim_1.1", 2000.0f, 0, &ACES2_REC2020, 0, 0.0f, 0.0f, 0.0f, 0},
        {"HDR-VIDEO-2000nit-15nit-P3lim_1.1", 2000.0f, 0, &ACES2_P3D65, 0, 0.0f, 0.0f, 0.0f, 0},
        {"HDR-VIDEO-4000nit-15nit-REC2020lim_1.1", 4000.0f, 0, &ACES2_REC2020, 0, 0.0f, 0.0f, 0.0f, 0},
        {"HDR-VIDEO-4000nit-15nit-P3lim_1.1", 4000.0f, 0, &ACES2_P3D65, 0, 0.0f, 0.0f, 0.0f, 0},
        {"HDR-CINEMA-108nit-7.2nit-P3lim_1.1", 108.0f, 0, &ACES2_P3D65, 0, 0.0f, 0.0f, 0.0f, 0},
    };
    static const char *const PFX = "ACES-OUTPUT - ACES2065-1_to_CIE-XYZ-D65 - ";
    size_t i, n = toc_strlen(style), np = toc_strlen(PFX);
    const char *sp = __null_terminated_to_indexable(style);
    if (n <= np || !span_eq_z(sp, np, PFX)) return 0;
    for (i = 0; i < sizeof(T) / sizeof(T[0]); ++i) {
        int hdr = T[i].peak != 48.0f, ok;
        if (!span_eq_z(sp + np, n - np, T[i].name)) continue;
        /* RRT */
        ok = push_a1_glow(list) && push_ff_style(list, TOC_FF_ACES_RED_MOD_10) &&
             push_clamp_one(list, 0.0f, 0) && push_mat3(list, AP0_TO_AP1) &&
             push_clamp_one(list, 0.0f, 0) && push_mat3(list, RRT_SAT) &&
             push_ff_1(list, TOC_FF_ACES_TONECURVE10, T[i].peak) &&
             push_a1_nits(list, hdr ? 0.0001f : 0.02f, T[i].peak);
        /* ODT */
        if (ok && T[i].roll != 0.0f)
            ok = push_ff_1(list, TOC_FF_ACES_ROLLWHITE10, T[i].roll);
        if (ok && T[i].white != 0.0f)
            ok = push_clamp_one(list, T[i].white, 1) && push_scale3(list, T[i].scale);
        if (ok && T[i].video)
            ok = push_ff_1(list, TOC_FF_ACES_DARKTODIM10, 0.9811f) &&
                 push_mat3(list, ODT_SAT);
        if (ok)
            ok = T[i].lim ? push_a1_limit(list, *T[i].lim, hdr)
                          : push_a1_to_xyz(list, !T[i].d60);
        if (ok && T[i].dci) ok = push_a1_cat(list, TOC_WP_DCI, TOC_WP_D65);
        if (ok && hdr) ok = push_scale3(list, T[i].peak * 0.01f) != NULL;
        if (!ok) *rc = TOC_ERROR_OUT_OF_MEMORY;
        return 1;
    }
    return 0;
}

static toc_result reverse_invert(toc_op_list *list, size_t start) {
    size_t i, j;
    for (i = start, j = list->count; i < j; ++i, --j) {
        toc_op *ops = toc_sc_ops(list, list->count);
        toc_op t = ops[i];
        ops[i] = ops[j - 1];
        ops[j - 1] = t;
    }
    for (i = start; i < list->count; ++i) {
        toc_result rc = bi_invert_op(list, i);
        if (!TOC_OK(rc)) return rc;
    }
    return TOC_SUCCESS;
}

toc_result toc_builtin_expand(toc_op_list *list, const char *style, int invert) {
    size_t start = list->count;
    toc_result rc = TOC_SUCCESS;
    int matched = 1;
    if (toc_strcmp(style, "IDENTITY") == 0) {
        /* no ops */
    } else if (toc_strcmp(style, "ACEScg_to_ACES2065-1") == 0) {
        if (!push_mat3(list, AP1_TO_AP0)) rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "ACES2065-1_to_ACEScg") == 0) {
        if (!push_mat3(list, AP0_TO_AP1)) rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "ACEScct_to_ACES2065-1") == 0) {
        if (!push_acescct_log(list, 1) || !push_mat3(list, AP1_TO_AP0))
            rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "ACES2065-1_to_ACEScct") == 0) {
        if (!push_mat3(list, AP0_TO_AP1) || !push_acescct_log(list, 0))
            rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "ACEScc_to_ACES2065-1") == 0) {
        /* No negative ACES2065-1 values either way, as in OCIO and the CTL. */
        if (!push_range_clamp(list, ACESCC_MIN, ACESCC_MAX) ||
            !push_ff_style(list, TOC_FF_ACESCC_TO_LIN) ||
            !push_mat3(list, AP1_TO_AP0) || !push_clamp_one(list, 0.0f, 0))
            rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "ACES2065-1_to_ACEScc") == 0) {
        if (!push_clamp_one(list, 0.0f, 0) || !push_mat3(list, AP0_TO_AP1) ||
            !push_ff_style(list, TOC_FF_LIN_TO_ACESCC) ||
            !push_range_clamp(list, ACESCC_MIN, ACESCC_MAX))
            rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "CURVE - HLG-OETF") == 0) {
        if (!push_hlg_oetf(list)) rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "CURVE - HLG-OETF-INVERSE") == 0) {
        if (!push_ff_style(list, TOC_FF_HLG_TO_LIN) || !push_scale3(list, 3.0f))
            rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "CURVE - ST-2084_to_LINEAR") == 0) {
        if (!push_ff_style(list, TOC_FF_PQ_TO_LIN)) rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "CURVE - LINEAR_to_ST-2084") == 0) {
        if (!push_ff_style(list, TOC_FF_LIN_TO_PQ)) rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "CURVE - ACEScct-LOG_to_LINEAR") == 0) {
        if (!push_acescct_log(list, 1)) rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "ACESproxy10i_to_ACES2065-1") == 0) {
        if (!push_acesproxy(list)) rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "RED_REDLOGFILM-RWG_to_ACES2065-1") == 0) {
        if (!push_redlogfilm(list)) rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "ACES-LMT - BLUE_LIGHT_ARTIFACT_FIX") == 0) {
        static const float M[9] = {0.9404372683f, -0.0183068787f, 0.0778696104f,
                                   0.0083786969f, 0.8286599939f, 0.1629613092f,
                                   0.0005471261f, -0.0008833746f, 1.0003362486f};
        if (!push_mat3(list, M)) rc = TOC_ERROR_OUT_OF_MEMORY;
    } else if (toc_strcmp(style, "UTILITY - ACES-AP1_to_CIE-XYZ-D65_BFD") == 0) {
        push_cspace_named(list, "Linear-AP1", "CIE-XYZ-D65", &rc);
    } else if (toc_strcmp(style, "UTILITY - ACES-AP1_to_LINEAR-REC709_BFD") == 0) {
        push_cspace_named(list, "Linear-AP1", "Linear-Rec709", &rc);
    } else if (toc_strcmp(style, "UTILITY - ACES-AP0_to_CIE-XYZ-D65_BFD") == 0) {
        /* AP0 (D60) -> CIE-XYZ with Bradford adaptation to D65. */
        push_cspace_named(list, "Linear-AP0", "CIE-XYZ-D65", &rc);
    } else if (toc_strcmp(style, "ACES-LMT - ACES 1.3 Reference Gamut Compression") == 0) {
        /* AP0->AP1, ACES 1.3 gamut compress, AP1->AP0. */
        toc_op *ff;
        if (!push_mat3(list, AP0_TO_AP1)) { rc = TOC_ERROR_OUT_OF_MEMORY; }
        else if (!(ff = bi_push(list, TOC_OP_FIXEDFUNC))) {
            rc = TOC_ERROR_OUT_OF_MEMORY;
        } else {
            static const float p[7] = {1.147f, 1.264f, 1.312f,
                                       0.815f, 0.803f, 0.880f, 1.2f};
            int k;
            ff->u.fixedfunc.style = TOC_FF_ACES_GAMUTCOMP13;
            for (k = 0; k < 7; ++k) ff->u.fixedfunc.params[k] = p[k];
            ff->u.fixedfunc.nparams = 7;
            if (!push_mat3(list, AP1_TO_AP0)) rc = TOC_ERROR_OUT_OF_MEMORY;
        }
    } else if (push_aces_output(list, style, &rc)) {
        /* handled: an ACES 2.0 output transform */
    } else if (push_aces1_output(list, style, &rc)) {
        /* handled: an ACES 1.x output transform */
    } else if (push_camera(list, style, &rc)) {
        /* handled: a camera-log "<X>_to_ACES2065-1" builtin */
    } else if (push_log_curve(list, style, &rc)) {
        /* handled: Apple Log, Canon Log 2 / 3, ADX */
    } else if (push_display_xform(list, style, &rc)) {
        /* handled: a composed CIE-XYZ-D65 -> display output transform */
    } else if (push_cspace_convert(list, style, &rc)) {
        /* handled: a linear color-space (primaries) conversion */
    } else {
        matched = 0;
    }
    if (!matched) return TOC_ERROR_UNSUPPORTED;
    if (!TOC_OK(rc)) return rc;
    if (invert) return reverse_invert(list, start);
    return TOC_SUCCESS;
}

/* ---- FixedFunction lowering: parse YAML style + params -> op ------------- */

/* Style names in lower case: OpenColorIO's own (compared without case, as it
 * does), then the spellings only tocio accepts. */
#define FF_NAME_MAX 24
/* Not a style but FF_ACES2 + 2 * stage of the ACES 2.0 op; the inverse is one more. */
#define FF_ACES2 100
typedef struct ff_name { char name[FF_NAME_MAX]; int style; } ff_name;
static const ff_name FF_NAMES[] = {
    {"aces_redmod03", TOC_FF_ACES_RED_MOD_03},
    {"aces_redmod10", TOC_FF_ACES_RED_MOD_10},
    {"aces_glow03", TOC_FF_ACES_GLOW03},
    {"aces_glow10", TOC_FF_ACES_GLOW10},
    {"aces_darktodim10", TOC_FF_ACES_DARKTODIM10},
    {"aces_gamutcomp13", TOC_FF_ACES_GAMUTCOMP13},
    {"rec2100_surround", TOC_FF_REC2100_SURROUND},
    {"rgb_to_hsv", TOC_FF_RGB_TO_HSV},
    {"xyz_to_xyy", TOC_FF_XYZ_TO_xyY},
    {"xyz_to_uvy", TOC_FF_XYZ_TO_uvY},
    {"xyz_to_luv", TOC_FF_XYZ_TO_LUV},
    {"lin_to_pq", TOC_FF_LIN_TO_PQ},
    {"rgb_to_hsy_lin", TOC_FF_RGB_TO_HSY_LIN},
    {"rgb_to_hsy_log", TOC_FF_RGB_TO_HSY_LOG},
    {"rgb_to_hsy_vid", TOC_FF_RGB_TO_HSY_VID},
    {"lin_to_gammalog", TOC_FF_LIN_TO_GAMMA_LOG},
    {"lin_to_doublelog", TOC_FF_LIN_TO_DOUBLE_LOG},
    {"aces2_outputtransform", FF_ACES2 + 2 * TOC_ACES2_OUTPUT},
    {"aces2_rgb_to_jmh", FF_ACES2 + 2 * TOC_ACES2_RGB_TO_JMH},
    {"aces2_tonescalecompress", FF_ACES2 + 2 * TOC_ACES2_TONESCALE},
    {"aces2_gamutcompress", FF_ACES2 + 2 * TOC_ACES2_GAMUT_COMPRESS},
    {"aces_red_mod_03", TOC_FF_ACES_RED_MOD_03},
    {"aces_red_mod_10", TOC_FF_ACES_RED_MOD_10},
    {"aces_glow_03", TOC_FF_ACES_GLOW03},
    {"aces_glow_10", TOC_FF_ACES_GLOW10},
    {"aces_dark_to_dim_10", TOC_FF_ACES_DARKTODIM10},
    {"aces_gamut_comp_13", TOC_FF_ACES_GAMUTCOMP13},
    {"rec2100surround", TOC_FF_REC2100_SURROUND},
    {"hsv_to_rgb", TOC_FF_HSV_TO_RGB},
    {"xyy_to_xyz", TOC_FF_xyY_TO_XYZ},
    {"uvy_to_xyz", TOC_FF_uvY_TO_XYZ},
    {"luv_to_xyz", TOC_FF_LUV_TO_XYZ}};

static int ff_name_is(const char *__null_terminated s,
                      const char lower[FF_NAME_MAX]) {
    int i;
    for (i = 0; i < FF_NAME_MAX && *s && lower[i]; ++s, ++i) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != lower[i]) return 0;
    }
    return i < FF_NAME_MAX && *s == lower[i];
}

static float ff_powz(float x, float y) { return x > 0.0f ? toc_powf(x, y) : 0.0f; }
/* q = slope, offset, lin_slope, lin_offset */
static float log_seg(const float *__counted_by(4) q, float x) {
    return q[0] * toc_log2f(ff_fmaxf(q[2] * x + q[3], 1.0e-20f)) + q[1];
}
static float exp_seg(const float *__counted_by(4) q, float y) {
    return (toc_exp2f((y - q[1]) / q[0]) - q[3]) / q[2];
}

/* Parameter i of a parameter list, or the style's default when the file does
 * not give it (a list may be absent or short). */
static float ff_param(const float *_Nullable __counted_by_or_null(nv) vals, size_t nv,
                      size_t i, float def) {
    return (vals && i < nv) ? vals[i] : def;
}

/* Read OpenColorIO's 10 or 13 parameters into the layout tocio.h describes.
 * 0 when the list has the wrong length or a value that cannot work. */
static int gamma_log_vals(const float *_Nullable __counted_by_or_null(nv) v, size_t nv,
                          float p[14]) {
    float base;
    int i;
    if (!v || nv != 10) return 0;
    base = v[5];
    for (i = 0; i < 5; ++i) p[i] = v[i];
    if (!(base > 0.0f) || base == 1.0f || p[0] >= p[1] || p[2] == 0.0f) return 0;
    p[5] = v[6] / toc_log2f(base);
    for (i = 6; i < 9; ++i) p[i] = v[i + 1];
    p[9] = p[3] * ff_powz(p[1] + p[4], p[2]);
    p[10] = p[3] * ff_powz(p[0] + p[4], p[2]);
    return p[3] != 0.0f && p[5] != 0.0f && p[7] != 0.0f;
}
static int double_log_vals(const float *_Nullable __counted_by_or_null(nv) v, size_t nv,
                           float p[14]) {
    float base, lb;
    int i;
    if (!v || nv != 13) return 0;
    base = v[0];
    for (i = 0; i < 12; ++i) p[i] = v[i + 1];
    if (!(base > 0.0f) || base == 1.0f || p[0] > p[1]) return 0;
    lb = toc_log2f(base);
    p[2] = p[2] / lb;
    p[6] = p[6] / lb;
    p[12] = log_seg(p + 2, p[0]);
    p[13] = log_seg(p + 6, p[1]);
    return p[2] != 0.0f && p[4] != 0.0f && p[6] != 0.0f && p[8] != 0.0f;
}

/* The ACES 2.0 styles: a whole peak luminance in nits (not for RGB_TO_JMh), then
 * chromaticities (not for the tone scale, which any would do for). */
static toc_result aces2_vals(toc_op_list *list,
                             const float *_Nullable __counted_by_or_null(nv) v, size_t nv,
                             int stage, int inverse) {
    float lim[8] = {0.64f, 0.33f, 0.3f, 0.6f, 0.15f, 0.06f, 0.3127f, 0.329f};
    float peak = 100.0f;
    int skip = stage != TOC_ACES2_RGB_TO_JMH, n = stage == TOC_ACES2_TONESCALE ? 0 : 8, i;
    if (nv != (size_t)(skip + n)) return TOC_ERROR_PARSE;
    if (skip) peak = ff_param(v, nv, 0, 0.0f);
    if (!(peak >= 1.0f && peak <= 10000.0f) || peak != (float)(int)peak)
        return TOC_ERROR_PARSE;
    for (i = 0; i < n; ++i) lim[i] = ff_param(v, nv, (size_t)skip + (size_t)i, 0.0f);
    for (i = 1; i < 8; i += 2) if (lim[i] == 0.0f) return TOC_ERROR_PARSE;
    return bi_push_aces2_stage(list, peak, lim, stage, inverse);
}

/* Parameter slots a style takes from a file. OpenColorIO's validate() requires
 * an exact count (zero for every style but these two): the glow, red-mod and
 * dark-to-dim kernels use OpenColorIO's own constants, never a file value. */
static int ff_param_slots(int id) {
    switch (id & ~1) {
        case TOC_FF_REC2100_SURROUND: return 1;
        case TOC_FF_ACES_GAMUTCOMP13: return 7;
        default: return 0;
    }
}

/* Build a fixed-function op from a style id and its parameters. Both the YAML
 * BuiltinTransform lowering and the CLF FixedFunction node come here, so the
 * defaults and the count checks live in one place. */
toc_result toc_push_fixedfunc(toc_op_list *list, int id,
                              const float *_Nullable __counted_by_or_null(nv) vals,
                              size_t nv) {
    toc_op *_Nullable op;
    float p[14] = {0};
    int n = 0, k;
    if (id < 0) return TOC_ERROR_UNSUPPORTED;
    if (id >= FF_ACES2)
        return aces2_vals(list, vals, nv, (id - FF_ACES2) / 2, id & 1);
    /* The styles before the gamma/double log take exactly their slot count. */
    if (id < TOC_FF_LIN_TO_GAMMA_LOG && nv != (size_t)ff_param_slots(id))
        return TOC_ERROR_PARSE;
    switch (id & ~1) {
        case TOC_FF_REC2100_SURROUND:
            p[0] = ff_param(vals, nv, 0, 0.78f); n = 1; break;
        case TOC_FF_ACES_GLOW03:
            p[0] = ff_param(vals, nv, 0, 0.075f); p[1] = ff_param(vals, nv, 1, 0.1f);
            n = 2; break;
        case TOC_FF_ACES_GLOW10:
            p[0] = ff_param(vals, nv, 0, 0.05f); p[1] = ff_param(vals, nv, 1, 0.08f);
            n = 2; break;
        case TOC_FF_ACES_DARKTODIM10: /* the inverse style divides by it */
            p[0] = ff_param(vals, nv, 0, 0.9811f); n = 1; break;
        case TOC_FF_ACES_GAMUTCOMP13: /* limits CMY, thresholds CMY, power */
            for (n = 0; n < 7; ++n)
                p[n] = ff_param(vals, nv, (size_t)n, n == 6 ? 1.0f : 0.0f);
            break;
        case TOC_FF_LIN_TO_GAMMA_LOG:
            if (!gamma_log_vals(vals, nv, p)) return TOC_ERROR_PARSE;
            n = 11; break;
        case TOC_FF_LIN_TO_DOUBLE_LOG:
            if (!double_log_vals(vals, nv, p)) return TOC_ERROR_PARSE;
            n = 14; break;
        default: break;
    }
    op = bi_push(list, TOC_OP_FIXEDFUNC);
    if (!op) return TOC_ERROR_OUT_OF_MEMORY;
    op->u.fixedfunc.style = id;
    for (k = 0; k < n; ++k) op->u.fixedfunc.params[k] = p[k];
    op->u.fixedfunc.nparams = n;
    return TOC_SUCCESS;
}

/* ---- OpenColorIO's CTF names for the fixed-function styles ---------------- */
/* FixedFunctionOpData.cpp: the `style` attribute of a FixedFunction node, in
 * lower case (the comparison ignores case, as OpenColorIO's does). The ACES 2.0
 * names are longer than FF_NAME_MAX. */
typedef struct ff_clf_name { char name[32]; unsigned len; int style; } ff_clf_name;
#define FFN(str, id) { str, sizeof(str) - 1u, id },

static const ff_clf_name FF_CLF_NAMES[] = {
    FFN("redmod03fwd", TOC_FF_ACES_RED_MOD_03)
    FFN("redmod03rev", TOC_FF_ACES_RED_MOD_03_INV)
    FFN("redmod10fwd", TOC_FF_ACES_RED_MOD_10)
    FFN("redmod10rev", TOC_FF_ACES_RED_MOD_10_INV)
    FFN("glow03fwd", TOC_FF_ACES_GLOW03)
    FFN("glow03rev", TOC_FF_ACES_GLOW03_INV)
    FFN("glow10fwd", TOC_FF_ACES_GLOW10)
    FFN("glow10rev", TOC_FF_ACES_GLOW10_INV)
    FFN("darktodim10", TOC_FF_ACES_DARKTODIM10)
    FFN("dimtodark10", TOC_FF_ACES_DARKTODIM10_INV)
    FFN("gamutcomp13fwd", TOC_FF_ACES_GAMUTCOMP13)
    FFN("gamutcomp13rev", TOC_FF_ACES_GAMUTCOMP13_INV)
    FFN("surround", TOC_FF_REC2100_SURROUND) /* older name for the forward one */
    FFN("rec2100surroundfwd", TOC_FF_REC2100_SURROUND)
    FFN("rec2100surroundrev", TOC_FF_REC2100_SURROUND_INV)
    FFN("rgb_to_hsv", TOC_FF_RGB_TO_HSV)
    FFN("hsv_to_rgb", TOC_FF_HSV_TO_RGB)
    FFN("xyz_to_xyy", TOC_FF_XYZ_TO_xyY)
    FFN("xyy_to_xyz", TOC_FF_xyY_TO_XYZ)
    FFN("xyz_to_uvy", TOC_FF_XYZ_TO_uvY)
    FFN("uvy_to_xyz", TOC_FF_uvY_TO_XYZ)
    FFN("xyz_to_luv", TOC_FF_XYZ_TO_LUV)
    FFN("luv_to_xyz", TOC_FF_LUV_TO_XYZ)
    FFN("acesoutputtransform20fwd", FF_ACES2 + 2 * TOC_ACES2_OUTPUT)
    FFN("acesoutputtransform20inv", FF_ACES2 + 2 * TOC_ACES2_OUTPUT + 1)
    FFN("rgb_to_jmh_20", FF_ACES2 + 2 * TOC_ACES2_RGB_TO_JMH)
    FFN("tonescalecompress20fwd", FF_ACES2 + 2 * TOC_ACES2_TONESCALE)
    FFN("tonescalecompress20inv", FF_ACES2 + 2 * TOC_ACES2_TONESCALE + 1)
    FFN("gamutcompress20fwd", FF_ACES2 + 2 * TOC_ACES2_GAMUT_COMPRESS)
    FFN("gamutcompress20inv", FF_ACES2 + 2 * TOC_ACES2_GAMUT_COMPRESS + 1)
};
#undef FFN

/* Case-insensitive full match of `s` (sn characters) against the lower-case
 * name `lower` (ln characters). */
static int ff_lower_is(const char *__counted_by(sn) s, size_t sn,
                       const char *__counted_by(ln) lower, size_t ln) {
    size_t i;
    if (sn != ln) return 0;
    for (i = 0; i < sn; ++i) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != lower[i]) return 0;
    }
    return 1;
}

int toc_ff_style_for_clf(const char *__counted_by(vn) name, size_t vn) {
    size_t i;
    for (i = 0; i < sizeof(FF_CLF_NAMES) / sizeof(FF_CLF_NAMES[0]); ++i) {
        size_t cap = sizeof FF_CLF_NAMES[i].name;
        const char *__counted_by(cap) lower = FF_CLF_NAMES[i].name;
        size_t ln = (size_t)FF_CLF_NAMES[i].len;
        if (ln <= cap && ff_lower_is(name, vn, lower, ln)) return FF_CLF_NAMES[i].style;
    }
    return -1;
}

toc_result toc_lower_fixedfunc(toc_op_list *list, const toc_node *node,
                               int invert) {
    const char *_Nullable style = bi_scalar(bi_map_get(node, "style"));
    const toc_node *_Nullable params = bi_map_get(node, "params");
    float v[14] = {0};
    size_t i, np = 0;
    int id = -1;

    if (!style) return TOC_ERROR_PARSE;
    for (i = 0; id < 0 && i < sizeof(FF_NAMES) / sizeof(FF_NAMES[0]); ++i)
        if (ff_name_is(style, FF_NAMES[i].name)) id = FF_NAMES[i].style;
    if (id < 0) return TOC_ERROR_UNSUPPORTED;
    if (invert) id ^= 1; /* styles come in forward/inverse pairs */
    if (params && params->kind == TOC_NODE_SEQ) np = params->n_items;
    else if (params && !toc_is_null_node(params)) return TOC_ERROR_PARSE;
    /* A list longer than the op holds, or an item that is not a number, stops
     * the copy: the remaining slots take their defaults. */
    for (i = 0; i < np && i < 14 && params; ++i) {
        const char *_Nullable s = bi_scalar(toc_sc_node_item(params, i));
        if (!s || !toc_scan_float(toc_sc_span(s, toc_strlen(s)), toc_strlen(s), &v[i]))
            break;
    }
    return toc_push_fixedfunc(list, id, v, i < np ? i : np);
}

/* ---- Per-style private helpers ------------------------------------------- */

/* ---- ACES Red Mod 03/10: hue-weighted saturation modulation --------------- */

/* Calculate hue weight using quadratic B-spline (from OCIO). */
static float redmod_hue_weight(float red, float grn, float blu,
                                float inv_width) {
    float a = 2.0f * red - (grn + blu);
    float b = 1.7320508075688772f * (grn - blu);
    float hue = ff_atan2f(b, a);
    float knot = hue * inv_width + 2.0f;
    int j = (int)knot;
    if (j < 0 || j >= 4) return 0.0f;
    {
        static const float M[4][4] = {
            {0.25f, 0.00f, 0.00f, 0.00f},
            {-0.75f, 0.75f, 0.75f, 0.25f},
            {0.75f, -1.50f, 0.00f, 1.00f},
            {-0.25f, 0.75f, -0.75f, 0.25f}};
        float t = knot - (float)j;
        const float *coefs = M[j];
        return coefs[3] + t * (coefs[2] + t * (coefs[1] + t * coefs[0]));
    }
}

static float redmod_sat_weight(float red, float grn, float blu) {
    float mn = ff_fminf(red, ff_fminf(grn, blu));
    float mx = ff_fmaxf(red, ff_fmaxf(grn, blu));
    float s_num = ff_fmaxf(1e-10f, mx) - ff_fmaxf(1e-10f, mn);
    float s_den = ff_fmaxf(1e-2f, mx);
    return s_num / s_den;
}

/* `restore`: keep the hue by moving the middle channel along with red, as
 * RedMod03 does; RedMod10 changes red alone. */
static void apply_redmod_fwd(float px[3], float scale, float pivot,
                              float inv_width, int restore) {
    float red = px[0], grn = px[1], blu = px[2];
    float f_H = redmod_hue_weight(red, grn, blu, inv_width);
    if (f_H > 0.0f) {
        float f_S = redmod_sat_weight(red, grn, blu);
        float one_minus_scale = 1.0f - scale;
        float newRed = red + f_H * f_S * (pivot - red) * one_minus_scale;
        if (!restore) {
            /* red alone */
        } else if (grn >= blu) {
            float hue_fac = (grn - blu) / ff_fmaxf(1e-10f, red - blu);
            grn = hue_fac * (newRed - blu) + blu;
        } else {
            float hue_fac = (blu - grn) / ff_fmaxf(1e-10f, red - grn);
            blu = hue_fac * (newRed - grn) + grn;
        }
        red = newRed;
    }
    px[0] = red; px[1] = grn; px[2] = blu;
}

static void apply_redmod_inv(float px[3], float scale, float pivot,
                              float inv_width, int restore) {
    float red = px[0], grn = px[1], blu = px[2];
    float f_H = redmod_hue_weight(red, grn, blu, inv_width);
    if (f_H > 0.0f) {
        float one_minus_scale = 1.0f - scale;
        float minChan = ff_fminf(grn, blu);
        float a = f_H * one_minus_scale - 1.0f;
        float b = red - f_H * (pivot + minChan) * one_minus_scale;
        float c_val = f_H * pivot * minChan * one_minus_scale;
        float disc = b * b - 4.0f * a * c_val;
        float newRed = disc >= 0.0f ? (-b - toc_sqrtf(disc)) / (2.0f * a) : red;
        if (!restore) {
            /* red alone */
        } else if (grn >= blu) {
            float hue_fac = (grn - blu) / ff_fmaxf(1e-10f, red - blu);
            grn = hue_fac * (newRed - blu) + blu;
        } else {
            float hue_fac = (blu - grn) / ff_fmaxf(1e-10f, red - grn);
            blu = hue_fac * (newRed - grn) + grn;
        }
        red = newRed;
    }
    px[0] = red; px[1] = grn; px[2] = blu;
}

/* ---- ACES Glow: sigmoid-weighted luminance-dependent glow ----------------- */
static float glow_yc(float red, float grn, float blu) {
    float c = blu * (blu - grn) + grn * (grn - red) + red * (red - blu);
    float chroma = c > 0.0f ? toc_sqrtf(c) : 0.0f;
    return (blu + grn + red + 1.75f * chroma) / 3.0f;
}

static float glow_sigmoid(float sat) {
    float x = (sat - 0.4f) * 5.0f;
    float sign = ff_copysignf(1.0f, x);
    float t = ff_fmaxf(0.0f, 1.0f - 0.5f * sign * x);
    return (1.0f + sign * (1.0f - t * t)) * 0.5f;
}

static void apply_glow_fwd(float px[3], float glowGain, float glowMid) {
    float red = px[0], grn = px[1], blu = px[2];
    float YC = glow_yc(red, grn, blu);
    float sat = redmod_sat_weight(red, grn, blu);
    float s = glow_sigmoid(sat);
    float GG = glowGain * s;
    float gm = glowMid;
    float glowGainOut;
    if (YC >= gm * 2.0f) {
        glowGainOut = 0.0f;
    } else if (YC <= gm * 2.0f / 3.0f) {
        glowGainOut = GG;
    } else {
        glowGainOut = GG * (gm / YC - 0.5f);
    }
    float addedGlow = 1.0f + glowGainOut;
    px[0] = red * addedGlow; px[1] = grn * addedGlow; px[2] = blu * addedGlow;
}

static void apply_glow_inv(float px[3], float glowGain, float glowMid) {
    float red = px[0], grn = px[1], blu = px[2];
    float YC = glow_yc(red, grn, blu);
    float sat = redmod_sat_weight(red, grn, blu);
    float s = glow_sigmoid(sat);
    float GG = glowGain * s;
    float gm = glowMid;
    float glowGainOut;
    if (YC >= gm * 2.0f) {
        glowGainOut = 0.0f;
    } else if (YC <= (1.0f + GG) * gm * 2.0f / 3.0f) {
        glowGainOut = -GG / (1.0f + GG);
    } else {
        glowGainOut = GG * (gm / YC - 0.5f) / (GG * 0.5f - 1.0f);
    }
    float reducedGlow = 1.0f + glowGainOut;
    px[0] = red * reducedGlow; px[1] = grn * reducedGlow; px[2] = blu * reducedGlow;
}

/* ---- ACES Dark-to-Dim: apply Y^(gamma-1) scaling on AP1 luminance -------- */
static void apply_darktodim(float px[3], float gamma_minus_one) {
    float Y = ff_fmaxf(1e-10f,
        0.27222871678091454f * px[0] +
        0.67408176581114831f * px[1] +
        0.053689517407937051f * px[2]);
    float s = toc_powf(Y, gamma_minus_one);
    px[0] *= s; px[1] *= s; px[2] *= s;
}

/* ---- ACES Gamut Comp 13: parametric distance compression per axis --------- */
static float gc_compress(float dist, float thr, float scale, float power) {
    float nd = (dist - thr) / scale;
    float p = toc_powf(nd, power);
    float ip = 1.0f / power;
    return thr + scale * nd / toc_powf(1.0f + p, ip);
}

static float gc_uncompress(float dist, float thr, float scale, float power) {
    if (dist >= thr + scale) return dist;
    float nd = (dist - thr) / scale;
    float p = toc_powf(nd, power);
    float ip = 1.0f / power;
    return thr + scale * toc_powf(-(p / (p - 1.0f)), ip);
}

static float gc_apply(float val, float ach, float thr, float scale,
                       float power, int invert) {
    if (ach == 0.0f) return 0.0f;
    float dist = (ach - val) / ff_fabsf(ach);
    if (dist < thr) return val;
    float compr = invert ? gc_uncompress(dist, thr, scale, power)
                         : gc_compress(dist, thr, scale, power);
    return ach - compr * ff_fabsf(ach);
}

/* Gamut-compression scale: chosen so the limit distance maps exactly to the
 * gamut boundary, f(lim)=1, which gives
 *   scale = (lim-thr) / ((((lim-thr)/(1-thr))^power) - 1)^(1/power).
 * The real ACES limits are > 1 (distance from achromatic at the cusp); for a
 * degenerate lim <= 1 there is nothing outside the gamut to compress. */
static float gc_scale(float lim, float thr, float power) {
    float ip, t, d;
    if (lim <= 1.0f || thr >= 1.0f || power == 0.0f || power != power) return 1.0f;
    ip = 1.0f / power;
    t = (lim - thr) / (1.0f - thr); /* > 1, so t^power - 1 > 0 */
    d = toc_powf(toc_powf(t, power) - 1.0f, ip);
    return (d != 0.0f) ? (lim - thr) / d : 1.0f;
}

/* ---- RGB/HSV conversions ------------------------------------------------- */
static void apply_rgb_to_hsv(float px[3]) {
    float r = px[0], g = px[1], b = px[2];
    float mn = ff_fminf(r, ff_fminf(g, b));
    float mx = ff_fmaxf(r, ff_fmaxf(g, b));
    float val = mx, sat = 0.0f, hue = 0.0f;
    if (mn != mx) {
        float delta = mx - mn;
        if (mx != 0.0f) sat = delta / mx;
        if (r == mx)
            hue = (g - b) / delta;
        else if (g == mx)
            hue = 2.0f + (b - r) / delta;
        else
            hue = 4.0f + (r - g) / delta;
        if (hue < 0.0f) hue += 6.0f;
        hue *= 0.16666666666666666f;
    }
    if (mn < 0.0f) val += mn;
    if (-mn > mx) sat = (mx - mn) / -mn;
    px[0] = hue; px[1] = sat; px[2] = val;
}

static void apply_hsv_to_rgb(float px[3]) {
    float h = (px[0] - ff_floorf(px[0])) * 6.0f;
    float s = ff_clampf(px[1], 0.0f, 1.999f);
    float v = px[2];
    float r = ff_clampf(ff_fabsf(h - 3.0f) - 1.0f, 0.0f, 1.0f);
    float g = ff_clampf(2.0f - ff_fabsf(h - 2.0f), 0.0f, 1.0f);
    float b = ff_clampf(2.0f - ff_fabsf(h - 4.0f), 0.0f, 1.0f);
    float rgb_max = v, rgb_min = v * (1.0f - s);
    if (s > 1.0f) {
        rgb_min = v * (1.0f - s) / (2.0f - s);
        rgb_max = v - rgb_min;
    }
    if (v < 0.0f) {
        rgb_min = v / (2.0f - s);
        rgb_max = v - rgb_min;
    }
    float delta = rgb_max - rgb_min;
    px[0] = r * delta + rgb_min;
    px[1] = g * delta + rgb_min;
    px[2] = b * delta + rgb_min;
}

/* ---- XYZ / xyY conversions ------------------------------------------------ */
static void apply_xyz_to_xyy(float px[3]) {
    float X = px[0], Y = px[1], Z = px[2];
    float d = (X + Y + Z);
    d = (d == 0.0f) ? 0.0f : 1.0f / d;
    px[0] = X * d;
    px[1] = Y * d;
    px[2] = Y;
}

static void apply_xyy_to_xyz(float px[3]) {
    float x = px[0], y = px[1], Y = px[2];
    float d = (y == 0.0f) ? 0.0f : 1.0f / y;
    px[0] = Y * x * d;
    px[1] = Y;
    px[2] = Y * (1.0f - x - y) * d;
}

/* ---- XYZ / uvY conversions ------------------------------------------------ */
static void apply_xyz_to_uvy(float px[3]) {
    float X = px[0], Y = px[1], Z = px[2];
    float d = X + 15.0f * Y + 3.0f * Z;
    d = (d == 0.0f) ? 0.0f : 1.0f / d;
    px[0] = 4.0f * X * d;
    px[1] = 9.0f * Y * d;
    px[2] = Y;
}

static void apply_uvy_to_xyz(float px[3]) {
    float u = px[0], v = px[1], Y = px[2];
    float d = (v == 0.0f) ? 0.0f : 1.0f / v;
    float X = (9.0f / 4.0f) * Y * u * d;
    float Z = (3.0f / 4.0f) * Y * (4.0f - u - 6.666666666666667f * v) * d;
    px[0] = X;
    px[1] = Y;
    px[2] = Z;
}

/* ---- XYZ / LUV (CIELUV, D65 white) ---------------------------------------- */
static void apply_xyz_to_luv(float px[3]) {
    float X = px[0], Y = px[1], Z = px[2];
    float d = X + 15.0f * Y + 3.0f * Z;
    d = (d == 0.0f) ? 0.0f : 1.0f / d;
    float u = 4.0f * X * d;
    float v = 9.0f * Y * d;
    float Lstar = (Y <= 0.008856451679f)
                      ? 9.0329629629629608f * Y
                      : 1.16f * toc_powf(Y, 0.333333333f) - 0.16f;
    float ustar = 13.0f * Lstar * (u - 0.19783001f);
    float vstar = 13.0f * Lstar * (v - 0.46831999f);
    px[0] = Lstar; px[1] = ustar; px[2] = vstar;
}

static void apply_luv_to_xyz(float px[3]) {
    float Lstar = px[0], ustar = px[1], vstar = px[2];
    float d = (Lstar == 0.0f) ? 0.0f : 0.076923076923076927f / Lstar;
    float u = ustar * d + 0.19783001f;
    float v = vstar * d + 0.46831999f;
    float tmp = (Lstar + 0.16f) * 0.86206896551724144f;
    float Y = (Lstar <= 0.08f) ? 0.11070564598794539f * Lstar
                               : tmp * tmp * tmp;
    float dd = (v == 0.0f) ? 0.0f : 0.25f / v;
    float X = 9.0f * Y * u * dd;
    float Z = Y * (12.0f - 3.0f * u - 20.0f * v) * dd;
    px[0] = X; px[1] = Y; px[2] = Z;
}

/* ---- FixedFunction apply (the single dispatch point) ----------------------- */
/* ---- HDR display transfer functions (per-channel) ------------------------ */
#define TOC_LN2 0.6931471805599453f
#define TOC_LOG2E 1.4426950408889634f

/* SMPTE ST 2084 (PQ). Input is in nits/100 (1.0 == 100 cd/m^2, the OCIO/ACES
 * convention); internally scaled by 0.01 so 1.0 PQ == 10000 cd/m^2. Like OCIO,
 * both directions mirror negative values about zero. Decoding saturates at the
 * largest half, where OCIO's PQ display tables end: that is code value ~1.547,
 * and the curve itself has a pole at ~1.992. */
#define TOC_PQ_LIN_MAX 65504.0f
static float pq_encode(float L) {
    float m1 = 0.1593017578125f, m2 = 78.84375f;
    float c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    float a = L < 0.0f ? -L : L, Lm, r;
    if (a == 0.0f) return 0.0f;
    Lm = toc_powf(a * 0.01f, m1);
    r = toc_powf((c1 + c2 * Lm) / (1.0f + c3 * Lm), m2);
    return L < 0.0f ? -r : r;
}
static float pq_decode(float N) {
    float m1 = 0.1593017578125f, m2 = 78.84375f;
    float c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    float a = N < 0.0f ? -N : N, Np, num, r;
    if (a == 0.0f) return 0.0f;
    if (a >= 1.6f) {
        r = TOC_PQ_LIN_MAX; /* keeps the denominator below away from its pole */
    } else {
        Np = toc_powf(a, 1.0f / m2);
        num = Np - c1;
        if (num < 0.0f) num = 0.0f;
        r = toc_powf(num / (c2 - c3 * Np), 1.0f / m1) * 100.0f;
        if (r > TOC_PQ_LIN_MAX) r = TOC_PQ_LIN_MAX;
    }
    return N < 0.0f ? -r : r;
}
/* Rec.2100 HLG OETF (per-channel; the OOTF/system-gamma is not applied here).
 * Both directions mirror negative values about zero, like OCIO. */
static float hlg_encode(float E) {
    float a = 0.17883277f, b = 0.28466892f, c = 0.55991073f;
    float x = E < 0.0f ? -E : E, r;
    if (x == 0.0f) return 0.0f;
    if (x <= 1.0f / 12.0f) r = toc_sqrtf(3.0f * x);
    else r = a * (toc_log2f(12.0f * x - b) * TOC_LN2) + c;
    return E < 0.0f ? -r : r;
}
static float hlg_decode(float Ep) {
    float a = 0.17883277f, b = 0.28466892f, c = 0.55991073f;
    float x = Ep < 0.0f ? -Ep : Ep, r;
    if (x <= 0.5f) r = x * x / 3.0f;
    else r = (toc_exp2f(((x - c) / a) * TOC_LOG2E) + b) / 12.0f;
    return Ep < 0.0f ? -r : r;
}

/* ---- Camera and film log curves (per-channel) --------------------------- */
/* Apple Log: a square-root toe under a log segment. Codes below 0 decode to the
 * bottom of the toe, and anything below that encodes to 0. The exponent stops
 * at 2^120 so that a wild code value cannot turn into inf - inf in the gamut
 * matrix that follows. */
static float apple_log_encode(float x) {
    float p = x + 0.05641088f;
    if (p <= 0.0f) return 0.0f;
    if (x < 0.01f) return 47.28711236f * p * p;
    return 0.08550479f * toc_log2f(x + 0.00964052f) + 0.69336945f;
}
static float apple_log_decode(float y) {
    float t;
    if (y <= 0.0f) return -0.05641088f;
    if (y < 0.208555316f) return toc_sqrtf(y / 47.28711236f) - 0.05641088f;
    t = (y - 0.69336945f) / 0.08550479f;
    if (t > 120.0f) t = 120.0f;
    return toc_exp2f(t) - 0.00964052f;
}
/* Canon Log 2 / 3: log curves mirrored about the code value of black, Log 3
 * with a linear segment in the middle. Linear 1.0 is 0.9 on Canon's scale. */
static float canon_log2_encode(float x) {
    float a = x < 0.0f ? -x : x;
    float r = 0.0726568315f * toc_log2f(1.0f + a * 96.7770833f);
    return x < 0.0f ? 0.092864125f - r : 0.092864125f + r;
}
static float canon_log2_decode(float y) {
    float d = y - 0.092864125f, a = d < 0.0f ? -d : d;
    float r = (toc_exp2f(a * 13.7633307f) - 1.0f) / 96.7770833f;
    return d < 0.0f ? -r : r;
}
static float canon_log3_encode(float x) {
    float a = x < 0.0f ? -x : x, r;
    if (a <= 0.0126f) r = a * 2.19497756f;
    else r = 0.11055882f * toc_log2f(1.0f + a * 16.6480556f) - 0.00271682f;
    return x < 0.0f ? 0.12512219f - r : 0.12512219f + r;
}
static float canon_log3_decode(float y) {
    float d = y - 0.12512219f, a = d < 0.0f ? -d : d, r;
    if (a <= 0.02765672f) r = a / 2.19497756f;
    else r = (toc_exp2f((a + 0.00271682f) * 9.04495906f) - 1.0f) / 16.6480556f;
    return d < 0.0f ? -r : r;
}
/* ADX: channel independent density <-> relative exposure. The Academy's table
 * of log10 exposure is concave, so it is the lowest of the lines through its
 * segments {density, log10 exposure, slope}, and its inverse the highest.
 * The ends (-10 and log10(65504)) are where OCIO's table for it saturates. */
#define TOC_ADX_LINES 10
#define TOC_ADX_LOG_MAX 4.8162678f
static const float ADX_LINE[TOC_ADX_LINES][3] = {
    {-0.19f, -6.0f, 16.3914068f},
    {0.01f, -2.72171865f, 11.1111111f},
    {0.028f, -2.52171864f, 7.69230769f},
    {0.054f, -2.32171864f, 4.87804878f},
    {0.095f, -2.12171865f, 4.0f},
    {0.145f, -1.92171864f, 2.66666667f},
    {0.22f, -1.72171864f, 2.5f},
    {0.3f, -1.52171864f, 2.0f},
    {0.5f, -1.12171865f, 1.95172968f},
    {0.6f, -0.926545677f, 1.81818182f}};
static float adx_encode(float x) {
    float y = x > 1e-10f ? toc_log2f(x) * 0.301029996f : -10.0f, d;
    int i;
    if (y > TOC_ADX_LOG_MAX) y = TOC_ADX_LOG_MAX;
    d = -1.0f;
    for (i = 0; i < TOC_ADX_LINES; ++i) {
        float t = ADX_LINE[i][0] + (y - ADX_LINE[i][1]) / ADX_LINE[i][2];
        if (t > d) d = t;
    }
    return d;
}
static float adx_decode(float d) {
    float y = TOC_ADX_LOG_MAX;
    int i;
    for (i = 0; i < TOC_ADX_LINES; ++i) {
        float t = ADX_LINE[i][1] + (d - ADX_LINE[i][0]) * ADX_LINE[i][2];
        if (t < y) y = t;
    }
    if (y < -10.0f) y = -10.0f;
    return toc_exp2f(y * 3.32192809f);
}

/* ACES 1.x: a tone-curve spline in log10-log10 space and its inverse. */
static float a1_fwd(int s, float x) {
    const toc_a1_spline *sp = &TOC_A1_SPLINE[s];
    float e = ff_fmaxf(x - sp->kend, 0.0f), t;
    int i = sp->first, j;
    for (j = sp->first + 1; j < sp->first + sp->count; ++j)
        if (x >= TOC_A1_SEG[j][0]) i = j;
    t = ff_fmaxf(ff_fminf(x, sp->kend) - TOC_A1_SEG[i][0], 0.0f);
    return ((TOC_A1_SEG[i][1] * t + TOC_A1_SEG[i][2]) * t + TOC_A1_SEG[i][3]) +
           e * sp->slope;
}
static float a1_rev(int s, float y) {
    const toc_a1_spline *sp = &TOC_A1_SPLINE[s];
    int i = sp->first, j;
    float b, c;
    if (y <= TOC_A1_SEG[i][3]) return TOC_A1_SEG[i][0];
    if (y >= sp->yend)
        return sp->slope > 0.0f ? sp->kend + (y - sp->yend) / sp->slope : sp->kend;
    for (j = sp->first + 1; j < sp->first + sp->count; ++j)
        if (y >= TOC_A1_SEG[j][3]) i = j;
    c = TOC_A1_SEG[i][3] - y;
    b = TOC_A1_SEG[i][2];
    return TOC_A1_SEG[i][0] -
           2.0f * c / (b + toc_sqrtf(b * b - 4.0f * TOC_A1_SEG[i][1] * c));
}
static float a1_tonecurve(float peak, float x, int inv) {
    int c = toc_a1_curve_for(peak);
    int a = TOC_A1_CURVE[c].first, b = TOC_A1_CURVE[c].second;
    x = toc_log2f(ff_fmaxf(x, 1.0e-20f)) * 0.301029996f;
    if (!inv) {
        x = a1_fwd(a, x);
        if (b >= 0) x = a1_fwd(b, x);
    } else {
        if (b >= 0) x = a1_rev(b, x);
        x = a1_rev(a, x);
    }
    return toc_exp2f(x * 3.32192809f);
}
/* Quadratic roll-off from 0.5 so that 1 lands on white w. */
static float a1_rollwhite(float x, float w) {
    float t = 2.0f - 2.0f * x, b = 2.0f * w - 1.5f;
    if (t > 1.0f) return x;
    return t < 0.0f ? w - t * b : w - (t * (1.0f - w) + b) * t;
}
static float a1_rollwhite_inv(float y, float w) {
    float b = 2.0f * w - 1.5f, e = w - y, t;
    if (y < 0.5f) return y;
    t = e < 0.0f ? e / b
                 : 2.0f * e / (b + toc_sqrtf(b * b + 4.0f * (1.0f - w) * e));
    return 1.0f - 0.5f * t;
}

static float acescc_encode(float x) {
    if (x < 3.0517578125e-5f) x = 1.52587890625e-5f + 0.5f * x;
    return (toc_log2f(ff_fmaxf(x, 1.0e-20f)) + 9.72f) / 17.52f;
}
static float acescc_decode(float y) {
    float p = toc_exp2f(y * 17.52f - 9.72f);
    return y < -0.301369863f ? 2.0f * (p - 1.52587890625e-5f) : p;
}

/* ---- HSY (OCIO's hue / saturation / luma) --------------------------------- */
static void rgb_to_hsy(float px[3], int mode) {
    float r = px[0], g = px[1], b = px[2], h = 0.0f, s;
    float mn = ff_fminf(r, ff_fminf(g, b)), mx = ff_fmaxf(r, ff_fmaxf(g, b));
    float l = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    float d = ff_fabsf(r - l) + ff_fabsf(g - l) + ff_fabsf(b - l);
    if (mode == TOC_FF_RGB_TO_HSY_LIN) { /* a constant gain near black */
        float hi = d / ff_fmaxf(0.07f * d + 1.0e-6f, 0.15f + (r + g + b));
        float al = ff_clampf((l - 0.001f) / 0.009f, 0.0f, 1.0f);
        s = (d * 5.0f + al * (hi - d * 5.0f)) * 1.4f;
    } else {
        s = d * (mode == TOC_FF_RGB_TO_HSY_LOG ? 4.0f : 1.25f);
    }
    if (mn != mx) {
        if (r == mx) h = 1.0f + (g - b) / (mx - mn);
        else if (g == mx) h = 3.0f + (b - r) / (mx - mn);
        else h = 5.0f + (r - g) / (mx - mn);
        h = h * 0.16666667f;
    }
    px[0] = h; px[1] = s; px[2] = l;
}
static void hsy_to_rgb(float px[3], int mode) {
    float h = px[0] - 0.16666667f, s = px[1], l = px[2], r, g, b, k, d;
    if (l < 0.0f) h = h + 0.5f;
    h = (h - ff_floorf(h)) * 6.0f;
    r = ff_clampf(ff_fabsf(h - 3.0f) - 1.0f, 0.0f, 1.0f);
    g = ff_clampf(2.0f - ff_fabsf(h - 2.0f), 0.0f, 1.0f);
    b = ff_clampf(2.0f - ff_fabsf(h - 4.0f), 0.0f, 1.0f);
    k = l / (0.2126f * r + 0.7152f * g + 0.0722f * b);
    r = r * k; g = g * k; b = b * k;
    d = ff_fabsf(r - l) + ff_fabsf(g - l) + ff_fabsf(b - l);
    if (mode == TOC_FF_HSY_LIN_TO_RGB) {
        float q = r + g + b - 3.0f * l, u = 0.15f + 3.0f * l;
        float al = ff_clampf((l - 0.001f) / 0.009f, 0.0f, 1.0f);
        s = s / 1.4f;
        if (al >= 1.0f) {
            k = ff_fminf(s * u / ff_fmaxf(1.0e-6f, d - s * q), 50.0f);
        } else if (al <= 0.0f) {
            k = s / ff_fmaxf(1.0e-10f, d * 5.0f);
        } else { /* the gain solves a quadratic between the two */
            float w = d * 5.0f * (1.0f - al), a2 = w * q, c2 = -s * u;
            float b2 = w * u + d * al - s * q, t = b2 * b2 - 4.0f * a2 * c2;
            t = t > 0.0f ? toc_sqrtf(t) : 0.0f;
            k = 2.0f * c2 / (-t - b2);
            if (!(k >= 0.0f)) k = 2.0f * c2 / (t - b2);
        }
    } else {
        k = s / ff_fmaxf(1.0e-10f, d * (mode == TOC_FF_HSY_LOG_TO_RGB ? 4.0f : 1.25f));
    }
    px[0] = l + k * (r - l);
    px[1] = l + k * (g - l);
    px[2] = l + k * (b - l);
}

/* ---- gamma + log and log + linear + log curves (params as in tocio.h) ----- */
static float gamma_log_encode(const float p[14], float x) {
    float d = x - p[0], e = ff_fabsf(d) + p[0];
    float y = e < p[1] ? p[3] * ff_powz(e + p[4], p[2]) : log_seg(p + 5, e);
    return d < 0.0f ? -y : y;
}
static float gamma_log_decode(const float p[14], float y) {
    float d = y - p[10], e = ff_fabsf(d) + p[10];
    float x = e < p[9] ? ff_powz(e / p[3], 1.0f / p[2]) - p[4] : exp_seg(p + 5, e);
    return d < 0.0f ? -x : x;
}
static float double_log_encode(const float p[14], float x) {
    if (x <= p[0]) return log_seg(p + 2, x);
    return x < p[1] ? p[10] * x + p[11] : log_seg(p + 6, x);
}
static float double_log_decode(const float p[14], float y) {
    if (y <= p[12]) return exp_seg(p + 2, y);
    return y < p[13] ? (y - p[11]) / p[10] : exp_seg(p + 6, y);
}

void toc_fixedfunc_apply_pixel(const toc_op *op, float *__counted_by(ch) px, int ch) {
    const float *p = op->u.fixedfunc.params;
    int i;
    (void)ch;
    switch (op->u.fixedfunc.style) {
        case TOC_FF_LIN_TO_PQ:
            px[0] = pq_encode(px[0]); px[1] = pq_encode(px[1]);
            px[2] = pq_encode(px[2]); return;
        case TOC_FF_PQ_TO_LIN:
            px[0] = pq_decode(px[0]); px[1] = pq_decode(px[1]);
            px[2] = pq_decode(px[2]); return;
        case TOC_FF_LIN_TO_HLG:
            px[0] = hlg_encode(px[0]); px[1] = hlg_encode(px[1]);
            px[2] = hlg_encode(px[2]); return;
        case TOC_FF_HLG_TO_LIN:
            px[0] = hlg_decode(px[0]); px[1] = hlg_decode(px[1]);
            px[2] = hlg_decode(px[2]); return;
        case TOC_FF_LIN_TO_APPLE_LOG:
            px[0] = apple_log_encode(px[0]); px[1] = apple_log_encode(px[1]);
            px[2] = apple_log_encode(px[2]); return;
        case TOC_FF_APPLE_LOG_TO_LIN:
            px[0] = apple_log_decode(px[0]); px[1] = apple_log_decode(px[1]);
            px[2] = apple_log_decode(px[2]); return;
        case TOC_FF_LIN_TO_CANON_LOG2:
            px[0] = canon_log2_encode(px[0]); px[1] = canon_log2_encode(px[1]);
            px[2] = canon_log2_encode(px[2]); return;
        case TOC_FF_CANON_LOG2_TO_LIN:
            px[0] = canon_log2_decode(px[0]); px[1] = canon_log2_decode(px[1]);
            px[2] = canon_log2_decode(px[2]); return;
        case TOC_FF_LIN_TO_CANON_LOG3:
            px[0] = canon_log3_encode(px[0]); px[1] = canon_log3_encode(px[1]);
            px[2] = canon_log3_encode(px[2]); return;
        case TOC_FF_CANON_LOG3_TO_LIN:
            px[0] = canon_log3_decode(px[0]); px[1] = canon_log3_decode(px[1]);
            px[2] = canon_log3_decode(px[2]); return;
        case TOC_FF_LIN_TO_ADX:
            px[0] = adx_encode(px[0]); px[1] = adx_encode(px[1]);
            px[2] = adx_encode(px[2]); return;
        case TOC_FF_ADX_TO_LIN:
            px[0] = adx_decode(px[0]); px[1] = adx_decode(px[1]);
            px[2] = adx_decode(px[2]); return;
        case TOC_FF_RGB_TO_HSY_LIN:
        case TOC_FF_RGB_TO_HSY_LOG:
        case TOC_FF_RGB_TO_HSY_VID:
            rgb_to_hsy(px, op->u.fixedfunc.style); return;
        case TOC_FF_HSY_LIN_TO_RGB:
        case TOC_FF_HSY_LOG_TO_RGB:
        case TOC_FF_HSY_VID_TO_RGB:
            hsy_to_rgb(px, op->u.fixedfunc.style); return;
        case TOC_FF_LIN_TO_GAMMA_LOG:
            for (i = 0; i < 3; ++i) px[i] = gamma_log_encode(p, px[i]);
            return;
        case TOC_FF_GAMMA_LOG_TO_LIN:
            for (i = 0; i < 3; ++i) px[i] = gamma_log_decode(p, px[i]);
            return;
        case TOC_FF_LIN_TO_DOUBLE_LOG:
            for (i = 0; i < 3; ++i) px[i] = double_log_encode(p, px[i]);
            return;
        case TOC_FF_DOUBLE_LOG_TO_LIN:
            for (i = 0; i < 3; ++i) px[i] = double_log_decode(p, px[i]);
            return;
        case TOC_FF_LIN_TO_ACESCC:
            px[0] = acescc_encode(px[0]); px[1] = acescc_encode(px[1]);
            px[2] = acescc_encode(px[2]); return;
        case TOC_FF_ACESCC_TO_LIN:
            px[0] = acescc_decode(px[0]); px[1] = acescc_decode(px[1]);
            px[2] = acescc_decode(px[2]); return;
        case TOC_FF_ACES_TONECURVE10:
        case TOC_FF_ACES_TONECURVE10_INV: {
            int inv = op->u.fixedfunc.style == TOC_FF_ACES_TONECURVE10_INV, c;
            for (c = 0; c < 3; ++c)
                px[c] = a1_tonecurve(op->u.fixedfunc.params[0], px[c], inv);
            return;
        }
        case TOC_FF_ACES_ROLLWHITE10:
        case TOC_FF_ACES_ROLLWHITE10_INV: {
            int inv = op->u.fixedfunc.style == TOC_FF_ACES_ROLLWHITE10_INV, c;
            float w = op->u.fixedfunc.params[0];
            for (c = 0; c < 3; ++c)
                px[c] = inv ? a1_rollwhite_inv(px[c], w) : a1_rollwhite(px[c], w);
            return;
        }
        case TOC_FF_REC2100_SURROUND:
        case TOC_FF_REC2100_SURROUND_INV: {
            float g = op->u.fixedfunc.params[0];
            float Y = 0.2627f * px[0] + 0.6780f * px[1] + 0.0593f * px[2];
            float e = (op->u.fixedfunc.style == TOC_FF_REC2100_SURROUND)
                          ? (g - 1.0f)
                          : (1.0f / g - 1.0f);
            /* Mirrored, with OCIO's floor so that dark colours are not gained
             * up without limit. */
            float mn = (op->u.fixedfunc.style == TOC_FF_REC2100_SURROUND)
                           ? TOC_SURROUND_MIN_LUM
                           : toc_powf(TOC_SURROUND_MIN_LUM, g);
            if (Y < 0.0f) Y = -Y;
            if (Y < mn) Y = mn;
            Y = toc_powf(Y, e);
            px[0] *= Y; px[1] *= Y; px[2] *= Y;
            return;
        }

        /* ACES Glow 03/10 forward */
        case TOC_FF_ACES_GLOW03:
        case TOC_FF_ACES_GLOW10:
            apply_glow_fwd(px, op->u.fixedfunc.params[0],
                           op->u.fixedfunc.params[1]);
            return;

        /* ACES Glow 03/10 inverse */
        case TOC_FF_ACES_GLOW03_INV:
        case TOC_FF_ACES_GLOW10_INV:
            apply_glow_inv(px, op->u.fixedfunc.params[0],
                           op->u.fixedfunc.params[1]);
            return;

        /* ACES Dark-to-Dim 10 */
        case TOC_FF_ACES_DARKTODIM10:
            apply_darktodim(px, op->u.fixedfunc.params[0] - 1.0f);
            return;
        case TOC_FF_ACES_DARKTODIM10_INV: {
            float g = op->u.fixedfunc.params[0];
            apply_darktodim(px, (1.0f / g) - 1.0f);
            return;
        }

        /* ACES Gamut Comp 13 */
        case TOC_FF_ACES_GAMUTCOMP13:
        case TOC_FF_ACES_GAMUTCOMP13_INV: {
            int inv = (op->u.fixedfunc.style == TOC_FF_ACES_GAMUTCOMP13_INV);
            const float *p = op->u.fixedfunc.params;
            float limC = p[0], limM = p[1], limY = p[2];
            float thrC = p[3], thrM = p[4], thrY = p[5];
            float power = p[6];
            float sc = gc_scale(limC, thrC, power);
            float sm = gc_scale(limM, thrM, power);
            float sy = gc_scale(limY, thrY, power);
            float ach = ff_fmaxf(px[0], ff_fmaxf(px[1], px[2]));
            px[0] = gc_apply(px[0], ach, thrC, sc, power, inv);
            px[1] = gc_apply(px[1], ach, thrM, sm, power, inv);
            px[2] = gc_apply(px[2], ach, thrY, sy, power, inv);
            return;
        }

        /* ACES Red Mod 03 */
        case TOC_FF_ACES_RED_MOD_03:
            apply_redmod_fwd(px, 0.85f, 0.03f, 1.9098593171027443f, 1);
            return;
        case TOC_FF_ACES_RED_MOD_03_INV:
            apply_redmod_inv(px, 0.85f, 0.03f, 1.9098593171027443f, 1);
            return;

        /* ACES Red Mod 10 */
        case TOC_FF_ACES_RED_MOD_10:
            apply_redmod_fwd(px, 0.82f, 0.03f, 1.6976527263135504f, 0);
            return;
        case TOC_FF_ACES_RED_MOD_10_INV:
            apply_redmod_inv(px, 0.82f, 0.03f, 1.6976527263135504f, 0);
            return;

        /* Colorspace conversions */
        case TOC_FF_RGB_TO_HSV: apply_rgb_to_hsv(px); return;
        case TOC_FF_HSV_TO_RGB: apply_hsv_to_rgb(px); return;
        case TOC_FF_XYZ_TO_xyY: apply_xyz_to_xyy(px); return;
        case TOC_FF_xyY_TO_XYZ: apply_xyy_to_xyz(px); return;
        case TOC_FF_XYZ_TO_uvY: apply_xyz_to_uvy(px); return;
        case TOC_FF_uvY_TO_XYZ: apply_uvy_to_xyz(px); return;
        case TOC_FF_XYZ_TO_LUV: apply_xyz_to_luv(px); return;
        case TOC_FF_LUV_TO_XYZ: apply_luv_to_xyz(px); return;

        default:
            break;
    }
}
