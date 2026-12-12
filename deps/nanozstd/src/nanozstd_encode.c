/*
 * nanozstd - Zstandard frame encoder.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * A greedy LZ77 parser inside each block, predefined FSE tables for the
 * sequences and raw/RLE literals.  The output is a standard zstd frame that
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

static const int16_t nz_e_ll_default[36] = {
    4,  3,  2,  2,  2,  2,  2,  2,  2,  2,  2,  2,  2,  1,  1,  1,  2,  2,
    2,  2,  2,  2,  2,  2,  2,  3,  2,  1,  1,  1,  1,  1,  -1, -1, -1, -1};
static const int16_t nz_e_ml_default[53] = {
    1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    -1, -1, -1, -1, -1, -1, -1};
static const int16_t nz_e_of_default[29] = {
    1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1};

/* ---- FSE encoder ---- */

typedef struct nz_fse_ct {
  uint32_t delta_nb_bits;
  int32_t delta_find_state;
} nz_fse_ct;

typedef struct nz_fse_ctable {
  uint16_t state_table[1u << NZ_MAX_FSE_LOG];
  nz_fse_ct symbol_tt[64];
  unsigned table_log;
} nz_fse_ctable;

typedef struct nz_fse_cstate {
  const nz_fse_ctable *ct;
  uint32_t value;
} nz_fse_cstate;

static int nz_fse_build_ctable(nz_fse_ctable *ct, unsigned table_log,
                               const int16_t *norm, unsigned max_symbol) {
  uint8_t symbols[1u << NZ_MAX_FSE_LOG];
  uint16_t cumul[65];
  uint32_t total = 0;
  unsigned table_size, high, pos, step, mask, s, u;

  if (table_log > NZ_MAX_FSE_LOG || table_log < 1) return NZ_ERR_CORRUPT;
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

static void nz_fse_init_cstate(nz_fse_cstate *st, const nz_fse_ctable *ct) {
  st->ct = ct;
  st->value = 1u << ct->table_log;
}

static void nz_fse_init_cstate2(nz_fse_cstate *st, const nz_fse_ctable *ct,
                                unsigned symbol) {
  const nz_fse_ct *tt = &ct->symbol_tt[symbol];
  uint32_t nb;
  nz_fse_init_cstate(st, ct);
  nb = (tt->delta_nb_bits + (1u << 15)) >> 16;
  st->value = (nb << 16) - tt->delta_nb_bits;
  st->value = ct->state_table[(st->value >> nb) + (uint32_t)tt->delta_find_state];
}

/* ---- forward bit writer ---- */

typedef struct nz_wbits {
  uint8_t *ptr;
  uint8_t *end;
  uint64_t container;
  unsigned bitpos;
  int overflow;
} nz_wbits;

static void nz_wbits_init(nz_wbits *w, uint8_t *dst, size_t cap) {
  w->ptr = dst;
  w->end = dst + cap;
  w->container = 0;
  w->bitpos = 0;
  w->overflow = 0;
}

static void nz_wbits_add(nz_wbits *w, uint64_t value, unsigned n) {
  if (n == 0) return;
  w->container |= (value & ((n >= 64) ? ~(uint64_t)0 : (((uint64_t)1 << n) - 1)))
                  << w->bitpos;
  w->bitpos += n;
  while (w->bitpos >= 8) {
    if (w->ptr < w->end)
      *w->ptr++ = (uint8_t)w->container;
    else
      w->overflow = 1;
    w->container >>= 8;
    w->bitpos -= 8;
  }
}

static void nz_fse_encode_symbol(nz_wbits *w, nz_fse_cstate *st,
                                 unsigned symbol) {
  const nz_fse_ct *tt = &st->ct->symbol_tt[symbol];
  uint32_t nb = (st->value + tt->delta_nb_bits) >> 16;
  nz_wbits_add(w, st->value, nb);
  st->value = st->ct->state_table[(st->value >> nb) +
                                 (uint32_t)tt->delta_find_state];
}

static void nz_fse_flush_cstate(nz_wbits *w, const nz_fse_cstate *st) {
  nz_wbits_add(w, st->value, st->ct->table_log);
}

/* Close the stream: append the 1-bit end marker and pad to a byte. */
static int nz_wbits_close(nz_wbits *w) {
  nz_wbits_add(w, 1, 1);
  if (w->bitpos > 0) {
    if (w->ptr < w->end)
      *w->ptr++ = (uint8_t)w->container;
    else
      w->overflow = 1;
    w->container = 0;
    w->bitpos = 0;
  }
  return w->overflow ? NZ_ERR_DST_TOO_SMALL : NZ_OK;
}

/* ---- block encoder ---- */

static unsigned nz_ll_code(uint32_t ll) {
  unsigned c = 0;
  while (c + 1 < NZ_MAX_LL_SYMBOLS && nz_e_ll_base[c + 1] <= ll) c++;
  return c;
}

static unsigned nz_ml_code(uint32_t ml) {
  unsigned c = 0;
  while (c + 1 < NZ_MAX_ML_SYMBOLS && nz_e_ml_base[c + 1] <= ml) c++;
  return c;
}

/* Emit a raw/RLE literals section header; returns bytes written or 0. */
static size_t nz_write_lit_header(uint8_t *dst, size_t cap, unsigned type,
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

static size_t nz_compress_block(nanozstd_cctx *ctx, const uint8_t *src,
                                size_t n, uint8_t *dst, size_t cap) {
  nz_seq *seqs = ctx->seqs;
  size_t nseq = 0, pos = 0, lit_start = 0, lit_total, i;
  size_t match_bytes = 0;
  uint8_t *op;
  uint8_t *limit;

  for (i = 0; i < NZ_ENC_HASH_SIZE; ++i) ctx->hash[i] = 0;
  while (pos + 4 <= n) {
    uint32_t v = nz_rd32(src + pos);
    uint32_t h = (v * 2654435761u) >> (32 - NZ_ENC_HASH_LOG);
    uint32_t cand = ctx->hash[h];
    ctx->hash[h] = (uint32_t)(pos + 1);
    if (cand != 0) {
      size_t c = (size_t)cand - 1;
      size_t offset = pos - c;
      size_t maxlen = n - pos;
      size_t len = 0;
      if (maxlen > 131074) maxlen = 131074;
      while (len < maxlen && src[c + len] == src[pos + len]) len++;
      if (len >= 4 && nseq < NZ_ENC_MAX_SEQS) {
        seqs[nseq].litlen = (uint32_t)(pos - lit_start);
        seqs[nseq].matchlen = (uint32_t)len;
        seqs[nseq].offset_value = (uint32_t)(offset + 3);
        nseq++;
        match_bytes += len;
        {
          size_t k;
          for (k = pos + 1; k < pos + len; ++k) {
            if (k + 4 <= n) {
              uint32_t v2 = nz_rd32(src + k);
              ctx->hash[(v2 * 2654435761u) >> (32 - NZ_ENC_HASH_LOG)] =
                  (uint32_t)(k + 1);
            }
          }
        }
        pos += len;
        lit_start = pos;
        continue;
      }
    }
    pos++;
  }
  lit_total = n - match_bytes;

  if (nseq == 0 || lit_total + nseq > cap) {
    /* raw block payload is chosen by the caller */
    return 0;
  }

  op = dst;
  limit = dst + cap;
  {
    uint8_t first = 0;
    int have_first = 0, same = 1;
    size_t p = 0, k;
    for (k = 0; k < nseq; ++k) {
      size_t l = seqs[k].litlen;
      size_t j;
      for (j = 0; j < l; ++j) {
        uint8_t b = src[p + j];
        if (!have_first) {
          first = b;
          have_first = 1;
        } else if (b != first) {
          same = 0;
        }
      }
      p += l + seqs[k].matchlen;
    }
    for (k = lit_start; k < n; ++k) {
      uint8_t b = src[k];
      if (!have_first) {
        first = b;
        have_first = 1;
      } else if (b != first) {
        same = 0;
      }
    }
    if (lit_total > 0 && same) {
      size_t h = nz_write_lit_header(op, cap, 1, lit_total);
      if (h == 0) return 0;
      op += h;
      if (op >= limit) return 0;
      *op++ = first;
    } else {
      size_t h = nz_write_lit_header(op, cap, 0, lit_total);
      if (h == 0) return 0;
      op += h;
      if ((size_t)(limit - op) < lit_total) return 0;
      p = 0;
      for (k = 0; k < nseq; ++k) {
        nz_copy(op, src + p, seqs[k].litlen);
        op += seqs[k].litlen;
        p += seqs[k].litlen + seqs[k].matchlen;
      }
      nz_copy(op, src + lit_start, n - lit_start);
      op += n - lit_start;
    }
  }

  /* sequence count */
  if (nseq < 128) {
    if (op >= limit) return 0;
    *op++ = (uint8_t)nseq;
  } else if (nseq < 0x7F00) {
    if (limit - op < 2) return 0;
    *op++ = (uint8_t)(128 + (nseq >> 8));
    *op++ = (uint8_t)(nseq & 0xFF);
  } else {
    if (limit - op < 3) return 0;
    *op++ = 255;
    *op++ = (uint8_t)((nseq - 0x7F00) & 0xFF);
    *op++ = (uint8_t)((nseq - 0x7F00) >> 8);
  }
  if (op >= limit) return 0;
  *op++ = 0; /* all three sequence tables predefined */

  {
    nz_fse_ctable ll_ct, of_ct, ml_ct;
    nz_wbits w;
    int rc;
    rc = nz_fse_build_ctable(&ll_ct, 6, nz_e_ll_default, 35);
    if (rc != NZ_OK) return 0;
    rc = nz_fse_build_ctable(&of_ct, 5, nz_e_of_default, 28);
    if (rc != NZ_OK) return 0;
    rc = nz_fse_build_ctable(&ml_ct, 6, nz_e_ml_default, 52);
    if (rc != NZ_OK) return 0;
    nz_wbits_init(&w, op, (size_t)(limit - op));
    {
      size_t k = nseq - 1;
      uint32_t ll = seqs[k].litlen;
      uint32_t ml = seqs[k].matchlen;
      uint32_t ov = seqs[k].offset_value;
      unsigned lc = nz_ll_code(ll), mc = nz_ml_code(ml);
      unsigned oc = nz_highbit32(ov);
      nz_fse_cstate st_ll, st_of, st_ml;
      nz_fse_init_cstate2(&st_ml, &ml_ct, mc);
      nz_fse_init_cstate2(&st_of, &of_ct, oc);
      nz_fse_init_cstate2(&st_ll, &ll_ct, lc);
      nz_wbits_add(&w, ll - nz_e_ll_base[lc], nz_e_ll_bits[lc]);
      nz_wbits_add(&w, ml - nz_e_ml_base[mc], nz_e_ml_bits[mc]);
      nz_wbits_add(&w, ov - (1u << oc), oc);
      for (k = nseq - 1; k-- > 0;) {
        ll = seqs[k].litlen;
        ml = seqs[k].matchlen;
        ov = seqs[k].offset_value;
        lc = nz_ll_code(ll);
        mc = nz_ml_code(ml);
        oc = nz_highbit32(ov);
        nz_fse_encode_symbol(&w, &st_of, oc);
        nz_fse_encode_symbol(&w, &st_ml, mc);
        nz_fse_encode_symbol(&w, &st_ll, lc);
        nz_wbits_add(&w, ll - nz_e_ll_base[lc], nz_e_ll_bits[lc]);
        nz_wbits_add(&w, ml - nz_e_ml_base[mc], nz_e_ml_bits[mc]);
        nz_wbits_add(&w, ov - (1u << oc), oc);
      }
      nz_fse_flush_cstate(&w, &st_ml);
      nz_fse_flush_cstate(&w, &st_of);
      nz_fse_flush_cstate(&w, &st_ll);
    }
    rc = nz_wbits_close(&w);
    if (rc != NZ_OK) return 0;
    op = w.ptr;
  }
  return (size_t)(op - dst);
}

static size_t nz_compress_into(nanozstd_cctx *ctx, uint8_t *dst, size_t cap,
                               const uint8_t *src, size_t n) {
  size_t op = 0;
  size_t pos = 0;
  if (cap < 14) return NANOZSTD_ERROR_DST_TOO_SMALL;
  nz_wr32(dst, NZ_MAGIC);
  /* Not single-segment: a 128 KB window, content size always present as a
   * 4-byte field (8-byte above 4 GiB). */
  dst[4] = (uint8_t)((n < 0x100000000ull ? 2u : 3u) << 6);
  dst[5] = 0x38; /* windowLog 17 (128 KB), mantissa 0 */
  if (n < 0x100000000ull) {
    nz_wr32(dst + 6, (uint32_t)n);
    op = 10;
  } else {
    nz_wr64(dst + 6, (uint64_t)n);
    op = 14;
  }
  while (pos < n || pos == 0) {
    size_t bsize = n - pos;
    size_t content;

    int last;
    if (bsize > NZ_ENC_BLOCK_SIZE) bsize = NZ_ENC_BLOCK_SIZE;
    last = (pos + bsize == n);
    if (cap - op < 3 + bsize) return NANOZSTD_ERROR_DST_TOO_SMALL;
    content = nz_compress_block(ctx, src + pos, bsize, dst + op + 3, bsize);
    if (content > 0 && content < bsize) {
      dst[op] = (uint8_t)((last ? 1u : 0u) | (2u << 1) | (content << 3));
      dst[op + 1] = (uint8_t)((content >> 5) & 0xFF);
      dst[op + 2] = (uint8_t)((content >> 13) & 0xFF);
      op += 3 + content;
    } else {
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

size_t nanozstd_compress(void *dst, size_t dst_capacity, const void *src,
                         size_t src_size, int level) {
  nanozstd_cctx ctx;
  (void)level;
  if ((!dst && dst_capacity) || (!src && src_size))
    return NANOZSTD_ERROR_INVALID_ARGUMENT;
  return nz_compress_into(&ctx, (uint8_t *)dst, dst_capacity,
                         (const uint8_t *)src, src_size);
}

size_t nanozstd_estimate_cctx_size(int level) {
  (void)level;
  return sizeof(nanozstd_cctx);
}

nanozstd_cctx *nanozstd_init_static_cctx(void *workspace,
                                         size_t workspace_size) {
  uintptr_t base, aligned;
  size_t pad;
  if (!workspace) return NULL;
  base = (uintptr_t)workspace;
  aligned = (base + 7u) & ~(uintptr_t)7u;
  pad = (size_t)(aligned - base);
  if (workspace_size < pad || workspace_size - pad < sizeof(nanozstd_cctx))
    return NULL;
  return (nanozstd_cctx *)aligned;
}

size_t nanozstd_compress_cctx(nanozstd_cctx *cctx, void *dst,
                              size_t dst_capacity, const void *src,
                              size_t src_size, int level) {
  (void)level;
  if (!cctx || (!dst && dst_capacity) || (!src && src_size))
    return NANOZSTD_ERROR_INVALID_ARGUMENT;
  return nz_compress_into(cctx, (uint8_t *)dst, dst_capacity,
                          (const uint8_t *)src, src_size);
}
