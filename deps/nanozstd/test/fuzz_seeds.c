/*
 * nanozstd - write fuzz_decode seeds: libzstd frames of several shapes, each
 * behind the three-byte destination size the target expects.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <zstd.h>

static uint32_t state = 5;
static uint32_t rng(void) {
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}

int main(int argc, char **argv) {
  static const size_t sizes[] = {1, 40, 300, 2000, 9000};
  static const int levels[] = {1, 3, 19};
  static uint8_t in[9000], out[16000];
  ZSTD_CCtx *cctx = ZSTD_createCCtx();
  size_t s, i;
  int kind, l, flags, count = 0;
  if (argc < 2) return 2;
  for (s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s)
    for (kind = 0; kind < 4; ++kind)
      for (l = 0; l < 3; ++l)
        for (flags = 0; flags < 3; ++flags) {
          char path[4096];
          FILE *f;
          size_t n, m = sizes[s];
          for (i = 0; i < m; ++i)
            in[i] = kind == 0   ? (uint8_t)(rng() % 7)
                    : kind == 1 ? (uint8_t)("the quick brown fox "[rng() % 20])
                    : kind == 2 ? (uint8_t)((i % 50 < 30) ? i % 9 : rng())
                                : (uint8_t)((rng() % 16) * (rng() % 16));
          ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, levels[l]);
          ZSTD_CCtx_setParameter(cctx, ZSTD_c_contentSizeFlag, flags != 1);
          ZSTD_CCtx_setParameter(cctx, ZSTD_c_checksumFlag, flags == 2);
          n = ZSTD_compress2(cctx, out, sizeof(out), in, m);
          if (ZSTD_isError(n)) continue;
          snprintf(path, sizeof(path), "%s/s%d", argv[1], count++);
          f = fopen(path, "wb");
          if (!f) return 1;
          fputc((int)(m & 255), f);
          fputc((int)(m >> 8), f);
          fputc((int)(m >> 16), f);
          fwrite(out, 1, n, f);
          fclose(f);
        }
  ZSTD_freeCCtx(cctx);
  printf("%d seeds\n", count);
  return 0;
}
