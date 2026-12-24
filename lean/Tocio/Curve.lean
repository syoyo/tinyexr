/-
  TinyEXR - Lean 4 formalization of the tocio curve op (`TOC_OP_CURVE`,
  evaluated in `sandbox/tocio/src/toc_grading.c`), which the OpenColorIO grading
  tone, RGB curve and hue curve transforms lower to.

  A curve is `n` segments `{x0, A, B, C}` for `y = (A t + B) t + C`, `t = x - x0`,
  then the x where the last one ends; past either end it goes on as a straight
  line. All arithmetic is Float32 in the order of the C code.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.FixedFunc

namespace Tocio

/-- The payload of a curve op. `idx` is its position in the program and is set,
with offsets into the shared table, by `placeCurves` just before emission. -/
structure CurveOp where
  off : List Nat
  n : List Nat
  rev : List Bool
  mode : Nat
  data : List UInt32
  idx : Nat := 0
  deriving Repr, BEq

namespace Cv

def abs (x : Float32) : Float32 := if x < 0.0 then -x else x
def clamp (x lo hi : Float32) : Float32 := fmaxf lo (fminf x hi)

/-- The floats of an op. -/
abbrev Tab := Array Float32
def Tab.at (d : Tab) (i : Nat) : Float32 := d.getD i 0.0

/-- `cv_seg`. -/
def seg (d : Tab) (i : Nat) (t : Float32) : Float32 :=
  (d.at (i + 1) * t + d.at (i + 2)) * t + d.at (i + 3)

/-- The first of the `n` segments at `o` that `stop` accepts, or the last. -/
def find (stop : Nat → Bool) (o : Nat) : Nat → Nat
  | 0 => o
  | 1 => o
  | n + 1 => if stop o then o else find stop (o + 4) n

/-- `cv_fwd`. -/
def fwd (d : Tab) (o n : Nat) (x none : Float32) : Float32 :=
  if n == 0 then none else
  let m := o + 4 * n
  if x <= d.at o then (x - d.at o) * d.at (o + 2) + d.at (o + 3)
  else if x >= d.at m then
    let t := d.at m - d.at (m - 4)
    (x - d.at m) * (2.0 * d.at (m - 3) * t + d.at (m - 2)) + seg d (m - 4) t
  else
    let i := find (fun i => x < d.at (i + 4)) o n
    seg d i (x - d.at i)

/-- `cv_solve`: segment `i` with `add * x` added to it, solved for `y`. -/
def solve (d : Tab) (i : Nat) (y add : Float32) : Float32 :=
  let b := d.at (i + 2) + add
  let c := d.at (i + 3) + add * d.at i - y
  let q := b * b - 4.0 * d.at (i + 1) * c
  let q := (if q > 0.0 then sqrtf q else 0.0) + b
  if abs q < 1.0e-5 then (if abs b < 1.0e-5 then d.at i else d.at i - c / b)
  else d.at i - 2.0 * c / q

/-- `cv_rev`: the inverse of a curve that never falls. -/
def rev (d : Tab) (o n : Nat) (y : Float32) : Float32 :=
  if n == 0 then y else
  let m := o + 4 * n
  if y <= d.at (o + 3) then
    let s := d.at (o + 2)
    if abs s < 1.0e-5 then d.at o else (y - d.at (o + 3)) / s + d.at o
  else
    let t := d.at m - d.at (m - 4)
    let e := seg d (m - 4) t
    if y >= e then
      let s := 2.0 * d.at (m - 3) * t + d.at (m - 2)
      if abs s < 1.0e-5 then d.at m else (y - e) / s + d.at m
    else solve d (find (fun i => y < d.at (i + 7)) o n) y 0.0

/-- `cv_hue`: the inverse of `hue ↦ curve hue + add * hue`, where hues wrap at one. -/
def hue (d : Tab) (o n : Nat) (y add : Float32) : Float32 :=
  if n == 0 then y else
  let m := o + 4 * n
  let s := d.at (o + 3) + add * d.at o
  let e := seg d (m - 4) (d.at m - d.at (m - 4)) + add * d.at m
  let y := if y < s then y - floorf (y - s) else if y > e then y + floorf (e - y) else y
  solve d (find (fun i => y < d.at (i + 7) + add * d.at (i + 4)) o n) y add

def llBreak : Float32 := 0.0041318374
def llSlope : Float32 := 363.03461
def llShift : Float32 := 0.00015784985
def llGray : Float32 := 0.17984215

/-- `cv_lin_log`, `cv_log_lin`: the log curve of the linear style. -/
def linLog (x : Float32) : Float32 :=
  if x < llBreak then x * llSlope - 7.0 else log2f ((x - llShift) / llGray)
def logLin (x : Float32) : Float32 :=
  if x < -5.5 then (x + 7.0) / llSlope else exp2f x * llGray + llShift

/-- `hue_fwd` and `hue_rev`, on hue, saturation and luma. -/
def hueApply (op : CurveOp) (d : Tab) (inv : Bool) (h s l : Float32) :
    Float32 × Float32 × Float32 :=
  let lin := op.mode == 2
  let cv (c : Nat) (x none : Float32) : Float32 := fwd d (op.off.getD c 0) (op.n.getD c 0) x none
  let gain (c : Nat) (x : Float32) : Float32 := fmaxf 0.0 (cv c x 1.0)
  if !inv then
    let hs := gain 1 h
    let hl := gain 2 h
    let h := cv 0 h h
    let s := fmaxf 0.0 (cv 4 s s)
    let l := if lin then linLog l else l
    let ls := gain 3 l
    let s := s * (ls * hs)
    let sl := gain 6 s
    let l := cv 5 l l
    let l := if lin then logLin l else l
    let hl := 1.0 - (1.0 - hl) * fminf s 1.0
    let l := if lin then l * hl * sl else l + (hl + sl - 2.0) * 0.1
    let h := h - floorf h
    (h + cv 7 h 0.0, s, l)
  else
    let h := hue d (op.off.getD 7 0) (op.n.getD 7 0) h 1.0
    let h := hue d (op.off.getD 0 0) (op.n.getD 0 0) h 0.0
    let h := h - floorf h
    let hs := gain 1 h
    let hl := gain 2 h
    let s := fmaxf 0.0 s
    let sl := gain 6 s
    let hl := 1.0 - (1.0 - hl) * fminf s 1.0
    let l := if lin then l / fmaxf 0.01 (hl * sl) else l - (hl + sl - 2.0) * 0.1
    let l := if lin then linLog l else l
    let l := rev d (op.off.getD 5 0) (op.n.getD 5 0) l
    let ls := gain 3 l
    let l := if lin then logLin l else l
    let s := s / fmaxf 0.01 (ls * hs)
    (h, fmaxf 0.0 (rev d (op.off.getD 4 0) (op.n.getD 4 0) s), l)

end Cv

/-- `toc_curve_apply_pixel` on RGB. -/
def applyCurve (op : CurveOp) (r g b : Float32) : Float32 × Float32 × Float32 :=
  let d : Cv.Tab := (op.data.map Float32.ofBits).toArray
  if op.mode != 0 then Cv.hueApply op d (op.rev.getD 0 false) r g b
  else
    let one (c : Nat) (x : Float32) : Float32 :=
      let o := op.off.getD c 0
      let n := op.n.getD c 0
      if op.rev.getD c false then Cv.rev d o n x else Cv.fwd d o n x x
    (one 0 r, one 1 g, one 2 b)

end Tocio
