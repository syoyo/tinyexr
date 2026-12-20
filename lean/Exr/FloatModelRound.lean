/-
  TinyEXR - Float.Model extended-mantissa rounding lemma for the Fourier
  binary64 error bridge.

  Lean's `Float.Model.UnpackedFloat.ExtendedMantissa` shifts a significand to
  the target binary64 exponent, tracking a round bit and sticky bit.  This
  module proves that the accuracy classification matches the exact residual
  relative to half an ULP for every mantissa and shift, and that the resulting
  nearest-even `roundedMantissa` is within `1/2` ULP of the exact value
  `m / 2^n`.  On top of that core, the module proves finite mul/add/sub
  value/error bounds, arbitrary-accuracy `roundWithAccuracy` value/error
  bounds, and the finite division path (including the zero-mantissa
  underflow/tie branch) via `divCore`; remaining work is the packed
  `Float.Model` sign/zero/infinity/NaN composition into ideal `roundBinary64`
  operation semantics.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Mathlib.Tactic
import Exr.SpectralRound

open Float.Model
open Float.Model.UnpackedFloat
open Exr.SpectralRound

namespace Exr.FloatModelRound

private def shiftExact (m : Nat) : Nat → ExtendedMantissa
  | 0 => ExtendedMantissa.ofMantissaAndAccuracy m .exact
  | n + 1 => ExtendedMantissa.shiftRightOne (shiftExact m n)

private theorem mod2_ne_zero_iff_eq_one (x : Nat) :
    (x % 2 != 0) = (x % 2 == 1) := by
  have hlt : x % 2 < 2 := Nat.mod_lt x (by decide)
  interval_cases h : x % 2 <;> simp

private theorem bool_or_modbits (q r k : Nat) :
    ((q % 2 == 1) || (r != 0)) = ((q % 2 * 2 ^ k + r) != 0) := by
  have hq : q % 2 < 2 := Nat.mod_lt q (by decide)
  interval_cases h : q % 2 <;> simp

private theorem mod_two_pow_succ (m k : Nat) :
    m % 2 ^ (k + 1) = (m / 2 ^ k) % 2 * 2 ^ k + m % 2 ^ k := by
  have hmod := Nat.div_add_mod m (2 ^ k)
  have hq := Nat.div_add_mod (m / 2 ^ k) 2
  have hp : 2 ^ (k + 1) = 2 ^ k * 2 := by rw [pow_succ]
  have hq' : m / 2 ^ k = 2 * (m / 2 ^ k / 2) + (m / 2 ^ k) % 2 := by
    have := hq
    ring_nf at this ⊢
    omega
  have hdm : m / 2 ^ k * 2 ^ k + m % 2 ^ k = m := by
    rw [Nat.mul_comm]; exact hmod
  have h2 : m = m / 2 ^ (k + 1) * 2 ^ (k + 1) +
      ((m / 2 ^ k) % 2 * 2 ^ k + m % 2 ^ k) := by
    calc m = m / 2 ^ k * 2 ^ k + m % 2 ^ k := hdm.symm
      _ = (2 * (m / 2 ^ k / 2) + (m / 2 ^ k) % 2) * 2 ^ k + m % 2 ^ k := by rw [← hq']
      _ = m / 2 ^ (k + 1) * 2 ^ (k + 1) +
            ((m / 2 ^ k) % 2 * 2 ^ k + m % 2 ^ k) := by
          have hdiv2 : m / 2 ^ k / 2 = m / 2 ^ (k + 1) := by
            rw [Nat.div_div_eq_div_mul]
            rw [pow_succ]
          rw [hdiv2, hp]
          ring
  have hlt1 : m % 2 ^ k < 2 ^ k := Nat.mod_lt _ (Nat.two_pow_pos k)
  have hlt2 : (m / 2 ^ k) % 2 < 2 := Nat.mod_lt _ (by decide)
  have hpowpos : 0 < 2 ^ k := Nat.two_pow_pos k
  have hlow : (m / 2 ^ k) % 2 * 2 ^ k + m % 2 ^ k < 2 ^ (k + 1) := by
    have hp : 2 ^ (k + 1) = 2 ^ k * 2 := by rw [pow_succ]
    rw [hp]
    nlinarith
  calc m % 2 ^ (k + 1)
      = (m / 2 ^ (k + 1) * 2 ^ (k + 1) +
          ((m / 2 ^ k) % 2 * 2 ^ k + m % 2 ^ k)) % 2 ^ (k + 1) := by
            rw [← h2]
      _ = ((m / 2 ^ k) % 2 * 2 ^ k + m % 2 ^ k) % 2 ^ (k + 1) := by
            have hL : (m / 2 ^ (k + 1) * 2 ^ (k + 1) +
                ((m / 2 ^ k) % 2 * 2 ^ k + m % 2 ^ k)) =
                (((m / 2 ^ k) % 2 * 2 ^ k + m % 2 ^ k) +
                  2 ^ (k + 1) * (m / 2 ^ (k + 1))) := by
              rw [Nat.mul_comm (m / 2 ^ (k + 1)) (2 ^ (k + 1))]
              rw [Nat.add_comm]
            rw [hL, Nat.add_mul_mod_self_left]
      _ = (m / 2 ^ k) % 2 * 2 ^ k + m % 2 ^ k := Nat.mod_eq_of_lt hlow

private theorem shiftExact_eq (m n : Nat) :
    (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> n) = shiftExact m n := by
  induction n with
  | zero =>
      change Nat.repeat ExtendedMantissa.shiftRightOne 0
        (ExtendedMantissa.ofMantissaAndAccuracy m .exact) =
        ExtendedMantissa.ofMantissaAndAccuracy m .exact
      simp [Nat.repeat]
  | succ n ih =>
      change ExtendedMantissa.shiftRightOne
        (Nat.repeat ExtendedMantissa.shiftRightOne n
          (ExtendedMantissa.ofMantissaAndAccuracy m .exact)) = _
      have hrepeat : Nat.repeat ExtendedMantissa.shiftRightOne n
          (ExtendedMantissa.ofMantissaAndAccuracy m .exact) =
          (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> n) := rfl
      rw [hrepeat, ih]
      rfl

private theorem shiftExact_mantissa (m : Nat) :
    ∀ n, (shiftExact m n).mantissa = m / 2 ^ n
  | 0 => by simp [shiftExact, ExtendedMantissa.ofMantissaAndAccuracy]
  | n + 1 => by
      change (ExtendedMantissa.shiftRightOne (shiftExact m n)).mantissa = _
      simp only [ExtendedMantissa.shiftRightOne]
      rw [shiftExact_mantissa m n]
      rw [Nat.div_div_eq_div_mul, pow_succ]

private theorem shiftExact_bits (m : Nat) :
    ∀ k, (shiftExact m (k + 1)).roundBit = ((m / 2 ^ k) % 2 == 1) ∧
         (shiftExact m (k + 1)).stickyBit = (m % 2 ^ k != 0)
  | 0 => by
      change (ExtendedMantissa.shiftRightOne
        (ExtendedMantissa.ofMantissaAndAccuracy m .exact)).roundBit = _ ∧
        (ExtendedMantissa.shiftRightOne
        (ExtendedMantissa.ofMantissaAndAccuracy m .exact)).stickyBit = _
      simp only [ExtendedMantissa.shiftRightOne,
                 ExtendedMantissa.ofMantissaAndAccuracy]
      constructor
      · simp
      · simp [Nat.mod_one]
  | k + 1 => by
      rcases shiftExact_bits m k with ⟨hb, hs⟩
      change (ExtendedMantissa.shiftRightOne
        (shiftExact m (k + 1))).roundBit = _ ∧
        (ExtendedMantissa.shiftRightOne
        (shiftExact m (k + 1))).stickyBit = _
      simp only [ExtendedMantissa.shiftRightOne]
      constructor
      · rw [shiftExact_mantissa m (k + 1)]
        exact mod2_ne_zero_iff_eq_one (m / 2 ^ (k + 1))
      · rw [hb, hs, mod_two_pow_succ m k]
        exact bool_or_modbits (m / 2 ^ k) (m % 2 ^ k) k

private theorem shiftExact_accuracy (m : Nat) :
    ∀ n, let em := shiftExact m n
         let r := m % 2 ^ n
         (em.accuracy = .exact ↔ r = 0) ∧
         (em.accuracy = .inexact .lt ↔ 0 < r ∧ 2 * r < 2 ^ n) ∧
         (em.accuracy = .inexact .eq ↔ 2 * r = 2 ^ n) ∧
         (em.accuracy = .inexact .gt ↔ 2 ^ n < 2 * r)
  | 0 => by
      simp [shiftExact, ExtendedMantissa.ofMantissaAndAccuracy,
            ExtendedMantissa.accuracy, Nat.mod_one]
  | k + 1 => by
      dsimp only
      set q := m / 2 ^ k
      set rem := m % 2 ^ k
      set P := 2 ^ k
      have hP : 0 < P := Nat.two_pow_pos k
      have hremlt : rem < P := Nat.mod_lt _ hP
      have hqlt : q % 2 < 2 := Nat.mod_lt _ (by decide)
      have hr : m % 2 ^ (k + 1) = q % 2 * P + rem := by
        simpa [q, rem, P] using mod_two_pow_succ m k
      rcases shiftExact_bits m k with ⟨hb, hs⟩
      have hb' : (shiftExact m (k + 1)).roundBit = (q % 2 == 1) := by
        simpa [q] using hb
      have hs' : (shiftExact m (k + 1)).stickyBit = (rem != 0) := by
        simpa [rem] using hs
      have hacc : (shiftExact m (k + 1)).accuracy =
          match (shiftExact m (k + 1)).roundBit,
                (shiftExact m (k + 1)).stickyBit with
          | false, false => .exact
          | false, true => .inexact .lt
          | true, false => .inexact .eq
          | true, true => .inexact .gt := by
        cases shiftExact m (k + 1) with
        | mk mant rb sb => cases rb <;> cases sb <;> rfl
      rw [hacc, hb', hs', hr]
      have hpowP : 2 ^ (k + 1) = 2 * P := by
        rw [show P = 2 ^ k from rfl, pow_succ]; ring
      interval_cases hqm : q % 2
      · have hbq : (q % 2 == 1) = false := by rw [hqm]; decide
        by_cases hrem : rem = 0
        · have hne : (rem != 0) = false := by simp [hrem]
          simp [hrem, hpowP, hP]; omega
        · have hne : (rem != 0) = true := by simp [hrem]
          simp [hne, hrem, hpowP, hremlt]; omega
      · have hbq : (q % 2 == 1) = true := by rw [hqm]; decide
        by_cases hrem : rem = 0
        · have hne : (rem != 0) = false := by simp [hrem]
          simp [hrem, hpowP, hP]; omega
        · have hne : (rem != 0) = true := by simp [hrem]
          simp [hne, hrem, hpowP, hP]; omega

private theorem shiftExact_mod_lt (m n : Nat) : m % 2 ^ n < 2 ^ n :=
  Nat.mod_lt _ (Nat.two_pow_pos n)

/-- The nearest-even rounding of `m` by `n` binary shifts in `ExtendedMantissa`
    is within half a unit in the last place of the exact shifted value. -/
private theorem shiftExact_roundedMantissa_error (m n : Nat) :
    |(((shiftExact m n).roundedMantissa : Nat) : ℝ) - (m : ℝ) / 2 ^ n| ≤ 1 / 2 := by
  set em := shiftExact m n
  set q := m / 2 ^ n
  set r := m % 2 ^ n
  set P : Nat := 2 ^ n
  have hP : 0 < P := Nat.two_pow_pos n
  have hPcast : (P : ℝ) = (2 : ℝ) ^ n := by simp [P, Nat.cast_pow]
  have hq : em.mantissa = q := by
    simpa [em, q] using shiftExact_mantissa m n
  have hrlt : r < P := by simpa [r, P] using shiftExact_mod_lt m n
  have hmd : m = q * P + r := by
    have h := Nat.div_add_mod m P
    rw [Nat.mul_comm] at h
    exact h.symm
  have hmcast : (m : ℝ) = (q : ℝ) * (P : ℝ) + (r : ℝ) := by
    exact_mod_cast hmd
  have hPposR : (0 : ℝ) < (P : ℝ) := by exact_mod_cast hP
  have hqexpr : (q : ℝ) + (r : ℝ) / (P : ℝ) = (m : ℝ) / 2 ^ n := by
    rw [← hPcast]
    field_simp [ne_of_gt hPposR]
    exact hmcast.symm
  have hrltR : (r : ℝ) < (P : ℝ) := by exact_mod_cast hrlt
  have hspec := shiftExact_accuracy m n
  unfold ExtendedMantissa.roundedMantissa
  cases hacc : em.accuracy with
  | exact =>
      have hrz : r = 0 := (hspec.1).mp hacc
      have hround : Accuracy.roundToNearestEven em.mantissa .exact = q := by
        rw [hq]; rfl
      rw [hround, ← hqexpr, hrz]
      simp
  | inexact ord =>
      cases ord with
      | lt =>
          have hc := (hspec.2.1).mp hacc
          have hrpos : (0 : ℝ) < (r : ℝ) := by exact_mod_cast hc.1
          have hhalf : 2 * (r : ℝ) < (P : ℝ) := by exact_mod_cast hc.2
          have hround : Accuracy.roundToNearestEven em.mantissa
              (.inexact .lt) = q := by
            rw [hq]; rfl
          rw [hround, ← hqexpr]
          have hdiff : (q : ℝ) - ((q : ℝ) + (r : ℝ) / (P : ℝ)) =
              -((r : ℝ) / (P : ℝ)) := by ring
          rw [hdiff, abs_neg, abs_of_nonneg (div_nonneg hrpos.le hPposR.le)]
          rw [div_le_iff₀ hPposR]
          linarith
      | eq =>
          have hc := (hspec.2.2.1).mp hacc
          have heq : (r : ℝ) / (P : ℝ) = 1 / 2 := by
            have hcast : 2 * (r : ℝ) = (P : ℝ) := by exact_mod_cast hc
            field_simp [ne_of_gt hPposR]
            linarith
          have hround : Accuracy.roundToNearestEven em.mantissa
              (.inexact .eq) = q + q % 2 := by
            rw [hq]; rfl
          rw [hround, ← hqexpr]
          by_cases hpar : q % 2 = 0
          · have hq2 : q + q % 2 = q := by omega
            rw [hq2]
            have hdiff : (q : ℝ) - ((q : ℝ) + (r : ℝ) / (P : ℝ)) =
                -((r : ℝ) / (P : ℝ)) := by ring
            rw [hdiff, abs_neg, abs_of_nonneg (div_nonneg (Nat.cast_nonneg r) hPposR.le), heq]
          · have hq2 : q + q % 2 = q + 1 := by omega
            rw [hq2]
            push_cast
            have hdiff : ((q : ℝ) + 1) - ((q : ℝ) + (r : ℝ) / (P : ℝ)) =
                1 - (r : ℝ) / (P : ℝ) := by ring
            rw [hdiff, heq]
            norm_num
      | gt =>
          have hc := (hspec.2.2.2).mp hacc
          have hhalf : (P : ℝ) < 2 * (r : ℝ) := by exact_mod_cast hc
          have hround : Accuracy.roundToNearestEven em.mantissa
              (.inexact .gt) = q + 1 := by
            rw [hq]; rfl
          rw [hround, ← hqexpr]
          push_cast
          have hdiff : ((q : ℝ) + 1) - ((q : ℝ) + (r : ℝ) / (P : ℝ)) =
              1 - (r : ℝ) / (P : ℝ) := by ring
          rw [hdiff, abs_of_nonneg]
          · rw [sub_le_iff_le_add, show (1 : ℝ) / 2 + (r : ℝ) / (P : ℝ) =
                ((P : ℝ) + 2 * (r : ℝ)) / (2 * (P : ℝ)) by field_simp [ne_of_gt hPposR]]
            rw [le_div_iff₀ (by positivity)]
            nlinarith
          · rw [sub_nonneg]
            rw [div_le_one hPposR]
            linarith


/-- Equivalence between `>>>` on `ExtendedMantissa` and the explicit shift
    recursion used in the mantissa-rounding proofs. -/
theorem extendedMantissa_shift_eq (m n : Nat) :
    (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> n) = shiftExact m n :=
  shiftExact_eq m n

/-- Mantissa retained after the `Float.Model` extended-mantissa right shifts. -/
theorem extendedMantissa_shift_mantissa (m n : Nat) :
    ((ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> n).mantissa) =
      m / 2 ^ n := by
  rw [shiftExact_eq]
  exact shiftExact_mantissa m n

/-- Exact accuracy classification of the shifted extended mantissa relative to
    half an ulp (ties/less/greater/exact), covering the whole shift range. -/
theorem extendedMantissa_shift_accuracy (m n : Nat) :
    let em := ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> n
    let r := m % 2 ^ n
    (em.accuracy = .exact ↔ r = 0) ∧
    (em.accuracy = .inexact .lt ↔ 0 < r ∧ 2 * r < 2 ^ n) ∧
    (em.accuracy = .inexact .eq ↔ 2 * r = 2 ^ n) ∧
    (em.accuracy = .inexact .gt ↔ 2 ^ n < 2 * r) := by
  rw [shiftExact_eq]
  exact shiftExact_accuracy m n

/-- Core half-ulp bound of `Float.Model`'s nearest-even mantissa rounding:
    for every natural mantissa and every binary shift, `roundedMantissa` is
    within `1/2` ULP of the exact shifted value `m / 2^n`. -/
theorem extendedMantissa_shift_roundedMantissa_error (m n : Nat) :
    |(((ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> n).roundedMantissa
        : Nat) : ℝ) - (m : ℝ) / 2 ^ n| ≤ 1 / 2 := by
  rw [shiftExact_eq]
  exact shiftExact_roundedMantissa_error m n

theorem extendedMantissa_shift_zero (em : ExtendedMantissa) :
    (em >>> 0) = em := by
  change Nat.repeat ExtendedMantissa.shiftRightOne 0 em = em
  simp [Nat.repeat]

theorem roundedMantissa_of_exact (m : Nat) :
    (ExtendedMantissa.ofMantissaAndAccuracy m .exact).roundedMantissa = m := rfl

theorem shiftToTargetExponent_binary64_eq_no_shift (m : Nat) (e : Int)
    (acc : Accuracy)
    (hle : Format.binary64.targetExponent (totalExponent m e) ≤ e) :
    UnpackedFloat.shiftToTargetExponent Format.binary64 m e acc =
      (ExtendedMantissa.ofMantissaAndAccuracy m acc, e) := by
  unfold UnpackedFloat.shiftToTargetExponent UnpackedFloat.shiftToExponent
  have hshift : (Format.binary64.targetExponent (totalExponent m e) - e).toNat = 0 := by
    omega
  simp [hshift, extendedMantissa_shift_zero]

/-- When the binary64 target exponent does not exceed the input exponent,
    `roundWithAccuracy` with exact input accuracy is a no-op: it returns the
    finite value unchanged (so its rounding error is zero). -/
theorem roundWithAccuracy_binary64_exact_no_shift (sign : Sign) (m : Nat)
    (e : Int) (hm : 0 < m)
    (hle : Format.binary64.targetExponent (totalExponent m e) ≤ e) :
    UnpackedFloat.roundWithAccuracy Format.binary64 sign m e .exact =
      .finite sign m e hm := by
  unfold UnpackedFloat.roundWithAccuracy
  simp only [shiftToTargetExponent_binary64_eq_no_shift m e .exact hle]
  simp only [roundedMantissa_of_exact]
  simp only [shiftToTargetExponent_binary64_eq_no_shift m e .exact hle]
  split
  · rename_i h
    have hm0 : m = 0 := by simpa [ExtendedMantissa.ofMantissaAndAccuracy] using h
    omega
  · rename_i h
    simp [ExtendedMantissa.ofMantissaAndAccuracy]

private theorem div_two_pow_lt_of_lt_mul {m s k : Nat}
    (h : m < 2 ^ k * 2 ^ s) : m / 2 ^ s < 2 ^ k := by
  rw [Nat.div_lt_iff_lt_mul (Nat.two_pow_pos s)]
  exact h

theorem targetExp64 (m : Nat) (e : Int) :
    Format.binary64.targetExponent (totalExponent m e) =
      max (Int.ofNat m.log2 + e - 52) (-1074) := by
  unfold Format.targetExponent totalExponent
  unfold Format.minExponent Format.mantissaBits
  norm_num [Format.binary64]
  congr 1
  ring

private lemma int_log2_eq (m : Nat) :
    (m.log2 : Int) = Int.ofNat m.log2 := rfl

theorem shifted_mantissa_lt (m : Nat) (hm : 0 < m) (e : Int) :
    let T := Format.binary64.targetExponent (totalExponent m e)
    let s := (T - e).toNat
    ((ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> s).mantissa) < 2 ^ 53 := by
  intro T s
  rw [extendedMantissa_shift_mantissa]
  set L : Int := Int.ofNat m.log2
  have hL0 : 0 ≤ L := by simp [L]
  have hlog : 2 ^ m.log2 ≤ m := Nat.log2_self_le (Nat.ne_of_gt hm)
  have hloghi : m < 2 ^ (m.log2 + 1) := Nat.lt_log2_self
  have hT : T = max (L + e - 52) (-1074) := by
    simpa [T, L] using targetExp64 m e
  by_cases hA : -1074 ≤ L + e - 52
  · have hTval : T = L + e - 52 := by rw [hT]; exact max_eq_left hA
    have hs : s = (L - 52).toNat := by
      simp only [s, hTval]
      have : L + e - 52 - e = L - 52 := by ring
      rw [this]
    by_cases hL52 : L < 52
    · have hs0 : s = 0 := by
        rw [hs]
        have hneg : L - 52 ≤ 0 := by omega
        exact Int.toNat_of_nonpos hneg
      rw [hs0]
      have hmhi : m < 2 ^ 53 := by
        have hmlt : (m.log2 : Int) < 52 := by
          have hL' : L = Int.ofNat m.log2 := rfl
          have hc := int_log2_eq m
          omega
        have hmltN : m.log2 < 52 := by exact_mod_cast hmlt
        have hpowle : 2 ^ (m.log2 + 1) ≤ 2 ^ 52 := by
          apply Nat.pow_le_pow_right (by decide)
          omega
        omega
      simpa using hmhi
    · have hLge : 52 ≤ L := by omega
      have hsval : (s : Int) = L - 52 := by
        rw [hs]
        exact Int.toNat_sub_of_le hLge
      have hmul : m < 2 ^ 53 * 2 ^ s := by
        have hpow : 2 ^ 53 * 2 ^ s = 2 ^ (53 + s) := by rw [← Nat.pow_add]
        rw [hpow]
        have hexp : m.log2 + 1 ≤ 53 + s := by
          have hInt : (m.log2 : Int) + 1 ≤ 53 + (s : Int) := by
            have hL' : L = Int.ofNat m.log2 := rfl
            have hc := int_log2_eq m
            omega
          exact_mod_cast hInt
        exact lt_of_lt_of_le hloghi (Nat.pow_le_pow_right (by decide) hexp)
      exact div_two_pow_lt_of_lt_mul hmul
  · have hTval : T = -1074 := by
      rw [hT]
      have hlt : L + e - 52 < -1074 := by omega
      exact max_eq_right (le_of_lt hlt)
    have hs : s = (-1074 - e).toNat := by
      simp only [s, hTval]
    by_cases he : -1074 ≤ e
    · have hs0 : s = 0 := by
        rw [hs]
        have hneg : -1074 - e ≤ 0 := by omega
        exact Int.toNat_of_nonpos hneg
      rw [hs0]
      have hmhi : m < 2 ^ 53 := by
        have hLlt : L + e < -1022 := by omega
        have hmlt : (m.log2 : Int) < 52 := by
          have hL' : L = Int.ofNat m.log2 := rfl
          have hc := int_log2_eq m
          omega
        have hmltN : m.log2 < 52 := by exact_mod_cast hmlt
        have hpowle : 2 ^ (m.log2 + 1) ≤ 2 ^ 52 := by
          apply Nat.pow_le_pow_right (by decide)
          omega
        omega
      simpa using hmhi
    · have heneg : e < -1074 := by omega
      have hsval : (s : Int) = -1074 - e := by
        rw [hs]
        apply Int.toNat_of_nonneg
        omega
      have hmul : m < 2 ^ 53 * 2 ^ s := by
        have hLlt : L + e < -1022 := by omega
        have hexp : m.log2 + 1 ≤ 53 + s := by
          have hInt : (m.log2 : Int) + 1 ≤ 53 + (s : Int) := by
            have hL' : L = Int.ofNat m.log2 := rfl
            have hc := int_log2_eq m
            omega
          exact_mod_cast hInt
        have hpow : 2 ^ 53 * 2 ^ s = 2 ^ (53 + s) := by rw [← Nat.pow_add]
        rw [hpow]
        exact lt_of_lt_of_le hloghi (Nat.pow_le_pow_right (by decide) hexp)
      exact div_two_pow_lt_of_lt_mul hmul

theorem roundToNearestEven_le_add_one (m : Nat) (acc : Accuracy) :
    acc.roundToNearestEven m ≤ m + 1 := by
  cases acc with
  | exact => simp [Accuracy.roundToNearestEven]
  | inexact ord =>
      cases ord with
      | lt => simp [Accuracy.roundToNearestEven]
      | eq =>
          simp only [Accuracy.roundToNearestEven]
          have hlt : m % 2 < 2 := Nat.mod_lt m (by decide)
          omega
      | gt => simp [Accuracy.roundToNearestEven]

theorem shifted_rounded_le (m : Nat) (hm : 0 < m) (e : Int) :
    let T := Format.binary64.targetExponent (totalExponent m e)
    let s := (T - e).toNat
    ((ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> s).roundedMantissa) ≤ 2 ^ 53 := by
  intro T s
  have hmant : (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> s).mantissa <
      2 ^ 53 := by
    simpa using shifted_mantissa_lt m hm e
  have hle := roundToNearestEven_le_add_one
    (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> s).mantissa
    (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> s).accuracy
  change (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> s).accuracy.roundToNearestEven
    (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> s).mantissa ≤ 2 ^ 53
  omega

private theorem shifted_rounded_pos_le (m : Nat) (hm : 0 < m) (e : Int) :
    let T := Format.binary64.targetExponent (totalExponent m e)
    let s := (T - e).toNat
    let em := ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> s
    em.roundedMantissa < 2 ^ 53 ∨ em.roundedMantissa = 2 ^ 53 := by
  intro T s em
  have h : ((ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> s).roundedMantissa) ≤ 2 ^ 53 := by
    simpa using shifted_rounded_le m hm e
  change (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> s).roundedMantissa < 2 ^ 53 ∨
    (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> s).roundedMantissa = 2 ^ 53
  omega

theorem e1_ge_min (m : Nat) (e : Int) :
    let T := Format.binary64.targetExponent (totalExponent m e)
    let s := (T - e).toNat
    ((-1074 : Int) ≤ e + (s : Int)) := by
  intro T s
  have hT : T = max (Int.ofNat m.log2 + e - 52) (-1074) := by
    simpa [T] using targetExp64 m e
  have hTge : -1074 ≤ T := by rw [hT]; exact le_max_right _ _
  by_cases hTe : T ≤ e
  · have hs0 : s = 0 := Int.toNat_of_nonpos (by omega)
    rw [hs0]
    omega
  · have hle : e ≤ T := by omega
    have hs : (s : Int) = T - e := by
      simpa [s] using Int.toNat_sub_of_le hle
    rw [hs]
    omega

theorem shiftToTargetExponent_binary64_unfold (m : Nat) (e : Int)
    (acc : Accuracy) :
    UnpackedFloat.shiftToTargetExponent Format.binary64 m e acc =
      (ExtendedMantissa.ofMantissaAndAccuracy m acc >>>
          ((Format.binary64.targetExponent (totalExponent m e)) - e).toNat,
        e + (((Format.binary64.targetExponent (totalExponent m e)) - e).toNat : Int)) := by
  rfl

def shift64 (m : Nat) (e : Int) : Nat :=
  (Format.binary64.targetExponent (totalExponent m e) - e).toNat

def exp64 (m : Nat) (e : Int) : Int := e + (shift64 m e : Int)

def rounded64 (m : Nat) (e : Int) : Nat :=
  ((ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> shift64 m e).roundedMantissa)

theorem roundWithAccuracy_binary64_exact_eq_shifted
    (sign : Sign) (m : Nat) (hm : 0 < m) (e : Int) :
    Exr.SpectralRound.unpackedValue
        (UnpackedFloat.roundWithAccuracy Format.binary64 sign m e .exact) =
      some (Exr.SpectralRound.signValue sign * (rounded64 m e : ℝ) *
        (2 : ℝ) ^ ((exp64 m e : ℤ) : ℝ)) := by
  unfold UnpackedFloat.roundWithAccuracy
  have hfirst : UnpackedFloat.shiftToTargetExponent Format.binary64 m e .exact =
      (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> shift64 m e,
        exp64 m e) := by
    unfold UnpackedFloat.shiftToTargetExponent UnpackedFloat.shiftToExponent
    unfold shift64 exp64
    rfl
  simp only [hfirst]
  change Exr.SpectralRound.unpackedValue
      (if h : (UnpackedFloat.shiftToTargetExponent Format.binary64
            (rounded64 m e) (exp64 m e) .exact).1.mantissa = 0
        then UnpackedFloat.zero sign
        else UnpackedFloat.finite sign
          (UnpackedFloat.shiftToTargetExponent Format.binary64
            (rounded64 m e) (exp64 m e) .exact).1.mantissa
          (UnpackedFloat.shiftToTargetExponent Format.binary64
            (rounded64 m e) (exp64 m e) .exact).2
          (Nat.pos_of_ne_zero h)) =
        some (Exr.SpectralRound.signValue sign * (rounded64 m e : ℝ) *
          (2 : ℝ) ^ ((exp64 m e : ℤ) : ℝ))
  have he1_min : (-1074 : Int) ≤ exp64 m e := by
    simpa [exp64, shift64] using e1_ge_min m e
  have hmant : (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> shift64 m e).mantissa <
      2 ^ 53 := by
    simpa [shift64] using shifted_mantissa_lt m hm e
  have hle : rounded64 m e ≤ 2 ^ 53 := by
    simpa [rounded64, shift64] using shifted_rounded_le m hm e
  have hT2le_of_lt : ∀ r : Nat, r < 2 ^ 53 →
      Format.binary64.targetExponent (totalExponent r (exp64 m e)) ≤ exp64 m e := by
    intro r hr
    rw [targetExp64]
    apply max_le
    · have hlog : r.log2 ≤ 52 := by
        by_cases h0 : r = 0
        · subst r; simp
        · have h : r.log2 < 53 := by
            rw [Nat.log2_lt h0]
            simpa using hr
          omega
      have hc := int_log2_eq r
      omega
    · exact he1_min
  by_cases hov : rounded64 m e = 2 ^ 53
  · -- overflow normalization: rounded == 2^53, target2 = e1 + 1, shift by 1
    rw [hov]
    have hlog : ((2 ^ 53 : Nat).log2) = 53 := Nat.log2_two_pow
    have hT2 : Format.binary64.targetExponent (totalExponent (2 ^ 53) (exp64 m e)) =
        exp64 m e + 1 := by
      rw [targetExp64]
      have hlogInt : Int.ofNat (2 ^ 53).log2 = 53 := by rw [hlog]; rfl
      rw [hlogInt]
      have hfirst : (53 : Int) + exp64 m e - 52 = exp64 m e + 1 := by ring
      rw [hfirst]
      apply max_eq_left
      omega
    have hshift1 : (Format.binary64.targetExponent
        (totalExponent (2 ^ 53) (exp64 m e)) - exp64 m e).toNat = 1 := by
      rw [hT2]
      have : exp64 m e + 1 - exp64 m e = 1 := by ring
      rw [this]
      rfl
    have hsecond : UnpackedFloat.shiftToTargetExponent Format.binary64
        (2 ^ 53) (exp64 m e) .exact =
        (ExtendedMantissa.ofMantissaAndAccuracy (2 ^ 53) .exact >>> 1,
          exp64 m e + 1) := by
      simp only [UnpackedFloat.shiftToTargetExponent, UnpackedFloat.shiftToExponent,
        hshift1]
      norm_num
    rw [hsecond]
    have hmant52 : ((ExtendedMantissa.ofMantissaAndAccuracy (2 ^ 53) .exact >>> 1).mantissa) =
        2 ^ 52 := by
      rw [extendedMantissa_shift_mantissa]
      norm_num
    have hmant52' : ((ExtendedMantissa.ofMantissaAndAccuracy (2 ^ 53) .exact >>> 1).mantissa) ≠ 0 := by
      rw [hmant52]; norm_num
    simp only [dite_eq_right hmant52', Exr.SpectralRound.unpackedValue]
    have hpow : (2 : ℝ) ^ ((((exp64 m e + 1) : Int) : ℝ)) =
        (2 : ℝ) ^ ((exp64 m e : Int) : ℝ) * 2 := by
      have hcast : (((exp64 m e + 1 : Int) : ℝ)) = ((exp64 m e : Int) : ℝ) + 1 := by
        push_cast; ring
      rw [hcast, Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
      norm_num
    rw [hpow, hmant52]
    norm_num
    ring
  · -- rounded < 2^53: second shift is zero
    have hlt : rounded64 m e < 2 ^ 53 := by omega
    have hT2le := hT2le_of_lt (rounded64 m e) hlt
    have hsecond : UnpackedFloat.shiftToTargetExponent Format.binary64
        (rounded64 m e) (exp64 m e) .exact =
        (ExtendedMantissa.ofMantissaAndAccuracy (rounded64 m e) .exact, exp64 m e) := by
      simpa using shiftToTargetExponent_binary64_eq_no_shift (rounded64 m e) (exp64 m e) .exact hT2le
    split
    · rename_i hzeroCond
      have hzero : rounded64 m e = 0 := by
        have hm : (UnpackedFloat.shiftToTargetExponent Format.binary64
            (rounded64 m e) (exp64 m e) .exact).1.mantissa = 0 := hzeroCond
        rw [hsecond] at hm
        simpa [ExtendedMantissa.ofMantissaAndAccuracy] using hm
      rw [hzero]
      simp [Exr.SpectralRound.unpackedValue, Exr.SpectralRound.signValue]
    · rename_i hneCond
      simp only [Exr.SpectralRound.unpackedValue]
      simp only [hsecond, ExtendedMantissa.ofMantissaAndAccuracy]

private theorem abs_signValue (s : Sign) :
    |Exr.SpectralRound.signValue s| = 1 := by
  cases s <;> norm_num [Exr.SpectralRound.signValue]

/-- General exact-value error theorem for binary64 `roundWithAccuracy`: the
    exact-accuracy result equals `signValue * rounded * 2^e1` (with `e1` the
    target-clamped exponent) and is within half an ULP `(1/2) * 2^e1` of the
    exact input value, covering normal shifts, subnormal clamp and the
    rounded `2^53` overflow-normalization path. -/
theorem roundWithAccuracy_binary64_exact_value_error
    (sign : Sign) (m : Nat) (hm : 0 < m) (e : Int) :
    ∃ y, Exr.SpectralRound.unpackedValue
        (UnpackedFloat.roundWithAccuracy Format.binary64 sign m e .exact) = some y ∧
      |y - Exr.SpectralRound.signValue sign * (m : ℝ) *
          (2 : ℝ) ^ ((e : ℤ) : ℝ)| ≤
        (1 / 2 : ℝ) * (2 : ℝ) ^ ((exp64 m e : ℤ) : ℝ) := by
  let y : ℝ := Exr.SpectralRound.signValue sign * (rounded64 m e : ℝ) *
    (2 : ℝ) ^ ((exp64 m e : ℤ) : ℝ)
  refine ⟨y, ?_, ?_⟩
  · exact roundWithAccuracy_binary64_exact_eq_shifted sign m hm e
  · set s : Nat := shift64 m e
    set e1 : Int := exp64 m e
    have he1 : e1 = e + (s : Int) := rfl
    have h2pow_pos : (0 : ℝ) < (2 : ℝ) ^ (s : ℝ) :=
      Real.rpow_pos_of_pos (by norm_num : (0 : ℝ) < 2) _
    have h2pow_nat_pos : (0 : ℝ) < (2 : ℝ) ^ s := by positivity
    have hpow_int_nat : (2 : ℝ) ^ (s : ℝ) = (2 : ℝ) ^ s := by
      exact Real.rpow_natCast (2 : ℝ) s
    have hpow : (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        (2 : ℝ) ^ ((e1 : ℤ) : ℝ) / (2 : ℝ) ^ s := by
      have hcast : ((e1 : ℤ) : ℝ) = ((e : ℤ) : ℝ) + (s : ℝ) := by
        rw [he1]; push_cast; ring
      have hmul : (2 : ℝ) ^ ((e1 : ℤ) : ℝ) =
          (2 : ℝ) ^ ((e : ℤ) : ℝ) * (2 : ℝ) ^ s := by
        rw [hcast, Real.rpow_add (by norm_num : (0 : ℝ) < 2), hpow_int_nat]
      rw [hmul]
      field_simp [ne_of_gt h2pow_nat_pos]
    have hexact : (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        ((m : ℝ) / (2 : ℝ) ^ s) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) := by
      rw [hpow]
      field_simp [ne_of_gt h2pow_nat_pos]
    have hdiff : y - Exr.SpectralRound.signValue sign * (m : ℝ) *
          (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        Exr.SpectralRound.signValue sign *
          ((rounded64 m e : ℝ) - (m : ℝ) / (2 : ℝ) ^ s) *
          (2 : ℝ) ^ ((e1 : ℤ) : ℝ) := by
      unfold y
      rw [show Exr.SpectralRound.signValue sign * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
          Exr.SpectralRound.signValue sign * ((m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)) by ring]
      rw [hexact]
      ring
    have hcore : |(rounded64 m e : ℝ) - (m : ℝ) / (2 : ℝ) ^ s| ≤ 1 / 2 := by
      simpa [rounded64, s, shift64] using
        extendedMantissa_shift_roundedMantissa_error m (shift64 m e)
    have h2e1_pos : (0 : ℝ) < (2 : ℝ) ^ ((e1 : ℤ) : ℝ) :=
      Real.rpow_pos_of_pos (by norm_num : (0 : ℝ) < 2) _
    rw [hdiff, abs_mul, abs_mul, abs_signValue, one_mul, abs_of_pos h2e1_pos]
    calc
      |(rounded64 m e : ℝ) - (m : ℝ) / (2 : ℝ) ^ s| *
            (2 : ℝ) ^ ((e1 : ℤ) : ℝ)
          ≤ (1 / 2) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) := by
            exact mul_le_mul_of_nonneg_right hcore h2e1_pos.le
      _ = (1 / 2) * (2 : ℝ) ^ ((exp64 m e : ℤ) : ℝ) := by
            simp [e1]


private theorem signValue_mul (s1 s2 : Sign) :
    signValue (s1 * s2) = signValue s1 * signValue s2 := by
  cases s1 <;> cases s2 <;> norm_num [signValue]

theorem unpacked_mul_finite_value_error (s1 s2 : Sign) (m1 m2 : Nat)
    (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2) :
    ∃ y, unpackedValue
        (UnpackedFloat.mul Format.binary64
          (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2)) = some y ∧
      |y - (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ)) *
           (signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ))| ≤
        (1 / 2 : ℝ) * (2 : ℝ) ^ ((exp64 (m1 * m2) (e1 + e2) : ℤ) : ℝ) := by
  have hmul : 0 < m1 * m2 := Nat.mul_pos hm1 hm2
  have h := roundWithAccuracy_binary64_exact_value_error (s1 * s2) (m1 * m2) hmul (e1 + e2)
  unfold UnpackedFloat.mul
  rcases h with ⟨y, hy, herr⟩
  refine ⟨y, hy, ?_⟩
  have hprod : (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ)) *
        (signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ)) =
      signValue (s1 * s2) * ((m1 * m2 : Nat) : ℝ) *
        (2 : ℝ) ^ (((e1 + e2 : Int) : ℤ) : ℝ) := by
    rw [signValue_mul]
    have hcast : (((e1 + e2 : Int) : ℤ) : ℝ) = ((e1 : ℤ) : ℝ) + ((e2 : ℤ) : ℝ) := by
      push_cast; ring
    rw [hcast, Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
    push_cast
    ring
  rw [hprod]
  exact herr


private theorem decreaseExponent_value (m : Nat) (e t : Int) :
    let k := (e - t).toNat
    let m' := m <<< k
    let e' := e - (k : Int)
    m' = m * 2 ^ k ∧
      (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        (m' : ℝ) * (2 : ℝ) ^ ((e' : ℤ) : ℝ) := by
  intro k m' e'
  constructor
  · exact Nat.shiftLeft_eq m k
  · have hm' : (m' : ℝ) = (m : ℝ) * (2 : ℝ) ^ k := by
      rw [show m' = m * 2 ^ k from Nat.shiftLeft_eq m k]
      push_cast
      ring
    have he : (e : Int) = e' + (k : Int) := by
      dsimp [e']
      ring
    have hpow : (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        (2 : ℝ) ^ ((e' : ℤ) : ℝ) * (2 : ℝ) ^ (k : ℕ) := by
      have hcast : ((e : ℤ) : ℝ) = ((e' : ℤ) : ℝ) + (k : ℝ) := by
        rw [he]; push_cast; ring
      rw [hcast, Real.rpow_add (by norm_num : (0 : ℝ) < 2), Real.rpow_natCast]
    rw [hm', hpow]
    ring

noncomputable def roundErrorBound (m : Nat) (e : Int) : ℝ :=
  let t := Format.binary64.targetExponent (totalExponent m e)
  let p := UnpackedFloat.decreaseExponent m e t
  (1 / 2 : ℝ) * (2 : ℝ) ^ ((exp64 p.1 p.2 : ℤ) : ℝ)

noncomputable def normalizeErrorBound (z : Int) (e : Int) : ℝ :=
  if z = 0 then 0
  else if 0 < z then roundErrorBound z.toNat e
  else roundErrorBound (-z).toNat e

theorem round_binary64_value_error (sign : Sign) (m : Nat) (hm : 0 < m)
    (e : Int) :
    ∃ y, unpackedValue (UnpackedFloat.round Format.binary64 sign m e) = some y ∧
      |y - signValue sign * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)| ≤
        roundErrorBound m e := by
  unfold UnpackedFloat.round
  set t : Int := Format.binary64.targetExponent (totalExponent m e)
  let k : Nat := (e - t).toNat
  let m' : Nat := m <<< k
  let e' : Int := e - (k : Int)
  have hspec := decreaseExponent_value m e t
  have hval : (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
      (m' : ℝ) * (2 : ℝ) ^ ((e' : ℤ) : ℝ) := by
    simpa [m', e', k] using hspec.2
  have hm' : 0 < m' := by
    have hmul : m' = m * 2 ^ k := by simpa [m', k] using hspec.1
    rw [hmul]
    positivity
  have h := roundWithAccuracy_binary64_exact_value_error sign m' hm' e'
  rcases h with ⟨y, hy, herr⟩
  refine ⟨y, ?_, ?_⟩
  · change unpackedValue (UnpackedFloat.roundWithAccuracy Format.binary64 sign m' e' .exact) = some y
    exact hy
  · have hdiff : signValue sign * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        signValue sign * (m' : ℝ) * (2 : ℝ) ^ ((e' : ℤ) : ℝ) := by
      calc signValue sign * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)
          = signValue sign * ((m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)) := by ring
        _ = signValue sign * ((m' : ℝ) * (2 : ℝ) ^ ((e' : ℤ) : ℝ)) := by rw [hval]
        _ = signValue sign * (m' : ℝ) * (2 : ℝ) ^ ((e' : ℤ) : ℝ) := by ring
    have hbound : roundErrorBound m e =
        (1 / 2 : ℝ) * (2 : ℝ) ^ ((exp64 m' e' : ℤ) : ℝ) := by
      have hm1 : m' = (UnpackedFloat.decreaseExponent m e
          (Format.binary64.targetExponent (totalExponent m e))).1 := by
        simp [UnpackedFloat.decreaseExponent, m', k, t]
      have he1 : e' = (UnpackedFloat.decreaseExponent m e
          (Format.binary64.targetExponent (totalExponent m e))).2 := by
        simp [UnpackedFloat.decreaseExponent, e', k, t]
      unfold roundErrorBound
      dsimp only
      rw [hm1, he1]
    rw [hdiff, hbound]
    exact herr

theorem normalize_binary64_value_error (z : Int) (e : Int) (zeroSign : Sign) :
    ∃ y, unpackedValue (UnpackedFloat.normalize Format.binary64 z e zeroSign) = some y ∧
      |y - (z : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)| ≤ normalizeErrorBound z e := by
  unfold UnpackedFloat.normalize
  by_cases hneg : z < 0
  · have hcmp : compare z 0 = Ordering.lt := Int.compare_eq_lt.mpr hneg
    rw [hcmp]
    have hpos : 0 < (-z).toNat := by
      have : (-z) > 0 := by omega
      omega
    have h := round_binary64_value_error .negative (-z).toNat hpos e
    rcases h with ⟨y, hy, herr⟩
    refine ⟨y, hy, ?_⟩
    have hzto : ((-z).toNat : Int) = -z := Int.toNat_of_nonneg (by omega)
    have hzR : (((-z).toNat : Nat) : ℝ) = -(z : ℝ) := by
      exact_mod_cast hzto
    have hsign : signValue .negative * (((-z).toNat : Nat) : ℝ) = (z : ℝ) := by
      rw [hzR]
      norm_num [signValue]
    have hbound : normalizeErrorBound z e = roundErrorBound (-z).toNat e := by
      unfold normalizeErrorBound
      simp [show z ≠ 0 by omega, show ¬ (0 < z) by omega]
    rw [hbound]
    have hdiff : y - signValue .negative * (((-z).toNat : Nat) : ℝ) *
        (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        y - (z : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
      rw [hsign]
    rw [← hdiff]
    exact herr
  · by_cases hzero : z = 0
    · subst z
      have hcmp : compare (0 : Int) 0 = Ordering.eq := Int.compare_eq_eq.mpr rfl
      rw [hcmp]
      refine ⟨0, ?_, ?_⟩
      · simp [unpackedValue]
      · unfold normalizeErrorBound
        simp
    · have hposz : 0 < z := by omega
      have hcmp : compare z 0 = Ordering.gt := Int.compare_eq_gt.mpr hposz
      rw [hcmp]
      have hpos : 0 < z.toNat := by
        have : z > 0 := hposz
        omega
      have h := round_binary64_value_error .positive z.toNat hpos e
      rcases h with ⟨y, hy, herr⟩
      refine ⟨y, hy, ?_⟩
      have hzto : (z.toNat : Int) = z := Int.toNat_of_nonneg (le_of_lt hposz)
      have hzR : ((z.toNat : Nat) : ℝ) = (z : ℝ) := by
        exact_mod_cast hzto
      have hsign : signValue .positive * ((z.toNat : Nat) : ℝ) = (z : ℝ) := by
        rw [hzR]
        norm_num [signValue]
      have hbound : normalizeErrorBound z e = roundErrorBound z.toNat e := by
        unfold normalizeErrorBound
        simp [show z ≠ 0 by omega, show 0 < z by omega]
      rw [hbound]
      have hdiff : y - signValue .positive * ((z.toNat : Nat) : ℝ) *
          (2 : ℝ) ^ ((e : ℤ) : ℝ) =
          y - (z : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
        rw [hsign]
      rw [← hdiff]
      exact herr

private theorem apply_cast_sign (s : Sign) (m : Nat) :
    ((s.apply (m : Int) : Int) : ℝ) = signValue s * (m : ℝ) := by
  cases s <;> norm_num [Sign.apply, signValue]

private theorem align_value (m : Nat) (e emin : Int) (hle : emin ≤ e) :
    (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
      ((m <<< (e - emin).toNat : Nat) : ℝ) * (2 : ℝ) ^ ((emin : ℤ) : ℝ) := by
  have hspec := decreaseExponent_value m e emin
  have hk : (((e - emin).toNat : Nat) : Int) = e - emin := Int.toNat_sub_of_le hle
  have he' : e - (((e - emin).toNat : Nat) : Int) = emin := by omega
  -- rewrite hspec.2's exponent using hk/he'
  have hspec2 := hspec.2
  rw [hk, show e - (e - emin) = emin by ring] at hspec2
  exact hspec2

theorem unpacked_add_finite_value_error (s1 s2 : Sign) (m1 m2 : Nat)
    (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2) :
    let emin := min e1 e2
    let z := s1.apply (((m1 <<< (e1 - emin).toNat : Nat) : Int)) +
             s2.apply (((m2 <<< (e2 - emin).toNat : Nat) : Int))
    ∃ y, unpackedValue (UnpackedFloat.add Format.binary64
          (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2)) = some y ∧
      |y - (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) +
            signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ))| ≤
        normalizeErrorBound z emin := by
  intro emin z
  unfold UnpackedFloat.add
  change ∃ y, unpackedValue (UnpackedFloat.normalize Format.binary64 z emin .positive) = some y ∧
    |y - (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) +
          signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ))| ≤
      normalizeErrorBound z emin
  rcases normalize_binary64_value_error z emin .positive with ⟨y, hy, herr⟩
  refine ⟨y, hy, ?_⟩
  have he1le : emin ≤ e1 := by simp [emin]
  have he2le : emin ≤ e2 := by simp [emin]
  have hpow : (z : ℝ) * (2 : ℝ) ^ ((emin : ℤ) : ℝ) =
      signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) +
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ) := by
    have hzcast : (z : ℝ) =
        ((s1.apply (((m1 <<< (e1 - emin).toNat : Nat) : Int)) : Int) : ℝ) +
        ((s2.apply (((m2 <<< (e2 - emin).toNat : Nat) : Int)) : Int) : ℝ) := by
      simp [z, Int.cast_add]
    rw [hzcast, add_mul]
    have h1 : ((s1.apply (((m1 <<< (e1 - emin).toNat : Nat) : Int)) : Int) : ℝ) *
          (2 : ℝ) ^ ((emin : ℤ) : ℝ) =
        signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) := by
      rw [apply_cast_sign]
      have h := align_value m1 e1 emin he1le
      calc signValue s1 * ((m1 <<< (e1 - emin).toNat : Nat) : ℝ) *
            (2 : ℝ) ^ ((emin : ℤ) : ℝ)
          = signValue s1 * (((m1 <<< (e1 - emin).toNat : Nat) : ℝ) *
              (2 : ℝ) ^ ((emin : ℤ) : ℝ)) := by ring
        _ = signValue s1 * ((m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ)) := by rw [← h]
        _ = signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) := by ring
    have h2 : ((s2.apply (((m2 <<< (e2 - emin).toNat : Nat) : Int)) : Int) : ℝ) *
          (2 : ℝ) ^ ((emin : ℤ) : ℝ) =
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ) := by
      rw [apply_cast_sign]
      have h := align_value m2 e2 emin he2le
      calc signValue s2 * ((m2 <<< (e2 - emin).toNat : Nat) : ℝ) *
            (2 : ℝ) ^ ((emin : ℤ) : ℝ)
          = signValue s2 * (((m2 <<< (e2 - emin).toNat : Nat) : ℝ) *
              (2 : ℝ) ^ ((emin : ℤ) : ℝ)) := by ring
        _ = signValue s2 * ((m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ)) := by rw [← h]
        _ = signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ) := by ring
    simpa [add_assoc, add_comm, add_left_comm, mul_assoc] using congrArg₂ (· + ·) h1 h2
  rw [← hpow]
  exact herr

theorem unpacked_sub_finite_value_error (s1 s2 : Sign) (m1 m2 : Nat)
    (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2) :
    let emin := min e1 e2
    let z := s1.apply (((m1 <<< (e1 - emin).toNat : Nat) : Int)) -
             s2.apply (((m2 <<< (e2 - emin).toNat : Nat) : Int))
    ∃ y, unpackedValue (UnpackedFloat.sub Format.binary64
          (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2)) = some y ∧
      |y - (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) -
            signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ))| ≤
        normalizeErrorBound z emin := by
  intro emin z
  unfold UnpackedFloat.sub
  change ∃ y, unpackedValue (UnpackedFloat.normalize Format.binary64 z emin .positive) = some y ∧
    |y - (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) -
          signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ))| ≤
      normalizeErrorBound z emin
  rcases normalize_binary64_value_error z emin .positive with ⟨y, hy, herr⟩
  refine ⟨y, hy, ?_⟩
  have he1le : emin ≤ e1 := by simp [emin]
  have he2le : emin ≤ e2 := by simp [emin]
  have hpow : (z : ℝ) * (2 : ℝ) ^ ((emin : ℤ) : ℝ) =
      signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) -
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ) := by
    have hzcast : (z : ℝ) =
        ((s1.apply (((m1 <<< (e1 - emin).toNat : Nat) : Int)) : Int) : ℝ) -
        ((s2.apply (((m2 <<< (e2 - emin).toNat : Nat) : Int)) : Int) : ℝ) := by
      simp [z, Int.cast_sub]
    rw [hzcast, sub_mul]
    have h1 : ((s1.apply (((m1 <<< (e1 - emin).toNat : Nat) : Int)) : Int) : ℝ) *
          (2 : ℝ) ^ ((emin : ℤ) : ℝ) =
        signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) := by
      rw [apply_cast_sign]
      have h := align_value m1 e1 emin he1le
      calc signValue s1 * ((m1 <<< (e1 - emin).toNat : Nat) : ℝ) *
            (2 : ℝ) ^ ((emin : ℤ) : ℝ)
          = signValue s1 * (((m1 <<< (e1 - emin).toNat : Nat) : ℝ) *
              (2 : ℝ) ^ ((emin : ℤ) : ℝ)) := by ring
        _ = signValue s1 * ((m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ)) := by rw [← h]
        _ = signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) := by ring
    have h2 : ((s2.apply (((m2 <<< (e2 - emin).toNat : Nat) : Int)) : Int) : ℝ) *
          (2 : ℝ) ^ ((emin : ℤ) : ℝ) =
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ) := by
      rw [apply_cast_sign]
      have h := align_value m2 e2 emin he2le
      calc signValue s2 * ((m2 <<< (e2 - emin).toNat : Nat) : ℝ) *
            (2 : ℝ) ^ ((emin : ℤ) : ℝ)
          = signValue s2 * (((m2 <<< (e2 - emin).toNat : Nat) : ℝ) *
              (2 : ℝ) ^ ((emin : ℤ) : ℝ)) := by ring
        _ = signValue s2 * ((m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ)) := by rw [← h]
        _ = signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ) := by ring
    rw [h1, h2]
  rw [← hpow]
  exact herr


end Exr.FloatModelRound

namespace Exr.FloatModelRound

def accuracyDelta : Accuracy → Nat
  | .exact => 0
  | .inexact .lt => 1
  | .inexact .eq => 2
  | .inexact .gt => 3

theorem exact_shift_two_eq_ofMantissaAndAccuracy (m : Nat) (acc : Accuracy) :
    ((ExtendedMantissa.ofMantissaAndAccuracy (4 * m + accuracyDelta acc) .exact) >>> 2) =
      ExtendedMantissa.ofMantissaAndAccuracy m acc := by
  cases acc with
  | exact =>
      change Nat.repeat ExtendedMantissa.shiftRightOne 2
        (ExtendedMantissa.ofMantissaAndAccuracy (4 * m + accuracyDelta .exact) .exact) = _
      simp [Nat.repeat, accuracyDelta, ExtendedMantissa.shiftRightOne,
            ExtendedMantissa.ofMantissaAndAccuracy]
      omega
  | inexact ord =>
      cases ord with
      | lt =>
          change Nat.repeat ExtendedMantissa.shiftRightOne 2
            (ExtendedMantissa.ofMantissaAndAccuracy (4 * m + accuracyDelta (.inexact .lt)) .exact) = _
          simp [Nat.repeat, accuracyDelta, ExtendedMantissa.shiftRightOne,
                ExtendedMantissa.ofMantissaAndAccuracy]
          omega
      | eq =>
          change Nat.repeat ExtendedMantissa.shiftRightOne 2
            (ExtendedMantissa.ofMantissaAndAccuracy (4 * m + accuracyDelta (.inexact .eq)) .exact) = _
          simp [Nat.repeat, accuracyDelta, ExtendedMantissa.shiftRightOne,
                ExtendedMantissa.ofMantissaAndAccuracy]
          omega
      | gt =>
          change Nat.repeat ExtendedMantissa.shiftRightOne 2
            (ExtendedMantissa.ofMantissaAndAccuracy (4 * m + accuracyDelta (.inexact .gt)) .exact) = _
          simp [Nat.repeat, accuracyDelta, ExtendedMantissa.shiftRightOne,
                ExtendedMantissa.ofMantissaAndAccuracy]
          omega

theorem ext_shift_add (em : ExtendedMantissa) (a b : Nat) :
    ((em >>> a) >>> b) = em >>> (a + b) := by
  induction b with
  | zero =>
      change (em >>> a) = em >>> (a + 0)
      rw [Nat.add_zero]
  | succ b ih =>
      change ExtendedMantissa.shiftRightOne ((em >>> a) >>> b) =
        ExtendedMantissa.shiftRightOne (em >>> (a + b))
      rw [ih]

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem log2_four_mul_add (m c : Nat) (hm : 0 < m) (hc : c ≤ 3) :
    (4 * m + c).log2 = m.log2 + 2 := by
  have hne : 4 * m + c ≠ 0 := by omega
  have hk : 2 ^ m.log2 ≤ m := Nat.log2_self_le (Nat.ne_of_gt hm)
  have hkhi : m < 2 ^ (m.log2 + 1) := Nat.lt_log2_self
  apply Nat.log2_eq_iff hne |>.mpr
  constructor
  · calc 2 ^ (m.log2 + 2) = 4 * 2 ^ m.log2 := by rw [pow_add]; ring
      _ ≤ 4 * m := Nat.mul_le_mul_left 4 hk
      _ ≤ 4 * m + c := Nat.le_add_right _ _
  · have h4 : 4 * m + c < 4 * 2 ^ (m.log2 + 1) := by
      have hle : 4 * m + 3 < 4 * 2 ^ (m.log2 + 1) := by
        have h4m : 4 * m + 3 < 4 * (2 ^ (m.log2 + 1)) := by
          omega
        exact h4m
      omega
    calc 4 * m + c < 4 * 2 ^ (m.log2 + 1) := h4
      _ = 2 ^ (m.log2 + 2 + 1) := by rw [pow_add]; ring

private theorem targetExp64' (m : Nat) (e : Int) :
    Format.binary64.targetExponent (totalExponent m e) =
      max (Int.ofNat m.log2 + e - 52) (-1074) := by
  unfold Format.targetExponent totalExponent
  unfold Format.minExponent Format.mantissaBits
  norm_num [Format.binary64]
  congr 1
  ring

theorem targetExponent_four_mul_add (m c : Nat) (hm : 0 < m) (hc : c ≤ 3) (e : Int) :
    Format.binary64.targetExponent (totalExponent (4 * m + c) (e - 2)) =
      Format.binary64.targetExponent (totalExponent m e) := by
  rw [targetExp64', targetExp64', log2_four_mul_add m c hm hc]
  congr 1
  have hcast : Int.ofNat (m.log2 + 2) = Int.ofNat m.log2 + 2 := by
    change ((m.log2 + 2 : Nat) : Int) = (m.log2 : Int) + 2
    simp
  rw [hcast]
  omega

theorem shiftToTargetExponent_eq_exact_of_accuracy
    (m : Nat) (hm : 0 < m) (e : Int) (acc : Accuracy)
    (hT : e ≤ Format.binary64.targetExponent (totalExponent m e)) :
    UnpackedFloat.shiftToTargetExponent Format.binary64
        (4 * m + accuracyDelta acc) (e - 2) .exact =
      UnpackedFloat.shiftToTargetExponent Format.binary64 m e acc := by
  set T := Format.binary64.targetExponent (totalExponent m e)
  let S := (T - e).toNat
  let c := accuracyDelta acc
  have hc : c ≤ 3 := by
    cases acc with
    | exact => simp [c, accuracyDelta]
    | inexact ord => cases ord <;> simp [c, accuracyDelta]
  have hT' : Format.binary64.targetExponent (totalExponent (4 * m + c) (e - 2)) = T := by
    simpa [T, c] using targetExponent_four_mul_add m c hm hc e
  have hTge : T - e ≥ 0 := by omega
  have hS : (S : Int) = T - e := by
    simpa [S] using Int.toNat_sub_of_le hT
  have hS' : ((T - (e - 2)).toNat : Int) = (S : Int) + 2 := by
    have : T - (e - 2) = (T - e) + 2 := by omega
    rw [this]
    have hTn : T - e + 2 ≥ 0 := by omega
    rw [Int.toNat_of_nonneg hTn]
    omega
  unfold UnpackedFloat.shiftToTargetExponent UnpackedFloat.shiftToExponent
  rw [hT']
  change (ExtendedMantissa.ofMantissaAndAccuracy (4 * m + c) .exact >>>
      (T - (e - 2)).toNat, e - 2 + ((T - (e - 2)).toNat : Int)) =
    (ExtendedMantissa.ofMantissaAndAccuracy m acc >>> S, e + (S : Int))
  have hshift : (ExtendedMantissa.ofMantissaAndAccuracy (4 * m + c) .exact >>>
      (T - (e - 2)).toNat) =
      (ExtendedMantissa.ofMantissaAndAccuracy m acc >>> S) := by
    have hto : (T - (e - 2)).toNat = S + 2 := by
      apply Int.ofNat.inj
      exact hS'
    rw [hto]
    calc (ExtendedMantissa.ofMantissaAndAccuracy (4 * m + c) .exact >>> (S + 2))
        = ((ExtendedMantissa.ofMantissaAndAccuracy (4 * m + c) .exact >>> 2) >>> S) := by
            rw [Nat.add_comm S 2, ← ext_shift_add]
      _ = (ExtendedMantissa.ofMantissaAndAccuracy m acc >>> S) := by
            rw [exact_shift_two_eq_ofMantissaAndAccuracy]
  have hexp : e - 2 + ((T - (e - 2)).toNat : Int) = e + (S : Int) := by
    rw [hS']
    omega
  exact Prod.ext hshift hexp

theorem roundWithAccuracy_eq_exact_of_accuracy
    (sign : Sign) (m : Nat) (hm : 0 < m) (e : Int) (acc : Accuracy)
    (hT : e ≤ Format.binary64.targetExponent (totalExponent m e)) :
    UnpackedFloat.roundWithAccuracy Format.binary64 sign m e acc =
      UnpackedFloat.roundWithAccuracy Format.binary64 sign
        (4 * m + accuracyDelta acc) (e - 2) .exact := by
  unfold UnpackedFloat.roundWithAccuracy
  rw [shiftToTargetExponent_eq_exact_of_accuracy m hm e acc hT]

theorem exp64_four_mul_add (m c : Nat) (hm : 0 < m) (hc : c ≤ 3) (e : Int)
    (hT : e ≤ Format.binary64.targetExponent (totalExponent m e)) :
    exp64 (4 * m + c) (e - 2) = exp64 m e := by
  unfold exp64 shift64
  rw [targetExponent_four_mul_add m c hm hc e]
  set T := Format.binary64.targetExponent (totalExponent m e)
  have hS : ((T - (e - 2)).toNat : Int) = ((T - e).toNat : Int) + 2 := by
    have hge : T - e ≥ 0 := by omega
    have h1 : ((T - e).toNat : Int) = T - e := Int.toNat_sub_of_le hT
    have h2 : T - (e - 2) = (T - e) + 2 := by omega
    rw [h2]
    have h3 : T - e + 2 ≥ 0 := by omega
    rw [Int.toNat_of_nonneg h3]
    omega
  omega

end Exr.FloatModelRound

namespace Exr.FloatModelRound

theorem roundWithAccuracy_binary64_accuracy_value_error
    (sign : Sign) (m : Nat) (hm : 0 < m) (e : Int) (acc : Accuracy)
    (hT : e ≤ Format.binary64.targetExponent (totalExponent m e)) :
    ∃ y, unpackedValue (UnpackedFloat.roundWithAccuracy Format.binary64 sign m e acc) = some y ∧
      |y - Exr.SpectralRound.signValue sign *
          ((m : ℝ) + (accuracyDelta acc : ℝ) / 4) *
          (2 : ℝ) ^ ((e : ℤ) : ℝ)| ≤
        (1 / 2 : ℝ) * (2 : ℝ) ^ ((exp64 m e : ℤ) : ℝ) := by
  let c : Nat := accuracyDelta acc
  let m' : Nat := 4 * m + c
  have hm' : 0 < m' := by
    have hc0 : 0 ≤ c := Nat.zero_le c
    simp only [m']
    omega
  have hc : c ≤ 3 := by
    cases acc with
    | exact => simp [c, accuracyDelta]
    | inexact ord => cases ord <;> simp [c, accuracyDelta]
  rcases roundWithAccuracy_binary64_exact_value_error sign m' hm' (e - 2) with
    ⟨y, hy, herr⟩
  have heq := roundWithAccuracy_eq_exact_of_accuracy sign m hm e acc hT
  have hy' : unpackedValue
      (UnpackedFloat.roundWithAccuracy Format.binary64 sign m e acc) = some y := by
    rw [heq]; exact hy
  refine ⟨y, hy', ?_⟩
  have hexp : exp64 m' (e - 2) = exp64 m e := by
    simpa [m', c] using exp64_four_mul_add m c hm hc e hT
  rw [hexp] at herr
  have hpow : (2 : ℝ) ^ ((((e - 2 : Int) : ℤ) : ℝ)) =
      (2 : ℝ) ^ ((e : ℤ) : ℝ) / 4 := by
    have hcast : ((((e - 2 : Int) : ℤ) : ℝ)) = ((e : ℤ) : ℝ) + (-2 : ℤ) := by
      push_cast; ring
    rw [hcast, Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
    norm_num [Real.rpow_intCast]
    ring
  have hval : Exr.SpectralRound.signValue sign * ((m' : Nat) : ℝ) *
        (2 : ℝ) ^ ((((e - 2 : Int) : ℤ) : ℝ)) =
      Exr.SpectralRound.signValue sign *
        ((m : ℝ) + (accuracyDelta acc : ℝ) / 4) *
        (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
    rw [hpow]
    have hmcast : ((m' : Nat) : ℝ) = 4 * (m : ℝ) + (accuracyDelta acc : ℝ) := by
      simp [m', c]
    rw [hmcast]
    ring
  rw [← hval]
  exact herr

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem roundedMantissa_abs_error_of_interval (em : ExtendedMantissa) (x : ℝ)
    (h : match em.accuracy with
      | .exact => x = (em.mantissa : ℝ)
      | .inexact .lt => (em.mantissa : ℝ) < x ∧ x < (em.mantissa : ℝ) + 1 / 2
      | .inexact .eq => x = (em.mantissa : ℝ) + 1 / 2
      | .inexact .gt => (em.mantissa : ℝ) + 1 / 2 < x ∧ x < (em.mantissa : ℝ) + 1) :
    |((em.roundedMantissa : Nat) : ℝ) - x| ≤ 1 / 2 := by
  obtain ⟨m, rb, sb⟩ := em
  cases rb with
  | false =>
      cases sb with
      | false =>
          simp only [ExtendedMantissa.accuracy, ExtendedMantissa.roundedMantissa,
            Accuracy.roundToNearestEven] at h ⊢
          rw [abs_le]
          constructor <;> linarith
      | true =>
          simp only [ExtendedMantissa.accuracy, ExtendedMantissa.roundedMantissa,
            Accuracy.roundToNearestEven] at h ⊢
          rw [abs_le]
          constructor <;> linarith
  | true =>
      cases sb with
      | false =>
          simp only [ExtendedMantissa.accuracy, ExtendedMantissa.roundedMantissa,
            Accuracy.roundToNearestEven] at h ⊢
          have hmod : m % 2 = 0 ∨ m % 2 = 1 := by omega
          rcases hmod with h0 | h1
          · simp [h0] at h ⊢
            rw [abs_le]
            constructor <;> linarith
          · simp [h1] at h ⊢
            rw [abs_le]
            constructor <;> linarith
      | true =>
          simp only [ExtendedMantissa.accuracy, ExtendedMantissa.roundedMantissa,
            Accuracy.roundToNearestEven] at h ⊢
          push_cast at h ⊢
          rw [abs_le]
          constructor <;> linarith

theorem ofMantissaAndAccuracy_shift_mantissa_acc (m : Nat) (acc : Accuracy) :
    ∀ n : Nat, (((ExtendedMantissa.ofMantissaAndAccuracy m acc) >>> n).mantissa) =
      m / 2 ^ n
  | 0 => by
      rw [extendedMantissa_shift_zero]
      cases acc with
      | exact => simp [ExtendedMantissa.ofMantissaAndAccuracy]
      | inexact ord => cases ord <;> simp [ExtendedMantissa.ofMantissaAndAccuracy]
  | n + 1 => by
      change (ExtendedMantissa.shiftRightOne
        (ExtendedMantissa.ofMantissaAndAccuracy m acc >>> n)).mantissa = _
      simp only [ExtendedMantissa.shiftRightOne]
      rw [ofMantissaAndAccuracy_shift_mantissa_acc m acc n]
      rw [Nat.div_div_eq_div_mul, pow_succ]

private theorem ofMantissaAndAccuracy_shift_eq_exact
    (m : Nat) (acc : Accuracy) (n : Nat) :
    (ExtendedMantissa.ofMantissaAndAccuracy m acc >>> n) =
      (ExtendedMantissa.ofMantissaAndAccuracy (4 * m + accuracyDelta acc) .exact >>> (n + 2)) := by
  rw [← exact_shift_two_eq_ofMantissaAndAccuracy m acc]
  rw [ext_shift_add, Nat.add_comm 2 n]

private theorem mod_four_mul_add (m c n : Nat) (hc : c ≤ 3) :
    (4 * m + c) % 2 ^ (n + 2) = 4 * (m % 2 ^ n) + c := by
  set r := m % 2 ^ n
  set q := m / 2 ^ n
  have hm : m = 2 ^ n * q + r := (Nat.div_add_mod m (2 ^ n)).symm
  have hrlt : r < 2 ^ n := Nat.mod_lt _ (Nat.two_pow_pos n)
  have hRlt : 4 * r + c < 2 ^ (n + 2) := by
    have hp : 2 ^ (n + 2) = 4 * 2 ^ n := by
      rw [show n + 2 = n + 1 + 1 by omega, pow_succ, pow_succ]; ring
    have hr : 4 * r + c < 4 * 2 ^ n := by omega
    simpa [hp] using hr
  have hmod : 4 * m + c = q * 2 ^ (n + 2) + (4 * r + c) := by
    have hp : 2 ^ (n + 2) = 4 * 2 ^ n := by
      rw [show n + 2 = n + 1 + 1 by omega, pow_succ, pow_succ]; ring
    rw [hp, hm]
    ring
  rw [hmod]
  rw [Nat.add_comm, Nat.mul_comm q (2 ^ (n + 2)), Nat.add_mul_mod_self_left]
  exact Nat.mod_eq_of_lt hRlt

end Exr.FloatModelRound

namespace Exr.FloatModelRound

def AccuracyMatches : Accuracy → ℝ → Prop
  | .exact, δ => δ = 0
  | .inexact .lt, δ => 0 < δ ∧ δ < 1 / 2
  | .inexact .eq, δ => δ = 1 / 2
  | .inexact .gt, δ => 1 / 2 < δ ∧ δ < 1

private theorem accuracyDelta_le_three (acc : Accuracy) : accuracyDelta acc ≤ 3 := by
  cases acc with
  | exact => simp [accuracyDelta]
  | inexact ord => cases ord <;> simp [accuracyDelta]

private theorem accMatches_nonneg (acc : Accuracy) (δ : ℝ) (h : AccuracyMatches acc δ) :
    0 ≤ δ := by
  cases acc with
  | exact => simp [AccuracyMatches] at h; linarith
  | inexact ord =>
      cases ord with
      | lt => simp [AccuracyMatches] at h; linarith
      | eq => simp [AccuracyMatches] at h; linarith
      | gt => simp [AccuracyMatches] at h; linarith

private theorem accMatches_lt_one (acc : Accuracy) (δ : ℝ) (h : AccuracyMatches acc δ) :
    δ < 1 := by
  cases acc with
  | exact => simp [AccuracyMatches] at h; linarith
  | inexact ord =>
      cases ord with
      | lt => simp [AccuracyMatches] at h; linarith
      | eq => simp [AccuracyMatches] at h; linarith
      | gt => simp [AccuracyMatches] at h; linarith

private theorem accMatches_four_lt (acc : Accuracy) (δ : ℝ) (h : AccuracyMatches acc δ) :
    4 * δ < (accuracyDelta acc : ℝ) + 1 := by
  cases acc with
  | exact => simp [AccuracyMatches, accuracyDelta] at h ⊢; linarith
  | inexact ord =>
      cases ord with
      | lt => simp [AccuracyMatches, accuracyDelta] at h ⊢; linarith
      | eq => simp [AccuracyMatches, accuracyDelta] at h ⊢; linarith
      | gt => simp [AccuracyMatches, accuracyDelta] at h ⊢; linarith

private theorem accMatches_four_gt (acc : Accuracy) (δ : ℝ) (h : AccuracyMatches acc δ) :
    4 * δ > (accuracyDelta acc : ℝ) - 1 := by
  cases acc with
  | exact => simp [AccuracyMatches, accuracyDelta] at h ⊢; linarith
  | inexact ord =>
      cases ord with
      | lt => simp [AccuracyMatches, accuracyDelta] at h ⊢; linarith
      | eq => simp [AccuracyMatches, accuracyDelta] at h ⊢; linarith
      | gt => simp [AccuracyMatches, accuracyDelta] at h ⊢; linarith

private theorem accMatches_eq_of_mod_two (acc : Accuracy) (δ : ℝ)
    (h : AccuracyMatches acc δ) (hmod : accuracyDelta acc % 2 = 0) :
    4 * δ = (accuracyDelta acc : ℝ) := by
  cases acc with
  | exact => simp [AccuracyMatches, accuracyDelta] at h ⊢; linarith
  | inexact ord =>
      cases ord with
      | lt => simp [accuracyDelta] at hmod
      | eq => simp [AccuracyMatches, accuracyDelta] at h ⊢; linarith
      | gt => simp [accuracyDelta] at hmod

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem accMatches_eq_zero_of_delta_zero (acc : Accuracy) (δ : ℝ)
    (h : AccuracyMatches acc δ) (hc : accuracyDelta acc = 0) : δ = 0 := by
  cases acc with
  | exact => simpa [AccuracyMatches] using h
  | inexact ord => cases ord <;> simp [accuracyDelta] at hc

private theorem accMatches_pos_of_delta_pos (acc : Accuracy) (δ : ℝ)
    (h : AccuracyMatches acc δ) (hc : 0 < accuracyDelta acc) : 0 < δ := by
  cases acc with
  | exact => simp [accuracyDelta] at hc
  | inexact ord =>
      cases ord with
      | lt => simp [AccuracyMatches] at h ⊢; linarith
      | eq => simp [AccuracyMatches] at h ⊢; linarith
      | gt => simp [AccuracyMatches] at h ⊢; linarith

private theorem ofMantissaAndAccuracy_shift_roundedMantissa_error_real
    (m : Nat) (acc : Accuracy) (δ : ℝ) (n : Nat)
    (hδ : AccuracyMatches acc δ) :
    let em := ExtendedMantissa.ofMantissaAndAccuracy m acc >>> n
    |((em.roundedMantissa : Nat) : ℝ) - ((m : ℝ) + δ) / (2 : ℝ) ^ n| ≤ 1 / 2 := by
  intro em
  set q : Nat := m / 2 ^ n
  set r : Nat := m % 2 ^ n
  set c : Nat := accuracyDelta acc
  set H : Nat := 2 ^ (n + 1)
  set R : Nat := 4 * r + c
  let x : ℝ := ((m : ℝ) + δ) / (2 : ℝ) ^ n
  let frac : ℝ := ((r : ℝ) + δ) / (2 : ℝ) ^ n
  have hc3 : c ≤ 3 := by simpa [c] using accuracyDelta_le_three acc
  have hq_mant : em.mantissa = q := by
    simpa [em, q] using ofMantissaAndAccuracy_shift_mantissa_acc m acc n
  have hEmEq : em = (ExtendedMantissa.ofMantissaAndAccuracy (4 * m + c) .exact >>> (n + 2)) := by
    simpa [em, c] using ofMantissaAndAccuracy_shift_eq_exact m acc n
  have hRmod : (4 * m + c) % 2 ^ (n + 2) = R := by
    simpa [R, r, c] using mod_four_mul_add m c n hc3
  have hs0 := extendedMantissa_shift_accuracy (4 * m + c) (n + 2)
  have hs : (em.accuracy = .exact ↔ R = 0) ∧
      (em.accuracy = .inexact .lt ↔ 0 < R ∧ 2 * R < 2 ^ (n + 2)) ∧
      (em.accuracy = .inexact .eq ↔ 2 * R = 2 ^ (n + 2)) ∧
      (em.accuracy = .inexact .gt ↔ 2 ^ (n + 2) < 2 * R) := by
    simpa [hEmEq, hRmod] using hs0
  have hm : m = 2 ^ n * q + r := by
    simpa [q, r] using (Nat.div_add_mod m (2 ^ n)).symm
  have hrlt : r < 2 ^ n := by
    simpa [r] using Nat.mod_lt m (Nat.two_pow_pos n)
  have hpowpos : (0 : ℝ) < (2 : ℝ) ^ n := by positivity
  have hpowne : (2 : ℝ) ^ n ≠ 0 := ne_of_gt hpowpos
  have hx_eq : x = (q : ℝ) + frac := by
    have hmcast : (m : ℝ) = (2 : ℝ) ^ n * (q : ℝ) + (r : ℝ) := by
      have := congrArg (fun y : Nat => (y : ℝ)) hm
      simpa [Nat.cast_add, Nat.cast_mul, Nat.cast_pow] using this
    simp only [x, frac]
    rw [hmcast]
    field_simp [hpowne]
    ring
  have hHcast : (H : ℝ) = 2 * (2 : ℝ) ^ n := by
    have hnat : H = 2 ^ n * 2 := by
      simp only [H]
      rw [show n + 1 = n + 1 by rfl, pow_succ]
    have hcast : (H : ℝ) = (2 : ℝ) ^ n * 2 := by
      have := congrArg (fun y : Nat => (y : ℝ)) hnat
      simpa [Nat.cast_mul, Nat.cast_pow] using this
    rw [hcast]
    ring
  have h2H : 2 ^ (n + 2) = 2 * H := by
    simp only [H]
    rw [show n + 2 = (n + 1) + 1 by omega, pow_succ]
    ring
  have h2pow1 : 2 ^ (n + 2) = 2 * 2 ^ (n + 1) := by
    rw [show n + 2 = (n + 1) + 1 by omega, pow_succ]
    ring
  have hint : match em.accuracy with
      | .exact => x = (em.mantissa : ℝ)
      | .inexact .lt => (em.mantissa : ℝ) < x ∧ x < (em.mantissa : ℝ) + 1 / 2
      | .inexact .eq => x = (em.mantissa : ℝ) + 1 / 2
      | .inexact .gt => (em.mantissa : ℝ) + 1 / 2 < x ∧ x < (em.mantissa : ℝ) + 1 := by
    by_cases hR0 : R = 0
    · have hacc : em.accuracy = .exact := hs.1.mpr hR0
      have hRval : 4 * r + c = 0 := by simpa [R] using hR0
      have hr0 : r = 0 := by omega
      have hc0 : c = 0 := by omega
      have hδ0 : δ = 0 := accMatches_eq_zero_of_delta_zero acc δ hδ (by simpa [c] using hc0)
      have hxq : x = (q : ℝ) := by
        rw [hx_eq]
        simp [frac, hr0, hδ0]
      rw [hacc]
      simpa [hq_mant] using hxq
    · have hRpos : 0 < R := Nat.pos_of_ne_zero hR0
      by_cases hRH : R < H
      · have hacc : em.accuracy = .inexact .lt := hs.2.1.mpr ⟨hRpos, by omega⟩
        have hRleH : (R : ℝ) + 1 ≤ (H : ℝ) := by
          exact_mod_cast Nat.succ_le_of_lt hRH
        have hRcast : (R : ℝ) = 4 * (r : ℝ) + (c : ℝ) := by
          simp only [R]
          push_cast
          ring
        have h4lt := accMatches_four_lt acc δ hδ
        have h4rδ_lt : 4 * ((r : ℝ) + δ) < (H : ℝ) := by
          nlinarith [hRleH, hRcast, h4lt]
        have hfrac_lt : frac < 1 / 2 := by
          simp only [frac]
          rw [div_lt_iff₀ hpowpos]
          nlinarith [h4rδ_lt, hHcast]
        have hfrac_pos : 0 < frac := by
          have hrcpos : 0 < 4 * r + c := hRpos
          have hposnum : 0 < (r : ℝ) + δ := by
            by_cases hrpos : 0 < r
            · have hrposR : (0 : ℝ) < (r : ℝ) := by exact_mod_cast hrpos
              have hδnn : 0 ≤ δ := accMatches_nonneg acc δ hδ
              linarith
            · have hcpos : 0 < c := by omega
              have hδpos : 0 < δ := accMatches_pos_of_delta_pos acc δ hδ (by simpa [c] using hcpos)
              have hrnn : (0 : ℝ) ≤ (r : ℝ) := by positivity
              linarith
          simp only [frac]
          exact div_pos hposnum hpowpos
        rw [hacc]
        rw [hq_mant]
        rw [hx_eq]
        constructor <;> linarith
      · by_cases hReq : R = H
        · have hacc : em.accuracy = .inexact .eq := hs.2.2.1.mpr (by omega)
          have hRval : 4 * r + c = H := by
            have : R = H := hReq
            simpa [R] using this
          have hHmod : H % 2 = 0 := by
            have hdvd : 2 ∣ H := by
              refine ⟨2 ^ n, ?_⟩
              simp only [H]
              rw [show n + 1 = n + 1 by rfl, pow_succ, Nat.mul_comm]
            exact Nat.dvd_iff_mod_eq_zero.mp hdvd
          have hcmod : c % 2 = 0 := by
            have : (4 * r + c) % 2 = H % 2 := by rw [hRval]
            omega
          have h4δc : 4 * δ = (c : ℝ) := by
            simpa [c] using accMatches_eq_of_mod_two acc δ hδ hcmod
          have hRcast : (R : ℝ) = 4 * (r : ℝ) + (c : ℝ) := by
            simp only [R]; push_cast; ring
          have hReqR : (R : ℝ) = (H : ℝ) := by exact_mod_cast hReq
          have h4eqH : 4 * ((r : ℝ) + δ) = (H : ℝ) := by nlinarith
          have hfrac_eq : frac = 1 / 2 := by
            have hsum : (r : ℝ) + δ = (1 / 2) * (2 : ℝ) ^ n := by
              nlinarith [h4eqH, hHcast]
            simp only [frac]
            rw [hsum]
            field_simp [hpowne]
          rw [hacc]
          rw [hq_mant]
          rw [hx_eq]
          rw [hfrac_eq]
        · have hRHgt : H < R := by omega
          have hacc : em.accuracy = .inexact .gt := hs.2.2.2.mpr (by omega)
          have hRgeH : (H : ℝ) + 1 ≤ (R : ℝ) := by
            exact_mod_cast Nat.succ_le_of_lt hRHgt
          have hRcast : (R : ℝ) = 4 * (r : ℝ) + (c : ℝ) := by
            simp only [R]; push_cast; ring
          have h4gt := accMatches_four_gt acc δ hδ
          have h4rδ_gt : (H : ℝ) < 4 * ((r : ℝ) + δ) := by
            nlinarith [hRgeH, hRcast, h4gt]
          have hfrac_gt : 1 / 2 < frac := by
            simp only [frac]
            rw [lt_div_iff₀ hpowpos]
            nlinarith [h4rδ_gt, hHcast]
          have hrle : (r : ℝ) + 1 ≤ (2 : ℝ) ^ n := by
            have hnat : r + 1 ≤ 2 ^ n := by omega
            exact_mod_cast hnat
          have hδlt1 := accMatches_lt_one acc δ hδ
          have hfrac_lt1 : frac < 1 := by
            simp only [frac]
            rw [div_lt_iff₀ hpowpos]
            nlinarith [hrle, hδlt1, hpowpos]
          rw [hacc]
          rw [hq_mant]
          rw [hx_eq]
          constructor <;> linarith
  have hbound := roundedMantissa_abs_error_of_interval em x hint
  simpa [x] using hbound

end Exr.FloatModelRound

namespace Exr.FloatModelRound

def roundedAcc64 (m : Nat) (e : Int) (acc : Accuracy) : Nat :=
  ((ExtendedMantissa.ofMantissaAndAccuracy m acc >>> shift64 m e).roundedMantissa)

private theorem shift64_four_mul_add (m c : Nat) (hm : 0 < m) (hc : c ≤ 3) (e : Int)
    (hT : e ≤ Format.binary64.targetExponent (totalExponent m e)) :
    shift64 (4 * m + c) (e - 2) = shift64 m e + 2 := by
  unfold shift64
  rw [targetExponent_four_mul_add m c hm hc e]
  set T := Format.binary64.targetExponent (totalExponent m e)
  have hge : 0 ≤ T - e := by omega
  set S := (T - e).toNat
  have hS : (S : Int) = T - e := Int.toNat_of_nonneg hge
  have hto : T - (e - 2) = T - e + 2 := by omega
  have htoNat : (T - e + 2).toNat = S + 2 := by
    rw [show T - e + 2 = (S : Int) + 2 by omega]
    rw [Int.toNat_add (by simp) (by decide)]
    simp
  rw [hto, htoNat]

private theorem rounded64_eq_roundedAcc_of_four
    (m : Nat) (hm : 0 < m) (e : Int) (acc : Accuracy)
    (hT : e ≤ Format.binary64.targetExponent (totalExponent m e)) :
    rounded64 (4 * m + accuracyDelta acc) (e - 2) = roundedAcc64 m e acc := by
  let c := accuracyDelta acc
  have hm' : 0 < 4 * m + c := by simp only [c]; omega
  have hc : c ≤ 3 := by simpa [c] using accuracyDelta_le_three acc
  have hshift : shift64 (4 * m + c) (e - 2) = shift64 m e + 2 :=
    shift64_four_mul_add m c hm hc e hT
  unfold rounded64 roundedAcc64
  rw [hshift]
  calc (ExtendedMantissa.ofMantissaAndAccuracy (4 * m + c) .exact >>> (shift64 m e + 2)).roundedMantissa
      = ((ExtendedMantissa.ofMantissaAndAccuracy (4 * m + c) .exact >>> 2) >>> shift64 m e).roundedMantissa := by
          rw [Nat.add_comm (shift64 m e) 2, ← ext_shift_add]
    _ = (ExtendedMantissa.ofMantissaAndAccuracy m acc >>> shift64 m e).roundedMantissa := by
          rw [exact_shift_two_eq_ofMantissaAndAccuracy m acc]

theorem roundWithAccuracy_binary64_acc_eq_shifted
    (sign : Sign) (m : Nat) (hm : 0 < m) (e : Int) (acc : Accuracy)
    (hT : e ≤ Format.binary64.targetExponent (totalExponent m e)) :
    unpackedValue (UnpackedFloat.roundWithAccuracy Format.binary64 sign m e acc) =
      some (Exr.SpectralRound.signValue sign * (roundedAcc64 m e acc : ℝ) *
        (2 : ℝ) ^ ((exp64 m e : ℤ) : ℝ)) := by
  let c := accuracyDelta acc
  let m' := 4 * m + c
  have hm' : 0 < m' := by simp only [m', c]; omega
  have hc : c ≤ 3 := by simpa [c, m'] using accuracyDelta_le_three acc
  have heq := roundWithAccuracy_eq_exact_of_accuracy sign m hm e acc hT
  have hex := roundWithAccuracy_binary64_exact_eq_shifted sign m' hm' (e - 2)
  have hrexp : exp64 m' (e - 2) = exp64 m e := by
    simpa [m', c] using exp64_four_mul_add m c hm hc e hT
  have hrnd : rounded64 m' (e - 2) = roundedAcc64 m e acc := by
    simpa [m', c] using rounded64_eq_roundedAcc_of_four m hm e acc hT
  rw [hrexp, hrnd] at hex
  dsimp only [m', c] at hex
  rw [heq]
  exact hex

end Exr.FloatModelRound

namespace Exr.FloatModelRound

theorem roundWithAccuracy_binary64_real_value_error
    (sign : Sign) (m : Nat) (hm : 0 < m) (e : Int) (acc : Accuracy) (δ : ℝ)
    (hδ : AccuracyMatches acc δ)
    (hT : e ≤ Format.binary64.targetExponent (totalExponent m e)) :
    ∃ y, unpackedValue (UnpackedFloat.roundWithAccuracy Format.binary64 sign m e acc) = some y ∧
      |y - Exr.SpectralRound.signValue sign * ((m : ℝ) + δ) *
          (2 : ℝ) ^ ((e : ℤ) : ℝ)| ≤
        (1 / 2 : ℝ) * (2 : ℝ) ^ ((exp64 m e : ℤ) : ℝ) := by
  let y : ℝ := Exr.SpectralRound.signValue sign * (roundedAcc64 m e acc : ℝ) *
    (2 : ℝ) ^ ((exp64 m e : ℤ) : ℝ)
  refine ⟨y, ?_, ?_⟩
  · exact roundWithAccuracy_binary64_acc_eq_shifted sign m hm e acc hT
  · set s : Nat := shift64 m e
    set e1 : Int := exp64 m e
    have he1 : e1 = e + (s : Int) := rfl
    have h2pow_pos : (0 : ℝ) < (2 : ℝ) ^ (s : ℝ) :=
      Real.rpow_pos_of_pos (by norm_num : (0 : ℝ) < 2) _
    have h2pow_nat_pos : (0 : ℝ) < (2 : ℝ) ^ s := by positivity
    have hpow_int_nat : (2 : ℝ) ^ (s : ℝ) = (2 : ℝ) ^ s := by
      exact Real.rpow_natCast (2 : ℝ) s
    have hpow : (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        (2 : ℝ) ^ ((e1 : ℤ) : ℝ) / (2 : ℝ) ^ s := by
      have hcast : ((e1 : ℤ) : ℝ) = ((e : ℤ) : ℝ) + (s : ℝ) := by
        rw [he1]; push_cast; ring
      have hmul : (2 : ℝ) ^ ((e1 : ℤ) : ℝ) =
          (2 : ℝ) ^ ((e : ℤ) : ℝ) * (2 : ℝ) ^ s := by
        rw [hcast, Real.rpow_add (by norm_num : (0 : ℝ) < 2), hpow_int_nat]
      rw [hmul]
      field_simp [ne_of_gt h2pow_nat_pos]
    have hexact : ((m : ℝ) + δ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        (((m : ℝ) + δ) / (2 : ℝ) ^ s) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) := by
      rw [hpow]
      field_simp [ne_of_gt h2pow_nat_pos]
    have hdiff : y - Exr.SpectralRound.signValue sign * ((m : ℝ) + δ) *
          (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        Exr.SpectralRound.signValue sign *
          ((roundedAcc64 m e acc : ℝ) - ((m : ℝ) + δ) / (2 : ℝ) ^ s) *
          (2 : ℝ) ^ ((e1 : ℤ) : ℝ) := by
      unfold y
      rw [show Exr.SpectralRound.signValue sign * ((m : ℝ) + δ) *
            (2 : ℝ) ^ ((e : ℤ) : ℝ) =
          Exr.SpectralRound.signValue sign * (((m : ℝ) + δ) *
            (2 : ℝ) ^ ((e : ℤ) : ℝ)) by ring]
      rw [hexact]
      ring
    have hcore : |(roundedAcc64 m e acc : ℝ) - ((m : ℝ) + δ) / (2 : ℝ) ^ s| ≤ 1 / 2 := by
      simpa [roundedAcc64, s, shift64] using
        ofMantissaAndAccuracy_shift_roundedMantissa_error_real m acc δ (shift64 m e) hδ
    have h2e1_pos : (0 : ℝ) < (2 : ℝ) ^ ((e1 : ℤ) : ℝ) :=
      Real.rpow_pos_of_pos (by norm_num : (0 : ℝ) < 2) _
    have habs_sign : |Exr.SpectralRound.signValue sign| = 1 := by
      cases sign <;> norm_num [Exr.SpectralRound.signValue]
    rw [hdiff, abs_mul, abs_mul, habs_sign, one_mul, abs_of_pos h2e1_pos]
    calc
      |(roundedAcc64 m e acc : ℝ) - ((m : ℝ) + δ) / (2 : ℝ) ^ s| *
            (2 : ℝ) ^ ((e1 : ℤ) : ℝ)
          ≤ (1 / 2) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) := by
            exact mul_le_mul_of_nonneg_right hcore h2e1_pos.le
      _ = (1 / 2) * (2 : ℝ) ^ ((exp64 m e : ℤ) : ℝ) := by
            simp [e1]

end Exr.FloatModelRound

namespace Exr.FloatModelRound

theorem accuracyOfFraction_matches (r m2 : Nat) (hm2 : 0 < m2) (hrm : r < m2) :
    AccuracyMatches (UnpackedFloat.accuracyOfFraction r m2) ((r : ℝ) / (m2 : ℝ)) := by
  unfold UnpackedFloat.accuracyOfFraction
  by_cases hr : r = 0
  · simp [hr, AccuracyMatches]
  · simp only [hr, ite_false]
    have hm2R : (0 : ℝ) < (m2 : ℝ) := by exact_mod_cast hm2
    have hrR : (0 : ℝ) < (r : ℝ) := by exact_mod_cast Nat.pos_of_ne_zero hr
    have hrmR : (r : ℝ) < (m2 : ℝ) := by exact_mod_cast hrm
    have hδpos : 0 < (r : ℝ) / (m2 : ℝ) := div_pos hrR hm2R
    have hδlt1 : (r : ℝ) / (m2 : ℝ) < 1 := by
      rw [div_lt_one hm2R]
      exact hrmR
    generalize hcmp : compare (2 * r) m2 = ord
    cases ord with
    | lt =>
        have hlt : 2 * r < m2 := Std.compare_eq_lt.mp hcmp
        have h2 : ((2 * r : Nat) : ℝ) < (m2 : ℝ) := by exact_mod_cast hlt
        have hδlt : (r : ℝ) / (m2 : ℝ) < 1 / 2 := by
          rw [div_lt_iff₀ hm2R]
          push_cast at h2
          linarith
        simp only [AccuracyMatches]
        exact ⟨hδpos, hδlt⟩
    | eq =>
        have heq : 2 * r = m2 := Std.compare_eq_eq_iff_eq.mp hcmp
        have hδeq : (r : ℝ) / (m2 : ℝ) = 1 / 2 := by
          have h2 : ((2 * r : Nat) : ℝ) = (m2 : ℝ) := by exact_mod_cast heq
          field_simp [ne_of_gt hm2R]
          push_cast at h2
          linarith
        simp only [AccuracyMatches]
        exact hδeq
    | gt =>
        have hgt : m2 < 2 * r := Std.compare_eq_gt.mp hcmp
        have h2 : (m2 : ℝ) < ((2 * r : Nat) : ℝ) := by exact_mod_cast hgt
        have hδgt : 1 / 2 < (r : ℝ) / (m2 : ℝ) := by
          rw [lt_div_iff₀ hm2R]
          push_cast at h2
          linarith
        simp only [AccuracyMatches]
        exact ⟨hδgt, hδlt1⟩

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem totalExponent_unfold (m : Nat) (e : Int) :
    totalExponent m e = (m.log2 : Int) + 1 + e := rfl

private theorem divCore_reduce (m1 : Nat) (e1 : Int) (m2 : Nat) (e2 : Int) :
    let T := min (e1 - e2)
      (Format.binary64.targetExponent (totalExponent m1 e1 - totalExponent m2 e2))
    let S := (e1 - e2 - T).toNat
    UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2 =
      ((m1 <<< S) / m2, T, UnpackedFloat.accuracyOfFraction ((m1 <<< S) % m2) m2) := rfl

private theorem shiftLeft_eq_mul_pow (a s : Nat) : a <<< s = a * 2 ^ s :=
  Nat.shiftLeft_eq a s

theorem divCore_four_pow52_of_target_gt (m1 : Nat) (e1 : Int) (m2 : Nat) (e2 : Int)
    (hm1 : 0 < m1) (hm2 : 0 < m2)
    (hTgt : let res := UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2
            (-1074 : Int) < res.2.1) :
    let res := UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2
    2 ^ 52 ≤ res.1 := by
  dsimp only [UnpackedFloat.divCore] at hTgt ⊢
  set eDiff : Int := e1 - e2
  set D : Int := totalExponent m1 e1 - totalExponent m2 e2
  set T : Int := min eDiff (Format.binary64.targetExponent D)
  set S : Nat := (eDiff - T).toNat
  set M : Nat := m1 <<< S
  set m : Nat := M / m2
  have hTle : T ≤ eDiff := by simp [T]
  have hTleD : T ≤ Format.binary64.targetExponent D := by simp [T]
  have hTgtD : (-1074 : Int) < Format.binary64.targetExponent D := lt_of_lt_of_le hTgt hTleD
  have hTargetD : Format.binary64.targetExponent D = D - 53 := by
    have hmaxEq : Format.binary64.targetExponent D = max (D - 53) (-1074) := by
      unfold Format.targetExponent Format.minExponent Format.mantissaBits
      norm_num [Format.binary64]
    have hle : -1074 ≤ D - 53 := by
      by_contra hnot
      have hlt : D - 53 ≤ -1074 := by omega
      have hmax : max (D - 53) (-1074) = -1074 := max_eq_right hlt
      rw [hmaxEq, hmax] at hTgtD
      omega
    rw [hmaxEq]
    exact max_eq_left hle
  have hDunfold : D = (m1.log2 : Int) - (m2.log2 : Int) + eDiff := by
    simp only [D, eDiff, totalExponent_unfold]
    ring
  have hlog1lo : 2 ^ m1.log2 ≤ m1 := Nat.log2_self_le (Nat.ne_of_gt hm1)
  have hlog1hi : m1 < 2 ^ (m1.log2 + 1) := Nat.lt_log2_self
  have hlog2lo : 2 ^ m2.log2 ≤ m2 := Nat.log2_self_le (Nat.ne_of_gt hm2)
  have hlog2hi : m2 < 2 ^ (m2.log2 + 1) := Nat.lt_log2_self
  by_cases hTe : T = eDiff
  · -- S = 0, quotient bound from D - 53 >= T
    have hLe : D - 53 ≥ eDiff := by
      have := hTleD
      rw [hTargetD] at this
      omega
    have hlogdiff : (53 : Int) + (m2.log2 : Int) ≤ (m1.log2 : Int) := by
      rw [hDunfold] at hLe
      omega
    have hlogdiffN : m2.log2 + 53 ≤ m1.log2 := by
      have h' : ((m2.log2 + 53 : Nat) : Int) ≤ (m1.log2 : Int) := by
        have hcast : (53 : Int) + (m2.log2 : Int) = ((m2.log2 + 53 : Nat) : Int) := by
          push_cast; ring
        have h2 := hlogdiff
        rw [hcast] at h2
        exact h2
      exact_mod_cast h' 
    have hS0 : S = 0 := by
      simp only [S, hTe]
      rw [show eDiff - eDiff = 0 by ring]
      rfl
    have hM : M = m1 := by
      simp [M, hS0]
    have hm_eq : m = m1 / m2 := by simp only [m, hM]
    rw [hm_eq]
    apply Nat.le_div_iff_mul_le hm2 |>.mpr
    have hpow : 2 ^ (m2.log2 + 53) = 2 ^ 52 * 2 ^ (m2.log2 + 1) := by
      rw [show m2.log2 + 53 = 52 + (m2.log2 + 1) by omega, Nat.pow_add]
    have hprod_lt : 2 ^ 52 * m2 < 2 ^ (m2.log2 + 53) := by
      rw [hpow]
      exact Nat.mul_lt_mul_of_pos_left hlog2hi (by positivity)
    have hpowle : 2 ^ (m2.log2 + 53) ≤ 2 ^ m1.log2 := by
      exact Nat.pow_le_pow_right (by decide) hlogdiffN
    exact le_of_lt (lt_of_lt_of_le hprod_lt (le_trans hpowle hlog1lo))
  · -- T = targetExponent D, hence S = 53 + log2 m2 - log2 m1
    have hTval : T = D - 53 := by
      have hTmin : T = Format.binary64.targetExponent D := by
        have hnotle : ¬ eDiff ≤ Format.binary64.targetExponent D := by
          intro hle
          apply hTe
          simp [T, min_eq_left hle]
        exact min_eq_right (le_of_lt (lt_of_not_ge hnotle))
      rw [hTmin, hTargetD]
    have hST : (S : Int) = 53 + (m2.log2 : Int) - (m1.log2 : Int) := by
      have hSdef : (S : Int) = eDiff - T := Int.toNat_sub_of_le hTle
      rw [hSdef, hTval, hDunfold]
      ring
    have hnonneg : 0 ≤ 53 + (m2.log2 : Int) - (m1.log2 : Int) := by
      rw [← hST]
      exact_mod_cast Nat.zero_le S
    have ha_le : m1.log2 ≤ m2.log2 + 53 := by
      have : (m1.log2 : Int) ≤ (m2.log2 : Int) + 53 := by omega
      exact_mod_cast this
    have haS : m1.log2 + S = m2.log2 + 53 := by
      have hInt : ((m1.log2 + S : Nat) : Int) = ((m2.log2 + 53 : Nat) : Int) := by
        push_cast
        rw [hST]
        ring
      exact_mod_cast hInt
    rw [show m = M / m2 from rfl]
    apply Nat.le_div_iff_mul_le hm2 |>.mpr
    have hpow : 2 ^ (m2.log2 + 53) = 2 ^ m1.log2 * 2 ^ S := by
      rw [← Nat.pow_add, haS]
    have h2pow1 : (2 : Nat) ^ (m2.log2 + 53) = 2 ^ 52 * 2 ^ (m2.log2 + 1) := by
      rw [show m2.log2 + 53 = 52 + (m2.log2 + 1) by omega, Nat.pow_add]
    have hprod_lt : 2 ^ 52 * m2 < 2 ^ (m2.log2 + 53) := by
      rw [h2pow1]
      exact Nat.mul_lt_mul_of_pos_left hlog2hi (by positivity)
    have hM_eq : M = m1 * 2 ^ S := by
      simp [M, Nat.shiftLeft_eq]
    have hpowle : 2 ^ (m2.log2 + 53) ≤ M := by
      rw [hpow, hM_eq]
      exact Nat.mul_le_mul_right _ hlog1lo
    exact le_of_lt (lt_of_lt_of_le hprod_lt hpowle)

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem divCore_target_le_targetExponent (m1 : Nat) (e1 : Int)
    (m2 : Nat) (e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2) :
    let res := UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2
    res.2.1 ≤ Format.binary64.targetExponent (totalExponent res.1 res.2.1) := by
  dsimp only [UnpackedFloat.divCore]
  set eDiff : Int := e1 - e2
  set D : Int := totalExponent m1 e1 - totalExponent m2 e2
  set T : Int := min eDiff (Format.binary64.targetExponent D)
  set S : Nat := (eDiff - T).toNat
  set M : Nat := m1 <<< S
  set m : Nat := M / m2
  by_cases hgt : (-1074 : Int) < T
  · have hm52 : 2 ^ 52 ≤ m := by
      have h := divCore_four_pow52_of_target_gt m1 e1 m2 e2 hm1 hm2
      dsimp only [UnpackedFloat.divCore] at h
      -- convert h to our sets
      simpa [eDiff, D, T, S, M, m] using h hgt
    have hmpos : 0 < m := by omega
    rw [targetExp64']
    have hlog : 52 ≤ m.log2 := (Nat.le_log2 (Nat.ne_of_gt hmpos)).mpr hm52
    have hlogInt : (52 : Int) ≤ (m.log2 : Int) := by exact_mod_cast hlog
    have hge : T ≤ (m.log2 : Int) + T - 52 := by omega
    exact le_trans hge (le_max_left _ _)
  · have hTle : T ≤ -1074 := by omega
    unfold Format.targetExponent
    exact le_trans hTle (le_max_right _ _)

private theorem divCore_value_relation (m1 : Nat) (e1 : Int) (m2 : Nat) (e2 : Int)
    (hm2 : 0 < m2) :
    let res := UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2
    let T := res.2.1
    let m := res.1
    let S := (e1 - e2 - T).toNat
    let r := (m1 <<< S) % m2
    (m1 : ℝ) / (m2 : ℝ) * (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ) =
      ((m : ℝ) + (r : ℝ) / (m2 : ℝ)) * (2 : ℝ) ^ ((T : ℤ) : ℝ) := by
  dsimp only [UnpackedFloat.divCore]
  set eDiff : Int := e1 - e2
  set D : Int := totalExponent m1 e1 - totalExponent m2 e2
  set T : Int := min eDiff (Format.binary64.targetExponent D)
  set S : Nat := (eDiff - T).toNat
  set M : Nat := m1 <<< S
  set m : Nat := M / m2
  set r : Nat := M % m2
  have hTle : T ≤ eDiff := by simp [T]
  have hS : (S : Int) = eDiff - T := Int.toNat_sub_of_le hTle
  have hm2R : (0 : ℝ) < (m2 : ℝ) := by exact_mod_cast hm2
  have hm2ne : (m2 : ℝ) ≠ 0 := ne_of_gt hm2R
  have hpowS : (2 : ℝ) ^ (S : ℝ) = (2 : ℝ) ^ S := by
    exact Real.rpow_natCast (2 : ℝ) S
  have hdiff : eDiff = T + (S : Int) := by omega
  have hpow : (2 : ℝ) ^ (((eDiff : Int) : ℤ) : ℝ) =
      (2 : ℝ) ^ (((T : Int) : ℤ) : ℝ) * (2 : ℝ) ^ S := by
    have hcast : (((eDiff : Int) : ℤ) : ℝ) =
        (((T : Int) : ℤ) : ℝ) + (S : ℝ) := by
      rw [hdiff]
      push_cast
      ring
    rw [hcast, Real.rpow_add (by norm_num : (0 : ℝ) < 2), hpowS]
  have hMshift : M = m1 * 2 ^ S := by
    simp [M, Nat.shiftLeft_eq]
  have hMdiv : M = m2 * m + r := (Nat.div_add_mod M m2).symm
  have hMcast : (M : ℝ) = (m1 : ℝ) * (2 : ℝ) ^ S := by
    have := congrArg (fun x : Nat => (x : ℝ)) hMshift
    simpa [Nat.cast_mul, Nat.cast_pow] using this
  have hdivcast : (M : ℝ) = (m2 : ℝ) * (m : ℝ) + (r : ℝ) := by
    have := congrArg (fun x : Nat => (x : ℝ)) hMdiv
    simpa [Nat.cast_add, Nat.cast_mul] using this
  rw [hpow]
  have hleft : (m1 : ℝ) / (m2 : ℝ) *
      ((2 : ℝ) ^ (((T : Int) : ℤ) : ℝ) * (2 : ℝ) ^ S) =
      ((m1 : ℝ) * (2 : ℝ) ^ S / (m2 : ℝ)) * (2 : ℝ) ^ (((T : Int) : ℤ) : ℝ) := by
    field_simp [hm2ne]
  rw [hleft, ← hMcast, hdivcast]
  field_simp [hm2ne]

end Exr.FloatModelRound

namespace Exr.FloatModelRound

theorem roundedMantissa_zero_of_zero_roundfalse
    (em : ExtendedMantissa) (hm : em.mantissa = 0) (hr : em.roundBit = false) :
    ∀ m : Nat, ((em >>> m).roundedMantissa) = 0 := by
  obtain ⟨man, rb, sb⟩ := em
  simp only at hm hr
  subst hm
  subst hr
  let em0 : ExtendedMantissa := { mantissa := 0, roundBit := false, stickyBit := sb }
  have hfix : ExtendedMantissa.shiftRightOne em0 = em0 := by
    cases sb <;> simp [em0, ExtendedMantissa.shiftRightOne]
  have hrepeat : ∀ k : Nat, (em0 >>> k) = em0 := by
    intro k
    induction k with
    | zero => rw [extendedMantissa_shift_zero]
    | succ k ih =>
        change ExtendedMantissa.shiftRightOne (em0 >>> k) = em0
        rw [ih, hfix]
  intro m
  change (em0 >>> m).roundedMantissa = 0
  rw [hrepeat m]
  cases sb <;> simp [em0, ExtendedMantissa.roundedMantissa,
    ExtendedMantissa.accuracy, Accuracy.roundToNearestEven]

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem targetExponent_zero_of_le (e : Int) (he : e ≤ -1074) :
    Format.binary64.targetExponent (totalExponent 0 e) = -1074 := by
  rw [targetExp64']
  simp [Nat.log2]
  omega

private theorem targetExponent_one_neg1074 :
    Format.binary64.targetExponent (totalExponent 1 (-1074)) = -1074 := by
  rw [targetExp64']
  norm_num

private theorem roundWithAccuracy_zero_at_minSub_gt (sign : Sign) :
    unpackedValue (UnpackedFloat.roundWithAccuracy Format.binary64 sign 0 (-1074)
        (.inexact .gt)) =
      some (Exr.SpectralRound.signValue sign * (1 : ℝ) *
        (2 : ℝ) ^ (((-1074 : ℤ) : ℝ))) := by
  unfold UnpackedFloat.roundWithAccuracy
  unfold UnpackedFloat.shiftToTargetExponent UnpackedFloat.shiftToExponent
  rw [targetExponent_zero_of_le (-1074) (by omega)]
  simp [extendedMantissa_shift_zero, ExtendedMantissa.roundedMantissa,
    ExtendedMantissa.accuracy, Accuracy.roundToNearestEven,
    ExtendedMantissa.ofMantissaAndAccuracy, targetExponent_one_neg1074]
  cases sign <;> simp [Exr.SpectralRound.unpackedValue, Exr.SpectralRound.signValue]

private theorem roundWithAccuracy_zero_at_minSub_not_gt (sign : Sign) (acc : Accuracy)
    (hacc : acc ≠ .inexact .gt) :
    unpackedValue (UnpackedFloat.roundWithAccuracy Format.binary64 sign 0 (-1074) acc) =
      some 0 := by
  cases acc with
  | exact =>
      unfold UnpackedFloat.roundWithAccuracy
      unfold UnpackedFloat.shiftToTargetExponent UnpackedFloat.shiftToExponent
      simp [targetExponent_zero_of_le (-1074) (by omega),
        extendedMantissa_shift_zero, ExtendedMantissa.roundedMantissa,
        ExtendedMantissa.accuracy, Accuracy.roundToNearestEven,
        ExtendedMantissa.ofMantissaAndAccuracy, Exr.SpectralRound.unpackedValue]
  | inexact ord =>
      cases ord with
      | lt =>
          unfold UnpackedFloat.roundWithAccuracy
          unfold UnpackedFloat.shiftToTargetExponent UnpackedFloat.shiftToExponent
          simp [targetExponent_zero_of_le (-1074) (by omega),
            extendedMantissa_shift_zero, ExtendedMantissa.roundedMantissa,
            ExtendedMantissa.accuracy, Accuracy.roundToNearestEven,
            ExtendedMantissa.ofMantissaAndAccuracy, Exr.SpectralRound.unpackedValue]
      | eq =>
          unfold UnpackedFloat.roundWithAccuracy
          unfold UnpackedFloat.shiftToTargetExponent UnpackedFloat.shiftToExponent
          simp [targetExponent_zero_of_le (-1074) (by omega),
            extendedMantissa_shift_zero, ExtendedMantissa.roundedMantissa,
            ExtendedMantissa.accuracy, Accuracy.roundToNearestEven,
            ExtendedMantissa.ofMantissaAndAccuracy, Exr.SpectralRound.unpackedValue]
      | gt => exact (hacc rfl).elim

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem rangeBit_false_of_shift_pos_zero (acc : Accuracy) (s : Nat) (hs : 0 < s) :
    (ExtendedMantissa.ofMantissaAndAccuracy 0 acc >>> s).roundBit = false := by
  have hsne : s ≠ 0 := Nat.ne_of_gt hs
  obtain ⟨k, hk⟩ := Nat.exists_eq_succ_of_ne_zero hsne
  rw [hk]
  change (ExtendedMantissa.shiftRightOne
    (ExtendedMantissa.ofMantissaAndAccuracy 0 acc >>> k)).roundBit = false
  simp [ExtendedMantissa.shiftRightOne, ofMantissaAndAccuracy_shift_mantissa_acc]

private theorem roundWithAccuracy_zero_below_min (sign : Sign) (acc : Accuracy) (e : Int)
    (he : e < -1074) :
    unpackedValue (UnpackedFloat.roundWithAccuracy Format.binary64 sign 0 e acc) = some 0 := by
  let S : Nat := (-1074 - e).toNat
  have hEle : e ≤ -1074 := by omega
  have hSval : (S : Int) = -1074 - e := by
    simpa [S] using Int.toNat_sub_of_le (show e ≤ (-1074 : Int) by omega)
  have hSpos : 0 < S := by
    have hpos : (0 : Int) < (S : Int) := by omega
    exact_mod_cast hpos
  have hExp : e + (S : Int) = -1074 := by omega
  have hmax : max (-1074 - e) (0 : Int) = -1074 - e := by
    apply max_eq_left
    omega
  have hExp2 : e + (-1074 - e) = -1074 := by omega
  have hround : ((ExtendedMantissa.ofMantissaAndAccuracy 0 acc >>> S).roundedMantissa) = 0 := by
    have hm : (ExtendedMantissa.ofMantissaAndAccuracy 0 acc >>> S).mantissa = 0 := by
      rw [ofMantissaAndAccuracy_shift_mantissa_acc]
      simp
    have hrb : (ExtendedMantissa.ofMantissaAndAccuracy 0 acc >>> S).roundBit = false :=
      rangeBit_false_of_shift_pos_zero acc S hSpos
    have hz := roundedMantissa_zero_of_zero_roundfalse
      (ExtendedMantissa.ofMantissaAndAccuracy 0 acc >>> S) hm hrb 0
    simpa [extendedMantissa_shift_zero] using hz
  unfold UnpackedFloat.roundWithAccuracy
  unfold UnpackedFloat.shiftToTargetExponent UnpackedFloat.shiftToExponent
  rw [targetExponent_zero_of_le e hEle]
  dsimp only
  rw [hround]
  simp [hmax, hExp2, targetExponent_zero_of_le (-1074) (by omega),
    extendedMantissa_shift_zero, ExtendedMantissa.ofMantissaAndAccuracy,
    Exr.SpectralRound.unpackedValue]

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem exp64_zero_of_le (e : Int) (he : e ≤ -1074) : exp64 0 e = -1074 := by
  unfold exp64 shift64
  rw [targetExponent_zero_of_le e he]
  set S : Nat := (-1074 - e).toNat
  have hS : (S : Int) = -1074 - e := Int.toNat_sub_of_le he
  omega

private theorem abs_signValue' (s : Sign) :
    |Exr.SpectralRound.signValue s| = 1 := by
  cases s <;> norm_num [Exr.SpectralRound.signValue]

private theorem two_pow_le_half_of_lt (e : Int) (he : e < -1074) :
    (2 : ℝ) ^ ((e : ℤ) : ℝ) ≤ (1 / 2 : ℝ) * (2 : ℝ) ^ (((-1074 : ℤ) : ℝ)) := by
  have hle : ((e : ℤ) : ℝ) ≤ (((-1075 : ℤ) : ℝ)) := by
    exact_mod_cast (show e ≤ (-1075 : Int) by omega)
  have h1 := Real.rpow_le_rpow_of_exponent_le (by norm_num : (1 : ℝ) ≤ 2) hle
  have h2 : (2 : ℝ) ^ (((-1075 : ℤ) : ℝ)) =
      (1 / 2 : ℝ) * (2 : ℝ) ^ (((-1074 : ℤ) : ℝ)) := by
    have hcast : (((-1075 : ℤ) : ℝ)) =
        (((-1074 : ℤ) : ℝ)) + (-1 : ℝ) := by
      push_cast; ring
    rw [hcast, Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
    have hneg : (2 : ℝ) ^ (-1 : ℝ) = 1 / 2 := by
      rw [Real.rpow_neg_one]
      norm_num
    rw [hneg]
    ring
  exact le_trans h1 (le_of_eq h2)

private theorem roundWithAccuracy_zero_value_error
    (sign : Sign) (e : Int) (acc : Accuracy) (δ : ℝ)
    (he : e ≤ -1074) (hδ : AccuracyMatches acc δ) :
    ∃ y, unpackedValue (UnpackedFloat.roundWithAccuracy Format.binary64 sign 0 e acc) = some y ∧
      |y - Exr.SpectralRound.signValue sign * δ *
          (2 : ℝ) ^ ((e : ℤ) : ℝ)| ≤
        (1 / 2 : ℝ) * (2 : ℝ) ^ ((exp64 0 e : ℤ) : ℝ) := by
  rw [exp64_zero_of_le e he]
  by_cases hEm : e = -1074
  · subst e
    by_cases hgt : acc = .inexact .gt
    · subst hgt
      have hy := roundWithAccuracy_zero_at_minSub_gt sign
      refine ⟨Exr.SpectralRound.signValue sign * (1 : ℝ) *
          (2 : ℝ) ^ (((-1074 : ℤ) : ℝ)), hy, ?_⟩
      have hδgt : 1 / 2 < δ := by
        have h := hδ
        simp [AccuracyMatches] at h
        simpa using h.1
      have hδlt : δ < 1 := by
        have h := hδ
        simp [AccuracyMatches] at h
        exact h.2
      have hdiff : Exr.SpectralRound.signValue sign * (1 : ℝ) *
            (2 : ℝ) ^ (((-1074 : ℤ) : ℝ)) -
          Exr.SpectralRound.signValue sign * δ *
            (2 : ℝ) ^ (((-1074 : ℤ) : ℝ)) =
          Exr.SpectralRound.signValue sign * (1 - δ) *
            (2 : ℝ) ^ (((-1074 : ℤ) : ℝ)) := by ring
      have hpowpos : (0 : ℝ) < (2 : ℝ) ^ (((-1074 : ℤ) : ℝ)) :=
        Real.rpow_pos_of_pos (by norm_num : (0 : ℝ) < 2) _
      have hpos1 : (0 : ℝ) < 1 - δ := by linarith
      rw [hdiff, abs_mul, abs_mul, abs_signValue', one_mul,
        abs_of_pos hpos1, abs_of_pos hpowpos]
      exact mul_le_mul_of_nonneg_right (by linarith) hpowpos.le
    · have hy := roundWithAccuracy_zero_at_minSub_not_gt sign acc hgt
      refine ⟨0, hy, ?_⟩
      have hdiff : (0 : ℝ) - Exr.SpectralRound.signValue sign * δ *
            (2 : ℝ) ^ (((-1074 : ℤ) : ℝ)) =
          -(Exr.SpectralRound.signValue sign * δ *
            (2 : ℝ) ^ (((-1074 : ℤ) : ℝ))) := by ring
      have hpowpos : (0 : ℝ) < (2 : ℝ) ^ (((-1074 : ℤ) : ℝ)) :=
        Real.rpow_pos_of_pos (by norm_num : (0 : ℝ) < 2) _
      have hδle : δ ≤ 1 / 2 := by
        cases acc with
        | exact =>
            have h0 : δ = 0 := by simpa [AccuracyMatches] using hδ
            linarith
        | inexact ord =>
            cases ord with
            | lt =>
                have := hδ
                simp [AccuracyMatches] at this
                linarith
            | eq =>
                have h0 : δ = 1 / 2 := by simpa [AccuracyMatches] using hδ
                linarith
            | gt => exact (hgt rfl).elim
      have hδnn : 0 ≤ δ := accMatches_nonneg acc δ hδ
      rw [hdiff, abs_neg, abs_mul, abs_mul, abs_signValue', one_mul,
        abs_of_nonneg hδnn, abs_of_pos hpowpos]
      exact mul_le_mul_of_nonneg_right hδle hpowpos.le
  · have hlt : e < -1074 := by omega
    have hy := roundWithAccuracy_zero_below_min sign acc e hlt
    refine ⟨0, hy, ?_⟩
    have hdiff : (0 : ℝ) - Exr.SpectralRound.signValue sign * δ *
          (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        -(Exr.SpectralRound.signValue sign * δ *
          (2 : ℝ) ^ ((e : ℤ) : ℝ)) := by ring
    have hpowpos : (0 : ℝ) < (2 : ℝ) ^ ((e : ℤ) : ℝ) :=
      Real.rpow_pos_of_pos (by norm_num : (0 : ℝ) < 2) _
    have hδnn : 0 ≤ δ := accMatches_nonneg acc δ hδ
    rw [hdiff, abs_neg, abs_mul, abs_mul, abs_signValue', one_mul,
      abs_of_nonneg hδnn, abs_of_pos hpowpos]
    have hδle1 : δ ≤ 1 := le_of_lt (accMatches_lt_one acc δ hδ)
    have hpowle := two_pow_le_half_of_lt e hlt
    calc
      δ * (2 : ℝ) ^ ((e : ℤ) : ℝ) ≤ 1 * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
            exact mul_le_mul_of_nonneg_right hδle1 hpowpos.le
      _ = (2 : ℝ) ^ ((e : ℤ) : ℝ) := one_mul _
      _ ≤ (1 / 2 : ℝ) * (2 : ℝ) ^ (((-1074 : ℤ) : ℝ)) := hpowle

end Exr.FloatModelRound

namespace Exr.FloatModelRound

theorem unpacked_div_finite_value_error
    (s1 s2 : Sign) (m1 m2 : Nat) (e1 e2 : Int)
    (hm1 : 0 < m1) (hm2 : 0 < m2) :
    let res := UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2
    ∃ y, unpackedValue
        (UnpackedFloat.div Format.binary64
          (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2)) = some y ∧
      |y - Exr.SpectralRound.signValue (s1 / s2) *
          ((m1 : ℝ) / (m2 : ℝ)) *
          (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ)| ≤
        (1 / 2 : ℝ) * (2 : ℝ) ^ ((exp64 res.1 res.2.1 : ℤ) : ℝ) := by
  let eDiff : Int := e1 - e2
  let D : Int := totalExponent m1 e1 - totalExponent m2 e2
  let T : Int := min eDiff (Format.binary64.targetExponent D)
  let S : Nat := (eDiff - T).toNat
  let M : Nat := m1 <<< S
  let m : Nat := M / m2
  let r : Nat := M % m2
  let acc : Accuracy := UnpackedFloat.accuracyOfFraction r m2
  let sign : Sign := s1 / s2
  let δ : ℝ := (r : ℝ) / (m2 : ℝ)
  change ∃ y, unpackedValue
        (UnpackedFloat.div Format.binary64
          (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2)) = some y ∧
      |y - Exr.SpectralRound.signValue (s1 / s2) *
          ((m1 : ℝ) / (m2 : ℝ)) *
          (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ)| ≤
        (1 / 2 : ℝ) * (2 : ℝ) ^ ((exp64 m T : ℤ) : ℝ)
  have hres_eq : UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2 = (m, T, acc) := by
    rfl
  have hdiv_eq : UnpackedFloat.div Format.binary64
        (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2) =
      UnpackedFloat.roundWithAccuracy Format.binary64 sign m T acc := by
    simp [UnpackedFloat.div, hres_eq, sign]
  have hrm : r < m2 := Nat.mod_lt M hm2
  have hδ : AccuracyMatches acc δ := by
    simpa [acc, δ] using accuracyOfFraction_matches r m2 hm2 hrm
  have hvalrel : (m1 : ℝ) / (m2 : ℝ) * (2 : ℝ) ^ (((eDiff : Int) : ℤ) : ℝ) =
      ((m : ℝ) + δ) * (2 : ℝ) ^ ((T : ℤ) : ℝ) := by
    have hTle : T ≤ eDiff := by simp [T]
    have hS : (S : Int) = eDiff - T := Int.toNat_sub_of_le hTle
    have hm2R : (0 : ℝ) < (m2 : ℝ) := by exact_mod_cast hm2
    have hm2ne : (m2 : ℝ) ≠ 0 := ne_of_gt hm2R
    have hpowS : (2 : ℝ) ^ (S : ℝ) = (2 : ℝ) ^ S := Real.rpow_natCast (2 : ℝ) S
    have hdiff : eDiff = T + (S : Int) := by omega
    have hpow : (2 : ℝ) ^ (((eDiff : Int) : ℤ) : ℝ) =
        (2 : ℝ) ^ (((T : Int) : ℤ) : ℝ) * (2 : ℝ) ^ S := by
      have hcast : (((eDiff : Int) : ℤ) : ℝ) =
          (((T : Int) : ℤ) : ℝ) + (S : ℝ) := by
        rw [hdiff]; push_cast; ring
      rw [hcast, Real.rpow_add (by norm_num : (0 : ℝ) < 2), hpowS]
    have hMshift : M = m1 * 2 ^ S := by
      simp [M, Nat.shiftLeft_eq]
    have hMdiv : M = m2 * m + r := by
      simpa [m, r] using (Nat.div_add_mod M m2).symm
    have hMcast : (M : ℝ) = (m1 : ℝ) * (2 : ℝ) ^ S := by
      have := congrArg (fun x : Nat => (x : ℝ)) hMshift
      simpa [Nat.cast_mul, Nat.cast_pow] using this
    have hdivcast : (M : ℝ) = (m2 : ℝ) * (m : ℝ) + (r : ℝ) := by
      have := congrArg (fun x : Nat => (x : ℝ)) hMdiv
      simpa [Nat.cast_add, Nat.cast_mul] using this
    rw [hpow]
    have hleft : (m1 : ℝ) / (m2 : ℝ) *
        ((2 : ℝ) ^ (((T : Int) : ℤ) : ℝ) * (2 : ℝ) ^ S) =
        ((m1 : ℝ) * (2 : ℝ) ^ S / (m2 : ℝ)) *
          (2 : ℝ) ^ (((T : Int) : ℤ) : ℝ) := by
      field_simp [hm2ne]
    rw [hleft, ← hMcast, hdivcast]
    simp only [δ]
    field_simp [hm2ne]
  have hExactRew : Exr.SpectralRound.signValue sign * ((m : ℝ) + δ) *
        (2 : ℝ) ^ ((T : ℤ) : ℝ) =
      Exr.SpectralRound.signValue sign * ((m1 : ℝ) / (m2 : ℝ)) *
        (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ) := by
    have hediff : eDiff = e1 - e2 := rfl
    calc
      Exr.SpectralRound.signValue sign * ((m : ℝ) + δ) *
          (2 : ℝ) ^ ((T : ℤ) : ℝ)
          = Exr.SpectralRound.signValue sign *
              (((m : ℝ) + δ) * (2 : ℝ) ^ ((T : ℤ) : ℝ)) := by ring
      _ = Exr.SpectralRound.signValue sign *
              (((m1 : ℝ) / (m2 : ℝ)) *
                (2 : ℝ) ^ (((eDiff : Int) : ℤ) : ℝ)) := by rw [← hvalrel]
      _ = Exr.SpectralRound.signValue sign *
              (((m1 : ℝ) / (m2 : ℝ)) *
                (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ)) := by rw [hediff]
      _ = Exr.SpectralRound.signValue sign * ((m1 : ℝ) / (m2 : ℝ)) *
          (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ) := by ring
  have hcore : ∃ y, unpackedValue
        (UnpackedFloat.roundWithAccuracy Format.binary64 sign m T acc) = some y ∧
      |y - Exr.SpectralRound.signValue sign * ((m : ℝ) + δ) *
          (2 : ℝ) ^ ((T : ℤ) : ℝ)| ≤
        (1 / 2 : ℝ) * (2 : ℝ) ^ ((exp64 m T : ℤ) : ℝ) := by
    by_cases hm : 0 < m
    · have hTleRaw := divCore_target_le_targetExponent m1 e1 m2 e2 hm1 hm2
      have hTle' : T ≤ Format.binary64.targetExponent (totalExponent m T) := by
        simpa [hres_eq] using hTleRaw
      exact roundWithAccuracy_binary64_real_value_error sign m hm T acc δ hδ hTle'
    · have hm0 : m = 0 := Nat.eq_zero_of_not_pos hm
      have hTle : T ≤ -1074 := by
        by_contra hnot
        have hgt : (-1074 : Int) < T := by omega
        have hpow := divCore_four_pow52_of_target_gt m1 e1 m2 e2 hm1 hm2
          (by simpa [hres_eq] using hgt)
        have h52 : 2 ^ 52 ≤ m := by
          simpa [hres_eq] using hpow
        omega
      rcases roundWithAccuracy_zero_value_error sign T acc δ hTle hδ with ⟨y, hy, herr⟩
      refine ⟨y, ?_, ?_⟩
      · simpa [hm0] using hy
      · have hEqm : ((m : ℝ) + δ) = δ := by rw [hm0]; simp
        rw [hEqm]
        have hExp0 : exp64 m T = exp64 0 T := by rw [hm0]
        rw [hExp0]
        exact herr
  rcases hcore with ⟨y, hy, herr⟩
  refine ⟨y, ?_, ?_⟩
  · rw [hdiv_eq]
    exact hy
  · rw [← hExactRew]
    exact herr

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem unpack_pack_zero_aux (s : Sign) :
    Float.Model.unpack (Float.Model.pack (.zero s)) = .zero s := by
  cases s <;> rfl

private theorem unpack_pack_inf_aux (s : Sign) :
    Float.Model.unpack (Float.Model.pack (.infinity s)) = .infinity s := by
  cases s <;> rfl

private theorem unpack_pack_nan_aux :
    Float.Model.unpack (Float.Model.pack (.notANumber)) = .notANumber := by
  rfl

noncomputable def packedValue (f : Float.Model) : Option ℝ := unpackedValue f.unpack

theorem packedValue_of_unpack_zero (f : Float.Model) (s : Sign)
    (h : f.unpack = .zero s) : packedValue f = some 0 := by
  simp [packedValue, h, unpackedValue]

theorem packedValue_of_unpack_inf (f : Float.Model) (s : Sign)
    (h : f.unpack = .infinity s) : packedValue f = none := by
  simp [packedValue, h, unpackedValue]

theorem packedValue_of_unpack_nan (f : Float.Model)
    (h : f.unpack = .notANumber) : packedValue f = none := by
  simp [packedValue, h, unpackedValue]

theorem packedValue_of_unpack_finite (f : Float.Model) (s : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (h : f.unpack = .finite s m e hm) :
    packedValue f = some (Exr.SpectralRound.signValue s * (m : ℝ) *
      (2 : ℝ) ^ ((e : ℤ) : ℝ)) := by
  simp [packedValue, h, unpackedValue]

theorem packedValue_fixed (f : Float.Model) (y : ℝ)
    (h : packedValue f = some y) :
    packedValue f = some y ∧ roundBinary64 y = y :=
  ⟨h, roundBinary64_unpackedValue f y h⟩

theorem roundBinary64_packedValue (f : Float.Model) (y : ℝ)
    (h : packedValue f = some y) : roundBinary64 y = y :=
  roundBinary64_unpackedValue f y h

theorem model_isNaN_of_unpack (f : Float.Model) (h : f.unpack = .notANumber) :
    f.isNaN = true := by
  simp [Float.Model.isNaN, UnpackedFloat.isNaN, h]

theorem model_isInf_of_unpack (f : Float.Model) (s : Sign)
    (h : f.unpack = .infinity s) : f.isInf = true := by
  simp [Float.Model.isInf, UnpackedFloat.isInf, h]

theorem model_isFinite_of_unpack_zero (f : Float.Model) (s : Sign)
    (h : f.unpack = .zero s) : f.isFinite = true := by
  simp [Float.Model.isFinite, UnpackedFloat.isFinite, h]

theorem model_isFinite_of_unpack_finite (f : Float.Model) (s : Sign)
    (m : Nat) (e : Int) (hm : 0 < m) (h : f.unpack = .finite s m e hm) :
    f.isFinite = true := by
  simp [Float.Model.isFinite, UnpackedFloat.isFinite, h]

private theorem sign_neg_neg_aux (s : Sign) : -(-s) = s := by
  cases s <;> rfl

-- Add special values

theorem unpack_model_add_nan_left (a b : Float.Model) (ha : a.unpack = .notANumber) :
    (Float.Model.add a b).unpack = .notANumber := by
  simp [Float.Model.add, ha, UnpackedFloat.add, unpack_pack_nan_aux]

theorem unpack_model_add_nan_right (a b : Float.Model) (hb : b.unpack = .notANumber) :
    (Float.Model.add a b).unpack = .notANumber := by
  cases hun : a.unpack <;> simp [Float.Model.add, hun, hb, UnpackedFloat.add, unpack_pack_nan_aux]

theorem unpack_model_add_inf_inf (a b : Float.Model) (s t : Sign)
    (ha : a.unpack = .infinity s) (hb : b.unpack = .infinity t) :
    (Float.Model.add a b).unpack = if s == t then .infinity s else .notANumber := by
  cases s <;> cases t <;> simp [Float.Model.add, ha, hb, UnpackedFloat.add,
    unpack_pack_inf_aux, unpack_pack_nan_aux]

theorem unpack_model_add_inf_left_finite (a b : Float.Model) (s : Sign)
    (ha : a.unpack = .infinity s) (hb : b.unpack.isFinite = true) :
    (Float.Model.add a b).unpack = .infinity s := by
  cases hun : b.unpack with
  | notANumber => simp [hun, UnpackedFloat.isFinite] at hb
  | infinity t => simp [hun, UnpackedFloat.isFinite] at hb
  | zero t => simp [Float.Model.add, ha, hun, UnpackedFloat.add, unpack_pack_inf_aux]
  | finite t m e hm => simp [Float.Model.add, ha, hun, UnpackedFloat.add, unpack_pack_inf_aux]

theorem unpack_model_add_inf_right_finite (a b : Float.Model) (s : Sign)
    (hb : b.unpack = .infinity s) (ha : a.unpack.isFinite = true) :
    (Float.Model.add a b).unpack = .infinity s := by
  cases hun : a.unpack with
  | notANumber => simp [hun, UnpackedFloat.isFinite] at ha
  | infinity t => simp [hun, UnpackedFloat.isFinite] at ha
  | zero t => simp [Float.Model.add, hun, hb, UnpackedFloat.add, unpack_pack_inf_aux]
  | finite t m e hm => simp [Float.Model.add, hun, hb, UnpackedFloat.add, unpack_pack_inf_aux]

theorem unpack_model_add_zero_zero_same (a b : Float.Model) (s : Sign)
    (ha : a.unpack = .zero s) (hb : b.unpack = .zero s) :
    (Float.Model.add a b).unpack = .zero s := by
  cases s <;> simp [Float.Model.add, ha, hb, UnpackedFloat.add, unpack_pack_zero_aux]

theorem unpack_model_add_zero_zero_opp (a b : Float.Model) (s : Sign)
    (ha : a.unpack = .zero s) (hb : b.unpack = .zero (-s)) :
    (Float.Model.add a b).unpack = .zero .positive := by
  cases s <;> simp [Float.Model.add, ha, hb, UnpackedFloat.add, unpack_pack_zero_aux]

end Exr.FloatModelRound

namespace Exr.FloatModelRound

-- Sub special values

theorem unpack_model_sub_nan_left (a b : Float.Model) (ha : a.unpack = .notANumber) :
    (Float.Model.sub a b).unpack = .notANumber := by
  simp [Float.Model.sub, ha, UnpackedFloat.sub, unpack_pack_nan_aux]

theorem unpack_model_sub_nan_right (a b : Float.Model) (hb : b.unpack = .notANumber) :
    (Float.Model.sub a b).unpack = .notANumber := by
  cases hun : a.unpack <;> simp [Float.Model.sub, hun, hb, UnpackedFloat.sub, unpack_pack_nan_aux]

theorem unpack_model_sub_inf_inf_same (a b : Float.Model) (s : Sign)
    (ha : a.unpack = .infinity s) (hb : b.unpack = .infinity s) :
    (Float.Model.sub a b).unpack = .notANumber := by
  cases s <;> simp [Float.Model.sub, ha, hb, UnpackedFloat.sub, unpack_pack_nan_aux]

theorem unpack_model_sub_inf_inf_opp (a b : Float.Model) (s : Sign)
    (ha : a.unpack = .infinity s) (hb : b.unpack = .infinity (-s)) :
    (Float.Model.sub a b).unpack = .infinity s := by
  cases s <;> simp [sign_neg_neg_aux, Float.Model.sub, ha, hb, UnpackedFloat.sub,
    unpack_pack_inf_aux]

theorem unpack_model_sub_inf_left_finite (a b : Float.Model) (s : Sign)
    (ha : a.unpack = .infinity s) (hb : b.unpack.isFinite = true) :
    (Float.Model.sub a b).unpack = .infinity s := by
  cases hun : b.unpack with
  | notANumber => simp [hun, UnpackedFloat.isFinite] at hb
  | infinity t => simp [hun, UnpackedFloat.isFinite] at hb
  | zero t => simp [Float.Model.sub, ha, hun, UnpackedFloat.sub, unpack_pack_inf_aux]
  | finite t m e hm => simp [Float.Model.sub, ha, hun, UnpackedFloat.sub, unpack_pack_inf_aux]

theorem unpack_model_sub_inf_right_finite (a b : Float.Model) (s : Sign)
    (hb : b.unpack = .infinity s) (ha : a.unpack.isFinite = true) :
    (Float.Model.sub a b).unpack = .infinity (-s) := by
  cases hun : a.unpack with
  | notANumber => simp [hun, UnpackedFloat.isFinite] at ha
  | infinity t => simp [hun, UnpackedFloat.isFinite] at ha
  | zero t => simp [Float.Model.sub, hun, hb, UnpackedFloat.sub, unpack_pack_inf_aux]
  | finite t m e hm => simp [Float.Model.sub, hun, hb, UnpackedFloat.sub, unpack_pack_inf_aux]

theorem unpack_model_sub_zero_zero_same (a b : Float.Model) (s : Sign)
    (ha : a.unpack = .zero s) (hb : b.unpack = .zero s) :
    (Float.Model.sub a b).unpack = .zero .positive := by
  cases s <;> simp [Float.Model.sub, ha, hb, UnpackedFloat.sub, unpack_pack_zero_aux]

theorem unpack_model_sub_zero_zero_opp (a b : Float.Model) (s : Sign)
    (ha : a.unpack = .zero s) (hb : b.unpack = .zero (-s)) :
    (Float.Model.sub a b).unpack = .zero s := by
  cases s <;> simp [sign_neg_neg_aux, Float.Model.sub, ha, hb, UnpackedFloat.sub,
    unpack_pack_zero_aux]

theorem unpacked_sub_zero_finite (s t : Sign) (m : Nat) (e : Int) (hm : 0 < m) :
    UnpackedFloat.sub Format.binary64 (.zero s) (.finite t m e hm) =
      .finite (-t) m e hm := by
  simp [UnpackedFloat.sub]

theorem unpacked_add_zero_finite (s t : Sign) (m : Nat) (e : Int) (hm : 0 < m) :
    UnpackedFloat.add Format.binary64 (.zero s) (.finite t m e hm) =
      .finite t m e hm := by
  simp [UnpackedFloat.add]

theorem unpacked_add_finite_zero (s t : Sign) (m : Nat) (e : Int) (hm : 0 < m) :
    UnpackedFloat.add Format.binary64 (.finite t m e hm) (.zero s) =
      .finite t m e hm := by
  simp [UnpackedFloat.add]

theorem unpacked_sub_finite_zero (s t : Sign) (m : Nat) (e : Int) (hm : 0 < m) :
    UnpackedFloat.sub Format.binary64 (.finite t m e hm) (.zero s) =
      .finite t m e hm := by
  simp [UnpackedFloat.sub]

end Exr.FloatModelRound

namespace Exr.FloatModelRound

-- Mul special values

theorem unpack_model_mul_nan_left (a b : Float.Model) (ha : a.unpack = .notANumber) :
    (Float.Model.mul a b).unpack = .notANumber := by
  simp [Float.Model.mul, ha, UnpackedFloat.mul, unpack_pack_nan_aux]

theorem unpack_model_mul_nan_right (a b : Float.Model) (hb : b.unpack = .notANumber) :
    (Float.Model.mul a b).unpack = .notANumber := by
  cases hun : a.unpack <;> simp [Float.Model.mul, hun, hb, UnpackedFloat.mul, unpack_pack_nan_aux]

theorem unpack_model_mul_inf_inf (a b : Float.Model) (s t : Sign)
    (ha : a.unpack = .infinity s) (hb : b.unpack = .infinity t) :
    (Float.Model.mul a b).unpack = .infinity (s * t) := by
  cases s <;> cases t <;> simp [Float.Model.mul, ha, hb, UnpackedFloat.mul, unpack_pack_inf_aux]

theorem unpack_model_mul_inf_finite (a b : Float.Model) (s t : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (ha : a.unpack = .infinity s) (hb : b.unpack = .finite t m e hm) :
    (Float.Model.mul a b).unpack = .infinity (s * t) := by
  cases s <;> cases t <;> simp [Float.Model.mul, ha, hb, UnpackedFloat.mul, unpack_pack_inf_aux]

theorem unpack_model_mul_finite_inf (a b : Float.Model) (s t : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (ha : a.unpack = .finite t m e hm) (hb : b.unpack = .infinity s) :
    (Float.Model.mul a b).unpack = .infinity (t * s) := by
  cases s <;> cases t <;> simp [Float.Model.mul, ha, hb, UnpackedFloat.mul, unpack_pack_inf_aux]

theorem unpack_model_mul_inf_zero (a b : Float.Model) (s t : Sign)
    (ha : a.unpack = .infinity s) (hb : b.unpack = .zero t) :
    (Float.Model.mul a b).unpack = .notANumber := by
  cases s <;> cases t <;> simp [Float.Model.mul, ha, hb, UnpackedFloat.mul, unpack_pack_nan_aux]

theorem unpack_model_mul_zero_inf (a b : Float.Model) (s t : Sign)
    (ha : a.unpack = .zero s) (hb : b.unpack = .infinity t) :
    (Float.Model.mul a b).unpack = .notANumber := by
  cases s <;> cases t <;> simp [Float.Model.mul, ha, hb, UnpackedFloat.mul, unpack_pack_nan_aux]

theorem unpack_model_mul_zero_zero (a b : Float.Model) (s t : Sign)
    (ha : a.unpack = .zero s) (hb : b.unpack = .zero t) :
    (Float.Model.mul a b).unpack = .zero (s * t) := by
  cases s <;> cases t <;> simp [Float.Model.mul, ha, hb, UnpackedFloat.mul, unpack_pack_zero_aux]

theorem unpack_model_mul_zero_finite (a b : Float.Model) (s t : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (ha : a.unpack = .zero s) (hb : b.unpack = .finite t m e hm) :
    (Float.Model.mul a b).unpack = .zero (s * t) := by
  cases s <;> cases t <;> simp [Float.Model.mul, ha, hb, UnpackedFloat.mul, unpack_pack_zero_aux]

theorem unpack_model_mul_finite_zero (a b : Float.Model) (s t : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (ha : a.unpack = .finite t m e hm) (hb : b.unpack = .zero s) :
    (Float.Model.mul a b).unpack = .zero (t * s) := by
  cases s <;> cases t <;> simp [Float.Model.mul, ha, hb, UnpackedFloat.mul, unpack_pack_zero_aux]

end Exr.FloatModelRound

namespace Exr.FloatModelRound

-- Div special values

theorem unpack_model_div_nan_left (a b : Float.Model) (ha : a.unpack = .notANumber) :
    (Float.Model.div a b).unpack = .notANumber := by
  simp [Float.Model.div, ha, UnpackedFloat.div, unpack_pack_nan_aux]

theorem unpack_model_div_nan_right (a b : Float.Model) (hb : b.unpack = .notANumber) :
    (Float.Model.div a b).unpack = .notANumber := by
  cases hun : a.unpack <;> simp [Float.Model.div, hun, hb, UnpackedFloat.div, unpack_pack_nan_aux]

theorem unpack_model_div_inf_inf (a b : Float.Model) (s t : Sign)
    (ha : a.unpack = .infinity s) (hb : b.unpack = .infinity t) :
    (Float.Model.div a b).unpack = .notANumber := by
  cases s <;> cases t <;> simp [Float.Model.div, ha, hb, UnpackedFloat.div, unpack_pack_nan_aux]

theorem unpack_model_div_inf_finite (a b : Float.Model) (s t : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (ha : a.unpack = .infinity s) (hb : b.unpack = .finite t m e hm) :
    (Float.Model.div a b).unpack = .infinity (s / t) := by
  cases s <;> cases t <;> simp [Float.Model.div, ha, hb, UnpackedFloat.div, unpack_pack_inf_aux]

theorem unpack_model_div_finite_inf (a b : Float.Model) (s t : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (ha : a.unpack = .finite s m e hm) (hb : b.unpack = .infinity t) :
    (Float.Model.div a b).unpack = .zero (s / t) := by
  cases s <;> cases t <;> simp [Float.Model.div, ha, hb, UnpackedFloat.div, unpack_pack_zero_aux]

theorem unpack_model_div_inf_zero (a b : Float.Model) (s t : Sign)
    (ha : a.unpack = .infinity s) (hb : b.unpack = .zero t) :
    (Float.Model.div a b).unpack = .infinity (s / t) := by
  cases s <;> cases t <;> simp [Float.Model.div, ha, hb, UnpackedFloat.div, unpack_pack_inf_aux]

theorem unpack_model_div_zero_inf (a b : Float.Model) (s t : Sign)
    (ha : a.unpack = .zero s) (hb : b.unpack = .infinity t) :
    (Float.Model.div a b).unpack = .zero (s / t) := by
  cases s <;> cases t <;> simp [Float.Model.div, ha, hb, UnpackedFloat.div, unpack_pack_zero_aux]

theorem unpack_model_div_finite_zero (a b : Float.Model) (s t : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (ha : a.unpack = .finite s m e hm) (hb : b.unpack = .zero t) :
    (Float.Model.div a b).unpack = .infinity (s / t) := by
  cases s <;> cases t <;> simp [Float.Model.div, ha, hb, UnpackedFloat.div, unpack_pack_inf_aux]

theorem unpack_model_div_zero_finite (a b : Float.Model) (s t : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (ha : a.unpack = .zero s) (hb : b.unpack = .finite t m e hm) :
    (Float.Model.div a b).unpack = .zero (s / t) := by
  cases s <;> cases t <;> simp [Float.Model.div, ha, hb, UnpackedFloat.div, unpack_pack_zero_aux]

theorem unpack_model_div_zero_zero (a b : Float.Model) (s t : Sign)
    (ha : a.unpack = .zero s) (hb : b.unpack = .zero t) :
    (Float.Model.div a b).unpack = .notANumber := by
  cases s <;> cases t <;> simp [Float.Model.div, ha, hb, UnpackedFloat.div, unpack_pack_nan_aux]

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem log2_eq_52_of_range (m : Nat) (hlo : 2 ^ 52 ≤ m) (hhi : m < 2 ^ 53) :
    m.log2 = 52 := by
  have hne : m ≠ 0 := by omega
  rw [Nat.log2_eq_iff hne]
  constructor <;> omega

private theorem log2_lt_52_of_lt (m : Nat) (hm : 0 < m) (hlo : m < 2 ^ 52) :
    m.log2 < 52 := by
  rw [Nat.log2_lt (Nat.ne_of_gt hm)]
  exact hlo

private theorem bv_ofNat52_ne_zero (m : Nat) (hm : 0 < m) (hlo : m < 2 ^ 52) :
    BitVec.ofNat 52 m ≠ 0#52 := by
  intro h
  have hv := congrArg BitVec.toNat h
  simp [BitVec.toNat_ofNat] at hv
  have : m % 2 ^ 52 = m := Nat.mod_eq_of_lt hlo
  omega

theorem unpackSign_packComponents' (spec : Format) (s : Sign) (e : BitVec spec.exponentBits)
    (m : BitVec spec.mantissaBitsWithoutImplicit) :
    UnpackedFloat.unpackSign (UnpackedFloat.packComponents spec s e m) = s.toBitVec := by
  simp only [UnpackedFloat.unpackSign, UnpackedFloat.packComponents]
  rw [BitVec.append_assoc, BitVec.extractLsb'_cast]
  rw [show spec.mantissaBitsWithoutImplicit + spec.exponentBits =
      spec.exponentBits + spec.mantissaBitsWithoutImplicit by omega]
  exact BitVec.extractLsb'_append_eq_left

private theorem toNat_one_append_52 (m : Nat) :
    ((1#1 ++ BitVec.ofNat 52 m).toNat : Nat) = 2^52 + m % 2^52 := by
  rw [BitVec.toNat_append]
  simp only [Nat.shiftLeft_eq, BitVec.toNat_ofNat]
  have hlt : m % 2 ^ 52 < 2 ^ 52 := Nat.mod_lt m (by decide)
  have hmod1 : 1 % 2 ^ 1 = 1 := by norm_num
  rw [hmod1]
  conv_lhs => rw [show 1 * 2 ^ 52 = 1 <<< 52 by rw [Nat.shiftLeft_eq]]
  have h := Nat.shiftLeft_add_eq_or_of_lt (i:=52) hlt 1
  rw [← h]
  rw [Nat.shiftLeft_eq]
  ring

private theorem bv_ofNat_ne_2047 (x : Nat) (hx : x < 2047) :
    BitVec.ofNat 11 x ≠ 2047#11 := by
  intro h
  have hv := congrArg BitVec.toNat h
  simp [BitVec.toNat_ofNat] at hv
  omega

private theorem bv_ofNat_ne_zero (x : Nat) (hx0 : 0 < x) (hx : x < 2048) :
    BitVec.ofNat 11 x ≠ 0#11 := by
  intro h
  have hv := congrArg BitVec.toNat h
  simp [BitVec.toNat_ofNat] at hv
  omega

theorem sign_ofBitVec_toBitVec (s : Sign) :
    Sign.ofBitVec s.toBitVec = s := by
  cases s <;> rfl

theorem unpack_pack_finite_roundtrip (s : Sign) (m : Nat) (e : Int) (hm : 0 < m)
    (hm53 : m < 2 ^ 53) (helo : -1074 ≤ e) (hehi : e ≤ 971)
    (hsub : m < 2 ^ 52 → e = -1074) :
    Float.Model.unpack (Float.Model.pack (.finite s m e hm)) =
      .finite s m e hm := by
  by_cases hm52 : 2 ^ 52 ≤ m
  · have hlog : m.log2 = 52 := log2_eq_52_of_range m hm52 hm53
    have hbEq : e + (Format.binary64.exponentBias : Int) + 52 = e + 1075 := by
      norm_num [Format.binary64, Format.exponentBias]
      ring
    have hbnonneg : 0 ≤ e + 1075 := by omega
    have hbNat : (e + (Format.binary64.exponentBias : Int) + 52).toNat =
        (e + 1075).toNat := by rw [hbEq]
    have hbCast : ((e + 1075).toNat : Int) = e + 1075 := Int.toNat_of_nonneg hbnonneg
    have hlt : ¬ (2047 ≤ (e + (Format.binary64.exponentBias : Int) + 52).toNat) := by
      have hcast' : ((e + (Format.binary64.exponentBias : Int) + 52).toNat : Int) = e + 1075 := by
        rw [hbNat]; exact hbCast
      omega
    have hgt0 : 0 < (e + (Format.binary64.exponentBias : Int) + 52).toNat := by
      have hcast' : ((e + (Format.binary64.exponentBias : Int) + 52).toNat : Int) = e + 1075 := by
        rw [hbNat]; exact hbCast
      omega
    have hbr : m.log2 + 1 = Format.binary64.mantissaBits := by
      rw [hlog]
      simp [Format.mantissaBits]
    have hne2047 := bv_ofNat_ne_2047 (e + (Format.binary64.exponentBias : Int) + 52).toNat
      (by omega)
    have hne0 := bv_ofNat_ne_zero (e + (Format.binary64.exponentBias : Int) + 52).toNat hgt0
      (by omega)
    have hmod : m % 2^52 = m - 2^52 := by
      rw [Nat.mod_eq_sub_mod hm52, Nat.mod_eq_of_lt (by omega)]
    have hmant : ((1#1 ++ BitVec.ofNat 52 m).toNat : Nat) = m := by
      rw [toNat_one_append_52, hmod]
      omega
    have hExp : max (e + 1075) 0 % 2048 - ((Format.binary64.exponentBias : Int) + 52) = e := by
      have hmax : max (e + 1075) 0 = e + 1075 := max_eq_left hbnonneg
      have hbias : (Format.binary64.exponentBias : Int) = 1023 := by
        norm_num [Format.binary64, Format.exponentBias]
      rw [hmax, hbias]
      rw [Int.emod_eq_of_lt hbnonneg (by omega : e + 1075 < 2048)]
      ring
    have hExp' : max (e + (Format.binary64.exponentBias : Int) + 52) 0 % 2048 -
        ((Format.binary64.exponentBias : Int) + 52) = e := by
      simpa [hbEq] using hExp
    simp only [Float.Model.unpack, Float.Model.pack, UnpackedFloat.unpack]
    simp only [UnpackedFloat.pack]
    simp [hlt, hbr]
    simp [unpackSign_packComponents', hne2047, hne0, sign_ofBitVec_toBitVec, hmant, hExp']
  · have hmlt : m < 2 ^ 52 := by omega
    have he : e = -1074 := hsub hmlt
    have hloglt : m.log2 < 52 := log2_lt_52_of_lt m hm hmlt
    have hbrne : m.log2 + 1 ≠ Format.binary64.mantissaBits := by
      simp [Format.mantissaBits]
      omega
    have hbval : (e + (Format.binary64.exponentBias : Int) + 52).toNat = 1 := by
      rw [he]
      norm_num [Format.binary64, Format.exponentBias]
    have hlt : ¬ (2047 ≤ (e + (Format.binary64.exponentBias : Int) + 52).toNat) := by
      rw [hbval]
      decide
    have hmne : BitVec.ofNat 52 m ≠ 0#52 := bv_ofNat52_ne_zero m hm hmlt
    have hmant : (BitVec.ofNat 52 m).toNat = m := by
      rw [BitVec.toNat_ofNat, Nat.mod_eq_of_lt hmlt]
    have hExp : (0 : Int) - ((Format.binary64.exponentBias : Int) + 52) + 1 = e := by
      have hbias : (Format.binary64.exponentBias : Int) = 1023 := by
        norm_num [Format.binary64, Format.exponentBias]
      rw [hbias, he]
      norm_num
    simp only [Float.Model.unpack, Float.Model.pack, UnpackedFloat.unpack]
    simp only [UnpackedFloat.pack]
    simp [hlt, hbrne]
    simp [unpackSign_packComponents', hmne, sign_ofBitVec_toBitVec]
    constructor
    · exact hmlt
    · exact hExp

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem toNat_one_append_52_any (x : BitVec 52) :
    ((1#1 ++ x).toNat : Nat) = 2^52 + x.toNat := by
  rw [BitVec.toNat_append]
  simp only [Nat.shiftLeft_eq]
  have hlt : x.toNat < 2 ^ 52 := x.isLt
  have hmod1 : 1 % 2 ^ 1 = 1 := by norm_num
  have hx1 : (1#1).toNat = 1 := rfl
  -- reduce (1#1).toNat might already be 1
  simp only [BitVec.toNat_ofNat]
  rw [hmod1]
  conv_lhs => rw [show 1 * 2 ^ 52 = 1 <<< 52 by rw [Nat.shiftLeft_eq]]
  have h := Nat.shiftLeft_add_eq_or_of_lt (i:=52) hlt 1
  rw [← h]
  rw [Nat.shiftLeft_eq]
  ring

theorem unpack_finite_bounds (f : Float.Model) (s : Sign) (m : Nat) (e : Int) (hm : 0 < m)
    (hu : Float.Model.unpack f = .finite s m e hm) :
    m < 2 ^ 53 ∧ -1074 ≤ e ∧ e ≤ 971 ∧ (m < 2 ^ 52 → e = -1074) := by
  unfold Float.Model.unpack UnpackedFloat.unpack at hu
  dsimp only at hu
  split_ifs at hu with h1 h2 h3 h4
  · -- subnormal finite
    cases hu
    have hmantlt : (unpackMantissa (spec := Format.binary64) f.toBits.toBitVec).toNat < 2 ^ 52 :=
      (unpackMantissa (spec := Format.binary64) f.toBits.toBitVec).isLt
    have hexp : (unpackExponent (spec := Format.binary64) f.toBits.toBitVec).toNat = 0 := by
      rw [h3]; rfl
    have hmsub : (unpackMantissa (spec := Format.binary64) f.toBits.toBitVec).toNat < 2 ^ 53 := by
      omega
    have hbias : (Format.binary64.exponentBias : Int) = 1023 := by
      norm_num [Format.binary64, Format.exponentBias]
    refine ⟨hmsub, ?_, ?_, ?_⟩
    · rw [hexp, hbias]; norm_num
    · rw [hexp, hbias]; norm_num
    · intro _; rw [hexp, hbias]; norm_num
  · -- normal finite
    cases hu
    set x := unpackMantissa (spec := Format.binary64) f.toBits.toBitVec
    set ex := unpackExponent (spec := Format.binary64) f.toBits.toBitVec
    have hmval : ((1#1 ++ x).toNat : Nat) = 2 ^ 52 + x.toNat :=
      toNat_one_append_52_any x
    have hm53 : ((1#1 ++ x).toNat : Nat) < 2 ^ 53 := by
      rw [hmval]
      have := x.isLt
      omega
    have hexlt : ex.toNat < 2048 := by
      have := ex.isLt
      simpa using this
    have hexne0 : ex.toNat ≠ 0 := by
      intro hv
      apply h3
      apply BitVec.eq_of_toNat_eq
      rw [hv]
      rfl
    have hexne2047 : ex.toNat ≠ 2047 := by
      intro hv
      apply h1
      apply BitVec.eq_of_toNat_eq
      rw [hv]
      decide
    have hbm : ex.toNat - 1075 = ex.toNat - 1075 := rfl
    have hbounds : -1074 ≤ (ex.toNat : Int) - ((Format.binary64.exponentBias : Int) + 52) ∧
        (ex.toNat : Int) - ((Format.binary64.exponentBias : Int) + 52) ≤ 971 := by
      have hb : (Format.binary64.exponentBias : Int) = 1023 := by
        norm_num [Format.binary64, Format.exponentBias]
      rw [hb]
      constructor <;> omega
    have hsubimp : (1#1 ++ x).toNat < 2 ^ 52 →
        (ex.toNat : Int) - ((Format.binary64.exponentBias : Int) + 52) = -1074 := by
      intro hlt
      rw [hmval] at hlt
      have : (0 : Nat) ≤ x.toNat := Nat.zero_le _
      omega
    exact ⟨hm53, hbounds.1, hbounds.2, hsubimp⟩

end Exr.FloatModelRound

namespace Exr.FloatModelRound

theorem unpack_pack_of_unpack_model (f : Float.Model) :
    Float.Model.unpack (Float.Model.pack f.unpack) = f.unpack := by
  cases hun : f.unpack with
  | notANumber =>
      rfl
  | infinity s =>
      cases s <;> rfl
  | zero s =>
      cases s <;> rfl
  | finite s m e hm =>
      obtain ⟨hm53, helo, hehi, hsub⟩ := unpack_finite_bounds f s m e hm hun
      exact unpack_pack_finite_roundtrip s m e hm hm53 helo hehi hsub

end Exr.FloatModelRound

namespace Exr.FloatModelRound

theorem unpack_model_add_zero_finite (a b : Float.Model) (s t : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (ha : a.unpack = .zero s) (hb : b.unpack = .finite t m e hm) :
    (Float.Model.add a b).unpack = .finite t m e hm := by
  have h := unpack_pack_of_unpack_model b
  rw [hb] at h
  simpa [Float.Model.add, ha, hb, UnpackedFloat.add] using h

theorem unpack_model_add_finite_zero (a b : Float.Model) (s t : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (ha : a.unpack = .finite t m e hm) (hb : b.unpack = .zero s) :
    (Float.Model.add a b).unpack = .finite t m e hm := by
  have h := unpack_pack_of_unpack_model a
  rw [ha] at h
  simpa [Float.Model.add, ha, hb, UnpackedFloat.add] using h

theorem unpack_model_sub_finite_zero (a b : Float.Model) (s t : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (ha : a.unpack = .finite t m e hm) (hb : b.unpack = .zero s) :
    (Float.Model.sub a b).unpack = .finite t m e hm := by
  have h := unpack_pack_of_unpack_model a
  rw [ha] at h
  simpa [Float.Model.sub, ha, hb, UnpackedFloat.sub] using h

theorem unpack_model_sub_zero_finite (a b : Float.Model) (s t : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (ha : a.unpack = .zero s) (hb : b.unpack = .finite t m e hm) :
    (Float.Model.sub a b).unpack = .finite (-t) m e hm := by
  obtain ⟨hm53, helo, hehi, hsub⟩ := unpack_finite_bounds b t m e hm hb
  have h := unpack_pack_finite_roundtrip (-t) m e hm hm53 helo hehi hsub
  simpa [Float.Model.sub, ha, hb, UnpackedFloat.sub] using h

theorem packedValue_pack_unpack (f : Float.Model) :
    packedValue (Float.Model.pack f.unpack) = packedValue f := by
  simp [packedValue, unpack_pack_of_unpack_model]

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem roundToNearestEven_ge (m : Nat) (acc : Accuracy) :
    m ≤ acc.roundToNearestEven m := by
  cases acc with
  | exact => simp [Accuracy.roundToNearestEven]
  | inexact ord =>
      cases ord with
      | lt => simp [Accuracy.roundToNearestEven]
      | eq =>
          simp only [Accuracy.roundToNearestEven]
          have hlt : m % 2 < 2 := Nat.mod_lt m (by decide)
          omega
      | gt => simp [Accuracy.roundToNearestEven]

private theorem roundToNearestEven_le_add_one' (m : Nat) (acc : Accuracy) :
    acc.roundToNearestEven m ≤ m + 1 := by
  cases acc with
  | exact => simp [Accuracy.roundToNearestEven]
  | inexact ord =>
      cases ord with
      | lt => simp [Accuracy.roundToNearestEven]
      | eq =>
          simp only [Accuracy.roundToNearestEven]
          have hlt : m % 2 < 2 := Nat.mod_lt m (by decide)
          omega
      | gt => simp [Accuracy.roundToNearestEven]

private theorem shifted_mantissa_lt_acc (m : Nat) (hm : 0 < m) (e : Int) (acc : Accuracy) :
    let T := Format.binary64.targetExponent (totalExponent m e)
    let s := (T - e).toNat
    ((ExtendedMantissa.ofMantissaAndAccuracy m acc >>> s).mantissa) < 2 ^ 53 := by
  intro T s
  have hex := shifted_mantissa_lt m hm e
  have hex' : (ExtendedMantissa.ofMantissaAndAccuracy m .exact >>> s).mantissa < 2 ^ 53 := by
    simpa [T, s] using hex
  have h1 := ofMantissaAndAccuracy_shift_mantissa_acc m acc s
  have h2 := ofMantissaAndAccuracy_shift_mantissa_acc m .exact s
  rw [h1, ← h2]
  exact hex' 

private theorem shifted_rounded_le_acc (m : Nat) (hm : 0 < m) (e : Int) (acc : Accuracy) :
    let T := Format.binary64.targetExponent (totalExponent m e)
    let s := (T - e).toNat
    ((ExtendedMantissa.ofMantissaAndAccuracy m acc >>> s).roundedMantissa) ≤ 2 ^ 53 := by
  intro T s
  have hmant := shifted_mantissa_lt_acc m hm e acc
  have hmant' : ((ExtendedMantissa.ofMantissaAndAccuracy m acc >>> s).mantissa) < 2 ^ 53 := by
    simpa [T, s] using hmant
  have hle : (ExtendedMantissa.ofMantissaAndAccuracy m acc >>> s).accuracy.roundToNearestEven
      (ExtendedMantissa.ofMantissaAndAccuracy m acc >>> s).mantissa ≤
      (ExtendedMantissa.ofMantissaAndAccuracy m acc >>> s).mantissa + 1 :=
    roundToNearestEven_le_add_one' _ _
  change (ExtendedMantissa.ofMantissaAndAccuracy m acc >>> s).accuracy.roundToNearestEven
    (ExtendedMantissa.ofMantissaAndAccuracy m acc >>> s).mantissa ≤ 2 ^ 53
  omega

end Exr.FloatModelRound

namespace Exr.FloatModelRound

private theorem log2_le_52_of_lt_53 (r : Nat) (hr : r < 2 ^ 53) : r.log2 ≤ 52 := by
  by_cases h0 : r = 0
  · subst r; simp
  · have hlt : r.log2 < 53 := by
      rw [Nat.log2_lt h0]
      exact hr
    omega

theorem roundWithAccuracy_binary64_canonical
    (sign : Sign) (m : Nat) (hm : 0 < m) (e : Int) (acc : Accuracy)
    (hcanon : 2 ^ 52 ≤ m ∨ e ≤ -1074) :
    UnpackedFloat.roundWithAccuracy Format.binary64 sign m e acc = .zero sign ∨
    ∃ m' e' hm',
      UnpackedFloat.roundWithAccuracy Format.binary64 sign m e acc =
        .finite sign m' e' hm' ∧
      m' < 2 ^ 53 ∧ -1074 ≤ e' ∧ (m' < 2 ^ 52 → e' = -1074) := by
  let T : Int := Format.binary64.targetExponent (totalExponent m e)
  let S : Nat := (T - e).toNat
  let em : ExtendedMantissa := ExtendedMantissa.ofMantissaAndAccuracy m acc >>> S
  let e1 : Int := e + (S : Int)
  set r : Nat := em.roundedMantissa with hrdef
  have hTform : T = max ((m.log2 : Int) + e - 52) (-1074) := by
    simpa [T] using targetExp64 m e
  have hE1 : (-1074 : Int) ≤ e1 := by
    simpa [e1, T, S] using e1_ge_min m e
  have hEmMant : em.mantissa = m / 2 ^ S := by
    simpa [em] using ofMantissaAndAccuracy_shift_mantissa_acc m acc S
  have hEmMantLt : em.mantissa < 2 ^ 53 := by
    simpa [em, T, S] using shifted_mantissa_lt_acc m hm e acc
  have hRle : r ≤ 2 ^ 53 := by
    simpa [r, em, T, S] using shifted_rounded_le_acc m hm e acc
  have hRge : em.mantissa ≤ r := by
    simpa [r, ExtendedMantissa.roundedMantissa] using
      roundToNearestEven_ge em.mantissa em.accuracy
  have hfirst : UnpackedFloat.shiftToTargetExponent Format.binary64 m e acc = (em, e1) := by
    simpa [em, e1, T, S] using shiftToTargetExponent_binary64_unfold m e acc
  have hTcard : T ≥ e := by
    by_cases hcase : e ≤ -1074
    · have hge : (-1074 : Int) ≤ T := by rw [hTform]; exact le_max_right _ _
      omega
    · have hegt : (-1074 : Int) < e := by omega
      have hm52 : 2 ^ 52 ≤ m := by
        rcases hcanon with h | h
        · exact h
        · omega
      have hlogge : 52 ≤ m.log2 := (Nat.le_log2 (Nat.ne_of_gt hm)).mpr hm52
      have hlogInt : (52 : Int) ≤ (m.log2 : Int) := by exact_mod_cast hlogge
      have hge : e ≤ (m.log2 : Int) + e - 52 := by omega
      have hTge : T ≥ (m.log2 : Int) + e - 52 := by rw [hTform]; exact le_max_left _ _
      omega
  have hsubE : r < 2 ^ 52 → e1 = -1074 := by
    intro hrlt
    have hEmLt : em.mantissa < 2 ^ 52 := lt_of_le_of_lt hRge hrlt
    have hTval : T = -1074 := by
      by_contra hTne
      have hTgt : (-1074 : Int) < T := by
        have hge : (-1074 : Int) ≤ T := by rw [hTform]; exact le_max_right _ _
        omega
      have hm52 : 2 ^ 52 ≤ m := by
        rcases hcanon with h | h
        · exact h
        · by_contra hnot
          exfalso
          have hmor : m < 2 ^ 52 := by omega
          have hloglt : m.log2 < 52 := by
            rw [Nat.log2_lt (Nat.ne_of_gt hm)]
            exact hmor
          have hlogInt : (m.log2 : Int) < 52 := by exact_mod_cast hloglt
          have hle : (m.log2 : Int) + e - 52 ≤ -1074 := by omega
          have : T ≤ -1074 := by
            rw [hTform]
            exact max_le hle (le_refl _)
          omega
      have hTform2 : T = (m.log2 : Int) + e - 52 := by
        have hge : (-1074 : Int) ≤ (m.log2 : Int) + e - 52 := by
          by_contra hnot
          have hle : (m.log2 : Int) + e - 52 ≤ -1074 := by omega
          have hmax : max ((m.log2 : Int) + e - 52) (-1074) = -1074 := max_eq_right hle
          rw [hTform, hmax] at hTgt
          omega
        rw [hTform]
        exact max_eq_left hge
      have hmTge : T ≥ e := hTcard
      have hSval : (S : Int) = (m.log2 : Int) - 52 := by
        have : S = (T - e).toNat := rfl
        rw [this, Int.toNat_sub_of_le hmTge, hTform2]
        ring
      have hlogge : 52 ≤ m.log2 := by
        have hm52' : 2 ^ 52 ≤ m := hm52
        have hne : m ≠ 0 := Nat.ne_of_gt hm
        exact (Nat.le_log2 hne).mpr hm52'
      have hSle : (S : Int) = (m.log2 - 52 : Nat) := by
        rw [hSval]
        have hcast : ((m.log2 - 52 : Nat) : Int) = (m.log2 : Int) - 52 := by
          rw [Nat.cast_sub hlogge]
          norm_num
        rw [← hcast]
      have hSfact : 2 ^ 52 * 2 ^ S = 2 ^ m.log2 := by
        rw [← Nat.pow_add]
        congr 1
        have : 52 + S = m.log2 := by
          have := hSle
          omega
        exact this
      have hdiv : 2 ^ 52 ≤ m / 2 ^ S := by
        apply Nat.le_div_iff_mul_le (Nat.two_pow_pos S) |>.mpr
        rw [hSfact]
        exact Nat.log2_self_le (Nat.ne_of_gt hm)
      rw [hEmMant] at hEmLt
      exact (not_lt_of_ge hdiv hEmLt)
    have he_le : e ≤ -1074 := by
      by_contra hnot
      have hgt : (-1074 : Int) < e := by omega
      rcases hcanon with hm52 | heq
      · have hlogge : 52 ≤ m.log2 := (Nat.le_log2 (Nat.ne_of_gt hm)).mpr hm52
        have hge : e ≤ (m.log2 : Int) + e - 52 := by
          have : (52 : Int) ≤ (m.log2 : Int) := by exact_mod_cast hlogge
          omega
        have hmax : T ≥ (m.log2 : Int) + e - 52 := by rw [hTform]; exact le_max_left _ _
        omega
      · omega
    have hSval : (S : Int) = -1074 - e := by
      have hSdef : S = (T - e).toNat := rfl
      rw [hSdef, hTval, Int.toNat_sub_of_le (by omega)]
    change e + (S : Int) = -1074
    rw [hSval]
    ring
  unfold UnpackedFloat.roundWithAccuracy
  rw [hfirst]
  dsimp only
  rw [← hrdef]
  by_cases hr2 : r = 2 ^ 53
  · right
    have hlog : r.log2 = 53 := by rw [hr2]; exact Nat.log2_two_pow
    have hT2 : Format.binary64.targetExponent (totalExponent r e1) = e1 + 1 := by
      rw [targetExp64, hlog]
      have hc : Int.ofNat 53 = (53 : Int) := by norm_num
      rw [hc]
      have : (53 : Int) + e1 - 52 = e1 + 1 := by ring
      rw [this]
      exact max_eq_left (by omega)
    have hshift1 : (Format.binary64.targetExponent (totalExponent r e1) - e1).toNat = 1 := by
      rw [hT2]; norm_num
    have hsecond : UnpackedFloat.shiftToTargetExponent Format.binary64 r e1 .exact =
        (ExtendedMantissa.ofMantissaAndAccuracy r .exact >>> 1, e1 + 1) := by
      simp [UnpackedFloat.shiftToTargetExponent, UnpackedFloat.shiftToExponent, hshift1]
    rw [hsecond]
    have hmant52 : ((ExtendedMantissa.ofMantissaAndAccuracy r .exact >>> 1).mantissa) = 2 ^ 52 := by
      rw [extendedMantissa_shift_mantissa]
      rw [hr2]
      norm_num
    have hmantne : ((ExtendedMantissa.ofMantissaAndAccuracy r .exact >>> 1).mantissa) ≠ 0 := by
      rw [hmant52]; norm_num
    refine ⟨2 ^ 52, e1 + 1, by norm_num, ?_, by norm_num, by omega, ?_⟩
    · simp only [dite_eq_right hmantne]
      simp [hmant52]
    · intro h; omega
  · have hrlt53 : r < 2 ^ 53 := by omega
    have hT2le : Format.binary64.targetExponent (totalExponent r e1) ≤ e1 := by
      rw [targetExp64]
      change max ((r.log2 : Int) + e1 - 52) (-1074) ≤ e1
      apply max_le
      · have hlog : r.log2 ≤ 52 := log2_le_52_of_lt_53 r hrlt53
        have hlogInt : (r.log2 : Int) ≤ 52 := by exact_mod_cast hlog
        omega
      · exact hE1
    have hsecond : UnpackedFloat.shiftToTargetExponent Format.binary64 r e1 .exact =
        (ExtendedMantissa.ofMantissaAndAccuracy r .exact, e1) := by
      simpa using shiftToTargetExponent_binary64_eq_no_shift r e1 .exact hT2le
    rw [hsecond]
    dsimp only
    by_cases hr0 : r = 0
    · left
      simp [hr0, ExtendedMantissa.ofMantissaAndAccuracy]
    · right
      refine ⟨r, e1, Nat.pos_of_ne_zero hr0, ?_, hrlt53, hE1, hsubE⟩
      simp [hr0, ExtendedMantissa.ofMantissaAndAccuracy]

end Exr.FloatModelRound

namespace Exr.FloatModelRound

theorem model_unpack_pack_finite_overflow (s : Sign) (m : Nat) (e : Int)
    (hm : 0 < m) (he : 971 < e) :
    Float.Model.unpack (Float.Model.pack (.finite s m e hm)) = .infinity s := by
  have hbEq : e + (Format.binary64.exponentBias : Int) + 52 = e + 1075 := by
    norm_num [Format.binary64, Format.exponentBias]
    ring
  have hbnonneg : 0 ≤ e + 1075 := by omega
  have hcast : ((e + 1075).toNat : Int) = e + 1075 := Int.toNat_of_nonneg hbnonneg
  have hcast' : ((e + (Format.binary64.exponentBias : Int) + 52).toNat : Int) = e + 1075 := by
    rw [hbEq]; exact hcast
  have hovNat : 2047 ≤ (e + (Format.binary64.exponentBias : Int) + 52).toNat := by omega
  simp only [Float.Model.unpack, Float.Model.pack, UnpackedFloat.unpack]
  simp only [UnpackedFloat.pack]
  simp [hovNat, UnpackedFloat.packedInfinity, unpackSign_packComponents',
    sign_ofBitVec_toBitVec]

theorem unpack_model_pack_roundWithAccuracy
    (sign : Sign) (m : Nat) (hm : 0 < m) (e : Int) (acc : Accuracy)
    (hcanon : 2 ^ 52 ≤ m ∨ e ≤ -1074) :
    (Float.Model.pack (UnpackedFloat.roundWithAccuracy Format.binary64 sign m e acc)).unpack =
        UnpackedFloat.roundWithAccuracy Format.binary64 sign m e acc ∨
      (Float.Model.pack (UnpackedFloat.roundWithAccuracy Format.binary64 sign m e acc)).unpack =
        .infinity sign := by
  rcases roundWithAccuracy_binary64_canonical sign m hm e acc hcanon with hzero | hfin
  · left
    rw [hzero]
    cases sign <;> rfl
  · rcases hfin with ⟨m', e', hm', hres, hm53, helo, hsub⟩
    by_cases hhi : e' ≤ 971
    · left
      rw [hres]
      exact unpack_pack_finite_roundtrip sign m' e' hm' hm53 helo hhi hsub
    · right
      have he : 971 < e' := by omega
      rw [hres]
      exact model_unpack_pack_finite_overflow sign m' e' hm' he

end Exr.FloatModelRound

namespace Exr.FloatModelRound

theorem divCore_canonical (m1 : Nat) (e1 : Int) (m2 : Nat) (e2 : Int) (hm2 : 0 < m2) :
    let res := UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2
    res.1 = 0 ∨ 2 ^ 52 ≤ res.1 ∨ res.2.1 ≤ -1074 := by
  by_cases hzero : (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 = 0
  · left; exact hzero
  · have hm1 : 0 < m1 := by
      by_contra h
      have h0 : m1 = 0 := Nat.eq_zero_of_not_pos h
      apply hzero
      simp [UnpackedFloat.divCore, h0]
    by_cases hgt : (-1074 : Int) < (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1
    · right; left
      exact divCore_four_pow52_of_target_gt m1 e1 m2 e2 hm1 hm2 hgt
    · right; right
      omega

theorem mul_canonical (m1 : Nat) (e1 : Int) (m2 : Nat) (e2 : Int)
    (hm1 : 0 < m1) (hm2 : 0 < m2)
    (h1 : 2 ^ 52 ≤ m1 ∨ e1 ≤ -1074)
    (h2 : 2 ^ 52 ≤ m2 ∨ e2 ≤ -1074) :
    2 ^ 52 ≤ m1 * m2 ∨ e1 + e2 ≤ -1074 := by
  rcases h1 with h1 | h1 <;> rcases h2 with h2 | h2
  · left
    calc (2 : Nat) ^ 52 = 1 * 2 ^ 52 := by ring
      _ ≤ m1 * m2 := Nat.mul_le_mul (by omega) h2
  · left
    calc (2 : Nat) ^ 52 = 2 ^ 52 * 1 := by ring
      _ ≤ m1 * m2 := Nat.mul_le_mul h1 (by omega)
  · left
    calc (2 : Nat) ^ 52 = 1 * 2 ^ 52 := by ring
      _ ≤ m1 * m2 := Nat.mul_le_mul (by omega) h2
  · right
    omega

theorem unpacked_div_pack_roundtrip_or_overflow_of_canonical
    (s1 s2 : Sign) (m1 m2 : Nat) (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (hpos : 0 < (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1)
    (hcanon : 2 ^ 52 ≤ (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 ∨
      (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1 ≤ -1074) :
    let res := UnpackedFloat.div Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2)
    (Float.Model.pack res).unpack = res ∨
      (Float.Model.pack res).unpack = .infinity (s1 / s2) := by
  have h := unpack_model_pack_roundWithAccuracy (s1 / s2)
    (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 hpos
    (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1
    (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.2 hcanon
  simpa [UnpackedFloat.div] using h

theorem unpacked_mul_pack_roundtrip_or_overflow
    (s1 s2 : Sign) (m1 m2 : Nat) (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (h1 : 2 ^ 52 ≤ m1 ∨ e1 ≤ -1074)
    (h2 : 2 ^ 52 ≤ m2 ∨ e2 ≤ -1074) :
    let res := UnpackedFloat.mul Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2)
    (Float.Model.pack res).unpack = res ∨
      (Float.Model.pack res).unpack = .infinity (s1 * s2) := by
  have hcanon := mul_canonical m1 e1 m2 e2 hm1 hm2 h1 h2
  have h := unpack_model_pack_roundWithAccuracy (s1 * s2) (m1 * m2) (Nat.mul_pos hm1 hm2)
    (e1 + e2) .exact hcanon
  simpa [UnpackedFloat.mul] using h

end Exr.FloatModelRound

namespace Exr.FloatModelRound

theorem rangeBit_false_of_zero (k : Nat) :
    (ExtendedMantissa.ofMantissaAndAccuracy 0 .exact >>> (k + 1)).roundBit = false := by
  induction k with
  | zero => rfl
  | succ k ih =>
      have hm0 : (ExtendedMantissa.ofMantissaAndAccuracy 0 .exact >>> (k + 1)).mantissa = 0 := by
        rw [ofMantissaAndAccuracy_shift_mantissa_acc]
        simp
      rw [show k + 1 + 1 = (k + 1) + 1 by omega]
      change (ExtendedMantissa.shiftRightOne
        (ExtendedMantissa.ofMantissaAndAccuracy 0 .exact >>> (k + 1))).roundBit = false
      simp [ExtendedMantissa.shiftRightOne, hm0]

theorem roundWithAccuracy_zero_exact (sign : Sign) (e : Int) :
    UnpackedFloat.roundWithAccuracy Format.binary64 sign 0 e .exact = .zero sign := by
  unfold UnpackedFloat.roundWithAccuracy
  by_cases he : -1074 ≤ e
  · have hle : Format.binary64.targetExponent (totalExponent 0 e) ≤ e := by
      rw [targetExp64]
      simp [Nat.log2]
      omega
    rw [shiftToTargetExponent_binary64_eq_no_shift 0 e .exact hle]
    dsimp only
    rw [roundedMantissa_of_exact]
    rw [shiftToTargetExponent_binary64_eq_no_shift 0 e .exact hle]
    simp [ExtendedMantissa.ofMantissaAndAccuracy]
  · have hlt : e < -1074 := by omega
    have hT : Format.binary64.targetExponent (totalExponent 0 e) = -1074 := by
      rw [targetExp64]
      simp [Nat.log2]
      omega
    set S := (-1074 - e).toNat
    have hS : (S : Int) = -1074 - e := Int.toNat_sub_of_le (by omega)
    have hSpos : 0 < S := by omega
    have hshift : (Format.binary64.targetExponent (totalExponent 0 e) - e).toNat = S := by
      rw [hT]
    have hm : (ExtendedMantissa.ofMantissaAndAccuracy 0 .exact >>> S).mantissa = 0 := by
      rw [ofMantissaAndAccuracy_shift_mantissa_acc]
      simp
    obtain ⟨k, hk⟩ : ∃ k, S = k + 1 := ⟨S - 1, by omega⟩
    have hrb : (ExtendedMantissa.ofMantissaAndAccuracy 0 .exact >>> S).roundBit = false := by
      rw [hk]
      exact rangeBit_false_of_zero k
    have hr : (ExtendedMantissa.ofMantissaAndAccuracy 0 .exact >>> S).roundedMantissa = 0 := by
      have hz := roundedMantissa_zero_of_zero_roundfalse
        (ExtendedMantissa.ofMantissaAndAccuracy 0 .exact >>> S) hm hrb 0
      simpa [extendedMantissa_shift_zero] using hz
    have he1 : e + (S : Int) = -1074 := by omega
    rw [show UnpackedFloat.shiftToTargetExponent Format.binary64 0 e .exact =
        (ExtendedMantissa.ofMantissaAndAccuracy 0 .exact >>> S, e + (S : Int)) by
      rw [shiftToTargetExponent_binary64_unfold, hshift]]
    dsimp only
    rw [hr]
    rw [he1]
    rw [shiftToTargetExponent_binary64_eq_no_shift 0 (-1074) .exact (by
      rw [targetExp64]
      simp [Nat.log2])]
    simp [ExtendedMantissa.ofMantissaAndAccuracy]

end Exr.FloatModelRound

namespace Exr.FloatModelRound

def PackedOrOverflow (u : UnpackedFloat) : Prop :=
  (Float.Model.pack u).unpack = u ∨ ∃ s, (Float.Model.pack u).unpack = .infinity s

theorem packedOrOverflow_zero (sign : Sign) : PackedOrOverflow (.zero sign) := by
  left
  cases sign <;> rfl

theorem packedOrOverflow_finite (sign : Sign) (m : Nat) (e : Int) (hm : 0 < m)
    (hm53 : m < 2 ^ 53) (helo : -1074 ≤ e) (hsub : m < 2 ^ 52 → e = -1074) :
    PackedOrOverflow (.finite sign m e hm) := by
  by_cases hhi : e ≤ 971
  · left
    exact unpack_pack_finite_roundtrip sign m e hm hm53 helo hhi hsub
  · right
    exact ⟨sign, model_unpack_pack_finite_overflow sign m e hm (by omega)⟩

theorem packedOrOverflow_of_roundWithAccuracy
    (sign : Sign) (m : Nat) (hm : 0 < m) (e : Int) (acc : Accuracy)
    (hcanon : 2 ^ 52 ≤ m ∨ e ≤ -1074) :
    PackedOrOverflow (UnpackedFloat.roundWithAccuracy Format.binary64 sign m e acc) := by
  rcases roundWithAccuracy_binary64_canonical sign m hm e acc hcanon with hzero | hfin
  · left
    rw [hzero]
    cases sign <;> rfl
  · rcases hfin with ⟨m', e', hm', hres, hm53, helo, hsub⟩
    rw [hres]
    exact packedOrOverflow_finite sign m' e' hm' hm53 helo hsub

theorem packedOrOverflow_round (sign : Sign) (m : Nat) (e : Int) :
    PackedOrOverflow (UnpackedFloat.round Format.binary64 sign m e) := by
  by_cases hm : 0 < m
  · unfold UnpackedFloat.round
    set T := Format.binary64.targetExponent (totalExponent m e)
    set S := (e - T).toNat
    set m' := m <<< S
    set e' := e - (S : Int)
    have hSval : (S : Int) = max (e - T) 0 := Int.toNat_eq_max (e - T)
    have he' : e' = min e T := by
      simp only [e']
      omega
    have hm' : 0 < m' := by
      simp only [m']
      exact Nat.shiftLeft_pos_iff.mpr hm
    have hTval : T = (m.log2 : Int) + e - 52 ∨ T = -1074 := by
      have hTunf : T = max ((m.log2 : Int) + e - 52) (-1074) := by
        simpa [T] using targetExp64 m e
      rw [hTunf]
      by_cases h : -1074 ≤ (m.log2 : Int) + e - 52
      · left; exact max_eq_left h
      · right; exact max_eq_right (by omega)
    have hcanon : 2 ^ 52 ≤ m' ∨ e' ≤ -1074 := by
      by_cases hT : T ≤ -1074
      · right
        rw [he']
        exact le_trans (min_le_right _ _) hT
      · have hTgt : (-1074 : Int) < T := by omega
        have hTfirst : T = (m.log2 : Int) + e - 52 := by
          rcases hTval with h | h
          · exact h
          · omega
        by_cases heT : e ≤ T
        · left
          have hS0 : S = 0 := by
            have hmax : max (e - T) 0 = 0 := max_eq_right (by omega)
            have : (S : Int) = 0 := by rw [hSval, hmax]
            exact Int.ofNat_inj.mp (by simpa using this)
          have hlog : 52 ≤ m.log2 := by omega
          have hm52 : 2 ^ 52 ≤ m := (Nat.le_log2 (Nat.ne_of_gt hm)).mp hlog
          simp only [m', hS0, Nat.shiftLeft_zero]
          exact hm52
        · left
          have hSval' : (S : Int) = e - T := by
            have hmax : max (e - T) 0 = e - T := max_eq_left (by omega)
            rw [hSval, hmax]
          have hSpos : 0 < S := by omega
          have hS52 : (S : Int) = 52 - (m.log2 : Int) := by omega
          have hlogle : m.log2 ≤ 52 := by omega
          have hpow : 2 ^ m.log2 * 2 ^ S = 2 ^ 52 := by
            rw [← Nat.pow_add]
            congr 1
            have : (m.log2 + S : Nat) = 52 := by
              have hcast : ((m.log2 + S : Nat) : Int) = 52 := by
                push_cast
                omega
              exact_mod_cast hcast
            exact this
          have hmge : 2 ^ m.log2 ≤ m := Nat.log2_self_le (Nat.ne_of_gt hm)
          have hmul : m * 2 ^ S ≥ 2 ^ m.log2 * 2 ^ S :=
            Nat.mul_le_mul_right _ hmge
          simp only [m']
          rw [Nat.shiftLeft_eq]
          calc (2 : Nat) ^ 52 = 2 ^ m.log2 * 2 ^ S := hpow.symm
            _ ≤ m * 2 ^ S := hmul
    exact packedOrOverflow_of_roundWithAccuracy sign m' hm' e' .exact hcanon
  · have hm0 : m = 0 := Nat.eq_zero_of_not_pos hm
    subst hm0
    left
    have heq : UnpackedFloat.round Format.binary64 sign 0 e =
        UnpackedFloat.roundWithAccuracy Format.binary64 sign 0
          (e - ((e - Format.binary64.targetExponent (totalExponent 0 e)).toNat : Int)) .exact := by
      simp [UnpackedFloat.round, UnpackedFloat.decreaseExponent]
    rw [heq, roundWithAccuracy_zero_exact]
    cases sign <;> rfl

end Exr.FloatModelRound

namespace Exr.FloatModelRound

def CanonicalU : UnpackedFloat → Prop
  | .finite _ m e _ => m < 2 ^ 53 ∧ -1074 ≤ e ∧ (m < 2 ^ 52 → e = -1074)
  | _ => True

theorem packedOrOverflow_of_canonicalU : ∀ u, CanonicalU u → PackedOrOverflow u
  | .zero s, _ => packedOrOverflow_zero s
  | .infinity s, _ => by
      left
      cases s <;> rfl
  | .notANumber, _ => by
      left
      rfl
  | .finite s m e hm, h => packedOrOverflow_finite s m e hm h.1 h.2.1 h.2.2

theorem packedOrOverflow_normalize (mantissa : Int) (exponent : Int) (zeroSign : Sign) :
    PackedOrOverflow (UnpackedFloat.normalize Format.binary64 mantissa exponent zeroSign) := by
  unfold UnpackedFloat.normalize
  cases h : compare mantissa 0 with
  | lt => exact packedOrOverflow_round _ _ _
  | eq => exact packedOrOverflow_zero _
  | gt => exact packedOrOverflow_round _ _ _

theorem packedOrOverflow_add_finite
    (s1 s2 : Sign) (m1 m2 : Nat) (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2) :
    PackedOrOverflow (UnpackedFloat.add Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2)) := by
  unfold UnpackedFloat.add
  exact packedOrOverflow_normalize _ _ _

theorem packedOrOverflow_sub_finite
    (s1 s2 : Sign) (m1 m2 : Nat) (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2) :
    PackedOrOverflow (UnpackedFloat.sub Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2)) := by
  unfold UnpackedFloat.sub
  exact packedOrOverflow_normalize _ _ _

theorem unpack_pack_zero_model (s : Sign) :
    (Float.Model.pack (.zero s)).unpack = .zero s := by
  cases s <;> rfl

theorem unpack_pack_inf_model (s : Sign) :
    (Float.Model.pack (.infinity s)).unpack = .infinity s := by
  cases s <;> rfl

theorem unpack_pack_nan_model :
    (Float.Model.pack .notANumber).unpack = .notANumber := rfl

theorem packedOrOverflow_add
    (a b : UnpackedFloat) (ha : CanonicalU a) (hb : CanonicalU b) :
    PackedOrOverflow (UnpackedFloat.add Format.binary64 a b) := by
  cases a with
  | notANumber =>
      simp only [UnpackedFloat.add]
      exact Or.inl unpack_pack_nan_model
  | infinity s1 =>
      cases b with
      | notANumber =>
          simp only [UnpackedFloat.add]
          exact Or.inl unpack_pack_nan_model
      | infinity s2 =>
          simp only [UnpackedFloat.add]
          left
          cases s1 <;> cases s2 <;> simp +decide [unpack_pack_inf_model, unpack_pack_nan_model]
      | zero s2 =>
          simp only [UnpackedFloat.add]
          exact Or.inl (unpack_pack_inf_model s1)
      | finite s2 m2 e2 hm2 =>
          simp only [UnpackedFloat.add]
          exact Or.inl (unpack_pack_inf_model s1)
  | zero s1 =>
      cases b with
      | notANumber =>
          simp only [UnpackedFloat.add]
          exact Or.inl unpack_pack_nan_model
      | infinity s2 =>
          simp only [UnpackedFloat.add]
          exact Or.inl (unpack_pack_inf_model s2)
      | zero s2 =>
          simp only [UnpackedFloat.add]
          left
          cases s1 <;> cases s2 <;> simp +decide [unpack_pack_zero_model]
      | finite s2 m2 e2 hm2 =>
          simp only [UnpackedFloat.add]
          exact packedOrOverflow_of_canonicalU _ hb
  | finite s1 m1 e1 hm1 =>
      cases b with
      | notANumber =>
          simp only [UnpackedFloat.add]
          exact Or.inl unpack_pack_nan_model
      | infinity s2 =>
          simp only [UnpackedFloat.add]
          exact Or.inl (unpack_pack_inf_model s2)
      | zero s2 =>
          simp only [UnpackedFloat.add]
          exact packedOrOverflow_of_canonicalU _ ha
      | finite s2 m2 e2 hm2 => exact packedOrOverflow_add_finite s1 s2 m1 m2 e1 e2 hm1 hm2

theorem packedOrOverflow_sub
    (a b : UnpackedFloat) (ha : CanonicalU a) (hb : CanonicalU b) :
    PackedOrOverflow (UnpackedFloat.sub Format.binary64 a b) := by
  cases a with
  | notANumber =>
      simp only [UnpackedFloat.sub]
      exact Or.inl unpack_pack_nan_model
  | infinity s1 =>
      cases b with
      | notANumber =>
          simp only [UnpackedFloat.sub]
          exact Or.inl unpack_pack_nan_model
      | infinity s2 =>
          simp only [UnpackedFloat.sub]
          left
          cases s1 <;> cases s2 <;> simp +decide [unpack_pack_inf_model, unpack_pack_nan_model]
      | zero s2 =>
          simp only [UnpackedFloat.sub]
          exact Or.inl (unpack_pack_inf_model s1)
      | finite s2 m2 e2 hm2 =>
          simp only [UnpackedFloat.sub]
          exact Or.inl (unpack_pack_inf_model s1)
  | zero s1 =>
      cases b with
      | notANumber =>
          simp only [UnpackedFloat.sub]
          exact Or.inl unpack_pack_nan_model
      | infinity s2 =>
          simp only [UnpackedFloat.sub]
          exact Or.inl (unpack_pack_inf_model (-s2))
      | zero s2 =>
          simp only [UnpackedFloat.sub]
          left
          cases s1 <;> cases s2 <;> simp +decide [unpack_pack_zero_model]
      | finite s2 m2 e2 hm2 =>
          simp only [UnpackedFloat.sub]
          exact packedOrOverflow_of_canonicalU _ (by simpa [CanonicalU] using hb)
  | finite s1 m1 e1 hm1 =>
      cases b with
      | notANumber =>
          simp only [UnpackedFloat.sub]
          exact Or.inl unpack_pack_nan_model
      | infinity s2 =>
          simp only [UnpackedFloat.sub]
          exact Or.inl (unpack_pack_inf_model (-s2))
      | zero s2 =>
          simp only [UnpackedFloat.sub]
          exact packedOrOverflow_of_canonicalU _ ha
      | finite s2 m2 e2 hm2 => exact packedOrOverflow_sub_finite s1 s2 m1 m2 e1 e2 hm1 hm2

end Exr.FloatModelRound

namespace Exr.FloatModelRound

theorem roundBinary64_eq_of_grid_close (x y : ℝ) (hx : x ≠ 0)
    (hy : ∃ K : ℤ, y = (K : ℝ) * (2 : ℝ) ^ (((binExp x - 52 : ℤ) : ℝ)))
    (hlt : |y - x| < (1 / 2) * (2 : ℝ) ^ (((binExp x - 52 : ℤ) : ℝ))) :
    roundBinary64 x = y := by
  obtain ⟨K, rfl⟩ := hy
  set scale : ℝ := (2 : ℝ) ^ (((binExp x - 52 : ℤ) : ℝ)) with hscale_def
  have hscale : 0 < scale := Real.rpow_pos_of_pos (by norm_num : (0 : ℝ) < 2) _
  have hscale_ne : scale ≠ 0 := ne_of_gt hscale
  have hdiff : |(K : ℝ) * scale - x| = |(K : ℝ) - x / scale| * scale := by
    have : (K : ℝ) * scale - x = ((K : ℝ) - x / scale) * scale := by
      field_simp [hscale_ne]
    rw [this, abs_mul, abs_of_pos hscale]
  have hlt'' : |(K : ℝ) - x / scale| * scale < (1 / 2) * scale := by
    rw [← hdiff]
    exact hlt
  have hlt' : |(K : ℝ) - x / scale| < 1 / 2 := by
    exact lt_of_mul_lt_mul_right hlt'' (le_of_lt hscale)
  have hlt2 : |(K : ℝ) - x / scale| < 1 / 2 := hlt'
  have hinterval : x / scale ∈ Set.Ico ((K : ℝ) - 1 / 2) ((K : ℝ) + 1 / 2) := by
    rw [Set.mem_Ico]
    constructor
    · have := (abs_lt.mp hlt2).2
      linarith
    · have := (abs_lt.mp hlt2).1
      linarith
  unfold roundBinary64
  rw [ite_eq_right hx]
  dsimp only
  have hround : _root_.round (x / (2 : ℝ) ^ (((binExp x - 52 : ℤ) : ℝ))) = K := by
    have hxscale : x / (2 : ℝ) ^ (((binExp x - 52 : ℤ) : ℝ)) = x / scale := by rw [hscale_def]
    rw [hxscale]
    exact (round_eq_iff (x := x / scale) (n := K)).mpr hinterval
  rw [hround]

/-- Restricted structural form of zero-mantissa `roundWithAccuracy` at or below
    the subnormal limit: signed zero, or (only at `e = -1074` with round-up
    accuracy) the canonical finite value `1 * 2^-1074`. -/
theorem roundWithAccuracy_zero_le_struct (sign : Sign) (e : Int) (acc : Accuracy)
    (he : e ≤ -1074) :
    UnpackedFloat.roundWithAccuracy Format.binary64 sign 0 e acc = .zero sign ∨
    ∃ m' e' hm', UnpackedFloat.roundWithAccuracy Format.binary64 sign 0 e acc =
        .finite sign m' e' hm' ∧ m' = 1 ∧ e' = -1074 := by
  unfold UnpackedFloat.roundWithAccuracy
  have hT : Format.binary64.targetExponent (totalExponent 0 e) = -1074 := by
    rw [targetExp64]
    simp [Nat.log2]
    omega
  set S : Nat := (-1074 - e).toNat with hSdef
  have hSval : (S : Int) = -1074 - e := Int.toNat_sub_of_le he
  rw [show UnpackedFloat.shiftToTargetExponent Format.binary64 0 e acc =
      (ExtendedMantissa.ofMantissaAndAccuracy 0 acc >>> S, e + (S : Int)) by
    rw [shiftToTargetExponent_binary64_unfold]
    rw [hT]]
  have he1 : e + (S : Int) = -1074 := by omega
  dsimp only
  rw [he1]
  by_cases hS0 : S = 0
  · rw [hS0, extendedMantissa_shift_zero]
    have hcond0 : (UnpackedFloat.shiftToTargetExponent Format.binary64 0 (-1074) .exact).1.mantissa = 0 := by
      rw [shiftToTargetExponent_binary64_unfold]
      rw [show Format.binary64.targetExponent (totalExponent 0 (-1074)) = -1074 by
        rw [targetExp64]
        simp [Nat.log2]]
      simp [ofMantissaAndAccuracy_shift_mantissa_acc]
    have hcond1 : ¬ (UnpackedFloat.shiftToTargetExponent Format.binary64 1 (-1074) .exact).1.mantissa = 0 := by
      rw [shiftToTargetExponent_binary64_unfold]
      rw [show Format.binary64.targetExponent (totalExponent 1 (-1074)) = -1074 by
        rw [targetExp64]
        simp [Nat.log2]]
      simp [ofMantissaAndAccuracy_shift_mantissa_acc]
    cases acc with
    | exact =>
        left
        simp only [ExtendedMantissa.ofMantissaAndAccuracy, ExtendedMantissa.roundedMantissa,
          ExtendedMantissa.accuracy, Accuracy.roundToNearestEven]
        simp [hcond0]
    | inexact ord =>
        cases ord with
        | lt =>
            left
            simp only [ExtendedMantissa.ofMantissaAndAccuracy, ExtendedMantissa.roundedMantissa,
              ExtendedMantissa.accuracy, Accuracy.roundToNearestEven]
            simp [hcond0]
        | eq =>
            left
            simp only [ExtendedMantissa.ofMantissaAndAccuracy, ExtendedMantissa.roundedMantissa,
              ExtendedMantissa.accuracy, Accuracy.roundToNearestEven]
            simp [hcond0]
        | gt =>
            right
            refine ⟨1, -1074, by decide, ?_, rfl, rfl⟩
            have hc1 : (UnpackedFloat.shiftToTargetExponent Format.binary64 1 (-1074) .exact).1.mantissa = 1 := by
              rw [shiftToTargetExponent_binary64_unfold]
              rw [show Format.binary64.targetExponent (totalExponent 1 (-1074)) = -1074 by
                rw [targetExp64]
                simp [Nat.log2]]
              rfl
            have hc2 : (UnpackedFloat.shiftToTargetExponent Format.binary64 1 (-1074) .exact).2 = -1074 := by
              rw [shiftToTargetExponent_binary64_unfold]
              rw [show Format.binary64.targetExponent (totalExponent 1 (-1074)) = -1074 by
                rw [targetExp64]
                simp [Nat.log2]]
              rfl
            simp only [ExtendedMantissa.ofMantissaAndAccuracy, ExtendedMantissa.roundedMantissa,
              ExtendedMantissa.accuracy, Accuracy.roundToNearestEven, Nat.zero_add, hc1, hc2]
            simp
  · have hSpos : 0 < S := Nat.pos_of_ne_zero hS0
    have hm : (ExtendedMantissa.ofMantissaAndAccuracy 0 acc >>> S).mantissa = 0 := by
      rw [ofMantissaAndAccuracy_shift_mantissa_acc]
      simp
    have hrb : (ExtendedMantissa.ofMantissaAndAccuracy 0 acc >>> S).roundBit = false :=
      rangeBit_false_of_shift_pos_zero acc S hSpos
    have hr : (ExtendedMantissa.ofMantissaAndAccuracy 0 acc >>> S).roundedMantissa = 0 := by
      have hz := roundedMantissa_zero_of_zero_roundfalse
        (ExtendedMantissa.ofMantissaAndAccuracy 0 acc >>> S) hm hrb 0
      simpa [extendedMantissa_shift_zero] using hz
    left
    rw [hr]
    rw [shiftToTargetExponent_binary64_eq_no_shift 0 (-1074) .exact (by
      rw [targetExp64]
      simp [Nat.log2])]
    rfl

/-- Zero-mantissa `roundWithAccuracy` at or below the subnormal limit packs back
    to itself (its result is signed zero or the canonical `1 * 2^-1074`). -/
theorem pack_roundWithAccuracy_zero_of_le (sign : Sign) (e : Int)
    (acc : Accuracy) (he : e ≤ -1074) :
    (Float.Model.pack (UnpackedFloat.roundWithAccuracy Format.binary64 sign 0 e acc)).unpack =
      UnpackedFloat.roundWithAccuracy Format.binary64 sign 0 e acc := by
  rcases roundWithAccuracy_zero_le_struct sign e acc he with hz | ⟨m', e', hm', hfin, hm1, he1⟩
  · rw [hz]
    cases sign <;> rfl
  · subst hm1
    subst he1
    rw [hfin]
    exact unpack_pack_finite_roundtrip sign 1 (-1074) (by decide) (by decide)
      (by omega) (by omega) (fun _ => rfl)

/-- The finite division lift without a positivity hypothesis on the quotient
    mantissa. -/
theorem unpacked_div_pack_roundtrip_or_overflow
    (s1 s2 : Sign) (m1 m2 : Nat) (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (hcanon : 2 ^ 52 ≤ (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 ∨
      (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1 ≤ -1074) :
    let res := UnpackedFloat.div Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2)
    (Float.Model.pack res).unpack = res ∨
      (Float.Model.pack res).unpack = .infinity (s1 / s2) := by
  by_cases hpos : 0 < (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1
  · exact unpacked_div_pack_roundtrip_or_overflow_of_canonical s1 s2 m1 m2 e1 e2
      hm1 hm2 hpos hcanon
  · have hT : (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1 ≤ -1074 := by
      rcases hcanon with h | h
      · omega
      · exact h
    have h := pack_roundWithAccuracy_zero_of_le (s1 / s2)
      (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1
      (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.2 hT
    have hm0 : (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 = 0 :=
      Nat.eq_zero_of_not_pos hpos
    rw [← hm0] at h
    have hdiv : UnpackedFloat.div Format.binary64
          (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2) =
        UnpackedFloat.roundWithAccuracy Format.binary64 (s1 / s2)
          (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1
          (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1
          (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.2 := rfl
    rw [hdiv]
    left
    exact h

/-- No-tie instantiation of the ideal bridge: a packed binary64 significand at
    the operation's ULP exponent within a strict half-ULP of `x` is exactly the
    ideal rounding of `x` (overflow is excluded by hypothesis). -/
theorem roundBinary64_eq_of_packed_strict (s : Sign) (m : Nat) (bb : ℤ)
    (_hm : 0 < m) (_hm53 : m < 2 ^ 53) (x : ℝ) (hx : x ≠ 0) (hb : binExp x = bb)
    (hlt : |signValue s * (m : ℝ) * (2 : ℝ) ^ ((bb - 52 : ℤ) : ℝ) - x| <
      (1 / 2) * (2 : ℝ) ^ ((bb - 52 : ℤ) : ℝ)) :
    roundBinary64 x = signValue s * (m : ℝ) * (2 : ℝ) ^ ((bb - 52 : ℤ) : ℝ) := by
  apply roundBinary64_eq_of_grid_close x
    (signValue s * (m : ℝ) * (2 : ℝ) ^ ((bb - 52 : ℤ) : ℝ)) hx
  · refine ⟨if s = .negative then -(m : ℤ) else (m : ℤ), ?_⟩
    cases s <;> simp [signValue, hb]
  · simpa [hb] using hlt

end Exr.FloatModelRound


/-! ## Conditional agreement with the ideal model (no overflow, no underflow, no tie)

`Float.Model.pack` can overflow to infinity and rounds ties to even, while
`roundBinary64` has an unbounded exponent and rounds ties away from zero.
These theorems state exactly when the two agree. -/

namespace Exr.FloatModelRound

theorem binExp_eq_of_bounds (z : ℝ) (k : ℤ) (hz : z ≠ 0)
    (hlo : (2 : ℝ) ^ ((k : ℤ) : ℝ) ≤ |z|)
    (hhi : |z| < (2 : ℝ) ^ (((k + 1 : ℤ) : ℝ))) : binExp z = k := by
  have hpos : 0 < |z| := abs_pos.mpr hz
  unfold binExp
  rw [Int.floor_eq_iff]
  constructor
  · exact (Real.le_logb_iff_rpow_le (by norm_num : (1 : ℝ) < 2) hpos).mpr hlo
  · have := (Real.logb_lt_iff_lt_rpow (by norm_num : (1 : ℝ) < 2) hpos).mpr hhi
    push_cast at this
    exact this

theorem binExp_finite_value (s : Sign) (m : Nat) (e : Int) (hm : 0 < m) :
    binExp (signValue s * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)) =
      (m.log2 : ℤ) + e := by
  have hm0 : m ≠ 0 := Nat.pos_iff_ne_zero.mp hm
  have hlo : 2 ^ m.log2 ≤ m := Nat.log2_self_le hm0
  have hhi : m < 2 ^ (m.log2 + 1) := Nat.lt_log2_self
  have hloR : (2 : ℝ) ^ m.log2 ≤ (m : ℝ) := by exact_mod_cast hlo
  have hhiR : (m : ℝ) < (2 : ℝ) ^ (m.log2 + 1) := by exact_mod_cast hhi
  have he : 0 < (2 : ℝ) ^ ((e : ℤ) : ℝ) := Real.rpow_pos_of_pos (by norm_num) _
  have habs : |signValue s * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)| =
      (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
    rw [abs_mul, abs_mul, abs_signValue, abs_of_pos he,
      abs_of_nonneg (Nat.cast_nonneg m)]
    ring
  have hsplit : ∀ n : Nat, (2 : ℝ) ^ ((((n : ℤ) + e : ℤ)) : ℝ) =
      (2 : ℝ) ^ n * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
    intro n
    push_cast
    rw [Real.rpow_add (by norm_num : (0 : ℝ) < 2), Real.rpow_natCast]
  apply binExp_eq_of_bounds
  · rw [← abs_pos, habs]
    exact mul_pos (by exact_mod_cast hm) he
  · rw [habs, hsplit]
    exact mul_le_mul_of_nonneg_right hloR (le_of_lt he)
  · rw [habs, show ((m.log2 : ℤ) + e + 1 : ℤ) = ((m.log2 + 1 : Nat) : ℤ) + e by push_cast; ring,
      hsplit]
    exact mul_lt_mul_of_pos_right hhiR he

/-- Ideal-model agreement on a grid: when `y` lies on the binary64 grid of `x`,
    is within half an ULP of `x`, and `x` is not a midpoint of that grid (no
    tie), `roundBinary64 x = y`. -/
theorem roundBinary64_eq_of_grid_le_noTie (x y : ℝ) (hx : x ≠ 0) (K : ℤ)
    (hy : y = (K : ℝ) * (2 : ℝ) ^ (((binExp x - 52 : ℤ) : ℝ)))
    (hle : |y - x| ≤ (1 / 2) * (2 : ℝ) ^ (((binExp x - 52 : ℤ) : ℝ)))
    (hnotie : ∀ J : ℤ, x ≠ ((J : ℝ) + 1 / 2) * (2 : ℝ) ^ (((binExp x - 52 : ℤ) : ℝ))) :
    roundBinary64 x = y := by
  apply roundBinary64_eq_of_grid_close x y hx ⟨K, hy⟩
  rcases lt_or_eq_of_le hle with hlt | heq
  · exact hlt
  · exfalso
    set sc : ℝ := (2 : ℝ) ^ (((binExp x - 52 : ℤ) : ℝ))
    rcases abs_eq (by positivity : (0 : ℝ) ≤ 1 / 2 * sc) |>.mp heq with h | h
    · exact hnotie (K - 1) (by rw [hy] at h; push_cast; linarith)
    · exact hnotie K (by rw [hy] at h; linarith)

/-- Exact-accuracy binary64 rounding (`UnpackedFloat.roundWithAccuracy … .exact`,
    the core of `mul`) agrees with the ideal `roundBinary64` when the result is
    in the normal range (no underflow below the ideal grid) and the exact value
    is not a tie. -/
theorem roundWithAccuracy_exact_eq_roundBinary64 (sign : Sign) (m : Nat) (hm : 0 < m)
    (e : Int) (hbig : 52 ≤ m.log2)
    (hnormal : -1074 ≤ (m.log2 : ℤ) + e - 52)
    (hnotie : ∀ J : ℤ, signValue sign * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) ≠
      ((J : ℝ) + 1 / 2) * (2 : ℝ) ^ ((((m.log2 : ℤ) + e - 52 : ℤ)) : ℝ)) :
    unpackedValue (UnpackedFloat.roundWithAccuracy Format.binary64 sign m e .exact) =
      some (roundBinary64 (signValue sign * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ))) := by
  set x := signValue sign * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) with hxdef
  have hexp : exp64 m e = (m.log2 : ℤ) + e - 52 := by
    unfold exp64 shift64
    rw [targetExp64]
    have : max (Int.ofNat m.log2 + e - 52) (-1074) = Int.ofNat m.log2 + e - 52 := by
      simp only [Int.ofNat_eq_natCast]; omega
    rw [this]
    simp only [Int.ofNat_eq_natCast]
    omega
  have hbx : binExp x = (m.log2 : ℤ) + e := binExp_finite_value sign m e hm
  have hx : x ≠ 0 := by
    have : 0 < |x| := by
      rw [hxdef, abs_mul, abs_mul, abs_signValue]
      have : (0 : ℝ) < (m : ℝ) := by exact_mod_cast hm
      have : (0 : ℝ) < |(2 : ℝ) ^ ((e : ℤ) : ℝ)| :=
        abs_pos.mpr (ne_of_gt (Real.rpow_pos_of_pos (by norm_num) _))
      positivity
    exact abs_pos.mp this
  have hval := roundWithAccuracy_binary64_exact_eq_shifted sign m hm e
  rcases roundWithAccuracy_binary64_exact_value_error sign m hm e with ⟨y, hy, herr⟩
  rw [hval] at hy
  have hyv := (Option.some.inj hy)
  rw [hval, hyv]
  congr 1
  symm
  have hsc : (((binExp x - 52 : ℤ)) : ℝ) = ((exp64 m e : ℤ) : ℝ) := by
    rw [hbx, hexp]
  apply roundBinary64_eq_of_grid_le_noTie x y hx
    ((if sign = .negative then -1 else 1) * (rounded64 m e : ℤ))
  · rw [← hyv, hsc]
    cases sign <;> simp [signValue]
  · rw [hsc]; exact herr
  · intro J
    rw [hbx]
    have := hnotie J
    simpa [hxdef] using this

/-- Conditional agreement of the gated binary64 multiplication with the ideal
    model: for normal-significand finite operands, if the packed product does
    not overflow to infinity (`hnov`), the exact product is in the normal range
    (`hnormal`, no underflow below the ideal grid) and is not a rounding tie
    (`hnotie`), then the value of `Float.Model.pack (UnpackedFloat.mul …)` is
    exactly `roundBinary64` of the real product. -/
theorem unpacked_mul_pack_eq_roundBinary64
    (s1 s2 : Sign) (m1 m2 : Nat) (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (h1 : 2 ^ 52 ≤ m1) (h2 : 2 ^ 52 ≤ m2)
    (hnormal : -1074 ≤ ((m1 * m2).log2 : ℤ) + (e1 + e2) - 52)
    (hnov : (Float.Model.pack (UnpackedFloat.mul Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))).unpack ≠ .infinity (s1 * s2))
    (hnotie : ∀ J : ℤ,
      (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ)) *
        (signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ)) ≠
      ((J : ℝ) + 1 / 2) * (2 : ℝ) ^ ((((m1 * m2).log2 : ℤ) + (e1 + e2) - 52 : ℤ) : ℝ)) :
    packedValue (Float.Model.pack (UnpackedFloat.mul Format.binary64
        (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))) =
      some (roundBinary64 ((signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ)) *
        (signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ)))) := by
  have hrt : (Float.Model.pack (UnpackedFloat.mul Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))).unpack =
      UnpackedFloat.mul Format.binary64 (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2) := by
    rcases unpacked_mul_pack_roundtrip_or_overflow s1 s2 m1 m2 e1 e2 hm1 hm2
      (Or.inl h1) (Or.inl h2) with h | h
    · exact h
    · exact absurd h hnov
  have hprod : (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ)) *
        (signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ)) =
      signValue (s1 * s2) * ((m1 * m2 : Nat) : ℝ) *
        (2 : ℝ) ^ (((e1 + e2 : Int) : ℤ) : ℝ) := by
    rw [signValue_mul]
    have hcast : (((e1 + e2 : Int) : ℤ) : ℝ) = ((e1 : ℤ) : ℝ) + ((e2 : ℤ) : ℝ) := by
      push_cast; ring
    rw [hcast, Real.rpow_add (by norm_num : (0 : ℝ) < 2)]
    push_cast
    ring
  have hmul : 0 < m1 * m2 := Nat.mul_pos hm1 hm2
  have hbig : 52 ≤ (m1 * m2).log2 := by
    have h104 : 2 ^ 104 ≤ m1 * m2 := by
      calc 2 ^ 104 = 2 ^ 52 * 2 ^ 52 := by norm_num
        _ ≤ m1 * m2 := Nat.mul_le_mul h1 h2
    have := (Nat.le_log2 (Nat.pos_iff_ne_zero.mp hmul)).mpr h104
    omega
  unfold packedValue
  rw [hrt, hprod]
  unfold UnpackedFloat.mul
  exact roundWithAccuracy_exact_eq_roundBinary64 (s1 * s2) (m1 * m2) hmul (e1 + e2)
    hbig hnormal (by intro J; rw [← hprod]; exact hnotie J)

end Exr.FloatModelRound

namespace Exr.FloatModelRound

/-! ### Add/sub (shifted `round`) and division (inexact accuracy) agreement -/

/-- A value on the `2^E` grid within half a step of `x`, where `x` lies in the
    binade `[2^(E+52), 2^(E+53))`, is `roundBinary64 x` unless `x` is a tie. -/
theorem roundBinary64_eq_of_binade (x y : ℝ) (E K : ℤ)
    (hy : y = (K : ℝ) * (2 : ℝ) ^ ((E : ℤ) : ℝ))
    (hlo : (2 : ℝ) ^ (52 : ℕ) * (2 : ℝ) ^ ((E : ℤ) : ℝ) ≤ |x|)
    (hhi : |x| < (2 : ℝ) ^ (53 : ℕ) * (2 : ℝ) ^ ((E : ℤ) : ℝ))
    (hle : |y - x| ≤ (1 / 2) * (2 : ℝ) ^ ((E : ℤ) : ℝ))
    (hnotie : ∀ J : ℤ, x ≠ ((J : ℝ) + 1 / 2) * (2 : ℝ) ^ (((binExp x - 52 : ℤ)) : ℝ)) :
    roundBinary64 x = y := by
  have hpos : (0 : ℝ) < (2 : ℝ) ^ ((E : ℤ) : ℝ) := Real.rpow_pos_of_pos (by norm_num) _
  have hx : x ≠ 0 := by
    intro h0
    rw [h0, abs_zero] at hlo
    have : (0 : ℝ) < (2 : ℝ) ^ (52 : ℕ) * (2 : ℝ) ^ ((E : ℤ) : ℝ) := by positivity
    linarith
  have hsplit : ∀ n : ℕ, (2 : ℝ) ^ ((((E + n : ℤ)) : ℝ)) =
      (2 : ℝ) ^ n * (2 : ℝ) ^ ((E : ℤ) : ℝ) := by
    intro n
    push_cast
    rw [Real.rpow_add (by norm_num : (0 : ℝ) < 2), Real.rpow_natCast]
    ring
  have hb : binExp x = E + 52 := by
    apply binExp_eq_of_bounds x (E + 52) hx
    · have := hsplit 52; push_cast at this ⊢; rw [this]; exact hlo
    · have := hsplit 53
      rw [show ((E + 52 + 1 : ℤ)) = E + ((53 : ℕ) : ℤ) by push_cast; ring, hsplit]
      exact hhi
  have hE : (((binExp x - 52 : ℤ)) : ℝ) = ((E : ℤ) : ℝ) := by rw [hb]; push_cast; ring
  apply roundBinary64_eq_of_grid_le_noTie x y hx K
  · rw [hE]; exact hy
  · rw [hE]; exact hle
  · exact hnotie

/-- `UnpackedFloat.round` (the shifted-left path used by `normalize`, hence by
    `add`/`sub`) agrees with `roundBinary64` in the normal range without a tie. -/
theorem round_eq_roundBinary64 (sign : Sign) (m : Nat) (hm : 0 < m) (e : Int)
    (hnormal : -1022 ≤ binExp (signValue sign * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)))
    (hnotie : ∀ J : ℤ, signValue sign * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) ≠
      ((J : ℝ) + 1 / 2) * (2 : ℝ) ^ (((binExp (signValue sign * (m : ℝ) *
        (2 : ℝ) ^ ((e : ℤ) : ℝ)) - 52 : ℤ)) : ℝ)) :
    unpackedValue (UnpackedFloat.round Format.binary64 sign m e) =
      some (roundBinary64 (signValue sign * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ))) := by
  unfold UnpackedFloat.round
  set t : Int := Format.binary64.targetExponent (totalExponent m e) with ht
  let k : Nat := (e - t).toNat
  let m' : Nat := m <<< k
  let e' : Int := e - (k : Int)
  have hspec := decreaseExponent_value m e t
  have hval : (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
      (m' : ℝ) * (2 : ℝ) ^ ((e' : ℤ) : ℝ) := by
    simpa [m', e', k] using hspec.2
  have hm' : 0 < m' := by
    have hmul : m' = m * 2 ^ k := by simpa [m', k] using hspec.1
    rw [hmul]
    positivity
  change unpackedValue (UnpackedFloat.roundWithAccuracy Format.binary64 sign m' e' .exact) = _
  have hx : signValue sign * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
      signValue sign * (m' : ℝ) * (2 : ℝ) ^ ((e' : ℤ) : ℝ) := by
    rw [mul_assoc, hval, ← mul_assoc]
  have hb1 := binExp_finite_value sign m e hm
  have hb2 := binExp_finite_value sign m' e' hm'
  have hL : (m'.log2 : ℤ) + e' = (m.log2 : ℤ) + e := by
    rw [← hb2, ← hx, hb1]
  have htv : t = max (Int.ofNat m.log2 + e - 52) (-1074) := by
    rw [ht]; exact targetExp64 m e
  rw [hb1] at hnormal
  have ht' : t = (m.log2 : ℤ) + e - 52 := by
    rw [htv]; simp only [Int.ofNat_eq_natCast]; omega
  have he' : e' ≤ t := by
    show e - (((e - t).toNat : Nat) : Int) ≤ t
    omega
  have hbig : 52 ≤ m'.log2 := by omega
  have hres := roundWithAccuracy_exact_eq_roundBinary64 sign m' hm' e' hbig (by omega)
    (by
      intro J
      rw [hL, ← hb1, hx.symm]
      exact hnotie J)
  rw [hres, ← hx]

theorem roundBinary64_zero : roundBinary64 0 = 0 := by
  simp [roundBinary64]

private theorem signValue_natAbs_neg (z : Int) (hz : z < 0) :
    signValue .negative * (((-z).toNat : Nat) : ℝ) = (z : ℝ) := by
  have h : (((-z).toNat : Nat) : ℤ) = -z := Int.toNat_of_nonneg (by omega)
  have h' : ((((-z).toNat : Nat) : ℤ) : ℝ) = ((-z : ℤ) : ℝ) := by rw [h]
  simp only [Int.cast_natCast] at h'
  rw [h']
  simp [signValue]

private theorem signValue_natAbs_pos (z : Int) (hz : 0 < z) :
    signValue .positive * ((z.toNat : Nat) : ℝ) = (z : ℝ) := by
  have h : ((z.toNat : Nat) : ℤ) = z := Int.toNat_of_nonneg (by omega)
  have h' : (((z.toNat : Nat) : ℤ) : ℝ) = ((z : ℤ) : ℝ) := by rw [h]
  simp only [Int.cast_natCast] at h'
  rw [h']
  simp [signValue]

/-- `UnpackedFloat.normalize` of a signed integer significand agrees with
    `roundBinary64`; a zero significand (exact cancellation) gives zero on both
    sides, otherwise normal range and no tie are required. -/
theorem normalize_eq_roundBinary64 (z : Int) (e : Int) (zeroSign : Sign)
    (hnormal : (z : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) ≠ 0 →
      -1022 ≤ binExp ((z : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)))
    (hnotie : ∀ J : ℤ, (z : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) ≠
      ((J : ℝ) + 1 / 2) * (2 : ℝ) ^ (((binExp ((z : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)) - 52 : ℤ)) : ℝ)) :
    unpackedValue (UnpackedFloat.normalize Format.binary64 z e zeroSign) =
      some (roundBinary64 ((z : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ))) := by
  have hpos : (0 : ℝ) < (2 : ℝ) ^ ((e : ℤ) : ℝ) := Real.rpow_pos_of_pos (by norm_num) _
  unfold UnpackedFloat.normalize
  rcases lt_trichotomy z 0 with hz | hz | hz
  · have hc : compare z 0 = .lt := compare_lt_iff_lt.mpr hz
    simp only [hc]
    have hm : 0 < (-z).toNat := by omega
    have hx : signValue .negative * (((-z).toNat : Nat) : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        (z : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by rw [signValue_natAbs_neg z hz]
    have hne : (z : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) ≠ 0 := by
      have : (z : ℝ) < 0 := by exact_mod_cast hz
      nlinarith
    rw [round_eq_roundBinary64 .negative _ hm e (by rw [hx]; exact hnormal hne)
      (by rw [hx]; exact hnotie), hx]
  · have hc : compare z 0 = .eq := by rw [hz]; rfl
    simp only [hz]
    simp [unpackedValue, roundBinary64_zero]
  · have hc : compare z 0 = .gt := compare_gt_iff_gt.mpr hz
    simp only [hc]
    have hm : 0 < z.toNat := by omega
    have hx : signValue .positive * ((z.toNat : Nat) : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) =
        (z : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by rw [signValue_natAbs_pos z hz]
    have hne : (z : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) ≠ 0 := by
      have : (0 : ℝ) < (z : ℝ) := by exact_mod_cast hz
      positivity
    rw [round_eq_roundBinary64 .positive _ hm e (by rw [hx]; exact hnormal hne)
      (by rw [hx]; exact hnotie), hx]

private theorem aligned_term_value (s : Sign) (m : Nat) (e emin : Int) (hle : emin ≤ e) :
    ((s.apply (((m <<< (e - emin).toNat : Nat) : Int)) : Int) : ℝ) *
        (2 : ℝ) ^ ((emin : ℤ) : ℝ) =
      signValue s * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by
  rw [apply_cast_sign]
  have h := align_value m e emin hle
  calc signValue s * ((m <<< (e - emin).toNat : Nat) : ℝ) * (2 : ℝ) ^ ((emin : ℤ) : ℝ)
      = signValue s * (((m <<< (e - emin).toNat : Nat) : ℝ) *
          (2 : ℝ) ^ ((emin : ℤ) : ℝ)) := by ring
    _ = signValue s * ((m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ)) := by rw [← h]
    _ = signValue s * (m : ℝ) * (2 : ℝ) ^ ((e : ℤ) : ℝ) := by ring

private theorem packedValue_of_noOverflow (u : UnpackedFloat) (h : PackedOrOverflow u)
    (hnov : ∀ s, (Float.Model.pack u).unpack ≠ .infinity s) :
    packedValue (Float.Model.pack u) = unpackedValue u := by
  rcases h with h | ⟨s, h⟩
  · unfold packedValue; rw [h]
  · exact absurd h (hnov s)

/-- Conditional agreement of binary64 addition with the ideal model: finite
    operands, no overflow of the packed sum, and the exact sum (possibly zero:
    exact cancellation gives `+0 = roundBinary64 0`) normal and not a tie. -/
theorem unpacked_add_pack_eq_roundBinary64
    (s1 s2 : Sign) (m1 m2 : Nat) (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (hnov : ∀ s, (Float.Model.pack (UnpackedFloat.add Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))).unpack ≠ .infinity s)
    (hnormal : signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) +
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ) ≠ 0 →
      -1022 ≤ binExp (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) +
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ)))
    (hnotie : ∀ J : ℤ, signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) +
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ) ≠
      ((J : ℝ) + 1 / 2) * (2 : ℝ) ^ (((binExp (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) +
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ)) - 52 : ℤ)) : ℝ)) :
    packedValue (Float.Model.pack (UnpackedFloat.add Format.binary64
        (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))) =
      some (roundBinary64 (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) +
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ))) := by
  rw [packedValue_of_noOverflow _ (packedOrOverflow_add_finite s1 s2 m1 m2 e1 e2 hm1 hm2) hnov]
  set emin := min e1 e2
  set z := s1.apply (((m1 <<< (e1 - emin).toNat : Nat) : Int)) +
           s2.apply (((m2 <<< (e2 - emin).toNat : Nat) : Int)) with hz
  have hxz : (z : ℝ) * (2 : ℝ) ^ ((emin : ℤ) : ℝ) =
      signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) +
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ) := by
    rw [hz, Int.cast_add, add_mul, aligned_term_value s1 m1 e1 emin (min_le_left _ _),
      aligned_term_value s2 m2 e2 emin (min_le_right _ _)]
  unfold UnpackedFloat.add
  change unpackedValue (UnpackedFloat.normalize Format.binary64 z emin .positive) = _
  rw [normalize_eq_roundBinary64 z emin .positive (by rw [hxz]; exact hnormal)
    (by rw [hxz]; exact hnotie), hxz]

/-- Subtraction counterpart of `unpacked_add_pack_eq_roundBinary64`. -/
theorem unpacked_sub_pack_eq_roundBinary64
    (s1 s2 : Sign) (m1 m2 : Nat) (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (hnov : ∀ s, (Float.Model.pack (UnpackedFloat.sub Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))).unpack ≠ .infinity s)
    (hnormal : signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) -
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ) ≠ 0 →
      -1022 ≤ binExp (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) -
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ)))
    (hnotie : ∀ J : ℤ, signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) -
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ) ≠
      ((J : ℝ) + 1 / 2) * (2 : ℝ) ^ (((binExp (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) -
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ)) - 52 : ℤ)) : ℝ)) :
    packedValue (Float.Model.pack (UnpackedFloat.sub Format.binary64
        (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))) =
      some (roundBinary64 (signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) -
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ))) := by
  rw [packedValue_of_noOverflow _ (packedOrOverflow_sub_finite s1 s2 m1 m2 e1 e2 hm1 hm2) hnov]
  set emin := min e1 e2
  set z := s1.apply (((m1 <<< (e1 - emin).toNat : Nat) : Int)) -
           s2.apply (((m2 <<< (e2 - emin).toNat : Nat) : Int)) with hz
  have hxz : (z : ℝ) * (2 : ℝ) ^ ((emin : ℤ) : ℝ) =
      signValue s1 * (m1 : ℝ) * (2 : ℝ) ^ ((e1 : ℤ) : ℝ) -
        signValue s2 * (m2 : ℝ) * (2 : ℝ) ^ ((e2 : ℤ) : ℝ) := by
    rw [hz, Int.cast_sub, sub_mul, aligned_term_value s1 m1 e1 emin (min_le_left _ _),
      aligned_term_value s2 m2 e2 emin (min_le_right _ _)]
  unfold UnpackedFloat.sub
  change unpackedValue (UnpackedFloat.normalize Format.binary64 z emin .positive) = _
  rw [normalize_eq_roundBinary64 z emin .positive (by rw [hxz]; exact hnormal)
    (by rw [hxz]; exact hnotie), hxz]

/-- Conditional agreement of binary64 division (the inexact-accuracy path) with
    the ideal model: finite operands, no overflow of the packed quotient, the
    `divCore` target exponent above the subnormal clamp (`hcore`, the normal
    range), and the exact quotient not a tie. -/
theorem unpacked_div_pack_eq_roundBinary64
    (s1 s2 : Sign) (m1 m2 : Nat) (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (hcore : (-1074 : Int) < (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1)
    (hnov : (Float.Model.pack (UnpackedFloat.div Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))).unpack ≠ .infinity (s1 / s2))
    (hnotie : ∀ J : ℤ, signValue (s1 / s2) * ((m1 : ℝ) / (m2 : ℝ)) *
        (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ) ≠
      ((J : ℝ) + 1 / 2) * (2 : ℝ) ^ (((binExp (signValue (s1 / s2) * ((m1 : ℝ) / (m2 : ℝ)) *
        (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ)) - 52 : ℤ)) : ℝ)) :
    packedValue (Float.Model.pack (UnpackedFloat.div Format.binary64
        (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))) =
      some (roundBinary64 (signValue (s1 / s2) * ((m1 : ℝ) / (m2 : ℝ)) *
        (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ))) := by
  set q : ℝ := signValue (s1 / s2) * ((m1 : ℝ) / (m2 : ℝ)) *
    (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ) with hq
  have hm52 : 2 ^ 52 ≤ (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 :=
    divCore_four_pow52_of_target_gt m1 e1 m2 e2 hm1 hm2 hcore
  have hrt : (Float.Model.pack (UnpackedFloat.div Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))).unpack =
      UnpackedFloat.div Format.binary64 (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2) := by
    rcases unpacked_div_pack_roundtrip_or_overflow s1 s2 m1 m2 e1 e2 hm1 hm2
      (Or.inl hm52) with h | h
    · exact h
    · exact absurd h hnov
  unfold packedValue
  rw [hrt]
  rcases unpacked_div_finite_value_error s1 s2 m1 m2 e1 e2 hm1 hm2 with ⟨y, hy, herr⟩
  rw [hy]
  congr 1
  symm
  obtain ⟨R, hR, hrel⟩ : ∃ R : Nat, R < m2 ∧
      (m1 : ℝ) / (m2 : ℝ) * (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ) =
        (((UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 : ℝ) + (R : ℝ) / (m2 : ℝ)) *
          (2 : ℝ) ^ (((UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1 : ℤ) : ℝ) :=
    ⟨_, Nat.mod_lt _ hm2, divCore_value_relation m1 e1 m2 e2 hm2⟩
  set m := (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 with hmdef
  set T := (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1 with hTdef
  set acc := (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.2 with haccdef
  have hmpos : 0 < m := lt_of_lt_of_le (by norm_num) hm52
  have hL : 52 ≤ m.log2 := (Nat.le_log2 (Nat.pos_iff_ne_zero.mp hmpos)).mpr hm52
  have hTle : T ≤ Format.binary64.targetExponent (totalExponent m T) :=
    divCore_target_le_targetExponent m1 e1 m2 e2 hm1 hm2
  have hdiv : UnpackedFloat.div Format.binary64
        (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2) =
      UnpackedFloat.roundWithAccuracy Format.binary64 (s1 / s2) m T acc := rfl
  have hval := roundWithAccuracy_binary64_acc_eq_shifted (s1 / s2) m hmpos T acc hTle
  rw [← hdiv, hy] at hval
  have hyv := Option.some.inj hval
  have hexp : exp64 m T = (m.log2 : ℤ) + T - 52 := by
    unfold exp64 shift64
    rw [targetExp64]
    simp only [Int.ofNat_eq_natCast]
    omega
  set E : ℤ := (m.log2 : ℤ) + T - 52 with hEdef
  have two : (0 : ℝ) < 2 := by norm_num
  have hpw : ∀ a b : ℝ, (2 : ℝ) ^ a * (2 : ℝ) ^ b = (2 : ℝ) ^ (a + b) :=
    fun a b => (Real.rpow_add two a b).symm
  have hT0 : (0 : ℝ) < (2 : ℝ) ^ ((T : ℤ) : ℝ) := Real.rpow_pos_of_pos two _
  have hlo2 : (2 : ℝ) ^ (52 : ℕ) * (2 : ℝ) ^ ((E : ℤ) : ℝ) =
      (2 : ℝ) ^ m.log2 * (2 : ℝ) ^ ((T : ℤ) : ℝ) := by
    rw [← Real.rpow_natCast, ← Real.rpow_natCast (2 : ℝ) m.log2, hpw, hpw, hEdef]
    congr 1; push_cast; ring
  have hhi2 : (2 : ℝ) ^ (53 : ℕ) * (2 : ℝ) ^ ((E : ℤ) : ℝ) =
      (2 : ℝ) ^ (m.log2 + 1) * (2 : ℝ) ^ ((T : ℤ) : ℝ) := by
    rw [← Real.rpow_natCast, ← Real.rpow_natCast (2 : ℝ) (m.log2 + 1), hpw, hpw, hEdef]
    congr 1; push_cast; ring
  have hloN : (2 : ℝ) ^ m.log2 ≤ (m : ℝ) := by exact_mod_cast Nat.log2_self_le (by omega)
  have hhiN : (m : ℝ) + 1 ≤ (2 : ℝ) ^ (m.log2 + 1) := by
    have : m + 1 ≤ 2 ^ (m.log2 + 1) := Nat.lt_log2_self
    exact_mod_cast this
  have hm2R : (0 : ℝ) < (m2 : ℝ) := by exact_mod_cast hm2
  have hδ0 : 0 ≤ (R : ℝ) / (m2 : ℝ) := by positivity
  have hδ1 : (R : ℝ) / (m2 : ℝ) < 1 := by
    rw [div_lt_one hm2R]; exact_mod_cast hR
  have habs : |q| = ((m : ℝ) + (R : ℝ) / (m2 : ℝ)) * (2 : ℝ) ^ ((T : ℤ) : ℝ) := by
    rw [hq, mul_assoc, hrel, abs_mul, abs_signValue, one_mul, abs_of_nonneg]
    positivity
  apply roundBinary64_eq_of_binade q y E
    ((if s1 / s2 = .negative then -1 else 1) * (roundedAcc64 m T acc : ℤ))
  · rw [hyv, hexp]
    cases (s1 / s2) <;> simp [signValue]
  · rw [habs, hlo2]
    apply mul_le_mul_of_nonneg_right _ (le_of_lt hT0)
    linarith
  · rw [habs, hhi2]
    apply mul_lt_mul_of_pos_right _ hT0
    linarith
  · rw [← hexp]; exact herr
  · exact hnotie

/-- The exact quotient in terms of the `divCore` result: some remainder
    `R < m2` gives `|q| = (m + R/m2) * 2^T`. -/
private theorem divCore_abs_quotient (s : Sign) (m1 m2 : Nat) (e1 e2 : Int) (hm2 : 0 < m2) :
    ∃ R : Nat, R < m2 ∧
      |signValue s * ((m1 : ℝ) / (m2 : ℝ)) * (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ)| =
        (((UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 : ℝ) + (R : ℝ) / (m2 : ℝ)) *
          (2 : ℝ) ^ (((UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1 : ℤ) : ℝ) := by
  obtain ⟨R, hR, hrel⟩ : ∃ R : Nat, R < m2 ∧
      (m1 : ℝ) / (m2 : ℝ) * (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ) =
        (((UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 : ℝ) + (R : ℝ) / (m2 : ℝ)) *
          (2 : ℝ) ^ (((UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1 : ℤ) : ℝ) :=
    ⟨_, Nat.mod_lt _ hm2, divCore_value_relation m1 e1 m2 e2 hm2⟩
  refine ⟨R, hR, ?_⟩
  rw [mul_assoc, hrel, abs_mul, abs_signValue, one_mul, abs_of_nonneg]
  have : (0 : ℝ) < (m2 : ℝ) := by exact_mod_cast hm2
  positivity

/-- Linking lemma: for a nonzero `divCore` quotient mantissa `m` at target
    exponent `T`, the exact quotient lies in binade `log2 m + T`. -/
theorem divCore_binExp_quotient (s : Sign) (m1 m2 : Nat) (e1 e2 : Int) (hm2 : 0 < m2)
    (hm : 0 < (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1) :
    binExp (signValue s * ((m1 : ℝ) / (m2 : ℝ)) * (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ)) =
      ((UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1.log2 : ℤ) +
        (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1 := by
  obtain ⟨R, hR, habs⟩ := divCore_abs_quotient s m1 m2 e1 e2 hm2
  set m := (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1
  set T := (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1
  have two : (0 : ℝ) < 2 := by norm_num
  have hT0 : (0 : ℝ) < (2 : ℝ) ^ ((T : ℤ) : ℝ) := Real.rpow_pos_of_pos two _
  have hm2R : (0 : ℝ) < (m2 : ℝ) := by exact_mod_cast hm2
  have hδ0 : 0 ≤ (R : ℝ) / (m2 : ℝ) := by positivity
  have hδ1 : (R : ℝ) / (m2 : ℝ) < 1 := by rw [div_lt_one hm2R]; exact_mod_cast hR
  have hloN : (2 : ℝ) ^ m.log2 ≤ (m : ℝ) := by exact_mod_cast Nat.log2_self_le (by omega)
  have hhiN : (m : ℝ) + 1 ≤ (2 : ℝ) ^ (m.log2 + 1) := by
    have : m + 1 ≤ 2 ^ (m.log2 + 1) := Nat.lt_log2_self
    exact_mod_cast this
  have hsplit : ∀ n : ℕ, (2 : ℝ) ^ ((((n : ℤ) + T : ℤ)) : ℝ) =
      (2 : ℝ) ^ n * (2 : ℝ) ^ ((T : ℤ) : ℝ) := by
    intro n; push_cast
    rw [Real.rpow_add two, Real.rpow_natCast]
  have hqne : signValue s * ((m1 : ℝ) / (m2 : ℝ)) * (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ) ≠ 0 := by
    intro h0
    have h1 : |signValue s * ((m1 : ℝ) / (m2 : ℝ)) * (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ)| = 0 := by
      rw [h0, abs_zero]
    rw [habs] at h1
    have : (0 : ℝ) < (m : ℝ) := by exact_mod_cast hm
    have : (0 : ℝ) < ((m : ℝ) + (R : ℝ) / (m2 : ℝ)) * (2 : ℝ) ^ ((T : ℤ) : ℝ) := by positivity
    linarith
  apply binExp_eq_of_bounds _ _ hqne
  · rw [habs, hsplit]
    exact mul_le_mul_of_nonneg_right (by linarith) (le_of_lt hT0)
  · rw [habs, show ((m.log2 : ℤ) + T + 1 : ℤ) = ((m.log2 + 1 : ℕ) : ℤ) + T by push_cast; ring,
      hsplit]
    exact mul_lt_mul_of_pos_right (by linarith) hT0

/-- Linking lemma: a normal exact quotient (`-1022 ≤ binExp q`) forces a full
    53-bit `divCore` mantissa, also when the target exponent is at or below the
    subnormal clamp (`T ≤ -1074`). -/
theorem divCore_two_pow52_of_binExp (s : Sign) (m1 m2 : Nat) (e1 e2 : Int)
    (hm1 : 0 < m1) (hm2 : 0 < m2)
    (hq : -1022 ≤ binExp (signValue s * ((m1 : ℝ) / (m2 : ℝ)) *
      (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ))) :
    2 ^ 52 ≤ (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 := by
  by_cases hT : (-1074 : Int) < (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1
  · exact divCore_four_pow52_of_target_gt m1 e1 m2 e2 hm1 hm2 hT
  obtain ⟨R, hR, habs⟩ := divCore_abs_quotient s m1 m2 e1 e2 hm2
  set q := signValue s * ((m1 : ℝ) / (m2 : ℝ)) * (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ)
  set m := (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1
  set T := (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1
  have two : (0 : ℝ) < 2 := by norm_num
  have hm2R : (0 : ℝ) < (m2 : ℝ) := by exact_mod_cast hm2
  have hδ1 : (R : ℝ) / (m2 : ℝ) < 1 := by rw [div_lt_one hm2R]; exact_mod_cast hR
  have hqne : q ≠ 0 := by
    have hs : signValue s ≠ 0 := by cases s <;> norm_num [signValue]
    have : (0 : ℝ) < (m1 : ℝ) := by exact_mod_cast hm1
    have : (0 : ℝ) < (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ) := Real.rpow_pos_of_pos two _
    have : (0 : ℝ) < (m1 : ℝ) / (m2 : ℝ) := by positivity
    simp only [q]
    positivity
  have hc : (0 : ℝ) < (2 : ℝ) ^ (((-1074 : ℤ)) : ℝ) := Real.rpow_pos_of_pos two _
  have hlow : (2 : ℝ) ^ (52 : ℕ) * (2 : ℝ) ^ (((-1074 : ℤ)) : ℝ) ≤ |q| := by
    have h1 : (2 : ℝ) ^ (52 : ℕ) * (2 : ℝ) ^ (((-1074 : ℤ)) : ℝ) =
        (2 : ℝ) ^ (((-1022 : ℤ)) : ℝ) := by
      rw [← Real.rpow_natCast, ← Real.rpow_add two]; norm_num
    rw [h1]
    exact le_trans (Real.rpow_le_rpow_of_exponent_le (by norm_num) (by exact_mod_cast hq))
      (binExp_lower q hqne)
  have hTle : (2 : ℝ) ^ ((T : ℤ) : ℝ) ≤ (2 : ℝ) ^ (((-1074 : ℤ)) : ℝ) :=
    Real.rpow_le_rpow_of_exponent_le (by norm_num) (by exact_mod_cast (by omega : T ≤ -1074))
  have hup : |q| < ((m : ℝ) + 1) * (2 : ℝ) ^ (((-1074 : ℤ)) : ℝ) := by
    rw [habs]
    have hT0 : (0 : ℝ) < (2 : ℝ) ^ ((T : ℤ) : ℝ) := Real.rpow_pos_of_pos two _
    calc ((m : ℝ) + (R : ℝ) / (m2 : ℝ)) * (2 : ℝ) ^ ((T : ℤ) : ℝ)
        < ((m : ℝ) + 1) * (2 : ℝ) ^ ((T : ℤ) : ℝ) :=
          mul_lt_mul_of_pos_right (by linarith) hT0
      _ ≤ ((m : ℝ) + 1) * (2 : ℝ) ^ (((-1074 : ℤ)) : ℝ) :=
          mul_le_mul_of_nonneg_left hTle (by positivity)
  have hlt : (2 : ℝ) ^ (52 : ℕ) < (m : ℝ) + 1 :=
    lt_of_mul_lt_mul_right (lt_of_le_of_lt hlow hup) (le_of_lt hc)
  have hltN : 2 ^ 52 < m + 1 := by exact_mod_cast hlt
  omega

/-- Division agreement with the normal-range hypothesis on the exact quotient
    (`-1022 ≤ binExp q`), matching the add/sub theorems. -/
theorem unpacked_div_pack_eq_roundBinary64'
    (s1 s2 : Sign) (m1 m2 : Nat) (e1 e2 : Int) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (hnov : (Float.Model.pack (UnpackedFloat.div Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))).unpack ≠ .infinity (s1 / s2))
    (hnormal : -1022 ≤ binExp (signValue (s1 / s2) * ((m1 : ℝ) / (m2 : ℝ)) *
        (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ)))
    (hnotie : ∀ J : ℤ, signValue (s1 / s2) * ((m1 : ℝ) / (m2 : ℝ)) *
        (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ) ≠
      ((J : ℝ) + 1 / 2) * (2 : ℝ) ^ (((binExp (signValue (s1 / s2) * ((m1 : ℝ) / (m2 : ℝ)) *
        (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ)) - 52 : ℤ)) : ℝ)) :
    packedValue (Float.Model.pack (UnpackedFloat.div Format.binary64
        (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))) =
      some (roundBinary64 (signValue (s1 / s2) * ((m1 : ℝ) / (m2 : ℝ)) *
        (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ))) := by
  have hm52 := divCore_two_pow52_of_binExp (s1 / s2) m1 m2 e1 e2 hm1 hm2 hnormal
  have hmpos : 0 < (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 :=
    lt_of_lt_of_le (by norm_num) hm52
  have hb := divCore_binExp_quotient (s1 / s2) m1 m2 e1 e2 hm2 hmpos
  have hL : 52 ≤ (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1.log2 :=
    (Nat.le_log2 (Nat.pos_iff_ne_zero.mp hmpos)).mpr hm52
  have hrt : (Float.Model.pack (UnpackedFloat.div Format.binary64
      (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2))).unpack =
      UnpackedFloat.div Format.binary64 (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2) := by
    rcases unpacked_div_pack_roundtrip_or_overflow s1 s2 m1 m2 e1 e2 hm1 hm2
      (Or.inl hm52) with h | h
    · exact h
    · exact absurd h hnov
  unfold packedValue
  rw [hrt]
  rcases unpacked_div_finite_value_error s1 s2 m1 m2 e1 e2 hm1 hm2 with ⟨y, hy, herr⟩
  rw [hy]
  congr 1
  symm
  obtain ⟨R, hR, habs⟩ := divCore_abs_quotient (s1 / s2) m1 m2 e1 e2 hm2
  set q : ℝ := signValue (s1 / s2) * ((m1 : ℝ) / (m2 : ℝ)) *
    (2 : ℝ) ^ (((e1 - e2 : Int) : ℤ) : ℝ) with hq
  set m := (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).1 with hmdef
  set T := (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.1 with hTdef
  set acc := (UnpackedFloat.divCore Format.binary64 m1 e1 m2 e2).2.2 with haccdef
  have hTle : T ≤ Format.binary64.targetExponent (totalExponent m T) :=
    divCore_target_le_targetExponent m1 e1 m2 e2 hm1 hm2
  have hdiv : UnpackedFloat.div Format.binary64
        (.finite s1 m1 e1 hm1) (.finite s2 m2 e2 hm2) =
      UnpackedFloat.roundWithAccuracy Format.binary64 (s1 / s2) m T acc := rfl
  have hval := roundWithAccuracy_binary64_acc_eq_shifted (s1 / s2) m hmpos T acc hTle
  rw [← hdiv, hy] at hval
  have hyv := Option.some.inj hval
  rw [hb] at hnormal
  have hexp : exp64 m T = (m.log2 : ℤ) + T - 52 := by
    unfold exp64 shift64
    rw [targetExp64]
    simp only [Int.ofNat_eq_natCast]
    omega
  set E : ℤ := (m.log2 : ℤ) + T - 52 with hEdef
  have two : (0 : ℝ) < 2 := by norm_num
  have hpw : ∀ a b : ℝ, (2 : ℝ) ^ a * (2 : ℝ) ^ b = (2 : ℝ) ^ (a + b) :=
    fun a b => (Real.rpow_add two a b).symm
  have hT0 : (0 : ℝ) < (2 : ℝ) ^ ((T : ℤ) : ℝ) := Real.rpow_pos_of_pos two _
  have hlo2 : (2 : ℝ) ^ (52 : ℕ) * (2 : ℝ) ^ ((E : ℤ) : ℝ) =
      (2 : ℝ) ^ m.log2 * (2 : ℝ) ^ ((T : ℤ) : ℝ) := by
    rw [← Real.rpow_natCast, ← Real.rpow_natCast (2 : ℝ) m.log2, hpw, hpw, hEdef]
    congr 1; push_cast; ring
  have hhi2 : (2 : ℝ) ^ (53 : ℕ) * (2 : ℝ) ^ ((E : ℤ) : ℝ) =
      (2 : ℝ) ^ (m.log2 + 1) * (2 : ℝ) ^ ((T : ℤ) : ℝ) := by
    rw [← Real.rpow_natCast, ← Real.rpow_natCast (2 : ℝ) (m.log2 + 1), hpw, hpw, hEdef]
    congr 1; push_cast; ring
  have hloN : (2 : ℝ) ^ m.log2 ≤ (m : ℝ) := by exact_mod_cast Nat.log2_self_le (by omega)
  have hhiN : (m : ℝ) + 1 ≤ (2 : ℝ) ^ (m.log2 + 1) := by
    have : m + 1 ≤ 2 ^ (m.log2 + 1) := Nat.lt_log2_self
    exact_mod_cast this
  have hm2R : (0 : ℝ) < (m2 : ℝ) := by exact_mod_cast hm2
  have hδ0 : 0 ≤ (R : ℝ) / (m2 : ℝ) := by positivity
  have hδ1 : (R : ℝ) / (m2 : ℝ) < 1 := by
    rw [div_lt_one hm2R]; exact_mod_cast hR
  apply roundBinary64_eq_of_binade q y E
    ((if s1 / s2 = .negative then -1 else 1) * (roundedAcc64 m T acc : ℤ))
  · rw [hyv, hexp]
    cases (s1 / s2) <;> simp [signValue]
  · rw [habs, hlo2]
    apply mul_le_mul_of_nonneg_right _ (le_of_lt hT0)
    linarith
  · rw [habs, hhi2]
    apply mul_lt_mul_of_pos_right _ hT0
    linarith
  · rw [← hexp]; exact herr
  · exact hnotie

end Exr.FloatModelRound
