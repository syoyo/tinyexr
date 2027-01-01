/*
 * TinyEXR - memory declarations for freestanding builds (string helpers are
 * the exr_str* functions in exr_string.h).
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_FREESTANDING_STRING_H_
#define TINYEXR_FREESTANDING_STRING_H_

#include <stddef.h>

void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
void bzero(void *dst, size_t n);
int memcmp(const void *a, const void *b, size_t n);

#endif /* TINYEXR_FREESTANDING_STRING_H_ */
