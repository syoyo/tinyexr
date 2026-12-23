/*
 * tocio - freestanding mem* implementations (string helpers are toc_str* in
 * toc_core.c).
 *
 * Compiled and linked ONLY for freestanding builds (TOC_FREESTANDING), where no
 * hosted <string.h> is available. MUST be built with -fno-builtin so the byte
 * loops are not turned back into calls to themselves.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_safec.h"
#include "../../../src/safec.h"

#ifdef TOC_FREESTANDING

/*
 * Weak so a real libc linked anyway (e.g. the hosted smoke test) takes
 * precedence. Safe C requires strong definitions.
 */
#if !defined(__SAFE_C__) && (defined(__GNUC__) || defined(__clang__))
#define TOC_FS_WEAK __attribute__((weak))
#else
#define TOC_FS_WEAK
#endif

/* A zero-byte call returns before its pointers are used: under Safe C an empty
 * span traps when it becomes a plain pointer, and so would the result without
 * its size. Callers do pass n == 0, often with a one-past-the-end address. */
TOC_FS_WEAK void *__sized_by(n) memcpy(void *__sized_by(n) dst,
                                  const void *__sized_by(n) src, size_t n) {
    if (n == 0) return dst;
    size_t nd = n;
    uint8_t *__counted_by(nd) d;
    size_t ns = n;
    const uint8_t *__counted_by(ns) s;
    {
        size_t tmp = nd;
        d = toc_sc_span_u8_v(dst, nd);
        nd = tmp;
    }
    {
        size_t tmp = ns;
        s = toc_sc_span_u8_c(src, ns);
        ns = tmp;
    }
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
    return dst;
}

TOC_FS_WEAK void *__sized_by(n) memmove(void *__sized_by(n) dst,
                                   const void *__sized_by(n) src, size_t n) {
    if (n == 0) return dst;
    size_t nd = n;
    uint8_t *__counted_by(nd) d;
    size_t ns = n;
    const uint8_t *__counted_by(ns) s;
    {
        size_t tmp = nd;
        d = toc_sc_span_u8_v(dst, nd);
        nd = tmp;
    }
    {
        size_t tmp = ns;
        s = toc_sc_span_u8_c(src, ns);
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

TOC_FS_WEAK void *__sized_by(n) memset(void *__sized_by(n) dst, int c, size_t n) {
    if (n == 0) return dst;
    size_t nd = n;
    uint8_t *__counted_by(nd) d;
    {
        size_t tmp = nd;
        d = toc_sc_span_u8_v(dst, nd);
        nd = tmp;
    }
    for (size_t i = 0; i < n; ++i) d[i] = (uint8_t)c;
    return dst;
}

/* Apple clang lowers __builtin_memset to a bzero call */
TOC_FS_WEAK void bzero(void *__sized_by(n) dst, size_t n) {
    size_t nd = n;
    uint8_t *__counted_by(nd) d;
    {
        size_t tmp = nd;
        d = toc_sc_span_u8_v(dst, nd);
        nd = tmp;
    }
    for (size_t i = 0; i < n; ++i) d[i] = 0;
}
TOC_FS_WEAK int memcmp(const void *__sized_by(n) a,
                                const void *__sized_by(n) b, size_t n) {
    if (n == 0) return 0;
    size_t na = n;
    const uint8_t *__counted_by(na) x;
    size_t nb = n;
    const uint8_t *__counted_by(nb) y;
    {
        size_t tmp = na;
        x = toc_sc_span_u8_c(a, na);
        na = tmp;
    }
    {
        size_t tmp = nb;
        y = toc_sc_span_u8_c(b, nb);
        nb = tmp;
    }
    for (size_t i = 0; i < n; ++i) {
        if (x[i] != y[i]) return (int)x[i] - (int)y[i];
    }
    return 0;
}

#else
typedef int toc_freestanding_tu_not_empty;
#endif /* TOC_FREESTANDING */
