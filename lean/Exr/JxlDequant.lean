/-
  TinyEXR - verified JPEG XL VarDCT dequantization kernel model.

  Ports `nj_dequant_varblock` (integer coefficient bit patterns to binary32
  samples through the dequant matrix, quant bias and global scale).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlEpf

namespace Exr.JxlDequant

open Exr Exr.JxlVarDct

/-- `nj_dequant_varblock` in binary32. `matrix` is the already-selected
    dequant matrix (`matrix` or `matrix_tr` for the transform's channel). -/
def dequantVarblock (coeff0 : Array Nat) (stride tr hfMul : Nat)
    (globalScale : Nat) (matrix : Array Float32)
    (qmScale quantBias quantBiasNumerator : Float32) : Array Nat :=
  let (bw, bh) := (trSelectSize tr).getD (1, 1)
  let w := bw * 8
  let h := bh * 8
  let mul : Float32 := 65536.0 / (Float32.ofNat globalScale * Float32.ofNat hfMul) * qmScale
  (List.range h).foldl (fun coeff y =>
    (List.range w).foldl (fun coeff x =>
      let ubits := coeff.getD (y * stride + x) 0
      let qnInt : Int := if ubits < 2147483648 then (ubits : Int) else (ubits : Int) - 4294967296
      let v0 := Float32.ofInt qnInt
      let v1 := if v0.abs ≤ 1.0 then v0 * quantBias else v0 - quantBiasNumerator / v0
      let v2 := v1 * (matrix.getD (y * w + x) 0)
      coeff.set! (y * stride + x) (Float32.toBits (v2 * mul)).toNat) coeff) coeff0

end Exr.JxlDequant
