/-
  TinyEXR - exact-real approximation of the accurate exponential kernel.

  The Horner polynomial matches the ideal rational coefficients in F32.lean.
  The bounds below concern exact real arithmetic, before binary64 coefficient
  rounding, range reduction, arithmetic rounding and binary32 conversion.

  Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Mathlib.Analysis.Complex.ExponentialBounds
import Mathlib.Tactic
import Exr.SpectralRound
open scoped BigOperators
namespace ExrMath

/-- Exact values of the two binary64 constants used for ln(2) reduction. -/
noncomputable def expLn2Hi : ℝ := 2977044471 / 4294967296
noncomputable def expLn2Lo : ℝ := 3691024475790907 / 19342813113834066795298816

theorem expLn2Hi_literal_bits :
    (6.93147180369123816490e-01 : Float).toBits = 0x3fe62e42fee00000 := by decide

theorem expLn2Lo_literal_bits :
    (1.90821492927058770002e-10 : Float).toBits = 0x3dea39ef35793c76 := by decide

theorem expLn2Hi_literal_value :
    Exr.SpectralRound.unpackedValue
      (6.93147180369123816490e-01 : Float).toModel.unpack = some expLn2Hi := by
  have hu : (6.93147180369123816490e-01 : Float).toModel.unpack =
      .finite .positive 6243314766446592 (-53) (by decide) := by rfl
  rw [hu]
  norm_num [Exr.SpectralRound.unpackedValue, Exr.SpectralRound.signValue,
    expLn2Hi, Real.rpow_intCast]

theorem expLn2Lo_literal_value :
    Exr.SpectralRound.unpackedValue
      (1.90821492927058770002e-10 : Float).toModel.unpack = some expLn2Lo := by
  have hu : (1.90821492927058770002e-10 : Float).toModel.unpack =
      .finite .positive 7382048951581814 (-85) (by decide) := by rfl
  rw [hu]
  norm_num [Exr.SpectralRound.unpackedValue, Exr.SpectralRound.signValue,
    expLn2Lo, Real.rpow_intCast]

set_option maxHeartbeats 0 in
/-- The split binary64 constants approximate ln(2) to better than 2e-26.
    The logarithm bound uses the convergent atanh series at 1/3. -/
theorem expLn2_split_error : |Real.log 2 - (expLn2Hi + expLn2Lo)| < 2 / 10^26 := by
  have h := Real.sum_range_sub_log_div_le (x := (1 / 3 : ℝ)) (by norm_num) 30
  have htwo : ((1 + (1 / 3 : ℝ)) / (1 - 1 / 3)) = 2 := by norm_num
  rw [htwo, abs_le] at h
  rw [abs_lt]
  norm_num [Finset.sum_range_succ] at h
  constructor <;> norm_num [expLn2Hi, expLn2Lo] <;> linarith

/-- The error from the split constants alone, before arithmetic rounding. -/
theorem expReduce_split_error (x k : ℝ) :
    |(x - k * expLn2Hi - k * expLn2Lo) - (x - k * Real.log 2)| ≤
      |k| * (2 / 10^26) := by
  have hid : (x - k * expLn2Hi - k * expLn2Lo) - (x - k * Real.log 2) =
      k * (Real.log 2 - (expLn2Hi + expLn2Lo)) := by ring
  rw [hid, abs_mul]
  exact mul_le_mul_of_nonneg_left (le_of_lt expLn2_split_error) (abs_nonneg k)

/-- Uniform split-constant error over the exponent range accepted by exp64. -/
theorem expReduce_split_error_bounded (x k : ℝ) (hk : |k| ≤ 1074) :
    |(x - k * expLn2Hi - k * expLn2Lo) - (x - k * Real.log 2)| ≤
      2148 / 10^26 := by
  calc
    _ ≤ |k| * (2 / 10^26) := expReduce_split_error x k
    _ ≤ 2148 / 10^26 := by nlinarith

/-- Two multiplications and two subtractions in the C range reduction,
    represented by a rounded-real operation. -/
noncomputable def expReduceRounded (fl : ℝ → ℝ) (x k : ℝ) : ℝ :=
  fl (fl (x - fl (k * expLn2Hi)) - fl (k * expLn2Lo))

/-- Error for the four rounded operations plus the split-constant error.
    The relative-error hypothesis does not cover IEEE underflow or prove the
    runtime bridge. -/
theorem expReduceRounded_error (fl : ℝ → ℝ) (x k : ℝ)
    (hfl : Exr.SpectralTranscend.RoundNearest Exr.SpectralTranscend.u64 fl)
    (hx : |x| ≤ 746) (hk : |k| ≤ 1074) :
    |expReduceRounded fl x k - (x - k * Real.log 2)| < 1 / 10^11 := by
  let u := Exr.SpectralTranscend.u64
  let p := fl (k * expLn2Hi)
  let q := fl (k * expLn2Lo)
  let s := fl (x - p)
  let r := fl (s - q)
  have hu : 0 ≤ u := by norm_num [u, Exr.SpectralTranscend.u64]
  have huSmall : u ≤ 1 / 10^15 := by norm_num [u, Exr.SpectralTranscend.u64]
  have hhi : |expLn2Hi| ≤ 1 := by norm_num [expLn2Hi]
  have hlo : |expLn2Lo| ≤ 1 := by norm_num [expLn2Lo]
  have hkh : |k * expLn2Hi| ≤ 1074 := by
    rw [abs_mul]
    nlinarith [mul_nonneg (abs_nonneg k) (sub_nonneg.mpr hhi)]
  have hkl : |k * expLn2Lo| ≤ 1074 := by
    rw [abs_mul]
    nlinarith [mul_nonneg (abs_nonneg k) (sub_nonneg.mpr hlo)]
  have hp : |p - k * expLn2Hi| ≤ 1074 * u := by
    have h := hfl (k * expLn2Hi)
    change |p - k * expLn2Hi| ≤ u * |k * expLn2Hi| at h
    nlinarith
  have hq : |q - k * expLn2Lo| ≤ 1074 * u := by
    have h := hfl (k * expLn2Lo)
    change |q - k * expLn2Lo| ≤ u * |k * expLn2Lo| at h
    nlinarith
  have hpabs : |p| ≤ 1075 := by
    have h := abs_sub_le p (k * expLn2Hi) 0
    simp only [sub_zero] at h
    linarith
  have hqabs : |q| ≤ 1075 := by
    have h := abs_sub_le q (k * expLn2Lo) 0
    simp only [sub_zero] at h
    linarith
  have hxin : |x - p| ≤ 1821 := by
    have h := abs_sub x p
    linarith
  have hs : |s - (x - p)| ≤ 1821 * u := by
    have h := hfl (x - p)
    change |s - (x - p)| ≤ u * |x - p| at h
    nlinarith
  have hsabs : |s| ≤ 1822 := by
    have h := abs_sub_le s (x - p) 0
    simp only [sub_zero] at h
    linarith
  have hrin : |s - q| ≤ 2897 := by
    have h := abs_sub s q
    linarith
  have hr : |r - (s - q)| ≤ 2897 * u := by
    have h := hfl (s - q)
    change |r - (s - q)| ≤ u * |s - q| at h
    nlinarith
  have hconst := expReduce_split_error_bounded x k hk
  have hsum : |r - (x - k * Real.log 2)| ≤
      |r - (s - q)| + |s - (x - p)| + |p - k * expLn2Hi| +
      |q - k * expLn2Lo| +
      |(x - k * expLn2Hi - k * expLn2Lo) - (x - k * Real.log 2)| := by
    calc
      _ = |(r - (s - q)) + (s - (x - p)) - (p - k * expLn2Hi) -
            (q - k * expLn2Lo) +
            ((x - k * expLn2Hi - k * expLn2Lo) - (x - k * Real.log 2))| := by
              congr 1; ring
      _ ≤ _ := by
        have h1 := abs_add_le (r - (s - q) + (s - (x - p)) - (p - k * expLn2Hi) -
          (q - k * expLn2Lo))
          ((x - k * expLn2Hi - k * expLn2Lo) - (x - k * Real.log 2))
        have h2 := abs_sub (r - (s - q) + (s - (x - p)) - (p - k * expLn2Hi))
          (q - k * expLn2Lo)
        have h3 := abs_sub (r - (s - q) + (s - (x - p))) (p - k * expLn2Hi)
        have h4 := abs_add_le (r - (s - q)) (s - (x - p))
        linarith
  change |r - (x - k * Real.log 2)| < 1 / 10^11
  linarith

noncomputable def expPolyReal (x : ℝ) : ℝ :=
  ∑ m ∈ Finset.range 17, x ^ m / m.factorial

/-- The exact-real counterpart of the degree-16 Horner polynomial. -/
noncomputable def expPolyHorner (x : ℝ) : ℝ :=
  1 + x * (1 + x * (1/2 + x * (1/6 + x * (1/24 + x * (1/120 +
  x * (1/720 + x * (1/5040 + x * (1/40320 + x * (1/362880 +
  x * (1/3628800 + x * (1/39916800 + x * (1/479001600 +
  x * (1/6227020800 + x * (1/87178291200 + x * (1/1307674368000 +
  x * (1/20922789888000))))))))))))))))

theorem expPolyReal_eq_horner (x : ℝ) : expPolyReal x = expPolyHorner x := by
  simp [expPolyReal, expPolyHorner, Finset.sum_range_succ, Nat.factorial]
  ring

theorem expPolyReal_bound (x : ℝ) (hx : |x| ≤ 1 / 2) :
    |Real.exp x - expPolyReal x| < 1 / 10^19 := by
  have h := Real.exp_bound (x := x) (n := 17) (by linarith : |x| ≤ 1) (by decide)
  change |Real.exp x - expPolyReal x| ≤ |x| ^ 17 * ((18 : ℝ) / ((Nat.factorial 17 : ℕ) * 17)) at h
  have hp : |x| ^ 17 ≤ (1 / 2 : ℝ)^17 := by gcongr
  calc
    |Real.exp x - expPolyReal x| ≤ |x| ^ 17 * ((18 : ℝ) / ((Nat.factorial 17 : ℕ) * 17)) := h
    _ ≤ (1 / 2 : ℝ)^17 * ((18 : ℝ) / ((Nat.factorial 17 : ℕ) * 17)) := by gcongr
    _ < 1 / 10^19 := by norm_num
theorem expPolyHorner_bound (x : ℝ) (hx : |x| ≤ 1 / 2) :
    |Real.exp x - expPolyHorner x| < 1 / 10^19 := by
  rw [← expPolyReal_eq_horner]
  exact expPolyReal_bound x hx

/-- The ideal Cody–Waite residual is at most half of log 2. -/
theorem expPolyHorner_reduced_bound (x : ℝ) (hx : |x| ≤ Real.log 2 / 2) :
    |Real.exp x - expPolyHorner x| < 1 / 10^22 := by
  have hx' : |x| ≤ 7 / 20 := by linarith [Real.log_two_lt_d9]
  have hx1 : |x| ≤ 1 := by linarith
  have h := Real.exp_bound (x := x) (n := 17) hx1 (by decide)
  change |Real.exp x - expPolyReal x| ≤ |x| ^ 17 * ((18 : ℝ) / ((Nat.factorial 17 : ℕ) * 17)) at h
  rw [← expPolyReal_eq_horner]
  calc
    |Real.exp x - expPolyReal x| ≤ |x| ^ 17 * ((18 : ℝ) / ((Nat.factorial 17 : ℕ) * 17)) := h
    _ ≤ (7 / 20 : ℝ)^17 * ((18 : ℝ) / ((Nat.factorial 17 : ℕ) * 17)) := by gcongr
    _ < 1 / 10^22 := by norm_num

/-- An independently established bound for a rounded implementation composes
    with the analytic remainder. This theorem assumes that rounding bound;
    it does not establish one for the binary64 implementation. -/
theorem expPolyHorner_with_rounding (x computed ε : ℝ)
    (hx : |x| ≤ Real.log 2 / 2)
    (hround : |computed - expPolyHorner x| ≤ ε) :
    |computed - Real.exp x| < ε + 1 / 10^22 := by
  have h := expPolyHorner_reduced_bound x hx
  have htriangle := abs_sub_le computed (expPolyHorner x) (Real.exp x)
  rw [abs_sub_comm (expPolyHorner x) (Real.exp x)] at htriangle
  linarith

noncomputable def hornerExact (x seed : ℝ) (terms : List (ℝ × ℝ)) : ℝ :=
  terms.foldl (fun a p => p.1 + x * a) seed

noncomputable def hornerPerturbed (x seed : ℝ) (terms : List (ℝ × ℝ)) : ℝ :=
  terms.foldl (fun a p => p.1 + x * a + p.2) seed

theorem hornerPerturbed_bound (x ε a b : ℝ) (terms : List (ℝ × ℝ))
    (hx : |x| ≤ 1 / 2) (hstart : |a - b| ≤ 2 * ε)
    (hterms : ∀ p ∈ terms, |p.2| ≤ ε) :
    |hornerPerturbed x a terms - hornerExact x b terms| ≤ 2 * ε := by
  induction terms generalizing a b with
  | nil => simpa [hornerPerturbed, hornerExact] using hstart
  | cons p rest ih =>
    have hp : |p.2| ≤ ε := hterms p (by simp)
    have hrest : ∀ q ∈ rest, |q.2| ≤ ε := by
      intro q hq
      exact hterms q (by simp [hq])
    have product : |x| * |a-b| ≤ (1/2 : ℝ) * (2*ε) :=
      mul_le_mul hx hstart (abs_nonneg _) (by norm_num)
    have step : |(p.1 + x*a + p.2) - (p.1 + x*b)| ≤ 2*ε := by
      have ident : (p.1 + x*a + p.2) - (p.1 + x*b) = x*(a-b) + p.2 := by ring
      rw [ident]
      have tri := abs_add_le (x*(a-b)) p.2
      rw [abs_mul] at tri
      linarith
    simpa [hornerPerturbed, hornerExact] using ih (p.1 + x*a + p.2) (p.1 + x*b) step hrest
/-- Compose the analytic remainder with an abstract per-stage error budget. -/
theorem expHorner_with_stage_errors (x ε seed : ℝ) (terms : List (ℝ × ℝ))
    (hx : |x| ≤ Real.log 2 / 2) (hε : 0 ≤ ε)
    (hterms : ∀ p ∈ terms, |p.2| ≤ ε)
    (hpoly : hornerExact x seed terms = expPolyHorner x) :
    |hornerPerturbed x seed terms - Real.exp x| < 2 * ε + 1 / 10^22 := by
  have hx' : |x| ≤ 1 / 2 := by linarith [Real.log_two_lt_d9]
  have hstart : |seed - seed| ≤ 2 * ε := by simp; linarith
  have hround := hornerPerturbed_bound x ε seed seed terms hx' hstart hterms
  rw [hpoly] at hround
  exact expPolyHorner_with_rounding x (hornerPerturbed x seed terms) (2 * ε) hx hround

/-- The independently developed spectral polynomial is the same degree-16
    exponential polynomial. -/
theorem expPolyHorner_eq_spectral (x : ℝ) :
    expPolyHorner x = Exr.SpectralTranscend.expPolyR x := by
  unfold expPolyHorner Exr.SpectralTranscend.expPolyR
  ring

/-- Any rounded-real Horner computation satisfying the relative-error law,
    including one with a different tie rule, has this analytic bound. -/
theorem expPoly_nearest_error (fl : ℝ → ℝ) (x : ℝ)
    (hfl : Exr.SpectralTranscend.RoundNearest Exr.SpectralTranscend.u64 fl)
    (hx : |x| ≤ Real.log 2 / 2) :
    |Exr.SpectralTranscend.hornerFlC fl x
        Exr.SpectralTranscend.expPolyCoeffs - Real.exp x| <
      Exr.SpectralTranscend.hornerBudget Exr.SpectralTranscend.u64
        Exr.SpectralTranscend.expPolyCoeffs.length *
        Exr.SpectralTranscend.absHorner x Exr.SpectralTranscend.expPolyCoeffs +
      1 / 10^22 := by
  have hround := Exr.SpectralTranscend.expPolyR_fl_error
    fl Exr.SpectralTranscend.u64 x
    (by unfold Exr.SpectralTranscend.u64; positivity)
    hfl
  rw [← expPolyHorner_eq_spectral] at hround
  exact expPolyHorner_with_rounding _ _ _ hx hround

/-- Specialization to the existing ideal binary64 rounding model. -/
theorem expPoly_idealBinary64_error (x : ℝ)
    (hx : |x| ≤ Real.log 2 / 2) :
    |Exr.SpectralTranscend.hornerFlC Exr.SpectralRound.roundBinary64 x
        Exr.SpectralTranscend.expPolyCoeffs - Real.exp x| <
      Exr.SpectralTranscend.hornerBudget Exr.SpectralTranscend.u64
        Exr.SpectralTranscend.expPolyCoeffs.length *
        Exr.SpectralTranscend.absHorner x Exr.SpectralTranscend.expPolyCoeffs +
      1 / 10^22 :=
  expPoly_nearest_error _ x Exr.SpectralRound.roundBinary64_roundNearest hx

/-- A uniform bound on the absolute-coefficient polynomial on the reduced
    interval. -/
theorem expPoly_absHorner_le_two (x : ℝ) (hx : |x| ≤ 1 / 2) :
    Exr.SpectralTranscend.absHorner x Exr.SpectralTranscend.expPolyCoeffs ≤ 2 := by
  have hmono : Exr.SpectralTranscend.absHorner x Exr.SpectralTranscend.expPolyCoeffs ≤
      Exr.SpectralTranscend.absHorner (1 / 2) Exr.SpectralTranscend.expPolyCoeffs := by
    simp only [Exr.SpectralTranscend.absHorner, Exr.SpectralTranscend.expPolyCoeffs,
      Exr.SpectralTranscend.hornerR, List.map_cons, List.map_nil,
      List.foldr_cons, List.foldr_nil]
    have hx0 : 0 ≤ |x| := abs_nonneg x
    generalize h : |x| = z at *
    simp only [abs_of_nonneg (show (0 : ℝ) ≤ 1 / 2 by norm_num)]
    gcongr
  have hconst : Exr.SpectralTranscend.absHorner (1 / 2)
      Exr.SpectralTranscend.expPolyCoeffs ≤ 2 := by
    norm_num [Exr.SpectralTranscend.absHorner, Exr.SpectralTranscend.expPolyCoeffs,
      Exr.SpectralTranscend.hornerR]
  exact le_trans hmono hconst

/-- Explicit uniform error for any rounded-real polynomial satisfying the
    relative-error law. IEEE underflow and runtime correspondence remain
    separate obligations. -/
theorem expPoly_nearest_error_const (fl : ℝ → ℝ) (x : ℝ)
    (hfl : Exr.SpectralTranscend.RoundNearest Exr.SpectralTranscend.u64 fl)
    (hx : |x| ≤ Real.log 2 / 2) :
    |Exr.SpectralTranscend.hornerFlC fl x
        Exr.SpectralTranscend.expPolyCoeffs - Real.exp x| < 1 / 10^14 := by
  have hx' : |x| ≤ 1 / 2 := by linarith [Real.log_two_lt_d9]
  have hA := expPoly_absHorner_le_two x hx'
  have hb0 : 0 ≤ Exr.SpectralTranscend.hornerBudget Exr.SpectralTranscend.u64
      Exr.SpectralTranscend.expPolyCoeffs.length := by
    norm_num [Exr.SpectralTranscend.expPolyCoeffs, Exr.SpectralTranscend.hornerBudget,
      Exr.SpectralTranscend.u64]
  have hb : Exr.SpectralTranscend.hornerBudget Exr.SpectralTranscend.u64
      Exr.SpectralTranscend.expPolyCoeffs.length < 4 / 10^15 := by
    norm_num [Exr.SpectralTranscend.expPolyCoeffs, Exr.SpectralTranscend.hornerBudget,
      Exr.SpectralTranscend.u64]
  have hm := mul_le_mul_of_nonneg_left hA hb0
  have he := expPoly_nearest_error fl x hfl hx
  linarith

theorem expPoly_idealBinary64_error_const (x : ℝ)
    (hx : |x| ≤ Real.log 2 / 2) :
    |Exr.SpectralTranscend.hornerFlC Exr.SpectralRound.roundBinary64 x
        Exr.SpectralTranscend.expPolyCoeffs - Real.exp x| < 1 / 10^14 :=
  expPoly_nearest_error_const _ x Exr.SpectralRound.roundBinary64_roundNearest hx

/-- Relative error survives exact positive rescaling, as used by the
    exponential's power-of-two reconstruction. It does not model a rounded
    scaling operation or binary32 narrowing. -/
theorem expPoly_nearest_scaled_error (fl : ℝ → ℝ) (x scale : ℝ)
    (hfl : Exr.SpectralTranscend.RoundNearest Exr.SpectralTranscend.u64 fl)
    (hx : |x| ≤ Real.log 2 / 2) (hs : 0 < scale) :
    |scale * Exr.SpectralTranscend.hornerFlC fl x
        Exr.SpectralTranscend.expPolyCoeffs - scale * Real.exp x| <
      (2 / 10^14) * |scale * Real.exp x| := by
  have hx' : |x| ≤ 1 / 2 := by linarith [Real.log_two_lt_d9]
  have hlow : (1 / 2 : ℝ) ≤ Real.exp x := by
    have hl := (abs_le.mp hx').1
    have he := Real.add_one_le_exp x
    linarith
  have herr := expPoly_nearest_error_const fl x hfl hx
  have hrel : |Exr.SpectralTranscend.hornerFlC fl x
        Exr.SpectralTranscend.expPolyCoeffs - Real.exp x| <
      (2 / 10^14) * Real.exp x := by linarith
  rw [← mul_sub, abs_mul, abs_of_pos hs,
    abs_of_pos (mul_pos hs (Real.exp_pos x))]
  nlinarith

theorem expPoly_idealBinary64_scaled_error (x scale : ℝ)
    (hx : |x| ≤ Real.log 2 / 2) (hs : 0 < scale) :
    |scale * Exr.SpectralTranscend.hornerFlC Exr.SpectralRound.roundBinary64 x
        Exr.SpectralTranscend.expPolyCoeffs - scale * Real.exp x| <
      (2 / 10^14) * |scale * Real.exp x| :=
  expPoly_nearest_scaled_error _ x scale Exr.SpectralRound.roundBinary64_roundNearest hx hs

end ExrMath
