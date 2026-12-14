/*
 * tocio - plain-C forwarders of the public processor builders, whose
 * `toc_op_list **out` parameter strict Safe C rejects. The work happens in
 * the checked cores of toc_processor.c (toc_processor.h).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_processor.h"

toc_result toc_processor_from_colorspaces(const toc_config *cfg, const char *src,
                                          const char *dst,
                                          const toc_allocator *a,
                                          toc_op_list **out) {
    toc_result rc;
    if (!cfg || !src || !dst || !out) return TOC_ERROR_INVALID_ARGUMENT;
    *out = toc_processor_colorspaces_new(cfg, src, dst, a, &rc);
    return rc;
}

toc_result toc_processor_from_display_view(const toc_config *cfg,
                                           const char *src_cs,
                                           const char *display, const char *view,
                                           const toc_allocator *a,
                                           toc_op_list **out) {
    toc_result rc;
    if (!cfg || !src_cs || !display || !view || !out)
        return TOC_ERROR_INVALID_ARGUMENT;
    *out = toc_processor_display_view_new(cfg, src_cs, display, view, a, &rc);
    return rc;
}
