/*
 * nanozstd_exr test: OpenEXR ZSTD chunk container.
 *
 * The container produced by nanozstd_exr_compress is decoded here by an
 * independent reader (libzstd + the documented transform) and compared with
 * the original packed chunk; nanozstd_exr_decompress must reproduce it too.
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
#include "nanozstd_exr.h"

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

static uint32_t rng_state = 42;
static uint32_t rng(void) {
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 17;
  rng_state ^= rng_state << 5;
  return rng_state;
}

static uint64_t rd64(const uint8_t *p) {
  uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v |= (uint64_t)p[i] << (8 * i);
  return v;
}

static uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

/* Independent decoder of the documented container format. */
static int reference_decode(const nanozstd_exr_row *rows, size_t num_rows,
                            const uint8_t *src, size_t src_size,
                            uint8_t *dst, size_t dst_size) {
  uint64_t magic = 8248453963162350458ull;
  uint32_t format, flags;
  size_t frame_size, half = 0, four = 0, i, k, pos = 0;
  uint8_t *inner;
  size_t inner_size, got;
  size_t seg[2], elems[2], at[2];

  if (src_size < 24 || rd64(src) != magic) return -1;
  format = rd32(src + 8);
  flags = rd32(src + 12);
  frame_size = (size_t)rd64(src + 16);
  if (frame_size != src_size - 24) return -2;
  if (!((format == 1 && flags == 0) || (format == 2 && (flags & ~1u) == 0)))
    return -3;
  if (format == 1 && flags != 0) return -4;
  for (i = 0; i < num_rows; ++i) {
    if (rows[i].elem_size == 4) four += (size_t)rows[i].elems * 4;
    else half += (size_t)rows[i].elems * 2;
  }
  if (half + four != dst_size) return -5;
  inner_size = dst_size + (half ? 8 : 0) + (dst_size > half ? 8 : 0);
  inner = (uint8_t *)malloc(inner_size);
  got = ZSTD_decompress(inner, inner_size, src + 24, frame_size);
  if (ZSTD_isError(got) || got != inner_size) {
    free(inner);
    return -6;
  }
  memset(seg, 0, sizeof seg);
  memset(elems, 0, sizeof elems);
  {
    size_t len[2];
    len[0] = half;
    len[1] = dst_size - half;
    for (k = 0; k < 2; ++k) {
      if (!len[k]) continue;
      if (pos + 8 > inner_size) { free(inner); return -7; }
      if (rd64(inner + pos) != (uint64_t)len[k]) { free(inner); return -8; }
      pos += 8;
      seg[k] = pos;
      elems[k] = len[k] / (k ? 4 : 2);
      pos += len[k];
    }
    if (pos != inner_size) { free(inner); return -9; }
  }
  at[0] = at[1] = 0;
  pos = 0;
  for (i = 0; i < num_rows; ++i) {
    unsigned es = rows[i].elem_size;
    unsigned kk = es == 4;
    uint32_t prev = 0;
    for (k = 0; k < rows[i].elems; ++k) {
      size_t g = at[kk] + k;
      uint32_t v = 0;
      unsigned b;
      for (b = 0; b < es; ++b)
        v |= (uint32_t)inner[seg[kk] + g + (size_t)b * elems[kk]] << (8 * b);
      if (format == 2) v += prev;
      prev = v;
      for (b = 0; b < es; ++b) dst[pos + b] = (uint8_t)(v >> (8 * b));
      pos += es;
    }
    at[kk] += rows[i].elems;
  }
  free(inner);
  return 0;
}

static void test_layout(unsigned width, unsigned rows2, unsigned rows4,
                        unsigned elems2, unsigned elems4, int delta,
                        int randomize) {
  nanozstd_exr_row rows[32];
  size_t num_rows = 0, packed = 0, i, j;
  uint8_t *src, *chunk, *out, *scratch;
  size_t chunk_size, got, bound, scratch_size;
  unsigned w = 0;

  for (i = 0; i < rows2; ++i) {
    rows[num_rows].elem_size = 2;
    rows[num_rows++].elems = elems2;
    packed += (size_t)elems2 * 2;
  }
  for (i = 0; i < rows4; ++i) {
    rows[num_rows].elem_size = 4;
    rows[num_rows++].elems = elems4;
    packed += (size_t)elems4 * 4;
  }
  (void)width;
  src = (uint8_t *)malloc(packed ? packed : 1);
  for (i = 0; i < packed; ++i) {
    if (randomize)
      src[i] = (uint8_t)rng();
    else
      src[i] = (uint8_t)((i / 3) & 0x3f); /* compressible */
  }
  /* keep 16-bit samples in a narrow range so delta and planes compress */
  if (!randomize)
    for (i = 0; i + 1 < packed; i += 2) src[i + 1] = 0x3c;
  bound = nanozstd_exr_compress_bound(packed);
  scratch_size = nanozstd_exr_scratch_size(packed);
  chunk = (uint8_t *)malloc(bound);
  out = (uint8_t *)malloc(packed ? packed : 1);
  scratch = (uint8_t *)malloc(scratch_size ? scratch_size : 1);
  chunk_size = nanozstd_exr_compress(rows, num_rows, delta, src, packed,
                                     scratch, scratch_size, chunk, bound);
  CHECK(!nanozstd_is_error(chunk_size), "compress rows2=%u rows4=%u delta=%d",
        rows2, rows4, delta);
  if (nanozstd_is_error(chunk_size)) goto done;
  CHECK(chunk_size <= packed, "container grew (%zu > %zu)", chunk_size, packed);
  if (chunk_size < packed) {
    uint8_t *ref = (uint8_t *)malloc(packed ? packed : 1);
    int rc = reference_decode(rows, num_rows, chunk, chunk_size, ref, packed);
    CHECK(rc == 0, "reference decode rc=%d", rc);
    if (rc == 0) CHECK(memcmp(ref, src, packed) == 0, "reference content");
    free(ref);
  }
  memset(out, 0xAA, packed ? packed : 1);
  got = nanozstd_exr_decompress(rows, num_rows, chunk, chunk_size, scratch,
                                scratch_size, out, packed);
  CHECK(got == packed, "roundtrip size %zu != %zu", got, packed);
  if (got == packed) CHECK(memcmp(out, src, packed) == 0, "roundtrip content");

  /* Corruption: bad magic and truncated frame must be rejected. */
  if (chunk_size >= 24 && chunk_size < packed) {
    chunk[0] ^= 0xFF;
    got = nanozstd_exr_decompress(rows, num_rows, chunk, chunk_size, scratch,
                                  scratch_size, out, packed);
    CHECK(nanozstd_is_error(got), "bad magic accepted");
    chunk[0] ^= 0xFF;
    got = nanozstd_exr_decompress(rows, num_rows, chunk, chunk_size - 1,
                                  scratch, scratch_size, out, packed);
    CHECK(nanozstd_is_error(got), "truncated frame accepted");
  }
  (void)w;
done:
  free(src);
  free(chunk);
  free(out);
  free(scratch);
}

int main(void) {
  test_layout(0, 1, 0, 1, 0, 0, 0);
  test_layout(0, 1, 0, 1, 0, 1, 0);
  test_layout(0, 4, 2, 64, 32, 1, 0);
  test_layout(0, 4, 2, 64, 32, 0, 0);
  test_layout(0, 0, 3, 0, 100, 1, 0);
  test_layout(0, 3, 0, 100, 0, 0, 0);
  test_layout(0, 2, 2, 300, 300, 1, 1);
  test_layout(0, 8, 8, 128, 64, 1, 0);
  test_layout(0, 1, 1, 500, 500, 1, 1);
  printf("%d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
