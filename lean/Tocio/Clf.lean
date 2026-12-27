/-
  TinyEXR - Lean 4 formalization of the CLF (Common LUT Format) loader.

  Ports `sandbox/tocio/src/toc_clf.c`: the single-pass stream reader
  over the XML primitives (`Tocio.ClfXml`), the `ProcessList`
  dispatcher, and the process-node handlers. Node handlers mirror C
  bit-for-bit: bit-depth normalization, the BLUE-fastest to
  RED-fastest LUT3D transpose, CDL inverse decomposition via
  `toc_push_cdl`, and the OCIO Range semantics. Unrecognized node
  kinds listed in `toc_load_clf` return `UNSUPPORTED` (never skipped);
  other unknown elements are skipped as in C.

  InverseLUT1D bakes a forward table over the shared channel domain.
  InverseLUT3D uses a bounded Newton solve over the forward output box.
  `ExposureContrast` *is* modelled: `clfExposureContrast` builds the same
  range and exponent ops as `toc_push_exposure_contrast`, so the CLF
  differential checks it. FixedFunction covers 23 ordinary names and
  seven ACES 2.0 names. The latter have stage and scalar checks, plus
  pixel checks for RGB_TO_JMh_20.
  `lean/README.md` records the boundaries, and the C side is compared with
  OpenColorIO in `tests/golden/clf_inv_golden.h` and
  `tests/golden/clf_ff_golden.h`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Tocio.ClfXml
import Tocio.Aces2
import Tocio.Aces2Gamut
import Tocio.InverseLut1d
import Tocio.InverseLut3d
import Tocio.FixedFunc
import Tocio.SpiFile
import Tocio.LutFile
import Tocio.Grading

namespace Tocio

set_option linter.unusedVariables false

/-- Loader error kind (mirrors C result codes). -/
inductive ClfError where
  | parse
  | noninvertible
  | unsupported
  deriving Repr, DecidableEq

/-- Error display (mirrors the C result-name mapping used in logs). -/
instance : ToString ClfError where
  toString
    | .parse => "parse"
    | .noninvertible => "noninvertible"
    | .unsupported => "unsupported"

/-- Op contents as produced by the CLF handlers (mirroring `toc_op`
  fields; the data the Lean kernels consume). -/
inductive ClfOp where
  | matrix (m off : List Float32)
  | range (scale offset mn mx : List Float32) (clampLo clampHi : Bool)
  | exponent (e : List Float32) (neg : Nat)
  | expLinear (scale offset gamma brk slope : List Float32) (inverse mirror : Bool)
  | log (base : Float32) (inverse : Bool)
        (logSlope logOffset linSlope linOffset : List Float32)
  | logCam (base : Float32) (inverse : Bool)
        (logSlope logOffset linSlope linOffset linBreak linearSlope linearOffset :
          List Float32)
  | cdl (slope offset power : List Float32) (sat : Float32) (clampVal : Bool)
  | lut1d (length : Nat) (lo hi : Float32) (data : List Float32) (hueAdjust : Bool)
  | lut3d (size : Nat) (lo hi data : List Float32) (tetra : Bool)
  | aces2 (params : Aces2Params)
  /-- A fixed-function op: the C style id (`toc_ff_style`, `Tocio.ffStyleOfNat`)
  and the parameters `toc_push_fixedfunc` derives for it. -/
  | fixedfunc (style : Nat) (params : List Float32)
  | gradingPrimary (lin video invert : Bool)
      (bright contrast gamma offset expo lift gain : List Float32) (sat : Float32)
      (pivot black white : Option Float32) (lo hi : Option Float32)
  | gradingRgbCurve (style : Nat) (bypass invert : Bool)
      (curves : List (List Float32 × List Float32))
  | gradingHueCurve (style : Nat) (noHsy invert : Bool)
      (curves : List (List Float32 × List Float32))
  | gradingTone (style : Nat) (invert : Bool)
      (ctls : List (List Float32)) (scontrast : Float32)
  /-- A lowered `TOC_OP_CURVE` op, used by the differential checker. -/
  | curveOp (c : CurveOp)
  | lut1dHalf (data : List Float32) (hueAdjust : Bool)
  deriving Repr

/-- `clf_depth_scale`: code-value normalization scales. -/
def depthScale (v : String) : Float32 :=
  match v with
  | "8i" => 255.0
  | "10i" => 1023.0
  | "12i" => 4095.0
  | "16i" => 65535.0
  | _ => 1.0

/-- `clf_dims`: parse a `dim="a b c d"` attribute value (at most 4
  dims, positive, ≤ 2^20, breaks without progress). -/
def clfDims (val : String) : List Nat :=
  let chars := val.toList
  let rec go (fuel : Nat) (cs : List Char) (nd : Nat) (acc : List Nat) : List Nat :=
    match fuel, cs with
    | 0, _ => acc
    | _, [] => acc
    | fuel + 1, _ =>
      if nd = 4 then acc
      else
        match readInt cs with
        | none => acc
        | some (d, rest) =>
          if d > 0 && d ≤ (1 <<< 20) then
            go fuel (rest.dropWhile (fun c => c == ' ' || c == '\t' || c == '\n' || c == '\r'))
              (nd + 1) (acc ++ [d.toNat])
          else go fuel (rest.dropWhile (fun c => c == ' ' || c == '\t' || c == '\n' || c == '\r')) nd acc
  go (chars.length + 1) chars 0 []

/-- Segment reader for `xfloatsAux` (C inner loop): greedy floats from one text segment. -/
def xfloatSeg : Nat → List Char → List Float32 → Nat → List Float32 × List Char × Bool
  | 0, _, acc, _ => (acc, [], false)
  | fuel + 1, cs, acc, max =>
    if acc.length = max then (acc, cs, true)
    else
      match readF32 cs with
      | none =>
        let rem := cs.dropWhile (fun c => c.val ≤ 32)
        (acc, cs, rem.isEmpty)
      | some (v, rest) => xfloatSeg fuel rest (acc ++ [v]) max

/-- `xfloats` core loop, recursive version peeled off `xfloatSeg`. -/
def xfloatsAux (fuel : Nat) (cs0 : List Char) (max : Nat) (acc : List Float32) :
    List Float32 × List Char :=
  match fuel with
  | 0 => (acc, cs0)
  | fuel + 1 =>
    if acc.length = max then (acc, cs0)
    else
      let (txt, rest) := xt cs0
      if txt == "" then (acc, rest)
      else
        let (acc', segRem, segDone) := xfloatSeg fuel txt.toList acc max
        let segRemWs := segRem.dropWhile (fun c => c.val ≤ 32)
        if !segDone && !segRemWs.isEmpty then (acc', rest)
        else xfloatsAux fuel rest max acc'

/-- Read up to `max` floats (C `xfloats`). -/
def xfloats (cs : List Char) (max : Nat) : List Float32 × List Char :=
  xfloatsAux (cs.length + 1) cs max []

/-- Exact conversion of a binary16 bit pattern to binary32. -/
def halfBitsToF32 (h : Nat) : Float32 :=
  let sign := h >= 0x8000
  let ef := h / 1024 % 32
  let mant := h % 1024
  if ef == 0 then
    (if sign then -1.0 else 1.0) * ((Float32.ofNat mant) * 5.960464477539063e-8)
  else if ef == 31 then
    -- infinities and canonical NaNs (C `toc_half_bits_to_f32`)
    let bits := if mant == 0 then
      (if sign then 0xff800000 else 0x7f800000)
    else (if sign then 0xffc00000 else 0x7fc00000)
    Float32.ofBits bits.toUInt32
  else
    let bits := (if sign then 0x80000000 else 0) + ((ef + 112) * 0x800000) + (mant * 0x2000)
    Float32.ofBits bits.toUInt32

/-- Segment reader for `xbitsAux`: greedy uint16 decimal half bit patterns,
 * decoded with `halfBitsToF32` (C `xuints`). -/
def xbitSeg : Nat → List Char → List Float32 → Nat → List Float32 × List Char × Bool
  | 0, _, acc, _ => (acc, [], false)
  | fuel + 1, cs, acc, max =>
    if acc.length = max then (acc, cs, true)
    else
      match readInt cs with
      | some (v, rest) =>
        if 0 ≤ v && v ≤ 65535 then
          xbitSeg fuel rest (acc ++ [halfBitsToF32 v.toNat]) max
        else (acc, cs, false)
      | none =>
        let rem := cs.dropWhile (fun c => c.val ≤ 32)
        (acc, cs, rem.isEmpty)

def xbitsAux (fuel : Nat) (cs0 : List Char) (max : Nat) (acc : List Float32) :
    List Float32 × List Char :=
  match fuel with
  | 0 => (acc, cs0)
  | fuel + 1 =>
    if acc.length = max then (acc, cs0)
    else
      let (txt, rest) := xt cs0
      if txt == "" then (acc, rest)
      else
        let (acc', segRem, segDone) := xbitSeg fuel txt.toList acc max
        let segRemWs := segRem.dropWhile (fun c => c.val ≤ 32)
        if !segDone && !segRemWs.isEmpty then (acc', rest)
        else xbitsAux fuel rest max acc'

/-- Read up to `max` raw binary16 bit patterns, decoded to floats (C `xuints`). -/
def xbits (cs : List Char) (max : Nat) : List Float32 × List Char :=
  xbitsAux (cs.length + 1) cs max []

/-- If the next thing is a closing tag (`</...`), consume it as in C's
  `if (xat(r)) { ++r->p; if (*r->p == '/') xskip_close(r); }`. -/
def skipCloseTag (cs : List Char) : List Char :=
  if xat cs then
    match (xs cs).drop 1 with
    | '/' :: rest => (xskipClose rest).2
    | rest => rest
  else cs

/-- `<Array>` dims attribute scan: `while (xa(...)) if dim ...`. -/
def arrayDimsAux (fuel : Nat) (cs : List Char) (dims : List Nat) : List Nat × List Char :=
  match fuel with
  | 0 => (dims, cs)
  | fuel + 1 =>
    let (found, key, val, rest) := xa cs
    if !found then (dims, rest)
    else
      let dims' := if key == "dim" then clfDims val else dims
      arrayDimsAux fuel rest dims'

/-- Read `dim=` and consume the `>` (`xc`). -/
def arrayDims (cs : List Char) : List Nat × List Char :=
  let (dims, rest) := arrayDimsAux (cs.length + 1) cs []
  let (_, rest) := xc rest
  (dims, rest)

/-! ## Matrix -/

/-- `clf_matrix`: `<Array>` (row-major, column-major output, optional
  offset column) and `<Offset>` children. -/
def clfMatrix (cs0 : List Char) (inS outS : Float32) :
    Except ClfError (List ClfOp × List Char) :=
  let identity : List Float32 := [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
  let zeroC : List Float32 := [0, 0, 0, 0]
  let rec loop (fuel : Nat) (cs : List Char) (m : List Float32) (off : List Float32) :
      Except ClfError (List Float32 × List Float32 × List Char) :=
    if fuel = 0 then Except.error .parse
    else
      let (isOpen, tag, rest) := xtag cs
      if !isOpen then
        match xskipClose rest with
        | (true, rest2) => Except.ok (m, off, rest2)
        | (false, _) => Except.error .parse
      else if tag == "Array" then
        let (dims, rest) := arrayDims rest
        let rows := if dims.length = 3 && dims.getD 2 0 = 3 && dims.getD 0 0 = dims.getD 1 0 then 3
                    else dims.getD 0 0
        let cols := if dims.length = 2 then dims.getD 1 0
                    else if dims.length = 3 then dims.getD 0 0
                    else 0
        if (dims.length = 2 && ((dims.getD 0 0 = 3 && (dims.getD 1 0 = 3 || dims.getD 1 0 = 4)) ||
              (dims.getD 0 0 = 4 && (dims.getD 1 0 = 4 || dims.getD 1 0 = 5)))) ||
           (dims.length = 3 && dims.getD 2 0 = 3 && dims.getD 0 0 = dims.getD 1 0) then
          let (vals, rest) := xfloats rest (rows * cols)
          if vals.length != rows * cols then Except.error .parse
          else
            let m' := (List.range 16).map (fun idx =>
              let i := idx % 4
              let j := idx / 4
              if i < rows && j < rows then vals.getD (i * cols + j) 0.0 * inS / outS
              else m.getD idx 0.0)
            let off' := if cols > rows then
              (List.range 4).map (fun i => if i < rows then vals.getD (i * cols + rows) 0.0 / outS else off.getD i 0.0)
              else off
            loop (fuel - 1) (skipCloseTag rest) m' off'
        else Except.error .unsupported
      else if tag == "Offset" then
        let (_, rest2) := xc rest
        let (vals, rest) := xfloats rest2 4
        let off' := (List.range 4).map (fun i => vals.getD i 0.0)
        loop (fuel - 1) (skipCloseTag rest) m off'
      else loop (fuel - 1) (xskipElem rest tag) m off
  loop (cs0.length + 1) cs0 identity zeroC |>.map (fun (m, off, rest) => ([.matrix m off], rest))

/-! ## Range -/

/-- Single-float element body (`<minInValue>v</minInValue>`): not
  self-closing, then one float from text, then close tag. -/
def elemFloat (cs : List Char) : Except ClfError (Float32 × List Char) :=
  match xc cs with
  | (true, _) => Except.error .parse
  | (false, rest) =>
    let (txt, rest) := xt rest
    match readF32 (txt.toList) with
    | none => Except.error .parse
    | some (v, _) => Except.ok (v, skipCloseTag rest)

def clfRangeOp (minIn maxIn minOut maxOut : Float32)
    (hasMinIn hasMaxIn hasMinOut hasMaxOut : Bool) (noclamp : Bool) :
    Except ClfError ClfOp :=
  if hasMinIn != hasMinOut || hasMaxIn != hasMaxOut || (!hasMinIn && !hasMaxIn) then
    Except.error .parse
  else if hasMinIn && hasMaxIn && !(maxIn > minIn) then Except.error .parse
  else
    let (scale, offset) :=
      if hasMinIn && hasMaxIn then
        let scale := (maxOut - minOut) / (maxIn - minIn)
        (scale, minOut - minIn * scale)
      else if hasMinIn then (1.0, minOut - minIn)
      else (1.0, maxOut - maxIn)
    let unbounded : Float32 := -3.4e38
    let unboundedHi : Float32 := 3.4e38
    let full := hasMinIn && hasMaxIn
    let mnodef : Float32 := if hasMinOut then minOut else unbounded
    let mxnodef : Float32 := if hasMaxOut then maxOut else unboundedHi
    let scale4 := [scale, scale, scale, 1.0]
    let off4 := [offset, offset, offset, 0.0]
    let mn4 := [mnodef, mnodef, mnodef, unbounded]
    let mx4 := [mxnodef, mxnodef, mxnodef, unboundedHi]
    let cl := !(noclamp && full)
    Except.ok (.range scale4 off4 mn4 mx4 cl cl)

/-- `clf_range` state: the four values plus presence flags (C locals). -/
structure RngSt where
  (minIn maxIn minOut maxOut : Float32)
  (hasMinIn hasMaxIn hasMinOut hasMaxOut : Bool)
  deriving Repr

/-- `clf_range`: min/max in/out values, OCIO RangeOpData semantics. -/
def clfRange (cs0 : List Char) (inS outS : Float32) (noclamp : Bool) :
    Except ClfError (List ClfOp × List Char) :=
  let rec loop (fuel : Nat) (cs : List Char) (st : RngSt) :
      Except ClfError (RngSt × List Char) :=
    if fuel = 0 then Except.error .parse
    else
      let (isOpen, tag, rest) := xtag cs
      if !isOpen then
        match xskipClose rest with
        | (true, rest2) => Except.ok (st, rest2)
        | (false, _) => Except.error .parse
      else if (tag == "minInValue" || tag == "maxInValue" ||
               tag == "minOutValue" || tag == "maxOutValue") then
        match elemFloat rest with
        | Except.error e => Except.error e
        | Except.ok (v, rest) =>
          let v := if tag.toList.getD 3 ' ' == 'I' then v / inS else v / outS
          if tag == "minInValue" then loop (fuel - 1) rest ⟨v, st.maxIn, st.minOut, st.maxOut, true, st.hasMaxIn, st.hasMinOut, st.hasMaxOut⟩
          else if tag == "maxInValue" then loop (fuel - 1) rest ⟨st.minIn, v, st.minOut, st.maxOut, st.hasMinIn, true, st.hasMinOut, st.hasMaxOut⟩
          else if tag == "minOutValue" then loop (fuel - 1) rest ⟨st.minIn, st.maxIn, v, st.maxOut, st.hasMinIn, st.hasMaxIn, true, st.hasMaxOut⟩
          else loop (fuel - 1) rest ⟨st.minIn, st.maxIn, st.minOut, v, st.hasMinIn, st.hasMaxIn, st.hasMinOut, true⟩
      else
        loop (fuel - 1) (xskipElem rest tag) st
  match loop (cs0.length + 1) cs0 ⟨0.0, 0.0, 0.0, 0.0, false, false, false, false⟩ with
  | Except.error e => Except.error e
  | Except.ok (st, rest) =>
    match clfRangeOp st.minIn st.maxIn st.minOut st.maxOut
        st.hasMinIn st.hasMaxIn st.hasMinOut st.hasMaxOut noclamp with
    | Except.error e => Except.error e
    | Except.ok op => Except.ok ([op], rest)

/-! ## Exponent / Log / CDL / LUT handlers -/

/-- `clf_param`: one named per-channel parameter with defaults. -/
structure ClfParam where
  name : String
  (v0 v1 v2 : Float32)
  set : Bool
  deriving Repr

/-- `clf_read_params`: read the attributes of a parameter element
  (`name="value"`, optional `channel="R|G|B"`), then skip the
  element. Returns the updated parameter list (each entry's `set`
  flag records whether any of its values was supplied). -/
def clfReadParams (cs0 : List Char) (tag : String) (params : List ClfParam) :
    List ClfParam × List Char :=
  let n := params.length
  let rec attrs (fuel : Nat) (cs : List Char)
      (ch : Int) (tmp : List (Float32 × Bool)) :
      List (Float32 × Bool) × Int × List Char :=
    match fuel with
    | 0 => (tmp, ch, cs)
    | fuel + 1 =>
      let (found, key, val, rest) := xa cs
      if !found then (tmp, ch, rest)
      else if key == "channel" then
        let ch' := match val.toList.getD 0 ' ' with
          | 'R' => (0 : Int)
          | 'G' => (1 : Int)
          | 'B' => (2 : Int)
          | _ => (-2 : Int)
        attrs fuel rest ch' tmp
      else
        match (params.map (·.name)).findIdx? (fun nm => nm == key) with
        | none => attrs fuel rest ch tmp
        | some i =>
          if i ≥ n then attrs fuel rest ch tmp
          else
            match readF32 val.toList with
            | none => attrs fuel rest ch tmp
            | some (v, _) => attrs fuel rest ch (tmp.set i (v, true))
  let (tmp, ch, cs) := attrs (cs0.length + 1) cs0 (-1) (params.map (fun _ => (0.0, false)))
  let cs' := xskipElem cs tag
  if ch = -2 then (params, cs')
  else
    let updated := (List.range n).map (fun i =>
      let (v, has) := tmp.getD i (0.0, false)
      let p := params.getD i ⟨"", 0.0, 0.0, 0.0, false⟩
      if has then
        let setChan := fun (c : Nat) (x : Float32) =>
          if ch < 0 || ch = (c : Int) then v else x
        ⟨p.name, setChan 0 p.v0, setChan 1 p.v1, setChan 2 p.v2, true⟩
      else p)
    (updated, cs')

/-- `moncurve_params` (C, `toc_processor.c`): `Float64` intermediates,
  `Float32` outputs, with `powf` via `Tocio.Math.powf`. -/
def moncurveParams (gamma offset : Float32) :
    Float32 × Float32 × Float32 × Float32 × Float32 :=
  let G : Float := max (Float32.toFloat gamma) 1.000001
  let O : Float := max (Float32.toFloat offset) 1e-6
  let a : Float := (G - 1.0) / O
  let b : Float := O * G / ((G - 1.0) * (1.0 + O))
  let scale : Float32 := Float.toFloat32 (1.0 / (1.0 + O))
  let off : Float32 := Float.toFloat32 (O / (1.0 + O))
  let brk : Float32 := Float.toFloat32 (O / (G - 1.0))
  let pwr : Float32 := powf (Float.toFloat32 b) (Float.toFloat32 G)
  let slope : Float32 := Float.toFloat32 (a * Float32.toFloat pwr)
  let g2 : Float32 := Float.toFloat32 G
  (scale, off, g2, brk, slope)

/-- `toc_push_exp_linear`: MonCurve params for all four channels. -/
def pushExpLinear (gamma offset : List Float32) (inverse mirror : Bool) :
    ClfOp :=
  let ch := fun (i : Nat) =>
    moncurveParams (gamma.getD i 1.0) (offset.getD i 0.0)
  .expLinear
    (List.range 4 |>.map (fun i => (ch i).1))
    (List.range 4 |>.map (fun i => (ch i).2.1))
    (List.range 4 |>.map (fun i => (ch i).2.2.1))
    (List.range 4 |>.map (fun i => (ch i).2.2.2.1))
    (List.range 4 |>.map (fun i => (ch i).2.2.2.2))
    inverse mirror

/-- `clf_gamma` (C): the `Gamma` and `Exponent` styles (basic/monCurve,
  Mirror/PassThru, Fwd/Rev). `ptag` is the parameter element name
  (`GammaParams` or `ExponentParams`), `empty` a self-closing node.
  OpenColorIO bounds the parameters (basic gamma 0.01..100, monCurve gamma
  1..10 and offset 0..0.9), needs `gamma` in a parameter element, rejects an
  `offset` on a basic style, and reads a node without a parameter element as
  the identity form of the style. `gamma` and `exponent` name the same value. -/
def clfGammaLike (cs0 : List Char) (style0 : String) (ptag : String) (empty : Bool) :
    Except ClfError (List ClfOp × List Char) :=
  if !(clfPrefix style0 "monCurve") && !(clfPrefix style0 "basic") then
    Except.error .unsupported
  else
    let mon := clfPrefix style0 "monCurve"
    let rest0 := if mon then String.ofList (style0.toList.drop 8)
                 else String.ofList (style0.toList.drop 5)
    let (neg, rest1) : Nat × String :=
      if clfPrefix rest0 "Mirror" then (1, String.ofList (rest0.toList.drop 6))
      else if !mon && clfPrefix rest0 "PassThru" then
        (2, String.ofList (rest0.toList.drop 8))
      else (0, rest0)
    let rev := rest1 == "Rev"
    if rest1 != "Fwd" && !rev then Except.error .unsupported
    else
      let defaults : List ClfParam :=
        [⟨"gamma", 1.0, 1.0, 1.0, false⟩, ⟨"exponent", 1.0, 1.0, 1.0, false⟩,
         ⟨"offset", 0.0, 0.0, 0.0, false⟩]
      let rec loop (fuel : Nat) (cs : List Char) (p : List ClfParam) (seen : Nat) :
          Except ClfError (List ClfParam × Nat × List Char) :=
        if fuel = 0 then Except.error .parse
        else
          let (isOpen, tag, rest) := xtag cs
          if !isOpen then
            match xskipClose rest with
            | (true, rest2) => Except.ok (p, seen, rest2)
            | (false, _) => Except.error .parse
          else if tag == ptag then
            let (p2, rest) := clfReadParams rest tag p
            loop (fuel - 1) rest p2 (seen + 1)
          else loop (fuel - 1) (xskipElem rest tag) p seen
      let parsed : Except ClfError (List ClfParam × Nat × List Char) :=
        if empty then Except.ok (defaults, 0, cs0)
        else loop (cs0.length + 1) cs0 defaults 0
      match parsed with
      | Except.error e => Except.error e
      | Except.ok (p, seen, rest) =>
        let g0 := p.getD 0 ⟨"", 1.0, 1.0, 1.0, false⟩
        let gAl := p.getD 1 ⟨"", 1.0, 1.0, 1.0, false⟩
        let g := if !g0.set && gAl.set then gAl else g0
        let o1 := p.getD 2 ⟨"", 0.0, 0.0, 0.0, false⟩
        let gv := [g.v0, g.v1, g.v2]
        let ov := [o1.v0, o1.v1, o1.v2]
        let inRange := if mon then
            gv.all (fun x => 1.0 ≤ x && x ≤ 10.0) &&
            ov.all (fun x => 0.0 ≤ x && x ≤ 0.9)
          else gv.all (fun x => 0.01 ≤ x && x ≤ 100.0)
        if seen > 0 && !g.set then Except.error .parse
        else if !mon && o1.set then Except.error .parse
        else if mon && seen > 0 && !o1.set then Except.error .parse
        else if !inRange then Except.error .parse
        else if mon then
          Except.ok ([pushExpLinear [g.v0, g.v1, g.v2, 1.0] [o1.v0, o1.v1, o1.v2, 0.0]
            rev (neg == 1)], rest)
        else
          let e := [g.v0, g.v1, g.v2, 1.0].map (fun v =>
            if rev then (if v != 0.0 then 1.0 / v else 1.0) else v)
          Except.ok ([.exponent e neg], rest)

/-- `clf_exponent`: the `Exponent` node (`<ExponentParams>` children). -/
def clfExponent (cs0 : List Char) (style0 : String) :
    Except ClfError (List ClfOp × List Char) :=
  clfGammaLike cs0 style0 "ExponentParams" false

/-- `clf_gamma`: the `Gamma` node (`<GammaParams>` children). -/
def clfGamma (cs0 : List Char) (style0 : String) :
    Except ClfError (List ClfOp × List Char) :=
  clfGammaLike cs0 style0 "GammaParams" false

/-- `toc_push_logcam` per-channel linear-segment computation:
  returns `(linear_slope, linear_offset)` — with an explicit
  `linearSlope` when given, else the C1-continuity derivation. -/
def logcamLin (base ls lo ns no brk : Float32) (lslope : Option Float32) :
    Float32 × Float32 :=
  let lnb : Float32 := log2f base * 0.6931471805599453
  let xb : Float32 := ns * brk + no
  let xbPos : Float32 := if xb > 0.0 then xb else 1e-30
  let yb : Float32 := ls * (log2f xbPos / log2f base) + lo
  let lsl : Float32 := lslope.getD (ls * ns / ((if xb != 0.0 then xb else 1e-30) * lnb))
  (lsl, yb - lsl * brk)

/-- `clf_log`: Log styles (log10/log2/antiLog*, linToLog/logToLin,
  cameraLinToLog/cameraLogToLin). -/
def clfLog (cs0 : List Char) (style : String) (empty : Bool) :
    Except ClfError (List ClfOp × List Char) :=
  let (simple, base0, inverse0, camera0) :=
    if style == "log10" then (true, (10.0 : Float32), false, false)
    else if style == "log2" then (true, (2.0 : Float32), false, false)
    else if style == "antiLog10" then (true, (10.0 : Float32), true, false)
    else if style == "antiLog2" then (true, (2.0 : Float32), true, false)
    else if style == "linToLog" then (false, (2.0 : Float32), false, false)
    else if style == "logToLin" then (false, (2.0 : Float32), true, false)
    else if style == "cameraLinToLog" then (false, (2.0 : Float32), false, true)
    else if style == "cameraLogToLin" then (false, (2.0 : Float32), true, true)
    else (false, (2.0 : Float32), false, false)
  if !(style == "log10" || style == "log2" || style == "antiLog10" ||
      style == "antiLog2" || style == "linToLog" || style == "logToLin" ||
      style == "cameraLinToLog" || style == "cameraLogToLin") then
    Except.error .unsupported
  else
    let defaults : List ClfParam :=
      [⟨"base", 2.0, 2.0, 2.0, false⟩,
       ⟨"logSideSlope", 1.0, 1.0, 1.0, false⟩,
       ⟨"logSideOffset", 0.0, 0.0, 0.0, false⟩,
       ⟨"linSideSlope", 1.0, 1.0, 1.0, false⟩,
       ⟨"linSideOffset", 0.0, 0.0, 0.0, false⟩,
       ⟨"linSideBreak", 0.0, 0.0, 0.0, false⟩,
       ⟨"linearSlope", 0.0, 0.0, 0.0, false⟩]
    let finish (p : List ClfParam) (rest : List Char) :
        Except ClfError (List ClfOp × List Char) :=
      if !simple then
        let base := (p.getD 0 ⟨"", 2.0, 2.0, 2.0, false⟩).v0
        if !(base > 0.0) || base == 1.0 then Except.error .parse
        else if camera0 then
          let brk := p.getD 5 ⟨"", 0.0, 0.0, 0.0, false⟩
          if !brk.set then Except.error .parse
          else
            let ls := p.getD 1 ⟨"", 1.0, 1.0, 1.0, false⟩
            let lo := p.getD 2 ⟨"", 0.0, 0.0, 0.0, false⟩
            let ns := p.getD 3 ⟨"", 1.0, 1.0, 1.0, false⟩
            let no := p.getD 4 ⟨"", 0.0, 0.0, 0.0, false⟩
            let lv := p.getD 6 ⟨"", 0.0, 0.0, 0.0, false⟩
            let chSel := fun (i : Nat) (x : List Float32) (d : Float32) =>
              match i with | 0 => x.getD 0 d | 1 => x.getD 1 d | _ => x.getD 2 d
            let logSl := List.range 3 |>.map (fun i => chSel i [ls.v0, ls.v1, ls.v2] 1.0)
            let logOf := List.range 3 |>.map (fun i => chSel i [lo.v0, lo.v1, lo.v2] 0.0)
            let linSl := List.range 3 |>.map (fun i => chSel i [ns.v0, ns.v1, ns.v2] 1.0)
            let linOf := List.range 3 |>.map (fun i => chSel i [no.v0, no.v1, no.v2] 0.0)
            let linBr := List.range 3 |>.map (fun i => chSel i [brk.v0, brk.v1, brk.v2] 0.0)
            let linPer := List.range 3 |>.map (fun i =>
              logcamLin base (logSl.getD i 1.0) (logOf.getD i 0.0)
                (linSl.getD i 1.0) (linOf.getD i 0.0) (linBr.getD i 0.0)
                (if lv.set then some (chSel i [lv.v0, lv.v1, lv.v2] 0.0) else none))
            let linSlo := linPer.map (·.1)
            let linOff' := linPer.map (·.2)
            Except.ok ([.logCam base inverse0 logSl logOf linSl linOf linBr linSlo linOff'], rest)
        else
          let ls := p.getD 1 ⟨"", 1.0, 1.0, 1.0, false⟩
          let lo := p.getD 2 ⟨"", 0.0, 0.0, 0.0, false⟩
          let ns := p.getD 3 ⟨"", 1.0, 1.0, 1.0, false⟩
          let no := p.getD 4 ⟨"", 0.0, 0.0, 0.0, false⟩
          Except.ok ([.log base inverse0 [ls.v0, ls.v1, ls.v2] [lo.v0, lo.v1, lo.v2]
            [ns.v0, ns.v1, ns.v2] [no.v0, no.v1, no.v2]], rest)
      else
        Except.ok ([.log base0 inverse0 [1.0, 1.0, 1.0] [0.0, 0.0, 0.0]
          [1.0, 1.0, 1.0] [0.0, 0.0, 0.0]], rest)
    if empty then finish defaults cs0
    else
      let rec loop (fuel : Nat) (cs : List Char) (p : List ClfParam) :
          Except ClfError (List ClfParam × List Char) :=
        if fuel = 0 then Except.error .parse
        else
          let (isOpen, tag, rest) := xtag cs
          if !isOpen then
            match xskipClose rest with
            | (true, rest2) => Except.ok (p, rest2)
            | (false, _) => Except.error .parse
          else if tag == "LogParams" then
            let (p2, rest) := clfReadParams rest tag p
            loop (fuel - 1) rest p2
          else loop (fuel - 1) (xskipElem rest tag) p
      match loop (cs0.length + 1) cs0 defaults with
      | Except.error e => Except.error e
      | Except.ok (p, rest) => finish p rest

/-- `toc_push_cdl`: forward is one CDL op; the inverse is basic ops (inverse
  saturation, inverse power, inverse slope/offset), with a 0..1 clamp before
  each step when the style clamps. -/
def pushCdl (sl of pw : List Float32) (sat : Float32) (clampVal inverse : Bool) :
    List ClfOp :=
  if inverse then
    let rcp (v : Float32) : Float32 := 1.0 / (if v > 0.01 then v else 0.01)
    let unb : Float32 := 3.4e38
    let slopeOffset (s o : List Float32) : ClfOp :=
      let lo : Float32 := if clampVal then 0.0 else -unb
      let hi : Float32 := if clampVal then 1.0 else unb
      .range (s ++ [1.0]) (o ++ [0.0]) [lo, lo, lo, -unb] [hi, hi, hi, unb] clampVal clampVal
    let clamp01 : List ClfOp :=
      if clampVal then [slopeOffset [1.0, 1.0, 1.0] [0.0, 0.0, 0.0]] else []
    let ny : Float32 := rcp sat
    let luma : List Float32 := [0.2126, 0.7152, 0.0722]
    let m : List Float32 := (List.range 16).map (fun idx =>
      let i := idx % 4
      let j := idx / 4
      if i < 3 && j < 3 then (if i == j then ny else 0.0) + (1.0 - ny) * luma.getD j 0.0
      else if idx == 15 then 1.0 else 0.0)
    let s := (sl.take 3).map rcp
    let o := (List.zip of s).map (fun (a, b) => -a * b)
    clamp01 ++ [.matrix m [0.0, 0.0, 0.0, 0.0]] ++ clamp01 ++
      [.exponent ((pw.take 3).map rcp ++ [1.0]) (if clampVal then 0 else 2), slopeOffset s o]
  else [.cdl sl of pw sat clampVal]

/-- `clf_cdl`: ASC_CDL styles and SOP/SatNode children. -/
def clfCdl (cs0 : List Char) (style : String) :
    Except ClfError (List ClfOp × List Char) :=
  let (inverse, clampVal) :=
    if style == "" || style == "Fwd" then (false, true)
    else if style == "Rev" then (true, true)
    else if style == "FwdNoClamp" then (false, false)
    else if style == "RevNoClamp" then (true, false)
    else (false, true)
  if !(style == "" || style == "Fwd" || style == "Rev" ||
      style == "FwdNoClamp" || style == "RevNoClamp") then
    Except.error .unsupported
  else
    let rec inner (fuel : Nat) (cs : List Char)
        (st : List Float32 × List Float32 × List Float32 × Float32) :
        Except ClfError (List Float32 × List Float32 × List Float32 × Float32 × List Char) :=
      if fuel = 0 then Except.error .parse
      else
        let (isOpen, tag, rest) := xtag cs
        if !isOpen then
          match xskipClose rest with
          | (true, rest2) => Except.ok (st.1, st.2.1, st.2.2.1, st.2.2.2, rest2)
          | (false, _) => Except.error .parse
        else if (tag == "Slope" || tag == "Offset" || tag == "Power" || tag == "Saturation") then
          let want := if tag == "Saturation" then 1 else 3
          match xc rest with
          | (true, _) => Except.error .parse
          | (false, rest) =>
            let (vals, rest) := xfloats rest want
            if vals.length != want then Except.error .parse
            else
              let st' := if tag == "Slope" then (vals, st.2.1, st.2.2.1, st.2.2.2)
                        else if tag == "Offset" then (st.1, vals, st.2.2.1, st.2.2.2)
                        else if tag == "Power" then (st.1, st.2.1, vals, st.2.2.2)
                        else (st.1, st.2.1, st.2.2.1, vals.getD 0 1.0)
              inner (fuel - 1) (skipCloseTag rest) st'
        else inner (fuel - 1) (xskipElem rest tag) st
    let rec loop (fuel : Nat) (cs : List Char)
        (st : List Float32 × List Float32 × List Float32 × Float32) :
        Except ClfError (List Float32 × List Float32 × List Float32 × Float32 × List Char) :=
      if fuel = 0 then Except.error .parse
      else
        let (isOpen, tag, rest) := xtag cs
        if !isOpen then
          match xskipClose rest with
          | (true, rest2) => Except.ok (st.1, st.2.1, st.2.2.1, st.2.2.2, rest2)
          | (false, _) => Except.error .parse
        else if tag == "SOPNode" || tag == "SatNode" then
          match xc rest with
          | (true, rest) => loop (fuel - 1) rest st
          | (false, rest) =>
            match inner (fuel - 1) rest st with
            | Except.error e => Except.error e
            | Except.ok (sl, of, pw, sat, rest) => loop (fuel - 1) rest (sl, of, pw, sat)
        else loop (fuel - 1) (xskipElem rest tag) st
    match loop (cs0.length + 1) cs0 ([1, 1, 1], [0, 0, 0], [1, 1, 1], 1.0) with
    | Except.error e => Except.error e
    | Except.ok (sl, of, pw, sat, rest) =>
      Except.ok (pushCdl sl of pw sat clampVal inverse, rest)

/-- `clf_lut1d`: `<Array dim="length channels">` with 1- or
  3-component entries (replicated to 3 channels), scaled by input bit depth for
  inverse nodes and output bit depth for forward nodes. -/
def clfLut1d (cs0 : List Char) (scale : Float32) (inverse : Bool) (rawhalfs : Bool)
    (hueAdjust : Bool) :
    Except ClfError (List ClfOp × List Char) :=
  let rec loop (fuel : Nat) (cs : List Char)
      (data : Option (Nat × Nat × List Float32)) :
      Except ClfError (Nat × Nat × List Float32 × List Char) :=
    if fuel = 0 then Except.error .parse
    else
      let (isOpen, tag, rest) := xtag cs
      if !isOpen then
        match xskipClose rest, data with
        | (true, rest2), some (ln, ch, d) => Except.ok (ln, ch, d, rest2)
        | (false, _), _ => Except.error .parse
        | (_, _), none => Except.error .parse
      else if tag == "Array" then
        let (dims, rest) := arrayDims rest
        if data.isSome then Except.error .parse
        else if dims.length != 2 then Except.error .unsupported
        else
          let length := dims.getD 0 0
          let channels := dims.getD 1 0
          if (channels != 1 && channels != 3) || length < 2 || length > (1 <<< 20) then
            Except.error .parse
          else if !spiValuesFit (length * channels) rest.length then
            Except.error .parse
          else
            let (tmp, rest) :=
              if rawhalfs then xbits rest (length * channels)
              else xfloats rest (length * channels)
            if tmp.length != length * channels then Except.error .parse
            else
              let samples := tmp.toArray
              let data := (List.range (length * 3)).map (fun i =>
                let row := i / 3
                let c := min (i % 3) (channels - 1)
                if rawhalfs then samples[row * channels + c]?.getD 0.0
                else samples[row * channels + c]?.getD 0.0 / scale)
              loop (fuel - 1) (skipCloseTag rest) (some (length, channels, data))
      else loop (fuel - 1) (xskipElem rest tag) data
  do
    let (ln, _, d, rest) ← loop (cs0.length + 1) cs0 none
    if !inverse then return ([.lut1d ln 0 1 d hueAdjust], rest)
    match InverseLut1d.bake ln d.toArray with
    | some (m, lo, hi, table) => return ([.lut1d m lo hi table hueAdjust], rest)
    | none => throw .noninvertible

/-- `clf_lut3d`: `<Array dim="N N N 3">` entries stored blue-fastest
  in the file; transposed to the RED-fastest layout (as C does) and
  normalized using the input depth for inverse nodes, output depth otherwise. -/
def clfLut3d (cs0 : List Char) (tetra : Bool) (scale : Float32) (inverse : Bool) :
    Except ClfError (List ClfOp × List Char) :=
  let rec loop (fuel : Nat) (cs : List Char)
      (data : Option (Nat × List Float32)) :
      Except ClfError (Nat × List Float32 × List Char) :=
    if fuel = 0 then Except.error .parse
    else
      let (isOpen, tag, rest) := xtag cs
      if !isOpen then
        match xskipClose rest, data with
        | (true, rest2), some (sz, d) => Except.ok (sz, d, rest2)
        | (false, _), _ => Except.error .parse
        | (_, _), none => Except.error .parse
      else if tag == "Array" then
        let (dims, rest) := arrayDims rest
        if data.isSome then Except.error .parse
        else if dims.length != 4 || dims.getD 3 0 != 3 then Except.error .unsupported
        else
          let size := dims.getD 0 0
          if dims.getD 1 0 != size || dims.getD 2 0 != size || size < 2 || size > 256 then
            Except.error .parse
          else if !spiValuesFit (size * size * size * 3) rest.length then
            Except.error .parse
          else
            let need := size * size * size * 3
            let (file, rest) := xfloats rest need
            if file.length != need then Except.error .parse
            else
              let file := file.toArray
              let data := (List.range (size * size * size)).map (fun pos =>
                let ir := pos % size
                let ig := (pos / size) % size
                let ib := pos / (size * size)
                let src := ((ir * size + ig) * size + ib) * 3
                [file.getD (src + 0) 0.0 / scale,
                 file.getD (src + 1) 0.0 / scale,
                 file.getD (src + 2) 0.0 / scale])
                |>.flatten
              loop (fuel - 1) (skipCloseTag rest) (some (size, data))
      else loop (fuel - 1) (xskipElem rest tag) data
  do
    let (sz, d, rest) ← loop (cs0.length + 1) cs0 none
    if !inverse then return ([.lut3d sz [0,0,0] [1,1,1] d tetra], rest)
    match InverseLut3d.bake sz d.toArray tetra with
    | some (lo, hi, table) => return ([.lut3d 48 lo hi table tetra], rest)
    | none => throw .noninvertible

/-! ## Dispatcher (`toc_load_clf`) -/

/-- The top-level skip-loop for unknown process nodes (C's else
  branch), fuel-bounded by the remaining input. -/
def unknownSkipLoop (fuel : Nat) (cs : List Char) (skipTag : String) :
    Except ClfError (List Char) :=
  match fuel with
  | 0 => Except.error .parse
  | fuel + 1 =>
    if cs.isEmpty then Except.ok cs
    else
      let (isOpen, tag, rest) := xtag cs
      if isOpen then
        let (_, rest) := xc rest
        unknownSkipLoop fuel rest skipTag
      else if tag == skipTag then
        Except.ok (rest.drop 1)
      else
        unknownSkipLoop fuel (rest.drop 1) skipTag

/-! ## ExposureContrast -/

/-- State of a `<ECParams>` element: the six values and which of the three
  values OpenColorIO requires have arrived. -/
structure EcSt where
  (exposure contrast gamma pivot step gray : Float32)
  (hasExp hasCon hasPiv : Bool)

/-- The values an absent `<ECParams>` attribute keeps (OpenColorIO's). -/
def ecDefaults : EcSt :=
  ⟨0.0, 1.0, 1.0, 0.18, 0.088, 0.435, false, false, false⟩

/-- A string without its surrounding spaces. -/
def ecTrim (s : String) : String :=
  let cs := s.toList.dropWhile (fun c => c.val ≤ 32)
  String.ofList ((cs.reverse.dropWhile (fun c => c.val ≤ 32)).reverse)

/-- One `<ECParams>` attribute. A value that is not a number is a parse error;
  an attribute tocio does not know is ignored (OpenColorIO warns about it). -/
def ecAttr (key val : String) (st : EcSt) : Except ClfError EcSt :=
  let num : Except ClfError Float32 :=
    match readF32 (ecTrim val).toList with
    | some (v, rest) => if rest.isEmpty then Except.ok v else Except.error .parse
    | none => Except.error .parse
  match key with
  | "exposure" => num.map (fun v => { st with exposure := v, hasExp := true })
  | "contrast" => num.map (fun v => { st with contrast := v, hasCon := true })
  | "gamma" => num.map (fun v => { st with gamma := v })
  | "pivot" => num.map (fun v => { st with pivot := v, hasPiv := true })
  | "logExposureStep" => num.map (fun v => { st with step := v })
  | "logMidGray" => num.map (fun v => { st with gray := v })
  | _ => Except.ok st

/-- `toc_push_exposure_contrast`: the range and exponent ops of one
  exposure/contrast step (`style` 0 linear, 1 video, 2 log). The log style is
  one affine range on its own log-encoded values. -/
def pushExposureContrast (style : Nat) (exposure contrast gamma pivot step gray : Float32)
    (invert : Bool) : List ClfOp :=
  let un : Float32 := 3.4e38
  let rg (s o : Float32) : ClfOp :=
    .range [s, s, s, 1.0] [o, o, o, 0.0] [-un, -un, -un, -un] [un, un, un, un] false false
  let contrast0 := contrast * gamma
  let pivot0 := if pivot > 0.001 then pivot else 0.001
  if style = 2 then
    let pivot1 := log2f (pivot0 / 0.18) * step + gray
    let pivot2 := if pivot1 > 0.0 then pivot1 else 0.0
    let exposure1 := exposure * step
    let contrast1 := if invert then (if contrast0 != 0.0 then 1.0 / contrast0 else 0.0)
                     else contrast0
    let contrast2 := if contrast1 > 0.001 then contrast1 else 0.001
    let o := if invert then pivot2 - pivot2 * contrast2 - exposure1
             else (exposure1 - pivot2) * contrast2 + pivot2
    [rg contrast2 o]
  else
    let contrast1 := if contrast0 > 0.001 then contrast0 else 0.001
    let k : Float32 := 0.54644808743169393
    let (pivot1, exposure1) : Float32 × Float32 :=
      if style = 1 then (powf pivot0 k, exposure * k) else (pivot0, exposure)
    let exposure2 := exp2f exposure1
    if contrast1 = 1.0 then
      [rg (if invert then 1.0 / exposure2 else exposure2) 0.0]
    else
      let s1 := if invert then 1.0 / pivot1 else exposure2 / pivot1
      let p := if invert then 1.0 / contrast1 else contrast1
      let s2 := if invert then pivot1 / exposure2 else pivot1
      [rg s1 0.0, .exponent [p, p, p, 1.0] 0, rg s2 0.0]

/-- `clf_exposure_contrast`: the `style` attribute (`linear`, `video`, `log`, each
  with an optional `Rev` suffix, without case) and the `<ECParams>` child. -/
def clfExposureContrast (cs0 : List Char) : Except ClfError (List ClfOp × List Char) :=
  let rec attrs (fuel : Nat) (cs : List Char) (style : Option String) :
      Option String × List Char :=
    if fuel = 0 then (style, cs)
    else
      let (found, key, val, rest) := xa cs
      if !found then (style, rest)
      else if key == "style" then attrs (fuel - 1) rest (some val)
      else attrs (fuel - 1) rest style
  let (styleOpt, rest1) := attrs (cs0.length + 1) cs0 none
  match styleOpt with
  | none => Except.error .parse
  | some style =>
    let low := style.toList.map (fun c =>
      if c ≥ 'A' && c ≤ 'Z' then Char.ofNat (c.toNat + 32) else c)
    let sname := String.ofList low
    let rev := sname.endsWith "rev"
    let base := if rev then String.ofList (sname.toList.take (sname.length - 3)) else sname
    let styleIdx : Option Nat :=
      if base == "linear" then some 0
      else if base == "video" then some 1
      else if base == "log" then some 2
      else none
    match styleIdx with
    | none => Except.error .unsupported
    | some idx =>
      let (selfc, rest2) := xc rest1
      if selfc then Except.error .parse
      else
        let rec params (fuel : Nat) (cs : List Char) (st : EcSt) :
            Except ClfError (EcSt × List Char) :=
          if fuel = 0 then Except.error .parse
          else
            let (found, key, val, rest) := xa cs
            if !found then Except.ok (st, rest)
            else
              match ecAttr key val st with
              | Except.error e => Except.error e
              | Except.ok st2 => params (fuel - 1) rest st2
        let rec kids (fuel : Nat) (cs : List Char) (st : EcSt) :
            Except ClfError (EcSt × List Char) :=
          if fuel = 0 then Except.error .parse
          else
            let (isOpen, tag, rest) := xtag cs
            if !isOpen then
              match xskipClose rest with
              | (true, rest2) => Except.ok (st, rest2)
              | (false, _) => Except.error .parse
            else if tag == "ECParams" then
              match params (cs.length + 1) rest st with
              | Except.error e => Except.error e
              | Except.ok (st2, rest2) => kids (fuel - 1) (xskipElem rest2 tag) st2
            else kids (fuel - 1) (xskipElem rest tag) st
        match kids (rest2.length + 1) rest2 ecDefaults with
        | Except.error e => Except.error e
        | Except.ok (st, rest3) =>
          if !st.hasExp || !st.hasCon || !st.hasPiv then Except.error .parse
          else
            Except.ok (pushExposureContrast idx st.exposure st.contrast st.gamma
                          st.pivot st.step st.gray rev, rest3)

/-! ## The `FixedFunction` node -/

/-- `FixedFunctionOpData.cpp`: the `style` of a `FixedFunction` node, in lower
  case and in table order (the first match wins, as in
  `toc_ff_style_for_clf`). The ACES 2.0 entries name one stage each. -/
def ffClfNames : List (String × Nat) :=
  [("redmod03fwd", 10), ("redmod03rev", 11), ("redmod10fwd", 12), ("redmod10rev", 13),
   ("glow03fwd", 8), ("glow03rev", 9), ("glow10fwd", 0), ("glow10rev", 1),
   ("darktodim10", 2), ("dimtodark10", 3),
   ("gamutcomp13fwd", 4), ("gamutcomp13rev", 5),
   ("surround", 6), ("rec2100surroundfwd", 6), ("rec2100surroundrev", 7),
   ("rgb_to_hsv", 14), ("hsv_to_rgb", 15),
   ("xyz_to_xyy", 16), ("xyy_to_xyz", 17),
   ("xyz_to_uvy", 18), ("uvy_to_xyz", 19),
   ("xyz_to_luv", 20), ("luv_to_xyz", 21),
   ("acesoutputtransform20fwd", 100), ("acesoutputtransform20inv", 101),
   ("rgb_to_jmh_20", 102),
   ("tonescalecompress20fwd", 104), ("tonescalecompress20inv", 105),
   ("gamutcompress20fwd", 106), ("gamutcompress20inv", 107)]

/-- `ff_lower_is`: a case-insensitive full match against a lower-case name. -/
def ffNameIs (name lower : String) : Bool :=
  name.length == lower.length &&
    (name.toList.zip lower.toList).all (fun (a, b) =>
      (if a ≥ 'A' && a ≤ 'Z' then Char.ofNat (a.toNat + 32) else a) == b)

/-- `toc_ff_style_for_clf`: the style id of a `FixedFunction` name. -/
def ffClfStyle (name : String) : Option Nat :=
  (ffClfNames.find? (fun (n, _) => ffNameIs name n)).map (fun p => p.2)

/-- `ff_param`: parameter `i`, or the style's default when the list is short. -/
def ffParam (vals : List Float32) (i : Nat) (dflt : Float32) : Float32 :=
  vals.getD i dflt

/-- `ff_param_slots`: the exact parameter count of a style below the
  gamma / double log curves (everything below the gamma log must match it). -/
def ffParamSlots (id : Nat) : Nat :=
  match id - id % 2 with
  | 6 => 1
  | 4 => 7
  | _ => 0

/-- `gamma_log_vals`: OpenColorIO's 10 parameters into the op layout. The YAML
  `BuiltinTransform` entry of the same builder is modelled in
  `Tocio.ProcessorModel` (`gammaLogParams` / `doubleLogParams`). -/
def gammaLogVals (v : List Float32) : Option (List Float32) :=
  if v.length != 10 then none
  else
    let base := v.getD 5 0.0
    let p0 := v.getD 0 0.0
    let p1 := v.getD 1 0.0
    let p2 := v.getD 2 0.0
    let p3 := v.getD 3 0.0
    let p4 := v.getD 4 0.0
    if !(base > 0.0) || base == 1.0 || p0 >= p1 || p2 == 0.0 then none
    else
      let p5 := v.getD 6 0.0 / log2f base
      let p6 := v.getD 7 0.0
      let p7 := v.getD 8 0.0
      let p8 := v.getD 9 0.0
      let p9 := p3 * powz (p1 + p4) p2
      let p10 := p3 * powz (p0 + p4) p2
      if p3 == 0.0 || p5 == 0.0 || p7 == 0.0 then none
      else some [p0, p1, p2, p3, p4, p5, p6, p7, p8, p9, p10]

/-- `double_log_vals`: OpenColorIO's 13 parameters into the op layout. -/
def doubleLogVals (v : List Float32) : Option (List Float32) :=
  if v.length != 13 then none
  else
    let base := v.getD 0 0.0
    let p0 := v.getD 1 0.0
    let p1 := v.getD 2 0.0
    let p2 := v.getD 3 0.0
    let p3 := v.getD 4 0.0
    let p4 := v.getD 5 0.0
    let p5 := v.getD 6 0.0
    let p6 := v.getD 7 0.0
    let p7 := v.getD 8 0.0
    let p8 := v.getD 9 0.0
    let p9 := v.getD 10 0.0
    let p10 := v.getD 11 0.0
    let p11 := v.getD 12 0.0
    if !(base > 0.0) || base == 1.0 || p0 > p1 then none
    else
      let lb := log2f base
      let q : List Float32 := [p0, p1, p2 / lb, p3, p4, p5, p6 / lb, p7, p8, p9, p10, p11]
      if [2, 4, 6, 8].any (fun i => q.getD i 0.0 == 0.0) then none
      else some (q ++ [logSeg q 2 p0, logSeg q 6 p1])

/-- `toc_push_fixedfunc`: one fixed-function op from a style id and the
  parameters the file gives. A style below the gamma log takes exactly its
  slot count; the curves take their derived layout. The ACES 2.0 ids push a
  separate `TOC_OP_ACES_OUTPUT` op. -/
def pushFixedFunc (id : Nat) (vals : List Float32) : Except ClfError (List ClfOp) :=
  if id ≥ 100 then
    match Aces2Params.ofStyle id (vals.map fbits) with
    | some p =>
      if (p.stage == 0 || p.stage == 3) && (Aces2Gamut.makeHueTable p).isNone then
        .error .parse
      else .ok [.aces2 p]
    | none => .error .parse
  else if id < 46 && vals.length != ffParamSlots id then Except.error .parse
  else
    let id0 := id - id % 2
    let one (ps : List Float32) : Except ClfError (List ClfOp) :=
      Except.ok [.fixedfunc id ps]
    if id0 == 6 then one [ffParam vals 0 0.78]
    else if id0 == 8 then one [ffParam vals 0 0.075, ffParam vals 1 0.1]
    else if id0 == 0 then one [ffParam vals 0 0.05, ffParam vals 1 0.08]
    else if id0 == 2 then one [ffParam vals 0 0.9811]
    else if id0 == 4 then
      one ((List.range 7).map (fun k => ffParam vals k (if k == 6 then 1.0 else 0.0)))
    else if id0 == 46 then
      match gammaLogVals vals with
      | some ps => one ps
      | none => Except.error .parse
    else if id0 == 48 then
      match doubleLogVals vals with
      | some ps => one ps
      | none => Except.error .parse
    else one []

/-- `clf_fixedfunction`: the `style` and `params` attributes (`params` is a
  number list: a value that is not a number, or more than 14 of them, is a
  parse error) and then the child elements, which carry no op meaning. The
  value buffer is 256 bytes, as in C. -/
def clfFixedFunction (cs0 : List Char) : Except ClfError (List ClfOp × List Char) :=
  let rec params (fuel : Nat) (cs : List Char) (acc : List Float32) :
      Except ClfError (List Float32) :=
    match fuel with
    | 0 => Except.error .parse
    | fuel + 1 =>
      let cs := cs.dropWhile (fun c => c.val ≤ 32)
      if cs.isEmpty then Except.ok acc
      else if acc.length = 14 then Except.error .parse
      else
        match readF32 cs with
        | none => Except.error .parse
        | some (v, rest) => params fuel rest (acc ++ [v])
  let rec attrs (fuel : Nat) (cs : List Char) (style : Option Nat) (vals : List Float32) :
      Except ClfError (Option Nat × List Float32 × List Char) :=
    match fuel with
    | 0 => Except.error .parse
    | fuel + 1 =>
      let (found, key, val, rest) := xaCapped 256 cs
      if !found then Except.ok (style, vals, rest)
      else if key == "style" then
        match ffClfStyle val with
        | some id => attrs fuel rest (some id) vals
        | none => Except.error .unsupported
      else if key == "params" then
        match params (val.length + 1) val.toList vals with
        | Except.error e => Except.error e
        | Except.ok v2 => attrs fuel rest style v2
      else attrs fuel rest style vals
  match attrs (cs0.length + 1) cs0 none [] with
  | Except.error e => Except.error e
  | Except.ok (styleOpt, vals, rest1) =>
    match styleOpt with
    | none => Except.error .parse
    | some id =>
      let (selfc, rest2) := xc rest1
      let rec kids (fuel : Nat) (cs : List Char) : Option (List Char) :=
        match fuel with
        | 0 => none
        | fuel + 1 =>
          match xtag cs with
          | (false, _, rest) => some rest
          | (true, tag, rest) => kids fuel (xskipElem rest tag)
      -- xc has consumed the whole element for a self-closing node.
      let after : Option (List Char) := do
        if selfc then return rest2
        let cs3 ← kids (rest2.length + 1) rest2
        let (closed, cs4) := xskipClose cs3
        guard closed
        return cs4
      match after with
      | none => Except.error .parse
      | some rest => (pushFixedFunc id vals).map (fun ops => (ops, rest))

/-- Helper for `clfAces`: read the optional `gamma` attribute of one
  `<ACESParams>` element. -/
def acesParamsGamma (cs0 : List Char) : Except ClfError (Option Float32 × Bool × List Char) :=
  let rec loop (fuel : Nat) (cs : List Char) (gammaOpt : Option Float32) (hasGamma : Bool) :
      Except ClfError (Option Float32 × Bool × List Char) :=
    if fuel = 0 then Except.error .parse
    else
      let (found, key, val, rest) := xa cs
      if !found then Except.ok (gammaOpt, hasGamma, rest)
      else if key == "gamma" then
        match readF32 val.toList with
        | some (v, rest2) =>
          if rest2.dropWhile (fun c => c.val ≤ 32) |>.isEmpty then
            loop (fuel - 1) rest (some v) true
          else Except.error .parse
        | none => Except.error .parse
      else loop (fuel - 1) rest gammaOpt hasGamma
  loop (cs0.length + 1) cs0 none false



set_option maxHeartbeats 4000000
/-- `clf_aces`: the deprecated `<ACES>` node, which OpenColorIO reads as a
  `FixedFunction` whose style is one of the ACES 1.x names, with an optional
  `<ACESParams gamma="...">` child (only the surround styles use it). -/
def clfAces (cs0 : List Char) : Except ClfError (List ClfOp × List Char) :=
  let rec attrs (fuel : Nat) (cs : List Char) (style : Option Nat) :
      Except ClfError (Option Nat × List Char) :=
    if fuel = 0 then Except.error .parse
    else
      let (found, key, val, rest) := xa cs
      if !found then Except.ok (style, rest)
      else if key == "style" then
        match ffClfStyle val with
        | some id => attrs (fuel - 1) rest (some id)
        | none => Except.error .unsupported
      else attrs (fuel - 1) rest style
  match attrs (cs0.length + 1) cs0 none with
  | Except.error e => Except.error e
  | Except.ok (styleOpt, rest1) =>
    match styleOpt with
    | none => Except.error .parse
    | some id =>
      let (selfc, rest2) := xc rest1
      if selfc then
        match pushFixedFunc id [] with
        | Except.error e => Except.error e
        | Except.ok ops => Except.ok (ops, rest2)
      else
        let rec kids (fuel : Nat) (cs : List Char) (gammaOpt : Option Float32)
            (hasGamma : Bool) :
            Except ClfError (Option Float32 × Bool × List Char) :=
          if fuel = 0 then Except.error .parse
          else
            let (isOpen, tag, rest) := xtag cs
            if !isOpen then
              match xskipClose rest with
              | (true, rest2) => Except.ok (gammaOpt, hasGamma, rest2)
              | (false, _) => Except.error .parse
            else if tag == "ACESParams" then
              match acesParamsGamma rest with
              | Except.error e => Except.error e
              | Except.ok (g, h, restA) =>
                let (selfc2, restB) := xc restA
                let restC := if selfc2 then restB else xskipElem restB "ACESParams"
                kids (fuel - 1) restC g h
            else kids (fuel - 1) (xskipElem rest tag) gammaOpt hasGamma
        match kids (rest2.length + 1) rest2 none false with
        | Except.error e => Except.error e
        | Except.ok (gammaOpt2, hasGamma2, rest3) =>
          let vals := if hasGamma2 then [gammaOpt2.getD 0.0] else []
          match pushFixedFunc id vals with
          | Except.error e => Except.error e
          | Except.ok ops => Except.ok (ops, rest3)
/-- `clf_attr_num`: `toc_scan_float` over the whole trimmed attribute. -/
def clfAttrNum (s : String) : Option Float32 :=
  match readF32 s.toList with
  | some (v, rest) => if rest.all (fun c => c.val ≤ 32) then some v else none
  | none => none

/-- Split an attribute into whitespace-separated words. -/
def clfWsWords (cs0 : List Char) : List String :=
  let rec go (fuel : Nat) (cs : List Char) : List String :=
    match fuel with
    | 0 => []
    | fuel + 1 =>
      let cs := cs.dropWhile (fun c => c.val ≤ 32)
      match cs with
      | [] => []
      | c :: rest =>
        let w := c :: rest.takeWhile (fun c => c.val > 32)
        String.ofList w :: go fuel (rest.dropWhile (fun c => c.val > 32))
  go (cs0.length + 1) cs0

/-- `clf_gp_rgbm`: requires `rgb` (3 numbers) and `master` (1 number). -/
def clfGpRgbm (cs0 : List Char) : Except ClfError (List Float32 × List Char) :=
  let rec attrs (fuel : Nat) (cs : List Char) (rgb : Option (List Float32))
      (master : Option Float32) :
      Except ClfError (Option (List Float32) × Option Float32 × List Char) :=
    match fuel with
    | 0 => Except.error .parse
    | fuel + 1 =>
      let (found, key, val, rest) := xaCapped 256 cs
      if !found then
        if rgb.isSome && master.isSome then Except.ok (rgb, master, rest)
        else Except.error .parse
      else if key == "rgb" then
        match (clfWsWords val.toList).mapM clfAttrNum with
        | some [a, b, c] => attrs fuel rest (some [a, b, c]) master
        | _ => Except.error .parse
      else if key == "master" then
        match clfAttrNum val with
        | some m => attrs fuel rest rgb (some m)
        | none => Except.error .parse
      else attrs fuel rest rgb master
  match attrs (cs0.length + 1) cs0 none none with
  | Except.error e => Except.error e
  | Except.ok (rgb, master, rest) =>
    let (_, rest) := xc rest
    Except.ok ((rgb.getD []).take 3 ++ [master.getD 0], rest)

/-- State accumulated while reading a CLF `GradingPrimary` node. -/
structure GpState where
  bright : List Float32
  contrast : List Float32
  gamma : List Float32
  offset : List Float32
  expo : List Float32
  lift : List Float32
  gain : List Float32
  sat : Float32
  pivot : Option Float32
  black : Option Float32
  white : Option Float32
  lo : Option Float32
  hi : Option Float32

def gpIdentity : GpState :=
  { bright := [0, 0, 0, 0], contrast := [1, 1, 1, 1], gamma := [1, 1, 1, 1],
    offset := [0, 0, 0, 0], expo := [0, 0, 0, 0], lift := [0, 0, 0, 0],
    gain := [1, 1, 1, 1], sat := 1, pivot := none, black := none,
    white := none, lo := none, hi := none }

/-- `clf_grading_primary`: the CLF `GradingPrimary` node. -/
def clfGradingPrimary (cs0 : List Char) :
    Except ClfError (ClfOp × List Char) :=
  let rec styleAttrs (fuel : Nat) (cs : List Char) (style : String) :
      String × List Char :=
    match fuel with
    | 0 => (style, cs)
    | fuel + 1 =>
      let (found, key, val, rest) := xa cs
      if !found then (style, rest)
      else styleAttrs fuel rest (if key == "style" then val else style)
  let (style, rest0) := styleAttrs (cs0.length + 1) cs0 ""
  if style.isEmpty then Except.error .parse else
  let chars := style.toLower.toList
  let (invert, low3) :=
    if chars.length ≥ 3 && (chars.drop (chars.length - 3) == "rev".toList) then
      (true, String.ofList (chars.take (chars.length - 3)))
    else (false, style.toLower)
  let kind : Option (Bool × Bool) :=
    if low3 == "linear" then some (true, false)
    else if low3 == "video" then some (false, true)
    else if low3 == "log" then some (false, false)
    else none
  match kind with
  | none => Except.error .unsupported
  | some (lin, video) =>
    let (selfc, rest1) := xc rest0
    let rec attributes (fuel : Nat) (cs : List Char)
        (pv bk wh : Option Float32) : Option Float32 × Option Float32 × Option Float32 × List Char :=
      match fuel with
      | 0 => (pv, bk, wh, cs)
      | fuel + 1 =>
        let (found, key, val, rest) := xa cs
        if !found then (pv, bk, wh, rest)
        else
          let num := clfAttrNum val
          attributes fuel rest
            (if key == "contrast" then num else pv)
            (if key == "black" then num else bk)
            (if key == "white" then num else wh)
    let rec children (fuel : Nat) (cs : List Char) (st : GpState) :
        Except ClfError (GpState × List Char) :=
      match fuel with
      | 0 => Except.error .parse
      | fuel + 1 =>
        match xtag cs with
        | (false, _, _) =>
          match xskipClose cs with
          | (true, rest) => Except.ok (st, rest)
          | (false, _) => Except.error .parse
        | (true, tag, rest) =>
          if tag == "Brightness" || tag == "Contrast" || tag == "Gamma" ||
             tag == "Offset" || tag == "Exposure" || tag == "Lift" || tag == "Gain" then
            match clfGpRgbm rest with
            | Except.error e => Except.error e
            | Except.ok (v, rest2) =>
              let st' := if tag == "Brightness" then { st with bright := v }
                else if tag == "Contrast" then { st with contrast := v }
                else if tag == "Gamma" then { st with gamma := v }
                else if tag == "Offset" then { st with offset := v }
                else if tag == "Exposure" then { st with expo := v }
                else if tag == "Lift" then { st with lift := v }
                else { st with gain := v }
              children fuel rest2 st'
          else if tag == "Saturation" then
            let rec satAttrs (f2 : Nat) (cs2 : List Char) (sv : Option Float32) :
                Option Float32 × List Char :=
              match f2 with
              | 0 => (sv, cs2)
              | f2 + 1 =>
                let (found, key, val, r2) := xa cs2
                if !found then (sv, r2)
                else satAttrs f2 r2 (if key == "master" then clfAttrNum val else sv)
            match satAttrs (rest.length + 1) rest none with
            | (some sv, r2) =>
              let (_, r3) := xc r2
              children fuel r3 { st with sat := sv }
            | (none, _) => Except.error .parse
          else if tag == "Pivot" || tag == "Clamp" then
            match attributes (rest.length + 1) rest none none none with
            | (pv, bk, wh, r2) =>
              let (_, r3) := xc r2
              let st' := if tag == "Pivot" then
                  { st with pivot := pv.or st.pivot, black := bk.or st.black,
                            white := wh.or st.white }
                else { st with lo := bk.or st.lo, hi := wh.or st.hi }
              children fuel r3 st'
          else
            children fuel (xskipElem rest tag) st
    if selfc then
      Except.ok (.gradingPrimary lin video invert gpIdentity.bright gpIdentity.contrast
        gpIdentity.gamma gpIdentity.offset gpIdentity.expo gpIdentity.lift
        gpIdentity.gain gpIdentity.sat none none none none none, rest1)
    else
      match children (rest1.length + 1) rest1 gpIdentity with
      | Except.error e => Except.error e
      | Except.ok (st, rest2) =>
        Except.ok (.gradingPrimary lin video invert st.bright st.contrast st.gamma
          st.offset st.expo st.lift st.gain st.sat
          (st.pivot.or (some (if lin then (0.18 : Float32) else -0.2)))
          (st.black.or (some 0)) (st.white.or (some 1)) st.lo st.hi, rest2)

/-- Parse one attribute-based GradingTone control element. -/
def clfToneCtlAttrs (cs0 : List Char) (which : Nat) :
    Except ClfError (List Float32 × List Char) :=
  let rec attrs (fuel : Nat) (cs : List Char)
      (rgb : Option (List Float32)) (master pos width : Option Float32) :
      Option (List Float32) × Option Float32 × Option Float32 × Option Float32 × List Char :=
    match fuel with
    | 0 => (rgb, master, pos, width, cs)
    | fuel + 1 =>
      let (found, key, val, rest) := xa cs
      if !found then (rgb, master, pos, width, rest)
      else if key == "rgb" then
        match (clfWsWords val.toList).mapM clfAttrNum with
        | some [r, g, b] => attrs fuel rest (some [r, g, b]) master pos width
        | _ => (none, none, none, none, rest)
      else if key == "master" then
        attrs fuel rest rgb (clfAttrNum val) pos width
      else if key == "start" || key == "center" then
        attrs fuel rest rgb master (clfAttrNum val) width
      else if key == "width" || key == "pivot" then
        attrs fuel rest rgb master pos (clfAttrNum val)
      else attrs fuel rest rgb master pos width
  match attrs (cs0.length + 1) cs0 none none none none with
  | (some rgb, some master, some pos, some width, rest) =>
    let (_, rest) := xc rest
    let v := rgb ++ [master, pos, width]
    if Cv.toneCtlValid which v.toArray then Except.ok (v, rest)
    else Except.error .parse
  | _ => Except.error .parse

/-- Parse the CLF `<GradingTone>` node, sharing `Cv.lowerToneValues`. -/
def clfGradingTone (cs0 : List Char) : Except ClfError (ClfOp × List Char) :=
  let rgbNames : List String := ["Blacks", "Shadows", "Midtones", "Highlights", "Whites"]
  let rec styleAttrs (fuel : Nat) (cs : List Char) (style : String) : String × List Char :=
    match fuel with
    | 0 => (style, cs)
    | fuel + 1 =>
      let (found, key, val, rest) := xa cs
      if !found then (style, rest)
      else styleAttrs fuel rest (if key == "style" then val else style)
  let (style0, rest0) := styleAttrs (cs0.length + 1) cs0 ""
  if style0.isEmpty then Except.error .parse else
  let chars := style0.toLower.toList
  let (invert, low3) :=
    if chars.length ≥ 3 && chars.drop (chars.length - 3) == "rev".toList then
      (true, String.ofList (chars.take (chars.length - 3)))
    else (false, style0.toLower)
  let sid : Option Nat :=
    if low3 == "log" then some 0
    else if low3 == "linear" then some 1
    else if low3 == "video" then some 2
    else none
  match sid with
  | none => Except.error .unsupported
  | some st =>
    let dflt := (Cv.toneDefaults st).map (·.toList)
    let (selfc, rest1) := xc rest0
    let rec children (fuel : Nat) (cs : List Char)
        (ctls : List (List Float32)) (seen : List Bool) (con : Float32) :
        Except ClfError (List (List Float32) × Float32 × List Char) :=
      match fuel with
      | 0 => Except.error .parse
      | fuel + 1 =>
        match xtag cs with
        | (false, _, _) =>
          match xskipClose cs with
          | (true, rest) => Except.ok (ctls, con, rest)
          | (false, _) => Except.error .parse
        | (true, tag, rest) =>
          match rgbNames.findIdx? (fun n => n == tag) with
          | some idx =>
            if seen.getD idx false then Except.error .parse else
            match clfToneCtlAttrs rest idx with
            | Except.error e => Except.error e
            | Except.ok (v, rest2) =>
              let ctls' := ctls.take idx ++ [v] ++ ctls.drop (idx + 1)
              let seen' := seen.take idx ++ [true] ++ seen.drop (idx + 1)
              children fuel rest2 ctls' seen' con
          | none =>
            if tag == "SContrast" then
              let rec sattrs (f2 : Nat) (cs2 : List Char) (cv : Option Float32) :
                  Option Float32 × List Char :=
                match f2 with
                | 0 => (cv, cs2)
                | f2 + 1 =>
                  let (found, key, val, r2) := xa cs2
                  if !found then (cv, r2)
                  else sattrs f2 r2 (if key == "master" then clfAttrNum val else cv)
              match sattrs (rest.length + 1) rest none with
              | (some cv, r2) =>
                let (_, r3) := xc r2
                children fuel r3 ctls seen cv
              | (none, _) => Except.error .parse
            else children fuel (xskipElem rest tag) ctls seen con
    if selfc then Except.ok (.gradingTone st invert dflt 1.0, rest1)
    else
      match children (rest1.length + 1) rest1 dflt (List.replicate 5 false) 1.0 with
      | Except.error e => Except.error e
      | Except.ok (ctls, con, rest2) => Except.ok (.gradingTone st invert ctls con, rest2)

/-- Read the `<ControlPoints>` / `<Slopes>` plain-text children of one CLF
 * grading curve. -/
def clfCurveParams (cs0 : List Char) :
    List Float32 × List Float32 × List Char :=
  let rec go (fuel : Nat) (cs : List Char) (pts sl : List Float32) :
      List Float32 × List Float32 × List Char :=
    match fuel with
    | 0 => (pts, sl, cs)
    | fuel + 1 =>
      match xtag cs with
      | (false, _, _) =>
        let (_, rest) := xskipClose cs
        (pts, sl, rest)
      | (true, tag, rest) =>
        let (_, r1) := xc rest
        let (txt, r2) := xt r1
        let vals := (clfWsWords txt.toList).filterMap clfAttrNum
        let (_, r3) := xskipClose r2
        if tag == "ControlPoints" then go fuel r3 vals sl
        else if tag == "Slopes" then go fuel r3 pts vals
        else go fuel (xskipElem rest tag) pts sl
  let (pts, sl, rest) := go (cs0.length + 1) cs0 [] []
  (pts.take 241, sl.take 121, rest)

/-- Parse `<GradingRGBCurve>` (hue = false) or `<GradingHueCurve>` (hue = true). -/
def clfGradingCurve (cs0 : List Char) (hue : Bool) :
    Except ClfError (ClfOp × List Char) :=
  let rgbNames : List String := ["Red", "Green", "Blue", "Master"]
  let hueNames : List String :=
    ["HueHue", "HueSat", "HueLum", "LumSat", "SatSat", "LumLum", "SatLum", "HueFx"]
  let names := if hue then hueNames else rgbNames
  let rec attrs (fuel : Nat) (cs : List Char) (style : String)
      (bypass noHsy : Bool) : String × Bool × Bool × List Char :=
    match fuel with
    | 0 => (style, bypass, noHsy, cs)
    | fuel + 1 =>
      let (found, key, val, rest) := xa cs
      if !found then (style, bypass, noHsy, rest)
      else attrs fuel rest
        (if key == "style" then val else style)
        (bypass || (!hue && key == "bypassLinToLog" && val == "true"))
        (noHsy || (hue && key == "hsy_transform" && val == "none"))
  let (style0, bypass, noHsy, rest0) := attrs (cs0.length + 1) cs0 "" false false
  if style0.isEmpty then Except.error .parse else
  let chars := style0.toLower.toList
  let (invert, low3) :=
    if chars.length ≥ 3 && chars.drop (chars.length - 3) == "rev".toList then
      (true, String.ofList (chars.take (chars.length - 3)))
    else (false, style0.toLower)
  let sid : Option Nat :=
    if low3 == "log" then some 0
    else if low3 == "linear" then some 1
    else if low3 == "video" then some 2
    else none
  match sid with
  | none => Except.error .unsupported
  | some st =>
    let (selfc, rest1) := xc rest0
    let rec children (fuel : Nat) (cs : List Char)
        (curves : List (List Float32 × List Float32)) :
        Except ClfError (List (List Float32 × List Float32) × List Char) :=
      match fuel with
      | 0 => Except.error .parse
      | fuel + 1 =>
        match xtag cs with
        | (false, _, _) =>
          match xskipClose cs with
          | (true, rest) => Except.ok (curves, rest)
          | (false, _) => Except.error .parse
        | (true, tag, rest) =>
          match names.findIdx? (fun n => n.toLower == tag.toLower) with
          | none => children fuel (xskipElem rest tag) curves
          | some idx =>
            let (pts, sl, rest2) := clfCurveParams rest
            let curves' := curves.take idx ++ [(pts, sl)] ++ curves.drop (idx + 1)
            children fuel rest2 curves'
    if selfc then
      Except.ok ((if hue then .gradingHueCurve st noHsy false (List.replicate 8 ([], []))
                  else .gradingRgbCurve st bypass false (List.replicate 4 ([], []))), rest1)
    else
      match children (rest1.length + 1) rest1 (List.replicate names.length ([], [])) with
      | Except.error e => Except.error e
      | Except.ok (curves, rest2) =>
        Except.ok ((if hue then .gradingHueCurve st noHsy invert curves
                    else .gradingRgbCurve st bypass invert curves), rest2)

/-- Parse the 65536-entry `<Array>` of a CLF halfDomain LUT1D. -/
def clfLut1dHalf (cs0 : List Char) (rawhalfs : Bool) (hueAdjust : Bool) :
    Except ClfError (ClfOp × List Char) :=
  let rec attrs (fuel : Nat) (cs : List Char) : String × List Char :=
    match fuel with
    | 0 => ("", cs)
    | fuel + 1 =>
      let (found, key, val, rest) := xa cs
      if !found then ("", rest)
      else let (d, r) := attrs fuel rest
        (if key == "dim" then val else d, r)
  match xtag cs0 with
  | (false, _, _) => Except.error .parse
  | (true, tag, rest) =>
    if tag != "Array" then Except.error .parse else
    let (dim, r1) := attrs (rest.length + 1) rest
    if dim != "65536 1" then Except.error .unsupported else
    let (_, r2) := xc r1
    let (vals, r3) := if rawhalfs then xbits r2 65536 else xfloats r2 65536
    let (_, r4) := xskipClose r3
    if vals.length != 65536 then Except.error .parse
    else Except.ok (.lut1dHalf vals hueAdjust, r4)

/-- `loadClf`: find `ProcessList`, read its attributes, iterate
  process nodes. -/
def loadClf (src : String) : Except ClfError (List ClfOp) :=
  let cs := src.toList
  let rec find (fuel : Nat) (cs : List Char) : Except ClfError (List Char) :=
    match fuel with
    | 0 => Except.error .parse
    | fuel + 1 =>
      let (isOpen, tag, rest) := xtag cs
      if !isOpen then Except.error .parse
      else if tag == "ProcessList" then Except.ok rest
      else find (fuel - 1) (xc rest).2
  match find (cs.length + 1) cs with
  | Except.error e => Except.error e
  | Except.ok cs1 =>
    let rec drainAttrs (fuel : Nat) (cs : List Char) : List Char :=
      match fuel with
      | 0 => cs
      | fuel + 1 =>
        let (found, _, _, rest) := xa cs
        if !found then rest
        else drainAttrs fuel rest
    let (_, cs2) := xc (drainAttrs (cs1.length + 1) cs1)
    let rec nodes (fuel : Nat) (cs : List Char) (acc : List ClfOp) :
        Except ClfError (List ClfOp) :=
      match fuel with
      | 0 => Except.ok acc
      | fuel + 1 =>
        match xtag cs with
        | (false, _, _) => Except.ok acc
        | (true, tag, rest) =>
          if tag == "InputDescriptor" || tag == "OutputDescriptor" || tag == "Description" then
            nodes (fuel - 1) (xskipElem rest tag) acc
          else if tag == "ExposureContrast" then
            match clfExposureContrast rest with
            | Except.error e => Except.error e
            | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
          else if tag == "FixedFunction" then
            match clfFixedFunction rest with
            | Except.error e => Except.error e
            | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
          else if tag == "Function" then
            match clfFixedFunction rest with
            | Except.error e => Except.error e
            | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
          else if tag == "ACES" then
            match clfAces rest with
            | Except.error e => Except.error e
            | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
          else if tag == "GradingPrimary" then
            match clfGradingPrimary rest with
            | Except.error e => Except.error e
            | Except.ok (op, rest4) => nodes (fuel - 1) rest4 (acc ++ [op])
          else if tag == "GradingTone" then
            match clfGradingTone rest with
            | Except.error e => Except.error e
            | Except.ok (op, rest4) => nodes (fuel - 1) rest4 (acc ++ [op])
          else if tag == "GradingRGBCurve" then
            match clfGradingCurve rest false with
            | Except.error e => Except.error e
            | Except.ok (op, rest4) => nodes (fuel - 1) rest4 (acc ++ [op])
          else if tag == "GradingHueCurve" then
            match clfGradingCurve rest true with
            | Except.error e => Except.error e
            | Except.ok (op, rest4) => nodes (fuel - 1) rest4 (acc ++ [op])
          else if (clfPrefix tag "Grading" || tag == "Reference") then
            Except.error .unsupported
          else if (tag == "Matrix" || tag == "Range" || tag == "Exponent" ||
                   tag == "Gamma" || tag == "Log" || tag == "LUT1D" || tag == "InverseLUT1D" ||
                   tag == "LUT3D" || tag == "InverseLUT3D" || tag == "ASC_CDL") then
            let rec attrs (fuel : Nat) (cs : List Char)
                (st : String × Bool × Bool × Bool × Bool × Float32 × Float32 × Bool) :
                String × Bool × Bool × Bool × Bool × Float32 × Float32 × Bool × List Char :=
              match fuel with
              | 0 =>
                (st.1, st.2.1, st.2.2.1, st.2.2.2.1, st.2.2.2.2.1,
                 st.2.2.2.2.2.1, st.2.2.2.2.2.2.1, st.2.2.2.2.2.2.2, cs)
              | fuel + 1 =>
                let (found, key, val, rest) := xa cs
                let done :=
                  (st.1, st.2.1, st.2.2.1, st.2.2.2.1, st.2.2.2.2.1,
                   st.2.2.2.2.2.1, st.2.2.2.2.2.2.1, st.2.2.2.2.2.2.2, rest)
                if !found then done
                else if key == "style" then
                  attrs fuel rest (val, st.2.1 || val == "noClamp", st.2.2.1,
                    st.2.2.2.1, st.2.2.2.2.1, st.2.2.2.2.2.1,
                    st.2.2.2.2.2.2.1, st.2.2.2.2.2.2.2)
                else if key == "hueAdjust" && val == "dw3" then
                  attrs fuel rest (st.1, st.2.1, st.2.2.1, true, st.2.2.2.2.1,
                    st.2.2.2.2.2.1, st.2.2.2.2.2.2.1, st.2.2.2.2.2.2.2)
                else if key == "rawHalfs" && val == "true" then
                  attrs fuel rest (st.1, st.2.1, st.2.2.1, st.2.2.2.1, true,
                    st.2.2.2.2.2.1, st.2.2.2.2.2.2.1, st.2.2.2.2.2.2.2)
                else if key == "halfDomain" && val == "true" then
                  attrs fuel rest (st.1, st.2.1, true, st.2.2.2.1, st.2.2.2.2.1,
                    st.2.2.2.2.2.1, st.2.2.2.2.2.2.1, st.2.2.2.2.2.2.2)
                else if key == "inBitDepth" then
                  attrs fuel rest (st.1, st.2.1, st.2.2.1, st.2.2.2.1,
                    st.2.2.2.2.1, depthScale val, st.2.2.2.2.2.2.1,
                    st.2.2.2.2.2.2.2)
                else if key == "outBitDepth" then
                  attrs fuel rest (st.1, st.2.1, st.2.2.1, st.2.2.2.1,
                    st.2.2.2.2.1, st.2.2.2.2.2.1, depthScale val,
                    st.2.2.2.2.2.2.2)
                else if key == "interpolation" && val == "tetrahedral" then
                  attrs fuel rest (st.1, st.2.1, st.2.2.1, st.2.2.2.1,
                    st.2.2.2.2.1, st.2.2.2.2.2.1, st.2.2.2.2.2.2.1, true)
                else attrs fuel rest st
            let (style, noclamp, halfdom, hueadj, rawhalfs, inS, outS, tetra, rest2) :=
              attrs (rest.length + 1) rest ("", false, false, false, false, 1.0, 1.0, false)
            let badHue :=
              let rec scan (fuel : Nat) (cs : List Char) : Bool :=
                if fuel = 0 then false
                else
                  let (found, key, val, rest) := xa cs
                  if !found then false
                  else if key == "hueAdjust" && val != "dw3" then true
                  else scan (fuel - 1) rest
              scan (rest.length + 1) rest
            let (empty, rest3) := xc rest2
            if badHue then Except.error .unsupported
            else if halfdom && (tag == "InverseLUT1D") && empty then
              Except.error .parse
            else if empty && tag.toList.getD 1 ' ' == 'o' then
              match clfLog rest3 style true with
              | Except.error e => Except.error e
              | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
            else if empty && (tag.toList.getD 0 ' ' == 'G' || tag.toList.getD 0 ' ' == 'E') then
              -- a self-closing Gamma/Exponent: the identity form of the style
              match clfGammaLike rest3 style
                  (if tag.toList.getD 0 ' ' == 'G' then "GammaParams" else "ExponentParams")
                  true with
              | Except.error e => Except.error e
              | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
            else if empty then Except.error .parse
            else if tag.toList.getD 0 ' ' == 'M' then
              match clfMatrix rest3 inS outS with
              | Except.error e => Except.error e
              | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
            else if tag.toList.getD 0 ' ' == 'R' then
              match clfRange rest3 inS outS noclamp with
              | Except.error e => Except.error e
              | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
            else if tag.toList.getD 0 ' ' == 'G' then
              match clfGamma rest3 style with
              | Except.error e => Except.error e
              | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
            else if tag.toList.getD 0 ' ' == 'E' then
              match clfExponent rest3 style with
              | Except.error e => Except.error e
              | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
            else if tag.toList.getD 1 ' ' == 'o' then
              match clfLog rest3 style false with
              | Except.error e => Except.error e
              | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
            else if tag.toList.getD 0 ' ' == 'A' then
              match clfCdl rest3 style with
              | Except.error e => Except.error e
              | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
            else if tag == "LUT1D" || tag == "InverseLUT1D" then
              let inv := tag == "InverseLUT1D"
              let sc := if inv then inS else outS
              if rawhalfs && sc != 1.0 then Except.error .unsupported
              else if halfdom && inv then
                if empty then Except.error .parse else Except.error .unsupported
              else if halfdom then
                match clfLut1dHalf rest3 rawhalfs hueadj with
                | Except.error e => Except.error e
                | Except.ok (op, rest4) => nodes (fuel - 1) rest4 (acc ++ [op])
              else
              match clfLut1d rest3 sc inv rawhalfs hueadj with
              | Except.error e => Except.error e
              | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
            else
              let inv := tag == "InverseLUT3D"
              match clfLut3d rest3 tetra (if inv then inS else outS) inv with
              | Except.error e => Except.error e
              | Except.ok (ops, rest4) => nodes (fuel - 1) rest4 (acc ++ ops)
          else
            let (_, rest2) := xc rest
            match unknownSkipLoop (rest2.length + 1) rest2 tag with
            | Except.error e => Except.error e
            | Except.ok rest3 => nodes (fuel - 1) rest3 acc
    nodes (cs2.length + 1) cs2 []



/-- Resolve `<Reference path="..."/>` elements in CLF text using a file map
 * (name → full CLF text), with a recursion cap to stop cycles. The referenced
 * file's `<ProcessList>` body is spliced in place of the reference element. -/
def resolveClfRefs (files : List (String × String)) (fuel : Nat) (src : String) :
    Except ClfError String :=
  let rec body (cs : List Char) : List Char :=
    match cs with
    | [] => []
    | '<' :: 'P' :: 'r' :: 'o' :: 'c' :: 'e' :: 's' :: 's' :: 'L' :: 'i' :: 's' :: 't' :: rest =>
      let (_, r1) := xc rest
      let rec collect (cs2 : List Char) (acc : List Char) : List Char :=
        match cs2 with
        | '<' :: '/' :: 'P' :: 'r' :: 'o' :: 'c' :: 'e' :: 's' :: 's' :: 'L' :: 'i' :: 's' :: 't' :: _ =>
          acc.reverse
        | c :: rest2 => collect rest2 (c :: acc)
        | [] => acc.reverse
      collect r1 []
    | _ :: rest => body rest
  let rec go (fuel : Nat) (cs : List Char) (acc : List Char) :
      Except ClfError (List Char) :=
    match fuel, cs with
    | 0, _ => Except.ok acc.reverse
    | _, [] => Except.ok acc.reverse
    | fuel + 1, '<' :: 'R' :: 'e' :: 'f' :: 'e' :: 'r' :: 'e' :: 'n' :: 'c' :: 'e' :: rest =>
      let rec attrs (f : Nat) (cs2 : List Char) (path : String) :
          String × List Char :=
        match f with
        | 0 => (path, cs2)
        | f + 1 =>
          let (found, key, val, r2) := xaCapped 64 cs2
          if !found then (path, r2)
          else attrs f r2 (if key == "path" || key == "src" then val else path)
      let (path, r1) := attrs (rest.length + 1) rest ""
      let (selfc, r2) := xc r1
      if !selfc || path.isEmpty then Except.error .parse else
      match files.find? (fun p => p.1 == path) with
      | none => Except.error .parse
      | some (_, data) =>
        match resolveClfRefs files fuel data with
        | Except.error e => Except.error e
        | Except.ok expanded =>
          go fuel r2 ((body expanded.toList).reverse ++ acc)
    | fuel, c :: rest => go fuel rest (c :: acc)
  do
    let out ← go fuel src.toList []
    return String.ofList out

/-- Load CLF text with `<Reference>` resolution against `files`. -/
def loadClfFiles (files : List (String × String)) (src : String) :
    Except ClfError (List ClfOp) := do
  let expanded ← resolveClfRefs files 8 src
  loadClf expanded

/-- Binary16 truncation toward zero of |x| (magnitude floor), overflow clamped
 * to the largest finite half (0x7bff); mirrors C `half_magnitude_floor`. -/
def halfMagnitudeFloor (x : Float32) : Nat :=
  let u := (Float32.toBits x).toNat % 0x80000000
  let ef := u / 0x800000 % 256
  let e : Int := (ef : Int) - 127
  let mant := u % 0x800000
  if ef == 255 || e > 15 then 0x7bff
  else if e >= -14 then ((e + 15).toNat * 1024) + mant / 0x2000
  else if e < -25 then 0
  else
    let sh := (-e - 1).toNat
    if sh > 23 then 0 else (mant + 0x800000) / 2^sh

/-- CLF halfDomain LUT1D kernel: linear interpolation between the half-value
 * brackets of `x` over a 65536-entry single-channel table. -/
def applyLut1dHalfPixel (data : List Float32) (x : Float32) : Float32 :=
  let u := (Float32.toBits x).toNat
  let neg := u >= 0x80000000
  let mag := if neg then -x else x
  let h0 := halfMagnitudeFloor mag
  let h1 := if h0 < 0x7bff then h0 + 1 else h0
  let b0 := if neg then 0x8000 + h0 else h0
  let b1 := if neg then 0x8000 + h1 else h1
  let v0 := halfBitsToF32 b0
  let v1 := halfBitsToF32 b1
  let t := if v1 != v0 then (x - v0) / (v1 - v0) else 0.0
  let t := if !(t > 0.0) then 0.0 else if t > 1.0 then 1.0 else t
  (data.getD b0 0.0) + t * ((data.getD b1 0.0) - (data.getD b0 0.0))


/-- CLF `hueAdjust="dw3"`: preserve the input hue (the middle channel's
 * fraction of input chroma) in the LUT1D output, mirroring OpenColorIO's
 * `GamutMapUtils::Order3` + `hue_factor` / `new_chroma` rule. -/
def hueDw3Apply (inR inG inB outR outG outB : Float32) :
    Float32 × Float32 × Float32 :=
  let (mx, md, mn) : Nat × Nat × Nat :=
    if inR > inG then
      if inG > inB then (0, 1, 2)
      else if inR > inB then (0, 2, 1)
      else (2, 0, 1)
    else
      if inG > inB then
        if inR > inB then (1, 0, 2)
        else (1, 2, 0)
      else (2, 1, 0)
  let inp (k : Nat) : Float32 := match k with | 0 => inR | 1 => inG | _ => inB
  let out (k : Nat) : Float32 := match k with | 0 => outR | 1 => outG | _ => outB
  let orig : Float32 := inp mx - inp mn
  let hf : Float32 := if orig == 0.0 then 0.0 else (inp md - inp mn) / orig
  let nc : Float32 := out mx - out mn
  let mid : Float32 := hf * nc + out mn
  match md with
  | 0 => (mid, outG, outB)
  | 1 => (outR, mid, outB)
  | _ => (outR, outG, mid)

end Tocio
