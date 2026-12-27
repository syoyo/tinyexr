/-
  TinyEXR - discrete IEEE-754 binary32 rounding-error lemmas toward
  `AddHalfUlpBound` (the last remaining reachSearch hypothesis).

  All values are scaled by 2^149 so every nonnegative finite binary32 value
  in [0, 2000] is a natural number; the rounding error of `UnpackedFloat.add`
  is bounded in this integer domain.

  Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Init.Data.Order.Lemmas
import Init.Data.Int.Order
import Init.Data.Int.Lemmas
import Init.Data.Nat.Lemmas
import Init.Data.Float.Model.Format.Valid
import Init.Data.Float.Model.Unpacked.Pack.Lemmas
import Init.Data.Float.Model.Unpacked.Operations
import Init.Omega
import Init.Grind.Order
import Init.Omega.Int
import Tocio.Float32ModelOrder
import Tocio.Float32OrderKey

namespace Tocio.Float32RoundBound

open Float.Model

set_option maxHeartbeats 800000
set_option linter.unusedSimpArgs false
set_option linter.unnecessarySimpa false

theorem imax_eq_left {a b : Int} (h : b ≤ a) : max a b = a := by
  by_cases hab : a ≤ b <;> simp [max, hab] <;> omega

theorem imax_le {a b c : Int} : max a b ≤ c ↔ a ≤ c ∧ b ≤ c := by
  by_cases hab : a ≤ b <;> simp [max, hab] <;> omega

theorem ile_max_right (a b : Int) : b ≤ max a b := by
  by_cases hab : a ≤ b <;> simp [max, hab] <;> omega

theorem ile_max_left (a b : Int) : a ≤ max a b := by
  by_cases hab : a ≤ b <;> simp [max, hab] <;> omega

theorem pow_two_succ (k : Nat) : 2 ^ (k + 1) = 2 ^ k * 2 := by
  rw [show k + 1 = k.succ by omega, Nat.pow_succ]

theorem pow_log2_le_self (n : Nat) (h : 0 < n) : 2 ^ n.log2 ≤ n := by
  rw [Nat.log2_def]
  by_cases h2 : 2 ≤ n
  · simp [h2]
    have hdiv := pow_log2_le_self (n / 2) (by omega)
    have hp : 2 ^ ((n / 2).log2 + 1) = 2 * 2 ^ (n / 2).log2 := by rw [pow_two_succ, Nat.mul_comm]
    rw [hp]
    omega
  · simp [h2]
    omega

private theorem nat_le_trans {a b c : Nat} (h1 : a ≤ b) (h2 : b ≤ c) : a ≤ c := by omega

private theorem int_le_trans {a b c : Int} (h1 : a ≤ b) (h2 : b ≤ c) : a ≤ c := by omega

private theorem int_toNat_add (e : Int) (k : Nat) (h1 : 0 ≤ e + 149) :
    (e + (k : Int) + 149).toNat = (e + 149).toNat + k := by
  have h1' : ((e + 149).toNat : Int) = e + 149 := Int.toNat_of_nonneg h1
  rw [show e + (k : Int) + 149 = (e + 149) + (k : Int) by omega, ← h1']
  simp
  omega

theorem binary32_target (t : Int) :
    Format.binary32.targetExponent t = max (t - 24) (-149) := rfl

theorem binary32_total (m : Nat) (e : Int) :
    Float.Model.totalExponent m e = (m.log2 : Int) + 1 + e := rfl

set_option maxHeartbeats 800000
set_option linter.unusedSimpArgs false
set_option linter.unnecessarySimpa false

theorem log2_lt_of_lt_pow (n k : Nat) (hn : 0 < n) (h : n < 2^k) : n.log2 < k := by
  induction k generalizing n with
  | zero =>
    have h1 : n < 1 := by simpa using h
    omega
  | succ k ih =>
    rw [Nat.log2_def]
    by_cases h2 : 2 ≤ n
    · simp [h2]
      have hp : 2 ^ (k + 1) = 2 ^ k * 2 := by rw [show k + 1 = k.succ by omega, Nat.pow_succ]
      have hd : n / 2 < 2 ^ k := by omega
      have hdpos : 0 < n / 2 := by omega
      have := ih (n / 2) hdpos hd
      omega
    · simp [h2]

theorem log2_pow_add (k m : Nat) (hm : m < 2^k) : (2^k + m).log2 = k := by
  induction k generalizing m with
  | zero =>
    have : m = 0 := by omega
    subst m
    simp [Nat.log2_def]
  | succ k ih =>
    rw [Nat.log2_def]
    have hge : 2 ≤ 2^(k+1) + m := by omega
    simp [hge]
    have hp : 2^(k+1) = 2^k * 2 := by rw [show k + 1 = k.succ by omega, Nat.pow_succ]
    rw [hp, Nat.add_comm (2^k * 2) m, Nat.add_mul_div_right m (2^k) (by decide : 0 < 2)]
    have hm2 : m / 2 < 2^k := by omega
    rw [Nat.add_comm (m / 2) (2^k), ih (m / 2) hm2]

theorem mantissa_le_rounded (em : UnpackedFloat.ExtendedMantissa) :
    em.mantissa ≤ em.roundedMantissa := by
  cases em with
  | mk m rb sb =>
    cases rb <;> cases sb <;>
      simp [UnpackedFloat.ExtendedMantissa.roundedMantissa,
            UnpackedFloat.ExtendedMantissa.accuracy,
            UnpackedFloat.Accuracy.roundToNearestEven] <;>
      have hz := Nat.zero_le (m % 2) <;> omega

theorem rounded_le_add_one (em : UnpackedFloat.ExtendedMantissa) :
    em.roundedMantissa ≤ em.mantissa + 1 := by
  cases em with
  | mk m rb sb =>
    cases rb <;> cases sb <;>
      simp [UnpackedFloat.ExtendedMantissa.roundedMantissa,
            UnpackedFloat.ExtendedMantissa.accuracy,
            UnpackedFloat.Accuracy.roundToNearestEven] <;>
      omega

theorem mantissa_shift_right (em : UnpackedFloat.ExtendedMantissa) (k : Nat) :
    (em >>> k).mantissa = em.mantissa / 2^k := by
  induction k generalizing em with
  | zero => change em.mantissa = em.mantissa / 2 ^ 0; simp
  | succ k ih =>
    rw [show em >>> (k + 1) =
        UnpackedFloat.ExtendedMantissa.shiftRightOne (em >>> k) from rfl]
    rw [UnpackedFloat.ExtendedMantissa.shiftRightOne, ih]
    rw [Nat.div_div_eq_div_mul]
    rw [pow_two_succ, Nat.mul_comm]

theorem shiftToExponent_eq (m : Nat) (e target : Int) :
    let r := UnpackedFloat.shiftToExponent m e .exact target
    r.1.mantissa = m / 2 ^ ((target - e).toNat) ∧
      r.2 = e + ((target - e).toNat : Int) := by
  unfold UnpackedFloat.shiftToExponent UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy
  constructor
  · exact mantissa_shift_right ⟨m, false, false⟩ ((target - e).toNat)
  · rfl

theorem shiftRightMany_exact (m k : Nat) (h : 2 ^ k ∣ m) :
    ((⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k) =
      ⟨m / 2 ^ k, false, false⟩ := by
  induction k generalizing m with
  | zero =>
    change (⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) =
      ⟨m / 2 ^ 0, false, false⟩
    simp
  | succ k ih =>
    have hk : 2 ^ k ∣ m := by
      rcases h with ⟨q, hq⟩
      refine ⟨2 * q, ?_⟩
      rw [hq, pow_two_succ, Nat.mul_assoc]
    rcases h with ⟨q, hq⟩
    rw [show (⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> (k + 1) =
          UnpackedFloat.ExtendedMantissa.shiftRightOne
            ((⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k) from rfl]
    rw [ih m hk]
    unfold UnpackedFloat.ExtendedMantissa.shiftRightOne
    have hh : m / 2 ^ k = 2 * q := by
      rw [hq, Nat.pow_succ, Nat.mul_assoc]
      exact Nat.mul_div_right (2 * q) (Nat.two_pow_pos k)
    simp [hh, Nat.mul_comm]
    rw [hq, Nat.mul_div_right q (Nat.two_pow_pos (k + 1))]

/-- Value of `mantissa * 2^exponent` scaled by 2^149 (natural number for
 * canonical binary32 exponents `exponent ≥ -149`). -/

def scaledNat (m : Nat) (e : Int) : Nat := m * 2 ^ ((e + 149).toNat)

theorem exp_toNat_add (e : Int) (k : Nat) (he : -149 ≤ e) :
    (e + (k : Int) + 149).toNat = (e + 149).toNat + k := by
  exact int_toNat_add e k (by omega)

theorem shift_scale_bounds (M k : Nat) (e : Int) (he : -149 ≤ e) :
    let e1 := e + (k : Int)
    let q := M / 2 ^ k
    scaledNat q e1 ≤ scaledNat M e ∧
      scaledNat M e < scaledNat q e1 + 2 ^ ((e1 + 149).toNat) := by
  dsimp only
  have hpow : 2 ^ ((e + (k : Int) + 149).toNat) = 2 ^ ((e + 149).toNat) * 2 ^ k := by
    rw [exp_toNat_add e k he, Nat.pow_add]
  have hdiv : M = 2 ^ k * (M / 2 ^ k) + M % 2 ^ k :=
    (Nat.div_add_mod M (2 ^ k)).symm
  have hmod : M % 2 ^ k < 2 ^ k := Nat.mod_lt _ (Nat.two_pow_pos k)
  unfold scaledNat
  rw [hpow]
  let a := 2 ^ ((e + 149).toNat)
  let q := M / 2 ^ k
  have hterm : (2 ^ k * q) * a = q * (a * 2 ^ k) := by
    calc
      (2 ^ k * q) * a = q * (2 ^ k * a) := by rw [Nat.mul_comm (2 ^ k) q, Nat.mul_assoc]
      _ = q * (a * 2 ^ k) := by rw [Nat.mul_comm (2 ^ k) a]
  have hM : M = 2 ^ k * q + M % 2 ^ k := by
    change M = 2 ^ k * (M / 2 ^ k) + M % 2 ^ k
    exact hdiv
  have hr : (2 ^ k * q + M % 2 ^ k) % 2 ^ k = M % 2 ^ k := by rw [← hM]
  have hscaled : M * a = q * (a * 2 ^ k) + (M % 2 ^ k) * a := by
    rw [hM, Nat.add_mul, hterm, hr]
  dsimp only [a, q] at hscaled ⊢
  rw [hscaled]
  constructor
  · omega
  · have hem'.roundedMantissa : (M % 2 ^ k) * 2 ^ ((e + 149).toNat) <
        2 ^ ((e + 149).toNat) * 2 ^ k := by
      rw [Nat.mul_comm (2 ^ ((e + 149).toNat)) (2 ^ k)]
      exact Nat.mul_lt_mul_of_pos_right hmod (Nat.two_pow_pos _)
    omega

theorem exact_shift_dvd (m k : Nat)
    (hr : ((⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k).roundBit = false)
    (hs : ((⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k).stickyBit = false) :
    2 ^ k ∣ m := by
  induction k generalizing m with
  | zero => exact ⟨m, by simp⟩
  | succ k ih =>
    rw [show (⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> (k + 1) =
          UnpackedFloat.ExtendedMantissa.shiftRightOne
            ((⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k) from rfl] at hr hs
    unfold UnpackedFloat.ExtendedMantissa.shiftRightOne at hr hs
    have hrk : ((⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k).roundBit = false := by
      cases h : ((⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k).roundBit <;> simp_all
    have hsk : ((⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k).stickyBit = false := by
      cases h : ((⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k).stickyBit <;> simp_all
    have hdvd := ih m hrk hsk
    let t := ((⟨m, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k).mantissa
    have heven : t % 2 = 0 := by
      by_cases hz : t % 2 = 0
      · exact hz
      · have hmod1 : t % 2 = 1 := by
          have hlt := Nat.mod_lt t (by decide : 0 < 2)
          omega
        simp at hr
        change t % 2 = 0 at hr
        exact (hz hr).elim
    rcases hdvd with ⟨q, hq⟩
    refine ⟨q / 2, ?_⟩
    rw [show 2 ^ (k + 1) = 2 ^ k * 2 by rw [pow_two_succ]]
    have hmdiv : m / 2 ^ k = q := by
      rw [hq, Nat.mul_div_right q (Nat.two_pow_pos k)]
    change t % 2 = 0 at heven
    rw [show t = m / 2 ^ k from mantissa_shift_right ⟨m, false, false⟩ k, hmdiv] at heven
    have hqdiv : q / 2 * 2 = q := by omega
    rw [hq, show q = 2 * (q / 2) by omega, Nat.mul_assoc]
    rw [Nat.mul_div_right (q / 2) (by decide : 0 < 2)]

theorem scaledNat_shift_exact (m k : Nat) (e : Int) (he : -149 ≤ e)
    (hdvd : 2 ^ k ∣ m) :
    scaledNat (m / 2 ^ k) (e + (k : Int)) = scaledNat m e := by
  unfold scaledNat
  rw [exp_toNat_add e k he]
  have hp : 2 ^ ((e + 149).toNat + k) = 2 ^ ((e + 149).toNat) * 2 ^ k := by rw [Nat.pow_add]
  rw [hp]
  rw [← Nat.mul_assoc, Nat.mul_comm (m / 2 ^ k) (2 ^ ((e + 149).toNat)), Nat.mul_assoc]
  have hmk : (m / 2 ^ k) * 2 ^ k = m := by
    rcases hdvd with ⟨q, hq⟩
    rw [hq, Nat.mul_div_right q (Nat.two_pow_pos k), Nat.mul_comm]
  rw [hmk, Nat.mul_comm]

/-- One-ULP bound for the two-stage binary32 round-to-nearest-even applied to
 * an exact nonnegative value `M * 2^e` (with `e ≥ -149`), provided the final
 * exact shift by `k2` bits loses no value (`2^k2 ∣ roundedMantissa`). -/

theorem round_core_scaled_bound (M k k2 : Nat) (e : Int) (he : -149 ≤ e)
    (he1 : -149 ≤ e + (k : Int))
    (hdiv2 : 2 ^ k2 ∣
      (UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M UnpackedFloat.Accuracy.exact >>> k).roundedMantissa) :
    let e1 := e + (k : Int)
    let em := UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M UnpackedFloat.Accuracy.exact >>> k
    let rnd := em.roundedMantissa
    let fm := rnd / 2 ^ k2
    let fe := e1 + (k2 : Int)
    scaledNat fm fe ≤ scaledNat M e + 2 ^ ((e1 + 149).toNat) ∧
      scaledNat M e < scaledNat fm fe + 2 ^ ((e1 + 149).toNat) := by
  dsimp only
  let em' := UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M UnpackedFloat.Accuracy.exact >>> k
  let e1 := e + (k : Int)
  let rnd := em'.roundedMantissa
  have hmem : em'.mantissa = M / 2 ^ k := by
    dsimp only [em', UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy]
    exact mantissa_shift_right ⟨M, false, false⟩ k
  have hrnd_hi : rnd ≤ M / 2 ^ k + 1 := by
    have h := rounded_le_add_one em'
    rw [hmem] at h
    exact h
  have hrnd_lo : M / 2 ^ k ≤ rnd := by
    rw [← hmem]
    exact mantissa_le_rounded em'
  have hshift := shift_scale_bounds M k e he
  dsimp only at hshift
  have hfm : scaledNat (rnd / 2 ^ k2) (e1 + (k2 : Int)) = scaledNat rnd e1 :=
    scaledNat_shift_exact rnd k2 e1 he1 hdiv2
  change scaledNat (rnd / 2 ^ k2) (e1 + (k2 : Int)) ≤ scaledNat M e + 2 ^ ((e1 + 149).toNat) ∧
    scaledNat M e < scaledNat (rnd / 2 ^ k2) (e1 + (k2 : Int)) + 2 ^ ((e1 + 149).toNat)
  rw [hfm]
  unfold scaledNat at *
  dsimp only [e1, rnd] at *
  have hp : 2 ^ ((e + (k : Int) + 149).toNat) = 2 ^ ((e + 149).toNat) * 2 ^ k := by
    rw [exp_toNat_add e k he, Nat.pow_add]
  simp only [hp] at *
  constructor
  · have hhi := Nat.mul_le_mul_right (2 ^ ((e + 149).toNat) * 2 ^ k) hrnd_hi
    rw [Nat.add_mul] at hhi
    omega
  · have hle := Nat.mul_le_mul_right (2 ^ ((e + 149).toNat) * 2 ^ k) hrnd_lo
    omega

theorem binary32_second_shift_exact (rnd : Nat) (hrnd_pos : 0 < rnd) (e1 : Int) (he1 : -149 ≤ e1)
    (hrnd : rnd ≤ 2 ^ 24) :
    let target := Format.binary32.targetExponent (Float.Model.totalExponent rnd e1)
    let k2 := (target - e1).toNat
    2 ^ k2 ∣ rnd ∧ -149 ≤ e1 + (k2 : Int) := by
  dsimp only
  rw [binary32_target, binary32_total]
  by_cases h24 : rnd = 2 ^ 24
  · subst rnd
    have hlog : (2 ^ 24).log2 = 24 := by
      have := log2_pow_add 24 0 (by decide : 0 < 2 ^ 24)
      simpa using this
    have hle : (max (((23 + 1 : Nat) : Int) + 1 + e1 - 24) (-149)) = e1 + 1 := by
      have : -149 ≤ e1 + 1 := by omega
      rw [imax_eq_left (by omega)]
      omega
    simp only [hlog, hle]
    have hk1 : (e1 + 1 - e1).toNat = 1 := by
      have : e1 + 1 - e1 = (1 : Int) := by omega
      rw [this]; decide
    rw [hk1]
    exact ⟨⟨2 ^ 23, by rw [show 24 = 23 + 1 by decide, pow_two_succ, Nat.mul_comm]⟩, by omega⟩
  · have hlt : rnd < 2 ^ 24 := by omega
    have hlog : rnd.log2 < 24 := log2_lt_of_lt_pow rnd 24 hrnd_pos hlt
    have hle : max ((rnd.log2 : Int) + 1 + e1 - 24) (-149) ≤ e1 := by
      rw [imax_le]
      constructor
      · omega
      · omega
    have hk : (max ((rnd.log2 : Int) + 1 + e1 - 24) (-149) - e1).toNat = 0 :=
      Int.toNat_of_nonpos (by omega)
    rw [hk]
    exact ⟨⟨rnd, by simp⟩, by omega⟩

theorem lt_pow_of_log2_lt (n k : Nat) (hlog : n.log2 < k) : n < 2 ^ k := by
  induction k generalizing n with
  | zero => omega
  | succ k ih =>
    rw [Nat.log2_def] at hlog
    by_cases h2 : 2 ≤ n
    · simp [h2] at hlog
      have hdiv : (n / 2).log2 < k := by omega
      have hlt := ih (n / 2) hdiv
      have hp : 2 ^ (k + 1) = 2 ^ k * 2 := pow_two_succ k
      rw [hp]
      omega
    · simp [h2] at hlog
      have hp2 : 2 ≤ 2 ^ (k + 1) := by rw [pow_two_succ]; have := Nat.two_pow_pos k; omega
      omega

theorem ofMantissaAndAccuracy_mantissa (M : Nat) (acc : UnpackedFloat.Accuracy) :
    (UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M acc).mantissa = M := by
  cases acc with
  | exact => rfl
  | inexact o => cases o <;> rfl

theorem first_stage_bounds (M : Nat) (_hM : 0 < M) (e : Int) (he : -149 ≤ e)
    (acc : UnpackedFloat.Accuracy := UnpackedFloat.Accuracy.exact) :
    let target := Format.binary32.targetExponent (Float.Model.totalExponent M e)
    let k := (target - e).toNat
    let em := ((UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M acc) >>> k)
    (-149 : Int) ≤ e + (k : Int) ∧ em.roundedMantissa ≤ 2 ^ 24 ∧
      0 < em.roundedMantissa := by
  dsimp only
  rw [binary32_target, binary32_total]
  let L : Int := (M.log2 : Int) + 1 + e - 24
  let target := max L (-149)
  let k := (target - e).toNat
  have ht : -149 ≤ target := ile_max_right _ _
  have hek : e + (k : Int) = max e target := by
    dsimp only [k]
    by_cases h : e ≤ target
    · rw [Int.toNat_of_nonneg (by omega : 0 ≤ target - e)]; omega
    · rw [Int.toNat_of_nonpos (by omega : target - e ≤ 0)]; omega
  have hek_ge : -149 ≤ e + (k : Int) := by rw [hek]; omega
  refine ⟨hek_ge, ?_⟩
  have hm : (UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M acc >>> k).mantissa =
      M / 2 ^ k := by
    rw [mantissa_shift_right, ofMantissaAndAccuracy_mantissa]
  have hround := rounded_le_add_one (UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M acc >>> k)
  rw [hm] at hround
  have hlo : M / 2 ^ k ≤
      (UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M acc >>> k).roundedMantissa := by
    rw [← hm]
    exact mantissa_le_rounded _
  by_cases hle : target ≤ e
  · have hk0 : k = 0 := Int.toNat_of_nonpos (by omega : target - e ≤ 0)
    have hL : L ≤ e := int_le_trans (ile_max_left _ _) hle
    have hlog : M.log2 < 24 := by dsimp only [L] at hL; omega
    have hpow := lt_pow_of_log2_lt M 24 hlog
    dsimp only [k] at hk0 hround hlo ⊢
    rw [hk0] at hround hlo ⊢
    simp at hround ⊢
    constructor <;> omega
  · have hlt : e < target := by omega
    have hLbig : L = target := by
      dsimp only [target]
      exact (imax_eq_left (by omega : -149 ≤ L)).symm
    have hk_eq : (k : Int) = (M.log2 : Int) - 23 := by
      dsimp only [k]
      rw [← hLbig]
      dsimp only [L]
      rw [Int.toNat_of_nonneg (by omega : 0 ≤ (M.log2 : Int) + 1 + e - 24 - e)]
      omega
    have hlog_lt : M.log2 < 24 + k := by omega
    have hpow := lt_pow_of_log2_lt M (24 + k) hlog_lt
    have hpow2 : 2 ^ (24 + k) = 2 ^ 24 * 2 ^ k := by rw [Nat.pow_add]
    rw [hpow2] at hpow
    have hdiv : M / 2 ^ k < 2 ^ 24 := by
      exact (Nat.div_lt_iff_lt_mul (Nat.two_pow_pos k)).2 (by simpa [Nat.mul_comm] using hpow)
    constructor
    · exact nat_le_trans hround (Nat.succ_le_of_lt hdiv)
    have hpowlog := pow_log2_le_self M _hM
    have hk_le_log : k ≤ M.log2 := by omega
    have h2k : 2 ^ k ≤ M := nat_le_trans (Nat.pow_le_pow_right (by decide : 2 > 0) hk_le_log) hpowlog
    have hqpos : 0 < M / 2 ^ k := by
      exact Nat.div_pos h2k (Nat.two_pow_pos k)
    exact nat_le_trans hqpos hlo

/-- Scaled value of a nonnegative finite/zero unpacked float. -/

def scaledUnpacked : UnpackedFloat → Nat
  | .zero _ => 0
  | .finite .positive m e _ => m * 2 ^ ((e + 149).toNat)
  | _ => 0

private theorem scaledUnpacked_dite_match {c : Prop} [Decidable c]
    (t : c → UnpackedFloat) (e : ¬ c → UnpackedFloat) :
    (match dite c t e with
     | .zero _ => 0
     | .finite .positive m ex _ => m * 2 ^ ((ex + 149).toNat)
     | _ => 0) =
    dite c (fun h => match t h with
      | .zero _ => 0
      | .finite .positive m ex _ => m * 2 ^ ((ex + 149).toNat)
      | _ => 0)
      (fun h => match e h with
      | .zero _ => 0
      | .finite .positive m ex _ => m * 2 ^ ((ex + 149).toNat)
      | _ => 0) := by
  by_cases h : c <;> simp [h]

theorem roundWithAccuracy_scaled (M : Nat) (hM : 0 < M) (e : Int) (he : -149 ≤ e) :
    let k := (Format.binary32.targetExponent (Float.Model.totalExponent M e) - e).toNat
    let e1 := e + (k : Int)
    let r := UnpackedFloat.roundWithAccuracy Format.binary32 .positive M e .exact
    scaledUnpacked r ≤ scaledNat M e + 2 ^ ((e1 + 149).toNat) ∧
      scaledNat M e < scaledUnpacked r + 2 ^ ((e1 + 149).toNat) := by
  dsimp only
  let target := Format.binary32.targetExponent (Float.Model.totalExponent M e)
  let k := (target - e).toNat
  let em := (UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M UnpackedFloat.Accuracy.exact >>> k)
  let rnd := em.roundedMantissa
  let e1 := e + (k : Int)
  let target2 := Format.binary32.targetExponent (Float.Model.totalExponent rnd e1)
  let k2 := (target2 - e1).toNat
  have hfb := first_stage_bounds M hM e he
  dsimp only at hfb
  have hsec := binary32_second_shift_exact rnd (by
    dsimp only [rnd, em]
    have hm := mantissa_shift_right ⟨M, false, false⟩ k
    dsimp only [k, target, em, rnd]
    exact hfb.2.2) e1 hfb.1 hfb.2.1
  have hcore := round_core_scaled_bound M k k2 e he hfb.1 hsec.1
  simp only [UnpackedFloat.roundWithAccuracy, UnpackedFloat.shiftToTargetExponent,
    Float.Model.UnpackedFloat.shiftToExponent,
    Float.Model.UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy,
    target, k, em, e1, target2, scaledNat] at hcore ⊢
  change scaledUnpacked
      (if h : ((⟨rnd, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k2).mantissa = 0
       then .zero .positive
       else .finite .positive ((⟨rnd, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k2).mantissa
            (e1 + (k2 : Int)) (Nat.pos_of_ne_zero h)) ≤
      scaledNat M e + 2 ^ ((e1 + 149).toNat) ∧
    scaledNat M e < scaledUnpacked
      (if h : ((⟨rnd, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k2).mantissa = 0
       then .zero .positive
       else .finite .positive ((⟨rnd, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>> k2).mantissa
            (e1 + (k2 : Int)) (Nat.pos_of_ne_zero h)) + 2 ^ ((e1 + 149).toNat)
  rw [mantissa_shift_right ⟨rnd, false, false⟩ k2]
  by_cases hz : rnd / 2 ^ k2 = 0
  · simp [target, e1, k, rnd, em, Float.Model.UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy, Int.toNat_eq_max] at hz
    simp [hz, scaledUnpacked, scaledNat, target, e1, k, rnd, em,
      Float.Model.UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy, Int.toNat_eq_max] at hcore ⊢
    have hdiv : (((⟨M, false, false⟩ : UnpackedFloat.ExtendedMantissa) >>>
        (Format.binary32.targetExponent (Float.Model.totalExponent M e) - e).toNat).roundedMantissa) /
        2 ^ k2 = 0 := Nat.div_eq_of_lt (by omega)
    rw [hdiv] at hcore
    simp at hcore
    omega
  · simp [hz]
    have hz' := hz
    simp [target, e1, k, rnd, em,
      Float.Model.UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy, Int.toNat_eq_max] at hz'
    simp [hz', scaledUnpacked, scaledNat, target, e1, k, rnd, em,
      Float.Model.UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy, Int.toNat_eq_max] at hcore ⊢
    omega


/-- `decreaseExponent` preserves the 2^149-scaled value when both exponents are ≥ -149. -/

theorem decreaseExponent_scaled (m : Nat) (e target : Int)
    (he : -149 ≤ e) (htarget : -149 ≤ target) :
    let d := Float.Model.UnpackedFloat.decreaseExponent m e target
    scaledNat d.1 d.2 = scaledNat m e := by
  dsimp only
  dsimp [Float.Model.UnpackedFloat.decreaseExponent]
  by_cases h : e ≤ target
  · have hk : (e - target).toNat = 0 :=
      Int.toNat_of_nonpos (by omega : e - target ≤ 0)
    rw [hk]
    simp
  · have hkpos : 0 ≤ e - target := by omega
    have hk_int : ((e - target).toNat : Int) = e - target := Int.toNat_of_nonneg hkpos
    have hle : target ≤ e := by omega
    have hexp : e - ((e - target).toNat : Int) = target := by omega
    unfold scaledNat
    rw [hexp]
    have hp : 2 ^ ((e + 149).toNat) = 2 ^ ((target + 149).toNat) * 2 ^ (e - target).toNat := by
      rw [← Nat.pow_add]
      congr 1
      omega
    rw [hp, Nat.shiftLeft_eq]
    let k := (e - target).toNat
    let a := 2 ^ (target + 149).toNat
    change (m * 2 ^ k) * a = m * (a * 2 ^ k)
    rw [Nat.mul_assoc, Nat.mul_comm (2 ^ k) a, ← Nat.mul_assoc]

theorem round_scaled_bound (M : Nat) (hM : 0 < M) (e : Int) (he : -149 ≤ e) :
    let target := Format.binary32.targetExponent (Float.Model.totalExponent M e)
    let shift := (e - target).toNat
    let e' := e - (shift : Int)
    let target2 := Format.binary32.targetExponent (Float.Model.totalExponent (M <<< shift) e')
    let e1 := e' + ((target2 - e').toNat : Int)
    let r := Float.Model.UnpackedFloat.round Format.binary32 .positive M e
    scaledUnpacked r ≤ scaledNat M e + 2 ^ ((e1 + 149).toNat) ∧
      scaledNat M e < scaledUnpacked r + 2 ^ ((e1 + 149).toNat) := by
  dsimp only
  let target := Format.binary32.targetExponent (Float.Model.totalExponent M e)
  let shift := (e - target).toNat
  let e' := e - (shift : Int)
  have htarget : -149 ≤ target := by
    dsimp only [target]
    rw [binary32_target]
    exact ile_max_right _ _
  have he' : -149 ≤ e' := by
    have hmin : e' = min e target := by
      dsimp only [e', shift]
      by_cases h : e ≤ target
      · rw [Int.toNat_of_nonpos (by omega : e - target ≤ 0)]
        simp [min, h]
      · rw [Int.toNat_of_nonneg (by omega : 0 ≤ e - target)]
        simp [min, h]
        omega
    rw [hmin]
    by_cases h : e ≤ target <;> simp [min, h] <;> omega
  have hdec := decreaseExponent_scaled M e target he htarget
  dsimp [Float.Model.UnpackedFloat.decreaseExponent] at hdec
  have hM' : 0 < M <<< shift := by
    rw [Nat.shiftLeft_eq]
    exact Nat.mul_pos hM (Nat.two_pow_pos shift)
  have hrw := roundWithAccuracy_scaled (M <<< shift) hM' e' he'
  dsimp only at hrw
  dsimp only [e', shift] at hrw
  rw [hdec] at hrw
  simpa [UnpackedFloat.round, Float.Model.UnpackedFloat.decreaseExponent,
    target, shift, e'] using hrw

private theorem min_le_trans_int {a b c : Int} (h1 : a ≤ b) (h2 : b ≤ c) : a ≤ c := by omega

/-- Exact alignment identity for binary32 addition: the scaled exact sum. -/

theorem add_scaled_exact (m1 m2 : Nat) (e1 e2 : Int) (he1 : -149 ≤ e1) (he2 : -149 ≤ e2) :
    let se := min e1 e2
    let M := (m1 <<< ((e1 - se).toNat)) + (m2 <<< ((e2 - se).toNat))
    scaledNat M se = scaledNat m1 e1 + scaledNat m2 e2 := by
  dsimp only
  let se := min e1 e2
  have hse1 : se ≤ e1 := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have hse2 : se ≤ e2 := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have hse : -149 ≤ se := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have h1 : ((e1 - se).toNat : Int) = e1 - se := Int.toNat_of_nonneg (by omega)
  have h2 : ((e2 - se).toNat : Int) = e2 - se := Int.toNat_of_nonneg (by omega)
  have hp1 : 2 ^ ((e1 + 149).toNat) = 2 ^ ((se + 149).toNat) * 2 ^ (e1 - se).toNat := by
    rw [← Nat.pow_add]
    congr 1
    omega
  have hp2 : 2 ^ ((e2 + 149).toNat) = 2 ^ ((se + 149).toNat) * 2 ^ (e2 - se).toNat := by
    rw [← Nat.pow_add]
    congr 1
    omega
  unfold scaledNat
  rw [Nat.add_mul, Nat.shiftLeft_eq, Nat.shiftLeft_eq, hp1, hp2]
  dsimp only [se] at *
  let a := 2 ^ ((min e1 e2 + 149).toNat)
  let k1 := 2 ^ (e1 - min e1 e2).toNat
  let k2 := 2 ^ (e2 - min e1 e2).toNat
  change m1 * k1 * a + m2 * k2 * a = m1 * (a * k1) + m2 * (a * k2)
  rw [Nat.mul_assoc, Nat.mul_comm k1 a, ← Nat.mul_assoc]
  congr 1
  rw [Nat.mul_assoc, Nat.mul_comm k2 a, ← Nat.mul_assoc]

theorem normalize_positive (M : Nat) (hM : 0 < M) (e : Int) :
    Float.Model.UnpackedFloat.normalize Format.binary32 (M : Int) e .positive =
      Float.Model.UnpackedFloat.round Format.binary32 .positive M e := by
  unfold Float.Model.UnpackedFloat.normalize
  have hcmp : compare (M : Int) 0 = Ordering.gt := by
    rw [Int.compare_eq_ite_lt]
    have h1 : ¬ (M : Int) < 0 := by omega
    have h2 : 0 < (M : Int) := by omega
    have hM0 : M ≠ 0 := by omega
    simp [h1, h2, hM0] <;> omega
  rw [hcmp]
  simp
  all_goals omega

theorem add_scaled_bound (m1 m2 : Nat) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (e1 e2 : Int) (he1 : -149 ≤ e1) (he2 : -149 ≤ e2) :
    let se := min e1 e2
    let M := (m1 <<< ((e1 - se).toNat)) + (m2 <<< ((e2 - se).toNat))
    let r := Float.Model.UnpackedFloat.add Format.binary32
      (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2)
    let target := Format.binary32.targetExponent (Float.Model.totalExponent M se)
    let shift := (se - target).toNat
    let e' := se - (shift : Int)
    let e1' := e' + ((Format.binary32.targetExponent
      (Float.Model.totalExponent (M <<< shift) e') - e').toNat : Int)
    scaledUnpacked r ≤ scaledNat M se + 2 ^ ((e1' + 149).toNat) ∧
      scaledNat M se < scaledUnpacked r + 2 ^ ((e1' + 149).toNat) := by
  dsimp only
  let se := min e1 e2
  let M := (m1 <<< ((e1 - se).toNat)) + (m2 <<< ((e2 - se).toNat))
  have hse : -149 ≤ se := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have hM : 0 < M := by
    change 0 < (m1 <<< ((e1 - se).toNat)) + (m2 <<< ((e2 - se).toNat))
    rw [Nat.shiftLeft_eq, Nat.shiftLeft_eq]
    have h1 : 0 < m1 * 2 ^ ((e1 - se).toNat) := Nat.mul_pos hm1 (Nat.two_pow_pos _)
    omega
  have h := round_scaled_bound M hM se hse
  dsimp only at h
  unfold Float.Model.UnpackedFloat.add
  dsimp [Float.Model.UnpackedFloat.decreaseExponent, Float.Model.UnpackedFloat.Sign.apply, se, M] at h ⊢
  have hcast : ((↑m1 : Int) <<< (e1 - min e1 e2).toNat +
      (↑m2 : Int) <<< (e2 - min e1 e2).toNat) =
      (↑(m1 <<< (e1 - min e1 e2).toNat + m2 <<< (e2 - min e1 e2).toNat) : Int) := by simp
  rw [hcast, normalize_positive (m1 <<< (e1 - min e1 e2).toNat + m2 <<< (e2 - min e1 e2).toNat) (by omega) (min e1 e2)]
  exact h

def canonNonneg : UnpackedFloat → Prop
  | .zero _ => True
  | .finite .positive m e _ => -149 ≤ e ∧ m ≤ 2 ^ 24 - 1 ∧ (e > -149 → 2 ^ 23 ≤ m)
  | _ => False

theorem scaled_lt_of_exponent_lt (mx my : Nat) (ex ey : Int)
    (hex : -149 ≤ ex) (hey : -149 ≤ ey) (hlt : ex < ey)
    (hmx : mx ≤ 2 ^ 24 - 1) (hmy : 2 ^ 23 ≤ my) :
    mx * 2 ^ ((ex + 149).toNat) < my * 2 ^ ((ey + 149).toNat) := by
  have hk : ((ey - ex).toNat : Int) = ey - ex := Int.toNat_of_nonneg (by omega)
  have hp : 2 ^ ((ey + 149).toNat) = 2 ^ ((ex + 149).toNat) * 2 ^ (ey - ex).toNat := by
    rw [← Nat.pow_add]
    congr 1
    omega
  rw [hp]
  let a := 2 ^ ((ex + 149).toNat)
  let k := (ey - ex).toNat
  have hk2 : 2 ≤ 2 ^ k := by
    have : 1 ≤ k := by omega
    have := Nat.pow_le_pow_right (by decide : 2 > 0) this
    simpa using this
  have h1 : mx * a < 2 ^ 24 * a := Nat.mul_lt_mul_of_pos_right (by omega) (Nat.two_pow_pos _)
  have h2 : 2 ^ 24 * a ≤ (2 ^ 23 * 2 ^ k) * a :=
    Nat.mul_le_mul_right a (Nat.mul_le_mul_left (2 ^ 23) hk2)
  have h3 : (2 ^ 23 * 2 ^ k) * a ≤ my * 2 ^ k * a :=
    Nat.mul_le_mul_right a (Nat.mul_le_mul_right (2 ^ k) hmy)
  change mx * a < my * (a * 2 ^ k)
  rw [Nat.mul_comm a (2 ^ k), ← Nat.mul_assoc]
  exact Nat.lt_of_lt_of_le h1 (nat_le_trans h2 h3)

/-- On canonical nonnegative binary32 unpacked values, scaled value strictly
 * preserves IEEE `<`. -/

theorem scaledUnpacked_lt_iff (x y : UnpackedFloat) (hx : canonNonneg x) (hy : canonNonneg y) :
    x.lt y = true ↔ scaledUnpacked x < scaledUnpacked y := by
  cases x with
  | notANumber => simp [canonNonneg] at hx
  | infinity s => simp [canonNonneg] at hx
  | zero sx =>
    cases y with
    | notANumber => simp [canonNonneg] at hy
    | infinity s => simp [canonNonneg] at hy
    | zero sy => simp [UnpackedFloat.lt, UnpackedFloat.compare, scaledUnpacked]
    | finite sy m e hp =>
      cases sy with
      | negative => simp [canonNonneg] at hy
      | positive =>
      dsimp [canonNonneg] at hy
      rcases hy with ⟨he, _, _⟩
      have hpow : 0 < 2 ^ ((e + 149).toNat) := Nat.two_pow_pos _
      simp [UnpackedFloat.lt, UnpackedFloat.compare, scaledUnpacked, hpow, hp]
  | finite sx mx ex hpx =>
    cases sx with
    | negative => simp [canonNonneg] at hx
    | positive =>
    cases y with
    | notANumber => simp [canonNonneg] at hy
    | infinity s => simp [canonNonneg] at hy
    | zero sy =>
      dsimp [canonNonneg] at hx
      rcases hx with ⟨he, _, _⟩
      have hpow : 0 < 2 ^ ((ex + 149).toNat) := Nat.two_pow_pos _
      simp [UnpackedFloat.lt, UnpackedFloat.compare, scaledUnpacked, hpow]
    | finite sy my ey hpy =>
      cases sy with
      | negative => simp [canonNonneg] at hy
      | positive =>
      dsimp [canonNonneg] at hx hy
      rcases hx with ⟨hex, hmx, hnx⟩
      rcases hy with ⟨hey, hmy, hny⟩
      by_cases he : ex = ey
      · subst ey
        have hcmp : compare mx my = Ordering.lt ↔ mx < my := by
          rw [Nat.compare_eq_ite_lt]
          by_cases h1 : mx < my <;> by_cases h2 : my < mx <;> simp [h1, h2] <;> omega
        unfold UnpackedFloat.lt UnpackedFloat.compare
        simp [hcmp, scaledUnpacked]
        constructor
        · intro h
          exact Nat.mul_lt_mul_of_pos_right h (Nat.two_pow_pos _)
        · intro h
          by_cases hlt : mx < my
          · exact hlt
          · have hge : my ≤ mx := by omega
            have := Nat.mul_le_mul_right (2 ^ ((ex + 149).toNat)) hge
            omega
      · have hlt_ex : ex < ey ∨ ey < ex := by omega
        rcases hlt_ex with hlt | hgt
        · have hsc := scaled_lt_of_exponent_lt mx my ex ey hex hey hlt hmx (hny (by omega))
          unfold UnpackedFloat.lt UnpackedFloat.compare
          simp [Int.compare_eq_ite_lt, hlt, show ¬ ey < ex by omega, scaledUnpacked, hsc]
        · have hsc := scaled_lt_of_exponent_lt my mx ey ex hey hex hgt hmy (hnx (by omega))
          unfold UnpackedFloat.lt UnpackedFloat.compare
          have hnot : ¬ ex < ey := by omega
          simp [Int.compare_eq_ite_lt, hnot, hgt, scaledUnpacked]
          omega

theorem m_log2_23 (m : Nat) (hm23 : 2 ^ 23 ≤ m) (hm24 : m ≤ 2 ^ 24 - 1) :
    m.log2 = 23 := by
  have hm : m = 2 ^ 23 + (m - 2 ^ 23) := by omega
  have hlt : m - 2 ^ 23 < 2 ^ 23 := by omega
  rw [hm]
  exact log2_pow_add 23 (m - 2 ^ 23) hlt

/-- Exact scaled quotient by 2 before final rounding. -/

theorem scaledNat_div_two_exact (m : Nat) (e : Int) (_hm : 0 < m)
    (hm23 : 2 ^ 23 ≤ m) (hm24 : m ≤ 2 ^ 24 - 1) (he : -148 ≤ e) :
    let target0 := max (e - 2) (-149)
    let shift := (e + 22 - target0).toNat
    scaledNat ((m <<< shift) / 2 ^ 23) target0 = scaledNat m e / 2 := by
  dsimp only
  let target0 := max (e - 2) (-149)
  have hlog := m_log2_23 m hm23 hm24
  by_cases heq : e = -148
  · subst e
    change scaledNat
        (m <<< (((-148 : Int) + 22 - max ((-148 : Int) - 2) (-149)).toNat) / 2 ^ 23)
        (max ((-148 : Int) - 2) (-149)) = scaledNat m (-148) / 2
    have ht : max ((-148 : Int) - 2) (-149) = -149 := by
      simp [max, show (-148 : Int) - 2 ≤ -149 by omega]
    rw [ht]
    have hs : ((-148 : Int) + 22 - (-149)).toNat = 23 := by decide
    rw [hs]
    unfold scaledNat
    rw [Nat.shiftLeft_eq]
    have hdiv : m * 8388608 / 8388608 = m := Nat.mul_div_left m (by decide : 0 < 8388608)
    rw [hdiv]
    have hp : 2 ^ ((-148 + 149).toNat) = 2 := by decide
    rw [hp]
    rw [Nat.mul_div_left m (by decide : 0 < 2)]
    simp
  · have hge : -147 ≤ e := by omega
    have ht : target0 = e - 2 := by
      simp [target0, max]
      by_cases h : e - 2 ≤ -149 <;> omega
    change scaledNat (m <<< (e + 22 - target0).toNat / 2 ^ 23) target0 = scaledNat m e / 2
    rw [ht]
    have hs : (e + 22 - (e - 2)).toNat = 24 := by
      have : e + 22 - (e - 2) = (24 : Int) := by omega
      rw [this]; decide
    rw [hs]
    unfold scaledNat
    rw [Nat.shiftLeft_eq]
    have hdiv : m * 2 ^ 24 / 2 ^ 23 = m * 2 := by
      rw [show 24 = 23 + 1 by decide, Nat.pow_add, Nat.mul_comm (2 ^ 23) 2, ← Nat.mul_assoc]
      exact Nat.mul_div_left (m * 2) (Nat.two_pow_pos 23)
    rw [hdiv]
    have hp : 2 ^ ((e + 149).toNat) = 2 ^ ((e - 2 + 149).toNat) * 2 ^ 2 := by
      rw [← Nat.pow_add]
      congr 1
      have h1 : 0 ≤ e - 2 + 149 := by omega
      have h2 : ((e - 2 + 149).toNat : Int) = e - 2 + 149 := Int.toNat_of_nonneg h1
      omega
    rw [hp]
    let a := 2 ^ ((e - 2 + 149).toNat)
    change m * 2 * a = m * (a * 4) / 2
    have h4 : a * 4 = (2 * a) * 2 := by
      rw [show 4 = 2 * 2 by decide, ← Nat.mul_assoc, Nat.mul_comm a 2, Nat.mul_assoc]
    rw [h4, ← Nat.mul_assoc, Nat.mul_assoc m 2 a]
    exact (Nat.mul_div_left (m * (2 * a)) (by decide : 0 < 2)).symm

theorem div_two_scaled_bound (m : Nat) (e : Int) (hm : 0 < m)
    (hm23 : 2 ^ 23 ≤ m) (hm24 : m ≤ 2 ^ 24 - 1) (he : -148 ≤ e) :
    let x : UnpackedFloat := .finite .positive m e hm
    let two : UnpackedFloat := .finite .positive (2 ^ 23) (-22) (by omega)
    let r := Float.Model.UnpackedFloat.div Format.binary32 x two
    let target0 := max (e - 2) (-149)
    let shift := (e + 22 - target0).toNat
    let Q := (m <<< shift) / 2 ^ 23
    let e1 := target0 + ((Format.binary32.targetExponent (Float.Model.totalExponent Q target0) - target0).toNat : Int)
    scaledUnpacked r ≤ scaledNat m e / 2 + 2 ^ ((e1 + 149).toNat) ∧
      scaledNat m e / 2 < scaledUnpacked r + 2 ^ ((e1 + 149).toNat) := by
  dsimp only
  let target0 := max (e - 2) (-149)
  let shift := (e + 22 - target0).toNat
  let Q := (m <<< shift) / 2 ^ 23
  have htarget0_ge : -149 ≤ target0 := ile_max_right _ _
  have htarget0_le : target0 ≤ e - 1 := by
    dsimp only [target0]
    by_cases h : e - 2 ≤ -149 <;> simp [max, h] <;> omega
  have hshift_ge : 23 ≤ shift := by
    have h1 : 0 ≤ e + 22 - target0 := by omega
    have h2 : ((e + 22 - target0).toNat : Int) = e + 22 - target0 := Int.toNat_of_nonneg h1
    dsimp only [shift]
    omega
  have hshift_decomp : shift = 23 + (shift - 23) := by omega
  have hdiv23 : 2 ^ 23 ∣ m <<< shift := by
    refine ⟨m * 2 ^ (shift - 23), ?_⟩
    rw [Nat.shiftLeft_eq, hshift_decomp, Nat.pow_add, Nat.add_sub_cancel_left]
    rw [← Nat.mul_assoc, Nat.mul_comm m (2 ^ 23), Nat.mul_assoc]
  have hrem : (m <<< shift) % 2 ^ 23 = 0 := Nat.mod_eq_zero_of_dvd hdiv23
  have hpowle : 2 ^ 23 * m ≤ m <<< shift := by
    calc
      2 ^ 23 * m ≤ 2 ^ 23 * (m * 2 ^ (shift - 23)) :=
        Nat.mul_le_mul_left (2 ^ 23)
          (Nat.le_mul_of_pos_right m (Nat.two_pow_pos (shift - 23)))
      _ = m <<< shift := by
        rw [Nat.shiftLeft_eq, hshift_decomp, Nat.pow_add, Nat.add_sub_cancel_left,
          ← Nat.mul_assoc, Nat.mul_comm (2 ^ 23) m, Nat.mul_assoc]
  have hQ : 0 < Q := by
    dsimp only [Q]
    have hlt : 8388607 < m <<< shift := by
      have hbase : 2 ^ 23 = 8388608 := by decide
      have hge : 8388608 ≤ 2 ^ 23 * m := by rw [hbase]; omega
      exact Nat.lt_of_lt_of_le (by omega) (nat_le_trans hge hpowle)
    exact Nat.div_pos hlt (Nat.two_pow_pos 23)
  have hlog := m_log2_23 m hm23 hm24
  have hdiv := scaledNat_div_two_exact m e hm hm23 hm24 he
  dsimp only at hdiv
  have hrw := roundWithAccuracy_scaled Q hQ target0 htarget0_ge
  dsimp only at hrw
  unfold Float.Model.UnpackedFloat.div Float.Model.UnpackedFloat.divCore
    Float.Model.UnpackedFloat.accuracyOfFraction
  simp only [Float.Model.UnpackedFloat.div]
  rw [binary32_target, binary32_total m e, binary32_total (2 ^ 23) (-22)]
  have hlog2 : (2 ^ 23).log2 = 23 := m_log2_23 (2 ^ 23) (by decide) (by decide)
  rw [hlog, hlog2]
  have hmin : min (e - -22)
      (max (((23 : Nat) : Int) + 1 + e - (((23 : Nat) : Int) + 1 + -22) - 24) (-149)) = target0 := by
    dsimp only [target0]
    by_cases h1 : e - -22 ≤ max (((23 : Nat) : Int) + 1 + e - (((23 : Nat) : Int) + 1 + -22) - 24) (-149) <;>
    by_cases h2 : (((23 : Nat) : Int) + 1 + e - (((23 : Nat) : Int) + 1 + -22) - 24) ≤ -149 <;>
      simp [min, max, h1, h2] <;> omega
  rw [hmin]
  rw [show e - -22 - target0 = e + 22 - target0 by omega]
  have hrem' : m <<< (e + 22 - target0).toNat % 2 ^ 23 = 0 := by
    change (m <<< shift) % 2 ^ 23 = 0
    exact hrem
  rw [hrem']
  change scaledUnpacked (UnpackedFloat.roundWithAccuracy Format.binary32
      (.positive / .positive) Q target0 .exact) ≤
      scaledNat m e / 2 + 2 ^ ((target0 +
        ((Format.binary32.targetExponent (Float.Model.totalExponent Q target0) - target0).toNat : Int) + 149).toNat) ∧
    scaledNat m e / 2 < scaledUnpacked (UnpackedFloat.roundWithAccuracy Format.binary32
      (.positive / .positive) Q target0 .exact) +
        2 ^ ((target0 +
        ((Format.binary32.targetExponent (Float.Model.totalExponent Q target0) - target0).toNat : Int) + 149).toNat)
  have hsign : (.positive / .positive : UnpackedFloat.Sign) = .positive := rfl
  rw [hsign]
  rw [show scaledNat Q target0 = scaledNat m e / 2 by
    dsimp only [Q, target0, shift]
    exact hdiv] at hrw
  simpa [target0, shift, Q] using hrw

theorem align_scaled (m : Nat) (e se : Int)
    (he : -149 ≤ e) (hse : -149 ≤ se) (hle : se ≤ e) :
    scaledNat (m <<< ((e - se).toNat)) se = scaledNat m e := by
  have hd := decreaseExponent_scaled m e se he hse
  dsimp [Float.Model.UnpackedFloat.decreaseExponent] at hd
  have hsub : e - ((e - se).toNat : Int) = se := by
    have : ((e - se).toNat : Int) = e - se := Int.toNat_of_nonneg (by omega)
    omega
  rw [hsub] at hd
  exact hd

theorem sub_scaled_bound (m1 m2 : Nat) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (e1 e2 : Int) (he1 : -149 ≤ e1) (he2 : -149 ≤ e2)
    (hlt_scaled : scaledNat m2 e2 < scaledNat m1 e1) :
    let se := min e1 e2
    let D1 := m1 <<< ((e1 - se).toNat)
    let D2 := m2 <<< ((e2 - se).toNat)
    let r := Float.Model.UnpackedFloat.sub Format.binary32
      (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2)
    let target := Format.binary32.targetExponent (Float.Model.totalExponent (D1 - D2) se)
    let shift := (se - target).toNat
    let e' := se - (shift : Int)
    let e1' := e' + ((Format.binary32.targetExponent
      (Float.Model.totalExponent ((D1 - D2) <<< shift) e') - e').toNat : Int)
    scaledUnpacked r ≤ (scaledNat m1 e1 - scaledNat m2 e2) + 2 ^ ((e1' + 149).toNat) ∧
      (scaledNat m1 e1 - scaledNat m2 e2) < scaledUnpacked r + 2 ^ ((e1' + 149).toNat) := by
  dsimp only
  let se := min e1 e2
  let D1 := m1 <<< ((e1 - se).toNat)
  let D2 := m2 <<< ((e2 - se).toNat)
  have hse : -149 ≤ se := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have hse1 : se ≤ e1 := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have hse2 : se ≤ e2 := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have ha1 : scaledNat D1 se = scaledNat m1 e1 := by
    dsimp only [D1]
    exact align_scaled m1 e1 se he1 hse hse1
  have ha2 : scaledNat D2 se = scaledNat m2 e2 := by
    dsimp only [D2]
    exact align_scaled m2 e2 se he2 hse hse2
  have ha1' : D1 * 2 ^ ((se + 149).toNat) = m1 * 2 ^ ((e1 + 149).toNat) := by
    simpa [D1, scaledNat] using ha1
  have ha2' : D2 * 2 ^ ((se + 149).toNat) = m2 * 2 ^ ((e2 + 149).toNat) := by
    simpa [D2, scaledNat] using ha2
  have hDlt : D2 < D1 := by
    have hlt' : m2 * 2 ^ ((e2 + 149).toNat) < m1 * 2 ^ ((e1 + 149).toNat) := by
      simpa [scaledNat] using hlt_scaled
    have hle : D2 * 2 ^ ((se + 149).toNat) < D1 * 2 ^ ((se + 149).toNat) := by omega
    exact Nat.lt_of_mul_lt_mul_right hle
  have hD : D2 ≤ D1 := Nat.le_of_lt hDlt
  have hdiff_pos : 0 < D1 - D2 := by omega
  have hdiff_scaled : scaledNat (D1 - D2) se = scaledNat m1 e1 - scaledNat m2 e2 := by
    have hDadd : D1 = D2 + (D1 - D2) := by
      rw [Nat.add_comm]
      exact (Nat.sub_add_cancel hD).symm
    have hs : scaledNat D1 se = scaledNat D2 se + scaledNat (D1 - D2) se := by
      unfold scaledNat
      rw [hDadd, Nat.add_mul]
      rw [show (D2 + (D1 - D2)) - D2 = D1 - D2 by omega]
    clear ha1' ha2'
    omega
  have h := round_scaled_bound (D1 - D2) hdiff_pos se hse
  dsimp only at h
  unfold Float.Model.UnpackedFloat.sub
  dsimp [Float.Model.UnpackedFloat.decreaseExponent, Float.Model.UnpackedFloat.Sign.apply,
    se, D1, D2] at h ⊢
  have hcast : ((↑m1 : Int) <<< (e1 - min e1 e2).toNat -
      (↑m2 : Int) <<< (e2 - min e1 e2).toNat) =
      (↑(m1 <<< (e1 - min e1 e2).toNat - m2 <<< (e2 - min e1 e2).toNat) : Int) := by
    change (↑D1 : Int) - (↑D2 : Int) = ↑(D1 - D2)
    exact (Int.ofNat_sub hD).symm
  rw [hcast, normalize_positive
    (m1 <<< (e1 - min e1 e2).toNat - m2 <<< (e2 - min e1 e2).toNat) (by omega) (min e1 e2)]
  rw [hdiff_scaled] at h
  exact h

private theorem em_shift_zero (em : UnpackedFloat.ExtendedMantissa) : (em >>> 0) = em := by
  rfl

theorem roundWithAccuracy_exact_of_shift_zero (M : Nat) (hM : 0 < M) (e : Int)
    (he : -149 ≤ e)
    (hk : (Format.binary32.targetExponent (Float.Model.totalExponent M e) - e).toNat = 0) :
    scaledUnpacked (UnpackedFloat.roundWithAccuracy Format.binary32 .positive M e .exact) =
      scaledNat M e := by
  let target := Format.binary32.targetExponent (Float.Model.totalExponent M e)
  have hle : target ≤ e := by
    have h1 : target - e ≤ 0 := Int.toNat_eq_zero.mp hk
    omega
  have htarget_ge : -149 ≤ target := by
    dsimp only [target]
    rw [binary32_target]
    exact ile_max_right _ _
  have hlog : M.log2 < 24 := by
    dsimp only [target] at hle
    rw [binary32_target, binary32_total] at hle
    omega
  have hM24 : M < 2 ^ 24 := lt_pow_of_log2_lt M 24 hlog
  let em := UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M .exact >>> 0
  have hem_eq : em = (⟨M, false, false⟩ : UnpackedFloat.ExtendedMantissa) := by
    dsimp only [em, UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy]
    exact em_shift_zero _
  have hem : em.roundedMantissa = M := by
    rw [hem_eq]
    rfl
  let target2 := Format.binary32.targetExponent (Float.Model.totalExponent M e)
  have hk2 : (target2 - e).toNat = 0 := by
    dsimp only [target2]
    exact hk
  have hmain := roundWithAccuracy_scaled M hM e he
  dsimp only at hmain
  -- Use the exactness of both shifts directly
  unfold UnpackedFloat.roundWithAccuracy UnpackedFloat.shiftToTargetExponent
  have hk2' : (Format.binary32.targetExponent (totalExponent M e) - e).toNat = 0 := hk2
  simp [Float.Model.UnpackedFloat.shiftToExponent,
    Float.Model.UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy,
    Float.Model.UnpackedFloat.ExtendedMantissa.roundedMantissa,
    Float.Model.UnpackedFloat.ExtendedMantissa.accuracy,
    UnpackedFloat.Accuracy.roundToNearestEven, hk, hk2', hem,
    em_shift_zero, scaledUnpacked, scaledNat, show M ≠ 0 by omega]

private theorem ulp_le_of_scaled_le (m k : Nat) (hm : 2 ^ 23 ≤ m)
    (hscaled : m * 2 ^ k ≤ 2 ^ 160) : 2 ^ k ≤ 2 ^ 138 := by
  have hp : 2 ^ 23 * 2 ^ k ≤ 2 ^ 160 := nat_le_trans (Nat.mul_le_mul_right (2 ^ k) hm) hscaled
  rw [← Nat.pow_add] at hp
  have hk : 23 + k ≤ 160 := by
    by_cases hle : 23 + k ≤ 160
    · exact hle
    · have hgt : 160 < 23 + k := by omega
      have hpow_gt : 2 ^ 160 < 2 ^ (23 + k) :=
        Nat.pow_lt_pow_right (by decide : 1 < 2) hgt
      omega
  exact Nat.pow_le_pow_right (by decide : 2 > 0) (by omega)

theorem lt_two_pow_succ_log2 (m : Nat) : m < 2 ^ (m.log2 + 1) := by
  exact Nat.strongRecOn m (fun m ih => by
    rw [Nat.log2_def]
    by_cases h2 : 2 ≤ m
    · simp [h2]
      have hdiv_lt : m / 2 < m := Nat.div_lt_self (by omega) (by decide)
      have hih := ih (m / 2) hdiv_lt
      have hmdiv : m ≤ 2 * (m / 2) + 1 := by omega
      rw [Nat.pow_succ']
      omega
    · simp [h2]
      omega)

theorem log2_shiftLeft (m k : Nat) (hm : 0 < m) : (m <<< k).log2 = m.log2 + k := by
  rw [Nat.shiftLeft_eq]
  have hp := pow_log2_le_self m hm
  have hdecomp : m = 2 ^ m.log2 + (m - 2 ^ m.log2) := by omega
  rw [hdecomp, Nat.add_mul, ← Nat.pow_add]
  have hlt_sub : m - 2 ^ m.log2 < 2 ^ m.log2 := by
    have := lt_two_pow_succ_log2 m
    rw [Nat.pow_succ'] at this
    omega
  have hlog_m : (2 ^ m.log2 + (m - 2 ^ m.log2)).log2 = m.log2 :=
    log2_pow_add m.log2 (m - 2 ^ m.log2) hlt_sub
  rw [hlog_m]
  have hr : (m - 2 ^ m.log2) * 2 ^ k < 2 ^ (m.log2 + k) := by
    have hlt : m - 2 ^ m.log2 < 2 ^ m.log2 := hlt_sub
    have hpow : 2 ^ m.log2 > 0 := Nat.two_pow_pos _
    calc
      (m - 2 ^ m.log2) * 2 ^ k < 2 ^ m.log2 * 2 ^ k := Nat.mul_lt_mul_of_pos_right hlt (Nat.two_pow_pos _)
      _ = 2 ^ (m.log2 + k) := by rw [Nat.pow_add]
  exact log2_pow_add (m.log2 + k) ((m - 2 ^ m.log2) * 2 ^ k) hr

theorem sub_toNat_eq_min (e target : Int) :
    e - (e - target).toNat = min e target := by
  by_cases h : e ≤ target
  · rw [Int.toNat_of_nonpos (by omega : e - target ≤ 0)]
    simp [min, h]
  · rw [Int.toNat_of_nonneg (by omega : 0 ≤ e - target)]
    simp [min, h]
    omega

theorem add_sub_toNat_eq_max (e target : Int) :
    e + (target - e).toNat = max e target := by
  by_cases h : e ≤ target
  · rw [Int.toNat_of_nonneg (by omega : 0 ≤ target - e)]
    simp [max, h] <;> omega
  · rw [Int.toNat_of_nonpos (by omega : target - e ≤ 0)]
    simp [max, h] <;> omega

theorem round_uniform_bound (M : Nat) (hM : 0 < M) (e : Int) (he : -149 ≤ e)
    (hval : scaledNat M e ≤ 2 ^ 160) :
    let r := Float.Model.UnpackedFloat.round Format.binary32 .positive M e
    scaledUnpacked r ≤ scaledNat M e + 2 ^ 137 ∧
      scaledNat M e < scaledUnpacked r + 2 ^ 137 := by
  dsimp only
  let target := Format.binary32.targetExponent (Float.Model.totalExponent M e)
  let k := (e - target).toNat
  let e' := e - (k : Int)
  let M' := M <<< k
  have htarget_ge : -149 ≤ target := by
    dsimp only [target]
    rw [binary32_target]
    exact ile_max_right _ _
  have he' : -149 ≤ e' := by
    have hmin : e' = min e target := by dsimp only [e', k]; exact sub_toNat_eq_min e target
    rw [hmin]
    by_cases h : e ≤ target <;> simp [min, h] <;> omega
  have hlog_bound : M.log2 + e ≤ 11 := by
    have hpow : 2 ^ (M.log2 + (e + 149).toNat) ≤ scaledNat M e := by
      unfold scaledNat
      rw [Nat.pow_add]
      exact Nat.mul_le_mul_right (2 ^ ((e + 149).toNat)) (pow_log2_le_self M hM)
    have hp : M.log2 + (e + 149).toNat ≤ 160 := by
      by_cases hle : M.log2 + (e + 149).toNat ≤ 160
      · exact hle
      · have hgt : 160 < M.log2 + (e + 149).toNat := by omega
        have hpow_gt : 2 ^ 160 < 2 ^ (M.log2 + (e + 149).toNat) :=
          Nat.pow_lt_pow_right (by decide : 1 < 2) hgt
        omega
    have h1 : 0 ≤ e + 149 := by omega
    have h2 : ((e + 149).toNat : Int) = e + 149 := Int.toNat_of_nonneg h1
    omega
  have ht_le : target ≤ -12 := by
    dsimp only [target]
    rw [binary32_target, binary32_total]
    have hA : (M.log2 : Int) + 1 + e - 24 ≤ -12 := by omega
    exact imax_le.mpr ⟨hA, by omega⟩
  have he'_le : e' ≤ -12 := by
    have hmin : e' = min e target := by dsimp only [e', k]; exact sub_toNat_eq_min e target
    rw [hmin]
    by_cases h : e ≤ target <;> simp [min, h] <;> omega
  have hdec := decreaseExponent_scaled M e target he htarget_ge
  dsimp [Float.Model.UnpackedFloat.decreaseExponent] at hdec
  change scaledNat M' e' = scaledNat M e at hdec
  have hM' : 0 < M' := by dsimp only [M']; rw [Nat.shiftLeft_eq]; exact Nat.mul_pos hM (Nat.two_pow_pos _)
  let em := (UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M' .exact >>>
    (Format.binary32.targetExponent (Float.Model.totalExponent M' e') - e').toNat)
  let rnd := em.roundedMantissa
  let e1 := e' + ((Format.binary32.targetExponent (Float.Model.totalExponent rnd e') - e').toNat : Int)
  have hfb := first_stage_bounds M' hM' e' he'
  dsimp only at hfb
  have hsec := binary32_second_shift_exact rnd (by
    dsimp only [rnd, em]
    have hm := mantissa_shift_right ⟨M', false, false⟩
      (Format.binary32.targetExponent (Float.Model.totalExponent M' e') - e').toNat
    have hlo := mantissa_le_rounded
      (UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M' UnpackedFloat.Accuracy.exact >>>
        (Format.binary32.targetExponent (Float.Model.totalExponent M' e') - e').toNat)
    dsimp only [UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy] at hlo
    rw [hm] at hlo
    exact hfb.2.2) e' he' hfb.2.1
  have hcore := round_core_scaled_bound M'
    (Format.binary32.targetExponent (Float.Model.totalExponent M' e') - e').toNat
    (Format.binary32.targetExponent (Float.Model.totalExponent rnd e') - e').toNat
    e' he' hfb.1 hsec.1
  dsimp only at hcore
  rw [hdec] at hcore
  have hrw := roundWithAccuracy_scaled M' hM' e' he'
  dsimp only at hrw
  rw [hdec] at hrw
  have htarget1 : Format.binary32.targetExponent (Float.Model.totalExponent M' e') = target := by
    dsimp only [target, M', e', k]
    rw [binary32_target, binary32_total, binary32_target, binary32_total, log2_shiftLeft M _ hM]
    omega
  have heq : e' + (Format.binary32.targetExponent (Float.Model.totalExponent M' e') - e').toNat = target := by
    rw [htarget1, add_sub_toNat_eq_max]
    have he'_le_target : e' ≤ target := by
      have hmin : e' = min e target := by dsimp only [e', k]; exact sub_toNat_eq_min e target
      rw [hmin]
      by_cases h : e ≤ target <;> simp [min, h] <;> omega
    rw [show max e' target = (if e' ≤ target then target else e') from rfl]
    simp [he'_le_target]
  have hulp : 2 ^ ((e' + (Format.binary32.targetExponent (Float.Model.totalExponent M' e') - e').toNat + 149).toNat) ≤ 2 ^ 137 := by
    rw [heq]
    apply Nat.pow_le_pow_right (by decide : 0 < 2)
    apply Int.toNat_le.mpr
    omega
  unfold Float.Model.UnpackedFloat.round
  dsimp [Float.Model.UnpackedFloat.decreaseExponent]
  change scaledUnpacked (UnpackedFloat.roundWithAccuracy Format.binary32 .positive M' e' .exact) ≤
      scaledNat M e + 2 ^ 137 ∧
    scaledNat M e < scaledUnpacked (UnpackedFloat.roundWithAccuracy Format.binary32 .positive M' e' .exact) +
      2 ^ 137
  exact ⟨nat_le_trans hrw.1 (Nat.add_le_add_left hulp _),
    Nat.lt_of_lt_of_le hrw.2 (Nat.add_le_add_left hulp _)⟩

theorem add_uniform_bound (m1 m2 : Nat) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (e1 e2 : Int) (he1 : -149 ≤ e1) (he2 : -149 ≤ e2)
    (hval : scaledNat m1 e1 + scaledNat m2 e2 ≤ 2 ^ 160) :
    scaledUnpacked (Float.Model.UnpackedFloat.add Format.binary32
      (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2)) ≤
        scaledNat m1 e1 + scaledNat m2 e2 + 2 ^ 137 ∧
    scaledNat m1 e1 + scaledNat m2 e2 <
      scaledUnpacked (Float.Model.UnpackedFloat.add Format.binary32
        (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2)) + 2 ^ 137 := by
  let se := min e1 e2
  let M := (m1 <<< ((e1 - se).toNat)) + (m2 <<< ((e2 - se).toNat))
  have hse : -149 ≤ se := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have hM0 : 0 < M := by
    dsimp only [M]
    rw [Nat.shiftLeft_eq, Nat.shiftLeft_eq]
    have h2 : 0 < m2 * 2 ^ ((e2 - se).toNat) := Nat.mul_pos hm2 (Nat.two_pow_pos _)
    omega
  have hexact : scaledNat M se = scaledNat m1 e1 + scaledNat m2 e2 := by
    dsimp only [M]
    simpa using (add_scaled_exact m1 m2 e1 e2 he1 he2)
  have h := round_uniform_bound M hM0 se hse (by rw [hexact]; exact hval)
  dsimp only at h
  rw [hexact] at h
  unfold Float.Model.UnpackedFloat.add
  dsimp [Float.Model.UnpackedFloat.decreaseExponent, Float.Model.UnpackedFloat.Sign.apply,
    se, M]
  have hcast : ((↑m1 : Int) <<< (e1 - min e1 e2).toNat +
      (↑m2 : Int) <<< (e2 - min e1 e2).toNat) =
      (↑(m1 <<< (e1 - min e1 e2).toNat + m2 <<< (e2 - min e1 e2).toNat) : Int) := by simp
  rw [hcast, normalize_positive
    (m1 <<< (e1 - min e1 e2).toNat + m2 <<< (e2 - min e1 e2).toNat) (by omega) (min e1 e2)]
  exact h

theorem sub_uniform_bound (m1 m2 : Nat) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (e1 e2 : Int) (he1 : -149 ≤ e1) (he2 : -149 ≤ e2)
    (hlt : scaledNat m2 e2 < scaledNat m1 e1)
    (hval : scaledNat m1 e1 ≤ 2 ^ 160) :
    scaledUnpacked (Float.Model.UnpackedFloat.sub Format.binary32
      (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2)) ≤
        (scaledNat m1 e1 - scaledNat m2 e2) + 2 ^ 137 ∧
    (scaledNat m1 e1 - scaledNat m2 e2) <
      scaledUnpacked (Float.Model.UnpackedFloat.sub Format.binary32
        (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2)) + 2 ^ 137 := by
  let se := min e1 e2
  let D1 := m1 <<< ((e1 - se).toNat)
  let D2 := m2 <<< ((e2 - se).toNat)
  have hse : -149 ≤ se := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have hse1 : se ≤ e1 := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have hse2 : se ≤ e2 := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have ha1 : scaledNat D1 se = scaledNat m1 e1 := by
    dsimp only [D1]; exact align_scaled m1 e1 se he1 hse hse1
  have ha2 : scaledNat D2 se = scaledNat m2 e2 := by
    dsimp only [D2]; exact align_scaled m2 e2 se he2 hse hse2
  have ha1' : D1 * 2 ^ ((se + 149).toNat) = m1 * 2 ^ ((e1 + 149).toNat) := by
    simpa [D1, scaledNat] using ha1
  have ha2' : D2 * 2 ^ ((se + 149).toNat) = m2 * 2 ^ ((e2 + 149).toNat) := by
    simpa [D2, scaledNat] using ha2
  have hDlt : D2 < D1 := by
    have hlt' : m2 * 2 ^ ((e2 + 149).toNat) < m1 * 2 ^ ((e1 + 149).toNat) := by
      simpa [scaledNat] using hlt
    have hle : D2 * 2 ^ ((se + 149).toNat) < D1 * 2 ^ ((se + 149).toNat) := by omega
    exact Nat.lt_of_mul_lt_mul_right hle
  have hD : D2 ≤ D1 := Nat.le_of_lt hDlt
  have hdiff_pos : 0 < D1 - D2 := by omega
  have hdiff_scaled : scaledNat (D1 - D2) se = scaledNat m1 e1 - scaledNat m2 e2 := by
    have hDadd : D1 = D2 + (D1 - D2) := by
      rw [Nat.add_comm]
      exact (Nat.sub_add_cancel hD).symm
    have hs : scaledNat D1 se = scaledNat D2 se + scaledNat (D1 - D2) se := by
      unfold scaledNat
      rw [hDadd, Nat.add_mul]
      rw [show (D2 + (D1 - D2)) - D2 = D1 - D2 by omega]
    clear ha1' ha2'
    omega
  have h := round_uniform_bound (D1 - D2) hdiff_pos se hse (by rw [hdiff_scaled]; omega)
  dsimp only at h
  rw [hdiff_scaled] at h
  unfold Float.Model.UnpackedFloat.sub
  dsimp [Float.Model.UnpackedFloat.decreaseExponent, Float.Model.UnpackedFloat.Sign.apply,
    se, D1, D2] at h ⊢
  have hcast : ((↑m1 : Int) <<< (e1 - min e1 e2).toNat -
      (↑m2 : Int) <<< (e2 - min e1 e2).toNat) =
      (↑(m1 <<< (e1 - min e1 e2).toNat - m2 <<< (e2 - min e1 e2).toNat) : Int) := by
    change (↑D1 : Int) - (↑D2 : Int) = ↑(D1 - D2)
    exact (Int.ofNat_sub hD).symm
  rw [hcast, normalize_positive
    (m1 <<< (e1 - min e1 e2).toNat - m2 <<< (e2 - min e1 e2).toNat) (by omega) (min e1 e2)]
  exact h

theorem div_two_uniform_bound (m : Nat) (e : Int) (hm : 0 < m)
    (hm23 : 2 ^ 23 ≤ m) (hm24 : m ≤ 2 ^ 24 - 1) (he : -148 ≤ e)
    (hval : scaledNat m e ≤ 2 ^ 160) :
    scaledUnpacked (Float.Model.UnpackedFloat.div Format.binary32
      (.finite .positive m e hm) (.finite .positive (2 ^ 23) (-22) (by omega))) ≤
        scaledNat m e / 2 + 2 ^ 137 ∧
    scaledNat m e / 2 <
      scaledUnpacked (Float.Model.UnpackedFloat.div Format.binary32
        (.finite .positive m e hm) (.finite .positive (2 ^ 23) (-22) (by omega))) + 2 ^ 137 := by
  let target0 := max (e - 2) (-149)
  let shift := (e + 22 - target0).toNat
  let Q := (m <<< shift) / 2 ^ 23
  have htarget0_ge : -149 ≤ target0 := ile_max_right _ _
  have htarget0_le : target0 ≤ e - 1 := by
    dsimp only [target0]
    by_cases h : e - 2 ≤ -149 <;> simp [max, h] <;> omega
  have hshift_ge : 23 ≤ shift := by
    have h1 : 0 ≤ e + 22 - target0 := by omega
    have h2 : ((e + 22 - target0).toNat : Int) = e + 22 - target0 := Int.toNat_of_nonneg h1
    dsimp only [shift]
    omega
  have hshift_decomp : shift = 23 + (shift - 23) := by omega
  have hdiv23 : 2 ^ 23 ∣ m <<< shift := by
    refine ⟨m * 2 ^ (shift - 23), ?_⟩
    rw [Nat.shiftLeft_eq, hshift_decomp, Nat.pow_add, Nat.add_sub_cancel_left]
    rw [← Nat.mul_assoc, Nat.mul_comm m (2 ^ 23), Nat.mul_assoc]
  have hrem : (m <<< shift) % 2 ^ 23 = 0 := Nat.mod_eq_zero_of_dvd hdiv23
  have hpowle : 2 ^ 23 * m ≤ m <<< shift := by
    calc
      2 ^ 23 * m ≤ 2 ^ 23 * (m * 2 ^ (shift - 23)) :=
        Nat.mul_le_mul_left (2 ^ 23)
          (Nat.le_mul_of_pos_right m (Nat.two_pow_pos (shift - 23)))
      _ = m <<< shift := by
        rw [Nat.shiftLeft_eq, hshift_decomp, Nat.pow_add, Nat.add_sub_cancel_left,
          ← Nat.mul_assoc, Nat.mul_comm (2 ^ 23) m, Nat.mul_assoc]
  have hQ : 0 < Q := by
    dsimp only [Q]
    have hlt : 8388607 < m <<< shift := by
      have hbase : 2 ^ 23 = 8388608 := by decide
      have hge : 8388608 ≤ 2 ^ 23 * m := by rw [hbase]; omega
      exact Nat.lt_of_lt_of_le (by omega) (nat_le_trans hge hpowle)
    exact Nat.div_pos hlt (Nat.two_pow_pos 23)
  have hlog := m_log2_23 m hm23 hm24
  have hdiv := scaledNat_div_two_exact m e hm hm23 hm24 he
  dsimp only at hdiv
  have hfb := first_stage_bounds Q hQ target0 htarget0_ge
  dsimp only at hfb
  let rnd := (UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy Q UnpackedFloat.Accuracy.exact >>>
    (Format.binary32.targetExponent (Float.Model.totalExponent Q target0) - target0).toNat).roundedMantissa
  change -149 ≤ target0 + ((Format.binary32.targetExponent (Float.Model.totalExponent Q target0) - target0).toNat : Int) ∧
    rnd ≤ 2 ^ 24 ∧ 0 < rnd at hfb
  have hrw := roundWithAccuracy_scaled Q hQ target0 htarget0_ge
  dsimp only at hrw
  have hulp : 2 ^ ((target0 + ((Format.binary32.targetExponent
      (Float.Model.totalExponent Q target0) - target0).toNat : Int) + 149).toNat) ≤ 2 ^ 137 := by
    have hQlt : Q < 2 ^ 25 := by
      dsimp only [Q]
      have hshift_le : shift ≤ 24 := by
        by_cases heq : e = -148
        · subst e
          dsimp only [shift, target0]
          have ht : max ((-148 : Int) - 2) (-149) = -149 := by simp [max, show (-148 : Int) - 2 ≤ -149 by omega]
          rw [ht]
          decide
        · have hge : -147 ≤ e := by omega
          have ht : target0 = e - 2 := by
            dsimp only [target0]
            by_cases h : e - 2 ≤ -149 <;> simp [max, h] <;> omega
          dsimp only [shift]
          rw [ht]
          have : e + 22 - (e - 2) = (24 : Int) := by omega
          rw [this]
          decide
      have hmul : m <<< shift ≤ m * 2 ^ 24 := by
        rw [Nat.shiftLeft_eq]
        exact Nat.mul_le_mul_left m (Nat.pow_le_pow_right (by decide : 0 < 2) hshift_le)
      have hdiv25 : (m <<< shift) / 2 ^ 23 ≤ (m * 2 ^ 24) / 2 ^ 23 :=
        Nat.div_le_div_right hmul
      have hsimp : (m * 2 ^ 24) / 2 ^ 23 = m * 2 := by
        rw [show 24 = 23 + 1 by decide, Nat.pow_add, ← Nat.mul_assoc,
          Nat.mul_comm m (2 ^ 23), Nat.mul_assoc, Nat.mul_comm (2 ^ 23) (m * 2)]
        exact Nat.mul_div_left (m * 2) (Nat.two_pow_pos 23)
      rw [hsimp] at hdiv25
      exact Nat.lt_of_le_of_lt hdiv25 (by omega)
    have hlogQ : Q.log2 ≤ 24 := by
      have hlt : Q < 2 ^ 25 := by omega
      have := log2_lt_of_lt_pow Q 25 hQ hlt
      omega
    have ht2le : Format.binary32.targetExponent (Float.Model.totalExponent Q target0) ≤ target0 + 1 := by
      rw [binary32_target, binary32_total]
      by_cases hm : ((Q.log2 : Int) + 1 + target0 - 24) ≤ -149 <;> simp [max, hm] <;> omega
    have hk2le : ((Format.binary32.targetExponent (Float.Model.totalExponent Q target0) - target0).toNat : Int) ≤ 1 := by
      by_cases hge : target0 ≤ Format.binary32.targetExponent (Float.Model.totalExponent Q target0)
      · have hc : ((Format.binary32.targetExponent (Float.Model.totalExponent Q target0) - target0).toNat : Int) =
            Format.binary32.targetExponent (Float.Model.totalExponent Q target0) - target0 :=
          Int.toNat_of_nonneg (by omega)
        omega
      · have hz : (Format.binary32.targetExponent (Float.Model.totalExponent Q target0) - target0).toNat = 0 :=
          Int.toNat_of_nonpos (by omega)
        rw [hz]; decide
    apply Nat.pow_le_pow_right (by decide : 0 < 2)
    apply Int.toNat_le.mpr
    have hle_e : e ≤ -12 := by
      have hp : 2 ^ (23 + (e + 149).toNat) ≤ scaledNat m e := by
        unfold scaledNat
        rw [Nat.pow_add]
        exact Nat.mul_le_mul_right (2 ^ ((e + 149).toNat)) hm23
      have hpow_le : 23 + (e + 149).toNat ≤ 160 := by
        by_cases hle : 23 + (e + 149).toNat ≤ 160
        · exact hle
        · have hgt : 160 < 23 + (e + 149).toNat := by omega
          have := Nat.pow_lt_pow_right (by decide : 1 < 2) hgt
          omega
      have h1 : 0 ≤ e + 149 := by omega
      have h2 : ((e + 149).toNat : Int) = e + 149 := Int.toNat_of_nonneg h1
      omega
    have ht0_le : target0 ≤ -14 := by omega
    omega
  unfold Float.Model.UnpackedFloat.div Float.Model.UnpackedFloat.divCore
    Float.Model.UnpackedFloat.accuracyOfFraction
  simp only [Float.Model.UnpackedFloat.div]
  rw [binary32_target, binary32_total m e, binary32_total (2 ^ 23) (-22), hlog]
  have hlog2 : (2 ^ 23).log2 = 23 := m_log2_23 (2 ^ 23) (by decide) (by decide)
  rw [hlog2]
  have hmin : min (e - -22)
      (max (((23 : Nat) : Int) + 1 + e - (((23 : Nat) : Int) + 1 + -22) - 24) (-149)) = target0 := by
    dsimp only [target0]
    by_cases h1 : e - -22 ≤ max (((23 : Nat) : Int) + 1 + e - (((23 : Nat) : Int) + 1 + -22) - 24) (-149) <;>
    by_cases h2 : (((23 : Nat) : Int) + 1 + e - (((23 : Nat) : Int) + 1 + -22) - 24) ≤ -149 <;>
      simp [min, max, h1, h2] <;> omega
  rw [hmin, show e - -22 - target0 = e + 22 - target0 by omega]
  have hrem' : m <<< (e + 22 - target0).toNat % 2 ^ 23 = 0 := by
    change (m <<< shift) % 2 ^ 23 = 0
    exact hrem
  rw [hrem']
  have hsign : ((.positive : UnpackedFloat.Sign) / .positive) = .positive := rfl
  rw [hsign]
  rw [show scaledNat Q target0 = scaledNat m e / 2 from hdiv] at hrw
  exact ⟨nat_le_trans hrw.1 (Nat.add_le_add_left hulp _),
    Nat.lt_of_lt_of_le hrw.2 (Nat.add_le_add_left hulp _)⟩

end Tocio.Float32RoundBound
