/*
 * nanozstd - libFuzzer target for the encoder: libzstd and nanozstd must both
 * return the input from its frame.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <zstd.h>

#include "nanozstd.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  const size_t bound = nanozstd_compress_bound(size);
  uint8_t *frame = malloc(bound), *out = malloc(size ? size : 1);
  uint8_t *in = malloc(size ? size : 1); /* exact, to catch over-reads */
  if (frame && out && in) {
    size_t n, got;
    int tier;
    if (size) memcpy(in, data, size);
    for (tier = 1; tier <= 6; tier += 5) { /* both encoder tiers */
      n = nanozstd_compress(frame, bound, in, size, tier);
      if (nanozstd_is_error(n)) abort();
      got = ZSTD_decompress(out, size, frame, n);
      if (ZSTD_isError(got) || got != size || memcmp(out, in, size)) abort();
      memset(out, 0, size ? size : 1);
      got = nanozstd_decompress(out, size, frame, n);
      if (got != size || memcmp(out, in, size)) abort();
    }
  }
  free(frame);
  free(out);
  free(in);
  return 0;
}
