/-
  TinyEXR - verified JPEG XL chroma-from-luma (CFL) kernel models.

  Ports `nj_cfl_lf` and `nj_cfl_hf` from `nanojpxl_vardct.c` to Lean
  `Float32`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlDequant

namespace Exr.JxlCfl

open Exr

/-- `nj_cfl_lf` in binary32. -/
def cflLf (planes0 : Array (Array Float32)) (w h stride : Nat)
    (baseX baseB : Float32) (xFactorLf bFactorLf : Int)
    (colourFactor : Nat) : Array (Array Float32) :=
  let kx := baseX + Float32.ofInt (xFactorLf - 128) / Float32.ofNat colourFactor
  let kb := baseB + Float32.ofInt (bFactorLf - 128) / Float32.ofNat colourFactor
  (List.range h).foldl (fun pl j =>
    (List.range w).foldl (fun pl i =>
      let ry := (pl.getD 1 #[]).getD (j * stride + i) 0
      let rx := (pl.getD 0 #[]).getD (j * stride + i) 0
      let rb := (pl.getD 2 #[]).getD (j * stride + i) 0
      let pl := pl.set! 0 ((pl.getD 0 #[]).set! (j * stride + i) (rx + kx * ry))
      pl.set! 2 ((pl.getD 2 #[]).set! (j * stride + i) (rb + kb * ry))) pl) planes0

/-- `nj_cfl_hf` in binary32. -/
def cflHf (planes0 : Array (Array Float32)) (stride gw gh : Nat)
    (xFromY bFromY : Array Int) (cflStride : Nat) (baseX baseB : Float32)
    (colourFactor : Nat) (skipX : Bool) : Array (Array Float32) :=
  (List.range gh).foldl (fun pl y =>
    (List.range ((gw + 63) / 64)).foldl (fun pl x0i =>
      let x0 := x0i * 64
      let xe := min (x0 + 64) gw
      let xr := xFromY.getD ((y / 64) * cflStride + x0i) 0
      let br := bFromY.getD ((y / 64) * cflStride + x0i) 0
      let kx := baseX + Float32.ofInt xr / Float32.ofNat colourFactor
      let kb := baseB + Float32.ofInt br / Float32.ofNat colourFactor
      (List.range (xe - x0)).foldl (fun pl xi =>
        let x := x0 + xi
        let ry := (pl.getD 1 #[]).getD (y * stride + x) 0
        let rx := (pl.getD 0 #[]).getD (y * stride + x) 0
        let rb := (pl.getD 2 #[]).getD (y * stride + x) 0
        let pl := if skipX then pl
          else pl.set! 0 ((pl.getD 0 #[]).set! (y * stride + x) (rx + kx * ry))
        pl.set! 2 ((pl.getD 2 #[]).set! (y * stride + x) (rb + kb * ry))) pl) pl) planes0

end Exr.JxlCfl
