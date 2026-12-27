/-
  TinyEXR - round-trip of canonical nonnegative binary32 unpacked values through
  `Float32.Model.pack` / `unpack`, bridging Lean's `Float32.Model` operations to
  `Tocio.Float32RoundBound` error bounds.

  Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.Float32RoundBound

namespace Tocio.Float32Pack

open Float.Model Tocio.Float32RoundBound

set_option maxHeartbeats 800000
set_option maxRecDepth 4096
set_option linter.unusedSimpArgs false
set_option linter.unnecessarySimpa false

private theorem ofNat32_toNat (b : BitVec 32) : BitVec.ofNat 32 b.toNat = b := by
  apply BitVec.eq_of_toNat_eq
  simp [b.isLt]

private theorem fExp_packComponents (s : UnpackedFloat.Sign) (ex : BitVec 8) (ma : BitVec 23) :
    Float32ModelOrder.fExp (UnpackedFloat.packComponents Format.binary32 s ex ma).toNat = ex.toNat := by
  unfold Float32ModelOrder.fExp
  change ((UnpackedFloat.unpackExponent
    (UnpackedFloat.packComponents Format.binary32 s ex ma)).toNat) = ex.toNat
  rw [UnpackedFloat.unpackExponent_packComponents]

private theorem fMant_packComponents (s : UnpackedFloat.Sign) (ex : BitVec 8) (ma : BitVec 23) :
    Float32ModelOrder.fMant (UnpackedFloat.packComponents Format.binary32 s ex ma).toNat = ma.toNat := by
  unfold Float32ModelOrder.fMant
  change ((UnpackedFloat.unpackMantissa
    (UnpackedFloat.packComponents Format.binary32 s ex ma)).toNat) = ma.toNat
  rw [UnpackedFloat.unpackMantissa_packComponents]

private theorem pack_pos_bits_lt_2_31 (ex : BitVec 8) (ma : BitVec 23) :
    (UnpackedFloat.packComponents Format.binary32 .positive ex ma).toNat < 2 ^ 31 := by
  rw [UnpackedFloat.packComponents, BitVec.toNat_append, BitVec.toNat_append]
  simp only [UnpackedFloat.Sign.toBitVec, BitVec.toNat_zero, Nat.zero_shiftLeft, Nat.zero_or]
  have hx : ex.toNat <<< 23 < 2 ^ 31 := by
    rw [Nat.shiftLeft_eq]
    have := Nat.mul_lt_mul_of_pos_right ex.isLt (by decide : 0 < 2 ^ 23)
    simpa [show 2 ^ 8 * 2 ^ 23 = 2 ^ 31 by decide] using this
  have hy : ma.toNat < 2 ^ 23 := ma.isLt
  rw [show ex.toNat <<< 23 = 2 ^ 23 * ex.toNat by rw [Nat.shiftLeft_eq, Nat.mul_comm]]
  rw [← Nat.two_pow_add_eq_or_of_lt hy ex.toNat]
  omega

private theorem m_log2_23 (m : Nat) (hm23 : 2 ^ 23 ≤ m) (hm24 : m ≤ 2 ^ 24 - 1) :
    m.log2 = 23 := by
  have hm : m = 2 ^ 23 + (m - 2 ^ 23) := by omega
  have hlt : m - 2 ^ 23 < 2 ^ 23 := by omega
  rw [hm, log2_pow_add 23 (m - 2 ^ 23) hlt]

/-- Unpacked values that round-trip through the binary32 bit encoding. -/
def Packable : UnpackedFloat → Prop
  | .zero .positive => True
  | .finite .positive m e _ =>
      -149 ≤ e ∧ e ≤ 100 ∧ m ≤ 2 ^ 24 - 1 ∧ (e > -149 → 2 ^ 23 ≤ m)
  | _ => False

theorem unpack_pack_canon (u : UnpackedFloat) (hp : Packable u) :
    (Float32.Model.pack u).unpack = u := by
  cases u with
  | notANumber => simp [Packable] at hp
  | infinity s => simp [Packable] at hp
  | zero s =>
    cases s with
    | negative => simp [Packable] at hp
    | positive =>
      change UnpackedFloat.unpack Format.binary32
        (UnpackedFloat.pack Format.binary32 (.zero .positive)) = .zero .positive
      have hb := Float32ModelOrder.unpack_nonneg_eq
        (UnpackedFloat.packComponents Format.binary32 .positive 0#8 0#23).toNat
        (pack_pos_bits_lt_2_31 0#8 0#23)
      have hpack : UnpackedFloat.pack Format.binary32 (.zero .positive) =
          UnpackedFloat.packComponents Format.binary32 .positive 0#8 0#23 := by
        simp [UnpackedFloat.pack, UnpackedFloat.packedZero, UnpackedFloat.packComponents,
          Format.exponentBias, Format.binary32]
      rw [hpack]
      change UnpackedFloat.unpack Format.binary32
        (UnpackedFloat.packComponents Format.binary32 .positive 0#8 0#23) = .zero .positive
      rw [ofNat32_toNat] at hb
      rw [hb]
      simp [fExp_packComponents, fMant_packComponents]
  | finite s m e hm =>
    cases s with
    | negative => simp [Packable] at hp
    | positive =>
      rcases hp with ⟨he1, he2, hm24, hnorm⟩
      by_cases hm23 : 2 ^ 23 ≤ m
      · have hlog : m.log2 = 23 := m_log2_23 m hm23 hm24
        have hbexp : e + (Format.exponentBias Format.binary32 : Int) +
            (Format.binary32.mantissaBitsWithoutImplicit : Int) = e + 150 := by
          simp [Format.exponentBias, Format.binary32]
          omega
        have hbexp' : (e + 127 + 23).toNat = (e + 150).toNat := by
          have hc : ((e + 150).toNat : Int) = e + 150 := Int.toNat_of_nonneg (by omega)
          omega
        have hnot_inf : ¬ 255 ≤ (e + 150).toNat := by
          have hc : ((e + 150).toNat : Int) = e + 150 := Int.toNat_of_nonneg (by omega)
          omega
        have hnot_inf' : ¬ 255 ≤ (e + 127 + 23).toNat := by omega
        have hpacked : UnpackedFloat.pack Format.binary32 (.finite .positive m e hm) =
            UnpackedFloat.packComponents Format.binary32 .positive
              (BitVec.ofNat 8 (e + 150).toNat) (BitVec.ofNat 23 m) := by
          simp [UnpackedFloat.pack, hlog, hbexp, hbexp', hnot_inf, hnot_inf',
            Format.exponentBias, Format.mantissaBits, Format.binary32]
        change UnpackedFloat.unpack Format.binary32
          (UnpackedFloat.pack Format.binary32 (.finite .positive m e hm)) = .finite .positive m e hm
        rw [hpacked]
        have hb := Float32ModelOrder.unpack_nonneg_eq
          (UnpackedFloat.packComponents Format.binary32 .positive
            (BitVec.ofNat 8 (e + 150).toNat) (BitVec.ofNat 23 m)).toNat
          (pack_pos_bits_lt_2_31 (BitVec.ofNat 8 (e + 150).toNat) (BitVec.ofNat 23 m))
        rw [ofNat32_toNat] at hb
        rw [hb]
        have he0 : (e + 150).toNat ≠ 0 := by
          have hc : ((e + 150).toNat : Int) = e + 150 := Int.toNat_of_nonneg (by omega)
          omega
        have he255 : (e + 150).toNat ≠ 255 := by
          have hc : ((e + 150).toNat : Int) = e + 150 := Int.toNat_of_nonneg (by omega)
          omega
        have heq_e : ((e + 150).toNat : Int) - 150 = e := by
          have hc : ((e + 150).toNat : Int) = e + 150 := Int.toNat_of_nonneg (by omega)
          omega
        have heq_m : 2 ^ 23 + m % 2 ^ 23 = m := by omega
        have hmod : (e + 150).toNat % 256 = (e + 150).toNat := by
          have hc : ((e + 150).toNat : Int) = e + 150 := Int.toNat_of_nonneg (by omega)
          exact Nat.mod_eq_of_lt (by omega)
        have hmax : max (e + 150) 0 % 256 - 150 = e := by omega
        have hmax' : max (e + 150) 0 - 150 = e := by omega
        simp [fExp_packComponents, fMant_packComponents, he0, he255, heq_e, heq_m,
          hmod, hmax, hmax']
      · have he149 : e = -149 := by
          by_cases h : e = -149
          · exact h
          · have hgt : e > -149 := by omega
            exact False.elim (hm23 (hnorm hgt))
        subst e
        have hlog_lt : m.log2 < 23 := by
          have hlt : m < 2 ^ 23 := by omega
          exact log2_lt_of_lt_pow m 23 (by omega) hlt
        have hbexp : (-149 : Int) + (Format.exponentBias Format.binary32 : Int) +
            (Format.binary32.mantissaBitsWithoutImplicit : Int) = 1 := by
          simp [Format.exponentBias, Format.binary32]
        have hnot24' : ¬ m.log2 + 1 = 24 := by omega
        have hpacked : UnpackedFloat.pack Format.binary32 (.finite .positive m (-149) hm) =
            UnpackedFloat.packComponents Format.binary32 .positive 0#8 (BitVec.ofNat 23 m) := by
          simp [UnpackedFloat.pack, hlog_lt, hbexp, hnot24', Format.exponentBias,
            Format.mantissaBits, Format.binary32]
        change UnpackedFloat.unpack Format.binary32
          (UnpackedFloat.pack Format.binary32 (.finite .positive m (-149) hm)) = .finite .positive m (-149) hm
        rw [hpacked]
        have hb := Float32ModelOrder.unpack_nonneg_eq
          (UnpackedFloat.packComponents Format.binary32 .positive 0#8 (BitVec.ofNat 23 m)).toNat
          (pack_pos_bits_lt_2_31 0#8 (BitVec.ofNat 23 m))
        rw [ofNat32_toNat] at hb
        rw [hb]
        have hm0 : m ≠ 0 := by omega
        have hm_mod : m % 2 ^ 23 = m := Nat.mod_eq_of_lt (by omega)
        have hm_mod_ne0 : m % 2 ^ 23 ≠ 0 := by rw [hm_mod]; omega
        simp [fExp_packComponents, fMant_packComponents, hm0, hm_mod, hm_mod_ne0]


open Float.Model Tocio.Float32RoundBound

set_option maxHeartbeats 800000
set_option maxRecDepth 4096
set_option linter.unusedSimpArgs false
set_option linter.unnecessarySimpa false
set_option linter.unusedVariables false

private theorem log2_add_exp_le (M : Nat) (hM : 0 < M) (e : Int) (_he : -149 ≤ e)
    (hval : scaledNat M e ≤ 2 ^ 161) : M.log2 + (e + 149).toNat ≤ 161 := by
  have hpow : 2 ^ M.log2 ≤ M := pow_log2_le_self M hM
  have hle : 2 ^ (M.log2 + (e + 149).toNat) ≤ scaledNat M e := by
    rw [Nat.pow_add, scaledNat]
    exact Nat.mul_le_mul_right (2 ^ ((e + 149).toNat)) hpow
  by_cases h : M.log2 + (e + 149).toNat ≤ 161
  · exact h
  · have hgt : 161 < M.log2 + (e + 149).toNat := by omega
    have := Nat.pow_lt_pow_right (by decide : 1 < 2) hgt
    omega

private theorem log2_ge_of_two_pow_le {M k : Nat} (h : 2 ^ k ≤ M) : k ≤ M.log2 := by
  have hM : 0 < M := by have := Nat.two_pow_pos k; omega
  by_cases hle : k ≤ M.log2
  · exact hle
  · have hsucc : M.log2 + 1 ≤ k := by omega
    have hpow : 2 ^ (M.log2 + 1) ≤ 2 ^ k :=
      Nat.pow_le_pow_right (by decide : 0 < 2) hsucc
    have hltM : M < 2 ^ (M.log2 + 1) := lt_two_pow_succ_log2 M
    omega

private theorem e'_eq_min (e target : Int) :
    e - (e - target).toNat = min e target := sub_toNat_eq_min e target

/-- Canonicality of `roundWithAccuracy` on a mantissa with at least 24 bits
    and scaled value `≤ 2^161`. -/
theorem roundWithAccuracy_packable (M : Nat) (hM : 0 < M)
    (e : Int) (he : -149 ≤ e)
    (hcan : 2 ^ 23 ≤ M ∨
      e + ((Format.binary32.targetExponent (Float.Model.totalExponent M e) - e).toNat : Int) = -149)
    (acc : UnpackedFloat.Accuracy)
    (hval : scaledNat M e ≤ 2 ^ 161) :
    Packable (UnpackedFloat.roundWithAccuracy Format.binary32 .positive M e acc) := by
  let target := Format.binary32.targetExponent (Float.Model.totalExponent M e)
  let k := (target - e).toNat
  have htarget : -149 ≤ target := by
    dsimp only [target]
    rw [binary32_target]
    exact ile_max_right _ _
  have hfb := first_stage_bounds M hM e he acc
  dsimp only at hfb
  let em1 := UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M acc >>> k
  let rnd := em1.roundedMantissa
  have he1_eq : e + (k : Int) = max e target := by
    dsimp only [k]
    exact add_sub_toNat_eq_max e target
  have he1 : -149 ≤ e + (k : Int) := by rw [he1_eq]; omega
  have hrnd_le : rnd ≤ 2 ^ 24 := hfb.2.1
  have hrnd_pos : 0 < rnd := hfb.2.2
  have hsec := binary32_second_shift_exact rnd hrnd_pos (e + (k : Int)) he1 hrnd_le
  dsimp only at hsec
  let target2 := Format.binary32.targetExponent (Float.Model.totalExponent rnd (e + (k : Int)))
  let k2 := (target2 - (e + (k : Int))).toNat
  have hk2_dvd : 2 ^ k2 ∣ rnd := hsec.1
  have he2 : -149 ≤ e + (k : Int) + (k2 : Int) := hsec.2
  have hk2_cases : (rnd = 2 ^ 24 ∧ k2 = 1) ∨ (rnd < 2 ^ 24 ∧ k2 = 0) := by
    by_cases h24 : rnd = 2 ^ 24
    · left
      refine ⟨h24, ?_⟩
      dsimp only [k2, target2]
      have hlog : (2 ^ 24).log2 = 24 := by
        have := log2_pow_add 24 0 (by decide : 0 < 2 ^ 24)
        simpa using this
      rw [h24, binary32_target, binary32_total, hlog]
      have hle : max (((24 : Nat) : Int) + 1 + (e + (k : Int)) - 24) (-149) =
          e + (k : Int) + 1 := by
        rw [imax_eq_left (by omega)]
        omega
      rw [hle]
      have : e + (k : Int) + 1 - (e + (k : Int)) = (1 : Int) := by omega
      rw [this]
      decide
    · right
      refine ⟨by omega, ?_⟩
      dsimp only [k2, target2]
      rw [binary32_target, binary32_total]
      have hlog : rnd.log2 < 24 := log2_lt_of_lt_pow rnd 24 hrnd_pos (by omega)
      have hle : max ((rnd.log2 : Int) + 1 + (e + (k : Int)) - 24) (-149) ≤
          e + (k : Int) := by
        rw [imax_le]
        constructor <;> omega
      have hk : (max ((rnd.log2 : Int) + 1 + (e + (k : Int)) - 24) (-149) -
          (e + (k : Int))).toNat = 0 := Int.toNat_of_nonpos (by omega)
      rw [hk]
  have hfinal_m_le : rnd / 2 ^ k2 ≤ 2 ^ 24 - 1 := by
    rcases hk2_cases with ⟨h24, hk2⟩ | ⟨hlt, hk2⟩
    · rw [hk2, h24]
      decide
    · rw [hk2]
      simp only [Nat.pow_zero, Nat.div_one]
      omega
  have hfinal_m_pos : 0 < rnd / 2 ^ k2 := by
    have hle : rnd / 2 ^ k2 * 2 ^ k2 = rnd := Nat.div_mul_cancel hk2_dvd
    have hp : 0 < 2 ^ k2 := Nat.two_pow_pos _
    by_cases h : rnd / 2 ^ k2 = 0
    · rw [h] at hle
      omega
    · exact Nat.pos_of_ne_zero h
  have hlog_le : M.log2 + (e + 149).toNat ≤ 161 := log2_add_exp_le M hM e he hval
  have he_toNat : ((e + 149).toNat : Int) = e + 149 := Int.toNat_of_nonneg (by omega)
  have he_le : e ≤ 12 := by
    have : (e + 149).toNat ≤ 161 := by omega
    omega
  have htarget_le : target ≤ -11 := by
    dsimp only [target]
    rw [binary32_target, binary32_total]
    rw [imax_le]
    constructor <;> omega
  have hfinal_e_le : e + (k : Int) + (k2 : Int) ≤ 13 := by
    rw [he1_eq]
    rcases hk2_cases with ⟨_, hk2⟩ | ⟨_, hk2⟩ <;> rw [hk2] <;> omega
  have hnorm : e + (k : Int) + (k2 : Int) > -149 → 2 ^ 23 ≤ rnd / 2 ^ k2 := by
    intro hgt
    rcases hk2_cases with ⟨h24, hk2⟩ | ⟨hlt, hk2⟩
    · rw [hk2]
      simp
      omega
    · rw [hk2]
      simp only [Nat.pow_zero, Nat.div_one]
      have hm23 : 2 ^ 23 ≤ M := by
        rcases hcan with hm | heq
        · exact hm
        · exfalso
          have : e + (k : Int) = -149 := by
            dsimp only [k]
            exact heq
          omega
      have hlog23 : 23 ≤ M.log2 := log2_ge_of_two_pow_le hm23
      have htarget_ge : e ≤ target := by
        dsimp only [target]
        rw [binary32_target, binary32_total]
        rw [imax_eq_left (show (-149 : Int) ≤ (M.log2 : Int) + 1 + e - 24 by omega)]
        omega
      have htarget_eq : target = M.log2 + 1 + e - 24 := by
        dsimp only [target]
        rw [binary32_target, binary32_total]
        rw [imax_eq_left (show (-149 : Int) ≤ (M.log2 : Int) + 1 + e - 24 by
          have hlog23 : 23 ≤ M.log2 := log2_ge_of_two_pow_le hm23
          omega)]
      have he1_eq' : e + (k : Int) = target := by
        rw [he1_eq]
        by_cases h : e ≤ target <;> simp [max, h] <;> omega
      have htarget_gt : target > -149 := by omega
      have hmant_eq : em1.mantissa = M / 2 ^ k := by
        dsimp only [em1]
        rw [mantissa_shift_right, ofMantissaAndAccuracy_mantissa]
      have hk_eq : (k : Int) = (M.log2 : Int) - 23 := by
        dsimp only [k]
        rw [Int.toNat_of_nonneg (by omega : 0 ≤ target - e)]
        omega
      have hdiv_ge : 2 ^ 23 ≤ M / 2 ^ k := by
        rw [Nat.le_div_iff_mul_le (Nat.two_pow_pos k)]
        have hpow : 2 ^ M.log2 ≤ M := pow_log2_le_self M hM
        have hmul : 2 ^ 23 * 2 ^ k ≤ M := by
          rw [← Nat.pow_add]
          have : k + 23 = M.log2 := by omega
          rw [Nat.add_comm 23 k, this]
          simpa [Nat.add_comm] using hpow
        exact hmul
      have hrounded_ge : em1.mantissa ≤ rnd := mantissa_le_rounded em1
      omega
  unfold UnpackedFloat.roundWithAccuracy UnpackedFloat.shiftToTargetExponent
    UnpackedFloat.shiftToExponent
  dsimp only
  rw [show (Format.binary32.targetExponent (Float.Model.totalExponent M e) - e).toNat = k from rfl]
  let E : UnpackedFloat.ExtendedMantissa :=
    UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy M acc
  let R : UnpackedFloat.ExtendedMantissa :=
    UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy (E >>> k).roundedMantissa
      UnpackedFloat.Accuracy.exact
  change Packable (if h : (R >>> k2).mantissa = 0 then .zero .positive
    else .finite .positive (R >>> k2).mantissa (e + (k : Int) + (k2 : Int)) _)
  have hR_mant : (R >>> k2).mantissa = rnd / 2 ^ k2 := by
    dsimp only [R, E, rnd, em1]
    rw [mantissa_shift_right, ofMantissaAndAccuracy_mantissa]
  rw [hR_mant]
  by_cases hz : rnd / 2 ^ k2 = 0
  · simp [hz, Packable]
  · simp only [hz, ↓reduceDIte, Packable]
    exact ⟨he2, by omega, hfinal_m_le, hnorm⟩

/-- Canonicality of rounding a nonnegative exact value with scaled value
    `≤ 2^161`. -/
theorem round_packable (M : Nat) (hM : 0 < M) (e : Int) (he : -149 ≤ e)
    (hval : scaledNat M e ≤ 2 ^ 161) :
    Packable (UnpackedFloat.round Format.binary32 .positive M e) := by
  unfold UnpackedFloat.round
  dsimp only
  let target := Format.binary32.targetExponent (Float.Model.totalExponent M e)
  let shift := (e - target).toNat
  let M' := M <<< shift
  let e' := e - (shift : Int)
  change Packable (UnpackedFloat.roundWithAccuracy Format.binary32 .positive M' e'
    UnpackedFloat.Accuracy.exact)
  have htarget : -149 ≤ target := by
    dsimp only [target]
    rw [binary32_target]
    exact ile_max_right _ _
  have he'_min : e' = min e target := by
    dsimp only [e', shift]
    exact sub_toNat_eq_min e target
  have hM'_log : M'.log2 = M.log2 + shift := by
    change (M <<< shift).log2 = M.log2 + shift
    exact log2_shiftLeft M shift hM
  have htarget' : Format.binary32.targetExponent (Float.Model.totalExponent M' e') = target := by
    have hshift_e' : (shift : Int) + e' = e := by
      dsimp only [shift, e']
      by_cases h : e ≤ target
      · rw [Int.toNat_of_nonpos (by omega : e - target ≤ 0)]
        simp [min, h]
      · rw [Int.toNat_of_nonneg (by omega : 0 ≤ e - target)]
        omega
    have htotal : Float.Model.totalExponent M' e' = Float.Model.totalExponent M e := by
      unfold Float.Model.totalExponent
      rw [hM'_log]
      omega
    dsimp only [target]
    rw [htotal]
  have he' : -149 ≤ e' := by
    rw [he'_min]
    by_cases h : e ≤ target <;> simp [min, h] <;> omega
  have hM' : 0 < M' := by
    dsimp only [M']
    rw [Nat.shiftLeft_eq]
    exact Nat.mul_pos hM (Nat.two_pow_pos shift)
  have htarget_eq_min_or : 2 ^ 23 ≤ M' ∨ e' + ((Format.binary32.targetExponent
      (Float.Model.totalExponent M' e') - e').toNat : Int) = -149 := by
    have he'_le_target : e' ≤ target := by
      rw [he'_min]
      by_cases h : e ≤ target <;> simp [min, h] <;> omega
    have he1_eq : e' + ((Format.binary32.targetExponent
        (Float.Model.totalExponent M' e') - e').toNat : Int) = target := by
      rw [htarget']
      rw [add_sub_toNat_eq_max]
      by_cases h : e' ≤ target <;> simp [max, h] <;> omega
    by_cases ht : target = -149
    · right
      rwa [he1_eq]
    · left
      have hM'_log : M'.log2 = M.log2 + shift := by
        change (M <<< shift).log2 = M.log2 + shift
        exact log2_shiftLeft M shift hM
      have hshift_e' : (shift : Int) + e' = e := by
        dsimp only [shift, e']
        by_cases h : e ≤ target
        · rw [Int.toNat_of_nonpos (by omega : e - target ≤ 0)]
          simp [min, h]
        · rw [Int.toNat_of_nonneg (by omega : 0 ≤ e - target)]
          omega
      have htarget_gt : target = max ((M.log2 : Int) + 1 + e - 24) (-149) := by
        dsimp only [target]
        rw [binary32_target, binary32_total]
      have htarget_eq : target = (M.log2 : Int) + 1 + e - 24 := by
        rw [htarget_gt]
        by_cases hm : -149 ≤ (M.log2 : Int) + 1 + e - 24 <;>
          simp [max, hm] <;> omega
      have hk_eq : ((Format.binary32.targetExponent
          (Float.Model.totalExponent M' e') - e').toNat : Int) = (M'.log2 : Int) - 23 := by
        rw [htarget', htarget_eq, hM'_log]
        have : 0 ≤ (M.log2 : Int) + 1 + e - 24 - e' := by omega
        rw [Int.toNat_of_nonneg this]
        omega
      have hlog_ge : 23 ≤ M'.log2 := by omega
      exact Nat.le_trans (Nat.pow_le_pow_right (by decide : 0 < 2) hlog_ge)
        (pow_log2_le_self M' hM')
  have hval' : scaledNat M' e' ≤ 2 ^ 161 := by
    have h := decreaseExponent_scaled M e target he htarget
    dsimp [UnpackedFloat.decreaseExponent, M', e', shift] at h ⊢
    rw [h]
    exact hval
  exact roundWithAccuracy_packable M' hM' e' he' htarget_eq_min_or .exact hval'


open Float.Model Tocio.Float32RoundBound

set_option maxHeartbeats 800000
set_option maxRecDepth 4096
set_option linter.unusedSimpArgs false
set_option linter.unnecessarySimpa false

def twoUnpack : UnpackedFloat :=
  .finite .positive (2 ^ 23) (-22) (by decide)

/-- Division by 2 of a canonical finite positive binary32 value: canonicality
    of the rounded result together with its scaled error bound. -/
theorem div_two_packable_bound (m : Nat) (e : Int) (hm : 0 < m)
    (hm23 : 2 ^ 23 ≤ m) (hm24 : m ≤ 2 ^ 24 - 1) (he : -148 ≤ e)
    (hval : scaledNat m e ≤ 2 ^ 160) :
    Packable (UnpackedFloat.div Format.binary32 (.finite .positive m e hm) twoUnpack) ∧
    scaledUnpacked (UnpackedFloat.div Format.binary32 (.finite .positive m e hm) twoUnpack) ≤
        scaledNat m e / 2 + 2 ^ 137 ∧
    scaledNat m e / 2 <
      scaledUnpacked (UnpackedFloat.div Format.binary32 (.finite .positive m e hm) twoUnpack) + 2 ^ 137 := by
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
      exact Nat.lt_of_lt_of_le (by omega) (Nat.le_trans hge hpowle)
    exact Nat.div_pos hlt (Nat.two_pow_pos 23)
  have hmul23 : 2 ^ 23 * 2 ^ 23 ≤ m <<< shift := by
    calc
      2 ^ 23 * 2 ^ 23 ≤ m * 2 ^ shift :=
        Nat.mul_le_mul hm23 (Nat.pow_le_pow_right (by decide : 0 < 2) hshift_ge)
      _ = m <<< shift := by rw [Nat.shiftLeft_eq]
  have hQ23 : 2 ^ 23 ≤ Q := by
    dsimp only [Q]
    rw [Nat.le_div_iff_mul_le (Nat.two_pow_pos 23)]
    simpa [Nat.pow_add] using hmul23
  have hlog := m_log2_23 m hm23 hm24
  have hdiv := scaledNat_div_two_exact m e hm hm23 hm24 he
  dsimp only at hdiv
  have hvalQ : scaledNat Q target0 ≤ 2 ^ 160 := by
    rw [show scaledNat Q target0 = scaledNat m e / 2 from hdiv]
    omega
  have hbound := div_two_uniform_bound m e hm hm23 hm24 he hval
  unfold UnpackedFloat.div UnpackedFloat.divCore UnpackedFloat.accuracyOfFraction
  simp only [UnpackedFloat.div, twoUnpack]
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
  change Packable (UnpackedFloat.roundWithAccuracy Format.binary32 .positive Q target0
      (UnpackedFloat.accuracyOfFraction 0 (2 ^ 23))) ∧
    scaledUnpacked (UnpackedFloat.roundWithAccuracy Format.binary32 .positive Q target0
      (UnpackedFloat.accuracyOfFraction 0 (2 ^ 23))) ≤ scaledNat m e / 2 + 2 ^ 137 ∧
    scaledNat m e / 2 <
      scaledUnpacked (UnpackedFloat.roundWithAccuracy Format.binary32 .positive Q target0
        (UnpackedFloat.accuracyOfFraction 0 (2 ^ 23))) + 2 ^ 137
  have hacc : UnpackedFloat.accuracyOfFraction 0 (2 ^ 23) = .exact := by
    unfold UnpackedFloat.accuracyOfFraction
    simp
  rw [hacc]
  have hQlt : Q < 2 ^ 25 := by
    dsimp only [Q]
    have hshift_le : shift ≤ 24 := by
      by_cases heq : e = -148
      · subst e
        dsimp only [shift, target0]
        have ht : max ((-148 : Int) - 2) (-149) = -149 := by
          simp [max, show (-148 : Int) - 2 ≤ -149 by omega]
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
    exact Nat.lt_of_le_of_lt hdiv25 (by
      have := Nat.mul_le_mul_left 2 hm24
      omega)
  have hlogQ : Q.log2 ≤ 24 := by
    have := log2_lt_of_lt_pow Q 25 hQ hQlt
    omega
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
  refine ⟨roundWithAccuracy_packable Q hQ target0 htarget0_ge (Or.inl hQ23) .exact
    (by rw [show scaledNat Q target0 = scaledNat m e / 2 from hdiv]; omega), ?_⟩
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
      rw [hz]
      decide
  have hulp : 2 ^ ((target0 + ((Format.binary32.targetExponent
      (Float.Model.totalExponent Q target0) - target0).toNat : Int) + 149).toNat) ≤ 2 ^ 137 := by
    apply Nat.pow_le_pow_right (by decide : 0 < 2)
    apply Int.toNat_le.mpr
    have ht0_le : target0 ≤ -14 := by
      dsimp only [target0]
      by_cases h : e - 2 ≤ -149 <;> simp [max, h] <;> omega
    omega
  have hrw := roundWithAccuracy_scaled Q hQ target0 htarget0_ge
  dsimp only at hrw
  rw [show scaledNat Q target0 = scaledNat m e / 2 from hdiv] at hrw
  exact ⟨Nat.le_trans hrw.1 (Nat.add_le_add_left hulp _),
    Nat.lt_of_lt_of_le hrw.2 (Nat.add_le_add_left hulp _)⟩

end Tocio.Float32Pack
