/-
  TinyEXR - proof of `AddHalfUlpBound` (the last reachSearch hypothesis) from
  the discrete one-ULP rounding bounds in `Tocio/Float32RoundBound.lean`.

  Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.Aces2Gamut
import Tocio.Float32RoundBound
import Tocio.Float32Pack

namespace Tocio.AddHalfUlp

open Aces2Gamut Float32RoundBound Float32Pack Float.Model Tocio.Float32ModelOrder

set_option maxHeartbeats 800000
set_option linter.unusedSimpArgs false
set_option linter.unnecessarySimpa false
set_option linter.unusedVariables false

private theorem zero_unpack : (0 : Float32).toModel.unpack = .zero .positive := by
  have hb := Tocio.Float32ModelOrder.unpack_nonneg_eq (0 : Float32).toBits.toNat
    (by decide : (0 : Float32).toBits.toNat < 2 ^ 31)
  have hbv : BitVec.ofNat 32 (0 : Float32).toBits.toNat = (0 : Float32).toModel.toBits.toBitVec :=
    Tocio.OrderKey.bits_of_float 0
  change UnpackedFloat.unpack Format.binary32 (0 : Float32).toModel.toBits.toBitVec = _
  rw [← hbv]
  rw [hb]
  simp [show Tocio.Float32ModelOrder.fExp (0 : Float32).toBits.toNat ≠ 255 by decide,
    show Tocio.Float32ModelOrder.fMant (0 : Float32).toBits.toNat = 0 by decide,
    show Tocio.Float32ModelOrder.fExp (0 : Float32).toBits.toNat = 0 by decide]

private theorem nonNaN_of_le_zero (x : Float32) (h : 0 ≤ x) : Tocio.OrderKey.NonNaN x := by
  unfold Tocio.OrderKey.NonNaN Float32.Model.isNaN
  by_cases hx : x.toModel.unpack = UnpackedFloat.notANumber
  · have h0 : ((0 : Float32).toModel.unpack.compare x.toModel.unpack).any
        (fun o => o.isLE) = true := by
      change ((0 : Float32).toModel.unpack.compare x.toModel.unpack).any
        (fun o => o.isLE) = true at h
      exact h
    rw [zero_unpack, hx] at h0
    simp [UnpackedFloat.compare] at h0
  · simp [Float.Model.UnpackedFloat.isNaN, hx]

private theorem thousand_unpack :
    ∃ m e, ∃ hm : 0 < m, (1000 : Float32).toModel.unpack = .finite .positive m e hm := by
  have hu : (1000 : Float32).toBits.toNat < 0x80000000 := by decide
  have hb := Tocio.Float32ModelOrder.unpack_nonneg_eq (1000 : Float32).toBits.toNat hu
  have hbv : BitVec.ofNat 32 (1000 : Float32).toBits.toNat =
      (1000 : Float32).toModel.toBits.toBitVec := Tocio.OrderKey.bits_of_float 1000
  rw [hbv] at hb
  have hE255 : Tocio.Float32ModelOrder.fExp (1000 : Float32).toBits.toNat ≠ 255 := by decide
  have hE0 : Tocio.Float32ModelOrder.fExp (1000 : Float32).toBits.toNat ≠ 0 := by decide
  have hM0 : Tocio.Float32ModelOrder.fMant (1000 : Float32).toBits.toNat ≠ 0 := by decide
  have hun : (1000 : Float32).toModel.unpack =
      .finite .positive (2 ^ 23 + Tocio.Float32ModelOrder.fMant (1000 : Float32).toBits.toNat)
        ((Tocio.Float32ModelOrder.fExp (1000 : Float32).toBits.toNat : Int) - 150)
        (by omega) := by
    change UnpackedFloat.unpack Format.binary32 (1000 : Float32).toModel.toBits.toBitVec = _
    simpa [hE255, hE0, hM0] using hb
  exact ⟨_, _, _, hun⟩

private theorem zero_nonNaN : Tocio.OrderKey.NonNaN (0 : Float32) := by
  by_cases h : (0 : Float32).toModel.unpack = UnpackedFloat.notANumber
  · rw [zero_unpack] at h
    simp at h
  · unfold Tocio.OrderKey.NonNaN Float32.Model.isNaN
    simpa [Float.Model.UnpackedFloat.isNaN, h]

private theorem beq_zero_comm (x : Float32) (hn : Tocio.OrderKey.NonNaN x) :
    ((0 : Float32) == x) = (x == 0) := by
  have h1 := Tocio.OrderKey.beq_iff_not_lt (0 : Float32) x zero_nonNaN hn
  have h2 := Tocio.OrderKey.beq_iff_not_lt x (0 : Float32) hn zero_nonNaN
  cases h : ((0 : Float32) == x) <;> cases h' : (x == (0 : Float32)) <;> simp_all

private theorem pos_of_le_zero_ne (x : Float32) (h : 0 ≤ x) (hx0 : (x == 0) = false) : 0 < x := by
  have hn := nonNaN_of_le_zero x h
  have hnotgt : ¬ x < 0 := Tocio.OrderKey.not_gt_of_le_bool (0 : Float32) x zero_nonNaN hn h
  have hbeq : ((0 : Float32) == x) = false := by
    rw [beq_zero_comm x hn]
    exact hx0
  have hiff := Tocio.OrderKey.beq_iff_not_lt (0 : Float32) x zero_nonNaN hn
  by_cases hpos : 0 < x
  · exact hpos
  · have : ((0 : Float32) == x) = true := hiff.mpr ⟨hpos, hnotgt⟩
    simp [hbeq] at this

private theorem bits_lt_2_31_of_pos (x : Float32) (hpos : 0 < x) :
    x.toBits.toNat < 0x80000000 :=
  Tocio.Float32ModelOrder.sign_bit_of_lt (0 : Float32) x (by decide) hpos

private theorem unpack_pos_eq (x : Float32) (hpos : 0 < x) (hhi : x ≤ 1000) :
    ∃ m e, ∃ hm : 0 < m, x.toModel.unpack = .finite .positive m e hm ∧
      m ≤ 2 ^ 24 - 1 ∧ -149 ≤ e := by
  let u := x.toBits.toNat
  have hu : u < 0x80000000 := bits_lt_2_31_of_pos x hpos
  have hbv : BitVec.ofNat 32 u = x.toModel.toBits.toBitVec := Tocio.OrderKey.bits_of_float x
  have hux : x.toModel.unpack =
      if Tocio.Float32ModelOrder.fExp u = 255 then
        if Tocio.Float32ModelOrder.fMant u = 0 then UnpackedFloat.infinity .positive else UnpackedFloat.notANumber
      else if Tocio.Float32ModelOrder.fExp u = 0 then
        if h : Tocio.Float32ModelOrder.fMant u = 0 then UnpackedFloat.zero .positive
        else UnpackedFloat.finite .positive (Tocio.Float32ModelOrder.fMant u) (-149) (by omega)
      else
        UnpackedFloat.finite .positive (2 ^ 23 + Tocio.Float32ModelOrder.fMant u)
          ((Tocio.Float32ModelOrder.fExp u : Int) - 150) (by omega) := by
    change UnpackedFloat.unpack Format.binary32 x.toModel.toBits.toBitVec = _
    rw [← hbv]
    simpa [u] using (Tocio.Float32ModelOrder.unpack_nonneg_eq u hu)
  have hE255 : Tocio.Float32ModelOrder.fExp u ≠ 255 := by
    intro hE
    have hhi' : (x.toModel.unpack.compare (1000 : Float32).toModel.unpack).any
        (fun o => o.isLE) = true := by
      change x.toModel.le (1000 : Float32).toModel = true at hhi
      simpa [Float32.Model.le, Float32.Model.unpack, UnpackedFloat.le] using hhi
    rcases thousand_unpack with ⟨mT, eT, hmT, hT⟩
    rw [hux, hT] at hhi'
    by_cases hM0 : Tocio.Float32ModelOrder.fMant u = 0 <;>
      simp [hE, hM0, UnpackedFloat.le, UnpackedFloat.compare] at hhi'
  by_cases hE0 : Tocio.Float32ModelOrder.fExp u = 0
  · by_cases hM0 : Tocio.Float32ModelOrder.fMant u = 0
    · change (0 : Float32).toModel.unpack.lt x.toModel.unpack = true at hpos
      rw [zero_unpack, hux] at hpos
      simp [hE255, hE0, hM0, UnpackedFloat.lt, UnpackedFloat.compare] at hpos
    · have hmpos : 0 < Tocio.Float32ModelOrder.fMant u := Nat.pos_of_ne_zero hM0
      refine ⟨Tocio.Float32ModelOrder.fMant u, -149, hmpos, ?_, ?_, by omega⟩
      · simpa [hE255, hE0, hM0] using hux
      · unfold Tocio.Float32ModelOrder.fMant
        have := Nat.mod_lt u (by decide : 0 < 2 ^ 23)
        omega
  · have hmpos : 0 < 2 ^ 23 + Tocio.Float32ModelOrder.fMant u := by omega
    refine ⟨2 ^ 23 + Tocio.Float32ModelOrder.fMant u, (Tocio.Float32ModelOrder.fExp u : Int) - 150,
      hmpos, ?_, ?_, ?_⟩
    · simpa [hE255, hE0] using hux
    · unfold Tocio.Float32ModelOrder.fMant
      have := Nat.mod_lt u (by decide : 0 < 2 ^ 23)
      omega
    · have hfE : Tocio.Float32ModelOrder.fExp u < 256 := Nat.mod_lt _ (by decide)
      omega

private theorem thousand_scaled :
    ∃ m e, ∃ hm : 0 < m, (1000 : Float32).toModel.unpack = .finite .positive m e hm ∧
      scaledNat m e ≤ 2 ^ 159 := by
  rcases thousand_unpack with ⟨m, e, hm, hun⟩
  refine ⟨m, e, hm, hun, ?_⟩
  have hu : (1000 : Float32).toBits.toNat < 0x80000000 := by decide
  have hb := Tocio.Float32ModelOrder.unpack_nonneg_eq (1000 : Float32).toBits.toNat hu
  have hbv : BitVec.ofNat 32 (1000 : Float32).toBits.toNat =
      (1000 : Float32).toModel.toBits.toBitVec := Tocio.OrderKey.bits_of_float 1000
  rw [hbv] at hb
  change UnpackedFloat.unpack Format.binary32 (1000 : Float32).toModel.toBits.toBitVec = _ at hb
  have hE255 : Tocio.Float32ModelOrder.fExp (1000 : Float32).toBits.toNat ≠ 255 := by decide
  have hE0 : Tocio.Float32ModelOrder.fExp (1000 : Float32).toBits.toNat ≠ 0 := by decide
  simp [hE255, hE0] at hb
  change (1000 : Float32).toModel.unpack = _ at hb
  rw [hun] at hb
  cases hb
  unfold scaledNat
  decide

private theorem v001_scaled :
    ∃ m e, ∃ hm : 0 < m, (0.001 : Float32).toModel.unpack = .finite .positive m e hm ∧
      -149 ≤ e ∧ m ≤ 2 ^ 24 - 1 ∧ (e > -149 → 2 ^ 23 ≤ m) ∧
      4 * 2 ^ 137 ≤ scaledNat m e := by
  have hu : (0.001 : Float32).toBits.toNat < 0x80000000 := by decide
  have hb := Tocio.Float32ModelOrder.unpack_nonneg_eq (0.001 : Float32).toBits.toNat hu
  have hbv : BitVec.ofNat 32 (0.001 : Float32).toBits.toNat =
      (0.001 : Float32).toModel.toBits.toBitVec := Tocio.OrderKey.bits_of_float 0.001
  have hun : (0.001 : Float32).toModel.unpack =
      if Tocio.Float32ModelOrder.fExp (0.001 : Float32).toBits.toNat = 255 then
        if Tocio.Float32ModelOrder.fMant (0.001 : Float32).toBits.toNat = 0 then
          .infinity .positive else .notANumber
      else if Tocio.Float32ModelOrder.fExp (0.001 : Float32).toBits.toNat = 0 then
        if h : Tocio.Float32ModelOrder.fMant (0.001 : Float32).toBits.toNat = 0 then
          .zero .positive
        else .finite .positive (Tocio.Float32ModelOrder.fMant (0.001 : Float32).toBits.toNat)
          (-149) (by omega)
      else .finite .positive
        (2 ^ 23 + Tocio.Float32ModelOrder.fMant (0.001 : Float32).toBits.toNat)
        ((Tocio.Float32ModelOrder.fExp (0.001 : Float32).toBits.toNat : Int) - 150)
        (by have := Nat.mod_lt (0.001 : Float32).toBits.toNat (by decide : 0 < 2^23); omega) := by
    change UnpackedFloat.unpack Format.binary32 (0.001 : Float32).toModel.toBits.toBitVec = _
    rw [← hbv]
    exact hb
  have hE255 : Tocio.Float32ModelOrder.fExp (0.001 : Float32).toBits.toNat ≠ 255 := by decide
  have hE0 : Tocio.Float32ModelOrder.fExp (0.001 : Float32).toBits.toNat ≠ 0 := by decide
  rw [hun]
  simp only [hE255, hE0, ↓reduceIte]
  have hMlt : Tocio.Float32ModelOrder.fMant (0.001 : Float32).toBits.toNat < 2 ^ 23 := by
    unfold Tocio.Float32ModelOrder.fMant
    exact Nat.mod_lt _ (by decide : 0 < 2 ^ 23)
  have hElt : Tocio.Float32ModelOrder.fExp (0.001 : Float32).toBits.toNat < 256 := by
    unfold Tocio.Float32ModelOrder.fExp
    exact Nat.mod_lt _ (by decide : 0 < 256)
  refine ⟨2 ^ 23 + Tocio.Float32ModelOrder.fMant (0.001 : Float32).toBits.toNat,
    (Tocio.Float32ModelOrder.fExp (0.001 : Float32).toBits.toNat : Int) - 150,
    by omega, rfl, ?_, ?_, ?_, ?_⟩
  · have hEpos : 0 < Tocio.Float32ModelOrder.fExp (0.001 : Float32).toBits.toNat := by decide
    omega
  · omega
  · intro _; omega
  · decide

private theorem unpack_nonneg_forms (x : Float32) (h : 0 ≤ x) :
    (∃ s, x.toModel.unpack = .zero s) ∨
    (∃ m e, ∃ hm : 0 < m, x.toModel.unpack = .finite .positive m e hm ∧
      -149 ≤ e ∧ m ≤ 2 ^ 24 - 1 ∧ (e > -149 → 2 ^ 23 ≤ m)) ∨
    x.toModel.unpack = .infinity .positive := by
  let u := x.toBits.toNat
  have hu32 : u < 2 ^ 32 := by dsimp only [u]; exact UInt32.toNat_lt x.toBits
  have hbv : BitVec.ofNat 32 u = x.toModel.toBits.toBitVec := Tocio.OrderKey.bits_of_float x
  have h0 : ((0 : Float32).toModel.unpack.compare x.toModel.unpack).any
      (fun o => o.isLE) = true := by
    change (0 : Float32).toModel.le x.toModel = true at h
    simpa [Float32.Model.le, UnpackedFloat.le] using h
  by_cases hsign : u < 2 ^ 31
  · have hux : x.toModel.unpack =
      if Tocio.Float32ModelOrder.fExp u = 255 then
        if Tocio.Float32ModelOrder.fMant u = 0 then .infinity .positive else .notANumber
      else if Tocio.Float32ModelOrder.fExp u = 0 then
        if h : Tocio.Float32ModelOrder.fMant u = 0 then .zero .positive
        else .finite .positive (Tocio.Float32ModelOrder.fMant u) (-149) (by omega)
      else
        .finite .positive (2 ^ 23 + Tocio.Float32ModelOrder.fMant u)
          ((Tocio.Float32ModelOrder.fExp u : Int) - 150) (by omega) := by
      change UnpackedFloat.unpack Format.binary32 x.toModel.toBits.toBitVec = _
      rw [← hbv]
      exact Tocio.Float32ModelOrder.unpack_nonneg_eq u hsign
    by_cases hE255 : Tocio.Float32ModelOrder.fExp u = 255
    · by_cases hM0 : Tocio.Float32ModelOrder.fMant u = 0
      · exact Or.inr (Or.inr (by simpa [hux, hE255, hM0]))
      · rw [zero_unpack, hux] at h0
        simp [hE255, hM0, UnpackedFloat.compare] at h0
    · by_cases hE0 : Tocio.Float32ModelOrder.fExp u = 0
      · by_cases hM0 : Tocio.Float32ModelOrder.fMant u = 0
        · left
          exact ⟨.positive, by simpa [hux, hE255, hE0, hM0]⟩
        · right; left
          have hMlt : Tocio.Float32ModelOrder.fMant u < 2 ^ 23 :=
            Nat.mod_lt u (by decide : 0 < 2 ^ 23)
          refine ⟨Tocio.Float32ModelOrder.fMant u, -149, by omega, ?_, by omega, by omega, ?_⟩
          · simpa [hux, hE255, hE0, hM0]
          · intro hgt; omega
      · right; left
        have hMlt : Tocio.Float32ModelOrder.fMant u < 2 ^ 23 :=
          Nat.mod_lt u (by decide : 0 < 2 ^ 23)
        have hElt : Tocio.Float32ModelOrder.fExp u < 256 := by
          unfold Tocio.Float32ModelOrder.fExp
          exact Nat.mod_lt (u >>> 23) (by decide : 0 < 256)
        refine ⟨2 ^ 23 + Tocio.Float32ModelOrder.fMant u,
          (Tocio.Float32ModelOrder.fExp u : Int) - 150, by omega, ?_, by omega, by omega, ?_⟩
        · simpa [hux, hE255, hE0]
        · intro hgt; omega
  · have hux : x.toModel.unpack =
      if Tocio.Float32ModelOrder.fExp u = 255 then
        if Tocio.Float32ModelOrder.fMant u = 0 then .infinity .negative else .notANumber
      else if Tocio.Float32ModelOrder.fExp u = 0 then
        if h : Tocio.Float32ModelOrder.fMant u = 0 then .zero .negative
        else .finite .negative (Tocio.Float32ModelOrder.fMant u) (-149) (by omega)
      else
        .finite .negative (2 ^ 23 + Tocio.Float32ModelOrder.fMant u)
          ((Tocio.Float32ModelOrder.fExp u : Int) - 150) (by omega) := by
      change UnpackedFloat.unpack Format.binary32 x.toModel.toBits.toBitVec = _
      rw [← hbv]
      exact Tocio.Float32ModelOrder.unpack_neg_eq u (by omega) hu32
    by_cases hE255 : Tocio.Float32ModelOrder.fExp u = 255
    · rw [zero_unpack, hux] at h0
      by_cases hM0 : Tocio.Float32ModelOrder.fMant u = 0 <;>
        simp [hE255, hM0, UnpackedFloat.compare] at h0
    · by_cases hE0 : Tocio.Float32ModelOrder.fExp u = 0
      · by_cases hM0 : Tocio.Float32ModelOrder.fMant u = 0
        · left
          exact ⟨.negative, by simpa [hux, hE255, hE0, hM0]⟩
        · rw [hux] at h0
          simp [hE255, hE0, hM0, UnpackedFloat.le, UnpackedFloat.compare, zero_unpack] at h0
      · rw [zero_unpack, hux] at h0
        simp [hE255, hE0, UnpackedFloat.compare] at h0

private def M1000 : Nat := 2 ^ 23 + Tocio.Float32ModelOrder.fMant (1000 : Float32).toBits.toNat
private def E1000 : Int := (Tocio.Float32ModelOrder.fExp (1000 : Float32).toBits.toNat : Int) - 150
private theorem M1000_pos : 0 < M1000 := by unfold M1000 Tocio.Float32ModelOrder.fMant; decide
private theorem canon1000 : canonNonneg (.finite .positive M1000 E1000 M1000_pos) := by
  unfold canonNonneg M1000 E1000 Tocio.Float32ModelOrder.fExp Tocio.Float32ModelOrder.fMant
  decide
private theorem scaled1000 : scaledNat M1000 E1000 + 2 ^ 139 ≤ 2 ^ 159 := by
  unfold scaledNat M1000 E1000 Tocio.Float32ModelOrder.fExp Tocio.Float32ModelOrder.fMant
  decide
private theorem unpack1000 :
    (1000 : Float32).toModel.unpack = .finite .positive M1000 E1000 M1000_pos := by
  have hu : (1000 : Float32).toBits.toNat < 0x80000000 := by decide
  have hb := Tocio.Float32ModelOrder.unpack_nonneg_eq (1000 : Float32).toBits.toNat hu
  have hbv : BitVec.ofNat 32 (1000 : Float32).toBits.toNat =
      (1000 : Float32).toModel.toBits.toBitVec := Tocio.OrderKey.bits_of_float 1000
  rw [hbv] at hb
  change UnpackedFloat.unpack Format.binary32 (1000 : Float32).toModel.toBits.toBitVec = _
  rw [hb]
  have hE255 : Tocio.Float32ModelOrder.fExp (1000 : Float32).toBits.toNat ≠ 255 := by decide
  have hE0 : Tocio.Float32ModelOrder.fExp (1000 : Float32).toBits.toNat ≠ 0 := by decide
  simp only [hE255, hE0, ↓reduceIte]
  rfl

private theorem unpack_le_thousand (x : Float32) (hlo : 0 ≤ x) (hhi : x ≤ 1000) :
    (∃ s, x.toModel.unpack = .zero s) ∨
    (∃ m e, ∃ hm : 0 < m, x.toModel.unpack = .finite .positive m e hm ∧
      -149 ≤ e ∧ m ≤ 2 ^ 24 - 1 ∧ (e > -149 → 2 ^ 23 ≤ m) ∧
      scaledNat m e + 2 ^ 139 ≤ 2 ^ 159) := by
  rcases unpack_nonneg_forms x hlo with hz | hf | hinf
  · exact Or.inl hz
  · rcases hf with ⟨m, e, hm, hun, he, hm24, hnorm⟩
    right
    refine ⟨m, e, hm, hun, he, hm24, hnorm, ?_⟩
    have hnle : ¬ (1000 : Float32) < x := by
      have hxn := nonNaN_of_le_zero x hlo
      have hlt := Tocio.OrderKey.not_gt_of_le_bool x 1000 hxn
        Tocio.OrderKey.nonNaN_thousand hhi
      intro h
      exact hlt h
    have hcmp : ¬ ((1000 : Float32).toModel.unpack.lt x.toModel.unpack = true) := by
      change ¬ (1000 : Float32) < x
      exact hnle
    rw [unpack1000, hun] at hcmp
    have hcan : canonNonneg (.finite .positive m e hm) := by
      dsimp [canonNonneg]
      exact ⟨he, hm24, hnorm⟩
    have hiff := scaledUnpacked_lt_iff (.finite .positive M1000 E1000 M1000_pos)
      (.finite .positive m e hm) canon1000 hcan
    have hnot : ¬ scaledNat M1000 E1000 < scaledNat m e := by
      intro hlt
      exact hcmp (hiff.mpr hlt)
    dsimp [scaledNat] at hnot ⊢
    have hs := scaled1000
    dsimp [scaledNat] at hs ⊢
    omega
  · exfalso
    have hcmp : ((.infinity .positive : UnpackedFloat).compare
        (1000 : Float32).toModel.unpack).any (fun o => o.isLE) = true := by
      have h' : x ≤ (1000 : Float32) := hhi
      change x.toModel.le (1000 : Float32).toModel = true at h'
      simpa [hinf, Float32.Model.le, UnpackedFloat.le] using h'
    rw [unpack1000] at hcmp
    simp [UnpackedFloat.compare] at hcmp

private def NonPosUnpack (u : UnpackedFloat) : Prop :=
  match u with
  | .zero _ => True
  | .finite .negative _ _ _ => True
  | .infinity .negative => True
  | .notANumber => True
  | .finite .positive _ _ _ => False
  | .infinity .positive => False

private theorem neg_sign_pos : -(.positive : UnpackedFloat.Sign) = .negative := rfl
private theorem neg_sign_neg : -(.negative : UnpackedFloat.Sign) = .positive := rfl

private theorem round_neg_nonpos (M : Nat) (e : Int) :
    NonPosUnpack (UnpackedFloat.round Format.binary32 .negative M e) := by
  unfold UnpackedFloat.round UnpackedFloat.roundWithAccuracy
    UnpackedFloat.shiftToTargetExponent UnpackedFloat.shiftToExponent
  dsimp only
  split <;> simp [NonPosUnpack]

private theorem normalize_nonpos (z : Int) (e : Int) (hz : z ≤ 0) :
    NonPosUnpack (UnpackedFloat.normalize Format.binary32 z e .positive) := by
  unfold UnpackedFloat.normalize
  have hcmp : compare z 0 = if z < 0 then Ordering.lt else Ordering.eq := by
    rw [Int.compare_eq_ite_lt]
    by_cases h : z < 0 <;> simp [h] <;> omega
  rw [hcmp]
  by_cases hlt : z < 0
  · simp only [hlt, ↓reduceIte]
    exact round_neg_nonpos _ _
  · simp only [hlt, ↓reduceIte]
    have : z = 0 := by omega
    subst z
    simp [NonPosUnpack]

private theorem sub_nonpos_of_up (lo up : UnpackedFloat)
    (hlo : (∃ s, lo = .zero s) ∨
      (∃ m e, ∃ hm : 0 < m, lo = .finite .positive m e hm ∧
        -149 ≤ e ∧ m ≤ 2 ^ 24 - 1 ∧ (e > -149 → 2 ^ 23 ≤ m)) ∨
      lo = .infinity .positive)
    (hup : NonPosUnpack up) :
    NonPosUnpack (UnpackedFloat.sub Format.binary32 up lo) := by
  rcases hlo with ⟨s, rfl⟩ | hf | rfl
  · cases s <;> cases up with
    | notANumber => simp [UnpackedFloat.sub, NonPosUnpack]
    | infinity s' =>
      cases s' <;> simp [UnpackedFloat.sub, NonPosUnpack, neg_sign_pos, neg_sign_neg] at hup ⊢
    | zero s' =>
      cases s' <;> simp [UnpackedFloat.sub, NonPosUnpack, neg_sign_pos, neg_sign_neg] at hup ⊢
    | finite s' m e hp =>
      cases s' <;> simp [UnpackedFloat.sub, NonPosUnpack, neg_sign_pos, neg_sign_neg] at hup ⊢
  · rcases hf with ⟨ml, el, hml, hlo_eq, hel, hml24, hnorm⟩
    subst lo
    cases up with
    | notANumber => simp [UnpackedFloat.sub, NonPosUnpack]
    | infinity s =>
      cases s <;> simp [UnpackedFloat.sub, NonPosUnpack, neg_sign_pos, neg_sign_neg] at hup ⊢
    | zero s =>
      cases s <;> simp [UnpackedFloat.sub, NonPosUnpack]
    | finite s mu eu hmu =>
      cases s with
      | positive => simp [NonPosUnpack] at hup
      | negative =>
        simp only [UnpackedFloat.sub]
        unfold UnpackedFloat.normalize
        have hcmp : compare
            (UnpackedFloat.Sign.negative.apply
                ((UnpackedFloat.decreaseExponent mu eu (min eu el)).fst : Int) -
              UnpackedFloat.Sign.positive.apply
                ((UnpackedFloat.decreaseExponent ml el (min eu el)).fst : Int)) 0 = Ordering.lt := by
          rw [Int.compare_eq_ite_lt]
          have h1 : 0 ≤ (UnpackedFloat.decreaseExponent mu eu (min eu el)).fst := Nat.zero_le _
          have h2 : 0 < (UnpackedFloat.decreaseExponent ml el (min eu el)).fst := by
            change 0 < ml <<< ((el - min eu el).toNat)
            rw [Nat.shiftLeft_eq]
            exact Nat.mul_pos hml (Nat.two_pow_pos _)
          simp [UnpackedFloat.Sign.apply, show
            (-(((UnpackedFloat.decreaseExponent mu eu (min eu el)).fst : Nat) : Int) -
              ((UnpackedFloat.decreaseExponent ml el (min eu el)).fst : Int)) < 0 by omega]
        rw [hcmp]
        simp only [↓reduceIte]
        exact round_neg_nonpos _ _
  · cases up with
    | notANumber => simp [UnpackedFloat.sub, NonPosUnpack]
    | infinity s =>
      cases s <;> simp [UnpackedFloat.sub, NonPosUnpack, neg_sign_pos, neg_sign_neg] at hup ⊢
    | zero s =>
      cases s <;> simp [UnpackedFloat.sub, NonPosUnpack]
    | finite s m e hp =>
      cases s <;> simp [UnpackedFloat.sub, NonPosUnpack, neg_sign_pos, neg_sign_neg] at hup ⊢

private theorem msb_packComponents_neg (ex : BitVec 8) (ma : BitVec 23) :
    (UnpackedFloat.packComponents Format.binary32 (.negative : UnpackedFloat.Sign) ex ma).msb = true := by
  unfold UnpackedFloat.packComponents
  rw [BitVec.msb, BitVec.getMsbD_append, BitVec.getMsbD_append]
  simp [UnpackedFloat.Sign.toBitVec]

private theorem bits_packComponents_neg (ex : BitVec 8) (ma : BitVec 23) :
    2 ^ 31 ≤ (UnpackedFloat.packComponents Format.binary32 (.negative : UnpackedFloat.Sign) ex ma).toNat := by
  have := BitVec.le_toNat_of_msb_true
    (x := UnpackedFloat.packComponents Format.binary32 (.negative : UnpackedFloat.Sign) ex ma)
    (by simpa using msb_packComponents_neg ex ma)
  simpa [Format.numBits, Format.binary32] using this

private theorem bits_packedInfinity_neg :
    2 ^ 31 ≤ (UnpackedFloat.packedInfinity Format.binary32 (.negative : UnpackedFloat.Sign)).toNat := by
  unfold UnpackedFloat.packedInfinity
  change 2 ^ 31 ≤ (UnpackedFloat.packComponents Format.binary32 .negative (-1#8) 0#23).toNat
  exact bits_packComponents_neg _ _

private theorem bits_packedZero_neg :
    2 ^ 31 ≤ (UnpackedFloat.packedZero Format.binary32 (.negative : UnpackedFloat.Sign)).toNat := by
  unfold UnpackedFloat.packedZero
  change 2 ^ 31 ≤ (UnpackedFloat.packComponents Format.binary32 .negative 0#8 0#23).toNat
  exact bits_packComponents_neg _ _

private theorem bits_pack_finite_neg (m : Nat) (e : Int) (hp : 0 < m) :
    2 ^ 31 ≤ (UnpackedFloat.pack Format.binary32 (.finite .negative m e hp)).toNat := by
  unfold UnpackedFloat.pack
  dsimp only
  split
  · exact bits_packedInfinity_neg
  · split <;> exact bits_packComponents_neg _ _

private theorem bits_pack_nonpos (u : UnpackedFloat) (h : NonPosUnpack u)
    (hnan : u ≠ .notANumber) :
    u = .zero .positive ∨ 2 ^ 31 ≤ (Float32.Model.pack u).toBits.toNat := by
  unfold Float32.Model.pack
  rw [UInt32.toNat_ofBitVec]
  cases u with
  | notANumber => exact False.elim (hnan rfl)
  | infinity s =>
    cases s with
    | positive => simp [NonPosUnpack] at h
    | negative =>
      right
      unfold UnpackedFloat.pack
      exact bits_packedInfinity_neg
  | zero s =>
    cases s with
    | positive => exact Or.inl rfl
    | negative =>
      right
      unfold UnpackedFloat.pack
      exact bits_packedZero_neg
  | finite s m e hp =>
    cases s with
    | positive => simp [NonPosUnpack] at h
    | negative => exact Or.inr (bits_pack_finite_neg m e hp)
private theorem pack_nan_isNaN :
    (Float32.Model.pack UnpackedFloat.notANumber).unpack.isNaN = true := by
  decide

private theorem not_lt_of_sub_nonpos (lower upper : Float32)
    (hgap : (0.001 : Float32) < upper - lower)
    (u_sub : UnpackedFloat) (hsub_eq : (upper - lower).toModel = Float32.Model.pack u_sub)
    (hsub_nonpos : NonPosUnpack u_sub) : False := by
  have hnanV := Tocio.OrderKey.nonNaN_of_lt_right (0.001 : Float32) (upper - lower) hgap
  by_cases hnan : u_sub = .notANumber
  · have hnanP : (upper - lower).toModel.unpack.isNaN = true := by
      rw [hsub_eq, hnan]
      exact pack_nan_isNaN
    unfold Tocio.OrderKey.NonNaN Float32.Model.isNaN at hnanV
    exact hnanV hnanP
  · have hkeyV : Tocio.OrderKey.orderKey (upper - lower) ≤ 0 := by
      rcases bits_pack_nonpos u_sub hsub_nonpos hnan with hzero | hbits
      · have hbits0 : (upper - lower).toBits.toNat = 0 := by
          change (upper - lower).toModel.toBits.toNat = 0
          rw [hsub_eq, hzero]
          decide
        unfold Tocio.OrderKey.orderKey Tocio.OrderKey.magOf
        simp [hbits0]
      · have hbits' : 2 ^ 31 ≤ (upper - lower).toBits.toNat := by
          change 2 ^ 31 ≤ (upper - lower).toModel.toBits.toNat
          rw [hsub_eq]
          exact hbits
        unfold Tocio.OrderKey.orderKey Tocio.OrderKey.magOf
        have hnot : ¬ (upper - lower).toBits.toNat < 2 ^ 31 := by omega
        simp [hnot]
        omega
    have hkey001 : 0 < Tocio.OrderKey.orderKey (0.001 : Float32) := by
      unfold Tocio.OrderKey.orderKey Tocio.OrderKey.magOf
      have hu : (0.001 : Float32).toBits.toNat < 2 ^ 31 := by decide
      have hm : (0.001 : Float32).toBits.toNat % 2 ^ 31 ≠ 0 := by decide
      simp [hu, hm]
      decide
    have hiff := Tocio.OrderKey.lt_iff_orderKey (0.001 : Float32) (upper - lower)
      (Tocio.OrderKey.nonNaN_of_lt_left _ _ hgap) hnanV
    have := hiff.mp hgap
    omega

private theorem not_lt_of_nonpos_sub (lower upper : Float32) (hlo : 0 ≤ lower)
    (hup : NonPosUnpack upper.toModel.unpack) :
    ¬ (0.001 : Float32) < upper - lower := by
  intro hgap
  let u_sub := UnpackedFloat.sub Format.binary32 upper.toModel.unpack lower.toModel.unpack
  have hsub_nonpos : NonPosUnpack u_sub :=
    sub_nonpos_of_up lower.toModel.unpack upper.toModel.unpack (unpack_nonneg_forms lower hlo) hup
  exact not_lt_of_sub_nonpos lower upper hgap u_sub rfl hsub_nonpos

private theorem nonNaN_of_unpack_nonNaN (x : Float32) (h : x.toModel.unpack.isNaN = false) :
    Tocio.OrderKey.NonNaN x := by
  unfold Tocio.OrderKey.NonNaN Float32.Model.isNaN
  intro hn
  rw [h] at hn
  contradiction

private theorem upper_nonneg_of_gap (lower upper : Float32) (hlo : 0 ≤ lower)
    (hhi : upper ≤ 1000) (hgap : (0.001 : Float32) < upper - lower) : 0 ≤ upper := by
  by_cases hbsign : upper.toBits.toNat < 2 ^ 31
  · have hb : upper.toModel.unpack =
      if Tocio.Float32ModelOrder.fExp upper.toBits.toNat = 255 then
        if Tocio.Float32ModelOrder.fMant upper.toBits.toNat = 0 then .infinity .positive
        else .notANumber
      else if Tocio.Float32ModelOrder.fExp upper.toBits.toNat = 0 then
        if h : Tocio.Float32ModelOrder.fMant upper.toBits.toNat = 0 then .zero .positive
        else .finite .positive (Tocio.Float32ModelOrder.fMant upper.toBits.toNat) (-149) (by omega)
      else .finite .positive
        (2 ^ 23 + Tocio.Float32ModelOrder.fMant upper.toBits.toNat)
        ((Tocio.Float32ModelOrder.fExp upper.toBits.toNat : Int) - 150) (by omega) := by
      have h0 := Tocio.Float32ModelOrder.unpack_nonneg_eq upper.toBits.toNat hbsign
      have hbv : BitVec.ofNat 32 upper.toBits.toNat = upper.toModel.toBits.toBitVec :=
        Tocio.OrderKey.bits_of_float upper
      rw [hbv] at h0
      change upper.toModel.unpack = _
      exact h0
    have hn : Tocio.OrderKey.NonNaN upper := by
      by_cases hE255 : Tocio.Float32ModelOrder.fExp upper.toBits.toNat = 255
      · by_cases hM0 : Tocio.Float32ModelOrder.fMant upper.toBits.toNat = 0
        · exact nonNaN_of_unpack_nonNaN upper (by
            rw [hb]
            simp [hE255, hM0, UnpackedFloat.isNaN])
        · have hnanV : ¬ Tocio.OrderKey.NonNaN (upper - lower) := by
            intro hnv
            have hsub : (upper - lower).toModel.unpack.isNaN = true := by
              change (Float32.Model.pack
                (UnpackedFloat.sub Format.binary32 upper.toModel.unpack lower.toModel.unpack)).unpack.isNaN = true
              rw [hb]
              simp [hE255, hM0, UnpackedFloat.sub]
              exact pack_nan_isNaN
            unfold Tocio.OrderKey.NonNaN Float32.Model.isNaN at hnv
            exact hnv hsub
          exact False.elim (hnanV (Tocio.OrderKey.nonNaN_of_lt_right _ _ hgap))
      · have hnotnan : upper.toModel.unpack ≠ .notANumber := by
          by_cases hE0 : Tocio.Float32ModelOrder.fExp upper.toBits.toNat = 0 <;>
          by_cases hM0 : Tocio.Float32ModelOrder.fMant upper.toBits.toNat = 0 <;>
            simp [hb, hE255, hE0, hM0]
        exact nonNaN_of_unpack_nonNaN upper (by
          cases hu : upper.toModel.unpack <;>
            simp [Float32.Model.isNaN, Float.Model.UnpackedFloat.isNaN, hu] at hnotnan ⊢)
    apply Tocio.OrderKey.le_bool_of_not_gt 0 upper zero_nonNaN hn
    intro hlt0
    have hkey := (Tocio.OrderKey.lt_iff_orderKey upper 0 hn zero_nonNaN).mp hlt0
    have hkey0 : Tocio.OrderKey.orderKey (0 : Float32) = 0 := by
      unfold Tocio.OrderKey.orderKey Tocio.OrderKey.magOf
      decide
    have hkeyu : Tocio.OrderKey.orderKey upper = (upper.toBits.toNat : Int) := by
      unfold Tocio.OrderKey.orderKey Tocio.OrderKey.magOf
      simp [hbsign, Nat.mod_eq_of_lt hbsign]
    rw [hkey0, hkeyu] at hkey
    omega
  · have hu32 : upper.toBits.toNat < 2 ^ 32 := UInt32.toNat_lt upper.toBits
    have hux : upper.toModel.unpack =
      if Tocio.Float32ModelOrder.fExp upper.toBits.toNat = 255 then
        if Tocio.Float32ModelOrder.fMant upper.toBits.toNat = 0 then .infinity .negative
        else .notANumber
      else if Tocio.Float32ModelOrder.fExp upper.toBits.toNat = 0 then
        if h : Tocio.Float32ModelOrder.fMant upper.toBits.toNat = 0 then .zero .negative
        else .finite .negative (Tocio.Float32ModelOrder.fMant upper.toBits.toNat) (-149) (by omega)
      else .finite .negative
        (2 ^ 23 + Tocio.Float32ModelOrder.fMant upper.toBits.toNat)
        ((Tocio.Float32ModelOrder.fExp upper.toBits.toNat : Int) - 150) (by omega) := by
      have h0 := Tocio.Float32ModelOrder.unpack_neg_eq upper.toBits.toNat (by omega) hu32
      have hbv : BitVec.ofNat 32 upper.toBits.toNat = upper.toModel.toBits.toBitVec :=
        Tocio.OrderKey.bits_of_float upper
      rw [hbv] at h0
      change upper.toModel.unpack = _
      exact h0
    have hupnp : NonPosUnpack upper.toModel.unpack := by
      rw [hux]
      unfold NonPosUnpack
      by_cases hE255 : Tocio.Float32ModelOrder.fExp upper.toBits.toNat = 255 <;>
      by_cases hE0 : Tocio.Float32ModelOrder.fExp upper.toBits.toNat = 0 <;>
      by_cases hM0 : Tocio.Float32ModelOrder.fMant upper.toBits.toNat = 0 <;>
        simp [hE255, hE0, hM0]
    exact False.elim (not_lt_of_nonpos_sub lower upper hlo hupnp hgap)

private theorem canonNonneg_of_Packable (u : UnpackedFloat) (hp : Packable u) :
    canonNonneg u := by
  cases u with
  | notANumber => simp [Packable] at hp
  | infinity s => cases s <;> simp [Packable] at hp
  | zero s =>
    cases s with
    | negative => simp [Packable] at hp
    | positive => simp [canonNonneg]
  | finite s m e hm =>
    cases s with
    | negative => simp [Packable] at hp
    | positive =>
      rcases hp with ⟨he1, _he2, hm24, hnorm⟩
      exact ⟨he1, hm24, hnorm⟩

private theorem sub_nonpos_of_scaled_le (ml mu : Nat) (el eu : Int)
    (hml : 0 < ml) (hmu : 0 < mu) (hel : -149 ≤ el) (heu : -149 ≤ eu)
    (hle : scaledNat mu eu ≤ scaledNat ml el) :
    NonPosUnpack (UnpackedFloat.sub Format.binary32
      (.finite .positive mu eu hmu) (.finite .positive ml el hml)) := by
  let se := min eu el
  let D1 := ml <<< ((el - se).toNat)
  let D2 := mu <<< ((eu - se).toNat)
  have hse : -149 ≤ se := by by_cases h : eu ≤ el <;> simp [se, min, h] <;> omega
  have hse1 : se ≤ el := by by_cases h : eu ≤ el <;> simp [se, min, h] <;> omega
  have hse2 : se ≤ eu := by by_cases h : eu ≤ el <;> simp [se, min, h] <;> omega
  have ha1 : scaledNat D1 se = scaledNat ml el := align_scaled ml el se hel hse hse1
  have ha2 : scaledNat D2 se = scaledNat mu eu := align_scaled mu eu se heu hse hse2
  have ha1' : D1 * 2 ^ ((se + 149).toNat) = ml * 2 ^ ((el + 149).toNat) := by
    simpa [D1, scaledNat] using ha1
  have ha2' : D2 * 2 ^ ((se + 149).toNat) = mu * 2 ^ ((eu + 149).toNat) := by
    simpa [D2, scaledNat] using ha2
  have hDle : D2 ≤ D1 := by
    unfold scaledNat at hle
    have : D2 * 2 ^ ((se + 149).toNat) ≤ D1 * 2 ^ ((se + 149).toNat) := by omega
    exact Nat.le_of_mul_le_mul_right this (Nat.two_pow_pos _)
  have hm1 : UnpackedFloat.decreaseExponent ml el se = (D1, se) := by
    dsimp only [D1]
    unfold UnpackedFloat.decreaseExponent
    have hshift : (el - se).toNat = el - se := Int.toNat_of_nonneg (by omega)
    simp [hshift]
    omega
  have hm2 : UnpackedFloat.decreaseExponent mu eu se = (D2, se) := by
    dsimp only [D2]
    unfold UnpackedFloat.decreaseExponent
    have hshift : (eu - se).toNat = eu - se := Int.toNat_of_nonneg (by omega)
    simp [hshift]
    omega
  simp only [UnpackedFloat.sub]
  rw [hm1, hm2]
  unfold UnpackedFloat.normalize
  simp only [Prod.fst, Prod.snd, UnpackedFloat.Sign.apply]
  have hcmp : compare ((D2 : Int) - (D1 : Int)) 0 =
      if ((D2 : Int) - (D1 : Int)) < 0 then Ordering.lt else Ordering.eq := by
    rw [Int.compare_eq_ite_lt]
    have hnonpos : (D2 : Int) - (D1 : Int) ≤ 0 := by
      have : (D2 : Int) ≤ (D1 : Int) := Int.ofNat_le.mpr hDle
      omega
    by_cases hlt : (D2 : Int) - (D1 : Int) < 0
    · simp [hlt]
    · have : (D2 : Int) - (D1 : Int) = 0 := by omega
      simp [hlt, this]
  rw [hcmp]
  by_cases hlt : (D2 : Int) - (D1 : Int) < 0
  · simp only [hlt, ↓reduceIte]
    unfold UnpackedFloat.round
    exact round_neg_nonpos _ _
  · simp only [hlt, ↓reduceIte]
    simp [NonPosUnpack]

private theorem midpoint_strict_of_scaled (L U D A S E V : Nat) (_hE : 0 < E)
    (hV : 4 * E ≤ V) (hDlo : V < D) (hDhi : D ≤ (U - L) + E)
    (hAlo : A ≤ L + U + E) (hAhi : L + U < A + E)
    (hSlo : A / 2 < S + E) (hShi : S ≤ A / 2 + E) :
    L < S ∧ S < U := by
  have hgap : 3 * E < U - L := by omega
  have hAdiv : L + E + 1 ≤ A / 2 := by omega
  exact ⟨by omega, by omega⟩


private theorem add_packable_bound (m1 m2 : Nat) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (e1 e2 : Int) (he1 : -149 ≤ e1) (he2 : -149 ≤ e2)
    (hval : scaledNat m1 e1 + scaledNat m2 e2 ≤ 2 ^ 160) :
    Packable (UnpackedFloat.add Format.binary32
      (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2)) ∧
    scaledUnpacked (UnpackedFloat.add Format.binary32
      (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2)) ≤
        scaledNat m1 e1 + scaledNat m2 e2 + 2 ^ 137 ∧
    scaledNat m1 e1 + scaledNat m2 e2 <
      scaledUnpacked (UnpackedFloat.add Format.binary32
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
  have hp := round_packable M hM0 se hse (by rw [hexact]; omega)
  have hb := round_uniform_bound M hM0 se hse (by rw [hexact]; exact hval)
  dsimp only at hb
  rw [hexact] at hb
  have hadd_eq : UnpackedFloat.add Format.binary32
      (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2) =
      UnpackedFloat.round Format.binary32 .positive M se := by
    unfold UnpackedFloat.add UnpackedFloat.normalize
    dsimp only
    have hshift1 : (UnpackedFloat.decreaseExponent m1 e1 se).1 =
        m1 <<< ((e1 - se).toNat) := by
      unfold UnpackedFloat.decreaseExponent
      rfl
    have hshift2 : (UnpackedFloat.decreaseExponent m2 e2 se).1 =
        m2 <<< ((e2 - se).toNat) := by
      unfold UnpackedFloat.decreaseExponent
      rfl
    rw [hshift1, hshift2, show min e1 e2 = se from rfl]
    simp only [UnpackedFloat.Sign.apply]
    have hcast : ((↑(m1 <<< ((e1 - se).toNat)) : Int) +
        (↑(m2 <<< ((e2 - se).toNat)) : Int)) = (↑M : Int) := by simp [M]
    rw [hcast]
    have hpos : compare (↑M : Int) 0 = Ordering.gt := by
      rw [Int.compare_eq_ite_lt]
      have hnlt : ¬ (↑M : Int) < 0 := by have := Int.natCast_nonneg M; omega
      have hgt : (0 : Int) < (↑M : Int) := Int.natCast_pos.mpr hM0
      simp [hnlt, hgt, show M ≠ 0 by omega]
    rw [hpos]
    simp only [↓reduceIte]
    simp
  rw [hadd_eq]
  exact ⟨hp, hb⟩

private theorem sub_packable_bound (m1 m2 : Nat) (hm1 : 0 < m1) (hm2 : 0 < m2)
    (e1 e2 : Int) (he1 : -149 ≤ e1) (he2 : -149 ≤ e2)
    (hlt : scaledNat m2 e2 < scaledNat m1 e1)
    (hval : scaledNat m1 e1 ≤ 2 ^ 160) :
    Packable (UnpackedFloat.sub Format.binary32
      (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2)) ∧
    scaledUnpacked (UnpackedFloat.sub Format.binary32
      (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2)) ≤
        (scaledNat m1 e1 - scaledNat m2 e2) + 2 ^ 137 ∧
    (scaledNat m1 e1 - scaledNat m2 e2) <
      scaledUnpacked (UnpackedFloat.sub Format.binary32
        (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2)) + 2 ^ 137 := by
  let se := min e1 e2
  let D1 := m1 <<< ((e1 - se).toNat)
  let D2 := m2 <<< ((e2 - se).toNat)
  have hse : -149 ≤ se := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have hse1 : se ≤ e1 := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have hse2 : se ≤ e2 := by by_cases h : e1 ≤ e2 <;> simp [se, min, h] <;> omega
  have ha1 : scaledNat D1 se = scaledNat m1 e1 := align_scaled m1 e1 se he1 hse hse1
  have ha2 : scaledNat D2 se = scaledNat m2 e2 := align_scaled m2 e2 se he2 hse hse2
  have ha1' : D1 * 2 ^ ((se + 149).toNat) = m1 * 2 ^ ((e1 + 149).toNat) := by
    simpa [D1, scaledNat] using ha1
  have ha2' : D2 * 2 ^ ((se + 149).toNat) = m2 * 2 ^ ((e2 + 149).toNat) := by
    simpa [D2, scaledNat] using ha2
  have hDlt : D2 < D1 := by
    have hlt' : m2 * 2 ^ ((e2 + 149).toNat) < m1 * 2 ^ ((e1 + 149).toNat) := by
      simpa [scaledNat] using hlt
    have : D2 * 2 ^ ((se + 149).toNat) < D1 * 2 ^ ((se + 149).toNat) := by omega
    exact Nat.lt_of_mul_lt_mul_right this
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
  have hp := round_packable (D1 - D2) hdiff_pos se hse (by rw [hdiff_scaled]; omega)
  have hb := round_uniform_bound (D1 - D2) hdiff_pos se hse (by rw [hdiff_scaled]; omega)
  dsimp only at hb
  rw [hdiff_scaled] at hb
  have hsub_eq : UnpackedFloat.sub Format.binary32
      (.finite .positive m1 e1 hm1) (.finite .positive m2 e2 hm2) =
      UnpackedFloat.round Format.binary32 .positive (D1 - D2) se := by
    unfold UnpackedFloat.sub UnpackedFloat.normalize
    dsimp only
    have hshift1 : (UnpackedFloat.decreaseExponent m1 e1 se).1 = D1 := by rfl
    have hshift2 : (UnpackedFloat.decreaseExponent m2 e2 se).1 = D2 := by rfl
    rw [hshift1, hshift2, show min e1 e2 = se from rfl]
    simp only [UnpackedFloat.Sign.apply]
    have hcast : ((↑D1 : Int) - (↑D2 : Int)) = (↑(D1 - D2) : Int) := (Int.ofNat_sub hD).symm
    rw [hcast]
    have hpos : compare (↑(D1 - D2) : Int) 0 = Ordering.gt := by
      rw [Int.compare_eq_ite_lt]
      have hnlt : ¬ (↑(D1 - D2) : Int) < 0 := by
        have := Int.natCast_nonneg (D1 - D2)
        omega
      have hgt : (0 : Int) < (↑(D1 - D2) : Int) := Int.natCast_pos.mpr hdiff_pos
      simp [hnlt, hgt, show D1 - D2 ≠ 0 by omega]
    rw [hpos]
    simp only [↓reduceIte]
    simp
  rw [hsub_eq]
  exact ⟨hp, hb⟩

theorem addHalfUlpBound_proved : AddHalfUlpBound := by
  intro lower upper hlo hhi hgap
  have hup_nonneg := upper_nonneg_of_gap lower upper hlo hhi hgap
  rcases unpack_le_thousand upper hup_nonneg hhi with hup0 | hupf
  · rcases hup0 with ⟨s, hup0⟩
    have hnp : NonPosUnpack upper.toModel.unpack := by rw [hup0]; simp [NonPosUnpack]
    exact False.elim (not_lt_of_nonpos_sub lower upper hlo hnp hgap)
  rcases hupf with ⟨mu, eu, hmu, hup_eq, heu, hmu24, hnormu, hscaledu⟩
  have hUscaled : scaledNat mu eu + 2 ^ 139 ≤ 2 ^ 159 := hscaledu
  have hUle : scaledNat mu eu ≤ 2 ^ 160 := by omega
  have heu_le : eu ≤ 100 := by
    have hs := hUscaled
    unfold scaledNat at hs
    have hpow_le : 2 ^ ((eu + 149).toNat) ≤ mu * 2 ^ ((eu + 149).toNat) := by
      have := Nat.mul_le_mul_right (2 ^ ((eu + 149).toNat)) (show 1 ≤ mu by omega)
      simpa using this
    have hle : (eu + 149).toNat ≤ 159 := by
      by_cases h : (eu + 149).toNat ≤ 159
      · exact h
      · have hgt : 159 < (eu + 149).toNat := by omega
        have := Nat.pow_lt_pow_right (by decide : 1 < 2) hgt
        omega
    have hc : ((eu + 149).toNat : Int) = eu + 149 := Int.toNat_of_nonneg (by omega)
    omega
  have hUpack : Packable (.finite .positive mu eu hmu) :=
    ⟨heu, heu_le, hmu24, hnormu⟩
  have hUcan : canonNonneg (.finite .positive mu eu hmu) :=
    canonNonneg_of_Packable _ hUpack
  have hUpos : 0 < scaledNat mu eu := by
    unfold scaledNat
    exact Nat.mul_pos hmu (Nat.two_pow_pos _)
  rcases v001_scaled with ⟨m001, e001, hm001, hv001_eq, he001, hm00124, hnorm001, hV001⟩
  have hv001_can : canonNonneg (.finite .positive m001 e001 hm001) :=
    ⟨he001, hm00124, hnorm001⟩
  have hkey001 : 0 < Tocio.OrderKey.orderKey (0.001 : Float32) := by
    unfold Tocio.OrderKey.orderKey Tocio.OrderKey.magOf
    have hu : (0.001 : Float32).toBits.toNat < 2 ^ 31 := by decide
    have hm : (0.001 : Float32).toBits.toNat % 2 ^ 31 ≠ 0 := by decide
    simp [hu, hm]
    decide
  rcases unpack_nonneg_forms lower hlo with hlo0 | hlof | hloinf
  · -- lower is a signed zero: L = 0
    rcases hlo0 with ⟨sl, hlo_eq⟩
    have hsub_eq : (upper - lower).toModel.unpack = .finite .positive mu eu hmu := by
      change (Float32.Model.pack
        (UnpackedFloat.sub Format.binary32 upper.toModel.unpack lower.toModel.unpack)).unpack = _
      rw [hup_eq, hlo_eq]
      simp only [UnpackedFloat.sub]
      exact unpack_pack_canon (.finite .positive mu eu hmu) hUpack
    have hlt : ((0.001 : Float32).toModel.unpack.lt (upper - lower).toModel.unpack = true) := by
      change (0.001 : Float32) < upper - lower
      exact hgap
    rw [hv001_eq, hsub_eq] at hlt
    have hlt' : m001 * 2 ^ ((e001 + 149).toNat) < mu * 2 ^ ((eu + 149).toNat) := by
      have := (scaledUnpacked_lt_iff (.finite .positive m001 e001 hm001)
        (.finite .positive mu eu hmu) hv001_can hUcan).mp hlt
      simpa [scaledUnpacked] using this
    have hV := hV001
    unfold scaledNat at hV
    have hDlo : 4 * 2 ^ 137 < scaledNat mu eu := by
      unfold scaledNat
      omega
    have hDhi : scaledNat mu eu ≤ (scaledNat mu eu - 0) + 2 ^ 137 := by omega
    have hadd_eq : (lower + upper).toModel.unpack = .finite .positive mu eu hmu := by
      change (Float32.Model.pack
        (UnpackedFloat.add Format.binary32 lower.toModel.unpack upper.toModel.unpack)).unpack = _
      rw [hlo_eq, hup_eq]
      simp only [UnpackedFloat.add]
      exact unpack_pack_canon (.finite .positive mu eu hmu) hUpack
    have hm23u : 2 ^ 23 ≤ mu := by
      by_cases h : eu > -149
      · exact hnormu h
      · have heq : eu = -149 := by omega
        subst eu
        unfold scaledNat at hDlo
        simp at hDlo
        omega
    have heu148 : -148 ≤ eu := by
      by_cases h : eu = -149
      · subst eu
        unfold scaledNat at hDlo hUscaled
        simp at hDlo hUscaled
        omega
      · omega
    have hdiv := div_two_packable_bound mu eu hmu hm23u hmu24 heu148 hUle
    let u_div := UnpackedFloat.div Format.binary32 (upper.toModel.unpack) twoUnpack
    have hdivp : Packable u_div := by
      simpa [u_div, hup_eq, twoUnpack] using hdiv.1
    have htwo : (2 : Float32).toModel.unpack = twoUnpack := by
      have hu : (2 : Float32).toBits.toNat < 0x80000000 := by decide
      have hb := Tocio.Float32ModelOrder.unpack_nonneg_eq (2 : Float32).toBits.toNat hu
      have hbv : BitVec.ofNat 32 (2 : Float32).toBits.toNat =
          (2 : Float32).toModel.toBits.toBitVec := Tocio.OrderKey.bits_of_float 2
      rw [hbv] at hb
      change UnpackedFloat.unpack Format.binary32 (2 : Float32).toModel.toBits.toBitVec = _
      rw [hb]
      have hE255 : Tocio.Float32ModelOrder.fExp (2 : Float32).toBits.toNat ≠ 255 := by decide
      have hE0 : Tocio.Float32ModelOrder.fExp (2 : Float32).toBits.toNat ≠ 0 := by decide
      simp only [hE255, hE0, ↓reduceIte]
      have hE : Tocio.Float32ModelOrder.fExp (2 : Float32).toBits.toNat = 128 := by decide
      have hM : Tocio.Float32ModelOrder.fMant (2 : Float32).toBits.toNat = 0 := by decide
      unfold twoUnpack
      simp only [hE, hM]
      congr
    have hmid_eq : (((lower + upper) / 2 : Float32)).toModel.unpack = u_div := by
      change (Float32.Model.pack
        (UnpackedFloat.div Format.binary32 (lower + upper).toModel.unpack
          (2 : Float32).toModel.unpack)).unpack = _
      rw [hadd_eq, htwo]
      change (Float32.Model.pack
        (UnpackedFloat.div Format.binary32 (.finite .positive mu eu hmu) twoUnpack)).unpack = _
      simpa [u_div, hup_eq] using (unpack_pack_canon u_div hdivp)
    have hSlo : scaledNat mu eu / 2 < scaledUnpacked u_div + 2 ^ 137 := by
      simpa [u_div, hup_eq, twoUnpack] using hdiv.2.2
    have hShi : scaledUnpacked u_div ≤ scaledNat mu eu / 2 + 2 ^ 137 := by
      simpa [u_div, hup_eq, twoUnpack] using hdiv.2.1
    have harith := midpoint_strict_of_scaled 0 (scaledNat mu eu) (scaledNat mu eu)
      (scaledNat mu eu) (scaledUnpacked u_div) (2 ^ 137) (4 * 2 ^ 137)
      (by decide) (Nat.le_refl _) hDlo hDhi (by omega) (by omega) hSlo hShi
    have hmid_can : canonNonneg u_div := canonNonneg_of_Packable _ hdivp
    constructor
    · have hiff := scaledUnpacked_lt_iff (.zero sl) u_div (by simp [canonNonneg]) hmid_can
      change lower.toModel.unpack.lt (((lower + upper) / 2 : Float32)).toModel.unpack = true
      rw [hlo_eq, hmid_eq]
      exact hiff.mpr (by simpa [scaledUnpacked] using harith.1)
    · have hiff := scaledUnpacked_lt_iff u_div (.finite .positive mu eu hmu) hmid_can hUcan
      change (((lower + upper) / 2 : Float32)).toModel.unpack.lt upper.toModel.unpack = true
      rw [hmid_eq, hup_eq]
      exact hiff.mpr harith.2
  · -- lower is finite positive
    rcases hlof with ⟨ml, el, hml, hlo_eq, hel, hml24, hnorml⟩
    let L := ml * 2 ^ ((el + 149).toNat)
    let U := mu * 2 ^ ((eu + 149).toNat)
    let E := 2 ^ 137
    let V := 4 * 2 ^ 137
    have hUs : U + 2 ^ 139 ≤ 2 ^ 159 := by simpa [U, scaledNat] using hUscaled
    have hUle' : U ≤ 2 ^ 160 := by
      have h159 : 2 ^ 159 = 2 ^ 22 * E := by decide
      have h160 : 2 ^ 160 = 2 ^ 23 * E := by decide
      omega
    have hUpack' : Packable (.finite .positive mu eu hmu) := hUpack
    have hUcan' := hUcan
    have hV001' : V ≤ m001 * 2 ^ ((e001 + 149).toNat) := by
      simpa [V, scaledNat] using hV001
    have h139 : 2 ^ 139 = 4 * E := by decide
    have h159 : 2 ^ 159 = 2 ^ 22 * E := by decide
    have h160 : 2 ^ 160 = 2 ^ 23 * E := by decide
    have hLltU : L < U := by
      by_cases hlt : L < U
      · exact hlt
      · have hle : U ≤ L := by omega
        have hsubnp : NonPosUnpack (UnpackedFloat.sub Format.binary32
            (.finite .positive mu eu hmu) (.finite .positive ml el hml)) :=
          sub_nonpos_of_scaled_le ml mu el eu hml hmu hel heu
            (by simpa [L, U, scaledNat] using hle)
        exact False.elim (not_lt_of_sub_nonpos lower upper hgap
          (UnpackedFloat.sub Format.binary32 upper.toModel.unpack lower.toModel.unpack)
          rfl (by simpa [hup_eq, hlo_eq] using hsubnp))
    have hsum_le : L + U + E ≤ 2 ^ 160 := by omega
    have hsub := sub_packable_bound mu ml hmu hml eu el heu hel
      (by simpa [L, U, scaledNat] using hLltU)
      (by simpa [U, scaledNat] using hUle')
    let u_sub := UnpackedFloat.sub Format.binary32 (.finite .positive mu eu hmu)
      (.finite .positive ml el hml)
    have hsub_eq : (upper - lower).toModel.unpack = u_sub := by
      change (Float32.Model.pack
        (UnpackedFloat.sub Format.binary32 upper.toModel.unpack lower.toModel.unpack)).unpack = _
      rw [hup_eq, hlo_eq]
      exact unpack_pack_canon u_sub hsub.1
    have hsub_can : canonNonneg u_sub := canonNonneg_of_Packable _ hsub.1
    have hDlo : V < scaledUnpacked u_sub := by
      have hiff := scaledUnpacked_lt_iff (.finite .positive m001 e001 hm001) u_sub hv001_can hsub_can
      have hlt : ((0.001 : Float32).toModel.unpack.lt (upper - lower).toModel.unpack = true) := by
        change (0.001 : Float32) < upper - lower
        exact hgap
      rw [hv001_eq, hsub_eq] at hlt
      have hlt' := hiff.mp hlt
      dsimp [scaledUnpacked, V] at hlt' ⊢
      omega
    have hDhi : scaledUnpacked u_sub ≤ (U - L) + E := by
      simpa [u_sub, U, L, E, scaledNat] using hsub.2.1
    have hadd := add_packable_bound ml mu hml hmu el eu hel heu
      (by have := hsum_le; simpa [L, U, E, scaledNat] using (show L + U ≤ 2 ^ 160 by omega))
    let u_add := UnpackedFloat.add Format.binary32 (.finite .positive ml el hml)
      (.finite .positive mu eu hmu)
    let A := scaledUnpacked u_add
    have hadd_eq : (lower + upper).toModel.unpack = u_add := by
      change (Float32.Model.pack
        (UnpackedFloat.add Format.binary32 lower.toModel.unpack upper.toModel.unpack)).unpack = _
      rw [hlo_eq, hup_eq]
      exact unpack_pack_canon u_add hadd.1
    have hadd_can : canonNonneg u_add := canonNonneg_of_Packable _ hadd.1
    have hAlo : A ≤ L + U + E := by
      simpa [A, u_add, L, U, E, scaledNat] using hadd.2.1
    have hAhi : L + U < A + E := by
      simpa [A, u_add, L, U, E, scaledNat] using hadd.2.2
    have hApos : 0 < A := by
      have hbig : E < L + U := by omega
      omega
    have hA_le : A ≤ 2 ^ 160 := by omega
    have htwo : (2 : Float32).toModel.unpack = twoUnpack := by
      have hu : (2 : Float32).toBits.toNat < 0x80000000 := by decide
      have hb := Tocio.Float32ModelOrder.unpack_nonneg_eq (2 : Float32).toBits.toNat hu
      have hbv : BitVec.ofNat 32 (2 : Float32).toBits.toNat =
          (2 : Float32).toModel.toBits.toBitVec := Tocio.OrderKey.bits_of_float 2
      rw [hbv] at hb
      change UnpackedFloat.unpack Format.binary32 (2 : Float32).toModel.toBits.toBitVec = _
      rw [hb]
      have hE255 : Tocio.Float32ModelOrder.fExp (2 : Float32).toBits.toNat ≠ 255 := by decide
      have hE0 : Tocio.Float32ModelOrder.fExp (2 : Float32).toBits.toNat ≠ 0 := by decide
      simp only [hE255, hE0, ↓reduceIte]
      have hE2 : Tocio.Float32ModelOrder.fExp (2 : Float32).toBits.toNat = 128 := by decide
      have hM2 : Tocio.Float32ModelOrder.fMant (2 : Float32).toBits.toNat = 0 := by decide
      unfold twoUnpack
      simp only [hE2, hM2]
      congr
    cases h_add_cases : u_add with
    | zero s =>
      dsimp only [A] at hApos
      rw [h_add_cases] at hApos
      simp [scaledUnpacked] at hApos
    | finite sa mA eA hmA =>
      cases sa with
      | negative =>
        rw [h_add_cases] at hadd_can
        simp [canonNonneg] at hadd_can
      | positive =>
        have hAcan := hadd_can
        rw [h_add_cases] at hAcan
        dsimp [canonNonneg] at hAcan
        rcases hAcan with ⟨heA, hmA24, hnormA⟩
        have heA148 : -148 ≤ eA := by
          by_cases h : eA > -149
          · omega
          · have heq : eA = -149 := by omega
            subst eA
            have hAsmall : A ≤ 2 ^ 24 - 1 := by
              simpa [A, u_add, h_add_cases, scaledNat, scaledUnpacked] using hmA24
            have hbig : E < L + U := by omega
            omega
        have hmA23 : 2 ^ 23 ≤ mA := hnormA (by omega)
        have hdiv := div_two_packable_bound mA eA hmA hmA23 hmA24 heA148
          (by simpa [A, u_add, h_add_cases, scaledNat, scaledUnpacked] using hA_le)
        let u_div := UnpackedFloat.div Format.binary32 (.finite .positive mA eA hmA) twoUnpack
        have hdivp : Packable u_div := by
          simpa [u_div] using hdiv.1
        have hmid_eq : (((lower + upper) / 2 : Float32)).toModel.unpack = u_div := by
          change (Float32.Model.pack
            (UnpackedFloat.div Format.binary32 (lower + upper).toModel.unpack
              (2 : Float32).toModel.unpack)).unpack = _
          rw [hadd_eq, h_add_cases, htwo]
          exact unpack_pack_canon u_div hdivp
        have hSlo : A / 2 < scaledUnpacked u_div + E := by
          simpa [A, u_add, h_add_cases, u_div, E, scaledNat, scaledUnpacked] using hdiv.2.2
        have hShi : scaledUnpacked u_div ≤ A / 2 + E := by
          simpa [A, u_add, h_add_cases, u_div, E, scaledNat, scaledUnpacked] using hdiv.2.1
        have harith := midpoint_strict_of_scaled L U (scaledUnpacked u_sub) A
          (scaledUnpacked u_div) E V (by decide : 0 < E) (Nat.le_refl _) hDlo hDhi
          hAlo hAhi hSlo hShi
        have hlo_can : canonNonneg (.finite .positive ml el hml) := ⟨hel, hml24, hnorml⟩
        have hmid_can : canonNonneg u_div := canonNonneg_of_Packable _ hdivp
        constructor
        · have hiff := scaledUnpacked_lt_iff (.finite .positive ml el hml) u_div hlo_can hmid_can
          change lower.toModel.unpack.lt (((lower + upper) / 2 : Float32)).toModel.unpack = true
          rw [hlo_eq, hmid_eq]
          exact hiff.mpr (by simpa [L, scaledNat, scaledUnpacked] using harith.1)
        · have hiff := scaledUnpacked_lt_iff u_div (.finite .positive mu eu hmu) hmid_can hUcan'
          change (((lower + upper) / 2 : Float32)).toModel.unpack.lt upper.toModel.unpack = true
          rw [hmid_eq, hup_eq]
          exact hiff.mpr (by simpa [U, scaledNat, scaledUnpacked] using harith.2)
    | notANumber =>
      rw [h_add_cases] at hadd_can
      simp [canonNonneg] at hadd_can
    | infinity s =>
      cases s with
      | positive =>
        rw [h_add_cases] at hadd_can
        simp [canonNonneg] at hadd_can
      | negative =>
        rw [h_add_cases] at hadd_can
        simp [canonNonneg] at hadd_can
  · -- lower = +infinity: upper - lower is -infinity
    rcases hloinf with hloinf
    have hnanV := Tocio.OrderKey.nonNaN_of_lt_right (0.001 : Float32) (upper - lower) hgap
    have hsub_eq : (upper - lower).toModel = Float32.Model.pack (.infinity .negative) := by
      change (Float32.Model.pack
        (UnpackedFloat.sub Format.binary32 upper.toModel.unpack lower.toModel.unpack)) =
        Float32.Model.pack (.infinity .negative)
      rw [hup_eq, hloinf]
      simp [UnpackedFloat.sub]
      rfl
    have hbits : 2 ^ 31 ≤ (upper - lower).toBits.toNat := by
      change 2 ^ 31 ≤ (upper - lower).toModel.toBits.toNat
      rw [hsub_eq]
      change 2 ^ 31 ≤ (UnpackedFloat.pack Format.binary32 (.infinity .negative)).toNat
      exact bits_packedInfinity_neg
    have hkeyV : Tocio.OrderKey.orderKey (upper - lower) ≤ 0 := by
      unfold Tocio.OrderKey.orderKey Tocio.OrderKey.magOf
      have hnot : ¬ (upper - lower).toBits.toNat < 2 ^ 31 := by omega
      simp [hnot]
      omega
    unfold Tocio.OrderKey.NonNaN Float32.Model.isNaN at hnanV
    have hiff := Tocio.OrderKey.lt_iff_orderKey (0.001 : Float32) (upper - lower)
      (Tocio.OrderKey.nonNaN_of_lt_left _ _ hgap) (by
        unfold Tocio.OrderKey.NonNaN Float32.Model.isNaN
        intro h
        exact hnanV h)
    have := hiff.mp hgap
    omega

end Tocio.AddHalfUlp
