<!--
Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
SPDX-License-Identifier: BSD-3-Clause
-->

# Lean formalization and verification status

Updated: 2026-11-26. Toolchain: Lean 4.35.0 and the pinned mathlib dependency.
See [README.md](README.md) for the module inventory and format compatibility details.

The Lean model has machine-checked proofs. TinyEXR v3 C is validated against
that model by executable differential tests; this is not a proof of the C
implementation, its compiler, or memory safety for every possible input.

Deep RLE chunk validation composes the exact-length RLE decoder with deep offset
serialization and sample budgets. `deepRle_count_roundtrip` recovers the
serialized cumulative rows and `deepRle_sample_budget` proves the decoded
sample byte count. The OpenEXR gate exercises C-written compressed scanline and
tiled payloads, raw edge-tile tables, and zero-sample chunks.

## Completed proof coverage

| Area | Proven model behavior |
| --- | --- |
| Container | Structural parser/emitter inverses, including arbitrary preserved attributes, reordered headers, offset-table layout and mixed flat/deep multipart files. Chunk-header reads and declared payload extents are bounded. |
| Sizes and deep data | Sampled-channel geometry, row/block sizes, cumulative-count/difference inverses and deep count/sample-size consistency. Compressed deep payloads remain opaque to structural validation. |
| PXR24 | Plane packing, float truncation/reconstruction and mixed-channel block sizing. |
| B44/B44A | Quantization, block packing and reconstruction, including flat blocks and bit-field bounds. Boundary table classes are proved closed-form; the interior is a bit-exact IEEE model gated by `b44-interior-diff`. |
| RLE and ZIP wrapper | Interleave and predictor inverses, greedy RLE round trip and raw fallback; Adler-32 and ZIP wrapper structure/checksum. DEFLATE decoding and the encoder's full greedy LZ77 token stream are modelled and gated. |
| PIZ | Complete successful encoder/decoder round trip through bitmap framing, frequency-derived canonical Huffman coding, both wavelet modes, sampled channel/lane traversal, LUT restoration, reordering and raw fallback. |
| Texcomp | Container headers/sizes and full DDS/KTX payload round trips; BC1/3/4/5/6H/7, ETC2/EAC and ASTC LDR/HDR/UASTC block models plus public image encode/decode drivers; uni transcodes. Every image path is byte-exact against C through the `texcomp-*-diff` gates. Proof hardening now covers BC6H/BC7 wire-writer and size contracts, BC6H signed fields, candidate monotonicity and image-length contracts, BC7 weight reversal plus endpoint-swap interpolation/palette shape, all 25 BC6H mode candidates and unconditional per-block/image output lengths, ASTC HDR void extents, projection-weight bounds and LSQ length/range preservation, generic BC6H 128-bit field-fold budgets, per-mode word bounds for all 25 writers, BC7 endpoint/selector swap reconstruction equivalence, and float-output image lengths. |
| Shared math | `Math.F32` models the libm-free accurate/exact tier with binary64 intermediates for `log2f`/`exp2f`/`logf`/`powf`; `Math.F32ULP` proves bit-distance metric laws, exactness on all 254 normal powers, and the direct `powf(x,1)=x` branch. Exhaustive C validation covers every normal `log2f`, every in-range `exp2f`/`expf`, and every positive-normal `powf(x,1)` input, with ≤1 ULP versus glibc and 0 ULP against the correctly-rounded oracle at every disagreement. Universal ULP metric laws and finite-domain analytic 1-ULP theorems (65,024 log2 / 2,001 exp2 / 1,601 exp grid points) are proved; a closed-form bound over the whole domain remains a documented boundary. |
| tir (resize) | Axis geometry and edge-mapping invariants, in-bounds fast-run/anti-ringing footprints, window trim/normalisation laws, and a proved measure/fill classification agreement theorem; replayed against the C table builder by `make tir-diff` (3240 vectors, 0 mismatches). The scalar kernel and pixel-conversion models are bit-exact against C (`make tir-kernel-diff`, 4096 vectors, 0 mismatches). Filter coefficient values are gate-pinned, not re-derived. |
| Shared helpers / checked arithmetic / TSan (S8-S10) | The reader/writer share `exr_internal.h` sampling + ceil-div inlines, `exr_deep.c` uses `exr_add_ovf`/`exr_mul_ovf` on all accumulation/allocation sites, and `make test-c-tsan` now runs both suites under ThreadSanitizer (both green). Added a unit regression for the shared helpers and overflow guards. |
| Fuzz/API coverage (S6/S7) | The C fuzz harness already covers the full public reader API with a budgeted allocator, deep two-step decode and WOULD_BLOCK suspend/resume; S6/S7 are locked in by unit regressions for out-of-order `exr_reader_supply` and destination-size checking in `exr_block_extract_channel` (all green under ASan/UBSan/LSan). |
| Tile geometry | `Exr.TileGeom` models the 64-bit ceil-division used by tile level math (positivity and coverage proved); C vs Lean byte-exact on 104 boundary vectors including `0x7fffffff` (`tile-geometry-diff`). The C regression rejects extreme tile sizes before level math. |
| Spectral layout | `Exr.Spectral` models the spectral-EXR channel grammar `{S0..S3|T}.digits[,digits]nm` and tinyexr's canonical writer (round trip and exact value proved), the `exr_spectrum_type_of` classifier and header conformance (`spectralLayoutVersion`, `emissiveUnits`, `polarisationHandedness`, `EV`, no duplicate wavelengths). C vs Lean on canonical + hostile names and on the ColorChecker data and tinyexr-written files (`spectral-diff`). |
| Image budget | `Exr.ImageBudget` mirrors `exr_flat_planes_size` (pointer array + aligned per-plane slots) and the `budgetReject` guard; C vs Lean byte-exact on 240 geometries (`image-budget-diff`). The C side already implements `max_image_bytes`; a negative-control regression sets a 1-byte limit and asserts `EXR_ERROR_LIMIT_EXCEEDED`. |
| Reader / writer invariants | `Exr.ReaderState` specifies error latching, capacity-before-append and ownership preservation; `Exr.HeaderValidate` specifies the shared accepted-header set. Both are checked against C by `reader-state-diff` (6/6) and `header-validate-diff` (240/240). The C side already implements `parts_cap` + `parse_rc` and `exr_header_validate`; the added regression test exercises the double-call and zero-channel-header paths from `task.md` S1/S5. |
| DEFLATE subset | Stored, fixed and dynamic Huffman block decoding with LZ77 overlap copy, canonical code construction and zlib framing/Adler checks, validated against `exr_inflate_zlib` by `make deflate-diff` (9/9). Encoder-side LZ77 choices remain a boundary. |
| tir streaming | `Tir.Streaming` models ring occupancy, the push eviction guard and pull progress with proved no-deadlock/occupancy invariants; C-vs-Lean replay of 188 push/pull trace lines plus serial-vs-interleaved output parity (`tir-streaming-diff`). |
| JPH wrapper | Marker sequence, SIZ geometry/tile count and COD/QCD profile checks for OpenEXR HTJ2K chunks, checked against four real fixtures by `make jph-diff` (4/4). HT entropy coding is out of scope. |
| Reader state (spec) | Abstract reader-state rules from `task.md` S1: error latching, capacity-before-append and ownership preservation are proved for the model. This is a specification of the required C behaviour, **not** a proof that the current C reader satisfies it. |
| Tocio codegen semantics | `Tocio.CodegenSemantics` links emitted matrix, range, LUT1D and exponent statements to their op kernels (proved `eval_compile_matrix`, `eval_compile_range`, `eval_compile_lut1d`, `eval_compile_exponent`), with byte-identical emitter text covered by `tocio-codegen-diff`; `make tocio-codegen-semantics-diff` checks the AST evaluator against C on 480 vectors. |
| Tocio loader guards | `Tocio.LoaderBoundsCsp` proves CSP/.cube `valuesFit` soundness plus cube size/count bounds; `Tocio.YamlFuelExact` pins the YAML depth boundary (127 parses, 128 fails), and `Tocio.YamlTotalBounds.parseTotal_used_le` proves every worker's returned fuel is at most its input fuel. `make tocio-bounds-diff` checks the C guard on 120 vectors (0 mismatches); existing `tocio-csp-diff`/`-lut-diff` cover the parsers. |
| Tocio kernel algebra | `Tocio.MatrixModel` proves identity, associativity and inverse cancellation over `ℚ`; `Tocio.LutModel` proves interpolation endpoint/bounds and LUT node exactness. The Float32 kernels are pinned by `make tocio-model-diff` (840/840). |
| Tocio loader bounds | SPI sample-count soundness plus CLF XML cursor bounds and `xfloats` budget/value-fit guards, proved for the parser models (no C claim). |
| Tocio (scaffolding) | Op-kind + FixedFunction-style enums with inverse-pair invariants; Matrix/Range/Exponent/Log/CDL/LUT/YAML/Config/Resolve/Lower/Processor skeletons. The total YAML parser's depth, height and remaining-fuel bounds are proved; the C-faithful engine's input-size work fuel remains an over-approximation without an exact call metric. Float kernels combine proved exact/dyadic laws with differential coverage; see [Boundaries](#boundaries). |

## PIZ proof chain and preconditions

The top-level theorem is
[`Exr.Piz.Block.decode_encode`](Exr/PizGeneratedRoundtrip.lean). For valid
layout geometry, a source word count matching that geometry, at most 33554431
16-bit source words, and successful `Block.encode`, the actual composed model
decoder returns the original source bytes. Empty input uses zero-byte raw
fallback. Frequency length generation can fail when the supported 58-bit
code-length cap cannot be met; the theorem does not assume universal encoder
success.

The proof derives its internal obligations from the source:

1. `PizBitmap`, `PizBitmapSpan` and `PizFrameEmit` establish source-alphabet
   coverage, canonical trimmed bitmap bounds and exact framing restoration.
2. `PizHeap`, `PizKraft` and `PizLengthTable` establish heap minimum/order
   properties, size-decreasing construction termination, frequency and leaf
   conservation, unique bounded leaves, emitted depths, absent slots and
   exact integer Kraft mass.
3. `PizCanonicalMass`, `PizCanonicalWords` and `PizCodebookTotal` connect that
   mass to the actual descending canonical assignment, prove representable
   prefix-free words including symbol-index ties, and derive successful
   checked trie construction for every accepted frequency-generated table.
4. `PizHistogram`, `PizFrequencySource` and `PizWireBounds` derive source/run
   marker activity, sliced zero-prefix restoration and wire-size budgets.
   `PizTable`, `PizEntropy` and `PizPacketEmit` supply actual table, greedy
   entropy and packet emitter/parser inverses.
5. `PizTraversal`, `PizDisjoint`, `PizWaveletInverse`, `PizSmallRange` and
   `PizComposition` establish allocation/stride bounds, disjoint schedules
   including odd edges, the 14-bit low-pass invariant, and complete 14/16-bit
   inverses across every channel/lane. `PizLayout` and `PizReconstruct`
   compose scatter/gather, rank, wavelets and LUT restoration.

Direct compressed PIZ decoding and public codec dispatch have distinct
semantics: direct decoding rejects a zero-word allocation; public dispatch
accepts equal-size raw input, including zero bytes, and rejects unequal empty
or expanded input. Whole-block differential vectors check both interfaces.

## Verification evidence

The core implementation validation on 2026-11-09 produced the results below;
the status/tooling and proof-hardening update was revalidated on 2026-11-25.

| Gate | Result |
| --- | --- |
| `make texcomp-bc5-enc-img-diff` | 800 image-compressor vectors: BC5 rg8/rgba8 (unorm + snorm), BC3 rgba8, EAC R11/RG11, BC7 rgba8 (default options) and BC6H rgb32f (uf16/sf16), C vs Lean byte-exact, 0 mismatches. |
| `make texcomp-astc-hdrenc-diff` / `-astc-hdrimg-diff` | 240 ASTC HDR block vectors + 24 full HDR images, C vs Lean byte-exact, 0 mismatches (already-gated coverage of `tc_astc_hdr_compress_rgbaf/rgbf`). |
| `make b44-table-diff` | 3340 table-boundary vectors (saturation, non-finite and negative half indices), C table vs Lean closed-form boundary model, 0 mismatches. |
| `make b44-interior-diff` | 21901 interior table entries checked byte-for-byte against both the IEEE model and the faithful C exp/log kernel model (`Exr/B44Kernel.lean`), 0 mismatches. |
| `make texcomp-float-dec-diff` | 293 full-output vectors for `tc_bc6h_decompress_rgb16f/_rgbaf`, `tc_bc7_decompress_rgbaf` and `tc_astc_hdr_decompress_rgbaf` (odd dimensions, random blocks), C vs Lean byte-exact, 0 mismatches; the gate exposed and fixed the `unorm16ToSf16(0xffff)` threshold in `Texcomp.AstcHdr`. |
| `make texcomp-bc-img-diff` | 900 full-image vectors: 400 BC4/BC5 (widths/heights 1–17 incl. partial blocks) and 500 ETC2 RGB/RGBA, EAC R11/RG11 and BC7, C vs Lean byte-exact, 0 mismatches. Also re-runs `texcomp-bc135-diff` (1536 blocks, 0 mismatches) after the BC4 rounding fix. |
| `make tir-kernel-diff` | 4096 bit-exact scalar-kernel/conversion vectors (16 per random seed), 0 mismatches; `rangeCompress`/`rangeExpand`/`normalize3` now mirror `ExrMath` definitions, not libm externs. |
| `make math-test` | Structured ULP sweep against libm: exact `sqrtf` 0 ULP (16,777,228 random/edge cases); accurate `log2f` max 1 ULP (75,497,472 cases), `exp2f` 1 ULP (41,810,376), `expf` 1 ULP (31,518,925), `powf` 1 ULP (16,777,216); frozen fast tier bit-identical to `exr_util_*` (8,388,608 cases); f64 table helpers within 1e-13/2e-13 relative. `make math-ulp-full` runs the exhaustive 2^32/2^31 sweeps (opt-in). |
| `make math-accurate-ulp` | Exhaustive accurate-tier domains with 1-ULP gates: all 2,130,706,432 normal `log2f` inputs max 1 ULP; all 2,247,622,658 in-range `exp2f` inputs max 1; 2,237,530,112 in-range `expf` inputs max 1; 142,606,336 `powf` grid inputs max 1; all 2,122,317,824 positive-normal `powf(x,1)` inputs max 0; zero over-limit results. |
| `make math-pow-one-ulp` | Dedicated exhaustive 2,122,317,824-input `powf(x,1)` sweep, max **0 ULP**, all inputs exact, zero over limit. |
| `make math-diff` | 5764 bit-exact vectors for all eight math entry points (special values, boundaries, 512 random + 512 expf-domain cases), C vs Lean, 0 mismatches. |
| `make tocio-jit-diff` / `tocio-simd-diff` | 256 randomized pixels through matrix/exponent/range/exp-linear/log/log-camera, scalar vs SIMD tiers 1/2 and vs x64 JIT; all bit-identical (0 mismatches). |
| `make libm-free-gate` | `nm -u` scan of all `libtinyexr3`, `libtir`, `libtexcomp`, `libtocio` objects against the full libm symbol list, plus a no-`-lm` link smoke calling one function from each library, OK. |
| `make tocio-codegen-semantics-diff` | 1080 vectors (matrix, range, LUT1D, exponent, exp-linear, log, log-camera, CDL, fixed-function), emitted-statement AST evaluation vs C kernel output, 0 mismatches; proved equivalences cover matrix/range/LUT1D/exponent/exp-linear/log; log-camera now has a C AOT emitter with byte-identical `tocio-codegen-diff` and a differential AST gate; CDL emitted statements are proved equivalent to `applyCdl` via a helper-call AST; fixed-function styles are AST helper calls proved equal to `applyFixedFunc`, with helper bodies pinned byte-identically. |
| `make tocio-bounds-diff` | 120 `toc_values_fit` vectors, C vs Lean, 0 mismatches. |
| `make tocio-model-diff` | 840 kernel vectors (120 each matrix, range, 1D LUT, exponent, exp-linear, log, log-camera, CDL), C vs Lean bit-exact, 0 mismatches. |
| `make tile-geometry-diff` | 104 ceil-div vectors including INT_MAX-range tiles, C vs Lean, 0 mismatches. |
| `make spectral-diff` | 537 spectral channel-name vectors and 27 EXR files, C vs Lean, 0 mismatches; every file layout-conformant. |
| `make image-budget-diff` | 240 channel/window geometries, C `exr_flat_planes_size` vs Lean `flatPlanesSize`, 0 mismatches. |
| `make header-validate-diff` | 240 randomized/mutated headers, C `exr_header_validate` vs Lean `headerValid`, 0 mismatches. |
| `make reader-state-diff` | 6 malformed-file trials (parse + retry, read_part + retry), error latch and empty part state, 0 mismatches. |
| `make deflate-diff` | 9 streams: 6 stored/fixed (literal-only, 9-bit codes, LZ77 match, multi-block) plus 3 dynamic-Huffman BTYPE=2 streams from `exr_deflate_zlib`, C decoder vs Lean, 0 mismatches. |
| `make deflate-enc-diff` | 1941 vectors: 4-byte hash, scalar match length and exact greedy hash-chain token streams from the in-tree encoder, C vs Lean token-for-token, 0 mismatches. |
| `make tir-streaming-diff` | 6 resize geometries, 188 trace lines, C vs Lean, 0 mismatches; serial vs interleaved output byte-identical in all 6. |
| `make jph-diff` | 4 real HTJ2K EXR fixtures (2 regression + 2 fuzz corpus), marker sequence + SIZ/COD/QCD geometry + profile verdict, C vs Lean, 0 mismatches. |
| `make tir-diff` | 3240 C classification vectors (10 widths × 9 filters × 3 edge modes × 2 registrations × 3 scales × 2 sigmas), 0 mismatches; `make resize-c11-gate` and `make resize-test` green (777 tests). |
| `make lean-diff-all` | All 80 discovered `*-diff` targets passed sequentially with zero mismatches. |
| `make lean-status` | 338 Lean files, 60,187 lines and 1,684 source-level theorem/lemma declarations; axiom audit 5,149 first-party theorems; 81 differential targets discovered. |
| `make lean-tools lean-axiom-check` | Full build passed; 5272 first-party theorems (EXR + ExrMath + Texcomp + Tocio + Tir + Math), 183 with bit-vector certificate dependencies, 95 with approved native checks; no unexpected axioms. |
| Focused proof-hardening gates | BC6H kernels 4215/0, BC6H block drivers 480/0, BC7 pack candidates 640/0, ASTC HDR pack 400/0, ASTC HDR decode 256/0, float-output wrappers 293/0 and YAML documents 48/0 mismatches. These revalidate the executable definitions behind the new structural theorems. |
| `make texcomp-lean-check tocio-lean-check` | New-module builds passed. |
| `make texcomp-bc6h-diff` | 1028 BC6H blocks (all 14 modes, signed + unsigned), C vs Lean byte-exact. |
| `make texcomp-bc6h-*-diff` | BC6H encoder models byte-exact against C: shared kernels (4215 values), unsigned modes 0/1/2/3/4/5/6/7/8/9/10/12/13 (400 + 520 + 1040 + 780 + 900 blocks), signed modes 0–8/12/13 (1800 blocks), and the per-block mode-selection drivers `tc_encode_bc6h_block_uf16`/`_sf16` (480 blocks, both variants). |
| `make texcomp-astc-partsel-diff` | 758 partition-search vectors: RGBA axis extremes, bitmap-mismatch popcount distance, the opaque/luminance/RGB-scale classifiers and `tc_astc_find_best_partition` end to end (2-means prefilter, mismatch shortlist, batched variance scan) over all 14 footprints and 2/3/4 partitions. |
| `make texcomp-astc-fits-diff` | 2 352 fit-path vectors: axis extremes, fixed-point projection weight, partition projection (ideal weights, active mask, per-texel endpoints), `weights_from_ideal{,_pt}`, `fit_from_ideal{,_pt}`, `rgb_sse_from_stats`, weight scramble/invert. |
| `make texcomp-astc-score-diff` | 200 score-from-ideal (all-texel + active-mask) and 120 score-batch (n=1) cases across all 14 footprints, C vs Lean exact (the C side's AVX2/SSE2 batch variants are bit-identical perf paths of the scalar kernel). |
| `make texcomp-astc-lsq-diff` | 2 700 least-squares/evaluation vectors: rounded division, `lsq_endpoints{,_partition}`, `eval_{single,partition,dual}_sse`, RGB clustering and the CEM 6/10 scale test. The C side runs its normal SSE2/AVX2 runtime dispatch, so the integer-exact scalar models are checked against the SIMD kernels too. |
| `make texcomp-astc-ise-diff` | 284 ISE encode-bit vectors (trit/quint/plain paths, arbitrary bit offsets) byte-exact against C. |
| `make texcomp-astc-endpoints-diff` | 8 464 endpoint-type/value-count cases, 2 016 colour-quant budget choices and 2 026 endpoint emits, C vs Lean exact. (The C `tc_astc_emit_partition_endpoint_values` writes into a caller `uint8_t[18]`; the gate only feeds format sets with ≤ 18 symbols, as the encoder does.) |
| `make texcomp-astc-candidates-diff` | 252 block-mode candidate lists (38 300 entries) across all 14 footprints, 3 quality levels, 3 endpoint budgets and both plane counts, C vs Lean exact in both content and percentile order (the Arm astcenc percentile table is copied in `Texcomp/AstcPercentiles.lean`). |
| `make texcomp-astc-partition-diff` | 43 008 per-seed partition-map digests (all 14 footprints, 2/3/4 partitions) plus 12 733 deduplicated cache entries (8 footprints up to 12×12), C vs Lean exact, including the hash pre-check and canonical-map dedup. |
| `make texcomp-astc-blockmode-diff` | All 2048 ASTC block modes compared with the encoder's `tc_astc_decode_block_mode_2d` (775 admissible), including the 24–96 weight-bit budget test. |
| `make texcomp-astc-infill-diff` | 12 weight-quant LUTs (65 entries each: `wq_q`/`wq_wt`/`wq_err`), 84 grid infills and 1008 quantised infills over all 14 footprints, C vs Lean byte-exact. The model uses the encoder's own `tc_astc_weight_unquant` table, which differs from the decoder's symbol-ordered `weightUnquant`. |
| `make texcomp-astc-decim-diff` | 10 164 per-texel weight taps + 112 decimation cache entries (all 14 ASTC footprints) byte-exact against C; the gate caught a `Nat`-truncation bug in the model's `16 - x_frac - y_frac + w3` term. |
| `make texcomp-bc7-rdo-diff` | 768 blocks through the decoder-driven RDO pass (`tc_bc7_rdo_pass`, two rate-distortion budgets over a 384-block synthetic image), C vs Lean byte-exact incl. the 64-block decode ring. |
| `make texcomp-bc7-diff` | 530 BC7 blocks (all 8 modes), C vs Lean byte-exact. |
| `make texcomp-bc135-diff` | 1536 BC1/BC3/BC5 blocks, C vs Lean byte-exact (BC5 snorm float step excluded, see Boundaries). |
| `make texcomp-etc2-diff` | 1024 ETC2/EAC blocks (all 5 RGB modes + EAC alpha), C vs Lean byte-exact. |
| `make texcomp-astc-diff` | 1024 ASTC LDR blocks (C-encoder output, all partition/CEM paths exercised), C vs Lean byte-exact. |
| `make texcomp-astc-quant-diff` | 5394 colour-quant values: `tc_astc_hdr_color_roundtrip` — the sub-256 colour-roundtrip LUT the ASTC HDR CEM 11 endpoint packers use (e.g. level 12 in the 2-subset encoder) — at all 21 quant levels × 256 values plus the clamp/negative edges, C vs Lean exact. |
| `make texcomp-astc-hdrenc-diff` | 240 ASTC HDR block-encoder vectors (60 seeds each of CEM 11 single/dual-plane, CEM 11 2-subset, CEM 7 and CEM 15), C vs Lean byte-exact including the SSE return and no-fit verdicts. |
| `make tocio-diff` | 4096 Tocio blocks: seven op kernels + FixedFunction styles, C vs Lean bit-exact except 12 documented RedMod seam residue blocks (relative deviation ≤ 3e-3). |
| `make tocio-lut-diff` | 192 LUT-file lines (`.cube` 1D/3D, `.spi1d`/`.spi3d`, `.clf`, `.csp`) re-parsed by the Lean readers, 0 mismatches. |
| `make tocio-spi-diff` | 200 SPI-file lines, C vs Lean parser + kernels bit-exact. |
| `make tocio-clf-diff` | 396 CLF lines, C vs Lean parse, op contents and kernels exact. || `make tocio-csp-diff` | 74 CSP LUT lines, C vs Lean exact. |
| `make tocio-config-diff` | 16 OCIO configs re-parsed by `Tocio.ConfigQuery`: colorspace enumeration, name/alias lookup order (scene then display section), family/encoding/isdata, display-section membership through role resolution, transform-attribute priority + invert flags (`to/from_reference`, `to/from_scene_reference`, `to/from_display_reference`), display/view/look/view-transform enumeration, `toc_cfg_view_looks` comma/space tokenization (trailing spaces preserved), default-view-transform fallback, and active displays/views; 0 mismatches. |
| `make tocio-glsl-diff` | 8 GLSL shaders across ES3.0/330/Vulkan450 (version headers, Vulkan sampler bindings, matrix/range/exponent/log/exp-linear/CDL, 1D/3D LUT texture sampling, HSV/XYZ/PQ/HLG/REC2100/RedMod/GamutComp13 helpers) plus 8 MSL sources: generated text and LUT texture descriptors identical to the C. |
| `make tocio-codegen-diff` | 12 op lists through the AOT-C emitter (matrix/ranges/exponents/exp-linear/log/CDL forward+inverse, 1D and 3D LUTs with embedded arrays, fixed-function styles including the ACES/HSV/XYZ/PQ/HLG helpers incl. GamutComp13's codegen-time pow scale, REC2100, log-camera, empty lists, hex-float edges -0.0/subnormal/inf/nan, custom and invalid function names); generated sources byte-identical to the C. |
| `make tocio-proc-diff` | 165 processor-build pipeline queries over 15 configs (scene and display colorspace pairs, aliases/roles, simple/VT/look/shared views, `<USE_DISPLAY_NAME>`, forward and inverted groups and CDL, fixed-function styles forward/inverted, transform-parameter errors, cyclic colorspace references hitting the 64-level walk cap, a 30-level nested group chain, the numeric lowering paths, FileTransform via an embedded reader: `.spi1d`, `.spi3d`, `.clf`, `.cube`, `.csp`, content-sniffed `SPILUT`/`CSPLUT`, inverted (NONINVERTIBLE) and missing-file (IO) cases, and 68 BuiltinTransform styles forward plus 18 inverted with an unknown style); op-kind sequences, error codes and 434 op parameter recipes (matrix inversion, Range scale/offset plus its inverse, MonCurve parameters, Log/LogCamera fields, the CDL inverse decomposition, fixed-function params, the embedded LUT tables, the derived builtin matrices/log curves, and the ACES 2.0 init scalars) identical to the C, bit-for-bit. |
| `make tocio-yaml-diff` | 48 YAML documents (quote-aware comments, quoted/escaped scalars, flow seqs/maps, block scalars `\|`/`>`, `---`/`...`, tab-indent/anchor/alias/trailing-content errors, 30-level nesting, 200-level depth-cap failure, and `!<Tag>` handling: block/value tags, tag-only lines, tag+inline-flow line consumption, unterminated tags, nested-tag overwrite, tag-text dump escaping, double tags, tabs after a tag, tags inside flow text) re-parsed by `Tocio/YamlEngine`; canonical tree dumps (including `<tag>` prefixes) byte-identical to the C. |
| `make codec-diff` | 8192 comparisons across seven seeds and both libdeflate/in-tree backends; zero failures. Includes PIZ primitives, frequency tables, malformed/lenient packets and whole blocks. |
| `make lean-validation-test` | 20 tests, two optional skips; all executed tests passed. Includes gate negative controls and axiom-audit rejection tests. |
| `make lean-diff` | 126 structural files checked; zero disagreements. |
| `make lean-gen-check` | Committed generated fixtures current. |
| `ASAN_OPTIONS=detect_leaks=0 make THREADS=1 lean-validation-sanitize` | All 8192 codec comparisons and the 20-test regression suite passed, with two optional skips. ASan, UBSan and float-cast-overflow instrumentation enabled. |
| `make lib c11-gate` | Library build and strict pure-C11 gate passed. |
| `ASAN_OPTIONS=detect_leaks=0 make test-c fuzz-corpus-asan` | 316 unit checks and 9145 streaming/hardening checks passed; the local regression replay covered 83 corpus files with no crash or sanitizer error. Counts reflect the local build configuration and available fixtures. |
| `make c11-gate test-c fuzz-corpus` | Strict pure-C11 gate passed; 316/316 unit checks, 9145/9145 streaming/hardening checks, and 83/83 corpus files replayed with no crash or ASan/UBSan/LSan error. |

These results describe the tested corpus and configurations, not exhaustive
input coverage. The sanitizer retry was necessary because the initial default
LSan run aborted with “LeakSanitizer does not work under ptrace”. Local
`detect_leaks=0` results do not establish leak freedom. CI retains the full
LSan-enabled validation and `make fuzz-corpus` gates.

## Reproduce and maintain

From the repository root:

```sh
make lean-tools lean-axiom-check
make codec-diff lean-validation-test lean-diff lean-gen-check
make math-test math-pow-one-ulp
make lean-validation-sanitize
make lib c11-gate test-c fuzz-corpus
```

`make math-accurate-ulp` is the longer (~5 minute) exhaustive accurate-tier
sweep over `log2f`/`exp2f`/`expf` and `powf(x,1)`.

For a ptrace environment where LSan aborts, use the two documented
`ASAN_OPTIONS=detect_leaks=0` commands in the results table as local fallbacks;
retain the LSan gates in CI. Run build targets sequentially when they share
object files or generated vectors. The axiom gate rejects `sorryAx`, arbitrary
added axioms and unapproved native evaluation; approved fixture checks are
validation checks, not library proofs.

## Boundaries

- `src/exr_resize.c` (`exr_resize_float`) is legacy and intentionally outside
  the formal model: it is superseded by the `Tir` resampler, which is already
  byte-exactly gated (`tir-diff`, `tir-kernel-diff`, `tir-streaming-diff`).
  No duplicate model is maintained; callers should prefer `tir_resize`.
- `YamlTotal` proves the parser's height/depth boundary and, via
  `parseTotal_used_le`, that every returned fuel value is at most the supplied
  fuel. That result field is remaining fuel, not a call count. The C-faithful
  `YamlEngine.yamlParse` intentionally uses an input-size work-fuel
  over-approximation without an exact total-call metric; all 48 YAML vectors
  are gated. CDL emitted-statement equivalence is proved via
  `eval_compile_cdl`.
- DWAA/DWAB are intentionally unsupported; no DWA formalization or codec work
  is planned. HTJ2K/JPH internals are separately owned.
- Dynamic-Huffman decode, the encoder's greedy LZ77 parse and the B44 table interior are all modelled and gated. Exhaustive finite-domain theorems prove kernel/libm equivalence on all 65536 half indices and replay correctness on a 10-bit binary corpus; global LZ77 optimality is disproved by a concrete counterexample rather than claimed.
- Structural acceptance does not imply every compressed payload is valid.
  Differential/sanitizer gates supply independent implementation evidence.
- Tocio is covered by engine-level differential gates: `make tocio-lean-diff`
  runs the C unit tests plus ten Lean checkers — op kernels/FixedFunction
  (4096 blocks, 12 documented RedMod seam residue blocks), LUT files (192
  lines), SPI files (200), CLF (396), CSP (74), the YAML parser
  (`test/v3/yaml_vectors.c` + `lean/YamlCheck.lean`, 48 documents), the
  config query layer (`test/v3/config_vectors.c` + `lean/ConfigCheck.lean`,
  16 configs) and the processor build (`test/v3/processor_vectors.c` +
  `lean/ProcessorCheck.lean`, 57 pipeline queries) and the AOT-C codegen
  (`test/v3/codegen_vectors.c` + `lean/CodegenCheck.lean`, 11 op lists) —
  all at 0 mismatches. Tocio Float/YAML *reasoning* is still partial (kernel
  laws are sampled-grid `native_decide` fixtures; the YAML model's work fuel
  is a generous over-approximation rather than a proved exact bound). The
  float bridge is recorded in `Tocio/FloatBridge.lean`: Lean 4.35 ships an
  exact IEEE-754 model (`Float32.Model`) but the `Float32` primitives are
  compiler externs with no kernel equations (see the toolchain's
  Init/Data/Float/Float32.lean), so the equivalence the toolchain leaves to
  users is mechanized as a hypothesis (`FloatBridge`) with projection
  lemmas — not an axiom. On top of that, `Tocio/FloatModel.lean` states the
  range kernel over both worlds (`KernelOps` with `modelOps` = exact
  `Float32.Model` operations and `f32Ops` = the compiled primitives),
  proves the transfer `rangeK_clamp`/`rangeK_noclamp`
  (`toModel (rangeK f32Ops …) = rangeK modelOps …` under the bridge), the
  clamp contract (`clampK_lo/hi/id/idem`), and kernel-checked exactness
  theorems (`rangeK_identity_exact`, `rangeK_roundtrip_exact`,
  `rangeK_saturate_exact`, `clampK_exact`) evaluated with `decide` in the
  exact binary32 semantics — no `native_decide`. The exponential kernels
  are modelled too (`mLog2f`/`mExp2f`/`mPowf`/`mMirrorPow` over
  `Float32.Model`) with `decide`-checked exact laws (`mLog2f_exact`,
  `mPowf_trivial`, `mPowf_one_exact`, `mMirrorPow_one_exact`,
  `mLogExp_exact`), a proved counterexample
  (`mPowf_one_counterexample`: `powf 3 1 ≠ 3` by one ulp) and
  `mPow2_exact`: **all 254 normal powers of two** satisfy
  `mLog2f (2^n) = n` and `mPowf (2^n) 1 = 2^n` exactly — exactness on the
  format's entire dyadic skeleton. Off the skeleton, `mPowf_one_ulp_bound`
  proves a **quantitative bound**: for the 400-point structured slice
  "mantissa 1.25 or 1.5, exponent in [-99, 100]" (which contains the `3`
  counterexample) `powf x 1` is within **16 ULP** of `x` (measured max
  13) on that slice. A proved bound uniform over *arbitrary* mantissas remains
  an accepted boundary for this Tocio model; its executable coverage is the
  sampled grid plus the differential corpus.
* The shared `ExrMath` accurate tier (`Math/F32.lean`) now evaluates
  `log2f`/`exp2f`/`logf`/`powf` with binary64 intermediates and one final
  binary32 rounding; `expf` uses the binary64 range reduction. `Math/F32ULP`
  proves exactness on all 254 normal powers plus the direct `powf(x,1)=x`
  branch. Exhaustive practical-domain sweeps (`make math-accurate-ulp`)
  report at most 1 ULP versus glibc for `log2f`/`exp2f`/`expf`/`powf`, and
  0 ULP against the mpmath correctly-rounded oracle at every mismatch with
  glibc. `powf(x,1)` is exactly `x` over all 2,122,317,824 positive normals.
  Universal ULP metric laws and finite-domain analytic 1-ULP theorems are
  proved over grids of arbitrary mantissas; a closed-form proof over all
  inputs remains out of scope; no claim is made that glibc is correctly rounded. Texcomp is
  covered by implementation-level differential gates rather than an
  engine-level one. Plan for completion is in
  `~/.opencode/plan/lean-remaining-tasks.md` (outside repo).
- The processor model (`Tocio/ProcessorModel.lean`) pins pipeline
  *construction* (op kinds and order) and the *numeric parameters* each lowering
  produces (matrix inversion, Range scale/offset and its inverse, MonCurve
  parameters, Log/LogCamera fields, the CDL inverse decomposition and the
  fixed-function parameter table), compared bit-for-bit via the recipe
  records. It covers the transform walk (groups
  with forward/reverse child order, `direction: inverse`, colorspace
  references, fixed-function styles), the 64-level walk cap (exercised by
  colorspace-reference cycles), reference-space bridging through the
  default view transform, view looks with/without a process space, shared
  views, reverse and display-referred view transforms, and
  `<USE_DISPLAY_NAME>`. FileTransform is modelled through a file-reader map:
  extension dispatch plus content sniffing route `.spi1d`/`.spi3d`/`.clf`
  to `Tocio.SpiFile`/`Tocio.Clf` and the results are converted into the
  processor's LUT ops (inverted requests are NONINVERTIBLE, missing files
  IO). `.cube` and CSP payloads are modelled; the C's unrecognized-text cube
  fallback stays outside the model. BuiltinTransform is modelled
  (`Tocio/Builtins.lean`): the ACES AP0/AP1 matrices and ACEScc/ACEScct
  log curves, the derived linear-RGB<->CIE-XYZ colorimetry (normalized
  primary matrices, Bradford/von-Kries adaptation), the composed display
  output transforms, the camera-log builtins (LogCamera decode plus a
  derived camera-gamut matrix), the generic `<A>_to_<B>` conversions, and
  the 31 ACES 2.0 output chains — all 68 builtin styles the vectors use
  expand bit-for-bit, including style inversion (`toc_invert_op` per op
  after reversing the list). For the ACES 2.0 op the model pins the
  scalars `toc_aces2_init` derives (tonescale, chroma compression, both
  CAM16 JMh matrices, `limit_J_max`/`mid_J`/`focus_dist`/hull gamma);
  the hue-indexed runtime tables built by the corner/hull search
  (`reach_m`, `hue_table`, `cusp_*`) stay outside the model — a
  documented boundary. Singular-matrix inversion is vectorized
  (NONINVERTIBLE).
- The AOT-C codegen model (`Tocio/CodegenC.lean`) ports the scalar
  `toc_emit_c` path: op bodies, the helper-source pre-scan, embedded LUT
  arrays and the bit-exact hex-float literal writer, pinned by `make
  tocio-codegen-diff` (12 op lists, generated sources byte-identical).
  Out of scope: the `simd` (SSE2/AVX2) code paths and the JIT backend.
- The GPU codegen model (`Tocio/CodegenGLSL.lean`,
  `Tocio/CodegenMetal.lean`) ports the GLSL shader emitter (all three
  targets) and the MSL emitter, including the shared decimal-float
  literal writer and the LUT texture descriptors, pinned by `make
  tocio-glsl-diff` (16 shaders byte-identical). `TOC_OP_ACES_OUTPUT`
  needs the precomputed ACES 2.0 parameter blob and is outside the
  model; LUT1D NEAREST interpolation is not vectorized (linear only).
- The YAML model (`Tocio/YamlEngine.lean`) is a C-faithful port of the
  `toc_yaml_parse` surface: line preprocessing (tab-indent rejection,
  quote-aware comment strip, blank/`---`/`...`), block maps and dash
  sequences with inline/flow/block-scalar values, the flow parser
  (quote/escape-aware `{k: v}` / `[a, b]` scans), anchor/alias rejection,
  trailing-content rejection, the exact 128-entry depth cap (the `cap`
  counter is decremented only where the C does `depth++`), and `!<Tag>`
  property attachment — block tag lines (tag-only, inline-flow, and
  rewrite forms), per-value tags, unterminated tags, and the C's
  unconditional tag overwrite of nested values (a nested block's own tag
  is cleared by an untagged parent). Termination uses a work fuel
  (`8 * length + 1024`) decremented on every recursive call; it is a
  validated over-approximation, not a proved bound.
- Texcomp BC/RG/ETC2/EAC/ASTC block decoders are now faithful byte-exact ports
  with C differential gates. The ASTC HDR *endpoint packers* (`cem11Pack`,
  `cem7Pack`, `hdrAlphaPack` — encoder side) are also byte-exact against the
  C packers at the block encoders' colour-quant level (1800 vectors).
  DDS/KTX/ASTC header models now have general `parse (emit h) = h` round trips
  (no example-only checks), payload-carrying `DdsFile`/`KtxFile`/`AstcFile`
  round trips (`parse (emit (h, payload)) = (h, payload)`), and a
  byte-layout gate against the C writers (`make texcomp-container-diff`,
  56 records — header *and* payload, with the payload pattern
  recomputed independently on both sides — plus verdict-only `E` records
  whose guard-chain verdicts (`ddsWriteVerdict` / `ktxWriteVerdict` /
  `astcWriteFileVerdict`) must match the C writers on both success and
  `INVALID_ARGUMENT` inputs). The gate covers the 10 DDS writer cases
  (BC7/BC1/BC3/BC5/BC6H), the 8 KTX writer cases (ETC2 RGB/sRGB, EAC R11/RG11,
  and the RGBA-alpha `0x9278`/`0x9279` internal formats), the full `.astc`
  file container (`tc_astc_write_file_memory`
  LE-magic header with 24-bit extents) across all 14 valid block footprints
  with partial-block extents, the 10 invalid footprints, and zero-dim /
  short-buffer verdict cases. Documented out of reach: the `size_t`-wrap
  regime (DDS verdicts still agree below `2^64` — the C's wrap is caught by
  its `UINT32_MAX` pitch guard; the KTX wrap regime would emit a header
  declaring a zero-length payload for a 2^60-block image — the model does
  not reproduce that success). Encoder models: the BC1
  colour-block encoder (`tc_encode_bc1_color_block`, 1200 blocks) and the
  BC4/BC5 alpha-block encoders UNORM+SNORM (`tc_encode_bc4_block*`,
  800 blocks) are byte-exact with the C encoders.
- BC6H unsigned encoders: modes 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 13
  are byte-exact against the C block encoders, each with its own C-vs-Lean
  differential gate over seeded random blocks (mode 0: 400 blocks;
  modes 2/3/4 plus mode 5: 1040; modes 6/7/8: 780; modes 10/12/13: 900;
  modes 1/9: 520), including the no-fit (`UINT64_MAX`) path and the exact
  SSE return. Mode 9 additionally models `tc_bc6h_mode9_selectors` (the
  6-bit `unquant_n_to_mag` palette), and mode 1 reproduces the C's
  `pack_delta5` clamp of its 6-bit delta fields to [-16, 15].
  The shared kernels (10/N-bit quant + unquant, TOPK partition prefilter,
  least-squares refinement, anchor fix-up, `pack_delta5` clamping) are
  modelled once and reused. The signed (`sf16`) BC6H encoders are also
  byte-exact for every C `_sf16` mode (0–8, 12, 13; `make
  texcomp-bc6h-sf16-diff`, 1650 blocks, 825 encoded, 825 no-fit), including
  the C's `(uint32_t)` two's-complement bit extraction and its hard-coded
  ±511 clamp inside `tc_bc6h_refine_sf16`. The per-block mode-selection
  drivers `tc_encode_bc6h_block_uf16`/`_sf16` are modelled too
  (`Texcomp/Bc6hEncodeBlock.lean`, `make texcomp-bc6h-block-diff`, 480
  blocks covering both variants), including the `48 * 256 * 256`
  early-stop threshold, the fixed candidate order, and the fact that the
  signed driver's seed compares the luma key *signed* while modes 12/13
  compare it as `uint32_t`. The BC7 decoder-driven RDO pass
  (`tc_bc7_rdo_pass`) is modelled on top of `bc7DecodeBlock`
  (`Texcomp/Bc7Rdo.lean`, `make texcomp-bc7-rdo-diff`, 768 blocks with
  72 reuses), covering the 64-block decoded-pixel ring, the
  first-best-wins slot scan and the `rdo^2 * 16 * 4` distortion budget.
  The sub-256 colour-roundtrip LUT used by ASTC HDR 2-subset encoding
  (`tc_astc_hdr_color_roundtrip`, modelled as `Texcomp.hdrColorRoundtrip`)
  is exhaustively gated (`make texcomp-astc-quant-diff`, all 21 quant
  levels × 256 values plus the clamp edges) and exercised end to end
  through the 2-subset CEM 11 encoder in `make texcomp-astc-hdrenc-diff`
  (240 blocks, four HDR CEM kinds).
  The Texcomp image-driver layer is covered: the former length-only
  placeholders (`bc7DecodeImage2`, `etc2DecodeImage`, `eacDecodeImage`,
  `astcDecodeImage`) are real per-block image loops and full BC6H image
  decode is modelled; `make texcomp-bc-img-diff` (900 image vectors),
  `make texcomp-bc5-enc-img-diff` (800 compressor vectors) and
  `make texcomp-float-dec-diff` (293 full-output vectors for BC6H
  rgb16f/rgbaf, BC7 rgbaf and ASTC-HDR rgbaf) pin the public drivers
  byte-exactly. The payload-parity extension of the container gate
  (ASTC `.astc`, KTX ETC2 RGBA, writer verdicts) is complete. Remaining
  Texcomp work is proof-level (algebraic laws for the float kernels), not
  byte-exactness of image paths.
- Tocio: Float64-vs-f32 note aside, the seven op kernels (matrix, range,
  exponent, exp-linear, log, log-camera, CDL) are bit-exact `Float32` ports
  with a C differential gate (3072 seeded groups). FixedFunction helpers
  (RedMod/Glow/DarkToDim/GamutComp/HSV/XYZ/PQ/HLG/Surround) are ported and
  differentially tested bit-exact (the only RedMod B-spline coefficient
  error in the port, a −0.75-for−0.25 constant in the j=3 branch, was
  caught by this gate and fixed in `Tocio/FixedFunc.lean`). YAML totality,
  config lowering, and the .cube/.spi LUT loaders are total with C
  differential gates (192 .cube seeded blocks bit-exact; 200 .spi1d/.spi3d
  vectors bit-exact including parse-failure parity and applied pixels).
  The CLF loader (Matrix, Range, Exponent, Log, ASC_CDL, LUT1D, LUT3D,
  bit-depth normalization, UNSUPPORTED-not-skip discipline) is total
  with a C differential gate (396 seeded vectors bit-exact including
  error-kind parity and applied pixels). Loader safety invariants are
  proved for the SPI path (`spi1dVals` collects exactly `want` samples;
  `spiValuesFit` is sound), which is what stops a short sample buffer from
  reaching the stride-3 kernels. The CSP loader (line reader,
  case-insensitive prefixes, Rising-Sun spline preluts, 1D/3D LUTs) is
  total with a C differential gate (74 seeded vectors bit-exact).
- OpenEXR-compatible parser leniencies and C defects exposed by validation are
  documented in [README.md](README.md); keep those records synchronized when
  the executable model or C implementation changes.
