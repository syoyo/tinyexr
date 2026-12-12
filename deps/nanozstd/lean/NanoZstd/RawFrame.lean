/-
  nanozstd - total model of the raw-block frame path.

  The full frame decoder in `Frame.lean` is `partial` (unbounded loops), so
  it is opaque to the kernel.  This file models the block layer as a total
  function on bit lists and proves that decoding a raw block reproduces its
  payload.

  The block header is modelled as its three fields in stream order, exactly
  the LSB-first layout of the 24-bit little-endian header value:

    bit 0      Last_Block
    bits 1-2   Block_Type
    bits 3-23  Block_Size

  so `last ++ type ++ size` is the same bit sequence as writing the packed
  header value (`last + 2*type + 8*size`) as 24 bits.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import NanoZstd.Bitstream

namespace NanoZstd

/-- Split a list at `n`. -/
def splitAt (l : List Nat) (n : Nat) : Option (List Nat × List Nat) :=
  if n ≤ l.length then some (l.take n, l.drop n) else none

theorem splitAt_append (a b : List Nat) :
    splitAt (a ++ b) a.length = some (a, b) := by
  unfold splitAt
  rw [List.length_append]
  split
  · rw [List.take_left, List.drop_left]
  · rename_i h
    exact absurd (Nat.le_add_right a.length b.length) h

/-- A raw block: `Last_Block` (1 bit), `Block_Type` = 0 (2 bits), the 21-bit
    block size, then the payload bits. -/
def encodeRawBlock (payload : List Nat) (last : Bool) : List Nat :=
  (if last then [1] else [0]) ++ [0, 0] ++ bitsOf payload.length 21 ++ payload

/-- Decode the first block of a frame.  Only raw blocks are modelled: a
    compressed block returns `none` (the codec itself is the `Frame.lean`
    model). -/
def decodeRawBlock (l : List Nat) : Option (List Nat × Bool × List Nat) :=
  match l with
  | lastBit :: typ0 :: typ1 :: rest =>
    if typ0 != 0 || typ1 != 0 then none
    else
      match splitAt rest 21 with
      | none => none
      | some (sizeBits, rest') =>
        match splitAt rest' (bitsTo sizeBits) with
        | none => none
        | some (payload, rest'') => some (payload, lastBit == 1, rest'')
  | _ => none

/-- Decoding a raw block reproduces its payload. -/
theorem decodeRawBlock_encode (payload : List Nat) (last : Bool)
    (hsize : payload.length < 2 ^ 21) :
    decodeRawBlock (encodeRawBlock payload last) = some (payload, last, []) := by
  have h1 : splitAt (bitsOf payload.length 21 ++ payload) 21 =
      some (bitsOf payload.length 21, payload) := by
    have := splitAt_append (bitsOf payload.length 21) payload
    rwa [bitsOf_length] at this
  have h2 : bitsTo (bitsOf payload.length 21) = payload.length := by
    rw [bitsTo_bitsOf, Nat.mod_eq_of_lt hsize]
  have h3 : splitAt payload payload.length = some (payload, []) := by
    have := splitAt_append payload []
    rwa [List.append_nil] at this
  unfold encodeRawBlock decodeRawBlock
  cases last <;> simp [h1, h2, h3]

end NanoZstd
