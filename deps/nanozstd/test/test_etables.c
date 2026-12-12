/*
 * nanozstd - checks the encoder's constant tables against its table builder.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>

#include "nanozstd_encode.c" /* for the static tables */

/* The predefined distributions of RFC 8878, section 3.1.1.3.2.2. */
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

static int check(const char *name, const nz_fse_ctable *table,
                 const int16_t *norm, unsigned log, unsigned max_symbol) {
  nz_fse_ctable built;
  unsigned u;
  if (nz_fse_build_ctable(&built, log, norm, max_symbol) != NZ_OK) return 1;
  if (built.table_log != table->table_log) return 1;
  for (u = 0; u < (1u << log); ++u)
    if (built.state_table[u] != table->state_table[u]) {
      printf("FAIL %s state %u\n", name, u);
      return 1;
    }
  for (u = 0; u <= max_symbol; ++u)
    if (built.symbol_tt[u].delta_nb_bits != table->symbol_tt[u].delta_nb_bits ||
        built.symbol_tt[u].delta_find_state !=
            table->symbol_tt[u].delta_find_state) {
      printf("FAIL %s symbol %u\n", name, u);
      return 1;
    }
  return 0;
}

int main(void) {
  const int bad = check("ll", &nz_ll_ctable, nz_e_ll_default, 6, 35) +
                  check("of", &nz_of_ctable, nz_e_of_default, 5, 28) +
                  check("ml", &nz_ml_ctable, nz_e_ml_default, 6, 52);
  printf("predefined coding tables: %s\n", bad ? "FAIL" : "OK");
  return bad != 0;
}
