/*
 * nanozstd - checks the decoder's constant tables against its table builder.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>

#include "nanozstd_decode.c" /* for the static tables */

/* The predefined distributions of RFC 8878, section 3.1.1.3.2.2. */
static const int16_t nz_ll_default[36] = {
    4,  3,  2,  2,  2,  2,  2,  2,  2,  2,  2,  2,  2,  1,  1,  1,  2,  2,
    2,  2,  2,  2,  2,  2,  2,  3,  2,  1,  1,  1,  1,  1,  -1, -1, -1, -1};
static const int16_t nz_ml_default[53] = {
    1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    -1, -1, -1, -1, -1, -1, -1};
static const int16_t nz_of_default[29] = {
    1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1};

static int check(const char *name, const nz_fse_entry *table,
                 const int16_t *norm, unsigned log, unsigned max_symbol) {
  nz_fse_entry built[64];
  unsigned u;
  if (nz_fse_build_dtable(built, log, norm, max_symbol) != NZ_OK) return 1;
  for (u = 0; u < (1u << log); ++u) {
    if (built[u].symbol != table[u].symbol ||
        built[u].nb_bits != table[u].nb_bits ||
        built[u].new_state != table[u].new_state) {
      printf("FAIL %s entry %u\n", name, u);
      return 1;
    }
  }
  return 0;
}

/* The sequence loop does no range checks on codes or next states; it relies
 * on every built table having symbols <= max_symbol and
 * new_state + 2^nb_bits <= table size. Check that over random distributions
 * (with and without low-probability symbols) at every table log a frame
 * can carry (5 up). */
static int check_invariants(void) {
  static int16_t norm[256];
  nz_fse_entry built[1u << NZ_MAX_FSE_LOG];
  uint32_t seed = 12345u;
  unsigned trial;
  for (trial = 0; trial < 20000; ++trial) {
    const unsigned log = 5u + trial % (NZ_MAX_FSE_LOG - 4u);
    const unsigned size = 1u << log;
    unsigned max_symbol, s, left = size, u;
    seed = seed * 1103515245u + 12345u;
    max_symbol = (seed >> 16) % (size < 64 ? size : 64u);
    for (s = 0; s <= max_symbol; ++s) norm[s] = 0;
    /* hand out the cells: one per symbol in turn, randomly -1, 0 or more */
    for (s = 0; s <= max_symbol && left; ++s) {
      seed = seed * 1103515245u + 12345u;
      switch ((seed >> 16) % 4u) {
        case 0: norm[s] = -1; left--; break;
        case 1: break;
        default: {
          unsigned take = 1u + (seed >> 20) % left;
          norm[s] = (int16_t)take;
          left -= take;
        }
      }
    }
    if (left) { /* the rest to the last symbol */
      if (norm[max_symbol] == -1) norm[max_symbol] = 1;
      norm[max_symbol] = (int16_t)(norm[max_symbol] + (int16_t)left);
    }
    if (nz_fse_build_dtable(built, log, norm, max_symbol) != NZ_OK) continue;
    for (u = 0; u < size; ++u) {
      if (built[u].symbol > max_symbol ||
          (unsigned)built[u].new_state + (1u << built[u].nb_bits) > size) {
        printf("FAIL invariant log %u entry %u\n", log, u);
        return 1;
      }
    }
  }
  return 0;
}

int main(void) {
  const int bad = check("ll", nz_ll_table, nz_ll_default, 6, 35) +
                  check("of", nz_of_table, nz_of_default, 5, 28) +
                  check("ml", nz_ml_table, nz_ml_default, 6, 52);
  const int inv = check_invariants();
  printf("predefined tables: %s\n", bad ? "FAIL" : "OK");
  printf("table invariants: %s\n", inv ? "FAIL" : "OK");
  return bad != 0 || inv != 0;
}
