/*
 * nanozstd - libFuzzer target for the decoder, against libzstd. The input is a
 * destination size and a frame: whatever libzstd decodes into that size,
 * nanozstd must decode to the same bytes (dictionaries and concatenated or
 * skippable frames are outside its profile).
 *
 * The reference is the vendored libzstd built with HUF_DISABLE_FAST_DECODE and
 * HUF_FORCE_DECOMPRESS_X1: its fast loop and its two-symbol decoder accept some
 * damaged streams that the strict one, and nanozstd, reject.
 *
 * One difference remains: nanozstd holds every block to Block_Maximum_Size, the
 * smaller of the window and 128 KB (RFC 8878), which libzstd does not check
 * against a small window.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nanozstd.h"
#include "tinyexr_zstd.h"

size_t tinyexr_zstd_ZSTD_findFrameCompressedSize(const void *src, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  nanozstd_frame_info info;
  size_t cap, got, ref;
  uint8_t *out, *want;
  if (size < 3) return 0;
  cap = (size_t)data[0] | ((size_t)data[1] << 8) | ((size_t)(data[2] & 3) << 16);
  data += 3;
  size -= 3;
  /* exactly the destination, so that a byte too many is caught */
  out = malloc(cap ? cap : 1);
  want = malloc(cap ? cap : 1);
  if (out && want) {
    got = nanozstd_decompress(out, cap, data, size);
    ref = tinyexr_zstd_decompress(want, cap, data, size);
    if (!nanozstd_is_error(got) && got > cap) abort();
    if (!tinyexr_zstd_is_error(ref) &&
        nanozstd_frame_scan(data, size, &info) == 0 &&
        info.dictionary_id == 0 &&
        tinyexr_zstd_ZSTD_findFrameCompressedSize(data, size) == size) {
      const int oversized = got == NANOZSTD_ERROR_CORRUPT &&
                            info.window_size < 131072u &&
                            (unsigned long long)ref > info.window_size;
      if (!oversized && (got != ref || memcmp(out, want, ref) != 0)) {
        fprintf(stderr, "libzstd %zu bytes, nanozstd %s\n", ref,
                nanozstd_is_error(got) ? nanozstd_error_string(got) : "differs");
        abort();
      }
    }
  }
  free(out);
  free(want);
  return 0;
}
