/* Copyright (c) 2026 Syoyo Fujita and TinyEXR contributors.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Just enough of the GLSL / Metal vector types to compile the emitted PQ
 * FixedFunction bodies as C++, so toc_test.c can check their results without a
 * GPU. Test-only. */
#ifndef TOC_SHADER_SHIM_H
#define TOC_SHADER_SHIM_H
#include <math.h>

namespace metal {}

struct float3 {
    float r, g, b;
    float3() = default;
    float3(float s) : r(s), g(s), b(s) {}
    float3(float x, float y, float z) : r(x), g(y), b(z) {}
};
struct float4 {
    float3 rgb;
    float a;
};
typedef float3 vec3;
typedef float4 vec4;

#define TOC_SHIM_OP(op)                                          \
    static inline float3 operator op(float3 x, float3 y) {       \
        return float3(x.r op y.r, x.g op y.g, x.b op y.b);       \
    }
TOC_SHIM_OP(+)
TOC_SHIM_OP(-)
TOC_SHIM_OP(*)
TOC_SHIM_OP(/)
#undef TOC_SHIM_OP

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
static inline float3 abs(float3 x) {
    return float3(fabsf(x.r), fabsf(x.g), fabsf(x.b));
}
static inline float3 sign(float3 x) {
    return float3(shim_sign(x.r), shim_sign(x.g), shim_sign(x.b));
}
#endif
