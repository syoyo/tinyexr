/-
  TinyEXR - executable Float model of the spectral Fourier coefficient
  transform in `exr_spectral_fourier.c`.

  The model ports the piecewise-linear real moments on [-pi, 0], Gauss-Jordan
  basis inversion, sigmoid AC bit curve, normalisation, optional 2x2 box
  subsampling, HALF-level quantisation and inverse reconstruction. It is a
  numerical differential oracle (tolerance-checked against C), not a bit-exact
  IEEE-754 proof. HALF DC storage and trigonometry rounding are documented
  numeric boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Mathlib.Tactic

namespace Exr.SpectralFourierTransform

def pi : Float := 3.14159265358979323846

def f32 (x : Float) : Float := x.toFloat32.toFloat
def absF (x : Float) : Float := if x < 0 then -x else x
def getD (xs : List Float) (i : Nat) : Float := xs.getD i 0

def zipAdd (a b : List Float) : List Float := List.zipWith (· + ·) a b

/-! ## Moments, phases and basis -/

def segmentMoment (p0 s0 p1 s1 : Float) (k : Nat) : Float :=
  if k == 0 then
    let ds := s1 - s0
    let dp := p1 - p0
    ds * (p1 + p0) / 2 + s0 * dp - ds * p0
  else
    let dp := p1 - p0
    let ds := s1 - s0
    let grad := ds / dp
    let icpt := s0 - grad * p0
    let kd := Nat.toFloat k
    let a := grad / (kd * kd)
    let b1 := icpt / kd + grad * p1 / kd
    let b0 := icpt / kd + grad * p0 / kd
    a * Float.cos (kd * p1) + b1 * Float.sin (kd * p1) -
      (a * Float.cos (kd * p0) + b0 * Float.sin (kd * p0))

def moments (ph sig : List Float) (n : Nat) : List Float :=
  let seg := fun i =>
    let p0 := if i == 0 then -pi else getD ph (i - 1)
    let s0 := if i == 0 then getD sig 0 else getD sig (i - 1)
    let p1 := if i == n then 0 else getD ph i
    let s1 := if i == n then getD sig (n - 1) else getD sig i
    let dp := p1 - p0
    if !(dp > 0) || (s0 == 0 && s1 == 0) then List.replicate n 0
    else (List.range n).map fun k => segmentMoment p0 s0 p1 s1 k
  let m := (List.range (n + 1)).foldl
    (fun acc i => zipAdd acc (seg i)) (List.replicate n 0)
  m.map fun v => v / pi

def phases (wl : List Float) (n : Nat) : List Float :=
  let a := getD wl 0
  let b := getD wl (n - 1)
  (List.range n).map fun i =>
    pi * (getD wl i - a) / (b - a) - pi

def basis (wl : List Float) (n : Nat) : List (List Float) :=
  let ph := phases wl n
  let cols := (List.range n).map fun i =>
    let e := (List.range n).map fun k => if k == i then (1 : Float) else 0
    moments ph e n
  (List.range n).map fun k =>
    (List.range n).map fun i => ((cols.getD i []).getD k 0)

/-! ## Gauss-Jordan inversion -/

def rowUpdate (row k : List Float) (f : Float) : List Float :=
  List.zipWith (fun a b => a - f * b) row k

def elimStep (a w : List (List Float)) (k : Nat) (rk rw : List Float)
    (i : Nat) : List (List Float) × List (List Float) :=
  if i ≥ a.length then (a, w) else
  let ai := a.getD i []
  let wi := w.getD i []
  let f := getD ai k
  if i == k || f == 0 then elimStep a w k rk rw (i + 1) else
    elimStep (a.set i (rowUpdate ai rk f)) (w.set i (rowUpdate wi rw f))
      k rk rw (i + 1)

def gauss (a w : List (List Float)) (k n : Nat) : Option (List (List Float)) :=
  if k ≥ n then some w else
    let pivot := (List.range n).foldl (fun (p, best) i =>
      if i < k then (p, best) else
        let v := absF (getD (a.getD i []) k)
        if v > best then (i, v) else (p, best))
      (k, absF (getD (a.getD k []) k))
    let (piv, best) := pivot
    if !(best > 1e-300) then none else
      let a1 := (a.set k (a.getD piv [])).set piv (a.getD k [])
      let w1 := (w.set k (w.getD piv [])).set piv (w.getD k [])
      let inv := 1.0 / getD (a1.getD k []) k
      let rk := (a1.getD k []).map (inv * ·)
      let rw := (w1.getD k []).map (inv * ·)
      let (a2, w2) := elimStep a1 w1 k rk rw 0
      gauss (a2.set k rk) (w2.set k rw) (k + 1) n

def invert (a : List (List Float)) (n : Nat) : Option (List (List Float)) :=
  let w := (List.range n).map fun i =>
    (List.range n).map fun j => if i == j then (1 : Float) else 0
  gauss a w 0 n

/-! ## AC bit curve and quantisation -/

def sigmoid (x : Float) : Float := 1.0 / (1.0 + Float.exp (-x))

def curveBits (ac bitsLast n j : Nat) : Nat :=
  if ac == bitsLast || n < 3 then ac else
    let nd := Nat.toFloat n
    let lo := sigmoid (10.0 * (2.0 - nd) / nd - 1.0)
    let hi := sigmoid (10.0 * (2.0 * (nd - 1.0) - nd) / nd - 1.0)
    let t := sigmoid (10.0 * (2.0 * Nat.toFloat j - nd) / nd - 1.0)
    let tt := (t - lo) / (hi - lo)
    let b := Nat.toFloat ac + tt * Int.toFloat (bitsLast - ac)
    (Float.floor (b + 0.5)).toUInt64.toNat

def quant (f : Float) (bits : Nat) : Float :=
  let q := Nat.toFloat ((1 <<< bits) - 1)
  let v := if !(f > 0) then 0 else if f > 1 then 1 else f
  (Float.floor (v * q + 0.5)).toUInt64.toNat.toFloat / q

/-! ## Row vectors and resampling -/

def dotRow (row : List Float) (planes : List (List Float)) : List Float :=
  List.foldl (fun acc (m, pl) => zipAdd acc (pl.map (m * ·)))
    (List.replicate (planes.getD 0 []).length 0)
    (List.zip row planes)

def minMax (xs : List Float) : Float × Float :=
  xs.foldl (fun (mn, mx) v =>
    (if v < mn then v else mn, if v > mx then v else mx)) (1e300, -1e300)

def boxSubsample (w h : Nat) (xs : List Float) : List Float :=
  let sw := w / 2
  let sh := h / 2
  (List.range sh).flatMap fun y =>
    (List.range sw).map fun x =>
      let o := 2 * y * w + 2 * x
      0.25 * (getD xs o + getD xs (o + 1) + getD xs (o + w) + getD xs (o + w + 1))

def expandPlane (w h xsub ysub : Nat) (tmp : List Float) : List Float :=
  let cw := (w + xsub - 1) / xsub
  let ch := (h + ysub - 1) / ysub
  (List.range h).flatMap fun y =>
    let fy := (Nat.toFloat y + 0.5) / Nat.toFloat ysub - 0.5
    let fyf := Float.floor fy
    let y0r := fyf.toInt64.toInt
    let y0 := if y0r < 0 then 0 else y0r.toNat
    let ty := if y0r < 0 then 0 else fy - fyf
    let y1 := if y0 + 1 < ch then y0 + 1 else ch - 1
    let y0c := if y0 > ch - 1 then ch - 1 else y0
    (List.range w).map fun x =>
      let fx := (Nat.toFloat x + 0.5) / Nat.toFloat xsub - 0.5
      let fxf := Float.floor fx
      let x0r := fxf.toInt64.toInt
      let x0 := if x0r < 0 then 0 else x0r.toNat
      let tx := if x0r < 0 then 0 else fx - fxf
      let x1 := if x0 + 1 < cw then x0 + 1 else cw - 1
      let x0c := if x0 > cw - 1 then cw - 1 else x0
      let v := (1 - ty) * ((1 - tx) * getD tmp (y0c * cw + x0c) +
                  tx * getD tmp (y0c * cw + x1)) +
               ty * ((1 - tx) * getD tmp (y1 * cw + x0c) +
                  tx * getD tmp (y1 * cw + x1))
      f32 v

/-! ## Encode/decode pipeline -/

def f32ToHalfBits (x : Float) : UInt16 :=
  let b := x.toFloat32.toBits
  let sign := (((b >>> 16) &&& 0x8000)).toUInt16
  let exp := ((b >>> 23) &&& 0xff).toNat
  let frac := (b &&& 0x7fffff).toNat
  if exp == 255 then
    if frac == 0 then sign ||| 0x7c00
    else sign ||| 0x7e00
  else if exp > 142 then sign ||| 0x7c00
  else if exp >= 113 then
    let e := exp - 112
    let mant := frac / 8192
    let rem := frac % 8192
    let inc := rem > 4096 || (rem == 4096 && mant % 2 == 1)
    let m := mant + (if inc then 1 else 0)
    let (e2, m2) := if m >= 1024 then (e + 1, 0) else (e, m)
    if e2 >= 31 then sign ||| 0x7c00
    else sign ||| (e2 * 1024 + m2).toUInt16
  else if exp < 103 then sign
  else
    let frac24 := (1 <<< 23) + frac
    let shift := 113 - exp
    let m := frac24 >>> shift
    let rem := frac24 &&& ((1 <<< shift) - 1)
    let half := 1 <<< (shift - 1)
    let inc := rem > half || (rem == half && m % 2 == 1)
    sign ||| (m + (if inc then 1 else 0)).toUInt16

def halfToF32Bits (h : UInt16) : UInt32 :=
  let v := h.toNat
  let sign := (v / 0x8000) * 0x80000000
  let exp := (v / 1024) % 32
  let frac := v % 1024
  if exp == 0 then
    if frac == 0 then sign.toUInt32
    else
      let (m, k) := (List.range 10).foldl
        (fun (mk : Nat × Nat) _ => if mk.1 >= 1024 then mk else (mk.1 * 2, mk.2 + 1))
        (frac, 0)
      let e32 := 113 - k
      (sign + e32 * 0x800000 + (m - 1024) * 8192).toUInt32
  else if exp == 31 then
    (sign + 0x7f800000 + frac * 8192).toUInt32
  else
    (sign + (exp + 112) * 0x800000 + frac * 8192).toUInt32

def halfToFloat (h : UInt16) : Float :=
  (Float32.ofBits (halfToF32Bits h)).toFloat

def encodeRoot (w h n bits bitsLast sub : Nat) (dcHalf : Bool)
    (A Ainv : List (List Float)) (cube : List Float) : List Float :=
  let npix := w * h
  let planes := (List.range n).map fun k =>
    (List.range npix).map fun px => getD cube (k * npix + px)
  let dc := (dotRow (A.getD 0 []) planes).map fun v =>
    if dcHalf then halfToFloat (f32ToHalfBits v) else f32 v
  let acDecoded := (List.range (n - 1)).map fun jj =>
    let j := jj + 1
    let cj := dotRow (A.getD j []) planes
    let d := (List.range npix).map fun px =>
      let c0v := getD dc px
      if c0v == 0 then 0 else getD cj px / c0v
    let (mn, mx) := minMax d
    let lo0 := f32 mn
    let hi0 := f32 mx
    let hi := if hi0 < mx then f32 (hi0 + (hi0 - lo0) * 1e-7 + 1e-30) else hi0
    let lo := if lo0 > mn then f32 (lo0 - (hi - lo0) * 1e-7 - 1e-30) else lo0
    let span := hi - lo
    let fp := d.map fun v => f32 (if span > 0 then (v - lo) / span else 0)
    let activeSub := sub == 2 && w % 2 == 0 && h % 2 == 0
    let fpc := if activeSub then boxSubsample w h fp else fp
    let jbits := if bits == 0 then 0 else curveBits bits bitsLast n j
    let stored := if jbits > 0 then fpc.map fun f => f32 (quant f jbits) else fpc
    let expanded := if activeSub then expandPlane w h 2 2 stored else stored
    expanded.map fun f => f32 (f * span + lo)
  let cplanes := dc :: acDecoded.map fun pl =>
    (List.range npix).map fun px => f32 (getD pl px * getD dc px)
  let bands := (List.range n).map fun k => dotRow (Ainv.getD k []) cplanes
  bands.flatten.map f32

def encodeDecodeCube (w h n nstokes bits bitsLast sub : Nat) (dcHalf : Bool)
    (wl : List Float) (cube : List (List Float)) : Option (List (List Float)) :=
  let A := basis wl n
  match invert A n with
  | none => none
  | some Ainv =>
      some ((List.range nstokes).map fun s =>
        encodeRoot w h n bits bitsLast sub dcHalf A Ainv (cube.getD s []))

theorem curveBits_flat (ac bitsLast n j : Nat)
    (h : ac == bitsLast || n < 3) : curveBits ac bitsLast n j = ac := by
  unfold curveBits
  split
  · rfl
  · rename_i hn
    exact absurd h hn

end Exr.SpectralFourierTransform
