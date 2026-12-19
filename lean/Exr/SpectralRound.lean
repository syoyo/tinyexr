/-
  TinyEXR - concrete nearest-53-bit binary rounding model for the spectral
  Fourier error bounds.

  Defines an explicit mathematical binary64 rounding function
  `roundBinary64 : ℝ → ℝ` (nearest multiple of `2^(e-52)` for the binade
  `2^e ≤ |z| < 2^(e+1)`) and proves it satisfies
  `RoundNearest (2^-53)`.  This discharges the abstract `(fl, RoundNearest)`
  existential for the Fourier bounds with a concrete rounding function; the
  remaining numeric boundary is the bridge from hardware/`Float.Model`
  operations and decimal literals to this ideal rounded-real model.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.SpectralTranscend
import Mathlib.Algebra.Order.Round
import Mathlib.Analysis.SpecialFunctions.Log.Base
import Mathlib.Analysis.SpecialFunctions.Pow.Real

noncomputable section

namespace Exr.SpectralRound

open Exr.SpectralTranscend

/-- Binary exponent of a nonzero real (`floor(log2 |z|)`). -/
def binExp (z : ℝ) : ℤ := Int.floor (Real.logb 2 |z|)

theorem binExp_lower (z : ℝ) (hz : z ≠ 0) :
    (2 : ℝ) ^ ((binExp z : ℤ) : ℝ) ≤ |z| := by
  have hpos : 0 < |z| := abs_pos.mpr hz
  have hfloor : ((binExp z : ℤ) : ℝ) ≤ Real.logb 2 |z| := by
    exact Int.floor_le (Real.logb 2 |z|)
  exact (Real.le_logb_iff_rpow_le (by norm_num : (1 : ℝ) < 2) hpos).mp hfloor

theorem binExp_upper (z : ℝ) (hz : z ≠ 0) :
    |z| < (2 : ℝ) ^ ((((binExp z + 1 : ℤ) : ℝ))) := by
  have hpos : 0 < |z| := abs_pos.mpr hz
  have hlt : Real.logb 2 |z| < (((binExp z + 1 : ℤ) : ℝ)) := by
    have := Int.lt_floor_add_one (Real.logb 2 |z|)
    rw [binExp]
    simpa [Int.cast_add, add_comm] using this
  exact (Real.logb_lt_iff_lt_rpow (by norm_num : (1 : ℝ) < 2) hpos).mp hlt

/-- Ideal binary64 rounding: nearest multiple of `2^(e-52)` for the binade
    `2^e ≤ |z| < 2^(e+1)` (with unbounded exponent and ties upward). -/
def roundBinary64 (z : ℝ) : ℝ :=
  if z = 0 then 0 else
    let e : ℤ := binExp z
    let scale : ℝ := (2 : ℝ) ^ (((e - 52 : ℤ) : ℝ))
    ((round (z / scale) : ℤ) : ℝ) * scale

private theorem half_pow_sub (e : ℤ) :
    (1 / 2 : ℝ) * (2 : ℝ) ^ (((e - 52 : ℤ) : ℝ)) =
      (2 : ℝ) ^ (((e - 53 : ℤ) : ℝ)) := by
  have hsum : (((e - 52 : ℤ) : ℝ)) = (((e - 53 : ℤ) : ℝ)) + 1 := by
    push_cast; ring
  rw [hsum, Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
  norm_num
  ring

private theorem pow_neg53 (e : ℤ) :
    (2 : ℝ) ^ (((e - 53 : ℤ) : ℝ)) =
      (1 / 2 ^ 53 : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
  have hsum : (((e - 53 : ℤ) : ℝ)) =
      ((e : ℤ) : ℝ) + (((-53 : ℤ) : ℝ)) := by
    push_cast; ring
  rw [hsum, Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
  have hneg : (2 : ℝ) ^ (((-53 : ℤ) : ℝ)) = (1 / 2 ^ 53 : ℝ) := by
    rw [Real.rpow_intCast]
    norm_num [zpow_neg]
  rw [hneg]
  ring

/-- Concrete nearest-binary rounding error bound: `roundBinary64` satisfies the
    abstract `RoundNearest (2^-53)` predicate on all reals. -/
theorem roundBinary64_error (z : ℝ) :
    |roundBinary64 z - z| ≤ (1 / 2 ^ 53 : ℝ) * |z| := by
  by_cases hz : z = 0
  · subst z
    simp [roundBinary64]
  · unfold roundBinary64
    rw [ite_eq_right hz]
    set e : ℤ := binExp z
    set scale : ℝ := (2 : ℝ) ^ (((e - 52 : ℤ) : ℝ))
    have hscale_pos : 0 < scale :=
      Real.rpow_pos_of_pos (by norm_num : (0 : ℝ) < 2) _
    have hround :
        |(z / scale) - ((round (z / scale) : ℤ) : ℝ)| ≤ 1 / 2 := by
      simpa [abs_sub_comm] using (abs_sub_round (z / scale))
    have hdiff : |((round (z / scale) : ℤ) : ℝ) * scale - z| =
        |(z / scale) - ((round (z / scale) : ℤ) : ℝ)| * scale := by
      have hscale_ne : scale ≠ 0 := ne_of_gt hscale_pos
      have : ((round (z / scale) : ℤ) : ℝ) * scale - z =
          -((z / scale) - ((round (z / scale) : ℤ) : ℝ)) * scale := by
        field_simp [hscale_ne]
        ring
      rw [this, abs_mul, abs_neg, abs_of_pos hscale_pos]
    rw [hdiff]
    calc
      |(z / scale) - ((round (z / scale) : ℤ) : ℝ)| * scale
          ≤ (1 / 2) * scale := mul_le_mul_of_nonneg_right hround hscale_pos.le
      _ = (2 : ℝ) ^ (((e - 53 : ℤ) : ℝ)) := half_pow_sub e
      _ = (1 / 2 ^ 53 : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := pow_neg53 e
      _ ≤ (1 / 2 ^ 53 : ℝ) * |z| := by
        apply mul_le_mul_of_nonneg_left (binExp_lower z hz)
        positivity

/-- `roundBinary64` discharges the abstract `RoundNearest` hypothesis for the
    binary64 Fourier bounds with unit roundoff `u64 = 2^-53`. -/
theorem roundBinary64_roundNearest : RoundNearest u64 roundBinary64 := by
  intro z
  simpa [u64] using roundBinary64_error z


theorem roundBinary64_zero : roundBinary64 0 = 0 := by
  simp [roundBinary64]

/-- End-to-end Fourier binary64 bound with the concrete `roundBinary64`
    rounding function, eliminating the abstract `(fl, RoundNearest)`
    hypothesis. -/
theorem codyWaite_sincosSmall_roundBinary64_error (y : ℝ) (q : ℤ)
    (hrI : |codyWaiteReduce y q| ≤ Real.pi / 4)
    (hrF : |codyWaiteReduceFl roundBinary64 y (q : ℝ)| ≤ 1) :
    let rI := codyWaiteReduce y q
    let rF := codyWaiteReduceFl roundBinary64 y (q : ℝ)
    let Rerr := u64 * (5 + 4 * u64 + u64 * u64) *
      (|y| + |(q : ℝ)| * pio2Hi + |(q : ℝ)| * pio2Lo)
    let L := max (polyLip 1 sinCoeffsR) (polyLip 1 cosCoeffsR)
    let Bfl := max (sinSmallFlErrorBound u64 rF)
      (cosSmallFlErrorBound u64 rF)
    let Btotal :=
      |rI| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) +
        |(q : ℝ)| * ((3 : ℝ) / 10^21) + Rerr * L + Bfl
    |Real.sin y -
        (quadrantSinCosR q (sinSmallFl roundBinary64 rF)
          (cosSmallFl roundBinary64 rF)).1| ≤ Btotal ∧
    |Real.cos y -
        (quadrantSinCosR q (sinSmallFl roundBinary64 rF)
          (cosSmallFl roundBinary64 rF)).2| ≤ Btotal :=
  codyWaite_sincosSmall_binary64_error roundBinary64 u64 y q
    u64_nonneg roundBinary64_roundNearest hrI hrF


/-- Any exact binary64-grid value `k * 2^(b-52)` inside the binade
    `[2^b, 2^(b+1))` is fixed by `roundBinary64`. -/
theorem roundBinary64_exact_of_binade (z : ℝ) (b : ℤ)
    (hz : z ≠ 0)
    (hlo : (2 : ℝ) ^ ((b : ℤ) : ℝ) ≤ |z|)
    (hhi : |z| < (2 : ℝ) ^ (((b + 1 : ℤ) : ℝ)))
    (k : ℤ) (hk : z = (k : ℝ) * (2 : ℝ) ^ (((b - 52 : ℤ) : ℝ))) :
    roundBinary64 z = z := by
  have hpos : 0 < |z| := abs_pos.mpr hz
  have hb1 : ((b : ℤ) : ℝ) ≤ Real.logb 2 |z| :=
    (Real.le_logb_iff_rpow_le (by norm_num : (1 : ℝ) < 2) hpos).mpr hlo
  have hb2 : Real.logb 2 |z| < ((b : ℤ) : ℝ) + 1 := by
    have hcast : (((b + 1 : ℤ) : ℝ)) = ((b : ℤ) : ℝ) + 1 := by
      push_cast; ring
    rw [hcast] at hhi
    exact (Real.logb_lt_iff_lt_rpow (by norm_num : (1 : ℝ) < 2) hpos).mpr hhi
  have hfloor : binExp z = b := by
    rw [binExp, Int.floor_eq_iff]
    exact ⟨hb1, hb2⟩
  unfold roundBinary64
  rw [ite_eq_right hz]
  dsimp only
  rw [hfloor]
  set scale : ℝ := (2 : ℝ) ^ (((b - 52 : ℤ) : ℝ)) with hscale_def
  rw [hscale_def] at hk
  have hpowpos : (0 : ℝ) < (2 : ℝ) ^ (((b - 52 : ℤ) : ℝ)) :=
    Real.rpow_pos_of_pos (by norm_num : (0 : ℝ) < 2) _
  have hdiv : z / scale = (k : ℝ) := by
    rw [hscale_def, hk]
    field_simp [hpowpos.ne']
  rw [hdiv, round_intCast, hk]


/-- Numeric sign multiplier (`-1` or `+1`) for unpacked floats. -/
def signValue (s : Float.Model.UnpackedFloat.Sign) : ℝ :=
  match s with
  | .negative => -1
  | .positive => 1

/-- Any normalized 53-bit significand `m ∈ [2^52, 2^53)` times `2^e` (with
    either sign) is fixed by `roundBinary64`. -/
theorem roundBinary64_normal_significand (s : Float.Model.UnpackedFloat.Sign)
    (m : ℕ) (e : ℤ) (hm0 : 0 < m) (hmlo : 2 ^ 52 ≤ m) (hmhi : m < 2 ^ 53) :
    roundBinary64 (signValue s * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)) =
      signValue s * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
  set y : ℝ := signValue s * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) with hy
  have hm0r : (0 : ℝ) < (m : ℝ) := by exact_mod_cast hm0
  have hpowpos : (0 : ℝ) < (2 : ℝ) ^ ((e : ℤ) : ℝ) :=
    Real.rpow_pos_of_pos (by norm_num : (0 : ℝ) < 2) _
  have hyabs : |y| = (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
    rw [hy]
    cases s <;> simp [signValue, abs_mul, abs_of_pos hm0r, mul_comm]
  have hmlor : (2 : ℝ) ^ (52 : ℕ) ≤ (m : ℝ) := by exact_mod_cast hmlo
  have hmhir : (m : ℝ) < (2 : ℝ) ^ (53 : ℕ) := by exact_mod_cast hmhi
  have hpow52 : (2 : ℝ) ^ ((((52 : ℤ)) : ℝ)) = (2 : ℝ) ^ (52 : ℕ) := by
    norm_num [Real.rpow_intCast]
  have hpow53 : (2 : ℝ) ^ ((((53 : ℤ)) : ℝ)) = (2 : ℝ) ^ (53 : ℕ) := by
    norm_num [Real.rpow_intCast]
  let b : ℤ := e + 52
  have hlo : (2 : ℝ) ^ ((b : ℤ) : ℝ) ≤ |y| := by
    have hcast : ((b : ℤ) : ℝ) = (e : ℝ) + 52 := by
      rw [show b = e + 52 by rfl]; push_cast; ring
    rw [hcast, Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
    rw [show (52 : ℝ) = ((52 : ℤ) : ℝ) by norm_num, hpow52, hyabs]
    simpa [mul_comm, mul_left_comm, mul_assoc] using
      mul_le_mul_of_nonneg_right hmlor hpowpos.le
  have hhi : |y| < (2 : ℝ) ^ (((b + 1 : ℤ) : ℝ)) := by
    have hcast : (((b + 1 : ℤ) : ℝ)) = (e : ℝ) + 53 := by
      rw [show b + 1 = e + 53 by rw [show b = e + 52 by rfl]; ring]
      push_cast; ring
    rw [hcast, Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
    rw [show (53 : ℝ) = ((53 : ℤ) : ℝ) by norm_num, hpow53, hyabs]
    simpa [mul_comm, mul_left_comm, mul_assoc] using
      mul_lt_mul_of_pos_right hmhir hpowpos
  have hz : y ≠ 0 := by
    rw [hy]
    have hneg : signValue s ≠ 0 := by cases s <;> simp [signValue]
    positivity
  have hk : y = (((if s = .negative then -((m : ℤ)) else (m : ℤ)) : ℤ) : ℝ) *
      (2 : ℝ) ^ (((b - 52 : ℤ) : ℝ)) := by
    rw [hy]
    have hb : (((b - 52 : ℤ) : ℝ)) = (e : ℝ) := by
      rw [show b - 52 = e by rw [show b = e + 52 by rfl]; ring]
    rw [hb]
    cases s <;> simp [signValue]
  have hfix := roundBinary64_exact_of_binade y b hz hlo hhi
    (if s = .negative then -((m : ℤ)) else (m : ℤ)) hk
  simpa [hy] using hfix

/-- Any nonzero finite significand below `2^53` times a power of two (with
    either sign) is fixed by `roundBinary64`.  This covers both normal and
    subnormal binary64 significands. -/
theorem roundBinary64_any_significand (s : Float.Model.UnpackedFloat.Sign)
    (m : ℕ) (e : ℤ) (hm0 : 0 < m) (hm53 : m ≤ 2 ^ 53) :
    roundBinary64 (signValue s * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)) =
      signValue s * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
  by_cases hEq : m = 2 ^ 53
  · subst m
    have hpow : (2 : ℝ) ^ ((e : ℤ) : ℝ) * 2 = (2 : ℝ) ^ (((e + 1 : ℤ) : ℝ)) := by
      have he : ((e + 1 : ℤ) : ℝ) = ((e : ℤ) : ℝ) + 1 := by push_cast; ring
      rw [he, Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
      norm_num
    have hrepr : signValue s * ((2 ^ 53 : ℕ) : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        signValue s * ((2 ^ 52 : ℕ) : ℝ) * (2 : ℝ) ^ (((e + 1 : ℤ) : ℝ)) := by
      calc signValue s * ((2 ^ 53 : ℕ) : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)
          = signValue s * (((2 ^ 52 : ℕ) : ℝ) * 2) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
              norm_num
        _ = signValue s * ((2 ^ 52 : ℕ) : ℝ) *
              ((2 : ℝ) ^ ((e : ℤ) : ℝ) * 2) := by ring
        _ = signValue s * ((2 ^ 52 : ℕ) : ℝ) * (2 : ℝ) ^ (((e + 1 : ℤ) : ℝ)) := by
              rw [hpow]
    rw [hrepr]
    exact roundBinary64_normal_significand s (2 ^ 52) (e + 1)
      (by norm_num) (le_refl _) (by norm_num)
  · have hlt : m < 2 ^ 53 := by omega
    have hmne : m ≠ 0 := Nat.ne_of_gt hm0
    set k : ℕ := m.log2 with hk
    have hk_le : k ≤ 52 := by
      by_contra h
      have h53 : 53 ≤ k := by omega
      have hpow : 2 ^ 53 ≤ 2 ^ k := Nat.pow_le_pow_right (by decide) h53
      have hmle : 2 ^ k ≤ m := Nat.log2_self_le hmne
      omega
    set sh : ℕ := 52 - k with hsh
    set m' : ℕ := m <<< sh with hm'
    have hm'eq : m' = m * 2 ^ sh := Nat.shiftLeft_eq m sh
    have hkadd : k + sh = 52 := by omega
    have hmlo : 2 ^ k ≤ m := Nat.log2_self_le hmne
    have hmhi : m < 2 ^ (k + 1) := Nat.lt_log2_self
    have hmlo' : 2 ^ 52 ≤ m' := by
      rw [hm'eq]
      calc (2 : ℕ) ^ 52 = 2 ^ k * 2 ^ sh := by rw [← Nat.pow_add, hkadd]
        _ ≤ m * 2 ^ sh := Nat.mul_le_mul_right _ hmlo
    have hmhi' : m' < 2 ^ 53 := by
      rw [hm'eq]
      calc m * 2 ^ sh < 2 ^ (k + 1) * 2 ^ sh := Nat.mul_lt_mul_of_pos_right hmhi (Nat.two_pow_pos sh)
        _ = 2 ^ 53 := by
          rw [← Nat.pow_add]
          congr 1
          omega
    let e' : ℤ := e - (sh : ℤ)
    have hm'cast : (m' : ℝ) = (m : ℝ) * (2 : ℝ) ^ (sh : ℕ) := by
      rw [hm'eq]
      push_cast [Real.rpow_natCast]
      ring
    have hpow : (2 : ℝ) ^ ((e' : ℤ) : ℝ) * (2 : ℝ) ^ (sh : ℕ) =
        (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
      have he'cast : ((e' : ℤ) : ℝ) + (sh : ℕ) = ((e : ℤ) : ℝ) := by
        rw [show e' = e - (sh : ℤ) by rfl]
        push_cast
        ring
      rw [← Real.rpow_natCast (2 : ℝ) sh]
      rw [← Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
      rw [he'cast]
    have hy : signValue s * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        signValue s * (m' : ℝ) * (2 : ℝ) ^ ((e' : ℤ) : ℝ) := by
      rw [hm'cast]
      calc signValue s * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)
          = signValue s * (m : ℝ) * ((2 : ℝ) ^ ((e' : ℤ) : ℝ) * (2 : ℝ) ^ (sh : ℕ)) := by
              rw [hpow]
        _ = signValue s * ((m : ℝ) * (2 : ℝ) ^ (sh : ℕ)) * (2 : ℝ) ^ ((e' : ℤ) : ℝ) := by ring
    rw [hy]
    exact roundBinary64_normal_significand s m' e' (by omega) hmlo' hmhi'

/-- Real value of a finite or zero `Float.Model.UnpackedFloat`; `none` for
    infinities and NaN. -/
def unpackedValue : Float.Model.UnpackedFloat → Option ℝ
  | .finite s m e _ => some (signValue s * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ))
  | .zero _ => some 0
  | .infinity _ => none
  | .notANumber => none

/-- A finite mantissa produced by unpacking a binary64 bit pattern always has
    fewer than 53 bits (this includes subnormals). -/
theorem unpack_finite_mantissa_lt (f : Float.Model)
    (s : Float.Model.UnpackedFloat.Sign) (m : ℕ) (e : ℤ) (hm : 0 < m)
    (hu : Float.Model.unpack f = .finite s m e hm) : m < 2 ^ 53 := by
  unfold Float.Model.unpack at hu
  unfold Float.Model.UnpackedFloat.unpack at hu
  dsimp only at hu
  split_ifs at hu with h1 h2 h3
  · cases hu
    have h := BitVec.isLt
      (Float.Model.UnpackedFloat.unpackMantissa
        (spec := Float.Model.Format.binary64) f.toBits.toBitVec)
    omega
  · cases hu
    have h := BitVec.isLt
      (1#1 ++ Float.Model.UnpackedFloat.unpackMantissa
        (spec := Float.Model.Format.binary64) f.toBits.toBitVec)
    simpa using h

/-- Every finite or zero binary64 value obtained from `Float.Model.unpack` is
    fixed by the ideal `roundBinary64` rounding function.  Together with the
    literal-bit check this bridges concrete packed binary64 values to the
    ideal rounded-real model (both normal and subnormal encodings). -/
theorem roundBinary64_unpackedValue (f : Float.Model) :
    ∀ y, unpackedValue (Float.Model.unpack f) = some y → roundBinary64 y = y := by
  intro y hy
  generalize h : Float.Model.unpack f = u at hy
  cases u with
  | finite s m e hm =>
      simp [unpackedValue] at hy
      subst hy
      simpa using roundBinary64_any_significand s m e hm
        (le_of_lt (unpack_finite_mantissa_lt f s m e hm h))
  | zero s =>
      simp [unpackedValue] at hy
      subst hy
      exact roundBinary64_zero
  | infinity s => simp [unpackedValue] at hy
  | notANumber => simp [unpackedValue] at hy


/-- One ideal rounding step is idempotent: the rounded value is already on the
    binary64 grid and is fixed by a second `roundBinary64`. -/
theorem roundBinary64_idem (z : ℝ) : roundBinary64 (roundBinary64 z) = roundBinary64 z := by
  by_cases hz : z = 0
  · subst z
    simp [roundBinary64]
  · unfold roundBinary64
    rw [ite_eq_right hz]
    dsimp only
    let e : ℤ := binExp z
    let scale : ℝ := (2 : ℝ) ^ (((e - 52 : ℤ) : ℝ))
    let k : ℤ := round (z / scale)
    change roundBinary64 (((k : ℤ) : ℝ) * scale) = ((k : ℤ) : ℝ) * scale
    have hscale_eq : scale = (2 : ℝ) ^ (((e - 52 : ℤ) : ℝ)) := rfl
    have hscale_pos : 0 < scale := by
      rw [hscale_eq]
      exact Real.rpow_pos_of_pos (by norm_num : (0 : ℝ) < 2) _
    let x : ℝ := z / scale
    have hk : k = round x := rfl
    have hround : |(k : ℝ) - x| ≤ 1 / 2 := by
      have h := abs_sub_round x
      rw [← hk] at h
      simpa [abs_sub_comm] using h
    have hx_abs : |x| = |z| / scale := by
      simp [x, abs_div, abs_of_pos hscale_pos]
    have hpow52 : (2 : ℝ) ^ (52 : ℕ) * scale = (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
      rw [hscale_eq]
      have hsum : ((e : ℤ) : ℝ) = ((52 : ℤ) : ℝ) + (((e - 52 : ℤ) : ℝ)) := by
        push_cast; ring
      rw [hsum, Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
      rw [show (2 : ℝ) ^ (52 : ℕ) = (2 : ℝ) ^ (((52 : ℤ) : ℝ)) by
        norm_num [Real.rpow_intCast]]
    have hpow53 : (2 : ℝ) ^ (53 : ℕ) * scale = (2 : ℝ) ^ (((e + 1 : ℤ) : ℝ)) := by
      rw [hscale_eq]
      have hsum : (((e + 1 : ℤ) : ℝ)) = ((53 : ℤ) : ℝ) + (((e - 52 : ℤ) : ℝ)) := by
        push_cast; ring
      rw [hsum, Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
      rw [show (2 : ℝ) ^ (53 : ℕ) = (2 : ℝ) ^ (((53 : ℤ) : ℝ)) by
        norm_num [Real.rpow_intCast]]
    have hx_lo : (2 : ℝ) ^ (52 : ℕ) ≤ |x| := by
      rw [hx_abs, le_div_iff₀ hscale_pos]
      rw [hpow52]
      exact binExp_lower z hz
    have hx_hi : |x| < (2 : ℝ) ^ (53 : ℕ) := by
      rw [hx_abs, div_lt_iff₀ hscale_pos]
      rw [hpow53]
      exact binExp_upper z hz
    have hk_abs_lt : |(k : ℝ)| < (2 : ℝ) ^ (53 : ℕ) + 1 / 2 := by
      have htri : |(k : ℝ)| ≤ |(k : ℝ) - x| + |x| := by
        have h := abs_add_le ((k : ℝ) - x) x
        have hsum : ((k : ℝ) - x) + x = (k : ℝ) := by ring
        rwa [hsum] at h
      linarith [hround, htri, hx_hi]
    have hk_nat_bound_real : ((k.natAbs : ℕ) : ℝ) < ((2 ^ 53 + 1 : ℕ) : ℝ) := by
      have hcast : ((k.natAbs : ℕ) : ℝ) = |(k : ℝ)| := by simp
      rw [hcast]
      have hrhs : ((2 ^ 53 + 1 : ℕ) : ℝ) = (2 : ℝ) ^ (53 : ℕ) + 1 := by
        push_cast
        norm_num
      rw [hrhs]
      linarith
    have hk_nat_bound : k.natAbs < 2 ^ 53 + 1 := by
      exact_mod_cast hk_nat_bound_real
    have hk_nat_le : k.natAbs ≤ 2 ^ 53 := by omega
    by_cases hk0 : k = 0
    · have hk0r : ((k : ℤ) : ℝ) * scale = 0 := by
        rw [hk0]
        norm_num
      rw [hk0r]
      exact roundBinary64_zero
    · let m : ℕ := k.natAbs
      have hm0 : 0 < m := Int.natAbs_pos.mpr hk0
      have hm_le : m ≤ 2 ^ 53 := hk_nat_le
      rcases lt_or_gt_of_ne hk0 with hkneg | hkpos
      · have hkcast : ((k : ℤ) : ℝ) = -((m : ℕ) : ℝ) := by
          have h1 : ((k.natAbs : ℕ) : ℝ) = |(k : ℝ)| := by simp
          have h2 : (k : ℝ) = -((k.natAbs : ℕ) : ℝ) := by
            rw [h1]
            have := abs_of_neg (by exact_mod_cast hkneg : (k : ℝ) < 0)
            linarith
          simpa [m] using h2
        have harg : ((k : ℤ) : ℝ) * scale =
            signValue .negative * (m : ℝ) * (2 : ℝ) ^ (((e - 52 : ℤ) : ℝ)) := by
          rw [hscale_eq, hkcast]
          simp [signValue]
        rw [harg]
        exact roundBinary64_any_significand .negative m (e - 52) hm0 hm_le
      · have hkcast : ((k : ℤ) : ℝ) = ((m : ℕ) : ℝ) := by
          have h1 : ((k.natAbs : ℕ) : ℝ) = |(k : ℝ)| := by simp
          have h2 : (k : ℝ) = ((k.natAbs : ℕ) : ℝ) := by
            rw [h1]
            exact (abs_of_pos (by exact_mod_cast hkpos : (k : ℝ) > 0)).symm
          simpa [m] using h2
        have harg : ((k : ℤ) : ℝ) * scale =
            signValue .positive * (m : ℝ) * (2 : ℝ) ^ (((e - 52 : ℤ) : ℝ)) := by
          rw [hscale_eq, hkcast]
          simp [signValue]
        rw [harg]
        exact roundBinary64_any_significand .positive m (e - 52) hm0 hm_le

end Exr.SpectralRound
