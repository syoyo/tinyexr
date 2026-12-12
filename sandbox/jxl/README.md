<!-- Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors. SPDX-License-Identifier: BSD-3-Clause -->
# Lossless JPEG XL for EXR: measurement

`make jxl-bench`, then `build/jxl_bench in.exr ...` (needs system libjxl; add
`JXLDEC_DIR=<jxldec>/dist` to the make command to cross-check with jxldec).
Single thread, 256-line blocks, 16-bit integer bit patterns. Run with libjxl
0.11.1 and jxldec 664a760.

**Warning: do not use effort 1 to write.** libjxl 0.11.1's "fast lossless" path writes out of
bounds on incompressible 16-bit images about 256 wide or narrower (reproduced with plain libjxl on
random data at 256×256, 256×64 and 64×256). TinyEXR writes with effort 4. The e1 rows below are
kept as measurements only.

## Natural images (9 openexr-images ScanLines + asakusa, aggregate)

| Codec | Ratio | Size vs ZIP | Encode MB/s | Decode MB/s | jxldec MB/s |
|---|---:|---:|---:|---:|---:|
| ZIP | 2.03x | — | 51 | 264 | |
| ZSTD | 1.97x | +2.9% | 77 | 156 | |
| PIZ | 2.05x | -1.2% | 46 | 128 | |
| HTJ2K256 | 2.15x | -5.8% | 69 | 116 | |
| JXL gray e1 | 2.13x | -4.7% | 164 | 74 | 126 |
| JXL gray e3 | 2.44x | -16.9% | 16 | 20 | 20 |
| JXL color e3 | 2.50x | -18.9% | 17 | 21 | 21 |
| JXL gray e7 | 2.64x | -23.1% | 1 | 13 | 15 |
| JXL color e7 | 2.73x | -25.6% | 1 | 12 | 13 |

"gray" stacks all channel planes into one image; "color" codes RGB(A) as such.

## ColorChecker chart (flat patches: a best case, not typical spectral data)

| File (raw size) | ZIP | ZSTD | HTJ2K | JXL e1 | JXL e3 | JXL e7 |
|---|---:|---:|---:|---:|---:|---:|
| 404 channels (116 MB) | 5.51 MB | 3.61 MB | 13.6 MB | 0.38 MB | 2.36 MB | 0.29 MB |
| Fourier coefficients (58 MB) | 1.87 MB | 2.00 MB | 2.81 MB | 0.11 MB | 0.43 MB | 0.11 MB |

Every stream decoded bit-exactly with both libjxl and jxldec.
