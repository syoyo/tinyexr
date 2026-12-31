<!--
Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
SPDX-License-Identifier: BSD-3-Clause
-->

# Lean formalization and verification status

Updated: 2026-12-27. Toolchain: Lean 4.35.0 and the pinned mathlib dependency.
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
| JPEG XL wrapper | Lossless TJXL framing/header, UINT/HALF/FLOAT group/plane row layout, 2^22-pixel stream slicing, and bit-exact mantissa rounding laws (`roundBits_half_spec`, `roundBits_float_spec`, `roundBits_*_idem`: finite outputs, cleared low bits, sign preservation, bounded magnitude move, idempotence) plus payload length/idempotence (`decodeBlock_length`, `decodeBlock_idem`); lossy v3 colour selection/header/framing with selection membership and parser/frame-check soundness (`pickColour_mem_eligible`, `parseLossy_sound`, `lossyFrameCheck_sound`). Container codestream extraction (`jxlc`/`jxlp` BMFF boxes, bare `ff 0a` codestream, metadata skipping, size=0/extended/clamped sizes, rejects) is modelled in `Exr/JxlCodestream.lean` with proved bare identity (`extractCodestream_bare`), big-endian 32-bit read/emit (`getU32BE_putU32BE`), signature append (`hasSignature_append`), and canonical `jxlc` container round trip (`extractCodestream_emitJxlcContainer`). The codestream bit reader and header integer/size coding are modelled in `Exr/JxlBits.lean` (LSB-first `getBit`/`peekBits`, bounded `readBits` with `< 2^n` value/position/out-of-bounds laws, fixed-selector `readU32`, variable-length `readU64`, image size header `readSizeHeader` with div8/U32/ratio formulas), bit-exactly gated against nanojpxl `nj_br_*`/`nj_read_size`. Entropy primitive layers are modelled in `Exr/JxlEntropy.lean` and `Exr/JxlAns.lean`: integer config parsing (`intConfigParse`), token integer expansion (`readUint`), canonical two-level prefix table build (`pfxBuild`), prefix lookup (`pfxRead`), simple prefix-code header parsing (`pfxParseSimple`), ANS distribution header parsing (`ansReadU8`, `ansReadPrefix`, `ansParse` with alias-bucket construction and repeat markers), and ANS symbol decoding (`ansReadSymbol`), gated entry-for-entry against `nanojpxl_entropy.c` by `make jxl-entropy-diff`. Modular stream headers and weighted-predictor headers (`wpHeaderRead`, `readHeader`, including C bit-reader error-latched OK/UNSUPPORTED/CORRUPT classification and palette transform descriptors) are modelled in `Exr/JxlModular.lean` and gated against `nanojpxl_modular.c` by `make jxl-modular-diff` (655 records). The entropy decoder initialization header (LZ77 config, direct and compressed/MTF cluster maps with sub-decoder dispatch including nested LZ-enabled sub-decoder compressed/direct maps, MTF inverse, per-cluster configs and full simple/complex-prefix/ANS histograms) is modelled in `Exr/JxlStream.lean` and `Exr/JxlFullStream.lean`, and gated against `nj_dec_init` by `make jxl-stream-diff` (792 records). Codestream image headers, extension skips and modular frame headers (profile checks, float/uint sample selection, palette/colour flags, frame metadata/filters) are modelled in `Exr/JxlImageHeader.lean` and gated against `nanojpxl_decode.c` by `make jxl-image-diff` (703 records). TOC layout (zero byte padding, section sizes, cumulative offsets, identity/prefix-permutation/ANS-state-permutation/LZ77-permutation entry tables, section-entry bounds) is modelled in `Exr/JxlToc.lean` with decoder symbol/permutation execution and LZ77 copy/distance runtime in `Exr/JxlDecode.lean`, gated against `nj_read_toc`/`nj_enter_section` by `make jxl-toc-diff` (1120 records) and against `nj_dec_read` by `make jxl-decode-diff` (168 records). The modular MA-tree header/config parser (`nj_ma_config_read`: entropy node/leaf stream, validation, second decoder header clusters, queue/cycle checks, fold-0 flatten size) is modelled in `Exr/JxlMaTree.lean`, with full flattened-table construction (`ma_flatten`) and full leaf lookup (`ma_get_leaf` with property cache plus previous-channel `props_get_extra` properties) in `Exr/JxlMaFlat.lean`, gated by `make jxl-ma-diff` (544 records). Non-weighted modular predictor state/value execution (`predict_sample`/`pred_record`, predictors 0..13) is modelled in `Exr/JxlPredictor.lean` and gated by `make jxl-predict-diff` (154 records). Palette inverse transforms (delta table, implicit colours, fast clamp path, general non-weighted path and self-correcting/weighted predictor path) are modelled in `Exr/JxlPalette.lean` and gated by `make jxl-palette-diff` (340 records). Weighted / self-correcting predictor filters (`sc_weight_one`, `sc_predict`, `sc_record` and the weighted predictor loop) are modelled in `Exr/JxlWeighted.lean` and gated by `make jxl-weight-diff` (530 records). Predictor property-cache computation and previous-channel property lookup (`props_compute`/`props_get_extra`) are modelled in `Exr/JxlProps.lean` and gated by `make jxl-props-diff` (380 records). Generic modular channel payload decoding (`nj_decode_channels`: weighting/neighbour-property classification, saturated gradient lookup, predictor state, MA leaf selection, clustered entropy reads, value reconstruction and finalization) is modelled in `Exr/JxlChannel.lean` and gated by `make jxl-channel-diff` (102 records). Palette transform-chain inversion (`nj_invert_transforms`) is modelled in `Exr/JxlTransforms.lean` and gated by `make jxl-transforms-diff` (124 records). Gradient-only/RLE fast-path helpers (`nj_dec_is_rle`, `nj_dec_gradient`) are modelled in `Exr/JxlRle.lean` and gated by `make jxl-rle-diff` (230 records). The weighted-predictor channel fast path (`wp_fast_range`, `wp_fill`, `wp_channel`) is modelled in `Exr/JxlWpFast.lean` and gated by `make jxl-wpfast-diff` (316 records over manual trees and parsed MA configs with single-symbol and multi-symbol two-symbol/flat ANS streams, including alias buckets, state refills and clustered `readUint` extra bits). Top-level channel decode dispatch (`nj_decode_channels`: RLE, weighted LUT/tree-walk, generic fallback, begin/finalize) is modelled in `Exr/JxlDecodeChannels.lean` and gated by `make jxl-channels-full-diff` (170 records). Plain-stream decode orchestration (`nj_decode_plain`: header/global/local tree dispatch, channel-count/sample guards and OK/UNSUPPORTED/CORRUPT classification) is modelled in `Exr/JxlPlain.lean` and gated by `make jxl-plain-diff` (186 records). Transform stream setup and stream decode dispatch (`nj_stream_setup`/`nj_decode_stream`, including palette table channel insertion, global/local tree selection and full setup→decode→palette-chain inversion) are modelled in `Exr/JxlStreamSetup.lean` and gated by `make jxl-stream-setup-diff` (108 records). VarDCT transform descriptor tables, natural coefficient orders, quantizer/LF-correlation header readers (including half-to-binary32 bit expansion), the HF block-context header/cluster map, the HF pass header (order mask, permutation decoder init/apply/finalize, distribution overflow guard and decoder init), EPF-disabled HF varblock metadata (4-channel modular plain decode, CFL factor copy and varblock tiling/bounds/subsampling/descriptor/sharpness validation), and dequantization-matrix headers (`all_default`, mode 0 full `dq_default` encodings for all 17 slots, modes 1..6 fixed/dct/dct4x4 parsing with ×64 normalization and matrix-index validation, and mode 7 modular raw matrices decoded through `decodePlain` with f16 denominator and raw int32 channel capture, plus mode-1/mode-2 reciprocal layouts, mode-7 raw×±1.0 products and transpose bit permutation `f32InvPow2`/`mode1LayoutBits`/`mode1MatrixBits`/`mode2Assign`/`mode2LayoutBits`/`mode2MatrixBits`/`transposeIndex`/`transposeBits` with `transposeIndex_lt`/`transposeIndex_involutive`/`mode2LayoutBits_length`) are modelled in `Exr/JxlVarDct.lean` and gated by `make jxl-vardct-diff` (1093 records). Mode-5 (AFV) materialization and element validation are gated by `X` records; full image/VarDCT orchestration, HF coefficient writes, DCT/VarDCT transform internals and EPF sigma arithmetic remain opaque. |
| Spectral Fourier guards | Parameter/type/wavelength admission, 2..512-band cap and loader output+scratch budget for spectral Fourier coefficient images; numerical transform outside. |
| Fourier transcendental core | Real Horner polynomials match the C finite Taylor polynomials used by `exr_math_i_sin_small`/`cos_small`/`exp_poly`, with explicit absolute truncation error bounds from Mathlib exponential remainders (`sinSmallR_abs_error`, `cosSmallR_abs_error`, `expPolyR_abs_error`). Cody-Waite two-term π/2 constant error (`pio2Approx_error`, ≤3e-21) and reduced-argument error (`codyWaiteReduce_error`, ≤`|q|`·3e-21), exact quadrant identities (`sin_quadrant_eq`, `cos_quadrant_eq`, `quadrant_abs_error_le`), and the combined range-reduction+truncation bound (`codyWaite_sincosSmall_error`) are proved. Binary64 rounding is modelled by `RoundNearest u fl`: Horner bounds with rounded coefficients and inputs (`hornerFlC_error_le`, `hornerFlC_input_error` via `polyAbsBound`/`polyLip`), concrete sin/cos/exp polynomial corollaries, four-operation Cody-Waite rounding/total error bounds (`codyWaiteReduceFl_error`, `codyWaiteReduceFl_total_error`), and complete rounded `sin_small`/`cos_small` operation chains (`sinSmallFl_error`, `cosSmallFl_error` covering `r*r`, squaring, final multiplications and addition). Horizontal coefficient lists (`sinCoeffsR`, `cosCoeffsR`) and Lipschitz bounds (`sinSmallR_lipschitz`, `cosSmallR_lipschitz`) compose into the end-to-end `codyWaite_sincosSmall_binary64_error` bound (rounded range reduction + polynomial sensitivity + rounded small evaluation + Taylor truncation + quadrant selection). Executable Float Horner and `exr_math_i_sincos64` range-reduction/quadrant models are bit-exact against C by `spectral-transcend-diff` (34 vectors). `Exr/SpectralRound.lean` defines a concrete ideal binary64 rounding function `roundBinary64` (nearest multiple of `2^(e-52)` in each binade) and proves `roundBinary64_roundNearest : RoundNearest (2^-53) roundBinary64`, specializing the end-to-end theorem to `codyWaite_sincosSmall_roundBinary64_error`; all 33 Fourier coefficient/range-reduction C compiler literal bit patterns match Lean Float bits via `make spectral-round-diff`. The file also proves grid fixed points (`roundBinary64_exact_of_binade`, `roundBinary64_normal_significand`, `roundBinary64_any_significand` including the `2^53` boundary and subnormal significands), rounding idempotence (`roundBinary64_idem`), the unpack mantissa bound (`unpack_finite_mantissa_lt`), and `roundBinary64_unpackedValue` (every finite/zero `Float.Model.unpack` value is fixed by `roundBinary64`); 14 C normal/subnormal/signed-zero packed unpacks are field-checked against `UnpackedFloat.unpack` by the same gate. `Exr/FloatModelRound.lean` additionally closes finite mul/add/sub and the inexact-accuracy division path: `AccuracyMatches`/`exact_shift_two_eq_ofMantissaAndAccuracy` encode arbitrary accuracy as the low two bits of `4m+c`, `ofMantissaAndAccuracy_shift_roundedMantissa_error_real` bounds shifted nearest-even rounding against any compatible real residual δ, `roundWithAccuracy_binary64_real_value_error` gives the half-ULP value/error bound for arbitrary accuracy (including `roundWithAccuracy_zero_value_error` at mantissa zero below the −1074 clamp), and `accuracyOfFraction_matches`/`divCore_value_relation`/`divCore_four_pow52_of_target_gt`/`divCore_target_le_targetExponent`/`unpacked_div_finite_value_error` prove the finite division quotient half-ULP bound for all positive significands; 316 C hardware binary64 divisions are pack-bit-checked against Lean `UnpackedFloat.div` by the same gate. Packed special-value composition is proved via `unpack_model_{add,sub,mul,div}_*` unpack equations (NaN absorption, signed infinity/zero tables, zero×finite/zero÷finite shortcuts), `unpacked_{add,sub}_{zero,finite}`, `packedValue` with `packedValue_of_unpack_{zero,inf,nan,finite}`, and `roundBinary64_packedValue`/`packedValue_fixed`; 484 mixed special/finite C hardware +,-,*,/ operations are pack-bit-checked against `Float.Model` ops. The generic canonical-finite pack/unpack roundtrip is proved by `unpack_pack_finite_roundtrip` (normal/subnormal bit-exact reconstruction), `unpack_finite_bounds`, `unpack_pack_of_unpack_model`, and `packedValue_pack_unpack`, closing the packed add/sub zero+finite shortcuts (`unpack_model_{add,sub}_{zero,finite}`). `roundWithAccuracy_binary64_canonical` proves arbitrary-accuracy rounding output is zero or canonical finite (`m<2^53`, `-1074≤e`, subnormal exponent pin), and `unpack_model_pack_roundWithAccuracy` with `unpack_model_pack_finite_overflow` proves its packed result either round-trips or overflows to signed infinity. The finite `mul` result is lifted through `Float.Model.pack` (`mul_canonical`, `unpacked_mul_pack_roundtrip_or_overflow`), and `divCore_canonical` with `unpacked_div_pack_roundtrip_or_overflow_of_canonical` lifts positive division quotients. Packed lifting for `round`, `normalize`, `add` and `sub` is proved via the `PackedOrOverflow` predicate (`packedOrOverflow_round`, `packedOrOverflow_normalize`, `packedOrOverflow_add`, `packedOrOverflow_sub`, `packedOrOverflow_{add,sub}_finite`, `packedOrOverflow_of_canonicalU`) plus `roundWithAccuracy_zero_exact` and `unpack_pack_{zero,inf,nan}_model`. The ideal bridge `roundBinary64_eq_of_grid_close` proves exact equality `roundBinary64 x = y` for `y` on `x`'s binary64 grid and strictly within half an ULP, instantiated by `roundBinary64_eq_of_packed_strict` for packed 53-bit significands. The zero-quotient division branch is closed by `roundWithAccuracy_zero_le_struct`, `pack_roundWithAccuracy_zero_of_le` and the positivity-free `unpacked_div_pack_roundtrip_or_overflow`. The ideal-model caveat: operation bounds are non-strict (exact ties) and can overflow to infinity while the ideal model has unbounded exponent. Conditional agreement with the ideal model is proved for the exact-accuracy path: `binExp_eq_of_bounds`/`binExp_finite_value` (binade of `±m·2^e` is `log2 m + e`), `roundBinary64_eq_of_grid_le_noTie` (a non-strict half-ULP grid value equals `roundBinary64 x` when `x` is not a midpoint), `roundWithAccuracy_exact_eq_roundBinary64` (`roundWithAccuracy … .exact` has value `roundBinary64 x` in the normal range without a tie) and `unpacked_mul_pack_eq_roundBinary64`: for normal-significand finite operands, if the packed product does not overflow to infinity, the exact product is not below the normal range and is not a tie, `packedValue (Float.Model.pack (mul …)) = some (roundBinary64 (x1*x2))`. The same holds for the other operations: `roundBinary64_eq_of_binade` (grid value within half a step of `x` in the binade `[2^(E+52), 2^(E+53))`), `round_eq_roundBinary64` (the shifted `round` path), `normalize_eq_roundBinary64` (zero significand gives zero on both sides), `unpacked_add_pack_eq_roundBinary64` / `unpacked_sub_pack_eq_roundBinary64` (hypotheses: no infinity from `pack`, the exact sum/difference nonzero → `-1022 ≤ binExp`, not a tie on the `2^(binExp x - 52)` grid; exact cancellation needs no hypothesis since `+0 = roundBinary64 0`) and `unpacked_div_pack_eq_roundBinary64'` (inexact-accuracy path; hypotheses: no overflow, `-1022 ≤ binExp q` for the exact quotient `q`, quotient not a tie), built on the linking lemmas `divCore_binExp_quotient` (`binExp q = log2 m + T` for the `divCore` mantissa `m > 0` and target exponent `T`) and `divCore_two_pow52_of_binExp` (`-1022 ≤ binExp q` forces `2^52 ≤ m`, also when `T ≤ -1074`); the earlier `unpacked_div_pack_eq_roundBinary64` with hypothesis `-1074 < (divCore …).2.1` is kept. The ideal model rounds ties away from zero and has no subnormal clamp, so the no-tie and normal-range hypotheses are necessary as well as no-overflow. |
| ZSTD chunk wrapper | OpenEXR ZSTD (compression 13) 24-byte header parse/emit round trip, arbitrary x/y origin and channel sampling row specs, deep per-line totals and deep count-table layout, per-row 16/32-bit delta inverses, little-endian byte codec round trips/lengths, byte-plane transpose inverses, 16/32-bit segment framing, and full row composition (`decodeInner_encodeInner`). Payload-internal framing is modeled in `Exr/ZstdPayload.lean`: frame header parser (mirroring `nz_parse_frame_header`: reserved bit, FCS/DID/checksum/single flags, window descriptor formula, 1/2/4-byte dict IDs, 1/2/4/8-byte FCS with 2-byte +256, size ≤ 18), short/bad-magic/reserved rejection, canonical simple header emit+parse round trip (`parseFrameHeader_emitSimpleFrameHeader`, `_append`), 3-byte block header parse/emit round trip with type-3 rejection (`parseBlockHeader_emitBlockHeader`), and total block decoder with block-max/content-size/last/trailing/truncation checks (`decodeRawRleFrame`), including proved single-block raw/RLE frame round trips (`decodeRawRleFrame_emitSingleRaw`, `decodeRawRleFrame_emitSingleRle`). Literals-section headers are parsed (`parseLiteralsHeader`); compressed type-2 blocks with raw/RLE literals and zero sequences (`00` or `80 00`, absent byte rejected) are decoded (`decodeCompressedZeroSeq`, proved canonical raw-literal round trip `decodeCompressedZeroSeq_rawLit`). Huffman tree descriptions and the canonical table builder are modeled and proved in `Exr/ZstdHuff.lean` for both direct nibble weights (`parseHufTreeDirect`, `hufBuild`) and FSE-compressed weights (`parseHufTreeFSE` via `rbitsStart`/`rbitsPeek`/`rbitsRead`/`weightLoop`; direct/FSE/truncated rejection lemmas) and gated entry-for-entry against `nz_huf_read_tree`/`nz_huf_build`. The single-stream Huffman literal decoder (`decodeHufStream`: reverse bitstream peek, canonical-table lookup, code-length skip with underflow failure, ordered output and remaining bits) is modeled/proved (`decodeHufStream_none_of_empty`, `decodeHufStream_zero_count`) and gated against `nz_huf_run`. FSE normalized-count parsing and decoding-table construction are modeled and proved in `Exr/ZstdFse.lean` (`readNCount`, `fseBuildDTable`; position/table-log/symbol rejection lemmas) and gated against `nz_read_ncount`/`nz_fse_build_dtable`. Single/four-stream and treeless Huffman literal framing plus nonzero sequences, sequence-table modes (predefined/RLE/FSE/repeat), repeat offsets, match copy, cross-block state and full frame assembly are modeled in `Exr/ZstdSeq.lean` (`decodeSeqFrame`; `resolveOffset` and rejection lemmas) and gated against nanozstd decode by `make zstd-seq-diff`. The XXH64 checksum value remains opaque (checksum frames reserve the final 4 bytes; `decodeSeqFrame` rejects checksum-flagged frames). |
| RLE and ZIP wrapper | Interleave and predictor inverses, greedy RLE round trip and raw fallback; Adler-32 and ZIP wrapper structure/checksum. DEFLATE decoding and the encoder's full greedy LZ77 token stream are modelled and gated. |
| PIZ | Complete successful encoder/decoder round trip through bitmap framing, frequency-derived canonical Huffman coding, both wavelet modes, sampled channel/lane traversal, LUT restoration, reordering and raw fallback. 14-bit fast-table lookup is proved equivalent to canonical tree decoding for all short codes (`fastLookup_decode`) and gated over full 16384-entry tables (`piz-fast-diff`). |
| Texcomp | Container headers/sizes and full DDS/KTX payload round trips; BC1/3/4/5/6H/7, ETC2/EAC and ASTC LDR/HDR/UASTC block models plus public image encode/decode drivers; uni transcodes. Every image path is byte-exact against C through the `texcomp-*-diff` gates. Proof hardening now covers BC6H/BC7 wire-writer and size contracts, BC6H signed fields, candidate monotonicity and image-length contracts, BC7 weight reversal plus endpoint-swap interpolation/palette shape, all 25 BC6H mode candidates and unconditional per-block/image output lengths, ASTC HDR void extents, projection-weight bounds and LSQ length/range preservation, generic BC6H 128-bit field-fold budgets, per-mode word bounds for all 25 writers, BC7 endpoint/selector swap reconstruction equivalence, and float-output image lengths. |
| Shared math | `Math.F32` models the libm-free accurate/exact tier with binary64 intermediates for `log2f`/`exp2f`/`logf`/`powf`; `Math.F32ULP` proves bit-distance metric laws, exactness on all 254 normal powers, and the direct `powf(x,1)=x` branch. Exhaustive C validation covers every normal `log2f`, every in-range `exp2f`/`expf`, and every positive-normal `powf(x,1)` input, with ≤1 ULP versus glibc and 0 ULP against the correctly-rounded oracle at every disagreement. Universal ULP metric laws and finite-domain analytic 1-ULP theorems (65,024 log2 / 2,001 exp2 / 1,601 exp grid points) are proved; a closed-form bound over the whole domain remains a documented boundary. |
| tir (resize) | Axis geometry and edge-mapping invariants, in-bounds fast-run/anti-ringing footprints, window trim/normalisation laws, and a proved measure/fill classification agreement theorem; replayed against the C table builder by `make tir-diff` (3240 vectors, 0 mismatches). The scalar kernel and pixel-conversion models are bit-exact against C (`make tir-kernel-diff`, 4096 vectors, 0 mismatches). Filter coefficient values are gate-pinned, not re-derived. |
| Shared helpers / checked arithmetic / TSan (S8-S10) | The reader/writer share `exr_internal.h` sampling + ceil-div inlines, `exr_deep.c` uses `exr_add_ovf`/`exr_mul_ovf` on all accumulation/allocation sites, and `make test-c-tsan` now runs both suites under ThreadSanitizer (both green). Added a unit regression for the shared helpers and overflow guards. |
| Fuzz/API coverage (S6/S7) | The C fuzz harness already covers the full public reader API with a budgeted allocator, deep two-step decode and WOULD_BLOCK suspend/resume; S6/S7 are locked in by unit regressions for out-of-order `exr_reader_supply` and destination-size checking in `exr_block_extract_channel` (all green under ASan/UBSan/LSan). |
| Tile geometry | `Exr.TileGeom` models the 64-bit ceil-division used by tile level math (positivity and coverage proved); C vs Lean byte-exact on 104 boundary vectors including `0x7fffffff` (`tile-geometry-diff`). The C regression rejects extreme tile sizes before level math. |
| Mipmap geometry | `Exr.Mip` models `level_dim_step` (positivity, `≤ s`, strict decrease for `s > 1`) and the box-downsample source spans (`spanStart`/`spanEnd`): under `0 < d ≤ s` every span is non-empty, consecutive spans touch (`spanEnd_eq_next`), the first starts at 0 and the last ends at `s` (`spanEnd_last`), i.e. the spans partition `[0, s)`. C vs Lean on 36 `exr_mip_generate` level sequences (both rounding modes) by `mip-diff`, 0 mismatches. |
| Spectral layout | `Exr.Spectral` models the spectral-EXR channel grammar `{S0..S3|T}.digits[,digits]nm` and tinyexr's canonical writer (round trip and exact value proved), the `exr_spectrum_type_of` classifier and header conformance (`spectralLayoutVersion`, `emissiveUnits`, `polarisationHandedness`, `EV`, no duplicate wavelengths). C vs Lean on canonical + hostile names and on the ColorChecker data and tinyexr-written files (`spectral-diff`). |
| Image budget | `Exr.ImageBudget` mirrors `exr_flat_planes_size` (pointer array + aligned per-plane slots) and the `budgetReject` guard; C vs Lean byte-exact on 240 geometries (`image-budget-diff`). The C side already implements `max_image_bytes`; a negative-control regression sets a 1-byte limit and asserts `EXR_ERROR_LIMIT_EXCEEDED`. |
| Reader / writer invariants | `Exr.ReaderState` specifies error latching, capacity-before-append and ownership preservation; `Exr.HeaderValidate` specifies the shared accepted-header set. Both are checked against C by `reader-state-diff` (6/6) and `header-validate-diff` (240/240). The C side already implements `parts_cap` + `parse_rc` and `exr_header_validate`; the added regression test exercises the double-call and zero-channel-header paths from `task.md` S1/S5. |
| DEFLATE subset | Stored, fixed and dynamic Huffman block decoding with LZ77 overlap copy, canonical code construction and zlib framing/Adler checks, validated against `exr_inflate_zlib` by `make deflate-diff` (31/31 including capacity/malformed cases). Fast table lookup is proved equivalent to exact `decodeSym` and the literal-unroll/match fast loop to exact `decodeSyms` layers (`Exr/DeflateFast.lean`, under bounded prefix-free canonical lengths), with completed-run, handoff and failed-run rejection equivalence. `Exr/DeflateFastBits.lean` models the physical `DFL_REFILL`/`DFL_CONSUME` bit buffer and proves the 64-bit stream-window invariant, prefix/index/low-bit agreement and packed extra extraction; it also derives the fast-loop entry `BufInv` from exact `br_fill` plus the 3-bit block header (`brFill_spec`, `brFill_takeThree_bufInv`). `make deflate-fast-diff` checks seven full C-built 15-bit tables, three fast-path streams, two fast-path rejections and 64 bit-buffer transitions (76/76). Input-byte availability for entry/refill and write margins remain explicit preconditions in `DeflateFastBounds`; encoder-side LZ77 choices remain a boundary. |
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

## 2026-12-27 tocio and validation updates

| Gate | Result |
| --- | --- |
| `make tocio-test` | 1234 passed, 0 failed (including `golden/special_float_golden.h`, `golden/look_alt_golden.h`, `golden/named_transform_golden.h`, `golden/clf_gp_golden.h`, `golden/clf_curves_golden.h`, `golden/clf_tone_golden.h`, `golden/clf_ref_golden.h`, `golden/clf_halfdomain_golden.h` and `golden/clf_rawhalfs_golden.h`, all generated with PyOpenColorIO 2.5.2). |
| `make tocio-clf-diff` | 580 lines checked (plus 2 `cfile` authority records), 0 mismatches; covers CLF `GradingPrimary`, `GradingRGBCurve`, `GradingHueCurve`, `GradingTone`, `<Reference>`, `halfDomain` LUT1D and `rawHalfs` LUT1D (lowered op recipes including `TOC_OP_CURVE` and `TOC_OP_LUT1D_HALF`, all 65536 entries and pixels) through `Tocio.Clf` and the shared `Tocio.ProcessorModel` / `Tocio.Cv` lowering. |
| `make tocio-proc-diff` | 861 processor queries (2035 op recipes) + 140 config verdicts, 0 mismatches; covers YAML 1.1 special floats, `|` look alternatives, and `named_transforms` as `ColorSpaceTransform` endpoints, view transforms and view colorspaces. |
| `make tocio-config-diff` | 16 configs checked, 0 mismatches (including `named_transforms` introspection). |
| `make test-c` | 3883 passed + 9676 streaming checks, 0 failed; adds `deflate_fast_margin_regression_test` (exact-sized 320..1024-byte outputs over crafted zlib streams, exercising the `DFL_FAST_OUT = 320` margin and the old v3.5.0 CWE-787 tail boundary under ASan/UBSan). |

`Tocio/Aces2Gamut.lean` additionally proves `hueIntervalStep_bounds`,
`hueIntervalLoop_bounds` and `hueIntervalLoop_start_bounds`: the explicit-fuel
hue binary search preserves table bounds in `0..361` for every Float32
comparison outcome (without requiring Float32 kernel equations), and
`reachSearch_terminates_of_float32` supplies a concrete binary32 bit-span
`intervalRank` and `[0, 1000]` invariant terminating in
`intervalRank lower upper + 1` steps given `AddHalfUlpBound` (the single
remaining extern Float32 fact, reduced from `MidpointInterior` by
`MidpointInterior_of_add_bound`; `BitsMonotone`, the five non-NaN Float32
comparator laws and the Boolean/comparison order equivalences are now proved
from `Float32.toModel` in `Tocio/Float32ModelOrder.lean` and
`Tocio/Float32OrderKey.lean`).

The C and Lean models now accept YAML 1.1 `.inf`/`.nan` spellings in
`toc_yaml_special_float` / `Tocio.cfgFloatF32`, try each `|`-separated look
option on a missing file only (`select_looks_option` / `Tocio.pChooseLooks`),
and resolve `named_transforms` with aliases (`toc_cfg_find_named_transform` /
`Tocio.findNamedTransform`). The C-side `GradingPrimary` CLF node is modelled
in Lean and shares the lowering with the YAML transform.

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
| `make mip-diff` | 36 `exr_mip_generate` level-dimension sequences (mipmap/ripmap rounding modes), C vs Lean, 0 mismatches; span partition theorems proved in `Exr/Mip.lean`. |
| `make spectral-diff` | 537 spectral channel-name vectors and 27 EXR files, C vs Lean, 0 mismatches; every file layout-conformant. |
| `make image-budget-diff` | 240 channel/window geometries, C `exr_flat_planes_size` vs Lean `flatPlanesSize`, 0 mismatches. |
| `make header-validate-diff` | 240 randomized/mutated headers, C `exr_header_validate` vs Lean `headerValid`, 0 mismatches. |
| `make reader-state-diff` | 6 malformed-file trials (parse + retry, read_part + retry), error latch and empty part state, 0 mismatches. |
| `make deflate-diff` | 31 checks: 9 stored/fixed/dynamic decode vectors plus 22 capacity/malformed rejection cases (`deflate_vectors.c` emits one reject check per vector), C decoder vs Lean model, 0 mismatches. |
| `make deflate-fast-diff` | 76 vectors: 7 explicit code-length profiles hashed over all 32768 15-bit prefixes after C `dfl_build` + normalized effective lookup (fixed literal/distance alphabets, incomplete/sparse precode/litlen tables, long-code main+subtable chains), 3 zlib streams large enough for the fast-loop input/output margins, 2 malformed fast-path rejection streams and 64 physical bit-buffer `DFL_REFILL`/`DFL_CONSUME` transitions; C vs Lean fast-table/fast-loop/bit-window model, 0 mismatches. |
| `make deflate-enc-diff` | 1941 vectors: 4-byte hash, scalar match length and exact greedy hash-chain token streams from the in-tree encoder, C vs Lean token-for-token, 0 mismatches. |
| `make tir-streaming-diff` | 6 resize geometries, 188 trace lines, C vs Lean, 0 mismatches; serial vs interleaved output byte-identical in all 6. |
| `make jph-diff` | 4 real HTJ2K EXR fixtures (2 regression + 2 fuzz corpus), marker sequence + SIZ/COD/QCD geometry + profile verdict, C vs Lean, 0 mismatches. |
| `make tir-diff` | 3240 C classification vectors (10 widths × 9 filters × 3 edge modes × 2 registrations × 3 scales × 2 sigmas), 0 mismatches; `make resize-c11-gate` and `make resize-test` green (777 tests). |
| `make lean-diff-all` | All 80 discovered `*-diff` targets passed sequentially with zero mismatches. |
| `make lean-status` | `lean/status.py` reports 430 Lean source files, 88,864 lines and 2,367 source-level theorem/lemma declarations; 120 differential targets are discovered by the Makefile. The theorem/axiom audit remains a separate `make lean-axiom-check` run. |
| `make lean-tools lean-axiom-check` | Full build passed; 6,883 first-party theorems (EXR + ExrMath + Texcomp + Tocio + Tir + Math), 230 with bit-vector certificate dependencies, 95 with approved native checks; no unexpected axioms. |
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
| `make tocio-walk-budget-test` | Shared C and Lean walk budget agrees immediately below, at and above 100000 steps for nested groups, looks and display views. Successful model computations cannot increase the remaining budget. |
| `make tocio-aces2-gamut-diff` | Nine configurations compare corner arrays, merged hues, and every hue, cusp and upper-hull gamma entry bit-exactly. |
| `make tocio-aces2-reach-sweep` | All 60000 reach searches for permitted integer peaks (1–10000) match Lean and the production C helper; maximum 23 iterations on the checked build. This finite check does not prove a Float32 termination invariant. |
| `Math/F32ULPAnalytic.lean` | The ideal rounded-real exponential polynomial has error below 1e-14 on the reduced interval and relative error below 2e-14 after exact positive scaling. IEEE operation, range-reduction and final-narrowing bridges remain open. |
| `make tocio-clf-diff` | 531 CLF cases with pixel evaluation for all seven ACES 2.0 names. Errors, op contents and modelled pixels match C exactly. |
| `make tocio-inverse3d-diff` | Six 48³ inverse grids, C vs Lean domains, interpolation, all 1,990,656 channel values and applied pixels bit-exact. Three have OpenColorIO reference pixels (2e-3). |
| `make tocio-csp-diff` | 74 CSP LUT lines, C vs Lean exact. |
| `make tocio-config-diff` | 16 OCIO configs re-parsed by `Tocio.ConfigQuery`: colorspace enumeration, name/alias lookup order (scene then display section), family/encoding/isdata, display-section membership through role resolution, transform-attribute priority + invert flags (`to/from_reference`, `to/from_scene_reference`, `to/from_display_reference`), display/view/look/view-transform enumeration, `toc_cfg_view_looks` comma/space tokenization (trailing spaces preserved), default-view-transform fallback, and active displays/views; 0 mismatches. |
| `make tocio-glsl-diff` | 8 GLSL shaders across ES3.0/330/Vulkan450 (version headers, Vulkan sampler bindings, matrix/range/exponent/log/exp-linear/CDL, 1D/3D LUT texture sampling, HSV/XYZ/PQ/HLG/REC2100/RedMod/GamutComp13 helpers) plus 8 MSL sources: generated text and LUT texture descriptors identical to the C. |
| `make tocio-codegen-diff` | 12 op lists through the AOT-C emitter (matrix/ranges/exponents/exp-linear/log/CDL forward+inverse, 1D and 3D LUTs with embedded arrays, fixed-function styles including the ACES/HSV/XYZ/PQ/HLG helpers incl. GamutComp13's codegen-time pow scale, REC2100, log-camera, empty lists, hex-float edges -0.0/subnormal/inf/nan, custom and invalid function names); generated sources byte-identical to the C. |
| `make tocio-proc-diff` | 833 processor queries, 2010 op recipes and 138 config verdicts. Includes a two-stage ACES 2.0 CLF file loaded through FileTransform. |
| `make tocio-yaml-diff` | 48 YAML documents (quote-aware comments, quoted/escaped scalars, flow seqs/maps, block scalars `\|`/`>`, `---`/`...`, tab-indent/anchor/alias/trailing-content errors, 30-level nesting, 200-level depth-cap failure, and `!<Tag>` handling: block/value tags, tag-only lines, tag+inline-flow line consumption, unterminated tags, nested-tag overwrite, tag-text dump escaping, double tags, tabs after a tag, tags inside flow text) re-parsed by `Tocio/YamlEngine`; canonical tree dumps (including `<tag>` prefixes) byte-identical to the C. |
| `make codec-diff` | 8192 comparisons across seven seeds and both libdeflate/in-tree backends; zero failures. Includes PIZ primitives, frequency tables, malformed/lenient packets and whole blocks. |
| `make lean-validation-test` | 20 tests, two optional skips; all executed tests passed. Includes gate negative controls and axiom-audit rejection tests. |
| `make lean-diff` | 126 structural files checked; zero disagreements. |
| `make lean-gen-check` | Committed generated fixtures current. |
| `ASAN_OPTIONS=detect_leaks=0 make THREADS=1 lean-validation-sanitize` | All 8192 codec comparisons and the 20-test regression suite passed, with two optional skips. ASan, UBSan and float-cast-overflow instrumentation enabled. |
| `make lib c11-gate` | Library build and strict pure-C11 gate passed. |
| `make c11-gate test-c safe-c-check safe-c-check-threads fuzz-corpus safe-c-fuzz-corpus spectral-diff` (2026-12-18) | Strict pure-C11 and both Safe C gates passed; 409/409 unit checks (including the new polarised, odd-size, bit-depth-extreme, malformed-metadata and band-cap Fourier cases), 9676/9676 streaming/hardening checks, and 92/92 corpus files replayed with no crash or sanitizer error, including the strict Safe C fuzz binary. |
| `make viewer-build viewer-smoke` with `VIEWER_REQUIRE_BROWSER=1` (2026-12-18) | Rebuilt both WASM modules from current sources and ran headless Chrome: all seven ColorChecker samples, the lazy JPEG XL transcode, HALF/full-float switching, and the polarised fixture's four Stokes + DoP views passed. |
| `make zstd-diff` (2026-12-18) | 80 flat-layout C vectors covering mixed HALF/FLOAT sampling, delta coding, byte-plane transpose, segment framing and header bytes: C vs Lean header, encode and decode 0 mismatches. |
| `make zstd-layout-diff` (2026-12-18) | 100 extended ZSTD layout C vectors: 60 arbitrary x/y origin + per-channel sampling flat layouts, 24 deep per-line count layouts, 12 deep cumulative-table layouts, 4 deep count-table layouts; 0 mismatches. |
| `make zstd-payload-diff` (2026-12-19) | 271 ZSTD payload-internal records vs system libzstd: 192 synthetic header flag/value combinations (single/FCS/DID/checksum matrix and corner FCS/dict values), 32 real libzstd compressed frame headers, 8 explicit reserved/bad-magic/short header rejects, 11 raw/RLE single/multi-block frames, 16 compressed type-2 blocks with raw/RLE literals and zero sequences (size formats 0/1/2/3, sizes 0..5000, zero-sequence forms `00`/`80 00`), and 12 malformed frames rejected by both; 0 mismatches. |
| `make zstd-huff-diff` (2026-12-19) | 245 ZSTD Huffman tree-description records vs nanozstd `nz_huf_read_tree`/`nz_huf_build`: 152 direct-weight records (valid random/structured weights across table logs 2..10, nibble packing/zeros/trailing bytes, random and explicit malformed cases) plus 93 FSE-compressed-weight records (60 valid tree descriptions with FSE count/table and reverse bitstream weight decoding, 30 rejected random FSE descriptions, 3 explicit malformed FSE cases); consumed bytes, max bits and every active canonical table entry match exactly, 0 mismatches. |
| `make zstd-fse-diff` (2026-12-19) | 375 ZSTD FSE records vs nanozstd `nz_read_ncount`/`nz_fse_build_dtable`: 110 randomized valid normalized-count bitstreams (with decoded counts, max symbol, table log and followed by FSE table build records), 90 rejected bitstreams, 5 structured normalized-count arrays (fast and low-probability spread) and 60 random normalized-count arrays classified as table success/reject; positions, normalized counts and all table entries exact, 0 mismatches. |
| `make zstd-huf-stream-diff` (2026-12-19) | 260 ZSTD Huffman single-stream vectors vs nanozstd `nz_huf_run`: valid direct and FSE-compressed trees, 1..24-byte reverse bitstreams, symbol counts 0..8, normal decode, short-stream overflow and invalid end-marker cases; decoded symbols and remaining bit positions exact, 0 mismatches. |
| `make zstd-huf-frame-diff` (2026-12-19) | 18 ZSTD compressed-block vectors built by nanozstd encoder and decoded by nanozstd vs Lean `decodeRawRleFrame`: 6 single-stream Huffman-literal blocks (sizes 32..1000), 7 four-stream Huffman-literal blocks (sizes 1024..4096 covering seg/rest split edge sizes), and 5 malformed compressed-Huffman frames (truncated stream, nonzero sequence count, corrupted header, treeless type-3 without prior tree, cleared end marker); 0 mismatches. |
| `make zstd-seq-diff` (2026-12-19) | 21 ZSTD nonzero-sequence/full-frame vectors vs nanozstd decode: 13 single-block frames (sizes 128..12000; LL/OF/ML table modes 0/1/2; raw/RLE/single-stream Huffman literals; RLE/predefined/FSE sequence tables), 2 four-stream Huffman literal frames with sequences (2000 and 6000 bytes), 1 17000-byte two-block frame with cross-block state, 1 treeless literal (type 3) two-block frame, 1 two-block RLE-table + repeat-mode-3 frame, and 3 malformed rejects (truncated frame, bad modes/reserved bits, trailing byte); outputs exact, 0 mismatches. |
| `make spectral-fourier-diff` (2026-12-18) | 22 C-vs-Lean admission/guard vectors covering dc/AC/sub-sample parameters, spectrum types, wavelength ordering/range, and the 513-band limit: 0 mismatches. |
| `make spectral-fourier-transform-diff` (2026-12-18) | 11 C-vs-Lean numerical Fourier vectors covering FLOAT and HALF DC storage, lossless emissive/polarised transforms, 2-band edge, 14/12/10/8-bit quantisation, non-constant sigmoid curves, 2x2 subsampling and odd-size fallback; tolerance 1e-3, 0 mismatches (max reported 71.5 x1e-6). |
| `make spectral-transcend-diff` (2026-12-18) | 34 C-vs-Lean spectral transcendental core vectors (`sin_small`, `cos_small`, `exp_poly` Horner evaluations, `sincos64` reduced argument and quadrant-selected sin/cos as binary64 bit patterns, including ±π/2, ±π, ±2π, ±5, ±10, ±100, ±1000 inputs): 0 mismatches. Real truncation/range-reduction/rounding bounds are proved in `Exr/SpectralTranscend.lean`. |
| `make spectral-round-diff` (2026-12-19) | 907 vectors: 33 C compiler literal bit patterns (sin/cos/exp Taylor coefficients, Cody-Waite π/2 hi/lo, 2/π) vs Lean `Float.toBits`, 14 packed binary64 unpacks (signed zeros, min/max subnormals, min normal, ±1, π, and Fourier constants) field-checked against Lean `UnpackedFloat.unpack`, 60 Lean extended-mantissa nearest-even rounds vs a C integer oracle, 316 finite C hardware binary64 divisions (normal/subnormal/signed mixed operand grid plus 120 deterministic moderate-exponent pairs) pack-bit-checked against Lean `UnpackedFloat.div`, and 484 mixed special/finite C hardware binary64 +,-,*,/ operations over {±0, ±inf, qNaN, ±1, 2, ±min-subnormal, max-finite} pack-bit-checked against `Float.Model` ops (with NaN canonicalized); references the proved concrete `RoundNearest (2^-53)`, fixed-point, mul/add/sub, arbitrary-accuracy rounding, division error and packed special-value theorems; 0 mismatches. |
| `make jxl-diff` (2026-12-18) | 24 C-vs-Lean lossless JPEG XL chunk vectors covering UINT/HALF/FLOAT, mantissa keep bits 0/1/5/9/10/22/23/24, TJXL header framing, stream segmentation, decoded sample rounding, payload length and rounding idempotence: 0 mismatches. |
| `make jxl-codestream-diff` (2026-12-19) | 24 JPEG XL container extraction vectors vs nanojpxl C `nj_open_stream`/`nj_join_stream`: bare codestreams (full/empty), short/empty/bad-signature/signature-only rejects, single `jxlc` (normal/empty/`size=0`/extended 64-bit), single `jxlp` skip-index (normal/empty), metadata boxes before/between/after, multi-box `jxlp`+`jxlc` concatenation, extended/zero multi-box, oversized size clamping, truncated extended header after a valid box, and malformed size/`jxlp`/metadata-only rejects; 0 mismatches. |
| `make jxl-bits-diff` (2026-12-19) | 552 JPEG XL bit/header vectors vs nanojpxl C: U32 selector/width matrix (all 4 selectors, random 0..30-bit widths) + 48 random, U64 selectors 0..2 + selector-3 0..7 continuation loops with 60-bit terminal + 48 random, size headers covering div8 × all 8 ratios × all 4 U32 selectors (two samples each) + 64 random streams; value and bit-position/count exact on every record, 0 mismatches. |
| `make jxl-entropy-diff` (2026-12-19) | 2380 JPEG XL entropy vectors vs nanojpxl C: 309 integer-config parses (281 valid, 28 rejects), 300 `nj_read_uint` token expansions, 125 `pfx_build` tables (56 valid entry-for-entry, 69 rejects), 150 `pfx_read` decodes, 256 `pfx_parse_simple` headers (154 valid, 102 rejects), 156 full `pfx_parse` headers (42 valid simple/complex incl. single-symbol clh and 16/17 repeat headers with exact tables, 114 rejects/truncations), 205 `ans_read_u8`, 174 `ans_read_prefix`, 435 `ans_parse` distributions (379 valid with exact alias buckets covering two-symbol/single/flat/complex incl. repeat markers and omit-position reconstruction, 56 rejected), and 270 `nj_ans_read_symbol` decodes (symbol/new state/bit position exact); 0 mismatches. |
| `make jxl-modular-diff` (2026-12-19) | 655 JPEG XL modular header vectors vs nanojpxl C: 160 weighted-predictor headers (default shortcut and 11 custom 5/4-bit fields, field values and bit counts exact) and 495 modular stream headers (223 valid headers with global-tree flag/weighted-predictor/0..4 palette transform descriptors exact, 209 unsupported rejects for transform count/type/fields, 63 corrupt rejects for bad predictors and truncated streams including every sampled cut of a valid 4-transform header); 0 mismatches. |
| `make jxl-stream-diff` (2026-12-19) | 792 JPEG XL entropy-init-header vectors vs nanojpxl `nj_dec_init`: 410 valid headers (138 prefix-code including complex headers, 80 ANS, 96 top-level compressed/MTF context-map headers across nd 2..5 with MTF on/off, 96 nested compressed/direct sub-decoder map headers across nd 3..5 with top/sub MTF and direct/compressed combinations) compared via canonical serialization of LZ77 config, clusters, per-cluster integer configs, prefix tables (`root/sub` entries exact) or ANS buckets; 382 rejects (forbidden-LZ77 sub-branches, nested direct/compressed holes, hole after MTF/no-MTF, direct-cluster hole, prefix count >32768, duplicate-symbol prefix histogram, equal-symbol ANS distributions, bad cluster configs, random malformed streams and truncations); 0 mismatches. |
| `make jxl-image-diff` (2026-12-19) | 703 JPEG XL image/frame header vectors vs nanojpxl C: 374 image headers (116 valid with width/height/sample type/bit count exact, 56 unsupported profile rejects, 202 corrupt including signature/truncation/random streams) and 329 modular frame headers (93 valid with group shift/bit count exact including name skips and extensions, 231 unsupported rejects, 5 corrupt including oversized extension, truncations and random streams); 0 mismatches. |
| `make jxl-toc-diff` (2026-12-20) | 1120 JPEG XL TOC vectors vs nanojpxl C: 953 `nj_read_toc` records (515 valid identity, prefix-permutation, ANS-state-permutation and LZ77-coded permutation TOCs with exact offsets/lengths, 438 rejects; 154 LZ77-enabled permutation headers, 108 accepted and 46 rejected, with copy history spanning the end value and Lehmer code, pending copies at finalize, copy-before-history, copied out-of-range entries and truncations; covering count >65536, nonzero alignment padding, invalid Lehmer entries/end length, wrong ANS final state, truncated headers and random streams) and 167 `nj_enter_section` records (72 unchanged single/empty TOC, 27 valid range selection, 68 out-of-bounds/index corrupt); 0 mismatches. |
| `make jxl-decode-diff` (2026-12-19) | 168 JPEG XL decoder-runtime vectors vs nanojpxl C: 159 valid runs comparing every decoded value and consumed bit position across normal token reads, token extra bits, LZ77 back-copies, multiple LZ runs, special distance-table multipliers 1..5, plus 9 rejects from truncations; 0 mismatches. |
| `make jxl-ma-diff` (2026-12-19) | 544 JPEG XL modular MA-tree vectors vs nanojpxl C: 163 `nj_ma_config_read` records (71 valid trees comparing canonical serialization of raw nodes/leaves/root/clusters/nflat, 92 rejects covering node limits, property >256/predictor >13/mul-log >30 via symbol 300, malformed/cyclic tree validation and truncations), 71 `ma_flatten` flat-table records compared entry-for-entry, 142 `ma_get_leaf` random property-cache lookups, and 168 full `ma_get_leaf` lookups with extra-property trees (properties 16/17) and random previous-channel contexts (0..5 mappings, 1..4 channels, edge/out-of-range positions, int32 extremes) compared via canonical leaf serialization; 0 mismatches. |
| `make jxl-predict-diff` (2026-12-19) | 154 JPEG XL modular predictor vectors vs nanojpxl C: deterministic 3×3 grids for every predictor 0..13 plus 140 random width/height/sample grids (widths 1..12, heights 1..7), comparing every predicted int32 sample after `props_compute` + `predict_sample` + `pred_record`; 0 mismatches. |
| `make jxl-palette-diff` (2026-12-19) | 340 JPEG XL modular palette-inverse vectors vs nanojpxl C: 80 fast clamp-path grids, 120 general non-SC grids across predictors 0..13 excluding self-correcting, and 140 self-correcting (predictor 6) grids with default/custom/zero weighted-predictor headers, depths 16/24, varied colours/deltas/table widths/strides and negative/far-out-of-range/int32-extreme indices, preserving stride tails; every output int32 sample exact, 0 mismatches. |
| `make jxl-weight-diff` (2026-12-19) | 530 JPEG XL modular weighted/self-correcting predictor vectors vs nanojpxl C: 120 direct `sc_weight_one` cases (small threshold edges, 0xffffffff, random errors/weights), 140 arbitrary-state `sc_predict` cases (fast-path equal neighbours/default/custom headers and random errors), 180 arbitrary-state `sc_record` cases (row wrap, width 1, first row, mid-row updates and 32-bit error truncation), and 90 full weighted predictor grids (widths 1..8, heights 1..5, predictors 0..13, default/custom headers) comparing every predicted int32 sample; full serialized state and all int64/int32 result fields exact, 0 mismatches. |
| `make jxl-props-diff` (2026-12-19) | 380 JPEG XL modular property vectors vs nanojpxl C: 60 non-weighted and 80 weighted predictor grids (widths 1..6, heights 1..5) comparing every 16-word property cache, `has_sc` flag and self-correcting result (prediction/max_error/subpred) after `props_compute`, including INT32_MIN/MAX samples and random channel/stream ids; plus 240 direct `props_get_extra` contexts with 1..6 channels, 0..5 previous mappings, varied strides/dimensions and x/y edge/out-of-range cases covering all four property forms; 0 mismatches. |
| `make jxl-channel-diff` (2026-12-19) | 102 JPEG XL modular channel-decode vectors vs nanojpxl C: 90 valid `nj_decode_channels` cases over 9 tree shapes (property0 channel, property1 stream, property2 y, property9 saturated gradient, property15 weighted + self-correcting/north leaves, weighted non-neighbour property0, extra-channel property16, single leaf, 3-leaf nested tree), 1..3 clusters, 1..3 channels with stride tails, default/custom/zero weighted headers and varied predictors/multipliers/offsets; plus 12 truncated-payload rejects. Compares final channel data blobs and OK/CORRUPT status; 0 mismatches. |
| `make jxl-transforms-diff` (2026-12-19) | 124 JPEG XL modular palette-transform-chain vectors vs nanojpxl C: 100 valid `nj_invert_transforms` cases with 0..4 transforms over 1..5 channels, stride tails, random/default/zero weighted headers, depths 16/24, predictors 0..13, int32-extreme table/index data and extra untouched channels; plus 24 insufficient-channel rejects. Compares final channel stack and output channel blob/status; 0 mismatches. |
| `make jxl-rle-diff` (2026-12-19) | 230 JPEG XL gradient/RLE fast-path vectors vs nanojpxl C: 70 parsed-header `nj_dec_is_rle` cases (no-LZ true; LZ cluster kinds single1/single0/four-symbol/split1 with zero/nonzero distance multipliers), 4 manual no-prefix/non-LZ predicate cases, and 156 `nj_dec_gradient` cases (50 no-LZ +70 LZ copy-token sequences, inherited state, 0/large multipliers, stride tails) plus 10 copy-before-decoded rejects, 10 out-of-range-cluster rejects and 16 truncated-payload rejects. Compares state, final bit position, output channel blob and status; 0 mismatches. |
| `make jxl-wpfast-diff` (2026-12-19) | 316 JPEG XL weighted fast-path vectors vs nanojpxl C: 140 manual-tree `wp_fast_range`/`wp_fill` cases (52 valid ranges with exact LUTs; 88 invalid predictors/properties/out-of-range values/spread>=32768/empty-tree cases) and 176 parsed MA-config `wp_channel` cases: 100 OK single-symbol (34 LUT, 66 tree-walk, 44 saturated), 48 OK multi-symbol (18 LUT, 30 tree-walk, 25 saturated) over two-symbol non-power-of-two alias-bucket and flat distributions with split_exp 3/4/5 configs exercising ANS state refills and clustered `readUint` extra bits, plus 28 single/multi-symbol payload-truncated low-state rejects. Compares LUTs, state, final bit position, channel blob and status; 0 mismatches. |
| `make jxl-vardct-diff` (2026-12-20) | 1093 JPEG XL VarDCT vectors vs nanojpxl C: 27 transform descriptors, 13 natural-order tables (full-entry rolling hash + samples), 60 quantizer headers, 60 LF colour-correlation headers (incl. f16 subnormal/normal/signed-zero/invalid-exponent bits), 68 HF block-context headers (48 OK default/custom up to bsize=64; 20 rejects bsize>64/hole/truncation), 115 HF pass headers (97 OK: 25 used_orders=0, 12 permuted-order masks {1,2,3,0x1F,0x7F,0x8F} with identity single-symbol prefix permutations, 48 non-identity permutations from hand-built multi-symbol prefix streams (16 without LZ77, 32 LZ77-enabled with copy history spanning permutations and orders) and 12 pass headers captured from the frame decoder on the embedded libjxl files, including LZ77-coded orders; exact distribution-header metadata, bit position and full active order tables hashed/sampled; 18 rejects: truncated perm/dist init, 495×presets×clusters overflow and 6 truncations of a captured header), 60 HF varblock-metadata headers (36 OK over 1..4 block grids with upsampling, multi-block varblocks and 4-channel modular decode, comparing CFL factors and block-info table; 24 rejects nb_blocks>grid, multi-block with chroma upsampling, invalid descriptor dct_select, invalid EPF sharpness and truncated stream), and 37 dequantization-header records (33 OK: 1 mode-7 raw matrix over three 8×8 modular channels with f16 denominator and captured raw data, 1 all_default, 1 all-mode-0, 6 mixed default/explicit, and 24 modes-1..6 across all 17 slots with exact per-slot encoding lists; 4 rejects for invalid mode at disallowed matrix index), 41 mode-5 (AFV) materialization records (1 fixed and 40 random valid f16 parameter sets: 32 full 8×8 matrices plus transposes bit-exact, 8 rejected by a non-positive band or element validation), materialization records for mode 1 and mode 2 with f16 fixed inputs, and three mode-7 raw channels times power-of-two denominators −1, −2, −0.5, comparing the full 8×8 matrix and its transpose bit-exactly), and 9 HF-preset bit-width records against C `nj_bitlen`, plus the two 63-entry coefficient context tables, 80 sampled coefficient contexts, 80 signed coefficient unpacks (C `nj_unpack_signed`, also cross-checked against the HF inline bit expression), 89 coefficient accumulations against the C `NJ_COEFF_ADD` macro, 9 full HF coefficient writes (`writeHfCoeff` over prefix-coded distributions for DCT8/DCT2/DCT4/DCT16/DCT32/DCT4X8/DCT64 with shift and discard variants, comparing status, bit position, nonzero mask and all output plane bits), 12 exact DCT2 butterfly transforms (`transform_dct2` on integer blocks, bit-exact because the stage has no multiplications), 12 exact Hornuss transforms (2^16-scaled integer model compared as exact rationals against C float bits), 36 binary32 DCT4 vectors (`dct4Inv`, `dct1d4Inv`, `dct2d4Inv`), 12 8×4 inverse 2D DCT vectors (`dct1d8Inv`, `dct2d8x4Inv`), 16 `transformDct4x8` vectors (both transposed variants), 16 AFV vectors (all four flips), 10 full 8×8 inverse 2D DCT vectors 10 LF-only 8×8 vectors, 12 16×16 and 8 32×32 vectors (full and LF-only, exercising the general `dct_1d` recursion with `sec_half_big`), 3 EPF-enabled HF metadata records (binary32 sigma plane from quant_mul/global scale/hf_mul/sharp LUT compared bit-exactly), 10 EPF pass records (`epfPassImpl` over steps 0/1/2 with mirrored borders and zero/nonzero sigma), 12 full EPF apply records (`applyEpf` ring pipeline over 1..3 iterations including gray mode), 9 dequantization records (`dequantVarblock` over DCT8/DCT2/DCT16 with random coefficients, matrices and bias parameters), 28 chroma-from-luma records (`cflLf` and `cflHf` with random factors, 64-column runs and skip flags, including 12 `E7` wide/tall groups with `gw > 64`, two tile rows and correlation-map stride > 1), and 15 end-to-end `PX` frame decodes including three progressive three-pass frames, grayscale sizes not a multiple of 8, EPF/gaborish on and off, and two frames whose coefficient-order permutations are LZ77-coded, all compared bit-exactly against C via Lean `Float32`; 0 mismatches. |
| `make jxl-channels-full-diff` (2026-12-19) | 170 JPEG XL modular top-level channel-dispatch vectors vs nanojpxl C: 40 RLE gradient fast-path, 40 weighted LUT, 40 weighted tree-walk, 20 weighted bad-final-ANS-state rejects and 30 generic-path cases over 1..3 channels with stride tails and default/custom/zero weighted headers. Compares final channel blobs, decoder state, final bit position and status; 0 mismatches. |
| `make jxl-plain-diff` (2026-12-19) | 186 JPEG XL modular plain-stream decode vectors vs nanojpxl C: 128 OK cases across local generic/RLE/weighted-LUT/weighted-tree, global prefix/weighted trees and zero-sample channels; 30 UNSUPPORTED cases (transform count, bad transform fields, >5 channels); 28 CORRUPT cases (missing global tree, invalid predictor, truncated header and corrupt local tree). Compares final channel blobs, decoder state, final bit position and status; 0 mismatches. |
| `make jxl-stream-setup-diff` (2026-12-19) | 108 JPEG XL modular stream-setup/chain vectors vs nanojpxl C: 48 `nj_stream_setup` cases (18 local, 14 global, 8 missing-global CORRUPT, 8 oversized-transform UNSUPPORTED; compares serialized header, channel stack, local MA config and bit position) plus 60 full setup→`nj_decode_stream`→`nj_invert_transforms` chains over 0..4 transforms with prefix/RLE/weighted local and prefix global trees (compares final channel stack, output channel blob, decoder state and bit position); 0 mismatches. |
| `make jxl-lossy-diff` (2026-12-18) | 6 C-vs-Lean lossy JPEG XL v3 chunk vectors (R/G/B and Y selection, mixed ptypes, y-subsampled non-colour streams, body versions 1 and 2): header/selection/framing 0 mismatches; skipped cleanly without libjxl. |
| `make piz-fast-diff` (2026-12-18) | 5 C-vs-Lean full 16384-entry PIZ fast-table vectors (complete profiles, sparse zeros, and a long-code chain with a zero lookup fallback): 0 mismatches. |
| `make zstd-diff` composition proof (2026-12-18) | `decodeInner_encodeInner` proved in `Exr/ZstdExr.lean` via `splitRows_fit/flatten`, `encodeSegs_counts`, `decodeRows_encodeSegs`; 80/80 vectors still pass. |
| `make deflate-fast-diff` (2026-12-18) | 76 C-vs-Lean DEFLATE fast vectors: 7 15-bit table profiles (hash + valid/invalid counts over all 32768 prefixes after `dfl_build`/subtable resolution), 3 streams above the fast-loop margins, 2 malformed fast-path rejection streams and 64 physical bit-buffer refill/consume transitions; 0 mismatches. `Exr/DeflateFast.lean` proves table lookup, fast-step/handoff and failed-run rejection equivalence under `ValidCodeLengths`; `Exr/DeflateFastBits.lean` proves refill/consume preserve the 64-bit stream window and match exact cursor bits/extra extraction, and derives the entry window from `br_fill` + 3-bit header consumption. |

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
- The OpenEXR ZSTD chunk wrapper (`exr_zstd_exr.c`) is modelled in
  `Exr/ZstdExr.lean` with proved header round trips, delta coding, byte-plane
  transposes, and 16/32-bit segment framing; `make zstd-diff` checks 80 C
  vectors end to end. Payload-internal frame header parsing, raw/RLE block
  framing, literals-section headers and zero-sequence compressed blocks with
  raw/RLE literals are modelled and proved in `Exr/ZstdPayload.lean`
  (frame-header and block-header parse/emit round trips, raw/RLE block/frame
  decoders, `parseLiteralsHeader`/`decodeCompressedZeroSeq`, malformed
  rejection) and bit-exactly gated against libzstd by
  `make zstd-payload-diff` (271 records). Huffman tree descriptions (direct
  and FSE-compressed weights) and the canonical table builder are modelled and
  proved in `Exr/ZstdHuff.lean` and gated entry-for-entry against nanozstd
  `nz_huf_read_tree`/`nz_huf_build` by `make zstd-huff-diff` (245 records).
  FSE normalized-count parsing and decoding-table construction are modelled
  and proved in `Exr/ZstdFse.lean` and gated against
  `nz_read_ncount`/`nz_fse_build_dtable` by `make zstd-fse-diff` (375
  records). The single-stream Huffman literal decoder is modelled and proved
  in `Exr/ZstdHuff.lean` (`decodeHufStream`) and gated against `nz_huf_run`
  by `make zstd-huf-stream-diff` (260 records). Single-stream and four-stream
  Huffman literal framing is integrated into compressed type-2 blocks with
  zero sequences in `Exr/ZstdPayload.lean` and gated against nanozstd decode
  by `make zstd-huf-frame-diff` (18 records). Nonzero sequence decoding,
  treeless literal sections, sequence-table modes (predefined/RLE/FSE/repeat),
  repeat offsets, match copy, cross-block state and full frame block assembly
  are modelled in `Exr/ZstdSeq.lean` and gated against nanozstd decode by
  `make zstd-seq-diff` (21 records). The XXH64 checksum value remains opaque
  to the main TinyEXR model (`decodeSeqFrame` rejects checksum-flagged
  frames); dictionary-ID frames remain unsupported as in nanozstd. The
  standalone nanozstd Lean package separately models compressed frames
  against vectors.
  The flat row-level inner-stream composition theorem `decodeInner_encodeInner`
  is proved.
  `Exr/SpectralFourier.lean` models the spectral Fourier admission/resource
  guards (parameter/type/wavelength validation, the 512-band basis cap, and
  the output+scratch byte budget), checked by `make spectral-fourier-diff`
  (22 vectors). `Exr/SpectralFourierTransform.lean` is an executable Float
  numerical oracle for the Fourier moments/basis inverse/normalisation/
  quantisation/subsampling/reconstruction pipeline, tolerance-gated by
  `make spectral-fourier-transform-diff` (11 C vectors, max abs error printed);
  it is not a bit-exact IEEE-754 proof; HALF DC storage is modelled, while
  `Exr/SpectralTranscend.lean` proves real truncation bounds for the exact
  `sin_small`/`cos_small`/`exp_poly` Horner polynomials, the Cody-Waite
  constant/reduced-argument error, quadrant identities, a combined
  range-reduction+truncation bound, and abstract `RoundNearest` binary64
  rounding bounds for rounded-input/rounded-coefficient Horner evaluations,
  the four Cody-Waite arithmetic operations, and the complete
  `sin_small`/`cos_small` operation chains including squaring and final
  multiply-add. The end-to-end theorem
  `codyWaite_sincosSmall_binary64_error` composes all these stages with
  polynomial Lipschitz bounds. The Horner and `sincos64`
  range-reduction/quadrant executable models are bit-matched against C
  (`spectral-transcend-diff`, 34 vectors). `Exr/SpectralRound.lean` provides
  an explicit ideal binary64 rounding function `roundBinary64` (nearest
  multiple of `2^(e-52)` per binade) with proved
  `roundBinary64_roundNearest : RoundNearest (2^-53) roundBinary64` and the
  specialized end-to-end theorem `codyWaite_sincosSmall_roundBinary64_error`;
  the 33 C compiler literal bit patterns for the Fourier coefficients and
  Cody-Waite constants match Lean `Float.toBits` via `spectral-round-diff`.
  It also proves grid fixed points (`roundBinary64_exact_of_binade`,
  `roundBinary64_normal_significand`, `roundBinary64_any_significand` for any
  nonzero significand ≤ 2^53 and both signs), rounding idempotence
  (`roundBinary64_idem`), the unpack mantissa bound
  (`unpack_finite_mantissa_lt`), and `roundBinary64_unpackedValue`: every
  finite/zero value obtained from `Float.Model.unpack` is fixed by
  `roundBinary64` (normals, subnormals and signed zeros). The same gate
  field-checks 14 C packed binary64 unpacks against `UnpackedFloat.unpack`.
  `Exr/FloatModelRound.lean` proves the core extended-mantissa rounding
  theorem: `extendedMantissa_shift_accuracy` classifies the round/sticky bits
  exactly against half an ULP for every mantissa/shift, and
  `extendedMantissa_shift_roundedMantissa_error` proves
  `|roundedMantissa - m/2^n| ≤ 1/2`, and
  `roundWithAccuracy_binary64_exact_no_shift` proves the exact-accuracy
  binary64 no-shift path returns the finite value unchanged (zero error);
  the general theorem `roundWithAccuracy_binary64_exact_eq_shifted` +
  `roundWithAccuracy_binary64_exact_value_error` covers every positive
  mantissa/exponent pair, including the −1074 subnormal clamp and rounded
  `2^53` overflow-normalization to `(2^52, exp64+1)`, proving value
  `signValue * rounded64(m,e) * 2^exp64(m,e)` and half-ULP absolute error
  `(1/2) * 2^exp64(m,e)`; `unpacked_mul_finite_value_error` composes this with
  finite×finite `UnpackedFloat.mul` to give the product value/error bound
  `|y - (sign1*m1*2^e1)*(sign2*m2*2^e2)| ≤ (1/2)*2^exp64(m1*m2,e1+e2)` for
  arbitrary signs and positive significands; `decreaseExponent_value`/`align_value`,
  `round_binary64_value_error`, and signed-Int `normalize_binary64_value_error`
  then yield `unpacked_add_finite_value_error` and `unpacked_sub_finite_value_error`
  for finite×finite `add`/`sub` (aligned signed mantissa `z` at `min e1 e2`,
  error ≤ `normalizeErrorBound z (min e1 e2)`). The general accuracy layer is
  proved by `AccuracyMatches`, `accuracyDelta`,
  `exact_shift_two_eq_ofMantissaAndAccuracy`,
  `ofMantissaAndAccuracy_shift_roundedMantissa_error_real`,
  `roundWithAccuracy_binary64_acc_eq_shifted`,
  `roundWithAccuracy_binary64_real_value_error`, and
  `roundWithAccuracy_zero_value_error`; the division path is closed by
  `accuracyOfFraction_matches`, `divCore_value_relation`,
  `divCore_four_pow52_of_target_gt`, `divCore_target_le_targetExponent`, and
  `unpacked_div_finite_value_error` (the half-ULP quotient bound, including
  the zero-mantissa subnormal underflow/tie branch). Packed special values are
  proved in `unpack_model_{add,sub,mul,div}_*` (NaN absorption, signed
  infinity/zero results and zero×finite/zero÷finite shortcuts),
  `unpacked_{add,sub}_{zero,finite}`, and packed model-level add/sub zero+finite
  shortcuts (`unpack_model_{add,sub}_{zero,finite}`), `packedValue`,
  `packedValue_of_unpack_{zero,inf,nan,finite}`,
  `roundBinary64_packedValue`, `packedValue_fixed`,
  `unpack_pack_finite_roundtrip`, `unpack_finite_bounds`,
  `unpack_pack_of_unpack_model`, `packedValue_pack_unpack`,
  `roundWithAccuracy_binary64_canonical`, `unpack_model_pack_roundWithAccuracy`,
  and `unpack_model_pack_finite_overflow`. The same gate compares
  60 Lean extended-mantissa nearest-even rounds against a C integer oracle,
  316 C hardware binary64 divisions against Lean `UnpackedFloat.div` pack bits,
  and 484 mixed special/finite C hardware +,-,*,/ operations against
  `Float.Model` ops (907 vectors total). The remaining numeric boundary is
  proving canonical-input/result conditions for finite `UnpackedFloat`
  add/sub/mul/div (round/normalize/divCore), hence lifting each finite
  operation result through `Float.Model.pack` (shareable canonical rounding
  output and overflow-to-infinity are proved), plus ideal `roundBinary64`
  equality outside the no-overflow/normal-range/no-tie conditions (proved
  under them for every operation: `unpacked_{mul,add,sub}_pack_eq_roundBinary64`
  and `unpacked_div_pack_eq_roundBinary64'`); literal conversions, packed unpack field semantics,
  the mantissa core, arbitrary-accuracy rounding, finite mul/add/sub/div
  bounds, the inexact-accuracy division path, packed special-value unpack
  semantics, zero+finite model shortcuts, the generic canonical-finite
  pack/unpack roundtrip and canonical roundWithAccuracy pack/overflow behavior
  are proved/gated. `Exr/Jxl.lean` models the lossless JPEG XL EXR framing (TJXL/version
  header, group/plane row layout, 2^22-pixel stream slicing) and mantissa
  rounding, with proved HALF/FLOAT finite/cleared-bit/sign/error-span/idempotence
  laws and payload length/idempotence, checked by `make jxl-diff` (24 vectors).
  `Exr/JxlCodestream.lean` models container codestream extraction (bare
  `ff 0a`, 12-byte BMFF signature, `jxlc`/`jxlp` boxes, index skipping,
  zero/extended/clamped sizes and malformed rejects), with proved bare
  identity, big-endian 32-bit read/emit, signature append and canonical
  `jxlc` round trip; differential-gated against nanojpxl
  `nj_open_stream`/`nj_join_stream` by `make jxl-codestream-diff` (24
  records). The bit reader, U32/U64 integer coding and image size header are
  modelled and proved in `Exr/JxlBits.lean` and bit-exactly gated against
  nanojpxl `nj_br_*`/`nj_read_size` by `make jxl-bits-diff` (552 records).
  Entropy primitive layers (`int_config_parse`, `nj_read_uint`, `pfx_build`,
  `pfx_read`, `pfx_parse_simple`) are modelled in `Exr/JxlEntropy.lean` and
  ANS distribution parsing/bucket construction plus `nj_ans_read_symbol`
  are modelled in `Exr/JxlAns.lean`, gated against `nanojpxl_entropy.c` by
  `make jxl-entropy-diff` (2380 records). The modular stream header and
  weighted-predictor header (including C bit-reader error-latching status
  classification and palette transform descriptors) are modelled in
  `Exr/JxlModular.lean` and gated against `nanojpxl_modular.c` by
  `make jxl-modular-diff` (655 records). The entropy decoder initialization
  header (LZ77 config, direct and compressed/MTF cluster maps with
  sub-decoder dispatch and MTF inverse, per-cluster configs and
  simple/complex-prefix/ANS histograms) is modelled in `Exr/JxlStream.lean`
  and `Exr/JxlFullStream.lean`, and gated against `nj_dec_init` by
  `make jxl-stream-diff` (792 records, including nested compressed/direct
  maps in LZ-enabled sub-decoders), with complex prefix-code headers
  themselves modelled in `Exr/JxlEntropy.lean` (`pfxParseComplex`,
  `pfxParse`) and gated by `make jxl-entropy-diff` (2380 records). Codestream image headers,
  extension skips and modular frame headers are modelled in
  `Exr/JxlImageHeader.lean` and gated against `nanojpxl_decode.c` by
  `make jxl-image-diff` (703 records). TOC layout and section entry are
  modelled in `Exr/JxlToc.lean`, with decoder symbol/permutation and LZ77
  copy/distance runtime execution in `Exr/JxlDecode.lean`, gated against
  `nj_read_toc`/`nj_enter_section` by `make jxl-toc-diff` (1120 records) and
  against `nj_dec_read` by `make jxl-decode-diff` (168 records). The modular
  MA-tree header/config parser is modelled in `Exr/JxlMaTree.lean`, and its
  flattened table build + full property/extra-channel leaf lookup in `Exr/JxlMaFlat.lean`,
  gated by `make jxl-ma-diff` (544 records); non-weighted predictor
  state/value execution is modelled in `Exr/JxlPredictor.lean` and gated by
  `make jxl-predict-diff` (154 records), and palette inverse transforms
  (including self-correcting/weighted predictor path) in `Exr/JxlPalette.lean`,
  gated by `make jxl-palette-diff` (340 records), and weighted/self-correcting
  predictor filters in `Exr/JxlWeighted.lean`, gated by
  `make jxl-weight-diff` (530 records), property-cache / extra-channel
  lookup in `Exr/JxlProps.lean`, gated by `make jxl-props-diff` (380
  records), generic channel payload decoding in `Exr/JxlChannel.lean`,
  gated by `make jxl-channel-diff` (102 records), and palette transform
  chain inversion in `Exr/JxlTransforms.lean`, gated by
  `make jxl-transforms-diff` (124 records), and gradient/RLE fast-path
  helpers in `Exr/JxlRle.lean`, gated by `make jxl-rle-diff` (230 records),
  and the weighted-predictor channel fast path in `Exr/JxlWpFast.lean`,
  gated by `make jxl-wpfast-diff` (316 records, including multi-symbol ANS
  payloads), and top-level channel
  decode dispatch in `Exr/JxlDecodeChannels.lean`, gated by
  `make jxl-channels-full-diff` (170 records), and plain-stream decode
  orchestration in `Exr/JxlPlain.lean`, gated by `make jxl-plain-diff`
  (186 records), and transform stream setup/chain inversion in
  `Exr/JxlStreamSetup.lean`, gated by `make jxl-stream-setup-diff` (108
  records). Multi-symbol ANS fast-path payloads, full image/VarDCT
  orchestration and DCT/VarDCT payload internals remain opaque; C bit-reader
  error states on truncated entropy symbol streams are outside that
  symbol-decode model boundary.
  `Exr/JxlLossy.lean` models lossy version-3 colour selection, header
  validation and non-colour stream framing (body versions 1/2), checked by
  `make jxl-lossy-diff` (6 vectors; libjxl optional, codestream payloads
  remain opaque). The fast PIZ
  short-code table lookup and the DEFLATE semantic fast table/loop steps are
  proved equivalent to their exact decoders (`PizFastTable`, `DeflateFast`),
  including DEFLATE failed-run rejection; physical fast-loop bit-buffer
  refill/consume arithmetic and exact cursor/extra-bit extraction are proved in
  `DeflateFastBits`, including derivation of the entry stream window from
  `br_fill` and the 3-bit header; input-byte availability and write margins
  remain explicit preconditions.
- The browser viewer (`web/viewer/`) has a source rebuild and headless-WASM
  smoke gate covering the spectral band/Fourier/JXL transcode paths, the
  HALF/full-float cache switch, and all four Stokes components plus DoP; this
  is C/JS integration evidence, not a Lean proof.
- Tocio is covered by engine-level differential gates: `make tocio-lean-diff`
  runs C unit tests, op kernels, built-ins, file loaders, the YAML parser,
  config queries, processor builds and generated C, GLSL and Metal checks.
  The CLF checks separate the six large inverse grids from the parser suite.
  Tocio Float/YAML *reasoning* is still partial (kernel
  laws are sampled-grid `native_decide` fixtures; the YAML model's work fuel
  is a generous over-approximation rather than a proved exact bound). The
  float bridge is recorded in `Tocio/FloatBridge.lean`: Lean 4.35 ships an
  exact IEEE-754 model (`Float32.Model`), and the seven `Float32` primitives
  used by the kernels (`+`, `-`, `*`, `/`, unary `-`, `<`, `≤`) are *defined*
  via their model counterparts, so `FloatBridge_proved` discharges
  `FloatBridge` by `rfl` (no axiom, no hypothesis); the projection lemmas
  remain available for transfer proofs. On top of that, `Tocio/FloatModel.lean` states the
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
  the CLF differential also covers `reach_m`. The corner and hull
  searches for `hue_table` and `cusp_*` remain outside the model. Singular-matrix inversion is vectorized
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
  The CLF parser differential covers 531 inputs, including Gamma/Exponent,
  ExposureContrast, FixedFunction and legacy aliases. InverseLUT1D compares
  the baked domain, all RGB entries, applied pixels and failure kinds.
  `Tocio.InverseLut1d.curve_indices` proves valid interpolation indices and
  `resample_length` proves the output size. For InverseLUT3D,
  `Tocio.InverseLut3d.solve_bound` bounds the residual evaluations,
  `grid_bounds` and `seed_bounds` cover red-fastest indexing, and
  `table_length` proves the RGB table size. There is no claim of Newton
  convergence. `Tocio.Aces2Params.layout` proves the stage, direction,
  parameter count, peak checks and chromaticity count on successful lowering.
  All seven ACES 2.0 names have scalar coverage. RGB_TO_JMh_20 and both
  ToneScaleCompress20 directions have bit-exact pixel checks against C.
  `Tocio.Aces2Tone.lookup_pair` proves that the padded lookup selects the
  two adjacent samples on the 360-element ring. The CLF gate compares
  3630 reach values and 4428 tone-scale pixels. Gamut-dependent ACES 2.0
  evaluation has finite C and OpenColorIO comparisons. GradingPrimary
  remains outside this CLF model.
  Loader safety invariants are
  proved for the SPI path (`spi1dVals` collects exactly `want` samples;
  `spiValuesFit` is sound), which is what stops a short sample buffer from
  reaching the stride-3 kernels. The CSP loader (line reader,
  case-insensitive prefixes, Rising-Sun spline preluts, 1D/3D LUTs) is
  total with a C differential gate (74 seeded vectors bit-exact).
- Tocio's YAML 1.1 special floats, `|` look alternatives, `named_transforms`
  and CLF `GradingPrimary` are modelled and differentially checked against C
  and PyOpenColorIO 2.5.2 (see the 2026-12-27 table and
  `sandbox/tocio/tests/VALIDATION.md`). Lean's `Float32`/`Float` operations
  canonicalize NaN sign bits, so a C matrix inversion over a NaN-carrying
  parameter can differ in NaN sign from the Lean model; those cases are
  excluded from the bit-exact vectors. The remaining CLF `Grading*`,
  `Reference` and half-domain LUT1D nodes are UNSUPPORTED, and the closed-form
  ULP / binary64 narrowing bridges remain explicit hypotheses.
- OpenEXR-compatible parser leniencies and C defects exposed by validation are
  documented in [README.md](README.md); keep those records synchronized when
  the executable model or C implementation changes.
