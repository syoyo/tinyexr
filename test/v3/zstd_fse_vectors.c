/*
 * Zstd FSE normalized-count and decoding-table vectors for the Lean model
 * (lean/Exr/ZstdFse.lean, lean/ZstdFseCheck.lean).  Includes
 * nanozstd_decode.c directly to call nz_read_ncount / nz_fse_build_dtable.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanozstd_decode.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t st = 0x0badc0ffee123456ULL;
static uint32_t rnd(void) {
    uint64_t z = (st += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}

static void print_hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        putchar(d[p[i] >> 4]);
        putchar(d[p[i] & 15]);
    }
}

static void emit_table(unsigned tl, unsigned ms, const int16_t *norm) {
    nz_fse_entry tab[1u << 9];
    if (tl > 9) { printf("G %u %u", tl, ms); for (unsigned i = 0; i <= ms; ++i) printf(" %d", (int)norm[i]); putchar('\n'); return; }
    int rc = nz_fse_build_dtable(tab, tl, norm, ms);
    if (rc == NZ_OK) {
        printf("F %u %u", tl, ms);
        for (unsigned i = 0; i <= ms; ++i) printf(" %d", (int)norm[i]);
        unsigned n = 1u << tl;
        for (unsigned i = 0; i < n; ++i) {
            uint32_t e = (uint32_t)tab[i].symbol |
                         ((uint32_t)tab[i].nb_bits << 8) |
                         ((uint32_t)tab[i].new_state << 16);
            printf(" %u", e);
        }
        putchar('\n');
    } else {
        printf("G %u %u", tl, ms);
        for (unsigned i = 0; i <= ms; ++i) printf(" %d", (int)norm[i]);
        putchar('\n');
    }
}

static int emit_ncount(const uint8_t *buf, size_t len, unsigned pos0,
                       unsigned maxIn, unsigned maxLog, int mode) {
    size_t pos = pos0;
    int16_t norm[257];
    unsigned ms = 0, tl = 0;
    memset(norm, 0, sizeof norm);
    int rc = nz_read_ncount(buf, len, &pos, norm, maxIn, &ms, &tl, maxLog);
    if (rc == NZ_OK) {
        if (mode != 0) {
            printf("N ");
            print_hex(buf, len);
            printf(" %u %u %u %zu %u %u", pos0, maxIn, maxLog, pos, ms, tl);
            for (unsigned i = 0; i <= maxIn; ++i) printf(" %d", (int)norm[i]);
            putchar('\n');
            emit_table(tl, ms, norm);
        }
        return 0;
    } else {
        if (mode != 1) {
            printf("X ");
            print_hex(buf, len);
            printf(" %u %u %u\n", pos0, maxIn, maxLog);
        }
        return 1;
    }
}

int main(void) {
    uint8_t b[32];
    int nvalid = 0, ninvalid = 0, attempts = 0;

    while (nvalid < 110 && attempts < 500000) {
        attempts++;
        size_t len = 1 + (rnd() % 12u);
        for (size_t i = 0; i < len; ++i) b[i] = (uint8_t)(rnd() & 255);
        unsigned pos0 = rnd() % 3u;
        unsigned maxIn = 3 + (rnd() % 10u);
        unsigned maxLog = 5 + (rnd() % 4u);
        if (emit_ncount(b, len, pos0, maxIn, maxLog, 1) == 0) nvalid++;
    }
    while (ninvalid < 90 && attempts < 500000) {
        attempts++;
        size_t len = 1 + (rnd() % 12u);
        for (size_t i = 0; i < len; ++i) b[i] = (uint8_t)(rnd() & 255);
        unsigned pos0 = rnd() % 3u;
        unsigned maxIn = 3 + (rnd() % 10u);
        unsigned maxLog = 5 + (rnd() % 4u);
        if (emit_ncount(b, len, pos0, maxIn, maxLog, 0) != 0) ninvalid++;
    }

    /* Direct normalized-count arrays: fast spread and low-probability path. */
    {
        int16_t n1[1] = {32};
        emit_table(5, 0, n1);
        int16_t n2[4] = {16, 8, 4, 4};
        emit_table(5, 3, n2);
        int16_t n3[4] = {-1, -1, 16, 14};
        emit_table(5, 3, n3);
        int16_t n4[8] = {-1, -1, -1, 11, 8, 6, 4, 3};
        emit_table(5, 7, n4);
        int16_t n5[8] = {1, 1, 1, 1, 1, 1, 1, 1};
        emit_table(5, 7, n5);
    }
    for (int it = 0; it < 60; ++it) {
        unsigned tl = 5 + (rnd() % 5u);
        unsigned ms = rnd() % 32u;
        int16_t norm[257];
        memset(norm, 0, sizeof norm);
        int mode = (int)(rnd() % 3u);
        if (mode == 0) {
            unsigned ts = 1u << tl;
            for (unsigned i = 0; i <= ms; ++i)
                norm[i] = (int16_t)((int)(rnd() % (ts + 1u)));
        } else if (mode == 1) {
            for (unsigned i = 0; i <= ms; ++i)
                norm[i] = (int16_t)((int)(rnd() % 7u) - 1);
        } else {
            unsigned ts = 1u << tl;
            unsigned sum = 0;
            for (unsigned i = 0; i <= ms; ++i) {
                int v = (int)(rnd() % 5u) - 1;
                if (v < 0) { norm[i] = -1; sum++; }
                else if (sum + (unsigned)v <= ts) { norm[i] = (int16_t)v; sum += (unsigned)v; }
            }
            if (ms < 256 && sum < ts) norm[rnd() % (ms + 1)] += (int16_t)(ts - sum);
        }
        emit_table(tl, ms, norm);
    }
    fprintf(stderr, "zstd_fse_vectors: valid=%d invalid=%d attempts=%d\n",
            nvalid, ninvalid, attempts);
    return 0;
}
