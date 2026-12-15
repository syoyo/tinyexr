/*
 * nanozstd - internal shared declarations.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Independent implementation of the Zstandard frame format (RFC 8878).
 * No libc is required: byte helpers are local loops and all state lives in
 * caller-provided workspaces.
 */

#ifndef NANOZSTD_INTERNAL_H_
#define NANOZSTD_INTERNAL_H_

#include <stddef.h>
#include <stdint.h>

#include "nanozstd.h"
#include "nanozstd_safec.h"

#define NZ_MAGIC 0xFD2FB528u
#define NZ_MAX_BLOCK_SIZE (128u * 1024u)

#define NZ_MAX_LL_LOG 9
#define NZ_MAX_ML_LOG 9
#define NZ_MAX_OF_LOG 8
#define NZ_MAX_FSE_LOG NZ_MAX_LL_LOG
#define NZ_HUF_MAX_BITS 11
#define NZ_HUF_TABLE_SIZE (1u << NZ_HUF_MAX_BITS)
#define NZ_MAX_LL_SYMBOLS 36
#define NZ_MAX_ML_SYMBOLS 53
#define NZ_MAX_OF_SYMBOLS 32
#define NZ_MINMATCH 3
#define NZ_NO_TABLE 255u /* larger than any table log */
/* Huffman literals up to this size are decoded ahead, four streams at once. */
#define NZ_DEC_LITBUF (16u * 1024u)

#define NZ_ENC_BLOCK_SIZE 16384u
#define NZ_ENC_HASH_LOG 13 /* at most; small inputs use less */
#define NZ_ENC_HASH_SIZE (1u << NZ_ENC_HASH_LOG)
#define NZ_ENC_MAX_SEQS 2048
#define NZ_ENC_WINDOW (128u * 1024u) /* as declared in the frame header */
#define NZ_ENC_CHAIN_LOG 14 /* earlier positions of a hash, this far back */
#define NZ_ENC_CHAIN_SIZE (1u << NZ_ENC_CHAIN_LOG)

/* Internal status codes. */
#define NZ_OK 0
#define NZ_ERR_CORRUPT (-1)
#define NZ_ERR_DST_TOO_SMALL (-2)
#define NZ_ERR_UNSUPPORTED (-3)

/* ---- byte helpers (no libc) ---- */

static inline void nz_copy(uint8_t *__counted_by(n) dst,
                           const uint8_t *__counted_by(n) src, size_t n) {
  size_t i;
  for (i = 0; i < n; ++i) dst[i] = src[i];
}

/* memmove semantics. */
static inline void nz_move(uint8_t *__counted_by(n) dst,
                           const uint8_t *__counted_by(n) src, size_t n) {
  size_t i;
  if (dst == src || n == 0) return;
  if ((uintptr_t)dst < (uintptr_t)src) {
    for (i = 0; i < n; ++i) dst[i] = src[i];
  } else {
    for (i = n; i-- > 0;) dst[i] = src[i];
  }
}

static inline void nz_fill(uint8_t *__counted_by(n) dst, uint8_t v, size_t n) {
  size_t i;
  for (i = 0; i < n; ++i) dst[i] = v;
}

static inline uint32_t nz_rd32(const uint8_t *__counted_by(4) p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static inline uint64_t nz_rd64(const uint8_t *__counted_by(8) p) {
  return (uint64_t)nz_rd32(p) | ((uint64_t)nz_rd32(p + 4) << 32);
}

static inline void nz_wr32(uint8_t *__counted_by(4) p, uint32_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

static inline void nz_wr64(uint8_t *__counted_by(8) p, uint64_t v) {
  nz_wr32(p, (uint32_t)v);
  nz_wr32(p + 4, (uint32_t)(v >> 32));
}

/* Forward copy of exactly n bytes, eight at a time: right for spans that do not
 * overlap and for a destination at least 8 bytes above the source. Nothing
 * past dst + n is written: a ragged end is one more word ending at n, over
 * bytes this copy already wrote (with the destination 8 or more above the
 * source, every byte that word reads is final), and 4..7 bytes are two
 * overlapping words loaded before either is stored. */
static inline void nz_copy_words(uint8_t *__counted_by(n) dst,
                                 const uint8_t *__counted_by(n) src, size_t n) {
  if (n >= 8) {
    size_t k;
    for (k = 0; k + 8 <= n; k += 8) nz_wr64(dst + k, nz_rd64(src + k));
    if (k < n) nz_wr64(dst + n - 8, nz_rd64(src + n - 8));
    return;
  }
  if (n >= 4) {
    const uint32_t head = nz_rd32(src), tail = nz_rd32(src + n - 4);
    nz_wr32(dst, head);
    nz_wr32(dst + n - 4, tail);
    return;
  }
  for (size_t i = 0; i < n; ++i) dst[i] = src[i];
}

/* nz_fill, eight bytes a store and the last ending at n; nothing past dst + n. */
static inline void nz_fill_words(uint8_t *__counted_by(n) dst, uint8_t v,
                                 size_t n) {
  if (n >= 8) {
    const uint64_t w = (uint64_t)v * 0x0101010101010101ull;
    size_t k;
    for (k = 0; k + 8 <= n; k += 8) nz_wr64(dst + k, w);
    if (k < n) nz_wr64(dst + n - 8, w);
    return;
  }
  for (size_t i = 0; i < n; ++i) dst[i] = v;
}

/* Index of the highest set bit; v must be nonzero. */
static inline unsigned nz_highbit32(uint32_t v) {
#if defined(__GNUC__) || defined(__clang__)
  return 31u - (unsigned)__builtin_clz(v); /* one instruction, no libgcc */
#else
  unsigned r = 0;
  while (v >>= 1) r++;
  return r;
#endif
}

/* Absolute bit offset `bitpos` of a little-endian bitstream: read `n` <= 57
 * bits, LSB first.  All of them must lie inside the span. */
static inline uint64_t nz_bits_get(const uint8_t *__counted_by(size) src,
                                   size_t size, size_t bitpos, unsigned n) {
  uint64_t v = 0;
  (void)size; /* the span's length, for the checker */
  unsigned k = 0;
  if (n != 0) {
    /* one load of the eight bytes that end where the last wanted bit is */
    const size_t top = (bitpos + n - 1) >> 3;
    if (top >= 7) {
      v = nz_rd64(src + top - 7) >> (bitpos - 8 * (top - 7));
      return v & (((uint64_t)1 << n) - 1);
    }
  }
  while (k < n) { /* within the first seven bytes of the span */
    size_t bp = bitpos + k;
    unsigned shift = (unsigned)(bp & 7u);
    unsigned take = 8u - shift;
    if (take > n - k) take = n - k;
    v |= (uint64_t)((src[bp >> 3] >> shift) & (uint8_t)((1u << take) - 1u)) << k;
    k += take;
  }
  return v;
}

/* Byte views of the caller's buffers (NULL only with a size of 0). */
static inline uint8_t *__counted_by(n) nz_dbytes(void *NZ_NULLABLE __sized_by(n) p,
                                          size_t n) {
  __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, p, n); }
}

static inline const uint8_t *__counted_by(n)
    nz_dbytes_c(const void *NZ_NULLABLE __sized_by(n) p, size_t n) {
  __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, p, n); }
}

/* ---- reverse bit reader (zstd bitstreams are read from the end) ---- */

typedef struct _View nz_rbits {
  const uint8_t *__counted_by(size) src;
  size_t size;      /* bytes */
  size_t remaining; /* bits not yet consumed, counted from the stream start */
  int overflow;     /* a read needed bits that were not there */
} nz_rbits;

/* Start a reader made as {src, size, 0, 0}: find the end marker. */
static inline int nz_rbits_start(nz_rbits *b) {
  uint8_t last;
  unsigned h = 7;
  if (b->size == 0) return NZ_ERR_CORRUPT;
  last = b->src[b->size - 1];
  if (last == 0) return NZ_ERR_CORRUPT;
  while (!((last >> h) & 1u)) h--;
  b->remaining = 8 * (b->size - 1) + h;
  b->overflow = 0;
  return NZ_OK;
}

/* Peek n bits (n <= 56) without consuming; missing bits read as zero. */
static inline uint64_t nz_rbits_peek(const nz_rbits *b, unsigned n) {
  if (n == 0) return 0;
  if (b->remaining >= n) return nz_bits_get(b->src, b->size, b->remaining - n, n);
  return nz_bits_get(b->src, b->size, 0, (unsigned)b->remaining) << (n - b->remaining);
}

static inline uint64_t nz_rbits_read(nz_rbits *b, unsigned n) {
  uint64_t v = nz_rbits_peek(b, n);
  if (n > b->remaining) {
    b->overflow = 1;
    b->remaining = 0;
  } else {
    b->remaining -= n;
  }
  return v;
}

static inline int nz_rbits_skip(nz_rbits *b, unsigned n) {
  if (n > b->remaining) {
    b->overflow = 1;
    b->remaining = 0;
    return NZ_ERR_CORRUPT;
  }
  b->remaining -= n;
  return NZ_OK;
}

/* ---- forward bit reader (FSE table descriptions) ---- */

typedef struct _View nz_fbits {
  const uint8_t *__counted_by(size) src;
  size_t size; /* bytes */
  size_t bitpos;
} nz_fbits;

/* Bits past the end read as zero. */
static inline uint64_t nz_fbits_peek(const nz_fbits *b, unsigned n) {
  if (b->bitpos >= b->size * 8) return 0;
  if (n > b->size * 8 - b->bitpos) n = (unsigned)(b->size * 8 - b->bitpos);
  return nz_bits_get(b->src, b->size, b->bitpos, n);
}

static inline void nz_fbits_skip(nz_fbits *b, unsigned n) { b->bitpos += n; }

/* ---- FSE decoding table ---- */

typedef struct nz_fse_entry {
  uint8_t symbol;
  uint8_t nb_bits;  /* bits of the state transition */
  uint16_t new_state; /* baseline added to the read bits */
} nz_fse_entry;

/* ---- persistent decoder state ---- */

struct nanozstd_dctx_s {
  nz_fse_entry ll[1u << NZ_MAX_LL_LOG];
  nz_fse_entry of[1u << NZ_MAX_OF_LOG];
  nz_fse_entry ml[1u << NZ_MAX_ML_LOG];
  unsigned ll_log, of_log, ml_log;
  uint16_t huf[NZ_HUF_TABLE_SIZE]; /* symbol | nb_bits << 8 */
  unsigned huf_max_bits;
  int huf_valid;
  uint32_t rep[3];
  uint8_t lit_buf[NZ_DEC_LITBUF];
};

/* ---- encoder context ---- */

typedef struct nz_seq {
  uint16_t litlen;       /* both lengths fit: a block is 16 KB */
  uint16_t matchlen;
  uint32_t offset_value; /* offset + 3, or 1..3 for a repeated offset */
} nz_seq;

struct nanozstd_cctx_s {
  uint32_t hash[NZ_ENC_HASH_SIZE]; /* position in the frame's input, plus 1 */
  uint16_t chain[NZ_ENC_CHAIN_SIZE]; /* distance to the previous position of
                                        the same hash, 0 for none */
  nz_seq seqs[NZ_ENC_MAX_SEQS];
  uint8_t lits[NZ_ENC_BLOCK_SIZE + 16]; /* the block's literals, in order */
  uint32_t rep[3];    /* the decoder's repeated offsets */
  unsigned hash_log;
  unsigned depth;     /* positions tried per hash (chain length) */
  unsigned lazy;      /* also try the next position before taking a match */
};

/* Shared codec helpers. */
int nz_fse_build_dtable(nz_fse_entry *__counted_by(1u << table_log) table,
                        unsigned table_log,
                        const int16_t *__counted_by(max_symbol + 1) norm,
                        unsigned max_symbol);
/* Reads the description at src[*pos], advancing *pos. norm has room for
 * max_in + 1 counts; *max_symbol receives the last symbol described. */
int nz_read_ncount(const uint8_t *__counted_by(size) src, size_t size,
                   size_t *pos, int16_t *__counted_by(max_in + 1) norm,
                   unsigned max_in, unsigned *max_symbol, unsigned *table_log,
                   unsigned max_table_log);
/* nanozstd_compress / nanozstd_decompress over checked spans. */
size_t nz_compress_span(uint8_t *__counted_by(cap) dst, size_t cap,
                        const uint8_t *__counted_by(n) src, size_t n,
                        int level);
size_t nz_decompress_span(uint8_t *__counted_by(cap) dst, size_t cap,
                          const uint8_t *__counted_by(n) src, size_t n);
uint64_t nz_xxh64(const uint8_t *__counted_by(len) src, size_t len,
                  uint64_t seed);

#endif /* NANOZSTD_INTERNAL_H_ */
