/*
 * tocio - growable code buffer for the JIT emitters (toc_jit_x86.c,
 * toc_jit_arm64.c). Every write is bounds-checked against buf's cap; an
 * allocation failure sets the sticky oom flag and later writes are dropped.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_JIT_BUF_H_
#define TOCIO_JIT_BUF_H_

#include "toc_safec.h"
#include "toc_jit.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* Audited: toc_free releases a block from toc_malloc (buf came from
 * jit_alloc with the same allocator) and keeps nothing. */
__unsafe static inline void jit_free(const toc_allocator *a, uint8_t *_Owned _Nullable p) {
    toc_free(a, p);
}
/* n bytes from the allocator, or NULL (n > 0). */
__unsafe static inline uint8_t *_Owned _Nullable __counted_by(n)
jit_alloc(const toc_allocator *a, size_t n) {
    uint8_t *p = (uint8_t *)toc_malloc(a, n);
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, p, p ? n : 0); }
}

static inline int cb_reserve(toc_jit_code *c, size_t extra) {
    if (c->oom) return 0;
    if (c->len + extra <= c->cap) return 1;
    {
        size_t ncap = c->cap ? c->cap * 2 : 1024;
        uint8_t *_Owned _Nullable n;
        while (ncap < c->len + extra) ncap *= 2;
        n = jit_alloc(&c->alloc, ncap);
        if (!n) { c->oom = 1; return 0; }
        if (c->buf) { __builtin_memcpy(n, c->buf, c->len); jit_free(&c->alloc, _Take(c->buf)); }
        c->buf = n;
        c->cap = ncap;
    }
    return 1;
}
static inline void e1(toc_jit_code *c, unsigned b) {
    if (cb_reserve(c, 1) && c->buf) c->buf[c->len++] = (uint8_t)b;
}
/* little-endian n-byte value (n <= 8) */
static inline void en_le(toc_jit_code *c, uint64_t v, size_t n) {
    size_t i;
    if (!cb_reserve(c, n) || !c->buf) return;
    for (i = 0; i < n; ++i) c->buf[c->len + i] = (uint8_t)(v >> (8 * i));
    c->len += n;
}
static inline void e4(toc_jit_code *c, uint32_t v) { en_le(c, v, 4); }
static inline void e8(toc_jit_code *c, uint64_t v) { en_le(c, v, 8); }
/* overwrite 4 already-emitted bytes at site (no-op after oom) */
static inline void patch_u32(toc_jit_code *c, size_t site, uint32_t v) {
    size_t i;
    if (c->oom || !c->buf) return;
    for (i = 0; i < 4; ++i) c->buf[site + i] = (uint8_t)(v >> (8 * i));
}
static inline uint32_t toc_f32_bits(float v) {
    uint32_t u;
    __builtin_memcpy(&u, &v, 4);
    return u;
}
/* An op's address, baked into the code as an immediate. */
static inline uint64_t jit_addr(const toc_op *p) { return (uint64_t)(uintptr_t)p; }

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_JIT_BUF_H_ */
