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

#include "exr_internal.h"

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

/* The return value preserves the address even for a zero-byte span. */
__unsafe EXR_FS_WEAK void *memcpy(void *__sized_by(n) dst,
                                     const void *__sized_by(n) src, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
    __unsafe { return __unsafe_forge_single(void *, dst); }
}

__unsafe EXR_FS_WEAK void *memmove(void *__sized_by(n) dst,
                                      const void *__sized_by(n) src, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    if (d == s || n == 0) {
        __unsafe { return __unsafe_forge_single(void *, dst); }
    }
    if ((uintptr_t)d < (uintptr_t)s) {
        for (size_t i = 0; i < n; ++i) d[i] = s[i];
    } else {
        for (size_t i = n; i != 0; --i) d[i - 1] = s[i - 1];
    }
    __unsafe { return __unsafe_forge_single(void *, dst); }
}

__unsafe EXR_FS_WEAK void *memset(void *__sized_by(n) dst, int c, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    for (size_t i = 0; i < n; ++i) d[i] = (unsigned char)c;
    __unsafe { return __unsafe_forge_single(void *, dst); }
}

__unsafe EXR_FS_WEAK int memcmp(const void *__sized_by(n) a,
                                   const void *__sized_by(n) b, size_t n) {
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    for (size_t i = 0; i < n; ++i) {
        if (x[i] != y[i]) return (int)x[i] - (int)y[i];
    }
    return 0;
}

EXR_FS_WEAK size_t strlen(const char *s) {
    size_t n = 0;
    const char *__unsafe_indexable bytes = (const char *__unsafe_indexable)s;
    __unsafe { while (bytes[n]) ++n; }
    return n;
}

EXR_FS_WEAK int strcmp(const char *a, const char *b) {
    const char *__unsafe_indexable x = (const char *__unsafe_indexable)a;
    const char *__unsafe_indexable y = (const char *__unsafe_indexable)b;
    size_t i = 0;
    __unsafe {
        while (x[i] && x[i] == y[i]) ++i;
        return (int)(unsigned char)x[i] - (int)(unsigned char)y[i];
    }
}

#else
/* Keep the translation unit non-empty for hosted builds (if ever compiled). */
typedef int exr_freestanding_tu_not_empty;
#endif /* EXR_FREESTANDING */
