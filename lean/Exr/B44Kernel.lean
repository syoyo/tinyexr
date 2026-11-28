/-
  TinyEXR - faithful model of the private C exp/log kernels used to build the
  B44/B44A perceptual tables.

  `src/exr_b44.c` does not use libm: `b44_exp` range-reduces through
  `k*ln2 + r` and evaluates a fixed Taylor polynomial on `r`, while `b44_log`
  splits `x = m*2^e` and evaluates a fixed atanh series. This module
  reproduces those exact arithmetic sequences on IEEE doubles, so the table
  entries are *derived* from the kernel algorithm rather than from an opaque
  transcendental oracle. `make b44-interior-diff` checks the result
  byte-for-byte against the C table.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Exr.B44Interior
import Exr.B44Tables

namespace Exr.B44.Kernel

open Exr.B44.Interior

/-- Magnitude of the truncation toward zero, by IEEE bit extraction. Exact
    for magnitudes below `2^52`, which covers the whole B44 table domain. -/
def truncNat (x : Float) : Nat :=
  let b := Float.toBits x
  let rawE := ((b >>> 52) &&& (0x7ff : UInt64)).toNat
  if rawE ≤ 1023 then 0
  else
    let e := rawE - 1023
    let mant := (b &&& (0x000fffffffffffff : UInt64)) ||| (0x0010000000000000 : UInt64)
    if 52 ≤ e then (mant.toNat <<< (e - 52)) else (mant.toNat >>> (52 - e))

/-- C truncation toward zero of a double to `int`. -/
def trunc (x : Float) : Int := if x < 0 then -Int.ofNat (truncNat (-x)) else Int.ofNat (truncNat x)

/-- `b44_scale2`: exact bit-pattern construction with the C edge clamps. -/
def scale2 (k : Int) : Float :=
  let kk := if k > 1023 then 1023 else k
  if kk < -1074 then 0.0
  else if kk >= -1022 then
    Float.ofBits (UInt64.ofNat (Int.toNat (kk + 1023)) <<< 52)
  else
    Float.ofBits (UInt64.ofNat (Int.toNat (kk + 54 + 1023)) <<< 52) /
      (18014398509481984.0 : Float) -- 2^54

/-- `b44_exp`: range-reduced Taylor polynomial, matching the C kernel. -/
def cExp (x : Float) : Float :=
  let invLn2 : Float := 1.4426950408889634
  let ln2Hi : Float := 6.93145751953125e-1
  let ln2Lo : Float := 1.42860682030941723212e-6
  let k := trunc (x * invLn2 + (if x < 0 then -0.5 else 0.5))
  let kf := Float.ofInt k
  let r := (x - kf * ln2Hi) - kf * ln2Lo
  let r2 := r * r
  let p := r + r2 * (0.5 + r * (1.0 / 6 + r * (1.0 / 24 + r * (1.0 / 120 +
    r * (1.0 / 720 + r * (1.0 / 5040 + r * (1.0 / 40320 + r * (1.0 / 362880))))))))
  (1.0 + p) * scale2 k

/-- `b44_log`: bit-level split `x = m*2^e`, then fixed atanh series. -/
def cLog (x : Float) : Float :=
  let ln2 : Float := 0.6931471805599453
  let b := Float.toBits x
  let rawExp := ((b >>> 52) &&& (0x7ff : UInt64)).toNat
  let (xd, e0) := if rawExp = 0 then (x * (18014398509481984.0 : Float), (-54 : Int)) else (x, 0)
  let e := e0 + (rawExp : Int) - 1023
  let mant := (Float.toBits xd &&& (0x000fffffffffffff : UInt64)) ||| (0x3ff0000000000000 : UInt64)
  let m0 : Float := Float.ofBits mant
  let (m, e1) := if m0 > 1.4142135623730951 then (m0 / 2.0, e + 1) else (m0, e)
  let f := (m - 1.0) / (m + 1.0)
  let f2 := f * f
  let s := f * (2.0 + f2 * (2.0 / 3 + f2 * (2.0 / 5 + f2 * (2.0 / 7 + f2 * (2.0 / 9 +
    f2 * (2.0 / 11 + f2 * (2.0 / 13)))))))
  (Float.ofInt e1) * ln2 + s

/-- Table entries derived from the kernels, with the C boundary classes. -/
def expEntryKernel (i : UInt16) : UInt16 :=
  let x := i.toNat
  if x / 0x400 % 32 = 31 then 0
  else if x >= 0x558c && x < 0x8000 then 0x7bff
  else f2h (Float.toFloat32 (cExp ((h2f i).toFloat / 8.0)))

def logEntryKernel (i : UInt16) : UInt16 :=
  let x := i.toNat
  if x / 0x400 % 32 = 31 then 0
  else if x > 0x8000 then 0
  else
    let ff := h2f i
    if ff <= 0 then 0
    else f2h (Float.toFloat32 (8.0 * cLog ff.toFloat))



/-- Boundary agreement: the kernel-derived table uses exactly the closed-form
    special cases proved in `Exr.B44Tables`. -/
theorem expEntryKernel_of_inf (i : Nat)
    (h : (i % 65536) / 0x400 % 32 = 31) :
    expEntryKernel (UInt16.ofNat i) = 0 := by
  unfold expEntryKernel
  have hx : (UInt16.ofNat i).toNat = i % 65536 := by simp
  simp [hx, h]

theorem expEntryKernel_of_saturate (i : Nat)
    (h1 : ¬ (i % 65536) / 0x400 % 32 = 31)
    (h2 : i % 65536 >= 0x558c ∧ i % 65536 < 0x8000) :
    expEntryKernel (UInt16.ofNat i) = 0x7bff := by
  unfold expEntryKernel
  have hx : (UInt16.ofNat i).toNat = i % 65536 := by simp
  simp [hx, h1, h2]

theorem logEntryKernel_of_inf (i : Nat)
    (h : (i % 65536) / 0x400 % 32 = 31) :
    logEntryKernel (UInt16.ofNat i) = 0 := by
  unfold logEntryKernel
  have hx : (UInt16.ofNat i).toNat = i % 65536 := by simp
  simp [hx, h]

theorem logEntryKernel_of_neg (i : Nat)
    (h1 : ¬ (i % 65536) / 0x400 % 32 = 31) (h2 : i % 65536 > 0x8000) :
    logEntryKernel (UInt16.ofNat i) = 0 := by
  unfold logEntryKernel
  have hx : (UInt16.ofNat i).toNat = i % 65536 := by simp
  simp [hx, h1, h2]




/-- Exhaustive finite-domain equivalence: on all 65536 half indices the
    faithful kernel model and the libm-based IEEE model agree after half
    quantization. This is a closed-form (finite-domain) proof that the C
    kernel computation realizes the ideal exp/log transform for the table. -/
theorem expEntryKernel_eq_libm_all :
    ∀ i : Fin 65536, expEntryKernel (UInt16.ofNat i.val) = expEntry (UInt16.ofNat i.val) := by
  native_decide

theorem logEntryKernel_eq_libm_all :
    ∀ i : Fin 65536, logEntryKernel (UInt16.ofNat i.val) = logEntry (UInt16.ofNat i.val) := by
  native_decide

end Exr.B44.Kernel
