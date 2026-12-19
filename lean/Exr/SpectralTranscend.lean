/-
  TinyEXR - real error bounds for the spectral Fourier transcendental core.

  Models the exact Horner polynomials used by `exr_math_i_sin_small`,
  `exr_math_i_cos_small` and `exr_math_i_exp_poly` (deps/math/
  exr_math_impl.h), proves their finite Taylor-sum forms, and applies
  Mathlib's complex/real exponential remainder bounds to obtain explicit
  absolute truncation error bounds on the reduced-angle domains.

  Also proves the Cody-Waite two-term π/2 constant error, its reduced-argument
  range-reduction error, exact quadrant selection identities, a combined
  range-reduction + Taylor-truncation error bound, and an abstract
  round-to-nearest binary64 model bounding the rounding error of Horner
  polynomials with rounded inputs/coefficients, of the four Cody-Waite
  arithmetic operations, and of the complete `sin_small`/`cos_small` operation
  chains (including `r*r`, squaring, final multiplications and addition).  The
  end-to-end theorem `codyWaite_sincosSmall_binary64_error` combines rounded
  range reduction, polynomial sensitivity, full operation-chain rounding,
  Taylor truncation and quadrant selection.  The executable `Float`
  Horner/sincos models are bit-checked against the C functions by
  `make spectral-transcend-diff`. Concrete IEEE-754 `Float.Model` semantics
  (discharging `RoundNearest (2^-53)` for compiled hardware operations and
  literal conversions on the target domain) remain a numeric boundary.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Mathlib.Analysis.Complex.Exponential
import Mathlib.Analysis.SpecialFunctions.Trigonometric.Series
import Mathlib.Analysis.SpecialFunctions.Trigonometric.Basic
import Mathlib.Analysis.SpecialFunctions.Trigonometric.Bounds
import Mathlib.Analysis.Real.Pi.Bounds

noncomputable section

namespace Exr.SpectralTranscend

open Complex Finset

/-! ## Exact real Horner polynomials matching `exr_math_impl.h` -/

def sinSmallR (r : ℝ) : ℝ :=
  let r2 := r * r
  let p := -1 / 1307674368000
  let p := 1 / 6227020800 + r2 * p
  let p := -1 / 39916800 + r2 * p
  let p := 1 / 362880 + r2 * p
  let p := -1 / 5040 + r2 * p
  let p := 1 / 120 + r2 * p
  let p := -1 / 6 + r2 * p
  r + r * r2 * p

def cosSmallR (r : ℝ) : ℝ :=
  let r2 := r * r
  let p := -1 / 87178291200
  let p := 1 / 479001600 + r2 * p
  let p := -1 / 3628800 + r2 * p
  let p := 1 / 40320 + r2 * p
  let p := -1 / 720 + r2 * p
  let p := 1 / 24 + r2 * p
  let p := -1 / 2 + r2 * p
  1 + r2 * p

def expPolyR (r : ℝ) : ℝ :=
  let p := 1 / 20922789888000
  let p := 1 / 1307674368000 + r * p
  let p := 1 / 87178291200 + r * p
  let p := 1 / 6227020800 + r * p
  let p := 1 / 479001600 + r * p
  let p := 1 / 39916800 + r * p
  let p := 1 / 3628800 + r * p
  let p := 1 / 362880 + r * p
  let p := 1 / 40320 + r * p
  let p := 1 / 5040 + r * p
  let p := 1 / 720 + r * p
  let p := 1 / 120 + r * p
  let p := 1 / 24 + r * p
  let p := 1 / 6 + r * p
  let p := 1 / 2 + r * p
  let p := 1 + r * p
  1 + r * p

/-! ## Finite Taylor-sum identities -/

private def sinSumR (r : ℝ) : ℝ :=
  ∑ k ∈ range 8, (-1 : ℝ)^k * r^(2*k+1) / ((2*k+1).factorial)

private def cosSumR (r : ℝ) : ℝ :=
  ∑ k ∈ range 8, (-1 : ℝ)^k * r^(2*k) / ((2*k).factorial)

private def expSumR (r : ℝ) : ℝ :=
  ∑ m ∈ range 17, r^m / (m.factorial : ℝ)

private theorem sinSmallR_eq_sum (r : ℝ) : sinSmallR r = sinSumR r := by
  unfold sinSmallR sinSumR
  dsimp only
  simp only [Finset.sum_range_succ, Finset.sum_range_zero, Nat.factorial]
  norm_num
  ring

private theorem cosSmallR_eq_sum (r : ℝ) : cosSmallR r = cosSumR r := by
  unfold cosSmallR cosSumR
  dsimp only
  simp only [Finset.sum_range_succ, Finset.sum_range_zero, Nat.factorial]
  norm_num
  ring

private theorem expPolyR_eq_sum (r : ℝ) : expPolyR r = expSumR r := by
  unfold expPolyR expSumR
  dsimp only
  simp only [Finset.sum_range_succ, Finset.sum_range_zero, Nat.factorial]
  norm_num
  ring

private theorem ofReal_pow_im (r : ℝ) (n : Nat) : (((r : ℂ) ^ n).im) = 0 := by
  rw [show (r : ℂ) ^ n = Complex.ofReal (r ^ n) from (Complex.ofReal_pow r n).symm]
  exact Complex.ofReal_im (r ^ n)

private theorem ofReal_pow_re (r : ℝ) (n : Nat) : (((r : ℂ) ^ n).re) = r ^ n := by
  rw [show (r : ℂ) ^ n = Complex.ofReal (r ^ n) from (Complex.ofReal_pow r n).symm]
  exact Complex.ofReal_re (r ^ n)

private theorem sum17_im (r : ℝ) :
    (∑ m ∈ range 17, ((r : ℂ) * Complex.I)^m / (m.factorial : ℂ)).im = sinSumR r := by
  unfold sinSumR
  simp only [Finset.sum_range_succ, Finset.sum_range_zero, Nat.factorial, mul_pow]
  norm_num [Complex.I_sq]
  simp only [ofReal_pow_im, ofReal_pow_re]
  ring_nf

private theorem sum16_re (r : ℝ) :
    (∑ m ∈ range 16, ((r : ℂ) * Complex.I)^m / (m.factorial : ℂ)).re = cosSumR r := by
  unfold cosSumR
  simp only [Finset.sum_range_succ, Finset.sum_range_zero, Nat.factorial, mul_pow]
  norm_num [Complex.I_sq]
  simp only [ofReal_pow_im, ofReal_pow_re]
  ring_nf

/-! ## Explicit Taylor remainder bounds -/

theorem sinSmallR_abs_error (r : ℝ) (hr : |r| ≤ Real.pi / 4) :
    |Real.sin r - sinSmallR r| ≤
      |r| ^ 17 * ((18 : ℝ) / ((Nat.factorial 17 : ℝ) * 17)) := by
  rw [sinSmallR_eq_sum]
  let x : ℂ := (r : ℂ) * Complex.I
  have hxnorm : ‖x‖ = |r| := by
    unfold x
    rw [Complex.norm_mul, Complex.norm_real, Complex.norm_I, mul_one, Real.norm_eq_abs]
  have hpi4 : Real.pi / 4 ≤ 1 := by
    have hp := Real.pi_le_four
    have hpos := Real.pi_pos
    linarith
  have hx1 : ‖x‖ ≤ 1 := by rw [hxnorm]; exact hr.trans hpi4
  have hb := Complex.exp_bound (x := x) hx1 (n := 17) (by decide)
  have hb' : ‖Complex.exp x - ∑ m ∈ range 17, x ^ m / (m.factorial : ℂ)‖ ≤
      |r| ^ 17 * ((18 : ℝ) / ((Nat.factorial 17 : ℝ) * 17)) := by
    rw [hxnorm] at hb
    have htail : |r| ^ 17 * (((Nat.succ 17 : Nat) : ℝ) *
        ((((Nat.factorial 17 : Nat) : ℝ) * ((17 : Nat) : ℝ))⁻¹)) =
        |r| ^ 17 * ((18 : ℝ) / (((Nat.factorial 17 : Nat) : ℝ) * ((17 : Nat) : ℝ))) := by
      norm_num [Nat.factorial]
    rw [htail] at hb
    exact hb
  have him : |Real.sin r - sinSumR r| ≤
      ‖Complex.exp x - ∑ m ∈ range 17, x ^ m / (m.factorial : ℂ)‖ := by
    have h1 : (Complex.exp x - ∑ m ∈ range 17, x ^ m / (m.factorial : ℂ)).im =
        Real.sin r - sinSumR r := by
      unfold x
      rw [Complex.sub_im, Complex.exp_ofReal_mul_I_im]
      simp only [sum17_im]
    rw [← h1]
    exact Complex.abs_im_le_norm _
  exact him.trans hb'

theorem cosSmallR_abs_error (r : ℝ) (hr : |r| ≤ Real.pi / 4) :
    |Real.cos r - cosSmallR r| ≤
      |r| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) := by
  rw [cosSmallR_eq_sum]
  let x : ℂ := (r : ℂ) * Complex.I
  have hxnorm : ‖x‖ = |r| := by
    unfold x
    rw [Complex.norm_mul, Complex.norm_real, Complex.norm_I, mul_one, Real.norm_eq_abs]
  have hpi4 : Real.pi / 4 ≤ 1 := by
    have hp := Real.pi_le_four
    have hpos := Real.pi_pos
    linarith
  have hx1 : ‖x‖ ≤ 1 := by rw [hxnorm]; exact hr.trans hpi4
  have hb := Complex.exp_bound (x := x) hx1 (n := 16) (by decide)
  have hb' : ‖Complex.exp x - ∑ m ∈ range 16, x ^ m / (m.factorial : ℂ)‖ ≤
      |r| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) := by
    rw [hxnorm] at hb
    have htail : |r| ^ 16 * (((Nat.succ 16 : Nat) : ℝ) *
        ((((Nat.factorial 16 : Nat) : ℝ) * ((16 : Nat) : ℝ))⁻¹)) =
        |r| ^ 16 * ((17 : ℝ) / (((Nat.factorial 16 : Nat) : ℝ) * ((16 : Nat) : ℝ))) := by
      norm_num [Nat.factorial]
    rw [htail] at hb
    exact hb
  have hre : |Real.cos r - cosSumR r| ≤
      ‖Complex.exp x - ∑ m ∈ range 16, x ^ m / (m.factorial : ℂ)‖ := by
    have h1 : (Complex.exp x - ∑ m ∈ range 16, x ^ m / (m.factorial : ℂ)).re =
        Real.cos r - cosSumR r := by
      unfold x
      rw [Complex.sub_re, Complex.exp_ofReal_mul_I_re]
      simp only [sum16_re]
    rw [← h1]
    exact Complex.abs_re_le_norm _
  exact hre.trans hb'

theorem expPolyR_abs_error (r : ℝ) (hr : |r| ≤ 1) :
    |Real.exp r - expPolyR r| ≤
      |r| ^ 17 * ((18 : ℝ) / ((Nat.factorial 17 : ℝ) * 17)) := by
  rw [expPolyR_eq_sum]
  have hb := Real.exp_bound (x := r) hr (n := 17) (by decide)
  have htail : |r| ^ 17 * (((Nat.succ 17 : Nat) : ℝ) /
        (((Nat.factorial 17 : Nat) : ℝ) * ((17 : Nat) : ℝ))) =
      |r| ^ 17 * ((18 : ℝ) / (((Nat.factorial 17 : Nat) : ℝ) * ((17 : Nat) : ℝ))) := by
    norm_num
  rw [htail] at hb
  exact hb

/-! ## Cody-Waite range-reduction error -/

/-- High part of the C Cody-Waite π/2 constant (`EXR_MATH_I_PIO2_HI`). -/
def pio2Hi : ℝ := 1.570796326794896558

/-- Low part of the C Cody-Waite π/2 constant (`EXR_MATH_I_PIO2_LO`). -/
def pio2Lo : ℝ := 6.123233995736766036e-17

def pio2Approx : ℝ := pio2Hi + pio2Lo

/-- The two-term C π/2 approximation is within `3e-21` of exact π/2. -/
theorem pio2Approx_error : |pio2Approx - Real.pi / 2| ≤ (3 : ℝ) / 10^21 := by
  have h1 := Real.pi_gt_d20
  have h2 := Real.pi_lt_d20
  unfold pio2Approx pio2Hi pio2Lo at *
  rw [abs_le]
  constructor <;>
    (norm_num at h1 h2 ⊢; linarith)

/-- C's Cody-Waite reduced argument `x - q*PIO2_HI - q*PIO2_LO`. -/
def codyWaiteReduce (x : ℝ) (q : ℤ) : ℝ :=
  x - (q : ℝ) * pio2Hi - (q : ℝ) * pio2Lo

/-- Range-reduction error is bounded by `|q| * 3e-21`. -/
theorem codyWaiteReduce_error (x : ℝ) (q : ℤ) :
    |codyWaiteReduce x q - (x - (q : ℝ) * (Real.pi / 2))| ≤
      |(q : ℝ)| * ((3 : ℝ) / 10^21) := by
  have hconst : pio2Hi + pio2Lo - Real.pi / 2 = pio2Approx - Real.pi / 2 := rfl
  have herr : |pio2Hi + pio2Lo - Real.pi / 2| ≤ (3 : ℝ) / 10^21 := by
    simpa [pio2Approx] using pio2Approx_error
  have hdiff : codyWaiteReduce x q - (x - (q : ℝ) * (Real.pi / 2)) =
      -((q : ℝ) * (pio2Hi + pio2Lo - Real.pi / 2)) := by
    unfold codyWaiteReduce
    ring
  rw [hdiff, abs_neg, abs_mul]
  exact mul_le_mul_of_nonneg_left herr (abs_nonneg _)

/-- If the reduced argument has error `δ`, the sin truncation error grows by
    at most `δ` by the 1-Lipschitz bound on `sin`. -/
theorem sinSmallLipschitz_error (y r δ : ℝ) (hr : |r| ≤ Real.pi / 4)
    (hred : |r - y| ≤ δ) :
    |Real.sin y - sinSmallR r| ≤
      |r| ^ 17 * ((18 : ℝ) / ((Nat.factorial 17 : ℝ) * 17)) + δ := by
  have hlip : |Real.sin y - Real.sin r| ≤ |y - r| := Real.abs_sin_sub_sin_le y r
  have htrunc := sinSmallR_abs_error r hr
  calc
    |Real.sin y - sinSmallR r| =
        |(Real.sin y - Real.sin r) + (Real.sin r - sinSmallR r)| := by ring_nf
    _ ≤ |Real.sin y - Real.sin r| + |Real.sin r - sinSmallR r| := abs_add_le _ _
    _ ≤ |r - y| + |r| ^ 17 * ((18 : ℝ) / ((Nat.factorial 17 : ℝ) * 17)) := by
        exact add_le_add (by simpa [abs_sub_comm] using hlip) htrunc
    _ ≤ |r| ^ 17 * ((18 : ℝ) / ((Nat.factorial 17 : ℝ) * 17)) + δ := by
        rw [add_comm]
        exact add_le_add (le_refl _) hred

/-- The corresponding cosine bound. -/
theorem cosSmallLipschitz_error (y r δ : ℝ) (hr : |r| ≤ Real.pi / 4)
    (hred : |r - y| ≤ δ) :
    |Real.cos y - cosSmallR r| ≤
      |r| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) + δ := by
  have hlip : |Real.cos y - Real.cos r| ≤ |y - r| := Real.abs_cos_sub_cos_le y r
  have htrunc := cosSmallR_abs_error r hr
  calc
    |Real.cos y - cosSmallR r| =
        |(Real.cos y - Real.cos r) + (Real.cos r - cosSmallR r)| := by ring_nf
    _ ≤ |Real.cos y - Real.cos r| + |Real.cos r - cosSmallR r| := abs_add_le _ _
    _ ≤ |r - y| + |r| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) := by
        exact add_le_add (by simpa [abs_sub_comm] using hlip) htrunc
    _ ≤ |r| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) + δ := by
        rw [add_comm]
        exact add_le_add (le_refl _) hred

/-! ## Quadrant selection and combined range-reduction/truncation bound -/

/-- Quadrant selection for exact real sin/cos, matching the C `switch (q & 3)`. -/
def quadrantSinCosR (q : ℤ) (s c : ℝ) : ℝ × ℝ :=
  match q % 4 with
  | 0 => (s, c)
  | 1 => (c, -s)
  | 2 => (-s, -c)
  | _ => (-c, s)

private theorem int_emod_four_cases (q : ℤ) :
    q % 4 = 0 ∨ q % 4 = 1 ∨ q % 4 = 2 ∨ q % 4 = 3 := by
  have hlt : q % 4 < 4 := Int.emod_lt_of_pos q (by norm_num)
  have hnn : 0 ≤ q % 4 := Int.emod_nonneg q (by norm_num)
  omega

/-- Exact trig quadrant identities: for `z = y - q*pi/2`, the C quadrant
    selection on `sin z`, `cos z` reconstructs `sin y`, `cos y`. -/
theorem sin_quadrant_eq (z : ℝ) (q : ℤ) :
    Real.sin (z + (q : ℝ) * (Real.pi / 2)) =
      match q % 4 with
      | 0 => Real.sin z
      | 1 => Real.cos z
      | 2 => -Real.sin z
      | _ => -Real.cos z := by
  have hr_lt : q % 4 < 4 := Int.emod_lt_of_pos q (by norm_num)
  have hr_nn : 0 ≤ q % 4 := Int.emod_nonneg q (by norm_num)
  have hq : q = 4 * (q / 4) + q % 4 := (Int.mul_ediv_add_emod q 4).symm
  have hqR : (q : ℝ) = 4 * ((q / 4 : ℤ) : ℝ) + ((q % 4 : ℤ) : ℝ) := by
    have h := congrArg (fun n : ℤ => (n : ℝ)) hq
    push_cast at h
    exact h
  have hangle : z + (q : ℝ) * (Real.pi / 2) =
      (z + ((q % 4 : ℤ) : ℝ) * (Real.pi / 2)) +
        ((q / 4 : ℤ) : ℝ) * (2 * Real.pi) := by
    rw [hqR]
    ring
  rw [hangle, Real.sin_add_int_mul_two_pi]
  rcases int_emod_four_cases q with h | h | h | h
  · rw [h]; norm_num
  · rw [h]; push_cast
    simp [Real.sin_add_pi_div_two]
  · rw [h]; push_cast
    have h1 : z + (2 : ℝ) * (Real.pi / 2) =
        (z + Real.pi / 2) + Real.pi / 2 := by ring
    rw [h1, Real.sin_add_pi_div_two, Real.cos_add_pi_div_two]
  · rw [h]; push_cast
    have h1 : z + (3 : ℝ) * (Real.pi / 2) =
        ((z + Real.pi / 2) + Real.pi / 2) + Real.pi / 2 := by ring
    rw [h1, Real.sin_add_pi_div_two, Real.cos_add_pi_div_two,
      Real.sin_add_pi_div_two]

theorem cos_quadrant_eq (z : ℝ) (q : ℤ) :
    Real.cos (z + (q : ℝ) * (Real.pi / 2)) =
      match q % 4 with
      | 0 => Real.cos z
      | 1 => -Real.sin z
      | 2 => -Real.cos z
      | _ => Real.sin z := by
  have hr_lt : q % 4 < 4 := Int.emod_lt_of_pos q (by norm_num)
  have hr_nn : 0 ≤ q % 4 := Int.emod_nonneg q (by norm_num)
  have hq : q = 4 * (q / 4) + q % 4 := (Int.mul_ediv_add_emod q 4).symm
  have hqR : (q : ℝ) = 4 * ((q / 4 : ℤ) : ℝ) + ((q % 4 : ℤ) : ℝ) := by
    have h := congrArg (fun n : ℤ => (n : ℝ)) hq
    push_cast at h
    exact h
  have hangle : z + (q : ℝ) * (Real.pi / 2) =
      (z + ((q % 4 : ℤ) : ℝ) * (Real.pi / 2)) +
        ((q / 4 : ℤ) : ℝ) * (2 * Real.pi) := by
    rw [hqR]
    ring
  rw [hangle, Real.cos_add_int_mul_two_pi]
  rcases int_emod_four_cases q with h | h | h | h
  · rw [h]; norm_num
  · rw [h]; push_cast
    simp [Real.cos_add_pi_div_two]
  · rw [h]; push_cast
    have h1 : z + (2 : ℝ) * (Real.pi / 2) =
        (z + Real.pi / 2) + Real.pi / 2 := by ring
    rw [h1, Real.cos_add_pi_div_two, Real.sin_add_pi_div_two]
  · rw [h]; push_cast
    have h1 : z + (3 : ℝ) * (Real.pi / 2) =
        ((z + Real.pi / 2) + Real.pi / 2) + Real.pi / 2 := by ring
    rw [h1, Real.cos_add_pi_div_two, Real.sin_add_pi_div_two,
      Real.cos_add_pi_div_two]
    ring

/-- If both components of a quadrant-transformed pair are within `B` of the
    untransformed pair, the transformed components are within `B`. -/
theorem quadrant_abs_error_le (q : ℤ) (snZ csZ snR csR B : ℝ)
    (hs : |snZ - snR| ≤ B) (hc : |csZ - csR| ≤ B) :
    |(quadrantSinCosR q snZ csZ).1 - (quadrantSinCosR q snR csR).1| ≤ B ∧
    |(quadrantSinCosR q snZ csZ).2 - (quadrantSinCosR q snR csR).2| ≤ B := by
  rcases int_emod_four_cases q with h | h | h | h
  · simp [quadrantSinCosR, h]
    exact ⟨hs, hc⟩
  · simp [quadrantSinCosR, h]
    constructor
    · exact hc
    · rw [show -snZ + snR = -(snZ - snR) by ring, abs_neg]
      exact hs
  · simp [quadrantSinCosR, h]
    constructor
    · rw [show -snZ + snR = -(snZ - snR) by ring, abs_neg]
      exact hs
    · rw [show -csZ + csR = -(csZ - csR) by ring, abs_neg]
      exact hc
  · simp [quadrantSinCosR, h]
    constructor
    · rw [show -csZ + csR = -(csZ - csR) by ring, abs_neg]
      exact hc
    · exact hs

/-- Combined error bound for the Fourier spectral transcendental path:
    Cody-Waite range reduction of `y` by `q*pi/2`, Taylor truncation of
    `sin_small`/`cos_small` on the reduced argument `r`, and the C quadrant
    selection, all compared with exact `sin y`/`cos y`.  The two terms are
    respectively the degree-15/14 Taylor remainder (bounded uniformly by the
    cosine remainder coefficient) and the two-term Cody-Waite constant error. -/
theorem codyWaite_sincosSmall_error (y : ℝ) (q : ℤ)
    (hr : |codyWaiteReduce y q| ≤ Real.pi / 4) :
    let r := codyWaiteReduce y q
    |Real.sin y - (quadrantSinCosR q (sinSmallR r) (cosSmallR r)).1| ≤
        |r| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) +
          |(q : ℝ)| * ((3 : ℝ) / 10^21) ∧
    |Real.cos y - (quadrantSinCosR q (sinSmallR r) (cosSmallR r)).2| ≤
        |r| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) +
          |(q : ℝ)| * ((3 : ℝ) / 10^21) := by
  intro r
  let z : ℝ := y - (q : ℝ) * (Real.pi / 2)
  let rangeErr : ℝ := |(q : ℝ)| * ((3 : ℝ) / 10^21)
  have hredz : |r - z| ≤ rangeErr := by
    have h := codyWaiteReduce_error y q
    simpa [r, z, rangeErr] using h
  have habs1 : |r| ≤ 1 := by
    have hp := Real.pi_le_four
    have hpos := Real.pi_pos
    have hpi4 : Real.pi / 4 ≤ 1 := by linarith
    exact hr.trans hpi4
  have hpow : |r| ^ 17 ≤ |r| ^ 16 :=
    pow_le_pow_of_le_one (abs_nonneg r) habs1 (by norm_num)
  have hsinConstLe : (18 : ℝ) / ((Nat.factorial 17 : ℝ) * 17) ≤
      (17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16) := by norm_num [Nat.factorial]
  have hsin_le_cos : |r| ^ 17 * ((18 : ℝ) /
        ((Nat.factorial 17 : ℝ) * 17)) ≤
      |r| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) := by
    have hc0 : 0 ≤ (18 : ℝ) / ((Nat.factorial 17 : ℝ) * 17) := by norm_num
    have hp16 : 0 ≤ |r| ^ 16 := pow_nonneg (abs_nonneg r) _
    have h1 := mul_le_mul_of_nonneg_right hpow hc0
    have h2 := mul_le_mul_of_nonneg_left hsinConstLe hp16
    linarith
  have hsin : |Real.sin z - sinSmallR r| ≤
      |r| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) + rangeErr := by
    have h := sinSmallLipschitz_error z r rangeErr hr hredz
    have htrunc := hsin_le_cos
    linarith
  have hcos : |Real.cos z - cosSmallR r| ≤
      |r| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) + rangeErr := by
    exact cosSmallLipschitz_error z r rangeErr hr hredz
  let B : ℝ := |r| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) + rangeErr
  have hquad := quadrant_abs_error_le q (Real.sin z) (Real.cos z)
    (sinSmallR r) (cosSmallR r) B hsin hcos
  have hzy : z + (q : ℝ) * (Real.pi / 2) = y := by
    simp [z]
  have hsinY : Real.sin y = (quadrantSinCosR q (Real.sin z) (Real.cos z)).1 := by
    have h := sin_quadrant_eq z q
    rw [hzy] at h
    rw [h]
    rcases int_emod_four_cases q with hm | hm | hm | hm <;>
      simp [quadrantSinCosR, hm]
  have hcosY : Real.cos y = (quadrantSinCosR q (Real.sin z) (Real.cos z)).2 := by
    have h := cos_quadrant_eq z q
    rw [hzy] at h
    rw [h]
    rcases int_emod_four_cases q with hm | hm | hm | hm <;>
      simp [quadrantSinCosR, hm]
  constructor
  · rw [hsinY]
    exact hquad.1
  · rw [hcosY]
    exact hquad.2

/-! ## Abstract IEEE-754 round-to-nearest binary64 error model -/

/-- One rounded real operation: if every operation satisfies
    `|fl z - z| ≤ u |z|` (unit roundoff `u = 2^-53` for normal binary64), the
    following general Horner bound applies. Underflow/overflow are outside this
    model and handled by the callers' range conditions. -/
def RoundNearest (u : ℝ) (fl : ℝ → ℝ) : Prop :=
  ∀ z : ℝ, |fl z - z| ≤ u * |z|

def hornerR (x : ℝ) (cs : List ℝ) : ℝ :=
  cs.foldr (fun c acc => c + x * acc) 0

def hornerFl (fl : ℝ → ℝ) (x : ℝ) (cs : List ℝ) : ℝ :=
  cs.foldr (fun c acc => fl (c + fl (x * acc))) 0

def absHorner (x : ℝ) (cs : List ℝ) : ℝ :=
  hornerR |x| (cs.map abs)

def hornerBudget (u : ℝ) : Nat → ℝ
  | 0 => 0
  | n + 1 => (hornerBudget u n) * (1 + u)^2 + u * (2 + u)

private theorem abs_hornerR_le_absHorner (x : ℝ) (cs : List ℝ) :
    |hornerR x cs| ≤ absHorner x cs := by
  induction cs with
  | nil => simp [hornerR, absHorner]
  | cons c cs ih =>
      simp only [hornerR, absHorner, List.map_cons]
      calc
        |c + x * hornerR x cs| ≤ |c| + |x * hornerR x cs| := abs_add_le _ _
        _ = |c| + |x| * |hornerR x cs| := by rw [abs_mul]
        _ ≤ |c| + |x| * absHorner x cs := by
            exact add_le_add (le_refl _) (mul_le_mul_of_nonneg_left ih (abs_nonneg x))

private theorem hornerBudget_nonneg (u : ℝ) (hu : 0 ≤ u) :
    ∀ n, 0 ≤ hornerBudget u n := by
  intro n
  induction n with
  | zero => simp [hornerBudget]
  | succ n ih =>
      unfold hornerBudget
      have h2 : 0 ≤ 1 + u := by linarith
      have hsq : 0 ≤ (1 + u)^2 := sq_nonneg _
      have hterm : 0 ≤ u * (2 + u) := by positivity
      nlinarith

private theorem le_hornerBudget_succ (u : ℝ) (hu : 0 ≤ u) (n : Nat) :
    u ≤ hornerBudget u (n + 1) := by
  unfold hornerBudget
  have hB : 0 ≤ hornerBudget u n * (1 + u)^2 := by
    exact mul_nonneg (hornerBudget_nonneg u hu n) (sq_nonneg _)
  have : u ≤ u * (2 + u) := by nlinarith
  linarith

private theorem hornerR_nonneg {x : ℝ} (hx : 0 ≤ x) :
    ∀ cs : List ℝ, (∀ c ∈ cs, 0 ≤ c) → 0 ≤ hornerR x cs
  | [], _ => by simp [hornerR]
  | c :: cs, h => by
      simp only [hornerR, List.foldr_cons]
      have hc : 0 ≤ c := h c (by simp)
      have hcs : ∀ d ∈ cs, 0 ≤ d := fun d hd => h d (by simp [hd])
      have ih := hornerR_nonneg hx cs hcs
      exact add_nonneg hc (mul_nonneg hx ih)

private theorem absHorner_nonneg (x : ℝ) (cs : List ℝ) : 0 ≤ absHorner x cs := by
  unfold absHorner
  apply hornerR_nonneg (abs_nonneg x)
  intro c hc
  obtain ⟨d, hd, rfl⟩ := List.mem_map.mp hc
  exact abs_nonneg d

/-- Generic binary64 rounding-error bound for a Horner evaluation.
    With `n` coefficients and unit roundoff `u`, the computed value differs
    from the exact Horner value by at most
    `hornerBudget u n * absHorner`. -/
theorem hornerFl_error_le (fl : ℝ → ℝ) (u x : ℝ) (cs : List ℝ)
    (hu : 0 ≤ u) (hfl : RoundNearest u fl) :
    |hornerFl fl x cs - hornerR x cs| ≤
      hornerBudget u cs.length * absHorner x cs := by
  induction cs with
  | nil => simp [hornerFl, hornerR, absHorner, hornerBudget]
  | cons c cs ih =>
      simp only [hornerFl, hornerR, List.foldr_cons, List.length_cons,
        absHorner, List.map_cons]
      let P := fl (x * hornerFl fl x cs)
      let R := hornerR x cs
      let A := absHorner x cs
      let B := hornerBudget u cs.length
      have hA : 0 ≤ A := absHorner_nonneg x cs
      have hx : 0 ≤ |x| := abs_nonneg x
      have hB : 0 ≤ B := hornerBudget_nonneg u hu cs.length
      have hR : |R| ≤ A := abs_hornerR_le_absHorner x cs
      have ih' : |hornerFl fl x cs - R| ≤ B * A := by
        simpa [R, A, B] using ih
      have hF : |hornerFl fl x cs| ≤ (1 + B) * A := by
        calc
          |hornerFl fl x cs|
              = |(hornerFl fl x cs - R) + R| := by ring_nf
          _ ≤ |hornerFl fl x cs - R| + |R| := abs_add_le _ _
          _ ≤ B * A + A := add_le_add ih' hR
          _ = (1 + B) * A := by ring
      have hflP : |P - x * hornerFl fl x cs| ≤
          u * |x * hornerFl fl x cs| := by
        simpa [P] using hfl (x * hornerFl fl x cs)
      have hP : |P - x * R| ≤ |x| * A * (B + u * (1 + B)) := by
        calc
          |P - x * R|
              = |(P - x * hornerFl fl x cs) +
                  x * (hornerFl fl x cs - R)| := by ring_nf
          _ ≤ |P - x * hornerFl fl x cs| +
                |x * (hornerFl fl x cs - R)| := abs_add_le _ _
          _ ≤ u * |x * hornerFl fl x cs| +
                |x| * |hornerFl fl x cs - R| := by
              apply add_le_add hflP
              rw [abs_mul]
          _ ≤ u * (|x| * ((1 + B) * A)) + |x| * (B * A) := by
              apply add_le_add
              · rw [abs_mul]
                exact mul_le_mul_of_nonneg_left
                  (mul_le_mul_of_nonneg_left hF hx) hu
              · exact mul_le_mul_of_nonneg_left ih' hx
          _ = |x| * A * (B + u * (1 + B)) := by ring
      have hflQ : |fl (c + P) - (c + P)| ≤ u * |c + P| := by
        simpa using hfl (c + P)
      have hcP : |c + P| ≤ |c| + (1 + u) * (|x| * ((1 + B) * A)) := by
        calc
          |c + P| ≤ |c| + |P| := abs_add_le _ _
          _ = |c| + |(P - x * hornerFl fl x cs) +
                x * hornerFl fl x cs| := by ring_nf
          _ ≤ |c| + (|P - x * hornerFl fl x cs| +
                |x * hornerFl fl x cs|) :=
              add_le_add (le_refl _) (abs_add_le _ _)
          _ ≤ |c| + (u * |x * hornerFl fl x cs| +
                |x * hornerFl fl x cs|) :=
              add_le_add (le_refl _) (add_le_add hflP (le_refl _))
          _ = |c| + (1 + u) * (|x| * |hornerFl fl x cs|) := by
              rw [abs_mul]; ring
          _ ≤ |c| + (1 + u) * (|x| * ((1 + B) * A)) := by
              exact add_le_add (le_refl _)
                (mul_le_mul_of_nonneg_left
                  (mul_le_mul_of_nonneg_left hF hx) (by linarith))
      have hQ : |fl (c + P) - (c + x * R)| ≤
          u * |c + P| + |P - x * R| := by
        calc
          |fl (c + P) - (c + x * R)|
              = |(fl (c + P) - (c + P)) + (P - x * R)| := by ring_nf
          _ ≤ |fl (c + P) - (c + P)| + |P - x * R| := abs_add_le _ _
          _ ≤ u * |c + P| + |P - x * R| :=
              add_le_add hflQ (le_refl _)
      have hbound : |fl (c + P) - (c + x * R)| ≤
          u * |c| + |x| * A * (B + (1 + B) * (u * (2 + u))) := by
        calc
          |fl (c + P) - (c + x * R)|
              ≤ u * |c + P| + |P - x * R| := hQ
          _ ≤ u * (|c| + (1 + u) * (|x| * ((1 + B) * A))) +
                |x| * A * (B + u * (1 + B)) := by
              exact add_le_add
                (mul_le_mul_of_nonneg_left hcP hu) hP
          _ = u * |c| + |x| * A * (B + (1 + B) * (u * (2 + u))) := by
              ring
      have hCeq : B * (1 + u)^2 + u * (2 + u) =
          B + (1 + B) * (u * (2 + u)) := by ring
      have hC : u ≤ B * (1 + u)^2 + u * (2 + u) := by
        have hsq : 0 ≤ B * (1 + u)^2 := mul_nonneg hB (sq_nonneg _)
        have hu1 : 0 ≤ u * (1 + u) := mul_nonneg hu (by linarith)
        nlinarith
      have hC' : u ≤ B + (1 + B) * (u * (2 + u)) := by
        rwa [← hCeq]
      have hxAnonneg : 0 ≤ |x| * A := mul_nonneg hx hA
      have hcNonneg : 0 ≤ |c| := abs_nonneg c
      have hmulc := mul_le_mul_of_nonneg_right hC' hcNonneg
      have hmulA : |x| * A * (B + (1 + B) * (u * (2 + u))) =
          (B + (1 + B) * (u * (2 + u))) * (|x| * A) := by ring
      calc
        |fl (c + P) - (c + x * R)|
            ≤ u * |c| + |x| * A * (B + (1 + B) * (u * (2 + u))) := hbound
        _ = u * |c| + (B + (1 + B) * (u * (2 + u))) * (|x| * A) := by
            rw [hmulA]
        _ ≤ (B + (1 + B) * (u * (2 + u))) * |c| +
              (B + (1 + B) * (u * (2 + u))) * (|x| * A) := by
            have hmulA' := mul_le_mul_of_nonneg_left
              (le_refl (B + (1 + B) * (u * (2 + u)))) hxAnonneg
            linarith [hmulc]
        _ = (B + (1 + B) * (u * (2 + u))) * (|c| + |x| * A) := by ring
        _ = (B * (1 + u)^2 + u * (2 + u)) * (|c| + |x| * A) := by
            rw [hCeq]
        _ = (hornerBudget u (List.length (c :: cs)) *
              absHorner x (c :: cs)) := by
            simp [B, A, absHorner, List.length_cons, hornerBudget, hornerR]

/-- Horner evaluation where every constant literal is also rounded to binary64
    (`fl c`), matching compiled C double constants as well as the arithmetic. -/
def hornerFlC (fl : ℝ → ℝ) (x : ℝ) (cs : List ℝ) : ℝ :=
  hornerFl fl x (cs.map fl)

/-- Generic binary64 rounding-error bound including rounded coefficient
    literals.  With `n` coefficients and unit roundoff `u`, the computed value
    differs from the exact Horner value by at most
    `hornerBudget u n * absHorner`. -/
theorem hornerFlC_error_le (fl : ℝ → ℝ) (u x : ℝ) (cs : List ℝ)
    (hu : 0 ≤ u) (hfl : RoundNearest u fl) :
    |hornerFlC fl x cs - hornerR x cs| ≤
      hornerBudget u cs.length * absHorner x cs := by
  induction cs with
  | nil => simp [hornerFlC, hornerFl, hornerR, absHorner, hornerBudget]
  | cons c cs ih =>
      simp only [hornerFlC, hornerFl, hornerR, List.foldr_cons,
        List.length_cons, absHorner, List.map_cons]
      let F := hornerFl fl x (List.map fl cs)
      let R := hornerR x cs
      let A := absHorner x cs
      let B := hornerBudget u cs.length
      let c' := fl c
      let P := fl (x * F)
      have hA : 0 ≤ A := absHorner_nonneg x cs
      have hx : 0 ≤ |x| := abs_nonneg x
      have hB : 0 ≤ B := hornerBudget_nonneg u hu cs.length
      have hR : |R| ≤ A := abs_hornerR_le_absHorner x cs
      have ih' : |F - R| ≤ B * A := by
        simpa [F, R, A, B, hornerFlC] using ih
      have hF : |F| ≤ (1 + B) * A := by
        calc
          |F| = |(F - R) + R| := by ring_nf
          _ ≤ |F - R| + |R| := abs_add_le _ _
          _ ≤ B * A + A := add_le_add ih' hR
          _ = (1 + B) * A := by ring
      have hflP : |P - x * F| ≤ u * |x * F| := by
        simpa [P] using hfl (x * F)
      have hP : |P - x * R| ≤ |x| * A * (B + u * (1 + B)) := by
        calc
          |P - x * R|
              = |(P - x * F) + x * (F - R)| := by ring_nf
          _ ≤ |P - x * F| + |x * (F - R)| := abs_add_le _ _
          _ ≤ u * |x * F| + |x| * |F - R| := by
              apply add_le_add hflP
              rw [abs_mul]
          _ ≤ u * (|x| * ((1 + B) * A)) + |x| * (B * A) := by
              apply add_le_add
              · rw [abs_mul]
                exact mul_le_mul_of_nonneg_left
                  (mul_le_mul_of_nonneg_left hF hx) hu
              · exact mul_le_mul_of_nonneg_left ih' hx
          _ = |x| * A * (B + u * (1 + B)) := by ring
      have hflc : |c' - c| ≤ u * |c| := by
        simpa [c'] using hfl c
      have hc' : |c'| ≤ (1 + u) * |c| := by
        calc
          |c'| = |(c' - c) + c| := by ring_nf
          _ ≤ |c' - c| + |c| := abs_add_le _ _
          _ ≤ u * |c| + |c| := add_le_add hflc (le_refl _)
          _ = (1 + u) * |c| := by ring
      have hflQ : |fl (c' + P) - (c' + P)| ≤ u * |c' + P| := by
        simpa using hfl (c' + P)
      have hcP : |c' + P| ≤
          (1 + u) * |c| + (1 + u) * (|x| * ((1 + B) * A)) := by
        calc
          |c' + P| ≤ |c'| + |P| := abs_add_le _ _
          _ ≤ (1 + u) * |c| + |P| :=
              add_le_add hc' (le_refl _)
          _ = (1 + u) * |c| +
                |(P - x * F) + x * F| := by ring_nf
          _ ≤ (1 + u) * |c| +
                (|P - x * F| + |x * F|) :=
              add_le_add (le_refl _) (abs_add_le _ _)
          _ ≤ (1 + u) * |c| +
                (u * |x * F| + |x * F|) :=
              add_le_add (le_refl _)
                (add_le_add hflP (le_refl _))
          _ = (1 + u) * |c| +
                (1 + u) * (|x| * |F|) := by
              rw [abs_mul]; ring
          _ ≤ (1 + u) * |c| +
                (1 + u) * (|x| * ((1 + B) * A)) := by
              exact add_le_add (le_refl _)
                (mul_le_mul_of_nonneg_left
                  (mul_le_mul_of_nonneg_left hF hx) (by linarith))
      have hQ : |fl (c' + P) - (c + x * R)| ≤
          u * |c' + P| + u * |c| + |P - x * R| := by
        calc
          |fl (c' + P) - (c + x * R)|
              = |(fl (c' + P) - (c' + P)) +
                  ((c' - c) + (P - x * R))| := by ring_nf
          _ ≤ |fl (c' + P) - (c' + P)| +
                |(c' - c) + (P - x * R)| := abs_add_le _ _
          _ ≤ |fl (c' + P) - (c' + P)| +
                (|c' - c| + |P - x * R|) :=
              add_le_add (le_refl _) (abs_add_le _ _)
          _ ≤ u * |c' + P| + (u * |c| + |P - x * R|) :=
              add_le_add hflQ (add_le_add hflc (le_refl _))
          _ = u * |c' + P| + u * |c| + |P - x * R| := by ring
      have hbound : |fl (c' + P) - (c + x * R)| ≤
          u * (2 + u) * |c| +
            |x| * A * (B + (1 + B) * (u * (2 + u))) := by
        calc
          |fl (c' + P) - (c + x * R)|
              ≤ u * |c' + P| + u * |c| + |P - x * R| := hQ
          _ ≤ u * ((1 + u) * |c| +
                (1 + u) * (|x| * ((1 + B) * A))) +
                u * |c| + |x| * A * (B + u * (1 + B)) := by
              exact add_le_add (add_le_add
                (mul_le_mul_of_nonneg_left hcP hu) (le_refl _)) hP
          _ = u * (2 + u) * |c| +
                |x| * A * (B + (1 + B) * (u * (2 + u))) := by
              ring
      have hCeq : B * (1 + u)^2 + u * (2 + u) =
          B + (1 + B) * (u * (2 + u)) := by ring
      have hC : u * (2 + u) ≤ B * (1 + u)^2 + u * (2 + u) := by
        have hsq : 0 ≤ B * (1 + u)^2 := mul_nonneg hB (sq_nonneg _)
        linarith
      have hC' : u * (2 + u) ≤ B + (1 + B) * (u * (2 + u)) := by
        rwa [← hCeq]
      have hxAnonneg : 0 ≤ |x| * A := mul_nonneg hx hA
      have hcNonneg : 0 ≤ |c| := abs_nonneg c
      have hmulc := mul_le_mul_of_nonneg_right hC' hcNonneg
      have hmulA : |x| * A * (B + (1 + B) * (u * (2 + u))) =
          (B + (1 + B) * (u * (2 + u))) * (|x| * A) := by ring
      calc
        |fl (c' + P) - (c + x * R)|
            ≤ u * (2 + u) * |c| +
                |x| * A * (B + (1 + B) * (u * (2 + u))) := hbound
        _ = u * (2 + u) * |c| +
                (B + (1 + B) * (u * (2 + u))) * (|x| * A) := by
            rw [hmulA]
        _ = (u * (2 + u)) * |c| +
                (B + (1 + B) * (u * (2 + u))) * (|x| * A) := by ring
        _ ≤ (B + (1 + B) * (u * (2 + u))) * |c| +
                (B + (1 + B) * (u * (2 + u))) * (|x| * A) := by
            linarith [hmulc]
        _ = (B + (1 + B) * (u * (2 + u))) * (|c| + |x| * A) := by ring
        _ = (B * (1 + u)^2 + u * (2 + u)) * (|c| + |x| * A) := by
            rw [hCeq]
        _ = (hornerBudget u (List.length (c :: cs)) *
              absHorner x (c :: cs)) := by
            simp [B, A, absHorner, List.length_cons, hornerBudget, hornerR]

/-- Binary64 Cody-Waite reduction with each arithmetic operation rounded by
    `fl` (matching the C two-step expression). -/
def codyWaiteReduceFl (fl : ℝ → ℝ) (x q : ℝ) : ℝ :=
  let t1 := fl (x - fl (q * pio2Hi))
  let b := fl (q * pio2Lo)
  fl (t1 - b)

private theorem abs_add4_le (a b c d : ℝ) :
    |a + b + c + d| ≤ |a| + |b| + |c| + |d| := by
  calc
    |a + b + c + d| = |(a + b) + (c + d)| := by ring_nf
    _ ≤ |a + b| + |c + d| := abs_add_le _ _
    _ ≤ (|a| + |b|) + (|c| + |d|) :=
        add_le_add (abs_add_le _ _) (abs_add_le _ _)
    _ = |a| + |b| + |c| + |d| := by ring

/-- Rounding-error bound for the four binary64 operations of Cody-Waite
    reduction (`q*hi`, `x - q*hi`, `q*lo`, `t1 - q*lo`), under unit roundoff
    `u`.  The ideal exact-real two-term reduction is the reference. -/
theorem codyWaiteReduceFl_error (fl : ℝ → ℝ) (u x q : ℝ)
    (hu : 0 ≤ u) (hfl : RoundNearest u fl) :
    |codyWaiteReduceFl fl x q - (x - q * pio2Hi - q * pio2Lo)| ≤
      u * (5 + 4 * u + u * u) *
        (|x| + |q| * pio2Hi + |q| * pio2Lo) := by
  have hhi : 0 ≤ pio2Hi := by norm_num [pio2Hi]
  have hlo : 0 ≤ pio2Lo := by norm_num [pio2Lo]
  set M : ℝ := |x| + |q| * pio2Hi + |q| * pio2Lo with hMdef
  have hqhi0 : 0 ≤ |q| * pio2Hi := mul_nonneg (abs_nonneg q) hhi
  have hqlo0 : 0 ≤ |q| * pio2Lo := mul_nonneg (abs_nonneg q) hlo
  have hx0 : 0 ≤ |x| := abs_nonneg x
  have hM0 : 0 ≤ M := by rw [hMdef]; linarith
  have hMx : |x| ≤ M := by rw [hMdef]; linarith
  have hMhi : |q| * pio2Hi ≤ M := by rw [hMdef]; linarith
  have hMlo : |q| * pio2Lo ≤ M := by rw [hMdef]; linarith
  set a := fl (q * pio2Hi) with ha
  set b := fl (q * pio2Lo) with hb
  set t1 := fl (x - a) with ht1
  have hda : |a - q * pio2Hi| ≤ u * (|q| * pio2Hi) := by
    have h := hfl (q * pio2Hi)
    have habs : |q * pio2Hi| = |q| * pio2Hi := by
      rw [abs_mul, abs_of_nonneg hhi]
    simpa [a, habs] using h
  have hdb : |b - q * pio2Lo| ≤ u * (|q| * pio2Lo) := by
    have h := hfl (q * pio2Lo)
    have habs : |q * pio2Lo| = |q| * pio2Lo := by
      rw [abs_mul, abs_of_nonneg hlo]
    simpa [b, habs] using h
  have ha_bound : |a| ≤ (1 + u) * (|q| * pio2Hi) := by
    calc
      |a| = |(a - q * pio2Hi) + q * pio2Hi| := by ring_nf
      _ ≤ |a - q * pio2Hi| + |q * pio2Hi| := abs_add_le _ _
      _ ≤ u * (|q| * pio2Hi) + |q| * pio2Hi := by
          apply add_le_add hda
          rw [abs_mul, abs_of_nonneg hhi]
      _ = (1 + u) * (|q| * pio2Hi) := by ring
  have hxa_bound : |x - a| ≤ (1 + u) * M := by
    calc
      |x - a| ≤ |x| + |a| := by
          simpa [sub_eq_add_neg, abs_neg] using abs_add_le x (-a)
      _ ≤ |x| + (1 + u) * (|q| * pio2Hi) :=
          add_le_add (le_refl _) ha_bound
      _ ≤ (1 + u) * M := by
          rw [hMdef]
          nlinarith [mul_nonneg hu hx0,
            mul_nonneg (by linarith : 0 ≤ 1 + u) hqlo0]
  have hdt1 : |t1 - (x - a)| ≤ u * (1 + u) * M := by
    have h := hfl (x - a)
    calc
      |t1 - (x - a)| ≤ u * |x - a| := by simpa [t1] using h
      _ ≤ u * ((1 + u) * M) :=
          mul_le_mul_of_nonneg_left hxa_bound hu
      _ = u * (1 + u) * M := by ring
  have hb_bound : |b| ≤ (1 + u) * M := by
    calc
      |b| = |(b - q * pio2Lo) + q * pio2Lo| := by ring_nf
      _ ≤ |b - q * pio2Lo| + |q * pio2Lo| := abs_add_le _ _
      _ ≤ u * (|q| * pio2Lo) + |q| * pio2Lo := by
          apply add_le_add hdb
          rw [abs_mul, abs_of_nonneg hlo]
      _ = (1 + u) * (|q| * pio2Lo) := by ring
      _ ≤ (1 + u) * M :=
          mul_le_mul_of_nonneg_left hMlo (by linarith)
  have ht1b_bound : |t1 - b| ≤ (1 + u) * (2 + u) * M := by
    calc
      |t1 - b| = |(x - a) + (t1 - (x - a)) - b| := by ring_nf
      _ ≤ |(x - a) + (t1 - (x - a))| + |b| := by
          simpa [sub_eq_add_neg, abs_neg] using
            abs_add_le ((x - a) + (t1 - (x - a))) (-b)
      _ ≤ (|x - a| + |t1 - (x - a)|) + (1 + u) * M :=
          add_le_add (abs_add_le _ _) hb_bound
      _ ≤ ((1 + u) * M + u * (1 + u) * M) + (1 + u) * M :=
          add_le_add (add_le_add hxa_bound hdt1) (le_refl _)
      _ = (1 + u) * (2 + u) * M := by ring
  have hdt2 : |fl (t1 - b) - (t1 - b)| ≤
      u * (1 + u) * (2 + u) * M := by
    have h := hfl (t1 - b)
    calc
      |fl (t1 - b) - (t1 - b)| ≤ u * |t1 - b| := h
      _ ≤ u * ((1 + u) * (2 + u) * M) :=
          mul_le_mul_of_nonneg_left ht1b_bound hu
      _ = u * (1 + u) * (2 + u) * M := by ring
  have htotal_identity :
      codyWaiteReduceFl fl x q - (x - q * pio2Hi - q * pio2Lo) =
        (fl (t1 - b) - (t1 - b)) + (t1 - (x - a)) -
          (a - q * pio2Hi) - (b - q * pio2Lo) := by
    simp only [codyWaiteReduceFl, a, b, t1]
    ring
  have htri : |codyWaiteReduceFl fl x q - (x - q * pio2Hi - q * pio2Lo)| ≤
      |fl (t1 - b) - (t1 - b)| + |t1 - (x - a)| +
        |a - q * pio2Hi| + |b - q * pio2Lo| := by
    rw [htotal_identity]
    have h := abs_add4_le (fl (t1 - b) - (t1 - b))
      (t1 - (x - a)) (-(a - q * pio2Hi)) (-(b - q * pio2Lo))
    rw [abs_neg, abs_neg] at h
    simpa [sub_eq_add_neg, add_assoc] using h
  calc
    |codyWaiteReduceFl fl x q - (x - q * pio2Hi - q * pio2Lo)|
        ≤ |fl (t1 - b) - (t1 - b)| + |t1 - (x - a)| +
            |a - q * pio2Hi| + |b - q * pio2Lo| := htri
    _ ≤ u * (1 + u) * (2 + u) * M + u * (1 + u) * M +
          u * (|q| * pio2Hi) + u * (|q| * pio2Lo) := by
        apply add_le_add (add_le_add (add_le_add hdt2 hdt1) hda) hdb
    _ ≤ u * (1 + u) * (2 + u) * M + u * (1 + u) * M +
          u * M + u * M := by
        apply add_le_add (add_le_add (add_le_add (le_refl _) (le_refl _))
          (mul_le_mul_of_nonneg_left hMhi hu))
          (mul_le_mul_of_nonneg_left hMlo hu)
    _ = u * (5 + 4 * u + u * u) * M := by ring
    _ = u * (5 + 4 * u + u * u) *
          (|x| + |q| * pio2Hi + |q| * pio2Lo) := by rw [hMdef]

/-- Total binary64 error of Cody-Waite range reduction (constant error
    `|q| * 3e-21` plus the four-operation rounding error) relative to the exact
    reduced argument `y - q*pi/2`. -/
theorem codyWaiteReduceFl_total_error (fl : ℝ → ℝ) (u y : ℝ) (q : ℤ)
    (hu : 0 ≤ u) (hfl : RoundNearest u fl) :
    |codyWaiteReduceFl fl y (q : ℝ) - (y - (q : ℝ) * (Real.pi / 2))| ≤
      u * (5 + 4 * u + u * u) *
          (|y| + |(q : ℝ)| * pio2Hi + |(q : ℝ)| * pio2Lo) +
        |(q : ℝ)| * ((3 : ℝ) / 10^21) := by
  have hround := codyWaiteReduceFl_error fl u y (q : ℝ) hu hfl
  have hconst : |(y - (q : ℝ) * pio2Hi - (q : ℝ) * pio2Lo) -
      (y - (q : ℝ) * (Real.pi / 2))| ≤
        |(q : ℝ)| * ((3 : ℝ) / 10^21) := by
    have h := codyWaiteReduce_error y q
    simpa [codyWaiteReduce] using h
  calc
    |codyWaiteReduceFl fl y (q : ℝ) - (y - (q : ℝ) * (Real.pi / 2))|
        = |(codyWaiteReduceFl fl y (q : ℝ) -
              (y - (q : ℝ) * pio2Hi - (q : ℝ) * pio2Lo)) +
            ((y - (q : ℝ) * pio2Hi - (q : ℝ) * pio2Lo) -
              (y - (q : ℝ) * (Real.pi / 2)))| := by ring_nf
    _ ≤ |codyWaiteReduceFl fl y (q : ℝ) -
              (y - (q : ℝ) * pio2Hi - (q : ℝ) * pio2Lo)| +
          |(y - (q : ℝ) * pio2Hi - (q : ℝ) * pio2Lo) -
              (y - (q : ℝ) * (Real.pi / 2))| := abs_add_le _ _
    _ ≤ u * (5 + 4 * u + u * u) *
          (|y| + |(q : ℝ)| * pio2Hi + |(q : ℝ)| * pio2Lo) +
        |(q : ℝ)| * ((3 : ℝ) / 10^21) :=
        add_le_add hround hconst

/-- IEEE binary64 unit roundoff `2^-53`. -/
def u64 : ℝ := 1 / 2 ^ 53

theorem u64_nonneg : 0 ≤ u64 := by norm_num [u64]

/-- Upper bound on `|hornerR x cs|` for `|x| ≤ R`, with `R ≥ 0`. -/
def polyAbsBound (R : ℝ) (cs : List ℝ) : ℝ :=
  hornerR R (cs.map abs)

/-- Lipschitz constant of the Horner polynomial over the interval `[-R, R]`. -/
def polyLip (R : ℝ) : List ℝ → ℝ
  | [] => 0
  | _ :: cs => polyAbsBound R cs + R * polyLip R cs

private theorem polyAbsBound_nonneg (R : ℝ) (hR : 0 ≤ R) (cs : List ℝ) :
    0 ≤ polyAbsBound R cs := by
  unfold polyAbsBound
  apply hornerR_nonneg hR
  intro c hc
  obtain ⟨d, _, rfl⟩ := List.mem_map.mp hc
  exact abs_nonneg d

private theorem polyLip_nonneg (R : ℝ) (hR : 0 ≤ R) :
    ∀ cs : List ℝ, 0 ≤ polyLip R cs
  | [] => by simp [polyLip]
  | _ :: cs => by
      simp only [polyLip]
      have h1 := polyAbsBound_nonneg R hR cs
      have h2 := polyLip_nonneg R hR cs
      nlinarith

private theorem hornerR_mono {x y : ℝ} (hxy : x ≤ y) (hx0 : 0 ≤ x) :
    ∀ cs : List ℝ, (∀ c ∈ cs, 0 ≤ c) → hornerR x cs ≤ hornerR y cs
  | [], _ => by simp [hornerR]
  | c :: cs, h => by
      simp only [hornerR, List.foldr_cons]
      have hc : 0 ≤ c := h c (by simp)
      have hcs : ∀ d ∈ cs, 0 ≤ d := fun d hd => h d (by simp [hd])
      have ih := hornerR_mono hxy hx0 cs hcs
      have hxcs := hornerR_nonneg hx0 cs hcs
      have hy0 : 0 ≤ y := le_trans hx0 hxy
      exact add_le_add (le_refl c)
        (mul_le_mul hxy ih hxcs hy0)

private theorem absHorner_le_polyAbsBound (x R : ℝ) (cs : List ℝ)
    (hx : |x| ≤ R) : absHorner x cs ≤ polyAbsBound R cs := by
  unfold absHorner polyAbsBound
  apply hornerR_mono hx (abs_nonneg x) (cs.map abs)
  intro c hc
  obtain ⟨d, _, rfl⟩ := List.mem_map.mp hc
  exact abs_nonneg d

private theorem hornerR_abs_le_polyAbsBound {R x : ℝ} (hR : 0 ≤ R)
    (cs : List ℝ) (hx : |x| ≤ R) :
    |hornerR x cs| ≤ polyAbsBound R cs := by
  induction cs with
  | nil => simp [hornerR, polyAbsBound]
  | cons c cs ih =>
      simp only [hornerR, List.foldr_cons, polyAbsBound, List.map_cons]
      calc
        |c + x * hornerR x cs| ≤ |c| + |x * hornerR x cs| := abs_add_le _ _
        _ = |c| + |x| * |hornerR x cs| := by rw [abs_mul]
        _ ≤ |c| + R * polyAbsBound R cs := by
            apply add_le_add (le_refl _)
            exact mul_le_mul hx ih (abs_nonneg _) hR
        _ = |c| + R * hornerR R (List.map abs cs) := rfl

private theorem hornerR_sub_le {R x y : ℝ} (hR : 0 ≤ R)
    (cs : List ℝ) (hx : |x| ≤ R) (hy : |y| ≤ R) :
    |hornerR x cs - hornerR y cs| ≤ |x - y| * polyLip R cs := by
  induction cs with
  | nil => simp [hornerR, polyLip]
  | cons c cs ih =>
      simp only [hornerR, List.foldr_cons, polyLip]
      have htail := ih
      have hQy := hornerR_abs_le_polyAbsBound hR cs hy
      have hR0 : 0 ≤ R := hR
      calc
        |(c + x * hornerR x cs) - (c + y * hornerR y cs)|
            = |x * (hornerR x cs - hornerR y cs) +
                (x - y) * hornerR y cs| := by ring_nf
        _ ≤ |x * (hornerR x cs - hornerR y cs)| +
              |(x - y) * hornerR y cs| := abs_add_le _ _
        _ = |x| * |hornerR x cs - hornerR y cs| +
              |x - y| * |hornerR y cs| := by rw [abs_mul, abs_mul]
        _ ≤ R * (|x - y| * polyLip R cs) +
              |x - y| * polyAbsBound R cs := by
            apply add_le_add
            · exact mul_le_mul hx htail (abs_nonneg _) hR
            · exact mul_le_mul_of_nonneg_left hQy (abs_nonneg _)
        _ = |x - y| * (polyAbsBound R cs + R * polyLip R cs) := by ring

/-- Combined rounded-input and rounded-coefficient Horner error bound.  The
    input `x'` is within unit roundoff of `x` (`|x'-x| ≤ u|x|`) and `|x| ≤ 1`. -/
theorem hornerFlC_input_error (fl : ℝ → ℝ) (u x x' : ℝ) (cs : List ℝ)
    (hu : 0 ≤ u) (hfl : RoundNearest u fl) (hx1 : |x| ≤ 1)
    (hxx' : |x' - x| ≤ u * |x|) :
    |hornerFlC fl x' cs - hornerR x cs| ≤
      hornerBudget u cs.length * polyAbsBound (1 + u) cs +
        u * polyLip (1 + u) cs := by
  set R : ℝ := 1 + u with hRdef
  have hR0 : 0 ≤ R := by rw [hRdef]; linarith
  have hxR : |x| ≤ R := by rw [hRdef]; linarith
  have hx'R : |x'| ≤ R := by
    have h1 : |x'| ≤ |x| + |x' - x| := by
      simpa [sub_eq_add_neg, abs_neg] using abs_add_le x (x' - x)
    have h2 : |x| + |x' - x| ≤ 1 + u := by
      have hx0 : 0 ≤ |x| := abs_nonneg x
      have hmul : u * |x| ≤ u := by nlinarith
      linarith
    linarith
  have hflErr := hornerFlC_error_le fl u x' cs hu hfl
  have hB0 : 0 ≤ hornerBudget u cs.length :=
    hornerBudget_nonneg u hu cs.length
  have hA0 : 0 ≤ absHorner x' cs := absHorner_nonneg x' cs
  have habsBound : absHorner x' cs ≤ polyAbsBound R cs :=
    absHorner_le_polyAbsBound x' R cs hx'R
  have h1 : |hornerFlC fl x' cs - hornerR x' cs| ≤
      hornerBudget u cs.length * polyAbsBound R cs := by
    calc
      |hornerFlC fl x' cs - hornerR x' cs|
          ≤ hornerBudget u cs.length * absHorner x' cs := hflErr
      _ ≤ hornerBudget u cs.length * polyAbsBound R cs :=
          mul_le_mul_of_nonneg_left habsBound hB0
  have h2 : |hornerR x' cs - hornerR x cs| ≤ u * polyLip R cs := by
    have hsub := hornerR_sub_le hR0 cs hx'R hxR
    have hL0 : 0 ≤ polyLip R cs := polyLip_nonneg R hR0 cs
    have hstep : |x' - x| * polyLip R cs ≤ u * |x| * polyLip R cs :=
      mul_le_mul_of_nonneg_right hxx' hL0
    have hstep2 : u * |x| * polyLip R cs ≤ u * 1 * polyLip R cs := by
      have hux : u * |x| ≤ u * 1 := by nlinarith [hu, hx1, abs_nonneg x]
      exact mul_le_mul_of_nonneg_right hux hL0
    calc
      |hornerR x' cs - hornerR x cs| ≤ |x' - x| * polyLip R cs := hsub
      _ ≤ u * |x| * polyLip R cs := hstep
      _ ≤ u * 1 * polyLip R cs := hstep2
      _ = u * polyLip R cs := by ring
  calc
    |hornerFlC fl x' cs - hornerR x cs|
        = |(hornerFlC fl x' cs - hornerR x' cs) +
            (hornerR x' cs - hornerR x cs)| := by ring_nf
    _ ≤ |hornerFlC fl x' cs - hornerR x' cs| +
          |hornerR x' cs - hornerR x cs| := abs_add_le _ _
    _ ≤ hornerBudget u cs.length * polyAbsBound R cs +
          u * polyLip R cs := add_le_add h1 h2

/-! ## Concrete coefficient lists and rounded evaluation corollaries -/

def sinPolyCoeffs : List ℝ :=
  [-1/6, 1/120, -1/5040, 1/362880, -1/39916800, 1/6227020800,
   -1/1307674368000]

def cosPolyCoeffs : List ℝ :=
  [-1/2, 1/24, -1/720, 1/40320, -1/3628800, 1/479001600,
   -1/87178291200]

def expPolyCoeffs : List ℝ :=
  [1, 1, 1/2, 1/6, 1/24, 1/120, 1/720, 1/5040, 1/40320, 1/362880,
   1/3628800, 1/39916800, 1/479001600, 1/6227020800, 1/87178291200,
   1/1307674368000, 1/20922789888000]

theorem sinSmallR_eq_horner (r : ℝ) :
    sinSmallR r = r + r * (r * r) * hornerR (r * r) sinPolyCoeffs := by
  unfold sinSmallR sinPolyCoeffs
  simp only [hornerR, List.foldr_cons, List.foldr_nil]
  ring

theorem cosSmallR_eq_horner (r : ℝ) :
    cosSmallR r = 1 + (r * r) * hornerR (r * r) cosPolyCoeffs := by
  unfold cosSmallR cosPolyCoeffs
  simp only [hornerR, List.foldr_cons, List.foldr_nil]
  ring

theorem expPolyR_eq_horner (r : ℝ) :
    expPolyR r = hornerR r expPolyCoeffs := by
  unfold expPolyR expPolyCoeffs
  simp only [hornerR, List.foldr_cons, List.foldr_nil]
  ring

theorem sinPolyR_fl_error (fl : ℝ → ℝ) (u r : ℝ)
    (hu : 0 ≤ u) (hfl : RoundNearest u fl) :
    |hornerFlC fl (r * r) sinPolyCoeffs - hornerR (r * r) sinPolyCoeffs| ≤
      hornerBudget u sinPolyCoeffs.length *
        absHorner (r * r) sinPolyCoeffs :=
  hornerFlC_error_le fl u (r * r) sinPolyCoeffs hu hfl

theorem cosPolyR_fl_error (fl : ℝ → ℝ) (u r : ℝ)
    (hu : 0 ≤ u) (hfl : RoundNearest u fl) :
    |hornerFlC fl (r * r) cosPolyCoeffs - hornerR (r * r) cosPolyCoeffs| ≤
      hornerBudget u cosPolyCoeffs.length *
        absHorner (r * r) cosPolyCoeffs :=
  hornerFlC_error_le fl u (r * r) cosPolyCoeffs hu hfl

theorem expPolyR_fl_error (fl : ℝ → ℝ) (u r : ℝ)
    (hu : 0 ≤ u) (hfl : RoundNearest u fl) :
    |hornerFlC fl r expPolyCoeffs - expPolyR r| ≤
      hornerBudget u expPolyCoeffs.length *
        absHorner r expPolyCoeffs := by
  rw [expPolyR_eq_horner]
  exact hornerFlC_error_le fl u r expPolyCoeffs hu hfl

/-- Horner coefficient list in `r` for the exact `sinSmallR` polynomial. -/
def sinCoeffsR : List ℝ :=
  [0, 1, 0, -1/6, 0, 1/120, 0, -1/5040, 0, 1/362880, 0, -1/39916800,
   0, 1/6227020800, 0, -1/1307674368000]

/-- Horner coefficient list in `r` for the exact `cosSmallR` polynomial. -/
def cosCoeffsR : List ℝ :=
  [1, 0, -1/2, 0, 1/24, 0, -1/720, 0, 1/40320, 0, -1/3628800, 0,
   1/479001600, 0, -1/87178291200]

theorem sinSmallR_eq_horner_r (r : ℝ) :
    sinSmallR r = hornerR r sinCoeffsR := by
  unfold sinSmallR sinCoeffsR
  simp only [hornerR, List.foldr_cons, List.foldr_nil]
  ring

theorem cosSmallR_eq_horner_r (r : ℝ) :
    cosSmallR r = hornerR r cosCoeffsR := by
  unfold cosSmallR cosCoeffsR
  simp only [hornerR, List.foldr_cons, List.foldr_nil]
  ring

/-! ## Full binary64 operation chains for `sin_small` and `cos_small` -/

/-- Binary64 evaluation of the C `exr_math_i_sin_small` operation sequence:
    rounded `r²`, rounded-coefficient Horner in `r²`, then the two final
    multiplications and addition. -/
def sinSmallFl (fl : ℝ → ℝ) (r : ℝ) : ℝ :=
  let r2 := fl (r * r)
  let p := hornerFlC fl r2 sinPolyCoeffs
  let t := fl (fl (r * r2) * p)
  fl (r + t)

/-- Binary64 evaluation of the C `exr_math_i_cos_small` operation sequence. -/
def cosSmallFl (fl : ℝ → ℝ) (r : ℝ) : ℝ :=
  let r2 := fl (r * r)
  let p := hornerFlC fl r2 cosPolyCoeffs
  fl (1 + fl (r2 * p))

/-- Explicit operation-rounding budget for the full binary64 `sin_small` chain
    (assuming `|r| ≤ 1`). -/
def sinSmallFlErrorBound (u r : ℝ) : ℝ :=
  let R := 1 + u
  let A := polyAbsBound R sinPolyCoeffs
  let L := polyLip R sinPolyCoeffs
  let B := hornerBudget u sinPolyCoeffs.length
  let E := B * A + u * L
  let D1 := u * |r| * (R + 1)
  let D2 := (u * (|r| + D1) + D1) * (A + E) + |r| * E
  u * (|r| + |r| * A + D2) + D2

/-- Explicit operation-rounding budget for the full binary64 `cos_small` chain
    (assuming `|r| ≤ 1`). -/
def cosSmallFlErrorBound (u _r : ℝ) : ℝ :=
  let R := 1 + u
  let A := polyAbsBound R cosPolyCoeffs
  let L := polyLip R cosPolyCoeffs
  let B := hornerBudget u cosPolyCoeffs.length
  let E := B * A + u * L
  let Qerr := E + u * (R + 1) * (A + E)
  u * (1 + A + Qerr) + Qerr

theorem sinSmallFl_error (fl : ℝ → ℝ) (u r : ℝ)
    (hu : 0 ≤ u) (hfl : RoundNearest u fl) (hr : |r| ≤ 1) :
    |sinSmallFl fl r - sinSmallR r| ≤ sinSmallFlErrorBound u r := by
  set R : ℝ := 1 + u with hRdef
  let r2 : ℝ := r * r
  let r2' : ℝ := fl r2
  let pExact : ℝ := hornerR r2 sinPolyCoeffs
  let p : ℝ := hornerFlC fl r2' sinPolyCoeffs
  let A : ℝ := polyAbsBound R sinPolyCoeffs
  let L : ℝ := polyLip R sinPolyCoeffs
  let B : ℝ := hornerBudget u sinPolyCoeffs.length
  let E : ℝ := B * A + u * L
  let D1 : ℝ := u * |r| * (R + 1)
  let D2 : ℝ := (u * (|r| + D1) + D1) * (A + E) + |r| * E
  have hR0 : 0 ≤ R := by rw [hRdef]; linarith
  have hA0 : 0 ≤ A := polyAbsBound_nonneg R hR0 _
  have hL0 : 0 ≤ L := polyLip_nonneg R hR0 _
  have hB0 : 0 ≤ B := hornerBudget_nonneg u hu _
  have hE0 : 0 ≤ E := by
    change 0 ≤ B * A + u * L
    exact add_nonneg (mul_nonneg hB0 hA0) (mul_nonneg hu hL0)
  have hAE0 : 0 ≤ A + E := by linarith
  have hr0 : 0 ≤ |r| := abs_nonneg r
  have hr2_1 : |r2| ≤ 1 := by
    have h := mul_le_mul hr hr (abs_nonneg r) (by norm_num : (0 : ℝ) ≤ 1)
    simpa [r2, abs_mul] using h
  have hr2R : |r2| ≤ R := by
    rw [hRdef]; linarith
  have hr2diff : |r2' - r2| ≤ u * |r2| := hfl r2
  have hr2'R : |r2'| ≤ R := by
    have htri : |r2'| ≤ |r2| + |r2' - r2| := by
      simpa [sub_eq_add_neg, abs_neg] using abs_add_le r2 (r2' - r2)
    have hmul : u * |r2| ≤ u := by nlinarith [hu, hr2_1, abs_nonneg r2]
    rw [hRdef]
    linarith
  have hp : |p - pExact| ≤ E := by
    have h := hornerFlC_input_error fl u r2 r2' sinPolyCoeffs hu hfl hr2_1 hr2diff
    simpa [R, A, L, B, E, p, pExact] using h
  have hpA : |pExact| ≤ A :=
    hornerR_abs_le_polyAbsBound hR0 sinPolyCoeffs hr2R
  have hpBound : |p| ≤ A + E := by
    calc
      |p| = |(p - pExact) + pExact| := by ring_nf
      _ ≤ |p - pExact| + |pExact| := abs_add_le _ _
      _ ≤ E + A := add_le_add hp hpA
      _ = A + E := by ring
  let s1 : ℝ := fl (r * r2')
  let s2 : ℝ := fl (s1 * p)
  have hD1_0 : 0 ≤ D1 := by simp [D1]; positivity
  have hs1_step : |s1 - r * r2'| ≤ u * |r * r2'| := hfl (r * r2')
  have hs1_cmp : |r * r2' - r * r2| ≤ u * |r| := by
    have h1 : r * r2' - r * r2 = r * (r2' - r2) := by ring
    rw [h1, abs_mul]
    have hmul : |r2' - r2| ≤ u := by
      calc
        |r2' - r2| ≤ u * |r2| := hr2diff
        _ ≤ u * 1 := mul_le_mul_of_nonneg_left hr2_1 hu
        _ = u := by ring
    calc
      |r| * |r2' - r2| ≤ |r| * u := mul_le_mul_of_nonneg_left hmul hr0
      _ = u * |r| := by ring
  have hs1 : |s1 - r * r2| ≤ D1 := by
    have hsplit : s1 - r * r2 = (s1 - r * r2') + (r * r2' - r * r2) := by ring
    have hfirst : |s1 - r * r2'| ≤ u * |r| * R := by
      calc
        |s1 - r * r2'| ≤ u * |r * r2'| := hs1_step
        _ = u * |r| * |r2'| := by rw [abs_mul]; ring
        _ ≤ u * |r| * R :=
            mul_le_mul_of_nonneg_left hr2'R (mul_nonneg hu hr0)
    have hsecond : |r * r2' - r * r2| ≤ u * |r| * 1 := by
      simpa using hs1_cmp
    calc
      |s1 - r * r2|
          = |(s1 - r * r2') + (r * r2' - r * r2)| := by rw [hsplit]
      _ ≤ |s1 - r * r2'| + |r * r2' - r * r2| := abs_add_le _ _
      _ ≤ u * |r| * R + u * |r| * 1 := add_le_add hfirst hsecond
      _ = D1 := by simp [D1]; ring
  have hs1_abs : |s1| ≤ |r| + D1 := by
    calc
      |s1| = |(s1 - r * r2) + r * r2| := by ring_nf
      _ ≤ |s1 - r * r2| + |r * r2| := abs_add_le _ _
      _ ≤ D1 + |r| * |r2| := by
          apply add_le_add hs1
          rw [abs_mul]
      _ ≤ D1 + |r| * 1 := by
          apply add_le_add (le_refl _)
          exact mul_le_mul_of_nonneg_left hr2_1 hr0
      _ = |r| + D1 := by ring
  have hs2_step : |s2 - s1 * p| ≤ u * |s1 * p| := hfl (s1 * p)
  have hs2_cmp : |s1 * p - r * r2 * pExact| ≤ D1 * (A + E) + |r| * E := by
    have hsplit : s1 * p - r * r2 * pExact =
        (s1 - r * r2) * p + (r * r2) * (p - pExact) := by ring
    have h1 : |(s1 - r * r2) * p| ≤ D1 * (A + E) := by
      rw [abs_mul]
      exact mul_le_mul hs1 hpBound (abs_nonneg p) hD1_0
    have h2 : |(r * r2) * (p - pExact)| ≤ |r| * E := by
      rw [abs_mul]
      have hrr2 : |r * r2| ≤ |r| := by
        rw [abs_mul]
        simpa using mul_le_mul_of_nonneg_left hr2_1 hr0
      calc
        |r * r2| * |p - pExact| ≤ |r| * |p - pExact| :=
          mul_le_mul_of_nonneg_right hrr2 (abs_nonneg _)
        _ ≤ |r| * E := mul_le_mul_of_nonneg_left hp hr0
    calc
      |s1 * p - r * r2 * pExact|
          = |(s1 - r * r2) * p + (r * r2) * (p - pExact)| := by rw [hsplit]
      _ ≤ |(s1 - r * r2) * p| + |(r * r2) * (p - pExact)| := abs_add_le _ _
      _ ≤ D1 * (A + E) + |r| * E := add_le_add h1 h2
  have hs2 : |s2 - r * r2 * pExact| ≤ D2 := by
    have hsplit : s2 - r * r2 * pExact =
        (s2 - s1 * p) + (s1 * p - r * r2 * pExact) := by ring
    have hfirst : |s2 - s1 * p| ≤ u * (|r| + D1) * (A + E) := by
      calc
        |s2 - s1 * p| ≤ u * |s1 * p| := hs2_step
        _ = u * (|s1| * |p|) := by rw [abs_mul]
        _ ≤ u * ((|r| + D1) * (A + E)) := by
            exact mul_le_mul_of_nonneg_left
              (mul_le_mul hs1_abs hpBound (abs_nonneg p) (by linarith))
              hu
        _ = u * (|r| + D1) * (A + E) := by ring
    calc
      |s2 - r * r2 * pExact|
          = |(s2 - s1 * p) + (s1 * p - r * r2 * pExact)| := by rw [hsplit]
      _ ≤ |s2 - s1 * p| + |s1 * p - r * r2 * pExact| := abs_add_le _ _
      _ ≤ u * (|r| + D1) * (A + E) + (D1 * (A + E) + |r| * E) :=
          add_le_add hfirst hs2_cmp
      _ = D2 := by simp [D2]; ring
  have hfinal_step : |fl (r + s2) - (r + s2)| ≤ u * |r + s2| :=
    hfl (r + s2)
  have hfinal_abs : |r + s2| ≤ |r| + |r| * A + D2 := by
    calc
      |r + s2| ≤ |r| + |s2| := abs_add_le _ _
      _ = |r| + |(s2 - r * r2 * pExact) + (r * r2 * pExact)| := by ring_nf
      _ ≤ |r| + (|s2 - r * r2 * pExact| + |r * r2 * pExact|) :=
          add_le_add (le_refl _) (abs_add_le _ _)
      _ ≤ |r| + (D2 + |r| * A) := by
          apply add_le_add (le_refl _)
          apply add_le_add hs2
          have hrr2 : |r * r2| ≤ |r| := by
            rw [abs_mul]
            simpa using mul_le_mul_of_nonneg_left hr2_1 hr0
          calc
            |r * r2 * pExact| = |r * r2| * |pExact| := by rw [abs_mul]
            _ ≤ |r| * A :=
                mul_le_mul hrr2 hpA (abs_nonneg _) hr0
      _ = |r| + |r| * A + D2 := by ring
  have hcore : |fl (r + s2) - (r + r * r2 * pExact)| ≤
      u * (|r| + |r| * A + D2) + D2 := by
    have hsplit : fl (r + s2) - (r + r * r2 * pExact) =
        (fl (r + s2) - (r + s2)) + (s2 - r * r2 * pExact) := by ring
    calc
      |fl (r + s2) - (r + r * r2 * pExact)|
          = |(fl (r + s2) - (r + s2)) + (s2 - r * r2 * pExact)| := by rw [hsplit]
      _ ≤ |fl (r + s2) - (r + s2)| + |s2 - r * r2 * pExact| := abs_add_le _ _
      _ ≤ u * |r + s2| + D2 := add_le_add hfinal_step hs2
      _ ≤ u * (|r| + |r| * A + D2) + D2 := by
          apply add_le_add (mul_le_mul_of_nonneg_left hfinal_abs hu) (le_refl _)
  have heq : r + r * r2 * pExact = sinSmallR r := by
    rw [sinSmallR_eq_horner]
  have hboundEq : sinSmallFlErrorBound u r = u * (|r| + |r| * A + D2) + D2 := by
    simp [sinSmallFlErrorBound, R, A, L, B, E, D1, D2]
  calc
    |sinSmallFl fl r - sinSmallR r|
        = |fl (r + s2) - (r + r * r2 * pExact)| := by
            simp [sinSmallFl, s1, s2, p, r2', r2, heq]
    _ ≤ u * (|r| + |r| * A + D2) + D2 := hcore
    _ = sinSmallFlErrorBound u r := by rw [hboundEq]

theorem cosSmallFl_error (fl : ℝ → ℝ) (u r : ℝ)
    (hu : 0 ≤ u) (hfl : RoundNearest u fl) (hr : |r| ≤ 1) :
    |cosSmallFl fl r - cosSmallR r| ≤ cosSmallFlErrorBound u r := by
  set R : ℝ := 1 + u with hRdef
  let r2 : ℝ := r * r
  let r2' : ℝ := fl r2
  let pExact : ℝ := hornerR r2 cosPolyCoeffs
  let p : ℝ := hornerFlC fl r2' cosPolyCoeffs
  let A : ℝ := polyAbsBound R cosPolyCoeffs
  let L : ℝ := polyLip R cosPolyCoeffs
  let B : ℝ := hornerBudget u cosPolyCoeffs.length
  let E : ℝ := B * A + u * L
  let Qerr : ℝ := E + u * (R + 1) * (A + E)
  have hR0 : 0 ≤ R := by rw [hRdef]; linarith
  have hA0 : 0 ≤ A := polyAbsBound_nonneg R hR0 _
  have hL0 : 0 ≤ L := polyLip_nonneg R hR0 _
  have hB0 : 0 ≤ B := hornerBudget_nonneg u hu _
  have hE0 : 0 ≤ E := by
    change 0 ≤ B * A + u * L
    exact add_nonneg (mul_nonneg hB0 hA0) (mul_nonneg hu hL0)
  have hAE0 : 0 ≤ A + E := by linarith
  have hr0 : 0 ≤ |r| := abs_nonneg r
  have hr2_1 : |r2| ≤ 1 := by
    have h := mul_le_mul hr hr (abs_nonneg r) (by norm_num : (0 : ℝ) ≤ 1)
    simpa [r2, abs_mul] using h
  have hr2R : |r2| ≤ R := by
    rw [hRdef]; linarith
  have hr2diff : |r2' - r2| ≤ u * |r2| := hfl r2
  have hr2'R : |r2'| ≤ R := by
    have htri : |r2'| ≤ |r2| + |r2' - r2| := by
      simpa [sub_eq_add_neg, abs_neg] using abs_add_le r2 (r2' - r2)
    have hmul : u * |r2| ≤ u := by nlinarith [hu, hr2_1, abs_nonneg r2]
    rw [hRdef]
    linarith
  have hp : |p - pExact| ≤ E := by
    have h := hornerFlC_input_error fl u r2 r2' cosPolyCoeffs hu hfl hr2_1 hr2diff
    simpa [R, A, L, B, E, p, pExact] using h
  have hpA : |pExact| ≤ A :=
    hornerR_abs_le_polyAbsBound hR0 cosPolyCoeffs hr2R
  have hpBound : |p| ≤ A + E := by
    calc
      |p| = |(p - pExact) + pExact| := by ring_nf
      _ ≤ |p - pExact| + |pExact| := abs_add_le _ _
      _ ≤ E + A := add_le_add hp hpA
      _ = A + E := by ring
  let q : ℝ := fl (r2' * p)
  have hq_step : |q - r2' * p| ≤ u * |r2' * p| := hfl (r2' * p)
  have hq_diff : |r2' * p - r2 * pExact| ≤ u * (A + E) + E := by
    have hsplit : r2' * p - r2 * pExact =
        (r2' - r2) * p + r2 * (p - pExact) := by ring
    have h1 : |(r2' - r2) * p| ≤ u * (A + E) := by
      rw [abs_mul]
      calc
        |r2' - r2| * |p| ≤ (u * |r2|) * (A + E) :=
          mul_le_mul hr2diff hpBound (abs_nonneg p) (mul_nonneg hu (abs_nonneg r2))
        _ ≤ (u * 1) * (A + E) :=
            mul_le_mul_of_nonneg_right (mul_le_mul_of_nonneg_left hr2_1 hu) hAE0
        _ = u * (A + E) := by ring
    have h2 : |r2 * (p - pExact)| ≤ E := by
      rw [abs_mul]
      calc
        |r2| * |p - pExact| ≤ 1 * E :=
          mul_le_mul hr2_1 hp (abs_nonneg _) (by norm_num)
        _ = E := by ring
    calc
      |r2' * p - r2 * pExact|
          = |(r2' - r2) * p + r2 * (p - pExact)| := by rw [hsplit]
      _ ≤ |(r2' - r2) * p| + |r2 * (p - pExact)| := abs_add_le _ _
      _ ≤ u * (A + E) + E := add_le_add h1 h2
  have hq : |q - r2 * pExact| ≤ Qerr := by
    have hsplit : q - r2 * pExact =
        (q - r2' * p) + (r2' * p - r2 * pExact) := by ring
    have hfirst : |q - r2' * p| ≤ u * R * (A + E) := by
      calc
        |q - r2' * p| ≤ u * |r2' * p| := hq_step
        _ = u * (|r2'| * |p|) := by rw [abs_mul]
        _ ≤ u * (R * (A + E)) := by
            exact mul_le_mul_of_nonneg_left
              (mul_le_mul hr2'R hpBound (abs_nonneg p) hR0) hu
        _ = u * R * (A + E) := by ring
    calc
      |q - r2 * pExact|
          = |(q - r2' * p) + (r2' * p - r2 * pExact)| := by rw [hsplit]
      _ ≤ |q - r2' * p| + |r2' * p - r2 * pExact| := abs_add_le _ _
      _ ≤ u * R * (A + E) + (u * (A + E) + E) :=
          add_le_add hfirst hq_diff
      _ = Qerr := by simp [Qerr]; ring
  have hq_abs : |q - r2 * pExact| ≤ Qerr := hq
  have h1q : |1 + q| ≤ 1 + A + Qerr := by
    calc
      |1 + q| ≤ |1| + |q| := abs_add_le _ _
      _ = 1 + |q| := by rw [abs_one]
      _ = 1 + |(q - r2 * pExact) + (r2 * pExact)| := by ring_nf
      _ ≤ 1 + (|q - r2 * pExact| + |r2 * pExact|) :=
          add_le_add (le_refl _) (abs_add_le _ _)
      _ ≤ 1 + (Qerr + |r2| * A) := by
          apply add_le_add (le_refl _)
          apply add_le_add hq_abs
          rw [abs_mul]
          exact mul_le_mul_of_nonneg_left hpA (abs_nonneg r2)
      _ ≤ 1 + (Qerr + 1 * A) := by
          apply add_le_add (le_refl _)
          apply add_le_add (le_refl _)
          exact mul_le_mul_of_nonneg_right hr2_1 hA0
      _ = 1 + A + Qerr := by ring
  have hcore : |fl (1 + q) - (1 + r2 * pExact)| ≤
      u * (1 + A + Qerr) + Qerr := by
    have hsplit : fl (1 + q) - (1 + r2 * pExact) =
        (fl (1 + q) - (1 + q)) + (q - r2 * pExact) := by ring
    have hstep : |fl (1 + q) - (1 + q)| ≤ u * |1 + q| := hfl (1 + q)
    calc
      |fl (1 + q) - (1 + r2 * pExact)|
          = |(fl (1 + q) - (1 + q)) + (q - r2 * pExact)| := by rw [hsplit]
      _ ≤ |fl (1 + q) - (1 + q)| + |q - r2 * pExact| := abs_add_le _ _
      _ ≤ u * |1 + q| + Qerr := add_le_add hstep hq_abs
      _ ≤ u * (1 + A + Qerr) + Qerr :=
          add_le_add (mul_le_mul_of_nonneg_left h1q hu) (le_refl _)
  have heq : 1 + r2 * pExact = cosSmallR r := by
    rw [cosSmallR_eq_horner]
  have hboundEq : cosSmallFlErrorBound u r = u * (1 + A + Qerr) + Qerr := by
    simp [cosSmallFlErrorBound, R, A, L, B, E, Qerr]
  calc
    |cosSmallFl fl r - cosSmallR r|
        = |fl (1 + q) - (1 + r2 * pExact)| := by
            simp [cosSmallFl, q, p, r2', r2, heq]
    _ ≤ u * (1 + A + Qerr) + Qerr := hcore
    _ = cosSmallFlErrorBound u r := by rw [hboundEq]

theorem sinSmallR_lipschitz {x y : ℝ} (hx : |x| ≤ 1) (hy : |y| ≤ 1) :
    |sinSmallR x - sinSmallR y| ≤ |x - y| * polyLip 1 sinCoeffsR := by
  rw [sinSmallR_eq_horner_r, sinSmallR_eq_horner_r]
  exact hornerR_sub_le (by norm_num : (0 : ℝ) ≤ 1) sinCoeffsR hx hy

theorem cosSmallR_lipschitz {x y : ℝ} (hx : |x| ≤ 1) (hy : |y| ≤ 1) :
    |cosSmallR x - cosSmallR y| ≤ |x - y| * polyLip 1 cosCoeffsR := by
  rw [cosSmallR_eq_horner_r, cosSmallR_eq_horner_r]
  exact hornerR_sub_le (by norm_num : (0 : ℝ) ≤ 1) cosCoeffsR hx hy

/-- End-to-end abstract binary64 error bound for the Fourier spectral
    transcendental core: rounded Cody–Waite reduction, full rounded
    `sin_small`/`cos_small` operation chain, Taylor truncation, and quadrant
    selection, compared with exact `sin y`/`cos y`. -/
theorem codyWaite_sincosSmall_binary64_error (fl : ℝ → ℝ) (u y : ℝ) (q : ℤ)
    (hu : 0 ≤ u) (hfl : RoundNearest u fl)
    (hrI : |codyWaiteReduce y q| ≤ Real.pi / 4)
    (hrF : |codyWaiteReduceFl fl y (q : ℝ)| ≤ 1) :
    let rI := codyWaiteReduce y q
    let rF := codyWaiteReduceFl fl y (q : ℝ)
    let Rerr := u * (5 + 4 * u + u * u) *
      (|y| + |(q : ℝ)| * pio2Hi + |(q : ℝ)| * pio2Lo)
    let L := max (polyLip 1 sinCoeffsR) (polyLip 1 cosCoeffsR)
    let Bfl := max (sinSmallFlErrorBound u rF) (cosSmallFlErrorBound u rF)
    let Btotal :=
      |rI| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) +
        |(q : ℝ)| * ((3 : ℝ) / 10^21) + Rerr * L + Bfl
    |Real.sin y -
        (quadrantSinCosR q (sinSmallFl fl rF) (cosSmallFl fl rF)).1| ≤ Btotal ∧
    |Real.cos y -
        (quadrantSinCosR q (sinSmallFl fl rF) (cosSmallFl fl rF)).2| ≤ Btotal := by
  intro rI rF Rerr L Bfl Btotal
  have hIdeal := codyWaite_sincosSmall_error y q hrI
  have hIdeal' : |Real.sin y -
      (quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).1| ≤
        |rI| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) +
          |(q : ℝ)| * ((3 : ℝ) / 10^21) ∧
    |Real.cos y -
      (quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).2| ≤
        |rI| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) +
          |(q : ℝ)| * ((3 : ℝ) / 10^21) := by
    simpa [rI] using hIdeal
  have hRerr := codyWaiteReduceFl_error fl u y (q : ℝ) hu hfl
  have hRerrDiff : |rF - rI| ≤ Rerr := by
    simpa [rF, rI, Rerr, codyWaiteReduce] using hRerr
  have hRerr0 : 0 ≤ Rerr := by
    dsimp [Rerr]
    have hhi : 0 ≤ pio2Hi := by norm_num [pio2Hi]
    have hlo : 0 ≤ pio2Lo := by norm_num [pio2Lo]
    have h5 : 0 ≤ 5 + 4 * u + u * u := by nlinarith [sq_nonneg u, hu]
    have hsum : 0 ≤ |y| + |(q : ℝ)| * pio2Hi + |(q : ℝ)| * pio2Lo := by
      have h1 : 0 ≤ |(q : ℝ)| * pio2Hi := mul_nonneg (abs_nonneg _) hhi
      have h2 : 0 ≤ |(q : ℝ)| * pio2Lo := mul_nonneg (abs_nonneg _) hlo
      linarith [abs_nonneg y]
    exact mul_nonneg (mul_nonneg hu h5) hsum
  have hLsin0 : 0 ≤ polyLip 1 sinCoeffsR :=
    polyLip_nonneg 1 (by norm_num) _
  have hLcos0 : 0 ≤ polyLip 1 cosCoeffsR :=
    polyLip_nonneg 1 (by norm_num) _
  have hLsinLe : polyLip 1 sinCoeffsR ≤ L := le_max_left _ _
  have hLcosLe : polyLip 1 cosCoeffsR ≤ L := le_max_right _ _
  have hRI1 : |rI| ≤ 1 := by
    have hp := Real.pi_le_four
    have hpos := Real.pi_pos
    have hpi4 : Real.pi / 4 ≤ 1 := by linarith
    exact hrI.trans hpi4
  have hlipSin := sinSmallR_lipschitz hRI1 hrF
  have hlipCos := cosSmallR_lipschitz hRI1 hrF
  have hsinLipL : |sinSmallR rI - sinSmallR rF| ≤ Rerr * L := by
    calc
      |sinSmallR rI - sinSmallR rF|
          ≤ |rI - rF| * polyLip 1 sinCoeffsR := hlipSin
      _ = |rF - rI| * polyLip 1 sinCoeffsR := by rw [abs_sub_comm]
      _ ≤ Rerr * L :=
          mul_le_mul hRerrDiff hLsinLe hLsin0 hRerr0
  have hcosLipL : |cosSmallR rI - cosSmallR rF| ≤ Rerr * L := by
    calc
      |cosSmallR rI - cosSmallR rF|
          ≤ |rI - rF| * polyLip 1 cosCoeffsR := hlipCos
      _ = |rF - rI| * polyLip 1 cosCoeffsR := by rw [abs_sub_comm]
      _ ≤ Rerr * L :=
          mul_le_mul hRerrDiff hLcosLe hLcos0 hRerr0
  have hQuadLip := quadrant_abs_error_le q (sinSmallR rI) (cosSmallR rI)
    (sinSmallR rF) (cosSmallR rF) (Rerr * L) hsinLipL hcosLipL
  have hFlSin := sinSmallFl_error fl u rF hu hfl hrF
  have hFlCos := cosSmallFl_error fl u rF hu hfl hrF
  have hsinFlLe : |sinSmallR rF - sinSmallFl fl rF| ≤ Bfl := by
    calc
      |sinSmallR rF - sinSmallFl fl rF|
          = |sinSmallFl fl rF - sinSmallR rF| := abs_sub_comm _ _
      _ ≤ sinSmallFlErrorBound u rF := hFlSin
      _ ≤ Bfl := le_max_left _ _
  have hcosFlLe : |cosSmallR rF - cosSmallFl fl rF| ≤ Bfl := by
    calc
      |cosSmallR rF - cosSmallFl fl rF|
          = |cosSmallFl fl rF - cosSmallR rF| := abs_sub_comm _ _
      _ ≤ cosSmallFlErrorBound u rF := hFlCos
      _ ≤ Bfl := le_max_right _ _
  have hQuadFl := quadrant_abs_error_le q (sinSmallR rF) (cosSmallR rF)
    (sinSmallFl fl rF) (cosSmallFl fl rF) Bfl hsinFlLe hcosFlLe
  have htotalBound : |rI| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) +
        |(q : ℝ)| * ((3 : ℝ) / 10^21) + Rerr * L + Bfl = Btotal := rfl
  constructor
  · rw [← htotalBound]
    have hsplit : Real.sin y -
        (quadrantSinCosR q (sinSmallFl fl rF) (cosSmallFl fl rF)).1 =
        (Real.sin y -
          (quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).1) +
        ((quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).1 -
          (quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).1) +
        ((quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).1 -
          (quadrantSinCosR q (sinSmallFl fl rF) (cosSmallFl fl rF)).1) := by
      ring
    rw [hsplit]
    calc
      |(Real.sin y -
          (quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).1) +
        ((quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).1 -
          (quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).1) +
        ((quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).1 -
          (quadrantSinCosR q (sinSmallFl fl rF) (cosSmallFl fl rF)).1)|
          ≤ |(Real.sin y -
              (quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).1) +
            ((quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).1 -
              (quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).1)| +
            |(quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).1 -
              (quadrantSinCosR q (sinSmallFl fl rF) (cosSmallFl fl rF)).1| :=
              abs_add_le _ _
      _ ≤ (|Real.sin y -
              (quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).1| +
            |(quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).1 -
              (quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).1|) +
            |(quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).1 -
              (quadrantSinCosR q (sinSmallFl fl rF) (cosSmallFl fl rF)).1| :=
              add_le_add (abs_add_le _ _) (le_refl _)
      _ ≤ (|rI| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) +
            |(q : ℝ)| * ((3 : ℝ) / 10^21) + Rerr * L) + Bfl :=
              add_le_add (add_le_add hIdeal'.1 hQuadLip.1) hQuadFl.1
      _ = |rI| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) +
            |(q : ℝ)| * ((3 : ℝ) / 10^21) + Rerr * L + Bfl := by ring
  · rw [← htotalBound]
    have hsplit : Real.cos y -
        (quadrantSinCosR q (sinSmallFl fl rF) (cosSmallFl fl rF)).2 =
        (Real.cos y -
          (quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).2) +
        ((quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).2 -
          (quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).2) +
        ((quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).2 -
          (quadrantSinCosR q (sinSmallFl fl rF) (cosSmallFl fl rF)).2) := by
      ring
    rw [hsplit]
    calc
      |(Real.cos y -
          (quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).2) +
        ((quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).2 -
          (quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).2) +
        ((quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).2 -
          (quadrantSinCosR q (sinSmallFl fl rF) (cosSmallFl fl rF)).2)|
          ≤ |(Real.cos y -
              (quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).2) +
            ((quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).2 -
              (quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).2)| +
            |(quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).2 -
              (quadrantSinCosR q (sinSmallFl fl rF) (cosSmallFl fl rF)).2| :=
              abs_add_le _ _
      _ ≤ (|Real.cos y -
              (quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).2| +
            |(quadrantSinCosR q (sinSmallR rI) (cosSmallR rI)).2 -
              (quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).2|) +
            |(quadrantSinCosR q (sinSmallR rF) (cosSmallR rF)).2 -
              (quadrantSinCosR q (sinSmallFl fl rF) (cosSmallFl fl rF)).2| :=
              add_le_add (abs_add_le _ _) (le_refl _)
      _ ≤ (|rI| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) +
            |(q : ℝ)| * ((3 : ℝ) / 10^21) + Rerr * L) + Bfl :=
              add_le_add (add_le_add hIdeal'.2 hQuadLip.2) hQuadFl.2
      _ = |rI| ^ 16 * ((17 : ℝ) / ((Nat.factorial 16 : ℝ) * 16)) +
            |(q : ℝ)| * ((3 : ℝ) / 10^21) + Rerr * L + Bfl := by ring

/-! ## Executable `Float` Horner models for the C differential gate -/

def sinSmallF (r : Float) : Float :=
  let r2 := r * r
  let p := -1.0 / 1307674368000.0
  let p := 1.0 / 6227020800.0 + r2 * p
  let p := -1.0 / 39916800.0 + r2 * p
  let p := 1.0 / 362880.0 + r2 * p
  let p := -1.0 / 5040.0 + r2 * p
  let p := 1.0 / 120.0 + r2 * p
  let p := -1.0 / 6.0 + r2 * p
  r + r * r2 * p

def cosSmallF (r : Float) : Float :=
  let r2 := r * r
  let p := -1.0 / 87178291200.0
  let p := 1.0 / 479001600.0 + r2 * p
  let p := -1.0 / 3628800.0 + r2 * p
  let p := 1.0 / 40320.0 + r2 * p
  let p := -1.0 / 720.0 + r2 * p
  let p := 1.0 / 24.0 + r2 * p
  let p := -1.0 / 2.0 + r2 * p
  1.0 + r2 * p

def expPolyF (r : Float) : Float :=
  let p := 1.0 / 20922789888000.0
  let p := 1.0 / 1307674368000.0 + r * p
  let p := 1.0 / 87178291200.0 + r * p
  let p := 1.0 / 6227020800.0 + r * p
  let p := 1.0 / 479001600.0 + r * p
  let p := 1.0 / 39916800.0 + r * p
  let p := 1.0 / 3628800.0 + r * p
  let p := 1.0 / 362880.0 + r * p
  let p := 1.0 / 40320.0 + r * p
  let p := 1.0 / 5040.0 + r * p
  let p := 1.0 / 720.0 + r * p
  let p := 1.0 / 120.0 + r * p
  let p := 1.0 / 24.0 + r * p
  let p := 1.0 / 6.0 + r * p
  let p := 1.0 / 2.0 + r * p
  let p := 1.0 + r * p
  1.0 + r * p

/-- Binary64 Cody-Waite constants matching `EXR_MATH_I_PIO2_HI/LO`. -/
def pio2HiF : Float := 1.570796326794896558
def pio2LoF : Float := 6.123233995736766036e-17
def twoOverPiF : Float := 0.63661977236758134308

/-- Executable binary64 Cody-Waite range reduction (two-step subtraction, as
    in `exr_math_i_sincos64`). -/
def codyWaiteReduceF (x q : Float) : Float :=
  let r := x - q * pio2HiF
  r - q * pio2LoF

/-- Quadrant selection with `q mod 4`, matching the C switch on `q & 3`. -/
def quadrantSinCos (q : Int) (s c : Float) : Float × Float :=
  match q % 4 with
  | 0 => (s, c)
  | 1 => (c, -s)
  | 2 => (-s, -c)
  | _ => (-c, s)

/-- Executable binary64 Cody-Waite reduced argument from `exr_math_i_sincos64`. -/
def codyWaiteArgF (x : Float) : Float :=
  let qd := Float.floor (x * twoOverPiF + 0.5)
  let q := qd.toInt64.toInt
  codyWaiteReduceF x q.toFloat

/-- Executable binary64 model of `exr_math_i_sincos64` for finite in-range
    arguments (the int32 overflow guard is outside the vector domain). -/
def sincos64F (x : Float) : Float × Float :=
  let qd := Float.floor (x * twoOverPiF + 0.5)
  let q := qd.toInt64.toInt
  let r := codyWaiteReduceF x q.toFloat
  quadrantSinCos q (sinSmallF r) (cosSmallF r)

end Exr.SpectralTranscend
