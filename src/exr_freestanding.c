/*
 * TinyEXR - freestanding mem/str implementations.
 *
 * Compiled and linked ONLY for freestanding builds (EXR_FREESTANDING), where no
 * hosted <string.h> is available. These satisfy both our explicit calls and any
 * mem* calls the compiler emits implicitly. MUST be built with -fno-builtin so
 * the byte loops are not turned back into calls to themselves.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_contracts.h"
#include "exr_safec_part.h"

#ifdef EXR_FREESTANDING

/*
 * Weak so a real libc (if one is linked anyway, e.g. when running the
 * freestanding-compiled objects under a hosted test harness) takes precedence
 * and we avoid duplicate-definition errors. In a true no-libc link these are
 * the only definitions and are used as-is. Safe C requires strong definitions.
 */
#if !defined(__SAFE_C__) && (defined(__GNUC__) || defined(__clang__))
#define EXR_FS_WEAK __attribute__((weak))
#else
#define EXR_FS_WEAK
#endif

/* A zero-byte call returns before its pointers are used: under Safe C an empty
 * span traps when it becomes a plain pointer, and so would the result without
 * its size. Callers do pass n == 0, often with a one-past-the-end address. */
EXR_FS_WEAK void *__sized_by(n) memcpy(void *__sized_by(n) dst,
                                     const void *__sized_by(n) src, size_t n) {
    if (n == 0) return dst;
    size_t nd = n;
    unsigned char *__counted_by(nd) d;
    size_t ns = n;
    const unsigned char *__counted_by(ns) s;
    {
        size_t tmp = nd;
        d = exr_sc_span_u8_v(dst, nd);
        nd = tmp;
    }
    {
        size_t tmp = ns;
        s = exr_sc_span_u8_c(src, ns);
        ns = tmp;
    }
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
    return dst;
}

EXR_FS_WEAK void *__sized_by(n) memmove(void *__sized_by(n) dst,
                                      const void *__sized_by(n) src, size_t n) {
    if (n == 0) return dst;
    size_t nd = n;
    unsigned char *__counted_by(nd) d;
    size_t ns = n;
    const unsigned char *__counted_by(ns) s;
    {
        size_t tmp = nd;
        d = exr_sc_span_u8_v(dst, nd);
        nd = tmp;
    }
    {
        size_t tmp = ns;
        s = exr_sc_span_u8_c(src, ns);
        ns = tmp;
    }
    if (d == s) {
        return dst;
    }
    if ((uintptr_t)dst < (uintptr_t)src) {
        for (size_t i = 0; i < n; ++i) d[i] = s[i];
    } else {
        for (size_t i = n; i != 0; --i) d[i - 1] = s[i - 1];
    }
    return dst;
}

EXR_FS_WEAK void *__sized_by(n) memset(void *__sized_by(n) dst, int c, size_t n) {
    if (n == 0) return dst;
    size_t nd = n;
    unsigned char *__counted_by(nd) d;
    {
        size_t tmp = nd;
        d = exr_sc_span_u8_v(dst, nd);
        nd = tmp;
    }
    for (size_t i = 0; i < n; ++i) d[i] = (unsigned char)c;
    return dst;
}

EXR_FS_WEAK void bzero(void *__sized_by(n) dst, size_t n) {
    if (n == 0) return;
    size_t nd = n;
    unsigned char *__counted_by(nd) d;
    {
        size_t tmp = nd;
        d = exr_sc_span_u8_v(dst, nd);
        nd = tmp;
    }
    for (size_t i = 0; i < n; ++i) d[i] = 0;
}

EXR_FS_WEAK int memcmp(const void *__sized_by(n) a,
                                   const void *__sized_by(n) b, size_t n) {
    if (n == 0) return 0;
    size_t na = n;
    const unsigned char *__counted_by(na) x;
    size_t nb = n;
    const unsigned char *__counted_by(nb) y;
    {
        size_t tmp = na;
        x = exr_sc_span_u8_c(a, na);
        na = tmp;
    }
    {
        size_t tmp = nb;
        y = exr_sc_span_u8_c(b, nb);
        nb = tmp;
    }
    for (size_t i = 0; i < n; ++i) {
        if (x[i] != y[i]) return (int)x[i] - (int)y[i];
    }
    return 0;
}

#else
/* Keep the translation unit non-empty for hosted builds (if ever compiled). */
typedef int exr_freestanding_tu_not_empty;
#endif /* EXR_FREESTANDING */
