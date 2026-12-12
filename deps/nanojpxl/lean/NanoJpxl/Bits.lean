/-
  nanojpxl - bit-level conventions of the JPEG XL codestream.

  Bits are stored least-significant first within each byte and each field.
  The decoder reads by bit position from a `ByteArray`; reads past the end
  yield zero bits and are reported by the caller (`pos ≤ 8 * size`).

  Proved: the reader inverts the writer, both on bit lists and after packing
  into bytes; signed packing and the hybrid-integer split are invertible.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

namespace NanoJpxl

/-! ## Writer side: bit lists -/

/-- The `n` low bits of `v`, least significant first. -/
def bitsOf : Nat → Nat → List Bool
  | _, 0 => []
  | v, n + 1 => (v % 2 == 1) :: bitsOf (v / 2) n

/-- Value of a little-endian bit list. -/
def valOf : List Bool → Nat
  | [] => 0
  | b :: bs => b.toNat + 2 * valOf bs

theorem bitsOf_length (v n : Nat) : (bitsOf v n).length = n := by
  induction n generalizing v with
  | zero => rfl
  | succ n ih => simp [bitsOf, ih]

theorem toNat_mod_two (v : Nat) : (v % 2 == 1).toNat = v % 2 := by
  rcases Nat.mod_two_eq_zero_or_one v with h | h <;> simp [h]

theorem valOf_bitsOf (v n : Nat) : valOf (bitsOf v n) = v % 2 ^ n := by
  induction n generalizing v with
  | zero => simp [bitsOf, valOf, Nat.mod_one]
  | succ n ih =>
    rw [bitsOf, valOf, ih, toNat_mod_two, Nat.pow_succ', Nat.mod_mul]

/-- Read `n` bits from the front of a bit list. -/
def takeBits (bs : List Bool) (n : Nat) : Option (Nat × List Bool) :=
  if n ≤ bs.length then some (valOf (bs.take n), bs.drop n) else none

/-- The reader inverts the writer. -/
theorem takeBits_bitsOf (v n : Nat) (rest : List Bool) :
    takeBits (bitsOf v n ++ rest) n = some (v % 2 ^ n, rest) := by
  have hl : (bitsOf v n).length = n := bitsOf_length v n
  unfold takeBits
  rw [ite_eq_left (by simp [hl]), List.take_left' hl, List.drop_left' hl, valOf_bitsOf]

/-- Pack a bit list into bytes, zero padded. -/
def packBytes (bs : List Bool) : List UInt8 :=
  match bs with
  | [] => []
  | b :: rest =>
    UInt8.ofNat (valOf ((b :: rest).take 8)) :: packBytes ((b :: rest).drop 8)
termination_by bs.length
decreasing_by simp [List.length_drop]; omega

/-! ## Reader side: byte arrays -/

/-- Bit `i` of the stream, zero past the end. -/
def getBit (d : ByteArray) (i : Nat) : Bool :=
  if h : i / 8 < d.size then (d[i / 8].toNat / 2 ^ (i % 8)) % 2 == 1 else false

/-- `n` bits starting at bit `pos`, least significant first. -/
def peekBits (d : ByteArray) (pos : Nat) : Nat → Nat
  | 0 => 0
  | n + 1 => (getBit d pos).toNat + 2 * peekBits d (pos + 1) n

theorem peekBits_eq_valOf (d : ByteArray) (pos n : Nat) (bs : List Bool)
    (hl : bs.length = n) (h : ∀ i (hi : i < bs.length), getBit d (pos + i) = bs[i]) :
    peekBits d pos n = valOf bs := by
  induction n generalizing pos bs with
  | zero =>
    have : bs = [] := List.eq_nil_of_length_eq_zero hl
    subst this; rfl
  | succ n ih =>
    cases bs with
    | nil => simp at hl
    | cons b tl =>
      have h0 : getBit d pos = b := by
        have := h 0 (by simp)
        simpa using this
      have htl : peekBits d (pos + 1) n = valOf tl := by
        refine ih (pos + 1) tl (by simpa using hl) ?_
        intro i hi
        have := h (i + 1) (by simp; omega)
        simpa [Nat.add_assoc, Nat.add_comm 1 i] using this
      simp [peekBits, valOf, h0, htl]

/-! ## Bytes written by the packer read back bit for bit -/

theorem valOf_lt (l : List Bool) : valOf l < 2 ^ l.length := by
  induction l with
  | nil => simp [valOf]
  | cons b tl ih =>
    have hb : b.toNat ≤ 1 := by cases b <;> simp
    simp only [valOf, List.length_cons, Nat.pow_succ']
    omega

theorem valOf_bit (l : List Bool) (i : Nat) :
    (valOf l / 2 ^ i % 2 == 1) = l.getD i false := by
  induction l generalizing i with
  | nil => simp [valOf]
  | cons b tl ih =>
    have hb : b.toNat < 2 := by cases b <;> simp
    cases i with
    | zero =>
      have : (b.toNat + 2 * valOf tl) % 2 = b.toNat := by omega
      simp only [valOf, Nat.pow_zero, Nat.div_one, this, List.getD_cons_zero]
      cases b <;> rfl
    | succ i =>
      have : (b.toNat + 2 * valOf tl) / 2 = valOf tl := by omega
      simp only [valOf, Nat.pow_succ', ← Nat.div_div_eq_div_mul, this,
        List.getD_cons_succ]
      exact ih i

/-- Bit `i` of a byte list, zero past the end. -/
def listBit (l : List UInt8) (i : Nat) : Bool :=
  ((l.getD (i / 8) 0).toNat / 2 ^ (i % 8)) % 2 == 1

theorem getBit_eq_listBit (l : List UInt8) (i : Nat) :
    getBit ⟨l.toArray⟩ i = listBit l i := by
  unfold getBit listBit
  by_cases h : i / 8 < l.length
  · have h' : i / 8 < (ByteArray.mk l.toArray).size := by simpa [ByteArray.size] using h
    rw [dite_eq_left h']
    simp [ByteArray.getElem_eq_getElem_data, h]
  · have h' : ¬ i / 8 < (ByteArray.mk l.toArray).size := by simpa [ByteArray.size] using h
    rw [dite_eq_right h']
    simp [Nat.le_of_not_lt h]

theorem listBit_packBytes (bs : List Bool) (i : Nat) :
    listBit (packBytes bs) i = bs.getD i false := by
  induction h : bs.length using Nat.strongRecOn generalizing bs i with
  | ind n ih =>
    cases bs with
    | nil => simp [packBytes, listBit]
    | cons b rest =>
      rw [packBytes]
      by_cases hi : i < 8
      · have h1 : i / 8 = 0 := by omega
        have h2 : i % 8 = i := by omega
        have hv : valOf ((b :: rest).take 8) < 256 := by
          have := valOf_lt ((b :: rest).take 8)
          have hle : ((b :: rest).take 8).length ≤ 8 := by
            simp [List.length_take]; omega
          exact Nat.lt_of_lt_of_le this (Nat.pow_le_pow_right (by omega) hle)
        unfold listBit
        rw [h1, h2, List.getD_cons_zero, UInt8.toNat_ofNat_of_lt' hv, valOf_bit]
        simp only [List.getD_eq_getElem?_getD]
        rw [List.getElem?_take_of_lt hi]
      · have h1 : i / 8 = (i - 8) / 8 + 1 := by omega
        have h2 : i % 8 = (i - 8) % 8 := by omega
        have hrec := ih ((b :: rest).drop 8).length
          (by simp [List.length_drop] at h ⊢; omega) ((b :: rest).drop 8) (i - 8) rfl
        unfold listBit at hrec ⊢
        rw [h1, h2, List.getD_cons_succ, hrec]
        simp only [List.getD_eq_getElem?_getD, List.getElem?_drop]
        rw [Nat.add_sub_cancel' (by omega : 8 ≤ i)]

/-- The reader sees exactly the bits that were packed. -/
theorem getBit_packBytes (bs : List Bool) (i : Nat) :
    getBit ⟨(packBytes bs).toArray⟩ i = bs.getD i false := by
  rw [getBit_eq_listBit, listBit_packBytes]

/-! ## Signed values -/

/-- `PackSigned`: 0, -1, 1, -2, 2, … ↦ 0, 1, 2, 3, 4, … -/
def packSigned (x : Int) : Nat :=
  if 0 ≤ x then 2 * x.toNat else 2 * (-x).toNat - 1

def unpackSigned (u : Nat) : Int :=
  if u % 2 = 0 then Int.ofNat (u / 2) else -Int.ofNat ((u + 1) / 2)

theorem unpackSigned_packSigned (x : Int) : unpackSigned (packSigned x) = x := by
  unfold unpackSigned packSigned
  by_cases h : 0 ≤ x
  · rw [ite_eq_left h, ite_eq_left (by omega)]
    simp only [Int.ofNat_eq_natCast]
    omega
  · rw [ite_eq_right h, ite_eq_right (by omega)]
    simp only [Int.ofNat_eq_natCast]
    omega

/-! ## Hybrid integers

A value is coded as an entropy-coded *token* plus `n` raw bits. Values below
`split = 2^splitExp` are their own token; above it the token carries the bit
length, the `msb` bits after the leading one and the `lsb` lowest bits. -/

structure HybridCfg where
  splitExp : Nat
  msb : Nat
  lsb : Nat
  deriving Repr, Inhabited

def HybridCfg.split (c : HybridCfg) : Nat := 2 ^ c.splitExp

/-- Number of raw bits that follow `token`. -/
def HybridCfg.extraBits (c : HybridCfg) (token : Nat) : Nat :=
  if token < c.split then 0
  else c.splitExp - (c.msb + c.lsb) + (token - c.split) / 2 ^ (c.msb + c.lsb)

/-- Decoder: rebuild the value from the token and its raw bits. -/
def HybridCfg.join (c : HybridCfg) (token rest : Nat) : Nat :=
  if token < c.split then token
  else
    let n := c.extraBits token
    let low := token % 2 ^ c.lsb
    let high := 2 ^ c.msb + token / 2 ^ c.lsb % 2 ^ c.msb
    (high * 2 ^ n + rest) * 2 ^ c.lsb + low

/-! ### The encoder's two splits are inverted by `join` -/

/-- Token, number of raw bits and raw bits for configuration (4, 2, 0). -/
def literalToken (v : Nat) : Nat × Nat × Nat :=
  if v < 16 then (v, 0, 0)
  else
    let n := v.log2
    (16 + (n - 4) * 4 + v / 2 ^ (n - 2) % 4, n - 2, v % 2 ^ (n - 2))

/-- The same for configuration (4, 0, 0). -/
def lengthToken (v : Nat) : Nat × Nat × Nat :=
  if v < 16 then (v, 0, 0)
  else
    let n := v.log2
    (16 + n - 4, n, v - 2 ^ n)

theorem four_le_log2 {v : Nat} (h : ¬ v < 16) : 4 ≤ v.log2 :=
  (Nat.le_log2 (by omega)).2 (by omega)

theorem literalToken_join (v : Nat) :
    let t := literalToken v
    HybridCfg.extraBits ⟨4, 2, 0⟩ t.1 = t.2.1 ∧
      HybridCfg.join ⟨4, 2, 0⟩ t.1 t.2.2 = v := by
  unfold literalToken
  by_cases h : v < 16
  · rw [ite_eq_left h]
    simp [HybridCfg.extraBits, HybridCfg.join, HybridCfg.split, h]
  · rw [ite_eq_right h]
    have hn := four_le_log2 h
    have hlo := Nat.log2_self_le (n := v) (by omega)
    have hhi := Nat.lt_log2_self (n := v)
    have hp : 2 ^ v.log2 = 4 * 2 ^ (v.log2 - 2) := by
      rw [show (4 : Nat) = 2 ^ 2 from rfl, ← Nat.pow_add,
        Nat.add_sub_cancel' (by omega : 2 ≤ v.log2)]
    have hpos : 0 < 2 ^ (v.log2 - 2) := Nat.pow_pos (by omega)
    have hq1 : 4 ≤ v / 2 ^ (v.log2 - 2) :=
      (Nat.le_div_iff_mul_le hpos).2 (by omega)
    have hq2 : v / 2 ^ (v.log2 - 2) < 8 :=
      (Nat.div_lt_iff_lt_mul hpos).2 (by rw [Nat.pow_succ] at hhi; omega)
    have hdm := Nat.div_add_mod v (2 ^ (v.log2 - 2))
    have hge : ¬ 16 + (v.log2 - 4) * 4 + v / 2 ^ (v.log2 - 2) % 4 < 16 := by omega
    have hex : HybridCfg.extraBits ⟨4, 2, 0⟩
        (16 + (v.log2 - 4) * 4 + v / 2 ^ (v.log2 - 2) % 4) = v.log2 - 2 := by
      have h16 : (2 : Nat) ^ 4 = 16 := rfl
      have h4 : (2 : Nat) ^ (2 + 0) = 4 := rfl
      simp only [HybridCfg.extraBits, HybridCfg.split, h16, h4, ite_eq_right hge]
      omega
    refine ⟨hex, ?_⟩
    have h16 : (2 : Nat) ^ 4 = 16 := rfl
    have h1 : (2 : Nat) ^ 0 = 1 := rfl
    have h4 : (2 : Nat) ^ 2 = 4 := rfl
    simp only [HybridCfg.join, HybridCfg.split, h16, h1, h4, ite_eq_right hge, hex,
      Nat.mod_one, Nat.div_one, Nat.mul_one, Nat.add_zero]
    have hm : 4 + (16 + (v.log2 - 4) * 4 + v / 2 ^ (v.log2 - 2) % 4) % 4
        = v / 2 ^ (v.log2 - 2) := by omega
    rw [hm, Nat.mul_comm]
    exact hdm

theorem lengthToken_join (v : Nat) :
    let t := lengthToken v
    HybridCfg.extraBits ⟨4, 0, 0⟩ t.1 = t.2.1 ∧
      HybridCfg.join ⟨4, 0, 0⟩ t.1 t.2.2 = v := by
  unfold lengthToken
  by_cases h : v < 16
  · rw [ite_eq_left h]
    simp [HybridCfg.extraBits, HybridCfg.join, HybridCfg.split, h]
  · rw [ite_eq_right h]
    have hn := four_le_log2 h
    have hlo := Nat.log2_self_le (n := v) (by omega)
    have hge : ¬ 16 + v.log2 - 4 < 16 := by omega
    have h16 : (2 : Nat) ^ 4 = 16 := rfl
    have h1 : (2 : Nat) ^ 0 = 1 := rfl
    have hex : HybridCfg.extraBits ⟨4, 0, 0⟩ (16 + v.log2 - 4) = v.log2 := by
      have h00 : (2 : Nat) ^ (0 + 0) = 1 := rfl
      simp only [HybridCfg.extraBits, HybridCfg.split, h16, h00, ite_eq_right hge,
        Nat.div_one]
      omega
    refine ⟨hex, ?_⟩
    simp only [HybridCfg.join, HybridCfg.split, h16, h1, ite_eq_right hge, hex,
      Nat.mod_one, Nat.mul_one, Nat.add_zero, Nat.one_mul]
    omega

end NanoJpxl
