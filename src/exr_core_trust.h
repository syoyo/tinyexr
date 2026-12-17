/*
 * TinyEXR - core allocator trust primitives.
 *
 * The allocator interface is caller-supplied function pointers over
 * void*: calling them (a->alloc/a->free) and the libc default
 * allocator have no Safe C ownership contract. These declarations are
 * the checked boundary; the audited definitions live in the plain-C trust
 * module (exr_trust_api.c), and callers see the contracts in
 * exr_contracts.h. Included by exr_core.c and exr_trust_api.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_CORE_TRUST_H
#define EXR_CORE_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

#ifndef EXR_TRUST_API_TU
static uint8_t *__counted_by(n) core_bytes(void *p, size_t n);
static const uint8_t *__counted_by(n) core_str_bytes(const char *s, size_t n);
#endif

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

#ifndef EXR_FREESTANDING
void *_Nullable default_alloc(void *user, size_t size);
void default_free(void *user, void *ptr);
#endif
int exr_allocator_valid(const exr_allocator *a);
void *_Owned _Nullable exr_malloc(const exr_allocator *a, size_t size);
void core_zero_job(void *vc, int i);
void *_Owned _Nullable exr_calloc(const exr_allocator *a, size_t count, size_t size);
void exr_free(const exr_allocator *a, void *_Owned _Nullable ptr);
char *_Owned _Nullable exr_strdup(const exr_allocator *a, const char *s);

/* Zeroing a large block is mostly page faults: spread it over the workers. */
#define CORE_ZERO_PIECE ((size_t)1u << 20)
#define CORE_ZERO_PARALLEL_MIN (4u * CORE_ZERO_PIECE)

typedef struct {
    uint8_t *_Unchecked p;
    size_t total;
} core_zero_ctx;

#endif /* EXR_CORE_TRUST_H */

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
