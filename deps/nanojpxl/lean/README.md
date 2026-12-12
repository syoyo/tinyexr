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

Vectors cover 16-bit integers, half floats and floats. The float ones include
NaN, infinity, subnormal and -0 patterns (encoder side), and a libjxl file whose
gradient property overflows 32 bits.

Beside the streams, `njcheck` runs the model's rounding on 176 sample pairs
taken from quantised chunks that `nanojpxl_exr.c` wrote and read back.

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
| `Enc.reconstruct32_residuals32` | the same with 32-bit wraparound, for any 32-bit samples |
| `Enc.toSigned32_emod` | every float bit pattern survives being read as a signed integer |
| `saturate32_eq_wrap32` | the gradient lookup rule changes nothing unless a sum overflows |
| `Enc.expand_rle` | run-length tokens expand to the input |
| `Enc.decodeMany_encode` | a prefix-free code decodes what it encodes |
| `Exr.join_split`, `Exr.take_pad`, `Exr.unstack_stack`, `Exr.flatten_cut` | each step of the EXR plane transform is undone |
| `Exr.merge_group` | lines split by sample type (chunk version 2) merge back |
| `Exr.roundMag_bound`, `Exr.roundMag_finite`, `Exr.roundMag_special`, `Exr.roundMag_dvd`, `Exr.roundMag_idem` | quantisation moves a magnitude by less than one step (upwards at most half), keeps finite values finite, leaves infinity and NaN, clears the low bits, and does nothing the second time |
| `Enc.packSigned_mul_div` | with a leaf multiplier, shifting a packed residual divides the residual |

## Lossy chunks

`NanoJpxl/Lossy.lean` models the header of TinyEXR's version 3 chunk (which
channels are lossy, and their stream), with `parse_emit`: it reads back as
written. `lean-diff` also runs `njcheck --chunk` on the file
`test/unit/regression/jxl_lossy.exr`, which the C writer made.

## Not proved

- Anything about VarDCT: the lossy images are not modelled.

- `decode (encode img) = img`.
- That the canonical code built from the lengths is prefix-free (tested only).
- Anything about the C code, or about conformance to ISO/IEC 18181.
- The decoder model: it is executable and tested, with no theorems about it.
