/*
 * nanozstd - Zstandard frame encoder.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * A greedy LZ77 parser with one hash table and repeated offsets, predefined
 * FSE tables for the sequences and Huffman, raw or RLE literals.  The output is a standard zstd frame that
 * any decoder (including this library's) accepts.  Every block is emitted as
 * whichever of compressed/raw/RLE is smallest, so the encoder never expands
 * data by more than the block headers.
 */

#include "nanozstd_internal.h"

/* Same tables as the decoder (kept local to this translation unit). */
static const uint32_t nz_e_ll_base[36] = {
    0,    1,    2,    3,    4,    5,    6,    7,    8,    9,    10,   11,
    12,   13,   14,   15,   16,   18,   20,   22,   24,   28,   32,   40,
    48,   64,   0x80, 0x100, 0x200, 0x400, 0x800, 0x1000, 0x2000, 0x4000,
    0x8000, 0x10000};
static const uint8_t nz_e_ll_bits[36] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1,
    1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
static const uint32_t nz_e_ml_base[53] = {
    3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20,
    21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 37, 39, 41,
    43, 47, 51, 59, 67, 83, 99, 131, 259, 515, 1027, 2051, 4099, 8195,
    16387, 32771, 65539};
static const uint8_t nz_e_ml_bits[53] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1,
    2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

/* ---- FSE encoder ---- */

typedef struct nz_fse_ct {
  uint32_t delta_nb_bits;
  int32_t delta_find_state;
} nz_fse_ct;

#define NZ_ENC_MAX_FSE_LOG 9 /* the largest sequence table (LL and ML) */

typedef struct nz_fse_ctable {
  uint16_t state_table[1u << NZ_ENC_MAX_FSE_LOG];
  nz_fse_ct symbol_tt[64];
  unsigned table_log;
} nz_fse_ctable;

/* The coding state; the table it codes with is passed alongside. */
typedef struct nz_fse_cstate {
  uint32_t value;
} nz_fse_cstate;

static int nz_fse_build_ctable(nz_fse_ctable *ct, unsigned table_log,
                               const int16_t *__counted_by(max_symbol + 1) norm,
                               unsigned max_symbol) {
  uint8_t symbols[1u << NZ_ENC_MAX_FSE_LOG];
  uint16_t cumul[65];
  uint32_t total = 0;
  unsigned table_size, high, pos, step, mask, s, u;

  if (table_log > NZ_ENC_MAX_FSE_LOG || table_log < 1) return NZ_ERR_CORRUPT;
  table_size = 1u << table_log;
  high = table_size - 1;
  {
    uint32_t acc = 0;
    for (s = 0; s <= max_symbol; ++s) {
      cumul[s] = (uint16_t)acc;
      acc += (uint32_t)(norm[s] == -1 ? 1 : (norm[s] > 0 ? norm[s] : 0));
    }
    if (acc != table_size) return NZ_ERR_CORRUPT;
  }
  for (s = 0; s <= max_symbol; ++s) {
    if (norm[s] == -1) symbols[high--] = (uint8_t)s;
  }
  pos = 0;
  step = (table_size >> 1) + (table_size >> 3) + 3;
  mask = table_size - 1;
  for (s = 0; s <= max_symbol; ++s) {
    unsigned i;
    for (i = 0; i < (unsigned)(norm[s] > 0 ? norm[s] : 0); ++i) {
      symbols[pos] = (uint8_t)s;
      pos = (pos + step) & mask;
      while (pos > high) pos = (pos + step) & mask;
    }
  }
  if (pos != 0) return NZ_ERR_CORRUPT;
  {
    uint16_t start[65];
    for (s = 0; s <= max_symbol; ++s) start[s] = cumul[s];
    for (u = 0; u < table_size; ++u) ct->state_table[start[symbols[u]]++] =
        (uint16_t)(table_size + u);
    /* start[s] now points past symbol s's range */
  }
  for (s = 0; s <= max_symbol; ++s) {
    int c = norm[s];
    if (c == 0) {
      ct->symbol_tt[s].delta_nb_bits = 0;
      ct->symbol_tt[s].delta_find_state = 0;
    } else if (c == -1 || c == 1) {
      ct->symbol_tt[s].delta_nb_bits = (table_log << 16) - (1u << table_log);
      ct->symbol_tt[s].delta_find_state = (int32_t)total - 1;
      total++;
    } else {
      unsigned max_bits_out = table_log - nz_highbit32((uint32_t)(c - 1));
      uint32_t min_state_plus = (uint32_t)c << max_bits_out;
      ct->symbol_tt[s].delta_nb_bits = (max_bits_out << 16) - min_state_plus;
      ct->symbol_tt[s].delta_find_state = (int32_t)total - (uint32_t)c;
      total += (uint32_t)c;
    }
  }
  ct->table_log = table_log;
  return NZ_OK;
}

/* The coding tables of the three predefined distributions, as built by
 * nz_fse_build_ctable(); test/test_tables.c checks them against it. */
static const nz_fse_ctable nz_ll_ctable = {
    {64, 65, 86, 107, 66, 87, 108, 88, 109, 67, 110,
     68, 89, 90, 111, 69, 112, 70, 91, 92, 113, 71,
     114, 72, 93, 94, 115, 73, 116, 95, 74, 117, 75,
     96, 97, 118, 76, 119, 77, 98, 99, 120, 78, 121,
     79, 100, 101, 122, 80, 123, 81, 102, 103, 82, 104,
     83, 105, 84, 106, 85, 127, 126, 125, 124},
    {{327552u, -4}, {327584u, 1}, {393088u, 5},
     {393088u, 7}, {393088u, 9}, {393088u, 11},
     {393088u, 13}, {393088u, 15}, {393088u, 17},
     {393088u, 19}, {393088u, 21}, {393088u, 23},
     {393088u, 25}, {393152u, 28}, {393152u, 29},
     {393152u, 30}, {393088u, 30}, {393088u, 32},
     {393088u, 34}, {393088u, 36}, {393088u, 38},
     {393088u, 40}, {393088u, 42}, {393088u, 44},
     {393088u, 46}, {327584u, 47}, {393088u, 51},
     {393152u, 54}, {393152u, 55}, {393152u, 56},
     {393152u, 57}, {393152u, 58}, {393152u, 59},
     {393152u, 60}, {393152u, 61}, {393152u, 62}},
    6};
static const nz_fse_ctable nz_of_ctable = {
    {32, 55, 46, 37, 51, 42, 33, 56, 38, 47, 43,
     52, 34, 57, 48, 39, 53, 44, 35, 58, 49, 40,
     54, 45, 36, 50, 41, 63, 62, 61, 60, 59},
    {{327648u, -1}, {327648u, 0}, {327648u, 1},
     {327648u, 2}, {327648u, 3}, {327648u, 4},
     {327616u, 4}, {327616u, 6}, {327616u, 8},
     {327648u, 11}, {327648u, 12}, {327648u, 13},
     {327648u, 14}, {327648u, 15}, {327648u, 16},
     {327648u, 17}, {327648u, 18}, {327648u, 19},
     {327648u, 20}, {327648u, 21}, {327648u, 22},
     {327648u, 23}, {327648u, 24}, {327648u, 25},
     {327648u, 26}, {327648u, 27}, {327648u, 28},
     {327648u, 29}, {327648u, 30}},
    5};
static const nz_fse_ctable nz_ml_ctable = {
    {64, 65, 86, 107, 108, 66, 87, 109, 67, 88, 89,
     110, 68, 111, 69, 90, 91, 112, 70, 113, 92, 71,
     114, 93, 72, 115, 94, 73, 116, 95, 74, 117, 96,
     75, 118, 97, 76, 119, 98, 77, 120, 99, 78, 100,
     79, 101, 80, 102, 81, 103, 82, 104, 83, 105, 84,
     106, 85, 127, 126, 125, 124, 123, 122, 121},
    {{393152u, -1}, {327552u, -3}, {327584u, 2},
     {393088u, 6}, {393088u, 8}, {393088u, 10},
     {393088u, 12}, {393088u, 14}, {393088u, 16},
     {393152u, 19}, {393152u, 20}, {393152u, 21},
     {393152u, 22}, {393152u, 23}, {393152u, 24},
     {393152u, 25}, {393152u, 26}, {393152u, 27},
     {393152u, 28}, {393152u, 29}, {393152u, 30},
     {393152u, 31}, {393152u, 32}, {393152u, 33},
     {393152u, 34}, {393152u, 35}, {393152u, 36},
     {393152u, 37}, {393152u, 38}, {393152u, 39},
     {393152u, 40}, {393152u, 41}, {393152u, 42},
     {393152u, 43}, {393152u, 44}, {393152u, 45},
     {393152u, 46}, {393152u, 47}, {393152u, 48},
     {393152u, 49}, {393152u, 50}, {393152u, 51},
     {393152u, 52}, {393152u, 53}, {393152u, 54},
     {393152u, 55}, {393152u, 56}, {393152u, 57},
     {393152u, 58}, {393152u, 59}, {393152u, 60},
     {393152u, 61}, {393152u, 62}},
    6};

/* Element by element: a struct assignment this large is a memcpy call, which a
 * freestanding build does not have. */
static void nz_ctable_copy(nz_fse_ctable *dst, const nz_fse_ctable *src) {
  unsigned i;
  for (i = 0; i < (1u << NZ_ENC_MAX_FSE_LOG); ++i)
    dst->state_table[i] = src->state_table[i];
  for (i = 0; i < 64; ++i) dst->symbol_tt[i] = src->symbol_tt[i];
  dst->table_log = src->table_log;
}

static void nz_fse_init_cstate(nz_fse_cstate *st, const nz_fse_ctable *ct) {
  st->value = 1u << ct->table_log;
}

static void nz_fse_init_cstate2(nz_fse_cstate *st, const nz_fse_ctable *ct,
                                unsigned symbol) {
  const nz_fse_ct *tt = &ct->symbol_tt[symbol];
  uint32_t nb;
  nz_fse_init_cstate(st, ct);
  if (ct->table_log == 0) return; /* RLE: no state bits at all */
  nb = (tt->delta_nb_bits + (1u << 15)) >> 16;
  st->value = (nb << 16) - tt->delta_nb_bits;
  st->value = ct->state_table[(st->value >> nb) + (uint32_t)tt->delta_find_state];
}

/* ---- forward bit writer ---- */

/* Writes dst[pos ..]; made as {dst, cap, 0, 0, 0, 0}. */
typedef struct _View nz_wbits {
  uint8_t *__counted_by(cap) dst;
  size_t cap;
  size_t pos;
  uint64_t container;
  unsigned bitpos;
  int overflow;
} nz_wbits;

/* Move every whole byte out of the container, in one store while there is
 * room for it. */
static void nz_wbits_flush(nz_wbits *w) {
  const unsigned bytes = w->bitpos >> 3;
  if (w->cap - w->pos >= 8) {
    nz_wr64(w->dst + w->pos, w->container);
    w->pos += bytes;
  } else {
    unsigned i;
    for (i = 0; i < bytes; ++i) {
      if (w->pos < w->cap)
        w->dst[w->pos++] = (uint8_t)(w->container >> (8 * i));
      else
        w->overflow = 1;
    }
  }
  w->container = bytes < 8 ? w->container >> (8 * bytes) : 0;
  w->bitpos &= 7u;
}

/* Append the low n <= 56 bits of value. */
static void nz_wbits_add(nz_wbits *w, uint64_t value, unsigned n) {
  if (n == 0) return;
  if (w->bitpos + n > 64) nz_wbits_flush(w);
  w->container |= (value & (((uint64_t)1 << n) - 1)) << w->bitpos;
  w->bitpos += n;
}

/* Append n bits of a value that has no others set, with room in the container
 * guaranteed by the caller. */
static inline void nz_wbits_put(nz_wbits *w, uint64_t value, unsigned n) {
  w->container |= value << w->bitpos;
  w->bitpos += n;
}

static inline void nz_fse_put_symbol(nz_wbits *w, nz_fse_cstate *st,
                                     const nz_fse_ctable *ct, unsigned symbol) {
  const nz_fse_ct *tt = &ct->symbol_tt[symbol];
  const uint32_t nb = (st->value + tt->delta_nb_bits) >> 16;
  nz_wbits_put(w, st->value & ((1u << nb) - 1u), nb);
  st->value = ct->state_table[(st->value >> nb) +
                              (uint32_t)tt->delta_find_state];
}

static void nz_fse_encode_symbol(nz_wbits *w, nz_fse_cstate *st,
                                 const nz_fse_ctable *ct, unsigned symbol) {
  const nz_fse_ct *tt = &ct->symbol_tt[symbol];
  uint32_t nb = (st->value + tt->delta_nb_bits) >> 16;
  nz_wbits_add(w, st->value, nb);
  st->value = ct->state_table[(st->value >> nb) +
                              (uint32_t)tt->delta_find_state];
}

static void nz_fse_flush_cstate(nz_wbits *w, const nz_fse_cstate *st,
                                const nz_fse_ctable *ct) {
  nz_wbits_add(w, st->value, ct->table_log);
}

/* Close the stream: append the 1-bit end marker and pad to a byte. */
static int nz_wbits_close(nz_wbits *w) {
  nz_wbits_add(w, 1, 1);
  nz_wbits_flush(w);
  if (w->bitpos > 0) {
    if (w->pos < w->cap)
      w->dst[w->pos++] = (uint8_t)w->container;
    else
      w->overflow = 1;
    w->container = 0;
    w->bitpos = 0;
  }
  return w->overflow ? NZ_ERR_DST_TOO_SMALL : NZ_OK;
}

/* ---- sequence table choice ---- */

static size_t nz_write_ncount(uint8_t *__counted_by(cap) dst, size_t cap,
                              const int16_t *__counted_by(norm_n) norm,
                              size_t norm_n, unsigned table_log);

/* The predefined distributions of RFC 8878, section 3.1.1.3.2.2 (-1 read as
 * 1), for estimating what a stream costs under them. */
static const int16_t nz_e_ll_norm[36] = {
    4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 3, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1};
static const int16_t nz_e_ml_norm[53] = {
    1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1};
static const int16_t nz_e_of_norm[29] = {
    1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};

/* 256 * log2(x) for 1 <= x <= 512, the mantissa interpolated linearly (at
 * most about 0.09 bits low): good enough to rank encodings. */
static uint32_t nz_log2_q8(uint32_t x) {
  const unsigned h = nz_highbit32(x);
  return (h << 8) + (((x << 8) >> h) - 256u);
}

/* Bits (in 1/256) to code `count` with a table of 2^log and these counts. */
static uint64_t nz_fse_cost_q8(const uint32_t *__counted_by(max_symbol + 1) count,
                               unsigned max_symbol,
                               const int16_t *__counted_by(norm_symbols) norm,
                               unsigned norm_symbols, unsigned log) {
  uint64_t bits = 0;
  unsigned s;
  for (s = 0; s <= max_symbol; ++s) {
    if (!count[s]) continue;
    if (s >= norm_symbols || norm[s] == 0) return UINT64_MAX;
    bits += (uint64_t)count[s] *
            ((log << 8) - nz_log2_q8((uint32_t)(norm[s] > 0 ? norm[s] : 1)));
  }
  return bits;
}

/* zstd's choice of table size for `total` symbols up to max_symbol. */
static unsigned nz_fse_table_log(size_t total, unsigned max_symbol,
                                 unsigned max_log) {
  unsigned log = max_log;
  const unsigned max_bits_src = nz_highbit32((uint32_t)(total - 1)) - 2;
  const unsigned min_bits_src = nz_highbit32((uint32_t)total) + 1;
  const unsigned min_bits_sym = nz_highbit32(max_symbol) + 2;
  const unsigned min_bits = min_bits_src < min_bits_sym ? min_bits_src
                                                        : min_bits_sym;
  if (total > 4 && max_bits_src < log) log = max_bits_src;
  if (min_bits > log) log = min_bits;
  if (log < 5) log = 5;
  if (log > max_log) log = max_log;
  return log;
}

/* Scale counts (at least two symbols present) to sum to 2^log, each present
 * symbol getting at least 1; the rounding error goes where it costs least. */
static int nz_normalize_counts(const uint32_t *__counted_by(max_symbol + 1) count,
                               unsigned max_symbol, uint32_t total,
                               unsigned log,
                               int16_t *__counted_by(max_symbol + 1) norm) {
  const uint32_t size = 1u << log;
  int32_t sum = 0;
  unsigned s;
  for (s = 0; s <= max_symbol; ++s) {
    uint32_t c = 0;
    if (count[s]) {
      c = (uint32_t)(((uint64_t)count[s] * size + total / 2) / total);
      if (c < 1) c = 1;
      if (c > size - 1) c = size - 1;
    }
    norm[s] = (int16_t)c;
    sum += (int32_t)c;
  }
  while (sum != (int32_t)size) {
    int best = -1;
    for (s = 0; s <= max_symbol; ++s) {
      if (!count[s]) continue;
      if (sum > (int32_t)size) {
        /* take from the symbol losing least: smallest count / (norm - 1) */
        if (norm[s] <= 1) continue;
        if (best < 0 || (uint64_t)count[s] * (uint64_t)(norm[best] - 1) <
                            (uint64_t)count[best] * (uint64_t)(norm[s] - 1))
          best = (int)s;
      } else {
        /* give to the symbol gaining most: largest count / norm */
        if (best < 0 || (uint64_t)count[s] * (uint64_t)norm[best] >
                            (uint64_t)count[best] * (uint64_t)norm[s])
          best = (int)s;
      }
    }
    if (best < 0) return 0;
    norm[best] = (int16_t)(norm[best] + (sum > (int32_t)size ? -1 : 1));
    sum += sum > (int32_t)size ? -1 : 1;
  }
  return 1;
}

/* One sequence stream's coding: mode 0 (predefined), 1 (RLE) or 2 (a table
 * described in the block). `ct` is the table to code with; for mode 2 the
 * description is written at dst and its size returned through *desc. */
static unsigned nz_choose_table(const uint32_t *__counted_by(max_symbol + 1) count,
                                unsigned max_symbol, size_t nseq,
                                const nz_fse_ctable *predefined,
                                const int16_t *__counted_by(pre_symbols) pre_norm,
                                unsigned pre_symbols, unsigned max_log,
                                nz_fse_ctable *ct,
                                uint8_t *__counted_by(cap) dst, size_t cap,
                                size_t *desc) {
  int16_t norm[64];
  unsigned s, present = 0, last = 0, log;
  uint64_t pre, custom;
  size_t header;
  *desc = 0;
  for (s = 0; s <= max_symbol; ++s) {
    if (count[s]) {
      present++;
      last = s;
    }
  }
  if (present == 1 && nseq > 2 && cap >= 1) { /* one symbol: RLE */
    dst[0] = (uint8_t)last;
    *desc = 1;
    for (s = 0; s < 64; ++s) {
      ct->symbol_tt[s].delta_nb_bits = 0;
      ct->symbol_tt[s].delta_find_state = -1;
    }
    ct->state_table[0] = 1;
    ct->table_log = 0;
    return 1;
  }
  pre = nz_fse_cost_q8(count, last, pre_norm, pre_symbols,
                       predefined->table_log);
  if (present < 2 || nseq < 16) return 0;
  log = nz_fse_table_log(nseq, last, max_log);
  if (!nz_normalize_counts(count, last, (uint32_t)nseq, log, norm)) return 0;
  custom = nz_fse_cost_q8(count, last, norm, last + 1, log);
  header = nz_write_ncount(dst, cap, norm, 64, log);
  if (!header) return 0;
  if (pre != UINT64_MAX && (custom >> 8) + 8 * header + 8 >= (pre >> 8))
    return 0;
  if (nz_fse_build_ctable(ct, log, norm, last) != NZ_OK) return 0;
  *desc = header;
  return 2;
}

/* ---- block encoder ---- */

static unsigned nz_ll_code(uint32_t ll) {
  static const uint8_t code[64] = {
      0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
      16, 16, 17, 17, 18, 18, 19, 19, 20, 20, 20, 20, 21, 21, 21, 21,
      22, 22, 22, 22, 22, 22, 22, 22, 23, 23, 23, 23, 23, 23, 23, 23,
      24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24};
  return ll < 64 ? code[ll] : nz_highbit32(ll) + 19;
}

/* Of the match length less 3, the minimum. */
static unsigned nz_ml_code(uint32_t ml) {
  static const uint8_t code[128] = {
      0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
      16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
      32, 32, 33, 33, 34, 34, 35, 35, 36, 36, 36, 36, 37, 37, 37, 37,
      38, 38, 38, 38, 38, 38, 38, 38, 39, 39, 39, 39, 39, 39, 39, 39,
      40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40,
      41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41,
      42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42,
      42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42};
  const uint32_t base = ml - 3;
  return base < 128 ? code[base] : nz_highbit32(base) + 36;
}

/* Emit a raw/RLE literals section header; returns bytes written or 0. */
static size_t nz_write_lit_header(uint8_t *__counted_by(cap) dst, size_t cap,
                                  unsigned type,
                                 size_t size) {
  if (size < 32) {
    if (cap < 1) return 0;
    dst[0] = (uint8_t)(type | ((unsigned)size << 3));
    return 1;
  }
  if (size < 4096) {
    if (cap < 2) return 0;
    dst[0] = (uint8_t)(type | (1u << 2) | (((unsigned)size & 15u) << 4));
    dst[1] = (uint8_t)(size >> 4);
    return 2;
  }
  if (size < (1u << 20)) {
    if (cap < 3) return 0;
    dst[0] = (uint8_t)(type | (3u << 2) | (((unsigned)size & 15u) << 4));
    dst[1] = (uint8_t)(size >> 4);
    dst[2] = (uint8_t)(size >> 12);
    return 3;
  }
  return 0;
}

/* ---- Huffman literal encoder ---- */

typedef struct nz_huf_enc {
  uint32_t entry[256]; /* code | len << 16 */
  uint8_t len[256];
  unsigned last;     /* highest present symbol */
  unsigned max_bits;
} nz_huf_enc;

/* Huffman code lengths, at most 11 bits, of 2 <= k <= 256 weights below 2^16;
 * returns the longest. The leaves are radix sorted once and merged with the
 * internal nodes, which are born in order; ties go to the leaf, then to the
 * lower symbol. */
static unsigned nz_huf_lengths(const uint32_t *__counted_by(k) freq, unsigned k,
                               uint8_t *__counted_by(k) length) {
  uint16_t leaf[256], tmp[256], parent[511];
  uint32_t w[511];
  uint8_t depth[511];
  unsigned count[NZ_HUF_MAX_BITS + 1], high_count[256], low_count[256];
  unsigned i, g, next, at_leaf = 0, at_node = k, maxlen = 0, over = 0, sum1 = 0,
                       sum2 = 0;

  for (i = 0; i < 256; ++i) low_count[i] = high_count[i] = 0;
  for (i = 0; i < k; ++i) {
    w[i] = freq[i];
    low_count[freq[i] & 255u]++;
    high_count[freq[i] >> 8]++;
  }
  for (i = 0; i < 256; ++i) {
    const unsigned lo = low_count[i], hi = high_count[i];
    low_count[i] = sum1;
    high_count[i] = sum2;
    sum1 += lo;
    sum2 += hi;
  }
  for (i = 0; i < k; ++i) tmp[low_count[w[i] & 255u]++] = (uint16_t)i;
  for (i = 0; i < k; ++i) leaf[high_count[w[tmp[i]] >> 8]++] = tmp[i];
  for (next = k; next < 2 * k - 1; ++next) {
    uint32_t sum = 0;
    for (g = 0; g < 2; ++g) {
      unsigned n;
      if (at_leaf < k && (at_node >= next || w[leaf[at_leaf]] <= w[at_node]))
        n = leaf[at_leaf++];
      else
        n = at_node++;
      parent[n] = (uint16_t)next;
      sum += w[n];
    }
    w[next] = sum;
  }
  depth[2 * k - 2] = 0;
  for (i = 2 * k - 2; i-- > 0;) depth[i] = (uint8_t)(depth[parent[i]] + 1);

  /* Cut the tree off at 11 bits, then make the lengths a full code again: each
   * step moves a shorter leaf one level down, which frees room for two of the
   * ones that were cut. */
  for (i = 0; i <= NZ_HUF_MAX_BITS; ++i) count[i] = 0;
  for (i = 0; i < k; ++i) {
    unsigned d = depth[i];
    if (d > NZ_HUF_MAX_BITS) {
      d = NZ_HUF_MAX_BITS;
      over = 1;
    }
    count[d]++;
  }
  if (over) {
    uint32_t kraft = 0;
    for (i = 1; i <= NZ_HUF_MAX_BITS; ++i)
      kraft += (uint32_t)count[i] << (NZ_HUF_MAX_BITS - i);
    while (kraft > (1u << NZ_HUF_MAX_BITS)) {
      unsigned bits = NZ_HUF_MAX_BITS - 1;
      while (!count[bits]) bits--;
      count[bits]--;
      count[bits + 1] += 2;
      count[NZ_HUF_MAX_BITS]--;
      kraft--;
    }
  }
  /* the rarest symbols get the longest codes */
  at_leaf = 0;
  for (i = NZ_HUF_MAX_BITS; i >= 1; --i) {
    for (g = 0; g < count[i]; ++g) length[leaf[at_leaf++]] = (uint8_t)i;
    if (count[i] && i > maxlen) maxlen = i;
  }
  return maxlen;
}

/* Build code lengths and canonical codes from frequencies.
 * The code assignment matches the decoder's table construction. */
static int nz_huf_enc_build(nz_huf_enc *h,
                            const uint32_t *__counted_by(256) freq) {
  uint32_t w[256];
  uint8_t length[256];
  unsigned present[256];
  unsigned k = 0, s, i, maxlen;

  for (s = 0; s < 256; ++s) {
    h->len[s] = 0;
    h->entry[s] = 0;
    if (freq[s]) {
      w[k] = freq[s];
      present[k++] = s;
    }
  }
  if (k < 2) return 0;
  maxlen = nz_huf_lengths(w, k, length);
  for (i = 0; i < k; ++i) h->len[present[i]] = length[i];
  h->max_bits = maxlen;
  h->last = present[k - 1];
  {
    uint32_t cnt[13] = {0}, next_code[13], code = 0;
    for (s = 0; s < 256; ++s)
      if (h->len[s]) cnt[h->len[s]]++;
    for (i = maxlen; i >= 1; --i) {
      next_code[i] = code;
      code = (code + cnt[i]) >> 1;
    }
    for (s = 0; s < 256; ++s)
      if (h->len[s])
        h->entry[s] = next_code[h->len[s]]++ | ((uint32_t)h->len[s] << 16);
  }
  return 1;
}

static uint8_t nz_huf_weight(const nz_huf_enc *h, unsigned symbol) {
  return h->len[symbol] ? (uint8_t)(h->max_bits + 1 - h->len[symbol]) : 0;
}

/* Scale the counts of the weight values to a table of 64. No value gets more
 * than half of it, so that every state transition reads a bit: the decoder
 * finds the end of the stream by running out of them. */
static int nz_normalize_weights(
    const uint32_t *__counted_by(NZ_HUF_MAX_BITS + 1) count, uint32_t total,
    int16_t *__counted_by(NZ_HUF_MAX_BITS + 1) norm) {
  unsigned v, present = 0;
  int sum = 0;
  for (v = 0; v <= NZ_HUF_MAX_BITS; ++v) {
    uint32_t c = 0;
    if (count[v]) {
      c = (count[v] * 64u + total / 2u) / total;
      if (c < 1) c = 1;
      if (c > 32) c = 32;
      present++;
    }
    norm[v] = (int16_t)c;
    sum += (int)c;
  }
  if (present < 2) return 0;
  while (sum != 64) {
    int best = -1;
    for (v = 0; v <= NZ_HUF_MAX_BITS; ++v) {
      if (sum > 64 ? norm[v] <= 1 : (!count[v] || norm[v] >= 32)) continue;
      if (best < 0 || count[v] > count[best]) best = (int)v;
    }
    if (best < 0) return 0;
    norm[best] = (int16_t)(norm[best] + (sum > 64 ? -1 : 1));
    sum += sum > 64 ? -1 : 1;
  }
  return 1;
}

/* The normalised counts in zstd's table description format. */
static size_t nz_write_ncount(uint8_t *__counted_by(cap) dst, size_t cap,
                              const int16_t *__counted_by(norm_n) norm,
                              size_t norm_n, unsigned table_log) {
  nz_wbits w = {dst, cap, 0, 0, 0, 0};
  unsigned symbol = 0, nb_bits = table_log + 1;
  int remaining = (1 << table_log) + 1, threshold = 1 << table_log;
  int previous0 = 0;

  (void)norm_n; /* the span length is for the checker */
  nz_wbits_add(&w, table_log - 5, 4);
  while (remaining > 1) {
    int count, max;
    if (previous0) {
      unsigned run = 0;
      while (!norm[symbol + run]) run++;
      symbol += run;
      for (; run >= 3; run -= 3) nz_wbits_add(&w, 3, 2);
      nz_wbits_add(&w, run, 2);
    }
    count = norm[symbol++];
    max = 2 * threshold - 1 - remaining;
    remaining -= count;
    previous0 = count == 0;
    count++;
    if (count >= threshold) count += max;
    nz_wbits_add(&w, (uint64_t)count, nb_bits - (count < max ? 1u : 0u));
    while (remaining < threshold) {
      nb_bits--;
      threshold >>= 1;
    }
  }
  nz_wbits_flush(&w);
  if (w.bitpos > 0) { /* no end marker: pad with zeros */
    if (w.pos >= w.cap) return 0;
    w.dst[w.pos++] = (uint8_t)w.container;
  }
  return w.overflow ? 0 : w.pos;
}

/* The weights, FSE coded with two interleaved states; 0 when they cannot be. */
static size_t nz_huf_write_tree_fse(uint8_t *__counted_by(cap) dst, size_t cap,
                                    const nz_huf_enc *h) {
  const unsigned n = h->last; /* weights for symbols 0..n-1 */
  uint32_t count[NZ_HUF_MAX_BITS + 1];
  int16_t norm[NZ_HUF_MAX_BITS + 1];
  nz_fse_ctable ct;
  nz_fse_cstate s1, s2;
  unsigned i, k;
  size_t header, total;

  if (n < 3 || cap < 2) return 0;
  for (i = 0; i <= NZ_HUF_MAX_BITS; ++i) count[i] = 0;
  for (i = 0; i < n; ++i) count[nz_huf_weight(h, i)]++;
  if (!nz_normalize_weights(count, n, norm)) return 0;
  header = nz_write_ncount(dst + 1, cap - 1, norm, NZ_HUF_MAX_BITS + 1, 6);
  if (!header ||
      nz_fse_build_ctable(&ct, 6, norm, NZ_HUF_MAX_BITS) != NZ_OK)
    return 0;
  nz_wbits w = {dst + 1 + header, cap - 1 - header, 0, 0, 0, 0};
  /* backward, so that the first state the decoder uses holds weight 0 */
  k = n;
  if (n & 1u) {
    nz_fse_init_cstate2(&s1, &ct, nz_huf_weight(h, --k));
    nz_fse_init_cstate2(&s2, &ct, nz_huf_weight(h, --k));
    nz_fse_encode_symbol(&w, &s1, &ct, nz_huf_weight(h, --k));
  } else {
    nz_fse_init_cstate2(&s2, &ct, nz_huf_weight(h, --k));
    nz_fse_init_cstate2(&s1, &ct, nz_huf_weight(h, --k));
  }
  while (k > 0) {
    nz_fse_encode_symbol(&w, &s2, &ct, nz_huf_weight(h, --k));
    nz_fse_encode_symbol(&w, &s1, &ct, nz_huf_weight(h, --k));
  }
  nz_fse_flush_cstate(&w, &s2, &ct);
  nz_fse_flush_cstate(&w, &s1, &ct);
  if (nz_wbits_close(&w) != NZ_OK) return 0;
  total = header + w.pos;
  if (total > 127) return 0; /* the header byte holds the size */
  dst[0] = (uint8_t)total;
  return 1 + total;
}

/* The tree description, direct or FSE coded, whichever is smaller; returns
 * bytes written or 0. */
static size_t nz_huf_write_tree(uint8_t *__counted_by(cap) dst, size_t cap,
                                const nz_huf_enc *h) {
  const unsigned o_size = h->last; /* weights for symbols 0..o_size-1 */
  const size_t direct = o_size <= 128 ? 1 + (o_size + 1) / 2 : 0;
  const size_t fse = nz_huf_write_tree_fse(dst, cap, h);
  unsigned n;
  if (fse && (!direct || fse < direct)) return fse;
  if (!direct || cap < direct) return 0;
  dst[0] = (uint8_t)(127 + o_size);
  for (n = 0; n < o_size; n += 2) {
    const unsigned w0 = nz_huf_weight(h, n);
    const unsigned w1 = n + 1 < o_size ? nz_huf_weight(h, n + 1) : 0;
    dst[1 + n / 2] = (uint8_t)((w0 << 4) | w1);
  }
  return direct;
}

/* One Huffman bitstream of n literals. The decoder reads it backward, so the
 * last literal is written first. */
static size_t nz_huf_encode(uint8_t *__counted_by(cap) dst, size_t cap,
                            const uint8_t *__counted_by(n) lit, size_t n,
                            const nz_huf_enc *h) {
  nz_wbits w = {dst, cap, 0, 0, 0, 0};
  size_t k = n;
#define NZ_PUT(c)                                                         \
  do {                                                                    \
    const uint32_t e = h->entry[c];                                       \
    w.container |= (uint64_t)(e & 0xffffu) << w.bitpos;                   \
    w.bitpos += e >> 16;                                                  \
  } while (0)
  while (k % 5u) {
    --k;
    NZ_PUT(lit[k]);
  }
  nz_wbits_flush(&w);
  /* Five codes of at most 11 bits, and at most 7 bits left over. The room for
   * all of them is checked once. */
  if (w.cap - w.pos >= k * NZ_HUF_MAX_BITS / 8 + 16) {
    uint64_t bits = w.container;
    unsigned count = w.bitpos;
    size_t out = w.pos;
    while (k > 0) {
      unsigned i;
      k -= 5;
      for (i = 5; i-- > 0;) {
        const uint32_t e = h->entry[lit[k + i]];
        bits |= (uint64_t)(e & 0xffffu) << count;
        count += e >> 16;
      }
      nz_wr64(w.dst + out, bits);
      out += count >> 3;
      bits >>= count & ~7u;
      count &= 7u;
    }
    w.container = bits;
    w.bitpos = count;
    w.pos = out;
  } else {
    while (k > 0) {
      unsigned i;
      k -= 5;
      for (i = 5; i-- > 0;) NZ_PUT(lit[k + i]);
      nz_wbits_flush(&w);
    }
  }
#undef NZ_PUT
  if (nz_wbits_close(&w) != NZ_OK) return 0;
  return w.pos;
}

/* Single-stream literals header (3 bytes). */
static int nz_write_huf_header1(uint8_t *__counted_by(3) dst, size_t lit_size,
                                size_t lit_csize) {
  if (lit_size > 1023 || lit_csize > 1023) return 0;
  dst[0] = (uint8_t)(2u | (((unsigned)lit_size & 15u) << 4));
  dst[1] = (uint8_t)(((lit_size >> 4) & 0x3F) | ((lit_csize & 3u) << 6));
  dst[2] = (uint8_t)(lit_csize >> 2);
  return 1;
}

/* Four-stream literals header (5 bytes, size format 3). */
static int nz_write_huf_header4(uint8_t *__counted_by(5) dst, size_t lit_size,
                                size_t lit_csize) {
  if (lit_size >= (1u << 18) || lit_csize >= (1u << 18)) return 0;
  dst[0] = (uint8_t)(2u | (3u << 2) | (((unsigned)lit_size & 15u) << 4));
  dst[1] = (uint8_t)(lit_size >> 4);
  dst[2] = (uint8_t)(((lit_size >> 12) & 0x3F) | ((lit_csize & 3u) << 6));
  dst[3] = (uint8_t)(lit_csize >> 2);
  dst[4] = (uint8_t)(lit_csize >> 10);
  return 1;
}

static unsigned nz_lowest_byte(uint64_t x) { /* x != 0 */
#if defined(__GNUC__) || defined(__clang__)
  return (unsigned)__builtin_ctzll(x) >> 3;
#else
  unsigned i = 0;
  while (!(x & 0xffu)) {
    x >>= 8;
    i++;
  }
  return i;
#endif
}

/* How far src[p ..] and src[q ..], q < p, agree, looking no further than
 * end. */
static size_t nz_count(const uint8_t *__counted_by(src_n) src, size_t src_n,
                       size_t p, size_t q, size_t end) {
  const size_t start = p;
  (void)src_n; /* the span length is for the checker */
  while (end - p >= 8) {
    const uint64_t x = nz_rd64(src + p) ^ nz_rd64(src + q);
    if (x) return (p - start) + nz_lowest_byte(x);
    p += 8;
    q += 8;
  }
  while (p < end && src[p] == src[q]) {
    p++;
    q++;
  }
  return p - start;
}

/* Hash of the seven bytes at p. Matches are still accepted from four bytes on:
 * the longer key only picks better candidates. */
/* The hash of the 4 bytes at p. */
static uint32_t nz_hash(const uint8_t *__counted_by(4) p, unsigned log) {
  return (uint32_t)(((uint64_t)nz_rd32(p) * 58295818150454627ull) >>
                    (64 - log));
}

/* Record position p (8 bytes readable) under its hash, chaining it to the
 * position there before. */
static inline void nz_insert(nanozstd_cctx *ctx,
                             const uint8_t *__counted_by(4) at, size_t p,
                             unsigned log) {
  const uint32_t h = nz_hash(at, log);
  const uint32_t prev = ctx->hash[h];
  const size_t d = prev ? (size_t)((uint32_t)p + 1 - prev) : 0;
  ctx->chain[p & (NZ_ENC_CHAIN_SIZE - 1)] =
      (uint16_t)(d < NZ_ENC_CHAIN_SIZE ? d : 0);
  ctx->hash[h] = (uint32_t)p + 1;
}

/* The longest match (at least 4 bytes) for position pos among the positions
 * chained under its hash; 0 if none. Inserts pos. */
static size_t nz_find(nanozstd_cctx *ctx, const uint8_t *__counted_by(src_n) src,
                      size_t src_n, size_t pos, size_t end, unsigned log,
                      size_t *offset_out) {
  const uint32_t h = nz_hash(src + pos, log);
  uint32_t cand = ctx->hash[h];
  size_t best = 0, best_off = 0;
  unsigned depth = ctx->depth;
  const uint32_t first = nz_rd32(src + pos);
  nz_insert(ctx, src + pos, pos, log);
  while (cand && depth--) {
    /* uint32 positions wrap on huge inputs; the checks keep that harmless */
    const size_t c = cand - 1;
    const size_t offset = (uint32_t)((uint32_t)pos - (uint32_t)c);
    uint16_t back;
    if (offset == 0 || offset > pos || offset > NZ_ENC_WINDOW) break;
    if (nz_rd32(src + pos - offset) == first &&
        (best == 0 || src[pos + best] == src[pos + best - offset])) {
      const size_t len =
          4 + nz_count(src, src_n, pos + 4, pos + 4 - offset, end);
      if (len > best) {
        best = len;
        best_off = offset;
        if (pos + len >= end) break;
      }
    }
    if (offset >= NZ_ENC_CHAIN_SIZE) break; /* its link may be reused */
    back = ctx->chain[c & (NZ_ENC_CHAIN_SIZE - 1)];
    if (!back || back > c) break;
    cand = (uint32_t)(c - back) + 1;
  }
  *offset_out = best_off;
  return best;
}

/* Append the len literals at src[from ..] to ctx->lits[at ..]. Eight bytes at
 * a time, so up to seven bytes past them are read; `end` bounds that (and the
 * literal buffer has 16 bytes to spare). */
static void nz_push_literals(nanozstd_cctx *ctx, size_t at,
                             const uint8_t *__counted_by(src_n) src,
                             size_t src_n, size_t from, size_t len,
                             size_t end) {
  uint8_t *const out = ctx->lits + at;
  (void)src_n; /* the span length is for the checker */
  if (end - from >= len + 8) {
    size_t i;
    for (i = 0; i < len; i += 8) nz_wr64(out + i, nz_rd64(src + from + i));
  } else {
    nz_copy(out, src + from, len);
  }
}

/* Find the matches of block [start, start + n) of src, collecting sequences and
 * literals. Matches may reach into earlier blocks, within the window. */
static size_t nz_parse_block(nanozstd_cctx *ctx,
                             const uint8_t *__counted_by(src_n) src,
                             size_t src_n, size_t start, size_t n,
                             size_t *lit_total) {
  const size_t end = start + n;
  const unsigned log = ctx->hash_log;
  uint32_t rep0 = ctx->rep[0], rep1 = ctx->rep[1], rep2 = ctx->rep[2];
  size_t pos = start, anchor = start, nseq = 0, lits = 0;
  size_t ins = start; /* positions below this are in the hash chains */
  const size_t last = n >= 9 ? start + n - 9 : 0; /* 8 bytes readable at +1 */

  while (n >= 9 && pos <= last && nseq < NZ_ENC_MAX_SEQS) {
    size_t at = pos, len, offset;
    uint32_t value;

    if (rep0 <= pos + 1 && nz_rd32(src + pos + 1) == nz_rd32(src + pos + 1 - rep0)) {
      /* the previous offset, one byte on: it has a literal before it */
      nz_insert(ctx, src + pos, pos, log);
      ins = pos + 1;
      at = pos + 1;
      len = 4 + nz_count(src, src_n, at + 4, at + 4 - rep0, end);
      value = 1;
    } else {
      size_t off2 = 0, len2;
      len = nz_find(ctx, src, src_n, pos, end, log, &offset);
      ins = pos + 1;
      if (!len) {
        pos += 1 + ((pos - anchor) >> 6); /* skip through what never matches */
        continue;
      }
      /* one step lazy: take a literal if the next position matches better */
      if (ctx->lazy && pos + 1 <= last && len < 64) {
        len2 = nz_find(ctx, src, src_n, pos + 1, end, log, &off2);
        ins = pos + 2;
        if (len2 &&
            4 * len2 - nz_highbit32((uint32_t)off2 + 1) >
                4 * len - nz_highbit32((uint32_t)offset + 1) + 4) {
          at = pos + 1;
          len = len2;
          offset = off2;
        }
      }
      while (at > anchor && at > offset && src[at - 1] == src[at - 1 - offset]) {
        at--;
        len++;
      }
      value = (uint32_t)offset + 3; /* the decoder's offsets move along */
      rep2 = rep1;
      rep1 = rep0;
      rep0 = (uint32_t)offset;
    }

    nz_push_literals(ctx, lits, src, src_n, anchor, at - anchor, end);
    lits += at - anchor;
    ctx->seqs[nseq].litlen = (uint16_t)(at - anchor);
    ctx->seqs[nseq].matchlen = (uint16_t)len;
    ctx->seqs[nseq].offset_value = value;
    nseq++;
    pos = at + len;
    anchor = pos;

    if (pos <= last) {
      /* the positions the match covers; of a long one, its two ends */
      size_t q = at + 1 > ins ? at + 1 : ins;
      for (; q < pos; ++q) {
        if (q == at + 17 && pos - q > 16) q = pos - 16;
        nz_insert(ctx, src + q, q, log);
      }
      /* With no literals, repeat code 1 names the second offset. */
      while (pos <= last && nseq < NZ_ENC_MAX_SEQS && rep1 <= pos &&
             nz_rd32(src + pos) == nz_rd32(src + pos - rep1)) {
        const uint32_t swap = rep1;
        len = 4 + nz_count(src, src_n, pos + 4, pos + 4 - rep1, end);
        rep1 = rep0;
        rep0 = swap;
        nz_insert(ctx, src + pos, pos, log);
        ctx->seqs[nseq].litlen = 0;
        ctx->seqs[nseq].matchlen = (uint16_t)len;
        ctx->seqs[nseq].offset_value = 1;
        nseq++;
        pos += len;
        anchor = pos;
      }
    }
  }
  nz_push_literals(ctx, lits, src, src_n, anchor, start + n - anchor, end);
  lits += start + n - anchor;
  ctx->rep[0] = rep0;
  ctx->rep[1] = rep1;
  ctx->rep[2] = rep2;
  *lit_total = lits;
  return nseq;
}

/* A Huffman literals section, or 0 when it would not beat raw literals. */
static size_t nz_huf_section(uint8_t *__counted_by(cap) dst, size_t cap,
                             const uint8_t *__counted_by(n) lit, size_t n,
                             const uint32_t *__counted_by(256) freq) {
  const size_t raw = n + (n < 32 ? 1u : n < 4096 ? 2u : 3u);
  const int single = n <= 1023;
  const size_t hdr = single ? 3u : 5u;
  nz_huf_enc h;
  size_t tree, op, bits = 0;
  unsigned s;

  if (n < 32 || cap < hdr + 1 || !nz_huf_enc_build(&h, freq)) return 0;
  for (s = 0; s < 256; ++s) bits += (size_t)freq[s] * h.len[s];
  if (hdr + bits / 8 >= raw) return 0; /* not worth writing the streams */
  tree = nz_huf_write_tree(dst + hdr, cap - hdr, &h);
  if (!tree) return 0;
  op = hdr + tree;
  if (single) {
    const size_t cs = nz_huf_encode(dst + op, cap - op, lit, n, &h);
    if (!cs || !nz_write_huf_header1(dst, n, tree + cs)) return 0;
    op += cs;
  } else {
    const size_t seg = (n + 3) / 4;
    const size_t jump = op;
    unsigned j;
    if (cap - op < 6) return 0;
    op += 6;
    for (j = 0; j < 4; ++j) {
      const size_t from = j * seg;
      const size_t to = j == 3 ? n : from + seg;
      const size_t size =
          nz_huf_encode(dst + op, cap - op, lit + from, to - from, &h);
      if (!size || size > 0xffffu) return 0;
      if (j < 3) {
        dst[jump + 2 * j] = (uint8_t)size;
        dst[jump + 2 * j + 1] = (uint8_t)(size >> 8);
      }
      op += size;
    }
    if (!nz_write_huf_header4(dst, n, op - hdr)) return 0;
  }
  return op < raw ? op : 0;
}

static size_t nz_compress_block(nanozstd_cctx *ctx,
                                const uint8_t *__counted_by(src_n) src,
                                size_t src_n, size_t start, size_t n,
                                uint8_t *__counted_by(cap) dst, size_t cap) {
  const nz_seq *seqs = ctx->seqs;
  const uint8_t *lit = ctx->lits;
  nz_fse_ctable ct_ll, ct_of, ct_ml; /* the tables the sequences use */
  const nz_fse_ctable *const tll = &ct_ll, *const tof = &ct_of,
                      *const tml = &ct_ml;
  size_t lit_total, nseq, k;
  uint8_t *op = dst;
  uint8_t *const limit = dst + cap;

  nseq = nz_parse_block(ctx, src, src_n, start, n, &lit_total);
  if (lit_total + nseq > cap) {
    /* raw block payload is chosen by the caller */
    return 0;
  }

  {
    uint32_t freq[4][256];
    size_t section = 0;
    for (k = 0; k < 256; ++k)
      freq[0][k] = freq[1][k] = freq[2][k] = freq[3][k] = 0;
    for (k = 0; k + 4 <= lit_total; k += 4) {
      freq[0][lit[k]]++;
      freq[1][lit[k + 1]]++;
      freq[2][lit[k + 2]]++;
      freq[3][lit[k + 3]]++;
    }
    for (; k < lit_total; ++k) freq[0][lit[k]]++;
    for (k = 0; k < 256; ++k)
      freq[0][k] += freq[1][k] + freq[2][k] + freq[3][k];

    if (lit_total > 0 && freq[0][lit[0]] == lit_total) {
      section = nz_write_lit_header(op, (size_t)(limit - op), 1, lit_total);
      if (section == 0 || section >= (size_t)(limit - op)) return 0;
      op[section++] = lit[0];
    } else {
      section = nz_huf_section(op, (size_t)(limit - op), lit, lit_total,
                               freq[0]);
      if (section == 0) {
        const size_t h =
            nz_write_lit_header(op, (size_t)(limit - op), 0, lit_total);
        if (h == 0 || (size_t)(limit - op) - h < lit_total) return 0;
        nz_copy(op + h, lit, lit_total);
        section = h + lit_total;
      }
    }
    op += section;
  }

  /* sequence count */
  if (limit - op < 4) return 0;
  if (nseq == 0) { /* literals only: the count byte ends the block */
    *op++ = 0;
    return (size_t)(op - dst);
  }
  if (nseq < 128) {
    *op++ = (uint8_t)nseq;
  } else {
    *op++ = (uint8_t)(128 + (nseq >> 8));
    *op++ = (uint8_t)(nseq & 0xFF);
  }

  {
    /* Each stream's table: predefined, RLE or described here, whichever
     * costs least (descriptions follow the mode byte in LL, OF, ML order). */
    uint32_t cll[36], cof[32], cml[53];
    size_t d;
    unsigned mll, mof, mml;
    uint8_t *const modes = op++;
    for (k = 0; k < 36; ++k) cll[k] = 0;
    for (k = 0; k < 32; ++k) cof[k] = 0;
    for (k = 0; k < 53; ++k) cml[k] = 0;
    for (k = 0; k < nseq; ++k) {
      cll[nz_ll_code(seqs[k].litlen)]++;
      cof[nz_highbit32(seqs[k].offset_value)]++;
      cml[nz_ml_code(seqs[k].matchlen)]++;
    }
    mll = nz_choose_table(cll, 35, nseq, &nz_ll_ctable, nz_e_ll_norm, 36, 9,
                          &ct_ll, op, (size_t)(limit - op), &d);
    op += d;
    mof = nz_choose_table(cof, 31, nseq, &nz_of_ctable, nz_e_of_norm, 29, 8,
                          &ct_of, op, (size_t)(limit - op), &d);
    op += d;
    mml = nz_choose_table(cml, 52, nseq, &nz_ml_ctable, nz_e_ml_norm, 53, 9,
                          &ct_ml, op, (size_t)(limit - op), &d);
    op += d;
    *modes = (uint8_t)((mll << 6) | (mof << 4) | (mml << 2));
    if (limit - op < 1) return 0;
    /* code with the local tables, holding the predefined ones where chosen */
    if (!mll) nz_ctable_copy(&ct_ll, &nz_ll_ctable);
    if (!mof) nz_ctable_copy(&ct_of, &nz_of_ctable);
    if (!mml) nz_ctable_copy(&ct_ml, &nz_ml_ctable);
  }

  {
    nz_fse_cstate st_ll, st_of, st_ml;
    nz_wbits w = {op, (size_t)(limit - op), 0, 0, 0, 0};
    /* The last sequence sets the states; each one before it moves them. In the
     * container: at most 7 bits left over and 26 of states; then 7 and 28 of
     * lengths; then 7 and 17 of offset. */
    k = nseq - 1;
    nz_fse_init_cstate2(&st_ml, tml, nz_ml_code(seqs[k].matchlen));
    nz_fse_init_cstate2(&st_of, tof, nz_highbit32(seqs[k].offset_value));
    nz_fse_init_cstate2(&st_ll, tll, nz_ll_code(seqs[k].litlen));
    for (;;) {
      const uint32_t ll = seqs[k].litlen;
      const uint32_t ml = seqs[k].matchlen;
      const uint32_t ov = seqs[k].offset_value;
      const unsigned lc = nz_ll_code(ll), mc = nz_ml_code(ml);
      const unsigned oc = nz_highbit32(ov);
      if (k != nseq - 1) {
        nz_fse_put_symbol(&w, &st_of, tof, oc);
        nz_fse_put_symbol(&w, &st_ml, tml, mc);
        nz_fse_put_symbol(&w, &st_ll, tll, lc);
        nz_wbits_flush(&w);
      }
      nz_wbits_put(&w, ll - nz_e_ll_base[lc], nz_e_ll_bits[lc]);
      nz_wbits_put(&w, ml - nz_e_ml_base[mc], nz_e_ml_bits[mc]);
      nz_wbits_flush(&w);
      nz_wbits_put(&w, ov - (1u << oc), oc);
      nz_wbits_flush(&w);
      if (k == 0) break;
      --k;
    }
    nz_fse_flush_cstate(&w, &st_ml, tml);
    nz_fse_flush_cstate(&w, &st_of, tof);
    nz_fse_flush_cstate(&w, &st_ll, tll);
    if (nz_wbits_close(&w) != NZ_OK) return 0;
    op += w.pos;
  }
  return (size_t)(op - dst);
}

static size_t nz_compress_into(nanozstd_cctx *ctx,
                               uint8_t *__counted_by(cap) dst, size_t cap,
                               const uint8_t *__counted_by(n) src, size_t n,
                               int level) {
  size_t op = 0;
  size_t pos = 0;
  if (cap < 14) return NANOZSTD_ERROR_DST_TOO_SMALL;
  nz_wr32(dst, NZ_MAGIC);
  /* Single segment: no window descriptor (the window is the whole content,
   * whose size follows in the smallest field that holds it). Matches still
   * reach back at most NZ_ENC_WINDOW. */
  if (n < 256) {
    dst[4] = 0x20;
    dst[5] = (uint8_t)n;
    op = 6;
  } else if (n < 65536u + 256u) {
    dst[4] = (uint8_t)(0x20 | (1u << 6));
    dst[5] = (uint8_t)(n - 256u);
    dst[6] = (uint8_t)((n - 256u) >> 8);
    op = 7;
  } else if (n < 0x100000000ull) {
    dst[4] = (uint8_t)(0x20 | (2u << 6));
    nz_wr32(dst + 5, (uint32_t)n);
    op = 9;
  } else {
    dst[4] = (uint8_t)(0x20 | (3u << 6));
    nz_wr64(dst + 5, (uint64_t)n);
    op = 13;
  }
  /* Level 6 and up search a chain of four positions per hash, one step
   * lazily; below that, the newest position only. */
  ctx->depth = level >= 6 ? 4u : 1u;
  ctx->lazy = level >= 6 ? 1u : 0u;
  ctx->hash_log = 8; /* no larger a table than the input can fill */
  while (ctx->hash_log < NZ_ENC_HASH_LOG && ((size_t)1 << ctx->hash_log) < n)
    ctx->hash_log++;
  {
    size_t k;
    for (k = 0; k < ((size_t)1 << ctx->hash_log); ++k) ctx->hash[k] = 0;
  }
  ctx->rep[0] = 1;
  ctx->rep[1] = 4;
  ctx->rep[2] = 8;
  while (pos < n || pos == 0) {
    size_t bsize = n - pos;
    uint32_t rep[3];
    size_t content;

    int last;
    if (bsize > NZ_ENC_BLOCK_SIZE) bsize = NZ_ENC_BLOCK_SIZE;
    last = (pos + bsize == n);
    if (cap - op < 3 + bsize) return NANOZSTD_ERROR_DST_TOO_SMALL;
    rep[0] = ctx->rep[0];
    rep[1] = ctx->rep[1];
    rep[2] = ctx->rep[2];
    content = nz_compress_block(ctx, src, n, pos, bsize, dst + op + 3, bsize);
    if (content > 0 && content < bsize) {
      dst[op] = (uint8_t)((last ? 1u : 0u) | (2u << 1) | (content << 3));
      dst[op + 1] = (uint8_t)((content >> 5) & 0xFF);
      dst[op + 2] = (uint8_t)((content >> 13) & 0xFF);
      op += 3 + content;
    } else {
      /* the decoder sees no sequences: its offsets do not move */
      ctx->rep[0] = rep[0];
      ctx->rep[1] = rep[1];
      ctx->rep[2] = rep[2];
      int rle = bsize > 1;
      size_t k;
      for (k = 1; k < bsize; ++k) {
        if (src[pos + k] != src[pos]) {
          rle = 0;
          break;
        }
      }
      if (rle) {
        dst[op] = (uint8_t)((last ? 1u : 0u) | (1u << 1) | (bsize << 3));
        dst[op + 1] = (uint8_t)((bsize >> 5) & 0xFF);
        dst[op + 2] = (uint8_t)((bsize >> 13) & 0xFF);
        dst[op + 3] = src[pos];
        op += 4;
      } else {
        dst[op] = (uint8_t)((last ? 1u : 0u) | (0u << 1) | (bsize << 3));
        dst[op + 1] = (uint8_t)((bsize >> 5) & 0xFF);
        dst[op + 2] = (uint8_t)((bsize >> 13) & 0xFF);
        nz_copy(dst + op + 3, src + pos, bsize);
        op += 3 + bsize;
      }
    }
    pos += bsize;
    if (last) break;
    if (cap - op < 3) return NANOZSTD_ERROR_DST_TOO_SMALL;
  }
  return op;
}

size_t nanozstd_compress_bound(size_t src_size) {
  size_t blocks = (src_size + NZ_ENC_BLOCK_SIZE - 1) / NZ_ENC_BLOCK_SIZE;
  if (blocks == 0) blocks = 1;
  return src_size + 3 * blocks + 16;
}

size_t nanozstd_compress(void *NZ_NULLABLE __sized_by(dst_capacity) dst,
                         size_t dst_capacity,
                         const void *NZ_NULLABLE __sized_by(src_size) src,
                         size_t src_size, int level) {
  nanozstd_cctx ctx;
  if ((!dst && dst_capacity) || (!src && src_size))
    return NANOZSTD_ERROR_INVALID_ARGUMENT;
  return nz_compress_into(&ctx, nz_dbytes(dst, dst_capacity), dst_capacity,
                          nz_dbytes_c(src, src_size), src_size, level);
}

size_t nz_compress_span(uint8_t *__counted_by(cap) dst, size_t cap,
                        const uint8_t *__counted_by(n) src, size_t n,
                        int level) {
  nanozstd_cctx ctx;
  return nz_compress_into(&ctx, dst, cap, src, n, level);
}

size_t nanozstd_estimate_cctx_size(int level) {
  (void)level;
  return sizeof(nanozstd_cctx);
}

/* The workspace becomes the context: a cast the checker cannot follow. */
__unsafe nanozstd_cctx *NZ_NULLABLE nanozstd_init_static_cctx(
    void *NZ_NULLABLE workspace, size_t workspace_size) {
  uintptr_t base, aligned;
  size_t pad;
  if (!workspace) return NULL;
  base = (uintptr_t)workspace;
  aligned = (base + 7u) & ~(uintptr_t)7u;
  pad = (size_t)(aligned - base);
  if (workspace_size < pad || workspace_size - pad < sizeof(nanozstd_cctx))
    return NULL;
  return __unsafe_forge_single(nanozstd_cctx *, aligned);
}

size_t nanozstd_compress_cctx(nanozstd_cctx *NZ_NULLABLE cctx,
                              void *NZ_NULLABLE __sized_by(dst_capacity) dst,
                              size_t dst_capacity,
                              const void *NZ_NULLABLE __sized_by(src_size) src,
                              size_t src_size, int level) {
  if (!cctx || (!dst && dst_capacity) || (!src && src_size))
    return NANOZSTD_ERROR_INVALID_ARGUMENT;
  return nz_compress_into(cctx, nz_dbytes(dst, dst_capacity), dst_capacity,
                          nz_dbytes_c(src, src_size), src_size, level);
}
