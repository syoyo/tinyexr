/-
  TinyEXR - preservation laws for the ASTC HDR least-squares endpoint kernels.

  `hdrLsq`, `hdrLsq4` and `hdrLsqPart` fold over channels and either keep an
  endpoint pair or replace one channel with a clamped value. This module proves
  that the fold preserves both endpoint lengths and the 16-bit endpoint range.
  Together with the projection-weight bound in `AstcHdrEncProps.lean`, these are
  the algebraic invariants of the HDR refinement path.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Texcomp.AstcHdrEnc
import Mathlib.Tactic

namespace Texcomp

set_option linter.unusedVariables false
set_option maxHeartbeats 2000000

/-- A valid HDR endpoint channel is a 16-bit unsigned LNS value. -/
def hdrEndpointInRange (x : Int) : Prop := 0 ≤ x ∧ x ≤ 65535

private theorem hdrClamp_range (x : Int) :
    hdrEndpointInRange (if x < 0 then 0 else if x > 65535 then 65535 else x) := by
  by_cases h0 : x < 0
  · simp [h0, hdrEndpointInRange]
  · by_cases h1 : x > 65535
    · simp [h0, h1, hdrEndpointInRange]
    · simp [h0, h1, hdrEndpointInRange]
      omega

/-- A generic fold over channels whose step preserves the two list lengths. -/
private theorem foldl_pair_length_preserve {α : Type} (l : List Nat)
    (st : List α × List α) (f : List α × List α → Nat → List α × List α)
    (hf : ∀ s c, (f s c).1.length = s.1.length ∧ (f s c).2.length = s.2.length) :
    (l.foldl f st).1.length = st.1.length ∧ (l.foldl f st).2.length = st.2.length := by
  induction l generalizing st with
  | nil => simp
  | cons c cs ih =>
      simp only [List.foldl_cons]
      have hstep := hf st c
      have hrec := ih (f st c)
      omega

/-- The same fold for a pointwise endpoint invariant. -/
private theorem foldl_pair_range_preserve (l : List Nat) (st : List Int × List Int)
    (f : List Int × List Int → Nat → List Int × List Int)
    (hf : ∀ s c, (∀ x ∈ s.1, hdrEndpointInRange x) →
      (∀ x ∈ s.2, hdrEndpointInRange x) →
      (∀ x ∈ (f s c).1, hdrEndpointInRange x) ∧
        (∀ x ∈ (f s c).2, hdrEndpointInRange x))
    (hst : (∀ x ∈ st.1, hdrEndpointInRange x) ∧
      (∀ x ∈ st.2, hdrEndpointInRange x)) :
    (∀ x ∈ (l.foldl f st).1, hdrEndpointInRange x) ∧
      (∀ x ∈ (l.foldl f st).2, hdrEndpointInRange x) := by
  induction l generalizing st with
  | nil => simpa using hst
  | cons c cs ih =>
      simp only [List.foldl_cons]
      exact ih (f st c) (hf st c hst.1 hst.2)

private theorem allRange_set {l : List Int} {i : Nat} {a : Int}
    (hl : ∀ x ∈ l, hdrEndpointInRange x) (ha : hdrEndpointInRange a) :
    ∀ x ∈ l.set i a, hdrEndpointInRange x := by
  intro x hx
  rcases List.mem_or_eq_of_mem_set hx with hmem | rfl
  · exact hl x hmem
  · exact ha

/-! ## Length preservation -/

theorem hdrLsq_length (lns : List (List Int)) (wt : List Nat) (e0 e1 : List Int) :
    (hdrLsq lns wt e0 e1).1.length = e0.length ∧
    (hdrLsq lns wt e0 e1).2.length = e1.length := by
  unfold hdrLsq
  apply foldl_pair_length_preserve
  intro s c
  dsimp only
  split <;> simp

theorem hdrLsq4_length (lns : List (List Int)) (wt : List Nat) (e0 e1 : List Int) :
    (hdrLsq4 lns wt e0 e1).1.length = e0.length ∧
    (hdrLsq4 lns wt e0 e1).2.length = e1.length := by
  unfold hdrLsq4
  apply foldl_pair_length_preserve
  intro s c
  dsimp only
  split <;> simp

theorem hdrLsqPart_length (lns : List (List Int)) (wt : List Nat) (partOf : List Nat)
    (subset : Nat) (e0 e1 : List Int) :
    (hdrLsqPart lns wt partOf subset e0 e1).1.length = e0.length ∧
    (hdrLsqPart lns wt partOf subset e0 e1).2.length = e1.length := by
  unfold hdrLsqPart
  apply foldl_pair_length_preserve
  intro s c
  dsimp only
  split <;> simp

/-! ## Endpoint-range preservation -/

theorem hdrLsq_range (lns : List (List Int)) (wt : List Nat) (e0 e1 : List Int)
    (he0 : ∀ x ∈ e0, hdrEndpointInRange x) (he1 : ∀ x ∈ e1, hdrEndpointInRange x) :
    (∀ x ∈ (hdrLsq lns wt e0 e1).1, hdrEndpointInRange x) ∧
    (∀ x ∈ (hdrLsq lns wt e0 e1).2, hdrEndpointInRange x) := by
  unfold hdrLsq
  apply foldl_pair_range_preserve
  · intro s c hs0 hs1
    dsimp only
    split
    · exact ⟨hs0, hs1⟩
    · constructor
      · exact allRange_set hs0 (hdrClamp_range _)
      · exact allRange_set hs1 (hdrClamp_range _)
  · exact ⟨he0, he1⟩

theorem hdrLsq4_range (lns : List (List Int)) (wt : List Nat) (e0 e1 : List Int)
    (he0 : ∀ x ∈ e0, hdrEndpointInRange x) (he1 : ∀ x ∈ e1, hdrEndpointInRange x) :
    (∀ x ∈ (hdrLsq4 lns wt e0 e1).1, hdrEndpointInRange x) ∧
    (∀ x ∈ (hdrLsq4 lns wt e0 e1).2, hdrEndpointInRange x) := by
  unfold hdrLsq4
  apply foldl_pair_range_preserve
  · intro s c hs0 hs1
    dsimp only
    split
    · exact ⟨hs0, hs1⟩
    · constructor
      · exact allRange_set hs0 (hdrClamp_range _)
      · exact allRange_set hs1 (hdrClamp_range _)
  · exact ⟨he0, he1⟩

theorem hdrLsqPart_range (lns : List (List Int)) (wt : List Nat) (partOf : List Nat)
    (subset : Nat) (e0 e1 : List Int)
    (he0 : ∀ x ∈ e0, hdrEndpointInRange x) (he1 : ∀ x ∈ e1, hdrEndpointInRange x) :
    (∀ x ∈ (hdrLsqPart lns wt partOf subset e0 e1).1, hdrEndpointInRange x) ∧
    (∀ x ∈ (hdrLsqPart lns wt partOf subset e0 e1).2, hdrEndpointInRange x) := by
  unfold hdrLsqPart
  apply foldl_pair_range_preserve
  · intro s c hs0 hs1
    dsimp only
    split
    · exact ⟨hs0, hs1⟩
    · constructor
      · exact allRange_set hs0 (hdrClamp_range _)
      · exact allRange_set hs1 (hdrClamp_range _)
  · exact ⟨he0, he1⟩

end Texcomp
