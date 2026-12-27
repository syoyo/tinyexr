/-
  TinyEXR - Lean 4 formalization of the tocio (OpenColorIO) op IR.

  First slice: the op-kind and FixedFunction style enums from tocio.h,
  with the invert-pair convention (_INV = forward + 1) and basic
  decidability. Color-op semantics and lowering come in later slices.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

namespace Tocio

/-- Op kinds in the tocio IR (mirrors toc_op_kind in tocio.h). -/
inductive OpKind where
  | matrix
  | range
  | exponent
  | expLinear
  | log
  | logCamera
  | cdl
  | lut1d
  | lut3d
  | fixedfunc
  | acesOutput
  | noop
  | curve
  deriving Repr, DecidableEq, Inhabited

/-- FixedFunction style ids (mirrors toc_ff_style). _INV variants are forward+1. -/
inductive FfStyle where
  | acesGlow10
  | acesGlow10Inv
  | acesDarkToDim10
  | acesDarkToDim10Inv
  | acesGamutComp13
  | acesGamutComp13Inv
  | rec2100Surround
  | rec2100SurroundInv
  | acesGlow03
  | acesGlow03Inv
  | acesRedMod03
  | acesRedMod03Inv
  | acesRedMod10
  | acesRedMod10Inv
  | rgbToHsv
  | hsvToRgb
  | xyzToXyY
  | xyYToXyz
  | xyzToUvY
  | uvYToXyz
  | xyzToLuv
  | luvToXyz
  | linToPq
  | pqToLin
  | linToHlg
  | hlgToLin
  | linToAppleLog
  | appleLogToLin
  | linToCanonLog2
  | canonLog2ToLin
  | linToCanonLog3
  | canonLog3ToLin
  | linToAdx
  | adxToLin
  | acesToneCurve10
  | acesToneCurve10Inv
  | acesRollWhite10
  | acesRollWhite10Inv
  | linToAcescc
  | acesccToLin
  | rgbToHsyLin
  | hsyLinToRgb
  | rgbToHsyLog
  | hsyLogToRgb
  | rgbToHsyVid
  | hsyVidToRgb
  | linToGammaLog
  | gammaLogToLin
  | linToDoubleLog
  | doubleLogToLin
  deriving Repr, DecidableEq, Inhabited

/-- The C encoding of a style (`toc_ff_style` as an int) back to its tag.
  Ids 0..48 are the styles in header order; anything else is the last one
  (the ACES 2.0 stage ids above 100 are not styles). -/
def ffStyleOfNat : Nat → FfStyle
  | 0 => .acesGlow10 | 1 => .acesGlow10Inv
  | 2 => .acesDarkToDim10 | 3 => .acesDarkToDim10Inv
  | 4 => .acesGamutComp13 | 5 => .acesGamutComp13Inv
  | 6 => .rec2100Surround | 7 => .rec2100SurroundInv
  | 8 => .acesGlow03 | 9 => .acesGlow03Inv
  | 10 => .acesRedMod03 | 11 => .acesRedMod03Inv
  | 12 => .acesRedMod10 | 13 => .acesRedMod10Inv
  | 14 => .rgbToHsv | 15 => .hsvToRgb
  | 16 => .xyzToXyY | 17 => .xyYToXyz
  | 18 => .xyzToUvY | 19 => .uvYToXyz
  | 20 => .xyzToLuv | 21 => .luvToXyz
  | 22 => .linToPq | 23 => .pqToLin
  | 24 => .linToHlg | 25 => .hlgToLin
  | 26 => .linToAppleLog | 27 => .appleLogToLin
  | 28 => .linToCanonLog2 | 29 => .canonLog2ToLin
  | 30 => .linToCanonLog3 | 31 => .canonLog3ToLin
  | 32 => .linToAdx | 33 => .adxToLin
  | 34 => .acesToneCurve10 | 35 => .acesToneCurve10Inv
  | 36 => .acesRollWhite10 | 37 => .acesRollWhite10Inv
  | 38 => .linToAcescc | 39 => .acesccToLin
  | 40 => .rgbToHsyLin | 41 => .hsyLinToRgb
  | 42 => .rgbToHsyLog | 43 => .hsyLogToRgb
  | 44 => .rgbToHsyVid | 45 => .hsyVidToRgb
  | 46 => .linToGammaLog | 47 => .gammaLogToLin
  | 48 => .linToDoubleLog
  | _ => .doubleLogToLin

/-- A style is an inverse variant iff its tag is odd (the _INV slots). -/
def FfStyle.isInv (s : FfStyle) : Bool :=
  match s with
  | .acesGlow10Inv | .acesDarkToDim10Inv | .acesGamutComp13Inv
  | .rec2100SurroundInv | .acesGlow03Inv | .acesRedMod03Inv
  | .acesRedMod10Inv | .pqToLin | .hlgToLin | .hsvToRgb
  | .xyYToXyz | .uvYToXyz | .luvToXyz | .appleLogToLin
  | .canonLog2ToLin | .canonLog3ToLin | .adxToLin
  | .acesToneCurve10Inv | .acesRollWhite10Inv | .acesccToLin
  | .hsyLinToRgb | .hsyLogToRgb | .hsyVidToRgb | .gammaLogToLin | .doubleLogToLin => true
  | _ => false

/-- Forward counterpart of an inverse style is the preceding tag. -/
def FfStyle.forwardOf (s : FfStyle) : FfStyle :=
  if s.isInv then
    match s with
    | .acesGlow10Inv => .acesGlow10
    | .acesDarkToDim10Inv => .acesDarkToDim10
    | .acesGamutComp13Inv => .acesGamutComp13
    | .rec2100SurroundInv => .rec2100Surround
    | .acesGlow03Inv => .acesGlow03
    | .acesRedMod03Inv => .acesRedMod03
    | .acesRedMod10Inv => .acesRedMod10
    | .pqToLin => .linToPq
    | .hlgToLin => .linToHlg
    | .appleLogToLin => .linToAppleLog
    | .canonLog2ToLin => .linToCanonLog2
    | .canonLog3ToLin => .linToCanonLog3
    | .adxToLin => .linToAdx
    | .acesToneCurve10Inv => .acesToneCurve10
    | .acesRollWhite10Inv => .acesRollWhite10
    | .acesccToLin => .linToAcescc
    | .hsyLinToRgb => .rgbToHsyLin
    | .hsyLogToRgb => .rgbToHsyLog
    | .hsyVidToRgb => .rgbToHsyVid
    | .gammaLogToLin => .linToGammaLog
    | .doubleLogToLin => .linToDoubleLog
    | .hsvToRgb => .rgbToHsv
    | .xyYToXyz => .xyzToXyY
    | .uvYToXyz => .xyzToUvY
    | .luvToXyz => .xyzToLuv
    | _ => s
  else s

theorem forwardOf_inv (s : FfStyle) (h : s.isInv = true) :
    (s.forwardOf).isInv = false := by
  cases s <;> simp [FfStyle.isInv, FfStyle.forwardOf] at h ⊢

/-- Forward styles are not inverse. -/
theorem forward_not_inv (s : FfStyle) (h : s.isInv = false) :
    s.forwardOf = s := by
  cases s <;> simp [FfStyle.isInv, FfStyle.forwardOf] at h ⊢

/-- For every inverse style, forwardOf yields a non-inverse style. -/
theorem inv_forward_not_inv (s : FfStyle) (h : s.isInv = true) :
    (s.forwardOf).isInv = false := by
  cases s <;> simp [FfStyle.isInv, FfStyle.forwardOf] at h ⊢

end Tocio