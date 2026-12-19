/-
  TinyEXR - verified JPEG XL modular weighted / self-correcting predictor.

  Mirrors `sc_weight_one`, `sc_predict`, `sc_record` and the weighted-mode
  `props_compute` / `pred_record` integration from
  `deps/nanojpxl/src/nanojpxl_modular.c`.  Channel payload decoding and the
  MA-tree leaf predicate properties remain separate boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlPredictor
import Exr.JxlModular

namespace Exr.JxlWeighted

open Exr Exr.JxlPredictor Exr.JxlModular

/-- `nj_div_lookup[65]` round-reciprocal table. -/
def divLookup : Array Nat := #[
  0, 16777216, 8388608, 5592405, 4194304, 3355443,
  2796202, 2396745, 2097152, 1864135, 1677721, 1525201,
  1398101, 1290555, 1198372, 1118481, 1048576, 986895,
  932067, 883011, 838860, 798915, 762600, 729444,
  699050, 671088, 645277, 621378, 599186, 578524,
  559240, 541200, 524288, 508400, 493447, 479349,
  466033, 453438, 441505, 430185, 419430, 409200,
  399457, 390167, 381300, 372827, 364722, 356962,
  349525, 342392, 335544, 328965, 322638, 316551,
  310689, 305040, 299593, 294337, 289262, 284359,
  279620, 275036, 270600, 266305, 262144
]

/-- Wrap an integer to unsigned 32-bit (`uint32_t` conversion). -/
def toU32 (x : Int) : Nat :=
  let m := x % 4294967296
  (if m < 0 then m + 4294967296 else m).toNat

/-- Unsigned 32-bit addition. -/
def u32Add (a b : Nat) : Nat := (a + b) % 4294967296

/-- Unsigned 32-bit multiplication. -/
def u32Mul (a b : Nat) : Nat := (a * b) % 4294967296

/-- Logical right shift on an unsigned 32-bit value. -/
def ushr (a n : Nat) : Nat := a / 2 ^ n

/-- Self-correcting predictor state (`nj_sc_pred`). -/
structure SCPred where
  width : Nat
  x : Nat := 0
  y : Nat := 0
  rowCap : Nat := 1
  wp : WpHeader := Exr.JxlModular.defaultWp
  defaultWp : Bool := true
  trueErrRow : Array Int := #[0]
  subpredErrRow : Array Nat := #[0, 0, 0, 0]
  trueErrW : Int := 0
  trueErrNw : Int := 0
  trueErrN : Int := 0
  trueErrNe : Int := 0
  subpredErrNwWw : Array Nat := #[0, 0, 0, 0]
  subpredErrNW : Array Nat := #[0, 0, 0, 0]
  subpredErrNe : Array Nat := #[0, 0, 0, 0]
  deriving Repr, DecidableEq

/-- Self-correcting predictor result (`nj_sc_result`). -/
structure SCResult where
  prediction : Int
  maxError : Int
  subpred : Array Int
  deriving Repr, DecidableEq

/-- Initialize self-correcting state as `pred_state_reset` does when `wp != NULL`. -/
def scReset (width : Nat) (wp : WpHeader) : SCPred :=
  let cap := if width == 0 then 1 else width
  { width, x := 0, y := 0, rowCap := cap, wp,
    defaultWp := wp == Exr.JxlModular.defaultWp,
    trueErrRow := Array.replicate cap 0,
    subpredErrRow := Array.replicate (cap * 4) 0,
    trueErrW := 0, trueErrNw := 0, trueErrN := 0, trueErrNe := 0,
    subpredErrNwWw := #[0, 0, 0, 0],
    subpredErrNW := #[0, 0, 0, 0],
    subpredErrNe := #[0, 0, 0, 0] }

/-- `sc_weight_one`: weighted error-to-weight conversion. -/
def scWeightOne (errSum wn : Nat) : Nat :=
  if errSum <= 62 then
    u32Add 4 (u32Mul wn (divLookup.getD (errSum + 1) 0))
  else
    let v := (errSum + 1) / 32
    let shift := if v > 1 then Nat.log2 v else 0
    let idx0 := (errSum / 2 ^ shift) + 1
    let idx := if idx0 > 64 then 64 else idx0
    let prod := u32Mul wn (divLookup.getD idx 0)
    u32Add 4 (ushr prod shift)

/-- C-style `((te_n ^ te_w) | (te_n ^ te_nw)) <= 0` on sign-extended
    int32 values: true when all three are equal or the sign bits differ. -/
def scXorNonPos (n w nw : Int) : Bool :=
  (n == w && n == nw) ||
  ((n < 0) != (w < 0)) ||
  ((n < 0) != (nw < 0))

def get4 (a : Array Nat) (i : Nat) : Nat := a.getD i 0

/-- `sc_predict`: weighted prediction from the four subpredictors and
    neighbour error state. -/
def scPredict (sc : SCPred) (n nw ne w nn : Int) : SCResult :=
  let teW := sc.trueErrW
  let teNw := sc.trueErrNw
  let teN := sc.trueErrN
  let teNe := sc.trueErrNe
  let w3 := w * 8
  if teW == 0 && teN == 0 && teNw == 0 && teNe == 0 &&
      n == w && nw == w && ne == w && (sc.defaultWp || nn == n) then
    { prediction := w3, maxError := 0,
      subpred := Array.replicate 4 w3 }
  else
    let es0 := u32Add (u32Add (get4 sc.subpredErrNwWw 0)
      (get4 sc.subpredErrNW 0)) (get4 sc.subpredErrNe 0)
    let es1 := u32Add (u32Add (get4 sc.subpredErrNwWw 1)
      (get4 sc.subpredErrNW 1)) (get4 sc.subpredErrNe 1)
    let es2 := u32Add (u32Add (get4 sc.subpredErrNwWw 2)
      (get4 sc.subpredErrNW 2)) (get4 sc.subpredErrNe 2)
    let es3 := u32Add (u32Add (get4 sc.subpredErrNwWw 3)
      (get4 sc.subpredErrNW 3)) (get4 sc.subpredErrNe 3)
    let wt0Raw := scWeightOne es0 (if sc.defaultWp then 13 else sc.wp.w0)
    let wt1Raw := scWeightOne es1 (if sc.defaultWp then 12 else sc.wp.w1)
    let wt2Raw := scWeightOne es2 (if sc.defaultWp then 12 else sc.wp.w2)
    let wt3Raw := scWeightOne es3 (if sc.defaultWp then 12 else sc.wp.w3)
    let sum0 := u32Add (u32Add wt0Raw wt1Raw) (u32Add wt2Raw wt3Raw)
    let v := sum0 / 16
    let logWeight := if v > 1 then Nat.log2 v else 0
    let wt0 := ushr wt0Raw logWeight
    let wt1 := ushr wt1Raw logWeight
    let wt2 := ushr wt2Raw logWeight
    let wt3 := ushr wt3Raw logWeight
    let sumWeights := u32Add (u32Add wt0 wt1) (u32Add wt2 wt3)
    let n3 := n * 8
    let nw3 := nw * 8
    let ne3 := ne * 8
    let w3s := w * 8
    let nn3 := nn * 8
    let sp0 := w3s + ne3 - n3
    let (sp1, sp2, sp3) :=
      if sc.defaultWp then
        (n3 - ashr ((teW + teN + teNe) * 16) 5,
         w3s - ashr ((teW + teN + teNw) * 10) 5,
         n3 - ashr ((teNw + teN + teNe) * 7) 5)
      else
        let p1 := (sc.wp.p1 : Int)
        let p2 := (sc.wp.p2 : Int)
        let p3a := (sc.wp.p3a : Int)
        let p3b := (sc.wp.p3b : Int)
        let p3c := (sc.wp.p3c : Int)
        let p3d := (sc.wp.p3d : Int)
        let p3e := (sc.wp.p3e : Int)
        (n3 - ashr ((teW + teN + teNe) * p1) 5,
         w3s - ashr ((teW + teN + teNw) * p2) 5,
         n3 - ashr (teNw * p3a + teN * p3b + teNe * p3c +
                    (nn3 - n3) * p3d + (nw3 - w3s) * p3e) 5)
    let s0 := ((sumWeights : Int) / 2) - 1
    let s1 := s0 + sp0 * (wt0 : Int)
    let s2 := s1 + sp1 * (wt1 : Int)
    let s3 := s2 + sp2 * (wt2 : Int)
    let s := s3 + sp3 * (wt3 : Int)
    let dlIdx := if sumWeights > 64 then 64 else sumWeights
    let pred0 := ashr (s * (divLookup.getD dlIdx 0 : Int)) 24
    let pred :=
      if scXorNonPos teN teW teNw then
        let lo0 := if n3 < w3s then n3 else w3s
        let hi0 := if n3 > w3s then n3 else w3s
        let lo := if ne3 < lo0 then ne3 else lo0
        let hi := if ne3 > hi0 then ne3 else hi0
        if pred0 < lo then lo else if pred0 > hi then hi else pred0
      else pred0
    let maxErr :=
      let step (maxE x : Int) : Int :=
        let a := if x < 0 then -x else x
        let b := if maxE < 0 then -maxE else maxE
        if a > b then x else maxE
      step (step (step teW teN) teNw) teNe
    { prediction := pred, maxError := maxErr
      subpred := #[sp0, sp1, sp2, sp3] }

def subpredAt (r : SCResult) (i : Nat) : Int := r.subpred.getD i 0

/-- `sc_record`: update error rows and state after decoding `sample`. -/
def scRecord (sc : SCPred) (res : SCResult) (sample : Int) : SCPred :=
  let s := sample * 8
  let trueErr := res.prediction - s
  let subErr := Array.ofFn (n := 4) fun i : Fin 4 =>
    let sp := subpredAt res i.val
    let d0 := sp - s
    let d := if d0 < 0 then -d0 else d0
    toU32 (ashr (d + 3) 3)
  let x := sc.x
  let nextX := x + 1
  let trueErrRow := sc.trueErrRow.set! x (toI32 trueErr)
  let subpredErrRow0 := sc.subpredErrRow.set! (x * 4 + 0) (subErr.getD 0 0)
  let subpredErrRow1 := subpredErrRow0.set! (x * 4 + 1) (subErr.getD 1 0)
  let subpredErrRow2 := subpredErrRow1.set! (x * 4 + 2) (subErr.getD 2 0)
  let subpredErrRow := subpredErrRow2.set! (x * 4 + 3) (subErr.getD 3 0)
  if nextX >= sc.width then
    let teN := trueErrRow.getD 0 0
    let subNW := Array.ofFn (n := 4) fun i : Fin 4 =>
      subpredErrRow.getD i.val 0
    let subNwWw := Array.ofFn (n := 4) fun i : Fin 4 =>
      subNW.getD i.val 0
    let (teNe, subNe) :=
      if sc.width <= 1 then
        (teN, Array.ofFn (n := 4) fun i : Fin 4 => subNW.getD i.val 0)
      else
        (trueErrRow.getD 1 0,
         Array.ofFn (n := 4) fun i : Fin 4 =>
           subpredErrRow.getD (4 + i.val) 0)
    { sc with x := 0, y := sc.y + 1, trueErrRow, subpredErrRow,
              trueErrW := 0, trueErrN := teN, trueErrNw := teN,
              trueErrNe := teNe, subpredErrNwWw := subNwWw,
              subpredErrNW := subNW, subpredErrNe := subNe }
  else
    let subNwWw := Array.ofFn (n := 4) fun i : Fin 4 =>
      sc.subpredErrNW.getD i.val 0
    let subNW := Array.ofFn (n := 4) fun i : Fin 4 =>
      u32Add (sc.subpredErrNe.getD i.val 0) (subErr.getD i.val 0)
    let teN := sc.trueErrNe
    let (teNe, subNe) :=
      if nextX + 1 >= sc.width then
        (teN, Array.ofFn (n := 4) fun i : Fin 4 => subNW.getD i.val 0)
      else if sc.y != 0 then
        (trueErrRow.getD (nextX + 1) 0,
         Array.ofFn (n := 4) fun i : Fin 4 =>
           subpredErrRow.getD ((nextX + 1) * 4 + i.val) 0)
      else
        (sc.trueErrNe, sc.subpredErrNe)
    { sc with x := nextX, trueErrRow, subpredErrRow,
              trueErrW := toI32 trueErr, trueErrNw := sc.trueErrN,
              trueErrN := teN, trueErrNe := teNe,
              subpredErrNwWw := subNwWw, subpredErrNW := subNW,
              subpredErrNe := subNe }

/-- Weighted-mode predictor state pairing `PredState` with `SCPred`. -/
structure WeightedState where
  ps : PredState
  sc : SCPred
  deriving Repr

def weightedReset (width : Nat) (wp : WpHeader) : WeightedState :=
  { ps := predReset width, sc := scReset width wp }

def weightedProps (ws : WeightedState) : SCResult :=
  scPredict ws.sc ws.ps.n ws.ps.nw (predNE ws.ps) ws.ps.w (predNN ws.ps)

def weightedPredict (ws : WeightedState) (predictor : Nat) : Int :=
  let res := weightedProps ws
  predictSample ws.ps predictor res.prediction

def weightedRecord (ws : WeightedState) (sample : Int) : WeightedState :=
  let res := weightedProps ws
  { ps := predRecord ws.ps sample, sc := scRecord ws.sc res sample }

theorem scWeightOne_zero_one : scWeightOne 0 1 = 16777220 := by decide

end Exr.JxlWeighted
