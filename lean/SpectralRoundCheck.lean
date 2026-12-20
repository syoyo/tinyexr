/-
  TinyEXR - binary64 literal-conversion and packed-unpack differential checker
  for the Fourier transcendental core (C compiler literal bits vs Lean Float
  bits, and C IEEE-754 field decomposition vs Lean `UnpackedFloat.unpack`).
  Also references the proved concrete rounding and fixed-point theorems.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.SpectralRound
import Exr.FloatModelRound

open Exr.SpectralRound

def fields (s : String) : List String :=
  (s.splitOn " ").filter (· != "")

def leanLiterals : List (String × Float) := [
  ("sin_15", -1.0 / 1307674368000.0),
  ("sin_13", 1.0 / 6227020800.0),
  ("sin_11", -1.0 / 39916800.0),
  ("sin_9", 1.0 / 362880.0),
  ("sin_7", -1.0 / 5040.0),
  ("sin_5", 1.0 / 120.0),
  ("sin_3", -1.0 / 6.0),
  ("cos_14", -1.0 / 87178291200.0),
  ("cos_12", 1.0 / 479001600.0),
  ("cos_10", -1.0 / 3628800.0),
  ("cos_8", 1.0 / 40320.0),
  ("cos_6", -1.0 / 720.0),
  ("cos_4", 1.0 / 24.0),
  ("cos_2", -0.5),
  ("exp_16", 1.0 / 20922789888000.0),
  ("exp_15", 1.0 / 1307674368000.0),
  ("exp_14", 1.0 / 87178291200.0),
  ("exp_13", 1.0 / 6227020800.0),
  ("exp_12", 1.0 / 479001600.0),
  ("exp_11", 1.0 / 39916800.0),
  ("exp_10", 1.0 / 3628800.0),
  ("exp_9", 1.0 / 362880.0),
  ("exp_8", 1.0 / 40320.0),
  ("exp_7", 1.0 / 5040.0),
  ("exp_6", 1.0 / 720.0),
  ("exp_5", 1.0 / 120.0),
  ("exp_4", 1.0 / 24.0),
  ("exp_3", 1.0 / 6.0),
  ("exp_2", 1.0 / 2.0),
  ("exp_1", 1.0),
  ("pio2_hi", 1.570796326794896558),
  ("pio2_lo", 6.123233995736766036e-17),
  ("two_over_pi", 0.63661977236758134308)
]

def checkLetter (line : String) : Bool :=
  match fields line with
  | ["L", id, bitsStr] =>
      match bitsStr.toNat?, leanLiterals.lookup id with
      | some bits, some f => (Float.toBits f).toNat == bits
      | _, _ => false
  | _ => false

def expectedSign (neg : Nat) : Float.Model.UnpackedFloat.Sign :=
  if neg == 1 then .negative else .positive

def checkUnpack (line : String) : Bool :=
  match fields line with
  | ["F", _id, bitsStr, negStr, mantStr, expStr] =>
      match bitsStr.toNat?, negStr.toNat?, mantStr.toNat?, expStr.toInt? with
      | some bits, some neg, some mant, some exp =>
          let bv := (UInt64.ofNat bits).toBitVec
          match Float.Model.UnpackedFloat.unpack Float.Model.Format.binary64 bv with
          | .finite s m e _ =>
              s == expectedSign neg && m == mant && e == exp
          | _ => false
      | _, _, _, _ => false
  | ["Z", _id, bitsStr, negStr] =>
      match bitsStr.toNat?, negStr.toNat? with
      | some bits, some neg =>
          let bv := (UInt64.ofNat bits).toBitVec
          match Float.Model.UnpackedFloat.unpack Float.Model.Format.binary64 bv with
          | .zero s => s == expectedSign neg
          | _ => false
      | _, _ => false
  | _ => false

def checkRound (line : String) : Bool :=
  match fields line with
  | ["R", mStr, nStr, roundedStr] =>
      match mStr.toNat?, nStr.toNat?, roundedStr.toNat? with
      | some m, some n, some rounded =>
          let em := Float.Model.UnpackedFloat.ExtendedMantissa.ofMantissaAndAccuracy
            m .exact >>> n
          em.roundedMantissa == rounded
      | _, _, _ => false
  | _ => false

def checkDiv (line : String) : Bool :=
  match fields line with
  | ["V", aStr, bStr, rStr] =>
      match aStr.toNat?, bStr.toNat?, rStr.toNat? with
      | some a, some b, some r =>
          let ua := Float.Model.UnpackedFloat.unpack Float.Model.Format.binary64
            (UInt64.ofNat a).toBitVec
          let ub := Float.Model.UnpackedFloat.unpack Float.Model.Format.binary64
            (UInt64.ofNat b).toBitVec
          let res := Float.Model.UnpackedFloat.div Float.Model.Format.binary64 ua ub
          (Float.Model.UnpackedFloat.pack Float.Model.Format.binary64 res).toNat == r
      | _, _, _ => false
  | _ => false

def checkSpecOp (line : String) : Bool :=
  match fields line with
  | ["W", op, aStr, bStr, rStr] =>
      match aStr.toNat?, bStr.toNat?, rStr.toNat? with
      | some a, some b, some r =>
          let fa := Float.Model.ofBits (UInt64.ofNat a)
          let fb := Float.Model.ofBits (UInt64.ofNat b)
          let res :=
            if op == "+" then fa.add fb
            else if op == "-" then fa.sub fb
            else if op == "*" then fa.mul fb
            else fa.div fb
          res.toBits.toNat == r
      | _, _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "R" :: _ => checkRound line
  | "V" :: _ => checkDiv line
  | "W" :: _ => checkSpecOp line
  | "F" :: _ => checkUnpack line
  | "Z" :: _ => checkUnpack line
  | _ => checkLetter line

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/spectral_round_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  let mut unpackCount := 0
  let mut roundCount := 0
  let mut divCount := 0
  let mut specCount := 0
  for line in ls do
    idx := idx + 1
    match fields line with
    | "F" :: _ => unpackCount := unpackCount + 1
    | "Z" :: _ => unpackCount := unpackCount + 1
    | "R" :: _ => roundCount := roundCount + 1
    | "V" :: _ => divCount := divCount + 1
    | "W" :: _ => specCount := specCount + 1
    | _ => pure ()
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 160}"
  -- Reference the proved concrete rounding theorems so the gate imports and
  -- audits them with the executable model.
  have _ := roundBinary64_zero
  have _ := roundBinary64_roundNearest
  have _ := roundBinary64_exact_of_binade
  have _ := roundBinary64_normal_significand
  have _ := roundBinary64_any_significand
  have _ := unpack_finite_mantissa_lt
  have _ := roundBinary64_unpackedValue
  have _ := roundBinary64_idem
  have _ := Exr.FloatModelRound.extendedMantissa_shift_mantissa
  have _ := Exr.FloatModelRound.extendedMantissa_shift_accuracy
  have _ := Exr.FloatModelRound.extendedMantissa_shift_roundedMantissa_error
  have _ := Exr.FloatModelRound.roundWithAccuracy_binary64_exact_no_shift
  have _ := Exr.FloatModelRound.roundWithAccuracy_binary64_exact_eq_shifted
  have _ := Exr.FloatModelRound.roundWithAccuracy_binary64_exact_value_error
  have _ := Exr.FloatModelRound.unpacked_mul_finite_value_error
  have _ := Exr.FloatModelRound.round_binary64_value_error
  have _ := Exr.FloatModelRound.normalize_binary64_value_error
  have _ := Exr.FloatModelRound.unpacked_add_finite_value_error
  have _ := Exr.FloatModelRound.unpacked_sub_finite_value_error
  have _ := Exr.FloatModelRound.roundWithAccuracy_binary64_real_value_error
  have _ := Exr.FloatModelRound.unpacked_div_finite_value_error
  have _ := Exr.FloatModelRound.accuracyOfFraction_matches
  have _ := Exr.FloatModelRound.packedValue_of_unpack_zero
  have _ := Exr.FloatModelRound.packedValue_of_unpack_finite
  have _ := Exr.FloatModelRound.packedValue_fixed
  have _ := Exr.FloatModelRound.roundBinary64_packedValue
  have _ := Exr.FloatModelRound.unpack_model_add_nan_left
  have _ := Exr.FloatModelRound.unpack_model_add_inf_inf
  have _ := Exr.FloatModelRound.unpack_model_sub_inf_inf_opp
  have _ := Exr.FloatModelRound.unpack_model_sub_zero_zero_opp
  have _ := Exr.FloatModelRound.unpack_model_mul_inf_zero
  have _ := Exr.FloatModelRound.unpack_model_div_zero_zero
  have _ := Exr.FloatModelRound.unpack_pack_of_unpack_model
  have _ := Exr.FloatModelRound.unpack_finite_bounds
  have _ := Exr.FloatModelRound.unpack_pack_finite_roundtrip
  have _ := Exr.FloatModelRound.unpack_model_add_zero_finite
  have _ := Exr.FloatModelRound.unpack_model_sub_zero_finite
  have _ := Exr.FloatModelRound.packedValue_pack_unpack
  have _ := Exr.FloatModelRound.roundToNearestEven_le_add_one
  have _ := Exr.FloatModelRound.shifted_mantissa_lt
  have _ := Exr.FloatModelRound.shifted_rounded_le
  have _ := Exr.FloatModelRound.e1_ge_min
  have _ := Exr.FloatModelRound.roundWithAccuracy_binary64_canonical
  have _ := Exr.FloatModelRound.unpack_model_pack_roundWithAccuracy
  have _ := Exr.FloatModelRound.unpackSign_packComponents'
  have _ := Exr.FloatModelRound.sign_ofBitVec_toBitVec
  have _ := Exr.FloatModelRound.divCore_canonical
  have _ := Exr.FloatModelRound.mul_canonical
  have _ := Exr.FloatModelRound.unpacked_div_pack_roundtrip_or_overflow_of_canonical
  have _ := Exr.FloatModelRound.unpacked_mul_pack_roundtrip_or_overflow
  have _ := Exr.FloatModelRound.roundWithAccuracy_zero_exact
  have _ := Exr.FloatModelRound.packedOrOverflow_of_roundWithAccuracy
  have _ := Exr.FloatModelRound.packedOrOverflow_round
  have _ := Exr.FloatModelRound.packedOrOverflow_normalize
  have _ := Exr.FloatModelRound.packedOrOverflow_add_finite
  have _ := Exr.FloatModelRound.packedOrOverflow_sub_finite
  have _ := Exr.FloatModelRound.packedOrOverflow_add
  have _ := Exr.FloatModelRound.packedOrOverflow_sub
  have _ := Exr.FloatModelRound.unpack_pack_nan_model
  have _ := Exr.FloatModelRound.unpack_pack_inf_model
  have _ := Exr.FloatModelRound.unpack_pack_zero_model
  have _ := Exr.FloatModelRound.roundBinary64_eq_of_grid_close
  have _ := Exr.FloatModelRound.roundWithAccuracy_zero_le_struct
  have _ := Exr.FloatModelRound.pack_roundWithAccuracy_zero_of_le
  have _ := Exr.FloatModelRound.unpacked_div_pack_roundtrip_or_overflow
  have _ := Exr.FloatModelRound.roundBinary64_eq_of_packed_strict
  have _ := Exr.FloatModelRound.binExp_eq_of_bounds
  have _ := Exr.FloatModelRound.binExp_finite_value
  have _ := Exr.FloatModelRound.roundBinary64_eq_of_grid_le_noTie
  have _ := Exr.FloatModelRound.roundWithAccuracy_exact_eq_roundBinary64
  have _ := Exr.FloatModelRound.unpacked_mul_pack_eq_roundBinary64
  have _ := Exr.FloatModelRound.roundBinary64_eq_of_binade
  have _ := Exr.FloatModelRound.round_eq_roundBinary64
  have _ := Exr.FloatModelRound.normalize_eq_roundBinary64
  have _ := Exr.FloatModelRound.unpacked_add_pack_eq_roundBinary64
  have _ := Exr.FloatModelRound.unpacked_sub_pack_eq_roundBinary64
  have _ := Exr.FloatModelRound.unpacked_div_pack_eq_roundBinary64
  have _ := Exr.FloatModelRound.divCore_binExp_quotient
  have _ := Exr.FloatModelRound.divCore_two_pow52_of_binExp
  have _ := Exr.FloatModelRound.unpacked_div_pack_eq_roundBinary64'
  IO.println s!"{ls.length} spectral literal/unpack/round vectors checked ({unpackCount} binary64 unpacks, {roundCount} mantissa-rounds, {divCount} binary64 divisions, {specCount} packed special/finite ops), {bad} mismatches"
  if bad != 0 then throw (IO.userError "spectral rounding literal/unpack mismatch")
