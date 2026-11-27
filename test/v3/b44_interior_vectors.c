/*
 * B44/B44A perceptual table interior vectors for the Lean differential gate.
 * Format: <index-hex> <exp-entry-hex> <log-entry-hex>
 * Only non-special (interior) indices are emitted; boundary classes are
 * covered by b44-table-diff.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>
#include <stdint.h>

#include "exr_internal.h"

int main(void) {
    const uint16_t *exp_tbl = NULL, *log_tbl = NULL;
    exr_b44_debug_tables(&exp_tbl, &log_tbl);
    for (unsigned i = 0; i < 65536; ++i) {
        unsigned h = i & 0xffff;
        if (((h >> 10) & 31) == 31) continue;
        if (h >= 0x558c && h < 0x8000) continue;
        if (h > 0x8000) continue;
        printf("%04x %04x %04x\n", h, exp_tbl[h], log_tbl[h]);
    }
    return 0;
}
