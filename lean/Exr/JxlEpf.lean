/-
  TinyEXR - verified JPEG XL EPF (edge-preserving filter) pass model.

  Ports the scalar `epf_pass_impl` from `deps/nanojpxl/src/nanojpxl_filter.c`
  to Lean `Float32`, including the mirroring slow path and the gray-channel
  fusion, so the C and Lean arithmetic can be compared bit-exactly.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlDct

namespace Exr.JxlEpf

open Exr Exr.JxlDct

/-- `nj_mirror`: reflect `offset` into `[0, len)`. -/
def mirror (offset : Int) (len : Nat) : Nat :=
  if len = 0 then 0 else
    let p := offset % (2 * (len : Int))
    if p < (len : Int) then p.toNat else (2 * (len : Int) - 1 - p).toNat

theorem mirror_lt (offset : Int) (len : Nat) (hlen : 0 < len) :
    mirror offset len < len := by
  unfold mirror
  have hlen0 : len ≠ 0 := by omega
  simp only [hlen0, ↓reduceIte]
  have hpos : (0 : Int) < 2 * (len : Int) := by
    have : (0 : Int) < (len : Int) := by exact_mod_cast hlen
    omega
  have h1 : 0 ≤ offset % (2 * (len : Int)) := Int.emod_nonneg _ (by omega)
  have h2 : offset % (2 * (len : Int)) < 2 * (len : Int) := Int.emod_lt_of_pos _ hpos
  split <;> omega

/-- Three-channel sample plane with an optional ring bias. -/
structure FPlane where
  p : Array (Array Float32)
  bias : Nat := 0
  deriving Repr

def FPlane.get (pl : FPlane) (c : Nat) (i : Int) : Float32 :=
  let j := i - (pl.bias : Int)
  if 0 ≤ j then (pl.p.getD c #[]).getD j.toNat 0 else 0

def FPlane.set (pl : FPlane) (c : Nat) (i : Int) (v : Float32) : FPlane :=
  let j := i - (pl.bias : Int)
  if 0 ≤ j then
    { pl with p := pl.p.set! c ((pl.p.getD c #[]).set! j.toNat v) }
  else pl

structure EpfFilter where
  pass0SigmaScale : Float32
  pass2SigmaScale : Float32
  borderSadMul : Float32
  channelScale : Array Float32

def epfKernel2 : Array (Int × Int) :=
  #[(0, -2), (-1, -1), (0, -1), (1, -1), (-2, 0), (-1, 0), (1, 0), (2, 0),
    (-1, 1), (0, 1), (1, 1), (0, 2)]

def epfKernel1 : Array (Int × Int) := #[(0, -1), (0, 1), (-1, 0), (1, 0)]

def epfDist0 : Array (Int × Int) := #[(0, -1), (1, 0), (0, 0), (-1, 0), (0, 1)]
def epfDist1 : Array (Int × Int) := #[(0, -1), (0, 0), (0, 1), (-1, 0), (1, 0)]
def epfDist2 : Array (Int × Int) := #[(0, 0)]

/-- `epf_pass_impl` (binary32), one row range of one pass. -/
def epfPassImpl (inp out : FPlane) (w h stride sigmaStride : Nat)
    (sigma : Array Float32) (epf : EpfFilter) (step : Nat)
    (copyMap : Array Nat) (copyStride : Nat) (yBegin yEnd gray : Nat) : FPlane := Id.run do
  let (kernel, distOff, stepMul, pad) :=
    if step == 0 then (epfKernel2, epfDist0, epf.pass0SigmaScale, 3)
    else if step == 1 then (epfKernel1, epfDist1, 1.0, 2)
    else (epfKernel1, epfDist2, epf.pass2SigmaScale, 1)
  let nkernel := kernel.size
  let ndist := distOff.size
  let nch := if gray == 1 then 1 else 3
  let borderMul := stepMul * epf.borderSadMul
  let cscale := epf.channelScale
  let doff : Array Int := ((List.range ndist).map fun d =>
    (distOff.getD d (0, 0)).2 * (stride : Int) + (distOff.getD d (0, 0)).1).toArray
  let koff : Array Int := ((List.range nkernel).map fun k =>
    (kernel.getD k (0, 0)).2 * (stride : Int) + (kernel.getD k (0, 0)).1).toArray
  let mut out := out
  for y in [yBegin:yEnd] do
    let isYB := ((y + 1) &&& 6) == 0
    let yInside := pad ≤ y && y + pad < h
    let mut x := 0
    while x < w do
      let sigmaVal := sigma.getD ((y / 8) * sigmaStride + x / 8) 0
      if sigmaVal == 0.0 then
        if copyMap.getD ((y / 8) * copyStride + x / 8) 0 != 0 then
          for c in [0:nch] do
            out := out.set c (((y * stride + x) : Int))
              (inp.get c (((y * stride + x) : Int)))
        x := x + 1
      else
        let sm := if isYB || (x &&& 7) == 0 || (x &&& 7) == 7 then borderMul else stepMul
        let negInvSigma := sigmaVal * sm
        let mut dist : Array Float32 := Array.replicate 12 0
        let mut soff : Array Int := Array.replicate 12 0
        if yInside && pad ≤ x && x + pad < w then
          for k in [0:nkernel] do
            soff := soff.set! k ((y * stride + x : Int) + koff.getD k 0)
          for c in [0:nch] do
            let cs := cscale.getD c 0
            let cen : Array Float32 := ((List.range ndist).map fun d =>
              inp.get c ((y * stride + x : Int) + doff.getD d 0)).toArray
            for k in [0:nkernel] do
              let mut acc : Float32 := 0.0
              for d in [0:ndist] do
                acc := acc + (inp.get c ((y * stride + x : Int) + koff.getD k 0 + doff.getD d 0)
                  - cen.getD d 0).abs
              dist := dist.set! k (dist.getD k 0 + cs * acc)
              if gray == 1 then
                dist := dist.set! k (dist.getD k 0 + cscale.getD 1 0 * acc)
                dist := dist.set! k (dist.getD k 0 + cscale.getD 2 0 * acc)
        else
          let bo : Array Int := ((List.range ndist).map fun d =>
            (((mirror ((y : Int) + (distOff.getD d (0, 0)).2) h) * stride +
              mirror ((x : Int) + (distOff.getD d (0, 0)).1) w : Nat) : Int)).toArray
          let mut ao : Array (Array Int) := Array.replicate 12 (Array.replicate 5 0)
          for k in [0:nkernel] do
            let kx := (x : Int) + (kernel.getD k (0, 0)).1
            let ky := (y : Int) + (kernel.getD k (0, 0)).2
            for d in [0:ndist] do
              let ax := mirror (kx + (distOff.getD d (0, 0)).1) w
              let ay := mirror (ky + (distOff.getD d (0, 0)).2) h
              ao := ao.set! k ((ao.getD k #[]).set! d ((ay * stride + ax : Nat) : Int))
            soff := soff.set! k ((mirror ky h * stride + mirror kx w : Nat) : Int)
          for c in [0:nch] do
            let cs := cscale.getD c 0
            let cen : Array Float32 := ((List.range ndist).map fun d =>
              inp.get c (bo.getD d 0)).toArray
            for k in [0:nkernel] do
              let mut acc : Float32 := 0.0
              for d in [0:ndist] do
                acc := acc + (inp.get c ((ao.getD k #[]).getD d 0) - cen.getD d 0).abs
              dist := dist.set! k (dist.getD k 0 + cs * acc)
              if gray == 1 then
                dist := dist.set! k (dist.getD k 0 + cscale.getD 1 0 * acc)
                dist := dist.set! k (dist.getD k 0 + cscale.getD 2 0 * acc)
        let mut sum : Array Float32 := ((List.range 3).map fun c =>
          inp.get c ((y * stride + x : Int))).toArray
        let mut sumWeights : Float32 := 1.0
        for k in [0:nkernel] do
          let mut weight := 1.0 + dist.getD k 0 * negInvSigma
          if weight < 0.0 then weight := 0.0
          sumWeights := sumWeights + weight
          for c in [0:nch] do
            sum := sum.set! c (sum.getD c 0 + weight * inp.get c (soff.getD k 0))
        let invW := 1.0 / sumWeights
        for c in [0:nch] do
          out := out.set c (((y * stride + x) : Int)) (sum.getD c 0 * invW)
        x := x + 1
  return out

structure Ring where
  p : FPlane
  base : Nat
  keep : Nat
  nch : Nat
  deriving Repr

def ringRows : Nat := 48

def ringInit (stride keep nch : Nat) : Ring :=
  { p := { p := ((List.range nch).map fun _ => Array.replicate (stride * (ringRows + 1)) 0).toArray,
           bias := 0 },
    base := 0, keep := keep, nch := nch }

def ringAdvance (r : Ring) (y : Nat) (stride : Nat) : Ring :=
  if y - r.base < ringRows then r
  else
    let srcOff := (ringRows - r.keep) * stride
    let n := r.keep * stride
    { r with
      p := { p := ((List.range r.nch).foldl (fun acc c =>
            let b := acc.getD c #[]
            acc.set! c ((List.range n).foldl (fun b i => b.set! i (b.getD (srcOff + i) 0)) b)) r.p.p),
             bias := (y - r.keep) * stride },
      base := y - r.keep }

def epfCopyActiveRow (dst src : FPlane) (nch w y stride sigmaStride : Nat)
    (sigma : Array Float32) : FPlane := Id.run do
  let bw := (w + 7) / 8
  let row := y * stride
  let mut dst := dst
  for x in [0:bw] do
    if sigma.getD ((y / 8) * sigmaStride + x) 0 != 0.0 then
      let n := min 8 (w - x * 8)
      for c in [0:nch] do
        for i in [0:n] do
          dst := dst.set c ((row + x * 8 + i : Nat) : Int)
            (src.get c ((row + x * 8 + i : Nat) : Int))
  return dst

def applyEpf (plane0 : FPlane) (gray : Nat) (w h stride : Nat)
    (sigma : Array Float32) (sigmaStride : Nat) (epf : EpfFilter)
    (enabled : Bool) (iters : Nat) : Option FPlane := Id.run do
  if !enabled || w == 0 || h == 0 then return some plane0
  let nch := if gray == 1 then 1 else 3
  let bw := (w + 7) / 8
  let bh := (h + 7) / 8
  let stepPad : Array Nat := #[3, 2, 1]
  let mut steps : Array Nat := #[]
  if iters == 3 then steps := steps.push 0
  steps := steps.push 1
  if iters ≥ 2 then steps := steps.push 2
  let nsteps := steps.size
  let mut copyMap : Array Nat := Array.replicate ((bh + 1) * bw) 0
  for y in [0:bh] do
    for x in [0:bw] do
      let y0 := if y > 0 then y - 1 else 0
      let y1 := min (y + 1) (bh - 1)
      let x0 := if x > 0 then x - 1 else 0
      let x1 := min (x + 1) (bw - 1)
      let mut found := false
      for yy in [y0:y1 + 1] do
        if !found then
          for xx in [x0:x1 + 1] do
            if sigma.getD (yy * sigmaStride + xx) 0 != 0.0 then found := true
      if found then copyMap := copyMap.set! ((y + 1) * bw + x) 1
  let mut lag : Array Nat := Array.replicate 4 0
  for i in [1:nsteps] do
    lag := lag.set! i (lag.getD (i - 1) 0 +
      max (stepPad.getD (steps.getD (i - 1) 0) 0) (stepPad.getD (steps.getD i 0) 0))
  lag := lag.set! nsteps (lag.getD (nsteps - 1) 0 + stepPad.getD (steps.getD (nsteps - 1) 0) 0)
  let tEnd := h + lag.getD nsteps 0
  let mut ringA := ringInit stride 6 nch
  let mut ringB := ringInit stride 3 nch
  let mut plane := plane0
  for t in [0:tEnd] do
    for i in [0:nsteps] do
      let y := t - lag.getD i 0
      let toPlane := i % 2 != 0
      let last := i + 1 == nsteps
      if !(t < lag.getD i 0 || y ≥ h) then
        if toPlane then
          plane := epfPassImpl ringA.p plane w h stride sigmaStride sigma epf
            (steps.getD i 0) copyMap 0 y (y + 1) gray
        else if last then
          ringB := ringAdvance ringB y stride
          let np := epfPassImpl plane ringB.p w h stride sigmaStride sigma epf
            (steps.getD i 0) copyMap 0 y (y + 1) gray
          ringB := { ringB with p := np }
        else
          ringA := ringAdvance ringA y stride
          let np := epfPassImpl plane ringA.p w h stride sigmaStride sigma epf
            (steps.getD i 0) (copyMap.extract bw copyMap.size) bw y (y + 1) gray
          ringA := { ringA with p := np }
    if nsteps % 2 == 1 && t ≥ lag.getD nsteps 0 && t - lag.getD nsteps 0 < h then
      plane := epfCopyActiveRow plane ringB.p nch w (t - lag.getD nsteps 0) stride sigmaStride sigma
  return some plane

end Exr.JxlEpf
