/*
 * tocio - libc-free string helpers (declared in toc_string.h).
 *
 * Built in strict Safe C, so checked callers link against a checked
 * definition.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_string.h"

size_t toc_strlen(const char *_Nullable __null_terminated s) {
    size_t n = 0;
    if (!s) return 0;
    while (*s) {
        ++s;
        ++n;
    }
    return n;
}

int toc_strcmp(const char *_Nullable __null_terminated a,
               const char *_Nullable __null_terminated b) {
    if (!a) return b ? -1 : 0;
    if (!b) return 1;
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}
