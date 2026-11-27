/-
  TinyEXR - universal call-count bound for the exact-cost YAML engine.

  Each worker invocation charges one call. A mapping worker may invoke two
  children with the same fuel, so the tight uniform bound is exponential:
  a worker started with fuel `n` makes at most `2^(n+1) - 1` calls. This module
  proves that bound by mutual induction and lifts it to the document parser.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Tocio.YamlCost
import Mathlib.Tactic

namespace Tocio
set_option maxHeartbeats 2000000
set_option linter.unusedVariables false


lemma bound_step {n c : Nat} (hc : c ≤ 2 ^ (n + 1) - 1) : c + 1 ≤ 2 ^ (n + 1 + 1) - 1 := by
  have hp : 2 ^ (n + 1) ≤ 2 ^ (n + 1 + 1) - 1 := by
    rw [pow_succ]
    have hpos : 0 < 2 ^ (n + 1) := pow_pos (by decide : (0 : Nat) < 2) _
    omega
  have hlt : c < 2 ^ (n + 1) := Nat.lt_of_le_pred (pow_pos (by decide : (0 : Nat) < 2) _) hc
  exact le_trans (Nat.succ_le_of_lt hlt) hp

lemma bound_combine {n c1 c2 : Nat}
    (h1 : c1 ≤ 2 ^ (n + 1) - 1) (h2 : c2 ≤ 2 ^ (n + 1) - 1) :
    c2 + c1 + 1 ≤ 2 ^ (n + 1 + 1) - 1 := by
  rw [pow_succ]
  have hpos : 0 < 2 ^ (n + 1) := pow_pos (by decide : (0 : Nat) < 2) _
  omega

theorem parseCost_calls_le (fuel : Nat) :
    (∀ (base : Nat) (ls : List YL2) (v : YamlValue) (rem : List YL2) (left calls : Nat),
      parseValueCost fuel base ls = some (v, rem, left, calls) → calls ≤ 2 ^ (fuel + 1) - 1) ∧
    (∀ (base : Nat) (ls : List YL2) (acc : List (String × YamlValue))
        (v : YamlValue) (rem : List YL2) (left calls : Nat),
      parseMapCost fuel base ls acc = some (v, rem, left, calls) → calls ≤ 2 ^ (fuel + 1) - 1) ∧
    (∀ (base : Nat) (ls : List YL2) (acc : List YamlValue)
        (v : YamlValue) (rem : List YL2) (left calls : Nat),
      parseSeqCost fuel base ls acc = some (v, rem, left, calls) → calls ≤ 2 ^ (fuel + 1) - 1) := by
  induction fuel with
  | zero =>
      refine ⟨?_, ?_, ?_⟩
      · intro base ls v rem left calls hr
        cases ls with
        | nil => rw [parseValueCost.eq_1] at hr; cases hr; norm_num
        | cons l tail => rw [parseValueCost.eq_2] at hr; contradiction
      · intro base ls acc v rem left calls hr
        cases ls with
        | nil => rw [parseMapCost.eq_1] at hr; cases hr; norm_num
        | cons l tail =>
            rw [parseMapCost.eq_2] at hr
            by_cases h1 : l.indent < base
            · rw [itePos h1] at hr; cases hr; norm_num
            · rw [iteNeg h1] at hr
              by_cases h2 : l.indent > base
              · rw [itePos h2] at hr; cases hr; norm_num
              · rw [iteNeg h2] at hr; contradiction
      · intro base ls acc v rem left calls hr
        cases ls with
        | nil => rw [parseSeqCost.eq_1] at hr; cases hr; norm_num
        | cons l tail =>
            rw [parseSeqCost.eq_2] at hr
            by_cases h1 : l.indent < base
            · rw [itePos h1] at hr; cases hr; norm_num
            · rw [iteNeg h1] at hr
              by_cases h2 : l.indent > base
              · rw [itePos h2] at hr; cases hr; norm_num
              · rw [iteNeg h2] at hr
                by_cases h3 : (!isSeqItemText l.text) = true
                · rw [itePos h3] at hr; cases hr; norm_num
                · rw [iteNeg h3] at hr; contradiction
  | succ n ih =>
      obtain ⟨hV, hM, hS⟩ := ih
      refine ⟨?_, ?_, ?_⟩
      · intro base ls v rem left calls hr
        cases ls with
        | nil => rw [parseValueCost.eq_1] at hr; cases hr; exact bound_step (Nat.zero_le _)
        | cons l tail =>
            rw [parseValueCost.eq_3] at hr
            by_cases h1 : isSeqItemText l.text = true
            · rw [itePos h1] at hr
              change (parseSeqCost n base (l :: tail) []).bind
                (fun x : CostResult => some (x.1, x.2.1, x.2.2.1, x.2.2.2 + 1)) =
                some (v, rem, left, calls) at hr
              rw [Option.bind_eq_some_iff] at hr
              obtain ⟨⟨rv, rrem, rleft, rcalls⟩, hr1, hr2⟩ := hr
              have hb := hS base (l :: tail) [] rv rrem rleft rcalls hr1
              have hcalls : calls = rcalls + 1 := by
                cases hr2
                rfl
              rw [hcalls]
              exact bound_step hb
            · rw [iteNeg h1] at hr
              change (parseMapCost n base (l :: tail) []).bind
                (fun x : CostResult => some (x.1, x.2.1, x.2.2.1, x.2.2.2 + 1)) =
                some (v, rem, left, calls) at hr
              rw [Option.bind_eq_some_iff] at hr
              obtain ⟨⟨rv, rrem, rleft, rcalls⟩, hr1, hr2⟩ := hr
              have hb := hM base (l :: tail) [] rv rrem rleft rcalls hr1
              have hcalls : calls = rcalls + 1 := by
                cases hr2
                rfl
              rw [hcalls]
              exact bound_step hb
      · intro base ls acc v rem left calls hr
        cases ls with
        | nil => rw [parseMapCost.eq_1] at hr; cases hr; exact bound_step (Nat.zero_le _)
        | cons l tail =>
            rw [parseMapCost.eq_3] at hr
            by_cases h1 : l.indent < base
            · rw [itePos h1] at hr; cases hr; exact bound_step (Nat.zero_le _)
            · rw [iteNeg h1] at hr
              by_cases h2 : l.indent > base
              · rw [itePos h2] at hr; cases hr; exact bound_step (Nat.zero_le _)
              · rw [iteNeg h2] at hr
                cases hkv : parseKv l.text with
                | none => simp [hkv] at hr
                | some kv =>
                    simp [hkv] at hr
                    by_cases he : kv.val = ""
                    · rw [itePos he] at hr
                      let sub := tail.takeWhile (fun x => x.indent > base)
                      let rem := tail.dropWhile (fun x => x.indent > base)
                      have hsubdef : sub = tail.takeWhile (fun x => x.indent > base) := rfl
                      have hremdef : rem = tail.dropWhile (fun x => x.indent > base) := rfl
                      rw [← hsubdef, ← hremdef] at hr
                      cases hsub : sub with
                      | nil =>
                          simp [hsub] at hr
                      | cons x xs =>
                          cases hvsub : parseValueCost n x.indent (x :: xs) with
                          | none =>
                              simp [hsub, hvsub] at hr
                          | some r =>
                              simp [hsub, hvsub] at hr
                              rw [Option.bind_eq_some_iff] at hr
                              obtain ⟨⟨r2v, r2rem, r2left, r2calls⟩, hr21, hr22⟩ := hr
                              obtain ⟨rv, rrem, rleft, rcalls⟩ := r
                              have hb1 := hV x.indent (x :: xs) rv rrem rleft rcalls hvsub
                              have hb2 := hM base rem ((kv.key, rv) :: acc) r2v r2rem r2left r2calls hr21
                              have hcalls : calls = r2calls + rcalls + 1 := by
                                cases hr22
                                rfl
                              rw [hcalls]
                              exact bound_combine hb1 hb2
                    · rw [iteNeg he] at hr
                      change (parseMapCost n base tail ((kv.key, .str kv.val) :: acc)).bind
                        (fun r : CostResult => some (r.1, r.2.1, r.2.2.1, r.2.2.2 + 1)) =
                        some (v, rem, left, calls) at hr
                      rw [Option.bind_eq_some_iff] at hr
                      obtain ⟨⟨rv, rrem, rleft, rcalls⟩, hr1, hr2⟩ := hr
                      have hb := hM base tail ((kv.key, .str kv.val) :: acc) rv rrem rleft rcalls hr1
                      have hcalls : calls = rcalls + 1 := by
                        cases hr2
                        rfl
                      rw [hcalls]
                      exact bound_step hb
      · intro base ls acc v rem left calls hr
        cases ls with
        | nil => rw [parseSeqCost.eq_1] at hr; cases hr; exact bound_step (Nat.zero_le _)
        | cons l tail =>
            rw [parseSeqCost.eq_3] at hr
            by_cases h1 : l.indent < base
            · rw [itePos h1] at hr; cases hr; exact bound_step (Nat.zero_le _)
            · rw [iteNeg h1] at hr
              by_cases h2 : l.indent > base
              · rw [itePos h2] at hr; cases hr; exact bound_step (Nat.zero_le _)
              · rw [iteNeg h2] at hr
                by_cases h3 : isSeqItemText l.text = true
                · have hnot : ¬ ((!isSeqItemText l.text) = true) := by simp [h3]
                  rw [iteNeg hnot] at hr
                  change (parseSeqCost n base tail ((.str (stripSeqItem l.text)) :: acc)).bind
                    (fun r : CostResult => some (r.1, r.2.1, r.2.2.1, r.2.2.2 + 1)) =
                    some (v, rem, left, calls) at hr
                  rw [Option.bind_eq_some_iff] at hr
                  obtain ⟨⟨rv, rrem, rleft, rcalls⟩, hr1, hr2⟩ := hr
                  have hb := hS base tail ((.str (stripSeqItem l.text)) :: acc) rv rrem rleft rcalls hr1
                  have hcalls : calls = rcalls + 1 := by
                    cases hr2
                    rfl
                  rw [hcalls]
                  exact bound_step hb
                · have hnot : (!isSeqItemText l.text) = true := by simp [h3]
                  rw [itePos hnot] at hr; cases hr; exact bound_step (Nat.zero_le _)

theorem parseYamlCostV_calls_le (lines : List YL2) (v : YamlValue) (calls : Nat) :
    parseYamlCostV lines = some (v, calls) → calls ≤ 2 ^ (yamlEntryFuel + 1) - 1 := by
  intro h
  unfold parseYamlCostV at h
  obtain ⟨hv, hm, hs⟩ := parseCost_calls_le yamlEntryFuel
  cases h' : parseValueCost yamlEntryFuel 0 lines with
  | none => simp [h'] at h
  | some r =>
      simp [h'] at h
      obtain ⟨rv, rrem, rleft, rcalls⟩ := r
      have hcalls : calls = rcalls := by
        exact h.2.symm
      rw [hcalls]
      exact hv 0 lines rv rrem rleft rcalls h'
end Tocio
