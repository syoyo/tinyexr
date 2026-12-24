<!--
Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
SPDX-License-Identifier: BSD-3-Clause
-->

# TinyEXR: current state, remaining items and resuming prompt

Updated 2026-12-24. The older checkpoints below this first part are a record; where
they disagree with it, this part is right.

## State

Branch `release` at `0ca891f`, six tocio commits ahead of `origin/release`
(`973cb2c`). **None of them is audited or pushed.**

| Commit | Contents |
|---|---|
| `0bbfcc4` | ADX10/ADX16, Apple Log, Canon Log 2/3 |
| `6677cd1` | the remaining OpenColorIO built-ins, Lean proofs, tocio CI jobs, wrapped flow lists |
| `604929d` | CDL, Range and fixed functions as OpenColorIO writes them; comparison test |
| `72ce6b2` | grading, exposure/contrast, allocation, the last fixed functions |
| `9e44eeb` | numbers that cannot be read are errors |
| `0ca891f` | nested look and display/view transforms, list lengths, scene/display bridge |

Last results, on the content of `0ca891f`:

| Check | Result |
|---|---|
| `tocio-test` with gcc, clang and strict Safe C | 850 pass each |
| `tocio-builtin-check` (interpreter, JIT, C, GLSL, Metal) | 98 built-ins both ways, 163 other rows, all match |
| `tocio-validate` | 377/377 transforms, 3016/3016 samples |
| tocio Lean comparisons, `lean-check`, `lean-axiom-check` | 0 mismatches, pass |
| `tocio-c11-gate`, freestanding (plain and strict), `safe-c-abi-check`, NEON cross-check | pass |
| strict fuzz corpus; 282,173 new fuzz runs | no crash |

TinyEXR's core, texcomp and tir were not changed by these commits, and their suites
were not rerun for them.

## Committed, not audited: the inverse LUT nodes

`de7555d` bakes `InverseLUT1D` / `InverseLUT3D` into a forward `LUT1D` / `LUT3D` op at
load time and follows OpenColorIO's invert rules (its depth heuristic for the 1D
sample count, reversals flattened, a flat end narrowing the domain, the fixed 48^3
grid with the Newton step kept inside the input box). `tests/golden/clf_inv_golden.h`
holds OpenColorIO 2.5.2's answers for eleven CTF fixtures. The strict Safe C gates,
the fuzz corpus and the Lean gates are green on it.

## Work in progress (uncommitted)

The CLF `FixedFunction` node:

- `toc_clf.c` reads `style="RedMod03Fwd"` and an optional `params="0.85 0.03"`
  (OpenColorIO's own style names, compared without case) and pushes the
  fixed-function op a `BuiltinTransform` also produces, so every backend runs it
  unchanged.
- `toc_builtins.c` now has one builder for both paths, `toc_push_fixedfunc`: it
  applies the per-style parameter defaults, the count rules OpenColorIO validates
  (`GamutComp13` seven, `Rec2100Surround` one, every other style none, the ACES 2.0
  styles a peak luminance and chromaticities) and the derived gamma-log / double-log
  parameters. `toc_lower_fixedfunc` (YAML) gathers its values and calls it;
  `toc_ff_style_for_clf` maps OpenColorIO's CTF names to the styles.
- The CTF 1.x `ACES` node is no longer skipped silently: it is UNSUPPORTED, like the
  other process nodes tocio does not implement.
- `scripts/gen_clf_ff_golden.py` writes `tests/golden/clf_ff_golden.h`: 21 CTF
  fixtures (every style family, both directions of each pair, the ACES 2.0 stages, a
  node after a matrix) with OpenColorIO 2.5.2's answer for four pixels each; the unit
  tests compare within 2e-3 and check the refusals.
- The Lean CLF model does not carry the fixed-function op, so `Tocio/Clf.lean`
  reports the node UNSUPPORTED; the boundary is recorded in `lean/README.md`,
  `lean/Tocio/Clf.lean` and `sandbox/tocio/tests/VALIDATION.md`.
- Results, all green: `tocio-c11-gate`, `tocio-freestanding-gate`, `tocio-test` (900
  tests), `tocio-safe-c-check`, `tocio-safe-c-test` (900), `tocio-safe-c-freestanding-gate`,
  `safe-c-abi-check`, `tocio-safe-c-fuzz-corpus`, 6,361 strict fuzz runs over the
  OpenColorIO CTF corpus (no crash), `tocio-clf-diff`, `tocio-lean-diff`,
  `tocio-bounds-diff`, `tocio-builtin-check`, `tocio-validate`, `lean-check`.

## Remaining items

Before a push:
1. Run the AGENTS.md pre-push audit on all six commits, then ask. Approval counts for
   one push only.
2. The push runs the tocio CI jobs (Linux x64 and ARM, macOS) for the first time.
   macOS jobs have been cancelled before for lack of runners; `gh run rerun <id>
   --failed` retries them.

tocio, in the suggested order:
1. **CLF process nodes** that `toc_clf.c` refuses as UNSUPPORTED: `Gamma`,
   `ExposureContrast`, `Function`, the `Grading*` nodes, `Reference` and the CTF 1.x
   `ACES` node; also half-domain LUT1D. (`InverseLUT1D` / `InverseLUT3D` and
   `FixedFunction` are done; see above.) The maths for most others exists, and the
   Lean `ClfOp` list has to gain them for the differential to cover them.
2. **Named transforms**: a config's `named_transforms` are not read, so using one as
   a colorspace or view transform is NOT_FOUND.
3. **Look alternatives** (`a | b`): only the first is used, and a missing file is an
   error. OpenColorIO tries the next one.
4. `.inf` and `.nan` are refused as numbers; OpenColorIO takes them.
5. **Lean**: ACES 2.0 hue tables (its transforms are expanded, not evaluated), the SIMD
   text in generated C, and general rounding bounds. The proofs use exact arithmetic.
   The 100,000-step build limit (`TOC_MAX_WALK_STEPS`) is not modelled.
6. **Never run**: Apple's Metal compiler, a real GPU, real ARM hardware. The shaders
   are run as C++, and glslangValidator accepts the GLSL.

TinyEXR core (all optional): faster HTJ2K entropy decoding (owned separately), tuning
for very small NONE blocks, wider benchmarks. Not formalized: the HTJ2K entropy decoder
and full round trips for compressed deep data. DWA stays unsupported by policy.

texcomp (optional): ASTC LDR trails astcenc-medium by 1.7-4.2 dB on photographs.
BasisLZ and the Basis UASTC wire format are out of scope (`doc/texcomp.md`).

tir: nothing open is known.

## How to work on it

- Every tocio behaviour change goes into the C code, the Lean model
  (`lean/Tocio/`), the vector generators (`test/v3/*_vectors.c`) and the unit tests.
  OpenColorIO's own answer decides; the source is in `sandbox/tocio/ref/OpenColorIO`
  after `make tocio-fetch-ref`, and PyOpenColorIO 2.5.2 regenerates the files in
  `sandbox/tocio/tests/golden/` (`sandbox/tocio/scripts/gen_*_golden.py`).
- The strict gates need `SAFE_C_DIR` set to the installed Safe C toolchain, and
  the NEON one `C_INCLUDE_PATH=/usr/aarch64-linux-gnu/include`. Compile strict early:
  Safe C rejects borrowed strings that come from different owners on different paths,
  so pass config nodes rather than names.
- Never run two `make`s in one `build/`; use a copy of the tree for the strict or
  clang runs. Do not run `make clean`, `lake clean` or `lake update`.

```sh
make tocio-c11-gate tocio-freestanding-gate tocio-test tocio-builtin-check tocio-validate
make tocio-lean-diff lean-check lean-axiom-check
make tocio-model-diff tocio-bounds-diff tocio-codegen-semantics-diff tocio-jit-diff tocio-simd-diff
make tocio-safe-c-check tocio-safe-c-test tocio-safe-c-freestanding-gate safe-c-abi-check
make tocio-safe-c-fuzz-corpus tocio-neon-safe-c-check
make tocio-safe-c-fuzz   # then ./build/toc_fuzz_safec -max_total_time=60 <new dir> <seeds>
```

## Resuming prompt

> Read AGENTS.md and the first part of doc/resume.md, then check `git status` and
> `git log origin/release..HEAD` against it. Continue with the first open tocio item,
> the CLF `InverseLUT1D` and `InverseLUT3D` nodes: read how OpenColorIO 2.5.2 evaluates
> them, record its results as reference data, implement them in every backend (a
> backend that cannot emit an op must return an error), mirror them in Lean, and add unit
> tests and vectors. Run the gates listed in doc/resume.md, splitting independent ones
> into separate tree copies. Update sandbox/tocio/tests/VALIDATION.md and
> doc/resume.md. Leave untracked scratch files and `handoff/` out of commits. Commit
> only when asked. Before any push, run the full AGENTS.md audit on every commit and
> ask for approval. Do not implement DWA or refactor HTJ2K/JPH.

# Earlier checkpoints

## Photographic PIZ loads and security audit (2026-11-04)

This file checkpoints the completed photographic-PIZ repeated-load work, the
follow-up hardening pass, and a second security audit (TinyEXR core + tocio).
Local commits on top of `f49a559`:

```
2225a87 Perf: allocate flat image planes from one block
fd9a284 Harden scratch block allocation and document plane ownership
23a4de8 docs: refresh resume checkpoint for handoff
(+ the security-audit commits listed below)
```

These hashes are from before the history was reorganized and may not exist in this
repository; the work itself is in the tree. The "bounded input is slower than the whole-file loader" item is
closed.

## Security audit, second pass (2026-11-04)

Review of `2225a87`/`fd9a284`: no memory-safety defect. Ownership of
`images_block` is sound (moved out of source ops, freed once, no caller frees
loader planes individually). The plane size/layout math, however, existed in six
copies (three loops in the reader, one in `source_init`, two limit loops in
`exr_core.c`); it is now one checked helper pair, `exr_flat_planes_size` /
`exr_flat_planes_alloc` (`src/exr_core.c`). The size it reports includes the
8-byte slot padding, so `max_image_bytes` covers what is really allocated.

TinyEXR core fixes:
- `exr_spectral_wavelengths` used a function-static scratch buffer that
  `spectral_fill` also used: concurrent spectral loads raced. Scratch is now
  per call (heap), and `spectral_fill` gathers into its own output array.
- Spectral output amplification: subsampled channels are point-expanded and
  polarised images get four float cubes, so a tiny file (16384^2, 64x64
  sampling) asked for ~4 GiB. The cube total is now charged against the reader's
  image limit (`EXR_ERROR_LIMIT_EXCEEDED`); regression test in
  `test_exr_v3.c` (spectral_tests).
- Spectral channel names with no digits or overflowing magnitudes (inf) are no
  longer accepted as wavelengths.
- Fuzzer: spectral loads, YC reconstruction and `exr_spectral_wavelengths`
  added to `fuzz_v3.c`; new `make fuzz-threads` (4 workers, locked budget
  allocator); spectral seed in `test/unit/regression/`.

tocio fixes (all found by manual audit or the new `make tocio-fuzz`):
- Stack overflow: cyclic `ColorSpaceTransform` (colorspace referencing itself)
  recursed forever. Walk depth is capped (64), FileTransform loads per build
  capped (256), op list capped (`TOC_MAX_OPS` 65536) so exponential expansion
  fails. Confirmed crashing on the old code under ASan.
- YAML: recursion depth cap (128) for flow and block nesting; seq/map arrays grew
  by one element per push into the arena (quadratic memory, ~TB for a 1 MB
  flow list) and now grow geometrically; 64 MiB input cap; OOM no longer leaves
  NULL keys/scalars (fuzz: NULL key reached strcmp).
- `.spi1d` with `Components 2` was read with stride 3: heap over-read. Rejected.
- CLF: `<?` scan read one byte past a non-NUL-terminated buffer; LUT1D accepted
  fewer than `length*channels` values (uninitialized reads); repeated `<Array>`
  leaked; non-ASCII bytes (signed `char`) made `xa()` spin forever and an
  unparsable `dim` value spun its loop (both fuzz timeouts); dims capped.
- `.cube` / `.csp` leaked on repeated size/section keywords and most error paths.
- Every LUT loader rejects size headers whose values cannot fit in the remaining
  text (`toc_values_fit`) before allocating (was ~200 MB from a 3-line file).
- `toc_parse_float`/`toc_parse_int` overflowed on long digit runs and the
  exponent loop could run ~2^31 iterations per number; both saturate.
- `toc_exp2f(NaN)` and ACES2 rounding/hue-table seeding cast NaN/huge floats to
  int (UB); guarded without changing in-range results (golden validation output
  identical to before).
- AOT-C `func_name` must be a C identifier (it is pasted into source).
- `make tocio-test` now runs with LeakSanitizer enabled (a test-only leak in
  `test_cdl_inverse` was fixed).
- Fixed fuzz findings live in `sandbox/tocio/tests/fuzz-regression/`.

Reviewed and left alone: the tocio JIT is W^X (RW then RX; MAP_JIT on Apple);
codegens emit only numbers (NaN/Inf-safe); `toc_stdio.c` already rejects
absolute and `..` FileTransform paths.

Follow-up (same day): both open findings resolved, plus file-LUT conformance.

- **In-tree inflate bug** (`src/exr_deflate.c`): `ht_build` inferred the
  Huffman table kind from the symbol count, so a distance alphabet with exactly
  19 codes (HDIST=18, legal) was built as a code-length table and every
  distance of that block decoded wrongly. This is what broke the Beachball
  ZIPS depth part on freestanding/WASM builds (in-tree backend). Kind is now
  passed explicitly. In-tree pixel parity vs the libdeflate baseline: 179 parts
  / 105 files identical. Regression vector in `test_exr_v3.c`
  (`inflate_hdist19_test`, the real 185-byte chunk, Adler-32 checked).
- **CLF conformance** (`sandbox/tocio/src/toc_clf.c`), verified against PyOCIO
  2.5.2 (`sandbox/tocio/ref/.pyoracle`, run with **python3.12**):
  LUT3D `dim="N N N 3"` blue-fastest (transposed to tocio's red-fastest);
  LUT1D `dim="length components"`; Matrix 3x3/3x4/4x4/4x5 row-major with offset
  column (+ legacy 3 3 3); in/out bit-depth normalization; `<Description>` and
  other children/text no longer end an op's parse early (they silently produced
  identity); Range OCIO semantics (RGB only, noClamp, min-only/max-only); spec
  Exponent (basic/mirror/monCurve styles via attributes) and Log (log10, log2,
  anti*, linToLog, logToLin, camera*) and ASC_CDL; comments inside value lists;
  1M-entry LUT1D. Unimplemented nodes/styles (halfDomain LUT1D, basicPassThru,
  ExposureContrast, FixedFunction, Grading*) returned UNSUPPORTED instead of
  being dropped. OCIO's own CLF test files: 31/34 identical, the other 3 are
  those deliberate UNSUPPORTED cases.
- **CSP** (`toc_csp.c`) rewritten to the real Cinespace format ("CSPLUTV100",
  1D/3D, metadata, per-channel preluts resampled through the Rising Sun cubic
  spline into a 65536-entry LUT1D after a [min,max]->[0,1] scale). The old
  parser accepted only an invented syntax. Identical to OCIO on its test files
  and on spline-prelut / HDR-input cases.
- **Interpolation**: 3D LUTs default to trilinear (OCIO default, and what the
  GLSL/Metal backends already sampled); CLF `interpolation` and FileTransform
  `interpolation:` are honoured.
- Shared op builders in `toc_processor.c` (`toc_push_range/exp_linear/logcam/
  cdl`) are used by YAML lowering and the CLF loader. YAML RangeTransform got the
  same Range semantics; Range inversion now clamps to the forward input bounds;
  inverse CDL used a Rec.2020 blue luma weight (0.0593) instead of Rec.709
  (0.0722). Golden ACES validation unchanged.
- ACES2 `reach_m_from_table` indexed its table with an unchecked float hue
  (NaN pixels): guarded. Found because `SAN` now includes
  `float-cast-overflow`, which GCC's `undefined` group omits; core and tocio
  suites are clean with it.
- Fuzz finding: CLF `xa()` left the value buffer unset for unquoted attributes
  (`dim=3`), and `strlen` ran off the stack. Fixed; input in
  `sandbox/tocio/tests/fuzz-regression/clf-unquoted-attr-overread`.

## Status at that checkpoint

- Flat whole-image loads allocate all channel planes for a part from **one
  zeroed block** (`exr_part.images_block`) when the planes total at most
  16 MiB; larger images keep per-channel planes. Applied to the bounded source
  materializer (`src/exr_source_part.c`) and the direct scanline/tile/crop/level
  readers (`src/exr_reader.c`). `exr_part_free` releases the block once.
- Measured on the 660x440 photographic PIZ fixture (9 fresh processes, 300
  warm-cache loads each, `THREADS=1`):

  | Path | ef203db | current | faults/load |
  |---|---:|---:|---:|
  | `exr_load_from_file` | 5.784 ms | **5.310 ms (-8.2%)** | 288.7 -> **0.0** |
  | `exr_load_from_file_ctx` | 5.280 ms | 5.246 ms (-0.6%) | 0.0 -> 0.0 |

  Allocations per load fell 91 -> 88; peak tracked bytes on the fixture are
  4,139,603 (unchanged apart from 8-byte plane alignment). No `mallopt`,
  `MALLOC_*` tunables, or input-bound changes are used.
- The 16 MiB cap is deliberate: a single block at/above the allocator's
  large-allocation cutoff is re-mapped every load (2048x2048x4 PIZ measured
  ~30% slower that way; 1024x1024x4 and 1024x1024x8 were unaffected). Branch
  selection is asserted by the audit harness at 8 MiB (one block) and 18 MiB
  (per channel).
- New `make bench-reload` and `make bench-reload-ab` targets measure repeated
  loads (ms + minor faults per load) and A/B the current tree against a
  baseline git revision.

## Completed work carried forward

- PIZ context/operation allocator ownership; coordinate-overflow hardening;
  safe partial subsampled crops and float/YC conversion; deep spectral rejection;
  chunk identity validation; atomic B44 initialization; unique multipart names;
  image/file/header encode limits and error-path ownership.
- Bounded random-access input: uint64 offsets, <= 64 KiB per callback, incremental
  metadata parsing, WOULD_BLOCK/supply resumption, private suspended outputs,
  bounded parallel batches, caller-thread-only callbacks, owned stdio sources.
  Memory input stays zero-copy; whole-file slurping is gone.
- Mipmap overread fixed by rejecting non-unit sampling on tiled channels in
  shared validation; internal mip/ripmap generators also reject it. Regression
  cases cover odd/negative origins, both sampling axes, HALF/FLOAT/UINT, and all
  tile level modes.
- Source tile lookup uses the shared direct tile-index calculation; source
  workers block on condition variables; setup failure falls back to serial.
- Completed compressed buffers and per-batch decoded scratch are reused. Serial
  PIZ source materialization uses a private codec context when no caller context
  is supplied. PIZ Huffman allocation failures report OUT_OF_MEMORY.
- WASM32 source/ownership tests include sparse files above 5 GiB; delayed-source
  tests check pixel parity, caller-thread callbacks, and low CPU while waiting.
- Multipart spectral discovery/selection (`exr_spectral_load_part_from_memory/
  file`, -1 = first flat spectral part); viewer YC reconstruction at every
  mip/ripmap level; `exrv_spectral_open_part` for explicit multipart selection.
- Reproducible memory/file/block benchmark at 1024x1024x4, 2048x2048x4 and
  1024x1024x32 HALF channels (benchmark/README-source.md, bench_source.c).

## Audit results (2026-11-04)

- `clang --analyze`: found one real defect — the three scratch-block reuse
  loops could pass a NULL decode block to `memcpy` when a chunk decompressed to
  zero bytes. Fixed in `fd9a284` (`!block || dst_size > block_cap`); analyzer is
  now clean. `gcc -fanalyzer` is clean on `exr_reader.c`, `exr_source_part.c`,
  `exr_core.c`.
- Ownership: `images_block` is moved out of a completed source operation
  (`*out = op->output; memset(&op->output, ...)`), never copied. Only
  `exr_part_free` frees planes; writer/GPU/Vulkan/spectral/convert parts are
  zero-initialized and keep per-channel ownership. `exr.h` documents that
  channel pointers inside a block must not be freed or reallocated individually.
- ASan+UBSan+LSan stress harness (`/tmp/stress_planes.c`, untracked): 8 layouts
  (1..33 channels, sampling 1/2/3, HALF/FLOAT/UINT, NONE/ZIP/PIZ, 1x1..1024^2,
  8 MiB and 18 MiB plane totals), each through memory load, file load,
  `exr_reader_read_part` and per-row `exr_reader_read_scanlines`, serial and
  4 threads, with allocation-failure injection at 90 points per path checking
  allocator balance. Clean, ~6 s.
- libFuzzer (ASan+UBSan): 9,800 runs / 241 s, no findings.
- ASan pixel parity: identical channel hashes vs `ef203db` over 179 parts in
  105 files (whole openexr-images tree, interop fixtures, `data/asakusa.exr`, deep
  scanline).
- Fresh-worktree build of HEAD: `make lib`, `make c11-gate`, plain tests pass.

## Validation matrix (2026-11-04)

| Check | Result |
|---|---|
| Plain serial (`SAN=`) | 283 unit + 8297 streaming/hardening; corpus clean |
| Plain threaded (`SAN= THREADS=1`) | 304 + 8300; corpus clean |
| ASan+UBSan+LSan serial | 283 + 8297, no report |
| ASan+UBSan+LSan threaded | 304 + 8300, no report |
| ASan+UBSan+LSan corpus replay | clean (74 on a fresh checkout; 1229 with local fuzz units) |
| TSan | 304 + 8300, no report |
| C11 / freestanding / freestanding-ZSTD gates | pass |
| libFuzzer `fuzz_v3` 600 s | 13,232 runs, no findings |
| libFuzzer `fuzz_v3_threads` 600 s | 8,502 runs, no findings |
| libFuzzer `toc_fuzz` 3 x 600 s | rounds 1-2 findings fixed; round 3: 495,029 runs clean |
| tocio test (ASan+UBSan+LSan+float-cast-overflow) / C11 / freestanding | 290 pass / OK / OK |
| tocio golden ACES validation | PASS, output identical to pre-audit |
| Pixel parity vs `ef203db` (ASan; libdeflate and in-tree zlib) | 179 parts / 105 files identical, both backends |
| Plane stress harness (serial + threads, OOM injection) | ok |

Notes:
- Streaming pass counts are two lower than before the change because the source
  OOM-injection loop has fewer allocation points (four plane allocations became
  one block); every named check still runs and none fails.
- Corpus replay reported 870 files in this session because a libFuzzer run had
  added units to `build/fuzz-corpus-v3`. A fresh checkout replays 74 (24 tracked regression inputs, 48 generated by
  `gen_bad_corpus.py`, 2 sample images).
- gitleaks (history, `f49a559..HEAD`) and trufflehog: no leaks.

## Gotchas for the next agent

- **ASan is the default native gate** (`SAN` = address,undefined). Use `SAN=`
  only for timing/quick runs. Sanitized/plain test objects track their flags.
- Native configurations share temp filenames: run them **sequentially**. The two
  freestanding configurations share object files: do not run them together.
- Release-library flags (`THREADS`, `DEFLATE`) are not object-tracked; force a
  rebuild (`make -B ...`) when changing them.
- This checkout's `.git` is a **file** (linked worktree of
  `/mnt/nvme02/work/tinyexr`). `trufflehog git "file://$(pwd)"` fails on it; scan
  the parent repo path with `--since-commit <base>` instead.
- libFuzzer writes new units into its **first** corpus directory argument; list
  `build/fuzz-corpus-v3` first, or generated blobs land in the tracked
  `test/unit/regression` corpus (this happened once during the audit and was
  reverted before committing).
- The photographic fixture `/tmp/exr-interop/piz.exr` is byte-for-byte the
  checked-in `data/asakusa.exr` (660x440, 4x HALF) re-encoded as PIZ. Recreate it with:
  load `data/asakusa.exr`, then `exr_save_to_file(path, &img, EXR_COMPRESSION_PIZ)`.
  Any small PIZ EXR works for `EXR_RELOAD_FIXTURE`.
- TSan may need to run outside the local ptrace wrapper; inspect the failure
  before restarting.
- Do not implement DWA (DWAA/DWAB stays `EXR_ERROR_UNSUPPORTED`); HTJ2K/JPH
  internals are owned separately.

## Useful commands

```sh
make -B -j4 lib THREADS=1
make c11-gate
make -j4 test-c fuzz-corpus                    # ASan+UBSan+LSan (default)
make -j4 test-c fuzz-corpus THREADS=1
make -j4 test-c fuzz-corpus SAN= THREADS=1     # plain, quick/timing
make test-c-tsan
make -B -j4 freestanding-gate
make freestanding-zstd-gate
make bench-source THREADS=1
make bench-source-large THREADS=1
make bench-reload  EXR_RELOAD_FIXTURE=/tmp/exr-interop/piz.exr
make bench-reload-ab EXR_RELOAD_FIXTURE=/tmp/exr-interop/piz.exr
make fuzz   # then: ./build/fuzz_v3 -dict=test/fuzzer/exr.dict \
            #       -max_total_time=240 build/fuzz-corpus-v3 test/unit/regression
make fuzz-threads   # same, build/fuzz_v3_threads (4 workers)
make tocio-test tocio-c11-gate tocio-freestanding-gate tocio-validate
make tocio-builtin-check tocio-lean-diff
make tocio-fuzz     # ./build/toc_fuzz -max_total_time=600 -timeout=20 \
                    #   build/toc-fuzz-corpus sandbox/tocio/tests/fuzz-regression
```

tocio fuzz input layout: `[flags] [YAML] 0x00 [LUT bytes]` (see
`sandbox/tocio/tests/toc_fuzz.c`). Seed `build/toc-fuzz-corpus` from
`web/tocio/default.ocio`, `sandbox/tocio/ref/configs/*.ocio` and the OpenColorIO
LUT test files. The tocio fuzzer is built with `-fno-sanitize=function`
(UBSan's indirect-call check faults on JIT code at a page start).
Parity: `/tmp/exr_pixhash.c` now matches the baseline with either zlib backend
(in-tree or libdeflate). OCIO oracle: `PYTHONPATH=sandbox/tocio/ref/.pyoracle/
lib/python3.12/site-packages python3.12 ...` (the wheel is built for 3.12).

Emscripten (writable copied cache):

```sh
EM_CACHE=/tmp/exr-emcache make \
  EMCC=/home/syoyo/work/emsdk/upstream/emscripten/emcc \
  NODE=/home/syoyo/work/emsdk/node/22.16.0_64bit/bin/node wasm-source-test
```

Secret scan before/after committing (from the parent repo because `.git` is a
file here):

```sh
RANGE=f49a559..HEAD
gitleaks detect --source /mnt/nvme02/work/tinyexr-tocio --log-opts="$RANGE" \
    --no-banner --redact
~/go/bin/trufflehog git "file:///mnt/nvme02/work/tinyexr" \
    --since-commit f49a559 --results=verified,unknown --no-update --fail
```

## Local evidence (temporary; may disappear)

- `/tmp/ab-piz3.log` (A/B medians), `/tmp/h-asan-serial.log`,
  `/tmp/i-plain-serial.log`, `/tmp/i-plain-threads.log`, `/tmp/i-asan-fuzz.log`,
  `/tmp/i-tsan.log`, `/tmp/j-asan-threads.log`
- `/tmp/fuzz-run.log` (9,800 libFuzzer runs), `/tmp/fuzz-build.log`
- `/tmp/stress_planes.c` (ASan audit harness), `/tmp/exr_pixhash.c`
  (parity harness), `/tmp/hash-base.txt` vs `/tmp/hash-cur.txt`
- `/tmp/exr-interop/piz.exr` (660x440 photographic PIZ fixture)
- `/tmp/tinyexr-license-audit-20261103` (baseline `ef203db` checkout/library)

## Rules from that work

- Do not reopen the PIZ repeated-load item without new evidence. Keep the single-block
  plane allocation and its ownership (`exr_part.images_block`, 16 MiB cap, freed once by
  `exr_part_free`, channel pointers never freed one by one), the 64 KiB input window,
  the condition-variable worker queue, and multipart spectral and viewer level support.
- After an allocation or codec change, rerun the validation matrix above (plain,
  sanitized, TSan, gates, pixel parity, short libFuzzer run) and refresh
  `benchmark/README-source.md`.

## Safe C ratchet: link and ABI fixes (2026-12-23)

The round that moved every `__unsafe` helper out of the strict sources into
plain-C modules left `safe-c-lib-test` and `safe-c-fuzz-corpus` failing to link.
Both pass now. The link error was hiding run-time faults:

- **Link:** the plain-C helpers were declared outside a `safe_c types` region, so
  strict callers asked for type-identity symbols nobody defines (207, for 100
  functions). Their headers now carry the guarded pragma; no hash shims.
- **ABI, results:** `wr_trust_flat_plane`, `wr_trust_level_plane` and tocio's
  `toc_sc_looks_bytes` returned `__bidi_indexable` from plain C (one word where
  strict callers read three). Now a size query plus a `__counted_by` view.
- **ABI, layouts:** `exr_piz_workspace` (336 bytes strict, 144 plain) and
  `exr_resizer` (384 / 192) were allocated by plain C and written by strict code
  past the end. Their fields are counted now, with one layout everywhere.
- `exr_zstd_layout.counts` / `.cum` were redeclared non-null, though NULL means a
  flat image: ZSTD compression trapped.
- `exr_input_range.data` had lost `__unsafe_indexable`: an empty chunk at the end
  of the file trapped (`safec-empty-chunk-at-eof.exr`).
- B44 decode had become 13% slower (a table accessor called per pixel); the
  table is fetched once per block now.
- `tir-kernel-diff` and `tir-streaming-diff` did not compile: their generators
  still used the kernel signatures from before the tir round. Updated; 0
  mismatches.
- New gate `make safe-c-abi-check`; the mixed archive's plain objects now depend
  on the private headers, so a layout change cannot leave stale ones behind.

Results: strict v3 431 + 9676, strict corpus 94 files, strict tocio 299, tir 777,
texcomp OK; ASan+UBSan+LSan, threaded and TSan suites, C11, freestanding,
libm-free, NEON cross-checks and the differential suites pass. Speed against
`c7aeb2f` (`make bench`, best of 5): within 3% except B44 decode -3.7% and PIZ
encode -3.2%; repeated PIZ loads are 3% faster.

Notes and open items:

- `SAFE_C_DIR` must point at the installed toolchain when it is not in the
  Makefile's default place. The NEON cross-checks need
  `C_INCLUDE_PATH=/usr/aarch64-linux-gnu/include`. ARM runtime tests were not run
  (no aarch64 cross gcc-13).
- tocio looks: the parser wrote NULs into the config's own `looks` string, so a
  second processor built from a view applied only its first look (and threads
  sharing a config raced). Entries are now compared as spans of the unmodified
  string. Looks past the eighth are no longer dropped (more than 256 is an error).
- `tocio-validate` needs the reference configs (`make tocio-fetch-ref`). It passes:
  377/377 transforms, 3016/3016 samples.
- tocio has every OpenColorIO 2.5.2 built-in transform, checked against its output
  by `tocio-builtin-check` (all backends) and `tocio-builtin-lean-check`. Open:
  Apple's Metal compiler and a real GPU have not run the shaders, and ACES 2.0's
  hue tables are not in the Lean model.
