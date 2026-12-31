# Changelog

## Unreleased

- Added CMake build, install (`find_package(tinyexr)`, `tinyexr::tinyexr`) and
  `tinyexr.pc` pkg-config support.
- Added allocator-failure (OOM) test suite (`make test-oom`) exercising every
  public load/save/reader/writer path.
- Added randomized lossless round-trip property tests (`make test-prop`).
- Added performance regression gate (`make perf-gate`, nightly CI hard gate).
- Added Lean formalization of mipmap pyramid geometry and downsample spans
  (`lean/Exr/Mip.lean`, `make mip-diff`) and a Rocq (Coq) mirror (`rocq/`).
- Added `make fuzz-v3-jxl` full-format JXL fuzzer target.
- Integrated the EB1 error-bounded FLOAT codec as `EXR_COMPRESSION_EB1`
  (TinyEXR extension; configured by `eb1_epsilon` / `eb1_mode` attributes;
  not valid for deep parts), with standalone and end-to-end tests (`make test-eb1`).
- `.gitignore` now ignores local build/OS scratch artifacts; docs for threading
  and ownership contracts (`doc/threading.md`).

## 3.5.0

- Pure-C11 v3 API (`include/exr.h`, `src/*.c`) with DWA intentionally
  unsupported.
- Codecs: NONE, RLE, ZIP, ZIPS, PIZ, PXR24, B44/B44A, ZSTD (OpenEXR 3.5 layout,
  compression 13; compression 12 read and rewritten), HTJ2K; optional JPEG XL.
- Scanline, tiled (ONE_LEVEL/MIPMAP/RIPMAP), multipart, deep and spectral
  images; streaming block I/O; custom attributes; allocator hook; runtime SIMD
  dispatch; freestanding/WASM support.
- Lean formalization and differential validation gates under `lean/`.
