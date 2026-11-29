# Lean formalization plan and current status

- **Repository:** `/mnt/disk01/work/tinyexr`
- **Branch:** `release`
- **Branch:** `release`
- **Status source of truth:** `git log --oneline` and `make lean-status`.
  Static counts are intentionally not duplicated here because they change with
  every proof slice.

## Rules

- Never push without explicit permission. Before pushing, run both `gitleaks`
  and `trufflehog` over `origin/release..HEAD`.
- Do not implement DWAA/DWAB. Do not refactor HTJ2K/JPH internals without the
  owner's coordination. Do not modify legacy `tinyexr.h`.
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

## Remaining proof-level work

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
   the open proof boundary because `Float.toFloat32` is opaque.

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
