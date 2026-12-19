/-
  TinyEXR - PIZ 14-bit fast Huffman table model.

  The C decoder fills a 14-bit lookup table with `(symbol << 6) | length`
  for every canonical code of length at most 14 (all unused bits are filled
  with the symbol). This module models the table and proves that a successful
  lookup decodes exactly the same symbol and bit length as following the
  checked canonical tree (`Codebook.decode`).

  Long codes (>14 bits) are deliberately left to the exact tree fallback and
  appear as zero entries in the fast table.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.PizCanonicalWords
import Mathlib.Tactic

namespace Exr.Piz.Fast

open Exr.Piz
open Exr.Piz.Bits
open Exr.Piz.Canonical

def fastBits : Nat := 14

/-- Candidate fast-table entry for symbol `i` at 14-bit prefix `idx`. -/
def fastEntry? (lengths : List Nat) (idx i : Nat) : Option (Nat × Nat) :=
  let l := lengths.getD i 0
  if 0 < l ∧ l ≤ fastBits ∧
      idx / 2^(fastBits - l) = canonicalWord lengths i / 64 then
    some (i, l)
  else none

/-- First short canonical code whose 14-bit prefix range contains `idx`. -/
def fastLookup (lengths : List Nat) (idx : Nat) : Option (Nat × Nat) :=
  (List.range lengths.length).findSome? (fastEntry? lengths idx)

/-- Packed C fast-table word: zero for a miss, otherwise `(symbol << 6) | len`. -/
def fastTableWord (lengths : List Nat) (idx : Nat) : Nat :=
  match fastLookup lengths idx with
  | none => 0
  | some (i, l) => i * 64 + l

private theorem findSome?_mem {α : Type} {β : Type} (f : α → Option β) :
    ∀ (xs : List α) (res : β), xs.findSome? f = some res →
      ∃ x ∈ xs, f x = some res := by
  intro xs
  induction xs with
  | nil => intro res h; simp [List.findSome?] at h
  | cons x xs ih =>
      intro res h
      cases hx : f x with
      | some v =>
          simp [List.findSome?, hx] at h
          subst h
          exact ⟨x, by simp, hx⟩
      | none =>
          simp [List.findSome?, hx] at h
          obtain ⟨y, hy, hfy⟩ := ih res h
          exact ⟨y, by simp [hy], hfy⟩

theorem fastLookup_sound (lengths : List Nat) (idx i l : Nat)
    (h : fastLookup lengths idx = some (i, l)) :
    i < lengths.length ∧ l = lengths.getD i 0 ∧ 0 < l ∧ l ≤ fastBits ∧
      idx / 2^(fastBits - l) = canonicalWord lengths i / 64 := by
  unfold fastLookup at h
  obtain ⟨x, hx, hf⟩ := findSome?_mem (fastEntry? lengths idx) (List.range lengths.length) (i, l) h
  have hxlt : x < lengths.length := List.mem_range.mp hx
  unfold fastEntry? at hf
  dsimp only at hf
  split at hf
  · rename_i hc
    simp only [Option.some.injEq, Prod.mk.injEq] at hf
    rcases hf with ⟨rfl, rfl⟩
    exact ⟨hxlt, rfl, hc.1, hc.2.1, hc.2.2⟩
  · simp at hf

theorem codeBits_eq_take_of_value_div {pref : List Bool} {l code : Nat}
    (hl : l ≤ pref.length) (hcode : code < 2^l)
    (hdiv : value pref / 2^(pref.length - l) = code) :
    pref.take l = Huffman.codeBits l code := by
  let a := value (pref.take l)
  let r := value (pref.drop l)
  have hsplit : pref = pref.take l ++ pref.drop l := (List.take_append_drop l pref).symm
  have hlenTake : (pref.take l).length = l := by
    rw [List.length_take]; omega
  have hlenDrop : (pref.drop l).length = pref.length - l := by
    rw [List.length_drop]
  have hv := value_append (pref.take l) (pref.drop l)
  rw [← hsplit, hlenDrop] at hv
  have hdropLt : r < 2^(pref.length - l) := by
    simpa [r, hlenDrop] using value_lt (pref.drop l)
  have hquot : (r + a * 2^(pref.length - l)) / 2^(pref.length - l) = a := by
    rw [Nat.add_mul_div_right _ _ (Nat.two_pow_pos _), Nat.div_eq_of_lt hdropLt, Nat.zero_add]
  have ha : a = code := by
    rw [Nat.add_comm] at hv
    have hdiv2 : (r + a * 2^(pref.length - l)) / 2^(pref.length - l) = code := by
      rwa [hv] at hdiv
    exact hquot.symm.trans hdiv2
  have htakeVal : value (pref.take l) = code := by simpa [a] using ha
  have hcodeVal : value (Huffman.codeBits l code) = code := by
    rw [value_codeBits, Nat.mod_eq_of_lt hcode]
  apply value_injective
  · rw [hlenTake, codeBits_length]
  · rw [htakeVal, hcodeVal]

theorem fastLookup_decode (lengths : List Nat) (trie : Codebook.Trie)
    (hc : Complete lengths) (hb : Codebook.build lengths = some trie)
    (idx i l : Nat) (hlook : fastLookup lengths idx = some (i, l))
    (pref : List Bool) (hplen : pref.length = fastBits)
    (hpval : value pref = idx) (suffix : List Bool) :
    Codebook.decode trie (pref ++ suffix) = some (i, pref.drop l ++ suffix) := by
  obtain ⟨hi, hlEq, hpos, hle, hdiv⟩ := fastLookup_sound lengths idx i l hlook
  have hl : lengths.getD i 0 = l := hlEq.symm
  have hposD : 0 < lengths.getD i 0 := by omega
  have hwordCode : canonicalWord lengths i / 64 = code lengths i :=
    word_code lengths hc i hi hposD
  have hdiv' : value pref / 2^(pref.length - l) = code lengths i := by
    rw [hplen, hpval]
    exact hdiv.trans hwordCode
  have hcode : code lengths i < 2^l := by
    have h := code_bound lengths hc i hi hposD
    have hlenEq : lengths[i]?.getD 0 = l := by
      rw [← List.getD_eq_getElem?_getD]
      exact hl
    simpa [hlenEq] using h
  have htake : pref.take l = Huffman.codeBits l (code lengths i) :=
    codeBits_eq_take_of_value_div (by omega) hcode hdiv'
  have hdl : l ≤ 58 := by
    have hd := hc.1 (lengths.getD i 0) (depth_mem lengths i hi)
    have hd' : lengths.getD i 0 ≤ 58 := by omega
    rw [hl] at hd'
    exact hd'
  have hmod : canonicalWord lengths i % 64 = l := by
    unfold canonicalWord
    simp only [hl]
    have hpos' : ¬ (l = 0) := by omega
    rw [ite_eq_right hpos']
    rw [Nat.add_comm, Nat.add_mul_mod_self_right, Nat.mod_eq_of_lt]
    omega
  have hword : Codebook.wordBits (canonicalWord lengths i) =
      Huffman.codeBits l (code lengths i) := by
    change Huffman.codeBits (canonicalWord lengths i % 64)
      (canonicalWord lengths i / 64) = Huffman.codeBits l (code lengths i)
    rw [hmod, hwordCode]
  have hdec := Codebook.decode_canonical lengths trie hb i hi hposD (by omega)
    (pref.drop l ++ suffix)
  rw [Codebook.canonicalTable_getD lengths i hi] at hdec
  rw [hword, ← htake] at hdec
  have hsplit : pref ++ suffix = pref.take l ++ (pref.drop l ++ suffix) := by
    rw [← List.append_assoc, List.take_append_drop]
  rw [hsplit]
  exact hdec

end Exr.Piz.Fast
