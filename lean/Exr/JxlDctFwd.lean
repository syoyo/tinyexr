/-
  TinyEXR - verified JPEG XL forward DCT and LF varblock fill models.

  Ports the forward (`inverse = 0`) branches of `dct_1d`/`dct_2d_rows` plus
  `nj_fill_varblock_lf` and `nj_scale_f` from `nanojpxl_dct.c` /
  `nanojpxl_vardct.c` to Lean `Float32`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlDct

namespace Exr.JxlDctFwd

open Exr Exr.JxlDct Exr.JxlVarDct Exr.JxlEntropy

/-- Forward 4-point DCT (`dct4(..., inverse = 0)`). -/
def dct4FwdArr (io : Array Float32) : Array Float32 :=
  let sec0 : Float32 := 0.5411961
  let sec1 : Float32 := 1.306563
  let sqrt2 : Float32 := 1.4142135623730951
  let x0 := io.getD 0 0
  let x1 := io.getD 1 0
  let x2 := io.getD 2 0
  let x3 := io.getD 3 0
  let sum03 := x0 + x3
  let sum12 := x1 + x2
  let tmp0 := (x0 - x3) * sec0
  let tmp1 := (x1 - x2) * sec1
  let out0 := (tmp0 + tmp1) / 4.0
  let out1 := (tmp0 - tmp1) / 4.0
  #[(sum03 + sum12) / 4.0, out0 * sqrt2 + out1, (sum03 - sum12) / 4.0, out1]

def secHalf8 : Array Float32 := #[0.5097955791041592, 0.6013448869350453,
  0.8999762231364156, 2.5629154477415055]

/-- Forward 8-point 1D DCT (`dct_1d(io, 8, scratch, 0)`). -/
def dct1d8Fwd (io : Array Float32) : Array Float32 :=
  let sqrt2 : Float32 := 1.4142135623730951
  let in0 := ((List.range 4).map fun i => (io.getD i 0 + io.getD (7 - i) 0) / 2.0).toArray
  let in1 := ((List.range 4).map fun i =>
    (io.getD i 0 - io.getD (7 - i) 0) * secHalf8.getD i 0 / 2.0).toArray
  let out0 := dct4FwdArr in0
  let out1 := dct4FwdArr in1
  let io := (List.range 4).foldl (fun io i => io.set! (i * 2) (out0.getD i 0)) io
  let out1 := out1.set! 0 (out1.getD 0 0 * sqrt2)
  let io := (List.range 3).foldl (fun io i =>
    io.set! (i * 2 + 1) (out1.getD i 0 + out1.getD (i + 1) 0)) io
  io.set! 7 (out1.getD 3 0)

/-- Forward `dct_1d` for any size (binary32), fuel-bounded like `dct1dInvFuel`. -/
def dct1dFwdFuel (fuel : Nat) (n : Nat) (io : Array Float32) : Array Float32 :=
  match fuel with
  | 0 => io
  | f + 1 =>
    if n ≤ 1 then io
    else if n == 2 then
      #[(io.getD 0 0 + io.getD 1 0) / 2.0, (io.getD 0 0 - io.getD 1 0) / 2.0]
    else if n == 4 then dct4FwdArr io
    else if n == 8 then dct1d8Fwd io
    else
      let half := n / 2
      let sec := secHalfBig.drop (half - 8)
      let in0 := ((List.range half).map fun i => (io.getD i 0 + io.getD (n - i - 1) 0) / 2.0).toArray
      let in1 := ((List.range half).map fun i => (io.getD i 0 - io.getD (n - i - 1) 0) / 2.0).toArray
      let in1 := (List.range half).foldl (fun a i => a.set! i (a.getD i 0 * sec.getD i 0)) in1
      let r0 := dct1dFwdFuel f half in0
      let r1 := dct1dFwdFuel f half in1
      let r1 := r1.set! 0 (r1.getD 0 0 * 1.4142135623730951)
      let r1 := (List.range (half - 1)).foldl (fun a i =>
        a.set! i (a.getD i 0 + a.getD (i + 1) 0)) r1
      let io := (List.range half).foldl (fun io i => io.set! (i * 2) (r0.getD i 0)) io
      (List.range half).foldl (fun io i => io.set! (i * 2 + 1) (r1.getD i 0)) io

def dct1dFwd (n : Nat) (io : Array Float32) : Array Float32 := dct1dFwdFuel 9 n io

/-- Forward `dct_2d_rows` (binary32, `inverse = 0`, `mul = 0.5`). -/
def dct2dRowsFwd (data0 : Array Float32) (stride w h nzRows : Nat) : Array Float32 :=
  if w * h ≤ 1 then data0
  else if w == 2 && h == 1 then
    let v0 := data0.getD 0 0
    let v1 := data0.getD 1 0
    (data0.set! 0 ((v0 + v1) * 0.5)).set! 1 ((v0 - v1) * 0.5)
  else if w == 1 && h == 2 then
    let v0 := data0.getD 0 0
    let v1 := data0.getD stride 0
    (data0.set! 0 ((v0 + v1) * 0.5)).set! stride ((v0 - v1) * 0.5)
  else if w == 2 && h == 2 then
    let v00 := data0.getD 0 0
    let v01 := data0.getD 1 0
    let v10 := data0.getD stride 0
    let v11 := data0.getD (stride + 1) 0
    ((data0.set! 0 ((v00 + v01 + v10 + v11) * 0.5 * 0.5)).set! 1 ((v00 - v01 + v10 - v11) * 0.5 * 0.5)
      |>.set! stride ((v00 + v01 - v10 - v11) * 0.5 * 0.5))
      |>.set! (stride + 1) ((v00 - v01 - v10 + v11) * 0.5 * 0.5)
  else if h == 1 then
    let row := dct1dFwd w ((List.range w).map fun x => data0.getD x 0).toArray
    (List.range w).foldl (fun d x => d.set! x (row.getD x 0)) data0
  else if w == 1 then
    let col := dct1dFwd h ((List.range h).map fun y => data0.getD (y * stride) 0).toArray
    (List.range h).foldl (fun d y => d.set! (y * stride) (col.getD y 0)) data0
  else if h == 2 then
    let d1 := (List.range w).foldl (fun d x =>
      let v0 := d.getD x 0
      let v1 := d.getD (stride + x) 0
      (d.set! x ((v0 + v1) * 0.5)).set! (stride + x) ((v0 - v1) * 0.5)) data0
    let row0 := dct1dFwd w ((List.range w).map fun x => d1.getD x 0).toArray
    let row1 := dct1dFwd w ((List.range w).map fun x => d1.getD (stride + x) 0).toArray
    (List.range w).foldl (fun d x =>
      (d.set! x (row0.getD x 0)).set! (stride + x) (row1.getD x 0)) d1
  else
    let d1 := (List.range h).foldl (fun d y =>
      if y < nzRows then
        let row := dct1dFwd w ((List.range w).map fun x => d.getD (y * stride + x) 0).toArray
        (List.range w).foldl (fun d x => d.set! (y * stride + x) (row.getD x 0)) d
      else d) data0
    (List.range w).foldl (fun d x =>
      let col := dct1dFwd h ((List.range h).map fun y => d.getD (y * stride + x) 0).toArray
      (List.range h).foldl (fun d y => d.set! (y * stride + x) (col.getD y 0)) d) d1

def dct2dFwd (data0 : Array Float32) (stride w h : Nat) : Array Float32 :=
  dct2dRowsFwd data0 stride w h h

def scaleFTbl : Array Float32 := #[1.0, 0.9996047255830407, 0.9984194528776054,
  0.9964458326264695, 0.9936866130906366, 0.9901456355893141, 0.9858278282666936,
  0.9807391980963174, 0.9748868211368796, 0.9682788310563117, 0.9609244059440204,
  0.9528337534340876, 0.9440180941651672, 0.9344896436056892, 0.9242615922757944,
  0.9133480844001980, 0.9017641950288744, 0.8895259056651056, 0.8766500784429904,
  0.8631544288990163, 0.8490574973847023, 0.8343786191696513, 0.8191378932865928,
  0.8033561501721485, 0.7870549181591013, 0.7702563888779096, 0.7529833816270532,
  0.7352593067735488, 0.7171081282466044, 0.6985543251889097, 0.6796228528314652,
  0.6603391026591464]

def scaleF (c logb : Nat) : Float32 := scaleFTbl.getD ((c <<< logb) &&& 31) 0

/-- `nj_fill_varblock_lf`: DC fill from the LF image, forward DCT for multi-block
    varblocks, then the per-frequency rescale. -/
def fillVarblockLf (coeff0 : Array Float32) (stride tr : Nat) (lf : Array Float32)
    (lfStride lfX lfY : Nat) : Array Float32 :=
  let (bw, bh) := (trSelectSize tr).getD (1, 1)
  if bw == 1 && bh == 1 then
    coeff0.set! 0 (lf.getD (lfY * lfStride + lfX) 0)
  else
    let coeff := (List.range bh).foldl (fun coeff y =>
      (List.range bw).foldl (fun coeff x =>
        coeff.set! (y * stride + x) (lf.getD ((lfY + y) * lfStride + (lfX + x)) 0)) coeff) coeff0
    let logbw := bitlen bw - 1
    let logbh := bitlen bh - 1
    let coeff := dct2dFwd coeff stride bw bh
    (List.range bh).foldl (fun coeff y =>
      (List.range bw).foldl (fun coeff x =>
        coeff.set! (y * stride + x) (coeff.getD (y * stride + x) 0 /
          (scaleF y (5 - logbh) * scaleF x (5 - logbw)))) coeff) coeff

end Exr.JxlDctFwd
