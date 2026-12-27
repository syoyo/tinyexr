/-
  TinyEXR - CLF differential checker (C vs Lean).
  Reads vectors from `test/v3/clf_vectors.c` (C `toc_load_clf` results
  plus applied pixels and the hex-encoded source), re-parses with Lean
  `loadClf`, compares op contents bit-for-bit and applies the ops
  through the Lean kernels.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.Clf
import Tocio.ProcessorModel
import Tocio.Aces2Tone
import Tocio.Aces2Gamut
import Tocio.FixedFunc
import Tocio.Ops

open Tocio

def hexVal (c : Char) : Nat :=
  if c >= '0' && c <= '9' then c.toNat - '0'.toNat
  else if c >= 'a' && c <= 'f' then c.toNat - 'a'.toNat + 10
  else if c >= 'A' && c <= 'F' then c.toNat - 'A'.toNat + 10
  else 0

def parseBits (s : String) : UInt32 :=
  UInt32.ofNat (s.foldl (fun acc c => acc * 16 + hexVal c) 0)

def f32 (s : String) : Float32 := Float32.ofBits (parseBits s)

def bitsNat (x : Float32) : Nat := (Float32.toBits x).toNat

def decNum (s : String) : Nat :=
  s.foldl (fun acc c => acc * 10 + (c.toNat - '0'.toNat)) 0

def fields (s : String) : List String :=
  (s.splitOn " ").filter (fun f => f != "")

def fromHex (s : String) : String :=
  let cs := (s.toList).filter (fun c => c != ' ' && c != '\n')
  let rec go (cs : List Char) (acc : List Char) : List Char :=
    match cs with
    | a :: b :: rest => go rest (Char.ofNat (hexVal a * 16 + hexVal b) :: acc)
    | _ => acc
  String.ofList (go cs []).reverse

/-- Read the next n hex floats from the token list at position i. -/
def readF32s (toks : Array String) (i n : Nat) : List Float32 × Nat :=
  let vals := (List.range n).map (fun k => f32 (toks.getD (i + k) ""))
  (vals, i + n)

/-- Convert a lowered COp into its equivalent ClfOp (used when a CLF node,
 * such as `GradingPrimary`, expands into several processor ops). -/
def copToClfOp : COp → ClfOp
  | .matrix m off => .matrix (m.map f32of) (off.map f32of)
  | .range sc off lo hi clLo clHi =>
    .range (sc.map f32of) (off.map f32of) (lo.map f32of) (hi.map f32of) clLo clHi
  | .exponent e neg => .exponent (e.map f32of) neg
  | .cdl sl of pw sat _ cl _ => .cdl (sl.map f32of) (of.map f32of) (pw.map f32of)
      (f32of sat) cl
  | .curve c => .curveOp c
  | .lut1dHalf d => .lut1dHalf (d.map f32of) false
  | .logCamera ls lo ns no br lslope loff base inv =>
    .logCam (f32of base) inv (ls.map f32of) (lo.map f32of) (ns.map f32of)
      (no.map f32of) (br.map f32of) (lslope.map f32of) (loff.map f32of)
  | .log ls lo ns no base inv =>
    .log (f32of base) inv (ls.map f32of) (lo.map f32of) (ns.map f32of) (no.map f32of)
  | .fixed style np params => .fixedfunc style ((params.take np).map f32of)
  | _ => .matrix [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1] [0,0,0,0]

/-- Apply one parsed op (Lean content) to a pixel, for output parity. -/
def applyOp (op : ClfOp) (tone : Option Aces2Tone.State) (gamut : Option Aces2Gamut.GamutState) (px : Pixel) : Option Pixel := do
  match op with
  | .gradingPrimary .. | .gradingRgbCurve .. | .gradingHueCurve .. | .gradingTone .. => return px
  | .curveOp c =>
    let (r, g, b) := applyCurve c px.1 px.2.1 px.2.2.1
    return (r, g, b, px.2.2.2)
  | .lut1dHalf d hue =>
    let (o0, o1, o2) := (applyLut1dHalfPixel d px.1, applyLut1dHalfPixel d px.2.1,
            applyLut1dHalfPixel d px.2.2.1)
    let (r, g, b) := if hue then hueDw3Apply px.1 px.2.1 px.2.2.1 o0 o1 o2 else (o0, o1, o2)
    return (r, g, b, px.2.2.2)
  | .matrix m off => return applyMatrix m off px
  | .range scale off mn mx clLo clHi => return applyRange scale off mn mx clLo clHi px
  | .exponent e mirror => return applyExponent e mirror 4 px
  | .expLinear sc off g br sl inv mir => return applyExpLinear sc off g br sl inv mir 4 px
  | .log base inv ls lo ns no => return applyLog base ls lo ns no inv 4 px
  | .logCam base inv ls lo ns no br ls2 lo2 =>
    return applyLogCam base ls lo ns no br ls2 lo2 inv 4 px
  | .cdl sl of pw sat cl => return applyCdl sl of pw sat [0.0, 0.0, 0.0] cl false px
  | .lut1d ln lo hi d hue =>
    let (o0, o1, o2) := applyLut1d ln 3 lo hi LutInterp.linear d (px.1, px.2.1, px.2.2.1)
    let (r, g, b) := if hue then hueDw3Apply px.1 px.2.1 px.2.2.1 o0 o1 o2 else (o0, o1, o2)
    return (r, g, b, px.2.2.2)
  | .lut3d sz lo hi d tetra =>
    let px3 := (px.1, px.2.1, px.2.2.1)
    let (o0, o1, o2) := if tetra then
      applyLut3dTet sz lo hi d px3
    else
      applyLut3dTrilinear sz lo hi d px3
    return (o0, o1, o2, px.2.2.2)
  | .fixedfunc style ps =>
    let (o0, o1, o2) := applyFixedFunc (ffStyleOfNat style) ps (px.1, px.2.1, px.2.2.1)
    return (o0, o1, o2, px.2.2.2)
  | .aces2 p =>
    if p.stage == 0 || p.stage == 3 then
      let st ← gamut
      let (j, m, h) := Aces2Gamut.applyStage st p (px.1,px.2.1,px.2.2.1)
      return (j,m,h,px.2.2.2)
    if p.stage == 2 then
      let st ← tone
      let (j, m, h) := Aces2Tone.apply st p.inverse px.1 px.2.1 px.2.2.1
      return (j, m, h, px.2.2.2)
    let (j, m, h) ← p.rgbToJmh px.1 px.2.1 px.2.2.1
    return (j, m, h, px.2.2.2)

def checkLine (files : List (String × String)) (line : String) (n : Nat) : IO Bool := do
  let sections := line.splitOn "|"
  let head := sections.getD 0 ""
  let outp := sections.getD 1 ""
  let srcs := sections.getD (sections.length - 1) ""
  let hp := (fields head).toArray
  let src := fromHex srcs
  if (hp.getD 1 "") == "fail" then
    let want := hp.getD 2 ""
    match loadClfFiles files src with
    | Except.error .noninvertible => return want == "noninvertible"
    | Except.error .parse =>
      if want == "parse" then return true
      else
        IO.eprintln s!"line {n}: C {want}, Lean parse"
        return false
    | Except.error .unsupported =>
      if want == "unsupported" then return true
      else
        IO.eprintln s!"line {n}: C {want}, Lean unsupported"
        return false
    | Except.ok ops =>
      let lowers := ops.all (fun op =>
        match op with
        | .gradingPrimary .. | .gradingRgbCurve .. | .gradingHueCurve .. | .gradingTone .. =>
          (clfToCOp op).isOk
        | _ => true)
      if !lowers && want == "parse" then return true
      IO.eprintln s!"line {n}: C {want}, Lean ok with {ops.length} ops"
      return false
  let nops := decNum (hp.getD 3 "")
  let mut idx := 4
  let mut ok := true
  let mut wantOps : List (String × List Float32 × List Float32 × List Float32 ×
      List Float32 × List Float32 × List Float32 × List Float32 × List Float32 × Nat × Nat) := []
  for _ in List.range nops do
    let kind := hp.getD idx ""
    idx := idx + 1
    if kind == "matrix" then
      let (m, i1) := readF32s hp idx 16
      let (off, i2) := readF32s hp i1 4
      wantOps := wantOps ++ [("matrix", m, off, [], [], [], [], [], [], 0, 0)]
      idx := i2
    else if kind == "range" then
      let (scale, i1) := readF32s hp idx 4
      let (off, i2) := readF32s hp i1 4
      let (mn, i3) := readF32s hp i2 4
      let (mx, i4) := readF32s hp i3 4
      let cl := decNum (hp.getD i4 "")
      let ch := decNum (hp.getD (i4 + 1) "")
      wantOps := wantOps ++ [("range", scale, off, mn, mx, [], [], [], [], cl, ch)]
      idx := i4 + 2
    else if kind == "exponent" then
      let (e, i1) := readF32s hp idx 4
      let mir := decNum (hp.getD i1 "")
      wantOps := wantOps ++ [("exponent", e, [], [], [], [], [], [], [], mir, 0)]
      idx := i1 + 1
    else if kind == "lut1d" then
      let ln := decNum (hp.getD idx "")
      let hue := decNum (hp.getD (idx + 1) "")
      let (domain, pos) := readF32s hp (idx + 2) 2
      let (data, i1) := readF32s hp pos (ln * 3)
      wantOps := wantOps ++ [("lut1d", data, domain, [], [], [], [], [], [], ln, hue)]
      idx := i1
    else if kind == "lut3d" then
      let sz := decNum (hp.getD idx "")
      let tetra := decNum (hp.getD (idx + 1) "")
      let (domain, pos) := readF32s hp (idx + 2) 6
      let (data, i2) := readF32s hp pos (sz * sz * sz * 3)
      wantOps := wantOps ++ [("lut3d", data, domain, [], [], [], [], [], [], sz, tetra)]
      idx := i2
    else if kind == "explin" then
      let (sc, i1) := readF32s hp idx 4
      let (off, i2) := readF32s hp i1 4
      let (g, i3) := readF32s hp i2 4
      let (br, i4) := readF32s hp i3 4
      let (sl, i5) := readF32s hp i4 4
      let inv := decNum (hp.getD i5 "")
      let mir := decNum (hp.getD (i5 + 1) "")
      wantOps := wantOps ++ [("explin", sc, off, g, br, sl, [], [], [], inv, mir)]
      idx := i5 + 2
    else if kind == "log" then
      let (base, i1) := readF32s hp idx 1
      let inv := decNum (hp.getD i1 "")
      let (ls, i2) := readF32s hp (i1 + 1) 3
      let (lo, i3) := readF32s hp i2 3
      let (ns, i4) := readF32s hp i3 3
      let (no, i5) := readF32s hp i4 3
      wantOps := wantOps ++ [("log", base, ls, lo, ns, no, [], [], [], inv, 0)]
      idx := i5
    else if kind == "logcam" then
      let (base, i1) := readF32s hp idx 1
      let inv := decNum (hp.getD i1 "")
      let (ls, i2) := readF32s hp (i1 + 1) 3
      let (lo, i3) := readF32s hp i2 3
      let (ns, i4) := readF32s hp i3 3
      let (no, i5) := readF32s hp i4 3
      let (br, i6) := readF32s hp i5 3
      let (ls2, i7) := readF32s hp i6 3
      let (lo2, i8) := readF32s hp i7 3
      wantOps := wantOps ++ [("logcam", base, ls, lo, ns, no, br, ls2, lo2, inv, 0)]
      idx := i8
    else if kind == "cdl" then
      let (sl, i1) := readF32s hp idx 3
      let (of, i2) := readF32s hp i1 3
      let (pw, i3) := readF32s hp i2 3
      let (sat, i4) := readF32s hp i3 1
      let cl := decNum (hp.getD i4 "")
      wantOps := wantOps ++ [("cdl", sl, of, pw, sat, [], [], [], [], cl, 0)]
      idx := i4 + 1
    else if kind == "aces2" then
      let (scalars, pos) := readF32s hp idx 38
      let inv := decNum (hp.getD pos "")
      let stage := decNum (hp.getD (pos + 1) "")
      let (reach, next) := readF32s hp (pos + 2) (if stage == 1 then 0 else 363)
      wantOps := wantOps ++ [("aces2", scalars, reach, [], [], [], [], [], [], inv, stage)]
      idx := next
    else if kind == "fixedfunc" then
      let style := decNum (hp.getD idx "")
      let cnt := decNum (hp.getD (idx + 1) "")
      let (ps, i2) := readF32s hp (idx + 2) cnt
      wantOps := wantOps ++ [("fixedfunc", ps, [], [], [], [], [], [], [], style, cnt)]
      idx := i2
    else if kind == "lut1dhalf" then
      let ln := 65536
      let hue := decNum (hp.getD idx "")
      let (data, i2) := readF32s hp (idx + 1) ln
      wantOps := wantOps ++ [("lut1dhalf", data, ([] : List Float32), ([] : List Float32),
        ([] : List Float32), ([] : List Float32), ([] : List Float32),
        ([] : List Float32), ([] : List Float32), (hue : Nat), ln)]
      idx := i2
    else if kind == "curve" then
      let ln := decNum (hp.getD idx "")
      let off : List Float32 :=
        (List.range 8).map (fun k => Float32.ofBits (UInt32.ofNat (decNum (hp.getD (idx + 1 + k) ""))))
      let noff : List Float32 :=
        (List.range 8).map (fun k => Float32.ofBits (UInt32.ofNat (decNum (hp.getD (idx + 9 + k) ""))))
      let rev : List Float32 :=
        (List.range 3).map (fun k => Float32.ofBits (UInt32.ofNat (decNum (hp.getD (idx + 17 + k) ""))))
      let mode := decNum (hp.getD (idx + 20) "")
      let (data, i2) := readF32s hp (idx + 21) ln
      wantOps := wantOps ++ [("curve", data, off, noff, rev, ([] : List Float32),
        ([] : List Float32), ([] : List Float32), ([] : List Float32), mode, ln)]
      idx := i2
    else
      IO.eprintln s!"line {n}: unknown op kind {kind}"
      ok := false
  let paramsOnly := hp.getD 1 "" == "params"
  let outputs := (fields outp).toArray
  let npix := outputs.size / 4
  if outputs.size != npix * 4 || hp.size != idx + npix * 4 ||
      paramsOnly != (npix == 0) then
    IO.eprintln s!"line {n} invalid CLF pixel or parameter count"
    return false
  match loadClfFiles files src with
  | Except.error e =>
    IO.eprintln s!"line {n}: C ok, Lean {e}"
    return false
  | Except.ok rawOps =>
    let ops? : Option (List ClfOp) := rawOps.foldlM (fun acc op =>
      match op with
      | .gradingPrimary .. | .gradingRgbCurve .. | .gradingHueCurve .. | .gradingTone .. =>
        match clfToCOp op with
        | .ok cs => some (acc ++ cs.map copToClfOp)
        | .error _ => none
      | _ => some (acc ++ [op])) ([] : List ClfOp)
    if ops?.isNone then
      IO.eprintln s!"line {n}: C ok, Lean parse (lowering)"
      return false
    let ops := ops?.getD []
    let prepared := ops.map fun op =>
      let tone := match op with
        | .aces2 p => if p.stage == 1 then none else Aces2Tone.init p.peak
        | _ => none
      let gamut := match op with
        | .aces2 p => if p.stage == 0 || p.stage == 3 then Aces2Gamut.makeGamutState p else none
        | _ => none
      (op, tone, gamut)
    let needsGamut := ops.any fun
      | .aces2 p => p.stage == 1 && p.inverse
      | _ => false
    if paramsOnly != needsGamut then
      IO.eprintln s!"line {n} unexpected CLF pixel coverage"
      return false
    if ops.length != nops then
      IO.eprintln s!"line {n}: op count got {ops.length}, want {nops}"
      ok := false
    for (i, w) in List.zip (List.range nops) wantOps do
      let (kind, a, b, c, d, e, f, g, h, fl1, fl2) := w
      match prepared[i]? with
      | none => pure ()
      | some (op, tone, _) =>
        match kind with
        | "matrix" =>
          match op with
          | .matrix m off =>
            for (k, v) in List.zip (List.range 16) a do
              if Float32.toBits (m.getD k 0.0) != Float32.toBits v then
                IO.eprintln s!"line {n} op {i} matrix m[{k}]"
                ok := false
            for (k, v) in List.zip (List.range 4) b do
              if Float32.toBits (off.getD k 0.0) != Float32.toBits v then
                IO.eprintln s!"line {n} op {i} matrix off[{k}]"
                ok := false
          | _ => pure ()
        | "range" =>
          match op with
          | .range scale off mn mx clLo clHi =>
            for (k, v) in List.zip (List.range 4) a do
              if Float32.toBits (scale.getD k 0.0) != Float32.toBits v then
                IO.eprintln s!"line {n} op {i} range scale[{k}]"
                ok := false
            for (k, v) in List.zip (List.range 4) b do
              if Float32.toBits (off.getD k 0.0) != Float32.toBits v then
                IO.eprintln s!"line {n} op {i} range offset[{k}]"
                ok := false
            for (k, v) in List.zip (List.range 4) c do
              if Float32.toBits (mn.getD k 0.0) != Float32.toBits v then
                IO.eprintln s!"line {n} op {i} range min[{k}]"
                ok := false
            for (k, v) in List.zip (List.range 4) d do
              if Float32.toBits (mx.getD k 0.0) != Float32.toBits v then
                IO.eprintln s!"line {n} op {i} range max[{k}]"
                ok := false
            if clLo != (fl1 == 1) || clHi != (fl2 == 1) then
              IO.eprintln s!"line {n} op {i} range clamps"
              ok := false
          | _ => pure ()
        | "exponent" =>
          match op with
          | .exponent en mir =>
            for (k, v) in List.zip (List.range 4) a do
              if Float32.toBits (en.getD k 0.0) != Float32.toBits v then
                IO.eprintln s!"line {n} op {i} exponent e[{k}] got {en.getD k 0.0}, want {v}"
                ok := false
            if mir != fl1 then
              IO.eprintln s!"line {n} op {i} exponent mirror"
              ok := false
          | _ => pure ()
        | "lut1d" =>
          match op with
          | .lut1d ln lo hi d hue =>
            if hue != (fl2 == 1) then
              IO.eprintln s!"line {n} op {i} lut1d hueAdjust"
              ok := false
            if [lo.toBits, hi.toBits] != b.map Float32.toBits then
              IO.eprintln s!"line {n} op {i} lut1d domain mismatch"
              ok := false
            if ln != fl1 || d.length != a.length then
              IO.eprintln s!"line {n} op {i} lut1d length got {ln}, want {fl1}"
              ok := false
            for v in a, actual in d, k in [:a.length] do
              if actual.toBits != v.toBits then
                IO.eprintln s!"line {n} op {i} lut1d data[{k}]"
                ok := false
                break
          | _ =>
            IO.eprintln s!"line {n} op {i} expected LUT1D"
            ok := false
        | "lut3d" =>
          match op with
          | .lut3d sz lo hi d tetra =>
            if (lo ++ hi).map Float32.toBits != b.map Float32.toBits then
              IO.eprintln s!"line {n} op {i} lut3d domain mismatch"
              ok := false
            if sz != fl1 || d.length != a.length || tetra != (fl2 == 2) then
              IO.eprintln s!"line {n} op {i} lut3d shape or interpolation mismatch"
              ok := false
            for v in a, actual in d, k in [:a.length] do
              if actual.toBits != v.toBits then
                IO.eprintln s!"line {n} op {i} lut3d data[{k}] got {actual.toBits}, want {v.toBits}"
                ok := false
                break
          | _ =>
            IO.eprintln s!"line {n} op {i} expected LUT3D"
            ok := false
        | "explin" =>
          match op with
          | .expLinear sc off g br sl inv mir =>
            let groups := [("scale", sc, 4, a), ("offset", off, 4, b), ("gamma", g, 4, c),
              ("breakpoint", br, 4, d), ("slope", sl, 4, e)]
            for (nm, arr, cnt, wv) in groups do
              for (k, v) in List.zip (List.range cnt) wv do
                if Float32.toBits (arr.getD k 0.0) != Float32.toBits v then
                  IO.eprintln s!"line {n} op {i} explin {nm}[{k}] got {arr.getD k 0.0}, want {v}"
                  ok := false
            if inv != (fl1 == 1) || mir != (fl2 == 1) then
              IO.eprintln s!"line {n} op {i} explin flags"
              ok := false
          | _ => pure ()
        | "log" =>
          match op with
          | .log base inv ls lo ns no =>
            if Float32.toBits base != Float32.toBits (a.getD 0 0.0) ||
               inv != (fl1 == 1) then
              IO.eprintln s!"line {n} op {i} log base/flags"
              ok := false
            let groups := [("ls", ls, 3, b), ("lo", lo, 3, c), ("ns", ns, 3, d), ("no", no, 3, e)]
            for (nm, arr, cnt, wv) in groups do
              for (k, v) in List.zip (List.range cnt) wv do
                if Float32.toBits (arr.getD k 0.0) != Float32.toBits v then
                  IO.eprintln s!"line {n} op {i} log {nm}[{k}]"
                  ok := false
          | _ => pure ()
        | "logcam" =>
          match op with
          | .logCam base inv ls lo ns no br ls2 lo2 =>
            if Float32.toBits base != Float32.toBits (a.getD 0 0.0) ||
               inv != (fl1 == 1) then
              IO.eprintln s!"line {n} op {i} logcam base/flags"
              ok := false
            let groups := [("ls", ls, 3, b), ("lo", lo, 3, c), ("ns", ns, 3, d),
              ("no", no, 3, e), ("br", br, 3, f), ("ls2", ls2, 3, g),
              ("lo2", lo2, 3, h)]
            for (nm, arr, cnt, wv) in groups do
              for (k, v) in List.zip (List.range cnt) wv do
                if Float32.toBits (arr.getD k 0.0) != Float32.toBits v then
                  IO.eprintln s!"line {n} op {i} logcam {nm}[{k}] got {arr.getD k 0.0}, want {v}"
                  ok := false
          | _ => pure ()
        | "cdl" =>
          match op with
          | .cdl sl of pw sat cl =>
            let groups := [("slope", sl, 3, a), ("offset", of, 3, b), ("power", pw, 3, c),
              ("saturation", [sat], 1, d)]
            for (nm, arr, cnt, wv) in groups do
              for (k, v) in List.zip (List.range cnt) wv do
                if Float32.toBits (arr.getD k 0.0) != Float32.toBits v then
                  IO.eprintln s!"line {n} op {i} cdl {nm}[{k}]"
                  ok := false
            if cl != (fl1 == 1) then
              IO.eprintln s!"line {n} op {i} cdl clamp"
              ok := false
          | _ => pure ()
        | "aces2" =>
          match op with
          | .aces2 p =>
            let scalars := aces2Scalars p.peak p.primaries
            if p.stage != fl2 || p.inverse.toNat != fl1 || scalars.length != 38 then
              IO.eprintln s!"line {n} op {i} ACES stage, direction or scalar count mismatch"
              ok := false
            if p.stage != 1 then
              let some st := tone
                | IO.eprintln s!"line {n} missing ACES reach table"
                  return false
              for v in b, actual in st.reach.toArray, k in [:363] do
                if actual.toBits != v.toBits then
                  IO.eprintln s!"line {n} op {i} reach[{k}] got {actual}, want {v}"
                  ok := false
                  break
            for v in a, actual in scalars, k in [:38] do
              if actual != v.toBits then
                IO.eprintln s!"line {n} op {i} ACES scalar[{k}] got {actual}, want {v.toBits}"
                ok := false
          | _ =>
            IO.eprintln s!"line {n} op {i} expected ACES_OUTPUT"
            ok := false
        | "fixedfunc" =>
          match op with
          | .fixedfunc style ps =>
            if style != fl1 then
              IO.eprintln s!"line {n} op {i} fixedfunc style got {style}, want {fl1}"
              ok := false
            if ps.length != fl2 then
              IO.eprintln s!"line {n} op {i} fixedfunc count got {ps.length}, want {fl2}"
              ok := false
            for (k, v) in List.zip (List.range a.length) a do
              if Float32.toBits (ps.getD k 0.0) != Float32.toBits v then
                IO.eprintln s!"line {n} op {i} fixedfunc param[{k}] got {ps.getD k 0.0}, want {v}"
                ok := false
          | _ => pure ()
        | "lut1dhalf" =>
          match op with
          | .lut1dHalf d hue =>
            if hue != (fl1 == 1) then
              IO.eprintln s!"line {n} op {i} lut1dhalf hueAdjust"
              ok := false
            if d.length != fl2 || d.map Float32.toBits != a.map Float32.toBits then
              IO.eprintln s!"line {n} op {i} lut1dhalf data mismatch"
              ok := false
          | _ =>
            IO.eprintln s!"line {n} op {i} expected lut1dhalf"
            ok := false
        | "curve" =>
          match op with
          | .curveOp cv =>
            if cv.off != b.map bitsNat then
              IO.eprintln s!"line {n} op {i} curve off mismatch"
              ok := false
            if cv.n != c.map bitsNat then
              IO.eprintln s!"line {n} op {i} curve n mismatch"
              ok := false
            if cv.rev != d.map (fun x => bitsNat x != 0) then
              IO.eprintln s!"line {n} op {i} curve rev mismatch"
              ok := false
            if cv.mode != fl1 || cv.data.length != fl2 then
              IO.eprintln s!"line {n} op {i} curve mode or length mismatch"
              ok := false
            if cv.data != a.map Float32.toBits then
              IO.eprintln s!"line {n} op {i} curve data mismatch"
              ok := false
          | _ =>
            IO.eprintln s!"line {n} op {i} expected curve op"
            ok := false
        | _ => pure ()
    for k in List.range npix do
      let r := f32 (hp.getD (idx + (k * 4 + 0)) "")
      let g := f32 (hp.getD (idx + (k * 4 + 1)) "")
      let b := f32 (hp.getD (idx + (k * 4 + 2)) "")
      let a := f32 (hp.getD (idx + (k * 4 + 3)) "")
      let px0 : Pixel := (r, g, b, a)
      let some out0 := prepared.foldlM (fun p item => applyOp item.1 item.2.1 item.2.2 p) px0
        | IO.eprintln s!"line {n} pixel {k} missing kernel"
          return false
      let (cr, cg, cb, ca) := out0
      let er := f32 (outputs.getD (k * 4 + 0) "")
      let eg := f32 (outputs.getD (k * 4 + 1) "")
      let eb := f32 (outputs.getD (k * 4 + 2) "")
      let ea := f32 (outputs.getD (k * 4 + 3) "")
      if Float32.toBits cr != Float32.toBits er ||
         Float32.toBits cg != Float32.toBits eg ||
         Float32.toBits cb != Float32.toBits eb ||
         Float32.toBits ca != Float32.toBits ea then
        IO.eprintln s!"line {n} pixel {k}: got {cr} {cg} {cb} {ca}, want {er} {eg} {eb} {ea}"
        ok := false
    return ok

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "/tmp/opencode/clf_vectors.txt"
  let file ← IO.FS.Handle.mk path .read
  let mut count := 0
  let mut bad := 0
  let mut paramsOnly := 0
  let mut files : List (String × String) := []
  repeat
    let line ← file.getLine
    if line.isEmpty then break
    if line == "\n" then continue
    if line.startsWith "cfile " then
      let fs := fields line
      if fs.length >= 3 then files := files ++ [(fs.getD 1 "", fromHex (fs.getD 2 ""))]
      continue
    count := count + 1
    if line.startsWith "clf params " then paramsOnly := paramsOnly + 1
    unless ← checkLine files line count do bad := bad + 1
  IO.println s!"{count} lines checked ({paramsOnly} parameter-only), {bad} mismatches"
  if count == 0 || bad != 0 then
    throw (IO.userError "empty or mismatched CLF differential")
