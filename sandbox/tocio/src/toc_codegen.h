/*
 * tocio - checked cores of the strict Safe C codegens, shared with their
 * plain-C forwarders (toc_codegen_api.c).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_CODEGEN_H_
#define TOCIO_CODEGEN_H_

#include "../../../src/safec.h"
#include "toc_internal.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* Checked core of toc_emit_c: on success *sb_out holds the generated source
 * (the caller takes it with toc_sb_take); on failure it owns nothing and is
 * left untouched. `opts` may be NULL; `a` must not be. */
toc_result toc_emit_c_sb(const toc_op_list *ops,
                         const toc_codegen_c_opts *_Nullable opts,
                         const toc_allocator *a, toc_sb *sb_out);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_CODEGEN_H_ */
