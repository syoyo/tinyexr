/-
  TinyEXR - mipmap pyramid geometry and box-downsample spans.

  Models `level_dim_step` and the per-destination-pixel source spans used by
  `downsample_rows` in `src/exr_mip.c`:

  * a mip level dimension halving (ceil or floor, clamped to at least 1),
  * the sequence of (width, height) levels until 1x1,
  * the source span `[floor(i*s/d), floor((i+1)*s/d))` for destination index
    `i` when downsampling `s` source pixels to `d` destination pixels.

  The span partition theorems show the spans are non-empty, contiguous and
  cover `[0, s)` when `0 < d ≤ s` (the downsample precondition).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

namespace Exr

set_option linter.unusedVariables false

/-- `level_dim_step(s, up)`: ceil(s/2) or floor(s/2), clamped to at least 1. -/
def levelDimStep (s : Nat) (up : Bool) : Nat :=
  let n := if up then (s + 1) / 2 else s / 2
  if n < 1 then 1 else n

theorem levelDimStep_pos (s : Nat) (up : Bool) : 0 < levelDimStep s up := by
  unfold levelDimStep
  by_cases h : (if up then (s + 1) / 2 else s / 2) < 1
  · simp [h]
  · simp [h]
    omega

theorem levelDimStep_le (s : Nat) (hs : 1 ≤ s) (up : Bool) :
    levelDimStep s up ≤ s := by
  cases up with
  | false =>
      unfold levelDimStep
      simp only [Bool.false_eq_true, ↓reduceIte]
      split
      · exact hs
      · rename_i h; exact Nat.div_le_self s 2
  | true =>
      unfold levelDimStep
      simp only [↓reduceIte]
      split
      · exact hs
      · rename_i h
        have hdm := Nat.div_add_mod (s + 1) 2
        have hr : (s + 1) % 2 < 2 := Nat.mod_lt _ (by decide)
        omega

theorem levelDimStep_lt (s : Nat) (hs : 1 < s) (up : Bool) :
    levelDimStep s up < s := by
  cases up with
  | false =>
      unfold levelDimStep
      simp only [Bool.false_eq_true, ↓reduceIte]
      split
      · omega
      · rename_i h
        have hdm := Nat.div_add_mod s 2
        have hr : s % 2 < 2 := Nat.mod_lt _ (by decide)
        omega
  | true =>
      unfold levelDimStep
      simp only [↓reduceIte]
      split
      · omega
      · rename_i h
        have hdm := Nat.div_add_mod (s + 1) 2
        have hr : (s + 1) % 2 < 2 := Nat.mod_lt _ (by decide)
        omega

/-- The mip level dimensions from `(w, h)` until `(1, 1)`. `fuel` bounds the
    number of steps (the sum `w + h + 1` always suffices). -/
def mipDimsAux (w h : Nat) (up : Bool) : Nat → List (Nat × Nat)
  | 0 => []
  | fuel + 1 =>
      (w, h) :: (if w ≤ 1 && h ≤ 1 then []
                 else mipDimsAux (levelDimStep w up) (levelDimStep h up) up fuel)

def mipDims (w h : Nat) (up : Bool) : List (Nat × Nat) :=
  mipDimsAux w h up (w + h + 1)

/-- Start of destination pixel `i`'s source span. -/
def spanStart (i s d : Nat) : Nat := i * s / d

/-- Unclamped end of destination pixel `i`'s source span. -/
def spanEndRaw (i s d : Nat) : Nat := (i + 1) * s / d

/-- Clamped, non-empty source span end matching `downsample_rows`. -/
def spanEnd (i s d : Nat) : Nat :=
  let a := spanStart i s d
  let b := spanEndRaw i s d
  let b := if b ≤ a then a + 1 else b
  min b s

/-- Under `0 < d ≤ s`, the raw span is strictly after its start: the guard
    `b ≤ a` in the C code only fires for degenerate geometries. -/
theorem spanEndRaw_gt_start {s d i : Nat} (hd : 0 < d) (hds : d ≤ s) :
    spanStart i s d < spanEndRaw i s d := by
  unfold spanStart spanEndRaw
  have habe : (i + 1) * s = i * s + s := by rw [Nat.succ_mul]
  rw [habe]
  have hstep : (i * s + d) / d = i * s / d + 1 := by
    have := Nat.add_mul_div_right (i * s) 1 hd
    simpa using this
  have hmono : (i * s + d) / d ≤ (i * s + s) / d :=
    Nat.div_le_div_right (by omega)
  omega

/-- The raw span end stays within the source size for destination indices
    inside the destination extent. -/
theorem spanEndRaw_le {s d i : Nat} (hd : 0 < d) (hid : i < d) :
    spanEndRaw i s d ≤ s := by
  unfold spanEndRaw
  have hle : (i + 1) * s ≤ s * d := by
    have : i + 1 ≤ d := by omega
    have := Nat.mul_le_mul_right s this
    rw [Nat.mul_comm d s] at this
    exact this
  have hdiv : (i + 1) * s / d ≤ s * d / d := Nat.div_le_div_right hle
  have hcancel : s * d / d = s := by
    rw [Nat.mul_comm]
    exact Nat.mul_div_right s hd
  omega

/-- For valid downsample geometry, `spanEnd` has its simple raw form. -/
theorem spanEnd_eq_raw {s d i : Nat} (hd : 0 < d) (hds : d ≤ s) (hid : i < d) :
    spanEnd i s d = spanEndRaw i s d := by
  unfold spanEnd
  have hgt := spanEndRaw_gt_start (i := i) hd hds
  have hle := spanEndRaw_le (s := s) (i := i) hd hid
  have hnot : ¬ spanEndRaw i s d ≤ spanStart i s d := by omega
  simp [hnot]
  omega

/-- Consecutive spans touch exactly: end of `i` equals start of `i + 1`. -/
theorem spanEnd_eq_next {s d i : Nat} (hd : 0 < d) (hds : d ≤ s) (hid : i < d) :
    spanEnd i s d = spanStart (i + 1) s d := by
  rw [spanEnd_eq_raw hd hds hid]
  rfl

/-- The first span starts at the first source pixel. -/
theorem spanStart_zero (s d : Nat) : spanStart 0 s d = 0 := by
  unfold spanStart
  simp

/-- The last destination span ends at the source extent: the spans cover
    `[0, s)` with no gaps. -/
theorem spanEnd_last {s d : Nat} (hd : 0 < d) (hds : d ≤ s) :
    spanEnd (d - 1) s d = s := by
  have hlt : d - 1 < d := by omega
  rw [spanEnd_eq_raw hd hds hlt]
  unfold spanEndRaw
  have hdm1 : d - 1 + 1 = d := by omega
  rw [hdm1]
  rw [Nat.mul_comm d s]
  exact Nat.mul_div_left s hd

/-- Every span is non-empty under valid geometry. -/
theorem span_nonempty {s d i : Nat} (hd : 0 < d) (hds : d ≤ s) (hid : i < d) :
    spanStart i s d < spanEnd i s d := by
  rw [spanEnd_eq_raw hd hds hid]
  exact spanEndRaw_gt_start hd hds

end Exr
