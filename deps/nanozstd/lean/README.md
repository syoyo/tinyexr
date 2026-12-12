# Lean 4 model

Standalone package (`lake build`), pinned to `leanprover/lean4:v4.35.0`, no
Mathlib. Only the Lean core library is used.

## What is modelled

- `NanoZstd/Bitstream.lean` - the zstd bitstream conventions:
  - `bitsOf` / `bitsTo`: little-endian bit lists;
  - `writeBits`: forward writer (LSB first);
  - `readBits`: backward reader (the first bit consumed is the MSB of the
    returned value, matching `BIT_readBits` in the reference decoder).
  - **Proved** `readBits_writeBits`: the reader inverts the writer,
    `readBits (writeBits bs v n) n = some (v % 2^n, bs)`.
  - Supporting arithmetic: `bitsTo_append`, `mod_two_pow_succ`,
    `bitsTo_bitsOf`, `foldl_affine`.
- `NanoZstd/Container.lean` - the OpenEXR chunk transform's value model
  (per-row modular delta). **Proved** `deltaDec_deltaEnc`: the delta undo is
  exact for in-range samples, via `undoStep_deltaStep`.
- `NanoZstd/Frame.lean` - an executable model of the complete frame decoder:
  frame header, block loop, raw/RLE/compressed blocks, raw/RLE/Huffman
  (1- and 4-stream, treeless) literals, FSE tables (predefined/RLE/custom/
  repeat), repeat offsets, sequence execution and the XXH64 checksum.
- `NanoZstd/Vectors.lean` - generated differential vectors (zstd frame hex +
  expected bytes) produced by the C harness from libzstd at levels 1/3/9/19
  and from the C encoder, covering every feature above.
- `NzCheck.lean` - the checker run by `make lean-diff`: decodes every vector
  with the Lean model and compares it byte for byte with the expected output
  (159 vectors, 0 failures).
- `../test/gen_vectors.c` regenerates `NanoZstd/Vectors.lean`
  (`make lean-vectors`).

## Boundaries

`Frame.lean` is an executable model checked against vectors, not a verified
decoder. The frame format is not invertible in general, so the proof plan is
targeted: bitstream inverse (done), container delta inverse (done), byte-plane
split inverse and raw-block frame roundtrip (open).

## Conventions

- Bit lists are `List Nat` with entries 0 or 1, in stream order.
- No `sorry`; the package sets `warningAsError`.
- No Mathlib tactics are used (`omega`, `positivity`, `set`, `conv_lhs` are
  unavailable); proofs use core `rw`/`simp`/`induction`/`split` only.
