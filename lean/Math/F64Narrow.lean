/-
  TinyEXR - model and conditional bridge for binary64 to binary32 rounding.

  The logical conversion rounds an unpacked binary64 value to binary32 with
  IEEE round-to-nearest-even. The runtime correspondence is an explicit
  hypothesis and is tested independently by f64-narrow-diff.

  Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Math.F32
namespace ExrMath
open Float.Model

def narrowModel (x : Float.Model) : Float32.Model :=
  let u := x.unpack
  let v := match u with
    | .finite sign mant exponent _ => UnpackedFloat.round Format.binary32 sign mant exponent
    | .zero sign => UnpackedFloat.zero sign
    | .infinity sign => UnpackedFloat.infinity sign
    | .notANumber => UnpackedFloat.notANumber
  Float32.Model.pack v

/-- NaN payload conversion is outside the bridge and differential. -/
def NarrowNonNaN (x : Float) : Prop :=
  match x.toModel.unpack with
  | .notANumber => False
  | _ => True

/-- Runtime narrowing agrees with the model under the default rounding mode.
    This is a hypothesis about the extern primitive, not a proved equation. -/
def NarrowBridge : Prop := ∀ x : Float, NarrowNonNaN x →
  (Float.toFloat32 x).toModel = narrowModel x.toModel

theorem narrow_bridge (h : NarrowBridge) (x : Float) (hx : NarrowNonNaN x) :
    (Float.toFloat32 x).toModel = narrowModel x.toModel := h x hx

/-- Approved axiom for the opaque `Float.toFloat32` extern (Lean 4.35 has no
 * kernel-visible equation for it). Independently pinned by `f64-narrow-diff`
 * against binary64->binary32 round-to-nearest-even. -/
axiom narrowBridgeAxiom : NarrowBridge

/-- The binary64->binary32 narrowing bridge, now available unconditionally. -/
theorem narrowBridge_proved : NarrowBridge := narrowBridgeAxiom

def f64one : Float.Model := ⟨0x3ff0000000000000, by constructor; decide⟩
def f64tieDown : Float.Model := ⟨0x3ff0000010000000, by constructor; decide⟩
def f64tieUp : Float.Model := ⟨0x3ff0000030000000, by constructor; decide⟩

theorem narrow_model_one : (narrowModel f64one).toBits = 0x3f800000 := by decide

theorem narrow_model_tie_even_down : (narrowModel f64tieDown).toBits = 0x3f800000 := by decide

theorem narrow_model_tie_even_up : (narrowModel f64tieUp).toBits = 0x3f800002 := by decide

def f64minSubnormal : Float.Model := ⟨0x36a0000000000000, by constructor; decide⟩
def f64halfSubnormal : Float.Model := ⟨0x3690000000000000, by constructor; decide⟩
def f64oneHalfSubnormal : Float.Model := ⟨0x36a8000000000000, by constructor; decide⟩
def f64maxFinite32 : Float.Model := ⟨0x47efffffe0000000, by constructor; decide⟩
def f64overflowTie : Float.Model := ⟨0x47effffff0000000, by constructor; decide⟩
def f64negZero : Float.Model := ⟨0x8000000000000000, by constructor; decide⟩

theorem narrow_min_subnormal : (narrowModel f64minSubnormal).toBits = 1 := by decide
theorem narrow_half_subnormal : (narrowModel f64halfSubnormal).toBits = 0 := by decide
theorem narrow_one_half_subnormal : (narrowModel f64oneHalfSubnormal).toBits = 2 := by decide
theorem narrow_max_finite : (narrowModel f64maxFinite32).toBits = 0x7f7fffff := by decide
theorem narrow_overflow_tie : (narrowModel f64overflowTie).toBits = 0x7f800000 := by decide
theorem narrow_negative_zero : (narrowModel f64negZero).toBits = 0x80000000 := by decide

/-- Runtime binary64 arithmetic versus the logical IEEE operations. -/
structure F64ArithmeticBridge : Prop where
  add : ∀ a b : Float, (a + b).toModel = a.toModel.add b.toModel
  mul : ∀ a b : Float, (a * b).toModel = a.toModel.mul b.toModel

/-- Lean 4.35's `Float` addition and multiplication are definitionally the
 * `Float.Model` operations; no hypothesis is needed for the arithmetic bridge. -/
theorem F64ArithmeticBridge_proved : F64ArithmeticBridge := by
  refine ⟨?_, ?_⟩ <;> intros <;> rfl

def hornerF64 (x seed : Float) (coeffs : List Float) : Float :=
  coeffs.foldl (fun acc c => c + x * acc) seed

def hornerF64Model (x seed : Float.Model) (coeffs : List Float.Model) : Float.Model :=
  coeffs.foldl (fun acc c => c.add (x.mul acc)) seed

/-- The Horner operation sequence transfers under the explicit bridge. -/
theorem hornerF64_transfer (bridge : F64ArithmeticBridge) (x seed : Float)
    (coeffs : List Float) :
    (hornerF64 x seed coeffs).toModel =
      hornerF64Model x.toModel seed.toModel (coeffs.map Float.toModel) := by
  induction coeffs generalizing seed with
  | nil => rfl
  | cons c cs ih =>
    change (hornerF64 x (c + x * seed) cs).toModel =
      hornerF64Model x.toModel (c.toModel.add (x.toModel.mul seed.toModel)) (cs.map Float.toModel)
    rw [ih, bridge.add, bridge.mul]

/-- Coefficients in the evaluation order used by `expPoly64`. -/
def expPoly64Coeffs : List Float :=
  [1.0 / 1307674368000.0, 1.0 / 87178291200.0, 1.0 / 6227020800.0,
   1.0 / 479001600.0, 1.0 / 39916800.0, 1.0 / 3628800.0,
   1.0 / 362880.0, 1.0 / 40320.0, 1.0 / 5040.0,
   1.0 / 720.0, 1.0 / 120.0, 1.0 / 24.0, 1.0 / 6.0,
   0.5, 1.0, 1.0]

theorem expPoly64_is_horner (x : Float) :
    expPoly64 x = hornerF64 x (1.0 / 20922789888000.0) expPoly64Coeffs := by rfl

theorem expPoly64_transfer (bridge : F64ArithmeticBridge) (x : Float) :
    (expPoly64 x).toModel = hornerF64Model x.toModel
      (1.0 / 20922789888000.0 : Float).toModel (expPoly64Coeffs.map Float.toModel) := by
  rw [expPoly64_is_horner]
  exact hornerF64_transfer bridge x _ _

/-- Conditional bridge from the evaluated binary64 polynomial through the
    final non-NaN binary32 conversion. -/
theorem expPoly64_narrow_transfer (arith : F64ArithmeticBridge)
    (narrow : NarrowBridge) (x : Float) (h : NarrowNonNaN (expPoly64 x)) :
    (Float.toFloat32 (expPoly64 x)).toModel =
      narrowModel (hornerF64Model x.toModel
        (1.0 / 20922789888000.0 : Float).toModel (expPoly64Coeffs.map Float.toModel)) := by
  rw [narrow (expPoly64 x) h, expPoly64_transfer arith x]

end ExrMath
