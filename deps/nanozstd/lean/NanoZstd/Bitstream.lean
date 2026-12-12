/-
  nanozstd - bitstream model.

  Zstandard bitstreams are written forward, least-significant bit first,
  and read backward from the end.  The last byte carries a single 1-bit end
  marker followed by zero padding, so the useful bits are everything below
  the highest set bit of the last byte.

  The model works on `List Nat` (each entry 0 or 1) in stream order (index 0
  is the first bit written).  The reader consumes bits from the end; the
  first bit it consumes becomes the most significant bit of the value it
  returns - the exact inverse of the writer.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

namespace NanoZstd

def bitsOf (v n : Nat) : List Nat :=
  (List.range n).map (fun i => (v / 2 ^ i) % 2)

def bitsTo (bs : List Nat) : Nat :=
  bs.reverse.foldl (fun acc b => acc * 2 + b) 0

theorem foldl_affine (l : List Nat) (c : Nat) :
    l.foldl (fun acc b => acc * 2 + b) c =
      c * 2 ^ l.length + l.foldl (fun acc b => acc * 2 + b) 0 := by
  induction l generalizing c with
  | nil => simp
  | cons b l ih =>
    simp only [List.foldl_cons, List.length_cons, Nat.zero_mul, Nat.zero_add]
    rw [ih (c * 2 + b), ih b, Nat.pow_succ, Nat.add_mul, Nat.mul_assoc,
      Nat.mul_comm 2 (2 ^ l.length), Nat.add_assoc]

theorem bitsTo_append (xs ys : List Nat) :
    bitsTo (xs ++ ys) = bitsTo ys * 2 ^ xs.length + bitsTo xs := by
  unfold bitsTo
  rw [List.reverse_append, List.foldl_append, foldl_affine, List.length_reverse]

theorem bitsTo_single (b : Nat) : bitsTo [b] = b := by
  simp [bitsTo]

theorem mod_two_pow_succ (v n : Nat) :
    v % 2 ^ n + 2 ^ n * (v / 2 ^ n % 2) = v % (2 ^ n * 2) := by
  let m := 2 ^ n
  let q := v / 2 ^ n
  let r := v % 2 ^ n
  change r + m * (q % 2) = v % (m * 2)
  have hm : 0 < m := Nat.two_pow_pos n
  have hlt : r < m := Nat.mod_lt _ hm
  have hv : m * q + r = v := Nat.div_add_mod v m
  have hq : q = 2 * (q / 2) + q % 2 := (Nat.div_add_mod q 2).symm
  have hq2 : q % 2 ≤ 1 := Nat.le_of_lt_succ (Nat.mod_lt q (by decide))
  have h1 : m * q = (m * 2) * (q / 2) + m * (q % 2) := by
    rw [Nat.mul_assoc, ← Nat.mul_add, ← hq]
  have h2 : v = (m * (q % 2) + r) + (m * 2) * (q / 2) := by
    rw [← hv, h1, Nat.add_comm ((m * 2) * (q / 2)) (m * (q % 2)),
      Nat.add_assoc, Nat.add_comm ((m * 2) * (q / 2)) r, ← Nat.add_assoc]
  have h3 : m * (q % 2) + r < m * 2 := by
    have hle : m * (q % 2) ≤ m := by
      have := Nat.mul_le_mul_left m hq2
      simpa using this
    have := Nat.add_lt_add_of_le_of_lt hle hlt
    rwa [show m * 2 = m + m from by rw [Nat.mul_comm, Nat.two_mul]]
  rw [h2, Nat.add_mul_mod_self_left, Nat.mod_eq_of_lt h3, Nat.add_comm]

theorem bitsOf_length (v n : Nat) : (bitsOf v n).length = n := by
  simp [bitsOf]

/-- Append `n` low bits of `v` to the stream. -/
def writeBits (bs : List Nat) (v n : Nat) : List Nat :=
  bs ++ bitsOf v n

/-- Read `n` bits backward from the stream.  Returns the value and the
    unconsumed prefix, or `none` if the stream is too short. -/
def readBits (bs : List Nat) (n : Nat) : Option (Nat × List Nat) :=
  if n ≤ bs.length then
    some (bitsTo (bs.drop (bs.length - n)), bs.take (bs.length - n))
  else none

/-- The reverse reader inverts the forward writer. -/
theorem bitsTo_bitsOf (v n : Nat) : bitsTo (bitsOf v n) = v % 2 ^ n := by
  induction n with
  | zero => simp [bitsOf, bitsTo, Nat.mod_one]
  | succ n ih =>
    have hsplit : bitsOf v (n + 1) = bitsOf v n ++ [(v / 2 ^ n) % 2] := by
      simp [bitsOf, List.range_succ, List.map_append]
    rw [hsplit, bitsTo_append, ih, bitsTo_single, bitsOf_length]
    rw [Nat.mul_comm (v / 2 ^ n % 2) (2 ^ n),
      Nat.add_comm (2 ^ n * (v / 2 ^ n % 2)) (v % 2 ^ n), mod_two_pow_succ,
      Nat.pow_succ]

theorem readBits_writeBits (bs : List Nat) (v n : Nat) :
    readBits (writeBits bs v n) n = some (v % 2 ^ n, bs) := by
  unfold readBits writeBits
  rw [List.length_append, bitsOf_length]
  split
  · rw [Nat.add_sub_cancel_right, List.drop_left, List.take_left,
      bitsTo_bitsOf]
  · rename_i h
    exact absurd (Nat.le_add_left n bs.length) h

end NanoZstd
