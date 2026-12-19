/-
  TinyEXR - verified JPEG XL modular predictor state and value computation.

  Mirrors the non-weighted (`use_sc = 0`) path of `pred_state_reset`,
  `pred_nn`/`pred_ne`/`pred_nee`/`pred_ww`, `nj_gradient`, `predict_sample`
  and `pred_record` from `deps/nanojpxl/src/nanojpxl_modular.c`.
  Weighted/self-correcting predictor filters (`sc_predict`/`sc_record`) and
  channel payload decoding remain separate boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.Bytes

namespace Exr.JxlPredictor

/-- Wrap an integer to signed 32-bit two's complement. -/
def toI32 (x : Int) : Int :=
  let m := x % 4294967296
  let m := if m < 0 then m + 4294967296 else m
  if m ≥ 2147483648 then m - 4294967296 else m

/-- C-style truncated division for a positive divisor. -/
def cdiv (x : Int) (d : Nat) : Int :=
  let di : Int := d
  if x ≥ 0 then x / di else -((-x) / di)

/-- Arithmetic right shift (`x >> n`) on signed integers. -/
def ashr (x : Int) (n : Nat) : Int :=
  let d : Int := 2 ^ n
  if x ≥ 0 then x / d else -(((-x) + d - 1) / d)

/-- Predictor state (`nj_pred_state`, non-weighted predictor subset). -/
structure PredState where
  width : Nat
  x : Nat := 0
  y : Nat := 0
  nw : Int := 0
  n : Int := 0
  w : Int := 0
  prevGrad : Int := 0
  prevRow : Array Int := #[]
  currRow : Array Int := #[]
  prevLen : Nat := 0
  currLen : Nat := 0
  deriving Repr

/-- Initial predictor state (`pred_state_reset` with `wp = NULL`). -/
def predReset (width : Nat) : PredState :=
  let cap := if width == 0 then 1 else width
  { width, x := 0, y := 0, nw := 0, n := 0, w := 0, prevGrad := 0,
    prevRow := Array.replicate cap 0, currRow := Array.replicate cap 0,
    prevLen := 0, currLen := 0 }

def predNN (ps : PredState) : Int :=
  if ps.x < ps.currLen then ps.currRow.getD ps.x 0 else ps.n

def predNE (ps : PredState) : Int :=
  if ps.prevLen == 0 || ps.x + 1 ≥ ps.width then ps.n
  else ps.prevRow.getD (ps.x + 1) 0

def predNEE (ps : PredState) : Int :=
  if ps.prevLen == 0 || ps.x + 2 ≥ ps.width then predNE ps
  else ps.prevRow.getD (ps.x + 2) 0

def predWW (ps : PredState) : Int :=
  if ps.x ≥ 2 then ps.currRow.getD (ps.x - 2) 0 else ps.w

/-- The MED/gradient predictor (`nj_gradient`). -/
def njGradient (n w nw : Int) : Int :=
  let lo := if n < w then n else w
  let hi := if n < w then w else n
  let grad := toI32 (n + w - nw)
  let gradHi := if nw < lo then hi else grad
  if nw > hi then lo else gradHi

/-- Predict one sample (`predict_sample`) for the non-weighted state path.
    `scPrediction` is the self-correcting prediction value (normally 0 when
    the weighted predictor is disabled). -/
def predictSample (ps : PredState) (predictor : Nat) (scPrediction : Int := 0) :
    Int :=
  match predictor with
  | 0 => 0
  | 1 => ps.w
  | 2 => ps.n
  | 3 => toI32 (cdiv (ps.w + ps.n) 2)
  | 4 =>
      let n := ps.n
      let w := ps.w
      let nw := ps.nw
      let dn := if n > nw then n - nw else nw - n
      let dw := if w > nw then w - nw else nw - w
      if dn < dw then w else n
  | 5 => njGradient ps.n ps.w ps.nw
  | 6 => toI32 (ashr (scPrediction + 3) 3)
  | 7 => predNE ps
  | 8 => ps.nw
  | 9 => predWW ps
  | 10 => toI32 (cdiv (ps.w + ps.nw) 2)
  | 11 => toI32 (cdiv (ps.n + ps.nw) 2)
  | 12 => toI32 (cdiv (ps.n + predNE ps) 2)
  | _ =>
      let n := ps.n
      let w := ps.w
      let nn := predNN ps
      let ww := predWW ps
      let nee := predNEE ps
      let ne := predNE ps
      toI32 (cdiv (6 * n - 2 * nn + 7 * w + ww + nee + 3 * ne + 8) 16)

/-- Record a decoded sample into the predictor state (`pred_record`,
    without weighted/self-correcting error rows). -/
def predRecord (ps : PredState) (sample : Int) : PredState :=
  let curr := if ps.x < ps.currRow.size then ps.currRow.set! ps.x sample
              else ps.currRow.push sample
  let curr := curr
  let currLen := if ps.x ≥ ps.currLen then ps.x + 1 else ps.currLen
  let x1 := ps.x + 1
  if x1 ≥ ps.width then
    let prevRow := curr
    let prevLen := currLen
    let currRow := ps.prevRow
    let currLenNew := ps.prevLen
    let n0 := prevRow.getD 0 0
    { ps with x := 0, y := ps.y + 1, n := n0, w := n0, nw := n0,
              prevGrad := 0, prevRow, currRow, prevLen,
              currLen := currLenNew }
  else
    let wNw := toI32 (ps.w - ps.nw)
    let prevGrad := toI32 (wNw + ps.n)
    if ps.prevLen == 0 then
      { ps with x := x1, w := sample, nw := sample, n := sample,
                prevGrad, prevRow := ps.prevRow, currRow := curr,
                currLen }
    else
      let nNew := ps.prevRow.getD x1 0
      { ps with x := x1, w := sample, nw := ps.n, n := nNew,
                prevGrad, prevRow := ps.prevRow, currRow := curr,
                currLen }

theorem toI32_zero : toI32 0 = 0 := by decide

theorem predictSample_zero (ps : PredState) (sc : Int) :
    predictSample ps 0 sc = 0 := rfl

end Exr.JxlPredictor
