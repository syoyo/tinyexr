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
    case 5: /* text-ish */
      for (i = 0; i < n; ++i)
        p[i] = (uint8_t)("the quick brown fox jumps over the lazy dog "
                        "[0123456789] "[rng() % 68]);
      break;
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
  int kind;

  for (kind = 0; kind < 9; ++kind) {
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

    mine_size = nanozstd_compress(mine, nanozstd_compress_bound(n), data, n, 1);
    CHECK(!nanozstd_is_error(mine_size), "nanozstd compress n=%zu kind=%d: %s", n,
          kind, nanozstd_is_error(mine_size) ? nanozstd_error_string(mine_size) : "");
    if (nanozstd_is_error(mine_size)) continue;
    got = ZSTD_decompress(out, n, mine, mine_size);
    CHECK(!ZSTD_isError(got) && got == n, "libzstd decode nano n=%zu kind=%d got=%zu (%s)",
          n, kind, got, ZSTD_isError(got) ? ZSTD_getErrorName(got) : "");
    if (!ZSTD_isError(got) && got == n)
      CHECK(memcmp(out, data, n) == 0, "libzstd content nano n=%zu kind=%d", n, kind);
    memset(out, 0xAA, n);
    got = nanozstd_decompress(out, n, mine, mine_size);
    CHECK(!nanozstd_is_error(got) && got == n, "self decode n=%zu kind=%d", n, kind);
    if (!nanozstd_is_error(got) && got == n)
      CHECK(memcmp(out, data, n) == 0, "self content n=%zu kind=%d", n, kind);
    if (failures != before) {
      printf("first failing case: n=%zu level=%d kind=%d\n", n, level, kind);
      return;
    }
  }
  free(ref);
  free(mine);
  free(out);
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
  printf("%d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
