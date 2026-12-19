/-
  TinyEXR - verified JPEG XL Gaborish filter model.

  Ports `nj_apply_gabor` from `deps/nanojpxl/src/nanojpxl_filter.c` to Lean
  `Float32` with the two-row ring buffer and mirrored/clamped borders.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlEpf

namespace Exr.JxlGabor

open Exr

/-- One output row of `nj_apply_gabor` for a single channel. -/
def gaborRow (pc : Array Float32) (ring : Array Float32) (w rowStart cur rn : Nat)
    (rsRow : Nat → Float32) (w0 w1 gw : Float32) : Array Float32 :=
  let xlo := if w > 1 then 1 else 0
  let xhi := if w > 1 then w - 1 else 0
  let pc := (List.range xlo).foldl (fun pc x =>
    let xm := 0
    let xp := if w > 1 then 1 else 0
    pc.set! (rowStart + x) ((ring.getD (cur + x) 0 +
      (ring.getD (rn + x) 0 + rsRow x + ring.getD (cur + xm) 0 + ring.getD (cur + xp) 0) * w0 +
      (ring.getD (rn + xm) 0 + ring.getD (rn + xp) 0 + rsRow xm + rsRow xp) * w1) * gw)) pc
  let pc := (List.range (xhi - xlo)).foldl (fun pc k =>
    let x := xlo + k
    pc.set! (rowStart + x) ((ring.getD (cur + x) 0 +
      (ring.getD (rn + x) 0 + rsRow x + ring.getD (cur + x - 1) 0 + ring.getD (cur + x + 1) 0) * w0 +
      (ring.getD (rn + x - 1) 0 + ring.getD (rn + x + 1) 0 + rsRow (x - 1) + rsRow (x + 1)) * w1) * gw)) pc
  (List.range (w - xhi)).foldl (fun pc k =>
    let x := xhi + k
    let xm := if x > 0 then x - 1 else 0
    let xp := if x + 1 < w then x + 1 else w - 1
    pc.set! (rowStart + x) ((ring.getD (cur + x) 0 +
      (ring.getD (rn + x) 0 + rsRow x + ring.getD (cur + xm) 0 + ring.getD (cur + xp) 0) * w0 +
      (ring.getD (rn + xm) 0 + ring.getD (rn + xp) 0 + rsRow xm + rsRow xp) * w1) * gw)) pc

/-- `nj_apply_gabor` in binary32 for `nchan` channels of a `w × h` strided plane. -/
def applyGabor (plane0 : Array (Array Float32)) (nchan w h stride : Nat)
    (weights : Array (Array Float32)) : Array (Array Float32) :=
  (List.range nchan).foldl (fun plane c =>
    let pc0 := plane.getD c #[]
    let w0 := (weights.getD c #[]).getD 0 0
    let w1 := (weights.getD c #[]).getD 1 0
    let gw := 1.0 / (1.0 + w0 * 4.0 + w1 * 4.0)
    let (pc, _) := (List.range h).foldl (fun (pc, ring) y =>
      let cur := (y % 2) * w
      let rn := if y > 0 then ((y - 1) % 2) * w else cur
      let rs := (y + 1) * stride
      let ring := (List.range w).foldl (fun ring x =>
        ring.set! (cur + x) (pc.getD (y * stride + x) 0)) ring
      let rsRow : Nat → Float32 := fun i =>
        if y + 1 < h then pc.getD (rs + i) 0 else ring.getD (cur + i) 0
      (gaborRow pc ring w (y * stride) cur rn rsRow w0 w1 gw, ring))
      (pc0, Array.replicate (w * 2) 0)
    plane.set! c pc) plane0

end Exr.JxlGabor
