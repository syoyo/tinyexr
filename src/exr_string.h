/*
 * TinyEXR - libc-free string helpers.
 *
 * Kept in a non-legacy header so checked translation units see the ownership
 * contracts (exr_internal.h is marked `safe_c legacy`).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_STRING_H_
#define TINYEXR_EXR_STRING_H_

#include <stddef.h>

#include "safec.h"
#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif

size_t exr_strlen(const char *__null_terminated _Noescape s);
int exr_strcmp(const char *__null_terminated _Noescape a, const char *__null_terminated _Noescape b);
/* Whether the counted string s[0..n) equals the NUL-terminated literal. */
int exr_streq_counted(const char *__counted_by(n) s, size_t n,
                      const char *__null_terminated lit);

#endif /* TINYEXR_EXR_STRING_H_ */
