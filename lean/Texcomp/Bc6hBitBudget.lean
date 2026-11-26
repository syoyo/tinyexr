/-
  TinyEXR - reusable bit-budget lemmas for the BC6H writers.

  A BC6H block is a single 128-bit word written LSB-first through
  `bc6hEncPut`. This module proves that a field chain whose widths sum to at
  most 128 leaves the accumulator below `2^128`, and applies that to the
  one-region mode layouts. It also records the anchor-field bound used by the
  two-region tail writer.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Texcomp.Bc6hEncodeProps
import Texcomp.Bc6hEncodeBlock
import Mathlib.Tactic

namespace Texcomp

set_option linter.unusedVariables false
set_option maxHeartbeats 2000000

/-- The sum of a constant map over `List.range n`. -/
private theorem bc6hSumConst (n c : Nat) :
    ((List.range n).map (fun _ : Nat => c)).sum = n * c := by
  induction n with
  | zero => simp
  | succ n ih => simp [List.range_succ, Nat.succ_mul]

private theorem bc6hMapSndPair (l : List Nat) (f : Nat → Nat) (c : Nat) :
    (l.map (fun k => (f k, c))).map Prod.snd = l.map (fun _ => c) := by
  induction l with
  | nil => simp
  | cons a l ih => simp [ih]

/-- Accumulator bound for a fold from an arbitrary well-formed state. -/
theorem bc6hFieldsFold_lt_from (fields : List (Nat × Nat)) (st : Nat × Nat)
    (hst : st.1 < 2 ^ st.2) :
    (fields.foldl (fun s p => bc6hEncPut s p.1 p.2) st).1 <
      2 ^ (st.2 + (fields.map Prod.snd).sum) := by
  induction fields generalizing st with
  | nil => simpa using hst
  | cons p ps ih =>
      simp only [List.foldl_cons]
      have hnext := bc6hEncPut_lt (acc := st) (v := p.1) (n := p.2) hst
      have hnext' : (bc6hEncPut st p.1 p.2).1 <
          2 ^ (bc6hEncPut st p.1 p.2).2 := by
        simpa [bc6hEncPut_pos] using hnext
      have hb := ih (bc6hEncPut st p.1 p.2) hnext'
      simpa [bc6hEncPut_pos, List.map_cons, List.sum_cons, Nat.add_assoc] using hb

/-- Any field chain of total width at most 128 stays inside the 128-bit word. -/
theorem bc6hFieldsFold_le128 (fields : List (Nat × Nat))
    (hsum : (fields.map Prod.snd).sum ≤ 128) :
    (fields.foldl (fun s p => bc6hEncPut s p.1 p.2) (0, 0)).1 < 2 ^ 128 := by
  have h := bc6hFieldsFold_lt_from fields (0, 0) (by norm_num)
  have hp : 2 ^ ((0 : Nat) + (fields.map Prod.snd).sum) ≤ 2 ^ 128 :=
    Nat.pow_le_pow_right (by decide : 0 < 2) (by simpa using hsum)
  exact lt_of_lt_of_le (by simpa using h) hp

/-- The three tail selector fields per texel always contribute `15 * c` bits. -/
theorem bc6hTailSelSum (f : Nat → Nat) (c : Nat) :
    (((List.range 15).map (fun k => (f k, c))).map Prod.snd).sum = 15 * c := by
  rw [bc6hMapSndPair, bc6hSumConst]

/-- A field chain advances the cursor by exactly the sum of its widths. -/
theorem bc6hFieldsFold_pos (fields : List (Nat × Nat)) (st : Nat × Nat) :
    (fields.foldl (fun s p => bc6hEncPut s p.1 p.2) st).2 =
      st.2 + (fields.map Prod.snd).sum := by
  induction fields generalizing st with
  | nil => simp
  | cons p ps ih =>
      simp only [List.foldl_cons]
      simpa [bc6hEncPut_pos, List.map_cons, List.sum_cons, Nat.add_assoc] using
        ih (bc6hEncPut st p.1 p.2)

/-- Every partition anchor is a valid in-range texel index, including the
default used for out-of-range partition numbers. -/
theorem bc6hAnchorBounds (p : Nat) :
    0 < bc6hEncPart2Anchor.getD p 15 ∧ bc6hEncPart2Anchor.getD p 15 < 16 := by
  unfold bc6hEncPart2Anchor
  by_cases h : p < 32
  · interval_cases p <;> decide
  · have hge : 32 ≤ p := by omega
    simp [List.getD_eq_getElem?_getD, hge]

/-- A two-region layout spending at most 77 bits before the 51-bit tail still
fits in the 128-bit word. -/
theorem bc6hTailLayout_le128 (fields : List (Nat × Nat))
    (hsum : (fields.map Prod.snd).sum ≤ 77)
    (bestP anchor : Nat) (ha0 : 0 < anchor) (ha16 : anchor < 16) (bsel : List Nat) :
    (let st := fields.foldl (fun s p => bc6hEncPut s p.1 p.2) (0, 0)
     bc6hEncTail st bestP anchor bsel) < 2 ^ 128 := by
  dsimp only
  have hword0 := bc6hFieldsFold_lt_from fields (0, 0) (by norm_num)
  have hword : (fields.foldl (fun s p => bc6hEncPut s p.1 p.2) (0, 0)).1 <
      2 ^ (fields.foldl (fun s p => bc6hEncPut s p.1 p.2) (0, 0)).2 := by
    simpa [bc6hFieldsFold_pos] using hword0
  have htail := bc6hEncTail_lt
    (acc := fields.foldl (fun s p => bc6hEncPut s p.1 p.2) (0, 0))
    bestP anchor bsel ha0 ha16 hword
  have hcursor : (fields.foldl (fun s p => bc6hEncPut s p.1 p.2) (0, 0)).2 ≤ 77 := by
    rw [bc6hFieldsFold_pos]
    simpa using hsum
  have hp : 2 ^ ((fields.foldl (fun s p => bc6hEncPut s p.1 p.2) (0, 0)).2 + 51) ≤ 2 ^ 128 :=
    Nat.pow_le_pow_right (by decide : 0 < 2) (by omega)
  exact lt_of_lt_of_le htail hp

end Texcomp
