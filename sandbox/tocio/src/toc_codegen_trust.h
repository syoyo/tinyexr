/*
 * tocio - codegen options trust helper.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_CODEGEN_TRUST_H
#define TOCIO_CODEGEN_TRUST_H

#include "../../../src/safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe static inline const char *_Nullable __null_terminated
cg_func_name(const toc_codegen_c_opts *opts) {
    return __unsafe_forge_null_terminated(const char *, opts->func_name);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_CODEGEN_TRUST_H */
