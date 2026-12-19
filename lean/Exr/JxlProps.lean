/-
  TinyEXR - verified JPEG XL modular predictor property cache and
  previous-channel property lookup.

  Mirrors `props_compute` and `props_get_extra` from
  `deps/nanojpxl/src/nanojpxl_modular.c`.  Channel payload decoding and
  MA-tree traversal using these properties remain separate boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlWeighted

namespace Exr.JxlProps

open Exr Exr.JxlPredictor Exr.JxlWeighted

/-- Property bundle produced by `props_compute` (`nj_props`). -/
structure Props where
  cache : Array Int
  sc : SCResult
  hasSc : Bool
  deriving Repr, DecidableEq

/-- A decoded modular channel slice used by `props_get_extra`. -/
structure Channel where
  data : Array Int
  stride : Nat
  w : Nat
  h : Nat
  deriving Repr

/-- Channel lookup context (`nj_pred_state` fields used by
    `props_get_extra`: position, previous-channel indices and channels). -/
structure PropContext where
  x : Nat := 0
  y : Nat := 0
  prev : Array Nat := #[]
  chans : Array (Option Channel) := #[]
  deriving Repr

def zeroSC : SCResult :=
  { prediction := 0, maxError := 0,
    subpred := Array.replicate 4 0 }

/-- `props_compute` (with optional weighted/self-correcting state). -/
def propsCompute (ps : PredState) (scOpt : Option SCPred)
    (channel streamIdx : Int) : Props :=
  let (scRes, hasSc) :=
    match scOpt with
    | some sc =>
        (scPredict sc ps.n ps.nw (predNE ps) ps.w (predNN ps), true)
    | none => (zeroSC, false)
  let wNw := toI32 (ps.w - ps.nw)
  let nAbs := toI32 (if ps.n < 0 then -ps.n else ps.n)
  let wAbs := toI32 (if ps.w < 0 then -ps.w else ps.w)
  let c0 := toI32 channel
  let c1 := toI32 streamIdx
  let c2 := toI32 (ps.y : Int)
  let c3 := toI32 (ps.x : Int)
  let c4 := nAbs
  let c5 := wAbs
  let c6 := ps.n
  let c7 := ps.w
  let c8 := toI32 (ps.w - ps.prevGrad)
  let c9 := toI32 (wNw + ps.n)
  let c10 := wNw
  let c11 := toI32 (ps.nw - ps.n)
  let c12 := toI32 (ps.n - predNE ps)
  let c13 := toI32 (ps.n - predNN ps)
  let c14 := toI32 (ps.w - predWW ps)
  let c15 := toI32 scRes.maxError
  { cache := #[c0, c1, c2, c3, c4, c5, c6, c7,
               c8, c9, c10, c11, c12, c13, c14, c15],
    sc := scRes,
    hasSc := hasSc }

def chanGet (ch : Channel) (x y : Nat) : Int :=
  ch.data.getD (y * ch.stride + x) 0

/-- `props_get_extra`: property values derived from another channel. -/
def propsGetExtra (ctx : PropContext) (propExtra : Nat) : Int :=
  let idx := propExtra / 4
  let sub := propExtra % 4
  if idx ≥ ctx.prev.size then 0 else
  let chIdx := ctx.prev.getD idx 0
  match ctx.chans.getD chIdx none with
  | none => 0
  | some ch =>
      if ctx.x ≥ ch.w || ctx.y ≥ ch.h then 0
      else
        let c := chanGet ch ctx.x ctx.y
        if sub == 0 then
          toI32 (if c < 0 then -c else c)
        else if sub == 1 then c
        else
          let g :=
            if ctx.x == 0 && ctx.y == 0 then 0
            else if ctx.x == 0 then chanGet ch 0 (ctx.y - 1)
            else if ctx.y == 0 then chanGet ch (ctx.x - 1) 0
            else
              let nw := chanGet ch (ctx.x - 1) (ctx.y - 1)
              let n := chanGet ch ctx.x (ctx.y - 1)
              let w := chanGet ch (ctx.x - 1) ctx.y
              njGradient n w nw
          if sub == 2 then
            let d := c - g
            toI32 (if d < 0 then -d else d)
          else
            toI32 (c - g)

theorem propsGetExtra_prev_empty (ctx : PropContext) (propExtra : Nat)
    (h : ctx.prev.size = 0) :
    propsGetExtra ctx propExtra = 0 := by
  unfold propsGetExtra
  simp [h]

end Exr.JxlProps
