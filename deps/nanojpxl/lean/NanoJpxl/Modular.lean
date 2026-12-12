/-
  nanojpxl - Modular mode: MA trees, the fourteen predictors (including the
  weighted one), per-stream channel decoding and the palette transform.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import NanoJpxl.Headers

namespace NanoJpxl

/-- Signed 32-bit wraparound. -/
def wrap32 (x : Int) : Int := (x + 2147483648) % 4294967296 - 2147483648

def absWrap (x : Int) : Int := wrap32 x.natAbs

/-- Clamp to the signed 32-bit range. -/
def saturate32 (x : Int) : Int := max (-2147483648) (min x 2147483647)

theorem wrap32_of_fits {x : Int} (h : -2147483648 ≤ x) (h' : x < 2147483648) :
    wrap32 x = x := by
  unfold wrap32
  omega

/-- Saturating and wrapping agree unless a sum overflows, so the gradient lookup
    below changes nothing for 16-bit samples. -/
theorem saturate32_eq_wrap32 {x : Int} (h : -2147483648 ≤ x) (h' : x < 2147483648) :
    saturate32 x = wrap32 x := by
  rw [wrap32_of_fits h h']
  unfold saturate32
  omega

structure Channel where
  w : Nat
  h : Nat
  isTable : Bool := false  -- a palette table
  data : Array Int := #[]
  deriving Inhabited

/-! ## MA tree -/

structure Leaf where
  ctx : Nat
  predictor : Nat
  offset : Int
  multiplier : Nat
  deriving Inhabited

inductive Node where
  | split (property : Nat) (value : Int) (child : Nat)  -- children child, child+1
  | leaf (l : Leaf)
  deriving Inhabited

structure MaTree where
  nodes : Array Node
  code : Code
  deriving Inhabited

/-- Nodes arrive breadth first: the k-th split owns the next two free indices. -/
def readMaTree (limit : Nat) : R MaTree := do
  let treeCode ← readCode 6
  let mut s ← treeCode.begin
  let mut nodes : Array Node := #[]
  let mut left := 1
  let mut next := 1
  let mut leaves := 0
  let get (ctx : Nat) (s : Sym) := treeCode.read ctx 0 s
  for _ in [0:limit + 1] do
    if left == 0 then break
    require (nodes.size ≤ limit) "MA tree too large"
    left := left - 1
    let (property, s') ← get 1 s
    s := s'
    require (property ≤ 256) "bad MA property"
    if property > 0 then
      let (v, s') ← get 0 s
      s := s'
      nodes := nodes.push (.split (property - 1) (unpackSigned v) next)
      next := next + 2
      left := left + 2
    else
      let (predictor, s') ← get 2 s
      let (off, s') ← get 3 s'
      let (mulLog, s') ← get 4 s'
      require (mulLog ≤ 30) "bad MA multiplier"
      let (mulBits, s') ← get 5 s'
      s := s'
      require (predictor ≤ 13) "bad predictor"
      require (mulBits + 2 ≤ 2 ^ (31 - mulLog)) "bad MA multiplier"
      nodes := nodes.push (.leaf { ctx := leaves, predictor, offset := unpackSigned off,
                                   multiplier := (mulBits + 1) * 2 ^ mulLog })
      leaves := leaves + 1
  require (left == 0) "MA tree too large"
  treeCode.finish s
  let code ← readCode leaves
  return { nodes, code }

def MaTree.lookup (t : MaTree) (prop : Nat → Int) : Leaf := Id.run do
  let mut i := 0
  for _ in [0:t.nodes.size] do
    match t.nodes[i]! with
    | .leaf l => return l
    | .split p v child => i := if prop p > v then child else child + 1
  return default

def MaTree.usesWeighted (t : MaTree) : Bool :=
  t.nodes.any fun
    | .leaf l => l.predictor == 6
    | .split p _ _ => p == 15

/-! ## Weighted (self-correcting) predictor -/

structure WpParams where
  p1 : Nat := 16
  p2 : Nat := 10
  p3 : Array Nat := #[7, 7, 7, 0, 0]
  w : Array Nat := #[13, 12, 12, 12]
  deriving Inhabited

def readWpParams : R WpParams := do
  if ← bool then return {}
  let p1 ← bits 5
  let p2 ← bits 5
  let mut p3 := #[]
  for _ in [0:5] do p3 := p3.push (← bits 5)
  let mut w := #[]
  for _ in [0:4] do w := w.push (← bits 4)
  return { p1, p2, p3, w }

def WpParams.isDefault (p : WpParams) : Bool :=
  p.p1 == 16 && p.p2 == 10 && p.p3 == #[7, 7, 7, 0, 0] && p.w == #[13, 12, 12, 12]

structure Wp where
  width : Nat
  x : Nat := 0
  y : Nat := 0
  teW : Int := 0
  teNW : Int := 0
  teN : Int := 0
  teNE : Int := 0
  seNWWW : Array Nat := #[0, 0, 0, 0]
  seNW : Array Nat := #[0, 0, 0, 0]
  seNE : Array Nat := #[0, 0, 0, 0]
  trueErr : Array Int
  subErr : Array Nat      -- 4 per column
  deriving Inhabited

def Wp.init (width : Nat) : Wp :=
  { width, trueErr := Array.replicate width 0, subErr := Array.replicate (width * 4) 0 }

structure WpResult where
  sub : Array Int := #[0, 0, 0, 0]
  prediction : Int := 0
  maxError : Int := 0
  deriving Inhabited

def divTable (i : Nat) : Nat := if i == 0 then 0 else 2 ^ 24 / i

def errWeight (err wn : Nat) : Nat :=
  if err ≤ 62 then 4 + wn * divTable (err + 1)
  else
    let v := (err + 1) / 32
    let shift := if v > 1 then Nat.log2 v else 0
    let idx := min (err / 2 ^ shift + 1) 64
    4 + wn * divTable idx % 2 ^ 32 / 2 ^ shift

def Wp.predict (s : Wp) (par : WpParams) (n nw ne w nn : Int) : WpResult :=
  if s.teW == 0 && s.teN == 0 && s.teNW == 0 && s.teNE == 0 && n == w && nw == w &&
      ne == w && (par.isDefault || nn == n) then
    let w3 := w * 8
    { sub := #[w3, w3, w3, w3], prediction := w3, maxError := 0 }
  else
    let wt := (Array.range 4).map fun i =>
      errWeight ((s.seNWWW[i]! + s.seNW[i]! + s.seNE[i]!) % 2 ^ 32) par.w[i]!
    let sum0 := wt.foldl (· + ·) 0 % 2 ^ 32
    let shift := if sum0 / 16 > 1 then Nat.log2 (sum0 / 16) else 0
    let wt := wt.map (· / 2 ^ shift)
    let sum := wt.foldl (· + ·) 0
    let n3 := n * 8
    let nw3 := nw * 8
    let ne3 := ne * 8
    let w3 := w * 8
    let nn3 := nn * 8
    let sp0 := w3 + ne3 - n3
    let sp1 := n3 - (s.teW + s.teN + s.teNE) * par.p1 / 32
    let sp2 := w3 - (s.teW + s.teN + s.teNW) * par.p2 / 32
    let sp3 := n3 - (s.teNW * par.p3[0]! + s.teN * par.p3[1]! + s.teNE * par.p3[2]! +
                     (nn3 - n3) * par.p3[3]! + (nw3 - w3) * par.p3[4]!) / 32
    let total : Int := ((sum / 2 : Nat) : Int) - 1 + sp0 * wt[0]! + sp1 * wt[1]! +
      sp2 * wt[2]! + sp3 * wt[3]!
    let pred := total * divTable (min sum 64) / 16777216
    -- clamp when a neighbouring error disagrees in sign, or all three are equal
    let differs (a b : Int) : Bool := decide (a < 0) != decide (b < 0)
    let clamp := differs s.teN s.teW || differs s.teN s.teNW ||
      (s.teN == s.teW && s.teN == s.teNW)
    let lo := min (min n3 w3) ne3
    let hi := max (max n3 w3) ne3
    let pred := if clamp then min (max pred lo) hi else pred
    let bigger (m e : Int) : Int := if e.natAbs > m.natAbs then e else m
    { sub := #[sp0, sp1, sp2, sp3], prediction := pred,
      maxError := bigger (bigger (bigger s.teW s.teN) s.teNW) s.teNE }

/-- The state is taken apart so that the two arrays are updated in place. -/
def Wp.record (s : Wp) (r : WpResult) (sample : Int) : Wp :=
  match s with
  | ⟨width, x, y, _, _, teN, teNE, _, seNW, seNE, trueErr, subErr⟩ =>
    let v := sample * 8
    let te := wrap32 (r.prediction - v)
    let err := r.sub.map fun p => ((p - v).natAbs + 3) / 8 % 2 ^ 32
    let next := x + 1
    let trueErr := trueErr.set! x te
    let subErr := (((subErr.set! (x * 4) err[0]!).set! (x * 4 + 1) err[1]!).set!
      (x * 4 + 2) err[2]!).set! (x * 4 + 3) err[3]!
    let column (a : Array Nat) (c : Nat) : Array Nat := #[a[c * 4]!, a[c * 4 + 1]!,
      a[c * 4 + 2]!, a[c * 4 + 3]!]
    if next ≥ width then
      let row := column subErr 0
      let n := trueErr[0]!
      let ne := if width ≤ 1 then n else trueErr[1]!
      let sne := if width ≤ 1 then row else column subErr 1
      ⟨width, 0, y + 1, 0, n, n, ne, row, row, sne, trueErr, subErr⟩
    else
      let nwN := (Array.range 4).map fun i => (seNE[i]! + err[i]!) % 2 ^ 32
      let (ne, sne) :=
        if next + 1 ≥ width then (teNE, nwN)
        else if y != 0 then (trueErr[next + 1]!, column subErr (next + 1))
        else (teNE, seNE)
      ⟨width, next, y, te, teN, teNE, ne, seNW, nwN, sne, trueErr, subErr⟩

/-! ## Neighbourhood and predictors -/

structure Neighbours where
  w : Int
  n : Int
  nw : Int
  ne : Int
  nn : Int
  ww : Int
  nee : Int
  deriving Inhabited

/-- Causal neighbours of `(x, y)`, with the edge rules of the format. -/
def neighbours (data : Array Int) (width x y : Nat) : Neighbours :=
  let at_ (x y : Nat) := data[y * width + x]!
  let w := if x > 0 then at_ (x - 1) y else if y > 0 then at_ 0 (y - 1) else 0
  let n := if y > 0 then at_ x (y - 1) else w
  let nw := if x > 0 && y > 0 then at_ (x - 1) (y - 1) else w
  let ne := if y > 0 && x + 1 < width then at_ (x + 1) (y - 1) else n
  let nn := if y > 1 then at_ x (y - 2) else n
  let ww := if x > 1 then at_ (x - 2) y else w
  let nee := if y > 0 && x + 2 < width then at_ (x + 2) (y - 1) else ne
  { w, n, nw, ne, nn, ww, nee }

def gradient (n w nw : Int) : Int := min (max (n + w - nw) (min n w)) (max n w)

def predict (nb : Neighbours) (wp : Int) (predictor : Nat) : Int :=
  match predictor with
  | 0 => 0
  | 1 => nb.w
  | 2 => nb.n
  | 3 => (nb.w + nb.n).tdiv 2
  | 4 => if (nb.n - nb.nw).natAbs < (nb.w - nb.nw).natAbs then nb.w else nb.n
  | 5 => gradient nb.n nb.w nb.nw
  | 6 => (wp + 3) / 8
  | 7 => nb.ne
  | 8 => nb.nw
  | 9 => nb.ww
  | 10 => (nb.w + nb.nw).tdiv 2
  | 11 => (nb.n + nb.nw).tdiv 2
  | 12 => (nb.n + nb.ne).tdiv 2
  | _ => (6 * nb.n - 2 * nb.nn + 7 * nb.w + nb.ww + nb.nee + 3 * nb.ne + 8).tdiv 16

/-- Property `p` at a sample. `prev` lists earlier channels of the same size. -/
def property (nb : Neighbours) (channel stream x y : Nat) (prevGrad : Int)
    (wpError : Int) (prev : Array Channel) (p : Nat) : Int :=
  match p with
  | 0 => channel
  | 1 => stream
  | 2 => y
  | 3 => x
  | 4 => absWrap nb.n
  | 5 => absWrap nb.w
  | 6 => nb.n
  | 7 => nb.w
  | 8 => wrap32 (nb.w - prevGrad)
  | 9 => wrap32 (nb.w - nb.nw + nb.n)
  | 10 => wrap32 (nb.w - nb.nw)
  | 11 => wrap32 (nb.nw - nb.n)
  | 12 => wrap32 (nb.n - nb.ne)
  | 13 => wrap32 (nb.n - nb.nn)
  | 14 => wrap32 (nb.w - nb.ww)
  | 15 => wpError
  | p + 16 =>
    match prev[p / 4]? with
    | none => 0
    | some c =>
      let at_ (x y : Nat) := c.data[y * c.w + x]!
      let v := at_ x y
      let g := if x == 0 && y == 0 then 0 else if x == 0 then at_ 0 (y - 1)
        else if y == 0 then at_ (x - 1) 0
        else gradient (at_ x (y - 1)) (at_ (x - 1) y) (at_ (x - 1) (y - 1))
      match p % 4 with
      | 0 => absWrap v
      | 1 => v
      | 2 => wrap32 (v - g).natAbs
      | _ => wrap32 (v - g)

/-! ## libjxl's gradient lookup

When, for a channel and stream, every remaining split is on property 9 with a
value in -8193 .. 8190 and every leaf is a plain gradient leaf, libjxl takes
property 9 from the exact sum, clamped, and not wrapped to 32 bits. -/

def gradientLookup (tree : MaTree) (channel stream : Nat) : Bool := Id.run do
  let mut reach := Array.replicate tree.nodes.size false
  reach := reach.set! 0 true
  for i in [0:tree.nodes.size] do
    if !reach[i]! then continue
    match tree.nodes[i]! with
    | .leaf l =>
      if !(l.predictor == 5 && l.offset == 0 && l.multiplier == 1) then return false
    | .split property value child =>
      if property < 2 then
        let v : Int := if property == 0 then channel else stream
        reach := reach.set! (if v > value then child else child + 1) true
      else
        if !(property == 9 && -8193 ≤ value && value ≤ 8190) then return false
        reach := (reach.set! child true).set! (child + 1) true
  return true

/-! ## Channel decoding -/

def decodeChannel (tree : MaTree) (par : WpParams) (channel stream width : Nat)
    (prev : Array Channel) (ch : Channel) (s : Sym) : R (Channel × Sym) := do
  let weighted := tree.usesWeighted
  let saturating := gradientLookup tree channel stream
  let mut wp := Wp.init ch.w
  let mut data : Array Int := Array.replicate (ch.w * ch.h) 0
  let mut s := s
  for y in [0:ch.h] do
    let mut prevGrad : Int := 0
    for x in [0:ch.w] do
      let nb := neighbours data ch.w x y
      let r := if weighted then wp.predict par nb.n nb.nw nb.ne nb.w nb.nn else {}
      let wrapped := property nb channel stream x y prevGrad r.maxError prev
      let prop : Nat → Int := fun p =>
        if saturating && p == 9 then saturate32 (nb.w - nb.nw + nb.n) else wrapped p
      let leaf := tree.lookup prop
      let (token, s') ← tree.code.read leaf.ctx width s
      s := s'
      let diff := unpackSigned token * leaf.multiplier + leaf.offset
      let value := wrap32 (diff + predict nb r.prediction leaf.predictor)
      data := data.set! (y * ch.w + x) value
      if weighted then wp := wp.record r value
      prevGrad := prop 9
  return ({ ch with data }, s)

/-- Decode the channels of one stream in order. -/
def decodeChannels (tree : MaTree) (par : WpParams) (stream : Nat)
    (chans : Array Channel) : R (Array Channel) := do
  if chans.isEmpty then return chans
  let width := chans.foldl (fun m c => max m c.w) 0
  let mut s ← tree.code.begin
  let mut out := #[]
  for i in [0:chans.size] do
    let ch := chans[i]!
    if ch.w == 0 || ch.h == 0 then
      out := out.push ch
    else
      let prev := out.reverse.filter fun p => p.w == ch.w && p.h == ch.h
      let (c, s') ← decodeChannel tree par i stream width prev ch s
      s := s'
      out := out.push c
  tree.code.finish s
  return out

/-! ## Palette transform on one channel -/

structure Palette where
  colours : Nat
  deltas : Nat
  predictor : Nat
  deriving Inhabited

/-- Only single-channel palettes starting at channel 0 are in the profile. -/
def readTransform : R Palette := do
  require ((← bits 2) == 1) "unsupported: transform"
  require ((← u32 0 3 8 6 72 10 1096 13) == 0) "unsupported: palette channel"
  require ((← u32 1 0 3 0 4 0 1 13) == 1) "unsupported: multi-channel palette"
  let colours ← u32 0 8 256 10 1280 12 5376 16
  let deltas ← u32 0 0 1 8 257 10 1281 16
  let predictor ← bits 4
  require (predictor ≤ 13) "bad predictor"
  return { colours, deltas, predictor }

/-- First column of the implicit delta palette of the format. -/
def deltaPalette : Array Int :=
  #[0, 4, 11, -13, -26, 0, -9, -27, -33, -16, -30, 12, 29, -28, -27, -4, -57, -55,
    -35, -45, 41, 0, -24, -2, -5, 0, -30, -24, -36, -14, 17, -45, -22, -15, -47,
    -53, -8, -48, -57, -36, -38, -23, -39, -23, -25, -42, 24, -55, 26, 44, -36,
    -25, -13, -27, -25, -48, -23, -35, -44, -42, -41, -20, 57, -31, -52, -46, 0,
    -32, -37, -35, -37, -37]

/-- Value of a palette index that is not in the stored table. -/
def implicitColour (index : Int) (size depth : Nat) : Int :=
  if index < 0 then
    let di := ((-(index + 1)).toNat) % 143
    let v := deltaPalette[(di + 1) / 2]!
    let v := if di % 2 == 0 then -v else v
    if depth > 8 then wrap32 (v * 2 ^ (min depth 24 - 8)) else v
  else
    let idx := (index - size).toNat
    if idx < 64 then
      (((idx % 4) * (2 ^ depth - 1) / 4 + 2 ^ (depth - 3) : Nat) : Int)
    else ((((idx - 64) % 5) * (2 ^ depth - 1) / 4 : Nat) : Int)

def Palette.invert (p : Palette) (par : WpParams) (depth : Nat)
    (table index : Channel) : Channel := Id.run do
  let size := p.colours + p.deltas
  if p.deltas == 0 && p.predictor == 0 && table.w > 0 then
    let last : Int := table.w - 1
    return { index with data := index.data.map fun i => table.data[(min (max i 0) last).toNat]! }
  let weighted := p.predictor == 6
  let mut wp := Wp.init index.w
  let mut data : Array Int := Array.replicate (index.w * index.h) 0
  for y in [0:index.h] do
    for x in [0:index.w] do
      let i := index.data[y * index.w + x]!
      let mut v := if 0 ≤ i && i < size then table.data[i.toNat]!
                   else implicitColour i size depth
      let nb := neighbours data index.w x y
      let r := if weighted then wp.predict par nb.n nb.nw nb.ne nb.w nb.nn else {}
      if i < p.deltas then v := wrap32 (v + predict nb r.prediction p.predictor)
      data := data.set! (y * index.w + x) v
      if weighted then wp := wp.record r v
  return { index with data }

/-! ## A Modular stream: header, channels, inverse transforms -/

structure Header where
  globalTree : Bool
  wp : WpParams
  transforms : Array Palette
  deriving Inhabited

def readModularHeader : R Header := do
  let globalTree ← bool
  let wp ← readWpParams
  let n ← u32 0 0 1 0 2 4 18 8
  require (n ≤ 4) "unsupported: transform count"
  let mut transforms := #[]
  for _ in [0:n] do transforms := transforms.push (← readTransform)
  return { globalTree, wp, transforms }

/-- Channel list after the transforms: each palette puts its table in front. -/
def applyTransforms (h : Header) (chans : Array Channel) : R (Array Channel) := do
  let mut cs := chans
  for p in h.transforms do
    require (!cs.isEmpty) "empty channel list"
    require (p.colours + p.deltas ≤ 2 ^ 17) "palette too large"
    cs := #[{ w := p.colours + p.deltas, h := 1, isTable := true }] ++ cs
  return cs

/-- `depth`: the bits per sample, at most 24 (as libjxl caps it). -/
def invertTransforms (h : Header) (depth : Nat) (chans : Array Channel) :
    Array Channel := Id.run do
  let mut cs := chans
  for p in h.transforms.reverse do
    let table := cs[0]!
    cs := cs.extract 1 cs.size
    cs := cs.set! 0 (p.invert h.wp depth table cs[0]!)
  return cs

/-- Header plus the tree to use, reading a local tree if the stream has one. -/
def readStreamSetup (global : Option MaTree) (samples : List Channel → Nat)
    (chans : Array Channel) : R (Header × MaTree × Array Channel) := do
  let h ← readModularHeader
  let cs ← applyTransforms h chans
  let tree ←
    if h.globalTree then
      match global with
      | some t => pure t
      | none => fail "no global MA tree"
    else readMaTree (min (1024 + samples cs.toList) (2 ^ 20))
  return (h, tree, cs)

def sampleCount (cs : List Channel) : Nat := cs.foldl (fun a c => a + c.w * c.h) 0

end NanoJpxl
