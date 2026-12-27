/-
  TinyEXR - bit-order monotonicity of nonnegative finite binary32 encodings,
  proved from Lean 4's logical `Float32.toModel` model.

  Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Init.Data.Float.Model.Format.Valid
import Init.Data.Float.Model.Unpacked.Pack.Lemmas
import Init.Data.Float.Model.Unpacked.Operations

namespace Tocio.Float32ModelOrder

set_option maxRecDepth 10000
set_option linter.unusedSimpArgs false

open Float.Model

def fExp (u : Nat) : Nat := (u >>> 23) % 256
def fMant (u : Nat) : Nat := u % 2^23

theorem bv32_toNat {u : Nat} (hu : u < 2^32) : (BitVec.ofNat 32 u).toNat = u := by
  rw [BitVec.toNat_ofNat]; omega

theorem sign_zero {u : Nat} (hu : u < 2^31) :
    UnpackedFloat.Sign.ofBitVec (UnpackedFloat.unpackSign (spec := Format.binary32) (BitVec.ofNat 32 u)) =
      UnpackedFloat.Sign.positive := by
  unfold UnpackedFloat.Sign.ofBitVec UnpackedFloat.unpackSign
  have h : BitVec.extractLsb' 31 1 (BitVec.ofNat 32 u) = (0#1 : BitVec 1) := by
    apply BitVec.eq_of_toNat_eq
    simp [Format.binary32, bv32_toNat (u := u) (by omega : u < 2^32)]
    omega
  simp [h]

theorem sign_one {u : Nat} (hu : 2^31 ≤ u) (hu32 : u < 2^32) :
    UnpackedFloat.Sign.ofBitVec (UnpackedFloat.unpackSign (spec := Format.binary32) (BitVec.ofNat 32 u)) =
      UnpackedFloat.Sign.negative := by
  unfold UnpackedFloat.Sign.ofBitVec UnpackedFloat.unpackSign
  have h : BitVec.extractLsb' 31 1 (BitVec.ofNat 32 u) ≠ (0#1 : BitVec 1) := by
    intro h0
    have := congrArg BitVec.toNat h0
    simp [Format.binary32, bv32_toNat (u := u) hu32] at this
    omega
  simp [h]

theorem unpack_nonneg_eq (u : Nat) (hu : u < 2^31) :
    UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 u) =
      if fExp u = 255 then
        if fMant u = 0 then .infinity .positive else .notANumber
      else if fExp u = 0 then
        if h : fMant u = 0 then .zero .positive
        else .finite .positive (fMant u) (-149) (by omega)
      else
        .finite .positive (2^23 + fMant u) ((fExp u : Int) - 150) (by omega) := by
  unfold UnpackedFloat.unpack
  have hbv := bv32_toNat (u := u) (by omega : u < 2^32)
  have hs := sign_zero hu
  have hb : Format.binary32.exponentBias = 127 := by decide
  have hneg1 : (-1#8 : BitVec 8) = BitVec.ofNat 8 255 := by decide
  have hextE : UnpackedFloat.unpackExponent (spec := Format.binary32) (BitVec.ofNat 32 u) = BitVec.ofNat 8 (fExp u) := by
    apply BitVec.eq_of_toNat_eq
    simp [UnpackedFloat.unpackExponent, fExp, Format.binary32, hbv]
  have hextM : UnpackedFloat.unpackMantissa (spec := Format.binary32) (BitVec.ofNat 32 u) = BitVec.ofNat 23 (fMant u) := by
    apply BitVec.eq_of_toNat_eq
    simp [UnpackedFloat.unpackMantissa, fMant, Format.binary32, hbv]
  have hfE_lt : fExp u < 256 := Nat.mod_lt _ (by decide)
  have hfM_lt : fMant u < 2^23 := Nat.mod_lt _ (by decide)
  have hE23 : (BitVec.ofNat 8 (fExp u)).toNat = fExp u := by rw [BitVec.toNat_ofNat]; omega
  have hm23 : (BitVec.ofNat 23 (fMant u)).toNat = fMant u := by rw [BitVec.toNat_ofNat]; omega
  have hE255bv : (BitVec.ofNat 8 (fExp u) = 255#8) ↔ fExp u = 255 := by
    constructor <;> intro h
    · have := congrArg BitVec.toNat h; simpa [hE23] using this
    · rw [h]
  have hE0bv : (BitVec.ofNat 8 (fExp u) = 0#8) ↔ fExp u = 0 := by
    constructor <;> intro h
    · have := congrArg BitVec.toNat h; simpa [hE23] using this
    · rw [h]
  have hmzero : (BitVec.ofNat 23 (fMant u) = 0#23) ↔ fMant u = 0 := by
    constructor <;> intro h
    · have := congrArg BitVec.toNat h; simpa [hm23] using this
    · rw [h]
  have happ : (1#1 ++ BitVec.ofNat 23 (fMant u)).toNat = 2^23 + fMant u := by
    simp only [BitVec.toNat_append, BitVec.toNat_ofNat, hm23]
    rw [← Nat.shiftLeft_add_eq_or_of_lt (by omega : fMant u < 2^23) 1]
    simp [Nat.shiftLeft_eq]
  simp only [hextE, hextM, hneg1]
  by_cases hE255 : fExp u = 255
  · simp [hE255, hmzero, hs]
  · by_cases hE0 : fExp u = 0
    · by_cases hM0 : fMant u = 0
      · simp [hE255, hE0, hM0, hmzero, hs]
      · have hmpos : 0 < fMant u := Nat.pos_of_ne_zero hM0
        simp [hE255, hE0, hE255bv, hE0bv, hM0, hmzero, hs, hb, Format.binary32, hE23, hm23, hmpos]
    · have hmpos : 0 < 2 ^ 23 + fMant u := by omega
      simp [hE255, hE0, hE255bv, hE0bv, hmzero, hs, hb, Format.binary32, hE23, happ, hmpos]

theorem unpack_neg_eq (u : Nat) (hu : 2^31 ≤ u) (hu32 : u < 2^32) :
    UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 u) =
      if fExp u = 255 then
        if fMant u = 0 then .infinity .negative else .notANumber
      else if fExp u = 0 then
        if h : fMant u = 0 then .zero .negative
        else .finite .negative (fMant u) (-149) (by omega)
      else
        .finite .negative (2^23 + fMant u) ((fExp u : Int) - 150) (by omega) := by
  unfold UnpackedFloat.unpack
  have hbv := bv32_toNat hu32
  have hs := sign_one hu hu32
  have hb : Format.binary32.exponentBias = 127 := by decide
  have hneg1 : (-1#8 : BitVec 8) = BitVec.ofNat 8 255 := by decide
  have hextE : UnpackedFloat.unpackExponent (spec := Format.binary32) (BitVec.ofNat 32 u) = BitVec.ofNat 8 (fExp u) := by
    apply BitVec.eq_of_toNat_eq
    simp [UnpackedFloat.unpackExponent, fExp, Format.binary32, hbv]
  have hextM : UnpackedFloat.unpackMantissa (spec := Format.binary32) (BitVec.ofNat 32 u) = BitVec.ofNat 23 (fMant u) := by
    apply BitVec.eq_of_toNat_eq
    simp [UnpackedFloat.unpackMantissa, fMant, Format.binary32, hbv]
  have hfE_lt : fExp u < 256 := Nat.mod_lt _ (by decide)
  have hfM_lt : fMant u < 2^23 := Nat.mod_lt _ (by decide)
  have hE23 : (BitVec.ofNat 8 (fExp u)).toNat = fExp u := by rw [BitVec.toNat_ofNat]; omega
  have hm23 : (BitVec.ofNat 23 (fMant u)).toNat = fMant u := by rw [BitVec.toNat_ofNat]; omega
  have hE255bv : (BitVec.ofNat 8 (fExp u) = 255#8) ↔ fExp u = 255 := by
    constructor <;> intro h
    · have := congrArg BitVec.toNat h; simpa [hE23] using this
    · rw [h]
  have hE0bv : (BitVec.ofNat 8 (fExp u) = 0#8) ↔ fExp u = 0 := by
    constructor <;> intro h
    · have := congrArg BitVec.toNat h; simpa [hE23] using this
    · rw [h]
  have hmzero : (BitVec.ofNat 23 (fMant u) = 0#23) ↔ fMant u = 0 := by
    constructor <;> intro h
    · have := congrArg BitVec.toNat h; simpa [hm23] using this
    · rw [h]
  have happ : (1#1 ++ BitVec.ofNat 23 (fMant u)).toNat = 2^23 + fMant u := by
    simp only [BitVec.toNat_append, BitVec.toNat_ofNat, hm23]
    rw [← Nat.shiftLeft_add_eq_or_of_lt (by omega : fMant u < 2^23) 1]
    simp [Nat.shiftLeft_eq]
  simp only [hextE, hextM, hneg1]
  by_cases hE255 : fExp u = 255
  · simp [hE255, hmzero, hs]
  · by_cases hE0 : fExp u = 0
    · by_cases hM0 : fMant u = 0
      · simp [hE255, hE0, hM0, hmzero, hs]
      · have hmpos : 0 < fMant u := Nat.pos_of_ne_zero hM0
        simp [hE255, hE0, hE255bv, hE0bv, hM0, hmzero, hs, hb, Format.binary32, hE23, hm23, hmpos]
    · have hmpos : 0 < 2 ^ 23 + fMant u := by omega
      simp [hE255, hE0, hE255bv, hE0bv, hmzero, hs, hb, Format.binary32, hE23, happ, hmpos]

theorem cmpNat_lt_iff (a b : Nat) : compareOfLessAndEq a b = Ordering.lt ↔ a < b := by
  by_cases h : a < b <;> by_cases h2 : a = b <;> simp [compareOfLessAndEq, h, h2] <;> omega

theorem cmpInt_lt_iff (a b : Int) : compareOfLessAndEq a b = Ordering.lt ↔ a < b := by
  by_cases h : a < b <;> by_cases h2 : a = b <;> simp [compareOfLessAndEq, h, h2] <;> omega

theorem then_eq_lt (o1 o2 : Ordering) :
    o1.then o2 = Ordering.lt ↔ o1 = Ordering.lt ∨ (o1 = Ordering.eq ∧ o2 = Ordering.lt) := by
  cases o1 <;> cases o2 <;> simp [Ordering.then]

theorem sign_nonneg_of_lt_bits {ua ub : Nat} (hua : ua < 2^31) (hub : 2^31 ≤ ub) (hub32 : ub < 2^32) :
    ¬ ((UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ua)).lt
         (UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ub))) := by
  have hua32 : ua < 2^32 := by omega
  rw [unpack_nonneg_eq ua hua, unpack_neg_eq ub hub hub32]
  unfold UnpackedFloat.lt UnpackedFloat.compare
  by_cases hA255 : fExp ua = 255 <;>
  by_cases hB255 : fExp ub = 255 <;>
  by_cases hAM255 : fMant ua = 0 <;>
  by_cases hBM255 : fMant ub = 0 <;>
  by_cases hA0 : fExp ua = 0 <;>
  by_cases hB0 : fExp ub = 0 <;>
  by_cases hAM0 : fMant ua = 0 <;>
  by_cases hBM0 : fMant ub = 0 <;>
  simp [hA255, hB255, hAM255, hBM255, hA0, hB0, hAM0, hBM0,
    then_eq_lt, cmpInt_lt_iff, cmpNat_lt_iff,
    Int.compare_eq_lt, Int.compare_eq_eq, Int.compare_eq_gt,
    Nat.compare_eq_lt, Nat.compare_eq_eq, beq_iff_eq] <;> omega

theorem sign_bit_of_lt (a b : Float32)
    (ha0 : a.toBits.toNat < 0x80000000) (hab : a < b) :
    b.toBits.toNat < 0x80000000 := by
  let ua := a.toBits.toNat
  let ub := b.toBits.toNat
  have hEa : a.toBits = a.toModel.toBits := rfl
  have hEb : b.toBits = b.toModel.toBits := rfl
  have hva : BitVec.ofNat 32 ua = a.toModel.toBits.toBitVec := by
    apply BitVec.eq_of_toNat_eq
    simp [ua, ← hEa]
  have hvb : BitVec.ofNat 32 ub = b.toModel.toBits.toBitVec := by
    apply BitVec.eq_of_toNat_eq
    simp [ub, ← hEb]
  by_cases hb0 : b.toBits.toNat < 0x80000000
  · exact hb0
  · exfalso
    have hub : 2^31 ≤ ub := by omega
    have hub32 : ub < 2^32 := by
      simpa [ub] using (UInt32.toNat_lt b.toBits)
    have hnot := sign_nonneg_of_lt_bits (by omega : ua < 2^31) hub hub32
    apply hnot
    change (UnpackedFloat.unpack Format.binary32 a.toModel.toBits.toBitVec).lt
             (UnpackedFloat.unpack Format.binary32 b.toModel.toBits.toBitVec) at hab
    simpa [hva, hvb] using hab

theorem decompose_bits {u : Nat} (hu : u < 2^31) :
    u = fExp u * 2^23 + fMant u := by
  have hdiv : u / 2^23 < 256 := by omega
  have hfE : fExp u = u / 2^23 := by
    simp [fExp, Nat.shiftRight_eq_div_pow, Nat.mod_eq_of_lt hdiv]
  rw [hfE]
  have hfm : fMant u = u % 2^23 := rfl
  have := Nat.div_add_mod u (2^23)
  omega

theorem lt_bits_nonneg {ua ub : Nat} (hua : ua < 2^31) (hub : ub < 2^31)
    (hlt : (UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ua)).lt
             (UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ub))) :
    ua < ub := by
  rw [unpack_nonneg_eq ua hua, unpack_nonneg_eq ub hub] at hlt
  unfold UnpackedFloat.lt at hlt
  have hfEua : fExp ua < 256 := Nat.mod_lt _ (by decide)
  have hfEub : fExp ub < 256 := Nat.mod_lt _ (by decide)
  have hfMua : fMant ua < 2^23 := Nat.mod_lt _ (by decide)
  have hfMub : fMant ub < 2^23 := Nat.mod_lt _ (by decide)
  have hda := decompose_bits hua
  have hdb := decompose_bits hub
  by_cases hA255 : fExp ua = 255 <;>
  by_cases hB255 : fExp ub = 255 <;>
  by_cases hAM255 : fMant ua = 0 <;>
  by_cases hBM255 : fMant ub = 0 <;>
  by_cases hA0 : fExp ua = 0 <;>
  by_cases hB0 : fExp ub = 0 <;>
  by_cases hAM0 : fMant ua = 0 <;>
  by_cases hBM0 : fMant ub = 0 <;>
  simp [hA255, hB255, hAM255, hBM255, hA0, hB0, hAM0, hBM0,
    UnpackedFloat.compare, then_eq_lt,
    Int.compare_eq_lt, Int.compare_eq_eq, Int.compare_eq_gt,
    Nat.compare_eq_lt, Nat.compare_eq_eq, Nat.compare_eq_gt,
    beq_iff_eq] at hlt ⊢ <;>
  omega

theorem bitsMonotone_proved (a b : Float32)
    (ha0 : a.toBits.toNat < 0x80000000) (hab : a < b) (hb : b.toBits.toNat < 0x80000000) :
    a.toBits.toNat < b.toBits.toNat := by
  let ua := a.toBits.toNat
  let ub := b.toBits.toNat
  have hEa : a.toBits = a.toModel.toBits := rfl
  have hEb : b.toBits = b.toModel.toBits := rfl
  have hva : BitVec.ofNat 32 ua = a.toModel.toBits.toBitVec := by
    apply BitVec.eq_of_toNat_eq
    simp [ua, ← hEa]
  have hvb : BitVec.ofNat 32 ub = b.toModel.toBits.toBitVec := by
    apply BitVec.eq_of_toNat_eq
    simp [ub, ← hEb]
  have hlt : (UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ua)).lt
             (UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ub)) := by
    rw [hva, hvb]
    change (UnpackedFloat.unpack Format.binary32 a.toModel.toBits.toBitVec).lt
             (UnpackedFloat.unpack Format.binary32 b.toModel.toBits.toBitVec) at hab
    simpa using hab
  exact lt_bits_nonneg (by omega : ua < 2^31) (by omega : ub < 2^31) hlt

end Tocio.Float32ModelOrder
