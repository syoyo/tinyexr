# Resume: finish the Safe C port (TinyEXR v3, tocio, texcomp)

Handoff for continuing the **optional strict Safe C (`safecc -fsafe-c`) compile
path** added to this repo. Everything here is current as of the last session.
The C tree is green under GCC/ASan/Lean; this document is only about the
remaining **Safe C level‑3 porting** work.

## HTJ2K

All fourteen HTJ2K translation units are in the strict Safe C ratchet,
including the codec front end, packet encoder, both block decoders, and the
x86 and AArch64 SIMD kernels. Mixed builds share single-pointer layouts at
the codec boundary.

The cleanup and refinement readers use counted input spans and offset cursors.
The checked reader file initializes the forward and reverse streams and
unstuffs MagSgn and significance propagation into typed scratch. AVX2 reverse
unstuffing takes a word loaded by the bounded reader. The packet list owns only
code-block metadata. The input span is passed directly to each block callback.
Decoders with and without a context use the same checked scratch allocation.

The codec front end uses counted channel spans and owned GPU plan buffers.
It borrows a context's scratch for the duration of a decode and restores it
afterward. Reused coefficient planes are cleared before parsing packets so
omitted zero blocks cannot reuse old samples. The freestanding smoke gate
exercises both HTJ2K block variants, repeated and reentrant decode, and CPU
stand-ins for the GPU callbacks.

The 64-bit cleanup and refinement decoder builds under strict Safe C in
`exr_jph_block.c`. It uses owned unsigned scratch for sign-magnitude words and
checks the signed destination span before reconstruction. The same module
builds the significance maps for both precisions and stores 32-bit
sign-magnitude words into signed coefficient planes. Decoder table
initialization publishes one shared const reference after initialization.
Component postprocessing runs through the checked wavelet module.

The 32-bit decoder rounds refinement scratch to four rows at the bottom of
each block. Packet traversal owns its encoded bodies and checks the length of
each GPU callback record before copying it. The SIMD files use typed,
constant-size copies for vector memory access under Safe C. A declarations-only
header supplies x86 ISA attributes and preserves runtime dispatch.

Run `make safe-c-jph-arm-smoke` with an AArch64 C toolchain and QEMU to cover
the actual NEON bodies. Override `ARM_CC`, `ARM_SAFECC`, and `ARM_QEMU` for
local toolchain paths. Include the target sysroot in `ARM_SAFECC` if the
compiler cannot locate the AArch64 headers on its own. The freestanding core
link checks that no standard library or compiler runtime symbols are required.

All 763 HTJ2K corpus entries now pass sanitizer replay. The encoder sizes
Kmax from the transformed coefficients for UINT and FLOAT chunks, which
fixes the three historical round-trip failures. OpenEXR 4.0 reproduced both
mixed HALF/FLOAT regressions bit for bit. Its UINT output differed from the
original pixels with both the previous and corrected encoders.

The AArch64 suite linked with checked HTJ2K objects passed under QEMU,
including the existing NEON comparisons. CUDA dispatch was exercised with
CPU callbacks.

`make regen-jph-corpus` refreshes five encoder-produced HTJ2K chunk seeds for
RGB HALF, FLOAT, UINT, and mixed channels. It verifies lossless round-trip
before publishing each payload. Build the replay binary with
`make fuzz-jph-corpus` and pass it the generated files or the historical seeds.

## PIZ and B44

PIZ and B44/B44A now use owned encoder outputs and are included in the strict
ratchet and the mixed freestanding archive. PIZ's Huffman reader and writer use
bounded spans with offset cursors. Its typed workspace is reused by serial
readers and released by the context. The bounded writer stores raw bytes when
a Huffman packet would fail to shrink the block. B44 uses checked channel
offsets into one contiguous scratch buffer. The freestanding gate exercises
compressed PIZ, B44, and B44A blocks with subsampled UINT and HALF channels.

## Codec dispatch and texture codecs

`exr_codec.c` now passes the strict ratchet with the hosted and in-tree
DEFLATE configurations. The zlib backend uses one atomic selector. The
compressor dispatcher has an owned result shared by the CPU encoders.

The texcomp ratchet now includes BC1, BC3, BC5, ETC2, EAC, and the ETC2
decoder. The surface paths check strided image sizes and use bounded spans
for image and block accesses. The public texture buffer interfaces keep
their existing signatures. `make texcomp-safe-c-test` builds the mixed
archive and exercises the Safe C objects at runtime.

## Freestanding continuation

Context construction and hosted file-reader creation return owned pointers
with optional result status. These files now pass strict Safe C. Private codec
state slots remain in the legacy header so HTJ2K sources can use their existing
interfaces. Spectral memory and callback reads now build in the freestanding
core. Path-based spectral reads live in the stdio adapter.

`make freestanding-lib` and `make safe-c-freestanding-lib` build consumer
archives and check their full symbol closure without standard libraries. The
mixed archive uses bare traps for Safe C checks. Opt-in freestanding Zstandard
uses caller-allocated static workspaces for both encode and decode. The two
Zstandard configurations and compiler modes use separate build directories.
The hosted v3 report is now 3,476 findings, including separately owned HTJ2K.
Both GCC archives and both mixed archives passed the complete-link and smoke
gates. A static x86-64 binary linked without libc also passed a spectral
Zstandard round-trip.

## v3 ratchet complete (current state)

Every first-party `src/*.c` that can be strict Safe C is now in
`SAFE_C_FILES_V3` at 0 findings, including `exr_deflate.c`, `exr_reader.c`
and `exr_writer.c`. `make safe-c-report` totals 45, all in intentional
plain-C files kept outside the ratchet: the `T **` forwarders
(`exr_reader_api.c` 5, `exr_writer_api.c` 4, `exr_deep_api.c` 4,
`exr_convert_api.c` 4, `exr_resize_api.c` 2, `exr_color_api.c` 2,
`exr_vk_api.c` 1, `exr_gpu_api.c` 1) and the pre-thread global table
`exr_simd_table.c` (22).

- **Deflate:** the inflater uses an index-based bit reader. Each call gets the
  input and output spans, and positions are `size_t` indices, never stored
  cursors. The encoder writes through `(dst, cap)` spans.
- **Reader:** the open functions and `exr_reader_block_raw` moved to
  `exr_reader_api.c` over `exr_reader_block_raw_range`. Pixel scatters use
  `exr_flat_plane_bytes` (exr_core.c) to size the plane views.
- **Writer:** the public `exr_save_to_memory(_ctx)`, `exr_writer_create(_ctx)`
  and `exr_writer_finalize_to_memory` live in `exr_writer_api.c`. They forward
  to `exr_save_to_memory_ob`, `exr_writer_new` and `exr_writer_finalize_ob`.
  Per-part state is one `wr_part_state` array. Payloads are `wr_blob`s taken
  from `exr_out_buf`. Image plane tables are passed as `const wr_planes *`.
- New rules learned:
  - Parameters, returns **and `_Unchecked` pointers** are nonnull by default
    at run time. Loading a NULL `_Unchecked` field panics, so write
    `T *_Unchecked _Nullable`. Helpers that may see NULL need `_Nullable` and
    `__counted_by_or_null`.
  - `_Unchecked` does not apply to a pointer-to-pointer field. Store the
    pointer as `const void *_Unchecked` and forge it back to the pointer type
    where it is used.
  - Safe C treats a struct holding an `_Unchecked` pointer as owning, so pass
    it by pointer, not by value.
  - Inside `__unsafe` helpers,
    `__unsafe_forge_bidi_indexable(T *, p, n * sizeof(T))` (the writer's
    `WR_SPAN` / `WR_ALLOC`) gives local views of allocations whose size the
    caller tracks.

Gates passed on the final tree: `safe-c-check`, `c11-gate`, `lib`, `test-c`
(339/0, 9144/0), `freestanding-gate`, `safe-c-freestanding-gate`,
`safe-c-clang-gate`, `libm-free-gate`, `fuzz-corpus`, `codec-diff`,
`lean-diff` (126 files, 0 disagreements), and the Safe C runtime build of
both unit suites (339/0, 9144/0).

Remaining optional work:
- A v3 `safe-c-lib` archive (§5f).
- Grow the tocio and texcomp ratchets.
- A `make bench` comparison of the index-based inflater against the old one,
  which has not been run.

## Earlier continuation

The strict ratchet now checks the configured v3 feature flags. Enabled libdeflate,
ZIP, Zstandard, PXR24, input sources, and channel-list parsing are at zero in
both the hosted default and in-tree DEFLATE configurations. The Linux C11
threaded ratchet passes with either backend, and the pthread implementation
passes its standalone strict check. The tocio and
texcomp headers have the legacy bootstrap and their ratchets now include
`toc_strbuf.c` and `texcomp_uni.c`, respectively.

The v3 report totals are 3,508 with `DEFLATE=auto` and 3,497 with
`DEFLATE=intree`. The totals include the separately owned HTJ2K files. The
scoreboard and estimates below describe the state before this continuation.

Remaining work starts with context and stdio ownership boundaries. The public
context constructor and the private JPH/PIZ slot accessors expose pointer-to-
pointer contracts. Preserve the public ABI and coordinate the JPH slot change
before adding context to the ratchet. Continue the remaining subsystem ports
before adding the mixed v3 Safe C archive.

The Lean aggregate rebuilt in 1m 47s with dependency native objects cached,
compared with 4m 02s under the same cache conditions. The final `make lean-check`
workflow took 2m 53s clean and 3.77s incrementally. Dependency hydration is a
separate `make lean-cache` step. The 82 differential targets, Lean axiom
audit, OpenEXR checks, and serial and threaded sanitizer gates passed.

---

## 0. What "done" looks like

The Safe C path has two tiers:

- **Tier A (done, no work left):** build/check with the safe‑c *toolchain*
  (plain clang), no Safe C rules:
  - `make safe-c-clang-gate`, `make safe-c-clang-lib`
  - `make tocio-safe-c-clang-gate`, `make tocio-safe-c-clang-lib`
  - `make texcomp-safe-c-clang-gate`, `make texcomp-safe-c-clang-lib`
  All pass. `make c11-gate CC=$(SAFECLANG)` also works.
- **Tier B (in progress):** strict `safecc -fsafe-c` checking, a **per-file
  ratchet**. A file "counts as ported" only when it reaches **0 findings** under
  `make safe-c-check` (which uses `-Wall -Wextra -Werror`) **and** is added to
  `SAFE_C_FILES_V3` / `_TOCIO` / `_TEXCOMP`.

Completion target for this task: **every first-party `.c` in `src/`,
`sandbox/tocio/src/`, `tools/texcomp/src/` at 0 findings and seeded**, with
vendored deps (`deps/*`, `third_party/*`) left as `-isystem` trusted plain C.
`make safe-c-report` should print `0` for every first-party file.

Out of scope / do **not** touch:
- DWA (DWAA/DWAB) — intentionally unsupported; do not implement.
- HTJ2K is owned separately. Coordinate before refactoring. Its strict Safe C
  port is covered in the HTJ2K section above.
- The legacy v1 single-header `tinyexr.h` at the repo root and its test.

---

## 1. Historical scoreboard

```
$ make safe-c-report            # safecc over all src/*.c, ownership ON
total=3568      (started at 4202)
```

### Already ported + seeded (0 findings)
`src/`: `exr_math.c exr_freestanding.c exr_libdeflate.c exr_simd_neon.c
exr_util_simd_neon.c exr_jph_simd_neon.c exr_thread.c exr_tonemap.c
exr_half.c exr_rle.c`
`tools/texcomp/src/`: `texcomp_math.c`

### Remaining v3 findings (per file, descending)
```
383 exr_writer.c
283 exr_piz.c
184 exr_reader.c
173 exr_deflate.c        (blocks exr_zip/exr_pxr24; see §5)
138 exr_deep.c
111 exr_simd_x86.c
105 exr_core.c
104 exr_color.c
 95 exr_mip.c
 93 exr_cpu.c
 81 exr_b44.c
 79 exr_convert.c
 71 exr_fpnge.c
 62 exr_spectral.c
 55 exr_source_part.c
 53 exr_resize.c
 37 exr_util_simd_x86.c
 35 exr_pxr24.c
 23 exr_codec.c
 21 exr_stdio.c
 16 exr_attr.c
 14 exr_source.c
  7 exr_zip.c
  6 exr_context.c
  4 exr_zstd.c
  1 exr_vk_vulkan.c
  1 exr_gpu_cuda.c
```

### Remaining tocio findings (~1281 across 21 files)
```
274 toc_math.c   134 toc_yaml.c   118 toc_csp.c     116 toc_builtins.c
 92 toc_clf.c     63 toc_lut.c     62 toc_processor.c 44 toc_interp.c
 42 toc_lutfile.c 42 toc_core.c    37 toc_aces2.c     36 toc_interp_simd_neon.c
 36 toc_freestanding.c 35 toc_codegen_c.c 33 toc_codegen_glsl.c
 32 toc_config.c  27 toc_codegen_metal.c 24 toc_jit.c    12 toc_stdio.c
 11 toc_strbuf.c  11 toc_interp_simd_x86.c
```
`SAFE_C_FILES_TOCIO` is empty — **tocio headers are not yet marked `legacy`**,
so porting a tocio `.c` first requires the header bootstrap in §4.

### Remaining texcomp findings (~432 across 16 files)
```
207 texcomp_astc.c   77 texcomp_astc_decode.c  45 texcomp.c   34 texcomp_bc7.c
 17 texcomp_bc6h.c   11 texcomp_bc5.c          10 texcomp_astc_hdr.c
  8 texcomp_bc6h_decode.c  6 texcomp_bc3.c     4 texcomp_etc2_decode.c
  4 texcomp_bc1.c     3 texcomp_etc2.c         3 texcomp_eac.c
  2 texcomp_uni.c     1 texcomp_cli.c          0 texcomp_math.c (done)
```

---

## 2. Toolchain and commands

Safe C = a Clang fork. `safecc` = `clang -fsafe-c` (rules ON, cannot be
weakened); `clang` in the same tree = plain C.

```
SAFE_C_DIR ?= /mnt/data/local/safe-c-linux-x86_64   # Safe C 0.4.6, clang 24
# bin/safecc  bin/clang  bin/safec++  lib/clang/24/include/safec.h
```

Key make targets (root `Makefile`, "Safe C compile path" section ~line 276):

```
make safe-c-check          # safecc -fsyntax-only on $(SAFE_C_FILES_V3), -Werror
make tocio-safe-c-check    # ... $(SAFE_C_FILES_TOCIO)
make texcomp-safe-c-check  # ... $(SAFE_C_FILES_TEXCOMP)
make safe-c-report         # non-gating: per-file finding counts over src/*.c
make safe-c                # safe-c-clang-gate + safe-c-clang-lib + safe-c-check
make safe-c-clang-gate     # Tier A (safe-c clang, strict C11)
make tocio-safe-c-lib      # safecc objects -> build/libtocio-safec.a
make texcomp-safe-c-lib    # Safe C ratchet + C11 objects -> build/libtexcomp-safec.a
make texcomp-safe-c-test   # run the texcomp suite against the mixed archive
# knobs: SAFE_C_OWNERSHIP=0 -> -mllvm -safe-c-ownership=false
```

Ratchet lists (edit these to seed a newly clean file):

```make
SAFE_C_FILES_V3     ?= src/exr_math.c ... src/exr_rle.c
SAFE_C_FILES_TOCIO  ?=
SAFE_C_FILES_TEXCOMP ?= tools/texcomp/src/texcomp_math.c
```

Manual per-file check (matches `-Werror`; use this while iterating):

```sh
SC=/mnt/data/local/safe-c-linux-x86_64/bin/safecc
INC="-Iinclude -Isrc -isystem deps/zstd -isystem deps/math \
     -isystem deps/libdeflate -isystem third_party/cuew -isystem third_party/vkew"

# v3
$SC -std=c11 -Wall -Wextra -Werror $INC -ferror-limit=0 -fsyntax-only src/FILE.c
# tocio
$SC -std=c11 -Wall -Wextra -Werror -Isandbox/tocio/include -Isandbox/tocio/src \
    -ffp-contract=off -ferror-limit=0 -fsyntax-only sandbox/tocio/src/FILE.c
# texcomp
$SC -std=c11 -Wall -Wextra -Werror -Itools/texcomp/include -Iinclude -Isrc \
    -Iexamples/common -Ideps/math -ferror-limit=0 -fsyntax-only tools/texcomp/src/FILE.c
```

---

## 3. Hard-won Safe C rules (read this before editing)

These were learned the hard way; most "why won't it compile" time is one of them.

1. **`#pragma clang safe_c legacy` hides annotations inside that header.**
   `include/exr.h` and `src/exr_internal.h` are marked legacy (guarded by
   `#ifdef __SAFE_C__`). A type/`_Owned`/`_Nullable` declared *inside* a legacy
   header is trusted but **its annotations are not enforced**. To use an owned
   type from a checked `.c`, the type must come from a **non-legacy** header
   included **before** the legacy one. That is why checked files do:
   ```c
   #include "exr_out_buf.h"   /* non-legacy: keeps _Owned visible */
   #include "exr_internal.h"
   #include "exr_safec_helpers.h"
   ```
   (Same pattern will be needed for tocio/texcomp headers.)

2. **`__unsafe` does NOT lift `-fbounds-safety` span checks.** `__unsafe` on a
   function lifts ownership/null rules but pointer arithmetic / subscripts on a
   `__single` pointer still error. `__unsafe _No_bounds_checks` only removes
   *run-time* checks (and itself requires `__unsafe` on the function). For
   compile-time freedom on audited code use **`__unsafe_indexable`** on the
   pointers and keep the hand-written bounds checks, e.g.
   `exr_rle_expand_only` / `rle_encode`.

3. **`__counted_by(N)` on a local cannot reference a parameter** ("cannot refer
   to declaration of a different lifetime"). Only parameter→parameter and
   field→parameter forms work. For locals, use `_Owned`/plain and
   `__unsafe_forge_bidi_indexable` where needed.

4. **`_Owned` locality matters.**
   - Declare locals that receive an owner as `uint8_t *_Owned _Nullable x`.
   - Reassigning an owned field/param needs `(void)_Take(place);` first
     ("may still own memory").
   - Assigning a plain (non-owned) pointer *into* an owned field is rejected;
     the RHS must be owned or forged.

5. **`void *` → typed casts are rejected.** Use the audited helper
   `exr_safec_malloc_u8` in `src/exr_safec_helpers.h`
   (`__unsafe` + `__unsafe_forge_bidi_indexable`, `__counted_by(n)`), and
   `exr_safec_free` for frees (because `exr_free` in the legacy header has "no
   ownership contract"). Also `uint8_t **` out-params have "no rule" — replace
   with `exr_out_buf *` (see §6).

6. **Library calls with no ownership contract** (`exr_predictor_decode`,
   `exr_free`, `exr_malloc`, … declared in the legacy header) must be called
   from a tiny `__unsafe` wrapper, e.g.
   `__unsafe static void rle_predictor_decode(uint8_t *p, size_t n){ exr_predictor_decode(p,n); }`.
   A `__unsafe { }` *block* does not satisfy this; mark the *function*.

7. **Stock-clang nullability.** `safe-c-clang-gate` compiles with the safe-c
   `clang` (no `-fsafe-c`) and warns under `-Wnullability-completeness` once a
   header mentions `_Nullable`. Wrap such headers in
   `#pragma clang assume_nonnull begin/end` (guarded by `#if defined(__clang__)`)
   — Safe C accepts the pragma too.

8. **`safec.h`** is vendored at `src/safec.h` (verbatim from the toolchain;
   annotations are no-ops on GCC/MSVC). `src/exr_internal.h` includes it.

9. **`safecc` ICEs** (`ClangIR ... Not Yet Implemented: RecoveryExpr`) when you
   take `&` of a `_Owned` pointer to feed a `T **` API. That is the signal to
   restructure the `T **` API, not to fight the cast.

10. **Keep output bit-identical.** Restructures are mechanical; verify with the
    gates in §8. Aggressive-loop warnings can expose real OOB (see the
    `tocio_vectors.c` bug fixed in this repo).

---

## 4. Bootstrap for tocio / texcomp headers (do this first)

tocio and texcomp public headers are not yet `legacy`, so checking a `.c`
floods with findings *inside the headers*. Mirror the v3 bootstrap:

- In `sandbox/tocio/include/tocio.h` and `sandbox/tocio/src/toc_internal.h`:
  ```c
  #ifdef __SAFE_C__
  #pragma clang safe_c legacy
  #endif
  ```
  (place after the include guard's `#define`). Same for
  `tools/texcomp/include/texcomp.h` and `tools/texcomp/src/texcomp_internal.h`.
- Add an owned-output struct for tocio/texcomp if their compress APIs use
  `T **` (see `src/exr_out_buf.h` for the model; make a per-project non-legacy
  header, include it **before** the legacy header in checked `.c`).
- Add per-project `_Owned`/forge helpers analogous to
  `src/exr_safec_helpers.h` if needed (tocio uses `toc_malloc`/`toc_free`,
  texcomp uses `exr_malloc`/`tc_*`).

Do these once; then port files one at a time.

---

## 5. Blockers to clear in order

### 5a. DEFLATE `T **` restructure (unblocks exr_zip, exr_pxr24, exr_zstd, …)
`exr_zlib_deflate_fn` is
```c
typedef exr_result (*exr_zlib_deflate_fn)(const exr_allocator *a,
            const uint8_t *src, size_t n, uint8_t **out_data, size_t *out_size);
```
in `src/exr_internal.h` (~line 1247). It is defined in
`src/exr_deflate.c` (`exr_deflate_zlib`) and `src/exr_libdeflate.c`
(`exr_ld_deflate_zlib`), assigned in `src/exr_codec.c`, and called from
`src/exr_zip.c` and `src/exr_pxr24.c`.

Plan: change the type + both definitions + assignment + all callers to
`exr_out_buf *out` (same shape as `exr_rle_compress` already uses):
```c
/* exr_internal.h */
typedef exr_result (*exr_zlib_deflate_fn)(const exr_allocator *a,
            const uint8_t *src, size_t n, exr_out_buf *out);
```
Inside the definitions, replace `*out_data = …; *out_size = …;` with
`out->data` / `out->size` / `out->status` and initialise
`out->size = 0; out->status = EXR_SUCCESS;`. The "store raw" fallbacks
allocate via `exr_safec_malloc_u8`/`exr_malloc` and assign with
`(void)_Take(out->data);` like `exr_rle_compress`.

Then finish `exr_zip.c` (it currently sits at 7 findings; the partial
restructure was reverted to avoid the ICE — see §3.9). After deflate is
`exr_out_buf`, redo `exr_zip_compress` with `exr_out_buf`, `exr_safec_malloc_u8`,
`_Owned` locals, `__unsafe` wrappers for `exr_predictor_decode`/
`exr_interleave_decode`, and `memcpy`→loop. Then `exr_zstd.c` (4 findings,
same `uint8_t **` shape) and `exr_pxr24.c`.

### 5b. Remaining small v3 files (do these next, they are mostly the same shapes)
- `exr_context.c` (6): `exr_calloc` void*→typed (use a typed helper), `*out=NULL`
  on `exr_context **` (T** / nullable pointee), nullable returns on nonnull
  signatures, and a `ctx->alloc = *a` "read bytes into pointer-holding struct"
  (read into a pointer-free buffer / `__unsafe`).
- `exr_attr.c` (16): `exr_channel **out_channels` (T**), `exr_malloc`/`calloc`
  casts, `memcpy(ch.name, …)`, `exr_rd_i32(data+pos)`, `chans[count-1]`.
- `exr_source.c` (14): `void*→uint*`, `memcpy` spans, and `__counted_by` on
  struct members `exr_input_buffer::data`, `exr_reader::mem`, `exr_reader::parts`.
- `exr_stdio.c` (21): stdio `fread/fwrite` span contracts + `void*`.
- `exr_gpu_cuda.c` / `exr_vk_vulkan.c` (1 each): `T **` create
  (`*out = NULL`, nullable pointee) in `exr_gpu.h` / `exr_vk.h`; those headers
  also need the legacy bootstrap or a `_Nullable`/T** fix. Note
  `exr_gpu_cuda.c` does **not** include `exr_internal.h`/`safec.h`, so a bare
  `__unsafe` there is an unknown identifier under GCC — include `safec.h` (or
  avoid `__unsafe`) if touching it.

### 5c. Larger v3 files
`exr_codec.c`, `exr_deep.c`, `exr_writer.c`, `exr_reader.c`, `exr_core.c`,
`exr_piz.c`, `exr_deflate.c`, `exr_color.c`, `exr_convert.c`, `exr_mip.c`,
`exr_cpu.c`, `exr_b44.c`, `exr_fpnge.c`, `exr_spectral.c`, `exr_source_part.c`,
`exr_resize.c`, `src/exr_simd_x86.c`, `src/exr_util_simd_x86.c` (SIMD:
`__attribute__((target(...)))` and `restrict` → wrap/`__unsafe`/
`#pragma clang safe_c legacy` or leave SIMD out of the ratchet; the scalar
kernels are the source of truth per AGENTS.md).
`exr_half.c` already done; `exr_simd_neon.c` etc. are 0.

### 5d. tocio (after §4 bootstrap)
Start with leaf/robustness files: `toc_strbuf.c` (11), `toc_core.c` (42),
`toc_lutfile.c` (42), `toc_interp.c` (44); then `toc_processor.c`, `toc_config.c`,
`toc_lut.c`, `toc_clf.c`, `toc_csp.c`; `toc_builtins.c` (116, freestanding —
remember "no libm in `toc_builtins.c`"); `toc_yaml.c` (134, untrusted parser);
`toc_math.c` (274) and the SIMD/JIT/codegen files last. Files with
`toc_mul_ovf` already guard `__builtin_mul_overflow` for `__SAFE_C__`.
Tocio build flags: `-Isandbox/tocio/include -Isandbox/tocio/src
-ffp-contract=off`. Keep the freestanding gate green
(`make tocio-freestanding-gate`) — it nm-scans for libc/libm.

### 5e. texcomp (after §4 bootstrap)
`texcomp_uni.c` (2), `texcomp_eac.c` (3), `texcomp_etc2.c` (3),
`texcomp_bc1.c` (4), `texcomp_bc3.c` (6, `__counted_by` on defs + header
contracts), `texcomp_bc5.c` (11), `texcomp_bc6h.c` (17), `texcomp_bc7.c` (34),
`texcomp_astc_decode.c` (77), `texcomp_astc.c` (207), `texcomp.c` (45),
`texcomp_cli.c` (1). Public header is `tools/texcomp/include/texcomp.h` +
`src/texcomp_internal.h`; annotate header and definition together
(`__counted_by` on a definition conflicts unless the header matches).
Keep `make texcomp-test`, `make texcomp-uni-gate`, `make texcomp-bc6h-gate`,
`make tools-test` green.

### 5f. Final: v3 `safe-c-lib`
`make safe-c-lib` for v3 does not exist yet because vendored zstd/libdeflate
must stay plain C. A complete `libtinyexr3-safec.a` needs first-party `src/*.c`
compiled with `safecc` **plus** `deps/zstd/tinyexr_zstd.c` +
`deps/libdeflate/*.c` compiled with `$(SAFECLANG)` into the same archive.
(The `tocio-safe-c-lib` / `texcomp-safe-c-lib` targets exist, but they
only succeed once their sources are ported; they build with `SAFECC`.)

---

## 6. The `exr_out_buf` pattern (reference)

Already in this repo and used by `exr_rle.c`:

```c
/* src/exr_out_buf.h  (non-legacy; include before exr_internal.h) */
typedef struct { uint8_t *_Owned _Nullable data; size_t size; exr_result status; } exr_out_buf;
```
```c
/* usage in a checked .c */
exr_result f(..., exr_out_buf *out) {
    uint8_t *_Owned _Nullable z = exr_safec_malloc_u8(a, n);
    if (!z) { out->status = EXR_ERROR_OUT_OF_MEMORY; return out->status; }
    out->size = n;
    (void)_Take(out->data); out->data = z;
    return EXR_SUCCESS;
}
```
Callers:
```c
exr_out_buf ob = {0, 0, EXR_SUCCESS};
exr_result rc = f(..., &ob);
*out = ob.data; *out_size = ob.size;
```
`exr_out_buf` lives in `src/exr_out_buf.h` because `exr_internal.h` is legacy
(§3.1). For tocio/texcomp, create analogous non-legacy header(s).

---

## 7. Error-class → fix playbook (cheat sheet)

| safecc message (snippet) | fix |
|---|---|
| `array subscript on single pointer 'p' … constant index 0` | add `__counted_by(n)` to `p`, or `__unsafe_indexable` + manual checks + `__unsafe` fn |
| `pointer arithmetic on single pointer 'p'` | same as above |
| `converting 'void *' to 'T *'` | `exr_safec_malloc_u8` / an audited `__unsafe` typed wrapper |
| `a pointer to a pointer parameter has no rule` | replace `T **` with `exr_out_buf *` (or a struct that holds the pointer) |
| `storing nullable pointer into the pointee of 'out'` | pointee is nonnull; make it `_Nullable` or restructure |
| `returning nullable pointer from … nonnull` | mark the return `_Nullable` (in a **non-legacy** header/def) |
| `'x' may still own memory when given another value` | `(void)_Take(x);` before the store |
| `the result is an owner; keep it in an '_Owned' variable` | declare the local `_Owned _Nullable` |
| `'_Owned' … may be used in … legacy header hides it` | include the non-legacy type header first |
| `has no ownership contract; call from … '__unsafe'` | tiny `__unsafe` wrapper function (not a block) |
| `safe has no rules for the attribute …` (`no_sanitize`) | `#if !defined(__SAFE_C__)` around the attribute (done for `EXR_NO_SANITIZE_SIO`) |
| `__attribute__((target(...)))` / `restrict` / `__builtin_*` | wrap `__unsafe`, `#pragma clang safe_c legacy` for SIMD headers, or leave SIMD out of the ratchet |
| `ClangIR … RecoveryExpr` ICE | you took `&` of `_Owned` for a `T **`; restructure that API |
| `memcpy/memset` `__sized_by` mismatch | replace with a byte loop inside an `__unsafe`/manual-checked routine |

---

## 8. Validation (run after every file; must stay green)

```
make safe-c-check                 # the ratchet (your newly seeded file included)
make safe-c-report                # track the total going down
make c11-gate                     # plain GCC build of every src/*.c
make test-c                       # ASan+UBSan reader tests
make test-c-threads               # threaded tests
make fuzz-corpus                  # ASan+UBSan+LSan corpus replay
make tools-test                   # texcomp/resize/texpipe/envmap/ptex gates
make tocio-test tocio-freestanding-gate tocio-fuzz   # tocio
make texcomp-test texcomp-uni-gate texcomp-bc6h-gate # texcomp
make libm-free-gate freestanding-gate
make lean-check                   # lean model still builds
make lean-diff codec-diff         # Lean oracle vs C (bit-identical)
# secret scan (AGENTS.md):
gitleaks detect --source . --no-banner --redact
~/go/bin/trufflehog git "file:///mnt/nvme02/work/tinyexr" \
    --results=verified,unknown --no-update --fail
```

Notes:
- `make safe-c-check` uses `-Wall -Wextra -Werror`, which can surface extra
  `-Wbounds-safety-*` warnings that plain `safecc` (no `-Werror`) does not.
  Always validate with the make target, not just the bare command.
- `make safe-c-clang-gate` (Tier A) must also stay green: it catches
  nullability-completeness and GCC-incompatible uses.
- `make clean` when switching compilers/flags; object flags are not tracked.

---

## 9. Constraints / conventions

- Keep changes **bit-identical** in output; run `lean-diff` / `codec-diff` /
  `fuzz-corpus` after restructures.
- Every new file needs the BSD-3-Clause header (see existing files). Vendored
  `src/safec.h` keeps its upstream Apache-2.0+LLVM-exception header + `NOTICE`.
- Do not use `_Owned`/`__unsafe` to hide logic errors; annotate honestly and
  only mark truly audited routines `__unsafe`.
- `-fsafe-c` cannot be weakened; there is no `-fno-bounds-safety` escape.
- `SAFE_C_OWNERSHIP=0` (`-mllvm -safe-c-ownership=false`) is available to
  temporarily reduce noise while learning a file, but a **seeded** file must
  pass with ownership ON (the default).

---

## 10. Files added/changed by the Safe C work so far

New (untracked until committed):
```
src/safec.h                 # vendored Safe C annotation header (no-op on GCC)
src/exr_out_buf.h           # non-legacy owned-output struct (_Owned data)
src/exr_safec_helpers.h     # exr_safec_malloc_u8 / exr_safec_free / assume_nonnull
```
Modified (Safe C related): `Makefile`, `AGENTS.md`, `NOTICE`, `include/exr.h`,
`src/exr_internal.h`, `src/exr_b44.c`, `src/exr_codec.c`, `src/exr_cpu.c`,
`src/exr_deep.c`, `src/exr_half.c`, `src/exr_rle.c`, `src/exr_thread.c`,
`src/exr_tonemap.c`, `src/exr_zip.c` (const fix only),
`test/unit/test_exr_streaming.c`, `sandbox/tocio/src/toc_internal.h`,
`tools/texcomp/src/texcomp.c`.
Also modified for the Lean-build optimization + gate fixes (separate task):
`lean/lakefile.lean`, `lean/README.md`, `test/v3/codec_diff.c`,
`test/v3/tocio_vectors.c`.

---

## 11. Copy-paste resuming prompt

> Continue the Safe C port in `/mnt/nvme02/work/tinyexr-tocio` (see
> `resume-safe-c.md`, `AGENTS.md`, and the "Safe C compile path" section of the
> `Makefile`). The toolchain is at `/mnt/data/local/safe-c-linux-x86_64`
> (`bin/safecc` = `clang -fsafe-c`, `bin/clang` = plain).
>
> State: Tier A passes. All HTJ2K translation units are in the strict v3
> ratchet. See the sections at the top of this document for progress on the
> other codecs and run `make safe-c-report` for a current baseline. Read the rules in
> `resume-safe-c.md` §3 first (legacy hides `_Owned`; include
> `src/exr_out_buf.h` before `src/exr_internal.h`; `__unsafe` does not lift
> `-fbounds-safety`; `__counted_by` on locals can't use params; `void*`/`T**`
> need `exr_safec_malloc_u8`/`exr_out_buf`; library calls need `__unsafe`
> wrapper functions).
>
> Next steps, in order:
> 1. Restructure the DEFLATE `exr_zlib_deflate_fn` `uint8_t **` contract to
>    `exr_out_buf *` across `src/exr_internal.h`, `src/exr_deflate.c`,
>    `src/exr_libdeflate.c`, `src/exr_codec.c`, `src/exr_zip.c`,
>    `src/exr_pxr24.c` (§5a). This clears the Safe C ICE and unblocks zip/zstd.
> 2. Port `src/exr_zip.c` (7), `src/exr_zstd.c` (4), `src/exr_context.c` (6),
>    `src/exr_attr.c` (16), `src/exr_source.c` (14), `src/exr_stdio.c` (21) to
>    0 findings; seed each in `SAFE_C_FILES_V3`.
> 3. Bootstrap tocio/texcomp headers with guarded `#pragma clang safe_c legacy`
>    (§4), then port the small tocio/texcomp files listed in §5d/§5e and seed
>    them in `SAFE_C_FILES_TOCIO` / `_TEXCOMP`.
> 4. Work up the larger v3 files; leave `src/exr_jph.c`/`src/exr_jph_simd.c`
>    (owned separately) and DWA untouched.
> 5. Add the v3 `safe-c-lib` (first-party `safecc` + vendored deps via
>    `SAFECLANG`) (§5f).
>
> For each file: iterate with the per-file `safecc -Werror -fsyntax-only`
> command in §2, then run the full gate set in §8 (`safe-c-check`,
> `safe-c-report`, `c11-gate`, `test-c`, `fuzz-corpus`, `tools-test`,
> `tocio-*`, `texcomp-*`, `lean-check`, `lean-diff`, `codec-diff`) plus the
> gitleaks/trufflehog scans. Do not seed a file until it is 0 findings with
> ownership ON and all gates pass. Report the per-file before/after counts and
> the new `safe-c-report` total.
