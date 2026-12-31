# `lean/` — Lean 4 formalization of OpenEXR and its codecs

This package is the **verified oracle** used to validate (and, where it disagreed,
fix) the TinyEXR v3 C implementation in `include/exr.h` + `src/*.c`. It is not a
proof *about* the C code: the Lean model is proven, and the C code is checked
against it by two differential harnesses.

The current proof coverage, theorem boundaries, reproducible gates and latest
validation results are recorded in [Formalization and verification status](VERIFICATION.md).

* Lean `v4.35.0`, mathlib pinned at `v4.35.0` (`lake-manifest.json`).
* Every new file carries the BSD-3-Clause header.
* No `sorry` in any theorem. Axioms used are listed below.

## Build / validate

```sh
make lean-cache     # hydrate the pinned Mathlib cache on setup or dependency updates
make lean-check     # compile ExrSpec and the three core oracle tools
# `lake build` (no args) builds only the ExrSpec library; the 82 checker
# executables are built on demand by the *-diff targets (`lake build <exe>`)
make lean-status    # per-area file/LOC/theorem counts + current axiom audit
make lean-diff-all  # run every *-diff target sequentially
make lean-diff      # Lean structural oracle vs tinyexr v3 vs OpenEXR corpus
make codec-diff     # Lean codec vectors vs tinyexr v3 codecs
make lean-validation-test # gate failure, metadata, seeded and strict-mode regressions
make lean-axiom-check # transitive first-party theorem axiom audit
make jph-diff        # HTJ2K wrapper markers/geometry: C vs Lean (4 fixtures)
make deflate-diff DEFLATE=intree  # DEFLATE payloads: in-tree C vs Lean
make deflate-fast-diff # DEFLATE fast lookup, fast loop and bit-buffer transitions: C vs Lean (76 vectors)
make header-validate-diff # shared reader/writer header validation: C vs Lean (240 vectors)
make reader-state-diff # reader error latch / part ownership: C vs Lean (6 vectors)
make image-budget-diff # flat-plane byte budget: C vs Lean (240 vectors)
make tile-geometry-diff # 64-bit tile ceil-div (task.md S4): C vs Lean (104 vectors)
make mip-diff        # mipmap level dimensions + proved downsample span partition: C vs Lean (36 vectors)
make spectral-diff   # spectral-EXR layout names/attributes: C vs Lean (537 name vectors, 27 files)
make zstd-diff       # OpenEXR ZSTD chunk wrapper/header/inner transform: C vs Lean (80 vectors)
make zstd-layout-diff # ZSTD origin/sampling/deep-count/cumulative/table layouts: C vs Lean (100 vectors)
make zstd-payload-diff # ZSTD frame/block header + raw/RLE literals + zero-sequence compressed blocks: libzstd vs Lean (271 records)
make zstd-huff-diff    # ZSTD Huffman tree descriptions (direct + FSE-compressed weights) + canonical table builder: nanozstd vs Lean (245 records)
make zstd-huf-stream-diff # ZSTD Huffman single-stream literal decoder (reverse bitstream + canonical table): nanozstd vs Lean (260 records)
make zstd-huf-frame-diff # ZSTD compressed blocks with single-/four-stream Huffman literals + zero sequences: nanozstd vs Lean (18 records)
make zstd-seq-diff      # ZSTD nonzero sequences, treeless/four-stream literals and full-frame execution: nanozstd vs Lean (21 records)
make zstd-fse-diff     # ZSTD FSE normalized counts + decoding table builder: nanozstd vs Lean (375 records)
make piz-fast-diff    # PIZ 14-bit fast Huffman table lookup: C vs Lean (5 full-table vectors)
make spectral-fourier-diff # spectral Fourier validation/band/budget guards: C vs Lean (22 vectors)
make jxl-diff        # lossless JPEG XL EXR framing/mantissa rounding: C vs Lean (24 vectors)
make jxl-codestream-diff # JPEG XL container jxlc/jxlp box codestream extraction: nanojpxl C vs Lean (24 records)
make jxl-bits-diff    # JPEG XL bit reader, U32/U64 coding and image size header: nanojpxl C vs Lean (552 records)
make jxl-entropy-diff # JPEG XL entropy: integer configs, token expansion, simple/complex prefix codes, ANS: nanojpxl C vs Lean (2380 records)
make jxl-modular-diff # JPEG XL modular stream header + weighted-predictor header: nanojpxl C vs Lean (655 records)
make jxl-stream-diff # JPEG XL entropy decoder init header (LZ77/direct+compressed+MTF clusters/configs/prefix+ANS hists incl nested compressed maps): nanojpxl C vs Lean (792 records)
make jxl-image-diff # JPEG XL codestream image header, extensions and modular frame header: nanojpxl C vs Lean (703 records)
make jxl-decode-diff # JPEG XL entropy decoder runtime: symbol reads, LZ77 copy/distance, special table: nanojpxl C vs Lean (168 records)
make jxl-ma-diff      # JPEG XL modular MA tree: config, flat table build and full property/extra-channel leaf lookup: nanojpxl C vs Lean (544 records)
make jxl-predict-diff # JPEG XL modular non-weighted predictor state/value execution: nanojpxl C vs Lean (154 records)
make jxl-palette-diff # JPEG XL modular palette inverse (fast clamp + general predictor incl self-correcting): nanojpxl C vs Lean (340 records)
make jxl-weight-diff # JPEG XL modular weighted/self-correcting predictor (sc_weight_one/sc_predict/sc_record + full loop): nanojpxl C vs Lean (530 records)
make jxl-props-diff  # JPEG XL modular property cache + previous-channel properties: nanojpxl C vs Lean (380 records)
make jxl-channel-diff # JPEG XL modular generic channel decode (predictors, MA leaf, entropy runtime, value reconstruction): nanojpxl C vs Lean (102 records)
make jxl-transforms-diff # JPEG XL modular palette transform chain inversion: nanojpxl C vs Lean (124 records)
make jxl-rle-diff       # JPEG XL modular gradient/RLE fast path (nj_dec_is_rle + nj_dec_gradient): nanojpxl C vs Lean (230 records)
make jxl-wpfast-diff     # JPEG XL modular weighted-predictor fast path (wp_fast_range/wp_fill/wp_channel): nanojpxl C vs Lean (316 records)
make jxl-channels-full-diff # JPEG XL modular top-level channel decode dispatch (RLE/weighted/generic): nanojpxl C vs Lean (170 records)
make jxl-plain-diff     # JPEG XL modular plain-stream decode orchestration (nj_decode_plain): nanojpxl C vs Lean (186 records)
make jxl-stream-setup-diff # JPEG XL modular stream setup/decode/invert chain (nj_stream_setup/nj_decode_stream/nj_invert_transforms): nanojpxl C vs Lean (108 records)
make jxl-toc-diff # JPEG XL TOC layout, prefix/ANS/LZ77 permutation decode and section entry: nanojpxl C vs Lean (1120 records)
make jxl-lossy-diff  # lossy JPEG XL v3 colour selection/framing: C vs Lean (6 vectors; libjxl optional)
make jxl-vardct-diff # JPEG XL VarDCT descriptors/order/quantizer/LF-corr/HF-block-ctx/HF-pass/HF-meta/dequant-header/defaults/raw/materialize/hf-preset/coeff-ctx/signed/accum/hf-coeff/dct2/hornuss/dct4/dct2d/dct4x8/afv/dct8/dct16/dct32/epf-sigma/epf-pass/epf-apply/dequant-varblock/cfl: nanojpxl C vs Lean (1093 records)
make spectral-fourier-transform-diff # Fourier moments/basis/quantisation/reconstruction: C vs Lean (11 vectors, tolerance 1e-3)
make spectral-transcend-diff # Fourier Horner/sincos64 range reduction & quadrant: C vs Lean (34 bit-exact vectors)
make spectral-round-diff # Fourier binary64 rounding + literals + packed-unpack + mantissa rounds + division + packed special ops: C vs Lean (907 vectors)
make tocio-model-diff # tocio matrix/LUT/exponential models: C vs Lean (600 vectors)
make tocio-bounds-diff # tocio values-fit loader guards: C vs Lean (120 vectors)
make tocio-codegen-semantics-diff # emitted statement AST eval vs C kernels (1080 vectors, incl. exp-linear, log, log-camera, CDL, fixed-function)
make tocio-jit-diff      # JIT vs scalar interpreter parity (256 pixels, 6 op kinds)
make tocio-simd-diff     # SSE2/AVX2/NEON tiers vs scalar interpreter parity
make tir-diff       # tir axis-measure classification: C vs Lean (3240 vectors)
make tir-kernel-diff # tir scalar kernels + conversions: C vs Lean (4096 vectors)
make tir-streaming-diff # tir ring push/pull trace + serial/band parity: C vs Lean (188 trace lines)
make math-test         # structured libm ULP sweep of both math tiers (fast frozen, accurate/exact)
make math-accurate-ulp # exhaustive accurate log2f/exp2f/expf domains + powf(x,1) (~5 minutes)
make math-pow-one-ulp  # exhaustive positive-normal powf(x,1) sweep (~1 minute)
make math-diff         # shared math model: C vs Lean (5764 bit-exact vectors)
make libm-free-gate    # nm-scan + no--lm link smoke for the four shipped libraries
make texcomp-bc-img-diff # BC4/BC5/ETC2/EAC/BC7 image decoders: C vs Lean (900 vectors)
make texcomp-bc5-enc-img-diff # BC3/BC5/EAC/BC7/BC6H public compressors: C vs Lean (800 vectors)
make texcomp-float-dec-diff # BC6H rgb16f/rgbaf, BC7 rgbaf, ASTC-HDR rgbaf: C vs Lean (293 vectors)
make b44-table-diff  # B44 perceptual table boundary entries: C vs Lean (3340 vectors)
make b44-interior-diff  # B44 perceptual table interior: C vs Lean (21901 vectors)
make texcomp-astc-hdrenc-diff # ASTC HDR block + full-image compressors (already gated)
make lean-validation-sanitize # sanitized codec vectors and malformed-vector regressions
```

`make lean-diff` and `make codec-diff` are the validation gates for the model;
`make c11-gate`, `make test-c`, `make fuzz-corpus` are the unchanged C gates.

## Modules

| Module | Contents |
| --- | --- |
| `Exr/Bytes.lean` | Total little-endian readers (`getU8?`, `getU16LE`, `getU32LE`, `getU64LE`, `getI32LE`, …) and writers over `ByteArray`; difference-list `Emit`; append/extract lemmas (`getU8?_append_left/right`, `getU32LE_append_right`, …); `get*(put* x) = some x` round trips. |
| `Tir/Streaming.lean` | Ring occupancy, push eviction guard and pull progress model with proved no-deadlock/occupancy properties. |
| `Tocio/LoaderBoundsCsp.lean` / `Tocio/YamlFuelExact.lean` | CSP/.cube allocation-guard soundness, cube size bounds, and exact YAML fuel/depth boundary (127 parses, 128 fails). |
| `Exr/TileGeom.lean` | 64-bit tile ceil-division model with positivity/coverage proofs (task.md S4). |
| `Exr/Spectral.lean` | Spectral-EXR layout (afichet/spectral-exr, JCGT 2021): channel-name grammar and canonical writer with proved round trip, prefix classifier, header conformance. Boundary: only the `nm` unit, no exponent, SI prefix or `Hz` (the reference regex admits them; no known writer emits them). |
| `Exr/Jxl.lean` | Lossless JPEG XL EXR chunk framing (magic/version header, group/plane row layout, 2^22-pixel stream slicing) and mantissa rounding (`roundBits`): header and pass-through/zero-drop lemmas, group/stream helpers, and proved HALF/FLOAT rounding laws (`roundBits_half_spec`, `roundBits_float_spec`: finite output, cleared low mantissa bits, preserved sign, bounded magnitude move, idempotence; `roundBits_*_idem`) plus lossless payload `decodeBlock_length` and `decodeBlock_idem`. Pinned by `make jxl-diff` (24 C vectors with length/idempotence checks). |
| `Exr/JxlBits.lean` | Verified JPEG XL codestream bit reader and header integer coding: LSB-first `getBit`/`peekBits`, bounded `readBits` (proved value `< 2^n`, position advance, out-of-bounds rejection), `readU32` fixed-selector coding, `readU64` variable-length coding with the 12-bit/8-bit/4-bit shift loop, and the JPEG XL image size header (`readSizeHeader`: div8, height U32(1,9/1,13/1,18/1,30), ratio codes 0..7 with exact width formulas). Differential-gated bit-for-bit against nanojpxl C `nj_br_read`/`nj_br_u32`/`nj_br_u64`/`nj_read_size` by `make jxl-bits-diff` (552 records: all U32 selectors with 0..30-bit widths, U64 selectors 0..2 and selector-3 loops of 0..7 continuation bits plus 60-bit terminal, all div8/ratio/size-selector combinations and random bitstreams; position/count checked on every record). |
| `Exr/JxlEntropy.lean` | Verified JPEG XL entropy primitives mirroring `nanojpxl_entropy.c`: `bitlen`, integer-config header parsing (`intConfigParse` mirroring `int_config_parse` with split/msb/lsb validation), clustered token expansion (`readUint` mirroring `nj_read_uint` including uint32 wrap semantics), canonical two-level prefix-code table builder (`pfxBuild` mirroring `pfx_build`: Kraft-total validation, canonical codes, 8-bit root split, subtable sizing/fill), prefix lookup (`pfxRead` mirroring `pfx_read`), simple prefix-code header parser (`pfxParseSimple` mirroring `pfx_parse_simple`), complex prefix-code header parser (`pfxParseComplex` mirroring `pfx_parse_complex`: code-length-code weights, single-symbol clh shortcut, canonical clh codes, 16/17 run-count repeats, weight total validation) and full dispatcher `pfxParse` (`pfx_parse`: alphabet-1 shortcut, simple when hskip=1, complex otherwise). Proved `bitlen_zero`, `readUint_below_split`, `pfxSingle_singleSymbol`, `pfxSingle_rootBits`, `pfxEntry_zero_len`, `pfxParse_single_alphabet`. Gated against nanojpxl C by `make jxl-entropy-diff` (2380 records incl. 156 full `pfx_parse` vectors: 42 valid complex/simple headers with exact tables and 114 rejects; see also `Exr/JxlAns.lean`). |
| `Exr/JxlAns.lean` | Verified JPEG XL ANS distribution header parsing and symbol decoding mirroring `ans_read_u8`/`ans_read_prefix`/`ans_parse`/`nj_ans_read_symbol`: `ansReadU8`, `ansReadPrefix` (including the 4-value case-1 chain), full `ansParse` branches (two-symbol, single-symbol, flat, prefix-coded complex distributions with omit-position reconstruction, repeat markers and histogram expansion), uint8/uint16 truncation, alias-bucket construction (underfull/overfull cutoff redistribution and single-symbol fast path), and `ansReadSymbol` state/alias lookup plus conditional 16-bit renormalization. Proved `ansReadU8_zero`, `ansReadPrefix_sel0`, `ansReadPrefix_sel2`, `ansReadPrefix_sel4`. Gated entry-for-entry by `make jxl-entropy-diff` (2224 records total: 309 integer-config, 300 token-expand, 125 prefix-build, 150 prefix-read, 256 simple-header, 205 ANS-u8, 174 ANS-prefix, 435 ANS-parse with 379 valid/56 rejected and 270 ANS-symbol decodes; bucket fields and roots/subtables exact, 0 mismatches). LZ77/cluster parsing, modular/MA headers and DCT/VarDCT payload remain opaque; C bit-reader error states on truncated streams are outside the symbol-decode model boundary. |
| `Exr/JxlModular.lean` | Verified JPEG XL modular stream-header parsing mirroring `nanojpxl_modular.c`: weighted-predictor header defaults/override fields (`wpHeaderRead`/`wpHeaderReadC`), stream header (`readHeader`) with global-tree flag, transform count and palette transform descriptors, and exact `nj_br_read`/`nj_br_u32` error-latched read semantics (`readBitsC`, `readU32C`) reproducing OK / UNSUPPORTED / CORRUPT classification including truncated streams. Proved `defaultWp_p1`, `defaultWp_p2`, `defaultWp_w0`, `readBitsC_zero`. Gated against nanojpxl C by `make jxl-modular-diff` (655 records: 160 weighted-predictor headers and 495 modular stream headers with 223 valid headers comparing all fields/transforms and bit counts, 209 unsupported and 63 corrupt statuses including semantic rejects and every truncation cut of a 4-transform header; 0 mismatches). Full image/VarDCT orchestration and DCT/VarDCT remain opaque; the MA-tree header/config parser, non-weighted predictor execution, full palette inverse (including self-correcting), weighted/self-correcting predictor filters, generic channel payload decoding, palette transform chaining, gradient/RLE fast-path helpers, weighted-predictor channel fast path, top-level channel decode dispatch, plain-stream decode orchestration and transform stream setup/decode chain are modelled in `Exr/JxlMaTree.lean` / `Exr/JxlPredictor.lean` / `Exr/JxlPalette.lean` / `Exr/JxlWeighted.lean` / `Exr/JxlChannel.lean` / `Exr/JxlTransforms.lean` / `Exr/JxlRle.lean` / `Exr/JxlWpFast.lean` / `Exr/JxlDecodeChannels.lean` / `Exr/JxlPlain.lean` / `Exr/JxlStreamSetup.lean`. |
| `Exr/JxlStream.lean` | Verified JPEG XL entropy decoder initialization header base layer mirroring the header/config layer of `nj_dec_init`/`dec_parse_inner`: LZ77 enabled flag, minimum symbol/length U32s and length integer config; effective context count; single-context and direct cluster-map decoding with hole rejection; prefix/ANS alphabet-size selection; per-cluster integer configs; prefix cluster counts and full `pfxParse` headers (simple, complex and single-alphabet); ANS distribution headers; plus canonical serialization (`serializeDec`, with `decInitParseFrom` retaining the next bit position). Proved `putU32_length`. Gated together with `Exr/JxlFullStream.lean` by `make jxl-stream-diff` (792 records total: 410 valid headers — direct and compressed/MTF context maps including nested maps inside LZ-enabled sub-decoders — and 382 rejects, comparing canonical serialization of every config, cluster map, prefix table and ANS bucket). Channel payloads are modelled in `Exr/JxlChannel.lean`. |
| `Exr/JxlFullStream.lean` | Verified JPEG XL entropy decoder initialization with compressed/MTF context maps mirroring the compressed branch of `nj_read_clusters` and its sub-decoder dispatch: `num_dist <= 2` forbidden-LZ77 bool + single-context `dec_parse_inner` (`innerNoLz`), `num_dist > 2` embedded `nj_dec_init` header (`parseDecInitSubOne`), nested LZ-enabled sub-decoder effective `num_dist=2` cluster map (`readClustersTwo`: direct or compressed/MTF driven by an inner no-LZ sub-sub-decoder), runtime sub-decoder symbol reads via `decReadRT` (prefix/ANS + LZ77), cluster value `<= 255` validation, finalize check, MTF inverse (256-entry move-to-front) and cluster-hole rejection. Proved `mtfDecode_nil`, `mtfDecode_single_zero`. Gated against `nj_dec_init` by `make jxl-stream-diff` (792 records: 410 valid headers including 96 crafted top-level compressed/MTF context-map headers across nd 2..5 with MTF on/off and 96 nested compressed/direct sub-decoder map headers across nd 3..5 with top/sub MTF and direct/compressed combinations, plus 382 rejects including forbidden-LZ77 sub-branches, nested direct/compressed holes, hole-after-MTF/no-MTF, direct-map holes, malformed histograms, truncations and random streams; canonical serialization exact, 0 mismatches). |
| `Exr/JxlImageHeader.lean` | Verified JPEG XL codestream image and frame header parsing mirroring `nanojpxl_decode.c`: error-aware bit/U32/U64/skip/enum primitives (`readBitsC`, `readU32C`, `readU64C`, `skipBitsC`, `readEnumC`), image size header (`readSizeC`), extensions skip loop (`readExtensionsC`: mask bits, per-extension sizes, 2^32 bound and total skip), image header (`readImageHeader`: signature 0x0aff, profile restrictions metadata/extra/float-vs-uint bits/exponent, XYB/default-colour/ICC/gray=1, white-point zoom fields, intent, extensions, custom-fields check, exact OK/UNSUPPORTED/CORRUPT classification), and modular frame header (`readFrameHeader`: VarDCT default, regular frame, Modular, flags, colour encoding, group shift, passes, crop, replace, only-frame, frame name skip, filters/EPF, two extensions). Proved `skipBitsC_zero`. Gated against nanojpxl C by `make jxl-image-diff` (703 records: 374 image headers — 116 valid, 56 unsupported, 202 corrupt — and 329 frame headers — 93 valid, 231 unsupported, 5 corrupt — with all header fields and bit counts exact on successes, including crafted semantic rejects, every sampled truncation and random streams; 0 mismatches). TOC/sections, transform inversion, channel decoding and DCT/VarDCT payload internals remain opaque. |
| `Exr/JxlToc.lean` | Verified JPEG XL TOC layout parsing mirroring `nj_read_toc` and `nj_enter_section`: byte-alignment padding requiring zero bits (`zeroPadToByte`), per-section U32 sizes (`0,10 / 1024,14 / 17408,22 / 4211712,30`), second alignment, cumulative byte offsets, identity, prefix-permutation, single-symbol ANS-state and LZ77-coded permutation entry construction (the permutation decoder goes through `decInitParseFullFrom`, `decBeginRT`, `readPermutationRT` and `decFinalizeRT`, as `nj_read_toc` does) (`TocEntry{off,len}`), count > 65536 rejection, and section selection/bounds classification (`enterSection`: unchanged/range/corrupt). Proved `zeroPadToByte_aligned`, `readToc_none_of_count_gt`, `enterSection_single`. Gated against nanojpxl C by `make jxl-toc-diff` (1120 records: 953 TOC records — 515 valid identity, prefix-permutation, ANS-state-permutation and LZ77-permutation TOCs with exact offsets/lengths — and 438 rejects including count >65536, bad padding, invalid/truncated permutations and random streams; 154 of the TOC records are LZ77-enabled prefix permutation headers (min_symbol 16, min_length 3/4, copies with history spanning the end value and the Lehmer code, copies left pending at finalize): 108 accepted, 46 rejected (copied out-of-range Lehmer entries, copy token before any symbol, truncations); 167 `enterSection` records — 72 unchanged, 27 in-range, 68 corrupt; 0 mismatches). C `nj_read_toc` accepts LZ77-coded TOC permutations, and so does `readToc`. |
| `Exr/JxlDecode.lean` | Verified JPEG XL entropy decoder runtime execution: `decReadSymbol` over prefix/ANS histograms, `decRead` cluster mapping plus integer-token expansion, `permContext` and `readPermutation` (Lehmer/Fenwick unranking, generic over the reader as `readPermutationWith`; `readPermutationRT` runs it through the LZ77 runtime decoder for VarDCT coefficient orders, sharing copy history across a pass's permutations as `nj_hf_pass_read` does), plus LZ77 runtime support (`DecRuntime`, `decBeginRT`, `decReadClusteredRT`, `decReadRT`, `decFinalizeRT`, the 120-entry `lz77SpecialDistances` table, copy states, window-clamped distance resolution, overflow checks and decoded history). Proved `permContext_le`, `decFinalizeRT_prefix`. Gated by `make jxl-decode-diff` (168 records: 159 valid decoder runs covering normal tokens, token extra bits, LZ77 back-copies, multiple LZ runs, special distance multipliers 1..5, and 9 rejects from stream truncations; decoded values and consumed bits exact, 0 mismatches). Used by compressed/MTF context-map sub-decoder decoding (`Exr/JxlFullStream.lean`) and channel payload decoding in `Exr/JxlChannel.lean`. |
| `Exr/JxlMaTree.lean` | Verified JPEG XL modular MA-tree header/config parser mirroring `nj_ma_config_read`: `unpackSigned` zigzag decoding; tree-decoder `nj_dec_init(...,6)` header + runtime symbol reads for property/value/predictor/offset/multiplier-log/multiplier-bits contexts; node limit/size cap and property <=256/predictor <=13/mul-log <=30/mul-bits bound checks; leaf cluster assignment from the second decoder header; reverse queue/child-contiguity/root validation; child cycle/range checks; and fold-0 `ma_flatten` non-flattenability/size calculation (`flattenNflat`). Proved `unpackSigned_zero`, `unpackSigned_one`. Gated against nanojpxl C by `make jxl-ma-diff` together with `Exr/JxlMaFlat.lean` (544 records: 71 valid trees — single leaf, 2-leaf branch and random full binary trees with varied clusters — 92 rejects covering node limits, property/predictor/mul-log bounds, invalid tree shapes and truncations, 71 flattened tables, 142 cache-only leaf lookups and 168 full leaf lookups using extra-channel properties; 0 mismatches). Channel payload decoding is modelled in `Exr/JxlChannel.lean`; predictor/property layers are modelled in `Exr/JxlPredictor.lean` / `Exr/JxlWeighted.lean` / `Exr/JxlProps.lean`. |
| `Exr/JxlMaFlat.lean` | Verified JPEG XL flattened MA-tree construction and full leaf selection: `flattenMa` mirrors `ma_flatten` with `fold=0` (quaternary flat entries, child branch folding, `split0/1/2`, `prop1/2`, leaf copy, `nflat` growth guard); `maGetLeafFull` mirrors `ma_get_leaf` with a 16-entry property cache and previous-channel `props_get_extra` values for properties >=16 (`v <= split` decisions and `off0/off1` child offsets), with `maGetLeaf` as the `ps = NULL` specialization. Canonical serializers cover flat entries and 16-byte leaf words. Proved `serializeFlat_nil`, `maGetLeaf_eq_full_none`. Gated by `make jxl-ma-diff` (71 flat tables compared entry-for-entry + 142 cache-only leaf lookups + 168 full extra-channel-context lookups compared exactly, 0 mismatches). Channel payload decoding is modelled in `Exr/JxlChannel.lean`. |
| `Exr/JxlPredictor.lean` | Verified JPEG XL modular predictor state and non-weighted value execution mirroring `pred_state_reset`, `pred_nn/ne/nee/ww`, `nj_gradient`, `predict_sample` and `pred_record`: `PredState` with previous/current row buffers, `prev_grad` and 32-bit wrapping, `toI32`/truncated `cdiv`/arithmetic `ashr` helpers, all predictor modes 0..13 (zero, west, north, averages, select, gradient, NE/NW/WW, AVG_ALL, self-correcting with supplied prediction), row swap/length bookkeeping and `props`-equivalent `prev_grad` update. Proved `toI32_zero`, `predictSample_zero`. Gated by `make jxl-predict-diff` (154 records: deterministic 3×3 grids for predictors 0..13 plus 140 random width/height/sample grids; every predicted sample compared int32-exact, 0 mismatches). Weighted/self-correcting error-filter state is modelled in `Exr/JxlWeighted.lean`; channel payload decoding remains opaque. |
| `Exr/JxlPalette.lean` | Verified JPEG XL modular palette inverse transform mirroring `delta_palette`, `implicit_colour` and `palette_inverse` for all predictors: 72-entry delta table, negative-index/outside-table implicit colour formulas with depth 16/24, fast clamp path (`deltas==0`, `predictor==0`, `tableWidth>0`) over `width×height` while preserving stride tails, general non-weighted path with table lookup, implicit colour, predictor addition for `i < deltas`, `predRecord` updates, 32-bit wrapping and stride bounds, plus `paletteInverseGeneralSC`/`paletteInverseWithWp` for the self-correcting/weighted predictor (`predictor == 6`) using `weightedReset`/`weightedPredict`/`weightedRecord` and the supplied weighted-predictor header. Proved `deltaPalette_length`, `paletteInverseGeneralSC_height_zero`. Gated against nanojpxl C by `make jxl-palette-diff` (340 records: 80 fast-path and 120 general non-SC grids plus 140 self-correcting grids with default/custom/zero headers, depths 16/24, varied deltas/widths/heights/strides and int32-extreme indices; outputs int32-exact, 0 mismatches). Channel payload decoding is modelled in `Exr/JxlChannel.lean`. |
| `Exr/JxlWeighted.lean` | Verified JPEG XL modular weighted / self-correcting predictor mirroring `sc_weight_one`, `sc_predict`, `sc_record` and the weighted-mode `props_compute`/`pred_record` integration: 65-entry reciprocal lookup table, unsigned 32-bit multiply/add/shift semantics, `sc_weight_one` small/large error paths with `Nat.log2` scaling, fast equal-neighbour shortcut, four subpredictor error sums, default vs custom weighted-predictor parameters (`p1/p2/p3a..e`, `w0..w3`), signed arithmetic shifts, MED sign/clamp condition, max-error selection, true/subpredicator error-row updates and row-wrap/next-row reads. Proved `scWeightOne_zero_one`. Gated against nanojpxl C by `make jxl-weight-diff` (530 records: 120 direct `sc_weight_one` vectors, 140 arbitrary-state `sc_predict` vectors including fast path/default/custom weights, 180 arbitrary-state `sc_record` vectors covering wrap/single-width/first-row and mid-row paths, plus 90 full weighted predictor grids with predictors 0..13 default and random headers; all scalar/state/result fields int32/int64-exact, 0 mismatches). Channel payload decoding remains opaque; the 16-property cache and extra-channel lookup are modelled in `Exr/JxlProps.lean` and integrated in `maGetLeafFull` in `Exr/JxlMaFlat.lean`. |
| `Exr/JxlProps.lean` | Verified JPEG XL modular predictor property cache and channel-derived properties mirroring `props_compute` and `props_get_extra`: 16-entry cache (channel, stream, x/y, wrapped absolute n/w, n/w, wrapped differences for w-prev_grad, w-nw+n, w-nw, nw-n, n-ne/n-nn/w-ww and max error), weighted/non-weighted `has_sc` and self-correcting result attachment, plus previous-channel lookup with `nprev` bound, channel bounds, magnitude/signed values, first-cell/edge/nw-gradient cases and signed 32-bit wrapping. Proved `propsGetExtra_prev_empty`. Gated against nanojpxl C by `make jxl-props-diff` (380 records: 60 non-weighted and 80 weighted predictor grids comparing every cache word/has_sc/self-correcting result including int32 extremes and default/custom headers, plus 240 direct extra-channel context vectors over 1..6 channels, 0..5 previous mappings, varied widths/heights/strides and edge/out-of-range positions; 0 mismatches). Channel payload decoding remains opaque; MA-tree traversal using these properties is modelled by `maGetLeafFull` in `Exr/JxlMaFlat.lean`. |
| `Exr/JxlChannel.lean` | Verified JPEG XL modular generic channel payload decoding mirroring the generic path of `nj_decode_channels`: `usesWeighted` (property 15 or self-correcting leaf), `usesNeighbourProperties` (properties outside 0,1,15), `saturatedGradient` (int64 clamp), `magnitude`, `wpFastTree`, `maGradientLookup` reachability over property 9, previous-channel selection (matching dimensions in descending index order, capped at 5 in prediction context), per-channel predictor reset, per-pixel property computation with optional saturated property 9, MA leaf lookup with previous-channel context, clustered entropy symbol reads via `decReadClusteredRT` (prefix/ANS/LZ77), `unpackSigned`/multiplier/offset reconstruction, value wrapping, `predRecord`/weighted correction update, zero-size channel skipping, and finalization rejection. Proved `saturatedGradient_zero`. Gated against nanojpxl C by `make jxl-channel-diff` (102 records: 90 valid cases over 9 tree shapes incl. channel/stream/y/gradient-property9/weighted property15/weighted non-neighbour/extra-property16/single-leaf/3-leaf nested trees, 1..3 clusters, 1..3 channels with stride tails, default/custom/zero weighted headers and varied predictors/multipliers/offsets, plus 12 truncated-payload rejects; output channel blobs and status exact, 0 mismatches). ANS/LZ77 multi-symbol payload vectors in this gate (runtime separately gated by `jxl-decode-diff`), full image/VarDCT orchestration and DCT/VarDCT remain opaque; palette transform chaining is modelled in `Exr/JxlTransforms.lean`, gradient/RLE decoding in `Exr/JxlRle.lean`, the weighted-predictor fast path in `Exr/JxlWpFast.lean`, top-level dispatch in `Exr/JxlDecodeChannels.lean`, plain-stream orchestration in `Exr/JxlPlain.lean` and transform stream setup in `Exr/JxlStreamSetup.lean`. |\n| `Exr/JxlCodestream.lean` | Verified JPEG XL container codestream extraction mirroring nanojpxl `nj_open_stream`/`nj_join_stream`: accepts a bare codestream (`ff 0a` signature) by identity (`extractCodestream_bare`), otherwise checks the 12-byte BMFF signature and scans boxes; concatenates `jxlc` payloads and `jxlp` payloads after skipping the 4-byte `jxlp` index, ignores metadata boxes, supports 32-bit size, `size=0` (to end), and extended 64-bit sizes with clamping to remaining input, and rejects short/bad signatures, box sizes below the header, short `jxlp` boxes and containers with no codestream box. Big-endian 32-bit read/emit round trip (`getU32BE_putU32BE`), local append/read helpers, `hasSignature_append`, and `extractCodestream_emitJxlcContainer` (payload size + 8 < 2^32) are proved. Differential-gated against nanojpxl C `nj_open_stream`/`nj_join_stream` by `make jxl-codestream-diff` (24 records: bare/short/bad containers, single/multiple `jxlc`/`jxlp`, zero/extended sizes, metadata, clamped oversized boxes, truncated extended header, malformed sizes). |
| `Exr/JxlTransforms.lean` | Verified JPEG XL modular palette-transform chain inversion mirroring `nj_invert_transforms`: walks header transforms in reverse order, checks table+index channel availability, applies `paletteInverseWithWp` with the supplied weighted-predictor header and transform descriptor (fast clamp, general and self-correcting paths), updates the index channel in place, preserves untouched channels and returns the final channel copy. Proved `invertTransforms_empty`. Gated against nanojpxl C by `make jxl-transforms-diff` (124 records: 100 valid 0..4 transform chains over 1..5 channels with stride tails, random/default/zero weighted headers, depths 16/24, predictors 0..13, int32-extreme table/index data and extra untouched channels; plus 24 insufficient-channel rejects; final channel stack and output channel blob exact, 0 mismatches). Channel fast paths and DCT/VarDCT remain opaque. |
| `Exr/JxlRle.lean` | Verified JPEG XL modular gradient-only/RLE fast-path helpers mirroring `nj_dec_is_rle` and `nj_dec_gradient`: prefix-only stream detection and LZ77 special-distance-1 predicate (`distMultiplier`, lz cluster cluster-map lookup, single-symbol==1, config split>1), carried `RleState` (`last`/`copy`/`decoded`), prefix token reads, LZ77 copy length decoding with overflow/zero guards and decoded>0 guard, `readUint` value expansion, gradient prediction with exact first-row/row-edge neighbour updates, wrapped multiplier/offset value reconstruction, channel writes, state and bit-position update. Proved `decIsRle_no_prefix`. Gated against nanojpxl C by `make jxl-rle-diff` (230 records: 70 parsed-header `nj_dec_is_rle` cases across no-LZ/4 LZ cluster kinds and distance multipliers, 4 manual no-prefix/non-LZ predicate cases, and 156 `nj_dec_gradient` cases with 50 no-LZ +70 LZ copy sequences, inherited state, 0/large multipliers, stride tails, plus 10 copy-before-decoded, 10 out-of-range-cluster and 16 truncated-payload rejects; state, bit position, output channel and status exact, 0 mismatches). Dispatch wiring into top-level channel decode is modelled in `Exr/JxlDecodeChannels.lean`; the weighted-predictor fast path is modelled in `Exr/JxlWpFast.lean`. |
| `Exr/JxlWpFast.lean` | Verified JPEG XL modular weighted-predictor channel fast path mirroring `wp_fast_range`, `wp_fill` and `wp_channel`: tree validation over gradient/self-correcting leaves and property 15/0/1 values (range `hi-lo < 32768`, ±32768 bound); LUT fill over error ranges with property-15 branch splitting and channel/stream property selection; and `wp_channel` decoding with self-correcting prediction/recording, gradient or self-correcting leaf prediction, `ansReadSymbol` + `readUint` token reconstruction, optional LUT vs flattened-tree property cache (`magnitude`, wrapped neighbour diffs, saturated property 9, self-correcting max error), wrapped multiplier/offset arithmetic, row/edge neighbour updates, ANS state/bit-position propagation and channel writes. Proved `wpFill_empty_range`. Gated against nanojpxl C by `make jxl-wpfast-diff` (316 records: 140 manual-tree `wp_fast_range`/`wp_fill` cases — 52 valid ranges/LUTs and 88 invalid features/empty/spread/range rejects — plus 176 parsed MA-tree `wp_channel` cases — 100 OK single-symbol (34 LUT, 66 tree-walk, 44 saturated), 48 OK multi-symbol (18 LUT, 30 tree-walk, 25 saturated) over two-symbol alias-bucket and flat distributions with split configs exercising state refills and clustered `readUint` extra bits, default/custom/zero weighted headers, predicates/branches/offset/multiplier extremes, and 28 payload-truncated/ANS rejects; LUT entries, state, bit position, channel blob and status exact, 0 mismatches). Top-level dispatch is modelled in `Exr/JxlDecodeChannels.lean`. |
| `Exr/JxlDecodeChannels.lean` | Verified JPEG XL modular top-level `nj_decode_channels` dispatch: empty-channel OK shortcut; width computation; single-leaf gradient/RLE fast path condition (`nraw==1`, leaf property <0, predictor 5, offset 0, `decIsRle` with width) and carried-state `decGradient` loop over channels; weighted-predictor ANS fast path (`!usePrefix`, `!lz77Enabled`, `usesWeighted`, `wpFastTree`, `wpFastRange`, per-channel `wpFill`/`wpChannel` with state/position carried, optional LUT); fallback to `decodeChannelsGeneric`; begin/finalize checks including ANS signature state `0x130000`. Proved `decodeChannels_empty`. Gated against nanojpxl C by `make jxl-channels-full-diff` (170 records: 40 RLE fast-path, 40 weighted LUT, 40 weighted tree-walk, 20 weighted bad-final-state rejects and 30 generic-path cases over 1..3 channels with stride tails and default/custom/zero weighted headers; final channel blobs, decoder state, bit position and status exact, 0 mismatches). Multi-symbol ANS fast-path payloads are gated at the `wpChannel` level by `make jxl-wpfast-diff`; this top-level dispatch gate covers single-symbol streams. Plain-stream orchestration is modelled in `Exr/JxlPlain.lean` and transform stream setup in `Exr/JxlStreamSetup.lean`. |
| `Exr/JxlPlain.lean` | Verified JPEG XL modular plain-stream decode orchestration mirroring `nj_decode_plain`: >5-channel UNSUPPORTED guard, zero-sample OK shortcut, modular stream-header parsing (`readHeader`) with UNSUPPORTED/CORRUPT propagation, `ntransforms != 0` UNSUPPORTED check, global-tree selection with missing-global CORRUPT, local tree header parsing from the post-header bit position (`maConfigReadFrom`) with `min(1024+samples, 2^20)` node limit, and dispatch into `decodeChannels`. Proved `decodePlain_empty_channels`. Gated against nanojpxl C by `make jxl-plain-diff` (186 records: 128 OK over local generic/RLE/weighted-LUT/weighted-tree and global prefix/weighted trees plus zero-sample cases; 30 UNSUPPORTED for transforms/bad fields/>5 channels; 28 CORRUPT for missing global, bad predictor, truncated header and corrupt local tree; final channels, state, bit position and status exact, 0 mismatches). Transform stream setup is modelled in `Exr/JxlStreamSetup.lean`; full image/VarDCT orchestration and DCT/VarDCT remain opaque. |
| `Exr/JxlStreamSetup.lean` | Verified JPEG XL modular stream setup and stream decode dispatch mirroring `nj_stream_setup`/`nj_decode_stream`: modular header parsing with UNSUPPORTED/CORRUPT propagation, palette table channel insertion (`w=stride=size`, `h=1`, zeroed `size`-or-1 data) with >131072 transform-size UNSUPPORTED guard, global-tree selection with missing-global CORRUPT, local tree parsing from the post-header bit position with sample-dependent node limit, and global/local tree dispatch into `decodeChannels`. Proved `tableChannel_w`, `tableChannel_h`. Gated against nanojpxl C by `make jxl-stream-setup-diff` (108 records: 48 setup vectors — 18 local, 14 global, 8 missing-global corrupt, 8 oversized-transform unsupported — comparing header blob, channel stack, local tree serialization and bit position; plus 60 full setup→decodeStream→invertTransforms chains over 0..4 transforms with prefix/RLE/weighted local and prefix global trees comparing final channel stack, output channel, state and bit position; 0 mismatches). Full image/VarDCT orchestration and DCT/VarDCT remain opaque. |
| `Exr/JxlLossy.lean` | Lossy JPEG XL v3 colour framing: eligible R/G/B-else-Y selection, body versions 1/2, 1/3 colour index count, opaque VarDCT stream extent and non-colour stream grouping; proved selection length is 0/1/3 (`pickColour_len_cases`, `pickColour_mem_eligible`), `parseLossy_sound` (header/body/indices/selection/eligibility/Nodup extraction) and `lossyFrameCheck_sound` (existence of parsed frame plus complete non-colour stream consumption), gated by `make jxl-lossy-diff` (6 C vectors: body version 1/2; libjxl optional). |
| `Exr/JxlVarDct.lean` | Verified JPEG XL VarDCT header/descriptor/pass/meta/dequant-header surface mirroring `nanojpxl_vardct.c`: transform descriptor tables/helpers (`trSelectSize`, `trMatrixIndex`, `trOrderId`, `trMatrixSize`, `trNeedTranspose` for all 27 transform types), natural coefficient order construction (`fillNaturalOrder`, LF-block prefix plus anti-diagonal traversal with exact `x < lbw && y < lbw` skip), error-latched quantizer header (`quantizerReadC`), LF colour-correlation header (`lfChanCorrReadC`) with IEEE half-to-binary32 bit expansion (`f16ToF32Bits`, `readF16C`, including subnormal, signed-zero and invalid exponent-31 cases), HF block-context header (`hfBlockCtxRead`: default map shortcut, custom LF/QF thresholds via `unpackSigned`, 39×bsize cluster map through `readClustersFull`, 64-block and 16-cluster limits), HF pass header (`hfPassRead`: 13-bit coefficient-order mask, permutation decoder init/begin, per-order/channel `readPermutationRT` (LZ77 runtime, copy history shared across the pass) applied to natural order, finalize, 495×presets×clusters overflow guard and distribution decoder init), HF varblock metadata (`hfMetaRead`: LF-group block-grid sizing, varblock count guard, 4-channel modular plain decode, CFL factor copy, varblock tiling/overlap/subsampling/border/bounds/descriptor/sharpness validation, block-info table, and with EPF enabled the binary32 sigma plane `epf_quant_mul = quant_mul*65536/global_scale`, `sigma_base = epf_quant_mul/hf_mul`, `sigma = sigma_base*sharp_lut[sharp]`), and dequantization-matrix header `all_default` / modes 0..7 (`dequantMatricesRead`, `readDctParamsC`, `readFixedC`, `mul64F32Bits`, `scaleFixedRows`, `dqDefault`/`mkDqDefault` full binary32-bit default tables for all 17 slots, 17-slot transform order, mode/matrix-index validation, exact fixed/dct/dct4x4 encoding lists, and mode 7 modular raw matrices: f16 denominator plus three `rawChannel` planes decoded through `decodePlain` at stream `1 + numLfGroups*3 + slot`, capturing the raw int32 channel data, plus mode-1 reciprocal layout and transpose bit permutation). Proved `trSelectSize_none_of_ge`, `trMatrixDims_pos`, `trNeedTranspose_dct8`, `f16ToF32Bits_one`, `lfChanCorrReadC_default`, `defaultBlockCtxMap_length`, `hfBlockCtxRead_default`, `mul64F32Bits_zero`, `dqDefault_modes`, `f32InvPow2_one`, `mode1MatrixBits_length`, `mode2LayoutBits_length`, `transposeIndex_lt`, `transposeIndex_involutive`, `f32OfSmallInt_one`, `f32OfSmallInt_neg_one`. Gated against nanojpxl C by `make jxl-vardct-diff` (1093 records: 27 T descriptors, 13 O natural-order tables with full-entry rolling hash + samples, 60 Q quantizer, 60 C LF-correlation incl. invalid-half cases, 68 H HF block-context (48 OK +20 rejects bsize>64/hole/truncation), 115 P HF-pass (25 order-mask-0 OK, 12 identity-permutation/order OK over masks {1,2,3,0x1F,0x7F,0x8F}, 48 non-identity permutations from hand-built multi-symbol prefix streams over masks {1,2,3,5,0x11,0x1F,0x41,0x8F} — 16 without LZ77 and 32 LZ77-enabled with copy history spanning permutations and orders —, 12 pass headers captured from the frame decoder on the embedded libjxl files (including the LZ77-coded orders of the 129×20 and 130×20 frames) plus 6 truncations of the first, and 12 rejects truncated/overflow/dist; exact dist-header metadata, bit position and all active order tables hashed/sampled), 60 M HF-meta (36 OK with 1..4 block grids, multi-block varblocks, 4-channel modular decode, CFL copy and sharpness validation; 24 rejects nb_blocks/bounds/subsampling/descriptor/sharpness/truncation), 37 D dequant-header records (33 OK: one mode-7 raw matrix over three 8×8 modular channels with f16 denominator and captured raw data, all_default=1, all-mode-0, six mixed default/explicit slots, and 24 records across 17 slots modes 1..6 with valid/invalid f16 fixed/dct params and matrix-index mode validation, comparing exact mode/fixed/dct/dct4x4/denominator/raw encoding lists per slot; 4 invalid-mode-at-disallowed-matrix rejects), and materialization records (41 mode-5 AFV `X` records through `ensureChannel`/`mode5MatrixBits` — one fixed parameter set plus 40 random valid f16 sets with 1..8 DCT8×4 and DCT4×4 band parameters, 32 accepted with the full 8×8 matrix and transpose compared bit-exactly and 8 rejected by a non-positive band or element validation —, mode 1 and mode 2 reciprocal layouts from f16 fixed inputs, and three mode-7 raw channels times power-of-two denominators −1, −2 and −0.5, each comparing the full 8×8 matrix and its transpose bit-exactly; `f32InvPow2` exact for powers of two, `mode1LayoutBits`/`mode1MatrixBits`, `mode2Assign`/`mode2LayoutBits`/`mode2MatrixBits`, `f32OfSmallInt`/`f32MulPow2`/`mode7MatrixBits` and `transposeIndex`/`transposeBits`); 0 mismatches). The HF coefficient prologue is modelled as `hfPresetBits` (preset index width) and `hfCoeffPrologue` (preset read plus cluster-map bounds), with proved `hfCoeffPrologue_bounds` (preset in range, `495 * clusters * (hfp+1) ≤ num_dist`, advanced position); 9 preset-width records are gated against C `nj_bitlen`. The coefficient context tables are modelled exactly (`coeffFreqContext`, `coeffNumNonzeroContext`, `coeffContext`) with proved lengths, table bounds, `coeffContext_le` (≤ 473 over valid indices), `coeffContext_lt_458_of_nzi_le_31` and the guard witness `coeffContext_62_62_1 = 473`; both tables and 80 sampled contexts are gated against C. Signed coefficient unpacking is modelled as `unpackSigned` with proved even/odd formulas (`unpackSigned_even`, `unpackSigned_odd`), `unpackSigned_eq_zero_iff` and `unpackSigned_pos_iff`; 80 values are gated against real C `nj_unpack_signed`, and the C side also checks that the HF inline expression `(u >> 1) ^ (((~u) & 1u) - 1u)` agrees with `nj_unpack_signed` on every gated value. Coefficient accumulation is modelled as `coeffAdd` (signed int32 wraparound via `wrapI32`), with proved range, idempotence, commutativity, associativity and zero law; 89 edge/random pairs are gated against the real C `NJ_COEFF_ADD` macro. Mode-5 (AFV) materialization `mode5MatrixBits` and the `0 < x < 1e8` element validation are gated through the `X` records; HF coefficient writes are modelled in `Exr/JxlHfCoeff.lean`, DCT transforms in `Exr/JxlDct.lean`, EPF in `Exr/JxlEpf.lean` and lossy kernels in `Exr/JxlDequant.lean`/`Exr/JxlCfl.lean`. |
| `Exr/SpectralFourierTransform.lean` | Executable Float model of the spectral Fourier numerical pipeline: piecewise-linear moments on `[-π,0]`, Gauss–Jordan basis inverse, sigmoid AC bit curve, normalisation, 2×2 subsampling, quantisation and reconstruction. Numeric differential oracle only (tolerance `1e-3` against C); not an IEEE-754 bit proof; HALF DC storage is included, while trig/double rounding remains a numeric boundary. Pinned by `make spectral-fourier-transform-diff` (11 vectors). |
| `Exr/SpectralTranscend.lean` | Real Horner polynomials of the C spectral transcendental core (`sinSmallR`, `cosSmallR`, `expPolyR`) with finite Taylor-sum identities and explicit absolute truncation bounds from Mathlib's exponential remainder (`sinSmallR_abs_error`, `cosSmallR_abs_error`, `expPolyR_abs_error`). Proves the Cody-Waite two-term π/2 constant error (`pio2Approx_error`) and reduced-argument error (`codyWaiteReduce_error`), exact quadrant identities (`sin_quadrant_eq`, `cos_quadrant_eq`), and a combined range-reduction + Taylor-truncation bound (`codyWaite_sincosSmall_error`). Models binary64 rounding abstractly via `RoundNearest u fl`: Horner error bounds with rounded coefficients and rounded inputs (`hornerFl_error_le`, `hornerFlC_error_le`, `hornerFlC_input_error`), concrete coefficient lists for sin/cos/exp (`sinPolyR_fl_error`, `cosPolyR_fl_error`, `expPolyR_fl_error`), the four-operation Cody-Waite rounding/total error bounds (`codyWaiteReduceFl_error`, `codyWaiteReduceFl_total_error`), and complete rounded `sin_small`/`cos_small` operation chains (`sinSmallFl_error`, `cosSmallFl_error`) including `r*r`, squaring, final multiplications and addition. Horizontal-form coefficient lists (`sinCoeffsR`, `cosCoeffsR`) and Lipschitz bounds (`sinSmallR_lipschitz`, `cosSmallR_lipschitz`) feed the end-to-end binary64 pipeline theorem `codyWaite_sincosSmall_binary64_error`. Executable `Float` models (`sinSmallF`, `cosSmallF`, `expPolyF`, `codyWaiteArgF`, `sincos64F`) are bit-exact against `exr_math_i_sin_small`/`cos_small`/`exp_poly` and `exr_math_i_sincos64` by `make spectral-transcend-diff` (34 vectors including range reduction and quadrant sin/cos). `Exr/SpectralRound.lean` adds an explicit binary64 rounding function `roundBinary64` (nearest multiple of `2^(e-52)` in each binade) with proved `roundBinary64_error`/`roundBinary64_roundNearest` for unit roundoff `2^-53`, and specializes the end-to-end theorem to `codyWaite_sincosSmall_roundBinary64_error`; the C compiler bit patterns for all 33 Fourier coefficient/range-reduction literals are checked against Lean `Float.toBits` by `make spectral-round-diff` (0 mismatches). It also proves `roundBinary64_idem`, `roundBinary64_normal_significand`/`roundBinary64_any_significand` (fixed points on all binary64 grids, including the `2^53` boundary), and `roundBinary64_unpackedValue` (every finite/zero `Float.Model.unpack` value is fixed by `roundBinary64`, covering normals and subnormals); 14 C normal/subnormal/signed-zero packed unpacks are field-checked against `UnpackedFloat.unpack`; the same gate pack-bit-checks 316 C hardware binary64 divisions against Lean `UnpackedFloat.div` and 484 special/finite C hardware +,-,*,/ ops against `Float.Model` ops. Finite mul/add/sub/div half-ULP operation bounds, the inexact-accuracy division path, and packed special-value unpack equations with `packedValue`/`roundBinary64` mapping are proved in `Exr/FloatModelRound.lean`; lifting finite bounds through `Float.Model.pack`/generic canonical-finite roundtrip and ideal `roundBinary64` tie/overflow equality remain the numeric boundary. |
| `Exr/SpectralRound.lean` | Concrete ideal binary64 rounding model for the Fourier error bounds: `binExp` (`floor(log2 |z|)`), binade bounds `binExp_lower`/`binExp_upper`, `roundBinary64` (nearest multiple of `2^(e-52)` in each binade, ties upward), and proved `roundBinary64_error` / `roundBinary64_roundNearest : RoundNearest (2^-53) roundBinary64` for all reals. Specializes the end-to-end pipeline to `codyWaite_sincosSmall_roundBinary64_error` using only exact range-reduction/rounded-argument hypotheses. Bridge laws: `roundBinary64_idem` (one rounding step reaches a fixed grid point), `roundBinary64_exact_of_binade`, `roundBinary64_normal_significand`/`roundBinary64_any_significand` (fixed points for any nonzero significand ≤ `2^53` times a power of two, both signs), `unpack_finite_mantissa_lt` (binary64 unpack mantissa < `2^53`, subnormals included), `roundBinary64_unpackedValue` (every finite/zero `Float.Model.unpack` value is fixed by `roundBinary64`), and `unpackedValue`/`signValue`. Gated with `make spectral-round-diff` (907 vectors: 33 C compiler literal bit patterns vs Lean `Float.toBits`, 14 packed normal/subnormal/signed-zero binary64 unpacks vs `UnpackedFloat.unpack` fields, 60 extended-mantissa nearest-even rounds vs a C integer oracle, 316 finite C hardware binary64 divisions vs Lean `UnpackedFloat.div` pack bits, and 484 mixed special/finite +,-,*,/ ops vs `Float.Model` pack bits, 0 mismatches). Lifting finite bounds through `Float.Model.pack`/generic canonical-finite roundtrip and ideal `roundBinary64` operation equality remain the documented boundary. |
| `Exr/FloatModelRound.lean` | Verified core of Lean's `Float.Model` extended-mantissa rounding used by the Fourier binary64 bridge: `shiftExact`/`ExtendedMantissa` right-shift semantics, exact mantissa `m / 2^n`, exact round/sticky-bit classification relative to half an ULP (`extendedMantissa_shift_accuracy`: exact/lt/eq/gt correspond to remainder = 0 / <half / =half / >half), the half-ULP core rounding bound `extendedMantissa_shift_roundedMantissa_error`: `|roundedMantissa - m/2^n| ≤ 1/2` for every natural mantissa and shift, and the exact no-shift theorem `roundWithAccuracy_binary64_exact_no_shift`. General shifted exact-accuracy normalization is `roundWithAccuracy_binary64_exact_eq_shifted` / `roundWithAccuracy_binary64_exact_value_error` (normal shifts, −1074 subnormal clamp, rounded `2^53` overflow normalization); `unpacked_mul_finite_value_error` gives the finite×finite `UnpackedFloat.mul` product half-ULP bound over arbitrary signs and positive significands; `decreaseExponent_value`/`align_value`, `round_binary64_value_error` and signed-Int `normalize_binary64_value_error` yield `unpacked_add_finite_value_error`/`unpacked_sub_finite_value_error` for aligned signed mantissa `z`. The inexact-accuracy core is closed by `accuracyDelta`/`AccuracyMatches`, `exact_shift_two_eq_ofMantissaAndAccuracy` (encoding accuracy as the low two bits of `4m+c`), `ofMantissaAndAccuracy_shift_roundedMantissa_error_real` (arbitrary δ consistent with the accuracy lies within half an ULP of `(m+δ)/2^n`), `roundWithAccuracy_binary64_acc_eq_shifted`/`roundWithAccuracy_binary64_real_value_error`, and `roundWithAccuracy_zero_value_error` (mantissa zero at/below the −1074 subnormal limit). `accuracyOfFraction_matches`, `divCore_value_relation`, `divCore_four_pow52_of_target_gt`, `divCore_target_le_targetExponent` then yield `unpacked_div_finite_value_error`: finite×finite `UnpackedFloat.div` returns a value within `(1/2)*2^exp64(m,e)` of the exact quotient for all positive significands, covering the zero-mantissa underflow/tie branch. Packed special-value semantics are covered by `unpack_model_{add,sub,mul,div}_{nan,inf,inf_inf,zero_zero,...}` unpack equations (NaN absorption, infinity sign tables, zero signs, and zero×finite/zero÷finite shortcuts), `unpacked_{add,sub}_{zero,finite}` equations, `packedValue` (`Option ℝ`), `packedValue_of_unpack_{zero,inf,nan,finite}`, and `roundBinary64_packedValue`/`packedValue_fixed` mapping packed values to `roundBinary64` fixed points; 484 mixed special/finite C hardware binary64 +,-,*,/ operations are pack-bit-checked against `Float.Model` ops. Gated by `make spectral-round-diff` (907 vectors: 60 mantissa-round vectors vs a C integer oracle, 33 C compiler literal bits, 14 packed binary64 unpacks, 316 C hardware binary64 divisions vs Lean `UnpackedFloat.div` pack bits, and 484 packed special/finite ops vs C; 0 mismatches). The generic canonical-finite `Float.Model.pack`/`unpack` roundtrip is proved (`unpack_pack_finite_roundtrip`, `unpack_finite_bounds`, `unpack_pack_of_unpack_model`, `packedValue_pack_unpack`), closing the add/sub zero+finite model shortcuts (`unpack_model_{add,sub}_{zero,finite}`). The arbitrary-accuracy `roundWithAccuracy` output is proved canonical (`roundWithAccuracy_binary64_canonical`: zero or finite with `m<2^53`, `-1074≤e`, subnormal exponent pin), and `unpack_model_pack_roundWithAccuracy` proves its `Float.Model.pack` result either round-trips or overflows to signed infinity (`unpack_model_pack_finite_overflow`). The finite `mul` result is lifted through `Float.Model.pack` (`mul_canonical` for canonical mantissa/exponent products, `unpacked_mul_pack_roundtrip_or_overflow`), and `divCore_canonical` (nonzero quotient is a 53-bit significand or a subnormal-clamped exponent) yields `unpacked_div_pack_roundtrip_or_overflow_of_canonical` for positive quotients. Packed lifting for `round`/`normalize`/`add`/`sub` is now proved as `PackedOrOverflow` (`packedOrOverflow_round` from the canonical output of `roundWithAccuracy`, `packedOrOverflow_normalize`, `packedOrOverflow_add`/`_sub` over `CanonicalU` operands with `packedOrOverflow_{add,sub}_finite`), together with `roundWithAccuracy_zero_exact`, `unpack_pack_{zero,inf,nan}_model` and `packedOrOverflow_of_canonicalU`. The ideal bridge theorem `roundBinary64_eq_of_grid_close` proves exact equality `roundBinary64 x = y` whenever `y` lies on `x`'s binary64 grid (`y = K * 2^(binExp x - 52)`) and is strictly within half an ULP of `x`, and `roundBinary64_eq_of_packed_strict` instantiates it for a packed 53-bit significand at the operation ULP exponent (strict no-tie bound). `roundWithAccuracy_zero_le_struct` and `pack_roundWithAccuracy_zero_of_le` cover zero-mantissa rounding at or below the subnormal limit, so `unpacked_div_pack_roundtrip_or_overflow` lifts finite division through `Float.Model.pack` for every quotient (no positivity hypothesis). The ideal-model caveat: operation bounds are non-strict (exact ties) and can overflow to infinity in `Float.Model.pack` while the ideal model has unbounded exponent. Conditional agreement with the ideal model is proved for the exact-accuracy path: `binExp_eq_of_bounds`/`binExp_finite_value` (binade of `±m·2^e` is `log2 m + e`), `roundBinary64_eq_of_grid_le_noTie` (a non-strict half-ULP grid value equals `roundBinary64 x` when `x` is not a midpoint), `roundWithAccuracy_exact_eq_roundBinary64` (`roundWithAccuracy … .exact` has value `roundBinary64 x` in the normal range without a tie) and `unpacked_mul_pack_eq_roundBinary64`: for normal-significand finite operands, if the packed product does not overflow to infinity, the exact product is not below the normal range and is not a tie, `packedValue (Float.Model.pack (mul …)) = some (roundBinary64 (x1*x2))`. The same holds for the other operations: `roundBinary64_eq_of_binade` (grid value within half a step of `x` in the binade `[2^(E+52), 2^(E+53))`), `round_eq_roundBinary64` (the shifted `round` path), `normalize_eq_roundBinary64` (zero significand gives zero on both sides), `unpacked_add_pack_eq_roundBinary64` / `unpacked_sub_pack_eq_roundBinary64` (hypotheses: no infinity from `pack`, the exact sum/difference nonzero → `-1022 ≤ binExp`, not a tie on the `2^(binExp x - 52)` grid; exact cancellation needs no hypothesis since `+0 = roundBinary64 0`) and `unpacked_div_pack_eq_roundBinary64'` (inexact-accuracy path; hypotheses: no overflow, `-1022 ≤ binExp q` for the exact quotient `q`, quotient not a tie), built on the linking lemmas `divCore_binExp_quotient` (`binExp q = log2 m + T` for the `divCore` mantissa `m > 0` and target exponent `T`) and `divCore_two_pow52_of_binExp` (`-1022 ≤ binExp q` forces `2^52 ≤ m`, also when `T ≤ -1074`); the earlier `unpacked_div_pack_eq_roundBinary64` with hypothesis `-1074 < (divCore …).2.1` is kept. The ideal model rounds ties away from zero and has no subnormal clamp, so the no-tie and normal-range hypotheses are necessary as well as no-overflow. |
| `Exr/JxlHfCoeff.lean` | HF coefficient decoding model mirroring `nj_write_hf_coeff`: `HfCoeffParams`, `HfBlockCtxL`, `HfPassL`, `HfBlockInfo` and `writeHfCoeff` with the preset/cluster prologue, per-LF-block transform/context indices (LF/QF threshold accumulation, block-context map lookup, neighbour-predicted nonzero context), clustered entropy reads for nonzero counts, per-channel nonzero bookkeeping, natural/permuted order resolution, mode-0 offset tables, and the 8×8 / offsets / multi-block coefficient loops with `coeff_shift` and wrapped `coeffAdd` accumulation into the output bit planes, plus `hf_nonzero_mask` accumulation and final ANS-state finalization. Gated against nanojpxl C by `make jxl-vardct-diff` (9 `Z` vectors over DCT8, DCT2, DCT4, DCT16, DCT32, DCT4X8 and DCT64 with `coeff_shift` 0/1 and a discard case: comparing status, final bit position, nonzero mask and all 3×4096 output bit-plane entries; 0 mismatches). The `Z2` vector exercises the `lf_quant` path with nonzero LF block-context counts and quantized LF planes over a 2×2 block grid, `Z3` an LZ77-enabled distribution and `Z4` a single-symbol ANS-coded distribution. `Z5` covers a flat multi-symbol ANS distribution encoded with a matching backward rANS encoder (the alias table is read from the built decoder). |
| `Exr/JxlDct.lean` | Inverse DCT/VarDCT transform models: `idct2InPlace` mirrors the multiplication-free `idct2_in_place` butterfly stage over a strided block (row-major scratch), and `transformDct2` applies stages of sizes 2, 4 and 8 (`nj_dct_2d`-free DCT2). Proved `idct2InPlace_size` and `transformDct2_size`. Because the stage is addition/subtraction only, binary32 results are exact for integer-valued inputs below 2^24; 12 random 8×8 integer blocks are gated bit-exactly against C `transform_dct2` by `make jxl-vardct-diff` (each output bit pattern compared with `f32OfSmallInt` of the Lean integer model). `transformHornuss` mirrors `transform_hornuss` (butterfly, then all four 4×4 residual windows gathered before any write-back, then scatter); it is gated exactly by running the model on inputs scaled by 2^16 (so every dyadic intermediate is an integer) and comparing `(W : Rat)/2^16` with `f32BitsToRat` of the C output bits (12 vectors). The binary32 parts of DCT4 are also modelled with Lean `Float32` and gated bit-exactly: `dct4Inv` (inverse 4-point DCT, 20 vectors), `dct1d4Inv`, `dct2d4Inv` (inverse `nj_dct_2d` 4×4, 16 vectors), `dct1d8Inv`, `dct2d8x4Inv` (inverse 8×4, 12 vectors), `transformDct4x8` (butterfly + two 4×8 halves + transposed/plain scatter, 16 vectors), `transformAfv` (16×16 basis product with the exact C constant table, 4×4 and 4×8 sub-transforms and flipped scatter, 16 vectors), `dct2d8Inv` (full 8×8 inverse 2D DCT, 10 vectors), `dct2d8LfOnly` (LF-only 8×8 path, 10 vectors), `dct1dInv`/`dct1dInvFuel` (general `dct_1d` recursion with the `secHalfBig` table), `dct2dRowsInv` (all `dct_2d_rows` special shapes plus the general row/column passes), `dct2dInv` and `idct2dLfOnly`. Tested at 8×8, 16×16 and 32×32 (full and LF-only, 20 more vectors); larger sizes use the same general model with fuel 9 (n ≤ 4096). `idct2F32`, `transformDct2F32`, `transformHornussF32`, `transformDct4F32` `transformVarblock` (the full `nj_transform_varblock` dispatch) and `transformVarblockLfOnly` (`nj_transform_varblock_lf_only`) are gated for all 27 transform types with a deterministic input generator and an FNV hash over every output sample plus 6 samples per transform (54 vectors, 0 mismatches). |
| `Exr/JxlEpf.lean` | EPF (edge-preserving filter) pass model mirroring the scalar `epf_pass_impl` of `nanojpxl_filter.c` in Lean `Float32`: `mirror` (proved to stay in range), the per-step kernels/offset tables (steps 0/1/2), border SAD scaling, sigma-zero copy-through, the interior fast path with fixed tap offsets, the mirrored slow path, channel distance folding (including the gray fusion) and the weighted-sum reciprocal output. The plane is `FPlane` (three channels plus ring bias) with `get`/`set`. The ring pipeline is modelled too: `Ring`/`ringInit`/`ringAdvance` (48-row ring with bias), `epfCopyActiveRow`, the halo copy map, pass lags and the interleaved pass schedule in `applyEpf`. Gated against C by `make jxl-vardct-diff` (10 `E2` pass vectors over steps 0/1/2 with zero/nonzero sigma and mirrored borders, plus 12 `E3` full `nj_apply_epf` vectors over 1..3 iterations including gray mode: all output bit patterns compared exactly; 0 mismatches). Remaining: lossy orchestration. |
| `Exr/JxlDequant.lean` | VarDCT dequantization kernel model mirroring `nj_dequant_varblock` in Lean `Float32`: signed int32 bit-pattern coefficients are decoded, passed through the quant bias (`|v| ≤ 1` multiply, else `v - numerator/v`), scaled by the selected dequant matrix (`matrix` or `matrix_tr` per `trNeedTranspose`), multiplied by the global scale factor `65536/(global_scale*hf_mul)*qm_scale`, and written back as binary32 bit patterns. Coefficient storage is kept as raw bit patterns (`Array Nat`) so NaN-payload inputs round-trip exactly. Gated against C by `make jxl-vardct-diff` (9 `E4` vectors over DCT8/DCT2/DCT16 with random coefficients, matrices, global scale, hf_mul and bias parameters: every output bit compared; 0 mismatches). |
| `Exr/JxlCfl.lean` | Chroma-from-luma kernel models mirroring `nj_cfl_lf` and `nj_cfl_hf` in Lean `Float32`: per-sample correlation factors from the base correlation plus signed int32 LF factors (or per-64-column HF factors from the `x_from_y`/`b_from_y` planes) over the colour factor, with the X and B channel accumulate (`skip_x` omits the X update). Gated against C by `make jxl-vardct-diff` (8 `E5` LF vectors and 8 `E6` HF vectors over an 8×8 three-channel plane with random factors and skip flags, plus 12 `E7` HF vectors over wide/tall groups — `gw` 65..200 with several 64-column correlation tiles per row, `gh` up to 130 with two tile rows, correlation-map stride above the tile count and padded plane stride — all output bits compared; 0 mismatches). |
| `Exr/JxlLossy.lean` | Lossy pipeline kernel models: `copyLfDequant` mirrors `nj_copy_lf_dequant` (binary64 scale `m_lf * 2^(9-extra) / (global_scale * quant_lf)` cast to binary32, then integer LF samples scaled in binary32 over the `w × h` channel with its own stride). `finishBlocks` composes `dequantVarblock`, `cflHf`, `fillVarblockLf` and `transformVarblock`/`transformVarblockLfOnly` over the block grid (with `writeBack_size` proved) and is gated against the real C static `finish_blocks` (lossy.c TU with stubs for unrelated decode symbols; deterministic inputs, FNV hash over all three coefficient planes plus samples: `FB` vector, 0 mismatches).
`readLf` mirrors the LF-group reader (`read_lf`: 2-bit extra precision, three modular channels in Y/X/B stream order through `decodePlain`, per-channel `copyLfDequant` into the strided LF plane and quantised-value storage), gated by an `RF` vector. `readLossyImageHeader` mirrors the lossy `read_image_header` (codestream signature, size header, metadata block with orientation/intrinsic/preview/animation profile checks, float/uint sample fields, extra channels and XYB checks, colour parsing, tone mapping and extensions, then custom opsin/quant overrides and upsampling-weight skips) and is gated on a real 8×8 VarDCT JXL file (`IH` vector: all parsed fields and the bit position compared). `readLossyFrameHeader` mirrors the lossy `read_frame_header` (all-default shortcut, regular/VarDCT frame checks, 64-bit flags, upsampling/profile checks, qm scales, pass count and per-pass shifts/downsampling, crop/replace/single-frame checks, frame name skip, filter parsing `readFiltersC` for gabor weights and EPF sharpness/channel scale/quant parameters, and extensions), gated on the same embedded file (`FH` vector: passes, shifts, qm scales, skip flag, gabor weights, EPF fields and bit position compared). `readColourC` starts the lossy header readers (`read_colour`: sRGB shortcut, ICC rejection, colour space/whitepoint/primaries in-profile checks, transfer-function and rendering-intent skips, custom-XY skipping), gated by `CO` vectors. `writeOutput` mirrors `write_output` (opsin cube roots, per-channel cube plus bias and scale, 3×3 opsin inverse, RGB or luminance output), gated by `WO` vectors; Lean `Float32.cbrt` matches C `cbrtf` on the gated data. `mergeHfMeta` mirrors `merge_hf_meta` (block info and inverse-sigma copy with `NJ_EPF_INV_SIGMA_NUM`, CFL factor copy), gated by an `MH` vector against C. `adaptiveLfSmoothing` mirrors `nj_adaptive_lf_smoothing`: binary64 `lf` scale cast to binary32, the three-row ring buffer with per-channel role swapping, the 3×3 weighted prediction, gap clamping and in-place blending over the interior. Gated against C by `make jxl-vardct-diff` (8 `K2` vectors with random samples, quantizer values, `m_lf` and extra precision, and 8 `S3` smoothing vectors over 5..8 sized planes with padded strides: every output bit compared; 0 mismatches). Remaining: `finish_blocks` and frame assembly. |
| `Exr/JxlDctFwd.lean` | Forward DCT and LF varblock fill models in Lean `Float32`: the forward (`inverse = 0`) `dct4`, 8-point and general `dct_1d` branches (with the `secHalfBig` table and the ascending suffix sum), the forward `dct_2d_rows` with all special shapes and the general row/column passes, `scaleFTbl`/`scaleF`, and `fillVarblockLf` mirroring `nj_fill_varblock_lf` (single-block DC shortcut, LF tile copy, forward 2D DCT over `bw × bh`, then per-frequency rescale). One in-place bug found by the gate: the `w == 2 && h == 1` shortcut must write into the block, not return a short array (fixed in both the forward and inverse models). Gated against C by `make jxl-vardct-diff` (6 `L3` vectors over DCT8/DCT16/DCT32/DCT8x16/DCT8x32/DCT4X8 with random LF planes, origins and padded strides: every touched coefficient bit compared; 0 mismatches). |
| `Exr/JxlGabor.lean` | Gaborish filter model mirroring `nj_apply_gabor` in Lean `Float32`: per-channel two-row ring buffer, in-place row filtering with the interior/left/right border formulas, mirrored-then-clamped neighbour indices and the normalising weight, over an arbitrary strided plane. Gated against C by `make jxl-vardct-diff` (6 `GA` vectors over 6..8 × 5..8 three-channel planes with padded strides and random weights: every output bit compared; 0 mismatches). |
| `Exr/JxlFrame.lean` | VarDCT frame assembly helpers: `ensureChannel` composes the per-mode dequant weight models (`mode0` DCT interpolation, `mode1`/`mode2` reciprocal layouts, `mode3`/`mode4`/`mode5` DCT layouts and raw mode 7) into the full `dq_into_channel` behaviour including the reciprocal and the `0 < x < 1e8` element validation, and `ensureMatrix` applies the `trNeedTranspose` selection. The `X` differential vectors now validate the matrix through `ensureChannel` (not just the layout functions) against C `nj_dequant_matrices_ensure` for modes 0/1/2/3/4/5. `decodeFrame` assembles the single-section `decode_frame` pipeline (headers, TOC at its real position, LF-global header with optional global MA tree, LF-group `readLf`+`hfMetaRead`+`mergeHfMeta`, dequant/pass headers, pass-group `writeHfCoeff`, CFL/smoothing, per-block `ensureChannel`, `finishBlocks`, Gabor, EPF and `writeOutput`) over coefficient planes kept as raw bit patterns. It is gated end-to-end on six embedded VarDCT files - 8×8 single-channel, 8×8 three-channel, 64×48 three-channel, 9×300 three-channel, 257×9 three-channel (two groups, five TOC sections) and 2100×40 single-channel (two LF groups), plus two progressive three-pass frames (`num_passes = 3`, libjxl `PROGRESSIVE_AC`: 16×16 three-channel and 40×24 single-channel, exercising the per-pass HF loop and `coeff_shift`), and seven more libjxl 0.11 files: grayscale sizes not a multiple of 8 (13×11, 37×29), 70×70 grayscale at distance 6, 23×17 colour with EPF strength 3, 48×40 colour without gaborish or EPF, a 130×20 three-pass colour frame with EPF, and a 129×20 colour frame (the last two code their coefficient-order permutations with LZ77, read through `readPermutationRT`) - by `PX` records that compare an FNV hash over every output pixel plus six samples, all bit-exactly against nanojpxl C. |
| `Exr/SpectralFourier.lean` | Spectral Fourier coefficient admission/resource guards: parameter validation, integer-nm wavelength ordering/range checks, the 512-band cubic-basis cap, and the loader output+scratch byte budget. Proved: `validate = "ok"` implies 2..512 bands and valid wavelengths, and the loader budget implies the basis scratch fits the limit. The numerical moments/basis transform is outside this model (`spectral-fourier-diff` gates the guard surface on 22 C vectors). |
| `Exr/ImageBudget.lean` | Flat-plane byte-size model and `budgetReject` guard (task.md S2). |
| `Tocio/CodegenSemantics.lean` | Statement AST for emitted AOT-C code with proved matrix emit/kernel equivalence. |
| `Tocio/MatrixModel.lean` / `Tocio/LutModel.lean` | Rational-algebra laws: matrix identity/associativity/inverse cancellation and LUT node exactness / interpolation bounds. |
| `Exr/HeaderValidate.lean` | Shared header-validation predicate used by reader and writer (fields enumerated by the differential vectors). |
| `Exr/DeflateEncoder.lean` | Executable scalar model of the in-tree DEFLATE encoder's 4-byte Fibonacci hash and common-prefix match length; `hash4_lt` bounds hashed chain entries by the selected table width. |
| `Exr/DeflateFastBounds.lean` | Arithmetic bounds for fast-loop writes and two refills, and an abstract bit-cursor model for refill and consumption. Semantic table/loop equivalence is in `Exr/DeflateFast.lean`; physical refill/consume bit-buffer arithmetic is in `Exr/DeflateFastBits.lean`. |
| `Exr/DeflateFastBits.lean` | Physical fast-loop bit-buffer model: `FastBuf` (`bits`, `cnt`, `pos`), little-endian `load64`, `bufRefill`/`bufConsume` matching `DFL_REFILL`/`DFL_CONSUME`, and stream-window invariant `BufInv` (`off + cnt = pos*8`, prefix window ≤64). Proved: `bufInv_refill` restores the full 64-bit stream window and updates byte position/count; `bufInv_consume` replaces the window by the shifted stream tail; low-bit/index reads and packed extra-bit extraction equal the exact `BitR`/stream values (`buf_low_bits_eq`, `buf_index_eq`, `buf_readBits_eq`, `buf_extra_eq`). Entry is derived from the exact decoder's `br_fill` and 3-bit block header: `BrFillInv`, `brFillInv_init`, `brFill_spec` (`57..64` valid bits) and `brFill_takeThree_bufInv` produce the fast-loop `BufInv` state. Pinned by 64 C bit-buffer transitions in `deflate-fast-diff`. |
| `Exr/DeflateFast.lean` | Semantic DEFLATE fast decode model: semantic main/subtable lookup from canonical lengths, packed entry token/extra-bit consumption (`fastPeek`), literal unrolling and match loop (`fastStep`, `fastRun`). Proved: a successful lookup equals exact `decodeSym` (`fastSymbol_decodeSym`, `fastPeek_valid_spec`), literal/match fast iterations equal 1–3 recursive exact `decodeSyms` layers (`fastPeek_literal_step`, `fastNonLiteral_spec`, `fastStep_spec`), a completed run or handoff cursor matches exact decoding (`fastRun_sound_done`, `fastRun_sound_handoff`), and a failed fast run forces exact `decodeSyms` to reject for every positive fuel (`fastStep_fail_decodeSyms_none`, `fastRun_sound_failed`). Assumes bounded prefix-free canonical lengths; the C `dfl_build`/effective table, large fast-path streams and corrupt fast-path rejections are differential-gated by `make deflate-fast-diff`. |
| `Exr/Deflate.lean` | Bit-level DEFLATE decoder: stored, fixed and dynamic-Huffman blocks, LZ77 overlap copy, canonical code construction and zlib framing/Adler validation. Encoder-side parsing is modelled separately in `Exr/DeflateEncoder.lean` and `Exr/DeflateLzParse.lean`. |
| `Exr/Jph.lean` | Wrapper-level HTJ2K model: marker scanner, SIZ geometry/tile count, COD/QCD profile checks and the marker-walk validator; entropy decoder out of scope. |
| `Exr/Version.lean` | magic `0x01312F76`; version field with the five legal flag combinations (tiled / long names / non-image / multipart); `ofBits`/`toBits` round trip and injectivity. |
| `Exr/Attribute.lean` | `PixelType`/`Compression`/`LineOrder` enums with round trips; `Channel` + `StrictlySorted`; cstring reader with bounds; `RawAttr.parse`/`parseAll` + `parse_bounds`/`parseAll_terminates`; typed decoders (box2i/box2f/compression/lineOrder/float/double/int/v2f/v3f/m33f/m44f/chromaticities/tiledesc/string/text/int32List/chlist) with size/range theorems; `Emittable` + `parse_wire` with its prefix/suffix-aware generalization `parse_emit_at`; `wireAll`/`wireAll_size`/`foldl_wireAll` and `parseAll_emit` (list-level round trip for arbitrary prefixes and suffixes); the prefix-aware `readCString_emit_at`. |
| `Exr/Tiles.lean` | level halving (`half`), `levelSize`, `numLevels`, mipmap level count, monotonicity/positivity; scan-line and tile chunk counts (`scanlineChunks`, `tilesIn`, `levelTiles`, `tiledChunks`) with cover + positivity theorems. |
| `Exr/File.lean` | `PartType`, `Header`, `validateChecks`/`validate` (required attrs, channel sampling/order, tiles, deep rules), `chunkCountConsistent`, `computedChunks_pos`; `OffsetTable` bounds/length; chunk header layout sizes for all four part kinds. |
| `Exr/Chunk.lean` | Bounded reads for all four chunk-header layouts, packed payload extents (`parse_bounds`), part IDs and coordinate/index correspondence; used by `exrcheck --chunks`. |
| `Exr/Parse.lean` | `parseFile`, `parsePartHeaders`, `parseTables`, `checkParts` (name rule for multipart, per-part validation, table length, `dataStart ≤ offset < fileSize`); `parseFile_bounds`. |
| `Exr/Emit.lean` | attribute/header/offset-table/magic+version emitters (the inverse of the parser's layout). |
| `Exr/TypedEmit.lean` | typed attribute *encoders* and round-trip theorems for the schema table (`box2i` … `tiledesc`): `u32Words`/`u64Words` emitters with indexed readers, `encBox2i`/`encBox2f`/`encCompression`/`encLineOrder`/`encFloatBits`/`encDoubleBits`/`encInt`/`encV2f`/`encV3f`/`encM44f`/`encM33f`/`encChromaticities`/`encTileDesc`, plus `encLevelMode`/`encRoundingMode`; `decode*_encode` for every entry consumed by `headerOfAttrs` (and the chromaticities/matrix entries), with `m33f`/`m44f` reversed-accumulation round trips and the `tiledesc` mode/rounding round trip. |
| `Exr/Size.lean` | byte-size equations for rows, blocks and parts: `rowBytes` (List-sum and BigOperators `Finset.range` forms) with no-overflow bounds, per-chunk scan-line line counts (`chunkLines_sum`: the chunks sum to exactly the image height), scan-line payload = `height × rowBytes`, PXR24 plane-major row totals, B44 block-stream totals (`blockStreamBytes`, matches `packBlock`'s emitted length), offset-table region size (8 bytes per chunk; `Parse.parseTables_end`), u32/u64 emitter truncation boundaries. |
| `Exr/Deep.lean` | deep payload model: cumulative-count table algebra (`cumCounts`/`diffCounts` are exact inverses, the last cumulative count is the chunk total, non-negative counts give valid tables), unpacked offset-table bytes (4 per pixel), and `DeepChunk.WellFormed` (table covers the chunk's pixels, totals match, `unpackedSampleSize = total × pixelSize`). |
| `Exr/Pxr24.lean` | `float24` (round-to-nearest top-3-bytes), byte-plane group codec (`planes`/`join`, `packGroups`/`unpackGroups`), plane-major row layout (`packPlanes`, `unpackPlanesToGroups`), and the plane transposition involution (`unpackPlanesToGroups_packPlanes`, `unpackRowPlanes_packPlanes`), and mixed/sampled channel-row stream composition (`unpackRows_packRows`). |
| `Exr/B44.lean` | wavy `t8`/`unt8`, shift quantization (`shiftRound`, `residuals`, `chooseShift`), `packBlock`, 14-byte decoder (`r6`, `unpack14`, `decode14Int`), flat decoder (`unpack3`), size accounting. |
| `ExrCheck.lean` | `exrcheck <file.exr>`: machine-readable structural verdict used by the differ. |
| `ExrGen.lean` | `exrgen <out> <seed> <kind>`: valid, loadable fixtures (scanline/tiled/mipmap/ripmap/deepscanline/multipart) + `native_decide` self-checks that they parse and validate. |
| `Exr/Deep.lean` | deep payload model: cumulative-count tables (`cumCounts`/`diffCounts` inverses, last cum = chunk total, non-negative counts give valid tables), unpacked offset-table bytes (4 per pixel), `DeepChunk.WellFormed`. |
| `Exr/Rle.lean` | RLE pipeline: even/odd interleave and delta predictor (both proven inverses), run-length expand/encode (greedy, bit-exact with the C `rle_encode`), raw fallback (`rleCompress` size cap) and full decode (`rleDecodeFull`), with round-trip theorems. |
| `Exr/PizCodebook.lean` | Checked canonical-code trie construction, duplicate/prefix rejection, insertion/path preservation, decoder path derivation from the actual table, and strict symbol-read progress. |
| `Exr/PizEntropy.lean` | Canonical symbol/RLE parser, exact output/alphabet bounds, arbitrary event-stream inversion, and the complete greedy entropy-bit writer/parser inverse under checked codebook construction. |
| `Exr/PizLayout.lean` | Sampled planar/canonical channel ordering, negative-origin sampling, allocation and per-lane wavelet access bounds; address permutation and both executable reorder inverses. |
| `Exr/PizBlock.lean` | Outer bitmap/Huffman framing, composed wavelet/LUT/reorder decoder, exact output size and intermediate access bounds. |
| `Exr/PizPacketEmit.lean` | Actual packet emitter/parser inverse, sliced tables, header fields, table padding/alignment and entropy bit budgets. The arbitrary-table lemma `parse_emit_nonempty` keeps a checked-codebook premise (prefix-freeness is not implied by its other hypotheses); every frequency-driven path derives it internally via `Exr.Piz.Canonical.frequency_build_exists`. |
| `Exr/PizFastTable.lean` | PIZ 14-bit fast Huffman table model: every symbol with code length ≤14 fills its prefix range; proved `fastLookup_sound` and `fastLookup_decode` — a successful fast lookup decodes the same symbol/length as the checked canonical tree. Long codes remain on the exact fallback. Pinned by `make piz-fast-diff` (5 full 16384-entry table vectors). |
| `Exr/PizPacket.lean` | Composed 20-byte Huffman header, length-table and entropy parser; actual byte alignment, bit budgets, output lengths/alphabet bounds; zero-output semantics and documented ignored fields. |
| `Exr/PizBits.lean` | Bounded MSB-first field reads, arbitrary-width field/value inverses, byte-packing inverse including terminal padding, and read/length bounds. |
| `Exr/PizTable.lean` | Huffman literal/short/long-zero-run table parser; token and greedy-emitter byte inverses with arbitrary suffixes; exact decoded length, length ≤58 and input-consumption bounds. |
| `Exr/PizLengthTable.lean` | Exact emitted depths and absent slots, positive active codes, accepted-table Kraft mass and precise heap support including the run marker. |
| `Exr/PizFrequencySource.lean` | Entropy source/marker validity, omitted zero-prefix restoration and sliced-table size derived from accepted frequency lengths. |
| `Exr/PizHistogram.lean` | Shared executable histogram, active-source preservation, maximum/minimum bounds and generated sliced-source validity. |
| `Exr/PizWireBounds.lean` | Greedy table/payload length bounds; C source-size limit implies signed payload bits and 32-bit packet bytes. |
| `Exr/PizGeneratedRoundtrip.lean` | Complete encoder factory and decoder inverse, deriving histogram/source/slicing/wire conditions and checked canonical acceptance. |
| `Exr/PizCanonicalMass.lean` | Exact dyadic mass invariant for the actual descending canonical recurrence. |
| `Exr/PizCanonicalWords.lean` | Actual canonical words are representable and prefix free; every accepted frequency table builds successfully. |
| `Exr/PizCodebookTotal.lean` | Checked trie construction succeeds for representable prefix-free entries. |
| `Exr/PizKraft.lean` | Exact integer Kraft mass for full frequency trees, including every tree accepted by the actual 58-bit length emitter. |
| `Exr/PizHeap.lean` | Frequency-ordered array heap (Batteries, reversed weight comparison); minimum extraction, invariant-preserving merges, size-decreasing termination, total frequency/symbol conservation, unique and bounded output symbols, depth/58-bit output bounds; frequency-derived lengths checked against C including ties and RLE-marker placement. |
| `Exr/PizDisjoint.lean` | Separation and disjoint points/addresses for generated row-major levels, including both odd edges. |
| `Exr/PizComposition.lean` | Disjoint channel/lane task construction, cross-layout traversal commutation and complete planar `waveletGo` inverse in both modes. |
| `Exr/PizReconstruct.lean` | Shared coefficient preparation and inverse of scatter/rank/all wavelet tasks/restore/gather, with bitmap coverage as a source precondition. |
| `Exr/PizBitmap.lean` | Actual byte-OR bitmap builder, fixed allocation and complete source-alphabet coverage, deriving numerical reconstruction's bitmap hypothesis. |
| `Exr/PizBitmapSpan.lean` | Canonical min/max bitmap extent, empty sentinel, omitted-zero bounds and exact zero-padding restoration. |
| `Exr/PizFrameEmit.lean` | Trimmed outer bitmap/Huffman framing emitter/parser inverse, including both LE header sizes and exact payload extent. |
| `Exr/PizRoundtrip.lean` | Full block emitter/parser composition and raw fallback, with checked canonical/source/table representability as explicit preconditions. |
| `Exr/PizDecodePacket.lean` | Actual Huffman packet parser composed with complete numerical reconstruction, under the checked table and source conditions. |
| `Exr/PizSmallRange.lean` | Low-pass lattice range preservation through all encoder prefixes and complete executable 14-bit/mode-selected traversal inverses, derived from source bounds. |
| `Exr/PizWaveletInverse.lean` | Disjoint array instruction commutation, same-order level inverses, complete executable 16-bit traversal inverse, local 14-bit level inverse and low-pass range bounds. |
| `Exr/PizWavelet.lean` | Executable array cell/edge inverses for 14/16-bit lifting, address injectivity/distinctness, reverse-instruction full-range composition, and preservation outside channel storage. |
| `Exr/PizTraversal.lean` | Complete multilevel cell/odd-edge traversal, power-of-two edge-test equivalence, per-point and lane-strided allocation bounds, intermediate-array size preservation and signed stride-product bounds under an explicit allocation limit; executable scalar array traversal checked against C. |
| `Exr/Piz.lean` | Range bitmap/alphabet and rank inverse with 16-bit bounds; signed 14-bit and modular 16-bit wavelet pairs and 2×2 cells; inverse composition for arbitrary distinct-position lifting schedules; descending canonical Huffman assignment, length-table zero-run serialization and payload symbol/RLE bits; prefix-tree symbol-stream inversion under explicit path hypotheses. |
| `Exr/Zip.lean` | ZIP predictor/interleave composition with inverse, validated reconstruction after external inflate, bad header/checksum rejection; container layer: ADLER32 checksum (pure fold, with the block-boundary deferred-mod equivalence), zlib header validation (CM/CINFO/FDICT/check digits), the big-endian trailer, block validation, 16-line ZIP geometry. |
| `Exr/ZstdExr.lean` | OpenEXR ZSTD chunk wrapper (compression 13): 24-byte header with proved parse/emit round trip, row-spec sampling, per-row 16/32-bit delta coding, byte-plane transpose, and segment framing. Proved: header round trip, delta inverses, byte-codec inverses, plane transpose inverses, and 16/32-bit segment framing. The compressed zstd block payloads remain opaque; frame-header parsing and raw/RLE block framing are formalized in `Exr/ZstdPayload.lean`. Row-level composition is proved (`decodeInner_encodeInner`: decode of encode recovers every well-formed flat source). Layouts also cover arbitrary `x/y` origins, x/y channel sampling, deep per-line sample totals and the deep count table (`make zstd-layout-diff`, 100 C vectors: arbitrary origins/sampling, per-pixel counts, cumulative tables and the count table). |
| `Exr/ZstdFse.lean` | Verified Zstandard FSE normalized-count decoder and decoding-table builder mirroring `nz_read_ncount`/`nz_fse_build_dtable`: LSB bit reader with 4-bit table log (`5..15`), repeated-zero 2-bit groups, threshold/remaining count decode (`nz_highbit` threshold changes, signed -1 low-prob counts), bounded count-symbol decode loop with exact byte-position advancement, and canonical FSE table spread (fast path without low-prob symbols and step-spread path with `-1` symbols at the table tail, `symbol/nbBits/newState` entries). Proved out-of-range position rejection (`readNCount_none_of_pos_gt`) and invalid table-log/max-symbol rejections (`fseBuildDTable_none_of_low_log`, `_high_log`, `_big_symbol`). Differential-gated against nanozstd's `nz_read_ncount`/`nz_fse_build_dtable` by `make zstd-fse-diff` (375 records: 110 randomized valid normalized-count bitstreams with table builds, 90 rejected bitstreams, structured and random normalized-count arrays covering fast/low-probability spread and reject paths; positions, symbols, table logs, normalized counts and every table entry match). FSE bitstate execution and sequence decoding remain opaque. |
| `Exr/ZstdHuff.lean` | Verified Zstandard Huffman tree descriptions, canonical decode-table builder and single-stream literal decoder mirroring `nz_huf_read_tree`/`nz_huf_build`/`nz_huf_run`: direct nibble-packed 4-bit weights (`128..255` first byte, `1..128` symbols, exact consumed bytes), FSE-compressed weight descriptions (`<128` first byte) using `ZstdFse` count/table decoding plus the paired reverse FSE bitstream state loop (`rbitsStart`, `rbitsPeek`, `rbitsRead`, `weightLoop`, `decodeHufWeights`; overflow/state bounds, admissible weight count), canonical packets of `symbol + 256*codeLength` in table-index order, and reverse-bitstream table lookup (`decodeHufStream`: peek `maxBits`, reject zero code length, skip code length with underflow failure, return symbols in order + remaining bits). Proved empty/truncated rejections and zero-count stream behavior (`parseHufTreeDirect_empty`, `_none_of_fse`, `_none_of_truncated`, `parseHufTree_empty`, `parseHufTree_none_of_truncated_fse`, `decodeHufStream_none_of_empty`, `decodeHufStream_zero_count`). Tree descriptions/table builds are gated against `nz_huf_read_tree`/`nz_huf_build` by `make zstd-huff-diff` (245 records); single-stream decoding is gated against `nz_huf_run` by `make zstd-huf-stream-diff` (260 records: direct/FSE trees, 1..24-byte streams, counts 0..8, success/overflow/invalid-marker cases; symbols and remaining bit count exact). |
| `Exr/ZstdPayload.lean` | Verified Zstandard payload-internal framing: frame header parser mirroring `nz_parse_frame_header` (magic, reserved-bit rejection, FCS/DID/checksum/single-segment flags, window descriptor formula, 1/2/4-byte dictionary IDs, 1/2/4/8-byte content sizes with the 2-byte `+256` rule, header size ≤ 18), canonical simple header emitter with parse round trip (`parseFrameHeader_emitSimpleFrameHeader`, `_append`), 3-byte block header parse/emit round trip with reserved type-3 rejection (`parseBlockHeader_emitBlockHeader`), and a total block decoder (`decodeRawRleFrame`) enforcing block-max, last-block, trailing-byte, truncation, content-size and RLE-byte rules. Compressed type-2 blocks are decoded for raw/RLE literals, compressed-Huffman literal sections with embedded direct/FSE tree in single-stream (`singleStream`) or four-stream framing (`decodeHufStreamExact`, `decodeFourHufStreams`: 6-byte stream sizes, `seg=ceil(regen/4)`, `rest=regen-3*seg ≤ seg`, per-stream exact consumption), and zero sequences (`parseLiteralsHeader`, `zeroSeqTail`, `decodeCompressedZeroSeq`; sequences `00` or `80 00`, absent byte rejected). Proved raw-literal block round trip `decodeCompressedZeroSeq_rawLit` and single-frame raw/RLE round trips (`decodeRawRleFrame_emitSingleRaw`, `decodeRawRleFrame_emitSingleRle`). Treeless literal blocks (type 3) and nonzero sequences are handled by the full decoder in `Exr/ZstdSeq.lean`; the XXH64 checksum value remains opaque in both decoders (checksum frames reserve/check the final 4 bytes; `decodeSeqFrame` rejects them). Header parsing is bit-exactly differential-gated against libzstd `ZSTD_getFrameHeader` and payload decoding against `ZSTD_decompress` by `make zstd-payload-diff` (271 records); integrated Huffman single/four-stream literal frames are gated against nanozstd decode by `make zstd-huf-frame-diff` (18 records: 6 single-stream, 7 four-stream, 5 malformed rejects). |
| `Exr/ZstdSeq.lean` | Verified full Zstandard compressed-block/frame decoder with nonzero sequences mirroring `nz_build_seq_table`/`nz_resolve_offset`/`nz_decode_block`/`nz_decompress_frame`: predefined/RLE/FSE-normalized/repeat sequence tables with per-table max symbol/log caps, LL/ML/OF base+extra tables, reverse sequence bitstream states and per-sequence extra bits/next states, repeat-offset resolution, literal consumption and overlap-safe match copy with block/window/history bounds, raw/RLE/Huffman single+four-stream/treeless literal sections, cross-block tables/Huffman tree/rep state, and full frame block loop (raw/RLE/compressed blocks, block-max/last/trailing/content-size checks). Checksum-flagged frames are rejected because XXH64 is not modelled; dictionary-ID frames are rejected as unsupported. Proved `resolveOffset` repeat/ge-two lemmas and rejection lemmas (`decodeSeqFrame_none_of_checksum`, `_none_of_dictId`, `_none_of_header_gt`); differential-gated against nanozstd full-frame decode by `make zstd-seq-diff` (21 records: 13 single-block frames up to 12000 bytes exercising modes 0/1/2 and single/four-stream/raw/RLE literals, 2 four-stream Huffman+sequence frames, 1 large 17000-byte two-block frame, 1 treeless type-3 two-block frame, 1 two-block RLE-table/repeat-mode frame, and 3 malformed rejects). |
| `CodecGen.lean` | `codecgen <out.bin> <seed>`: PXR24 (uint/half/float, mixed sampled blocks), B44/B44A, RLE, ZIP, ADLER32 and PIZ kernel/Huffman vectors for `test/v3/codec_diff.c`. |
| `Texcomp/*` | `Container` (DDS/KTX/ASTC-file headers + payloads + writer verdicts), BC1/BC3/BC4/BC5 decoders and BC1/BC4/BC5 encoders, BC6H block decoders and every BC6H block encoder (unsigned 0–13, signed 0–8/12/13), BC7 pack path/mode 6/seeds/full default-option encoder/decoder-driven RDO pass, ETC2 individual/T-mode/EAC, the ASTC LDR top-level block encoder (`AstcLdr`), ASTC LDR + HDR endpoint packers, colour quantizer, weight decimation, weight infill, the encoder block-mode filter, the partition cache, the block-mode candidate ranking, the endpoint/colour-quant plumbing and the projection/least-squares/SSE fit kernels, the partition search, the partition-RGB and dual-RGBA encoders, and the ISE bit packer. Every model has a C-vs-Lean differential gate (`make texcomp-*-diff`). |
| `Texcomp/Bc6hEncodeProps.lean` | BC6H wire-writer cursor/range laws, exact 51-bit two-region tail budget for valid anchors, one-region byte layout, signed-field range/two's-complement identities, candidate-error monotonicity, 4x4 gather length, and image-output length under a per-block 16-byte contract. |
| `Texcomp/Bc6hBlockProps.lean` | Sixteen-byte/byte-range contract for every one of the 25 unsigned and signed BC6H mode candidates, preservation of the invariant through guarded candidate selection, unconditional 16-byte per-block output, and unconditional image-output length. |
| `Texcomp/Bc6hBitBudget.lean`, `Texcomp/Bc6hBitBudgetWords.lean`, `Texcomp/Bc6hModeWordBounds.lean` | Generic 128-bit field-fold budget (arbitrary start state, cursor advance, constant-tail width sum, two-region tail composition), partition-anchor bounds, and 128-bit word bounds for all 25 BC6H mode writers, including a parameterised helper for unsigned mode 0's fold-based best selector. |
| `Texcomp/Bc7EncodeProps.lean` | BC7 bit-writer bounds, 16-byte candidate packing, byte range, finite weight-table reversal symmetry, endpoint/p-bit/weight-swapped channel reconstruction, reconstructed-colour length and byte bounds, and palette shape/count/channel-bound contracts. |
| `Texcomp/Bc7SwapProps.lean` | Explicit per-subset endpoint/selector/p-bit swap mirroring `bc7PackCandidate`, colour/alpha normalisation stages with per-step packer agreement, weight-bound lemma, full four-channel reconstruction equivalence for both alpha paths, direct bc7FillPalette entry equivalence for non-separated-alpha and separate-alpha (mode 5) paths, semantic double-swap idempotence, strict field-level double-swap idempotence for both non-separated-alpha and separated-alpha candidates, and whole-per-subset palette reversal. |
| `Texcomp/AstcHdrVoidProps.lean`, `Texcomp/AstcHdrEncProps.lean`, `Texcomp/AstcHdrLsqProps.lean` | ASTC HDR void-extent length/mode fields, little-endian channel reconstruction and constant-RGBA decode; 6-bit range law for the HDR projection weight; length and 16-bit endpoint-range preservation for all three HDR LSQ kernels. |
| `Texcomp/FloatOutputProps.lean` | Exact output lengths for BC6H half/float, BC7 float and ASTC HDR float image decompression, including zero dimensions and rejection paths. |
| `Tocio/*` | OCIO scaffolding: `Op` (op kinds + FixedFunction styles), Matrix/Range/Exponent/Log/CDL/LUT/YAML/Config/Resolve/Lower/Processor. `YamlTotal.lean`: fuel-bounded total YAML parser with the general inductive height-bound theorem (`parseTotal_height_bound` / `parseYamlTotalV_height_bound`: any accepted document has height ≤ the fuel budget), the remaining-fuel invariant (`parseTotal_used_le` / `parseYamlTotalV_used_le`), plus concrete depth-cap theorems (127 parses, 128 fails; boundary documented, see below). `FloatSemantics.lean`: identity/sign/round-trip laws for the exponent kernels, CDL round-trip within the C's 2e-3 tolerance on the non-negative grid, and Range clamp boundary semantics. `YamlEngine.lean`: C-faithful block+flow+tag parser model (`yamlParse` / `dumpTree`) pinned byte-for-byte against `toc_yaml_parse` by `make tocio-yaml-diff` (85 documents, `<tag>` prefixes included). `ConfigQuery.lean`: the `toc_config.c` query layer over the parsed tree (name/alias matching, role resolution, display-section membership, transform-attribute priority, view-looks tokenization) pinned by `make tocio-config-diff` (16 configs, query transcripts byte-identical). `ProcessorModel.lean` (+ `ProcessorParams.lean`): the `toc_processor.c` pipeline build (transform walk order, inversions, colorspace references, fixed-function styles, reference-domain bridging, looks, view transforms) and its numeric lowering (matrix inversion, Range scale/offset and inverse, MonCurve, Log/LogCamera, CDL inverse decomposition, fixed-function params), pinned by `make tocio-proc-diff` (460 queries, 1580 op parameter recipes bit-exact, including FileTransform via an embedded reader for `.spi1d`/`.spi3d`/`.clf`/`.cube`/`.csp` and content sniffing, and `Builtins.lean`: the `toc_builtin_expand` model for all 98 OCIO styles — ACES AP matrices and log curves, derived colorimetry, display/camera builtins, generic conversions, the 16 ACES 1.x and 31 ACES 2.0 chains; theorems in `BuiltinProofs.lean`). `CodegenC.lean` (+ `CodegenSnippets.lean`): the AOT-C emitter (scalar path) down to the hex-float literal writer, pinned by `make tocio-codegen-diff` (13 op lists, sources byte-identical). `CodegenGLSL.lean` / `CodegenMetal.lean`: the GPU emitters (all GLSL targets, MSL, decimal-float writer, LUT texture descriptors), pinned by `make tocio-glsl-diff` (16 shaders byte-identical). |

| `Tocio/CubeFile.lean` | Total, fuel-bounded Iridas `.cube` parser (1D/3D size, DOMAIN_MIN/MAX, INPUT_RANGE, RGB triples) reusing the SPI float/int readers and the `toc_values_fit` allocation guard; routed into `ProcessorModel` alongside CSP payloads. |
| `Tir/Geometry.lean` | tir filter/edge/registration enums and `axis_geom_init` / `axis_center` geometry, with the grid-vertex precondition and scale-floor lemmas. |
| `Tir/Edge.lean` | `edge_map` (clamp/reflect/wrap, including C period identities), floor division, `window_fold` fast-run bounds, mapped min/max scans and anti-ringing footprint bounds. |
| `Tir/Kernels.lean` | Bit-exact Float32 models of the scalar horizontal/vertical kernels, anti-ring/clamp/normal/premult/range-compress kernels and all pixel-type converters; rational idealisations prove weight normalisation, clamp/anti-ring bounds. Range compression/expansion and normalisation now use the closed `ExrMath` definitions (no `Float32.log`/`exp`/`sqrt` externs). Checked by `make tir-kernel-diff`. |
| `Math/F32.lean`, `Math/F32ULP.lean` | First-party, libm-free scalar math: frozen `exr_util_*` fast tier (bit-compatible), accurate `log2f`/`exp2f`/`logf`/`powf` with binary64 intermediates and one binary32 rounding, `expf` with binary64 range reduction, integer-exact `sqrtfExact`, dyadic-exactness theorems and `Tocio.FloatBridge` transfer. `F32ULP` adds the bit-distance metric, exactness on all 254 normal powers and the direct `powf(x,1)=x` branch. Checked by `make math-diff`; practical-domain correctness by `make math-test`/`math-accurate-ulp`/`math-pow-one-ulp`. |
| `Tir/Table.lean` | Window truncation length bounds, zero-tap trim/normalisation laws (`ℚ` sum = 1, zero-sum fallback) and the `tir__axis_measure` scan with the proved measure/fill agreement theorem (`measureScan_spec`): a successful measure records exactly the classification the fill pass consumes. |

`Math/F64Narrow.lean` defines binary64-to-binary32 rounding using Lean's
unpacked IEEE model. Kernel-checked examples cover ties to even, signed zero,
subnormals and overflow. The `NarrowBridge` correspondence to the opaque
runtime conversion is provided for non-NaN values by the single approved
axiom `ExrMath.narrowBridgeAxiom` (Lean 4.35's `Float.toFloat32` is opaque). The
`f64-narrow-diff` gate compares 110012 finite or infinite C conversions,
including 60000 midpoint-neighbour cases, under the default rounding mode.
NaN payloads are outside this comparison. Binary64 arithmetic is a kernel
equation (`F64ArithmeticBridge_proved` by `rfl`), and `NarrowBridge` is now available via the single approved axiom
`ExrMath.narrowBridgeAxiom`; under it, `expPoly64_narrow_transfer`
connects the implemented Horner sequence to the corresponding IEEE model and
narrowing. Likewise `Tocio.FloatBridge_proved` discharges all seven
`Float32` primitive laws (`+`, `-`, `*`, `/`, unary `-`, `<`, `≤`) by `rfl`,
so `Tocio.FloatBridge` is a theorem rather than an assumption.
`make f64-exp-poly-diff` compares 10001 polynomial evaluations and their
binary32 conversions against the C kernel.

The accurate exponential kernel's degree-16 polynomial has an exact-real
approximation bound in `Math/F32ULPAnalytic.lean`. On the ideal reduced
interval `|x| ≤ log(2)/2`, its error against `Real.exp` is below 1e-22.
`hornerPerturbed_bound` bounds accumulated per-stage errors by twice their
assumed uniform bound, and `expHorner_with_stage_errors` combines that result
with the approximation bound. `expPoly_idealBinary64_error` also combines the
remainder with the concrete rounded-real Horner bound, including coefficient
rounding. `expPoly_idealBinary64_error_const` bounds this error by 1e-14 on the
ideal reduced interval, and `expPoly_idealBinary64_scaled_error` bounds the
relative error by 2e-14 after exact positive rescaling. The corresponding
`expPoly_nearest_*` theorems apply to any rounding function satisfying the
stated relative-error law, regardless of its tie rule. This law excludes
unhandled underflow, and the model still needs a bridge to the binary64 implementation; implemented range
reduction, rounded scaling and the final binary32 conversion also remain
outside the error theorem.

## Accepted proof boundaries

The C-faithful `YamlEngine.yamlParse` uses an input-size work-fuel
over-approximation; no exact total-call metric is attached to it. The separate
`YamlTotal` workers return remaining fuel, now proved by `parseTotal_used_le`
to stay within the supplied fuel; their depth/height boundary plus all 48
parser vectors are proved/gated by `tocio-yaml-diff`. A literal total-calls ≤
branch-local-fuel theorem would not match the current sibling-fuel semantics.
CDL emitted-statement equivalence is proved (`eval_compile_cdl`).

The CLF `InverseLUT1D` path in `Tocio/InverseLut1d.lean` models the C bake
after input-depth scaling. It flattens reversals, trims endpoint plateaus,
and samples the shared RGB domain. `curve_indices` proves both interpolation
indices are in bounds for every prepared curve. `resample_length` proves the
table contains three values per row. `make tocio-clf-diff` compares domain,
table and pixel bits, including the 65536-row extended-range case, and checks
the NONINVERTIBLE result for a degenerate domain. These are structural proofs
and numerical comparisons. A plateau need not have a unique inverse.

`Tocio/InverseLut3d.lean` models the CLF `InverseLUT3D` bake over the unit
input cube. It samples the forward table's per-channel output box in
red-fastest order. A new row starts from the previous blue plane when
available, otherwise the previous green row. Each solve keeps the best
evaluated point if the Jacobian is singular or the iteration limit is reached.
`solve_bound` bounds residual evaluations by the supplied fuel (12 in the bake).
`grid_bounds`, `seed_bounds`, `walk_size` and `table_length` establish grid
coordinate bounds, earlier seed indices and the 48³ × 3 output size.
These theorems do not establish convergence or uniqueness.

`make tocio-inverse3d-diff` compares all six baked grids, domains,
interpolation modes and applied pixels bit for bit with scalar C. The
integration suite includes this target. `make tocio-clf-diff` keeps the
malformed and degenerate cases in the shorter parser suite. Three 3D grids
also have OpenColorIO 2.5.2 reference pixels in
`sandbox/tocio/tests/golden/clf_inv_golden.h` (absolute tolerance 2e-3).

The CLF `FixedFunction` loader recognizes all 30 names. The 23 ordinary
styles lower to fixed-function ops evaluated by `Tocio/FixedFunc.lean`.
The seven ACES 2.0 styles use `Tocio/Aces2.lean` and share parameter
validation with YAML. `Aces2Params.layout` proves that successful lowering
preserves the stage and direction, enforces the stage's parameter count,
checks the peak against the integer range 1 to 10000 using Float32 operations,
and supplies eight chromaticity coordinates. The processor differential
also loads a two-stage CLF file to check op order and recipe conversion.

`make tocio-clf-diff` compares stage, direction and 38 initialization values
for ACES 2.0. It checks RGB_TO_JMh_20 pixels for Rec.709 and P3-D65, including
the 0°/360° seam. `Tocio/Aces2Tone.lean` models the reach table, tone scale
and chroma compression in both directions. The reach search uses at most
25 coarse probes and 13 halvings of a 50-unit interval. `padding` and
`nominal` establish the table layout. `lookup_bounds` and `lookup_pair`
prove bounded reads and identify both nominal neighbours, including the
359° to 0° transition. The index has an explicit integer cap independent
of Float32 truncation. `nonpositive_lightness` proves the two chroma
bypass rules. Numerical agreement with C is checked differentially.

`Tocio/Aces2Gamut.lean` models reach and limiting corners, rotation,
wrap entries and merged hues. `merge_fits` proves the twelve-entry buffer
bound. `hueIntervalStep_bounds`, `hueIntervalLoop_bounds` and
`hueIntervalLoop_start_bounds` prove that the explicit-fuel hue binary search
(`hueIntervalLoop`, `hueIntervalStep`) keeps all indices inside the 363-element
table and returns an index in `0..361` independently of Float32 comparison
outcomes; connecting the `Id.run` loop of `hueIntervalRaw` and the interpolation
bracket to that abstraction remains open. `make tocio-aces2-gamut-diff` compares both eight-corner arrays, the
merged hues and all hue, cusp and upper-hull gamma entries with C for nine
configurations covering AP0, AP1, Rec.709, P3 and Rec.2020 primaries. The Lean
reach search has a 64-step fuel limit. Those fixtures match C, while general
termination and correspondence remain open.

`reachSearch_terminates_of_invariant_rank` reduces termination to an invariant
and decreasing rank on reachable states, rather than arbitrary Float32 pairs.
`Tocio/Float32RoundBound.lean` develops the discrete (scaled by 2^149) binary32
rounding-error foundations toward `AddHalfUlpBound`: `rounded_le_add_one`,
`mantissa_le_rounded`, `mantissa_shift_right`, `shift_scale_bounds`,
`scaledNat_shift_exact`, `round_core_scaled_bound` (a one-ULP bound for the
two-stage round-to-nearest-even core), `binary32_second_shift_exact`,
`first_stage_bounds`, `roundWithAccuracy_scaled`, `round_scaled_bound`,
`decreaseExponent_scaled`, `add_scaled_exact`, `add_scaled_bound` (the one-ULP
bound for `UnpackedFloat.add` on nonnegative finite binary32 values),
`scaled_lt_of_exponent_lt`, `scaledUnpacked_lt_iff` (scaled-value order
preservation on canonical nonnegative unpacked values),
`scaledNat_div_two_exact`, `div_two_scaled_bound` (the one-ULP error bound for
division by 2 via `divCore`), `align_scaled`, `sub_scaled_bound`, `roundWithAccuracy_exact_of_shift_zero`,
`round_uniform_bound` (a uniform `2^137` error bound for rounding exact values
`≤ 2^160`), and the uniform corollaries `add_uniform_bound`,
`sub_uniform_bound` and `div_two_uniform_bound`.
`Tocio/Float32Pack.lean` proves canonical-bit round-trips (`unpack_pack_canon`,
`round_packable`, `roundWithAccuracy_packable`, `div_two_packable_bound`), and
`Tocio/AddHalfUlp.lean` completes the Float32 unpack/gap assembly to prove
`AddHalfUlpBound` outright (`addHalfUlpBound_proved`).

`BitsMonotone`, `AddHalfUlpBound`, `MidpointInterior`, `intervalRank` and
`reachSearch_terminates_of_float32` / `reachSearch_terminates_of_add_bound`
now supply a concrete binary32 bit-span rank and concrete `[0, 1000]` invariant,
proving termination in `intervalRank lower upper + 1` fuel steps with no
remaining Float32 hypotheses (`Tocio/Aces2ReachProof.lean`:
`AddHalfUlpBound_proved`, `MidpointInterior_proved`,
`reachSearch_terminates_of_float32_proved`).
Bit-pattern monotonicity (`BitsMonotone`) and sign-bit preservation are **proved**
from Lean 4's logical `Float32.toModel` in `Tocio/Float32ModelOrder.lean`
(no `BitsMonotone` hypothesis remains). `Tocio/Float32OrderKey.lean` likewise
proves all five Float32 comparator order laws for non-NaN values from the same
model via a monotone integer key on bit patterns; `mergeHues_pairwise_of_nonNaN`
instantiates `merge_sorted` with those proved laws, needing only that the merged
hue-table entries are non-NaN.
`make tocio-aces2-reach-sweep` exhaustively checks the six searches for every
permitted integer peak from 1 to 10000 against the production C helper and Lean;
all 60000 terminate within 23 iterations on the checked build. This finite
validation does not prove the Float32 invariant or the runtime bridge.

The gamut model also covers corner rejection, search ranges and output/gamut
pixel kernels. The CLF differential checks all seven directions against C.
The sorting proof assumes comparator laws; the search termination proof assumes
a decreasing rank. General termination, those comparator assumptions and
interpolation bounds remain open. See
`sandbox/tocio/tests/VALIDATION.md` for the OpenColorIO differences.

The CLF `ExposureContrast` node *is* modelled: `clfExposureContrast` builds the same
range and exponent ops as `toc_push_exposure_contrast` (the six style names, the
required `<ECParams>` values and the defaults), so the CLF differential covers it and
the C side is also checked against OpenColorIO 2.5.2 in
`tests/golden/clf_ec_golden.h`.

The CLF `GradingPrimary` node *is* modelled in `Tocio/Clf.lean`
(`clfGradingPrimary`, `GpState`, `clfGpRgbm`, `clfAttrNum`), and shares
`Tocio/ProcessorModel.lean`'s `lowerGradingPrimaryValues` with the YAML
`GradingPrimaryTransform`; `make tocio-clf-diff` compares the lowered op
recipes and pixels bit for bit, and `tests/golden/clf_gp_golden.h` checks C
against OpenColorIO 2.5.2. CLF `GradingRGBCurve` and `GradingHueCurve` are
modelled by `clfGradingCurve` / `clfCurveParams` in `Tocio/Clf.lean`, sharing
`Tocio/Grading.lean`'s `readPointsValues`, `lowerRgbValues` and
`lowerHueValues` with the YAML transforms; `make tocio-clf-diff` compares the
lowered ops (including `TOC_OP_CURVE` recipes) and pixels bit for bit, and
`tests/golden/clf_curves_golden.h` checks C against OpenColorIO 2.5.2. The
CLF `GradingTone` is modelled by `clfGradingTone` / `clfToneCtlAttrs` in
`Tocio/Clf.lean`, sharing `Cv.toneCtlValid`, `Cv.toneDefaults` and
`Cv.lowerToneValues` with the YAML transform; `tests/golden/clf_tone_golden.h`
checks C against OpenColorIO 2.5.2 and `make tocio-clf-diff` compares all
lowered ops and pixels bit for bit. CLF `<Reference path="..."/>` is modelled by `resolveClfRefs` /
`loadClfFiles` in `Tocio/Clf.lean` (splicing the referenced `<ProcessList>`
body with a recursion cap of 8 against the vector `cfile` map), checked by
`tests/golden/clf_ref_golden.h` and `make tocio-clf-diff` (577 lines,
including nested references). CLF half-domain LUT1D is modelled by
`halfMagnitudeFloor`, `halfBitsToF32`, `applyLut1dHalfPixel` and
`clfLut1dHalf` in `Tocio/Clf.lean` plus `ClfOp.lut1dHalf` /
`COp.lut1dHalf`, matching OpenColorIO's linear interpolation between
half-value brackets; `tests/golden/clf_halfdomain_golden.h` and
`make tocio-clf-diff` (580 lines, all 65536 entries) check it. CLF
`rawHalfs="true"` is modelled by `xbits` / `halfBitsToF32` in `Tocio/Clf.lean`
and `xuints` in C, with `tests/golden/clf_rawhalfs_golden.h` and two more
`make tocio-clf-diff` vectors (583 lines). CLF `hueAdjust="dw3"` is
modelled by `hueDw3Apply` in `Tocio/Clf.lean` (the OpenColorIO Order3
`hue_factor`/`new_chroma` rule), with `tests/golden/clf_hue_golden.h` from
PyOCIO and `make tocio-clf-diff` checking forward, halfDomain, inverse and
invalid-value vectors. `TOC_OP_LUT1D_HALF` and `hueAdjust` are supported by
the interpreter and by the AOT-C, GLSL and Metal codegens; the x64 JIT still
falls back to the interpreter for LUT1D ops.

YAML 1.1 special floats (`[+-]?.inf`/`.Inf`/`.INF`, `.nan`/`.NaN`/`.NAN`) are
accepted by `toc_yaml_special_float` and `Tocio.cfgFloatF32`
(`yamlSpecialF32`), with transform-level validation matching OpenColorIO
(`tests/golden/special_float_golden.h`, `make tocio-proc-diff`). Look
alternatives (`a | b`) try the next option only on a missing file, as in
OpenColorIO's `BuildLookOps` (`select_looks_option` / `Tocio.pChooseLooks`,
`tests/golden/look_alt_golden.h`). `named_transforms` (name and aliases) are
read and usable as `ColorSpaceTransform` endpoints, view transforms and view
colorspaces (`toc_cfg_find_named_transform` / `Tocio.findNamedTransform`,
`tests/golden/named_transform_golden.h`). NaN sign propagation through Float32
arithmetic is not reproduced bit-for-bit by Lean's canonicalizing NaN model, so
CLF/processor vectors avoid NaN-sign-dependent matrix inversions; this is a
toolchain boundary, not a C divergence from OpenColorIO.

The CLF `Gamma` node *is* modelled, together with its older spelling `Exponent`:
`clfGammaLike` is the one handler for both (`GammaParams` / `ExponentParams`
children, the `gamma` / `exponent` attribute name), `clfExponent` and `clfGamma`
are the two entry points, and the model reproduces the C loader's OpenColorIO
rules: the ten styles, the parameter bounds (basic gamma 0.01..100, monCurve
gamma 1..10 and offset 0..0.9), `gamma` required in a parameter element, no
`offset` on a basic style, `offset` required on a monCurve style, and a node
with no parameter element read as the identity form of the style. The result is
the exponent / exp-linear op the YAML transform also builds, so no new op kind
is needed. `tests/golden/clf_gamma_golden.h` checks the C side against
OpenColorIO 2.5.2.

## Legacy APIs

`exr_resize_float` (`src/exr_resize.c`) is kept for compatibility but is not
formally modelled; use `tir_resize` (`tools/resize`) for new code — it has the
full Lean model and differential gates. No duplicate resizer model is planned.

## Conformance matrix

| Spec / library rule | Model | Key lemmas | Checked by |
| --- | --- | --- | --- |
| magic + version flags (5 combos) | `Exr/Version.lean` | `ofBits_toBits`, `toBits_injective` | `lean-diff` (every corpus file) |
| HTJ2K wrapper markers and tile geometry | `Exr/Jph.lean` | `jphProfileValid_saw`, `jphTileCount_single` | `jph-diff` |
| DEFLATE stored/fixed/dynamic-Huffman decode | `Exr/Deflate.lean`, `Exr/DeflateDynamic.lean` | canonical alphabet order/nodup; bounded output specification and zlib framing checks | `deflate-diff` (including capacity and malformed-stream cases) |
| DEFLATE fast table lookup and fast loop | `Exr/DeflateFast.lean` | `fastSymbol_decodeSym`, `fastPeek_valid_spec`, `fastPeek_literal_step`, `fastNonLiteral_spec`, `fastStep_spec`, `fastRun_sound_done`, `fastRun_sound_handoff`, `fastStep_fail_decodeSyms_none`, `fastRun_sound_failed` | `deflate-fast-diff` (7 full 15-bit table profiles + 3 fast-path streams + 2 fast-path rejections) |
| DEFLATE physical bit-buffer and entry state | `Exr/DeflateFastBits.lean` | `bufInv_refill`, `bufInv_consume`, `buf_low_bits_eq`, `buf_index_eq`, `buf_readBits_eq`, `buf_extra_eq`, `brFill_spec`, `brFill_takeThree_bufInv` | `deflate-fast-diff` (64 C `DFL_REFILL`/`DFL_CONSUME` transitions + fast-entry streams) |
| DEFLATE encoder LZ77 model | `Exr/DeflateEncoder.lean` | `hash4_lt`, `matchLen_le`, `matchLen_prefix`; exact hash/match-length vectors and token-stream validity | `deflate-enc-diff` |
| Fourier transcendental core | `Exr/SpectralTranscend.lean` | `sinSmallR_abs_error`, `cosSmallR_abs_error`, `expPolyR_abs_error`; `codyWaiteReduce_error`; `codyWaite_sincosSmall_error`; `hornerFlC_input_error`; `sinSmallFl_error`, `cosSmallFl_error`; `codyWaiteReduceFl_total_error`; `codyWaite_sincosSmall_binary64_error` | `spectral-transcend-diff` (34 C bit-exact Horner/sincos64 vectors) |
| Fourier concrete binary64 rounding | `Exr/SpectralRound.lean`, `Exr/FloatModelRound.lean` | `roundBinary64_roundNearest`; `roundBinary64_exact_of_binade`; `roundBinary64_any_significand`; `roundBinary64_idem`; `roundBinary64_unpackedValue`; `extendedMantissa_shift_accuracy`; `extendedMantissa_shift_roundedMantissa_error`; `roundWithAccuracy_binary64_exact_no_shift`; `roundWithAccuracy_binary64_exact_eq_shifted`; `roundWithAccuracy_binary64_exact_value_error`; `unpacked_mul_finite_value_error`; `round_binary64_value_error`; `normalize_binary64_value_error`; `unpacked_add_finite_value_error`; `unpacked_sub_finite_value_error`; `ofMantissaAndAccuracy_shift_roundedMantissa_error_real`; `roundWithAccuracy_binary64_real_value_error`; `accuracyOfFraction_matches`; `unpacked_div_finite_value_error`; `unpack_model_add_nan_left`; `unpack_model_sub_inf_inf_opp`; `unpack_model_mul_inf_zero`; `unpack_model_div_zero_zero`; `packedValue_of_unpack_zero`; `packedValue_of_unpack_finite`; `roundBinary64_packedValue`; `unpack_pack_finite_roundtrip`; `unpack_finite_bounds`; `unpack_pack_of_unpack_model`; `packedValue_pack_unpack`; `unpack_model_add_zero_finite`; `unpack_model_sub_zero_finite`; `roundWithAccuracy_binary64_canonical`; `unpack_model_pack_roundWithAccuracy`; `unpack_model_pack_finite_overflow`; `divCore_canonical`; `mul_canonical`; `unpacked_mul_pack_roundtrip_or_overflow`; `unpacked_div_pack_roundtrip_or_overflow_of_canonical`; `packedOrOverflow_round`; `packedOrOverflow_normalize`; `packedOrOverflow_add`; `packedOrOverflow_sub`; `roundBinary64_eq_of_grid_close`; `roundBinary64_eq_of_grid_le_noTie`; `roundWithAccuracy_exact_eq_roundBinary64`; `unpacked_mul_pack_eq_roundBinary64`; `round_eq_roundBinary64`; `normalize_eq_roundBinary64`; `unpacked_add_pack_eq_roundBinary64`; `unpacked_sub_pack_eq_roundBinary64`; `unpacked_div_pack_eq_roundBinary64`; `divCore_binExp_quotient`; `divCore_two_pow52_of_binExp`; `unpacked_div_pack_eq_roundBinary64'` | `spectral-round-diff` (907 vectors: 33 literal bits + 14 packed unpacks + 60 mantissa rounds + 316 binary64 divisions + 484 packed special/finite ops) |
| reader error latch and part ownership | `Exr/ReaderState.lean` | `retry_latched`, `appendPart_capSafe`, `retry_preserves_ownership` | `reader-state-diff` |
| flat-plane byte budget guard | `Exr/ImageBudget.lean` | `budgetReject_mono` | `image-budget-diff` |
| 64-bit tile ceil-division | `Exr/TileGeom.lean` | `ceilDivPos_pos`, `ceilDivPos_covers` | `tile-geometry-diff` |
| spectral-EXR channel names and header layout | `Exr/Spectral.lean` | `parseName_emitName`, `emitName_value` | `spectral-diff` |
| shared reader/writer header validation | `Exr/HeaderValidate.lean` | `headerValid_numChannels_pos` and field predicates | `header-validate-diff` |
| tir ring occupancy and pull progress | `Tir/Streaming.lean` | `resident_length_le`, `push_preserves_occupancy`, `pull_no_deadlock`, `pull_progress` | `tir-streaming-diff` |
| tir measure/fill classification agreement | `Tir/Table.lean` | `measureScan_spec`, window trim/normalisation laws | `tir-diff` |
| tir scalar kernel invariants | `Tir/Kernels.lean` | `hDotQ_identity`, `antiring_within`, `clamp_nonneg`, `normal_degenerate_fallback` | `tir-kernel-diff` |
| accurate math dyadic exactness and ULP boundary | `Math/F32ULP.lean` | `log2f_pow2_exact`, `exp2f_int_exact`, `powf_pow2_one_exact`, `powf_one_eq` | `math-diff`, `math-accurate-ulp`, `math-pow-one-ulp` |
| texcomp encoder wire/output contracts | `Texcomp/Bc6hEncodeProps.lean`, `Texcomp/Bc6hBlockProps.lean`, `Bc7EncodeProps.lean`, `AstcHdrVoidProps.lean`, `AstcHdrEncProps.lean`, `AstcHdrLsqProps.lean`, `Bc6hBitBudget.lean`, `Bc6hBitBudgetWords.lean`, `Bc6hModeWordBounds.lean`, `Bc7SwapProps.lean`, `FloatOutputProps.lean` | `bc6hEncPut_lt`, `bc6hEncTail_pos`, `bc6hPackSignedN_lt`, `bc6hEncMode12Uf16_good`, `bc6hEncodeBlockUf16_length`, `bc6hFieldsFold_le128`, `bc6hAnchorBounds`, `bc6hEncMode10Uf16_word_lt`, `bc6hEncMode0Uf16_word_lt`, `bc6hEncMode12Uf16_word_lt`, `bc6hCompressImage_length_uncond`, `bc7PackCandidate_length`, `bc7Weights4_sym`, `bc7ReconLerp_swap`, `bc7ReconColor_swap_noalpha`, `bc7ReconColor_swap_sepalpha`, `bc7ReconColor_swap_twice`, `palette_entry_swap_lt4`, `palette_entry_swap_sepalpha_mode5`, `palette_reverse_lt4`, `bc7SwapSubset_twice_nonSep`, `bc7SwapSubset_twice_sep`, `packerStep_eq`, `bc7FillPalette_entry_length`, `astcDecodeBlockHdr_void`, `hdrProjW_bounds`, `hdrLsq_range`, `bc6hDecodeRgbaf_length` | `texcomp-bc6h-*-diff`, `texcomp-bc5-enc-img-diff`, `texcomp-bc7-pack-diff`, `texcomp-astc-{pack,hdr}-diff`, `texcomp-float-dec-diff` |
| tocio CSP/.cube allocation guards | `Tocio/LoaderBoundsCsp.lean` | `valuesFitC_sound`, `cube_valuesFit_sound`, `cube1d_count_bound`, `cube3d_count_bound` | `tocio-bounds-diff`, `tocio-csp-diff`, `tocio-lut-diff` |
| tocio YAML depth boundary, remaining fuel and exact call counter | `Tocio/YamlFuelExact.lean`, `Tocio/YamlTotalBounds.lean`, `Tocio/YamlCost.lean`, `Tocio/YamlCostBounds.lean` | `yamlEntryFuel_eq`, `parseYamlTotalV_deep128`, `parseYamlTotalV_deep130`, `parseTotal_used_le`, `yamlCost_corpus`, `parseYamlCostV_calls_le` | `tocio-yaml-diff` |
| tocio emitted-statement semantics | `Tocio/CodegenSemantics.lean` | `eval_compile_matrix`, `eval_compile_range`, `eval_compile_lut1d`, `eval_compile_exponent`, `eval_compile_explin`, `eval_compile_log`, `eval_compile_cdl`, `eval_compile_fixedfunc` | `tocio-codegen-semantics-diff` |
| tocio rational matrix/LUT laws | `Tocio/MatrixModel.lean`, `Tocio/LutModel.lean` | `matId_apply`, `matApply_mul`, `matMul_assoc`, `matApply_inv`, `lerpQ_bounds`, `lut1dQ_node` | `tocio-model-diff` |
| attribute wire format (name/type/size/value) | `Exr/Attribute.lean` | `parse_wire`, `parse_emit_at`, `parseAll_emit`, `parseAll_terminates`, `readCString_emit_at` | `lean-diff` |
| emitters produce the exact wire layout (attr/header bytes) | `Exr/Emit.lean` | `attrBytes_eq_wire`, `headerBytes_eq_wireAll` | — |
| typed attribute round trips (schema table `box2i … tiledesc`) | `Exr/TypedEmit.lean` | `decodeBox2i_encode`, `decodeBox2f_encode`, `decodeCompression_encode`, `decodeLineOrder_encode`, `decodeFloatBits_encode`, `decodeDoubleBits_encode`, `decodeInt_encode`, `decodeV2f_encode`, `decodeV3f_encode`, `decodeM33f_encode`, `decodeM44f_encode`, `decodeChromaticities_encode`, `decodeTileDesc_encode` | — |
| cstring name/type round trip (`readCString` of `s ++ NUL`) | `Exr/Attribute.lean` | `readCString_emit` | — |
| chlist (pixel type, pLinear, reserved, sampling, strict order) | `Exr/Attribute.lean` | `decodeChlist_bounds` | `lean-diff` (channel counts) |
| required attributes per part type | `Exr/File.lean` | `wellFormed_*` | `lean-diff` accept/reject |
| chunkCount == computed | `Exr/File.lean` | `wellFormed_chunkCount_consistent`, `computedChunks_pos` | `lean-diff` (chunk counts) |
| scan-line blocks = ceil(height / linesPerBlock) | `Exr/Tiles.lean` | `scanlineChunks_pos`, `scanlineChunks_covers` | `lean-diff` |
| tiled levels (ONE/MIP/RIP, ROUND_DOWN/UP) | `Exr/Tiles.lean` | `levelSize_antitone`, `tiledChunks_pos` | `lean-diff` (tiled fixtures) |
| offset table: one entry/chunk, `dataStart ≤ off < fileSize` | `Exr/Parse.lean` | `parseTables_bounds`, `parseFile_bounds` | `lean-diff` (issue-238 fixtures) |
| tile offset index inside `[0, chunkCount)` and injective (all modes) | `Exr/Tiles.lean` | `tileIndex_{oneLevel,mipmap,ripmap}_lt`, `tileIndex_{oneLevel,mipmap,ripmap}_injective` | `lean-diff` (tile counts) |
| multi-part shared attributes (OpenEXR-strict mode) | `Exr/File.lean`, `Exr/Parse.lean` | `sharesAttrs_spec`, `checkPartsOpenEXR_implies_checkParts` | `exrcheck --strict` on the generated multipart fixture |
| PXR24: 4/2/3 byte planes, delta rows, plane-major order | `Exr/Pxr24.lean` | `uint_roundtrip`, `half_roundtrip`, `float_roundtrip`, `float_decode_eq`, `packPlanes_length` | `codec-diff` (bit-exact) |
| PXR24 plane transposition is an involution (pack→unpack = identity) | `Exr/Pxr24.lean` | `unpackPlanesToGroups_flatMap`, `unpackPlanesToGroups_packPlanes`, `unpackRowPlanes_packPlanes` | `codec-diff` (bit-exact) |
| structural-prefix round trip under `FileWireOK` (also canonical `FileEmitOK`) | `Exr/Emit.lean` | `parseFile_emit_raw` / `parseFile_emit` (single- and multi-part) | `lean-diff`, raw attribute order/extension regressions |
| PXR24 `float24`: RN truncation, Inf→Inf, NaN stays NaN, finite≠Inf | `Exr/Pxr24.lean` | `float24_lt`, `float24_inf`, `float24_nan_nonzero`, `float24_finite_not_inf` | `codec-diff` |
| PXR24 decode/encode stability | `Exr/Pxr24.lean` | `float24_shift_stable`, `float24_stable` | `codec-diff` |
| B44 t-transform is a bijection on finite halves | `Exr/B44.lean` | `unt8_t8`, `t8_nan`, `t8_range` | `codec-diff` (all blocks) |
| B44 shift search terminates and never needs its 16 fallback | `Exr/B44.lean` | `chooseShift_le`, `chooseShift_le_12`, `chooseShift_fits` | `codec-diff` |
| B44 reconstruction error (bounded by 2^11+1) at shift 12 | `Exr/B44.lean` | `shiftRound_12_abs_error`, `dvals_12_within` | — |
| B44 14-byte blocks stay below the `s[2] >= 52` flat marker | `Exr/B44.lean` | `packBlock_third_lt_52`, `packBlock_flat_byte2` | `codec-diff` |
| B44A flat form iff every residual equals the bias | `Exr/B44.lean` | `packBlock_flat_iff` | `codec-diff` |
| B44 14-byte block decodes exactly to the quantized values | `Exr/B44.lean` | `decode14_telescopes`, `unpack14_packBlock`, `decodeBlock_packBlock` | `codec-diff` (pack + unpack) |
| B44A flat block → constant, 3 vs 14 byte accounting | `Exr/B44.lean` | `decode3_constant`, `packBlock_length`, `blockBytes_mem` | `codec-diff` (constant/NaN/Inf/±0 blocks) |
| uncompressed row bytes = Σ over channels (× width) | `Exr/Size.lean` | `rowBytes_eq_finset_sum`, `rowBytes_eq_width_mul_pixelSize`, `rowBytes_le`, `rowBytes_lt_2pow64` | — |
| scan-line payload = `height × rowBytes`; per-chunk lines sum to the image height | `Exr/Size.lean` | `chunkLines_sum`, `scanlinePayloadBytes_eq`, `scanlinePayloadBytes_lt_2pow64` | — |
| B44 block stream totals (3/14 B per block); `packBlock` emits exactly `blockBytes` | `Exr/Size.lean` | `packBlock_length_eq_blockBytes`, `blockStreamBytes_eq_finset_sum`, `blockStreamBytes_le`, `blockStreamBytes_ge` | `codec-diff` |
| PXR24 plane-major row = Σ over planes (BigOperators form) | `Exr/Size.lean` | `packPlanes_length_eq_finset_sum` | `codec-diff` |
| offset-table region = 8 B × total chunks (parser and emitter sides) | `Exr/Size.lean`, `Exr/Parse.lean` | `parseTables_length`, `parseOffsetTable_length`, `parseTables_end`, `tablesBytes_of_parseTables`, `offsetTableBytes_size` | `lean-diff` |
| u32/u64 emitters do not truncate below 2^32/2^64; `ofNat` truncates above | `Exr/Size.lean` | `u64Bytes_faithful`, `u32Bytes_faithful`, `u64Bytes_ofNat_mod`, `u32Bytes_ofNat_mod` | — |
| RLE byte-run codec (interleave + predictor + runs) | `Exr/Rle.lean` | `interleaveDecode_encode`, `interleaveEncode_decode`, `predictorDecode_encode`, `predictorEncode_decode`, `rleExpand_rleEncode`, `rleEncode_length_le`, `rleCompress_length_le`, `rleRoundTrip` | `codec-diff` (bit-exact both directions) |
| ZIP container: ADLER32 (per-step = deferred modulo), zlib header checks, big-endian trailer, wrapper validation | `Exr/Zip.lean` | `adler32Acc_mod`, `adler32Go_lt`, `adler32_empty`, `zlibHeaderValid_78_01`, `zlibHeaderValid_78_9c`, `adler32Trailer_length`, `validateZlibBlock_of_valid`, `zipLinesPerBlock`, `zipsLinesPerBlock` | `codec-diff` (bit-exact checksum) |
| deep cumulative-count tables are exact inverses; last cum = chunk total; non-negative counts give valid tables | `Exr/Deep.lean` | `diffCounts_cumCounts`, `cumCounts_diffCounts`, `cumCounts_last`, `cumCounts_modular_valid`, `DeepChunk.WellFormed`, `WellFormed.offsetTableSize`, `WellFormed.sampleSize` | `lean-diff` (deep fixtures) |

## Differential harnesses

**Structural** (`test/v3/lean_diff.py`, `make lean-diff`) runs `exrcheck` and the
tinyexr `test/v3/parse_harness` over: `test/unit/regression/*` (including the
Lean-generated fixtures), `~/work/openexr-images` and `build/lean-gen/*`, and
compares accept/reject, part type, tiled/deep flags, computed chunk count,
offset-table length, data window and channel count.

Result: **126 files, 0 disagreements** (including the deep-tile fixtures).

**tir** (`test/v3/tir_vectors.c`, `make tir-diff`) emits the per-output
fast/exception classification produced by the C `window_weights` +
`window_fold` primitives plus the resulting `fast_lo`/`fast_hi`/`n_exc`;
`TirCheck` replays `Tir.measureScan` on those bits and compares all three
fields. Result: **3240 vectors, 0 mismatches**. A second gate, `make tir-kernel-diff`,
checks **4096 bit-exact kernel/conversion vectors** (h-dot for 1–4 channels,
sequential weighted sums, min/max, anti-ring, clamp, normalised normals,
premult/unpremult, highlight compression and f16/u8/u16 conversions) with 0
mismatches. The filter coefficient values themselves are libm-computed in C
and remain gate-pinned (not re-derived in Lean).

**Codec** (`test/v3/codec_diff.c`, `make codec-diff`) reads TEXV vectors from
`codecgen`. Both the default backend (libdeflate in the normal build) and the
in-tree zlib backend run every seed. It checks:

* PXR24 decoder output and encoder intermediate planes, after inflating the
  opaque DEFLATE payload. Canonical raw fallback preserves original FLOAT bits;
  compressed output uses the model's float24 quantization. A mixed block spans
  three rows/channels with HALF/FLOAT/UINT, negative origins and x/y sampling.
* B44/B44A and RLE encoders and decoders byte-exactly, and ADLER32 values.
* ZIP intermediate predictor bytes and their Adler trailer; compressed decode,
  raw fallback, malformed header/checksum, truncation and wrong decoded size.
* PIZ small/full-range wavelet pairs and 2×2 cells against the actual private C
  kernels, bitmap bytes and LUT ranks, both canonical-code assignment routines,
  six-bit length-table serialization and Lean parsing including short/long zero runs, and
  symbol/RLE payload bits with a supplied balanced codebook. The C Huffman
  decoder also reconstructs these Lean-generated entropy streams. Complete
  frequency-derived Huffman headers/tables/payloads are compared byte-exactly
  with C encoding and parsed by both implementations, including truncated
  packets, wrong output budgets, invalid bit counts and deliberately ignored
  table-length/reserved fields.

There are **578 records per seed**: the original 358 records, 15 ZIP blocks,
9 compressible PXR24 rows, 77 PIZ lifting cells, 7 LUT inputs, 9 canonical-code
tables, 15 length tables, 11 entropy streams, one mixed PXR24 block, and 44 full multilevel PIZ traversal
cases (odd/nonsquare dimensions, one/two lanes, both branches, prefix/tail canaries),
and 12 frequency-derived Huffman tables (empty/zero, ties, sparse/trailing zero,
skewed and random frequencies, and the synthetic RLE symbol), plus 9 complete
Huffman packets and 11 malformed/lenient packet verdict comparisons.
Seeds are `12345 1 7 42 999 20240101 65535`; both backends give
**8092 record checks**, all bit-exact. Mutation controls corrupt every record
kind and require failure, including under ASan/UBSan. The PIZ implementation is
included under test-only public symbol names to reach its private kernels;
production APIs and dispatch remain unchanged.

### Bugs the harnesses found

| Harness | Finding | Resolution |
| --- | --- | --- |
| structural | `issue-238` fixtures have offset-table entries past EOF; the model accepted them | model gained the `dataStart ≤ off < fileSize` check (matches tinyexr) |
| structural | OpenEXR requires shared attributes (`displayWindow`, …) to agree across multipart parts; `exrgen` used different display windows | `exrgen` multipart now shares the display window (generator fix, not a C change) |
| composed PIZ Huffman parser | C accepted packets with fewer decoded samples than requested; fast decoding also confused loaded bits with consumed bits | **C fix** in `src/exr_piz.c`: exact output/consumed-bit budgets and bounded tail codes; unit tests cover fast and fallback paths. OpenEXR 3.1.11 fallback `hufDecode` independently checks final output size and truncated tail codes; its fast path still accepts two wrong-count probes (documented below). |
| ZIP integration (both backends) | the in-tree zlib wrapper accepted bad Adler trailers, unsupported preset dictionaries and CINFO above seven | **C fix** in `src/exr_deflate.c`: validate wrapper/checksum and clear output size on failure; stored-stream unit regressions cover both backends |
| codec (PXR24) | the C row layout is **plane-major**, not per-sample groups | model transposed (`packPlanes`/`unpackPlanesToGroups`); group algebra kept proven |
| codec (PXR24) | HALF/FLOAT reconstruction must truncate to `8*bytes` bits | `unpackGroupsAux` masks with `maskOf` |
| codec (B44) | residuals are **signed** during the shift search (`Nat` truncation accepts too-small shifts) | `residuals : List Int` + `0 ≤ r ≤ 0x3f` |
| codec (B44) | the decoder's middle columns chain from `v4`/`v8`, not `s0` | corrected `decode14Int`/`unpack14` (telescoping proof re-stated) |
| codec (B44A) | `unpack3` already sign-decodes; `decodeBlock` applied `unt8` twice | `unpack3` returns t-values |
| OpenEXR CLI cross-check | tinyexr v3 wrote **DECREASING_Y** scan-line chunks in increasing-y order, which OpenEXR rejects (`Invalid chunk index`) | **C fix** in `src/exr_writer.c` (`wr_scanline_block_index`, serial + parallel + deep paths); regression fixture `test/unit/regression/decreasing-y-scanline.exr` and a unit test that re-applies OpenEXRCore's rule |

The initial writer-order fix changed C behavior; the assurance follow-up also
fixes raw deep-tile count-table padding and the in-tree zlib wrapper checks, documented here. PXR24/B44 wire formats
are unchanged (their corrections and proofs are model-side).

The nine complete Huffman packet cases were also decoded byte-for-byte by the
installed OpenEXR 3.1.11 library (`ImfHuf.h`). Its fallback rejects a short-output
packet, but its fast decoder accepts the two 128-symbol packets requested as
127/129 outputs. These are malformed output-budget cases, not valid format
variants; the model and v3 now require exact output and declared bit consumption.
This independent probe is a local check, not an additional CI oracle.

## Documented boundaries (honest gaps)

* **DWAA / DWAB are not modelled** and stay `EXR_ERROR_UNSUPPORTED` in the C
  codec dispatch (per `AGENTS.md`). HTJ2K internals are untouched.
* **DEFLATE encoder parse is modelled, optimality is not.** The model covers
  stored, fixed and dynamic-Huffman decoding (`deflate-diff`), the 4-byte hash
  and common-prefix primitives (`deflate-enc-diff`), and the full greedy
  hash-chain token stream token-for-token (`deflate-enc-diff`). This reproduces
  C's choices; it does not claim they are an optimal LZ77 parse.
* **DEFLATE fast loop equivalence.** `Exr/DeflateFast.lean` proves semantic
  table lookup equals exact canonical decoding and every successful fast
  iteration (including the three-literal unroll, match/extra-bit bundle and
  handoff/EOB path) equals the exact `decodeSyms` layers, under the explicit
  `ValidCodeLengths` (bounded prefix-free canonical lengths) hypothesis; a
  failed fast step/run also forces exact `decodeSyms` rejection for every
  positive fuel. `make deflate-fast-diff` hashes every normalized entry for all
  32768 15-bit prefixes of seven C-built tables (including fixed,
  incomplete/sparse and long-code main+subtable chains), decodes three streams
  above the fast-loop input/output margins and rejects two malformed fast-path
  streams. `Exr/DeflateFastBits.lean` additionally proves the physical
  `DFL_REFILL`/`DFL_CONSUME` bit-buffer arithmetic preserves a 64-bit stream
  window and matches `BitR` reads/extra extraction, with 64 C transition
  vectors; the entry window is derived from `br_fill` plus the 3-bit block
  header (`brFill_takeThree_bufInv`), assuming the required input-byte
  availability. The loops' write margins remain in
  `Exr/DeflateFastBounds.lean`; arbitrary hostile table-builder acceptance
  remains differential/fuzz-covered.
* **RLE size-based dispatch.** tinyexr's reader treats a compressed payload
  whose length equals the uncompressed size as stored-verbatim (a memcpy
  fast path in `exr_decompress_block`); `rleDecodeFull` mirrors that exact
  behaviour. A foreign RLE stream whose encoded length coincides with the
  decoded size would decode as verbatim (OpenEXR always run-decodes); only
  the greedy `rleEncode` (bit-exact) is claimed codec-exact, and the C
  `rlen >= n` fallback means tinyexr itself never emits such a stream.
* **PXR24 plane-major row layout is proven.** The per-sample byte-plane algebra
  (`planes`/`join`, delta round trips, `float24`) and the plane-major
  transposition involution are both proven (`unpackPlanesToGroups_packPlanes`,
  `unpackRowPlanes_packPlanes`); the emitted row layout is additionally pinned
  byte-exactly against the C implementation by `codec-diff`.
* **PIZ is a staged formalization, not a complete file-codec inverse.** LUT
  rank reversal, both wavelet pairs/cells, full-range lifting-schedule algebra,
  and prefix-tree symbol-stream decoding are proven. `Exr/PizBits.lean` and
  `Exr/PizTable.lean` prove the MSB-first fields, byte packing/padding and the
  actual greedy length-table encoder/parser inverse, including 261-symbol run
  splitting, arbitrary suffixes, exact decoded length and ≤58 length bounds.
  `Exr/PizCodebook.lean` derives paths from checked insertion of the actual
  canonical table, rejecting duplicate/prefix collisions. `Exr/PizEntropy.lean`
  composes those paths with repeat expansion and proves the actual greedy
  entropy writer/parser inverse, exact output size and alphabet bounds.
  `Exr/PizPacket.lean` composes the Huffman header, table and entropy parser,
  with byte alignment and input/bit/output bounds. `Exr/PizPacketEmit.lean`
  proves the actual packet emitter/parser round trip, including sliced tables,
  the ignored advertised table-size field, byte padding and the entropy bit
  budget. Its hypotheses require representable lengths, active source symbols
  and successful checked canonical construction; the generated-table theorem
  below derives these premises from every accepted frequency profile.
  `CodecGen` uses this verified emitter for packet and whole-block vectors.
  `Exr/PizBlock.lean` now executes the outer bitmap framing and the complete
  Huffman → per-channel wavelet → reverse LUT → canonical reorder pipeline.
  `Exr/PizLayout.lean` proves sampled layout size and allocation/access bounds,
  including negative origins and mixed 16/32-bit channels. Its address sequence
  is proved to permute the entire allocation, and both actual array-scatter /
  canonical-gather inverse theorems (`canonical_planar`, `planar_canonical`)
  are proved for every geometry and buffer of the computed size. The UInt16
  array LUT rank/restore inverse also proves that narrowing ranks is safe;
  successful outer framing reconstructs exactly 8192 bitmap bytes.
  Whole-block vectors compare this composition against the C decoder, with
  the original canonical words checked independently, including a >16384-value
  alphabet that selects full-range lifting. `Exr/PizBitmap.lean` proves actual
  bitmap construction covers every source word. `Exr/PizBitmapSpan.lean` and
  `Exr/PizFrameEmit.lean` prove canonical min/max trimming, the empty sentinel,
  omitted-zero restoration and the complete outer framing inverse.
  `Exr/PizRoundtrip.lean` composes those results with Huffman parsing and every
  numerical stage, including the raw-fallback branch. The generated-table
  theorem below discharges its source, slicing and wire-size hypotheses from
  the actual histogram and C input-size bound, including canonical acceptance.
  The zero-sample differential exposed a model boundary error, now corrected:
  direct compressed PIZ decoding rejects a zero-word allocation; public dispatch
  accepts zero-byte raw fallback but rejects unequal empty or expanded input.
  `Block.decodeCompressed` and `Block.decode` model these distinct interfaces,
  and whole-block vectors compare both verdicts with C. No C change was needed.
  A kernel-proved `csimp` optimization skips canonical-word calculations for
  absent symbols without changing the logical table constructor. The frequency
  seed enumeration has a separate proved compilation optimization that replaces
  repeated list indexing with one indexed traversal.
  `Exr/PizHeap.lean` now proves minimum selection and heap-order preservation,
  strict size decrease and construction termination, frequency/leaf-count
  conservation, unique final leaves, bounded output indices and the 58-bit
  length cap. `Exr/PizKraft.lean` proves that every accepted full tree fills
  the 58-bit code space exactly (the integer Kraft sum). `Exr/PizLengthTable.lean`
  transfers that exact mass to the actual emitted length array and proves
  exact leaf-depth lookup, absent zero slots and positive active code lengths.
  Successfully prepared trees are proved non-singleton, retaining an active
  source symbol and its separate run marker. It uses the array binary
  heap whose sift-down strict/tie choices
  agree with C; its generated tables are checked against the actual C builder.
  `Exr/PizCanonicalMass.lean` relates that mass to the actual descending
  canonical recurrence. `Exr/PizCanonicalWords.lean` proves representability
  and prefix freedom, including symbol-index tie breaking;
  `Exr/PizCodebookTotal.lean` proves successful checked trie insertion. Thus
  every accepted frequency-generated table passes the actual constructor.
  `Exr/PizTraversal.lean` now supplies the actual
  multilevel cell/edge schedule, proves its power-of-two edge-test equivalence
  and allocation/stride bounds, and executes it against the private C traversal.
  Signed stride products require an explicit allocation bound (e.g. INT_MAX).
  `Exr/PizWavelet.lean` derives distinct addresses from geometry and proves
  inverses of the actual array cell/odd-edge updates, including local source
  bounds for 14-bit lifting. It proves full-range composition in reverse
  instruction order and proves that the complete executable `Traversal.run`
  preserves every entry outside its channel, in both directions and modes.
  `Exr/PizDisjoint.lean` proves generated levels have disjoint supports,
  including both odd edges. `Exr/PizWaveletInverse.lean` proves disjoint array
  instructions commute and derives the complete executable full-range inverse
  (`run16_inverse`) in the actual C decoder's order. `Exr/PizSmallRange.lean`
  proves the low-pass lattice invariant across every encoder prefix and derives
  the complete executable small-range inverse (`run14_inverse`) from initial
  sample bounds alone. `run_inverse` selects the appropriate theorem from the
  bitmap mode. `Exr/PizComposition.lean` proves cross-layout traversal
  commutation and disjointness of every generated channel/lane task, deriving
  the complete planar `waveletGo` inverse. `Exr/PizReconstruct.lean` composes
  scatter, bitmap-bounded ranks, all wavelet tasks, LUT restore and canonical
  gather to the source words; bitmap coverage is its explicit source condition.
  `Exr/PizDecodePacket.lean` connects that result to the actual Huffman packet
  emitter/parser. Bitmap coverage and framing are discharged by the actual
  bitmap builder and canonical trimmed-frame round trip. `PizHistogram.lean`
  derives source/marker activity and sliced zero-prefix conditions from the
  shared histogram/minimum/maximum computation; `PizWireBounds.lean` derives
  both wire budgets from C's source-size cap. `PizGeneratedRoundtrip.lean`
  composes those results for the frequency-generated table. Its `Block.encode`
  builds the histogram and table and chooses compressed or raw storage;
  `decode_encode` proves the complete round trip for successful encoding,
  valid geometry, matching source size and C's 33554431-word input cap.
  Canonical construction, source activity, bitmap coverage, traversal inverses
  and wire budgets are all derived internally. Frequency length generation
  may still return failure for profiles exceeding the supported 58-bit cap.
* **B44 perceptual tables (`p_linear` channels) are modelled and gated.** The
  t-transform, quantization, block packing and reconstruction are proven and
  bit-exact; `Exr/B44Interior.lean` reproduces the half conversions and the
  `exp`/`log` transforms with IEEE bit patterns, and `make b44-interior-diff`
  checks all 21901 interior entries byte-for-byte against the C table.
* **Extraction is a subprocess oracle, not a linked static library.** The Lean
  executables (`exrcheck`, `exrgen`, `codecgen`) drive the C harnesses. Linking a
  Lean runtime into the ASan test binaries was judged brittle; this is the
  documented M5 fallback.
* **`parse (emit f) = some f` is proven for raw structural prefixes**
  under `FileWireOK` (`Emit.parseFile_emit_raw`). Raw attributes may be reordered,
  extended with unknown fields, or contain accepted deep sentinels. Mixed flat/deep
  multipart headers are supported through their explicit type attributes. Each
  header must be nonempty, have representable attribute names/types/lengths, and
  decode to its retained typed fields (`HeaderWireOK`). Tables must match chunk
  counts, offsets must fit 64 bits, and `dataStart` must match the prefix size.
  Parser fuel is bounded by actual raw attribute counts and emitted byte size,
  without a fixed per-header attribute limit. These are structural obligations;
  the theorem does not assert semantic validation or payload/chunk validity.
  The original canonical theorem `Emit.parseFile_emit` under `FileEmitOK` remains
  available. Both compose raw attribute parsing, typed interpretation, version
  parsing, and offset-table inverses. Generated fixtures retain their concrete
  `generate_*_parses` / `generate_*_valid` checks.
* **Spec vs library leniency.** The model follows OpenEXR's library where the
  spec text is stricter: a missing `maxSamplesPerPixel` on deep parts is accepted
  (OpenEXR reads such files), and multipart shared-attribute equality is not
  enforced (tinyexr does not enforce it either). `exrgen` still emits files that
  OpenEXR accepts.

## Axiom profile

**First-party `sorry` / `admit` count: 0** (grep-verified over `lean/*.lean`
and `lean/Exr/*.lean`).

By site count (grep-verified):

| Tactic site | Count | Where | Axiom contributed |
| --- | --- | --- | --- |
| `bv_decide` | 52 | `Exr/Bytes.lean` (3, LE write/read round trips), `Exr/Pxr24.lean` (22, float24 mask/shift/NaN/Inf arithmetic, `join_planes`/`maskOf` bounds), `Exr/B44.lean` (24: t-code sign cases, modular reconstruction, all residual/base/shift fields, finite-domain bounds and integer-to-word subtraction), `Exr/Piz.lean` (3 sites: small/full-range lifting pairs and the small-range 2×2 cell) | one `*._native.bv_decide.ax_*` per site (LRAT certificate checked by the tactic) |
| `native_decide` | 10 | `ExrGen.lean` (6 `generate_*_parses`, 3 `generate_*_valid`, 1 `generate_multipart_valid_openexr`) | one `*._native.native_decide.ax_*` per site (native evaluation, not kernel reduction) |

`bv_decide` goals stay small (≤ 32-bit arithmetic), so the LRAT certificates
are small and the tactic discharges them directly; `unt8_t8` is a sign-case
analysis with `bv_decide` leaves rather than a 65536-way `native_decide`.
The `ExrGen` self-checks evaluate multi-KB generated fixtures through the
byte-level parser; kernel `decide` was measured infeasible on the smallest
fixture (`generate "tiled"`, 2012 bytes) — it exceeds 4m40s at
`maxHeartbeats 100000000` / `maxRecDepth 100000` locally — so the ten checks
keep `native_decide` and are pinned byte-exactly by the harness instead.

The authoritative transitive census is now `make lean-axiom-check`. It visits
all first-party library and generator theorems, including private declarations
and generated auxiliary theorems, and prints the number that use bit-vector
certificates and approved native checks. Every dependency outside the three
standard logical axioms, first-party `bv_decide` certificates and the ten
explicitly approved native fixture checks is rejected, including `sorryAx`.
Negative regression tests inject both an arbitrary axiom and a `sorry` theorem
and require the audit to fail. Native fixture checks are not library proofs.
The differential harnesses remain the independent executable validation.
There is also no remaining tile-index injectivity gap: ONE_LEVEL, MIPMAP and
RIPMAP indices are all proven injective (`tileIndex_*_injective`).

## Fixtures added

* `test/unit/regression/decreasing-y-scanline.exr` — DECREASING_Y writer regression.
* `test/unit/regression/leangen-{scanline,tiled,mipmap,ripmap,deepscanline,multipart}.exr`
  — `exrgen` output, replayed by `make fuzz-corpus` under ASan+UBSan+LSan and by
  `make lean-diff`.

## Assurance hardening follow-up

The checker now validates known raw attribute schemas and duplicate names before
acceptance. A malformed optional attribute cannot disappear into an absent typed
field. Structural comparisons include absolute windows, dimensions, compression,
tile descriptions and every channel's byte name, type, sampling and pLinear flag.
Oracle crashes, missing/inconsistent reports, empty codec suites, unknown vector
kinds and trailing vector bytes fail the gates. `--require-corpus PATH` requires a
nonempty corpus; CI pins openexr-images and runs the differential gate regressions.
Lean tools are incremental Make prerequisites, so stale binaries cannot silently
stand in for changed source. Generation loops stop on the first failure.

`Deep.cumCounts`/`diffCounts` retain explicitly modular algebra;
`modularValidTable` is not a wire validity predicate. `Deep.validTable` instead
compares signed wire cumulative counts in widened integer arithmetic.
`Deep.Checked` gives mathematical count algebra, checked signed-32-bit row bounds,
row-wise tile encoding and unbounded totals across rows; `DeepChunk.WellFormed`
now additionally proves that the per-row count table reconstructs the chunk's
total sample count, that each row's count is bounded by that total, and that
the emitted cumulative-count byte buffer has the model's offset-table length and decodes back byte-identically to the exact count table (`decodeCounts_emitBytes`, `WellFormed.offset_roundtrip`). `DeepChunk.WellFormed`
requires nonnegative counts, mathematical totals and per-row wire bounds.
Concrete kernel proofs cover signed wrap rejection, overflowing row rejection,
tile-row resets and totals above INT32_MAX. General wire serialization proofs and integration of other compressed deep payloads remain follow-up work.

`sampledCount`, `sampledChannelBytes`, `sampledRowBytes` and `sampledBlockBytes`
account for absolute sample coordinates and vertical subsampling. The previous
`rowBytes`/`blockPayloadBytes` equations describe full-resolution channels;
`sampledRowBytes_le` establishes their upper-bound relationship. Monotonicity
in the image width is proved for `sampledCount`, `sampledChannelBytes`,
`sampledRowBytes` and `sampledBlockBytes`. The chunk-layout inversion is now
proved: `sampledBlockBytes_chunks_sum` shows the per-chunk sampled payloads
sum to the total of all sampled rows, and `sampledBlockBytes_chunks_le` bounds
that payload by `height * rowBytes`.

`exrgen` now honors its seed, varying odd/non-square extents and partial edge tiles
for seeds other than 1. Historical seed-1 bytes remain stable. The regression gate
fully loads all seven structures for seeds 1, 7 and 42, including nonzero deep
scanline variants and deep tiles. Strict shared metadata checks now cover
optional timecode and chromaticities, including one-sided absence.

Run `make lean-axiom-check` for the current complete theorem census (including
private and generated auxiliary theorems). It permits the three standard logical
axioms, first-party bv_decide certificates and native_decide only for the ten
explicitly approved generator checks. The current automated census includes compiler-generated and private auxiliary
theorems, so its total is broader than a manual count of named public lemmas.

`exrcheck --chunks file.exr` additionally reads every chunk header and checks
packed payload bounds, multipart identifiers, scanline coordinates and tile
coordinate/level/index correspondence. `--strict --chunks` combines both modes.
`Chunk.parse_bounds` proves successful bounded parsing places the complete
declared payload inside the input. NONE and deep RLE count tables and sample byte totals are checked. Deep RLE expansion uses the declared output budget and handles the raw and nominal edge-tile fallbacks. Other compressed payloads are checked for packed byte bounds; general pixel decoding and physical line-order
conformance are separate validation tasks. Regression tests cover all generated seeded
structures and corrupted chunk coordinates, part IDs, sizes and truncations.

`Deep.Checked.decodeRows_encodeRows` proves the checked mathematical tile-row
pipeline round-trips for every list of rows satisfying the signed-32-bit row sum
bound. The sanitized gate checks all seven codec vector kinds are represented,
runs all seven seeds, and uses a known-good vector control before negative tests.
In ptrace environments run it with `ASAN_OPTIONS=detect_leaks=0`; normal CI runs
retain LeakSanitizer.

## Executable codec and payload composition

B44 now exposes the exact `decode14Word` grid and proves it telescopes with
fixed-width wraparound. `unpack14_eq_decode14Word` and `unpack14_telescopes`
connect byte extraction to that grid. `pack14Word_base`, `pack14Word_shift` and
`pack14Word_residual` prove all bit-field extraction invariants;
`pack14_eq_word_of_bounds` lifts the natural encoder fields into that model.
`packBlock_residual14` establishes every selected encoder residual survives its
actual 14-byte packing. `decodeBlockChecked_packBlock` proves the checked,
marker-based standalone decoder accepts every encoder-produced block; codecgen
now uses that checked decoder. `unpack14_packBlock`, `unpack3_packBlock` and `decodeBlock_packBlock` compose
both wire forms with the selected quantization reference. `quantized_error`
proves the decoded t-code error is at most 1024 for the actual selected shift;
`packBlock_shift_le_11` and `selected_product_le_tmax` establish the stronger
finite-half-domain shift bound and absence of base underflow. Codecgen derives
expected B44 samples directly from `quantized` followed by `unt8`.

`sampledCountFast_eq` proves constant-time sample counting equals the finite
reference enumeration, including negative origins. `sampledBlockBytesFast_eq`
connects the bounded-row executable version to the sampling model.
`exrcheck --chunks` now checks exact NONE flat payload sizes, as well as NONE deep
cumulative-count rows and sample-byte totals. Compressed payloads remain opaque.
Deep count-table validation uses widened comparisons and per-row resets, with
kernel regressions for row resets and signed wrap rejection.

The generator includes nonzero deep scanline variants and a `deeptiled` kind.
The committed `leangen-deeptiled-edge.exr` is seed 42, with partial edge tiles;
fixture update/check gates cover it explicitly. `make lean-openexr-test` builds
an independent OpenEXR C++ fixture oracle and fully decodes all seven kinds for
seeds 1, 7 and 42, including every mip/rip level. It also checks v3-written deep
edge tiles under NONE/RLE/ZIPS. Negative controls require rejection of nonzero
samples and incorrect deep counts. The oracle is intentionally limited to these
small, zero-valued fixtures; it is not a general pixel comparator.

### Deep edge count-table interoperability fix

Independent decoding found that compact raw count tables on edge deep tiles
were rejected by OpenEXR 3.1.11. Its legacy writer stores a nominal tile's full
count-table byte length on raw fallback, packing real pixel counts first and
leaving an unused tail. The v3 writer now emits a zero-filled tail on raw
fallback; all count-table read paths accept nominal-size padding as well as the
previous compact encoding. Sample-data sizes and codec kernels are unchanged.
Every nominal-size calculation uses checked C arithmetic. The behavior is
covered through whole-image load, both deep block APIs, C re-encoding, OpenEXR
full decoding and the sanitizer corpus. The model accepts both count-table
sizes and validates the actual pixel rows only.

This follows the legacy reader/writer behavior in the local OpenEXR `v3.1.11`
source (`ImfDeepTiledInputFile.cpp` / `ImfDeepTiledOutputFile.cpp`). Current
OpenEXRCore `decoding.c` explicitly documents and accepts that historical
full-tile padding. The model also now allows an unnamed single deep part, as
both OpenEXR and the v3 writer do; multipart names remain mandatory and nonempty.

B44's error bound is in the monotone t-code domain, rather than a bound on the
real-number magnitude of reconstructed half values. Non-finite input halves
collapse to t-code 0x8000 as in C/OpenEXR; perceptual p_linear tables retain the
separately documented C-side numerical validation boundary.

B44 reconstruction now composes fully for both forms:
`decodeBlock_packBlock` and `decodeBlockChecked_packBlock_quantized` establish
actual emitted bytes decode to the quantized reference; `quantized_error` gives
the selected t-code bound. The byte-field proof is separate from the bounded
shift-search facts, keeping the proof fast enough for the normal Lake build.

### Texcomp: encoder wire and output-size contracts

`Bc6hEncodeProps.lean` proves the shared BC6H writer advances by the field
width and preserves the accumulated-word bound. For a valid region-1 anchor
(`0 < anchor < 16`) the partition/selector tail consumes exactly 51 bits; the
one-region seed always packs to sixteen bytes below 256. Signed N-bit fields
are proved equal to the clamped value's Euclidean residue, with the usual
non-negative and two's-complement identities, and candidate selection is
proved never to increase reconstruction error. The 4x4 gather is always
sixteen texels, and a successful image compression has exactly the advertised
block-grid byte count once each selected block encoder supplies 16 bytes.
`Bc6hBlockProps.lean` discharges that last hypothesis unconditionally: every
one of the 25 mode candidates is proved to be `none` or a sixteen-byte,
byte-valued `some`, guarded candidate selection preserves the invariant, and
both per-block encoders and the image wrapper therefore always emit sixteen
bytes per block. `Bc6hBitBudget.lean` adds the next layer: a generic field-fold
argument that any writer chain of total width ≤ 128 stays inside the 128-bit
word, the anchor-index bound for the two-region tail, and a composition lemma
for a 77-bit prefix plus the 51-bit tail. `Bc6hBitBudgetWords.lean` applies
this to the one-region seed chain and all 25 mode writers. Mode 0's
fold-based `best` selector is exposed through a parameterised packing helper,
so `change` infers the folded endpoints rather than reproducing the prelude.

`Bc7EncodeProps.lean` proves the analogous bit-writer bound, unconditional
16-byte BC7 candidate packing, byte range, the 2/3/4-bit weight tables'
finite reversal symmetry, and the endpoint-swap interpolation identity
`bc7ReconLerp_swap`; `bc7LerpChannel_swap` packages the same fact as a reusable
per-channel kernel with endpoint and p-bit reversal. Decoded endpoints and all
reconstructed channels are 8-bit values, reconstructed colours always have four
channels, and the per-subset palette has the expected selector count and
8-bit reconstructed channels. `AstcHdrVoidProps.lean` proves the HDR void-extent
header, little-endian FP16 channel round trip and constant-RGBA decode.
`AstcHdrEncProps.lean` proves the HDR projection weight is a 6-bit value in
`[0,64]`, including its non-positive-distance zero branch.
`AstcHdrLsqProps.lean` proves that `hdrLsq`, `hdrLsq4` and `hdrLsqPart`
preserve both endpoint lengths and the 16-bit endpoint range across the
channel fold, including their degenerate (unchanged) branches.
`FloatOutputProps.lean` proves exact `3*w*h` / `4*w*h` output lengths for all
successful float-output image wrappers, including odd and zero dimensions.
The executable paths remain pinned by `texcomp-bc6h-kern-diff`,
`texcomp-bc6h-block-diff`, `texcomp-bc7-pack-diff`,
`texcomp-astc-pack-diff`, `texcomp-astc-hdr-diff` and
`texcomp-float-dec-diff`.

### Texcomp: C defect found by the colour-quantizer gate

`tc_astc_hdr_color_roundtrip` (exposed in `texcomp_internal.h` for the ASTC HDR
endpoint packers) dispatched any `level < 20` to
`tc_astc_color_roundtrip`, which indexes `tc_astc_color_pquant_to_uquant[level - 4]`.
Levels 0..3 therefore read below the table base — an out-of-bounds read
(a segfault under the differential harness). The block encoders never request
those levels (the budget search yields 4..20 or 0xFF, and 0xFF takes the
identity path), but the helper itself was not defensive. It now returns the
unquantized value for `level < 4`, matching the "no table means no
quantization" reading used by the Lean model
(`Texcomp.hdrColorRoundtrip`). The gate `make texcomp-astc-quant-diff`
checks all 21 levels x 256 values plus the clamp edges (5394 values).

### Texcomp: ASTC LDR top-level block encoder (`AstcLdr.lean`)

`astcEncodeLdrBlock` ports `tc_encode_astc_ldr_block` end to end: the
per-tier scan caps / shortlist limits, the batch-scored luma-axis scan
(into a bounded error-sorted shortlist), the full-axis sweep with
least-squares endpoint upgrades, the iterative reproject/refit refinement
(before the partition fallback decision, as in C), the partition/dual/const
arbitration, and the final CEM value assembly, CEM 8/12 ascending-sum swap
and ISE bit-packing. Gate: `make texcomp-astc-ldr-diff` (bit-exact on every
tier and CEM).

Porting it pinned down three reference behaviours of the shared
partition-RGB encoder (`AstcPartitionRgb.lean`) that only fire at
`quality <= 1` — invisible to the original quality-2-only partenc gate,
which now covers all three tiers:

- The medium/fast candidate scan inserts `batch_start + bj`, the member's
  positional index, into the best/shortlist slots. Candidates skipped by
  the colour-quant budget check inside a batch shift that index off the
  true candidate, so the C can attribute a scored error to the wrong
  candidate (and even carry a `99u - weight_bits` unsigned underflow into
  the recorded quantizer). The model reproduces this exactly.
- The 3/4-partition caches are built only when `ctx->quality > 1`; with an
  empty cache `tc_astc_find_best_partition` always fails, so
  `partition_count` 3/4 cannot encode at reduced effort tiers.
- The per-seed variance sum accumulates in `uint64`: a seed that leaves a
  partition empty adds `UINT64_MAX` and the sum wraps modulo 2^64.
  `astcFindBestPartition` now folds modulo 2^64 as well.

Two further C behaviours surfaced once the vectors covered non-opaque
blocks and image-level clamped gathers (both fixed in the model, gates
re-greened):

- The scan-time colour budget check uses the C's pre-loop
  `endpoint_value_count`: for non-opaque blocks `tc_encode_astc_partition_rgb_block`
  re-classifies the endpoint format to CEM 10/12 (6/8 values per
  partition) *before* the candidate scan, while the opaque path keeps the
  classified format (4/6 values). The model originally computed one
  scan-time count from the pre-classification format for both, so
  non-opaque 2-partition scans accepted a different candidate set.
  `astcPartScanLoop`'s budget now matches the C's classification order.
- The encode context caches only **4** candidate lists keyed by
  `endpoint_end_bit`. At `quality == 0` the init pre-fills all four slots
  with the 33/49/65/81 luminance-family lists, so the partition path's
  29-bit request finds no slot and receives 0 candidates: the partition
  encoder can never succeed at quality 0 in any reachable context.
  `astcEncodePartitionRgbBlock` now returns `none` at quality 0 (matching
  AstcLdr's existing `quality > 0` guard on the fallback call).

### Texcomp: ASTC LDR image-level compress driver (`AstcLdrImg.lean`)

`astcCompressRgba8` ports `tc_astc_compress_rgba8`'s band loop: edge-clamped
block gather (`y >= height → height-1`, `x >= width → width-1`, yy-outer
xx-inner order as in C), then per-block dispatch — UASTC LDR when
`uastc != 0` (solid blocks handled inside the UASTC encoder), otherwise
`tc_encode_astc_ldr_block` for non-solid blocks and the const/void-extent
encoder for solid ones, with `quality`/`block_x`/`block_y` from the options.
The threads field only splits block rows across workers; output is
byte-identical for any thread count, so the model is the serial path.
Clamped gathers produce duplicated texel rows/columns that pure block-level
random vectors never hit — that is what exposed the two partition-encoder
behaviours above. Gate: `make texcomp-astc-ldrimg-diff` (40 images, 5 content
classes x 8 valid block footprints x quality 0-2, UASTC on 4x4 half of them).

### Texcomp: ASTC LDR image decoder and "uni" container (`AstcLdrImgDec.lean`, `Uni.lean`)

`astcDecodeImageRgba8` ports `tc_astc_decode_block_rgba8` /
`tc_astc_decompress_rgba8` (void-extent, block-mode, ISE, partitions, CEM
0-15 LDR, dual-plane; failures are `Option.none` = `TC_ERROR_CORRUPT` /
`UNSUPPORTED`). Gate: `make texcomp-astc-ldrdec-diff` (40 images: 20 encoder
round trips over 8 footprints + 20 random-block/random-footprint images that
exercise the failure paths).

`Uni.lean` models `texcomp_uni.c`: size, compress (= UASTC 4x4 image
encode), decompress (= 4x4 ASTC image decode) and the ASTC transcode (byte
copy; `uniTranscodeAstc_length`). Gate: `make texcomp-uni-diff` (40 images,
24 compressed + 16 random-stream images, 16 of which are rejected by the C
decoder and by the model alike).

`UniTranscode.lean` adds the BC1 and BC7 transcodes (`uniTranscodeBc1/Bc7`):
UNI decode, then the target's whole-image encoder (edge-clamped row-major
4x4 gather + `encodeBc1ColorBlock` / `bc7EncodeBlockDefault`, default options:
quick = 2, no PCA, all modes, rdo = 0). Gate: `make texcomp-uni-transcode-diff`
(36 streams: 20 accepted — flat, alpha-mixed and random content, BC7 modes
1/3/4/5/6/7 all exercised — and 16 corrupt streams that fail identically).
`Etc2Encode.lean` ports the ETC2 RGB encoder and the EAC alpha encoder
(`texcomp_etc2.c` / `texcomp_eac.c`): flat, individual, differential and planar
candidates with the C's strict-`<` selection order, the differential encoder's
"one out-of-range split abandons the whole call" behaviour, and EAC's
constant-block shortcut (returns just the value). The planar candidate does its
arithmetic in `Float32` (IEEE single, truncating `toInt32`), matching the C's
`float` code on x86-64 without FMA contraction. The image driver gathers
**column-major** (index = x*4 + y, as the C does) and emits the EAC block before
the RGB block for RGBA. Gate: `make texcomp-etc2-enc-diff` (400 blocks over ten
content classes; bits **and** errors of every candidate, the selected block, and
the EAC block compared; all four RGB modes win blocks — individual 185, planar 148,
differential 66, flat 1 — and EAC constant/full paths are both hit), plus
`uniTranscodeEtc2` in `make texcomp-uni-transcode-diff` (RGB and RGBA, 36 streams).
**Boundary:** BC7 with `rdo > 0` is modelled by `Texcomp/Bc7Rdo.lean` and
gated by `make texcomp-bc7-rdo-diff`; uni transcoding itself never enables it.
The ETC2 model assumes the C is built without
FMA contraction of the planar float expressions (true for the x86-64 baseline
and for clang's default on macOS; GCC on AArch64 would need `-ffp-contract=off`
for bit-identity).

**Audit scope note.** `ExrSpec.lean` is the module root `lean-axiom-check`
enumerates; the ASTC LDR/UASTC/uni modules were not reachable from it, so their
theorems were silently outside the axiom census. `AstcLdrImgDec`, `Uni` and
`UniTranscode` (and the encoder chain they import) are now imported there
(census 3863 -> 3885, still no unexpected axioms). Modules that are only
imported by their own `*Check` executable are still unaudited. A later sweep
added `AstcHdrEnc`, `Bc1Props`, `Bc6hDecode` and `Tocio.LowerRecon` (census 3885 -> 3919).
The status/proof-hardening sweep also imports `Bc6hEncodeProps`,
`Bc7EncodeProps`, `AstcHdrVoidProps`, `FloatOutputProps` and
`YamlTotalBounds` (census 4705 -> 4815, still no unexpected axioms). The
2026-11-26 math sweep adds `Math/F32ULP` and audits the existing `ExrMath`
namespace (census 4815 -> 4859; 81 approved native fixture checks). The BC7,
BC6H and ASTC HDR proof slices raise the census to 4968; the all-mode BC6H
block contract accounts for 78 of those theorems (census 4890 -> 4968), and
the ASTC HDR LSQ laws raise it to 4981, and the BC6H bit-budget infrastructure
to 4993, and the 25 per-mode word bounds to 5020, the BC7 swap slice to 5082 and the DEFLATE encoder LZ77 slice to 5100 and the Tocio cost-engine slice to 5126 and the separated-alpha BC7 swap slice to 5149 and the Tocio call-count bound to 5172, the full LZ77/B44-kernel slices and their finite-domain theorems to 5178, the audited Tocio float semantics, sampled-layout monotonicity and chunk-layout inversion to 5210, still with no
unexpected axioms.
`Tocio.FloatSemantics` is now included in the audited build. Deliberately left
out: the `*Dbg` modules, and `Bc7Mode0` / `Etc2TModeDecode3`, which are
superseded by `Bc7Mode0Full` / `Etc2TModeDecode` and redefine the same names.


### Current proof boundaries

* Strict field-level double-swap idempotence is proved for both alpha paths:
  `bc7SwapSubset_twice_nonSep` for separated-alpha-disabled candidates and
  `bc7SwapSubset_twice_sep` for the separated-alpha branch. Both require
  well-formed 3x4 endpoint rows, 2-entry p-bits, 16 selectors and in-range
  selector/alpha-selector values.
* The B44/B44A perceptual tables are proved closed-form for the non-finite,
  saturated and sign-invalid index classes (`Exr/B44Tables.lean`). The interior
  is derived from a faithful model of C's private `double` exp/log kernels
  (`Exr/B44Kernel.lean`), with boundary agreement lemmas, and checked
  byte-for-byte by `make b44-interior-diff`. The exhaustive finite-domain
  theorems `expEntryKernel_eq_libm_all` / `logEntryKernel_eq_libm_all` prove
  the kernel model and the ideal IEEE exp/log model agree on all 65536 half
  indices, closing the interior derivation without a symbolic proof of the
  double arithmetic.
* `Tocio/YamlCost.lean` provides an exact call counter and a concrete corpus
  check (`yamlCost_corpus`); `Tocio/YamlCostBounds.lean` proves the universal
  bound `calls <= 2^(fuel+1) - 1` by mutual induction and lifts it to the
  document parser (`parseYamlCostV_calls_le`). A mapping worker may run two
  children with the same fuel, so the bound is exponential rather than linear.
* PIZ canonical acceptance is derived internally on every frequency-driven
  path (`decode_emitFrequencyTable`, `decode_encode`). The only remaining
  checked-codebook premise is in `Packet.parse_emit_nonempty`, which accepts
  arbitrary tables where prefix-freeness is independent of its other premises.
* Global LZ77 optimality is *false* for a greedy parser:
  `greedy_not_globally_optimal` exhibits a six-byte input where the C-style
  greedy parse emits six tokens and a valid four-token parse exists. What is
  proved instead is faithful reproduction (`deflate-enc-diff`,
  `probe_bestLen_ge`) and replay correctness on a large finite binary corpus
  (`replay_parse_binary_small`).

### Tocio: documented boundaries

* The total YAML parser's fuel charges one unit per parsed *line*, while
  the C (`TOC_YAML_MAX_DEPTH`) charges one per block. `yamlEntryFuel =
  2 * yamlMaxDepth` covers every document the C accepts within its cap
  with at most one item per level; deeper/wider synthetic documents fail
  earlier (pinned by `parseYamlTotalV_deep129`). Real configuration
  shapes are far inside both budgets.
* Soundness of that budget is now proved in general, not just by
  examples: `parseTotal_height_bound` shows by induction on the fuel
  that each worker only ever emits values whose `height` is bounded by
  its fuel (plus accumulated siblings), and
  `parseYamlTotalV_height_bound` lifts it to the entry fuel — no
  accepted document exceeds `2 * yamlMaxDepth` in height. The
  `Prod.Lex`-style well-founded measure fight is avoided entirely:
  every recursive call decrements the fuel by exactly one, so plain
  induction on `fuel` with a three-worker conjunctive motive suffices.
  `YamlTotalBounds.parseTotal_used_le` separately proves that the tuple's
  third field is remaining fuel and never exceeds the supplied fuel; it is
  not a total parser-call count.
* `FloatSemantics.lean` proves the kernel laws on a sampled grid via
  `native_decide`; the full C-float correspondence remains gated by
  `make tocio-diff` (11264 blocks, 0 mismatches). `FloatBridge.lean`
  records the exact missing kernel connection: Lean 4.35's
  `Float32.Model` is a full IEEE-754 semantics, but the `Float32`
  primitives are `@[extern]` with no kernel equations (the toolchain
  explicitly leaves the equivalence to users), so it is mechanized as a
  `Prop` hypothesis with projection lemmas. `FloatModel.lean` builds on
  it: the range kernel is stated over a primitive bundle (`KernelOps`),
  instantiated with the exact `Float32.Model` operations and with the
  compiled `Float32` ones, the transfer `rangeK_clamp` / `rangeK_noclamp`
  proves `toModel (rangeK f32Ops …) = rangeK modelOps …` under the
  bridge, the clamp contract (`clampK_lo/hi/id/idem`) is proved from the
  comparison results, and `rangeK_identity_exact`,
  `rangeK_roundtrip_exact`, `rangeK_saturate_exact` and `clampK_exact`
  are `decide`-checked facts in exact binary32 semantics (kernel-checked,
  no `native_decide`). The exponential kernels are modelled too
  (`mLog2f`/`mExp2f`/`mPowf`/`mMirrorPow` over `Float32.Model`) with exact
  laws at the powers of two, `mPow2_exact` (every one of the 254 normal
  powers of two satisfies `log2f (2^n) = n` and `powf (2^n) 1 = 2^n`,
  i.e. exactness on the whole dyadic skeleton) and a proved one-ulp
  counterexample at `powf 3 1`, plus `mPowf_one_ulp_bound`: on the
  400-point slice "mantissa 1.25/1.5, exponent -99..100" the error is at
  most 16 ULP (measured 13). Exactness is false off the skeleton; a
  bound uniform over arbitrary mantissas is an accepted scope boundary
  (covered by the differential corpus and tolerance fixtures).
* `Math/F32ULP.lean` covers the accurate libm-free tier over the compiled
  `Float32` definitions. `log2f_pow2_exact`, `exp2f_int_exact` and
  `powf_pow2_one_exact` prove 0-ULP exactness on all 254 normal powers, and
  `powf_one_eq` proves the direct identity branch. The implementation now
  evaluates `log2f`/`exp2f`/`logf`/`powf` with binary64 intermediates and
  rounds once; `expf` already used the binary64 range reduction. Exhaustive
  practical-domain validation (`math-accurate-ulp`, `math-pow-one-ulp`)
  reports at most 1 ULP versus glibc and 0 ULP at every glibc disagreement
  against an mpmath correctly-rounded oracle (including the hard subnormal
  case). Universal ULP *metric* laws are proved over all mantissas
  (`bitDist_eq_zero_iff`, `bitDist_lt_pow32`, with `bitDist_self`,
  `bitDist_comm` and `bitDist_triangle` giving the full metric laws); a
  universal analytic 1-ULP accuracy proof for the transcendental
  approximations remains the open boundary, and no claim is made that glibc itself is correctly rounded.
* `ConfigQuery.lean` models the `toc_config.c` query surface over the
  parsed tree and is pinned by `make tocio-config-diff` (16 configs; the
  transcript covers lookups, roles, displays/views/looks, view
  transforms and transform-attribute selection).
* `CodegenC.lean` ports the scalar AOT-C emitter and is pinned by `make
  tocio-codegen-diff` (15 op lists; generated sources byte-identical,
  including the verbatim helper snippets, hex-float literals,
  GamutComp13's codegen-time pow scale and the full ACES 2.0
  parameter+table blob via `Tocio/Aces2Codegen.lean`). The `simd` SSE2/AVX2 paths and
  the JIT backend are outside this model.
* `CodegenGLSL.lean` and `CodegenMetal.lean` port the GPU emitters
  (GLSL ES3.0/330/Vulkan450 and MSL) including the decimal-float writer
  and LUT texture descriptors, pinned by `make tocio-glsl-diff` (20
  shaders byte-identical), including ACES 2.0 output transforms with
  their precomputed `toc_aces2` blob (`Tocio/Aces2Codegen.lean`).
  LUT1D NEAREST interpolation is outside the model.
* `ProcessorModel.lean` models the `toc_processor.c` pipeline build
  (transform walk order and inversions, colorspace references,
  fixed-function styles, reference-domain bridging, looks, view
  transforms, the 64-level walk cap) and `ProcessorParams.lean` its
  numeric lowering (matrix inversion, Range scale/offset and inverse,
  MonCurve, Log/LogCamera fields, CDL inverse decomposition,
  fixed-function params), pinned by `make tocio-proc-diff` (832 queries,
  2008 op parameter recipes bit-exact, singular matrices included as
  NONINVERTIBLE, and FileTransform through a file-reader map dispatching
  `.spi1d`/`.spi3d`/`.clf` plus content sniffing to the SPI/CLF loaders).
  `Grading.lean` lowers the grading tone, RGB curve and hue curve transforms to
  the piecewise quadratics that `Curve.lean` evaluates, and `GradingProofs.lean`
  proves over the reals that the pieces meet and that the solver inverts them.
  `Builtins.lean` models `toc_builtin_expand` (all 98 styles of
  OpenColorIO 2.5.2, both directions: ACES AP matrices and log curves,
  derived colorimetry with Bradford / von-Kries adaptation, display output
  transforms, camera-log builtins, generic `<A>_to_<B>` conversions, the
  16 ACES 1.x and 31 ACES 2.0 output chains). `BuiltinProofs.lean` proves,
  in exact arithmetic, that every OCIO name is known, that the inverse is
  the inverted ops in reverse, that each transfer curve (camera logs,
  ACEScc, PQ, HLG, MonCurve, Canon Log 2, ADX, the ACES 1.x roll-off and
  tone-curve segments) is undone by its partner, that the tone-curve
  tables are continuous and never fall, and that the matrices keep white.
  These say nothing about Float32 rounding: `make tocio-builtin-lean-check`
  compares the Float32 model with OpenColorIO's own output. The ACES 2.0 op is pinned by every scalar
  `toc_aces2_init` derives. CLF checks cover reach and gamut table construction
  and full output evaluation on finite test cases. `.cube`/CSP payloads and the C's cube
  fallback are accepted scope boundaries, not tracked remaining items.
* `YamlEngine.lean` models the `toc_yaml_parse` surface (line
  preprocessing, block maps/dash sequences, block scalars, the flow
  parser, anchor/alias and trailing-content rejection, the 128-entry
  depth cap, and `!<Tag>` property attachment including the C's
  tag-overwrite on nested values) and is pinned by `make
  tocio-yaml-diff`: 85 documents whose canonical tree dumps are
  byte-identical to the C (0 mismatches). Termination fuel
  (`8 * length + 1024`) is a generous gate-validated over-approximation
  rather than a proved bound, while the depth cap counter is exact.

