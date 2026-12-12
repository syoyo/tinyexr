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

int main(void) {
  const int bad = check("ll", nz_ll_table, nz_ll_default, 6, 35) +
                  check("of", nz_of_table, nz_of_default, 5, 28) +
                  check("ml", nz_ml_table, nz_ml_default, 6, 52);
  printf("predefined tables: %s\n", bad ? "FAIL" : "OK");
  return bad != 0;
}
