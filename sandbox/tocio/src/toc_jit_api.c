/*
 * tocio - public JIT entry point (plain C11). toc_jit_compile returns through
 * a `toc_jit **`, which strict Safe C rejects, and passes the address of
 * toc_apply_op_pixel (strict code cannot take a kernel's address). Everything
 * else is the checked core toc_jit_new in toc_jit.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_jit.h"

toc_result toc_jit_compile(const toc_op_list *ops, int channels,
                           const toc_allocator *a, toc_jit **out) {
#if defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__) ||          \
    defined(_M_ARM64)
    toc_result rc;
    if (!ops || !out || (channels != 3 && channels != 4))
        return TOC_ERROR_INVALID_ARGUMENT;
    if (!a) a = toc_default_allocator();
    *out = NULL;
    *out = toc_jit_new(ops, channels, a, (uint64_t)(uintptr_t)&toc_apply_op_pixel, &rc);
    return rc;
#else
    (void)ops; (void)channels; (void)a;
    if (out) *out = NULL;
    return TOC_ERROR_UNSUPPORTED;
#endif
}
