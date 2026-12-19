/* PIZ 14-bit fast-table vectors for lean/Exr/PizFastTable.lean.
 * Format: P <n> <lengths...> <runCount> <runLen>:<value_hex> ...
 * Runs cover all 16384 table entries in index order.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

int exr_test_piz_fast_table(const uint8_t *lengths, size_t n, uint32_t *fast_out);

static int one(const uint8_t *lens, int n) {
    uint32_t fast[1 << 14];
    int runs = 0;
    if (!exr_test_piz_fast_table(lens, (size_t)n, fast)) return 0;
    for (int i = 0; i < (1 << 14); ) {
        int j = i + 1;
        while (j < (1 << 14) && fast[j] == fast[i]) ++j;
        ++runs;
        i = j;
    }
    printf("P %d", n);
    for (int i = 0; i < n; ++i) printf(" %u", (unsigned)lens[i]);
    printf(" %d", runs);
    for (int i = 0; i < (1 << 14); ) {
        int j = i + 1;
        while (j < (1 << 14) && fast[j] == fast[i]) ++j;
        printf(" %d:%08x", j - i, fast[i]);
        i = j;
    }
    putchar('\n');
    return 1;
}

int main(void) {
    static const uint8_t l2[4] = {2, 2, 2, 2};
    static const uint8_t l1233[4] = {1, 2, 3, 3};
    static const uint8_t l3[8] = {3, 3, 3, 3, 3, 3, 3, 3};
    static const uint8_t sparse[8] = {2, 0, 2, 2, 0, 2, 0, 0};
    static const uint8_t chain[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 15};
    int count = 0;
    count += one(l2, 4);
    count += one(l1233, 4);
    count += one(l3, 8);
    count += one(sparse, 8);
    count += one(chain, 16);
    fprintf(stderr, "piz_fast_vectors: %d vectors\n", count);
    return count == 5 ? 0 : 1;
}
