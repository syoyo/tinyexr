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

#define MAX_TOKS 8192
static void emit_tokens(const exr_allocator *a, const uint8_t *raw, size_t n) {
    static uint16_t lens[MAX_TOKS], dists[MAX_TOKS];
    size_t nt = exr_deflate_debug_tokens(a, raw, n, lens, dists, MAX_TOKS);
    if (nt == (size_t)-1 || nt > MAX_TOKS) return;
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
    /* Larger parses (tokens only): a small alphabet (many 3-byte matches and
     * long chains), and 6000 bytes where repeats sit both inside and beyond
     * 4096 bytes (length-3 matches are taken only within 4096). */
    {
        static uint8_t big[6000];
        uint32_t r = 12345;
        size_t i;
        for (i = 0; i < 700; ++i) {
            r = r * 1103515245u + 12345u;
            big[i] = (uint8_t)('a' + ((r >> 16) % 4));
        }
        emit_tokens(a, big, 700);
        for (i = 0; i < 6000; ++i) {
            r = r * 1103515245u + 12345u;
            big[i] = (uint8_t)(r >> 16);
        }
        for (i = 0; i < 40; ++i) { /* plant short and long repeats */
            size_t src = (i * 131) % 1500, dst = 4200 + i * 40;
            size_t len = 3 + (i % 5) * (i % 3);
            memcpy(big + dst, big + src, len);
            memcpy(big + 1600 + i * 30, big + src, 3);
        }
        emit_tokens(a, big, 6000);
    }
    return 0;
}
