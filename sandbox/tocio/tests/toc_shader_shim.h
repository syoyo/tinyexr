/* Copyright (c) 2026 Syoyo Fujita and TinyEXR contributors.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Just enough of the GLSL / Metal vector types to compile the emitted per-channel
 * math as C++, so toc_test.c can check their results without a
 * GPU. Test-only. */
#ifndef TOC_SHADER_SHIM_H
#define TOC_SHADER_SHIM_H
#include <math.h>

namespace metal {}

struct float3 {
    union {
        struct { float r, g, b; };
        struct { float x, y, z; };
    };
    float3() = default;
    float3(float s) : r(s), g(s), b(s) {}
    float3(float x, float y, float z) : r(x), g(y), b(z) {}
};
struct float4 {
    union {
        float3 rgb;
        struct { float r, g, b, a; };
        struct { float x, y, z, w; };
    };
    float4() = default;
    float4(float s) : r(s), g(s), b(s), a(s) {}
    float4(float x, float y, float z, float w) : r(x), g(y), b(z), a(w) {}
};
struct bool3 {
    bool r, g, b;
};
typedef float3 vec3;
typedef float4 vec4;
/* Column-major, built from 16 scalars (GLSL) or 4 columns (Metal). */
struct float4x4 {
    float4 c[4];
    float4x4(float4 c0, float4 c1, float4 c2, float4 c3) : c{c0, c1, c2, c3} {}
    float4x4(float a0, float a1, float a2, float a3, float b0, float b1,
             float b2, float b3, float c0, float c1, float c2, float c3,
             float d0, float d1, float d2, float d3)
        : c{float4(a0, a1, a2, a3), float4(b0, b1, b2, b3),
            float4(c0, c1, c2, c3), float4(d0, d1, d2, d3)} {}
};
typedef float4x4 mat4;

#define TOC_SHIM_OP(op)                                          \
    static inline float3 operator op(float3 x, float3 y) {       \
        return float3(x.r op y.r, x.g op y.g, x.b op y.b);       \
    }
TOC_SHIM_OP(+)
TOC_SHIM_OP(-)
TOC_SHIM_OP(*)
TOC_SHIM_OP(/)
#undef TOC_SHIM_OP
static inline float4 operator+(float4 x, float4 y) {
    float4 r;
    r.rgb = x.rgb + y.rgb;
    r.a = x.a + y.a;
    return r;
}
static inline float4 operator*(float4 x, float4 y) {
    float4 r;
    r.rgb = x.rgb * y.rgb;
    r.a = x.a * y.a;
    return r;
}
static inline float4 operator*(const float4x4 &m, float4 v) {
    return m.c[0] * float4(v.rgb.r) + m.c[1] * float4(v.rgb.g) +
           m.c[2] * float4(v.rgb.b) + m.c[3] * float4(v.a);
}
static inline float3 log(float3 x) {
    return float3(logf(x.r), logf(x.g), logf(x.b));
}
static inline float3 exp2(float3 x) {
    return float3(exp2f(x.r), exp2f(x.g), exp2f(x.b));
}
static inline float3 exp(float3 x) {
    return float3(expf(x.r), expf(x.g), expf(x.b));
}
static inline float3 sqrt(float3 x) {
    return float3(sqrtf(x.r), sqrtf(x.g), sqrtf(x.b));
}
static inline float max(float x, float y) { return fmaxf(x, y); }
static inline float3 log2(float3 x) {
    return float3(log2f(x.r), log2f(x.g), log2f(x.b));
}
static inline float4 clamp(float4 x, float4 lo, float4 hi) {
    return float4(fminf(fmaxf(x.rgb.r, lo.rgb.r), hi.rgb.r),
                  fminf(fmaxf(x.rgb.g, lo.rgb.g), hi.rgb.g),
                  fminf(fmaxf(x.rgb.b, lo.rgb.b), hi.rgb.b),
                  fminf(fmaxf(x.a, lo.a), hi.a));
}

static inline float3 &operator*=(float3 &x, float3 y) { return x = x * y; }
static inline bool3 operator>(float3 x, float3 y) {
    bool3 q = {x.r > y.r, x.g > y.g, x.b > y.b};
    return q;
}
static inline bool3 greaterThan(float3 x, float3 y) { return x > y; }
/* GLSL mix(x, y, bvec) and Metal select(x, y, bool3): y where true. */
static inline float3 select(float3 x, float3 y, bool3 q) {
    return float3(q.r ? y.r : x.r, q.g ? y.g : x.g, q.b ? y.b : x.b);
}
static inline float3 mix(float3 x, float3 y, bool3 q) { return select(x, y, q); }

static inline bool3 operator<=(float3 x, float3 y) {
    bool3 q = {x.r <= y.r, x.g <= y.g, x.b <= y.b};
    return q;
}
static inline bool3 lessThanEqual(float3 x, float3 y) { return x <= y; }
static inline float shim_sign(float x) {
    return x > 0.0f ? 1.0f : x < 0.0f ? -1.0f : 0.0f;
}
/* pow() of a negative base is undefined in both languages: make it NaN. */
static inline float shim_pow(float x, float y) {
    return x < 0.0f ? NAN : powf(x, y);
}
static inline float3 pow(float3 x, float3 y) {
    return float3(shim_pow(x.r, y.r), shim_pow(x.g, y.g), shim_pow(x.b, y.b));
}
static inline float3 min(float3 x, float3 y) {
    return float3(fminf(x.r, y.r), fminf(x.g, y.g), fminf(x.b, y.b));
}
static inline float3 max(float3 x, float3 y) {
    return float3(fmaxf(x.r, y.r), fmaxf(x.g, y.g), fmaxf(x.b, y.b));
}
static inline float3 clamp(float3 x, float lo, float hi) {
    return min(max(x, float3(lo)), float3(hi));
}
static inline float3 abs(float3 x) {
    return float3(fabsf(x.r), fabsf(x.g), fabsf(x.b));
}
static inline float3 sign(float3 x) {
    return float3(shim_sign(x.r), shim_sign(x.g), shim_sign(x.b));
}
/* What the ACES functions use: scalar maths, and Metal's program-scope tables. */
#define constant static const
static inline float min(float x, float y) { return fminf(x, y); }
static inline float atan(float y, float x) { return atan2f(y, x); }
static inline float clamp(float x, float lo, float hi) {
    return fminf(fmaxf(x, lo), hi);
}
static inline float sign(float x) { return shim_sign(x); }
static inline float mix(float x, float y, float t) { return x + (y - x) * t; }
static inline float dot(float3 x, float3 y) {
    return x.r * y.r + x.g * y.g + x.b * y.b;
}
#endif
