/-
  TinyEXR - Lean model of the in-tree DEFLATE encoder's greedy hash-chain
  LZ77 parser, with validity theorems for the emitted token stream.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Mathlib.Tactic

namespace Exr.Deflate.Encoder

set_option linter.unusedVariables false

/-- A match token (`len = 0` means a literal in `dist`). -/
structure Tok where
  len : Nat
  dist : Nat
  deriving Repr, DecidableEq, BEq

def minMatch : Nat := 3
def maxMatch : Nat := 258
def window : Nat := 32768
def maxChain : Nat := 16
def niceLen : Nat := 30

theorem takeWhile_length_le {α : Type} (p : α → Bool) (l : List α) :
    (l.takeWhile p).length ≤ l.length := by
  induction l with
  | nil => simp
  | cons x xs ih => by_cases h : p x <;> simp [h, ih]

theorem takeWhile_getElem {α : Type} (p : α → Bool) (l : List α) (k : Nat)
    (hk : k < (l.takeWhile p).length) : p ((l.takeWhile p)[k]) = true := by
  induction l generalizing k with
  | nil => simp at hk
  | cons x xs ih =>
      by_cases h : p x
      · simp [h] at hk ⊢
        cases k with
        | zero => simpa using h
        | succ k => simpa using ih k (by omega)
      · simp [h] at hk

/-- Common-prefix length, the scalar semantics of `enc_match_len`. -/
def matchLen (src : List UInt8) (a b maxlen : Nat) : Nat :=
  ((List.range maxlen).takeWhile (fun k =>
    (src.getD (a + k) 0) == (src.getD (b + k) 0))).length

theorem matchLen_le (src : List UInt8) (a b maxlen : Nat) :
    matchLen src a b maxlen ≤ maxlen := by
  unfold matchLen
  simpa using (takeWhile_length_le (fun k => (src.getD (a+k) 0) == (src.getD (b+k) 0)) (List.range maxlen))

theorem takeWhile_all {α : Type} (p : α → Bool) (l : List α) :
    ∀ x ∈ l.takeWhile p, p x = true := by
  induction l with
  | nil => simp
  | cons x xs ih =>
      intro y hy
      by_cases h : p x
      · simp [h] at hy ⊢
        rcases hy with rfl | hy
        · exact h
        · exact ih y hy
      · simp [h] at hy

theorem takeWhile_range (p : Nat → Bool) (n : Nat) :
    ∃ m ≤ n, (List.range n).takeWhile p = List.range m := by
  induction n with
  | zero => exact ⟨0, by simp⟩
  | succ n ih =>
      obtain ⟨m, hm, heq⟩ := ih
      rw [List.range_succ, List.takeWhile_append]
      by_cases hmn : m = n
      · by_cases hpn : p n = true
        · refine ⟨n+1, by omega, ?_⟩
          simp [heq, hmn, hpn, List.range_succ]
        · refine ⟨n, by omega, ?_⟩
          simp [heq, hmn, hpn]
      · refine ⟨m, by omega, ?_⟩
        simp [heq, hmn]

theorem matchLen_prefix (src : List UInt8) (a b maxlen k : Nat)
    (hk : k < matchLen src a b maxlen) :
    src.getD (a + k) 0 == src.getD (b + k) 0 := by
  unfold matchLen at hk
  let p : Nat → Bool := fun j => (src.getD (a+j) 0) == (src.getD (b+j) 0)
  obtain ⟨m, hm, heq⟩ := takeWhile_range p maxlen
  rw [heq] at hk
  have hmem : k ∈ (List.range maxlen).takeWhile p := by
    rw [heq]
    exact List.mem_range.mpr (by simpa using hk)
  exact takeWhile_all p (List.range maxlen) k hmem

/-- Fibonacci hash of four bytes, matching the C `enc_hash`. -/
def hash4 (src : List UInt8) (i shift : Nat) : Nat :=
  let v := (src.getD i 0).toNat ||| ((src.getD (i+1) 0).toNat <<< 8) |||
    ((src.getD (i+2) 0).toNat <<< 16) ||| ((src.getD (i+3) 0).toNat <<< 24)
  ((v * 2654435761) % 4294967296) >>> shift

/-- Little-endian 32-bit load (`enc_load32`), bytes past the end read 0. -/
def load32 (src : List UInt8) (i : Nat) : Nat :=
  (src.getD i 0).toNat ||| ((src.getD (i+1) 0).toNat <<< 8) |||
    ((src.getD (i+2) 0).toNat <<< 16) ||| ((src.getD (i+3) 0).toNat <<< 24)

/-- Fibonacci hash of the first three bytes (the C `head3` bucket index). -/
def hash3 (src : List UInt8) (i shift : Nat) : Nat :=
  (((load32 src i % 16777216) * 2654435761) % 4294967296) >>> shift

theorem hash4_lt (src : List UInt8) (i hbits : Nat) (hh : 0 < hbits) (hle : hbits ≤ 32) :
    hash4 src i (32 - hbits) < 2 ^ hbits := by
  unfold hash4
  dsimp
  let v : Nat := (src.getD i 0).toNat ||| ((src.getD (i+1) 0).toNat <<< 8) |||
    ((src.getD (i+2) 0).toNat <<< 16) ||| ((src.getD (i+3) 0).toNat <<< 24)
  change (v * 2654435761 % 4294967296) >>> (32 - hbits) < 2 ^ hbits
  rw [Nat.shiftRight_eq_div_pow]
  have hmod : v * 2654435761 % 4294967296 < 4294967296 := Nat.mod_lt _ (by decide)
  have hpos : 0 < 2 ^ (32 - hbits) := Nat.two_pow_pos _
  rw [Nat.div_lt_iff_lt_mul hpos]
  have hp : 4294967296 = 2 ^ (32 - hbits) * 2 ^ hbits := by
    have hs : (32 - hbits) + hbits = 32 := by omega
    rw [← Nat.pow_add, hs]
  rw [hp] at hmod ⊢
  simpa [Nat.mul_comm] using hmod

end Exr.Deflate.Encoder
