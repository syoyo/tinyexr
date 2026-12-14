/*
 * tocio - plain-C forwarders of the codegen entry points whose public
 * signatures keep a `T **` out-parameter (rejected by strict Safe C). The
 * work happens in the checked cores of toc_codegen_c.c (toc_codegen.h).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_codegen.h"

toc_result toc_emit_c(const toc_op_list *ops, const toc_codegen_c_opts *opts,
                      const toc_allocator *a, char **out_src, size_t *out_len) {
    toc_sb sb;
    toc_result rc;
    if (!ops || !out_src) return TOC_ERROR_INVALID_ARGUMENT;
    if (!a) a = toc_default_allocator();
    rc = toc_emit_c_sb(ops, opts, a, &sb);
    if (!TOC_OK(rc)) return rc;
    *out_src = toc_sb_take(&sb, out_len);
    return *out_src ? TOC_SUCCESS : TOC_ERROR_OUT_OF_MEMORY;
}
