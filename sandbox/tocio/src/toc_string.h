/*
 * tocio - libc-free string helpers.
 *
 * Kept in a non-legacy header so checked translation units see the ownership
 * contracts (toc_internal.h is marked `safe_c legacy`).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_STRING_H_
#define TOCIO_STRING_H_

#include <stddef.h>

#include "../../../src/safec.h"

size_t toc_strlen(const char *_Nullable __null_terminated s);
int toc_strcmp(const char *_Nullable __null_terminated a,
               const char *_Nullable __null_terminated b);

#endif /* TOCIO_STRING_H_ */
