# Lean 4 model

Standalone package (`lake build`), pinned to `leanprover/lean4:v4.35.0`, no
Mathlib. Only the Lean core library is used.

## What is modelled and proved

- `NanoZstd/Bitstream.lean` - the zstd bitstream conventions:
  - `bitsOf` / `bitsTo`: little-endian bit lists;
  - `writeBits`: forward writer (LSB first);
  - `readBits`: backward reader (the first bit consumed is the MSB of the
    returned value, matching `BIT_readBits` in the reference decoder).
  - **Proved** `readBits_writeBits`: the reader inverts the writer,
    `readBits (writeBits bs v n) n = some (v % 2^n, bs)`.
  - Supporting arithmetic: `bitsTo_append`, `mod_two_pow_succ`,
    `bitsTo_bitsOf`, `foldl_affine`.

- `NanoZstd/Container.lean` - the OpenEXR chunk value transform:
  - **Proved** `undoStep_deltaStep`: the per-row modular delta step is undone
    exactly, `(p + (v + m - p) % m) % m = v` for `v, p < m`;
  - **Proved** `deltaDec_deltaEnc`: the delta transform roundtrips on
    in-range samples;
  - **Proved** `joinPlanes_splitPlanes`: splitting a segment into byte planes
    and joining them back is the identity for elements `< 256^es`
    (`zipAdd_map_map` and the `Nat.mod_add_div` digit recombination).

- `NanoZstd/RawFrame.lean` - a total model of the raw-block frame path
  (header fields as bits, payload split) with **proved**
  `decodeRawBlock_encode`: decoding a raw block reproduces its payload.

- `NanoZstd/Frame.lean` - an executable model of the complete frame decoder:
  frame header, block loop, raw/RLE/compressed blocks, raw/RLE/Huffman
  (1- and 4-stream, treeless) literals, FSE tables (predefined/RLE/custom/
  repeat), repeat offsets, sequence execution and the XXH64 checksum.

- `NanoZstd/Vectors.lean` - generated differential vectors (zstd frame hex +
  expected bytes) produced by the C harness from libzstd at levels 1/3/9/19
  and from the C encoder, covering every feature above.
  `../test/gen_vectors.c` regenerates it (`make lean-vectors`).

- `NzCheck.lean` - the checker run by `make lean-diff`: decodes every vector
  with the Lean model and compares it byte for byte with the expected output
  (160 vectors, 0 failures).

## Boundaries

`Frame.lean` is an executable model checked against vectors, not a verified
decoder. It uses `partial` recursion (the loops are unbounded), so it is
opaque to the kernel and cannot be the subject of theorems; the verified
pieces are the total models above. The frame format is not invertible in
general, so the proof plan targets those total components: bitstream inverse
(done), container delta inverse (done), byte-plane split inverse (done),
raw-block frame roundtrip (done, `RawFrame.lean`). The two-segment
interleaving and the 24-byte container header are covered by the C
differential test (`test/test_exr.c`), not by Lean.

## Conventions

- Bit lists are `List Nat` with entries 0 or 1, in stream order.
- No `sorry`; the package sets `warningAsError`.
- No Mathlib tactics are used (`omega`, `positivity`, `set`, `conv_lhs` are
  unavailable); proofs use core `rw`/`simp`/`induction`/`split` only.
