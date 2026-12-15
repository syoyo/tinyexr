/*
 * nanozstd - Zstandard frame decoder.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Independent implementation of RFC 8878.  Literals are decoded in place at
 * the current output position, so no literal buffer is needed beyond the
 * caller's destination: sequence execution only ever moves them forward.
 */

#include "nanozstd_internal.h"

/* ---- constants from RFC 8878 ---- */

static const uint32_t nz_ll_base[36] = {
    0,    1,    2,    3,    4,    5,    6,    7,    8,    9,    10,   11,
    12,   13,   14,   15,   16,   18,   20,   22,   24,   28,   32,   40,
    48,   64,   0x80, 0x100, 0x200, 0x400, 0x800, 0x1000, 0x2000, 0x4000,
    0x8000, 0x10000};
static const uint8_t nz_ll_bits[36] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1,
    1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
static const uint32_t nz_ml_base[53] = {
    3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20,
    21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 37, 39, 41,
    43, 47, 51, 59, 67, 83, 99, 131, 259, 515, 1027, 2051, 4099, 8195,
    16387, 32771, 65539};
static const uint8_t nz_ml_bits[53] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1,
    2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

/* Decoding tables of the predefined distributions of RFC 8878, as built by
 * nz_fse_build_dtable(); test/test_tables.c checks them against it. */
static const nz_fse_entry nz_ll_table[64] = {
    {0, 4, 0}, {0, 4, 16}, {1, 5, 32}, {3, 5, 0}, {4, 5, 0},
    {6, 5, 0}, {7, 5, 0}, {9, 5, 0}, {10, 5, 0}, {12, 5, 0},
    {14, 6, 0}, {16, 5, 0}, {18, 5, 0}, {19, 5, 0}, {21, 5, 0},
    {22, 5, 0}, {24, 5, 0}, {25, 5, 32}, {26, 5, 0}, {27, 6, 0},
    {29, 6, 0}, {31, 6, 0}, {0, 4, 32}, {1, 4, 0}, {2, 5, 0},
    {4, 5, 32}, {5, 5, 0}, {7, 5, 32}, {8, 5, 0}, {10, 5, 32},
    {11, 5, 0}, {13, 6, 0}, {16, 5, 32}, {17, 5, 0}, {19, 5, 32},
    {20, 5, 0}, {22, 5, 32}, {23, 5, 0}, {25, 4, 0}, {25, 4, 16},
    {26, 5, 32}, {28, 6, 0}, {30, 6, 0}, {0, 4, 48}, {1, 4, 16},
    {2, 5, 32}, {3, 5, 32}, {5, 5, 32}, {6, 5, 32}, {8, 5, 32},
    {9, 5, 32}, {11, 5, 32}, {12, 5, 32}, {15, 6, 0}, {17, 5, 32},
    {18, 5, 32}, {20, 5, 32}, {21, 5, 32}, {23, 5, 32}, {24, 5, 32},
    {35, 6, 0}, {34, 6, 0}, {33, 6, 0}, {32, 6, 0},
};
static const nz_fse_entry nz_of_table[32] = {
    {0, 5, 0}, {6, 4, 0}, {9, 5, 0}, {15, 5, 0}, {21, 5, 0},
    {3, 5, 0}, {7, 4, 0}, {12, 5, 0}, {18, 5, 0}, {23, 5, 0},
    {5, 5, 0}, {8, 4, 0}, {14, 5, 0}, {20, 5, 0}, {2, 5, 0},
    {7, 4, 16}, {11, 5, 0}, {17, 5, 0}, {22, 5, 0}, {4, 5, 0},
    {8, 4, 16}, {13, 5, 0}, {19, 5, 0}, {1, 5, 0}, {6, 4, 16},
    {10, 5, 0}, {16, 5, 0}, {28, 5, 0}, {27, 5, 0}, {26, 5, 0},
    {25, 5, 0}, {24, 5, 0},
};
static const nz_fse_entry nz_ml_table[64] = {
    {0, 6, 0}, {1, 4, 0}, {2, 5, 32}, {3, 5, 0}, {5, 5, 0},
    {6, 5, 0}, {8, 5, 0}, {10, 6, 0}, {13, 6, 0}, {16, 6, 0},
    {19, 6, 0}, {22, 6, 0}, {25, 6, 0}, {28, 6, 0}, {31, 6, 0},
    {33, 6, 0}, {35, 6, 0}, {37, 6, 0}, {39, 6, 0}, {41, 6, 0},
    {43, 6, 0}, {45, 6, 0}, {1, 4, 16}, {2, 4, 0}, {3, 5, 32},
    {4, 5, 0}, {6, 5, 32}, {7, 5, 0}, {9, 6, 0}, {12, 6, 0},
    {15, 6, 0}, {18, 6, 0}, {21, 6, 0}, {24, 6, 0}, {27, 6, 0},
    {30, 6, 0}, {32, 6, 0}, {34, 6, 0}, {36, 6, 0}, {38, 6, 0},
    {40, 6, 0}, {42, 6, 0}, {44, 6, 0}, {1, 4, 32}, {1, 4, 48},
    {2, 4, 16}, {4, 5, 32}, {5, 5, 32}, {7, 5, 32}, {8, 5, 32},
    {11, 6, 0}, {14, 6, 0}, {17, 6, 0}, {20, 6, 0}, {23, 6, 0},
    {26, 6, 0}, {29, 6, 0}, {52, 6, 0}, {51, 6, 0}, {50, 6, 0},
    {49, 6, 0}, {48, 6, 0}, {47, 6, 0}, {46, 6, 0},
};

/* ---- FSE table construction ---- */

int nz_fse_build_dtable(nz_fse_entry *__counted_by(1u << table_log) table,
                        unsigned table_log,
                        const int16_t *__counted_by(max_symbol + 1) norm,
                        unsigned max_symbol) {
  uint8_t symbols[1u << NZ_MAX_FSE_LOG];
  uint16_t next[256];
  unsigned table_size, high, pos, step, mask, s, u;

  /* Every table read from a frame has log 5 or more (nz_read_ncount); below
   * 5 the spread step (size/2 + size/8 + 3) shares a factor with the size
   * and would leave cells unset. */
  if (table_log > NZ_MAX_FSE_LOG || table_log < 5) return NZ_ERR_CORRUPT;
  if (max_symbol >= 256) return NZ_ERR_CORRUPT;
  table_size = 1u << table_log;
  high = table_size - 1;
  for (s = 0; s <= max_symbol; ++s) {
    if (norm[s] < -1) return NZ_ERR_CORRUPT;
    next[s] = (norm[s] == -1) ? 1u : (uint16_t)norm[s];
  }
  for (s = 0; s <= max_symbol; ++s) {
    if (norm[s] == -1) {
      symbols[high--] = (uint8_t)s;
    }
  }
  pos = 0;
  step = (table_size >> 1) + (table_size >> 3) + 3;
  mask = table_size - 1;
  if (high == mask) {
    /* No low-probability cells to step over (as libzstd): lay the symbols
     * down in order, eight bytes a store (up to 7 past the last cell, into
     * the padding), then scatter them, with no loop per symbol. A count over
     * table_size fails the pos check below or the caller's total. */
    uint8_t order[(1u << NZ_MAX_FSE_LOG) + 8];
    unsigned at = 0;
    for (s = 0; s <= max_symbol; ++s) {
      const int c = norm[s];
      const uint64_t sv = (uint64_t)s * 0x0101010101010101ull;
      int i;
      if (c <= 0) continue;
      if ((unsigned)c > table_size - at) return NZ_ERR_CORRUPT;
      for (i = 0; i < c; i += 8) nz_wr64(order + at + (unsigned)i, sv);
      at += (unsigned)c;
    }
    if (at != table_size) return NZ_ERR_CORRUPT;
    for (u = 0; u < table_size; ++u) {
      symbols[pos] = order[u];
      pos = (pos + step) & mask;
    }
  } else {
    for (s = 0; s <= max_symbol; ++s) {
      unsigned i;
      for (i = 0; i < (unsigned)(norm[s] > 0 ? norm[s] : 0); ++i) {
        symbols[pos] = (uint8_t)s;
        pos = (pos + step) & mask;
        while (pos > high) pos = (pos + step) & mask;
      }
    }
  }
  if (pos != 0) return NZ_ERR_CORRUPT; /* spread must visit every cell */
  for (u = 0; u < table_size; ++u) {
    unsigned ns, nb;
    s = symbols[u];
    ns = next[s]++;
    nb = table_log - nz_highbit32(ns);
    table[u].symbol = (uint8_t)s;
    table[u].nb_bits = (uint8_t)nb;
    table[u].new_state = (uint16_t)((ns << nb) - table_size);
  }
  return NZ_OK;
}

int nz_read_ncount(const uint8_t *__counted_by(size) src, size_t size,
                   size_t *pos, int16_t *__counted_by(max_in + 1) norm,
                   unsigned max_in, unsigned *max_symbol, unsigned *table_log,
                   unsigned max_table_log) {
  nz_fbits b;
  unsigned tl, nb_bits, charnum = 0, i;
  int remaining, threshold, previous0 = 0, done = 0;
  const unsigned max_seen = max_in;

  if (*pos > size) return NZ_ERR_CORRUPT;
  b.src = src + *pos;
  b.size = size - *pos;
  b.bitpos = 0;
  for (i = 0; i <= max_seen; ++i) norm[i] = 0;
  tl = (unsigned)nz_fbits_peek(&b, 4) + 5;
  if (tl > max_table_log || tl > 15) return NZ_ERR_CORRUPT;
  nz_fbits_skip(&b, 4);
  remaining = (1 << tl) + 1;
  threshold = 1 << tl;
  nb_bits = tl + 1;

  while (!done) {
    if (previous0) {
      int repeats = 0;
      for (;;) {
        uint32_t r = (uint32_t)nz_fbits_peek(&b, 2);
        nz_fbits_skip(&b, 2);
        repeats += (int)r;
        if (r != 3) break;
        if (repeats > (int)(3 * (max_seen + 1))) return NZ_ERR_CORRUPT;
      }
      charnum += (unsigned)repeats;
      if (charnum > max_seen) { /* reference breaks, then fails the total */
        done = 1;
        break;
      }
    }
    {
      int max = (2 * threshold - 1) - remaining;
      uint32_t peek = (uint32_t)nz_fbits_peek(&b, nb_bits);
      int count;
      if ((int)(peek & (uint32_t)(threshold - 1)) < max) {
        count = (int)(peek & (uint32_t)(threshold - 1));
        nz_fbits_skip(&b, nb_bits - 1);
      } else {
        count = (int)(peek & (uint32_t)(2 * threshold - 1));
        if (count >= threshold) count -= max;
        nz_fbits_skip(&b, nb_bits);
      }
      count--;
      if (count >= 0) {
        remaining -= count;
      } else {
        remaining += count; /* count == -1 */
      }
      norm[charnum++] = (int16_t)count;
      previous0 = (count == 0);
      if (remaining < threshold) {
        if (remaining <= 1) {
          done = 1;
          break;
        }
        nb_bits = nz_highbit32((uint32_t)remaining) + 1;
        threshold = 1 << (nb_bits - 1);
      }
      if (charnum > max_seen) done = 1;
    }
  }
  if (remaining != 1) return NZ_ERR_CORRUPT;
  if (charnum == 0 || charnum > max_seen + 1) return NZ_ERR_CORRUPT;
  if ((b.bitpos + 7) / 8 > b.size) return NZ_ERR_CORRUPT;
  *pos += (b.bitpos + 7) / 8;
  *max_symbol = charnum - 1;
  *table_log = tl;
  for (i = charnum; i <= max_seen; ++i) norm[i] = 0;
  return NZ_OK;
}

/* ---- Huffman table ---- */

static int nz_huf_build(uint16_t *__counted_by(NZ_HUF_TABLE_SIZE) table,
                        unsigned *max_bits_out,
                        const uint8_t *__counted_by(nb_symbols) weights,
                        unsigned nb_symbols) {
  uint32_t weight_total = 0, table_log, rest, last_weight, total;
  uint32_t count[NZ_HUF_MAX_BITS + 2];
  uint32_t start[NZ_HUF_MAX_BITS + 2];
  unsigned n, i;

  if (nb_symbols > 255) return NZ_ERR_CORRUPT;
  for (n = 0; n < nb_symbols; ++n) {
    if (weights[n] > NZ_HUF_MAX_BITS) return NZ_ERR_CORRUPT;
    weight_total += (1u << weights[n]) >> 1;
  }
  if (weight_total == 0) return NZ_ERR_CORRUPT;
  table_log = nz_highbit32(weight_total) + 1;
  if (table_log > NZ_HUF_MAX_BITS) return NZ_ERR_CORRUPT;
  total = 1u << table_log;
  rest = total - weight_total;
  if (rest == 0 || (rest & (rest - 1)) != 0) return NZ_ERR_CORRUPT;
  last_weight = nz_highbit32(rest) + 1;

  for (i = 0; i < sizeof(count) / sizeof(count[0]); ++i) count[i] = 0;
  for (n = 0; n < nb_symbols; ++n) count[weights[n]]++;
  count[last_weight]++;
  if (count[1] < 2 || (count[1] & 1)) return NZ_ERR_CORRUPT;
  for (i = table_log + 1; i <= NZ_HUF_MAX_BITS; ++i)
    if (count[i]) return NZ_ERR_CORRUPT;

  /* A symbol of weight w has a code of table_log + 1 - w bits, so it owns
   * 2^(w-1) entries of the flat table (indexed with the first bit read on
   * top). Canonical order is lowest weight first, then symbol; the weights add
   * up to `total`, so the entries are covered exactly once. The symbols are
   * sorted by weight first, so that each weight's run length is fixed while
   * its symbols are written. */
  {
    uint32_t at = 0, rank = 0;
    uint32_t first[NZ_HUF_MAX_BITS + 2]; /* of each weight in `sorted` */
    uint8_t sorted[512]; /* weight 0 (unused symbols) lands at 256 up, unread */
    first[0] = 256;
    for (i = 1; i <= table_log; ++i) {
      start[i] = at;
      at += count[i] << (i - 1);
      first[i] = rank;
      rank += count[i];
    }
    if (at != total) return NZ_ERR_CORRUPT;
    for (n = 0; n < nb_symbols; ++n) sorted[first[weights[n]]++] = (uint8_t)n;
    sorted[first[last_weight]++] = (uint8_t)nb_symbols;
    rank = 0;
    for (i = 1; i <= table_log; ++i) {
      const uint32_t len = 1u << (i - 1), nsym = count[i];
      const uint32_t bits = (table_log + 1 - i) << 8;
      uint16_t *t = table + start[i];
      uint32_t j, k;
      switch (len) {
        case 1:
          for (j = 0; j < nsym; ++j) t[j] = (uint16_t)(sorted[rank + j] | bits);
          break;
        case 2:
          for (j = 0; j < nsym; ++j) {
            const uint16_t e = (uint16_t)(sorted[rank + j] | bits);
            t[2 * j] = e;
            t[2 * j + 1] = e;
          }
          break;
        default:
          for (j = 0; j < nsym; ++j) {
            const uint16_t e = (uint16_t)(sorted[rank + j] | bits);
            for (k = 0; k < len; k += 4) { /* adjacent stores, merged */
              t[k] = e;
              t[k + 1] = e;
              t[k + 2] = e;
              t[k + 3] = e;
            }
            t += len;
          }
          break;
      }
      rank += nsym;
    }
  }
  *max_bits_out = table_log;
  return NZ_OK;
}

/* Parse a Huffman tree description; returns bytes consumed. */
static int nz_huf_read_tree(nanozstd_dctx *ctx,
                            const uint8_t *__counted_by(src_size) src,
                            size_t src_size, size_t *consumed) {
  uint8_t weights[256];
  unsigned nb_symbols, n;
  if (src_size < 1) return NZ_ERR_CORRUPT;
  if (src[0] >= 128) {
    unsigned o_size = (unsigned)src[0] - 127;
    size_t bytes = (o_size + 1) / 2;
    if (o_size > 255 || 1 + bytes > src_size) return NZ_ERR_CORRUPT;
    for (n = 0; n < o_size; n += 2) {
      weights[n] = (uint8_t)(src[1 + n / 2] >> 4);
      if (n + 1 < o_size) weights[n + 1] = (uint8_t)(src[1 + n / 2] & 15u);
    }
    nb_symbols = o_size;
    *consumed = 1 + bytes;
  } else {
    nz_fse_entry dt[1u << 6];
    int16_t norm[256];
    unsigned max_symbol = 0, table_log = 0;
    size_t fse_size = src[0];
    size_t ip = 0; /* in the description, src[1 .. 1 + fse_size) */
    size_t out = 0;
    unsigned state1, state2;
    int rc;

    if (fse_size > src_size - 1) return NZ_ERR_CORRUPT;
    rc = nz_read_ncount(src + 1, fse_size, &ip, norm, 255, &max_symbol,
                        &table_log, 6);
    if (rc != NZ_OK) return rc;
    rc = nz_fse_build_dtable(dt, table_log, norm, max_symbol);
    if (rc != NZ_OK) return rc;
    nz_rbits br = {src + 1 + ip, fse_size - ip, 0, 0};
    if (nz_rbits_start(&br) != NZ_OK)
      return NZ_ERR_CORRUPT;
    state1 = (unsigned)nz_rbits_read(&br, table_log);
    state2 = (unsigned)nz_rbits_read(&br, table_log);
    if (br.overflow || state1 >= (1u << table_log) ||
        state2 >= (1u << table_log))
      return NZ_ERR_CORRUPT;
    for (;;) {
      const nz_fse_entry *st = &dt[state1];
      if (out >= 255) return NZ_ERR_CORRUPT;
      weights[out++] = st->symbol;
      state1 = st->new_state + (unsigned)nz_rbits_read(&br, st->nb_bits);
      if (br.overflow) {
        st = &dt[state2];
        if (out >= 255) return NZ_ERR_CORRUPT;
        weights[out++] = st->symbol;
        break;
      }
      st = &dt[state2];
      if (out >= 255) return NZ_ERR_CORRUPT;
      weights[out++] = st->symbol;
      state2 = st->new_state + (unsigned)nz_rbits_read(&br, st->nb_bits);
      if (br.overflow) {
        st = &dt[state1];
        if (out >= 255) return NZ_ERR_CORRUPT;
        weights[out++] = st->symbol;
        break;
      }
    }
    nb_symbols = (unsigned)out;
    *consumed = 1 + fse_size;
  }
  {
    int brc = nz_huf_build(ctx->huf, &ctx->huf_max_bits, weights, nb_symbols);
    return brc;
  }
}

/* ---- on-demand literals ----
 *
 * Literals are consumed in order while sequences execute, so they are never
 * materialised in a separate buffer: raw literals point into the source,
 * RLE is a byte, and Huffman symbols are decoded from the (up to four)
 * bitstreams as they are needed.  This keeps the decoder allocation-free
 * without a 128 KB literal buffer.
 */

/* One Huffman stream: bytes [off, off + size) of the block, read like an
 * nz_rbits (which, being a view, cannot be stored here). */
typedef struct nz_huf_stream_state {
  /* 32 bits suffice inside a block of at most 128 KB, and keep the
   * zero-initialized nz_lit_src small enough to be stored inline (a freestanding
   * build has no memset to call) */
  uint32_t count; /* symbols it holds */
  uint32_t off;
  uint32_t size;
  uint32_t remaining;
  int overflow;
} nz_huf_stream_state;

/* Where literals come from: raw (the next is hsrc[raw_off + pos]), decoded
 * ahead (the next is lbuf[pos]), one repeated byte, or Huffman streams. */
#define NZ_LIT_RAW 0u
#define NZ_LIT_AHEAD 1u
#define NZ_LIT_RLE 2u
#define NZ_LIT_HUF 3u

typedef struct _View nz_lit_src {
  unsigned type; /* NZ_LIT_*: the two raw kinds come first */
  size_t raw_off;
  const uint8_t *__counted_by(NZ_DEC_LITBUF) lbuf;
  uint8_t rle;
  size_t size;
  size_t pos;
  const uint16_t *__counted_by(NZ_HUF_TABLE_SIZE) table;
  const uint8_t *__counted_by(hsrc_n) hsrc; /* the block, holding the streams */
  size_t hsrc_n;
  unsigned max_bits;
  size_t seg;
  size_t next;    /* first literal of the stream after `which` */
  unsigned which; /* stream of the literal at `pos` */
  nz_huf_stream_state st[4];
  unsigned nstreams;
} nz_lit_src;

/* Set up stream s over bytes [off, off + size) of the block. */
static int nz_stream_init(nz_lit_src *ls, unsigned s, size_t off, size_t size) {
  if (off > ls->hsrc_n || size > ls->hsrc_n - off) return NZ_ERR_CORRUPT;
  nz_rbits b = {ls->hsrc + off, size, 0, 0};
  if (nz_rbits_start(&b) != NZ_OK) return NZ_ERR_CORRUPT;
  ls->st[s].off = (uint32_t)off;
  ls->st[s].size = (uint32_t)size;
  ls->st[s].remaining = (uint32_t)b.remaining;
  ls->st[s].overflow = 0;
  return NZ_OK;
}

static int nz_huf_run(nz_rbits *br,
                      const uint16_t *__counted_by(NZ_HUF_TABLE_SIZE) table,
                      unsigned max_bits, uint8_t *__counted_by(count) dst,
                      size_t count);

/* nz_huf_run on stream s. */
static int nz_stream_run(nz_lit_src *ls, unsigned s,
                         uint8_t *__counted_by(count) dst, size_t count) {
  nz_huf_stream_state *st = &ls->st[s];
  nz_rbits br = {ls->hsrc + st->off, st->size, st->remaining, st->overflow};
  const int rc = nz_huf_run(&br, ls->table, ls->max_bits, dst, count);
  st->remaining = (uint32_t)br.remaining;
  st->overflow = br.overflow;
  return rc;
}

/* n symbols from one stream. While 64 bits or more remain, up to four symbols
 * (at most 44 bits) come from one load; the end of the stream goes bit by
 * bit. */
static int nz_huf_run(nz_rbits *br,
                      const uint16_t *__counted_by(NZ_HUF_TABLE_SIZE) table,
                      unsigned max_bits, uint8_t *__counted_by(count) dst,
                      size_t count) {
  const uint32_t mask = (1u << max_bits) - 1u;
  size_t remaining = br->remaining;
  size_t n = count, o = 0;
  while (n && remaining >= 64) {
    const size_t base = (((remaining - 1) >> 3) - 7) * 8;
    const uint64_t word = nz_rd64(br->src + base / 8);
    unsigned left = (unsigned)(remaining - base); /* 57..64 bits */
    const unsigned take = n < 4 ? (unsigned)n : 4u;
    unsigned i;
    for (i = 0; i < take; ++i) {
      const uint16_t e = table[(word >> (left - max_bits)) & mask];
      dst[o + i] = (uint8_t)e;
      left -= e >> 8;
    }
    remaining = base + left;
    o += take;
    n -= take;
  }
  br->remaining = remaining;
  while (n--) {
    const uint16_t e = table[(unsigned)nz_rbits_peek(br, max_bits)];
    const unsigned nb = e >> 8;
    if (nb == 0) return NZ_ERR_CORRUPT;
    dst[o++] = (uint8_t)e;
    if (nz_rbits_skip(br, nb) != NZ_OK) return NZ_ERR_CORRUPT;
  }
  return NZ_OK;
}

/* Decode every literal of a block into out. The four streams advance together,
 * so their table lookups overlap instead of waiting for each other. */
static int nz_huf_all(nz_lit_src *ls, uint8_t *__counted_by(NZ_DEC_LITBUF) out) {
  const uint16_t *const table = ls->table;
  const unsigned mb = ls->max_bits;
  const uint32_t mask = (1u << mb) - 1u;
  size_t done = 0; /* symbols decoded from each stream */
  unsigned s;

  if (ls->nstreams == 4) {
    const size_t least = ls->st[3].count; /* the shortest stream */
    nz_huf_stream_state *const b0 = &ls->st[0], *const b1 = &ls->st[1];
    nz_huf_stream_state *const b2 = &ls->st[2], *const b3 = &ls->st[3];
    const uint8_t *const s0 = ls->hsrc + b0->off, *const s1 = ls->hsrc + b1->off;
    const uint8_t *const s2 = ls->hsrc + b2->off, *const s3 = ls->hsrc + b3->off;
    uint8_t *const o0 = out, *const o1 = out + ls->seg;
    uint8_t *const o2 = out + 2 * ls->seg, *const o3 = out + 3 * ls->seg;
    size_t r0, r1, r2, r3;
    if (least >= 4) { /* all four streams exist */
      r0 = b0->remaining;
      r1 = b1->remaining;
      r2 = b2->remaining;
      r3 = b3->remaining;
      while (done + 4 <= least && r0 >= 64 && r1 >= 64 && r2 >= 64 &&
             r3 >= 64) {
#define NZ_LOAD(k)                                                        \
  const size_t base##k = (((r##k - 1) >> 3) - 7) * 8;                     \
  const uint64_t word##k = nz_rd64(s##k + base##k / 8);                   \
  unsigned left##k = (unsigned)(r##k - base##k)
#define NZ_SYMBOL(k)                                                      \
  do {                                                                    \
    const uint16_t e = table[(word##k >> (left##k - mb)) & mask];         \
    o##k[done + i] = (uint8_t)e;                                          \
    left##k -= e >> 8;                                                    \
  } while (0)
        NZ_LOAD(0);
        NZ_LOAD(1);
        NZ_LOAD(2);
        NZ_LOAD(3);
        unsigned i;
        for (i = 0; i < 4; ++i) {
          NZ_SYMBOL(0);
          NZ_SYMBOL(1);
          NZ_SYMBOL(2);
          NZ_SYMBOL(3);
        }
        r0 = base0 + left0;
        r1 = base1 + left1;
        r2 = base2 + left2;
        r3 = base3 + left3;
        done += 4;
#undef NZ_LOAD
#undef NZ_SYMBOL
      }
      b0->remaining = (uint32_t)r0;
      b1->remaining = (uint32_t)r1;
      b2->remaining = (uint32_t)r2;
      b3->remaining = (uint32_t)r3;
    }
  }
  for (s = 0; s < ls->nstreams; ++s) { /* each stream's tail */
    int rc;
    if (ls->st[s].count == done) continue;
    rc = nz_stream_run(ls, s, out + s * ls->seg + done, ls->st[s].count - done);
    if (rc != NZ_OK) return rc;
  }
  for (s = 0; s < ls->nstreams; ++s) /* each must be used up exactly */
    if (ls->st[s].count != 0 && ls->st[s].remaining != 0)
      return NZ_ERR_CORRUPT;
  return NZ_OK;
}

static int nz_lit_take(nz_lit_src *ls, uint8_t *__counted_by(count) dst,
                       size_t count) {
  size_t n = count, o = 0;
  if (n > ls->size - ls->pos) return NZ_ERR_CORRUPT;
  if (ls->type < NZ_LIT_RLE) {
    nz_copy_words(dst,
                  ls->type == NZ_LIT_AHEAD ? ls->lbuf + ls->pos
                                : ls->hsrc + ls->raw_off + ls->pos,
                  n);
    ls->pos += n;
  } else if (ls->type == NZ_LIT_RLE) {
    nz_fill_words(dst, ls->rle, n);
    ls->pos += n;
  } else {
    while (n) {
      const int last = ls->nstreams == 1 || ls->which == 3;
      size_t run = n;
      int rc;
      if (!last) { /* up to where the next stream takes over */
        if (ls->pos >= ls->next) {
          ls->which++;
          ls->next += ls->seg;
          continue;
        }
        if (run > ls->next - ls->pos) run = ls->next - ls->pos;
      }
      rc = nz_stream_run(ls, ls->which, dst + o, run);
      if (rc != NZ_OK) return rc;
      o += run;
      ls->pos += run;
      n -= run;
    }
  }
  return NZ_OK;
}

static int nz_lit_finish(const nz_lit_src *ls) {
  unsigned j;
  if (ls->pos != ls->size) return NZ_ERR_CORRUPT;
  if (ls->type == NZ_LIT_HUF) {
    for (j = 0; j < ls->nstreams; ++j) {
      if (ls->st[j].count != 0 && ls->st[j].remaining != 0)
        return NZ_ERR_CORRUPT;
    }
  }
  return NZ_OK;
}

/* ---- sequences ---- */

static int nz_build_seq_table(nanozstd_dctx *ctx, unsigned which,
                              unsigned mode,
                              const uint8_t *__counted_by(size) src,
                              size_t size, size_t *pos) {
  nz_fse_entry *table;
  unsigned *logp, max_symbol, max_log;
  int16_t norm[64];

  switch (which) {
    case 0:
      table = ctx->ll;
      logp = &ctx->ll_log;
      max_symbol = NZ_MAX_LL_SYMBOLS - 1;
      max_log = NZ_MAX_LL_LOG;
      break;
    case 1:
      table = ctx->of;
      logp = &ctx->of_log;
      max_symbol = NZ_MAX_OF_SYMBOLS - 1;
      max_log = NZ_MAX_OF_LOG;
      break;
    default:
      table = ctx->ml;
      logp = &ctx->ml_log;
      max_symbol = NZ_MAX_ML_SYMBOLS - 1;
      max_log = NZ_MAX_ML_LOG;
      break;
  }
  if (mode == 0) { /* predefined */
    const nz_fse_entry *def = which == 0   ? nz_ll_table
                              : which == 1 ? nz_of_table
                                           : nz_ml_table;
    const unsigned tl = which == 1 ? 5 : 6;
    unsigned u;
    for (u = 0; u < (1u << tl); ++u) table[u] = def[u];
    *logp = tl;
    return NZ_OK;
  }
  if (mode == 1) { /* RLE */
    unsigned sym;
    if (*pos >= size) return NZ_ERR_CORRUPT;
    sym = src[(*pos)++];
    if (sym > max_symbol) return NZ_ERR_CORRUPT;
    table[0].symbol = (uint8_t)sym;
    table[0].nb_bits = 0;
    table[0].new_state = 0;
    *logp = 0;
    return NZ_OK;
  }
  if (mode == 2) { /* FSE compressed */
    unsigned tl = 0, ms = max_symbol, s, total = 0;
    int rc = nz_read_ncount(src, size, pos, norm, max_symbol, &ms, &tl,
                            max_log);
    if (rc != NZ_OK) return rc;
    for (s = 0; s <= ms; ++s)
      total += (unsigned)(norm[s] == -1 ? 1 : (norm[s] > 0 ? norm[s] : 0));
    if (total != (1u << tl)) return NZ_ERR_CORRUPT;
    rc = nz_fse_build_dtable(table, tl, norm, ms);
    if (rc != NZ_OK) return rc;
    *logp = tl;
    return NZ_OK;
  }
  /* repeat: keep the previous table */
  if (*logp > max_log) return NZ_ERR_CORRUPT;
  return NZ_OK;
}

/* Resolve an offset code into a distance and update the repeat offsets. */
static uint32_t nz_resolve_offset(uint32_t *__counted_by(3) rep,
                                  unsigned of_code,
                                  uint32_t extra, int ll0) {
  uint32_t offset;
  if (of_code == 0) {
    offset = rep[ll0 ? 1 : 0];
    rep[1] = rep[ll0 ? 0 : 1];
    rep[0] = offset;
    return offset;
  }
  if (of_code == 1) {
    uint32_t code = 1 + (uint32_t)ll0 + extra;
    uint32_t temp;
    if (code == 3) {
      temp = rep[0] - 1;
    } else {
      temp = rep[code];
    }
    if (code != 1) rep[2] = rep[1];
    rep[1] = rep[0];
    rep[0] = temp;
    return temp;
  }
  offset = (1u << of_code) + extra - 3;
  rep[2] = rep[1];
  rep[1] = rep[0];
  rep[0] = offset;
  return offset;
}

/* n, a multiple of 8, bytes in whole words. */
static inline void nz_copy8(uint8_t *__counted_by(n) dst,
                            const uint8_t *__counted_by(n) src, size_t n) {
  size_t k;
  for (k = 0; k < n; k += 8) nz_wr64(dst + k, nz_rd64(src + k));
}

/* Room for n more bytes of a block that has produced `done`: a block may not
 * exceed block_max (the frame is corrupt) nor the destination. Every write is
 * preceded by this check, so `done` never passes either limit. */
static int nz_room(size_t n, size_t done, size_t block_max, size_t dst_cap) {
  if (n > block_max - done) return NZ_ERR_CORRUPT;
  if (n > dst_cap - done) return NZ_ERR_DST_TOO_SMALL;
  return NZ_OK;
}

/* The literals after the last sequence. */
static int nz_lit_rest(nz_lit_src *ls, uint8_t *__counted_by(dst_cap) dst,
                       size_t *done,
                       size_t block_max, size_t dst_cap) {
  size_t rem = ls->size - ls->pos;
  int rc = nz_room(rem, *done, block_max, dst_cap);
  if (rc != NZ_OK) return rc;
  rc = nz_lit_take(ls, dst + *done, rem);
  if (rc != NZ_OK) return rc;
  *done += rem;
  return nz_lit_finish(ls);
}

/* Decode one compressed block to frame[prefix ..]; matches may reach back
 * into the `prefix` bytes the frame's earlier blocks wrote. */
static int nz_decode_block(nanozstd_dctx *ctx,
                           uint8_t *__counted_by(frame_cap) frame,
                           size_t frame_cap, size_t prefix,
                           const uint8_t *__counted_by(src_size) src,
                           size_t src_size, size_t block_max, size_t window,
                           size_t *out_size) {
  const uint8_t *ip = src;
  const uint8_t *iend = src + src_size;
  uint8_t *dst = frame + prefix;
  const size_t dst_cap = frame_cap - prefix;
  uint8_t *op = dst;
  nz_lit_src ls = {.type = NZ_LIT_RAW,
                   .raw_off = 0,
                   .lbuf = ctx->lit_buf,
                   .rle = 0,
                   .size = 0,
                   .pos = 0,
                   .table = ctx->huf,
                   .hsrc = src,
                   .hsrc_n = src_size,
                   .max_bits = 0,
                   .seg = 1,
                   .next = 0,
                   .which = 0,
                   .st = {{0, 0, 0, 0, 0},
                          {0, 0, 0, 0, 0},
                          {0, 0, 0, 0, 0},
                          {0, 0, 0, 0, 0}},
                   .nstreams = 0};
  int rc;

  if (src_size < 1) return NZ_ERR_CORRUPT;

  {
    unsigned lit_type = ip[0] & 3u;
    unsigned size_format = (ip[0] >> 2) & 3u;
    size_t hdr;
    if (lit_type <= 1) {
      if (size_format == 0 || size_format == 2) {
        ls.size = ip[0] >> 3;
        hdr = 1;
      } else if (size_format == 1) {
        if (ip + 2 > iend) return NZ_ERR_CORRUPT;
        ls.size = (size_t)(ip[0] >> 4) + ((size_t)ip[1] << 4);
        hdr = 2;
      } else {
        if (ip + 3 > iend) return NZ_ERR_CORRUPT;
        ls.size = (size_t)(ip[0] >> 4) + ((size_t)ip[1] << 4) +
                  ((size_t)ip[2] << 12);
        hdr = 3;
      }
      if (ls.size > block_max) return NZ_ERR_CORRUPT;
      ip += hdr;
      if (lit_type == 0) {
        if ((size_t)(iend - ip) < ls.size) return NZ_ERR_CORRUPT;
        ls.type = NZ_LIT_RAW;
        ls.raw_off = (size_t)(ip - src);
        ip += ls.size;
      } else {
        if (ip >= iend) return NZ_ERR_CORRUPT;
        ls.type = NZ_LIT_RLE;
        ls.rle = ip[0];
        ip += 1;
      }
    } else {
      uint64_t lhc;
      size_t lit_csize;
      unsigned single_stream;
      if (ip + 3 > iend) return NZ_ERR_CORRUPT;
      lhc = (uint64_t)ip[0] | ((uint64_t)ip[1] << 8) | ((uint64_t)ip[2] << 16);
      switch (size_format) {
        case 0:
        case 1:
          hdr = 3;
          ls.size = (size_t)((lhc >> 4) & 0x3FF);
          lit_csize = (size_t)((lhc >> 14) & 0x3FF);
          break;
        case 2:
          if (ip + 4 > iend) return NZ_ERR_CORRUPT;
          lhc |= (uint64_t)ip[3] << 24;
          hdr = 4;
          ls.size = (size_t)((lhc >> 4) & 0x3FFF);
          lit_csize = (size_t)((lhc >> 18) & 0x3FFF);
          break;
        default:
          if (ip + 5 > iend) return NZ_ERR_CORRUPT;
          lhc |= (uint64_t)ip[3] << 24;
          lhc |= (uint64_t)ip[4] << 32;
          hdr = 5;
          ls.size = (size_t)((lhc >> 4) & 0x3FFFF);
          lit_csize = (size_t)((lhc >> 22) & 0x3FFFF);
          break;
      }
      single_stream = (size_format == 0);
      if (ls.size > block_max) return NZ_ERR_CORRUPT;
      if (!single_stream && ls.size < 6) return NZ_ERR_CORRUPT;
      if ((size_t)(iend - ip) < hdr + lit_csize) return NZ_ERR_CORRUPT;
      if (lit_type == 2) {
        size_t tree;
        rc = nz_huf_read_tree(ctx, ip + hdr, lit_csize, &tree);
        if (rc != NZ_OK) return rc;
        if (tree > lit_csize) return NZ_ERR_CORRUPT;
        hdr += tree;
        lit_csize -= tree;
        ctx->huf_valid = 1;
      } else {
        if (!ctx->huf_valid) return NZ_ERR_CORRUPT;
      }
      ip += hdr;
      ls.type = NZ_LIT_HUF;
      ls.table = ctx->huf;
      ls.max_bits = ctx->huf_max_bits;
      if (single_stream) {
        ls.nstreams = 1;
        ls.seg = ls.size ? ls.size : 1;
        ls.st[0].count = (uint32_t)ls.size;
        if (ls.size) {
          if (lit_csize == 0) return NZ_ERR_CORRUPT;
          if (nz_stream_init(&ls, 0, (size_t)(ip - src), lit_csize) != NZ_OK)
            return NZ_ERR_CORRUPT;
        }
      } else {
        size_t s1, s2, s3, s4, seg, rest;
        if (lit_csize < 6) return NZ_ERR_CORRUPT;
        s1 = (size_t)ip[0] | ((size_t)ip[1] << 8);
        s2 = (size_t)ip[2] | ((size_t)ip[3] << 8);
        s3 = (size_t)ip[4] | ((size_t)ip[5] << 8);
        if (s1 + s2 + s3 > lit_csize - 6) return NZ_ERR_CORRUPT;
        s4 = lit_csize - 6 - s1 - s2 - s3;
        seg = (ls.size + 3) / 4;
        rest = ls.size - 3 * seg;
        if (rest > seg) return NZ_ERR_CORRUPT;
        ls.nstreams = 4;
        ls.seg = seg ? seg : 1;
        ls.st[0].count = (uint32_t)seg;
        ls.st[1].count = (uint32_t)seg;
        ls.st[2].count = (uint32_t)seg;
        ls.st[3].count = (uint32_t)rest;
        ls.next = ls.seg;
        {
          const uint8_t *sp = ip + 6;
          size_t ss[4];
          unsigned jj;
          ss[0] = s1;
          ss[1] = s2;
          ss[2] = s3;
          ss[3] = s4;
          for (jj = 0; jj < 4; ++jj) {
            if (ss[jj] == 0) {
              if (ls.st[jj].count != 0) return NZ_ERR_CORRUPT;
              continue;
            }
            if (nz_stream_init(&ls, jj, (size_t)(sp - src), ss[jj]) != NZ_OK)
              return NZ_ERR_CORRUPT;
            sp += ss[jj];
          }
        }
      }
      ip += lit_csize;
      if (ls.size <= NZ_DEC_LITBUF) {
        rc = nz_huf_all(&ls, ctx->lit_buf);
        if (rc != NZ_OK) return rc;
        ls.type = NZ_LIT_AHEAD; /* from here on they are raw literals */
      }
    }
  }

  /* sequences section */
  if (ip >= iend) {
    size_t done = 0;
    rc = nz_lit_rest(&ls, dst, &done, block_max, dst_cap);
    if (rc != NZ_OK) return rc;
    *out_size = done;
    return NZ_OK;
  }
  {
    size_t nb_seq;
    unsigned modes;
    unsigned b0 = *ip++;
    if (b0 < 128) {
      nb_seq = b0;
    } else if (b0 < 255) {
      if (ip >= iend) return NZ_ERR_CORRUPT;
      nb_seq = ((size_t)(b0 - 128) << 8) + *ip++;
    } else {
      if (ip + 2 > iend) return NZ_ERR_CORRUPT;
      nb_seq = (size_t)ip[0] + ((size_t)ip[1] << 8) + 0x7F00;
      ip += 2;
    }
    /* No sequences, in any of the three count forms (libzstd accepts the
     * long ones too): the block is its literals and nothing follows. */
    if (nb_seq == 0) {
      size_t done = 0;
      if (ip != iend) return NZ_ERR_CORRUPT;
      rc = nz_lit_rest(&ls, dst, &done, block_max, dst_cap);
      if (rc != NZ_OK) return rc;
      *out_size = done;
      return NZ_OK;
    }
    if (ip >= iend) return NZ_ERR_CORRUPT;
    modes = *ip++;
    if (modes & 3u) return NZ_ERR_CORRUPT;
    {
      const size_t avail = (size_t)(iend - ip);
      size_t at = 0;
      if (nz_build_seq_table(ctx, 0, (modes >> 6) & 3u, ip, avail, &at) !=
          NZ_OK)
        return NZ_ERR_CORRUPT;
      if (nz_build_seq_table(ctx, 1, (modes >> 4) & 3u, ip, avail, &at) !=
          NZ_OK)
        return NZ_ERR_CORRUPT;
      if (nz_build_seq_table(ctx, 2, (modes >> 2) & 3u, ip, avail, &at) !=
          NZ_OK)
        return NZ_ERR_CORRUPT;
      ip += at;
    }
    if (ip >= iend) return NZ_ERR_CORRUPT;
    {
      nz_rbits br = {ip, (size_t)(iend - ip), 0, 0};
      unsigned state_ll, state_of, state_ml;
      size_t i;
      if (nz_rbits_start(&br) != NZ_OK)
        return NZ_ERR_CORRUPT;
      state_ll = (unsigned)nz_rbits_read(&br, ctx->ll_log);
      state_of = (unsigned)nz_rbits_read(&br, ctx->of_log);
      state_ml = (unsigned)nz_rbits_read(&br, ctx->ml_log);
      if (state_ll >= (1u << ctx->ll_log) ||
          state_of >= (1u << ctx->of_log) ||
          state_ml >= (1u << ctx->ml_log))
        return NZ_ERR_CORRUPT;
      for (i = 0; i < nb_seq; ++i) {
        const nz_fse_entry *le = &ctx->ll[state_ll];
        const nz_fse_entry *oe = &ctx->of[state_of];
        const nz_fse_entry *me = &ctx->ml[state_ml];
        unsigned ll_code = le->symbol, ml_code = me->symbol,
                 of_code = oe->symbol;
        uint32_t ll, ml, offset;
        unsigned next_ll = 0, next_ml = 0, next_of = 0;
        int last = (i + 1 == nb_seq);
        /* No range checks on the codes or the next states: every table
         * holds symbols below its NZ_MAX_*_SYMBOLS (nz_read_ncount caps them,
         * RLE checks its one, the predefined ones are constants), and every
         * entry has new_state + 2^nb_bits <= its table size (FSE
         * construction; test_tables checks both). */
        {
          const unsigned ml_n = nz_ml_bits[ml_code], ll_n = nz_ll_bits[ll_code];
          const unsigned need = of_code + ml_n + ll_n +
                                (last ? 0u
                                      : (unsigned)le->nb_bits + me->nb_bits +
                                            oe->nb_bits);
          uint32_t of_extra;
          if (need <= 56 && br.remaining >= 64) {
            /* the extra bits and the next states, all from one load */
            const size_t base = (((br.remaining - 1) >> 3) - 7) * 8;
            const uint64_t word = nz_rd64(br.src + base / 8);
            unsigned left = (unsigned)(br.remaining - base);
/* (left is 64 only when nothing has been taken and n is 0) */
#define NZ_TAKE(n) \
  (left -= (n),    \
   (uint32_t)((word >> (left & 63u)) & (((uint64_t)1 << (n)) - 1)))
            of_extra = NZ_TAKE(of_code);
            ml = nz_ml_base[ml_code] + NZ_TAKE(ml_n);
            ll = nz_ll_base[ll_code] + NZ_TAKE(ll_n);
            if (!last) {
              next_ll = le->new_state + NZ_TAKE(le->nb_bits);
              next_ml = me->new_state + NZ_TAKE(me->nb_bits);
              next_of = oe->new_state + NZ_TAKE(oe->nb_bits);
            }
#undef NZ_TAKE
            br.remaining = base + left;
          } else {
            of_extra = (uint32_t)nz_rbits_read(&br, of_code);
            ml = nz_ml_base[ml_code] + (uint32_t)nz_rbits_read(&br, ml_n);
            ll = nz_ll_base[ll_code] + (uint32_t)nz_rbits_read(&br, ll_n);
            if (br.overflow) return NZ_ERR_CORRUPT;
            if (!last) {
              next_ll = le->new_state +
                        (unsigned)nz_rbits_read(&br, le->nb_bits);
              next_ml = me->new_state +
                        (unsigned)nz_rbits_read(&br, me->nb_bits);
              next_of = oe->new_state +
                        (unsigned)nz_rbits_read(&br, oe->nb_bits);
              /* running out here is noticed after this sequence's output */
            }
          }
          offset = nz_resolve_offset(ctx->rep, of_code, of_extra,
                                     ll_code == 0);
        }
        if (ls.type < NZ_LIT_RLE && ll < ls.size - ls.pos &&
            ls.size - ls.pos - ll >= 8 && ((ll + 7u) & ~7u) - ll <= ml &&
            nz_room((size_t)ll + ml, (size_t)(op - dst), block_max,
                    dst_cap) == NZ_OK) {
          /* Whole 8-byte words: the reads stay inside the literals, and the
           * at most 7 bytes past op + ll lie where the match writes next. */
          const size_t n8 = ((size_t)ll + 7u) & ~(size_t)7u;
          if (ls.type == NZ_LIT_AHEAD)
            nz_copy8(op, ls.lbuf + ls.pos, n8);
          else
            nz_copy8(op, ls.hsrc + ls.raw_off + ls.pos, n8);
          ls.pos += ll;
        } else {
          rc = nz_room(ll, (size_t)(op - dst), block_max, dst_cap);
          if (rc != NZ_OK) return rc;
          rc = nz_lit_take(&ls, op, ll);
          if (rc != NZ_OK) return rc;
        }
        op += ll;
        if (offset == 0 || offset > prefix + (size_t)(op - dst) ||
            offset > window)
          return NZ_ERR_CORRUPT;
        rc = nz_room(ml, (size_t)(op - dst), block_max, dst_cap);
        if (rc != NZ_OK) return rc;
        if (offset >= 8) {
          nz_copy_words(op, op - offset, ml);
        } else if (offset == 1) {
          nz_fill_words(op, op[-1], ml);
        } else {
          uint32_t k;
          for (k = 0; k < ml; ++k) op[k] = op[(ptrdiff_t)k - (ptrdiff_t)offset];
        }
        op += ml;
        if (!last) {
          if (br.overflow) return NZ_ERR_CORRUPT;
          state_ll = next_ll;
          state_ml = next_ml;
          state_of = next_of;
        }
      }
      if (br.overflow || br.remaining != 0) return NZ_ERR_CORRUPT;
    }
  }
  {
    size_t done = (size_t)(op - dst);
    rc = nz_lit_rest(&ls, dst, &done, block_max, dst_cap);
    if (rc != NZ_OK) return rc;
    *out_size = done;
  }
  return NZ_OK;
}

/* ---- frame header ---- */

typedef struct nz_frame_header {
  size_t header_size;
  uint64_t window_size;
  uint64_t content_size;
  int has_content_size;
  int checksum;
  unsigned fcs_flag;
  unsigned single_segment;
  unsigned dict_id;
} nz_frame_header;

static int nz_parse_frame_header(const uint8_t *__counted_by(size) src,
                                 size_t size,
                                 nz_frame_header *h) {
  unsigned fhd, fcs_flag, single, did_flag, dict_size, fcs_size;
  size_t pos = 4;
  if (size < 5) return NZ_ERR_CORRUPT;
  if (nz_rd32(src) != NZ_MAGIC) return NZ_ERR_CORRUPT;
  fhd = src[4];
  pos = 5;
  if (fhd & 0x08) return NZ_ERR_CORRUPT; /* reserved bit */
  fcs_flag = (fhd >> 6) & 3u;
  single = (fhd >> 5) & 1u;
  did_flag = fhd & 3u;
  h->checksum = (fhd >> 2) & 1u;
  h->fcs_flag = fcs_flag;
  h->single_segment = single;
  h->dict_id = 0;
  h->has_content_size = 0;
  h->content_size = 0;
  if (!single) {
    unsigned wd;
    if (pos >= size) return NZ_ERR_CORRUPT;
    wd = src[pos++];
    {
      unsigned exp = wd >> 3, mant = wd & 7u;
      uint64_t base = (uint64_t)1 << (10 + exp);
      h->window_size = base + (base / 8) * mant;
    }
  }
  dict_size = did_flag == 0 ? 0 : did_flag == 1 ? 1 : did_flag == 2 ? 2 : 4;
  if (pos + dict_size > size) return NZ_ERR_CORRUPT;
  if (dict_size) {
    unsigned k;
    uint32_t id = 0;
    for (k = 0; k < dict_size; ++k) id |= (uint32_t)src[pos + k] << (8 * k);
    h->dict_id = id;
    pos += dict_size;
  }
  fcs_size = fcs_flag == 0 ? (single ? 1 : 0)
                          : fcs_flag == 1 ? 2
                          : fcs_flag == 2 ? 4
                                          : 8;
  if (pos + fcs_size > size) return NZ_ERR_CORRUPT;
  if (fcs_size) {
    uint64_t v = 0;
    unsigned k;
    for (k = 0; k < fcs_size; ++k) v |= (uint64_t)src[pos + k] << (8 * k);
    if (fcs_size == 2) v += 256;
    h->content_size = v;
    h->has_content_size = 1;
    pos += fcs_size;
  }
  if (single) h->window_size = h->content_size;
  h->header_size = pos;
  return NZ_OK;
}

static int nz_decompress_frame(nanozstd_dctx *ctx,
                               uint8_t *__counted_by(dst_cap) dst,
                               size_t dst_cap,
                               const uint8_t *__counted_by(src_size) src,
                               size_t src_size, size_t *out_size) {
  nz_frame_header h;
  const uint8_t *ip;
  const uint8_t *iend;
  uint8_t *op = dst;
  int rc;

  rc = nz_parse_frame_header(src, src_size, &h);
  if (rc != NZ_OK) return rc;
  if (h.dict_id != 0) return NZ_ERR_UNSUPPORTED;
  if (h.has_content_size && h.content_size > dst_cap) return NZ_ERR_DST_TOO_SMALL;
  ip = src + h.header_size;
  iend = src + src_size - (h.checksum ? 4u : 0u);
  if (ip > iend) return NZ_ERR_CORRUPT;
  for (;;) {
    uint32_t bh;
    unsigned type;
    size_t bsize, block_max;
    if (ip + 3 > iend) return NZ_ERR_CORRUPT;
    bh = (uint32_t)ip[0] | ((uint32_t)ip[1] << 8) | ((uint32_t)ip[2] << 16);
    ip += 3;
    type = (bh >> 1) & 3u;
    bsize = bh >> 3;
    block_max = h.window_size < NZ_MAX_BLOCK_SIZE ? (size_t)h.window_size
                                                  : NZ_MAX_BLOCK_SIZE;
    if (type == 3) return NZ_ERR_CORRUPT;
    if (type == 0) {
      if (bsize > (size_t)(iend - ip)) return NZ_ERR_CORRUPT;
      if (bsize > (size_t)(dst + dst_cap - op)) return NZ_ERR_DST_TOO_SMALL;
      nz_copy(op, ip, bsize);
      ip += bsize;
      op += bsize;
    } else if (type == 1) {
      if (ip >= iend) return NZ_ERR_CORRUPT;
      if (bsize > (size_t)(dst + dst_cap - op)) return NZ_ERR_DST_TOO_SMALL;
      nz_fill_words(op, ip[0], bsize);
      ip += 1;
      op += bsize;
    } else {
      size_t regen = 0;
      if (bsize > (size_t)(iend - ip)) return NZ_ERR_CORRUPT;
      rc = nz_decode_block(ctx, dst, dst_cap, (size_t)(op - dst), ip, bsize,
                           block_max,
                           (size_t)(h.window_size < (uint64_t)SIZE_MAX
                                        ? h.window_size
                                        : SIZE_MAX),
                           &regen);
      if (rc != NZ_OK) return rc;
      ip += bsize;
      op += regen;
    }
    if (bh & 1u) break;
  }
  if (ip != iend) return NZ_ERR_CORRUPT;
  if (h.has_content_size && (uint64_t)(op - dst) != h.content_size)
    return NZ_ERR_CORRUPT;
  if (h.checksum) {
    uint32_t want = nz_rd32(iend);
    uint32_t got = (uint32_t)nz_xxh64(dst, (size_t)(op - dst), 0);
    if (want != got) return NZ_ERR_CORRUPT;
  }
  *out_size = (size_t)(op - dst);
  return NZ_OK;
}

static void nz_dctx_reset(nanozstd_dctx *ctx) {
  /* no table yet: a block asking to repeat one is rejected */
  ctx->ll_log = NZ_NO_TABLE;
  ctx->of_log = NZ_NO_TABLE;
  ctx->ml_log = NZ_NO_TABLE;
  ctx->huf_valid = 0;
  ctx->huf_max_bits = 0;
  ctx->rep[0] = 1;
  ctx->rep[1] = 4;
  ctx->rep[2] = 8;
}

/* ---- public API ---- */

size_t nanozstd_estimate_dctx_size(void) { return sizeof(nanozstd_dctx); }

static size_t nz_decompress_with(nanozstd_dctx *dctx,
                                 uint8_t *__counted_by(cap) dst, size_t cap,
                                 const uint8_t *__counted_by(n) src,
                                 size_t n) {
  size_t out = 0;
  int rc;
  nz_dctx_reset(dctx);
  rc = nz_decompress_frame(dctx, dst, cap, src, n, &out);
  if (rc == NZ_ERR_DST_TOO_SMALL) return NANOZSTD_ERROR_DST_TOO_SMALL;
  if (rc == NZ_ERR_UNSUPPORTED) return NANOZSTD_ERROR_UNSUPPORTED;
  if (rc != NZ_OK) return NANOZSTD_ERROR_CORRUPT;
  return out;
}

/* The workspace becomes the context: a cast the checker cannot follow. */
__unsafe nanozstd_dctx *NZ_NULLABLE nanozstd_init_static_dctx(void *NZ_NULLABLE workspace,
                                         size_t workspace_size) {
  uintptr_t base, aligned;
  size_t pad;
  if (!workspace) return NULL;
  base = (uintptr_t)workspace;
  aligned = (base + 7u) & ~(uintptr_t)7u;
  pad = (size_t)(aligned - base);
  if (workspace_size < pad || workspace_size - pad < sizeof(nanozstd_dctx))
    return NULL;
  return __unsafe_forge_single(nanozstd_dctx *, aligned);
}

size_t nanozstd_decompress_dctx(nanozstd_dctx *NZ_NULLABLE dctx,
                                void *NZ_NULLABLE __sized_by(dst_capacity) dst,
                                size_t dst_capacity,
                                const void *NZ_NULLABLE __sized_by(src_size) src,
                                size_t src_size) {
  if (!dctx || (!dst && dst_capacity) || (!src && src_size))
    return NANOZSTD_ERROR_INVALID_ARGUMENT;
  return nz_decompress_with(dctx, nz_dbytes(dst, dst_capacity), dst_capacity,
                            nz_dbytes_c(src, src_size), src_size);
}

size_t nz_decompress_span(uint8_t *__counted_by(cap) dst, size_t cap,
                          const uint8_t *__counted_by(n) src, size_t n) {
  nanozstd_dctx ctx;
  return nz_decompress_with(&ctx, dst, cap, src, n);
}

size_t nanozstd_decompress(void *NZ_NULLABLE __sized_by(dst_capacity) dst,
                           size_t dst_capacity,
                           const void *NZ_NULLABLE __sized_by(src_size) src,
                           size_t src_size) {
  nanozstd_dctx ctx;
  return nanozstd_decompress_dctx(&ctx, dst, dst_capacity, src, src_size);
}

int nanozstd_is_error(size_t code) { return code > (size_t)-16; }

const char *nanozstd_error_string(size_t code) {
  switch (code) {
    case NANOZSTD_ERROR_CORRUPT:
      return "corrupt zstd frame";
    case NANOZSTD_ERROR_UNSUPPORTED:
      return "unsupported zstd feature";
    case NANOZSTD_ERROR_DST_TOO_SMALL:
      return "destination too small";
    case NANOZSTD_ERROR_INVALID_ARGUMENT:
      return "invalid argument";
    default:
      return "ok";
  }
}

int nanozstd_frame_scan(const void *NZ_NULLABLE __sized_by(src_size) src,
                        size_t src_size, nanozstd_frame_info *NZ_NULLABLE info) {
  nz_frame_header h;
  int rc;
  if (!src || !info) return -1;
  rc = nz_parse_frame_header(nz_dbytes_c(src, src_size), src_size, &h);
  if (rc != NZ_OK) return -1;
  info->frame_content_size_flag = h.fcs_flag;
  info->single_segment = h.single_segment;
  info->checksum = h.checksum;
  info->dictionary_id = h.dict_id;
  info->window_size = h.window_size;
  info->content_size = h.content_size;
  info->has_content_size = h.has_content_size;
  info->header_size = h.header_size;
  return 0;
}

/* ---- XXH64 (implemented from the specification) ---- */

#define NZ_P64_1 0x9E3779B185EBCA87ull
#define NZ_P64_2 0xC2B2AE3D27D4EB4Full
#define NZ_P64_3 0x165667B19E3779F9ull
#define NZ_P64_4 0x85EBCA77C2B2AE63ull
#define NZ_P64_5 0x27D4EB2F165667C5ull

static uint64_t nz_rotl64(uint64_t x, unsigned r) {
  return (x << r) | (x >> (64 - r));
}

static uint64_t nz_xxh64_round(uint64_t acc, uint64_t input) {
  acc += input * NZ_P64_2;
  acc = nz_rotl64(acc, 31);
  return acc * NZ_P64_1;
}

uint64_t nz_xxh64(const uint8_t *__counted_by(len) src, size_t len,
                  uint64_t seed) {
  const uint8_t *p = src;
  const uint8_t *end = p + len;
  uint64_t h;
  if (len >= 32) {
    const uint8_t *limit = end - 32;
    uint64_t v1 = seed + NZ_P64_1 + NZ_P64_2;
    uint64_t v2 = seed + NZ_P64_2;
    uint64_t v3 = seed;
    uint64_t v4 = seed - NZ_P64_1;
    do {
      v1 = nz_xxh64_round(v1, nz_rd64(p));
      p += 8;
      v2 = nz_xxh64_round(v2, nz_rd64(p));
      p += 8;
      v3 = nz_xxh64_round(v3, nz_rd64(p));
      p += 8;
      v4 = nz_xxh64_round(v4, nz_rd64(p));
      p += 8;
    } while (p <= limit);
    h = nz_rotl64(v1, 1) + nz_rotl64(v2, 7) + nz_rotl64(v3, 12) +
        nz_rotl64(v4, 18);
    h = (h ^ nz_xxh64_round(0, v1)) * NZ_P64_1 + NZ_P64_4;
    h = (h ^ nz_xxh64_round(0, v2)) * NZ_P64_1 + NZ_P64_4;
    h = (h ^ nz_xxh64_round(0, v3)) * NZ_P64_1 + NZ_P64_4;
    h = (h ^ nz_xxh64_round(0, v4)) * NZ_P64_1 + NZ_P64_4;
  } else {
    h = seed + NZ_P64_5;
  }
  h += (uint64_t)len;
  while (p + 8 <= end) {
    h ^= nz_xxh64_round(0, nz_rd64(p));
    h = nz_rotl64(h, 27) * NZ_P64_1 + NZ_P64_4;
    p += 8;
  }
  if (p + 4 <= end) {
    h ^= (uint64_t)nz_rd32(p) * NZ_P64_1;
    h = nz_rotl64(h, 23) * NZ_P64_2 + NZ_P64_3;
    p += 4;
  }
  while (p < end) {
    h ^= (uint64_t)(*p) * NZ_P64_5;
    h = nz_rotl64(h, 11) * NZ_P64_1;
    p++;
  }
  h ^= h >> 33;
  h *= NZ_P64_2;
  h ^= h >> 29;
  h *= NZ_P64_3;
  h ^= h >> 32;
  return h;
}
