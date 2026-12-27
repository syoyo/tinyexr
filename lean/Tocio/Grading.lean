/-
  TinyEXR - Lean 4 formalization of how tocio lowers OpenColorIO's
  GradingToneTransform, GradingRGBCurveTransform and GradingHueCurveTransform
  (`sandbox/tocio/src/toc_grading.c`) to curve ops.

  Float32 in the order of the C code: `make tocio-proc-diff` compares the op
  parameters bit for bit.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.ProcessorParams
import Tocio.Curve

namespace Tocio
namespace Cv

/-! ## Building an op -/

/-- `cv_op`; the limit `CV_FLOATS` is checked once, in `push`. -/
structure Build where
  d : Tab := #[]
  off : Array Nat := Array.replicate 8 0
  n : Array Nat := Array.replicate 8 0
  rev : Array Bool := Array.replicate 3 false

def maxFloats : Nat := 488

def Build.put (b : Build) (v : Float32) : Build := { b with d := b.d.push v }

/-- `cv_add`. -/
def Build.add (b : Build) (c : Nat) (x qa qb qc : Float32) : Build :=
  { b with
    d := b.d ++ #[x, qa, qb, qc]
    off := if b.n.getD c 0 == 0 then b.off.setIfInBounds c b.d.size else b.off
    n := b.n.setIfInBounds c (b.n.getD c 0 + 1) }

/-- `cv_ramp`: from (x0,y0) to x1 while the slope goes from m0 to m1. -/
def Build.ramp (b : Build) (c : Nat) (x0 x1 y0 m0 m1 : Float32) : Build :=
  b.add c x0 (0.5 * (m1 - m0) / (x1 - x0)) m0 y0

def Build.setRev (b : Build) (c : Nat) (r : Bool) : Build :=
  { b with rev := b.rev.setIfInBounds c r }

/-- `cv_push`. -/
def Build.push (b : Build) (mode : Nat) (invert : Bool) : Except String (List COp) :=
  if b.d.size > maxFloats then .error "PARSE"
  else if b.d.isEmpty then .ok []
  else if !b.d.all (fun x => x - x == 0.0) then .error "PARSE"
  else .ok [.curve {
    off := b.off.toList, n := b.n.toList, rev := b.rev.toList.map (· != invert)
    mode := mode, data := b.d.toList.map Float32.toBits }]

def linLogOp (invert : Bool) : COp :=
  let s (x : Float32) : List FB := [fbits x, fbits x, fbits x]
  .logCamera (s 1.0) (s 0.0) (s (1.0 / llGray)) (s (-llShift / llGray)) (s llBreak)
    (s llSlope) (s (-7.0)) (fbits 2.0) invert

/-- `grading_style`: 0 log, 1 linear, 2 video. -/
def style (node : YTree) : Except String Nat :=
  match ((node.mapGet "style").bind (·.scalarVal)).map String.toLower with
  | none | some "log" => .ok 0
  | some "linear" => .ok 1
  | some "video" => .ok 2
  | some _ => .error "UNSUPPORTED"

/-! ## GradingTone -/

/-- Blacks, shadows, midtones, highlights, whites: default start and width, by style. -/
def toneDef : List (List (Float32 × Float32)) :=
  [[(0.4, 0.4), (0.5, 0.0), (0.4, 0.6), (0.3, 1.0), (0.4, 0.5)],
   [(0.0, 4.0), (2.0, -7.0), (0.0, 8.0), (-2.0, 9.0), (0.0, 8.0)],
   [(0.4, 0.4), (0.6, 0.0), (0.4, 0.7), (0.2, 1.0), (0.5, 0.5)]]

/-- OpenColorIO's validated bounds for one GradingTone control. -/
def toneCtlValid (which : Nat) (v : Tab) : Bool :=
  let hs := which == 1 || which == 3
  let lo : Float32 := if hs then 0.199999 else 0.099999
  let hi : Float32 := if hs then 1.800001 else 1.900001
  (List.range 4).all (fun i => v.at i >= lo && v.at i <= hi) &&
  (if which == 1 then v.at 4 >= v.at 5 + 0.009999
   else if which == 3 then v.at 4 <= v.at 5 - 0.009999
   else v.at 5 >= 0.009999)

/-- Style defaults for the five GradingTone controls. -/
def toneDefaults (st : Nat) : List Tab :=
  (List.range 5).map fun w =>
    let (d4, d5) := (toneDef.getD st []).getD w (0.0, 0.0)
    #[1.0, 1.0, 1.0, 1.0, d4, d5]

/-- `read_tone`: red, green, blue, master, start (or center), width (or pivot). -/
def readTone (node : YTree) (key : String) (which st : Nat) : Except String (Tab) := do
  let hs := which == 1 || which == 3
  let (d4, d5) := (toneDef.getD st []).getD which (0.0, 0.0)
  let dflt : Tab := #[1.0, 1.0, 1.0, 1.0, d4, d5]
  match node.mapGet key with
  | none => return dflt
  | some m =>
    if isNullNode m then return dflt
    let .map .. := m | throw "PARSE"
    let (rgb, cnt) := readVec m "rgb" 3 [0, 0, 0]
    let k4 := if which == 2 then "center" else "start"
    let k5 := if hs then "pivot" else "width"
    if cnt != 3 || !([("master"), k4, k5].all (fun k => scalarNumeric (m.mapGet k))) then
      throw "PARSE"
    let v : Tab :=
      ((rgb.take 3 ++ ["master", k4, k5].map (fun k => nodeFloat (m.mapGet k))).map f32of).toArray
    if toneCtlValid which v then return v else throw "PARSE"

/-- `tone_mids`. -/
def toneMids (b : Build) (c : Nat) (adj : Float32) (t : Tab) (bottom top : Float32) : Build :=
  if adj == 1.0 then b else
  let width := clamp (t.at 5) 0.01 ((top - bottom) * 0.95)
  let center := clamp (t.at 4) (bottom + width * 0.51) (top - width * 0.51)
  let x1 := center - width * 0.5
  let x4 := x1 + width
  let x2 := x1 + (x4 - x1) * 0.25
  let x3 := x1 + (x4 - x1) * 0.75
  let adj := (adj - 1.0) * 0.9
  let m1 := 1.0 + adj * 0.4
  let m2 := 1.0 + adj
  let m3 := 1.0 - adj
  let m4 := 1.0 - adj * 0.4
  let (m1, m4) :=
    if center <= (top + bottom) * 0.5 then
      let area := (x1 - bottom) * (m1 - 1.0) * 0.5 +
        (x2 - x1) * ((m1 - 1.0) + (m2 - m1) * 0.5) +
        (center - x2) * (m2 - 1.0) * 0.5
      (m1, (-0.5 * (top - x4) + (x4 - x3) * (0.5 * m3 - 1.0) +
        (x3 - center) * (m3 - 1.0) * 0.5 + area) / (-0.5 * (top - x3)))
    else
      let area := (top - x4) * (m4 - 1.0) * 0.5 +
        (x4 - x3) * ((m4 - 1.0) + (m3 - m4) * 0.5) +
        (x3 - center) * (m3 - 1.0) * 0.5
      ((-0.5 * (x1 - bottom) + (x2 - x1) * (0.5 * m2 - 1.0) +
        (center - x2) * (m2 - 1.0) * 0.5 + area) / (-0.5 * (x2 - bottom)), m4)
  let y1 := bottom + (1.0 + m1) * (x1 - bottom) * 0.5
  let y2 := y1 + (m1 + m2) * (x2 - x1) * 0.5
  let y3 := y2 + (m2 + m3) * (x3 - x2) * 0.5
  let y4 := y3 + (m3 + m4) * (x4 - x3) * 0.5
  let b := b.ramp c bottom x1 bottom 1.0 m1
  let b := b.ramp c x1 x2 y1 m1 m2
  let b := b.ramp c x2 x3 y2 m2 m3
  let b := b.ramp c x3 x4 y3 m3 m4
  (b.ramp c x4 top y4 m4 1.0).put top

/-- `tone_bend`: highlights or shadows. -/
def toneBend (b : Build) (c : Nat) (val lo hi : Float32) (shadow : Bool) : Build :=
  let x1 := lo + (hi - lo) * 0.5
  let w := x1 - lo
  let v := hi - x1
  let val := if shadow then val else 2.0 - val
  if val == 1.0 then b else
  let b := b.setRev c (val > 1.0)
  let val := fmaxf 0.01 (if val > 1.0 then 2.0 - val else val)
  let m0 : Float32 := if shadow then val else 1.0
  let m2 : Float32 := if shadow then 1.0 else val
  let y1 := (0.5 / (hi - lo)) * ((2.0 * lo + m0 * w) * v + (2.0 * hi - m2 * v) * w)
  let b := b.add c lo ((y1 - lo - m0 * w) / (w * w)) m0 lo
  (b.add c x1 ((y1 - hi + m2 * v) / (v * v)) ((2.0 * hi - 2.0 * y1 - m2 * v) / v) y1).put hi

/-- `tone_end`: whites or blacks; `part` 1 is the quadratic past steeper whites. -/
def toneEnd (b : Build) (c : Nat) (val start width : Float32) (black part : Bool) : Build :=
  let test := if black then 2.0 - val else val
  if test == 1.0 || (part && (black || test < 1.0)) then b else
  let m := fmaxf 0.01 (if test < 1.0 then test else 2.0 - test)
  let gain := if test < 1.0 then 1.0 else (1.0 + m) * 0.5
  let w := width / gain
  if part then
    let md := 1.0 / (1.0 + 0.99 * (m - 1.0))
    let e := start + w
    let a := 0.5 * (1.0 / m - md) / (0.01 * width)
    (b.add c e (a * m * m) 1.0 e).put (e + 1.0e6)
  else
    let b := b.setRev c (test > 1.0)
    let a := 0.5 * gain / width
    let b := if black then b.add c (start - w) (a * (1.0 - m)) m (start - (1.0 + m) * w * 0.5)
      else b.add c start (a * (m - 1.0)) 1.0 start
    b.put (if black then start else start + w)

/-- `tone_contrast`. -/
def toneContrast (b : Build) (con top bottom pivot : Float32) : Build :=
  if con == 1.0 then b else
  let con := if con > 1.0 then 1.0 / (1.8125 - 0.8125 * fminf con 1.99)
    else 0.28125 + 0.71875 * fmaxf con 0.01
  let y3 := pivot - (pivot - bottom) * 0.25
  let x3 := pivot - (pivot - y3) / con
  let m := 1.0 / con
  let w := (x3 - bottom) * 0.3
  let center := (y3 - bottom - con * x3 + m * bottom) / (m - con)
  let x1 := 2.0 * center - x3
  let (x1, m) :=
    if x3 - x1 < w then
      let x1 := x3 - w
      let center := (x3 + x1) * 0.5
      (x1, (y3 - bottom - con * x3 + center * con) / (center - bottom))
    else (x1, m)
  let b := b.ramp 0 x1 x3 (y3 - (m + con) * (x3 - x1) * 0.5) m con
  let y0 := pivot + (top - pivot) * 0.25
  let x0 := pivot + (y0 - pivot) / con
  let b := b.add 0 x3 0.0 con y3
  let m := 1.0 / con
  let w := (top - x0) * 0.3
  let center := (top - y0 - m * top + con * x0) / (con - m)
  let x2 := 2.0 * center - x0
  let (x2, m) :=
    if x2 - x0 < w then
      let x2 := x0 + w
      let center := (x2 + x0) * 0.5
      (x2, (top - y0 + con * x0 - center * con) / (top - center))
    else (x2, m)
  (b.ramp 0 x0 x2 y0 con m).put x2

/-- `tone_moved`: where highlights or shadows move x to. -/
def toneMoved (val : Float32) (t : Tab) (shadow : Bool) (x : Float32) : Float32 :=
  let b := toneBend {} 0 val (if shadow then t.at 5 else t.at 4)
    (if shadow then t.at 4 else t.at 5) shadow
  if b.rev.getD 0 false then rev b.d (b.off.getD 0 0) (b.n.getD 0 0) x
  else fwd b.d (b.off.getD 0 0) (b.n.getD 0 0) x x

/-- The control and whether it is the master's, for each of the 13 steps. -/
def toneSteps : List (Nat × Bool) :=
  [(0, false), (0, true), (1, false), (1, true), (2, false), (3, false), (2, true), (3, true),
   (4, false), (4, true), (5, false), (5, true), (6, true)]

/-- `toc_lower_grading_tone_values`: shared by the YAML transform and the
 * CLF `GradingTone` node. -/
def lowerToneValues (st : Nat) (invert : Bool) (t : List Tab) (con : Float32) :
    Except String (Option (List COp)) := do
  let bl := t.getD 0 #[]
  let sh := t.getD 1 #[]
  let mid := t.getD 2 #[]
  let hl := t.getD 3 #[]
  let wh := t.getD 4 #[]
  if !(con >= 0.009999 && con <= 1.990001) then throw "PARSE"
  if !(List.range 5).all (fun w => toneCtlValid w (t.getD w #[])) then throw "PARSE"
  if con == 1.0 && [bl, sh, mid, hl, wh].all (fun x =>
      (List.range 4).all (fun i => x.at i == 1.0)) then return none
  let lin := st == 1
  let top : Float32 := if lin then 7.5 else 1.0
  let topSc : Float32 := if lin then 6.5 else 1.0
  let bottom : Float32 := if lin then -5.5 else 0.0
  let pivot : Float32 := if lin then 0.0 else 0.4
  let ws := toneMoved (hl.at 3) hl false (wh.at 4)
  let ww := toneMoved (hl.at 3) hl false (wh.at 4 + wh.at 5) - ws
  let bs := toneMoved (sh.at 3) sh true (bl.at 4)
  let bw := bs - toneMoved (sh.at 3) sh true (bl.at 4 - bl.at 5)
  let mut out : List COp := if lin then [linLogOp false] else []
  for (what, master) in (if invert then toneSteps.reverse else toneSteps) do
    let mut b : Build := {}
    for c in List.range (if master then 1 else 3) do
      let k := if master then 3 else c
      b := match what with
        | 0 => toneMids b c (clamp (mid.at k) 0.01 1.99) mid bottom top
        | 1 => toneBend b c (hl.at k) (hl.at 4) (hl.at 5) false
        | 2 => toneEnd b c (wh.at k) ws ww false false
        | 3 => toneEnd b c (wh.at k) ws ww false true
        | 4 => toneBend b c (sh.at k) (sh.at 5) (sh.at 4) true
        | 5 => toneEnd b c (bl.at k) bs bw true false
        | _ => toneContrast b con topSc bottom pivot
    if master then
      for c in [1, 2] do
        b := { b with
          off := b.off.setIfInBounds c (b.off.getD 0 0)
          n := b.n.setIfInBounds c (b.n.getD 0 0)
          rev := b.rev.setIfInBounds c (b.rev.getD 0 false) }
    out := out ++ (← b.push 0 invert)
  return some (out ++ (if lin then [linLogOp true] else []))

/-- `toc_lower_grading_tone`, without the closing clamp; `none` if nothing is set. -/
def lowerTone (node : YTree) (invert : Bool) : Except String (Option (List COp)) := do
  let st ← style node
  let con := f32of (readScalarD node "s_contrast" (fbits 1.0))
  let bl ← readTone node "blacks" 0 st
  let sh ← readTone node "shadows" 1 st
  let mid ← readTone node "midtones" 2 st
  let hl ← readTone node "highlights" 3 st
  let wh ← readTone node "whites" 4 st
  lowerToneValues st invert [bl, sh, mid, hl, wh] con

/-! ## Splines -/

inductive Kind where
  | rgb | diagonal | hueHue | gain | hueGain | shift
  deriving DecidableEq

def Kind.periodic : Kind → Bool
  | .hueHue | .hueGain | .shift => true
  | _ => false
def Kind.rises : Kind → Bool
  | .rgb | .diagonal | .hueHue => true
  | _ => false

/-- `cv_points`. -/
structure Pts where
  x : Tab
  y : Tab
  s : Tab
def Pts.n (p : Pts) : Nat := p.x.size

/-- Validate control points and slopes from explicit values; shared by YAML
 * and CLF grading-curve handlers. -/
def readPointsValues (v w : List Float32) (kind : Kind) :
    Except String (Option (Pts × Bool)) := do
  let cnt := v.length
  if cnt == 0 then
    if w.isEmpty then return none else throw "PARSE"
  if cnt < 4 || cnt > 240 || cnt % 2 != 0 then throw "PARSE"
  let n := cnt / 2
  let f : Tab := v.toArray
  let x : Tab := (Array.range n).map (fun i => f.at (2 * i))
  let y : Tab := (Array.range n).map (fun i => f.at (2 * i + 1))
  let identity := (List.range n).all (fun i =>
    y.at i == (if kind.rises then x.at i else if kind = .shift then 0.0 else 1.0))
  let mut s : Tab := Array.replicate n 0.0
  let mut slopes := false
  if !w.isEmpty then
    if w.length != n then throw "PARSE"
    s := (w.take n).toArray
    slopes := s.any (fun a => a != 0.0)
  if !((List.range (n - 1)).all (fun i => x.at (i + 1) >= x.at i)) then throw "PARSE"
  if kind = .hueHue && !(x.at 0 >= 0.0 && x.at (n - 1) <= 1.0) then throw "PARSE"
  if kind.rises then
    let mut last := if kind = .hueHue then y.at (n - 1) - 1.0 else y.at 0
    for a in y do
      if !(a >= last) then throw "PARSE"
      last := a
  if kind.periodic && n == 2 && abs (1.0 - (x.at 1 - x.at 0)) < 1.0e-3 then throw "PARSE"
  return if identity && !slopes then none else some (⟨x, y, s⟩, slopes)

def readPoints (node : YTree) (key : String) (kind : Kind) :
    Except String (Option (Pts × Bool)) := do
  match node.mapGet key with
  | none => return none
  | some m =>
    if isNullNode m then return none
    let .map .. := m | throw "PARSE"
    let (v, cnt) := readVec m "control_points" 241 []
    if cnt < 0 || cnt > 241 then throw "PARSE"
    let (w, k) := readVec m "slopes" 121 []
    if k < 0 || k > 121 then throw "PARSE"
    readPointsValues ((v.take cnt).map f32of) ((w.take k).map f32of) kind

def Pts.secant (p : Pts) (i : Nat) : Float32 :=
  (p.y.at (i + 1) - p.y.at i) / (p.x.at (i + 1) - p.x.at i)

/-- `mean_slopes`. -/
def meanSlopes (p : Pts) : Pts := Id.run do
  let n := p.n
  let mut len : Tab := (Array.range (n - 1)).map (fun k =>
    let dx := p.x.at (k + 1) - p.x.at k
    let dy := p.y.at (k + 1) - p.y.at k
    sqrtf (dx * dx + dy * dy))
  let mut i := 0
  for _ in List.range n do
    let mut sum := len.at i
    let mut j := i
    for _ in List.range n do
      if j + 2 < n && abs (p.secant (j + 1) - p.secant j) < 1.0e-6 then
        sum := sum + len.at (j + 1)
        j := j + 1
      else break
    for k in List.range (j + 1 - i) do len := len.setIfInBounds (i + k) sum
    if j + 3 >= n then break
    i := j + 1
  let mut s := p.s
  for k in List.range (n - 2) do
    let k := k + 1
    s := s.setIfInBounds k ((len.at k * p.secant k + len.at (k - 1) * p.secant (k - 1)) /
      (len.at k + len.at (k - 1)))
  s := s.setIfInBounds (n - 1) (fmaxf 0.01 (0.5 * (3.0 * p.secant (n - 2) - s.at (n - 2))))
  s := s.setIfInBounds 0 (fmaxf 0.01 (0.5 * (3.0 * p.secant 0 - s.at 1)))
  return { p with s := s }

/-- `hue_slopes`. -/
def hueSlopes (p : Pts) (periodic flat : Bool) : Pts := Id.run do
  let n := p.n
  if n == 2 then return { p with s := #[p.secant 0, p.secant 0] }
  let mut s := p.s
  if flat then
    for i in List.range (n - 2) do
      let a := p.secant (i + 1)
      let b := p.secant i
      let den := a + b
      let den := if abs den < 1.0e-3 then (if den < 0.0 then -1.0e-3 else 1.0e-3) else den
      s := s.setIfInBounds (i + 1) (if a * b <= 0.0 then 0.0 else 2.0 * a * b / den)
    s := s.setIfInBounds (n - 1) (0.5 * (3.0 * p.secant (n - 2) - s.at (n - 2)))
    s := s.setIfInBounds 0 (0.5 * (3.0 * p.secant 0 - s.at 1))
  else s := (meanSlopes p).s
  for i in List.range (n - 1) do
    let k : Float32 := if abs (s.at i) > abs (s.at (i + 1)) then 0.8 else 0.2
    let m := s.at i + k * (s.at (i + 1) - s.at i)
    let f := if m != 0.0 then 1.5 * p.secant i / m else 1.0
    if f < 1.0 then
      s := s.setIfInBounds i (f * s.at i)
      s := s.setIfInBounds (i + 1) (f * s.at (i + 1))
  if periodic then
    s := s.setIfInBounds 0 (s.at (n - 2))
    s := s.setIfInBounds (n - 1) (s.at 1)
  return { p with s := s }

/-- `rgb_knot`. -/
def rgbKnot (p : Pts) (i : Nat) : Float32 :=
  let x0 := p.x.at i
  let x1 := p.x.at (i + 1)
  let dx := x1 - x0
  let sec := p.secant i
  let a := p.s.at i - sec
  let b := p.s.at (i + 1) - sec
  if a * b >= 0.0 then (x0 + x1) * 0.5
  else if abs a > abs b then x1 + a * dx / (p.s.at (i + 1) - p.s.at i)
  else x0 + b * dx / (p.s.at (i + 1) - p.s.at i)

def mixf (a b t : Float32) : Float32 := a + t * (b - a)

/-- `hue_knot`. -/
def hueKnot (p : Pts) (i : Nat) : Float32 :=
  let x0 := p.x.at i
  let dx := p.x.at (i + 1) - x0
  let sec := p.secant i
  let m0 := p.s.at i
  let m1 := p.s.at (i + 1)
  let mid := x0 + 0.5 * dx
  let top := x0 + dx * 0.2
  let bot := p.x.at (i + 1) - dx * 0.2
  let (m0, m1, sec) := if sec < 0.0 then (-m0, -m1, -sec) else (m0, m1, sec)
  let (mn, mx, top, bot) := if m0 > m1 then (m1, m0, bot, top) else (m0, m1, top, bot)
  let al := clamp (((mx - mn) / fmaxf 0.01 mx - 0.05) / 0.7) 0.0 1.0
  let top := mixf mid top al
  let bot := mixf mid bot al
  let hi := mn + 0.9 * (mx - mn)
  let lo := mn + 0.1 * (mx - mn)
  if sec >= mx * 4.0 then mid
  else if sec > mx * 1.1 then mixf top mid ((sec - mx * 1.1) / (mx * 4.0 - mx * 1.1))
  else if sec >= hi then top
  else if sec > lo && hi != lo then mixf bot top ((sec - lo) / (hi - lo))
  else bot

/-- `one_piece`. -/
def onePiece (p : Pts) (i : Nat) (hue : Bool) : Bool :=
  let e := abs (p.s.at i + p.s.at (i + 1) - 2.0 * p.secant i)
  if hue then e <= 1.0e-5 else e < 1.0e-6

/-- `fit`. -/
def fit (b0 : Build) (c : Nat) (p : Pts) (hue : Bool) : Build := Id.run do
  let mut b := b0
  for i in List.range (p.n - 1) do
    let x0 := p.x.at i
    let x1 := p.x.at (i + 1)
    let y0 := p.y.at i
    let s0 := p.s.at i
    let s1 := p.s.at (i + 1)
    if onePiece p i hue then b := b.ramp c x0 x1 y0 s0 s1
    else
      let k := if hue then hueKnot p i else rgbKnot p i
      let m := (2.0 * p.secant i - s1) + (s1 - s0) * (k - x0) / (x1 - x0)
      if k > x0 then b := b.ramp c x0 k y0 s0 m
      if k < x1 then b := b.ramp c k x1 (y0 + (s0 + m) * (k - x0) * 0.5) m s1
      if !(k > x0) && !(k < x1) then b := b.put k -- NaN, which `push` refuses
  return b.put (p.x.at (p.n - 1))

/-- `keep_rising`. -/
def keepRising (p0 : Pts) : Pts := Id.run do
  let mut p := p0
  let mut knot := rgbKnot p 0
  let mut split := !onePiece p 0 false
  for i in List.range (p0.n - 1) do
    let x0 := p.x.at i
    let dx := p.x.at (i + 1) - x0
    let sec := p.secant i
    let a := (if split then knot else p.x.at (i + 1)) - x0
    let b := dx - a
    if i + 2 < p0.n then
      knot := rgbKnot p (i + 1)
      split := !onePiece p (i + 1) false
    let mean := (a * p.s.at i + b * p.s.at (i + 1)) / dx
    if 2.0 * sec - mean < 0.0 then
      let aim := fminf (0.005 * (p.s.at i + p.s.at (i + 1))) sec
      let f := (2.0 * sec - aim) / mean
      let s := p.s.setIfInBounds i (p.s.at i * f)
      p := { p with s := s.setIfInBounds (i + 1) (p.s.at (i + 1) * f) }
  return p

/-- `hue_points`. -/
def huePoints (p : Pts) (periodic rises : Bool) : Pts := Id.run do
  let n := p.n
  let mut x := p.x
  let mut y := p.y
  if periodic then
    for i in List.range n do
      let d : Float32 := if x.at i < 0.0 then 1.0 else if x.at i >= 1.0 then -1.0 else 0.0
      x := x.setIfInBounds i (x.at i + d)
      if rises then y := y.setIfInBounds i (y.at i + d)
  for i in List.range n do
    let mut k := i
    for j in List.range n do
      if j > i && x.at j < x.at k then k := j
    x := x.swapIfInBounds i k
    y := y.swapIfInBounds i k
  let gap := (x.at (n - 1) - x.at 0) * 2.0e-3
  for i in List.range (n - 1) do
    if x.at (i + 1) - x.at i < gap then x := x.setIfInBounds (i + 1) (x.at i + gap)
  if rises then
    let gap := (y.at (n - 1) - y.at 0) * 2.0e-3
    for i in List.range (n - 1) do
      if y.at (i + 1) - y.at i < gap then y := y.setIfInBounds (i + 1) (y.at i + gap)
  if !periodic then return ⟨x, y, p.s⟩
  let one : Float32 := if rises then 1.0 else 0.0
  let last := p.s.at (n - 1)
  return ⟨#[x.at (n - 1) - 1.0] ++ x ++ #[x.at 0 + 1.0],
    #[y.at (n - 1) - one] ++ y ++ #[y.at 0 + one], #[last] ++ p.s ++ #[last]⟩

/-- One curve's explicit input: control points and optional slopes. -/
abbrev CurveInput := List Float32 × List Float32

def addSplineValues (b : Build) (c : Nat) (inp : CurveInput) (kind : Kind) :
    Except String Build := do
  match ← readPointsValues inp.1 inp.2 kind with
  | none => return b
  | some (p, slopes) =>
    let hue := kind != .rgb
    let p := if hue then huePoints p kind.periodic kind.rises else p
    if !((List.range (p.n - 1)).all (fun i => p.x.at (i + 1) > p.x.at i)) then throw "PARSE"
    let p :=
      if hue then (if slopes then p else hueSlopes p kind.periodic (kind != .diagonal))
      else keepRising (if slopes then p
        else if p.n == 2 then { p with s := #[p.secant 0, p.secant 0] } else meanSlopes p)
    let b := fit b c p hue
    if b.d.size > maxFloats then throw "PARSE" else return b

def addSpline (b : Build) (c : Nat) (node : YTree) (key : String) (kind : Kind) :
    Except String Build := do
  match ← readPoints node key kind with
  | none => return b
  | some (p, slopes) =>
    let hue := kind != .rgb
    let p := if hue then huePoints p kind.periodic kind.rises else p
    if !((List.range (p.n - 1)).all (fun i => p.x.at (i + 1) > p.x.at i)) then throw "PARSE"
    let p :=
      if hue then (if slopes then p else hueSlopes p kind.periodic (kind != .diagonal))
      else keepRising (if slopes then p
        else if p.n == 2 then { p with s := #[p.secant 0, p.secant 0] } else meanSlopes p)
    let b := fit b c p hue
    if b.d.size > maxFloats then throw "PARSE" else return b

def curveInputOf (node : YTree) (key : String) : Except String CurveInput := do
  match node.mapGet key with
  | none => return ([], [])
  | some m =>
    if isNullNode m then return ([], [])
    let .map .. := m | throw "PARSE"
    let (v, cnt) := readVec m "control_points" 241 []
    if cnt < 0 || cnt > 241 then throw "PARSE"
    let (w, k) := readVec m "slopes" 121 []
    if k < 0 || k > 121 then throw "PARSE"
    return ((v.take cnt).map f32of, (w.take k).map f32of)

/-- `toc_lower_grading_rgb_values`: shared by YAML and CLF GradingRGBCurve. -/
def lowerRgbValues (st : Nat) (bypass : Bool) (c : List CurveInput) (invert : Bool) :
    Except String (List COp) := do
  let log := st == 1 && !bypass
  let b ← addSplineValues {} 0 (c.getD 0 ([], [])) .rgb
  let b ← addSplineValues b 1 (c.getD 1 ([], [])) .rgb
  let b ← addSplineValues b 2 (c.getD 2 ([], [])) .rgb
  let m ← addSplineValues {} 0 (c.getD 3 ([], [])) .rgb
  if b.d.size + m.d.size > maxFloats then throw "PARSE"
  let o := m.off.getD 0 0
  let k := m.n.getD 0 0
  let m := { m with
    off := (m.off.setIfInBounds 1 o).setIfInBounds 2 o
    n := (m.n.setIfInBounds 1 k).setIfInBounds 2 k }
  if b.d.size + m.d.size == 0 then return []
  let first ← (if invert then m else b).push 0 invert
  let second ← (if invert then b else m).push 0 invert
  return (if log then [linLogOp false] else []) ++ first ++ second ++
    (if log then [linLogOp true] else [])

/-- `toc_lower_grading_hue_values`: shared by YAML and CLF GradingHueCurve. -/
def lowerHueValues (st : Nat) (noHsy : Bool) (c : List CurveInput) (invert : Bool) :
    Except String (List COp) := do
  let kinds : List Kind := [.hueHue, .hueGain, .hueGain, .gain,
                            .diagonal, .diagonal, .gain, .shift]
  let mut b : Build := {}
  for (k, kind) in List.zip (List.range 8) kinds do
    b ← addSplineValues b k (c.getD k ([], [])) kind
  if b.d.isEmpty then return []
  let ops ← b.push (if st == 1 then 2 else 1) invert
  let conv (inv : Nat) : List COp := if !noHsy then
    [.fixed ((if st == 1 then 40 else if st == 2 then 44 else 42) + inv) 0 (List.replicate 14 0)]
    else []
  return conv 0 ++ ops ++ conv 1

/-- `toc_lower_grading_rgb`. -/
def lowerRgb (node : YTree) (invert : Bool) : Except String (List COp) := do
  let st ← style node
  let bypass := ((node.mapGet "lintolog_bypass").bind (·.scalarVal)).map String.toLower
  let c ← ["red", "green", "blue", "master"].mapM (curveInputOf node)
  lowerRgbValues st (bypass == some "true") c invert

/-- `toc_lower_grading_hue`. -/
def lowerHue (node : YTree) (invert : Bool) : Except String (List COp) := do
  let st ← style node
  let hsy := ((node.mapGet "hsy_transform").bind (·.scalarVal)).map String.toLower
  if hsy != none && hsy != some "none" then throw "PARSE"
  let c ← ["hue_hue", "hue_sat", "hue_lum", "lum_sat",
           "sat_sat", "lum_lum", "sat_lum", "hue_fx"].mapM (curveInputOf node)
  lowerHueValues st (hsy != none) c invert

end Cv
end Tocio
