/*
 * Zstd payload-internal vectors for the Lean model
 * (lean/Exr/ZstdPayload.lean, lean/ZstdPayloadCheck.lean).
 *
 * Header records come from libzstd's ZSTD_getFrameHeader on synthetic and
 * real compressed frame headers.  Raw/RLE block frames are constructed here,
 * verified against libzstd ZSTD_decompress, and emitted for the Lean decoder.
 * Malformed frames are emitted only after libzstd rejects them.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef ZSTD_STATIC_LINKING_ONLY
#define ZSTD_STATIC_LINKING_ONLY
#endif
#include <zstd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        putchar(d[p[i] >> 4]);
        putchar(d[p[i] & 15]);
    }
}

static size_t build_header(uint8_t *out, int single, int fcs_flag, int checksum,
                           int did_flag, uint8_t wd, uint64_t dict_val,
                           uint64_t fcs_field, int reserved) {
    size_t p = 0;
    out[p++] = 0x28; out[p++] = 0xb5; out[p++] = 0x2f; out[p++] = 0xfd;
    uint8_t fhd = (uint8_t)((fcs_flag << 6) | (single << 5) |
                            (checksum << 2) | did_flag | (reserved ? 8 : 0));
    out[p++] = fhd;
    if (!single) out[p++] = wd;
    int dsz = did_flag == 0 ? 0 : did_flag == 1 ? 1 : did_flag == 2 ? 2 : 4;
    for (int i = 0; i < dsz; ++i)
        out[p++] = (uint8_t)((dict_val >> (8 * i)) & 255);
    int fsz = fcs_flag == 0 ? (single ? 1 : 0)
            : fcs_flag == 1 ? 2 : fcs_flag == 2 ? 4 : 8;
    for (int i = 0; i < fsz; ++i)
        out[p++] = (uint8_t)((fcs_field >> (8 * i)) & 255);
    return p;
}

static void emit_header_record(const uint8_t *buf, size_t len) {
    ZSTD_FrameHeader zfh;
    memset(&zfh, 0, sizeof zfh);
    size_t ret = ZSTD_getFrameHeader(&zfh, buf, len);
    printf("H ");
    if (len == 0) putchar('-');
    else print_hex(buf, len);
    if (ret == 0) {
        int has = zfh.frameContentSize != ZSTD_CONTENTSIZE_UNKNOWN;
        printf(" 1 %u %llu %d %llu %u %u\n", zfh.headerSize,
               (unsigned long long)zfh.windowSize, has,
               has ? (unsigned long long)zfh.frameContentSize : 0ULL,
               zfh.dictID, zfh.checksumFlag);
    } else {
        printf(" 0 0 0 0 0 0 0\n");
    }
}

static uint64_t pick_fcs(int fcs_flag, int single, int variant) {
    int fsz = fcs_flag == 0 ? (single ? 1 : 0)
            : fcs_flag == 1 ? 2 : fcs_flag == 2 ? 4 : 8;
    if (fsz == 0) return 0;
    if (fsz == 1) {
        static const uint64_t v[] = {0, 1, 255};
        return v[variant % 3];
    }
    if (fsz == 2) {
        static const uint64_t v[] = {0, 1, 255, 256, 65535};
        return v[variant % 5];
    }
    if (fsz == 4) {
        static const uint64_t v[] = {0, 1, 256, 0x12345678ULL};
        return v[variant % 4];
    }
    static const uint64_t v[] = {0, 1, 256, 0x100000000ULL,
                                 0x0123456789ABCDEFULL};
    return v[variant % 5];
}

static uint64_t pick_dict(int did_flag, int variant) {
    if (did_flag == 0) return 0;
    if (did_flag == 1) { static const uint64_t v[] = {0, 0x5a, 0xff}; return v[variant % 3]; }
    if (did_flag == 2) { static const uint64_t v[] = {0, 0x1234, 0xffff}; return v[variant % 3]; }
    static const uint64_t v[] = {0, 0x12345678ULL, 0x89abcdefULL};
    return v[variant % 3];
}

typedef struct { int type; const uint8_t *data; size_t len; } rawblk;

static size_t build_raw_frame(uint8_t *out, const rawblk *blks, int nblk,
                              size_t content_size) {
    size_t p = build_header(out, 1, 2, 0, 0, 0, 0, (uint64_t)content_size, 0);
    for (int i = 0; i < nblk; ++i) {
        uint32_t w = ((uint32_t)blks[i].len << 3) |
                     ((uint32_t)blks[i].type << 1) |
                     (i == nblk - 1 ? 1u : 0u);
        out[p++] = (uint8_t)(w & 255);
        out[p++] = (uint8_t)((w >> 8) & 255);
        out[p++] = (uint8_t)((w >> 16) & 255);
        if (blks[i].type == 0) {
            memcpy(out + p, blks[i].data, blks[i].len);
            p += blks[i].len;
        } else {
            out[p++] = blks[i].data[0];
        }
    }
    return p;
}

static size_t expand_payload(uint8_t *out, const rawblk *blks, int nblk) {
    size_t p = 0;
    for (int i = 0; i < nblk; ++i) {
        if (blks[i].type == 0) {
            memcpy(out + p, blks[i].data, blks[i].len);
            p += blks[i].len;
        } else {
            memset(out + p, blks[i].data[0], blks[i].len);
            p += blks[i].len;
        }
    }
    return p;
}

static int emit_block_case(const rawblk *blks, int nblk, size_t cap) {
    uint8_t *frame = (uint8_t *)calloc(1, 32 + cap * 2);
    uint8_t *expected = (uint8_t *)calloc(1, cap + 16);
    uint8_t *got = (uint8_t *)calloc(1, cap + 16);
    if (!frame || !expected || !got) return 0;
    size_t plen = expand_payload(expected, blks, nblk);
    size_t flen = build_raw_frame(frame, blks, nblk, plen);
    size_t rc = ZSTD_decompress(got, cap + 16, frame, flen);
    if (ZSTD_isError(rc) || rc != plen || memcmp(got, expected, plen) != 0) {
        fprintf(stderr, "block case failed: %s (%zu vs %zu)\n",
                ZSTD_getErrorName(rc), rc, plen);
        free(frame); free(expected); free(got);
        return 0;
    }
    printf("B ");
    print_hex(frame, flen);
    putchar(' ');
    if (plen == 0) putchar('-');
    else print_hex(expected, plen);
    putchar('\n');
    free(frame); free(expected); free(got);
    return 1;
}

/* Build a frame with one compressed block (type 2) whose literals section is
 * raw or RLE and whose sequences section is empty/zero (seq_form: 0 absent,
 * 1 = 00, 2 = 80 00).  Returns frame length or 0 if libzstd rejects it. */
static size_t build_compressed_lit_frame(uint8_t *out, const uint8_t *payload,
                                         size_t regen, int rle, int sfmt,
                                         int seq_form) {
    uint8_t lit[8192];
    size_t lp = 0;
    int lit_type = rle ? 1 : 0;
    if (sfmt == 0 || sfmt == 2) {
        if (regen >= 32) return 0;
        lit[lp++] = (uint8_t)((regen << 3) | ((uint32_t)sfmt << 2) | (uint32_t)lit_type);
    } else if (sfmt == 1) {
        if (regen >= 4096) return 0;
        lit[lp++] = (uint8_t)(((regen & 15) << 4) | (1u << 2) | (uint32_t)lit_type);
        lit[lp++] = (uint8_t)((regen >> 4) & 0xff);
    } else {
        if (regen >= (1u << 20)) return 0;
        lit[lp++] = (uint8_t)(((regen & 15) << 4) | (3u << 2) | (uint32_t)lit_type);
        lit[lp++] = (uint8_t)((regen >> 4) & 0xff);
        lit[lp++] = (uint8_t)((regen >> 12) & 0xff);
    }
    if (rle) {
        lit[lp++] = payload[0];
    } else {
        if (regen) memcpy(lit + lp, payload, regen);
        lp += regen;
    }
    if (seq_form == 1) lit[lp++] = 0x00;
    else if (seq_form == 2) { lit[lp++] = 0x80; lit[lp++] = 0x00; }
    if (lp > 8191) return 0;
    /* Non-single-segment frame with a 128 KiB window so a raw-literal
     * compressed block (which is larger than its regenerated output) fits
     * inside block_max. */
    size_t p = 0;
    out[p++] = 0x28; out[p++] = 0xb5; out[p++] = 0x2f; out[p++] = 0xfd;
    out[p++] = 0x80; /* FCS flag 2 (4-byte content size), not single-segment */
    out[p++] = 0x38; /* window descriptor: exp=7 -> 128 KiB */
    out[p++] = (uint8_t)(regen & 255);
    out[p++] = (uint8_t)((regen >> 8) & 255);
    out[p++] = (uint8_t)((regen >> 16) & 255);
    out[p++] = (uint8_t)((regen >> 24) & 255);
    uint32_t w = ((uint32_t)lp << 3) | (2u << 1) | 1u;
    out[p++] = (uint8_t)(w & 255);
    out[p++] = (uint8_t)((w >> 8) & 255);
    out[p++] = (uint8_t)((w >> 16) & 255);
    memcpy(out + p, lit, lp);
    return p + lp;
}

static int emit_compressed_case(const uint8_t *payload, size_t regen,
                                int rle, int sfmt, int seq_form) {
    uint8_t frame[16384];
    uint8_t expected[8192];
    uint8_t got[8192];
    if (regen > sizeof expected) return 0;
    if (rle) memset(expected, payload[0], regen);
    else if (regen) memcpy(expected, payload, regen);
    size_t flen = build_compressed_lit_frame(frame, payload, regen, rle,
                                             sfmt, seq_form);
    if (flen == 0) return -1;
    size_t rc = ZSTD_decompress(got, sizeof got, frame, flen);
    if (ZSTD_isError(rc) || rc != regen || memcmp(got, expected, regen) != 0) {
        fprintf(stderr, "skip compressed literal case (rle=%d sfmt=%d seq=%d regen=%zu): %s\n",
                rle, sfmt, seq_form, regen, ZSTD_getErrorName(rc));
        return 0;
    }
    printf("B ");
    print_hex(frame, flen);
    putchar(' ');
    if (regen == 0) putchar('-');
    else print_hex(expected, regen);
    putchar('\n');
    return 1;
}

static int emit_error_case(const uint8_t *frame, size_t flen) {
    uint8_t out[64];
    size_t rc = ZSTD_decompress(out, sizeof out, frame, flen);
    if (!ZSTD_isError(rc)) {
        fprintf(stderr, "error case unexpectedly decoded (%zu)\n", rc);
        return 0;
    }
    printf("E ");
    print_hex(frame, flen);
    putchar('\n');
    return 1;
}

int main(void) {
    uint8_t hdr[64];
    int count = 0;

    /* Synthetic header matrix: all flag combinations plus corner fields. */
    for (int single = 0; single <= 1; ++single)
    for (int fcs = 0; fcs < 4; ++fcs)
    for (int chk = 0; chk <= 1; ++chk)
    for (int did = 0; did < 4; ++did) {
        for (int var = 0; var < 3; ++var) {
            uint8_t wd = (uint8_t)((var * 0x37 + single * 0x11 + did * 0x05) & 0xff);
            /* keep windowLog within common libzstd range: exp = wd >> 3 <= 21 */
            if ((wd >> 3) > 21) wd = (uint8_t)((21 << 3) | (wd & 7));
            size_t n = build_header(hdr, single, fcs, chk, did, wd,
                                    pick_dict(did, var), pick_fcs(fcs, single, var), 0);
            emit_header_record(hdr, n);
            count++;
        }
    }

    /* Explicit reserved-bit, bad-magic and truncated headers. */
    {
        size_t n = build_header(hdr, 1, 2, 0, 0, 0, 0, 42, 1);
        emit_header_record(hdr, n); count++;
        n = build_header(hdr, 1, 2, 1, 2, 0x4d, 0x1234, 42, 1);
        emit_header_record(hdr, n); count++;
        uint8_t bad[20];
        n = build_header(bad, 1, 2, 0, 0, 0, 0, 42, 0);
        bad[0] ^= 0xff;
        emit_header_record(bad, n); count++;
        for (size_t k = 0; k < 5; ++k) {
            emit_header_record(bad + 1, k); /* arbitrary short input */
            count++;
        }
    }

    /* Real libzstd frames: header fields compared against ZSTD_getFrameHeader. */
    uint8_t src[10000];
    for (size_t i = 0; i < sizeof src; ++i) src[i] = (uint8_t)(i * 37u + 11u);
    static const size_t sizes[] = {0, 1, 100, 10000};
    static const int levels[] = {1, 3, 9, 19};
    uint8_t *cbuf = (uint8_t *)malloc(20000);
    for (int si = 0; si < 4; ++si)
    for (int li = 0; li < 4; ++li)
    for (int chk = 0; chk <= 1; ++chk) {
        ZSTD_CCtx *cctx = ZSTD_createCCtx();
        if (!cctx) return 1;
        ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, levels[li]);
        ZSTD_CCtx_setParameter(cctx, ZSTD_c_checksumFlag, chk);
        size_t n = ZSTD_compress2(cctx, cbuf, 20000, src, sizes[si]);
        ZSTD_freeCCtx(cctx);
        if (ZSTD_isError(n)) continue;
        size_t hlen = n < 18 ? n : 18;
        emit_header_record(cbuf, hlen);
        count++;
    }
    free(cbuf);

    /* Raw/RLE block frames verified against libzstd decompression. */
    uint8_t raw0[4096], raw1[256], raw2[64];
    for (size_t i = 0; i < sizeof raw0; ++i) raw0[i] = (uint8_t)(i * 13u + 7u);
    for (size_t i = 0; i < sizeof raw1; ++i) raw1[i] = (uint8_t)(i * 7u + 3u);
    for (size_t i = 0; i < sizeof raw2; ++i) raw2[i] = (uint8_t)(i * 5u + 1u);
    uint8_t rle_zero = 0x00, rle_ab = 0xab, rle_5a = 0x5a;
    rawblk one[] = {{0, raw1, 7}};
    rawblk one64[] = {{0, raw2, 64}};
    rawblk big[] = {{0, raw0, 4096}};
    rawblk r1[] = {{1, &rle_zero, 1}};
    rawblk r16[] = {{1, &rle_ab, 16}};
    rawblk r257[] = {{1, &rle_5a, 257}};
    rawblk r5000[] = {{1, &rle_5a, 5000}};
    rawblk mix1[] = {{0, raw1, 5}, {1, &rle_ab, 20}};
    rawblk mix2[] = {{1, &rle_5a, 10}, {0, raw2, 33}};
    rawblk three[] = {{0, raw1, 1}, {0, raw2, 2}, {0, raw2 + 3, 3}};
    rawblk rawzero[] = {{0, raw1, 0}};
    if (!emit_block_case(one, 1, 4096)) return 1;
    if (!emit_block_case(one64, 1, 4096)) return 1;
    if (!emit_block_case(big, 1, 4096)) return 1;
    if (!emit_block_case(r1, 1, 5000)) return 1;
    if (!emit_block_case(r16, 1, 5000)) return 1;
    if (!emit_block_case(r257, 1, 5000)) return 1;
    if (!emit_block_case(r5000, 1, 5000)) return 1;
    if (!emit_block_case(mix1, 2, 5000)) return 1;
    if (!emit_block_case(mix2, 2, 5000)) return 1;
    if (!emit_block_case(three, 3, 5000)) return 1;
    if (!emit_block_case(rawzero, 1, 4096)) return 1;
    count += 11;

    /* Compressed blocks with raw/RLE literals and zero sequences. */
    uint8_t litbuf[6000];
    for (size_t i = 0; i < sizeof litbuf; ++i) litbuf[i] = (uint8_t)(i * 19u + 5u);
    static const size_t raw_lens[] = {0, 1, 7, 31, 100, 1000, 5000};
    for (size_t ci = 0; ci < sizeof raw_lens / sizeof raw_lens[0]; ++ci) {
        size_t len = raw_lens[ci];
        int sfmt = len < 32 ? 0 : len < 4096 ? 1 : 3;
        int seq = 1 + (int)(ci % 2);
        int er = emit_compressed_case(litbuf, len, 0, sfmt, seq);
        if (er < 0) return 1;
        count += er;
    }
    { int er = emit_compressed_case(litbuf, 7, 0, 2, 1); /* size_format 2 */
      if (er < 0) return 1;
      count += er; }
    { int er = emit_compressed_case(litbuf, 100, 0, 1, 2); /* seq 80 00 */
      if (er < 0) return 1;
      count += er; }
    { int er = emit_compressed_case(litbuf, 5000, 0, 3, 1); /* large 3-byte header */
      if (er < 0) return 1;
      count += er; }
    static const size_t rle_lens[] = {0, 1, 5, 31, 100, 5000};
    for (size_t ci = 0; ci < sizeof rle_lens / sizeof rle_lens[0]; ++ci) {
        size_t len = rle_lens[ci];
        int sfmt = len < 32 ? (ci % 2 ? 2 : 0) : len < 4096 ? 1 : 3;
        int seq = 1 + (int)(ci % 2);
        int er = emit_compressed_case(&rle_5a, len, 1, sfmt, seq);
        if (er < 0) return 1;
        count += er;
    }

    { /* malformed compressed-literal blocks */
        uint8_t cf[16384];
        size_t cl = build_compressed_lit_frame(cf, litbuf, 7, 0, 0, 1);
        if (cl == 0) return 1;
        cf[cl - 1] = 0x01; /* nonzero sequence count with no sequence data */
        if (!emit_error_case(cf, cl)) return 1;
        count++;
        cf[cl - 1] = 0x00;
        if (!emit_error_case(cf, cl - 1)) return 1; /* absent sequences byte */
        count++;
        if (!emit_error_case(cf, cl - 2)) return 1; /* truncated literals */
        count++;
    }

    /* Malformed frames that libzstd rejects and the raw/RLE model must reject. */
    uint8_t badframe[8192];
    size_t flen, plen;
    rawblk eb[] = {{0, raw1, 5}, {1, &rle_ab, 20}};
    uint8_t epayload[64];
    plen = expand_payload(epayload, eb, 2);
    flen = build_raw_frame(badframe, eb, 2, plen);
    {
        uint8_t t[8192]; size_t n;
        memcpy(t, badframe, flen); t[0] ^= 0xff;
        if (!emit_error_case(t, flen)) return 1;
        count++;
        memcpy(t, badframe, flen); t[4] |= 0x08;
        if (!emit_error_case(t, flen)) return 1;
        count++;
        if (!emit_error_case(t, 4)) return 1;
        count++;
        memcpy(t, badframe, flen); t[9] = (uint8_t)((t[9] & ~6u) | 6u);
        if (!emit_error_case(t, flen)) return 1;
        count++;
        if (!emit_error_case(t, flen - 1)) return 1;
        count++; /* truncated payload */
        memcpy(t, badframe, flen); t[5] = (uint8_t)(t[5] + 1);
        if (!emit_error_case(t, flen)) return 1;
        count++; /* content size mismatch */
        memcpy(t, badframe, flen); t[flen] = 0x00; n = flen + 1;
        if (!emit_error_case(t, n)) return 1;
        count++; /* trailing byte */
        rawblk rle[] = {{1, &rle_ab, 5}};
        n = build_raw_frame(t, rle, 1, 5);
        if (!emit_error_case(t, n - 1)) return 1;
        count++; /* missing RLE byte */
        rawblk huge[] = {{0, raw1, 5}};
        n = build_raw_frame(t, huge, 1, 200000);
        uint32_t hw = (200000u << 3) | 1u;
        t[9] = (uint8_t)(hw & 255);
        t[10] = (uint8_t)((hw >> 8) & 255);
        t[11] = (uint8_t)((hw >> 16) & 255);
        if (!emit_error_case(t, n)) return 1;
        count++; /* block > blockMax */
    }
    fprintf(stderr, "zstd_payload_vectors: %d records\n", count);
    return 0;
}
