/-
  TinyEXR - per-mode 128-bit word bounds for the BC6H block writers.

  Each theorem states that a mode writer either fails, or emits sixteen
  little-endian bytes of a word strictly below 2^128. The proofs unfold the
  mode, expose the outer failure branch, and change the packed word to a
  bc6hEncPut field fold closed by the generic lemmas in Bc6hBitBudget.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Texcomp.Bc6hBitBudgetWords
import Mathlib.Tactic

namespace Texcomp

set_option linter.unusedVariables false
set_option maxHeartbeats 2000000

theorem bc6hEncMode1Uf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode1Uf16 pix = none ∨
      ∃ bits err, bc6hEncMode1Uf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode1Uf16
  generalize hs : bc6hEncDeltaSearch 7 127 [6, 6, 6] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => Int.ofNat (epAt r c) - Int.ofNat (epAt 0 c)
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(1, 2),
            (((epAt 2 1) >>> 5 &&& 1), 1),
            (((epAt 3 1) >>> 4 &&& 1), 1),
            (((epAt 3 1) >>> 5 &&& 1), 1),
            ((epAt 0 0), 7),
            (((epAt 3 2) &&& 1), 1),
            (((epAt 3 2) >>> 1 &&& 1), 1),
            (((epAt 2 2) >>> 4 &&& 1), 1),
            ((epAt 0 1), 7),
            (((epAt 2 2) >>> 5 &&& 1), 1),
            (((epAt 3 2) >>> 2 &&& 1), 1),
            (((epAt 2 1) >>> 4 &&& 1), 1),
            ((epAt 0 2), 7),
            (((epAt 3 2) >>> 3 &&& 1), 1),
            (((epAt 3 2) >>> 5 &&& 1), 1),
            (((epAt 3 2) >>> 4 &&& 1), 1),
            ((bc6hEncPackDelta5 (d 1 0)), 6),
            (((epAt 2 1) &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 6),
            (((epAt 3 1) &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 6),
            (((epAt 2 2) &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 6),
            ((bc6hEncPackDelta5 (d 3 0)), 6)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode2Uf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode2Uf16 pix = none ∨
      ∃ bits err, bc6hEncMode2Uf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode2Uf16
  generalize hs : bc6hEncDeltaSearch 11 2047 [5, 4, 4] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => Int.ofNat (epAt r c) - Int.ofNat (epAt 0 c)
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x02, 5),
            ((epAt 0 0 &&& 1023), 10),
            ((epAt 0 1 &&& 1023), 10),
            ((epAt 0 2 &&& 1023), 10),
            ((bc6hEncPackDelta5 (d 1 0)), 5),
            (((epAt 0 0 >>> 10) &&& 1), 1),
            ((epAt 2 1 &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 4),
            (((epAt 0 1 >>> 10) &&& 1), 1),
            ((epAt 3 2 &&& 1), 1),
            ((epAt 3 1 &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 4),
            (((epAt 0 2 >>> 10) &&& 1), 1),
            (((epAt 3 2 >>> 1) &&& 1), 1),
            ((epAt 2 2 &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 5),
            (((epAt 3 2 >>> 2) &&& 1), 1),
            ((bc6hEncPackDelta5 (d 3 0)), 5),
            (((epAt 3 2 >>> 3) &&& 1), 1)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode3Uf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode3Uf16 pix = none ∨
      ∃ bits err, bc6hEncMode3Uf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode3Uf16
  generalize hs : bc6hEncDeltaSearch 11 2047 [4, 5, 4] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => Int.ofNat (epAt r c) - Int.ofNat (epAt 0 c)
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x06, 5),
            ((epAt 0 0 &&& 1023), 10),
            ((epAt 0 1 &&& 1023), 10),
            ((epAt 0 2 &&& 1023), 10),
            ((bc6hEncPackDelta5 (d 1 0)), 4),
            (((epAt 0 0 >>> 10) &&& 1), 1),
            (((epAt 3 1 >>> 4) &&& 1), 1),
            ((epAt 2 1 &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 5),
            (((epAt 0 1 >>> 10) &&& 1), 1),
            ((epAt 3 1 &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 4),
            (((epAt 0 2 >>> 10) &&& 1), 1),
            (((epAt 3 2 >>> 1) &&& 1), 1),
            ((epAt 2 2 &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 4),
            ((epAt 3 2 &&& 1), 1),
            (((epAt 3 2 >>> 2) &&& 1), 1),
            ((bc6hEncPackDelta5 (d 3 0)), 4),
            (((epAt 2 1 >>> 4) &&& 1), 1),
            (((epAt 3 2 >>> 3) &&& 1), 1)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode4Uf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode4Uf16 pix = none ∨
      ∃ bits err, bc6hEncMode4Uf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode4Uf16
  generalize hs : bc6hEncDeltaSearch 11 2047 [4, 4, 5] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => Int.ofNat (epAt r c) - Int.ofNat (epAt 0 c)
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x0A, 5),
            ((epAt 0 0 &&& 1023), 10),
            ((epAt 0 1 &&& 1023), 10),
            ((epAt 0 2 &&& 1023), 10),
            ((bc6hEncPackDelta5 (d 1 0)), 4),
            (((epAt 0 0 >>> 10) &&& 1), 1),
            (((epAt 2 2 >>> 4) &&& 1), 1),
            ((epAt 2 1 &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 4),
            (((epAt 0 1 >>> 10) &&& 1), 1),
            ((epAt 3 2 &&& 1), 1),
            ((epAt 3 1 &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 5),
            (((epAt 0 2 >>> 10) &&& 1), 1),
            ((epAt 2 2 &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 4),
            (((epAt 3 2 >>> 1) &&& 1), 1),
            (((epAt 3 2 >>> 2) &&& 1), 1),
            ((bc6hEncPackDelta5 (d 3 0)), 4),
            (((epAt 3 2 >>> 4) &&& 1), 1),
            (((epAt 3 2 >>> 3) &&& 1), 1)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode5Uf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode5Uf16 pix = none ∨
      ∃ bits err, bc6hEncMode5Uf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode5Uf16
  generalize hs : bc6hEncDeltaSearch 9 511 [5, 5, 5] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => Int.ofNat (epAt r c) - Int.ofNat (epAt 0 c)
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x0E, 5),
            ((epAt 0 0), 9),
            (((epAt 2 2 >>> 4) &&& 1), 1),
            ((epAt 0 1), 9),
            (((epAt 2 1 >>> 4) &&& 1), 1),
            ((epAt 0 2), 9),
            (((epAt 3 2 >>> 4) &&& 1), 1),
            ((bc6hEncPackDelta5 (d 1 0)), 5),
            (((epAt 3 1 >>> 4) &&& 1), 1),
            ((epAt 2 1 &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 5),
            ((epAt 3 2 &&& 1), 1),
            ((epAt 3 1 &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 5),
            (((epAt 3 2 >>> 1) &&& 1), 1),
            ((epAt 2 2 &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 5),
            (((epAt 3 2 >>> 2) &&& 1), 1),
            ((bc6hEncPackDelta5 (d 3 0)), 5),
            (((epAt 3 2 >>> 3) &&& 1), 1)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode6Uf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode6Uf16 pix = none ∨
      ∃ bits err, bc6hEncMode6Uf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode6Uf16
  generalize hs : bc6hEncDeltaSearch 8 255 [6, 5, 5] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => Int.ofNat (epAt r c) - Int.ofNat (epAt 0 c)
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x12, 5),
            ((epAt 0 0), 8),
            (((epAt 3 1) >>> 4 &&& 1), 1),
            (((epAt 2 2) >>> 4 &&& 1), 1),
            ((epAt 0 1), 8),
            (((epAt 3 2) >>> 2 &&& 1), 1),
            (((epAt 2 1) >>> 4 &&& 1), 1),
            ((epAt 0 2), 8),
            (((epAt 3 2) >>> 3 &&& 1), 1),
            (((epAt 3 2) >>> 4 &&& 1), 1),
            ((bc6hEncPackDelta5 (d 1 0)), 6),
            (((epAt 2 1) &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 5),
            (((epAt 3 2) &&& 1), 1),
            (((epAt 3 1) &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 5),
            (((epAt 3 2) >>> 1 &&& 1), 1),
            (((epAt 2 2) &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 6),
            ((bc6hEncPackDelta5 (d 3 0)), 6)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode7Uf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode7Uf16 pix = none ∨
      ∃ bits err, bc6hEncMode7Uf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode7Uf16
  generalize hs : bc6hEncDeltaSearch 8 255 [5, 6, 5] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => Int.ofNat (epAt r c) - Int.ofNat (epAt 0 c)
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x16, 5),
            ((epAt 0 0), 8),
            (((epAt 3 2) &&& 1), 1),
            (((epAt 2 2) >>> 4 &&& 1), 1),
            ((epAt 0 1), 8),
            (((epAt 2 1) >>> 5 &&& 1), 1),
            (((epAt 2 1) >>> 4 &&& 1), 1),
            ((epAt 0 2), 8),
            (((epAt 3 1) >>> 5 &&& 1), 1),
            (((epAt 3 2) >>> 4 &&& 1), 1),
            ((bc6hEncPackDelta5 (d 1 0)), 5),
            (((epAt 3 1) >>> 4 &&& 1), 1),
            (((epAt 2 1) &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 6),
            (((epAt 3 1) &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 5),
            (((epAt 3 2) >>> 1 &&& 1), 1),
            (((epAt 2 2) &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 5),
            (((epAt 3 2) >>> 2 &&& 1), 1),
            ((bc6hEncPackDelta5 (d 3 0)), 5),
            (((epAt 3 2) >>> 3 &&& 1), 1)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode8Uf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode8Uf16 pix = none ∨
      ∃ bits err, bc6hEncMode8Uf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode8Uf16
  generalize hs : bc6hEncDeltaSearch 8 255 [5, 5, 6] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => Int.ofNat (epAt r c) - Int.ofNat (epAt 0 c)
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x1A, 5),
            ((epAt 0 0), 8),
            (((epAt 3 2) >>> 1 &&& 1), 1),
            (((epAt 2 2) >>> 4 &&& 1), 1),
            ((epAt 0 1), 8),
            (((epAt 2 2) >>> 5 &&& 1), 1),
            (((epAt 2 1) >>> 4 &&& 1), 1),
            ((epAt 0 2), 8),
            (((epAt 3 2) >>> 5 &&& 1), 1),
            (((epAt 3 2) >>> 4 &&& 1), 1),
            ((bc6hEncPackDelta5 (d 1 0)), 5),
            (((epAt 3 1) >>> 4 &&& 1), 1),
            (((epAt 2 1) &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 5),
            (((epAt 3 2) &&& 1), 1),
            (((epAt 3 1) &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 6),
            (((epAt 2 2) &&& 0xF), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 5),
            (((epAt 3 2) >>> 2 &&& 1), 1),
            ((bc6hEncPackDelta5 (d 3 0)), 5),
            (((epAt 3 2) >>> 3 &&& 1), 1)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode9Uf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode9Uf16 pix = none ∨
      ∃ bits err, bc6hEncMode9Uf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode9Uf16
  generalize hs : bc6hEncMode9Search pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(30, 5),
            ((epAt 0 0), 6),
            (((epAt 3 1) >>> 4 &&& 1), 1),
            (((epAt 3 2) &&& 1), 1),
            (((epAt 3 2) >>> 1 &&& 1), 1),
            (((epAt 2 2) >>> 4 &&& 1), 1),
            ((epAt 0 1), 6),
            (((epAt 2 1) >>> 5 &&& 1), 1),
            (((epAt 2 2) >>> 5 &&& 1), 1),
            (((epAt 3 2) >>> 2 &&& 1), 1),
            (((epAt 2 1) >>> 4 &&& 1), 1),
            ((epAt 0 2), 6),
            (((epAt 3 1) >>> 5 &&& 1), 1),
            (((epAt 3 2) >>> 3 &&& 1), 1),
            (((epAt 3 2) >>> 5 &&& 1), 1),
            (((epAt 3 2) >>> 4 &&& 1), 1),
            ((epAt 1 0), 6),
            (((epAt 2 1) &&& 0xF), 4),
            ((epAt 1 1), 6),
            (((epAt 3 1) &&& 0xF), 4),
            ((epAt 1 2), 6),
            (((epAt 2 2) &&& 0xF), 4),
            ((epAt 2 0), 6),
            ((epAt 3 0), 6)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode0Sf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode0Sf16 pix = none ∨
      ∃ bits err, bc6hEncMode0Sf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode0Sf16
  generalize hs : bc6hEncDeltaSearchS 10 512 [5, 5, 5] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => epAt r c - epAt 0 c
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0, 2),
            ((bc6hBitAt (epAt 2 1) 4), 1),
            ((bc6hBitAt (epAt 2 2) 4), 1),
            ((bc6hBitAt (epAt 3 2) 4), 1),
            ((bc6hPackSigned10 (epAt 0 0)), 10),
            ((bc6hPackSigned10 (epAt 0 1)), 10),
            ((bc6hPackSigned10 (epAt 0 2)), 10),
            ((bc6hEncPackDelta5 (d 1 0)), 5),
            ((bc6hBitAt (epAt 3 1) 4), 1),
            ((bc6hLowBits (epAt 2 1) 4), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 5),
            ((bc6hLowBits (epAt 3 2) 1), 1),
            ((bc6hLowBits (epAt 3 1) 4), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 5),
            ((bc6hBitAt (epAt 3 2) 1), 1),
            ((bc6hLowBits (epAt 2 2) 4), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 5),
            ((bc6hBitAt (epAt 3 2) 2), 1),
            ((bc6hEncPackDelta5 (d 3 0)), 5),
            ((bc6hBitAt (epAt 3 2) 3), 1)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode1Sf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode1Sf16 pix = none ∨
      ∃ bits err, bc6hEncMode1Sf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode1Sf16
  generalize hs : bc6hEncDeltaSearchS 7 64 [6, 6, 6] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => epAt r c - epAt 0 c
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(1, 2),
            ((bc6hBitAt (epAt 2 1) 5), 1),
            ((bc6hBitAt (epAt 3 1) 4), 1),
            ((bc6hBitAt (epAt 3 1) 5), 1),
            ((bc6hPackSignedN (epAt 0 0) 7), 7),
            ((bc6hLowBits (epAt 3 2) 1), 1),
            ((bc6hBitAt (epAt 3 2) 1), 1),
            ((bc6hBitAt (epAt 2 2) 4), 1),
            ((bc6hPackSignedN (epAt 0 1) 7), 7),
            ((bc6hBitAt (epAt 2 2) 5), 1),
            ((bc6hBitAt (epAt 3 2) 2), 1),
            ((bc6hBitAt (epAt 2 1) 4), 1),
            ((bc6hPackSignedN (epAt 0 2) 7), 7),
            ((bc6hBitAt (epAt 3 2) 3), 1),
            ((bc6hBitAt (epAt 3 2) 5), 1),
            ((bc6hBitAt (epAt 3 2) 4), 1),
            ((bc6hEncPackDelta5 (d 1 0)), 6),
            ((bc6hLowBits (epAt 2 1) 4), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 6),
            ((bc6hLowBits (epAt 3 1) 4), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 6),
            ((bc6hLowBits (epAt 2 2) 4), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 6),
            ((bc6hEncPackDelta5 (d 3 0)), 6)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode2Sf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode2Sf16 pix = none ∨
      ∃ bits err, bc6hEncMode2Sf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode2Sf16
  generalize hs : bc6hEncDeltaSearchS 11 1024 [5, 4, 4] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => epAt r c - epAt 0 c
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x02, 5),
            ((bc6hLowBits (epAt 0 0) 10), 10),
            ((bc6hLowBits (epAt 0 1) 10), 10),
            ((bc6hLowBits (epAt 0 2) 10), 10),
            ((bc6hEncPackDelta5 (d 1 0)), 5),
            ((bc6hBitAt (epAt 0 0) 10), 1),
            ((bc6hLowBits (epAt 2 1) 4), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 4),
            ((bc6hBitAt (epAt 0 1) 10), 1),
            ((bc6hLowBits (epAt 3 2) 1), 1),
            ((bc6hLowBits (epAt 3 1) 4), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 4),
            ((bc6hBitAt (epAt 0 2) 10), 1),
            ((bc6hBitAt (epAt 3 2) 1), 1),
            ((bc6hLowBits (epAt 2 2) 4), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 5),
            ((bc6hBitAt (epAt 3 2) 2), 1),
            ((bc6hEncPackDelta5 (d 3 0)), 5),
            ((bc6hBitAt (epAt 3 2) 3), 1)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode3Sf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode3Sf16 pix = none ∨
      ∃ bits err, bc6hEncMode3Sf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode3Sf16
  generalize hs : bc6hEncDeltaSearchS 11 1024 [4, 5, 4] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => epAt r c - epAt 0 c
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x06, 5),
            ((bc6hLowBits (epAt 0 0) 10), 10),
            ((bc6hLowBits (epAt 0 1) 10), 10),
            ((bc6hLowBits (epAt 0 2) 10), 10),
            ((bc6hEncPackDelta5 (d 1 0)), 4),
            ((bc6hBitAt (epAt 0 0) 10), 1),
            ((bc6hBitAt (epAt 3 1) 4), 1),
            ((bc6hLowBits (epAt 2 1) 4), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 5),
            ((bc6hBitAt (epAt 0 1) 10), 1),
            ((bc6hLowBits (epAt 3 1) 4), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 4),
            ((bc6hBitAt (epAt 0 2) 10), 1),
            ((bc6hBitAt (epAt 3 2) 1), 1),
            ((bc6hLowBits (epAt 2 2) 4), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 4),
            ((bc6hLowBits (epAt 3 2) 1), 1),
            ((bc6hBitAt (epAt 3 2) 2), 1),
            ((bc6hEncPackDelta5 (d 3 0)), 4),
            ((bc6hBitAt (epAt 2 1) 4), 1),
            ((bc6hBitAt (epAt 3 2) 3), 1)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode4Sf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode4Sf16 pix = none ∨
      ∃ bits err, bc6hEncMode4Sf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode4Sf16
  generalize hs : bc6hEncDeltaSearchS 11 1024 [4, 4, 5] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => epAt r c - epAt 0 c
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x0A, 5),
            ((bc6hLowBits (epAt 0 0) 10), 10),
            ((bc6hLowBits (epAt 0 1) 10), 10),
            ((bc6hLowBits (epAt 0 2) 10), 10),
            ((bc6hEncPackDelta5 (d 1 0)), 4),
            ((bc6hBitAt (epAt 0 0) 10), 1),
            ((bc6hBitAt (epAt 2 2) 4), 1),
            ((bc6hLowBits (epAt 2 1) 4), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 4),
            ((bc6hBitAt (epAt 0 1) 10), 1),
            ((bc6hLowBits (epAt 3 2) 1), 1),
            ((bc6hLowBits (epAt 3 1) 4), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 5),
            ((bc6hBitAt (epAt 0 2) 10), 1),
            ((bc6hLowBits (epAt 2 2) 4), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 4),
            ((bc6hBitAt (epAt 3 2) 1), 1),
            ((bc6hBitAt (epAt 3 2) 2), 1),
            ((bc6hEncPackDelta5 (d 3 0)), 4),
            ((bc6hBitAt (epAt 3 2) 4), 1),
            ((bc6hBitAt (epAt 3 2) 3), 1)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode5Sf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode5Sf16 pix = none ∨
      ∃ bits err, bc6hEncMode5Sf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode5Sf16
  generalize hs : bc6hEncDeltaSearchS 9 256 [5, 5, 5] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun (r c : Nat) => epAt r c - epAt 0 c
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x0E, 5),
            ((bc6hPackSignedN (epAt 0 0) 9), 9),
            ((bc6hBitAt (epAt 2 2) 4), 1),
            ((bc6hPackSignedN (epAt 0 1) 9), 9),
            ((bc6hBitAt (epAt 2 1) 4), 1),
            ((bc6hPackSignedN (epAt 0 2) 9), 9),
            ((bc6hBitAt (epAt 3 2) 4), 1),
            ((bc6hEncPackDelta5 (d 1 0)), 5),
            ((bc6hBitAt (epAt 3 1) 4), 1),
            ((bc6hLowBits (epAt 2 1) 4), 4),
            ((bc6hEncPackDelta5 (d 1 1)), 5),
            ((bc6hLowBits (epAt 3 2) 1), 1),
            ((bc6hLowBits (epAt 3 1) 4), 4),
            ((bc6hEncPackDelta5 (d 1 2)), 5),
            ((bc6hBitAt (epAt 3 2) 1), 1),
            ((bc6hLowBits (epAt 2 2) 4), 4),
            ((bc6hEncPackDelta5 (d 2 0)), 5),
            ((bc6hBitAt (epAt 3 2) 2), 1),
            ((bc6hEncPackDelta5 (d 3 0)), 5),
            ((bc6hBitAt (epAt 3 2) 3), 1)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt, d]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem bc6hEncMode9Sf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode9Sf16 pix = none ∨
      ∃ bits err, bc6hEncMode9Sf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode9Sf16
  generalize hs : bc6hEncMode9SearchS pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => bc6hLowBits ((bep.getD r [0, 0, 0]).getD c 0) 6
      
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(30, 5),
            ((epAt 0 0), 6),
            ((bc6hLowBits ((bep.getD 3 [0, 0, 0]).getD 1 0) 6 >>> 4 &&& 1), 1),
            ((epAt 3 2 &&& 1), 1),
            ((epAt 3 2 >>> 1 &&& 1), 1),
            ((epAt 2 2 >>> 4 &&& 1), 1),
            ((epAt 0 1), 6),
            ((epAt 2 1 >>> 5 &&& 1), 1),
            ((epAt 2 2 >>> 5 &&& 1), 1),
            ((epAt 3 2 >>> 2 &&& 1), 1),
            ((epAt 2 1 >>> 4 &&& 1), 1),
            ((epAt 0 2), 6),
            ((epAt 3 1 >>> 5 &&& 1), 1),
            ((epAt 3 2 >>> 3 &&& 1), 1),
            ((epAt 3 2 >>> 5 &&& 1), 1),
            ((epAt 3 2 >>> 4 &&& 1), 1),
            ((epAt 1 0), 6),
            ((epAt 2 1 &&& 0xF), 4),
            ((epAt 1 1), 6),
            ((epAt 3 1 &&& 0xF), 4),
            ((epAt 1 2), 6),
            ((epAt 2 2 &&& 0xF), 4),
            ((epAt 2 0), 6),
            ((epAt 3 0), 6)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num [epAt]
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2

theorem m12 (pix : List (List UInt32)) :
    bc6hEncMode12Uf16 pix = none ∨
      ∃ bits err, bc6hEncMode12Uf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧ bits < 2 ^ 128 := by
  unfold bc6hEncMode12Uf16
  generalize hqr : bc6hEncOneRegion 12 4095 pix = qr
  dsimp
  split
  · left; rfl
  · right
    let lo := qr.2.2.1; let hi := qr.2.2.2.1; let sel := qr.2.2.2.2
    let rev2 : Nat → Nat := fun v => ((v &&& 1) <<< 1) ||| ((v >>> 1) &&& 1)
    refine ⟨_, _, rfl, ?_⟩
    change
      (([(11, 5), (lo.getD 0 0 &&& 1023, 10), (lo.getD 1 0 &&& 1023, 10),
         (lo.getD 2 0 &&& 1023, 10),
         ((Int32.ofInt (Int.ofNat (hi.getD 0 0) - Int.ofNat (lo.getD 0 0))).toUInt32.toNat, 8),
         (rev2 (lo.getD 0 0 >>> 10 &&& 3), 2),
         ((Int32.ofInt (Int.ofNat (hi.getD 1 0) - Int.ofNat (lo.getD 1 0))).toUInt32.toNat, 8),
         (rev2 (lo.getD 1 0 >>> 10 &&& 3), 2),
         ((Int32.ofInt (Int.ofNat (hi.getD 2 0) - Int.ofNat (lo.getD 2 0))).toUInt32.toNat, 8),
         (rev2 (lo.getD 2 0 >>> 10 &&& 3), 2), (sel.getD 0 0, 3)]
        ++ (List.range 15).map (fun k => (sel.getD (k + 1) 0, 4))).foldl
       (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)).1 < 2 ^ 128
    apply bc6hFieldsFold_le128
    simp only [List.map_append]; rw [List.sum_append, bc6hTailSelSum]; norm_num

theorem m13 (pix : List (List UInt32)) :
    bc6hEncMode13Uf16 pix = none ∨
      ∃ bits err, bc6hEncMode13Uf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧ bits < 2 ^ 128 := by
  unfold bc6hEncMode13Uf16
  generalize hqr : bc6hEncOneRegion 16 65535 pix = qr
  dsimp
  split
  · left; rfl
  · right
    let lo := qr.2.2.1; let hi := qr.2.2.2.1; let sel := qr.2.2.2.2
    let rev6 : Nat → Nat := fun v => (List.range 6).foldl (fun acc bi => acc ||| (((v >>> bi) &&& 1) <<< (5 - bi))) 0
    refine ⟨_, _, rfl, ?_⟩
    change
      (([(15, 5), (lo.getD 0 0 &&& 1023, 10), (lo.getD 1 0 &&& 1023, 10),
         (lo.getD 2 0 &&& 1023, 10),
         ((Int32.ofInt (Int.ofNat (hi.getD 0 0) - Int.ofNat (lo.getD 0 0))).toUInt32.toNat, 4),
         (rev6 (lo.getD 0 0 >>> 10 &&& 63), 6),
         ((Int32.ofInt (Int.ofNat (hi.getD 1 0) - Int.ofNat (lo.getD 1 0))).toUInt32.toNat, 4),
         (rev6 (lo.getD 1 0 >>> 10 &&& 63), 6),
         ((Int32.ofInt (Int.ofNat (hi.getD 2 0) - Int.ofNat (lo.getD 2 0))).toUInt32.toNat, 4),
         (rev6 (lo.getD 2 0 >>> 10 &&& 63), 6), (sel.getD 0 0, 3)]
        ++ (List.range 15).map (fun k => (sel.getD (k + 1) 0, 4))).foldl
       (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)).1 < 2 ^ 128
    apply bc6hFieldsFold_le128
    simp only [List.map_append]; rw [List.sum_append, bc6hTailSelSum]; norm_num

theorem m12s (pix : List (List UInt32)) :
    bc6hEncMode12Sf16 pix = none ∨
      ∃ bits err, bc6hEncMode12Sf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧ bits < 2 ^ 128 := by
  unfold bc6hEncMode12Sf16
  generalize hqr : bc6hEncOneRegionS 12 2048 pix = qr
  dsimp
  split
  · left; rfl
  · right
    let lo := qr.2.2.1; let hi := qr.2.2.2.1; let sel := qr.2.2.2.2
    let r0 := bc6hPackSignedN (lo.getD 0 0) 12
    let r1 := bc6hPackSignedN (lo.getD 1 0) 12
    let r2 := bc6hPackSignedN (lo.getD 2 0) 12
    refine ⟨_, _, rfl, ?_⟩
    change
      (([(11, 5), (r0 &&& 1023, 10), (r1 &&& 1023, 10), (r2 &&& 1023, 10),
         (((hi.getD 0 0 - lo.getD 0 0).emod 256).toNat, 8), (r0 >>> 10 &&& 3, 2),
         (((hi.getD 1 0 - lo.getD 1 0).emod 256).toNat, 8), (r1 >>> 10 &&& 3, 2),
         (((hi.getD 2 0 - lo.getD 2 0).emod 256).toNat, 8), (r2 >>> 10 &&& 3, 2),
         (sel.getD 0 0, 3)]
        ++ (List.range 15).map (fun k => (sel.getD (k + 1) 0, 4))).foldl
       (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)).1 < 2 ^ 128
    apply bc6hFieldsFold_le128
    simp only [List.map_append]; rw [List.sum_append, bc6hTailSelSum]; norm_num

theorem m13s (pix : List (List UInt32)) :
    bc6hEncMode13Sf16 pix = none ∨
      ∃ bits err, bc6hEncMode13Sf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧ bits < 2 ^ 128 := by
  unfold bc6hEncMode13Sf16
  generalize hqr : bc6hEncOneRegionS 16 32768 pix = qr
  dsimp
  split
  · left; rfl
  · right
    let lo := qr.2.2.1; let hi := qr.2.2.2.1; let sel := qr.2.2.2.2
    let r0 := bc6hPackSignedN (lo.getD 0 0) 16
    let r1 := bc6hPackSignedN (lo.getD 1 0) 16
    let r2 := bc6hPackSignedN (lo.getD 2 0) 16
    refine ⟨_, _, rfl, ?_⟩
    change
      (([(15, 5), (r0 &&& 1023, 10), (r1 &&& 1023, 10), (r2 &&& 1023, 10),
         (((hi.getD 0 0 - lo.getD 0 0).emod 16).toNat, 4), (r0 >>> 10 &&& 63, 6),
         (((hi.getD 1 0 - lo.getD 1 0).emod 16).toNat, 4), (r1 >>> 10 &&& 63, 6),
         (((hi.getD 2 0 - lo.getD 2 0).emod 16).toNat, 4), (r2 >>> 10 &&& 63, 6),
         (sel.getD 0 0, 3)]
        ++ (List.range 15).map (fun k => (sel.getD (k + 1) 0, 4))).foldl
       (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)).1 < 2 ^ 128
    apply bc6hFieldsFold_le128
    simp only [List.map_append]; rw [List.sum_append, bc6hTailSelSum]; norm_num

theorem bc6hEncMode6Sf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode6Sf16 pix = none ∨
      ∃ bits err, bc6hEncMode6Sf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode6Sf16 bc6hEncMode678Sf16
  generalize hs : bc6hEncDeltaSearchS 8 128 [6, 5, 5] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun r c => epAt r c - epAt 0 c
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x12, 5),
            ((((bc6hBits32 (epAt 0 0) >>> 8) &&& 3) >>> 1 &&& 1), 1),
            ((((bc6hBits32 (epAt 0 0) >>> 8) &&& 3) &&& 1), 1),
            (bc6hLowBits (epAt 0 0) 8, 8),
            ((((bc6hBits32 (epAt 0 1) >>> 8) &&& 3) >>> 1 &&& 1), 1),
            ((((bc6hBits32 (epAt 0 1) >>> 8) &&& 3) &&& 1), 1),
            (bc6hLowBits (epAt 0 1) 8, 8),
            ((((bc6hBits32 (epAt 0 2) >>> 8) &&& 3) >>> 1 &&& 1), 1),
            ((((bc6hBits32 (epAt 0 2) >>> 8) &&& 3) &&& 1), 1),
            (bc6hLowBits (epAt 0 2) 8, 8),
            (bc6hEncPackDelta5 (d 1 0), 6),
            (bc6hEncPackDelta5 (d 1 1), 5),
            (bc6hEncPackDelta5 (d 1 2), 5)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2


theorem bc6hEncMode7Sf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode7Sf16 pix = none ∨
      ∃ bits err, bc6hEncMode7Sf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode7Sf16 bc6hEncMode678Sf16
  generalize hs : bc6hEncDeltaSearchS 8 128 [5, 6, 5] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun r c => epAt r c - epAt 0 c
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x16, 5),
            ((((bc6hBits32 (epAt 0 0) >>> 8) &&& 3) >>> 1 &&& 1), 1),
            ((((bc6hBits32 (epAt 0 0) >>> 8) &&& 3) &&& 1), 1),
            (bc6hLowBits (epAt 0 0) 8, 8),
            ((((bc6hBits32 (epAt 0 1) >>> 8) &&& 3) >>> 1 &&& 1), 1),
            ((((bc6hBits32 (epAt 0 1) >>> 8) &&& 3) &&& 1), 1),
            (bc6hLowBits (epAt 0 1) 8, 8),
            ((((bc6hBits32 (epAt 0 2) >>> 8) &&& 3) >>> 1 &&& 1), 1),
            ((((bc6hBits32 (epAt 0 2) >>> 8) &&& 3) &&& 1), 1),
            (bc6hLowBits (epAt 0 2) 8, 8),
            (bc6hEncPackDelta5 (d 1 0), 5),
            (bc6hEncPackDelta5 (d 1 1), 6),
            (bc6hEncPackDelta5 (d 1 2), 5)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2


theorem bc6hEncMode8Sf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode8Sf16 pix = none ∨
      ∃ bits err, bc6hEncMode8Sf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode8Sf16 bc6hEncMode678Sf16
  generalize hs : bc6hEncDeltaSearchS 8 128 [5, 5, 6] pix = s
  dsimp only
  cases s with
  | none => left; rfl
  | some p =>
      rcases p with ⟨bestP, bep, bsel, err⟩
      right
      let epAt := fun r c => (bep.getD r [0, 0, 0]).getD c 0
      let d := fun r c => epAt r c - epAt 0 c
      let anchor := bc6hEncPart2Anchor.getD bestP 15
      refine ⟨_, _, rfl, ?_⟩
      change
        (let st := [(0x1A, 5),
            ((((bc6hBits32 (epAt 0 0) >>> 8) &&& 3) >>> 1 &&& 1), 1),
            ((((bc6hBits32 (epAt 0 0) >>> 8) &&& 3) &&& 1), 1),
            (bc6hLowBits (epAt 0 0) 8, 8),
            ((((bc6hBits32 (epAt 0 1) >>> 8) &&& 3) >>> 1 &&& 1), 1),
            ((((bc6hBits32 (epAt 0 1) >>> 8) &&& 3) &&& 1), 1),
            (bc6hLowBits (epAt 0 1) 8, 8),
            ((((bc6hBits32 (epAt 0 2) >>> 8) &&& 3) >>> 1 &&& 1), 1),
            ((((bc6hBits32 (epAt 0 2) >>> 8) &&& 3) &&& 1), 1),
            (bc6hLowBits (epAt 0 2) 8, 8),
            (bc6hEncPackDelta5 (d 1 0), 5),
            (bc6hEncPackDelta5 (d 1 1), 5),
            (bc6hEncPackDelta5 (d 1 2), 6)].foldl
            (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
         bc6hEncTail st bestP anchor bsel) < 2 ^ 128
      apply bc6hTailLayout_le128
      · norm_num
      · exact (bc6hAnchorBounds bestP).1
      · exact (bc6hAnchorBounds bestP).2


/-! ### Unsigned mode 0: fold-based best selector

Mode 0 computes its endpoint pair through a fold before packing. A
parameterised helper exposes the packing chain so `change` can infer the
folded endpoints instead of reproducing that prelude definitionally. -/

def bc6hMode0PackWord (bestP : Nat) (bep : List (List Nat)) (bsel : List Nat) : Nat :=
  let anchor := bc6hEncPart2Anchor.getD bestP 15
  let step := fun (acc : Nat × Nat) (v n : Nat) =>
    (acc.1 ||| ((v &&& ((1 <<< n) - 1)) <<< acc.2), acc.2 + n)
  let epAt (r c : Nat) : Nat := (bep.getD r [0, 0, 0]).getD c 0
  let (acc1, p1) := step (0, 2) ((epAt 2 1) >>> 4 &&& 1) 1
  let (acc2, p2) := step (acc1, p1) ((epAt 2 2) >>> 4 &&& 1) 1
  let (acc3, p3) := step (acc2, p2) ((epAt 3 2) >>> 4 &&& 1) 1
  let (acc4, p4) := step (acc3, p3) (epAt 0 0) 10
  let (acc5, p5) := step (acc4, p4) (epAt 0 1) 10
  let (acc6, p6) := step (acc5, p5) (epAt 0 2) 10
  let (acc7, p7) := step (acc6, p6)
    (bc6hEncPackDelta5 (Int.ofNat (epAt 1 0) - Int.ofNat (epAt 0 0))) 5
  let (acc8, p8) := step (acc7, p7) ((epAt 3 1) >>> 4 &&& 1) 1
  let (acc9, p9) := step (acc8, p8) (epAt 2 1 &&& 0xF) 4
  let (acc10, p10) := step (acc9, p9)
    (bc6hEncPackDelta5 (Int.ofNat (epAt 1 1) - Int.ofNat (epAt 0 1))) 5
  let (acc11, p11) := step (acc10, p10) (epAt 3 2 &&& 1) 1
  let (acc12, p12) := step (acc11, p11) (epAt 3 1 &&& 0xF) 4
  let (acc13, p13) := step (acc12, p12)
    (bc6hEncPackDelta5 (Int.ofNat (epAt 1 2) - Int.ofNat (epAt 0 2))) 5
  let (acc14, p14) := step (acc13, p13) ((epAt 3 2) >>> 1 &&& 1) 1
  let (acc15, p15) := step (acc14, p14) (epAt 2 2 &&& 0xF) 4
  let (acc16, p16) := step (acc15, p15)
    (bc6hEncPackDelta5 (Int.ofNat (epAt 2 0) - Int.ofNat (epAt 0 0))) 5
  let (acc17, p17) := step (acc16, p16) ((epAt 3 2) >>> 2 &&& 1) 1
  let (acc18, p18) := step (acc17, p17)
    (bc6hEncPackDelta5 (Int.ofNat (epAt 3 0) - Int.ofNat (epAt 0 0))) 5
  let (acc19, p19) := step (acc18, p18) ((epAt 3 2) >>> 3 &&& 1) 1
  let (acc20, p20) := step (acc19, p19) bestP 5
  (List.range 16).foldl (fun (st : Nat × Nat) i =>
    let nb := if i == 0 || i == anchor then 2 else 3
    step st (bsel.getD i 0) nb) (acc20, p20) |>.1

theorem bc6hMode0PackWord_lt (bestP : Nat) (bep : List (List Nat)) (bsel : List Nat) :
    bc6hMode0PackWord bestP bep bsel < 2 ^ 128 := by
  unfold bc6hMode0PackWord
  change
    (let st := [(0, 2),
        ((((bep.getD 2 [0, 0, 0]).getD 1 0) >>> 4 &&& 1), 1),
        ((((bep.getD 2 [0, 0, 0]).getD 2 0) >>> 4 &&& 1), 1),
        ((((bep.getD 3 [0, 0, 0]).getD 2 0) >>> 4 &&& 1), 1),
        ((bep.getD 0 [0, 0, 0]).getD 0 0, 10),
        ((bep.getD 0 [0, 0, 0]).getD 1 0, 10),
        ((bep.getD 0 [0, 0, 0]).getD 2 0, 10),
        (bc6hEncPackDelta5 (Int.ofNat ((bep.getD 1 [0, 0, 0]).getD 0 0) - Int.ofNat ((bep.getD 0 [0, 0, 0]).getD 0 0)), 5),
        ((((bep.getD 3 [0, 0, 0]).getD 1 0) >>> 4 &&& 1), 1),
        (((bep.getD 2 [0, 0, 0]).getD 1 0) &&& 0xF, 4),
        (bc6hEncPackDelta5 (Int.ofNat ((bep.getD 1 [0, 0, 0]).getD 1 0) - Int.ofNat ((bep.getD 0 [0, 0, 0]).getD 1 0)), 5),
        (((bep.getD 3 [0, 0, 0]).getD 2 0) &&& 1, 1),
        (((bep.getD 3 [0, 0, 0]).getD 1 0) &&& 0xF, 4),
        (bc6hEncPackDelta5 (Int.ofNat ((bep.getD 1 [0, 0, 0]).getD 2 0) - Int.ofNat ((bep.getD 0 [0, 0, 0]).getD 2 0)), 5),
        ((((bep.getD 3 [0, 0, 0]).getD 2 0) >>> 1 &&& 1), 1),
        (((bep.getD 2 [0, 0, 0]).getD 2 0) &&& 0xF, 4),
        (bc6hEncPackDelta5 (Int.ofNat ((bep.getD 2 [0, 0, 0]).getD 0 0) - Int.ofNat ((bep.getD 0 [0, 0, 0]).getD 0 0)), 5),
        ((((bep.getD 3 [0, 0, 0]).getD 2 0) >>> 2 &&& 1), 1),
        (bc6hEncPackDelta5 (Int.ofNat ((bep.getD 3 [0, 0, 0]).getD 0 0) - Int.ofNat ((bep.getD 0 [0, 0, 0]).getD 0 0)), 5),
        ((((bep.getD 3 [0, 0, 0]).getD 2 0) >>> 3 &&& 1), 1)].foldl
        (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)
     bc6hEncTail st bestP (bc6hEncPart2Anchor.getD bestP 15) bsel) < 2 ^ 128
  apply bc6hTailLayout_le128
  · norm_num
  · exact (bc6hAnchorBounds bestP).1
  · exact (bc6hAnchorBounds bestP).2


theorem bc6hEncMode0Uf16_word_lt (pix : List (List UInt32)) :
    bc6hEncMode0Uf16 pix = none ∨
      ∃ bits err, bc6hEncMode0Uf16 pix =
        some ((List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF), err) ∧ bits < 2 ^ 128 := by
  unfold bc6hEncMode0Uf16
  dsimp only
  split
  · left; rfl
  · rename_i acc bestP ep0 sel0 err0 heq
    right
    refine ⟨_, _, rfl, ?_⟩
    change bc6hMode0PackWord bestP _ _ < 2 ^ 128
    apply bc6hMode0PackWord_lt

end Texcomp
