/*
 * tir - plain-C boundary helpers (allocator, row conversion, CPU probe,
 * x86 F16C intrinsic).
 *
 * Safe C rejects the legacy allocator vtable call, the byte-to-pixel
 * reinterpretation at the public row API, the xgetbv/cpuid primitives, and
 * the F16C conversion intrinsic in checked code. They live here, outside
 * the strict ratchet, like the other *_api.c forwarders.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "tir_internal.h"

float *tir__alloc_f32(const tir_allocator *a, size_t n) {
    return (float *)a->alloc(a->user, n * sizeof(float));
}

int32_t *tir__alloc_i32(const tir_allocator *a, size_t n) {
    return (int32_t *)a->alloc(a->user, n * sizeof(int32_t));
}

double *tir__alloc_f64(const tir_allocator *a, size_t n) {
    return (double *)a->alloc(a->user, n * sizeof(double));
}

tir_sampler *tir__alloc_sampler(const tir_allocator *a) {
    tir_sampler *s = (tir_sampler *)a->alloc(a->user, sizeof(*s));
    if (s) memset(s, 0, sizeof(*s));
    return s;
}

void tir__free_f32(const tir_allocator *a, float *p) {
    if (p) a->free(a->user, p);
}

void tir__free_i32(const tir_allocator *a, int32_t *p) {
    if (p) a->free(a->user, p);
}

void tir__free_f64(const tir_allocator *a, double *p) {
    if (p) a->free(a->user, p);
}

void tir__free_sampler(const tir_allocator *a, tir_sampler *s) {
    if (s) a->free(a->user, s);
}

void tir__discard_sampler(tir_sampler *_Owned _Nullable p) {
    tir_allocator a;
    if (!p) return;
    a = p->alloc;
    tir__free_sampler(&a, p);
}

void tir__zero_options(tir_options *opt) {
    memset(opt, 0, sizeof(*opt));
}

void tir__set_nlen(tir_sampler *s, const tir_options *o) {
    s->nlen_out = o->normal_length_out;
}

float *tir__nlen_row(const tir_sampler *s, int oy, int dw) {
    (void)dw;
    if (!s->nlen_out) return NULL;
    return s->nlen_out + (size_t)oy * (size_t)dw;
}

void tir__row_in(const tir_sampler *s, float *dst, const uint8_t *src,
                 size_t n, size_t src_bytes) {
    (void)src_bytes;
    switch (s->st) {
        case TIR_F32:
            memcpy(dst, src, n * sizeof(float));
            break;
        case TIR_F16:
            s->k.f16_to_f32(dst, (const uint16_t *)(const void *)src, n);
            break;
        case TIR_U8:
            s->k.u8_to_f32(dst, src, n);
            break;
        default: /* TIR_U16 */
            s->k.u16_to_f32(dst, (const uint16_t *)(const void *)src, n);
            break;
    }
}

void tir__row_out(const tir_sampler *s, uint8_t *dst, size_t dst_bytes,
                  const float *src, size_t n) {
    (void)dst_bytes;
    switch (s->dt) {
        case TIR_F32:
            memcpy(dst, src, n * sizeof(float));
            break;
        case TIR_F16:
            s->k.f32_to_f16((uint16_t *)(void *)dst, src, n);
            break;
        case TIR_U8:
            s->k.f32_to_u8(dst, src, n);
            break;
        default: /* TIR_U16 */
            s->k.f32_to_u16((uint16_t *)(void *)dst, src, n);
            break;
    }
}

tir_kernels tir__k;

void tir__build_table(int level, uint32_t caps) {
    tir__kernels_set_scalar(&tir__k);
#if defined(TIR_X86)
    if (level >= TIR_SIMD_SSE2 && (caps & (1u << TIR_SIMD_SSE2)))
        tir__kernels_set_sse2(&tir__k);
    if (level >= TIR_SIMD_SSE41 && (caps & (1u << TIR_SIMD_SSE41)))
        tir__kernels_set_sse41(&tir__k);
    if (level >= TIR_SIMD_AVX2 && (caps & (1u << TIR_SIMD_AVX2)))
        tir__kernels_set_avx2(&tir__k);
#elif defined(TIR_NEON)
    if (level >= TIR_SIMD_NEON) tir__kernels_set_neon(&tir__k);
    if (level >= TIR_SIMD_SVE && (caps & (1u << TIR_SIMD_SVE)))
        tir__kernels_set_sve(&tir__k);
#else
    (void)level;
    (void)caps;
#endif
}

void tir__kernel_copy(tir_kernels *dst) { *dst = tir__k; }

#if defined(TIR_X86)
#include <cpuid.h>
#include <immintrin.h>

void tir__cpuid(int *out, int leaf, int subleaf) {
    unsigned int a, b, c, d;
    if (!__get_cpuid_count((unsigned int)leaf, (unsigned int)subleaf, &a, &b,
                           &c, &d)) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    out[0] = (int)a;
    out[1] = (int)b;
    out[2] = (int)c;
    out[3] = (int)d;
}

unsigned long long tir__xgetbv0(void) {
    unsigned int eax, edx;
    __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    return ((unsigned long long)edx << 32) | eax;
}

__attribute__((target("avx2,f16c"))) __m128i tir_sc_cvtps_ph8(__m256 f) {
    return _mm256_cvtps_ph(f, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
}
#endif /* TIR_X86 */
