/-
  TinyEXR - Lean 4 formalization of the tocio processor build
  (`toc_processor.c`): config + endpoints -> flat op list.

  The model pins the pipeline *construction*: which ops appear and in
  which order for a colorspace->colorspace conversion and for a
  display/view view build (transform walk with groups/directions,
  colorspace references, fixed-function styles, reference-space bridging
  through the default view transform, view looks with their process
  space, shared views, `<USE_DISPLAY_NAME>`), together with the numeric
  parameters each lowering produces (see `Tocio/ProcessorParams.lean`).

  Numeric parameters are covered bit-for-bit by
  `make tocio-proc-params-diff`; the kernel gates cover op semantics.
  FileTransform is modelled through a file-reader map (extension
  dispatch and content sniffing to the SPI/CLF loaders, converted into
  LUT ops). BuiltinTransform styles expand through
  `Tocio.Builtins.builtinExpand` (matrices, log curves, derived
  colorimetry, display/camera builtins, ACES 2.0 output chains).
  `.cube` and CSP payloads route through `Tocio.CubeFile` / `Tocio.Csp`;
  the C's unrecognized-text cube fallback stays outside the model.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Tocio.Builtins
import Tocio.FixedFunc
import Tocio.Grading
import Tocio.SpiFile
import Tocio.Clf
import Tocio.CubeFile
import Tocio.Csp

namespace Tocio

set_option linter.unusedVariables false

/-! ## Fixed-function styles (`toc_lower_fixedfunc`) -/

/-- Style id per lower-case style name (`FF_NAMES`): OCIO's own spellings, then
the ones only tocio accepts. -/
def ffStyleIdLower : String → Option Nat
  | "aces_redmod03" => some 10
  | "aces_redmod10" => some 12
  | "aces_glow03" => some 8
  | "aces_glow10" => some 0
  | "aces_darktodim10" => some 2
  | "aces_gamutcomp13" => some 4
  | "rec2100_surround" => some 6
  | "rgb_to_hsv" => some 14
  | "xyz_to_xyy" => some 16
  | "xyz_to_uvy" => some 18
  | "xyz_to_luv" => some 20
  | "lin_to_pq" => some 22
  | "rgb_to_hsy_lin" => some 40
  | "rgb_to_hsy_log" => some 42
  | "rgb_to_hsy_vid" => some 44
  | "lin_to_gammalog" => some 46
  | "lin_to_doublelog" => some 48
  | "aces2_outputtransform" => some 100 -- 100 + 2 * stage of the ACES 2.0 op
  | "aces2_rgb_to_jmh" => some 102
  | "aces2_tonescalecompress" => some 104
  | "aces2_gamutcompress" => some 106
  | "aces_red_mod_03" => some 10
  | "aces_red_mod_10" => some 12
  | "aces_glow_03" => some 8
  | "aces_glow_10" => some 0
  | "aces_dark_to_dim_10" => some 2
  | "aces_gamut_comp_13" => some 4
  | "rec2100surround" => some 6
  | "hsv_to_rgb" => some 15
  | "xyy_to_xyz" => some 17
  | "uvy_to_xyz" => some 19
  | "luv_to_xyz" => some 21
  | _ => none

/-- OCIO compares style names without case. -/
def ffStyleId (s : String) : Option Nat := ffStyleIdLower s.toLower

def ffInvert (id : Nat) : Nat := if id % 2 == 0 then id + 1 else id - 1

/-! ## Color-space hooks -/

/-- `cs_is_data`: the (role-resolved) colorspace is flagged `isdata`. -/
def isDataCs (root : YTree) (name : String) : Bool :=
  match findColorspace root (resolveRole root name) with
  | some cs => isData cs
  | none => false

/-- `cs_ref_domain`: `true` for display-referred. Explicit display
attributes win, then explicit scene/v1 attributes, then the section the
colorspace was declared in. -/
def refDomain (root : YTree) (name : String) : Bool :=
  let rn := resolveRole root name
  match findColorspace root rn with
  | none => false
  | some cs =>
    if (cs.mapGet "to_display_reference").isSome ||
       (cs.mapGet "from_display_reference").isSome then true
    else if (cs.mapGet "to_scene_reference").isSome ||
            (cs.mapGet "from_scene_reference").isSome ||
            (cs.mapGet "to_reference").isSome ||
            (cs.mapGet "from_reference").isSome then false
    else inDisplaySection root rn

/-- `toc_cfg_cs_transform` as a node plus its invert flag. -/
def csTransformNode (cs : YTree) (wantToRef : Bool) : Option (YTree × Bool) :=
  let toAttr := firstPresent cs
    ["to_reference", "to_scene_reference", "to_display_reference"]
  let fromAttr := firstPresent cs
    ["from_reference", "from_scene_reference", "from_display_reference"]
  let pick (a : String) (inv : Bool) : Option (YTree × Bool) :=
    (cs.mapGet a).map (fun n => (n, inv))
  if wantToRef then
    match toAttr with
    | some a => pick a false
    | none => match fromAttr with
              | some a => pick a true
              | none => none
  else
    match fromAttr with
    | some a => pick a false
    | none => match toAttr with
              | some a => pick a true
              | none => none

/-! ## Numeric lowering (`toc_lower_transform`, `toc_lower_fixedfunc`) -/

/-- `read_scalar`-based Range parameter. -/
def scalarFloat (o : Option YTree) : Float :=
  match o with
  | some (.scalar _ s) => (parseCfgFloat s).getD 0.0
  | _ => 0.0

def zeros (n : Nat) : List FB := List.replicate n 0

def lowerMatrix (node : YTree) (invert : Bool) : Except String (List COp) :=
  let ident : List FB := [fconst 1, 0, 0, 0, 0, fconst 1, 0, 0, 0, 0, fconst 1, 0,
    0, 0, 0, fconst 1]
  let (rm0, cnt) := readVec node "matrix" 16 ident
  let rm := if cnt == 16 then rm0 else ident
  let (off, _) := readVec node "offset" 4 (zeros 4)
  if !invert then .ok [.matrix (transpose4 rm) off]
  else
    match inv4x4 rm with
    | none => .error "NONINVERTIBLE"
    | some inv =>
      let tmp := matvec4 inv off
      .ok [.matrix (transpose4 inv) (tmp.map fneg)]

/-- `read_negative_style`: the C `mirror` value for an exponent transform. -/
def negativeStyle (node : YTree) (moncurve : Bool) : Except String Nat :=
  match (getScalar node "style").map String.toLower with
  | none => .ok 0
  | some s =>
    if s == (if moncurve then "linear" else "clamp") then .ok 0
    else if s == "mirror" then .ok 1
    else if !moncurve && s == "pass_thru" then .ok 2
    else .error "UNSUPPORTED"

def lowerExponent (node : YTree) (invert : Bool) : Except String (List COp) :=
  let (e, _) := readVec node "value" 4 [fconst 1, fconst 1, fconst 1, fconst 1]
  let e' := if invert then e.map finv else e
  (negativeStyle node false).map (fun neg => [.exponent e' neg])

def lowerExpLinear (node : YTree) (invert : Bool) : Except String (List COp) :=
  let (gamma, _) := readVec node "gamma" 4 [fconst 1, fconst 1, fconst 1, fconst 1]
  let (offset, _) := readVec node "offset" 4 (zeros 4)
  let mc := (List.range 4).map (fun i => moncurve (fuget gamma i) (fuget offset i))
  let col (j : Nat) : List FB := mc.map (fun l => fuget l j)
  (negativeStyle node true).map (fun neg =>
    [.expLinear (col 0) (col 1) (col 2) (col 3) (col 4) invert (neg == 1)])

def lowerLog (node : YTree) (invert : Bool) : Except String (List COp) :=
  let base := readScalarD node "base" (fconst 2)
  let (ls, _) := readVec2 node "log_side_slope" "logSideSlope" 3 [fconst 1, fconst 1, fconst 1]
  let (lo, _) := readVec2 node "log_side_offset" "logSideOffset" 3 (zeros 3)
  let (ns, _) := readVec2 node "lin_side_slope" "linSideSlope" 3 [fconst 1, fconst 1, fconst 1]
  let (no, _) := readVec2 node "lin_side_offset" "linSideOffset" 3 (zeros 3)
  .ok [.log ls lo ns no base invert]

def lowerLogCamera (node : YTree) (invert : Bool) : Except String (List COp) :=
  let base := readScalarD node "base" (fconst 2)
  let (ls, _) := readVec2 node "log_side_slope" "logSideSlope" 3 [fconst 1, fconst 1, fconst 1]
  let (lo, _) := readVec2 node "log_side_offset" "logSideOffset" 3 (zeros 3)
  let (ns, _) := readVec2 node "lin_side_slope" "linSideSlope" 3 [fconst 1, fconst 1, fconst 1]
  let (no, _) := readVec2 node "lin_side_offset" "linSideOffset" 3 (zeros 3)
  let (brk, bn) := readVec2 node "lin_side_break" "linSideBreak" 3 (zeros 3)
  if bn == 0 then .error "PARSE"
  else
    let (lslRaw, ln) := readVec2 node "linear_slope" "linearSlope" 3 (zeros 3)
    let lnb := fmul (fbits (log2f (f32of base))) (fconst 0.6931471805599453)
    let chan (i : Nat) : FB × FB :=
      let xb := fadd (fmul (fuget ns i) (fuget brk i)) (fuget no i)
      let xbsafe := if f32of xb > 0.0 then xb else fconst 1e-30
      let yb := fadd (fmul (fuget ls i)
        (fdiv (fbits (log2f (f32of xbsafe))) (fbits (log2f (f32of base))))) (fuget lo i)
      let lsl := if ln != 0 then fuget lslRaw i
                 else fdiv (fmul (fuget ls i) (fuget ns i))
                        (fmul (if f32of xb != 0.0 then xb else fconst 1e-30) lnb)
      (lsl, fsub yb (fmul lsl (fuget brk i)))
    let pairs := (List.range 3).map chan
    let lsl := pairs.map (·.1)
    let loff := pairs.map (·.2)
    .ok [.logCamera ls lo ns no brk lsl loff base invert]

/-- `push_saturation`: about Rec.709 luma, as a matrix (col-major). -/
def saturationOp (sat : FB) : COp :=
  let luma : List FB := [fconst 0.2126, fconst 0.7152, fconst 0.0722]
  .matrix ((List.range 16).map (fun idx =>
    let i := idx % 4
    let j := idx / 4
    if i < 3 && j < 3 then
      fadd (if i == j then sat else 0) (fmul (fsub (fconst 1) sat) (fuget luma j))
    else if idx == 15 then fconst 1 else 0)) (zeros 4)

def rgbx (v : List FB) (alpha : FB) : List FB := v.take 3 ++ [alpha]

/-- `push_slope_offset`: RGB * s + o, clamped to 0..1 if `clampv`. -/
def slopeOffsetOp (s o : List FB) (clampv : Bool) : COp :=
  let lo : FB := if clampv then 0 else fconst (-3.4e38)
  let hi : FB := if clampv then fconst 1 else fconst 3.4e38
  .range (rgbx s (fconst 1)) (rgbx o 0) [lo, lo, lo, fconst (-3.4e38)]
    [hi, hi, hi, fconst 3.4e38] clampv clampv

/-- `cdl_rcp`: divisors below 0.01 count as 0.01. -/
def cdlRcp (v : FB) : FB :=
  fdiv (fconst 1) (if f32of v > f32of (fconst 0.01) then v else fconst 0.01)

/-- `toc_push_cdl`. -/
def pushCdlOps (sl of pw : List FB) (sat : FB) (clampv invert : Bool) : List COp :=
  if !invert then [.cdl sl of pw sat (zeros 3) clampv false]
  else
    let one : List FB := [fconst 1, fconst 1, fconst 1]
    let clamp01 : List COp := if clampv then [slopeOffsetOp one (zeros 3) true] else []
    let s := sl.map cdlRcp
    let o := (List.zip of s).map (fun (a, b) => fmul (fneg a) b)
    clamp01 ++ [saturationOp (cdlRcp sat)] ++ clamp01 ++
      [.exponent (rgbx (pw.map cdlRcp) (fconst 1)) (if clampv then 0 else 2),
       slopeOffsetOp s o clampv]

/-- `push_cdl_v1`: a version 1 config clamps only below 0, before the power. -/
def pushCdlV1 (sl of pw : List FB) (sat : FB) (invert : Bool) : Except String (List COp) :=
  if !invert then
    .ok [slopeOffsetOp sl of false, .exponent (rgbx pw (fconst 1)) 0, saturationOp sat]
  else if fzero sat || sl.any fzero || pw.any fzero then .error "NONINVERTIBLE"
  else
    let s := sl.map finv
    let o := (List.zip of s).map (fun (a, b) => fmul (fneg a) b)
    .ok [saturationOp (finv sat), .exponent (rgbx (pw.map finv) (fconst 1)) 0,
      slopeOffsetOp s o false]

/-- `profile_is_v1`. -/
def profileIsV1 (root : YTree) : Bool :=
  match (getScalar root "ocio_profile_version").map String.toList with
  | some ('1' :: rest) => rest.head?.all (· == '.')
  | _ => false

/-- `read_scalar2`. -/
def scalarNode2 (node : YTree) (name alias : String) : Option YTree :=
  if scalarNumeric (node.mapGet name) then node.mapGet name else node.mapGet alias

def lowerCdl (root node : YTree) (invert : Bool) : Except String (List COp) :=
  let (sl, _) := readVec node "slope" 3 [fconst 1, fconst 1, fconst 1]
  let (of, _) := readVec node "offset" 3 (zeros 3)
  let (pw, _) := readVec node "power" 3 [fconst 1, fconst 1, fconst 1]
  let sat := readScalarD node "saturation" (readScalarD node "sat" (fconst 1))
  let go (clampv : Bool) : Except String (List COp) :=
    if profileIsV1 root then pushCdlV1 sl of pw sat invert
    else .ok (pushCdlOps sl of pw sat clampv invert)
  match (getScalar node "style").map String.toLower with
  | none | some "noclamp" => go false
  | some "asc" => go true
  | some _ => .error "UNSUPPORTED"

/-- `toc_push_range` plus the in-place inverse (`toc_invert_op`). -/
def lowerRange (node : YTree) (invert : Bool) : Except String (List COp) :=
  let style := (getScalar node "style").map String.toLower
  let hasMinIn := scalarNumeric (scalarNode2 node "min_in_value" "minInValue")
  let hasMaxIn := scalarNumeric (scalarNode2 node "max_in_value" "maxInValue")
  let hasMinOut := scalarNumeric (scalarNode2 node "min_out_value" "minOutValue")
  let hasMaxOut := scalarNumeric (scalarNode2 node "max_out_value" "maxOutValue")
  if style.any (fun s => s != "noclamp" && s != "clamp") then .error "UNSUPPORTED"
  else if hasMinIn != hasMinOut || hasMaxIn != hasMaxOut then .error "PARSE"
  else if !hasMinIn && !hasMaxIn then .error "PARSE"
  else if hasMinIn && hasMaxIn &&
          !(scalarFloat (scalarNode2 node "max_in_value" "maxInValue") >
            scalarFloat (scalarNode2 node "min_in_value" "minInValue")) then .error "PARSE"
  else
    let minIn := nodeFloat (scalarNode2 node "min_in_value" "minInValue")
    let maxIn := nodeFloat (scalarNode2 node "max_in_value" "maxInValue")
    let minOut := nodeFloat (scalarNode2 node "min_out_value" "minOutValue")
    let maxOut := nodeFloat (scalarNode2 node "max_out_value" "maxOutValue")
    let full := hasMinIn && hasMaxIn
    let scale : FB :=
      if full then fdiv (fsub maxOut minOut) (fsub maxIn minIn) else fconst 1
    let offset : FB :=
      if full then fsub minOut (fmul minIn scale)
      else if hasMinIn then fsub minOut minIn else fsub maxOut maxIn
    let unb : FB := fconst 3.4e38
    let negUnb : FB := fconst (-3.4e38)
    let mkScale := (List.range 4).map (fun i => if i < 3 then scale else fconst 1)
    let mkOff := (List.range 4).map (fun i => if i < 3 then offset else 0)
    let mkMin := (List.range 4).map (fun i => if i < 3 && hasMinIn then minOut else negUnb)
    let mkMax := (List.range 4).map (fun i => if i < 3 && hasMaxIn then maxOut else unb)
    let noclamp := style == some "noclamp"
    let clampv := !(noclamp && full)
    if !invert then
      .ok [.range mkScale mkOff mkMin mkMax clampv clampv]
    else
      -- toc_invert_op on the Range op (shared with the builtin expansion).
      let (ns, no, newMin, newMax) := invertRange mkScale mkOff mkMin mkMax
      .ok [.range ns no newMin newMax clampv clampv]

/-- `parse_param`: the `params` sequence entry at `idx`, or the default. -/
def paramAt (params : Option YTree) (idx : Nat) (dflt : Float32) : FB :=
  match params with
  | some (.seq _ xs) =>
    if xs.length > idx then
      match (xs[idx]?).bind (·.scalarVal) with
      | some s => (parseCfgFloat s).map (fun d => fbits (Float.toFloat32 d)) |>.getD (fconst dflt)
      | none => fconst dflt
    else fconst dflt
  | _ => fconst dflt

/-- `gamma_log_params`. -/
def gammaLogParams (count : Nat) (v : Nat → Float32) : Option (List Float32) :=
  let base := v 5
  if count != 10 || !(base > 0.0) || base == 1.0 || v 0 >= v 1 || v 2 == 0.0 then none
  else
    let ls : Float32 := v 6 / log2f base
    if v 3 == 0.0 || ls == 0.0 || v 8 == 0.0 then none
    else some [v 0, v 1, v 2, v 3, v 4, ls, v 7, v 8, v 9,
      v 3 * powz (v 1 + v 4) (v 2), v 3 * powz (v 0 + v 4) (v 2)]

/-- `double_log_params`. -/
def doubleLogParams (count : Nat) (v : Nat → Float32) : Option (List Float32) :=
  let base := v 0
  if count != 13 || !(base > 0.0) || base == 1.0 || v 1 > v 2 then none
  else
    let lb := log2f base
    let p : List Float32 := [v 1, v 2, v 3 / lb, v 4, v 5, v 6, v 7 / lb, v 8, v 9, v 10, v 11, v 12]
    if [2, 4, 6, 8].any (fun i => p.getD i 0.0 == 0.0) then none
    else some (p ++ [logSeg p 2 (v 1), logSeg p 6 (v 2)])

/-- How many parameters a style takes; the two log curves check their own. -/
def paramCount (st : Nat) : Nat :=
  if st == 6 || st == 7 then 1 else if st == 4 || st == 5 then 7
  else if st >= 46 && st <= 49 then 1 else 0

def lowerFixed (node : YTree) (invert : Bool) : Except String (List COp) :=
  match getScalar node "style" with
  | none => .error "PARSE"
  | some style =>
    match ffStyleId style with
    | none => .error "UNSUPPORTED"
    | some id =>
      let st := if invert then ffInvert id else id
      let params := node.mapGet "params"
      let p (i : Nat) (d : Float32) : FB := paramAt params i d
      if st >= 100 then
        let stage := (st - 100) / 2
        let count := match params with
          | some (.seq _ xs) => xs.length
          | _ => 0
        let skip := if stage == 1 then 0 else 1
        let peak : FB := if stage == 1 then fconst 100 else p 0 0
        let lim : List FB := if stage == 2 then a2Rec709
          else (List.range 8).map (fun i => p (skip + i) 0)
        let pk : Float32 := f32of peak
        if count != skip + (if stage == 2 then 0 else 8) || !(pk >= 1.0 && pk <= 10000.0) ||
            pk != floorf pk || [1, 3, 5, 7].any (fun i => fzero (fuget lim i)) then
          .error "PARSE"
        else .ok [.aces2 (aces2Scalars peak lim) (st % 2 == 1) stage]
      else if !(match params with
          | none => paramCount st == 0
          | some v => if isNullNode v then paramCount st == 0 else match v with
            | .seq _ xs => (st >= 46 && st <= 49) || xs.length == paramCount st
            | _ => false) then .error "PARSE"
      else if st == 6 || st == 7 then
        .ok [.fixed st 1 ([p 0 0.78] ++ zeros 7)]
      else if st == 8 || st == 9 then
        .ok [.fixed st 2 ([fconst 0.075, fconst 0.1] ++ zeros 6)]
      else if st == 0 || st == 1 then
        .ok [.fixed st 2 ([fconst 0.05, fconst 0.08] ++ zeros 6)]
      else if st == 2 || st == 3 then
        .ok [.fixed st 1 (fconst 0.9811 :: zeros 7)]
      else if st == 4 || st == 5 then
        .ok [.fixed st 7 ([p 0 0, p 1 0, p 2 0, p 3 0, p 4 0, p 5 0, p 6 1, 0])]
      else if st >= 46 && st <= 49 then
        let count := match params with
          | some (.seq _ xs) => xs.length
          | _ => 0
        let v (i : Nat) : Float32 := f32of (p i 0)
        match if st <= 47 then gammaLogParams count v else doubleLogParams count v with
        | some ps => .ok [.fixed st ps.length (ps.map fbits)]
        | none => .error "PARSE"
      else
        .ok [.fixed st 0 (zeros 8)]

/-! ## Exposure/contrast, allocation, grading primary -/

def splat3 (x : FB) : List FB := [x, x, x]
def fgt (a b : FB) : Bool := f32of a > f32of b
def feq (a b : FB) : Bool := f32of a == f32of b
def fexp2 (a : FB) : FB := fbits (exp2f (f32of a))
def zip3 (f : FB → FB → FB) (a b : List FB) : List FB :=
  (List.range 3).map (fun i => f (fuget a i) (fuget b i))

/-- `affine_then`: the scale and offset of one RGB * s + o after another. -/
def affThen (a : List FB × List FB) (s o : List FB) : List FB × List FB :=
  (zip3 fmul a.1 s, zip3 fadd (zip3 fmul a.2 s) o)

def affId : List FB × List FB := (splat3 (fconst 1), zeros 3)

/-- `affine_flush`: no op for the identity. -/
def affOps (a : List FB × List FB) : List COp :=
  if a.1.all (fun x => feq x (fconst 1)) && a.2.all fzero then []
  else [slopeOffsetOp a.1 a.2 false]

def log2Op (offset : FB) (invert : Bool) : COp :=
  .log (splat3 (fconst 1)) (zeros 3) (splat3 (fconst 1)) (splat3 offset) (fconst 2) invert

def powerOp (p : List FB) (negative : Nat) : COp := .exponent (rgbx p (fconst 1)) negative

def lowerAllocation (node : YTree) (invert : Bool) : Except String (List COp) :=
  let go (lg2 : Bool) : Except String (List COp) :=
    let d : List FB := if lg2 then [fconst (-10), fconst 6, 0] else [0, fconst 1, 0]
    let (v, n) := match node.mapGet "vars" with
      | some (.seq _ xs) => if xs.length ≥ 2 then readVec node "vars" 3 d else (d, 0)
      | _ => (d, 0)
    let span := fsub (fuget v 1) (fuget v 0)
    if fzero span then .error "PARSE"
    else
      let fit := if invert then slopeOffsetOp (splat3 span) (splat3 (fuget v 0)) false
        else slopeOffsetOp (splat3 (fdiv (fconst 1) span))
          (splat3 (fdiv (fneg (fuget v 0)) span)) false
      let off : FB := if n < 3 then 0 else fuget v 2
      .ok (if !lg2 then [fit]
        else if invert then [fit, log2Op off true] else [log2Op off false, fit])
  match (getScalar node "allocation").map String.toLower with
  | none | some "uniform" => go false
  | some "lg2" => go true
  | some _ => .error "UNSUPPORTED"

/-- `lower_exposure_contrast`. -/
def lowerExposureContrast (node : YTree) (invert : Bool) : Except String (List COp) :=
  let exposure := readScalarD node "exposure" 0
  let contrast := fmul (readScalarD node "contrast" (fconst 1))
    (readScalarD node "gamma" (fconst 1))
  let atLeast (x lo : FB) : FB := if fgt x lo then x else lo
  let pivot := atLeast (readScalarD node "pivot" (fconst 0.18)) (fconst 0.001)
  let step := readScalarD node "log_exposure_step" (fconst 0.088)
  let gray := readScalarD node "log_midway_gray" (fconst 0.435)
  let scale (s : FB) : COp := slopeOffsetOp (splat3 s) (zeros 3) false
  let light (pivot exposure : FB) : List COp :=
    let contrast := atLeast contrast (fconst 0.001)
    let exposure := fexp2 exposure
    if feq contrast (fconst 1) then
      [scale (if invert then fdiv (fconst 1) exposure else exposure)]
    else
      [scale (if invert then fdiv (fconst 1) pivot else fdiv exposure pivot),
       powerOp (splat3 (if invert then fdiv (fconst 1) contrast else contrast)) 0,
       scale (if invert then fdiv pivot exposure else pivot)]
  match (getScalar node "style").map String.toLower with
  | none | some "linear" => .ok (light pivot exposure)
  | some "video" =>
    let oetf : FB := fconst 0.54644808743169393
    .ok (light (fbits (powf (f32of pivot) (f32of oetf))) (fmul exposure oetf))
  | some "log" =>
    let pivot := atLeast
      (fadd (fmul (fbits (log2f (f32of (fdiv pivot (fconst 0.18))))) step) gray) 0
    let exposure := fmul exposure step
    let contrast := if invert then (if fzero contrast then 0 else fdiv (fconst 1) contrast)
      else contrast
    let contrast := atLeast contrast (fconst 0.001)
    let o := if invert then fsub (fsub pivot (fmul pivot contrast)) exposure
      else fadd (fmul (fsub exposure pivot) contrast) pivot
    .ok [slopeOffsetOp (splat3 contrast) (splat3 o) false]
  | some _ => .error "UNSUPPORTED"

/-- `read_rgbm`: red, green, blue, master; `none` for a malformed control. -/
def readRgbm (node : YTree) (key : String) (dflt : FB) : Option (List FB) :=
  match node.mapGet key with
  | none => some [dflt, dflt, dflt, dflt]
  | some m =>
    if isNullNode m then some [dflt, dflt, dflt, dflt] else
    let (v, n) := readVec m "rgb" 3 (zeros 3)
    if n == 3 && scalarNumeric (m.mapGet "master") then some (v ++ [nodeFloat (m.mapGet "master")])
    else none

/-- `push_clamp`. -/
def clampOp (lo hi : Option FB) : COp :=
  let l := lo.getD (fconst (-3.4e38))
  let h := hi.getD (fconst 3.4e38)
  .range (rgbx (splat3 (fconst 1)) (fconst 1)) (zeros 4) [l, l, l, fconst (-3.4e38)]
    [h, h, h, fconst 3.4e38] lo.isSome hi.isSome

/-- `lower_grading_primary`: offset, scale about a point, power, saturation, clamp. -/
def lowerGradingPrimary (node : YTree) (invert : Bool) : Except String (List COp) := do
  let style := ((getScalar node "style").map String.toLower).getD "log"
  if style != "log" && style != "linear" && style != "video" then throw "UNSUPPORTED"
  let lin := style == "linear"
  let video := style == "video"
  let one : FB := fconst 1
  let ctl (key : String) (d : FB) : Except String (List FB) :=
    match readRgbm node key d with
    | some v => .ok v
    | none => .error "PARSE"
  let bright ← ctl "brightness" 0
  let contrast ← ctl "contrast" one
  let gamma ← ctl "gamma" one
  let offset ← ctl "offset" 0
  let expo ← ctl "exposure" 0
  let lift ← ctl "lift" 0
  let gain ← ctl "gain" one
  let sat := readScalarD node "saturation" one
  let part (key sub : String) : Option FB :=
    let v := (node.mapGet key).bind (·.mapGet sub)
    if scalarNumeric v then some (nodeFloat v) else none
  let isMap (key : String) : Bool := match node.mapGet key with
    | none => true
    | some (.map ..) => true
    | some v => isNullNode v
  let pivot := (part "pivot" "contrast").getD (fconst (if lin then 0.18 else -0.2))
  let black := (part "pivot" "black").getD 0
  let white := (part "pivot" "white").getD one
  let lo := part "clamp" "black"
  let hi := part "clamp" "white"
  if !(isMap "pivot" && isMap "clamp") then throw "PARSE"
  let enough (x : FB) : Bool := f32of x >= (0.00999 : Float32)
  let crossed : Bool := match lo, hi with
    | some l, some h => fgt l h
    | _, _ => false
  if !(enough (fsub white black)) || crossed then throw "PARSE"
  if !((if lin then contrast else gamma).all enough) then throw "PARSE"
  let base : FB := if lin then 0 else black
  let span := if lin then fmul (fconst 0.18) (fexp2 pivot) else fsub white black
  let center : FB := if lin then 0 else if video then black
    else fadd (fconst 0.5) (fmul pivot (fconst 0.5))
  let sum (c : List FB) (i : Nat) : FB := fadd (fuget c 3) (fuget c i)
  let prod (c : List FB) (i : Nat) : FB := fmul (fuget c 3) (fuget c i)
  let or1 (x : FB) : FB := if fzero x then one else x
  let rgb (f : Nat → FB) : List FB := (List.range 3).map f
  let power := rgb (fun i =>
    let p := if lin then prod contrast i else fdiv one (prod gamma i)
    if invert then fdiv one p else p)
  let powered := power.any (fun p => !feq p one)
  let den (i : Nat) : FB := fsub (fadd (fdiv white (or1 (prod gain i))) (sum lift i)) black
  let off := rgb (fun i =>
    if lin then sum offset i
    else if video then fadd (sum offset i) (sum lift i)
    else fdiv (fmul (sum bright i) (fconst 6.25)) (fconst 1023))
  let scale := rgb (fun i =>
    if lin then
      let e := fexp2 (sum expo i)
      if invert then fdiv one e else e
    else if video then
      if invert then fdiv (den i) span else fdiv span (or1 (den i))
    else if invert then fdiv one (or1 (prod contrast i)) else prod contrast i)
  let about := scale.map (fun s => fsub center (fmul center s))
  let clampOps : List COp := if lo.isSome || hi.isSome then [clampOp lo hi] else []
  let satOps (s : FB) : List COp := if feq s one then [] else [saturationOp s]
  let start := if invert then affId else affThen (affThen affId (splat3 one) off) scale about
  let (mid, a) := if powered then
      (affOps (affThen start (splat3 (fdiv one span)) (splat3 (fdiv (fneg base) span))) ++
        [powerOp power 1], affThen affId (splat3 span) (splat3 base))
    else ([], start)
  if invert then
    let a := affThen (affThen a scale about) (splat3 one) (off.map fneg)
    return clampOps ++ satOps (if fzero sat then one else fdiv one sat) ++ mid ++ affOps a
  return mid ++ affOps a ++ satOps sat ++ clampOps

/-- `toc_lower_transform`. -/
def pLowerTransform (root node : YTree) (invert : Bool) : Except String (List COp) :=
  match tagOf node with
  | none => .ok []
  | some tag =>
    if tag = "MatrixTransform" then lowerMatrix node invert
    else if tag = "ExponentTransform" then lowerExponent node invert
    else if tag = "ExponentWithLinearTransform" then lowerExpLinear node invert
    else if tag = "LogTransform" || tag == "LogAffineTransform" then lowerLog node invert
    else if tag = "LogCameraTransform" then lowerLogCamera node invert
    else if tag = "CDLTransform" then lowerCdl root node invert
    else if tag = "RangeTransform" then lowerRange node invert
    else if tag = "AllocationTransform" then lowerAllocation node invert
    else if tag = "ExposureContrastTransform" then lowerExposureContrast node invert
    else if tag = "GradingPrimaryTransform" then lowerGradingPrimary node invert
    else if tag = "GradingToneTransform" then
      (Cv.lowerTone node invert).map (fun r => match r with
        | none => []
        | some ops => ops ++ [clampOp none (some (fconst 65504))])
    else if tag = "GradingRGBCurveTransform" then Cv.lowerRgb node invert
    else if tag = "GradingHueCurveTransform" then Cv.lowerHue node invert
    else .error "UNSUPPORTED"

/-! ## FileTransform support (`toc_load_lutfile` + the reader hook) -/

/-- The host file-reader contents: filename → file text. -/
abbrev FileMap := List (String × String)

/-- Strip leading bytes ≤ 0x20 (the C's sniffing skip). -/
def dropLow (cs : List Char) : List Char :=
  cs.dropWhile (fun c => c.toNat <= 0x20)

def startsWithS (cs : List Char) (pre : String) : Bool :=
  (cs.take pre.length) == pre.toList

/-- Map a CLF op to the processor op (CLF LUT1D is 3-channel over
[0,1]; LUT3D over [0,1]; CDL has no luma/inverse fields). -/
def clfToCOp : ClfOp → COp
  | .matrix m off => .matrix (m.map fbits) (off.map fbits)
  | .range scale offset mn mx cl hi =>
    .range (scale.map fbits) (offset.map fbits) (mn.map fbits) (mx.map fbits) cl hi
  | .exponent e mir => .exponent (e.map fbits) mir
  | .expLinear sc of gm brk sl inv mir =>
    .expLinear (sc.map fbits) (of.map fbits) (gm.map fbits) (brk.map fbits)
      (sl.map fbits) inv mir
  | .log base inv ls lo ns no =>
    .log (ls.map fbits) (lo.map fbits) (ns.map fbits) (no.map fbits) (fbits base) inv
  | .logCam base inv ls lo ns no brk sl so =>
    .logCamera (ls.map fbits) (lo.map fbits) (ns.map fbits) (no.map fbits)
      (brk.map fbits) (sl.map fbits) (so.map fbits) (fbits base) inv
  | .cdl sl of pw sat cl =>
    .cdl (sl.map fbits) (of.map fbits) (pw.map fbits) (fbits sat) (zeros 3) cl false
  | .lut1d len d => .lut1d len 3 (fbits (0.0 : Float32)) (fbits (1.0 : Float32)) (d.map fbits)
  | .lut3d size d tet =>
    .lut3d size (zeros 3) [fbits (1.0 : Float32), fbits (1.0 : Float32),
      fbits (1.0 : Float32)] tet (d.map fbits)

/-- `.cube` content -> processor ops (1D RGB or 3D trilinear). -/
def cubeToCOps (c : CubeContent) : List COp :=
  if c.dim == 1 then
    [.lut1d c.size 3 (fbits (c.domainMin.getD 0 0)) (fbits (c.domainMax.getD 0 1))
      (c.data.map fbits)]
  else
    [.lut3d c.size (c.domainMin.map fbits) (c.domainMax.map fbits) false
      (c.data.map fbits)]

/-- `.spi1d` / `.spi3d` / `.clf` / `.cube` / `.csp` dispatch (the sniffs
mirror the C's word checks). Inverted file transforms stay NONINVERTIBLE. -/
def loadLutFile (name data : String) (invert : Bool) : Except String (List COp) :=
  let spi1 : Except String (List COp) :=
    match loadSpi1d data with
    | some c => .ok [.lut1d c.length c.channels (fbits c.domainMin) (fbits c.domainMax)
        (c.data.map fbits)]
    | none => .error "PARSE"
  let spi3 : Except String (List COp) :=
    match loadSpi3d data with
    | some c => .ok [.lut3d c.size (zeros 3)
        [fbits (1.0 : Float32), fbits (1.0 : Float32), fbits (1.0 : Float32)]
        false (c.data.map fbits)]
    | none => .error "PARSE"
  let clf : Except String (List COp) :=
    match loadClf data with
    | .ok ops => .ok (ops.map clfToCOp)
    | .error .parse => .error "PARSE"
    | .error .unsupported => .error "UNSUPPORTED"
  let cube : Except String (List COp) :=
    match loadCube data with
    | some c => .ok (cubeToCOps c)
    | none => .error "PARSE"
  let csp : Except String (List COp) :=
    match loadCsp data with
    | .ok ops => .ok (ops.map clfToCOp)
    | .error _ => .error "PARSE"
  if invert then .error "NONINVERTIBLE"
  else if endsWithS name ".spi1d" then spi1
  else if endsWithS name ".spi3d" then spi3
  else if endsWithS name ".clf" || endsWithS name ".CLF" then clf
  else if endsWithS name ".cube" || endsWithS name ".CUBE" then cube
  else if endsWithS name ".csp" || endsWithS name ".CSP" then csp
  else
    let hd := dropLow data.toList
    if startsWithS hd "SPILUT" then spi3
    else if startsWithS hd "Version" then spi1
    else if startsWithS hd "CSPLUT" then csp
    else if startsWithS hd "<?xml" || startsWithS hd "<ProcessList" then clf
    else .error "UNSUPPORTED"

/-! ## Pipeline construction -/

def walkMaxDepth : Nat := 64

def procFuel : Nat := 100000

/-! ## Views, looks and view transforms -/

/-- The views of a display, or `none` when the mapping/sequence is absent. -/
def displayViews (root : YTree) (display : String) : Option (List YTree) :=
  match (root.mapGet "displays").bind (fun d => d.mapGet display) with
  | some (.seq _ xs) => some xs
  | _ => none

/-- A view defined in `shared_views`. -/
def findSharedView (root : YTree) (view : String) : Option YTree :=
  match root.mapGet "shared_views" with
  | some (.seq _ xs) => xs.find? (fun it => getScalar it "name" == some view)
  | _ => none

/-- Resolve a view name in a display's view list (`!<Views>` entries
reference `shared_views`). -/
def findView (root : YTree) : List YTree → String → Option YTree
  | [], _ => none
  | it :: rest, view =>
    match it with
    | .seq _ names =>
      if names.any (fun x => x.scalarVal == some view) then
        findSharedView root view
      else findView root rest view
    | _ =>
      if getScalar it "name" == some view then some it
      else findView root rest view

/-- `read_bool`; `none` when the value is not a boolean. -/
def readBool (node : YTree) (key : String) (dflt : Bool) : Option Bool :=
  match node.mapGet key with
  | none => some dflt
  | some v =>
    if isNullNode v then some dflt else match v.scalarVal.map (·.toLower) with
    | some s =>
      if s == "true" || s == "yes" || s == "on" || s == "y" then some true
      else if s == "false" || s == "no" || s == "off" || s == "n" then some false
      else none
    | none => none

/-- `vt_transform`: the transform of a ViewTransform for a direction, and whether it is to
be inverted. -/
def vtTransform (vt : YTree) (wantFrom : Bool) : Option (YTree × Bool) :=
  let first (ks : List String) : Option YTree := (firstPresent vt ks).bind vt.mapGet
  let fromT := first ["from_scene_reference", "from_reference", "from_display_reference"]
  let toT := first ["to_scene_reference", "to_reference", "to_display_reference"]
  let (a, b) := if wantFrom then (fromT, toT) else (toT, fromT)
  match a with
  | some t => some (t, false)
  | none => b.map (fun t => (t, true))

/-- `vt_is_display`. -/
def vtIsDisplay (vt : YTree) : Bool :=
  (vt.mapGet "from_display_reference").isSome || (vt.mapGet "to_display_reference").isSome

/-- Which entry of the config a colorspace name means, as the C compares nodes. -/
def csIndex (root : YTree) (name : Option String) : Option Nat :=
  name.bind (fun n =>
    let r := resolveRole root n
    let items (k : String) : List YTree := match root.mapGet k with
      | some (.seq _ xs) => xs
      | _ => []
    (items "colorspaces" ++ items "display_colorspaces").findIdx? (fun c => nameMatches c r))

/-- The looks in the order they are applied, each with its direction. -/
def orderLooks (looks : List (String × Bool)) (invert : Bool) : List (String × Bool) :=
  if invert then (looks.map (fun (n, i) => (n, !i))).reverse else looks

/-- `looks_end_space`. -/
def looksEndSpace (root : YTree) (looks : List (String × Bool)) (start : Option String) :
    Option String :=
  match looks.getLast? with
  | none => start
  | some (n, _) => (findLook root n).bind (fun lk => getScalar lk "process_space")

/-- The transform of a look for a direction, and whether it is to be inverted. -/
def lookTransform (lk : YTree) (inv : Bool) : Option (YTree × Bool) :=
  let get (k : String) : Option YTree := (lk.mapGet k).filter (fun t => !isNullNode t)
  let (a, b) := if inv then (get "inverse_transform", get "transform")
    else (get "transform", get "inverse_transform")
  match a with
  | some t => some (t, false)
  | none => b.map (fun t => (t, true))

mutual
/-- `walk` with its depth cap and one fuel unit. -/
def pWalk (files : FileMap) (root : YTree) (depth fuel : Nat) (node : YTree) (invert : Bool) :
    Except String (List COp) :=
  match fuel with
  | 0 => .error "PARSE"
  | f + 1 =>
    if depth ≥ walkMaxDepth then .error "PARSE"
    else pWalkNode files root (depth + 1) f node invert

/-- `walk_node`. -/
def pWalkNode (files : FileMap) (root : YTree) (depth fuel : Nat) (node : YTree) (invert : Bool) :
    Except String (List COp) :=
  match fuel with
  | 0 => .error "PARSE"
  | f + 1 =>
    let dirInv :=
      match getScalar node "direction" with
      | some "inverse" => !invert
      | _ => invert
    match tagOf node with
    | none => if isNullNode node then .ok [] else .error "PARSE"
    | some tag =>
      if tag = "GroupTransform" then
        match node.mapGet "children" with
        | some (.seq _ xs) =>
          if !dirInv then pWalkAll files root depth f xs false
          else pWalkAllRev files root depth f xs true
        | none => .ok []
        | some ch => if isNullNode ch then .ok [] else .error "PARSE"
      else if tag = "ColorSpaceTransform" then
        match getScalar node "src", getScalar node "dst", readBool node "data_bypass" true with
        | some src, some dst, some bypass =>
          let (s, d) := if dirInv then (dst, src) else (src, dst)
          pConvert files root depth f (some s) (some d) bypass
        | _, _, _ => .error "PARSE"
      else if tag = "LookTransform" then
        match getScalar node "src", getScalar node "dst" with
        | some src, some dst =>
          let (s, d) := if dirInv then (dst, src) else (src, dst)
          let lks := orderLooks (lookEntries (node.mapGet "looks")) dirInv
          (pApplyLooks files root depth f lks (some s)).bind (fun a =>
            (pConvert files root depth f (looksEndSpace root lks (some s)) (some d) true).map
              (fun b => a ++ b))
        | _, _ => .error "PARSE"
      else if tag = "DisplayViewTransform" then
        match getScalar node "src", getScalar node "display", getScalar node "view",
            readBool node "looks_bypass" false, readBool node "data_bypass" true with
        | some src, some dpy, some view, some noLooks, some bypass =>
          pDisplayView files root depth f src dpy view dirInv noLooks bypass
        | _, _, _, _, _ => .error "PARSE"
      else if tag = "FileTransform" then
        match getScalar node "src" with
        | none => .error "PARSE"
        | some src =>
          match files.find? (fun p => p.1 == src) with
          | none => .error "IO"
          | some (_, data) => loadLutFile src data dirInv
      else if tag = "BuiltinTransform" then
        match getScalar node "style" with
        | none => .error "PARSE"
        | some style => builtinExpand style dirInv
      else if !(numbersOk node && shapesOk node tag) then .error "PARSE"
      else if tag = "FixedFunctionTransform" then lowerFixed node dirInv
      else pLowerTransform root node dirInv

/-- Walk a child list forward. -/
def pWalkAll (files : FileMap) (root : YTree) (depth fuel : Nat) (xs : List YTree) (invert : Bool) :
    Except String (List COp) :=
  match fuel with
  | 0 => .error "PARSE"
  | f + 1 =>
    match xs with
    | [] => .ok []
    | x :: rest =>
      (pWalk files root depth f x invert).bind (fun a =>
        (pWalkAll files root depth f rest invert).map (fun b => a ++ b))

/-- Walk a child list in reverse (inverted group). -/
def pWalkAllRev (files : FileMap) (root : YTree) (depth fuel : Nat) (xs : List YTree)
    (invert : Bool) : Except String (List COp) :=
  match fuel with
  | 0 => .error "PARSE"
  | f + 1 =>
    match xs.reverse with
    | [] => .ok []
    | x :: rest =>
      (pWalk files root depth f x invert).bind (fun a =>
        (pWalkAllRev files root depth f rest.reverse invert).map (fun b => a ++ b))

/-- `emit_to_ref`. -/
def pEmitToRef (files : FileMap) (root : YTree) (depth fuel : Nat) (csName : String)
    (bypass : Bool) : Except String (List COp) :=
  match fuel with
  | 0 => .error "PARSE"
  | f + 1 =>
    match findColorspace root (resolveRole root csName) with
    | none => .error "NOT_FOUND"
    | some cs =>
      if bypass && isData cs then .ok []
      else
        match csTransformNode cs true with
        | none => .ok []
        | some (t, needinv) => pWalk files root depth f t needinv

/-- `emit_from_ref`. -/
def pEmitFromRef (files : FileMap) (root : YTree) (depth fuel : Nat) (csName : String)
    (bypass : Bool) : Except String (List COp) :=
  match fuel with
  | 0 => .error "PARSE"
  | f + 1 =>
    match findColorspace root (resolveRole root csName) with
    | none => .error "NOT_FOUND"
    | some cs =>
      if bypass && isData cs then .ok []
      else
        match csTransformNode cs false with
        | none => .ok []
        | some (t, needinv) => pWalk files root depth f t needinv

/-- `emit_vt`. -/
def pEmitVt (files : FileMap) (root : YTree) (depth fuel : Nat) (vt : YTree) (wantFrom : Bool) :
    Except String (List COp) :=
  match fuel with
  | 0 => .error "PARSE"
  | f + 1 =>
    match vtTransform vt wantFrom with
    | none => .error "UNSUPPORTED"
    | some (t, inv) => pWalk files root depth f t inv

/-- `emit_bridge`: between the scene and the display reference. -/
def pBridge (files : FileMap) (root : YTree) (depth fuel : Nat) (toScene : Bool) :
    Except String (List COp) :=
  match fuel with
  | 0 => .error "PARSE"
  | f + 1 =>
    match defaultViewTransform root with
    | none => .error "UNSUPPORTED"
    | some vt =>
      if vtIsDisplay vt then .error "UNSUPPORTED"
      else pEmitVt files root depth f vt (!toScene)

/-- `emit_convert`; `none` is the scene reference. -/
def pConvert (files : FileMap) (root : YTree) (depth fuel : Nat) (src dst : Option String)
    (bypass : Bool) : Except String (List COp) :=
  match fuel with
  | 0 => .error "PARSE"
  | f + 1 =>
    let known (n : Option String) : Bool := match n with
      | some c => (findColorspace root (resolveRole root c)).isSome
      | none => true
    let data (n : Option String) : Bool := (n.map (isDataCs root)).getD false
    let dom (n : Option String) : Bool := (n.map (refDomain root)).getD false
    if !known src || !known dst then .error "NOT_FOUND"
    else if csIndex root src == csIndex root dst then .ok []
    else if bypass && (data src || data dst) then .ok []
    else
      (match src with
       | some s => pEmitToRef files root depth f s bypass
       | none => .ok []).bind (fun a =>
        (if dom src != dom dst then pBridge files root depth f (dom src) else .ok []).bind (fun b =>
          (match dst with
           | some d => pEmitFromRef files root depth f d bypass
           | none => .ok []).map (fun c => a ++ b ++ c)))

/-- `apply_looks`, on entries already put in order for the direction. -/
def pApplyLooks (files : FileMap) (root : YTree) (depth fuel : Nat)
    (looks : List (String × Bool)) (cur : Option String) : Except String (List COp) :=
  match fuel with
  | 0 => .error "PARSE"
  | f + 1 =>
    if looks.length > 256 then .error "PARSE" else
    match looks with
    | [] => .ok []
    | (name, inv) :: rest =>
      match findLook root name with
      | none => .error "NOT_FOUND"
      | some lk =>
        let ps := getScalar lk "process_space"
        (pConvert files root depth f cur ps true).bind (fun a =>
          (match lookTransform lk inv with
           | some (t, tinv) => pWalk files root depth f t tinv
           | none => .ok []).bind (fun b =>
            (pApplyLooks files root depth f rest ps).map (fun c => a ++ b ++ c)))

/-- `emit_display_view`. -/
def pDisplayView (files : FileMap) (root : YTree) (depth fuel : Nat)
    (src display view : String) (invert noLooks bypass : Bool) : Except String (List COp) :=
  match fuel with
  | 0 => .error "PARSE"
  | f + 1 =>
    match (displayViews root display).bind (fun vs => findView root vs view),
        findColorspace root (resolveRole root src) with
    | some vnode, some cs =>
      let vtName := getScalar vnode "view_transform"
      let dcs := match getScalar vnode "colorspace" with
        | some c => some c
        | none => getScalar vnode "display_colorspace"
      let dcs := if dcs == some "<USE_DISPLAY_NAME>" then some display else dcs
      if (getScalar vnode "colorspace").isNone && vtName.isNone then .error "UNSUPPORTED"
      else if (match vtName with
          | some n => (findViewTransform root n).isNone
          | none => false) then .error "NOT_FOUND"
      else if (match dcs with
          | some d => (findColorspace root (resolveRole root d)).isNone
          | none => false) then .error "NOT_FOUND"
      else if bypass && (isData cs || (dcs.map (isDataCs root)).getD false) then .ok []
      else
        let looks := if noLooks then [] else lookEntries (vnode.mapGet "looks")
        let cur := looksEndSpace root looks (some src)
        let dom := (cur.map (refDomain root)).getD false
        let toRef (n : Option String) := match n with
          | some c => pEmitToRef files root depth f c bypass
          | none => .ok []
        let fromRef (n : Option String) := match n with
          | some c => pEmitFromRef files root depth f c bypass
          | none => .ok []
        let seqOps (xs : List (Unit → Except String (List COp))) : Except String (List COp) :=
          xs.foldl (fun acc x => acc.bind (fun a => (x ()).map (fun b => a ++ b))) (.ok [])
        let vt := vtName.bind (findViewTransform root)
        if !invert then
          seqOps ((fun _ => pApplyLooks files root depth f looks (some src)) :: match vt with
            | none => [fun _ => pConvert files root depth f cur dcs bypass]
            | some v => [fun _ => toRef cur,
                fun _ => if dom != vtIsDisplay v then pBridge files root depth f dom else .ok [],
                fun _ => pEmitVt files root depth f v true, fun _ => fromRef dcs])
        else
          let back := orderLooks looks true
          seqOps ((match vt with
            | none => [fun _ => pConvert files root depth f dcs cur bypass]
            | some v => [fun _ => toRef dcs, fun _ => pEmitVt files root depth f v false,
                fun _ => if dom != vtIsDisplay v then pBridge files root depth f (!dom)
                  else .ok [], fun _ => fromRef cur]) ++
            [fun _ => pApplyLooks files root depth f back cur,
             fun _ => pConvert files root depth f (looksEndSpace root back cur) (some src) bypass])
    | _, _ => .error "NOT_FOUND"
end

/-! ## Public builders -/

/-- `matrices_cancel`: `b` undoes `a` to within float rounding, no offsets. -/
def matricesCancel (ma oa mb ob : List FB) : Bool :=
  let isz (b : FB) : Bool := f32of b == 0.0
  let d (l : List FB) (i : Nat) : Float := (f32of (fget l i)).toFloat
  (List.range 4).all (fun k => isz (fget oa k) && isz (fget ob k)) &&
  (List.range 4).all (fun c => (List.range 4).all (fun r =>
    let e := (List.range 4).foldl (fun (acc : Float) k =>
      acc + d mb (k * 4 + r) * d ma (c * 4 + k)) (if r == c then -1.0 else 0.0)
    e <= 1e-6 && e >= -1e-6))

/-- `cancel_matrix_pairs`: drop neighbouring matrices that undo each other. -/
def cancelMatrixPairs (ops : List COp) : List COp :=
  (ops.foldl (fun (acc : List COp) op =>
    match acc, op with
    | .matrix ma oa :: rest, .matrix mb ob =>
      if matricesCancel ma oa mb ob then rest else op :: acc
    | _, _ => op :: acc) []).reverse

/-- `toc_processor_from_colorspaces`. -/
def pFromColorspaces (files : FileMap) (root : YTree) (src dst : String) :
    Except String (List COp) :=
  (pConvert files root 0 procFuel (some src) (some dst) true).map cancelMatrixPairs

/-- `toc_processor_from_display_view`. -/
def pFromDisplayView (files : FileMap) (root : YTree) (srcCs display view : String) :
    Except String (List COp) :=
  (pDisplayView files root 0 procFuel srcCs display view false false true).map cancelMatrixPairs

/-! ## Rendering -/

/-- Kind names (`err:` payloads use the same spelling as the C). -/
def copKindName : COp → String
  | .matrix .. => "MATRIX"
  | .range .. => "RANGE"
  | .exponent .. => "EXPONENT"
  | .expLinear .. => "EXP_LINEAR"
  | .log .. => "LOG"
  | .logCamera .. => "LOG_CAMERA"
  | .cdl .. => "CDL"
  | .lut1d .. => "LUT1D"
  | .lut3d .. => "LUT3D"
  | .fixed s .. => "FIXEDFUNC(" ++ toString s ++ ")"
  | .aces2 .. => "ACES_OUTPUT"
  | .curve .. => "CURVE"

/-- `ok:K1,K2,...` or `err:CODE`. -/
def renderProcResult (r : Except String (List COp)) : String :=
  match r with
  | .error e => "err:" ++ e
  | .ok ops => "ok:" ++ String.intercalate "," (ops.map copKindName)

/-- 8 lowercase hex digits of a float bit pattern. -/
def bitsHex (b : UInt32) : String :=
  String.ofList ((List.range 8).map (fun i =>
    hexDigChar ((b >>> UInt32.ofNat (28 - 4 * i)).toNat % 16)))

def fmtBits (l : List FB) : String := String.join (l.map (fun b => " " ++ bitsHex b))

def flag (b : Bool) : String := if b then "1" else "0"

/-- The parameter recipe for one op (the C generator's `emit_recipe` format). -/
def copRecipe : COp → String
  | .matrix m off => "matrix" ++ fmtBits (m ++ off)
  | .range scale offset lo hi cl hi' =>
    "range" ++ fmtBits (scale ++ offset ++ lo ++ hi) ++ " " ++ flag cl ++ " " ++ flag hi'
  | .exponent e neg => "exponent" ++ fmtBits e ++ " " ++ toString neg
  | .expLinear sc of gm bk sl inv mir =>
    "explinear" ++ fmtBits (sc ++ of ++ gm ++ bk ++ sl) ++ " " ++ bitStr inv ++ " " ++ flag mir
  | .log ls lo ns no base inv =>
    "log" ++ fmtBits (ls ++ lo ++ ns ++ no ++ [base]) ++ " " ++ flag inv
  | .logCamera ls lo ns no brk sl so base inv =>
    "logcam" ++ fmtBits (ls ++ lo ++ ns ++ no ++ brk ++ sl ++ so ++ [base]) ++ " " ++ bitStr inv
  | .cdl sl of pw sat luma cl inv =>
    "cdl" ++ fmtBits (sl ++ of ++ pw ++ [sat] ++ luma) ++ " " ++ flag cl ++ " " ++ flag inv
  | .lut1d len ch dmin dmax data =>
    "lut1d " ++ toString len ++ " " ++ toString ch ++ fmtBits ([dmin, dmax] ++ data)
  | .lut3d size dmin dmax tet data =>
    "lut3d " ++ toString size ++ " " ++ flag tet ++ fmtBits (dmin ++ dmax ++ data)
  | .fixed style nparams params =>
    "fixed " ++ toString style ++ " " ++ toString nparams ++ fmtBits ((params ++ zeros 14).take 14)
  | .aces2 sc inv st => "aces2" ++ fmtBits sc ++ " " ++ flag inv ++ " " ++ toString st
  | .curve c => "curve " ++ toString c.data.length ++
    String.join ((c.off ++ c.n).map (fun i => " " ++ toString i)) ++
    String.join (c.rev.map (fun r => " " ++ flag r)) ++ " " ++ toString c.mode ++ fmtBits c.data

end Tocio
