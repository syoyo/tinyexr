/-
  TinyEXR - Lean 4 formalization of the tocio processor lowering
  (`toc_processor.c`): numeric op parameters.

  These helpers pin the *numeric* side of the processor build: matrix
  inversion (`toc_inv4x4`, generated here with the C's exact evaluation
  order), `read_vec`/`read_scalar` parameter reads, MonCurve parameter
  derivation, Log/LogCamera fields, the CDL inverse decomposition
  (saturation matrix, inverse power, inverse slope/offset) and the
  Range inverse. All arithmetic is IEEE single precision on bit
  patterns, so `tocio-proc-params-diff` compares parameter recipes
  byte-for-byte.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Tocio.ConfigQuery
import Tocio.CodegenC

namespace Tocio

set_option linter.unusedVariables false

/-! ## Scalar parsing (`toc_parse_float`) -/

def isDigit (c : Char) : Bool := c ≥ '0' && c ≤ '9'

def digitVal (c : Char) : Float := (c.toNat - '0'.toNat).toFloat

/-- The fractional part: digits after the point, each divided by the
running power of ten (the C's `frac` accumulation). -/
def parseFrac : List Char → Float → Float
  | [], _ => 0.0
  | c :: rest, sc => digitVal c / sc + parseFrac rest (sc * 10.0)

/-- `toc_parse_float`'s grammar (leading spaces/commas, optional sign,
digits with an optional fraction, optional exponent). -/
def parseCfgFloat (s : String) : Option Float :=
  let cs := s.toList.dropWhile
    (fun c => c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',')
  let (neg, cs) :=
    match cs with
    | '-' :: r => (true, r)
    | '+' :: r => (false, r)
    | r => (false, r)
  let intPart := cs.takeWhile isDigit
  let cs1 := cs.drop intPart.length
  let (fracPart, cs2) :=
    match cs1 with
    | '.' :: r => (r.takeWhile isDigit, r.drop (r.takeWhile isDigit).length)
    | _ => ([], cs1)
  if intPart.isEmpty && fracPart.isEmpty then none
  else
    let v := intPart.foldl (fun a c => a * 10.0 + digitVal c) 0.0
    let frac := parseFrac fracPart 10.0
    let base := (v + frac) * (if neg then -1.0 else 1.0)
    match cs2 with
    | 'e' :: r => applyExp base r
    | 'E' :: r => applyExp base r
    | _ => some base
where
  applyExp (base : Float) (r : List Char) : Option Float :=
    let (esign, r) :=
      match r with
      | '-' :: r' => (true, r')
      | '+' :: r' => (false, r')
      | r' => (false, r')
    let ds := r.takeWhile isDigit
    if ds.isEmpty then some base
    else
      let exp := ds.foldl (fun a c => if a < 10000 then a * 10 + (c.toNat - '0'.toNat) else a) 0
      let m := (List.range (min exp 400)).foldl (fun a _ => a * 10.0) 1.0
      some (if esign then base / m else base * m)

/-- YAML 1.1 special floats accepted by yaml-cpp in OCIO config scalars:
 * `[+-]?.inf` / `[+-]?.Inf` / `[+-]?.INF` and `.nan` / `.NaN` / `.NAN`
 * (no sign on nan). Returned as Float32 bit patterns so they bypass the
 * opaque `Float.toFloat32` conversion. -/
def yamlSpecialF32 (s : String) : Option FB :=
  let blank (c : Char) : Bool := c == ' ' || c == '\t' || c == '\r' || c == '\n'
  let cs0 := s.toList.dropWhile blank
  let (neg, cs1) := match cs0 with
    | '-' :: r => (true, r)
    | '+' :: r => (false, r)
    | r => (false, r)
  match cs1 with
  | '.' :: r =>
    if (r.drop 3).all blank then
      match r.take 3 with
      | ['i', 'n', 'f'] | ['I', 'n', 'f'] | ['I', 'N', 'F'] =>
        some (if neg then 0xff800000 else 0x7f800000)
      | ['n', 'a', 'n'] | ['N', 'a', 'N'] | ['N', 'A', 'N'] =>
        if neg then none else some 0x7fc00000
      | _ => none
    else none
  | _ => none

/-! ## Float helpers on bit patterns -/

/-- `scalar_to_float`: YAML 1.1 specials first, then the decimal grammar. -/
def cfgFloatF32 (s : String) : Option FB :=
  yamlSpecialF32 s <|> (parseCfgFloat s).map (fun d => fbits (Float.toFloat32 d))

def fuget (l : List FB) (i : Nat) : FB := l.getD i 0
def fadd (a b : FB) : FB := fbits (f32of a + f32of b)
def fsub (a b : FB) : FB := fbits (f32of a - f32of b)
def fmul (a b : FB) : FB := fbits (f32of a * f32of b)
def fdiv (a b : FB) : FB := fbits (f32of a / f32of b)
def fneg (a : FB) : FB := fbits (-(f32of a))
def fzero (a : FB) : Bool := f32of a == 0.0
def fconst (x : Float32) : FB := fbits x
def fIsInf (a : FB) : Bool := (a &&& 0x7fffffff) == 0x7f800000
def fIsNaN (a : FB) : Bool := (a &&& 0x7fffffff) > 0x7f800000

/-- `1.0f / x` (or `1.0f` when x is zero), the C's guard pattern. -/
def finv (a : FB) : FB := if fzero a then fbits (1.0 : Float32) else fdiv (fbits (1.0 : Float32)) a

/-- The node's `!<Tag>`. -/
def tagOf : YTree → Option String
  | .scalar t _ => t
  | .seq t _ => t
  | .map t _ => t

/-- A float scalar's value (parse failure or non-scalar -> 0). -/
def nodeFloat (o : Option YTree) : FB :=
  match o with
  | some (.scalar _ s) => (cfgFloatF32 s).getD 0
  | _ => 0

/-- `is_null_node`: an empty scalar or YAML's null. -/
def isNullNode : YTree → Bool
  | .scalar _ s => s == "" || s == "~" || s == "null"
  | _ => false

/-- `read_vec`: fills `maxn` entries from a sequence (lanes past the
sequence keep the default) or broadcasts a scalar; returns the count the
C reports. -/
def readVec (node : YTree) (key : String) (maxn : Nat) (dflt : List FB) :
    List FB × Nat :=
  match node.mapGet key with
  | none => (dflt, 0)
  | some (.seq _ xs) =>
    let n := min xs.length maxn
    let vals := (List.range maxn).map (fun i =>
      if i < n then nodeFloat (xs[i]?) else fuget dflt i)
    (vals, n)
  | some (.scalar t s) =>
    if isNullNode (.scalar t s) then (dflt, 0) else
    let f : FB := (cfgFloatF32 s).getD 0
    ((List.range maxn).map (fun _ => f), 1)
  | _ => (dflt, 0)

/-- `read_vec2`: snake_case first, then camelCase. -/
def readVec2 (node : YTree) (snake camel : String) (maxn : Nat) (dflt : List FB) :
    List FB × Nat :=
  let (v, n) := readVec node snake maxn dflt
  if n != 0 then (v, n) else readVec node camel maxn dflt

/-- `read_scalar`: the default when the key is absent or unparsable. -/
def readScalarD (node : YTree) (key : String) (dflt : FB) : FB :=
  match node.mapGet key with
  | some (.scalar _ s) =>
    (cfgFloatF32 s).getD dflt
  | _ => dflt

/-- Is it a scalar that parses as a number? -/
def scalarNumeric (o : Option YTree) : Bool :=
  match o with
  | some (.scalar _ s) => (cfgFloatF32 s).isSome
  | _ => false

/-! ## Every number must be readable (`numbers_ok`) -/

/-- `NUMBER_KEYS`: the values are numbers, lists of numbers, or a map of those. -/
def numberKeys : List String :=
  ["matrix", "offset", "value", "gamma", "base", "log_side_slope", "logSideSlope",
   "log_side_offset", "logSideOffset", "lin_side_slope", "linSideSlope", "lin_side_offset",
   "linSideOffset", "lin_side_break", "linSideBreak", "linear_slope", "linearSlope",
   "slope", "power", "saturation", "sat", "min_in_value", "minInValue", "max_in_value",
   "maxInValue", "min_out_value", "minOutValue", "max_out_value", "maxOutValue", "params",
   "vars", "exposure", "contrast", "pivot", "log_exposure_step", "log_midway_gray",
   "brightness", "lift", "gain", "clamp", "s_contrast", "blacks", "shadows", "midtones",
   "highlights", "whites", "red", "green", "blue", "hue_hue", "hue_sat", "hue_lum",
   "lum_sat", "sat_sat", "lum_lum", "sat_lum", "hue_fx", "rgb", "master", "black", "white",
   "start", "center", "width", "control_points", "slopes"]

/-- `is_number`: is all of the text one decimal number? -/
def isNumberText (s : String) : Bool :=
  (yamlSpecialF32 s).isSome ||
  let blank (c : Char) : Bool := c == ' ' || c == '\t' || c == '\r' || c == '\n'
  let sign (cs : List Char) : List Char := match cs with
    | '+' :: r | '-' :: r => r
    | r => r
  let cs := sign (s.toList.dropWhile blank)
  let whole := cs.takeWhile isDigit
  let cs := cs.drop whole.length
  let (frac, cs) := match cs with
    | '.' :: r => (r.takeWhile isDigit, r.dropWhile isDigit)
    | _ => ([], cs)
  let rest : Option (List Char) := match cs with
    | 'e' :: r | 'E' :: r =>
      let r := sign r
      if (r.takeWhile isDigit).isEmpty then none else some (r.dropWhile isDigit)
    | _ => some cs
  !(whole.isEmpty && frac.isEmpty) && (match rest with
    | some r => r.all blank
    | none => false)

def isNumberNode : YTree → Bool
  | .scalar _ s => isNumberText s
  | _ => false

/-- `numbers_ok`, for a map inside the transform and then for the transform. -/
def numbersOkIn (sub : YTree → Bool) (node : YTree) : Bool :=
  numberKeys.all (fun k => match node.mapGet k with
    | none => true
    | some v => isNullNode v || (match v with
      | .scalar .. => isNumberNode v
      | .seq _ xs => xs.all isNumberNode
      | .map .. => sub v))
def numbersOk (node : YTree) : Bool := numbersOkIn (numbersOkIn (fun _ => true)) node

/-- `NUMBER_SHAPES`: transform (empty for all), key, list length (0 = any, 1 = no list)
and whether one number is allowed. -/
def numberShapes : List (String × String × Nat × Bool) :=
  [("MatrixTransform", "matrix", 16, false),
   ("MatrixTransform", "offset", 4, false),
   ("ExponentTransform", "value", 4, true),
   ("ExponentWithLinearTransform", "gamma", 4, true),
   ("ExponentWithLinearTransform", "offset", 4, true),
   ("CDLTransform", "slope", 3, false),
   ("CDLTransform", "offset", 3, false),
   ("CDLTransform", "power", 3, false),
   ("CDLTransform", "saturation", 1, true),
   ("CDLTransform", "sat", 1, true),
   ("AllocationTransform", "vars", 0, false),
   ("", "log_side_slope", 3, true),
   ("", "logSideSlope", 3, true),
   ("", "log_side_offset", 3, true),
   ("", "logSideOffset", 3, true),
   ("", "lin_side_slope", 3, true),
   ("", "linSideSlope", 3, true),
   ("", "lin_side_offset", 3, true),
   ("", "linSideOffset", 3, true),
   ("", "lin_side_break", 3, true),
   ("", "linSideBreak", 3, true),
   ("", "linear_slope", 3, true),
   ("", "linearSlope", 3, true),
   ("", "base", 1, true),
   ("", "min_in_value", 1, true),
   ("", "minInValue", 1, true),
   ("", "max_in_value", 1, true),
   ("", "maxInValue", 1, true),
   ("", "min_out_value", 1, true),
   ("", "minOutValue", 1, true),
   ("", "max_out_value", 1, true),
   ("", "maxOutValue", 1, true),
   ("ExposureContrastTransform", "exposure", 1, true),
   ("ExposureContrastTransform", "log_exposure_step", 1, true),
   ("ExposureContrastTransform", "log_midway_gray", 1, true),
   ("ExposureContrastTransform", "contrast", 1, true),
   ("ExposureContrastTransform", "gamma", 1, true),
   ("ExposureContrastTransform", "pivot", 1, true)]

/-- `shapes_ok`. -/
def shapesOk (node : YTree) (tag : String) : Bool :=
  numberShapes.all (fun (t, k, count, one) =>
    if t != "" && t != tag then true else match node.mapGet k with
    | none => true
    | some v => isNullNode v || (match v with
      | .scalar .. => one
      | .seq _ xs => count != 1 && (count == 0 || xs.length == count)
      | .map .. => false))

/-! ## 4x4 inversion and matvec (`toc_inv4x4`, `matvec4`) -/

/-- `toc_inv4x4` with the C's exact evaluation order (row-major input). -/
def inv4x4 (m : List FB) : Option (List FB) :=
  let g (i : Nat) := fuget m i
  let i0 := (fsub (fadd (fadd (fsub (fsub (fmul (fmul (g 5) (g 10)) (g 15)) (fmul (fmul (g 5) (g 11)) (g 14))) (fmul (fmul (g 9) (g 6)) (g 15))) (fmul (fmul (g 9) (g 7)) (g 14))) (fmul (fmul (g 13) (g 6)) (g 11))) (fmul (fmul (g 13) (g 7)) (g 10)))
  let i1 := (fadd (fsub (fsub (fadd (fadd (fmul (fmul (fneg (g 1)) (g 10)) (g 15)) (fmul (fmul (g 1) (g 11)) (g 14))) (fmul (fmul (g 9) (g 2)) (g 15))) (fmul (fmul (g 9) (g 3)) (g 14))) (fmul (fmul (g 13) (g 2)) (g 11))) (fmul (fmul (g 13) (g 3)) (g 10)))
  let i2 := (fsub (fadd (fadd (fsub (fsub (fmul (fmul (g 1) (g 6)) (g 15)) (fmul (fmul (g 1) (g 7)) (g 14))) (fmul (fmul (g 5) (g 2)) (g 15))) (fmul (fmul (g 5) (g 3)) (g 14))) (fmul (fmul (g 13) (g 2)) (g 7))) (fmul (fmul (g 13) (g 3)) (g 6)))
  let i3 := (fadd (fsub (fsub (fadd (fadd (fmul (fmul (fneg (g 1)) (g 6)) (g 11)) (fmul (fmul (g 1) (g 7)) (g 10))) (fmul (fmul (g 5) (g 2)) (g 11))) (fmul (fmul (g 5) (g 3)) (g 10))) (fmul (fmul (g 9) (g 2)) (g 7))) (fmul (fmul (g 9) (g 3)) (g 6)))
  let i4 := (fadd (fsub (fsub (fadd (fadd (fmul (fmul (fneg (g 4)) (g 10)) (g 15)) (fmul (fmul (g 4) (g 11)) (g 14))) (fmul (fmul (g 8) (g 6)) (g 15))) (fmul (fmul (g 8) (g 7)) (g 14))) (fmul (fmul (g 12) (g 6)) (g 11))) (fmul (fmul (g 12) (g 7)) (g 10)))
  let i5 := (fsub (fadd (fadd (fsub (fsub (fmul (fmul (g 0) (g 10)) (g 15)) (fmul (fmul (g 0) (g 11)) (g 14))) (fmul (fmul (g 8) (g 2)) (g 15))) (fmul (fmul (g 8) (g 3)) (g 14))) (fmul (fmul (g 12) (g 2)) (g 11))) (fmul (fmul (g 12) (g 3)) (g 10)))
  let i6 := (fadd (fsub (fsub (fadd (fadd (fmul (fmul (fneg (g 0)) (g 6)) (g 15)) (fmul (fmul (g 0) (g 7)) (g 14))) (fmul (fmul (g 4) (g 2)) (g 15))) (fmul (fmul (g 4) (g 3)) (g 14))) (fmul (fmul (g 12) (g 2)) (g 7))) (fmul (fmul (g 12) (g 3)) (g 6)))
  let i7 := (fsub (fadd (fadd (fsub (fsub (fmul (fmul (g 0) (g 6)) (g 11)) (fmul (fmul (g 0) (g 7)) (g 10))) (fmul (fmul (g 4) (g 2)) (g 11))) (fmul (fmul (g 4) (g 3)) (g 10))) (fmul (fmul (g 8) (g 2)) (g 7))) (fmul (fmul (g 8) (g 3)) (g 6)))
  let i8 := (fsub (fadd (fadd (fsub (fsub (fmul (fmul (g 4) (g 9)) (g 15)) (fmul (fmul (g 4) (g 11)) (g 13))) (fmul (fmul (g 8) (g 5)) (g 15))) (fmul (fmul (g 8) (g 7)) (g 13))) (fmul (fmul (g 12) (g 5)) (g 11))) (fmul (fmul (g 12) (g 7)) (g 9)))
  let i9 := (fadd (fsub (fsub (fadd (fadd (fmul (fmul (fneg (g 0)) (g 9)) (g 15)) (fmul (fmul (g 0) (g 11)) (g 13))) (fmul (fmul (g 8) (g 1)) (g 15))) (fmul (fmul (g 8) (g 3)) (g 13))) (fmul (fmul (g 12) (g 1)) (g 11))) (fmul (fmul (g 12) (g 3)) (g 9)))
  let i10 := (fsub (fadd (fadd (fsub (fsub (fmul (fmul (g 0) (g 5)) (g 15)) (fmul (fmul (g 0) (g 7)) (g 13))) (fmul (fmul (g 4) (g 1)) (g 15))) (fmul (fmul (g 4) (g 3)) (g 13))) (fmul (fmul (g 12) (g 1)) (g 7))) (fmul (fmul (g 12) (g 3)) (g 5)))
  let i11 := (fadd (fsub (fsub (fadd (fadd (fmul (fmul (fneg (g 0)) (g 5)) (g 11)) (fmul (fmul (g 0) (g 7)) (g 9))) (fmul (fmul (g 4) (g 1)) (g 11))) (fmul (fmul (g 4) (g 3)) (g 9))) (fmul (fmul (g 8) (g 1)) (g 7))) (fmul (fmul (g 8) (g 3)) (g 5)))
  let i12 := (fadd (fsub (fsub (fadd (fadd (fmul (fmul (fneg (g 4)) (g 9)) (g 14)) (fmul (fmul (g 4) (g 10)) (g 13))) (fmul (fmul (g 8) (g 5)) (g 14))) (fmul (fmul (g 8) (g 6)) (g 13))) (fmul (fmul (g 12) (g 5)) (g 10))) (fmul (fmul (g 12) (g 6)) (g 9)))
  let i13 := (fsub (fadd (fadd (fsub (fsub (fmul (fmul (g 0) (g 9)) (g 14)) (fmul (fmul (g 0) (g 10)) (g 13))) (fmul (fmul (g 8) (g 1)) (g 14))) (fmul (fmul (g 8) (g 2)) (g 13))) (fmul (fmul (g 12) (g 1)) (g 10))) (fmul (fmul (g 12) (g 2)) (g 9)))
  let i14 := (fadd (fsub (fsub (fadd (fadd (fmul (fmul (fneg (g 0)) (g 5)) (g 14)) (fmul (fmul (g 0) (g 6)) (g 13))) (fmul (fmul (g 4) (g 1)) (g 14))) (fmul (fmul (g 4) (g 2)) (g 13))) (fmul (fmul (g 12) (g 1)) (g 6))) (fmul (fmul (g 12) (g 2)) (g 5)))
  let i15 := (fsub (fadd (fadd (fsub (fsub (fmul (fmul (g 0) (g 5)) (g 10)) (fmul (fmul (g 0) (g 6)) (g 9))) (fmul (fmul (g 4) (g 1)) (g 10))) (fmul (fmul (g 4) (g 2)) (g 9))) (fmul (fmul (g 8) (g 1)) (g 6))) (fmul (fmul (g 8) (g 2)) (g 5)))
  let det := (fadd (fadd (fadd (fmul (g 0) i0) (fmul (g 1) i4)) (fmul (g 2) i8)) (fmul (g 3) i12))
  if fzero det then none
  else
    let d := fdiv (fbits (1.0 : Float32)) det
    some [(fmul i0 d), (fmul i1 d), (fmul i2 d), (fmul i3 d),
          (fmul i4 d), (fmul i5 d), (fmul i6 d), (fmul i7 d),
          (fmul i8 d), (fmul i9 d), (fmul i10 d), (fmul i11 d),
          (fmul i12 d), (fmul i13 d), (fmul i14 d), (fmul i15 d)]

def matvec4 (m v : List FB) : List FB :=
  (List.range 4).map (fun r =>
    fadd (fadd (fmul (fuget m (r * 4)) (fuget v 0))
               (fmul (fuget m (r * 4 + 1)) (fuget v 1)))
         (fadd (fmul (fuget m (r * 4 + 2)) (fuget v 2))
               (fmul (fuget m (r * 4 + 3)) (fuget v 3))))

/-- Suffix test (the C's `ends_with`). -/
def endsWithS (s suf : String) : Bool :=
  let sl := s.toList
  let fl := suf.toList
  fl.length <= sl.length && sl.drop (sl.length - fl.length) == fl

/-- `MonCurve` parameters from (gamma, offset): scale, offset, gamma,
breakpoint, slope (C `moncurve_params`, double intermediates). -/
def moncurve (gamma offset : FB) : List FB :=
  let G : Float := if (f32of gamma).toFloat < 1.000001 then 1.000001 else (f32of gamma).toFloat
  let O : Float := if (f32of offset).toFloat < 1e-6 then 1e-6 else (f32of offset).toFloat
  let a := (G - 1.0) / O
  let b := O * G / ((G - 1.0) * (1.0 + O))
  let f (x : Float) : FB := fbits (Float.toFloat32 x)
  let slope := a * (powf (Float.toFloat32 b) (Float.toFloat32 G)).toFloat
  [f (1.0 / (1.0 + O)), f (O / (1.0 + O)), f G, f (O / (G - 1.0)), f slope]

/-- Row-major to column-major (the C stores the transpose of the config
matrix). -/
def transpose4 (m : List FB) : List FB :=
  (List.range 16).map (fun i => fuget m ((i % 4) * 4 + i / 4))

/-- `toc_invert_op` on a Range op: the inverse `(scale, offset, min, max)`.
The inverse clamps to the forward *input* bounds, so the forward output
bounds are mapped back through the inverse; unbounded sides (the C
compares against +-3.0e38, not the 3.4e38 marker) stay unbounded. -/
def invertRange (scale offset lo hi : List FB) :
    List FB × List FB × List FB × List FB :=
  let ns := scale.map finv
  let no := (List.zip offset ns).map (fun (o, s) => fmul (fneg o) s)
  let thrHi : FB := fconst 3.0e38
  let thrLo : FB := fconst (-3.0e38)
  let aOf (i : Nat) : FB :=
    let l := fuget lo i
    if f32of l <= f32of thrLo then l
    else fadd (fmul l (fuget ns i)) (fuget no i)
  let bOf (i : Nat) : FB :=
    let h := fuget hi i
    if f32of h >= f32of thrHi then h
    else fadd (fmul h (fuget ns i)) (fuget no i)
  let newMin := (List.range 4).map (fun i =>
    if f32of (aOf i) < f32of (bOf i) then aOf i else bOf i)
  let newMax := (List.range 4).map (fun i =>
    if f32of (aOf i) < f32of (bOf i) then bOf i else aOf i)
  (ns, no, newMin, newMax)

end Tocio
