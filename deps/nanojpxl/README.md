# nanojpxl

A minimal lossless JPEG XL codec for 16-bit grayscale images, made for
TinyEXR's JPEG XL compression (`EXR_COMPRESSION_JXL`, a TinyEXR extension that
OpenEXR cannot read). Plain C11, no libc, no allocation: every call works in
caller-provided memory.

## API

- `nanojpxl.h`: `nanojpxl_info`, `nanojpxl_decode_workspace_size`,
  `nanojpxl_decode_gray16`, `nanojpxl_encode_bound`, `nanojpxl_encode_gray16`.
- `nanojpxl_exr.h`: compress and decompress a whole EXR block in TinyEXR's
  `TJXL` chunk layout.

## What it reads

One 16-bit integer grayscale image in one Modular frame, in a container or a
bare codestream: the Modular tools libjxl uses on such images (prefix and ANS
coding, LZ77, MA trees, all predictors, the weighted predictor, palette, groups,
permuted TOC). Anything else returns `NANOJPXL_ERROR_UNSUPPORTED`; squeeze, RCT
and VarDCT are not implemented.

## What it writes

Gradient predictor, one-leaf tree, prefix codes, run-length LZ77, and a palette
over the sample values when that is smaller. Single thread, no effort setting.

Sizes on the 13 natural images of the census (16-bit integer planes, 19.5 MB):

| Writer | Bytes |
|---|---|
| ZIP-like (byte split, delta, zlib 4, 16-line blocks) | 6,594,512 |
| libjxl 0.11.1 effort 2 | 5,689,350 |
| **nanojpxl** | 5,628,913 |
| libjxl effort 3 | 5,588,744 |
| libjxl effort 4 | 5,425,443 |
| libjxl effort 7 | 4,976,027 |

It encodes at roughly the speed of libjxl effort 4. It decodes its own files
several times faster than libjxl's, whose trees use the weighted predictor.
On libjxl's files it is slower than jxldec, which it was cut from, because
jxldec's specialised loops were left out.

A context tree over the local activity was tried and dropped: with LZ77 and the
palette it saved under 3% and made decoding about 2.4 times slower.

## Validation

- `make test test-exr c11-gate freestanding-gate` (`test` needs libjxl, which
  also decodes every encoder output).
- `make lean-check lean-diff`: the Lean 4 model in `lean/`.
- `make fuzz FUZZ_SECONDS=...`: libFuzzer with ASan and UBSan. ASan builds put
  red zones between workspace blocks, so overruns inside the workspace show up.
- The decoder gave pixels identical to the input on 620 libjxl 0.11.1 files
  (efforts 1 to 9); see `BASELINE.md`.

There is no copy of ISO/IEC 18181 behind this: agreement with libjxl is the
reference.

## Origin and license

The bit reader, entropy decoder and Modular core are cut from
[jxldec](https://github.com/kjk/jxldec) (MIT, a port of jxl-oxide). See
`LICENSE`.
