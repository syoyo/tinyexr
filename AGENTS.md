# AGENTS.md — TinyEXR v3 (pure-C11 rewrite)

Guidance for AI agents working on the pure-C11 EXR loader/writer under
`include/exr.h` + `src/*.c` (private decls in `src/exr_internal.h`). The repo
contains the v3 C API only; the legacy v1 single-header surface has been
removed (it lives in git history).

## Scope / non-goals

- **DWA (DWAA / DWAB) is intentionally NOT supported — do not implement it.**
  We do not plan to support the lossy DCT DWA codecs. Leave
  `EXR_COMPRESSION_DWAA` / `EXR_COMPRESSION_DWAB` returning
  `EXR_ERROR_UNSUPPORTED` in the codec dispatch; do not add a DCT/zigzag/AC-DC
  decoder. Do not spend effort here.
- HTJ2K / JPH (`src/exr_jph.c`, `EXR_COMPRESSION_HTJ2K*`) is owned separately —
  don't refactor it without coordination.

## Build / test / validate

- `make lib`        — build `build/libtinyexr3.a` (`-std=c11 -Wall -Wextra -Werror`).
- `make c11-gate`   — strict pure-C11 syntax gate over all `src/*.c` (must stay green).
- `make test-c`     — unit tests under ASan+UBSan (note: runs with `detect_leaks=0`).
- `make fuzz-corpus`— replay `test/unit/regression/*` under ASan+UBSan+**LSan**
  (this is what catches error-path leaks; keep it green).
- `make fuzz-corpus-asan` — same corpus replay with `ASAN_OPTIONS=detect_leaks=0`;
  use only in ptrace/sandboxed local sessions where LSan aborts with
  "LeakSanitizer does not work under ptrace". It is a crash/ASan/UBSan fallback,
  not a replacement for the LSan gate.
- `make fuzz`       — clang/libFuzzer coverage-guided target (`build/fuzz_v3`).
- `make bench`      — codec + SIMD-kernel throughput.

Validation method: cross-check against OpenEXR CLI tools
(`exrheader`, `exrmaketiled`, `exrmultipart`). `oiiotool` is broken here
(missing libboost). For lossy codecs the bar is "OpenEXR reads my output and my
own decode matches"; for lossless it is byte-identical.

## Git Push Policy (mandatory pre-push checklist)

Pushing rewrites shared state. Before **any** `git push` (regular, force, or
`--force-with-lease`), an agent must complete every step below. Skipping a step
is a defect — pre-push hygiene is one of the few places where "ask first" beats
"act first" by default, because once a 100 MB binary or a leaked credential
lands on `origin` it is forever in the public Git history.

### 1. Audit the commits about to leave the machine

Always inspect the exact range you are pushing — `git log --oneline @{upstream}..HEAD`
for a regular push, or `git log --oneline <remote-tip>..HEAD` for a force/lease
push — and run the four checks below against **every** commit in that range, not
just `HEAD`. Any single offending commit blocks the push; resolve via
`git rebase -i` (drop / edit) or `git filter-repo` (path removal) before
continuing.

#### Check 1 — Credentials & sensitive data

Never push a commit that contains, or has ever contained at any point in its
history within the push range:

- API keys, bearer tokens, OAuth client secrets, AWS / GCP / Azure access keys,
  SSH private keys, PGP private keys, `.netrc`, `.env`, `.npmrc` with
  `_authToken`.
- Email/password pairs, JWTs, Slack / Discord / GitHub webhook URLs.
- Internal hostnames, VPN configs, customer asset paths that aren't already
  public.
- Personal user paths (`/home/<someone>/…`, `/Users/<someone>/…`,
  `C:\Users\<someone>\…`) baked into source comments — embarrassing rather
  than dangerous, but still gets stripped.

How to check (run from the repo root, against the exact push range):

```sh
RANGE="$(git rev-parse --abbrev-ref --symbolic-full-name @{upstream})..HEAD"
git diff "$RANGE" -- ':!**/*.md' ':!**/*.txt' \
  | grep -nIiE 'AKIA[0-9A-Z]{16}|ASIA[0-9A-Z]{16}|AIza[0-9A-Za-z_\-]{35}|(api[_-]?key|secret|token|password|passwd|bearer|private[_-]?key)\s*[:=]' \
  || echo "No credential-shaped strings found in $RANGE"
```

This is a heuristic, not a guarantee. If a commit touches anything that *talks*
to an external service (CI, package upload, asset server), eyeball the diff
manually too.

##### Automated secret scanners (run when available — preferred over the grep heuristic)

When `gitleaks` and/or `trufflehog` are installed, run them over the **same push
range** as a stronger, entropy- and rule-aware complement to the grep above.
They do not replace the manual eyeball — they catch what the regex misses.
**Any finding blocks the push** (resolve with `git rebase -i` / `git filter-repo`,
treat the secret as compromised, and rotate before doing anything else). If a
tool is missing, note that it was skipped and fall back to the grep heuristic.

```sh
# Same range as Check 1 (BASE..HEAD).
RANGE="${RANGE:-$(git rev-parse --abbrev-ref --symbolic-full-name @{upstream})..HEAD}"
BASE="$(git rev-parse "${RANGE%%..*}")"
REPO="$(git rev-parse --show-toplevel)"
BRANCH="$(git branch --show-current)"
# trufflehog's go-git backend can't read a *worktree* `.git` file, so point it at
# the main worktree directory (its `.git` is a real directory) and pick the
# branch explicitly. For a normal checkout this resolves to the repo root.
MAIN_WT="$(git worktree list --porcelain | awk '/^worktree /{print $2; exit}')"

# gitleaks — handles worktrees natively; scans exactly the commits in the range
# via `git log` options. Exit 0 = clean, non-zero = leaks (or error). --redact
# keeps any secret out of logs/stdout.
if command -v gitleaks >/dev/null 2>&1; then
  gitleaks detect --source "$REPO" --redact --log-opts="$RANGE" \
    && echo "gitleaks: clean over $RANGE" \
    || { echo "ABORT: gitleaks flagged secrets in $RANGE"; exit 1; }
else
  echo "gitleaks not installed; skipping (https://github.com/gitleaks/gitleaks). Rely on the grep heuristic above."
fi

# trufflehog — default binary at ~/go/bin/trufflehog, else PATH. Scans BASE..tip
# of $BRANCH; --fail exits non-zero when findings are present.
TRUFFLEHOG="${TRUFFLEHOG:-$HOME/go/bin/trufflehog}"
[ -x "$TRUFFLEHOG" ] || TRUFFLEHOG="$(command -v trufflehog || true)"
if [ -n "$TRUFFLEHOG" ] && [ -x "$TRUFFLEHOG" ]; then
  "$TRUFFLEHOG" git "file://$MAIN_WT" --since-commit="$BASE" --branch="$BRANCH" \
    --results=verified,unknown --no-update --fail \
    && echo "trufflehog: clean over $RANGE" \
    || { echo "ABORT: trufflehog flagged secrets in $RANGE"; exit 1; }
else
  echo "trufflehog not installed; skipping (default path: ~/go/bin/trufflehog). Rely on the grep heuristic above."
fi
```

Both must exit 0 (no findings) before asking for permission to push. If either
flags something, do not push — rewrite history to drop the secret and rotate it.

`.gitleaks.toml` (auto-loaded from the repo root) allowlists the vendored
`deps/zstd/` amalgamation, whose xxHash key-mixing intrinsics (`key_lo`/`key_hi`)
trip the generic-api-key heuristic — those are upstream constants, not secrets.
Keep first-party code out of the allowlist.

##### Private asset names & personal paths — scan commit *messages*, not just the diff

The credential grep and scanners above look at the code diff. Private asset
filenames and personal paths leak just as easily through **commit messages** and
**source comments**. Public history should describe *what* changed in generic
terms, never the private asset or user path that exercised it. Run both scans
over the push range:

```sh
RANGE="$(git rev-parse --abbrev-ref --symbolic-full-name @{upstream})..HEAD"

# (a) Personal paths in BOTH messages and source — must be empty.
{ git log "$RANGE" --format='%B'; git diff "$RANGE" -- 'src/*' 'include/*' 'test/*' 'sandbox/*' 'tools/*'; } \
  | grep -inE '/home/[a-z]|/Users/[A-Za-z]|C:\\Users\\' \
  && { echo "ABORT: personal path in messages or source"; } \
  || echo "clean: no personal paths"

# (b) Asset-filename tokens in messages + added source lines — EYEBALL each and
#     strip any that names a private/proprietary/customer asset. Generic names
#     and public regression fixtures are fine.
{ git log "$RANGE" --format='%B'; git diff "$RANGE" -- 'src/*' 'include/*' 'test/*' 'sandbox/*' 'tools/*' | grep '^+'; } \
  | grep -oiE '[A-Za-z0-9_-]{3,}\.(exr|png|jpg|jpeg|tif|tiff|hdr|zip|usd[acz]?|gltf|glb|fbx|obj|blend)' \
  | sort -u
```

Any private asset name → rewrite before pushing. Messages:
`git filter-branch --msg-filter '…'` (or `git filter-repo --replace-message`;
`git rebase -i` if your harness allows it — some sandboxes block `-i`). Source
comments: edit + `git commit --amend` / rebase. **Re-run every Check 1 scan
(including the scanners) after the rewrite — the commit hashes change.**

#### Check 2 — No build artifacts

Build outputs do not belong in Git. They explode the pack size, cause merge
conflicts on every rebuild, and routinely contain absolute paths from the
developer's machine. If you find any of these in the push range, drop the file
(and ignore the path going forward).

The common culprits in this repo:

- `build/`, dependency build directories under `deps/*/build/`, and freestanding/
  Safe C variant artifact directories.
- `*.a`, `*.o`, `*.obj`, `*.so`, `*.dylib`, `*.dll`, `*.lib`, `*.pdb` — compiled
  object files / libraries.
- `*.gcda`, `*.gcno`, `*.profraw`, `cachegrind.out.*`, `perf.data*`, core dumps.
- Generated fuzzer corpora, regression outputs, Lean build artifacts (`lean/.lake/`),
  editor/IDE state, and local scratch/housekeeping files (notes, temporary text
  files, untracked generated test images).
- `__pycache__/`, `*.pyc`, `node_modules/`, `dist/`, `*.egg-info/`.

Run from the repo root:

```sh
git diff --name-only "$RANGE" \
  | grep -E '^(build|deps/[^/]+/build|lean/\.lake)/|/build/|\.(a|o|obj|so|dylib|dll|lib|pdb|gcda|gcno|profraw|pyc)$|(^|/)cachegrind\.out\.|(^|/)core(\.[0-9]+)?$' \
  && { echo "ABORT: build artifacts staged for push"; exit 1; } \
  || echo "No obvious build artifacts in $RANGE"
```

If a file shows up here it usually means it was either `git add`-ed with `-f`,
or a previous mistake was rebased forward. Drop it; do not push it. Never stage
unrelated untracked housekeeping files that happen to be present in the worktree.

#### Check 3 — No unintended binary / asset data

Curated, deliberately small test fixtures under `test/unit/regression/`,
`test/v3/`, `data/`, etc. are part of the repository; ad-hoc captures, large
images, and other binary art belong in external storage (or not in Git at all).
Specifically reject:

- Arbitrary `*.exr`, `*.png`, `*.jpg`, `*.jpeg`, `*.hdr`, `*.tif`, `*.tiff`,
  `*.zip`, `*.blend`, `*.fbx`, `*.glb`, `*.gltf`, `*.usd*` files outside curated
  fixture directories, especially large captures or generated outputs such as
  `data/colorchecker_spectral/colorchecker_640x*`.
- Unintroduced fixture files under `issues/` or other scratch/reproduction
  folders; those are local investigation material unless explicitly approved.
- Captured `.pdf` docs, `.DS_Store`, editor/scratch folders, and anything you
  can't trivially regenerate from source.
- Any single added file over ~256 KB unless it is an intentional, justified
  fixture.

Run from the repo root:

```sh
git diff --stat "$RANGE" \
  | awk '$3 ~ /^[0-9]+$/ && $3+0 > 256 { print }' \
  | head
# Inspect anything large; binaries show as "Bin <n> -> <m> bytes".

git diff --name-only "$RANGE" \
  | grep -iE '\.(blend|fbx|glb|gltf|exr|hdr|tif|tiff|png|jpe?g|zip|pdf)$|^issues/|\.DS_Store$' \
  | grep -vE '^(test/unit/regression|test/v3|data|testdata|examples)/' \
  && { echo "ABORT: unexpected binary/asset paths in $RANGE"; exit 1; } \
  || echo "No flagged binary/asset paths in $RANGE"
```

If a binary really must ship with the repo, the answer is git-lfs or an external
asset bucket — never a plain `git add`. When in doubt, ask the user.

#### Check 4 — User permission (always, no exceptions)

After the three audits above pass, **stop and ask the user before pushing** —
even if the user previously said "push when done", "go ahead and push", or has
approved many pushes today. Authorization is single-shot and scoped to the
immediate request. The default mode is "audit, summarize, ask, then push", in
that exact order.

When asking, summarize what is about to be pushed:

- the branch name and remote (`origin/release`, etc.),
- whether it is a fast-forward or a force-push (force-pushes also need to spell
  out which previously-public commit hashes are being orphaned),
- the count of commits and a one-line per-commit summary,
- the audit results from checks 1–3 (e.g. "No credential-shaped strings, no
  build artifacts, no flagged binaries"),
- any pre-push test results worth surfacing (last unit / codec test run).

Do **not** assume "auto mode" or any prior `--yes`-style flag covers a push.
Force-pushes especially need explicit, fresh confirmation; prefer
`--force-with-lease` over `--force` when the user agrees to a force push, because
lease refuses if the remote moved since the last fetch.

### 2. After the push

- If the push was a force-push, immediately note the previous remote tip in the
  conversation so a teammate can recover their work
  (`git reflog show origin/<branch>` on their side, or
  `git fetch origin <old-sha>:refs/heads/recovered-<branch>`).
- Open / update the PR if one exists; the project's default PR base is `release`.
- Do not delete branches the user did not explicitly ask to delete.

### 3. If a check fails

- For a credential leak — **stop**, surface the leak to the user, and treat the
  credential as compromised even if the commit is still local. Rotate first,
  scrub history second; never push to "clean it up later."
- For a stray binary / artifact — drop it from history with
  `git filter-repo --invert-paths --path <p>` (or `git rebase -i` if it's a
  single recent commit), update `.gitignore`, then re-run the full checklist.
- For unintended assets — confirm with the user whether the asset belongs in Git
  LFS, an external bucket, or should simply be removed.

The pre-push checklist is non-negotiable. A single 100 MB binary in `origin`
permanently bloats every future clone of this repo; a single leaked key in
`origin` is a security incident regardless of how fast it gets rotated.

## Conventions

- Every new file gets the BSD-3-Clause header. Ported code keeps upstream
  attribution (fpng = public domain, fpnge = Apache-2.0; see `NOTICE`).
- All hostile-input arithmetic goes through `exr_mul_ovf` / `exr_add_ovf`.
  Error paths must leave outputs owning nothing (`exr_part_free` on failure).
- SIMD kernels use `__attribute__((target(...)))` + a runtime CPUID vtable so
  everything compiles at baseline; scalar fallback is always present and is the
  source of truth (SIMD must be bit-identical).
- The freestanding cores use their own string helpers (`exr_str*` in
  `src/exr_string.h`, `toc_str*` in `sandbox/tocio/src/toc_string.h`); do not
  add libc `str*` calls or definitions to core sources.

## deps/nanojpxl (JPEG XL codec)

First-party codec behind `EXR_ENABLE_JXL_DECODE` / `EXR_ENABLE_JXL_ENCODE`.
Gates: `make -C deps/nanojpxl test test-exr test-lossy test-regress c11-gate
freestanding-gate lean-check lean-diff`. A fixed fuzzer finding goes into
`test/regression/` (replayed through both fuzz targets by `test-regress`, and
against the strict objects with UBSan by `safe-c-regress`). An encoder change must be mirrored in
`lean/NanoJpxl/Encode.lean` (`lean-diff` compares bytes; regenerate with
`lean-vectors`). See its README.

The library sources are strict Safe C: `make -C deps/nanojpxl safe-c-check
safe-c-test safe-c-regress` (the unit, EXR and lossy suites against
`build/libnanojpxl-safec.a`, and the regression inputs). `src/nanojpxl_safec.h` empties the annotations
for other compilers (use `NJ_NULLABLE`, not `_Nullable`); the public headers
stay `safe_c legacy` and the definitions add the spans. Arena memory lives in
`_Unchecked NJ_NULLABLE` struct fields with their count beside them, read only
through the `__unsafe` span accessors made by `NJ_SPAN_FN` (or the `nj_buf_*`
holders); struct copies and zeroing go through `NJ_STRUCT_COPY_FN` /
`NJ_ZERO_FN`. The bit reader `nj_br` and the encoder's writer are `_View`s
built by initializers; VarDCT planes are `nj_fplanes` read through
`nj_fplane` (its `bias` addresses the EPF row rings like full planes). Keep
the codec free of external symbols under clang too: a large struct assignment
becomes a `memcpy` call (`huff_copy` in the encoder). With a JPEG XL flag,
TinyEXR's `safe-c-lib` builds the codec strict as its own objects.

## deps/nanozstd (Zstandard codec)

First-party codec, built into TinyEXR with `EXR_ZSTD=nanozstd`
(`tinyexr_nanozstd.c`; the default stays the vendored libzstd). Gates:
`make -C deps/nanozstd test test-exr c11-gate freestanding-gate lean-check
lean-diff`, and `fuzz` / `fuzz-roundtrip` after codec changes. Every decoder
write must be bounds-checked against both the destination and the block limit.
After an encoder change regenerate the vectors (`make lean-vectors`).

The library sources are strict Safe C: `make -C deps/nanozstd safe-c-check
safe-c-test` (the unit and EXR suites against `build/libnanozstd-safec.a`).
`src/nanozstd_safec.h` empties the annotations for other compilers (use
`NZ_NULLABLE`, not `_Nullable`, which `-pedantic` clang rejects); the public
headers stay `safe_c legacy` and the definitions add the spans. Buffers are
passed as counted spans with indices, never stored cursors; `nz_rbits` and
`nz_wbits` are `_View`s made by an initializer, and Huffman streams are offsets
into the block. Keep the codec free of external symbols: a large struct
assignment or zero-initialization becomes a `memcpy`/`memset` call under clang
(`freestanding-gate CC=clang`). With `EXR_ZSTD=nanozstd`, `safe-c-lib` and
`safe-c-freestanding-lib` build the codec strict as its own objects
(`tinyexr_nanozstd.c` with `TINYEXR_NANOZSTD_LINKED`).

## lean/ — Lean 4 formalization of the OpenEXR format

`lean/` holds the machine-checked model: the structural encode/decode
inverse theorems (`parseFile_emit` for arbitrary well-formed files), the
container/parser-emitter layout, and the PXR24/B44/RLE/ADLER32/Deep codec
models. It is validated differentially against this C library and the
OpenEXR corpus — no Lean change is "done" until its gate is green.

Build / test:
- `make lean-cache`   — hydrate the pinned Mathlib cache.
- `make lean-check`   — `lake build ExrSpec exrcheck exrgen codecgen` (must stay green).
  Checker exes are no longer default targets: `lake build` builds only the
  `ExrSpec` library; `make lean-tools` builds the library + core tooling, and
  each `*-diff` target builds its own checker exe on demand.
- `make lean-diff`    — structural differential: Lean model vs tinyexr v3 +
  corpus (`test/v3/lean_diff.py`, `build/lean-gen/*`, `~/work/openexr-images`).
- `make codec-diff`   — codec differential (`test/v3/codec_diff.c` vs
  `CodecGen.lean` vectors): PXR24, B44/B44A, RLE and ADLER32 bit-exact.
- `make spectral-diff` — spectral-EXR layout (`Exr/Spectral.lean` vs
  `test/v3/spectral_vectors.c`): name grammar, writer, classifier, and header
  conformance of `data/colorchecker_spectral/*.exr` + tinyexr-written files.
- `make lean-gen`     — regenerate the Lean structural fixtures
  (`build/lean-gen/*.exr`); `make lean-gen-update` commits them;
  `make lean-gen-check` fails if the committed fixtures go stale.

Conventions (matching the C side):
- Same scope exclusions as the C implementation: DWA is not supported and
  the DEFLATE payload bitstream is not modelled (wrapper checksum/structure
  only — see `Exr/Zip.lean` and `lean/README.md` for documented boundaries).
- The Lean model follows OpenEXR's library where the spec text is stricter
  (e.g. missing `maxSamplesPerPixel` on deep parts is accepted) — note such
  leniency in `lean/README.md` rather than silently diverging.
- Codec models aim for bit-exactness with the C codecs (byte-identical);
  encoder-side disagreements are found by `codec-diff`, structural ones by
  `lean-diff` — fixing the model, not breaking the C, unless the C is proven
  wrong (then record the bug in `lean/README.md`).

### Safe C compile path (optional; safe-c-project/safe-c)

Optional build/check path with the **Safe C** compiler (a Clang fork; `safecc`
= `clang -fsafe-c`, `bin/clang` = safe-c toolchain plain C). Point `SAFE_C_DIR`
at a safe-c release tree (default `/mnt/data/local/safe-c-linux-x86_64`;
`SAFECC` / `SAFECLANG` overridable). Nothing changes for the default gcc build;
sources stay plain C11.

Two tiers (mirror the `c11-gate` naming):
- **Tier A — safe-c toolchain, no source changes.** `make safe-c-clang-gate`
  (`$(MAKE) c11-gate CC=$(SAFECLANG)`), `make safe-c-clang-lib`; tocio:
  `tocio-safe-c-clang-gate` / `tocio-safe-c-clang-lib`; texcomp:
  `texcomp-safe-c-clang-gate` / `texcomp-safe-c-clang-lib`. Also `make c11-gate
  CC=$(SAFECLANG)`. Builds keep working with GCC/MSVC.
- `make freestanding-lib` and `make safe-c-freestanding-lib` build archives
  with no libc or libm linkage. The mixed archive uses Safe C for the current
  ratchet and plain C11 for the other modules. `EXR_FREESTANDING_ZSTD=1` enables
  caller-allocated Zstandard encode and decode. Build variants have separate
  artifact directories.
- **Tier B — strict Safe C (`-fsafe-c`), per-file ratchet.**
  `make safe-c-check` / `tocio-safe-c-check` / `texcomp-safe-c-check` =
  `safecc -fsyntax-only` on `SAFE_C_FILES_V3` / `_TOCIO` / `_TEXCOMP` (start
  seeded `src/exr_math.c src/exr_freestanding.c src/exr_libdeflate.c
  src/exr_simd_neon.c src/exr_util_simd_neon.c src/exr_jph_simd_neon.c
  src/exr_thread.c src/exr_tonemap.c src/exr_half.c src/exr_rle.c src/exr_zip.c
  src/exr_zstd.c src/exr_zstd_exr.c src/exr_jxl.c src/exr_pxr24.c src/exr_source.c src/exr_attr.c
  src/exr_context.c src/exr_stdio.c src/exr_codec.c src/exr_b44.c src/exr_piz.c
  src/exr_gpu_cuda.c src/exr_vk_vulkan.c src/exr_util_simd_x86.c
  src/exr_resize.c src/exr_spectral.c src/exr_spectral_fourier.c src/exr_fpnge.c
  src/exr_convert.c
  src/exr_cpu.c src/exr_mip.c src/exr_color.c src/exr_simd_x86.c
  src/exr_core.c src/exr_source_part.c src/exr_deep.c src/exr_deflate.c
  src/exr_reader.c src/exr_writer.c
  src/exr_jph_profile.c src/exr_jph_readers.c src/exr_jph_scalar.c
  src/exr_jph_workspace.c src/exr_jph_wavelet.c src/exr_jph_pixels.c
  src/exr_jph_writer.c src/exr_jph_block.c src/exr_jph_decode32.c
  src/exr_jph_encode.c src/exr_jph_packet_encode.c src/exr_jph_simd.c
  src/exr_jph.c`
  (v3), every tocio source except its plain-C forwarders (tocio), and every
  texcomp library source (the CLI is not in the ratchet);
  grow as files reach level 2/3; `safe-c-report` prints per-file counts.
  The counts are a lower bound: Safe C runs its checks in passes, and later
  passes (`T **` parameters, calls into legacy APIs without an ownership
  contract) only report once earlier errors are fixed).
  `-fsafe-c` rejects every `T **` parameter. Where a public API still takes
  one, keep that function in a small plain-C file outside the ratchet (e.g.
  `src/exr_gpu_api.c`, `src/exr_vk_api.c` hold the GPU stubs' three `T **`
  wrappers; `src/exr_resize_api.c`, `src/exr_convert_api.c` and
  `src/exr_color_api.c` (and `src/exr_deep_api.c` for the two deep
  encoders' `uint8_t **` outputs, over `exr_deep_encode_*_ob`) forward `exr_resizer_create`,
  `exr_part_to_rgba_float` / `exr_part_yc_to_rgba_float` and
  `exr_lut3d_parse_cube` to owning `*_new` cores declared in
  `exr_internal.h`). Global tables written before threads start live in
  plain-C files (`src/exr_simd_table.c` defines `exr_simd`;
  `src/exr_thread_pool_slot.c` holds the persistent thread pool's pointer). SIMD files keep
  `target` attributes in legacy-pragma declaration headers
  (`src/exr_simd_x86_targets.h`, `src/exr_util_x86_targets.h`) and do vector
  loads/stores through constant-size `memcpy` helpers on counted spans.
  `make safe-c-check-threads` compiles the ratchet as a `THREADS=1` build
  (both thread back ends): code under `EXR_USE_THREADS` is invisible to
  `safe-c-check`, so run it after removing `__unsafe` from code near it.
  `make safe-c-abi-check` compares struct layouts and shared prototypes between
  the strict and the plain-C compile of all four libraries. Run it after
  moving code or types across that boundary (see the ABI rule below).
  `make safe-c-jph-arm-smoke` cross-builds the strict HTJ2K path and runs it
  under QEMU.
  `texcomp-safe-c-lib` builds a mixed archive with the current texcomp ratchet
  plus the remaining plain C11 files. `texcomp-safe-c-test` runs its unit suite.
  `safe-c-lib` builds the v3 mixed archive (`build/libtinyexr3-safec.a`: the
  ratchet with `safecc`, the rest of `src/` plus vendored deps with the Safe C
  toolchain's plain clang); `safe-c-lib-test` links and runs both v3 unit suites
  against it. Vendored v3 zstd/libdeflate stay plain C.
  Vendored deps are `-isystem`; **not-ready headers** use `#pragma clang
  safe_c legacy` (guard `#ifdef __SAFE_C__`; applied to not-yet-ported
  `include/exr.h`, `include/exr_gpu.h`, `include/exr_vk.h`,
  `src/exr_internal.h`); hard
  spots use `__unsafe { }`. NOTE: `__unsafe` lifts Safe C's ownership/null
  rules but NOT Apple `-fbounds-safety` span checks; pointer arithmetic needs
  `__counted_by`/`__unsafe_indexable`/`__unsafe_forge_*`, and
  `__unsafe _No_bounds_checks` removes only *run-time* checks. `-fsafe-c`
  cannot be weakened.

Conventions kept Safe C-clean (and harmless on other compilers):
- **C11 `<stdatomic.h>`, not `__atomic_*`.** `exr_internal.h` uses
  `exr_atomic_long` (`_Atomic long`, MSVC `volatile long` + `_Interlocked*`)
  for `exr_once_*` / `exr_input_*`; callers declare `exr_atomic_long`.
- **Checked overflow:** `exr_mul_ovf` / `exr_add_ovf`, tocio `toc_mul_ovf`,
  texcomp `tc_mul_ovf_size` use the portable checked path under `__SAFE_C__`
  (Safe C rejects `__builtin_*_overflow` writing through a pointer);
  `EXR_NO_SANITIZE_SIO` is empty under `__SAFE_C__`.
- **Little-endian readers/writers** `exr_rd_u16/u32/u64/i32/f32`,
  `exr_wr_u16/u32/u64/i32/f32` carry Safe C `__counted_by(N)` byte spans
  (no-op without Safe C).
- **Owned output struct:** `src/exr_out_buf.h` (non-legacy, `_Owned` data) for
  compress APIs that used `T **`; include it *before* `exr_internal.h` so
  `_Owned` is visible (legacy would hide it). `src/exr_safec_helpers.h` has the
  audited `exr_safec_malloc_u8` (`__unsafe` + `__unsafe_forge_bidi_indexable`,
  `__counted_by(n)`) and `exr_safec_free` (`_Owned`), plus
  `#pragma clang assume_nonnull` for stock-clang nullability.
- **Contracts for legacy declarations:** `src/exr_contracts.h` includes
  `exr_internal.h` and, under `#pragma clang safe_c types`, re-declares its
  functions with their spans and ownership, so strict files call them
  directly instead of through `__unsafe` wrappers. Strict files include it in
  place of `exr_internal.h`. A contract must match the definition's
  annotations exactly (the definition gets the same spans). When a strict
  function needs a legacy-declared callee, add its contract here; then run the
  fixpoint (remove `__unsafe` from every function Safe C reports as "body
  passes them", recompile, repeat).
- **Functions taking an `exr_reader` or `exr_context`:** both hold `_Atomic`
  fields, and Safe C rejects a checked call that passes one to a function
  first declared legacy. Declare such internal functions in
  `src/exr_reader_decls.h` (plain C, included before the legacy pragma); a
  public one gets an internal core there (`exr_reader_parse`,
  `exr_reader_read_part_core`) that the public name forwards to.
- **Checked internal structs:** a struct strict code reads must be defined
  in a non-legacy header included *before* the legacy pragma in
  `exr_internal.h` (the pragma also covers headers included after it).
  `src/exr_codec_ctx.h` makes `exr_codec_ctx` a `_View`: codecs read
  `ctx->alloc` / `ctx->channels` (counted by `num_channels`) directly, and
  helpers that return one of its pointers take that field, not the context.
  `exr_input_range.data` is a raw (`__unsafe_indexable`) source position: an
  empty chunk at the end of the file points one past it.
- **Strict fuzzing:** `make safe-c-fuzz` / `safe-c-fuzz-jxl` /
  `tocio-safe-c-fuzz` build the libFuzzer targets with the ratchet compiled by
  `safecc` (ASan + UBSan on every object; the system clang links, since the
  Safe C toolchain ships no sanitizer or fuzzer runtimes), and
  `safe-c-fuzz-corpus` / `tocio-safe-c-fuzz-corpus` replay the regression
  corpora on them. Some findings trap only there
  (`safec-empty-chunk-at-eof.exr`). Safe C 0.5.25 miscompiles UBSan's
  pointer-overflow check for `p - n` with unsigned `n` once `p` has been
  advanced (it compares against p's lower bound), so strict objects are built
  with `-fno-sanitize=pointer-overflow`; their bounds checks still trap.
- **Legacy struct views:** `src/exr_safec_part.h` holds the audited
  `exr_sc_*` accessors (channel arrays, part planes, checked arithmetic,
  default allocator) for ratchet files that read `exr_header` / `exr_part`.
  `src/exr_core.c` is the trust base for the `void *` allocator and the
  pointer-array image structs: its allocation/lifetime functions are
  `__unsafe` with forged spans sized by the allocation they own (it defines
  `EXR_SC_CORE_TU` before including `exr_safec_part.h`).
- **Strict/plain ABI.** A `__bidi_indexable` pointer is three words in strict
  code and one everywhere else, so it must never appear in a struct field,
  parameter or result shared with a plain-C file: use `__counted_by(n)` (or
  `__counted_by_or_null`, with a constant or a count field of its own) and
  `_Set(ptr, count, new_ptr, new_count)`. Declare plain-C helpers under a
  guarded `#pragma clang safe_c types`; without it strict callers reference
  `__safec_type_differs_or_defined_without_safe_c.*` symbols and do not link.
  The pragma (like the weak shims in `toc_platform.c`) turns the compiler's
  own check off, which is why `safe-c-abi-check` exists. A types redeclaration
  must mark every field that can be NULL `_Nullable`, or reading it traps.
  `__unsafe_indexable` is a pointer kind, not an `__unsafe` mark: do not strip
  it from `exr_input_range.data`.
- **All v3 `src/*.c` are in the ratchet** except the plain-C forwarders
  (`*_api.c`), `exr_simd_table.c`, `exr_thread_pool_slot.c` and the plain-C
  trust modules (`exr_trust_api.c`, `exr_*_platform.c`). `exr_reader.c`'s `T **` open functions
  and `exr_reader_block_raw` live in `src/exr_reader_api.c` (over
  `exr_reader_block_raw_range`); `exr_writer.c`'s `exr_save_to_memory(_ctx)`,
  `exr_writer_create(_ctx)` and `exr_writer_finalize_to_memory` live in
  `src/exr_writer_api.c` (over `exr_save_to_memory_ob`, `exr_writer_new`,
  `exr_writer_finalize_ob`). The writer keeps per-part encode state in one
  `wr_part_state` array (`_Unchecked` fields, sizes alongside) read through
  `WR_SPAN` views in `__unsafe` helpers; compressed payloads are `wr_blob`s
  taken from `exr_out_buf`. `exr_deflate.c`'s inflater uses an index-based
  bit reader: input/output spans are passed to each call and positions are
  `size_t` indices, never stored borrowed cursors.
- **`safec.h` vendored** at `src/safec.h` (Safe C annotations; no-op without
  Safe C; see NOTICE, Apache-2.0+LLVM-exception). `#include "safec.h"`.
- Still green: `c11-gate`, `test-c`, `fuzz-corpus`, `freestanding-gate`,
  `libm-free-gate`, `tocio-*`, `texcomp-*`, Lean gates, secret-scan (AGENTS
  above). Safe C inserts runtime checks but must not change results
  (bit-identical; run the differential suites).

### tocio (sandbox/tocio) — pure-C11 OCIO Config Processor

Build / test:
- `make tocio-c11-gate`   — C11 strict gate for all `sandbox/tocio/src/*.c`
- `make tocio-freestanding-gate` — freestanding gate (nm-scans for libm symbols); `tocio-safe-c-freestanding-gate` is
  the same with the Safe C ratchet compiled strict
- `make tocio-test`       — unit tests (ASan+UBSan+LSan)
- `make tocio-safe-c-lib` / `tocio-safe-c-test` — mixed archive
  (`build/libtocio-safec.a`: `SAFE_C_FILES_TOCIO` strict, the rest with the Safe
  C toolchain's plain clang) and the unit suite linked against it.
  Strict Safe C port: `tocio.h` / `toc_internal.h` stay `safe_c legacy`;
  checked files read their pointer fields through the audited `toc_sc_*`
  accessors in `toc_safec.h`, and module contracts live in non-legacy headers
  (`toc_string.h`, `toc_math.h`, `toc_lut.h`, `toc_interp.h`, `toc_jit.h`,
  `toc_lutfile.h`, `toc_config.h`, `toc_processor.h`, `toc_codegen.h`,
  `toc_grading.h`).
  `toc_core.c` is the trust base (allocator, arena, op list). Entry points
  with `T **` parameters or the `toc_file_reader` callback live in plain-C
  forwarders (`toc_*_api.c`) over checked cores; the JIT is strict too
  (emitters in `toc_jit_x86.c` / `toc_jit_arm64.c`, the object and its OS
  mapping in `toc_jit.c`, with mmap/mprotect, the icache flush and the
  code-to-function-pointer step in small `__unsafe` helpers), and
  `toc_jit_api.c` holds `toc_jit_compile`. `toc_interp_table.c` defines the
  `toc_simd` table. `toc_freestanding.c` (strict; the mem* symbols) only
  has bodies under `TOC_FREESTANDING`, so `make tocio-safe-c-freestanding-gate`
  (`TOC_FS_SAFEC=1`, artifacts in `build/toc-fs-safec/`) builds the
  freestanding core with the ratchet strict and runs its smoke test. Number parsing is index-based (`toc_scan_float/int`);
  `toc_parse_float/int` are legacy cursor wrappers.
- `make tocio-fuzz`       — libFuzzer target (`build/toc_fuzz`); replay fixed
  findings with `./build/toc_fuzz sandbox/tocio/tests/fuzz-regression/*`
- `make wasm-tocio`       — WASM/emscripten build (`build/tocio.mjs` + `.wasm`)
- `make wasm-tocio-test`  — WASM smoke check via Node (set PATH to emsdk's node)
- `make tocio-wasm`       — WASM build of core

## tocio status — all phases

```
Phase 1 (FixedFunction)    ████████████████████ 100%  106 tests
Phase 2 (view_transform)   ████████████████████ 100%  118 tests
Phase 3 (CDL inverse)      ████████████████████ 100%  118 tests  
Phase 4 (YAML keys)        ████████████████████ 100%  127 tests
Phase 5 (looks/aliases)    ████████████████████ 100%  127 tests
Phase 6 (file LUTs)        ████████████████████ 100%  127 tests
```

### Phase 1 — FixedFunction styles (all OCIO styles)

**Done:**
- `toc_ff_style` enum extended to 22 values in `tocio.h` (invert-pair pattern)
- All math kernels in `toc_builtins.c`:
  - ACES Glow 03/10 fwd+inv (sigmoid, saturation-weighted)
  - ACES Red Mod 03/10 fwd+inv (B-spline hue lobe, quadratic inv)
  - ACES DarkToDim 10 fwd+inv (luma gamma scale)
  - ACES GamutComp 13 fwd+inv (per-axis distance compression, 7 params)
  - RGB_TO_HSV / HSV_TO_RGB (extended range: negative V, S>1)
  - XYZ_TO/TO_xyY, XYZ_TO/TO_uvY, XYZ_TO/TO_LUV (D65)
- Freestanding `ff_atan2f` (minimax rational) replaces libc `atan2f`
- `toc_lower_fixedfunc` string parser extended for all styles + params
- AOT-C codegen: helper `static` source strings + per-op `case TOC_OP_FIXEDFUNC:` emit
- GLSL codegen: per-style inline math emit for all styles (RedMod inv & GamutComp13 fall back to CPU)
- Round-trip tests in `toc_test.c` for all 10 style pairs
- GLSL shader compilation verified via glslangValidator for ES3.0/GLSL330/Vulkan450 targets

### Phase 2 — view_transform / display_view path

**Done:**
- `toc_cfg_find_view_transform` — look up ViewTransform by name from `view_transform` top-level seq
- `toc_processor_from_display_view` handles three cases:
  - Simple views (colorspace key) → src → colorspace
  - VT views (view_transform key) → src → reference → vt.from_reference → display_colorspace
  - Both support optional looks
- Config introspection: `toc_config_num_view_transforms`, `toc_config_view_transform_name`

### Phase 3 — CDL inverse

**Done:**
- CDL inverse decomposed at lowering time into basic ops:
  - Inverse saturation → MatrixTransform
  - Inverse power → ExponentTransform  
  - Inverse (slope, offset) → RangeTransform
- Forward CDL remains a single TOC_OP_CDL (all backends handle it)
- Round-trip test cdlin↔lin passes within 2e-3

### Phase 4 — YAML config keys

**Done:**
- `view_transform` parsing (seq of ViewTransform nodes with from_reference/to_reference)
- `looks` parsing (seq of Look nodes with name/process_space/transform/inverse_transform)
- `active_displays` / `active_views` parsing (seq of names)
- Config introspection: `toc_config_num_looks`, `toc_config_look_name`
- Config introspection: `toc_config_num_active_displays`, `toc_config_active_display_name`

### Phase 5 — look support

**Done:**
- Views can reference looks via comma-separated `looks` key
- `toc_cfg_view_looks_next` steps through the list (`a, -b, +c`; `-` inverts a look)
- `LookTransform`, `DisplayViewTransform` and nested `ColorSpaceTransform` share
  `emit_convert`, `apply_looks` and `emit_display_view` with the top-level processors.
  `scripts/gen_look_golden.py` writes their OpenColorIO results to
  `tests/golden/look_golden.h`, which the unit tests and `tocio-proc-diff` read
- Color space aliases already handled by `name_matches` in `toc_config.c`
- Roles already handled by `toc_cfg_resolve_role`

### Phase 6 — file-format LUTs

**Done:**
- `.cube` 1D/3D (toc_lutfile.c)
- `.spi1d` / `.spi3d` (toc_lutfile.c)
- `.clf` (Common LUT Format, XML-based ACES standard) (toc_clf.c)
  - Supports: Matrix, Range, Exponent, Log, LUT1D, LUT3D
  - Minimal single-pass XML parser (no DOM tree)
  - Content sniffing via `<?xml` or `<ProcessList` prefix
- FileTransform resolution via `toc_file_reader` hook
- Round-trip tests for all formats

### Built-in transforms and shared emitters
- All 98 `BuiltinTransform` styles of OpenColorIO 2.5.2 work in both directions and
  every backend. `make tocio-builtin-check` compares them with
  `tests/golden/builtin_golden.tsv` (from `scripts/gen_builtin_golden.py`, needs
  PyOpenColorIO); `make tocio-builtin-lean-check` does so for the Lean model and
  builds the proofs (`lean/Tocio/BuiltinProofs.lean`, `GradingProofs.lean`). CI runs
  both.
- The same target checks every other stand-alone transform, as OpenColorIO writes it
  in a config, against `tests/golden/transform_golden.tsv` (from
  `scripts/gen_transform_golden.py`). `transform_unsupported.txt` beside it names the
  ones tocio must reject (none now); when you add support for one, take it off the list.
- `toc_codegen_common.c` holds the text that the C, GLSL and Metal emitters share
  (ACES 1.x curves, ACEScc, HSY, gamma/double log, ACES 2.0, log ops, grading curves); `lean/Tocio/CodegenCommon.lean`
  mirrors it. An op a backend cannot emit must be an error, never skipped.
- FixedFunction styles 34-39 are the ACES 1.x tone curve, white roll-off and
  ACEScc; the spline tables are in `toc_aces1_tables.h` and
  `lean/Tocio/Aces1Tables.lean`. Styles 40-49 are HSY (linear, log, video), the
  gamma-log and the double-log curve.
- `toc_grading.c` lowers GradingTone, GradingRGBCurve and GradingHueCurve to
  `TOC_OP_CURVE`: piecewise quadratics whose floats live in the op's `lut1d` data.
  The Lean mirror is `Grading.lean` (lowering) and `Curve.lean` (evaluation).
  GradingPrimary, ExposureContrast and Allocation become range, exponent and log ops
  in `toc_processor.c`.
- An `ACES_OUTPUT` op has a stage (`toc_aces2_stage`): the whole output transform, or
  one of the ACES 2.0 fixed functions.
- `toc_yaml.c` joins flow collections that span lines before parsing
  (`join_flow_lines`).

### Rules
- `toc_builtins.c` is freestanding core — never use `<math.h>` or libm symbols
- Every new FixedFunction style must have an inverse pair (`_INV = forward+1`)
- GamutComp13 is complex — AOT-C and GLSL codegens fall back to interpreter for it
- Decompose inverse ops at lowering time (not in backends) for backend-agnostic support
- File LUTs follow OpenColorIO's readers (CLF dims/bit depths/styles, CSP
  "CSPLUTV100"); check changes against the PyOCIO oracle in `ref/.pyoracle`
  (run it with `python3.12`). Unsupported CLF nodes must return UNSUPPORTED,
  never be skipped silently. 3D LUTs default to trilinear (OCIO default).
- Hostile input: every parser loop must consume input on each iteration (compare
  bytes as `unsigned char`); LUT loaders check `toc_values_fit` before
  allocating; recursion is depth-capped (YAML 128, transform walk 64)
