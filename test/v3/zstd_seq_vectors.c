/*
 * Zstd compressed-block vectors with nonzero sequences for the Lean
 * sequence/full-frame decoder (lean/Exr/ZstdSeq.lean, lean/ZstdSeqCheck.lean).
 *
 * Valid frames are produced by nanozstd's encoder and round-tripped with
 * nanozstd's decoder before emission; malformed frames are emitted only after
 * nanozstd rejects them.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanozstd_decode.c"
#include "nanozstd_encode.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rng_state = 0x13579bdfu;
static uint32_t rnd(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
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

static int emit_valid(const uint8_t *src, size_t n, int level) {
    size_t cap = nanozstd_compress_bound(n) + 64;
    uint8_t *frame = (uint8_t *)calloc(1, cap);
    uint8_t *got = (uint8_t *)calloc(1, n + 32);
    if (!frame || !got) exit(1);
    size_t flen = nanozstd_compress(frame, cap, src, n, level);
    if (nanozstd_is_error(flen)) {
        fprintf(stderr, "compress failed: %zu\n", flen);
        exit(1);
    }
    size_t rc = nanozstd_decompress(got, n + 32, frame, flen);
    if (rc != n || memcmp(got, src, n) != 0) {
        fprintf(stderr, "roundtrip failed n=%zu rc=%zu\n", n, rc);
        exit(1);
    }
    printf("B ");
    print_hex(frame, flen);
    putchar(' ');
    print_hex(src, n);
    putchar('\n');
    free(frame); free(got);
    return 1;
}

static int emit_bad(const uint8_t *frame, size_t flen) {
    uint8_t *got = (uint8_t *)calloc(1, 200000);
    if (!got) exit(1);
    size_t rc = nanozstd_decompress(got, 200000, frame, flen);
    free(got);
    if (rc != NANOZSTD_ERROR_CORRUPT && rc != NANOZSTD_ERROR_DST_TOO_SMALL) {
        fprintf(stderr, "expected reject, got %zu\n", rc);
        return 0;
    }
    printf("E ");
    print_hex(frame, flen);
    putchar('\n');
    return 1;
}

static void fill_mixed(uint8_t *src, size_t n, unsigned period, unsigned alpha) {
    for (size_t i = 0; i < n; ++i) {
        if (i < alpha) src[i] = (uint8_t)i;
        else if (period && i % period == 0) src[i] = (uint8_t)(rnd() % (alpha ? alpha : 1));
        else if (period && i >= period) src[i] = src[i - period];
        else src[i] = (uint8_t)(rnd() % (alpha ? alpha : 1));
    }
}

int main(void) {
    int count = 0;
    static const size_t sizes[] = {128, 300, 700, 1500, 2400, 4000, 8000, 12000};
    static const unsigned periods[] = {1, 3, 7, 13, 31, 64, 127, 200};
    static const unsigned alphas[] = {2, 4, 8, 16, 32, 64, 128, 200};
    static const int levels[] = {1, 6, 9, 3, 6, 9, 6, 1};
    for (size_t k = 0; k < sizeof sizes / sizeof sizes[0]; ++k) {
        size_t n = sizes[k];
        uint8_t *src = (uint8_t *)calloc(1, n);
        if (!src) return 1;
        fill_mixed(src, n, periods[k], alphas[k]);
        if (emit_valid(src, n, levels[k])) count++;
        free(src);
    }

    /* Pure runs and period-1 repetition (RLE literals/sequences, overlap copy). */
    {
        uint8_t src[1024];
        memset(src, 0x5a, sizeof src);
        if (emit_valid(src, sizeof src, 6)) count++;
        for (size_t i = 0; i < sizeof src; ++i) src[i] = (uint8_t)(i & 1);
        if (emit_valid(src, sizeof src, 6)) count++;
        for (size_t i = 0; i < sizeof src; ++i) src[i] = (uint8_t)('a' + i % 4);
        if (emit_valid(src, sizeof src, 6)) count++;
    }

    /* Sparse near-random literals with rare repeats. */
    {
        size_t n = 3500;
        uint8_t *src = (uint8_t *)calloc(1, n);
        if (!src) return 1;
        for (size_t i = 0; i < n; ++i) src[i] = (uint8_t)(rnd() % 251);
        for (size_t i = 200; i + 20 < n; i += 311)
            memcpy(src + i, src + i - 180, 20);
        if (emit_valid(src, n, 6)) count++;
        free(src);
    }

    /* Multi-block frame (> 16384 bytes) to exercise cross-block state. */
    {
        size_t n = 17000;
        uint8_t *src = (uint8_t *)calloc(1, n);
        if (!src) return 1;
        fill_mixed(src, n, 37, 17);
        if (emit_valid(src, n, 6)) count++;
        free(src);
    }

    /* Four-stream Huffman literals with nonzero sequences. */
    {
        static const size_t fn[] = {2000, 6000};
        for (size_t fi = 0; fi < sizeof fn / sizeof fn[0]; ++fi) {
            size_t n = fn[fi];
            uint8_t *src = (uint8_t *)calloc(1, n);
            if (!src) return 1;
            for (size_t pos = 0; pos < n; ) {
                size_t chunk = 8;
                if (n - pos < 12) chunk = n - pos;
                for (size_t k = 0; k < chunk && pos + k < n; ++k) {
                    if (k >= 4 && pos >= 4 && (pos % 80) < 8)
                        src[pos + k] = src[pos + k - 4];
                    else
                        src[pos + k] = (uint8_t)(rnd() % 12);
                }
                pos += chunk;
            }
            if (emit_valid(src, n, 6)) count++;
            free(src);
        }
    }

    /* Two-block frame reusing a Huffman tree: second block has treeless
     * literals (type 3) and zero sequences. */
    {
        uint8_t src[240];
        for (size_t i = 0; i < sizeof src; ++i)
            src[i] = (uint8_t)((i * 7 + (i >> 3)) % 9);
        uint32_t freq[256];
        memset(freq, 0, sizeof freq);
        for (size_t i = 0; i < sizeof src; ++i) freq[src[i]]++;
        nz_huf_enc h;
        if (!nz_huf_enc_build(&h, freq)) return 1;
        uint8_t tree[256], stream1[256], stream2[256];
        size_t tlen = nz_huf_write_tree(tree, sizeof tree, &h);
        size_t s1 = nz_huf_encode(stream1, sizeof stream1, src, 120, &h);
        size_t s2 = nz_huf_encode(stream2, sizeof stream2, src + 120, 120, &h);
        if (!tlen || !s1 || !s2 || tlen > 200) return 1;
        uint8_t frame[1024];
        size_t fp = 0;
        frame[fp++] = 0x28; frame[fp++] = 0xb5; frame[fp++] = 0x2f;
        frame[fp++] = 0xfd; frame[fp++] = 0x20; frame[fp++] = 240;
        uint8_t b1[512]; size_t bp = 0;
        size_t lc1 = tlen + s1;
        if (lc1 > 1023 || tlen + s1 > 255) return 1;
        uint32_t lhc1 = 2u | (120u << 4) | ((uint32_t)lc1 << 14);
        b1[bp++] = (uint8_t)lhc1; b1[bp++] = (uint8_t)(lhc1 >> 8);
        b1[bp++] = (uint8_t)(lhc1 >> 16);
        memcpy(b1 + bp, tree, tlen); bp += tlen;
        memcpy(b1 + bp, stream1, s1); bp += s1;
        b1[bp++] = 0;
        uint32_t bh1 = (uint32_t)((bp << 3) | (2u << 1));
        frame[fp++] = (uint8_t)bh1; frame[fp++] = (uint8_t)(bh1 >> 8);
        frame[fp++] = (uint8_t)(bh1 >> 16);
        memcpy(frame + fp, b1, bp); fp += bp;
        uint8_t b2[512]; bp = 0;
        uint32_t lhc2 = 3u | (120u << 4) | ((uint32_t)s2 << 14);
        b2[bp++] = (uint8_t)lhc2; b2[bp++] = (uint8_t)(lhc2 >> 8);
        b2[bp++] = (uint8_t)(lhc2 >> 16);
        memcpy(b2 + bp, stream2, s2); bp += s2;
        b2[bp++] = 0;
        uint32_t bh2 = (uint32_t)((bp << 3) | (2u << 1) | 1u);
        frame[fp++] = (uint8_t)bh2; frame[fp++] = (uint8_t)(bh2 >> 8);
        frame[fp++] = (uint8_t)(bh2 >> 16);
        memcpy(frame + fp, b2, bp); fp += bp;
        uint8_t got[300];
        size_t rc = nanozstd_decompress(got, sizeof got, frame, fp);
        if (rc != sizeof src || memcmp(got, src, sizeof src) != 0) {
            fprintf(stderr, "treeless frame failed rc=%zu\n", rc);
            return 1;
        }
        printf("B "); print_hex(frame, fp); putchar(' ');
        print_hex(src, sizeof src); putchar('\n');
        count++;
    }

    /* Two-block frame: RLE sequence tables defined in block 1 and repeated
     * (mode 3) in block 2; each block emits ten 'a's via 2 sequences. */
    {
        static const uint8_t frame[] = {
            0x28,0xb5,0x2f,0xfd,0x20,0x14,
            0x4c,0x00,0x00,
            0x10,0x61,0x61,0x02,0x54,0x01,0x02,0x01,0x10,
            0x35,0x00,0x00,
            0x10,0x61,0x61,0x02,0xfc,0x10
        };
        uint8_t expected[20];
        memset(expected, 'a', sizeof expected);
        uint8_t got[64];
        size_t rc = nanozstd_decompress(got, sizeof got, frame, sizeof frame);
        if (rc != sizeof expected || memcmp(got, expected, sizeof expected) != 0) {
            fprintf(stderr, "repeat-table frame failed rc=%zu\n", rc);
            return 1;
        }
        printf("B "); print_hex(frame, sizeof frame); putchar(' ');
        print_hex(expected, sizeof expected); putchar('\n');
        count++;
    }

    /* Malformed sequence/compressed blocks. */
    {
        size_t n = 1500;
        uint8_t *src = (uint8_t *)calloc(1, n);
        uint8_t *frame = (uint8_t *)calloc(1, nanozstd_compress_bound(n) + 64);
        if (!src || !frame) return 1;
        fill_mixed(src, n, 13, 16);
        size_t flen = nanozstd_compress(frame, nanozstd_compress_bound(n) + 64,
                                        src, n, 6);
        if (nanozstd_is_error(flen)) return 1;

        /* Truncated frame / last block payload. */
        if (!emit_bad(frame, flen - 1)) return 1;
        count++;
        if (!emit_bad(frame, flen - 5)) return 1;
        count++;
        /* Alter a sequence modes byte to set reserved low bits. */
        {
            uint8_t *t = (uint8_t *)calloc(1, flen);
            memcpy(t, frame, flen);
            /* first block starts at header (single-segment 2-byte FCS: 7). */
            /* find a byte likely in sequence area: set low bits of mode byte */
            for (size_t i = 7; i < flen; ++i) {
                if (t[i] < 32 && (t[i] & 3) == 0 && i + 2 < flen) {
                    t[i] |= 1;
                    break;
                }
            }
            if (nanozstd_decompress((uint8_t[2000]){0}, 2000, t, flen) ==
                NANOZSTD_ERROR_CORRUPT) {
                printf("E "); print_hex(t, flen); putchar('\n'); count++;
            }
            free(t);
        }
        /* Zero sequences count with trailing byte into sequence section. */
        {
            uint8_t *t = (uint8_t *)calloc(1, flen + 1);
            memcpy(t, frame, flen);
            t[flen] = 0;
            if (nanozstd_decompress((uint8_t[2000]){0}, 2000, t, flen) ==
                NANOZSTD_ERROR_CORRUPT) {
                printf("E "); print_hex(t, flen); putchar('\n'); count++;
            }
            free(t);
        }
        /* Set sequence modes to all-repeat on the first block (no table yet). */
        {
            uint8_t *t = (uint8_t *)calloc(1, flen);
            memcpy(t, frame, flen);
            uint8_t fhd = t[4];
            int single = (fhd >> 5) & 1;
            int fcsf = (fhd >> 6) & 3;
            int didf = fhd & 3;
            size_t hp = 5;
            if (!single) hp++;
            if (didf == 1) hp++;
            else if (didf == 2) hp += 2;
            else if (didf == 3) hp += 4;
            if (fcsf == 0) { if (single) hp++; }
            else if (fcsf == 1) hp += 2;
            else if (fcsf == 2) hp += 4;
            else hp += 8;
            if (hp + 3 <= flen) {
                uint32_t bh = (uint32_t)t[hp] | ((uint32_t)t[hp+1] << 8) |
                              ((uint32_t)t[hp+2] << 16);
                size_t bsz = bh >> 3;
                if (((bh >> 1) & 3) == 2 && hp + 3 + bsz <= flen) {
                    size_t pp = hp + 3;
                    size_t vend = pp + bsz;
                    uint8_t b0 = t[pp];
                    unsigned lt = b0 & 3u, sf = (b0 >> 2) & 3u;
                    size_t hdr = 0, regen = 0, csize = 0;
                    if (lt <= 1) {
                        if (sf == 0 || sf == 2) { hdr = 1; regen = b0 >> 3; }
                        else if (sf == 1) { hdr = 2; regen = (b0 >> 4) | ((size_t)t[pp+1] << 4); }
                        else { hdr = 3; regen = (b0 >> 4) + ((size_t)t[pp+1] << 4) + ((size_t)t[pp+2] << 12); }
                        pp += hdr + (lt == 0 ? regen : 1);
                    } else {
                        uint64_t lhc = 0;
                        if (sf <= 1) { hdr = 3; for (int i=0;i<3;i++) lhc |= (uint64_t)t[pp+i] << (8*i); regen = (lhc >> 4) & 0x3ff; csize = (lhc >> 14) & 0x3ff; }
                        else if (sf == 2) { hdr = 4; for (int i=0;i<4;i++) lhc |= (uint64_t)t[pp+i] << (8*i); regen = (lhc >> 4) & 0x3fff; csize = (lhc >> 18) & 0x3fff; }
                        else { hdr = 5; for (int i=0;i<5;i++) lhc |= (uint64_t)t[pp+i] << (8*i); regen = (lhc >> 4) & 0x3ffff; csize = (lhc >> 22) & 0x3ffff; }
                        pp += hdr + csize;
                    }
                    (void)regen;
                    if (pp < vend) {
                        uint8_t b1 = t[pp];
                        size_t p2 = pp + 1;
                        if (b1 >= 128 && b1 < 255) p2++;
                        else if (b1 == 255) p2 += 2;
                        if (p2 < vend) {
                            uint8_t *m = (uint8_t *)calloc(1, flen);
                            memcpy(m, t, flen);
                            m[p2] = (uint8_t)((m[p2] & 3u) | (3u << 6) | (3u << 4) | (3u << 2));
                            if (emit_bad(m, flen)) count++;
                            free(m);
                        }
                    }
                }
            }
            free(t);
        }
        free(src); free(frame);
    }

    fprintf(stderr, "zstd_seq_vectors: %d records\n", count);
    return 0;
}
