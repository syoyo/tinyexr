/*
 * TinyEXR - stdio source wrapper layout shared with the plain-C trust module.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_STDIO_TYPES_H_
#define TINYEXR_EXR_STDIO_TYPES_H_

#include <stdio.h>
#include "safec.h"

/* The stdio source owns only a FILE and a small callback wrapper. */
typedef struct file_source {
    FILE *_Owned fp;
    exr_allocator alloc;
    uint64_t position;
} file_source;

#endif /* TINYEXR_EXR_STDIO_TYPES_H_ */
