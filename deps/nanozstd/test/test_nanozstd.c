/*
 * nanozstd unit test: differential against upstream libzstd.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include <zstd.h>

#include "nanozstd.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond, ...)                          \
  do {                                            \
    checks++;                                     \
    if (!(cond)) {                                \
      failures++;                                 \
      fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
      fprintf(stderr, __VA_ARGS__);                \
      fprintf(stderr, "\n");                       \
    }                                             \
  } while (0)

static uint32_t rng_state = 12345;
static uint32_t rng(void) {
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 17;
  rng_state ^= rng_state << 5;
  return rng_state;
}

static void gen(uint8_t *p, size_t n, int kind) {
  size_t i;
  switch (kind) {
    case 0:
      memset(p, 0, n);
      break;
    case 1:
      memset(p, 0x5a, n);
      break;
    case 2:
      for (i = 0; i < n; ++i) p[i] = (uint8_t)rng();
      break;
    case 3: /* short period */
      for (i = 0; i < n; ++i) p[i] = (uint8_t)("abcdefgh"[i & 7]);
      break;
    case 4: /* runs */
      i = 0;
      while (i < n) {
        size_t run = 1 + (rng() % 40);
        uint8_t v = (uint8_t)rng();
        while (run-- && i < n) p[i++] = v;
      }
      break;
    case 5: { /* text-ish */
      static const char text[] =
          "the quick brown fox jumps over the lazy dog [0123456789] ";
      for (i = 0; i < n; ++i)
        p[i] = (uint8_t)text[rng() % (sizeof(text) - 1)];
      break;
    }
    case 6: /* 16-bit half-float-like image rows */
      for (i = 0; i + 1 < n; i += 2) {
        uint16_t v = (uint16_t)(0x3c00 + (rng() % 64));
        p[i] = (uint8_t)v;
        p[i + 1] = (uint8_t)(v >> 8);
      }
      break;
    case 7: /* mixed compressible / random */
      for (i = 0; i < n; ++i) {
        if ((i / 1000) % 3 == 0)
          p[i] = (uint8_t)rng();
        else
          p[i] = (uint8_t)(i & 0x3f);
      }
      break;
    case 8: /* skewed over all 256 values: FSE-coded Huffman weights */
      for (i = 0; i < n; ++i)
        p[i] = (uint8_t)(255 - ((rng() % 256) * (rng() % 256)) / 255);
      break;
    case 9: { /* Fibonacci frequencies: a Huffman tree far past 11 bits */
      uint32_t fib[20], total = 0, r;
      unsigned s;
      for (s = 0; s < 20; ++s) {
        fib[s] = s < 2 ? 1u : fib[s - 1] + fib[s - 2];
        total += fib[s];
      }
      for (i = 0; i < n; ++i) {
        r = rng() % total;
        for (s = 0; r >= fib[s]; ++s) r -= fib[s];
        p[i] = (uint8_t)(s * 11);
      }
      break;
    }
    case 10: /* compressible and random stretches: compressed and raw blocks
              * alternate, and matches reach back over both */
      for (i = 0; i < n; ++i)
        p[i] = ((i / 20000) & 1u) ? (uint8_t)rng()
                                  : (uint8_t)((i % 97) ^ (i / 5000));
      break;
    case 11: /* sixteen equally likely values: every code is 4 bits, so the
              * tree description is the direct one */
      for (i = 0; i < n; ++i) p[i] = (uint8_t)(rng() % 16);
      break;
    case 12: /* a repeat, a long stretch with none (so the parser skips), then
              * another, found late and extended backward */
      for (i = 0; i < n; ++i) {
        const size_t q = i % 1600;
        p[i] = (q >= 100 && q < 200) || (q >= 1300 && i >= 100)
                   ? p[i - 100]
                   : (uint8_t)rng();
      }
      break;
    default: /* long-range repeats */
      for (i = 0; i < n; ++i)
        p[i] = (uint8_t)((i % 997) < 500 ? (i % 13) : (rng() & 0xff));
      break;
  }
}

static void test_one(const uint8_t *data, size_t n, int level) {
  size_t bound = ZSTD_compressBound(n);
  uint8_t *ref = (uint8_t *)malloc(bound);
  uint8_t *mine = (uint8_t *)malloc(nanozstd_compress_bound(n) + 1);
  uint8_t *out = (uint8_t *)malloc(n ? n : 1);
  size_t ref_size, mine_size, got;
  int kind, tier;

  for (kind = 0; kind < 14; ++kind) {
    int before = failures;
    gen((uint8_t *)data, n, kind);
    ref_size = ZSTD_compress(ref, bound, data, n, level);
    CHECK(!ZSTD_isError(ref_size), "libzstd compress n=%zu level=%d kind=%d",
          n, level, kind);
    if (ZSTD_isError(ref_size)) continue;
    got = nanozstd_decompress(out, n, ref, ref_size);
    CHECK(!nanozstd_is_error(got) && got == n, "decode libzstd n=%zu level=%d kind=%d got=%zu %s",
          n, level, kind, got, nanozstd_is_error(got) ? nanozstd_error_string(got) : "");
    if (!nanozstd_is_error(got) && got == n)
      CHECK(memcmp(out, data, n) == 0, "content libzstd n=%zu kind=%d", n, kind);

    /* both encoder tiers: newest position only (1), chain and lazy (6) */
    for (tier = 1; tier <= 6; tier += 5) {
      mine_size = nanozstd_compress(mine, nanozstd_compress_bound(n), data, n, tier);
      CHECK(!nanozstd_is_error(mine_size), "nanozstd compress n=%zu kind=%d tier=%d: %s", n,
            kind, tier, nanozstd_is_error(mine_size) ? nanozstd_error_string(mine_size) : "");
      if (nanozstd_is_error(mine_size)) continue;
      got = ZSTD_decompress(out, n, mine, mine_size);
      CHECK(!ZSTD_isError(got) && got == n, "libzstd decode nano n=%zu kind=%d tier=%d got=%zu (%s)",
            n, kind, tier, got, ZSTD_isError(got) ? ZSTD_getErrorName(got) : "");
      if (!ZSTD_isError(got) && got == n)
        CHECK(memcmp(out, data, n) == 0, "libzstd content nano n=%zu kind=%d tier=%d", n, kind, tier);
      memset(out, 0xAA, n);
      got = nanozstd_decompress(out, n, mine, mine_size);
      CHECK(!nanozstd_is_error(got) && got == n, "self decode n=%zu kind=%d tier=%d", n, kind, tier);
      if (!nanozstd_is_error(got) && got == n)
        CHECK(memcmp(out, data, n) == 0, "self content n=%zu kind=%d tier=%d", n, kind, tier);
    }
    if (failures != before) {
      printf("first failing case: n=%zu level=%d kind=%d\n", n, level, kind);
      return;
    }
  }
  free(ref);
  free(mine);
  free(out);
}

/* A destination smaller than the content, in frames that declare no size: the
 * decoder must say so and write nothing past it. The buffers are exact, so
 * that the sanitizer sees a byte too many. */
static void test_small_destination(void) {
  static uint8_t data[40000], frame[60000];
  ZSTD_CCtx *cctx = ZSTD_createCCtx();
  int kind;
  size_t cap, k;
  ZSTD_CCtx_setParameter(cctx, ZSTD_c_contentSizeFlag, 0);
  for (kind = 0; kind < 14; ++kind) {
    size_t n;
    gen(data, sizeof(data), kind);
    n = ZSTD_compress2(cctx, frame, sizeof(frame), data, sizeof(data));
    CHECK(!ZSTD_isError(n), "compress without size kind=%d", kind);
    for (k = 0; k < 6; ++k) {
      uint8_t *out;
      size_t got;
      cap = k == 5 ? sizeof(data) - 1 : (k * k * k * 100 + 1);
      out = (uint8_t *)malloc(cap);
      got = nanozstd_decompress(out, cap, frame, n);
      CHECK(got == NANOZSTD_ERROR_DST_TOO_SMALL, "kind=%d cap=%zu: %s", kind,
            cap, nanozstd_is_error(got) ? nanozstd_error_string(got) : "ok");
      free(out);
    }
  }
  ZSTD_freeCCtx(cctx);
}

/* Sequence tables in "repeat" mode in the first block: there is none. */
static void test_repeat_without_table(void) {
  /* magic, no content size, 1 KB window; a last, compressed block of 4 bytes:
   * no literals, one sequence, all three modes "repeat", a bitstream byte */
  static const uint8_t frame[] = {0x28, 0xb5, 0x2f, 0xfd, 0x00, 0x00, 0x25,
                                  0x00, 0x00, 0x00, 0x01, 0xfc, 0x01};
  uint8_t out[64];
  size_t got = nanozstd_decompress(out, sizeof(out), frame, sizeof(frame));
  CHECK(got == NANOZSTD_ERROR_CORRUPT, "repeat without a table: %s",
        nanozstd_is_error(got) ? nanozstd_error_string(got) : "accepted");
}

/* Zero sequences written in the two-byte count form (0x80 0x00): libzstd
 * takes the block as its literals alone, so must we; a byte after the count
 * is corrupt in both. */
static void test_zero_sequences_long_count(void) {
  /* magic, no content size, 1 KB window; a last, compressed block of 6 (7)
   * bytes: raw literals "abc", sequence count 0 in two bytes (and a stray 0) */
  static const uint8_t ok[] = {0x28, 0xb5, 0x2f, 0xfd, 0x00, 0x00, 0x35, 0x00,
                               0x00, 0x18, 'a',  'b',  'c',  0x80, 0x00};
  static const uint8_t bad[] = {0x28, 0xb5, 0x2f, 0xfd, 0x00, 0x00, 0x3d, 0x00,
                                0x00, 0x18, 'a',  'b',  'c',  0x80, 0x00, 0x00};
  uint8_t out[64];
  size_t ref = ZSTD_decompress(out, sizeof(out), ok, sizeof(ok));
  size_t got = nanozstd_decompress(out, sizeof(out), ok, sizeof(ok));
  CHECK(!ZSTD_isError(ref) && ref == 3, "libzstd zero count: %s",
        ZSTD_isError(ref) ? ZSTD_getErrorName(ref) : "size");
  CHECK(got == 3 && memcmp(out, "abc", 3) == 0, "zero count in two bytes: %s",
        nanozstd_is_error(got) ? nanozstd_error_string(got) : "wrong output");
  ref = ZSTD_decompress(out, sizeof(out), bad, sizeof(bad));
  got = nanozstd_decompress(out, sizeof(out), bad, sizeof(bad));
  CHECK(ZSTD_isError(ref), "libzstd accepts a byte after a zero count");
  CHECK(got == NANOZSTD_ERROR_CORRUPT, "a byte after a zero count: %s",
        nanozstd_is_error(got) ? nanozstd_error_string(got) : "accepted");
}

int main(void) {
  static const size_t sizes[] = {0,    1,     2,     3,      4,      5,
                                 7,    8,     15,    16,     31,     63,
                                 100,  255,   256,   257,    1000,   1024,
                                 4095, 4096,  4097,  16383,  16384,  16385,
                                 32768, 65536, 131071, 131072, 131073, 200000};
  size_t si;
  int level;
  uint8_t *data = (uint8_t *)malloc(200000);
  for (si = 0; si < sizeof(sizes) / sizeof(sizes[0]); ++si) {
    for (level = 1; level <= 19; level += (level < 5 ? 2 : 8)) {
      test_one(data, sizes[si], level);
    }
  }
  free(data);
  test_small_destination();
  test_repeat_without_table();
  test_zero_sequences_long_count();
  printf("%d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
