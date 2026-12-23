/*
 * tocio - JIT check helpers.
 *
 * The CPU probe, OS executable-memory mapping (mmap/mprotect/munmap, Apple's
 * MAP_JIT write toggle, the icache flush), the toc_jit object allocation and
 * the mapping-as-function-pointer step live in the plain-C toc_platform.c.
 * Included only by toc_jit.c (after struct toc_jit).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_JIT_TRUST_H
#define TOCIO_JIT_TRUST_H

#include "../../../src/safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

int host_has_avx(void);

#if defined(TOC_HAVE_MMAP)
uint8_t *_Owned _Nullable __counted_by(mapsz) jit_map_rw(size_t mapsz);
int jit_seal(uint8_t *__counted_by(mapsz) mem, size_t mapsz, size_t len);
void jit_unmap(uint8_t *_Owned _Nullable mem, size_t mapsz);
void jit_unmap_obj(toc_jit *j);
void jit_set_mem(toc_jit *j, uint8_t *_Owned _Nullable __counted_by(mapsz) mem,
                 size_t mapsz);
#endif

toc_jit *_Owned _Nullable jit_obj_alloc(const toc_allocator *a);
void jit_obj_free(const toc_allocator *a, toc_jit *j);
toc_jit_fn _Nullable jit_entry(const toc_jit *j);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_JIT_TRUST_H */
