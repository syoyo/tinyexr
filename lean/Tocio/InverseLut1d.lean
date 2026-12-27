/-
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause

  CLF inverse LUT baking, following toc_processor.c. The CLF reader has
  already normalized input samples and expanded monochrome rows to RGB.
-/
namespace Tocio.InverseLut1d

structure Curve where
  data : Array Float32
  increasing : Bool
  first : Nat
  last : Nat
  ordered : first ≤ last
  valid : last < data.size

/-- Count consecutive equal neighbours from one end, stopping at the other. -/
def plateau (same : Nat → Bool) (limit : Nat) : Nat :=
  go 0 limit
where
  go (i : Nat) : Nat → Nat
    | 0 => i
    | fuel + 1 => if same i then go (i + 1) fuel else i

theorem plateau_le (same : Nat → Bool) (limit : Nat) : plateau same limit ≤ limit := by
  suffices ∀ i fuel, plateau.go same i fuel ≤ i + fuel from by
    simpa [plateau] using this 0 limit
  intro i fuel
  induction fuel generalizing i with
  | zero => simp [plateau.go]
  | succ k ih =>
    rw [plateau.go]
    split
    · have := ih (i + 1)
      omega
    · omega

def prepare (rgb : Array Float32) (n c : Nat) : Curve := Id.run do
  let sample := fun i => rgb[i * 3 + c]?.getD 0
  let inc := sample 0 < sample (n - 1)
  let mut prev := sample 0
  let mut tail := #[]
  for i in [1:n] do
    let v := sample i
    if decide inc == decide (v > prev) then prev := v
    tail := tail.push prev
  let ys := #[sample 0] ++ tail
  -- Trim the right end first. A constant curve then uses index zero.
  let last := tail.size - plateau (fun i => ys[tail.size - 1 - i]?.getD 0 == prev) tail.size
  let same := fun i : Nat => ys[i + 1]?.getD 0 == sample 0
  return ⟨ys, decide inc, plateau same last, last, plateau_le same last, by
    rw [show ys.size = 1 + tail.size from Array.size_append]
    unfold last
    omega⟩

/-- Binary search over the effective interval, including both endpoints. -/
def lower (below : Nat → Bool) (a b : Nat) : Nat :=
  if a < b then
    let mid := a + (b - a) / 2
    if below mid then lower below (mid + 1) b else lower below a mid
  else a
termination_by b - a
decreasing_by all_goals omega

theorem lower_bounds (below : Nat → Bool) (a b : Nat) (h : a ≤ b) :
    a ≤ lower below a b ∧ lower below a b ≤ b := by
  induction a, b using lower.induct below with
  | case1 a b hab mid hmid ih =>
    have := ih (by unfold mid; omega)
    rw [lower, ite_eq_left hab, ite_eq_left hmid]
    unfold mid at *
    omega
  | case2 a b hab mid hmid ih =>
    have := ih (by unfold mid; omega)
    rw [lower, ite_eq_left hab, ite_eq_right hmid]
    unfold mid at *
    omega
  | case3 => rw [lower]; split <;> omega

def bracket (below : Nat → Bool) (a b : Nat) : Nat × Nat :=
  let hi := lower below a b
  (max a (hi - 1), hi)

theorem bracket_bounds (below : Nat → Bool) (a b n : Nat) (h : a ≤ b) (hn : b < n) :
    let (i, j) := bracket below a b
    a ≤ i ∧ i ≤ j ∧ j < n := by
  have := lower_bounds below a b h
  simp only [bracket]
  omega

theorem curve_indices (curve : Curve) (below : Nat → Bool) :
    let (i, j) := bracket below curve.first curve.last
    curve.first ≤ i ∧ i ≤ j ∧ j < curve.data.size :=
  bracket_bounds below _ _ _ curve.ordered curve.valid

def eval (curve : Curve) (t : Float32) : Float32 :=
  let sign := fun x : Float32 => if curve.increasing then x else -x
  let y := fun i : Nat => sign (curve.data[i]?.getD 0)
  let v := sign t
  let v := if v < y curve.first then y curve.first else v
  let v := if v > y curve.last then y curve.last else v
  let (lo, hi) := bracket (fun i => decide (y i < v)) curve.first curve.last
  let frac := if y hi > y lo then (v - y lo) / (y hi - y lo) else 0
  (Float32.ofNat lo + frac) / Float32.ofNat (curve.data.size - 1)

def sampleCount (n : Nat) (rgb : Array Float32) : Nat :=
  if rgb.any (fun v => v < -0.00001 || v > 1.0 + 0.00001) then 65536
  else if [256, 1024, 4096, 65536].contains n then n else 4096

def resample (curves : Array Curve) (lo hi : Float32) (m : Nat) : List Float32 :=
  (List.range (m * 3)).map fun k =>
    let t := lo + (hi - lo) * Float32.ofNat (k / 3) / Float32.ofNat (m - 1)
    match curves[k % 3]? with
    | some curve => eval curve t
    | none => 0

theorem resample_length (curves : Array Curve) (lo hi : Float32) (m : Nat) :
    (resample curves lo hi m).length = m * 3 := by simp [resample]

def bake (n : Nat) (rgb : Array Float32) :
    Option (Nat × Float32 × Float32 × List Float32) := Id.run do
  let curves := #[0, 1, 2].map (prepare rgb n)
  let mut lo : Float32 := 1e30
  let mut hi : Float32 := -1e30
  for curve in curves do
    for i in [curve.first, curve.last] do
      let x := curve.data[i]?.getD 0
      if x < lo then lo := x
      if x > hi then hi := x
  if !(hi > lo) then return none
  let m := sampleCount n rgb
  return some (m, lo, hi, resample curves lo hi m)

end Tocio.InverseLut1d
