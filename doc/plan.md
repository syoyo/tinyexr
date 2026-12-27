# Lean formalization plan and current status

- **Branch:** `release`
- **Status source of truth:** `git log --oneline` and `make lean-status`.
  Static counts are intentionally not duplicated here because they change with
  every proof slice.

## Rules

- Never push without explicit permission. Before pushing, run both `gitleaks`
  and `trufflehog` over `origin/release..HEAD`.
- Do not implement DWAA/DWAB. Do not refactor HTJ2K/JPH internals without the
  owner's coordination.
- C remains pure C11; hostile-input arithmetic uses `exr_mul_ovf`/`exr_add_ovf`;
  SIMD must be bit-identical to scalar and scalar is the source of truth.
- Lean additions must be `sorry`-free, carry the BSD-3-Clause header, and pass
  `make lean-axiom-check`.
- Every executable Lean change needs a C-vs-Lean differential gate with zero
  mismatches and a negative control where practical.
- Keep `lean/README.md` and `lean/VERIFICATION.md` synchronized with the model.

## Completed coverage

- **EXR core:** parser/emitter structure, PXR24, B44/B44A, RLE, ZIP/PIZ, deep
  payload algebra, generated-file validation, reader error/ownership state,
  shared header validation, image-budget and tile-geometry guards.
- **DEFLATE:** stored, fixed and dynamic-Huffman decoding with LZ77 overlap
  copies and zlib framing/Adler validation (`deflate-diff`).
- **HTJ2K/JPH wrapper:** marker sequence, SIZ geometry, profile checks and tile
  counts (`jph-diff`); entropy internals remain separately owned.
- **Tir:** geometry, edge mapping, window tables/measure-fill agreement,
  scalar kernels/converters and streaming state (`tir-diff`,
  `tir-kernel-diff`, `tir-streaming-diff`).
- **Texcomp:** block models plus public image encode/decode drivers for
  BC1/3/4/5/6H/7, ETC2/EAC, ASTC LDR/HDR/UASTC and uni transcodes. Image paths
  are byte-exact against C. Structural proofs cover BC6H/BC7 wire writers and
  byte layouts, BC6H signed fields and candidate monotonicity, BC7 weight
  symmetry, ASTC HDR void extents and float-output image lengths.
- **Tocio:** parser/config/processor lowering, loaders, builtins, scalar/JIT/SIMD
  parity, AOT-C/GLSL/Metal emitters and emitted-statement semantics for the
  modelled op set. The total YAML parser's depth, height and remaining-fuel
  bounds are proved.
- **Shared math:** libm-free fast/accurate/exact scalar math, differential gates
  and ULP sweeps.

## Next work on tocio (2026-12-27)

Completed on top of the 2026-12-26 state (all verified with PyOpenColorIO 2.5.2
golden headers, `make tocio-test`, `tocio-proc-diff`, `tocio-config-diff`,
`tocio-clf-diff`, `lean-check`, and the C/Safe C gates):

1. **Complete, YAML 1.1 special floats.** `toc_yaml_special_float`,
   `Tocio.yamlSpecialF32` / `cfgFloatF32`, OCIO's spellings and transform-level
   bounds; `tests/golden/special_float_golden.h` and processor vectors.
2. **Complete, look alternatives (`a | b`).** `select_looks_option` and
   `Tocio.pChooseLooks`: try the next option on a missing file only;
   `tests/golden/look_alt_golden.h` and processor vectors.
3. **Complete, `named_transforms`.** `toc_cfg_find_named_transform`,
   `toc_config_num_named_transforms`, `Tocio.findNamedTransform`, and
   `ColorSpaceTransform` / `DisplayViewTransform` resolution with aliases;
   `tests/golden/named_transform_golden.h`, config and processor vectors.
4. **Complete, CLF `GradingPrimary`.** `clfGradingPrimary` in C and Lean,
   sharing `toc_lower_grading_primary_values` / `lowerGradingPrimaryValues`;
   `tests/golden/clf_gp_golden.h`, CLF vectors and `ClfCheck` flattening.
5. **Complete, CLF `GradingRGBCurve` / `GradingHueCurve`.** Value-based
   `toc_lower_grading_rgb_values` / `toc_lower_grading_hue_values` and
   `Tocio.Cv.lowerRgbValues` / `lowerHueValues`, `clfGradingCurve` in C and
   Lean, `TOC_OP_CURVE` recipe support in `ClfCheck`,
   `tests/golden/clf_curves_golden.h`, 17 new CLF vectors.
6. **Complete, CLF `GradingTone`.** `toc_lower_grading_tone_values` /
   `Cv.lowerToneValues`, `toc_tone_defaults` / `Cv.toneDefaults`,
   `clfGradingTone` in C and Lean, `tests/golden/clf_tone_golden.h`,
   13 new CLF vectors (572 lines / 0 mismatches).
7. **Complete, ACES 2.0 reach termination, comparator and hue index bounds.**
   `hueIntervalStep_bounds`, `hueIntervalLoop_bounds` and
   `hueIntervalLoop_start_bounds` prove the explicit-fuel hue binary search
   keeps its table indices in `0..361`; `reachSearch_terminates_of_float32`
   proves termination with a concrete binary32 bit-span rank given
   `AddHalfUlpBound` (reduced from `MidpointInterior` by
   `MidpointInterior_of_add_bound`; `BitsMonotone` proved from
   `Float32.toModel` in `Tocio/Float32ModelOrder.lean`);
   `mergeHues_pairwise_of_nonNaN`
   instantiates `merge_sorted` with the five comparator laws proved for
   non-NaN values in `Tocio/Float32OrderKey.lean`.

8. **Complete, CLF `<Reference>`.** Reader-hook resolution through
   `toc_clf_load_r` / `toc_load_lutfile_r` with an 8-level recursion cap,
   `resolveClfRefs` / `loadClfFiles` in Lean, `cfile` records in
   `clf_vectors.c`/`ClfCheck`, `tests/golden/clf_ref_golden.h`, 5 vectors
   (577 lines / 0 mismatches).

9. **Complete, CLF half-domain LUT1D.** `TOC_OP_LUT1D_HALF` with freestanding
   binary32→binary16 truncation + half→float interpolation (`toc_math.c`,
   `toc_lut.c`), `clfLut1dHalf` / `halfMagnitudeFloor` / `halfBitsToF32` /
   `applyLut1dHalfPixel` in Lean, `tests/golden/clf_halfdomain_golden.h`,
   1 new vector with all 65536 entries compared bit-exactly (578 lines / 0).

10. **Complete, CLF `rawHalfs` LUT1D.** `xuints` in `toc_clf.c` and `xbits` /
    `halfBitsToF32` in `Tocio/Clf.lean` decode unsigned binary16 bit patterns;
    `tests/golden/clf_rawhalfs_golden.h` (16 PyOCIO pixels), 2 new differential
    vectors (580 lines / 0 mismatches).

Done in tocio: CLF `hueAdjust="dw3"` (interpreter + Lean model + PyOCIO
goldens) and AOT-C/GLSL/Metal codegen for `TOC_OP_LUT1D_HALF` and
`hueAdjust` (`make tocio-clf-diff`: 583 lines / 0 mismatches).
Done: ACES 2.0 parameter-blob codegen in the Lean model
(`Tocio/Aces2Codegen.lean`, `COp.aces2Full`, `aces2full` vector recipes;
`tocio-codegen-diff` 15 docs / 0 mismatches, `tocio-glsl-diff` 20 docs / 0).
`NarrowBridge` is now available via the single approved axiom
`ExrMath.narrowBridgeAxiom`; JIT LUT1D uses its helper-call fallback
(correct parity, no native LUT1D inlining).

## Next work on tocio (2026-12-26)

At `24345f7`, eight local commits since `973cb2c` extend built-ins, config
parsing, transform composition and CLF loading. The working tree also covers
ExposureContrast, FixedFunction lowering in Lean, Gamma/Exponent and legacy
Function/ACES aliases. The alias support supersedes the refusal at HEAD.
The earlier 80-target run below is historical. See `resume.md` for the
current checks.

1. **Complete, alias validation.** OpenColorIO 2.5.2 fixtures cover canonical
   and legacy forms. Surround requires a numeric gamma.
2. **Complete, InverseLUT1D.** The executable Lean model proves bracket
   bounds and table length. The CLF differential compares every baked bit,
   domains, pixels and failures. Independent OpenColorIO checks use 2e-3.
3. **Complete, InverseLUT3D.** Lean proves the solver iteration bound, grid
   and seed indices, and RGB output size. `make tocio-inverse3d-diff` checks
   six complete tables and the OpenColorIO samples. It runs as part of
   `tocio-lean-diff`. The shorter CLF gate covers malformed and flat inputs.
4. **ACES 2.0 stage lowering is complete.** All seven names have stage,
   direction and scalar checks. `Aces2Params.layout` proves the successful
   parameter contract. RGB_TO_JMh_20 also has pixel parity with C and a
   separate OpenColorIO comparison on 30 pixels.
   **Complete, reach and tone scale.** The CLF gate now checks wrap entries,
   3630 reach values and 4428 pixels across both directions. Independent
   OpenColorIO differences are documented in `sandbox/tocio/tests/VALIDATION.md`.
   **Gamut evaluation implemented.** The hue and cusp tables and upper-hull
   gamma match C across nine configurations. All seven CLF styles now have
   pixel comparisons. Corner and hue rejection paths are modelled.
   The merge ordering theorem is conditional on comparison laws, and the
   hue interval result is bounded to 1..361. `reachSearch_stable` proves that
   extra fuel preserves a successful search, and `reachSearch_terminates_of_rank`
   proves termination given a decreasing rank. The invariant-based version
   requires the rank to decrease only on reachable states. The exhaustive
   `tocio-aces2-reach-sweep` checks all 60000 searches for permitted integer
   peaks, including the production C helper and Lean (maximum 23 iterations).
   Connecting the rank to the exact Float32 operations remains open. The new pixel paths have an
   OpenColorIO comparison across 1492 samples.
5. **Config expansion budget.** `Tocio/WalkBudget.lean` proves the trace
   accounting. Processor recursion now threads one shared budget with a
   type-level nonincrease invariant. `make tocio-walk-budget-test` compares
   C and Lean at the boundary for nested groups, looks and display views.
   Existing processor differential fixtures exercise the refactored model.

For each slice run `make lean-check lean-status` and the affected differential
first. At integration run `make tocio-lean-diff tocio-model-diff
tocio-bounds-diff tocio-codegen-semantics-diff tocio-builtin-check
tocio-validate`. For C changes include the tocio C11, strict Safe C, ABI,
freestanding and strict fuzz corpus gates. Record exact C/Lean mismatches
separately from tolerance-based OpenColorIO comparisons. Run
`make lean-diff-all` before refreshing repository-wide pass claims.

## Earlier proof milestones and remaining boundaries

### Priority 1 — status and documentation hygiene

1. `make lean-status` and `make lean-diff-all` are implemented.
2. `plan.md`, `resume-lean.md`, the README conformance matrix and documented
   boundaries are synchronized with the current model.
3. The full differential matrix is green: all 80 discovered `*-diff` targets
   passed with zero mismatches; `make lean-status` and the C gates were re-run
   for the close-out.

### Priority 2 — proof hardening

Completed initial slices:

1. **Texcomp wire/output contracts:** BC6H writer, tail budget, byte layout,
   signed fields, candidate monotonicity and unconditional per-block/image
   16-byte output for all 25 modes; BC7 writer/packing/weight symmetry;
   ASTC HDR void extents, projection-weight bounds and LSQ length/range
   preservation, generic BC6H 128-bit field-fold budgets and all-mode word
   bounds; float-output image lengths.
2. **Tocio YAML fuel semantics:** `parseTotal_used_le` proves the returned value
   is remaining fuel bounded by the input fuel. A literal total-calls ≤
   branch-local-fuel theorem is not the current semantics; the C-faithful
   engine deliberately keeps an input-size work-fuel over-approximation.
3. **Tocio codegen semantics:** the audit found no additional emitted op path
   outside the proved matrix/range/LUT/exponent/log/CDL/fixed-function set;
   byte-identical text gates remain the C link.
4. **Accurate math correctly-rounded tier:** `log2f`/`exp2f`/`logf`/`powf`
   now use binary64 intermediates and one final binary32 rounding; `expf`
   keeps the binary64 range reduction. `Math/F32ULP.lean` proves metric laws,
   exactness on all 254 normal powers, and `powf(x,1)=x`. Exhaustive practical
   sweeps report at most 1 ULP versus glibc and 0 ULP against the correctly
   rounded oracle at every disagreement; `powf(x,1)` is exact on all positive
   normals. `Math/F32ULP` proves universal ULP metric laws over arbitrary
   mantissas (`bitDist_eq_zero_iff`, `bitDist_lt_pow32`), and
   `Math/F32ULPFinite` proves finite-domain analytic 1-ULP theorems over
   large mantissa grids; a closed-form theorem over the whole domain remains
   the open proof boundary because `Float.toFloat32` is opaque. The exact-real
   degree-16 exponential polynomial is now bounded by 1e-22 over the ideal
   reduced interval in `Math/F32ULPAnalytic.lean`. Binary64 rounding and
   reduction error still need to be connected to the binary32 ULP claim.
   `Math/F64Narrow.lean` now models the binary64-to-binary32 conversion and
   proves representative tie, subnormal, zero and overflow cases. Its runtime
   bridge remains a hypothesis, checked on 110012 conversions by
   `make f64-narrow-diff`. NaN payloads and non-default rounding are excluded.
   A conditional arithmetic bridge now transfers the actual binary64 Horner
   sequence and final conversion to the IEEE model. `make f64-exp-poly-diff`
   compares 10001 polynomial results against C. The analytic remainder now
   composes both with an abstract per-stage error bound and with the existing
   concrete rounded-real Horner bound, including rounded coefficients. The
   latter is below 1e-14 on the reduced interval and below 2e-14 relative
   error after exact positive rescaling. The connection to actual IEEE
   operations, rounded rescaling and final narrowing remains open.

Completed follow-ups (no longer pending): all BC6H mode layouts are wired
through the field-fold/tail budget lemmas, and BC7 candidate swap/normalisation
equivalence is proved at the reconstruction/palette level (including direct
`bc7FillPalette` entry equivalence and per-step packer agreement).

All optional deeper follow-ups from this plan are now complete: strict
field-level BC7 swap idempotence (both alpha paths), whole-palette permutation
theorems, PIZ canonical Huffman construction, the B44 perceptual-table interior
(faithful exp/log kernel model), the full DEFLATE encoder-side LZ77 parse, and
the cost-returning YAML engine with its universal call bound. The only remaining
math-tier follow-up is a closed-form analytic 1-ULP proof over the whole transcendental domain.

### Accepted boundaries

- DWAA/DWAB remain unsupported.
- JPH entropy decoding is separately owned.
- Global LZ77 optimality is false for a greedy parser and is disproved by a
  concrete counterexample; faithful reproduction and replay correctness are
  proved/gated instead.
- B44 interiors are derived from a faithful kernel model, gated byte-for-byte,
  and proved equivalent to the ideal IEEE model on all 65536 half indices;
  a symbolic proof of the C double arithmetic is not claimed.
- Closed-form analytic 1-ULP accuracy bounds for the accurate math tier
  are not formally proved. The complete practical domains are exhaustively
  swept by C gates (all normal `log2f`, all in-range `exp2f`/`expf`, all
  positive-normal `powf(x,1)` and a structured/general `powf` grid); formal
  dyadic exactness and `powf(x,1)=x` are proved.
- The C-faithful YAML engine has no exact total-call metric; its work fuel is
  an input-size over-approximation. The total parser's remaining-fuel bound is
  proved.
- The Lean model is not a proof of C execution semantics; differential and
  sanitizer gates provide the implementation link.
