/-
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause

  ACES 2.0 FixedFunction parameters shared by YAML and CLF, and the
  table-independent RGB to JMh stage of toc_aces2.c.
-/
import Tocio.Builtins
import Tocio.FixedFunc

namespace Tocio

structure Aces2Params where
  stage : Nat
  inverse : Bool
  peak : FB
  primaries : List FB
  deriving Repr

namespace Aces2Params

/-- The low bit is the direction. RGB to JMh omits the peak, and
    tone scale omits the limiting primaries. -/
def ofStyle (id : Nat) (values : List FB) : Option Aces2Params := do
  guard (100 ≤ id && id < 108)
  let stage := (id - 100) / 2
  let skip := if stage == 1 then 0 else 1
  guard (values.length == skip + (if stage == 2 then 0 else 8))
  let peak := if stage == 1 then fconst 100 else fuget values 0
  let pk := f32of peak
  guard (pk >= 1 && pk <= 10000 && pk == floorf pk)
  let lim := if stage == 2 then a2Rec709 else values.drop skip
  guard (![1, 3, 5, 7].any (fun i => fzero (fuget lim i)))
  -- A singular primary matrix also fails toc_aces2_init. The later checks
  -- on the generated gamut hue tables remain outside this model.
  guard (initJmh lim).isSome
  return ⟨stage, id % 2 == 1, peak, lim⟩

/-- An accepted style preserves the encoded stage and direction, uses
    the stage-specific parameter count and carries eight chromaticities.
    The peak range and integrality are stated using the C model's tests. -/
theorem layout {id : Nat} {values : List FB} {p : Aces2Params}
    (h : ofStyle id values = some p) :
    p.stage < 4 ∧ id = 100 + 2*p.stage + p.inverse.toNat ∧
    (1 ≤ f32of p.peak ∧ f32of p.peak ≤ 10000 ∧ (f32of p.peak == floorf (f32of p.peak)) = true) ∧
    p.primaries.length = 8 ∧
    values.length = (if p.stage = 1 then 0 else 1) + (if p.stage = 2 then 0 else 8) := by
  simp [ofStyle, guard, Option.bind_eq_some_iff] at h
  rcases h with ⟨⟨lo, hi⟩, count, peak, _, _, rfl⟩
  refine ⟨by dsimp; omega, ?_, peak, ?_, count⟩
  · dsimp
    have bit : id % 2 = 0 ∨ id % 2 = 1 := by omega
    rcases bit with bit | bit <;> rw [bit] <;> simp <;> omega
  · dsimp
    split
    · rfl
    · rename_i ne
      simp only [ne, ↓reduceIte, List.length_drop] at count ⊢
      omega

def toOp (p : Aces2Params) : COp :=
  .aces2 (aces2Scalars p.peak p.primaries) p.inverse p.stage

/-- The ACES kernel reduces to the first quadrant before evaluating
    the polynomial, unlike the older fixed-function hue calculation. -/
def atan2 (y x : Float32) : Float32 :=
  let atan := fun z : Float32 =>
    let t := z * z
    z * (0.99997726 + t * (-0.33262347 + t * (0.19354346 +
         t * (-0.11643287 + t * (0.05265332 + t * (-0.01172120))))))
  let ax := if x < 0 then -x else x
  let ay := if y < 0 then -y else y
  if ax == 0 && ay == 0 then 0 else
    let r := if ax >= ay then atan (ay / ax) else 1.57079632679489662 - atan (ax / ay)
    let r := if x < 0 then 3.14159265358979 - r else r
    if y < 0 then -r else r

def rgbToJmh (p : Aces2Params) (r g b : Float32) :
    Option (Float32 × Float32 × Float32) := do
  guard (p.stage == 1 && !p.inverse)
  let j ← initJmh p.primaries
  let cam := m3vec j.rgbToCam [fbits r, fbits g, fbits b]
  let aab := m3vec j.coneToAab (cam.map coneFwd)
  let light := fuget aab 0
  if f32of light ≤ 0 then return (0, 0, 0)
  let a := f32of (fuget aab 1)
  let b := f32of (fuget aab 2)
  let hue := 180 * atan2 b a / 3.14159265358979
  return (f32of (achromaticNToJ light j.cz), sqrtf (a*a + b*b),
          if hue < 0 then hue + 360 else hue)

end Aces2Params
end Tocio
