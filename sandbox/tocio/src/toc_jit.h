/*
 * tocio - JIT code emitter interface. The emitters (toc_jit_x86.c,
 * toc_jit_arm64.c; strict Safe C) write machine code for an op chain into an
 * allocator-backed byte buffer; toc_jit.c (plain C) owns the public API and
 * the OS executable mapping.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_JIT_H_
#define TOCIO_JIT_H_

#include "../../../src/safec.h"
#include "toc_internal.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif
#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/* Growable code buffer. buf holds cap bytes (allocated from alloc), len of
 * them emitted; oom is sticky. The caller frees buf with toc_free(&alloc, buf). */
/* Compiled op chain: the executable mapping (OS memory, released with
 * munmap) and the allocator the object itself came from. */
typedef struct toc_jit {
    void *_Unchecked _Nullable mem;
    size_t mapsz;
    toc_allocator alloc;
} toc_jit;

typedef struct toc_jit_code {
    uint8_t *_Owned _Nullable __counted_by(cap) buf;
    size_t cap;
    size_t len;
    toc_allocator alloc;
    int oom;
} toc_jit_code;

/* Emit `void fn(float *rgba, size_t npix)` for ops (channels 3 or 4) into
 * *code (whose buf/cap/len/oom must be zero and alloc set). host_avx enables the
 * x86-64 AVX 2-pixel path; helper is the address of toc_apply_op_pixel, called
 * for every op that is not inlined. Check code->oom afterwards. */
void toc_jit_emit(const toc_op_list *ops, int channels, int host_avx,
                  uint64_t helper, toc_jit_code *code);

/* Compile ops (channels 3 or 4) into a toc_jit (toc_jit.c). a must be
 * non-NULL; helper is the address of toc_apply_op_pixel. Returns the object
 * and sets *out_rc to TOC_SUCCESS, or returns NULL with the error. The public
 * toc_jit_compile (toc_jit_api.c) checks the arguments and forwards here. */
toc_jit *_Owned _Nullable toc_jit_new(const toc_op_list *ops, int channels,
                                      const toc_allocator *a, uint64_t helper,
                                      toc_result *out_rc);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_JIT_H_ */
