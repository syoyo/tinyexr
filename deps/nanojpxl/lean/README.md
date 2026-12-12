# Lean 4 model of nanojpxl

Standalone package (no Mathlib), warnings are errors, no `sorry`.

    lake build          # the library
    lake exe njcheck    # the vectors (regenerate with `make -C .. lean-vectors`)
    lake exe njcheck file.jxl pixels.raw ...   # any file against raw samples

## What `njcheck` checks, per vector

- The model decodes libjxl's files to the original pixels.
- The encoder model produces the same bytes as the C encoder, and the model
  decodes them.
- The canonical code the encoder built is prefix-free.

The vectors are small. The C decoder itself is checked against libjxl output,
not against this model.

## What is proved

| Theorem | Statement |
|---|---|
| `valOf_bitsOf`, `takeBits_bitsOf` | a written bit field reads back |
| `getBit_packBytes` | packing bits into bytes preserves every bit |
| `unpackSigned_packSigned` | signed packing is inverted |
| `literalToken_join`, `lengthToken_join` | the encoder's token splits are rebuilt by the decoder's `join` |
| `Enc.reconstruct_residuals` | residual coding is undone for any causal predictor |
| `Enc.expand_rle` | run-length tokens expand to the input |
| `Enc.decodeMany_encode` | a prefix-free code decodes what it encodes |
| `Exr.join_split`, `Exr.take_pad`, `Exr.unstack_stack`, `Exr.flatten_cut` | each step of the EXR plane transform is undone |

## Not proved

- `decode (encode img) = img`.
- That the canonical code built from the lengths is prefix-free (tested only).
- Anything about the C code, or about conformance to ISO/IEC 18181.
- The decoder model: it is executable and tested, with no theorems about it.
