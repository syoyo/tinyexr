/*
 * DEFLATE encoder LZ77 vectors for the Lean differential gate.
 * Format (one case per line):
 *   H <raw-hex> <i> <hbits> <hash>          -- multiplicative hash at position i
 *   M <raw-hex> <a> <b> <maxlen> <len>      -- scalar common-prefix length
 *   T <raw-hex> <len:dist> ...              -- greedy hash-chain token stream
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "exr_internal.h"

static void hex(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; ++i) printf("%02x", p[i]);
}

static void emit_hash(const uint8_t *raw, size_t n) {
    for (size_t i = 0; i + 4 <= n; i += 3) {
        for (int hbits = 10; hbits <= 17; hbits += 3) {
            printf("H ");
            hex(raw, n);
            printf(" %zu %d %u\n", i, hbits,
                   exr_deflate_debug_hash(raw + i, 32 - hbits));
        }
    }
}

static void emit_matches(const uint8_t *raw, size_t n) {
    for (size_t b = 1; b < n; ++b) {
        size_t maxlen = n - b;
        if (maxlen > 258) maxlen = 258;
        for (size_t a = 0; a < b; ++a) {
            if (raw[a] != raw[b]) continue;
            printf("M ");
            hex(raw, n);
            printf(" %zu %zu %zu %zu\n", a, b, maxlen,
                   exr_deflate_debug_match_len(raw + a, raw + b, maxlen));
        }
    }
}

static void emit_tokens(const exr_allocator *a, const uint8_t *raw, size_t n) {
    uint16_t lens[512], dists[512];
    size_t nt = exr_deflate_debug_tokens(a, raw, n, lens, dists, 512);
    if (nt == (size_t)-1 || nt > 512) return;
    printf("T ");
    hex(raw, n);
    for (size_t i = 0; i < nt; ++i) printf(" %u:%u", lens[i], dists[i]);
    putchar('\n');
}

int main(void) {
    const exr_allocator *a = exr_default_allocator();
    static const uint8_t c1[] = "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz";
    static const uint8_t c2[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    static const uint8_t c3[] = "abcabcabcabcabcabcabcabcabcabcabcabcabcabcxyzabcabcabc";
    static const uint8_t c4[] = {0,1,2,3,255,128,64,0,1,2,3,255,128,64,0,9};
    const uint8_t *cases[4] = {c1, c2, c3, c4};
    const size_t lens[4] = {sizeof(c1)-1, sizeof(c2)-1, sizeof(c3)-1, sizeof(c4)};
    for (int k = 0; k < 4; ++k) {
        emit_hash(cases[k], lens[k]);
        emit_matches(cases[k], lens[k]);
        emit_tokens(a, cases[k], lens[k]);
    }
    return 0;
}
