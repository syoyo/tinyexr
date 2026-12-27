/-
  TinyEXR - total-order laws for non-NaN binary32 values proved from Lean 4's
  logical `Float32.toModel` model, via a monotone integer key on bit patterns.

  Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.Float32ModelOrder
open Float.Model
namespace Tocio.OrderKey
set_option maxRecDepth 10000
set_option maxHeartbeats 800000
set_option linter.unusedSimpArgs false

def NonNaN (f : Float32) : Prop := ¬ f.toModel.isNaN

theorem sign_cmp_neg_pos :
    compare UnpackedFloat.Sign.negative UnpackedFloat.Sign.positive = Ordering.lt := by decide

theorem sign_cmp_pos_neg :
    compare UnpackedFloat.Sign.positive UnpackedFloat.Sign.negative = Ordering.gt := by decide

theorem sign_cmp_neg_neg :
    compare UnpackedFloat.Sign.negative UnpackedFloat.Sign.negative = Ordering.eq := by decide

theorem sign_cmp_pos_pos :
    compare UnpackedFloat.Sign.positive UnpackedFloat.Sign.positive = Ordering.eq := by decide

theorem swapMatch_eq_lt (o : Ordering) :
    (match o with | Ordering.lt => Ordering.gt | Ordering.eq => Ordering.eq | Ordering.gt => Ordering.lt) =
      Ordering.lt ↔ o = Ordering.gt := by
  cases o <;> simp

theorem swapMatch_eq_gt (o : Ordering) :
    (match o with | Ordering.lt => Ordering.gt | Ordering.eq => Ordering.eq | Ordering.gt => Ordering.lt) =
      Ordering.gt ↔ o = Ordering.lt := by
  cases o <;> simp

theorem then_eq_gt (o1 o2 : Ordering) :
    o1.then o2 = Ordering.gt ↔ o1 = Ordering.gt ∨ (o1 = Ordering.eq ∧ o2 = Ordering.gt) := by
  cases o1 <;> cases o2 <;> simp [Ordering.then]

theorem cmpNat_lt_iff (a b : Nat) : compareOfLessAndEq a b = Ordering.lt ↔ a < b := by
  by_cases h : a < b <;> by_cases h2 : a = b <;> simp [compareOfLessAndEq, h, h2] <;> omega

theorem cmpInt_lt_iff (a b : Int) : compareOfLessAndEq a b = Ordering.lt ↔ a < b := by
  by_cases h : a < b <;> by_cases h2 : a = b <;> simp [compareOfLessAndEq, h, h2] <;> omega

theorem then_eq_lt (o1 o2 : Ordering) :
    o1.then o2 = Ordering.lt ↔ o1 = Ordering.lt ∨ (o1 = Ordering.eq ∧ o2 = Ordering.lt) := by
  cases o1 <;> cases o2 <;> simp [Ordering.then]

theorem decompose_bits_neg {u : Nat} (hu : 2^31 ≤ u) (hu32 : u < 2^32) :
    u = 2^31 + Tocio.Float32ModelOrder.fExp u * 2^23 + Tocio.Float32ModelOrder.fMant u := by
  let q := u / 2^23
  have hq_ge : 256 ≤ q := by dsimp [q]; omega
  have hq_lt : q < 512 := by dsimp [q]; omega
  have hq : q = 256 + (q - 256) := by omega
  have hfE : Tocio.Float32ModelOrder.fExp u = q - 256 := by
    dsimp [Tocio.Float32ModelOrder.fExp]
    rw [Nat.shiftRight_eq_div_pow]
    change q % 256 = q - 256
    calc
      q % 256 = (256 + (q - 256)) % 256 := congrArg (fun x => x % 256) hq
      _ = (q - 256) % 256 := by rw [Nat.add_mod_left]
      _ = q - 256 := Nat.mod_eq_of_lt (by omega)
  have hfm : Tocio.Float32ModelOrder.fMant u = u % 2^23 := rfl
  rw [hfE]
  have := Nat.div_add_mod u (2^23)
  dsimp [q] at hq_ge hq_lt ⊢
  omega

theorem lt_iff_bits_nonneg {ua ub : Nat} (hua : ua < 2^31) (hub : ub < 2^31)
    (_hNaN_a : ¬ (Tocio.Float32ModelOrder.fExp ua = 255 ∧ Tocio.Float32ModelOrder.fMant ua ≠ 0))
    (hNaN_b : ¬ (Tocio.Float32ModelOrder.fExp ub = 255 ∧ Tocio.Float32ModelOrder.fMant ub ≠ 0)) :
    ((UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ua)).lt
       (UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ub))) ↔ ua < ub := by
  rw [Tocio.Float32ModelOrder.unpack_nonneg_eq ua hua, Tocio.Float32ModelOrder.unpack_nonneg_eq ub hub]
  unfold UnpackedFloat.lt UnpackedFloat.compare
  have hfEua : Tocio.Float32ModelOrder.fExp ua < 256 := Nat.mod_lt _ (by decide)
  have hfEub : Tocio.Float32ModelOrder.fExp ub < 256 := Nat.mod_lt _ (by decide)
  have hfMua : Tocio.Float32ModelOrder.fMant ua < 2^23 := Nat.mod_lt _ (by decide)
  have hfMub : Tocio.Float32ModelOrder.fMant ub < 2^23 := Nat.mod_lt _ (by decide)
  have hda := Tocio.Float32ModelOrder.decompose_bits hua
  have hdb := Tocio.Float32ModelOrder.decompose_bits hub
  by_cases hA255 : Tocio.Float32ModelOrder.fExp ua = 255 <;>
  by_cases hB255 : Tocio.Float32ModelOrder.fExp ub = 255 <;>
  by_cases hAM255 : Tocio.Float32ModelOrder.fMant ua = 0 <;>
  by_cases hBM255 : Tocio.Float32ModelOrder.fMant ub = 0 <;>
  by_cases hA0 : Tocio.Float32ModelOrder.fExp ua = 0 <;>
  by_cases hB0 : Tocio.Float32ModelOrder.fExp ub = 0 <;>
  by_cases hAM0 : Tocio.Float32ModelOrder.fMant ua = 0 <;>
  by_cases hBM0 : Tocio.Float32ModelOrder.fMant ub = 0 <;>
  simp [hA255, hB255, hAM255, hBM255, hA0, hB0, hAM0, hBM0,
    then_eq_lt, then_eq_gt, cmpInt_lt_iff, cmpNat_lt_iff, Ordering.swap,
    Int.compare_eq_lt, Int.compare_eq_eq, Int.compare_eq_gt,
    Nat.compare_eq_lt, Nat.compare_eq_eq, Nat.compare_eq_gt, beq_iff_eq] <;>
  omega

theorem lt_iff_mag_neg {ua ub : Nat} (hua : 2^31 ≤ ua) (hub : 2^31 ≤ ub)
    (hua32 : ua < 2^32) (hub32 : ub < 2^32)
    (hNaN_a : ¬ (Tocio.Float32ModelOrder.fExp ua = 255 ∧ Tocio.Float32ModelOrder.fMant ua ≠ 0))
    (hNaN_b : ¬ (Tocio.Float32ModelOrder.fExp ub = 255 ∧ Tocio.Float32ModelOrder.fMant ub ≠ 0)) :
    ((UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ua)).lt
       (UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ub))) ↔ ub % 2^31 < ua % 2^31 := by
  rw [Tocio.Float32ModelOrder.unpack_neg_eq ua hua hua32,
      Tocio.Float32ModelOrder.unpack_neg_eq ub hub hub32]
  unfold UnpackedFloat.lt UnpackedFloat.compare
  have hfEua : Tocio.Float32ModelOrder.fExp ua < 256 := Nat.mod_lt _ (by decide)
  have hfEub : Tocio.Float32ModelOrder.fExp ub < 256 := Nat.mod_lt _ (by decide)
  have hfMua : Tocio.Float32ModelOrder.fMant ua < 2^23 := Nat.mod_lt _ (by decide)
  have hfMub : Tocio.Float32ModelOrder.fMant ub < 2^23 := Nat.mod_lt _ (by decide)
  have hda := decompose_bits_neg hua hua32
  have hdb := decompose_bits_neg hub hub32
  have hma : ua % 2^31 = Tocio.Float32ModelOrder.fExp ua * 2^23 + Tocio.Float32ModelOrder.fMant ua := by omega
  have hmb : ub % 2^31 = Tocio.Float32ModelOrder.fExp ub * 2^23 + Tocio.Float32ModelOrder.fMant ub := by omega
  by_cases hA255 : Tocio.Float32ModelOrder.fExp ua = 255 <;>
  by_cases hB255 : Tocio.Float32ModelOrder.fExp ub = 255 <;>
  by_cases hAM255 : Tocio.Float32ModelOrder.fMant ua = 0 <;>
  by_cases hBM255 : Tocio.Float32ModelOrder.fMant ub = 0 <;>
  by_cases hA0 : Tocio.Float32ModelOrder.fExp ua = 0 <;>
  by_cases hB0 : Tocio.Float32ModelOrder.fExp ub = 0 <;>
  by_cases hAM0 : Tocio.Float32ModelOrder.fMant ua = 0 <;>
  by_cases hBM0 : Tocio.Float32ModelOrder.fMant ub = 0 <;>
  simp [hA255, hB255, hAM255, hBM255, hA0, hB0, hAM0, hBM0,
    then_eq_lt, then_eq_gt, cmpInt_lt_iff, cmpNat_lt_iff,
    Int.compare_eq_lt, Int.compare_eq_eq, Int.compare_eq_gt,
    Nat.compare_eq_lt, Nat.compare_eq_eq, Nat.compare_eq_gt, beq_iff_eq] <;>
  trace_state <;>
  omega

theorem lt_iff_mixed_neg_pos {ua ub : Nat} (hua : 2^31 ≤ ua) (hub : ub < 2^31)
    (hua32 : ua < 2^32)
    (hNaN_a : ¬ (Tocio.Float32ModelOrder.fExp ua = 255 ∧ Tocio.Float32ModelOrder.fMant ua ≠ 0))
    (hNaN_b : ¬ (Tocio.Float32ModelOrder.fExp ub = 255 ∧ Tocio.Float32ModelOrder.fMant ub ≠ 0)) :
    ((UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ua)).lt
       (UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ub))) ↔ (ua % 2^31 ≠ 0 ∨ ub ≠ 0) := by
  rw [Tocio.Float32ModelOrder.unpack_neg_eq ua hua hua32]
  simp only [Tocio.Float32ModelOrder.unpack_nonneg_eq ub hub]
  have hfEua : Tocio.Float32ModelOrder.fExp ua < 256 := Nat.mod_lt _ (by decide)
  have hfEub : Tocio.Float32ModelOrder.fExp ub < 256 := Nat.mod_lt _ (by decide)
  have hfMua : Tocio.Float32ModelOrder.fMant ua < 2^23 := Nat.mod_lt _ (by decide)
  have hfMub : Tocio.Float32ModelOrder.fMant ub < 2^23 := Nat.mod_lt _ (by decide)
  have hda := decompose_bits_neg hua hua32
  have hdb := Tocio.Float32ModelOrder.decompose_bits hub
  have hma : ua % 2^31 = Tocio.Float32ModelOrder.fExp ua * 2^23 + Tocio.Float32ModelOrder.fMant ua := by
    omega
  by_cases hEub_pos : 0 < Tocio.Float32ModelOrder.fExp ub <;>
  by_cases hMub_pos : 0 < Tocio.Float32ModelOrder.fMant ub <;>
  by_cases hEua_pos : 0 < Tocio.Float32ModelOrder.fExp ua <;>
  by_cases hMua_pos : 0 < Tocio.Float32ModelOrder.fMant ua <;>
  by_cases hA255 : Tocio.Float32ModelOrder.fExp ua = 255 <;>
  by_cases hAM255 : Tocio.Float32ModelOrder.fMant ua = 0 <;>
  by_cases hA0 : Tocio.Float32ModelOrder.fExp ua = 0 <;>
  by_cases hAM0 : Tocio.Float32ModelOrder.fMant ua = 0 <;>
  by_cases hB255 : Tocio.Float32ModelOrder.fExp ub = 255 <;>
  by_cases hBM255 : Tocio.Float32ModelOrder.fMant ub = 0 <;>
  by_cases hB0 : Tocio.Float32ModelOrder.fExp ub = 0 <;>
  by_cases hBM0 : Tocio.Float32ModelOrder.fMant ub = 0 <;>
  simp [hA255, hAM255, hA0, hAM0, hB255, hBM255, hB0, hBM0,
    UnpackedFloat.lt, UnpackedFloat.compare, then_eq_lt, then_eq_gt, cmpInt_lt_iff, cmpNat_lt_iff,
    Int.compare_eq_lt, Int.compare_eq_eq, Int.compare_eq_gt,
    Nat.compare_eq_lt, Nat.compare_eq_eq, Nat.compare_eq_gt, beq_iff_eq, hNaN_a, hNaN_b,
    sign_cmp_neg_pos, sign_cmp_pos_neg, sign_cmp_neg_neg, sign_cmp_pos_pos,
    hEua_pos, hMua_pos, hEub_pos, hMub_pos] <;>
  (first
    | exact (False.elim (hNaN_b ⟨hB255, hBM255⟩))
    | omega)


/-- Monotone integer key for non-NaN binary32 values (with `-0` and `+0`
 * sharing key 0), derived from their bit patterns. -/
def magOf (u : Nat) : Nat := u % 2^31

def orderKey (a : Float32) : Int :=
  let u := a.toBits.toNat
  if u < 2^31 ∨ magOf u = 0 then (magOf u : Int) else -(magOf u : Int)

theorem bits_of_float (a : Float32) :
    BitVec.ofNat 32 a.toBits.toNat = a.toModel.toBits.toBitVec := by
  have hEa : a.toBits = a.toModel.toBits := rfl
  apply BitVec.eq_of_toNat_eq
  simp [← hEa]

theorem notNaN_bits_nonneg (a : Float32) (ha : NonNaN a) (hua : a.toBits.toNat < 2^31) :
    ¬ (Tocio.Float32ModelOrder.fExp a.toBits.toNat = 255 ∧
       Tocio.Float32ModelOrder.fMant a.toBits.toNat ≠ 0) := by
  intro h
  have hEa : a.toBits = a.toModel.toBits := rfl
  have hb := Tocio.Float32ModelOrder.unpack_nonneg_eq a.toBits.toNat hua
  unfold NonNaN Float32.Model.isNaN at ha
  change ¬ (UnpackedFloat.unpack Format.binary32 a.toModel.toBits.toBitVec).isNaN at ha
  rw [bits_of_float a] at hb
  rw [hb] at ha
  simp [UnpackedFloat.isNaN, h.1, h.2] at ha

theorem notNaN_bits_neg (a : Float32) (ha : NonNaN a)
    (hua : 2^31 ≤ a.toBits.toNat) (hua32 : a.toBits.toNat < 2^32) :
    ¬ (Tocio.Float32ModelOrder.fExp a.toBits.toNat = 255 ∧
       Tocio.Float32ModelOrder.fMant a.toBits.toNat ≠ 0) := by
  intro h
  have hb := Tocio.Float32ModelOrder.unpack_neg_eq a.toBits.toNat hua hua32
  unfold NonNaN Float32.Model.isNaN at ha
  change ¬ (UnpackedFloat.unpack Format.binary32 a.toModel.toBits.toBitVec).isNaN at ha
  rw [bits_of_float a] at hb
  rw [hb] at ha
  simp [UnpackedFloat.isNaN, h.1, h.2] at ha

theorem lt_iff_orderKey (a b : Float32) (ha : NonNaN a) (hb : NonNaN b) :
    (a < b) ↔ orderKey a < orderKey b := by
  let ua := a.toBits.toNat
  let ub := b.toBits.toNat
  have ha32 : ua < 2^32 := by simpa [ua] using (UInt32.toNat_lt a.toBits)
  have hb32 : ub < 2^32 := by simpa [ub] using (UInt32.toNat_lt b.toBits)
  have hlt_eq : (a < b) ↔
      ((UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ua)).lt
         (UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ub))) := by
    constructor <;> intro h
    · rw [bits_of_float a, bits_of_float b]
      change (a.toModel.unpack).lt (b.toModel.unpack) at h
      simpa [Float32.Model.unpack] using h
    · rw [bits_of_float a, bits_of_float b] at h
      change (a.toModel.unpack).lt (b.toModel.unpack)
      simpa [Float32.Model.unpack] using h
  rw [hlt_eq]
  rw [show orderKey a =
      (if ua < 2^31 ∨ magOf ua = 0 then (magOf ua : Int) else -(magOf ua : Int)) by
        simp [orderKey, ua],
      show orderKey b =
      (if ub < 2^31 ∨ magOf ub = 0 then (magOf ub : Int) else -(magOf ub : Int)) by
        simp [orderKey, ub]]
  by_cases ha0 : ua < 2^31
  · have hmoda : magOf ua = ua := by simp [magOf, Nat.mod_eq_of_lt ha0]
    by_cases hb0 : ub < 2^31
    · have h := lt_iff_bits_nonneg ha0 hb0
        (notNaN_bits_nonneg a ha ha0) (notNaN_bits_nonneg b hb hb0)
      rw [h]
      have hmodb : magOf ub = ub := by simp [magOf, Nat.mod_eq_of_lt hb0]
      simp [ha0, hb0, hmoda, hmodb]
    · have hnot : ¬ (UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ua)).lt
                     (UnpackedFloat.unpack Format.binary32 (BitVec.ofNat 32 ub)) :=
        Tocio.Float32ModelOrder.sign_nonneg_of_lt_bits ha0 (by omega) hb32
      by_cases hmb0 : magOf ub = 0 <;> simp [ha0, hb0, hnot, hmoda, hmb0] <;> omega
  · by_cases hb0 : ub < 2^31
    · have h := lt_iff_mixed_neg_pos (by omega : 2^31 ≤ ua) hb0 ha32
        (notNaN_bits_neg a ha (by omega) ha32) (notNaN_bits_nonneg b hb hb0)
      rw [h]
      have hmodb : magOf ub = ub := by simp [magOf, Nat.mod_eq_of_lt hb0]
      by_cases hma0 : magOf ua = 0
      · have hma0' : ua % 2^31 = 0 := hma0
        simp [ha0, hb0, hma0, hma0', hmodb] <;> omega
      · have hma0' : ua % 2^31 ≠ 0 := hma0
        simp [ha0, hb0, hma0, hma0', hmodb]
        omega
    · have h := lt_iff_mag_neg (by omega : 2^31 ≤ ua) (by omega : 2^31 ≤ ub)
        ha32 hb32 (notNaN_bits_neg a ha (by omega) ha32)
        (notNaN_bits_neg b hb (by omega) hb32)
      rw [h]
      simp only [ha0, hb0, false_or, ↓reduceIte]
      by_cases hma0 : magOf ua = 0 <;> by_cases hmb0 : magOf ub = 0 <;>
        simp [hma0, hmb0, magOf] <;>
        omega

/-- Every canonical non-NaN comparison returns one of the three orderings. -/
theorem compare_cases (x y : UnpackedFloat)
    (hx : x ≠ UnpackedFloat.notANumber) (hy : y ≠ UnpackedFloat.notANumber) :
    x.compare y = some Ordering.eq ∨ x.compare y = some Ordering.lt ∨
      x.compare y = some Ordering.gt := by
  cases x with
  | notANumber => exact (hx rfl).elim
  | infinity sx =>
    cases y with
    | notANumber => exact (hy rfl).elim
    | infinity sy =>
      cases sx <;> cases sy <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg, sign_cmp_neg_neg, sign_cmp_pos_pos, Int.compare_eq_eq, Int.compare_eq_lt, Int.compare_eq_gt, Nat.compare_eq_eq, Nat.compare_eq_lt, Nat.compare_eq_gt, then_eq_lt, then_eq_gt, Ordering.swap_eq_lt, Ordering.swap_eq_gt] <;> omega
    | zero sy =>
      cases sx <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg, sign_cmp_neg_neg, sign_cmp_pos_pos]
    | finite sy m e hp =>
      cases sx <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg, sign_cmp_neg_neg, sign_cmp_pos_pos]
  | zero sx =>
    cases y with
    | notANumber => exact (hy rfl).elim
    | infinity sy =>
      cases sy <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg, sign_cmp_neg_neg, sign_cmp_pos_pos]
    | zero sy =>
      cases sx <;> cases sy <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg, sign_cmp_neg_neg, sign_cmp_pos_pos, Int.compare_eq_eq, Int.compare_eq_lt, Int.compare_eq_gt, Nat.compare_eq_eq, Nat.compare_eq_lt, Nat.compare_eq_gt, then_eq_lt, then_eq_gt, Ordering.swap_eq_lt, Ordering.swap_eq_gt] <;> omega
    | finite sy m e hp =>
      cases sx <;> cases sy <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg, sign_cmp_neg_neg, sign_cmp_pos_pos, Int.compare_eq_eq, Int.compare_eq_lt, Int.compare_eq_gt, Nat.compare_eq_eq, Nat.compare_eq_lt, Nat.compare_eq_gt, then_eq_lt, then_eq_gt, Ordering.swap_eq_lt, Ordering.swap_eq_gt] <;> omega
  | finite sx mx ex hpx =>
    cases y with
    | notANumber => exact (hy rfl).elim
    | infinity sy =>
      cases sy <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg, sign_cmp_neg_neg, sign_cmp_pos_pos]
    | zero sy =>
      cases sx <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg, sign_cmp_neg_neg, sign_cmp_pos_pos]
    | finite sy my ey hpy =>
      cases sx <;> cases sy <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg, sign_cmp_neg_neg, sign_cmp_pos_pos, Int.compare_eq_eq, Int.compare_eq_lt, Int.compare_eq_gt, Nat.compare_eq_eq, Nat.compare_eq_lt, Nat.compare_eq_gt, then_eq_lt, then_eq_gt, Ordering.swap_eq_lt, Ordering.swap_eq_gt] <;> omega

theorem then_swap (o1 o2 : Ordering) : (o1.then o2).swap = o1.swap.then o2.swap := by
  cases o1 <;> cases o2 <;> simp [Ordering.then]

theorem compare_swap (x y : UnpackedFloat) :
    y.compare x = (x.compare y).map Ordering.swap := by
  cases x with
  | notANumber => cases y <;> simp [UnpackedFloat.compare]
  | infinity sx =>
    cases y with
    | notANumber => simp [UnpackedFloat.compare]
    | infinity sy =>
      cases sx <;> cases sy <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg,
        sign_cmp_neg_neg, sign_cmp_pos_pos, Ordering.swap_eq_lt, Ordering.swap_eq_gt]
    | zero sy =>
      cases sx <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg,
        sign_cmp_neg_neg, sign_cmp_pos_pos]
    | finite sy my ey hpy =>
      cases sx <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg,
        sign_cmp_neg_neg, sign_cmp_pos_pos]
  | zero sx =>
    cases y with
    | notANumber => simp [UnpackedFloat.compare]
    | infinity sy =>
      cases sy <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg,
        sign_cmp_neg_neg, sign_cmp_pos_pos]
    | zero sy =>
      cases sx <;> cases sy <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg,
        sign_cmp_neg_neg, sign_cmp_pos_pos]
    | finite sy my ey hpy =>
      cases sx <;> cases sy <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg,
        sign_cmp_neg_neg, sign_cmp_pos_pos]
  | finite sx mx ex hpx =>
    cases y with
    | notANumber => simp [UnpackedFloat.compare]
    | infinity sy =>
      cases sy <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg,
        sign_cmp_neg_neg, sign_cmp_pos_pos]
    | zero sy =>
      cases sx <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg,
        sign_cmp_neg_neg, sign_cmp_pos_pos]
    | finite sy my ey hpy =>
      cases sx <;> cases sy <;> simp [UnpackedFloat.compare, sign_cmp_neg_pos, sign_cmp_pos_neg,
        sign_cmp_neg_neg, sign_cmp_pos_pos, Int.compare_swap, Nat.compare_swap, then_swap]

theorem beq_iff_not_lt (a b : Float32) (ha : NonNaN a) (hb : NonNaN b) :
    (a == b) = true ↔ ¬ a < b ∧ ¬ b < a := by
  have hxa : a.toModel.unpack ≠ UnpackedFloat.notANumber := by
    intro h
    unfold NonNaN Float32.Model.isNaN at ha
    rw [h] at ha
    simp [UnpackedFloat.isNaN] at ha
  have hyb : b.toModel.unpack ≠ UnpackedFloat.notANumber := by
    intro h
    unfold NonNaN Float32.Model.isNaN at hb
    rw [h] at hb
    simp [UnpackedFloat.isNaN] at hb
  have hc := compare_cases a.toModel.unpack b.toModel.unpack hxa hyb
  change ((a.toModel.unpack).compare (b.toModel.unpack) == some Ordering.eq) = true ↔
    ¬ (a.toModel.unpack.lt b.toModel.unpack = true) ∧
      ¬ (b.toModel.unpack.lt a.toModel.unpack = true)
  simp only [UnpackedFloat.lt, UnpackedFloat.beq]
  rw [compare_swap a.toModel.unpack b.toModel.unpack]
  rcases hc with heq | hlt | hgt
  · simp [heq]
  · simp [hlt]
  · simp [hgt]

theorem beq_iff_not_lt_orderKey (a b : Float32) (ha : NonNaN a) (hb : NonNaN b) :
    (a == b) = true ↔ orderKey a = orderKey b := by
  rw [beq_iff_not_lt a b ha hb, lt_iff_orderKey a b ha hb, lt_iff_orderKey b a hb ha]
  omega

theorem total_of_nonNaN (a b : Float32) (ha : NonNaN a) (hb : NonNaN b) :
    (a == b) = true ∨ a < b ∨ b < a := by
  by_cases hlt : orderKey a < orderKey b
  · exact .inr (.inl ((lt_iff_orderKey a b ha hb).2 hlt))
  by_cases hgt : orderKey b < orderKey a
  · exact .inr (.inr ((lt_iff_orderKey b a hb ha).2 hgt))
  · left
    rw [beq_iff_not_lt_orderKey a b ha hb]
    omega

theorem lt_trans_of_nonNaN (a b c : Float32) (ha : NonNaN a) (hb : NonNaN b) (hc : NonNaN c)
    (hab : a < b) (hbc : b < c) : a < c := by
  rw [lt_iff_orderKey a b ha hb] at hab
  rw [lt_iff_orderKey b c hb hc] at hbc
  rw [lt_iff_orderKey a c ha hc]
  omega

theorem eq_lt_of_nonNaN (a b c : Float32) (ha : NonNaN a) (hb : NonNaN b) (hc : NonNaN c)
    (heq : (a == b) = true) (hbc : b < c) : a < c := by
  rw [beq_iff_not_lt_orderKey a b ha hb] at heq
  rw [lt_iff_orderKey b c hb hc] at hbc
  rw [lt_iff_orderKey a c ha hc]
  omega

theorem lt_irrefl_of_nonNaN (a : Float32) (ha : NonNaN a) : ¬ a < a := by
  rw [lt_iff_orderKey a a ha ha]
  omega

theorem nonNaN_of_lt_left (a b : Float32) (h : a < b) : NonNaN a := by
  unfold NonNaN Float32.Model.isNaN
  change (a.toModel.unpack.lt b.toModel.unpack = true) at h
  unfold UnpackedFloat.lt at h
  cases ha : a.toModel.unpack with
  | notANumber =>
    rw [ha] at h
    simp [UnpackedFloat.compare] at h
  | infinity s => simp [UnpackedFloat.isNaN]
  | zero s => simp [UnpackedFloat.isNaN]
  | finite s m e hp => simp [UnpackedFloat.isNaN]

theorem nonNaN_of_lt_right (a b : Float32) (h : a < b) : NonNaN b := by
  unfold NonNaN Float32.Model.isNaN
  change (a.toModel.unpack.lt b.toModel.unpack = true) at h
  unfold UnpackedFloat.lt at h
  cases hb : b.toModel.unpack with
  | notANumber =>
    cases ha : a.toModel.unpack <;> simp [ha, hb, UnpackedFloat.compare] at h
  | infinity s => simp [UnpackedFloat.isNaN]
  | zero s => simp [UnpackedFloat.isNaN]
  | finite s m e hp => simp [UnpackedFloat.isNaN]

theorem lt_trans_all (a b c : Float32) (hab : a < b) (hbc : b < c) : a < c := by
  exact lt_trans_of_nonNaN a b c (nonNaN_of_lt_left a b hab)
    (nonNaN_of_lt_right a b hab) (nonNaN_of_lt_right b c hbc) hab hbc

theorem nonNaN_of_bits_nonneg (x : Float32) (hu : x.toBits.toNat < 2^31)
    (hE : Tocio.Float32ModelOrder.fExp x.toBits.toNat ≠ 255) : Tocio.OrderKey.NonNaN x := by
  intro hnan
  unfold Float32.Model.isNaN at hnan
  change (x.toModel.unpack.isNaN) = true at hnan
  have hux := Tocio.Float32ModelOrder.unpack_nonneg_eq x.toBits.toNat hu
  have hbv : BitVec.ofNat 32 x.toBits.toNat = x.toModel.toBits.toBitVec := Tocio.OrderKey.bits_of_float x
  rw [hbv] at hux
  change UnpackedFloat.unpack Format.binary32 x.toModel.toBits.toBitVec = _ at hux
  change (UnpackedFloat.unpack Format.binary32 x.toModel.toBits.toBitVec).isNaN = true at hnan
  rw [hux] at hnan
  by_cases hE0 : Tocio.Float32ModelOrder.fExp x.toBits.toNat = 0 <;>
  by_cases hM0 : Tocio.Float32ModelOrder.fMant x.toBits.toNat = 0 <;>
    simp [hE, hE0, hM0, Float.Model.UnpackedFloat.isNaN] at hnan

theorem nonNaN_zero : Tocio.OrderKey.NonNaN (0 : Float32) :=
  nonNaN_of_bits_nonneg 0 (by decide) (by decide)

theorem nonNaN_thousand : Tocio.OrderKey.NonNaN (1000 : Float32) :=
  nonNaN_of_bits_nonneg 1000 (by decide) (by decide)

private theorem notNaN (x : Float32) (h : Tocio.OrderKey.NonNaN x) :
    x.toModel.unpack ≠ UnpackedFloat.notANumber := by
  intro hh
  unfold Tocio.OrderKey.NonNaN Float32.Model.isNaN at h
  rw [hh] at h
  simp [Float.Model.UnpackedFloat.isNaN] at h

theorem le_bool_of_not_gt (a b : Float32) (ha : Tocio.OrderKey.NonNaN a) (hb : Tocio.OrderKey.NonNaN b)
    (h : ¬ b < a) : a ≤ b := by
  have hc := Tocio.OrderKey.compare_cases a.toModel.unpack b.toModel.unpack (notNaN a ha) (notNaN b hb)
  change a.toModel.le b.toModel = true
  change ((a.toModel.unpack.compare b.toModel.unpack).any (fun o => o.isLE)) = true
  rcases hc with heq | hlt | hgt
  · simp [Float.Model.UnpackedFloat.le, heq]
  · simp [Float.Model.UnpackedFloat.le, hlt]
  · have hba : b < a := by
      change (b.toModel.unpack.lt a.toModel.unpack = true)
      rw [Float.Model.UnpackedFloat.lt, Tocio.OrderKey.compare_swap]
      simp [hgt]
    exact (h hba).elim

theorem not_gt_of_le_bool (a b : Float32) (ha : Tocio.OrderKey.NonNaN a) (hb : Tocio.OrderKey.NonNaN b)
    (h : a ≤ b) : ¬ b < a := by
  have hc := Tocio.OrderKey.compare_cases a.toModel.unpack b.toModel.unpack (notNaN a ha) (notNaN b hb)
  change a.toModel.le b.toModel = true at h
  change ((a.toModel.unpack.compare b.toModel.unpack).any (fun o => o.isLE)) = true at h
  rcases hc with heq | hlt | hgt
  · intro hba
    change (b.toModel.unpack.lt a.toModel.unpack = true) at hba
    rw [Float.Model.UnpackedFloat.lt, Tocio.OrderKey.compare_swap] at hba
    simp [heq] at hba
  · intro hba
    change (b.toModel.unpack.lt a.toModel.unpack = true) at hba
    rw [Float.Model.UnpackedFloat.lt, Tocio.OrderKey.compare_swap] at hba
    simp [hlt] at hba
  · simp [Float.Model.UnpackedFloat.le, hgt] at h


end Tocio.OrderKey
