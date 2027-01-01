/*
 * TinyEXR HTJ2K code-block entropy readers.
 * Entropy coding follows OpenJPH (BSD-2-Clause, Aous Naman / Kakadu / UNSW).
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_JPH_ENTROPY_READER_H_
#define TINYEXR_EXR_JPH_ENTROPY_READER_H_

#include "safec.h"
#include <stdint.h>
#ifdef EXR_FREESTANDING
#include "freestanding/string.h"
#else
#include <string.h>
#endif

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

typedef struct _View {
    size_t words;
    const uint64_t *__counted_by(words) buf; /* unstuffed bits; bit k = buf[k>>6] >> (k&63) */
    uint64_t real_bits;  /* count of valid unstuffed bits */
    uint64_t cursor;     /* current bit position */
    uint64_t fill_word;  /* bits beyond real_bits: ~0 (MagSgn) or 0 (SigProp) */
} JphMagSgn;

/* Lazy forward reader used by the scalar 64-bit cleanup decoder. OpenJPH's
 * 64-bit path consumes these streams incrementally; unlike the SIMD path it
 * does not need a random-access unstuffed buffer. */
typedef struct _View {
    size_t size, pos;
    const uint8_t *__counted_by(size) data;
    uint64_t tmp;
    uint32_t bits;
    uint32_t unstuff;
} JphFrwd64;

static inline void jph_frwd64_read8(JphFrwd64 *r, uint8_t fill) {
    uint8_t val = fill;
    uint32_t drop = r->unstuff;
    if (r->pos < r->size) val = r->data[r->pos++];
    val = (uint8_t)(val & (uint8_t)(0xffu >> drop));
    r->unstuff = (val == 0xffu);
    r->tmp |= (uint64_t)val << r->bits;
    r->bits += 8u - drop;
}

JphFrwd64 jph_frwd64_make(
    const uint8_t *__counted_by(size) data, size_t size, uint8_t fill);

static inline uint64_t jph_frwd64_fetch64(JphFrwd64 *r, uint8_t fill) {
    while (r->bits <= 56u) jph_frwd64_read8(r, fill);
    return r->tmp;
}

static inline uint32_t jph_frwd64_fetch32(JphFrwd64 *r, uint8_t fill) {
    while (r->bits < 32u) jph_frwd64_read8(r, fill);
    return (uint32_t)r->tmp;
}

static inline void jph_frwd64_advance(JphFrwd64 *r, uint32_t n) {
    if (n > r->bits) n = r->bits;
    r->tmp = n >= 64u ? 0u : r->tmp >> n;
    r->bits -= n;
}

/* Scratch size for the packed stream and its lookahead. */
static inline size_t jph_magsgn_words(uint32_t size) {
    return (size_t)size / 8u + 3u;
}

JphMagSgn jph_forward_bits_make(
    uint64_t *__counted_by(words) bitbuf, size_t words,
    const uint8_t *__counted_by(size) data, uint32_t size, uint8_t fill);

/* Read 64 unstuffed bits at an arbitrary absolute bit position (no cursor move),
 * with the same fill semantics as jph_magsgn_fetch64. */
static inline uint64_t jph_magsgn_fetch64_at(const JphMagSgn *m, uint64_t c) {
    uint64_t v, avail;
    uint32_t off;
    if (c >= m->real_bits) return m->fill_word;
    off = (uint32_t)(c & 63u);
    v = m->buf[c >> 6u] >> off;
    avail = m->real_bits - c;
    if (off && avail > 64u - off)
        v |= m->buf[(c >> 6u) + 1u] << (64u - off);
    if (avail < 64u) {
        if (m->fill_word)
            v |= ~UINT64_C(0) << avail;
        else
            v &= (UINT64_C(1) << avail) - 1u;
    }
    return v;
}

static inline uint64_t jph_magsgn_fetch64(const JphMagSgn *m) {
    return jph_magsgn_fetch64_at(m, m->cursor);
}

static inline uint32_t jph_magsgn_fetch(const JphMagSgn *m) {
    return (uint32_t)jph_magsgn_fetch64(m);
}

static inline void jph_magsgn_advance(JphMagSgn *m, uint32_t n) {
    m->cursor += n;
}

/* Reverse VLC and magnitude-refinement readers retain a bounded base
 * with an exclusive cursor. The cleanup span includes the Scup trailer. */
typedef struct _View {
    size_t size, pos, min_pos;
    const uint8_t *__counted_by(size) data;
    uint64_t tmp;
    uint32_t bits, unstuff;
    int use_avx2;
} JphVlcRev;

typedef struct {
    uint32_t word, bits, unstuff;
} JphReverseWord;

#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
typedef struct _View JphFrwdAvx2 {
    const uint8_t *__counted_by(size) data;
    size_t size, pos;
    uint8_t tmp[48];
    uint32_t bits, unstuff;
} JphFrwdAvx2;

JphFrwdAvx2 jph_frwd_make_ff_avx2(
    const uint8_t *__counted_by(size) data, size_t size);

JphReverseWord jph_vlc_unpack_avx2(uint32_t val, uint32_t prior_unstuff);
#endif

static inline void jph_vlc_rev_add_byte(JphVlcRev *v, uint8_t byte) {
    uint32_t nbits = (v->unstuff && (byte & 0x7Fu) == 0x7Fu) ? 7u : 8u;
    v->tmp |= (uint64_t)byte << v->bits;
    v->bits += nbits;
    v->unstuff = byte > 0x8Fu;
}

static inline void jph_vlc_rev_read(JphVlcRev *v) {
    size_t left = v->pos - v->min_pos;
#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
    if (v->use_avx2 && left >= 4u) {
        uint32_t val;
        v->pos -= 4u;
        memcpy(&val, v->data + v->pos, sizeof(val));
        JphReverseWord result = jph_vlc_unpack_avx2(val, v->unstuff);
        v->tmp |= (uint64_t)result.word << v->bits;
        v->bits += result.bits;
        v->unstuff = result.unstuff;
        return;
    }
#endif
    for (unsigned i = 0; i < 4u; ++i) {
        uint8_t byte = 0;
        if (left > i) byte = v->data[--v->pos];
        jph_vlc_rev_add_byte(v, byte);
    }
}

JphVlcRev jph_vlc_rev_make(
    const uint8_t *__counted_by(size) data, size_t size, size_t scup, int use_avx2);

JphVlcRev jph_mrp_rev_make(
    const uint8_t *__counted_by(size) data, size_t size, int use_avx2);

static inline uint64_t jph_vlc_rev_fetch64(JphVlcRev *v) {
    while (v->bits < 32u) jph_vlc_rev_read(v);
    return v->tmp;
}

static inline uint32_t jph_vlc_rev_fetch(JphVlcRev *v) {
    return (uint32_t)jph_vlc_rev_fetch64(v);
}

static inline uint64_t jph_vlc_rev_advance64(JphVlcRev *v, uint32_t n) {
    if (n > v->bits) n = v->bits;
    v->tmp = n >= 64u ? 0u : v->tmp >> n;
    v->bits -= n;
    return v->tmp;
}

static inline uint32_t jph_vlc_rev_advance(JphVlcRev *v, uint32_t n) {
    return (uint32_t)jph_vlc_rev_advance64(v, n);
}

static inline uint32_t jph_mrp_rev_fetch(JphVlcRev *v) {
    return jph_vlc_rev_fetch(v);
}

#endif
