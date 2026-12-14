/*
 * tocio - checked cores of the processor builders (toc_processor.c, strict
 * Safe C). The public toc_processor_from_* entry points keep their
 * `toc_op_list **out` signatures as plain-C forwarders in
 * toc_processor_api.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_PROCESSOR_H_
#define TOCIO_PROCESSOR_H_

#include "../../../src/safec.h"
#include "toc_internal.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* Build the op list converting colorspace src -> dst (allocated from `a`, or
 * the default allocator when NULL). Returns the list with *out_rc ==
 * TOC_SUCCESS, or NULL with the error in *out_rc. */
toc_op_list *_Owned _Nullable toc_processor_colorspaces_new(
    const toc_config *cfg, const char *__null_terminated src,
    const char *__null_terminated dst, const toc_allocator *_Nullable a,
    toc_result *out_rc);

/* Build the op list for src_cs viewed on display/view. Same contract. */
toc_op_list *_Owned _Nullable toc_processor_display_view_new(
    const toc_config *cfg, const char *__null_terminated src_cs,
    const char *__null_terminated display, const char *__null_terminated view,
    const toc_allocator *_Nullable a, toc_result *out_rc);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_PROCESSOR_H_ */
