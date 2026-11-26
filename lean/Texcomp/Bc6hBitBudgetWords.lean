/-
  TinyEXR - 128-bit word bounds for the fixed-layout BC6H packers.

  The little-endian byte maps produced by the packers are only faithful when
  the accumulated word fits in 128 bits. This module proves that for the
  one-region seed layout (used by every block encoder and mode 10) and for
  mode 10 itself, using the generic field-fold lemmas from `Bc6hBitBudget`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Texcomp.Bc6hBitBudget
import Mathlib.Tactic

namespace Texcomp

set_option linter.unusedVariables false
set_option maxHeartbeats 2000000

/-- The one-region seed's packed word stays inside the 128-bit block. -/
theorem bc6hPackOneRegion_chain_lt (lo hi sel : List Nat) :
    (let step := fun (acc : Nat × Nat) (v n : Nat) =>
       (acc.1 ||| ((v &&& ((1 <<< n) - 1)) <<< acc.2), acc.2 + n)
     let (a1, p1) := step (0, 0) 0x03 5
     let (a2, p2) := step (a1, p1) (lo.getD 0 0) 10
     let (a3, p3) := step (a2, p2) (lo.getD 1 0) 10
     let (a4, p4) := step (a3, p3) (lo.getD 2 0) 10
     let (a5, p5) := step (a4, p4) (hi.getD 0 0) 10
     let (a6, p6) := step (a5, p5) (hi.getD 1 0) 10
     let (a7, p7) := step (a6, p6) (hi.getD 2 0) 10
     let (a8, p8) := step (a7, p7) (sel.getD 0 0) 3
     let (aF, _) := (List.range 15).foldl (fun (st : Nat × Nat) k =>
       step st (sel.getD (k + 1) 0) 4) (a8, p8)
     aF) < 2 ^ 128 := by
  change
    (([(0x03, 5), (lo.getD 0 0, 10), (lo.getD 1 0, 10), (lo.getD 2 0, 10),
      (hi.getD 0 0, 10), (hi.getD 1 0, 10), (hi.getD 2 0, 10),
      (sel.getD 0 0, 3)] ++ (List.range 15).map (fun k => (sel.getD (k + 1) 0, 4))).foldl
      (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)).1 < 2 ^ 128
  apply bc6hFieldsFold_le128
  simp only [List.map_append]
  rw [List.sum_append, bc6hTailSelSum]
  norm_num

/-- Mode 10 always emits a faithful 128-bit word. -/
theorem bc6hEncMode10Uf16_word_lt (pix : List (List UInt32)) :
    ∀ b e, bc6hEncMode10Uf16 pix = some (b, e) →
      ∃ bits, b = (List.range 16).map (fun i => (bits >>> (8 * i)) &&& 0xFF) ∧
        bits < 2 ^ 128 := by
  unfold bc6hEncMode10Uf16
  generalize hqr : bc6hEncOneRegion 10 1023 pix = qr
  dsimp
  intro b e h
  simp only [Option.some.injEq, Prod.mk.injEq] at h
  obtain ⟨rfl, rfl⟩ := h
  refine ⟨_, rfl, ?_⟩
  change
    (([(3, 5),
        (qr.2.2.1.getD 0 0, 10), (qr.2.2.1.getD 1 0, 10),
        (qr.2.2.1.getD 2 0, 10),
        (qr.2.2.2.1.getD 0 0, 10), (qr.2.2.2.1.getD 1 0, 10),
        (qr.2.2.2.1.getD 2 0, 10), (qr.2.2.2.2.getD 0 0, 3)]
       ++ (List.range 15).map (fun k => (qr.2.2.2.2.getD (k + 1) 0, 4))).foldl
      (fun (s : Nat × Nat) (p : Nat × Nat) => bc6hEncPut s p.1 p.2) (0, 0)).1 < 2 ^ 128
  apply bc6hFieldsFold_le128
  simp only [List.map_append]
  rw [List.sum_append]
  rw [bc6hTailSelSum]
  norm_num

end Texcomp
