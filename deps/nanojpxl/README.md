# nanojpxl

A minimal JPEG XL codec made for TinyEXR's JPEG XL compression
(`EXR_COMPRESSION_JXL`, a TinyEXR extension that OpenEXR cannot read). It
encodes and decodes lossless grayscale images of 16-bit integers, half floats or
floats, and decodes lossy (VarDCT) gray and RGB images. Plain C11, no libc, no
allocation: every call works in caller-provided memory.

## API

- `nanojpxl.h`: `nanojpxl_info`, `nanojpxl_info_type`,
  `nanojpxl_decode_workspace_size`, `nanojpxl_decode_{gray16,float16,float32}`,
  `nanojpxl_encode_bound`, `nanojpxl_encode_bound_float32`,
  `nanojpxl_encode_{gray16,float16,float32}`; for lossy images
  `nanojpxl_info_lossy`, `nanojpxl_decode_lossy_workspace_size` and
  `nanojpxl_decode_lossy`.
- `nanojpxl_exr.h`: compress and decompress a whole EXR block in TinyEXR's
  `TJXL` chunk layout, with optional quantisation (`mantissa_bits`).

## What it reads

Lossless: one grayscale image of 16-bit integers, half floats or floats in one Modular
frame, in a container or a
bare codestream: the Modular tools libjxl uses on such images (prefix and ANS
coding, LZ77, MA trees, all predictors, the weighted predictor, palette, groups,
permuted TOC). Anything else returns `NANOJPXL_ERROR_UNSUPPORTED`; squeeze and
RCT are not implemented.

## Lossy images

`nanojpxl_decode_lossy` reads an XYB-coded VarDCT image, gray or RGB, in one
frame, and returns linear light with BT.709 primaries as floats. It covers all
the transform sizes, multiple passes and groups, custom dequantisation tables,
gaborish and the edge-preserving filter. It does not do patches, splines, noise,
upsampling, LF frames, extra channels, YCbCr or ICC profiles; those return
`NANOJPXL_ERROR_UNSUPPORTED`. There is no lossy encoder here: TinyEXR writes
lossy files with libjxl, with patches, dots, noise and resampling off.

The output is close to libjxl's, not bit for bit the same. On the files of
`make test-lossy` (libjxl 0.11.1, distances 0.1 to 15, efforts 3 to 8), the
difference relative to `|value| + 1` averaged at most 1e-6 per file and was at
most 3e-5 for any sample. On four HDR photos it averaged under 1e-6 and reached
2e-4.

Sizes of TinyEXR files with the colour channels coded lossy (libjxl backend;
the other channels, such as alpha, stay lossless). PSNR is measured on
x/(1+x), so that bright highlights do not dominate:

| Image | lossless | distance 0.3 | distance 1 | distance 3 |
|---|---|---|---|---|
| Desk | 2,000,342 | 360,302 (32.9 dB) | 198,706 (30.7 dB) | 105,277 (28.7 dB) |
| Cannon | 1,550,940 | 241,153 (45.7 dB) | 113,906 (40.7 dB) | 43,670 (35.8 dB) |
| MtTamWest | 3,078,956 | 402,416 (46.6 dB) | 145,602 (43.6 dB) | 60,231 (41.8 dB) |
| StillLife | 3,222,424 | 277,603 (52.9 dB) | 124,404 (48.6 dB) | 71,326 (44.5 dB) |

The distance is libjxl's perceptual measure. It bounds no sample: for that,
use quantised chunks.

The lossy decoder is scalar and single-threaded, and has not been optimised or
benchmarked.

## What it writes

Gradient predictor, one-leaf tree, prefix codes, run-length LZ77, and a palette
over the sample values when that is smaller (16-bit samples only). Where all
samples end in zero bits, as quantised ones do, the leaf multiplier takes them
out (up to 15 bits; not with a palette). Single thread, no effort setting.

Sizes on the 13 natural images of the census (16-bit integer planes, 19.5 MB):

| Writer | Bytes |
|---|---|
| ZIP-like (byte split, delta, zlib 4, 16-line blocks) | 6,594,512 |
| libjxl 0.11.1 effort 2 | 5,689,350 |
| **nanojpxl** | 5,628,913 |
| libjxl effort 3 | 5,588,744 |
| libjxl effort 4 | 5,425,443 |
| libjxl effort 7 | 4,976,027 |

Speeds are under Performance below.

A context tree over the local activity was tried and dropped: with LZ77 and the
palette it saved under 3% and made decoding about 2.4 times slower.

## Float samples

JPEG XL codes a float image as the integers its bit patterns spell, so
`float16` takes and returns half bit patterns and `float32` takes `float`s, and
every value comes back exactly: NaN payloads, infinities, subnormals and -0.

Other software does not preserve all of that. In libjxl 0.11.1:

- decoding a half-float file, infinities and NaNs read as large finite numbers
  (65536 and up);
- encoding half floats through its API, 1024 subnormal patterns and the NaN
  payloads did not survive a round trip.

Finite half values and all float32 patterns written by nanojpxl read back
exactly in libjxl.

One libjxl behaviour is needed to read its float32 files. Where a tree splits
only on the gradient property and every leaf predicts by gradient, libjxl
computes that property without 32-bit wraparound. The decoder and the Lean
model do the same.

## EXR chunks

A `TJXL` chunk (version 2) holds up to three images: UINT channels as 16-bit
integers in high and low halves (JPEG XL has no 32-bit integer), HALF channels
as float16, FLOAT channels as float32. Version 1, with one 16-bit image for
everything, is still read. Version 3 holds lossy colour and is read by TinyEXR
(`src/exr_jxl.c`), not by `nanojpxl_exr_decompress`. For HALF a float16 stream is the same size as the
integer one. For FLOAT the only test so far, one synthetic OpenEXR image of
0.5 MB, gave 168 KB as float32 against 266 KB split. The layout is described in
`nanojpxl_exr.h`.

### Quantised (lossy) chunks

With `mantissa_bits` = n, HALF and FLOAT samples are rounded to n mantissa bits
and then coded losslessly, so any reader of the lossless form reads them. A
normal value moves by at most 2^-(n+1) of its magnitude; infinities, NaN and
UINT are kept, and nothing rounds to infinity. Subnormals are rounded to the
same step, so their error is absolute, not relative. A chunk that would not
shrink is stored raw and unrounded.

Whole-file sizes written by TinyEXR (HALF images from openexr-images):

| Image | lossless | n = 8 | n = 6 | n = 4 | ZIP |
|---|---|---|---|---|---|
| Desk | 2,059,463 | 1,648,536 | 1,228,938 | 819,586 | 2,308,715 |
| Cannon | 1,562,195 | 1,239,133 | 925,333 | 603,388 | 1,482,124 |
| MtTamWest | 3,155,368 | 2,624,027 | 1,957,637 | 1,302,720 | 3,540,261 |
| StillLife | 3,363,004 | 3,057,365 | 2,652,320 | 2,069,727 | 3,832,398 |

An image that started as 8-bit data gains little (`data/asakusa.exr`, about 250
distinct values: 667 KB lossless, 637 KB at 6 bits, 445 KB at 4).

## Validation

- `make test test-exr c11-gate freestanding-gate` (`test` needs libjxl, which
  also decodes every encoder output).
- `make lean-check lean-diff`: the Lean 4 model in `lean/`.
- `make test-lossy` (needs libjxl): the lossy decoder against libjxl, within a
  tolerance. `LOSSY_FILES` adds `name_WxH.raw` 16-bit planes.
- `make fuzz-lossy FUZZ_SECONDS=...`: libFuzzer on the lossy decoder.
- `make fuzz FUZZ_SECONDS=...`: libFuzzer with ASan and UBSan. ASan builds put
  red zones between workspace blocks, so overruns inside the workspace show up.
- `make safe-c-check safe-c-test`: strict Safe C (`-fsafe-c`) over the library
  sources, and the unit, EXR and lossy suites against the strict build
  (`SAFE_C_DIR` points at a safe-c release).
- `make test-regress safe-c-regress`: the inputs in `test/regression/` that
  fuzzers found, replayed through both fuzz targets under ASan and UBSan, and
  against the strict objects with UBSan. `lossy_epf_ring_bias.jxl` (found by
  the strict lossy fuzzer) fails only the second: it checks that the EPF row
  rings never form a pointer below their buffer.

The library is written in the checked subset of Safe C
(safe-c-project/safe-c). Buffers are passed as counted spans, and the
decoder's arena memory sits in `_Unchecked` struct fields read only through
span accessors (`NJ_SPAN_FN`), so every access is bounds-checked when built
with `safecc`. Other compilers see the annotations as empty
(`src/nanojpxl_safec.h`): the code stays plain C11, with the same output.
- The decoder gave pixels identical to the input on 620 libjxl 0.11.1 files
  (efforts 1 to 9); see `BASELINE.md`.
- On 320 libjxl float16 and float32 files (efforts 2, 3, 4, 7, 9) it gave the
  same bits as libjxl's own decoder. libjxl refused to encode 15 more.

There is no copy of ISO/IEC 18181 behind this: agreement with libjxl is the
reference.

## Performance

See also the [benchmark page](../../doc/jxl-bench.md).

`make bench` compares nanojpxl with system libjxl, and with jxldec when
`JXLDEC_DIR` points at its `dist/`, on 16-bit planes cut from OpenEXR test
images (`OPENEXR_IMAGES`, `BENCH_ARGS`). Decoded pixels are verified, and the
decoders run interleaved. It reports instructions and cycles per pixel next to
MB/s. To compare two builds on a busy machine, use
`bench/ab.sh rounds old-bench new-bench -- bench-arguments`.

The figures below are **provisional**: they were taken on a loaded machine
(Threadripper 1950X, one thread, gcc -O2). Instructions per pixel hardly depend
on the load; cycles do. "Before" is the first working version.

| case | before ins/px | now ins/px | cycles now/before |
|---|---|---|---|
| encode | 1842 | 240 | 0.12 |
| decode own files | 208 | 104 | 0.59 |
| decode libjxl effort 3 | 597 | 403 | 0.63 |
| decode libjxl effort 4 | 594 | 407 | 0.67 |
| decode libjxl effort 7 | 754 | 618 | 0.81 |

The output of the encoder is byte for byte what it was.

- **Encoder:** residuals are computed once per row, runs are found by a
  streaming state machine, sizes come from the symbol counts, the bit writer
  stores 32 bits at a time, and sections are written directly instead of being
  emitted first to measure them.
- **Own files:** one gradient leaf with previous-value copies needs no
  predictor state, so it has its own loop.
- **libjxl effort 3 and up:** with ANS, no LZ77 and only the gradient and
  weighted predictors, the loop reads neighbours from the output rows. When the
  tree splits only on the weighted predictor's error it becomes a table.

The generic loop still handles everything else, and is the reference:
`make fuzz-diff` compares the fast paths with a build without them
(`NJ_NO_FAST_PATHS`) on mutated streams.

## Origin and license

The bit reader, entropy decoder, Modular core and the whole lossy decoder are
cut from [jxldec](https://github.com/kjk/jxldec) (MIT, a port of jxl-oxide; its
author describes it as AI-assisted). See `LICENSE`. The lossy code is checked
against libjxl by testing and fuzzing only; the Lean model does not cover it.
