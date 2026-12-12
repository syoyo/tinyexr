# Baseline: what libjxl writes for TinyEXR's kind of image

Recorded 2026-12-12 with libjxl 0.11.1 (lossless, 16-bit grayscale, linear,
codestream level 10) and jxldec 664a760 instrumented to log coding tools.
Images: stacked planes of 13 EXR files plus flat, gradient, noise, few-colour,
block, repeating and smooth images from 1x1 to 2100x64. 620 files at efforts
1-9, all decoded bit-exactly by jxldec.

| Tool | Seen |
| --- | --- |
| Container | always `signature`, `ftyp`, `jxll`, `jxlc`; never `jxlp` |
| Frame | one Modular frame; no flags, filters, upsampling or extra passes |
| Groups | size shift 1 and 2; multiple groups; multiple LF groups (width 2100) |
| TOC | permuted in some files (efforts 2-9) |
| MA tree | global, and local trees in some files; leaf offset 0, multiplier 1 |
| Tree properties | 0-5 and 8-15 (15 = weighted predictor error); none >= 16 |
| Predictors | 5 (gradient) and 6 (weighted) only |
| Entropy | prefix (all efforts), ANS (2-9), one or many clusters |
| LZ77 | efforts 1, 7, 8, 9, including 2-D special distances |
| Transforms | palette on one channel, no deltas, predictor 0; no RCT, no squeeze |
| Weighted predictor parameters | always default |

This is what one encoder version did on one corpus, not the limit of the
format. nanojpxl implements all predictors and palette deltas as well.

**libjxl effort 1 is unsafe to write with**: 0.11.1 writes out of bounds on
incompressible 16-bit images about 256 wide or narrower.

Ratio and speed against ZIP and HTJ2K: `sandbox/jxl/README.md`.

## After the cut (nanojpxl)

- Pixels identical on all 620 files above.
- Writer sizes and the libjxl comparison: `README.md`.
- Through TinyEXR on 12 natural images in their original pixel types: ZIP
  26,865,504 bytes, 329 MB/s decode; nanojpxl files 23,309,527, 49 MB/s; libjxl
  effort 4 files 22,218,684, 15 MB/s (read by nanojpxl). Single thread, on a
  loaded machine, so read the speeds as rough.
- Largest workspace use beyond 12 bytes per pixel on these files: 4 MB.

