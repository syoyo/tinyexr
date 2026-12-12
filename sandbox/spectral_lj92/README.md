# Experiment: lossless JPEG (LJ92) for spectral data

Measures lossless JPEG (ITU T.81 Annex H, "LJ92") as the entropy coder for spectral images,
against HTJ2K and ZIP. The codec `tiny_dng_ljpeg92_v2.{c,h}` is copied unchanged from
[tinydng](https://github.com/syoyo/tinydng) (MIT; see `NOTICE`). This is a sandbox: nothing here
is built into `libtinyexr3`, and OpenEXR has no LJ92 compression type.

`make spectral-lj92-bench` runs `lj92_spectral_bench` on a synthetic cube and on the ColorChecker.

* **Fourier + X**: the quantised coefficient planes of `exr_spectral_fourier_setup()`
  (Fichet & Peters, JCGT 2025 transform; AC levels by the sigmoid bit curve `first->last`).
  Every row uses the same levels, so the spectral error depends only on the bit curve, not on the
  entropy coder. LJ92 codes each plane as its own frame and keeps the best of predictors 1, 4 and 7.
  The float DC is coded as two 16-bit halves. 1 KB is added for the attributes.
* **Band 16-bit**: no transform; each band is quantised to 16 bits with a per-band scale and
  LJ92-coded directly, or as differences from the previous band.
* Ratios are against the ZIP spectral EXR of the same bands. Every LJ92 stream is decoded and
  checked bit-exact (the harness fails otherwise). It is clean under ASan+UBSan+LSan.

## Results (x86-64, single thread)

Synthetic 256×256×64 (smooth mixtures of three Gaussian spectra, 0.5% noise); ZIP 15.7 MB:

| Coefficients | LJ92 | HTJ2K256 | ZIP | Spectral RMSE / max |
|---|---:|---:|---:|---:|
| Fourier 12→12 bits | **5.34 MB (2.9×)** | 5.49 MB (2.9×) | 6.04 MB (2.6×) | 5.0e-5 / 4.2e-4 |
| Fourier 10→3 bits | **2.73 MB (5.7×)** | 2.77 MB (5.7×) | 3.51 MB (4.5×) | 3.4e-4 / 2.9e-3 |
| Fourier 8→2 bits | **2.07 MB (7.6×)** | 2.08 MB (7.6×) | 2.48 MB (6.3×) | 1.1e-3 / 9.4e-3 |
| Band 16-bit (direct / band diff) | 4.91 / 4.94 MB (3.2×) | | | 4.0e-6 / 1.1e-5 |

ColorChecker 320×224×401 (flat patches); ZIP 5.47 MB:

| Coefficients | LJ92 | HTJ2K256 | ZIP | Spectral RMSE / max |
|---|---:|---:|---:|---:|
| Fourier 12→12 bits | 3.68 MB (1.5×) | 5.28 MB (1.0×) | **2.55 MB (2.1×)** | 3.5e-5 / 2.8e-4 |
| Fourier 10→3 bits | 3.66 MB (1.5×) | 2.81 MB (1.9×) | **1.87 MB (2.9×)** | 2.1e-4 / 2.2e-3 |
| Fourier 8→2 bits | 3.65 MB (1.5×) | 2.08 MB (2.6×) | **1.39 MB (3.9×)** | 6.4e-4 / 5.8e-3 |
| Band 16-bit (direct / band diff) | 3.70 / 3.66 MB (1.5×) | | | 3.6e-6 / 7.6e-6 |

Speed per image (synthetic, all 64 planes): LJ92 encode about 0.05 s per predictor pass and decode
0.04 s. HTJ2K encode 0.24 s, ZIP 0.13–0.20 s. The Fourier transform itself takes 0.18 s.

## Findings

* On natural-like data, LJ92 is the smallest and fastest of the three, but only by 1–4% over HTJ2K.
  Both beat ZIP by 15–25%.
* LJ92 has a floor of **1 bit per sample**: Huffman codes are at least one bit long, and LJ92 has
  no run mode. Flat content cannot go below about `w*h/8` bytes per plane, so on the ColorChecker
  every bit curve lands at about 3.65 MB (401 planes × 9 KB) and ZIP wins clearly. HTJ2K has the
  same weakness to a lesser degree.
* The Fourier transform contributes most of the gain on smooth spectra: 10→3 bits gives 5.7× versus
  3.2× for band-direct 16-bit. Band-to-band differences add nothing on top of LJ92's spatial
  prediction.
* For the ColorChecker file the ZIP compression of the same coefficients (1.87 MB) beats the
  shipped HTJ2K file (2.81 MB) at identical error.

## Recommendation

Do not integrate LJ92 as a tinyexr compression. Its gain over HTJ2K on smooth data is marginal, it
is clearly worse on flat or synthetic content, and it would need a non-standard EXR compression id
that OpenEXR cannot read. For the Fourier layout, choose the compression per image: HTJ2K or LJ92
for photographic data, and ZIP (or ZSTD) for flat or synthetic content. A cheap rule is to try
both and keep the smaller.
