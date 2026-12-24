/-
  TinyEXR - Lean 4 formalization of the tocio FixedFunction kernels.

  Float32 ports of the per-style helpers and the switch in
  `toc_fixedfunc_apply_pixel` (`sandbox/tocio/src/toc_builtins.c`),
  reusing `Tocio.Math` (`powf`/`sqrtf`/`log2f`/`exp2f`).

  STYLE NOTE (toolchain quirk): long infix Float32 chains break
  elaboration in this toolchain version (the literal instances degrade
  to `Float32.Model`). Reliable idiom used throughout: destructure
  tuples at entry and use direct `Float32.add/mul/sub/div` calls.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Tocio.Math
import Tocio.Op
import Tocio.Aces1Tables

namespace Tocio

set_option linter.unusedVariables false

/-- Absolute value. -/
def fabsf (x : Float32) : Float32 :=
  Float32.ofBits (Float32.toBits x &&& 0x7fffffff)

/-- Copy the sign of `y` onto `x`. -/
def copysignf (x y : Float32) : Float32 :=
  Float32.ofBits ((Float32.toBits x &&& 0x7fffffff) ||| (Float32.toBits y &&& 0x80000000))

/-- C-branch max/min semantics. -/
def fmaxf (a b : Float32) : Float32 := if a > b then a else b
def fminf (a b : Float32) : Float32 := if a < b then a else b
def clampf32 (x lo hi : Float32) : Float32 :=
  let l1 : Float32 := if x < lo then lo else x
  if l1 > hi then hi else l1

/-- Floor via the bit-decoding truncation plus the one-step correction. -/
def floorf (x : Float32) : Float32 :=
  if !(x > -8388608.0 && x < 8388608.0) then x else
  let r : Float32 := smallIntToF32 (truncToIntF x)
  if r > x then r - (1.0 : Float32) else r

/-- Freestanding atan2 (minimax polynomial). -/
def atan2f (y x : Float32) : Float32 :=
  let ax : Float32 := if x < 0.0 then -x else x
  let ay : Float32 := if y < 0.0 then -y else y
  if ax + ay == 0.0 then 0.0
  else
    let a : Float32 := if ay < ax then y / x else x / y
    let q0 : Nat := if ay < ax then 0 else 2
    let q1 : Nat := if x < 0.0 && ay < ax then 1 else q0
    let q : Nat := if y < 0.0 && ay >= ax then 3 else q1
    let a2 : Float32 := a * a
    let h4 : Float32 := (0.05265332 : Float32) + a2 * (-0.0117212 : Float32)
    let h3 : Float32 := (-0.11643287 : Float32) + a2 * h4
    let h2 : Float32 := (0.19354346 : Float32) + a2 * h3
    let h1 : Float32 := (-0.33262347 : Float32) + a2 * h2
    let h0 : Float32 := (0.99997726 : Float32) + a2 * h1
    let r : Float32 := a * h0
    match q with
    | 1 => (if r < 0.0 then -3.141592653589793 else 3.141592653589793) + r
    | 2 => 1.5707963267948966 - r
    | 3 => -1.5707963267948966 - r
    | _ => r

/-- Hue weight (quadratic B-spline). -/
def redmodHueWeight (red grn blu invWidth : Float32) : Float32 :=
  let a : Float32 := 2.0 * red - (grn + blu)
  let b : Float32 := 1.7320508075688772 * (grn - blu)
  let hue : Float32 := atan2f b a
  let knot : Float32 := hue * invWidth + 2.0
  let j : Int := truncToIntF knot
  if j < 0 || j >= 4 then 0.0
  else
    let q : Float32 := (Float32.ofBits 0x3e800000)
    let wn25 : Float32 := (Float32.ofBits 0xbe800000)
    let w75 : Float32 := (Float32.ofBits 0x3f400000)
    let w75n : Float32 := (Float32.ofBits 0xbf400000)
    let w150 : Float32 := (Float32.ofBits 0xbfc00000)
    let c0 : Float32 := if j == 0 then q else if j == 1 then w75n
                        else if j == 2 then w75 else wn25
    let c1 : Float32 := if j == 0 then 0.0 else if j == 1 then w75
                        else if j == 2 then w150 else w75
    let c2 : Float32 := if j == 0 then 0.0 else if j == 1 then w75
                        else if j == 2 then 0.0 else w75n
    let c3 : Float32 := if j == 0 then 0.0 else if j == 1 then q
                        else if j == 2 then 1.0 else q
    let t : Float32 := knot - smallIntToF32 j
    let w0 : Float32 := c1 + t * c0
    let w1 : Float32 := c2 + t * w0
    c3 + t * w1

/-- Saturation weight. -/
def redmodSatWeight (red grn blu : Float32) : Float32 :=
  let mn : Float32 := fminf red (fminf grn blu)
  let mx : Float32 := fmaxf red (fmaxf grn blu)
  let sNum : Float32 := fmaxf (Float32.ofBits 0x2edbe6ff) mx - fmaxf (Float32.ofBits 0x2edbe6ff) mn
  let sDen : Float32 := fmaxf (Float32.ofBits 0x3c23d70a) mx
  sNum / sDen

/-- Red Mod forward. `restore` keeps the hue (RedMod03); RedMod10 changes red
alone. -/
def applyRedModFwd (red0 grn0 blu0 scale pivot invWidth : Float32) (restore : Bool) :
    Float32 × Float32 × Float32 :=
  let fH : Float32 := redmodHueWeight red0 grn0 blu0 invWidth
  if fH > 0.0 then
    let fS : Float32 := redmodSatWeight red0 grn0 blu0
    let oneMinusScale : Float32 := (1.0 : Float32) - scale
    let t0 : Float32 := fH * fS
    let t1 : Float32 := t0 * (pivot - red0)
    let t2 : Float32 := t1 * oneMinusScale
    let newRed : Float32 := red0 + t2
    if !restore then (newRed, grn0, blu0)
    else if grn0 >= blu0 then
      let hueFac : Float32 := (grn0 - blu0) / fmaxf (Float32.ofBits 0x2edbe6ff) (red0 - blu0)
      let t : Float32 := newRed - blu0
      (newRed, hueFac * t + blu0, blu0)
    else
      let hueFac : Float32 := (blu0 - grn0) / fmaxf (Float32.ofBits 0x2edbe6ff) (red0 - grn0)
      let t : Float32 := newRed - grn0
      (newRed, grn0, hueFac * t + grn0)
  else (red0, grn0, blu0)

/-- Red Mod inverse. -/
def applyRedModInv (red0 grn0 blu0 scale pivot invWidth : Float32) (restore : Bool) :
    Float32 × Float32 × Float32 :=
  let fH : Float32 := redmodHueWeight red0 grn0 blu0 invWidth
  if fH > 0.0 then
    let oneMinusScale : Float32 := (1.0 : Float32) - scale
    let minChan : Float32 := fminf grn0 blu0
    let a : Float32 := fH * oneMinusScale - 1.0
    let t : Float32 := fH * (pivot + minChan)
    let b : Float32 := red0 - t * oneMinusScale
    let u : Float32 := fH * pivot * minChan
    let cVal : Float32 := u * oneMinusScale
    let d1 : Float32 := b * b
    let d2 : Float32 := 4.0 * a * cVal
    let disc : Float32 := d1 - d2
    let newRed : Float32 := if disc >= 0.0 then (-b - sqrtf disc) / (2.0 * a) else red0
    if !restore then (newRed, grn0, blu0)
    else if grn0 >= blu0 then
      let hueFac : Float32 := (grn0 - blu0) / fmaxf (Float32.ofBits 0x2edbe6ff) (red0 - blu0)
      let t : Float32 := newRed - blu0
      (newRed, hueFac * t + blu0, blu0)
    else
      let hueFac : Float32 := (blu0 - grn0) / fmaxf (Float32.ofBits 0x2edbe6ff) (red0 - grn0)
      let t : Float32 := newRed - grn0
      (newRed, grn0, hueFac * t + grn0)
  else (red0, grn0, blu0)

/-- Glow luminance-weighted value. -/
def glowYc (red grn blu : Float32) : Float32 :=
  let d0 : Float32 := blu - grn
  let d1 : Float32 := grn - red
  let d2 : Float32 := red - blu
  let t0 : Float32 := blu * d0
  let t1 : Float32 := grn * d1
  let t2 : Float32 := red * d2
  let c : Float32 := t0 + t1 + t2
  let chroma : Float32 := if c > 0.0 then sqrtf c else 0.0
  let s : Float32 := blu + grn + red
  let t : Float32 := 1.75 * chroma
  (s + t) / 3.0

/-- Glow sigmoid. -/
def glowSigmoid (sat : Float32) : Float32 :=
  let x : Float32 := (sat - 0.4) * 5.0
  let sign : Float32 := copysignf 1.0 x
  let t0 : Float32 := sign * x
  let t : Float32 := 1.0 - 0.5 * t0
  let t : Float32 := fmaxf 0.0 t
  let u : Float32 := 1.0 - t * t
  let v : Float32 := sign * u
  (1.0 + v) * 0.5

/-- Glow forward. -/
def applyGlowFwd (r0 g0 b0 glowGain glowMid : Float32) :
    Float32 × Float32 × Float32 :=
  let yc : Float32 := glowYc r0 g0 b0
  let s : Float32 := glowSigmoid (redmodSatWeight r0 g0 b0)
  let gg : Float32 := glowGain * s
  let gm := glowMid
  let glowGainOut : Float32 :=
    if yc >= gm * 2.0 then 0.0
    else if yc <= gm * 2.0 / 3.0 then gg
    else
      let t : Float32 := gm / yc - 0.5
      gg * t
  let added : Float32 := 1.0 + glowGainOut
  (r0 * added, g0 * added, b0 * added)

/-- Glow inverse. -/
def applyGlowInv (r0 g0 b0 glowGain glowMid : Float32) :
    Float32 × Float32 × Float32 :=
  let yc : Float32 := glowYc r0 g0 b0
  let s : Float32 := glowSigmoid (redmodSatWeight r0 g0 b0)
  let gg : Float32 := glowGain * s
  let gm := glowMid
  let glowGainOut : Float32 :=
    if yc >= gm * 2.0 then 0.0
    else if yc <= (1.0 + gg) * gm * 2.0 / 3.0 then -gg / (1.0 + gg)
    else
      let t : Float32 := gm / yc - 0.5
      gg * t / (gg * 0.5 - 1.0)
  let reduced : Float32 := 1.0 + glowGainOut
  (r0 * reduced, g0 * reduced, b0 * reduced)

/-- Dark-to-Dim shared applier. -/
def applyDarkToDim (r0 g0 b0 w1 w2 w3 eps gammaMinusOne : Float32) :
    Float32 × Float32 × Float32 :=
  let t1 : Float32 := w1 * r0
  let t2 : Float32 := w2 * g0
  let t3 : Float32 := w3 * b0
  let y : Float32 := fmaxf eps (t1 + t2 + t3)
  let s : Float32 := powf y gammaMinusOne
  (r0 * s, g0 * s, b0 * s)

/-- Gamut compression forward kernel. -/
def gcCompress (dist thr scale power : Float32) : Float32 :=
  let nd : Float32 := (dist - thr) / scale
  let p : Float32 := powf nd power
  let ip : Float32 := 1.0 / power
  let t : Float32 := 1.0 + p
  let q : Float32 := powf t ip
  let u : Float32 := scale * nd
  thr + u / q

/-- Gamut compression inverse kernel. -/
def gcUncompress (dist thr scale power : Float32) : Float32 :=
  if dist >= thr + scale then dist
  else
    let nd : Float32 := (dist - thr) / scale
    let p : Float32 := powf nd power
    let ip : Float32 := 1.0 / power
    let t : Float32 := p / (p - 1.0)
    let q : Float32 := powf (-t) ip
    thr + scale * q

/-- Gamut compression scale. -/
def gcScale (lim thr power : Float32) : Float32 :=
  if lim <= 1.0 || thr >= 1.0 || power == 0.0 || power != power then 1.0
  else
    let ip : Float32 := 1.0 / power
    let t : Float32 := (lim - thr) / (1.0 - thr)
    let u : Float32 := powf t power - 1.0
    let d : Float32 := powf u ip
    if d != 0.0 then (lim - thr) / d else 1.0

/-- Per-axis gamut compression. -/
def gcApply (val ach thr scale power : Float32) (invert : Bool) : Float32 :=
  if ach == 0.0 then 0.0
  else
    let dist : Float32 := (ach - val) / fabsf ach
    if dist < thr then val
    else
      let compr : Float32 := if invert then gcUncompress dist thr scale power
                             else gcCompress dist thr scale power
      let t : Float32 := compr * fabsf ach
      ach - t

/-- RGB → HSV (extended range). -/
def rgbToHsv (r g b : Float32) : Float32 × Float32 × Float32 :=
  let mn : Float32 := fminf r (fminf g b)
  let mx : Float32 := fmaxf r (fmaxf g b)
  let val0 : Float32 := mx
  let (sat0, hue0) :=
    if mn != mx then
      let delta : Float32 := mx - mn
      let sat : Float32 := if mx != 0.0 then delta / mx else 0.0
      let h0 : Float32 := if r == mx then (g - b) / delta
                  else if g == mx then 2.0 + (b - r) / delta
                  else 4.0 + (r - g) / delta
      let hue : Float32 := if h0 < 0.0 then h0 + 6.0 else h0
      (sat, hue * (Float32.ofBits 0x3e2aaaab))
    else ((0.0 : Float32), 0.0)
  let val : Float32 := if mn < 0.0 then val0 + mn else val0
  let sat : Float32 := if -mn > mx then (mx - mn) / -mn else sat0
  (hue0, sat, val)

/-- HSV → RGB. -/
def hsvToRgb (h0 s0 v : Float32) : Float32 × Float32 × Float32 :=
  let h : Float32 := (h0 - floorf h0) * 6.0
  let s : Float32 := clampf32 s0 0.0 1.999
  let r : Float32 := clampf32 (fabsf (h - 3.0) - 1.0) 0.0 1.0
  let g : Float32 := clampf32 (2.0 - fabsf (h - 2.0)) 0.0 1.0
  let b : Float32 := clampf32 (2.0 - fabsf (h - 4.0)) 0.0 1.0
  let rgbMin0 : Float32 := v * (1.0 - s)
  let den : Float32 := 2.0 - s
  let (rgbMin, rgbMax) :=
    if s > 1.0 then
      let rgbMin : Float32 := v * (1.0 - s) / den
      (rgbMin, v - rgbMin)
    else
      (rgbMin0, v)
  let (rgbMin, rgbMax) :=
    if v < 0.0 then
      let rgbMin : Float32 := v / den
      (rgbMin, v - rgbMin)
    else (rgbMin, rgbMax)
  let delta : Float32 := rgbMax - rgbMin
  (r * delta + rgbMin, g * delta + rgbMin, b * delta + rgbMin)

/-- XYZ → xyY. -/
def xyzToXyy (xx yy zz : Float32) : Float32 × Float32 × Float32 :=
  let d0 : Float32 := xx + yy + zz
  let d : Float32 := if d0 == 0.0 then 0.0 else 1.0 / d0
  (xx * d, yy * d, yy)

/-- xyY → XYZ. -/
def xyyToXyz (x y yy : Float32) : Float32 × Float32 × Float32 :=
  let d : Float32 := if y == 0.0 then 0.0 else 1.0 / y
  let o1 : Float32 := yy * x
  let o2 : Float32 := o1 * d
  let o3 : Float32 := 1.0 - x - y
  let o4 : Float32 := yy * o3
  (o2, yy, o4 * d)

/-- XYZ → uvY. -/
def xyzToUvy (xx yy zz : Float32) : Float32 × Float32 × Float32 :=
  let t1 : Float32 := 15.0 * yy
  let t2 : Float32 := 3.0 * zz
  let d0 : Float32 := xx + t1 + t2
  let d : Float32 := if d0 == 0.0 then 0.0 else 1.0 / d0
  (4.0 * xx * d, 9.0 * yy * d, yy)

/-- uvY → XYZ. -/
def uvyToXyz (u v yy : Float32) : Float32 × Float32 × Float32 :=
  let d : Float32 := if v == 0.0 then 0.0 else 1.0 / v
  let x0 : Float32 := (9.0 / 4.0) * yy
  let xx : Float32 := x0 * u * d
  let w : Float32 := 4.0 - u - (Float32.ofBits 0x40d55555) * v
  let z0 : Float32 := (3.0 / 4.0) * yy
  let zz : Float32 := z0 * w * d
  (xx, yy, zz)

/-- XYZ → LUV (D65 white). -/
def xyzToLuv (xx yy zz : Float32) : Float32 × Float32 × Float32 :=
  let d0 : Float32 := xx + 15.0 * yy + 3.0 * zz
  let d : Float32 := if d0 == 0.0 then 0.0 else 1.0 / d0
  let u : Float32 := 4.0 * xx * d
  let v : Float32 := 9.0 * yy * d
  let lstar : Float32 :=
    if yy <= (Float32.ofBits 0x3c111aa7) then (Float32.ofBits 0x41108704) * yy
    else 1.16 * powf yy 0.333333333 - 0.16
  let t0 : Float32 := 13.0 * lstar
  (lstar, t0 * (u - (Float32.ofBits 0x3e4a93f3)), t0 * (v - (Float32.ofBits 0x3eefc7a3)))

/-- LUV → XYZ. -/
def luvToXyz (lstar ustar vstar : Float32) : Float32 × Float32 × Float32 :=
  let d : Float32 := if lstar == 0.0 then 0.0 else (Float32.ofBits 0x3d9d89d9) / lstar
  let u : Float32 := ustar * d + (Float32.ofBits 0x3e4a93f3)
  let v : Float32 := vstar * d + (Float32.ofBits 0x3eefc7a3)
  let tmp : Float32 := (lstar + 0.16) * (Float32.ofBits 0x3f5cb08d)
  let yy : Float32 := if lstar <= 0.08 then (Float32.ofBits 0x3de2b9a4) * lstar else tmp * tmp * tmp
  let dd : Float32 := if v == 0.0 then 0.0 else 0.25 / v
  let t0 : Float32 := 9.0 * yy
  let t1 : Float32 := t0 * u
  let w0 : Float32 := 3.0 * u
  let w1 : Float32 := 20.0 * v
  let w : Float32 := 12.0 - w0 - w1
  let t2 : Float32 := yy * w
  (t1 * dd, yy, t2 * dd)

/-- PQ (ST 2084) encode, mirrored about zero. -/
def pqEncode (l : Float32) : Float32 :=
  let m1 : Float32 := 0.1593017578125
  let m2 : Float32 := 78.84375
  let c1 : Float32 := 0.8359375
  let c2 : Float32 := 18.8515625
  let c3 : Float32 := 18.6875
  let a : Float32 := if l < 0.0 then -l else l
  if a == 0.0 then 0.0
  else
    let t0 : Float32 := a * 0.01
    let lm : Float32 := powf t0 m1
    let t1 : Float32 := c2 * lm
    let t2 : Float32 := c1 + t1
    let t3 : Float32 := c3 * lm
    let t4 : Float32 := 1.0 + t3
    let t5 : Float32 := t2 / t4
    let r : Float32 := powf t5 m2
    if l < 0.0 then -r else r

/-- PQ decode, mirrored about zero and saturating at the largest half. -/
def pqDecode (n : Float32) : Float32 :=
  let m1 : Float32 := 0.1593017578125
  let m2 : Float32 := 78.84375
  let c1 : Float32 := 0.8359375
  let c2 : Float32 := 18.8515625
  let c3 : Float32 := 18.6875
  let a : Float32 := if n < 0.0 then -n else n
  if a == 0.0 then 0.0
  else
    let r : Float32 :=
      if a >= 1.6 then 65504.0
      else
        let np : Float32 := powf a (1.0 / m2)
        let num : Float32 := if np - c1 < 0.0 then 0.0 else np - c1
        let t : Float32 := num / (c2 - c3 * np)
        let v : Float32 := powf t (1.0 / m1) * 100.0
        if v > 65504.0 then 65504.0 else v
    if n < 0.0 then -r else r

/-- HLG OETF encode, mirrored about zero. -/
def hlgEncode (e : Float32) : Float32 :=
  let a : Float32 := 0.17883277
  let b : Float32 := 0.28466892
  let c : Float32 := 0.55991073
  let x : Float32 := if e < 0.0 then -e else e
  if x == 0.0 then 0.0
  else
    let r : Float32 :=
      if x <= 1.0 / 12.0 then sqrtf (3.0 * x)
      else
        let t : Float32 := 12.0 * x - b
        let l : Float32 := log2f t
        let u : Float32 := l * 0.6931471805599453
        a * u + c
    if e < 0.0 then -r else r

/-- HLG decode, mirrored about zero. -/
def hlgDecode (ep : Float32) : Float32 :=
  let a : Float32 := 0.17883277
  let b : Float32 := 0.28466892
  let c : Float32 := 0.55991073
  let x : Float32 := if ep < 0.0 then -ep else ep
  let r : Float32 :=
    if x <= 0.5 then x * x / 3.0
    else
      let t : Float32 := (x - c) / a
      let u : Float32 := t * 1.4426950408889634
      let v : Float32 := exp2f u
      (v + b) / 12.0
  if ep < 0.0 then -r else r

/-- Apple Log encode: square-root toe, log segment; 0 below the toe. -/
def appleLogEncode (x : Float32) : Float32 :=
  let p : Float32 := x + 0.05641088
  if p <= 0.0 then 0.0
  else if x < 0.01 then 47.28711236 * p * p
  else
    let l : Float32 := log2f (x + 0.00964052)
    0.08550479 * l + 0.69336945

/-- Apple Log decode; the exponent stops at 120. -/
def appleLogDecode (y : Float32) : Float32 :=
  if y <= 0.0 then -0.05641088
  else if y < 0.208555316 then sqrtf (y / 47.28711236) - 0.05641088
  else
    let t : Float32 := (y - 0.69336945) / 0.08550479
    exp2f (if t > 120.0 then 120.0 else t) - 0.00964052

/-- Canon Log 2 encode, mirrored about black. -/
def canonLog2Encode (x : Float32) : Float32 :=
  let a : Float32 := if x < 0.0 then -x else x
  let r : Float32 := 0.0726568315 * log2f (1.0 + a * 96.7770833)
  if x < 0.0 then 0.092864125 - r else 0.092864125 + r

/-- Canon Log 2 decode. -/
def canonLog2Decode (y : Float32) : Float32 :=
  let d : Float32 := y - 0.092864125
  let a : Float32 := if d < 0.0 then -d else d
  let r : Float32 := (exp2f (a * 13.7633307) - 1.0) / 96.7770833
  if d < 0.0 then -r else r

/-- Canon Log 3 encode, mirrored about black, linear in the middle. -/
def canonLog3Encode (x : Float32) : Float32 :=
  let a : Float32 := if x < 0.0 then -x else x
  let r : Float32 :=
    if a <= 0.0126 then a * 2.19497756
    else 0.11055882 * log2f (1.0 + a * 16.6480556) - 0.00271682
  if x < 0.0 then 0.12512219 - r else 0.12512219 + r

/-- Canon Log 3 decode. -/
def canonLog3Decode (y : Float32) : Float32 :=
  let d : Float32 := y - 0.12512219
  let a : Float32 := if d < 0.0 then -d else d
  let r : Float32 :=
    if a <= 0.02765672 then a / 2.19497756
    else (exp2f ((a + 0.00271682) * 9.04495906) - 1.0) / 16.6480556
  if d < 0.0 then -r else r

/-- `ADX_LINE`: density, log10 exposure and slope of each segment. -/
def adxLines : List (Float32 × Float32 × Float32) :=
  [(-0.19, -6.0, 16.3914068),
   (0.01, -2.72171865, 11.1111111),
   (0.028, -2.52171864, 7.69230769),
   (0.054, -2.32171864, 4.87804878),
   (0.095, -2.12171865, 4.0),
   (0.145, -1.92171864, 2.66666667),
   (0.22, -1.72171864, 2.5),
   (0.3, -1.52171864, 2.0),
   (0.5, -1.12171865, 1.95172968),
   (0.6, -0.926545677, 1.81818182)]

/-- ADX encode: relative exposure to channel independent density. -/
def adxEncode (x : Float32) : Float32 :=
  let y0 : Float32 := if x > 1e-10 then log2f x * 0.301029996 else -10.0
  let y : Float32 := if y0 > 4.8162678 then 4.8162678 else y0
  adxLines.foldl (fun d l =>
    let t : Float32 := l.1 + (y - l.2.1) / l.2.2
    if t > d then t else d) (-1.0)

/-- ADX decode: the lowest of the segments' lines. -/
def adxDecode (d : Float32) : Float32 :=
  let y : Float32 := adxLines.foldl (fun y l =>
    let t : Float32 := l.2.1 + (d - l.1) * l.2.2
    if t < y then t else y) 4.8162678
  exp2f ((if y < -10.0 then -10.0 else y) * 3.32192809)

/-- `a1_fwd`: an ACES 1.x spline in log10-log10 space. -/
def a1Fwd (sp : A1Spline Float32) (x : Float32) : Float32 :=
  match sp.segs with
  | [] => x
  | h :: tl =>
    let e : Float32 := fmaxf (x - sp.kend) 0.0
    let s := tl.foldl (fun i j => if x >= j.k then j else i) h
    let t : Float32 := fmaxf (fminf x sp.kend - s.k) 0.0
    ((s.a * t + s.b) * t + s.c) + e * sp.slope

/-- `a1_rev`: its inverse. -/
def a1Rev (sp : A1Spline Float32) (y : Float32) : Float32 :=
  match sp.segs with
  | [] => y
  | h :: tl =>
    if y <= h.c then h.k
    else if y >= sp.yend then
      if sp.slope > 0.0 then sp.kend + (y - sp.yend) / sp.slope else sp.kend
    else
      let s := tl.foldl (fun i j => if y >= j.c then j else i) h
      let c : Float32 := s.c - y
      let q : Float32 := s.b * s.b - 4.0 * s.a * c
      s.k - 2.0 * c / (s.b + sqrtf q)

/-- `a1_tonecurve`: the ACES 1.x tone curve for a peak luminance. -/
def a1ToneCurve (peak x : Float32) (inv : Bool) : Float32 :=
  let (_, a, b) := a1Curves.getD (a1CurveFor peak) (48, 0, none)
  let sp (i : Nat) : A1Spline Float32 := a1Splines.getD i ⟨[], 0.0, 0.0, 0.0⟩
  let l : Float32 := log2f (fmaxf x 1.0e-20) * 0.301029996
  let y : Float32 :=
    if !inv then
      let t := a1Fwd (sp a) l
      match b with | some s => a1Fwd (sp s) t | none => t
    else
      a1Rev (sp a) (match b with | some s => a1Rev (sp s) l | none => l)
  exp2f (y * 3.32192809)

/-- `a1_rollwhite`: quadratic roll-off from 0.5 that lands 1 on `w`. -/
def a1RollWhite (x w : Float32) : Float32 :=
  let t : Float32 := 2.0 - 2.0 * x
  let b : Float32 := 2.0 * w - 1.5
  if t > 1.0 then x
  else if t < 0.0 then w - t * b
  else w - (t * (1.0 - w) + b) * t

def a1RollWhiteInv (y w : Float32) : Float32 :=
  let b : Float32 := 2.0 * w - 1.5
  let e : Float32 := w - y
  if y < 0.5 then y
  else
    let q : Float32 := b * b + 4.0 * (1.0 - w) * e
    let t : Float32 := if e < 0.0 then e / b else 2.0 * e / (b + sqrtf q)
    1.0 - 0.5 * t

/-- ACEScc encode, with the toe below 2^-15. -/
def acesccEncode (x : Float32) : Float32 :=
  let v : Float32 := if x < 3.0517578125e-5 then 1.52587890625e-5 + 0.5 * x else x
  (log2f (fmaxf v 1.0e-20) + 9.72) / 17.52

/-- ACEScc decode. -/
def acesccDecode (y : Float32) : Float32 :=
  let p : Float32 := exp2f (y * 17.52 - 9.72)
  if y < -0.301369863 then 2.0 * (p - 1.52587890625e-5) else p

/-! ## HSY (`rgb_to_hsy`, `hsy_to_rgb`); mode 0 linear, 1 log, 2 video -/

def rgbToHsy (r g b : Float32) (mode : Nat) : Float32 × Float32 × Float32 :=
  let mn : Float32 := fminf r (fminf g b)
  let mx : Float32 := fmaxf r (fmaxf g b)
  let l : Float32 := 0.2126 * r + 0.7152 * g + 0.0722 * b
  let d : Float32 := fabsf (r - l) + fabsf (g - l) + fabsf (b - l)
  let s : Float32 :=
    if mode == 0 then
      let hi : Float32 := d / fmaxf (0.07 * d + 1.0e-6) (0.15 + (r + g + b))
      let al : Float32 := clampf32 ((l - 0.001) / 0.009) 0.0 1.0
      (d * 5.0 + al * (hi - d * 5.0)) * 1.4
    else d * (if mode == 1 then 4.0 else 1.25)
  let h : Float32 :=
    if mn != mx then
      (if r == mx then 1.0 + (g - b) / (mx - mn)
       else if g == mx then 3.0 + (b - r) / (mx - mn)
       else 5.0 + (r - g) / (mx - mn)) * 0.16666667
    else 0.0
  (h, s, l)

def hsyToRgb (h0 s0 l : Float32) (mode : Nat) : Float32 × Float32 × Float32 :=
  let h1 : Float32 := h0 - 0.16666667
  let h2 : Float32 := if l < 0.0 then h1 + 0.5 else h1
  let h : Float32 := (h2 - floorf h2) * 6.0
  let r1 : Float32 := clampf32 (fabsf (h - 3.0) - 1.0) 0.0 1.0
  let g1 : Float32 := clampf32 (2.0 - fabsf (h - 2.0)) 0.0 1.0
  let b1 : Float32 := clampf32 (2.0 - fabsf (h - 4.0)) 0.0 1.0
  let m : Float32 := l / (0.2126 * r1 + 0.7152 * g1 + 0.0722 * b1)
  let r : Float32 := r1 * m
  let g : Float32 := g1 * m
  let b : Float32 := b1 * m
  let d : Float32 := fabsf (r - l) + fabsf (g - l) + fabsf (b - l)
  let k : Float32 :=
    if mode == 0 then
      let q : Float32 := r + g + b - 3.0 * l
      let u : Float32 := 0.15 + 3.0 * l
      let al : Float32 := clampf32 ((l - 0.001) / 0.009) 0.0 1.0
      let s : Float32 := s0 / 1.4
      if al >= 1.0 then fminf (s * u / fmaxf 1.0e-6 (d - s * q)) 50.0
      else if al <= 0.0 then s / fmaxf 1.0e-10 (d * 5.0)
      else
        let w : Float32 := d * 5.0 * (1.0 - al)
        let a2 : Float32 := w * q
        let c2 : Float32 := -s * u
        let b2 : Float32 := w * u + d * al - s * q
        let t0 : Float32 := b2 * b2 - 4.0 * a2 * c2
        let t : Float32 := if t0 > 0.0 then sqrtf t0 else 0.0
        let k : Float32 := 2.0 * c2 / (-t - b2)
        if k >= 0.0 then k else 2.0 * c2 / (t - b2)
    else s0 / fmaxf 1.0e-10 (d * (if mode == 1 then 4.0 else 1.25))
  (l + k * (r - l), l + k * (g - l), l + k * (b - l))

/-! ## Gamma-log and double-log curves (params as in `tocio.h`) -/

def powz (x y : Float32) : Float32 := if x > 0.0 then powf x y else 0.0

/-- `log_seg` with its four parameters from index `i`. -/
def logSeg (p : List Float32) (i : Nat) (x : Float32) : Float32 :=
  p.getD i 0.0 * log2f (fmaxf (p.getD (i + 2) 0.0 * x + p.getD (i + 3) 0.0) 1.0e-20) +
    p.getD (i + 1) 0.0

def expSeg (p : List Float32) (i : Nat) (y : Float32) : Float32 :=
  (exp2f ((y - p.getD (i + 1) 0.0) / p.getD i 0.0) - p.getD (i + 3) 0.0) / p.getD (i + 2) 0.0

def gammaLogEncode (p : List Float32) (x : Float32) : Float32 :=
  let q (i : Nat) : Float32 := p.getD i 0.0
  let d : Float32 := x - q 0
  let e : Float32 := fabsf d + q 0
  let y : Float32 := if e < q 1 then q 3 * powz (e + q 4) (q 2) else logSeg p 5 e
  if d < 0.0 then -y else y

def gammaLogDecode (p : List Float32) (y : Float32) : Float32 :=
  let q (i : Nat) : Float32 := p.getD i 0.0
  let d : Float32 := y - q 10
  let e : Float32 := fabsf d + q 10
  let x : Float32 := if e < q 9 then powz (e / q 3) (1.0 / q 2) - q 4 else expSeg p 5 e
  if d < 0.0 then -x else x

def doubleLogEncode (p : List Float32) (x : Float32) : Float32 :=
  let q (i : Nat) : Float32 := p.getD i 0.0
  if x <= q 0 then logSeg p 2 x else if x < q 1 then q 10 * x + q 11 else logSeg p 6 x

def doubleLogDecode (p : List Float32) (y : Float32) : Float32 :=
  let q (i : Nat) : Float32 := p.getD i 0.0
  if y <= q 12 then expSeg p 2 y else if y < q 13 then (y - q 11) / q 10 else expSeg p 6 y

/-- Per-channel transfer dispatch. -/
def applyTransfer (style : FfStyle) (px : Float32 × Float32 × Float32) :
    Float32 × Float32 × Float32 :=
  match style with
  | .linToPq => let (r, g, b) := px
                (pqEncode r, pqEncode g, pqEncode b)
  | .pqToLin => let (r, g, b) := px
                (pqDecode r, pqDecode g, pqDecode b)
  | .linToHlg => let (r, g, b) := px
                (hlgEncode r, hlgEncode g, hlgEncode b)
  | .hlgToLin => let (r, g, b) := px
                (hlgDecode r, hlgDecode g, hlgDecode b)
  | _ => px

/-- `TOC_SURROUND_MIN_LUM`, carried through the forward power for the inverse. -/
def surroundMinLum (g : Float32) (invert : Bool) : Float32 :=
  if invert then powf 1.0e-4 g else 1.0e-4

/-- Rec.2100 surround (scale RGB by |Y|^e, with a floor under |Y|). -/
def applySurround (px : Float32 × Float32 × Float32) (g : Float32) (invert : Bool) :
    Float32 × Float32 × Float32 :=
  let (r, gg, b) := px
  let t0 : Float32 := 0.2627 * r
  let t1 : Float32 := 0.6780 * gg
  let t2 : Float32 := 0.0593 * b
  let y : Float32 := t0 + t1 + t2
  let e : Float32 := if invert then 1.0 / g - 1.0 else g - 1.0
  let mn : Float32 := surroundMinLum g invert
  let ya : Float32 := if y < 0.0 then -y else y
  let yy : Float32 := powf (if ya < mn then mn else ya) e
  (r * yy, gg * yy, b * yy)

/-- Gamut compression over RGB with achromatic point = pixel max. -/
def gamutComp (limC limM limY thrC thrM thrY power : Float32) (invert : Bool)
    (px : Float32 × Float32 × Float32) : Float32 × Float32 × Float32 :=
  let (r0, g0, b0) := px
  let sc := gcScale limC thrC power
  let sm := gcScale limM thrM power
  let sy := gcScale limY thrY power
  let ach := fmaxf r0 (fmaxf g0 b0)
  (gcApply r0 ach thrC sc power invert,
   gcApply g0 ach thrM sm power invert,
   gcApply b0 ach thrY sy power invert)

/-- FixedFunction dispatch: apply one style with its params to RGB (alpha
  untouched). Mirrors `toc_fixedfunc_apply_pixel`. -/
def applyFixedFunc (style : FfStyle) (params : List Float32)
    (px : Float32 × Float32 × Float32) : Float32 × Float32 × Float32 :=
  let (r0, g0, b0) := px
  match style with
  | .linToPq => (pqEncode r0, pqEncode g0, pqEncode b0)
  | .pqToLin => (pqDecode r0, pqDecode g0, pqDecode b0)
  | .linToHlg => (hlgEncode r0, hlgEncode g0, hlgEncode b0)
  | .hlgToLin => (hlgDecode r0, hlgDecode g0, hlgDecode b0)
  | .linToAppleLog => (appleLogEncode r0, appleLogEncode g0, appleLogEncode b0)
  | .appleLogToLin => (appleLogDecode r0, appleLogDecode g0, appleLogDecode b0)
  | .linToCanonLog2 => (canonLog2Encode r0, canonLog2Encode g0, canonLog2Encode b0)
  | .canonLog2ToLin => (canonLog2Decode r0, canonLog2Decode g0, canonLog2Decode b0)
  | .linToCanonLog3 => (canonLog3Encode r0, canonLog3Encode g0, canonLog3Encode b0)
  | .canonLog3ToLin => (canonLog3Decode r0, canonLog3Decode g0, canonLog3Decode b0)
  | .linToAdx => (adxEncode r0, adxEncode g0, adxEncode b0)
  | .adxToLin => (adxDecode r0, adxDecode g0, adxDecode b0)
  | .linToAcescc => (acesccEncode r0, acesccEncode g0, acesccEncode b0)
  | .acesccToLin => (acesccDecode r0, acesccDecode g0, acesccDecode b0)
  | .acesToneCurve10 =>
    let p : Float32 := params.getD 0 0.0
    (a1ToneCurve p r0 false, a1ToneCurve p g0 false, a1ToneCurve p b0 false)
  | .acesToneCurve10Inv =>
    let p : Float32 := params.getD 0 0.0
    (a1ToneCurve p r0 true, a1ToneCurve p g0 true, a1ToneCurve p b0 true)
  | .acesRollWhite10 =>
    let w : Float32 := params.getD 0 0.0
    (a1RollWhite r0 w, a1RollWhite g0 w, a1RollWhite b0 w)
  | .acesRollWhite10Inv =>
    let w : Float32 := params.getD 0 0.0
    (a1RollWhiteInv r0 w, a1RollWhiteInv g0 w, a1RollWhiteInv b0 w)
  | .rgbToHsyLin => rgbToHsy r0 g0 b0 0
  | .rgbToHsyLog => rgbToHsy r0 g0 b0 1
  | .rgbToHsyVid => rgbToHsy r0 g0 b0 2
  | .hsyLinToRgb => hsyToRgb r0 g0 b0 0
  | .hsyLogToRgb => hsyToRgb r0 g0 b0 1
  | .hsyVidToRgb => hsyToRgb r0 g0 b0 2
  | .linToGammaLog => (gammaLogEncode params r0, gammaLogEncode params g0, gammaLogEncode params b0)
  | .gammaLogToLin => (gammaLogDecode params r0, gammaLogDecode params g0, gammaLogDecode params b0)
  | .linToDoubleLog =>
    (doubleLogEncode params r0, doubleLogEncode params g0, doubleLogEncode params b0)
  | .doubleLogToLin =>
    (doubleLogDecode params r0, doubleLogDecode params g0, doubleLogDecode params b0)
  | .rgbToHsv => rgbToHsv r0 g0 b0
  | .hsvToRgb => hsvToRgb r0 g0 b0
  | .xyzToXyY => xyzToXyy r0 g0 b0
  | .xyYToXyz => xyyToXyz r0 g0 b0
  | .xyzToUvY => xyzToUvy r0 g0 b0
  | .uvYToXyz => uvyToXyz r0 g0 b0
  | .xyzToLuv => xyzToLuv r0 g0 b0
  | .luvToXyz => luvToXyz r0 g0 b0
  | .acesGlow03 => applyGlowFwd r0 g0 b0 (params.getD 0 0.0) (params.getD 1 0.0)
  | .acesGlow03Inv => applyGlowInv r0 g0 b0 (params.getD 0 0.0) (params.getD 1 0.0)
  | .acesGlow10 => applyGlowFwd r0 g0 b0 (params.getD 0 0.0) (params.getD 1 0.0)
  | .acesGlow10Inv => applyGlowInv r0 g0 b0 (params.getD 0 0.0) (params.getD 1 0.0)
  | .acesRedMod03 => applyRedModFwd r0 g0 b0 0.85 0.03 1.9098593 true
  | .acesRedMod03Inv => applyRedModInv r0 g0 b0 0.85 0.03 1.9098593 true
  | .acesRedMod10 => applyRedModFwd r0 g0 b0 0.82 0.03 1.6976527 false
  | .acesRedMod10Inv => applyRedModInv r0 g0 b0 0.82 0.03 1.6976527 false
  | .acesDarkToDim10 => applyDarkToDim r0 g0 b0 0.27222871678091454 0.67408176581114831 0.053689517407937051 0.0000000001 (params.getD 0 0.0 - 1.0)
  | .acesDarkToDim10Inv => applyDarkToDim r0 g0 b0 0.27222871678091454 0.67408176581114831 0.053689517407937051 0.0000000001 (1.0 / params.getD 0 0.0 - 1.0)
  | .acesGamutComp13 =>
    let limC := params.getD 0 0.0
    let limM := params.getD 1 0.0
    let limY := params.getD 2 0.0
    let thrC := params.getD 3 0.0
    let thrM := params.getD 4 0.0
    let thrY := params.getD 5 0.0
    let power := params.getD 6 (3.0 : Float32)
    gamutComp limC limM limY thrC thrM thrY power false (r0, g0, b0)
  | .acesGamutComp13Inv =>
    let limC := params.getD 0 0.0
    let limM := params.getD 1 0.0
    let limY := params.getD 2 0.0
    let thrC := params.getD 3 0.0
    let thrM := params.getD 4 0.0
    let thrY := params.getD 5 0.0
    let power := params.getD 6 (3.0 : Float32)
    gamutComp limC limM limY thrC thrM thrY power true (r0, g0, b0)
  | .rec2100Surround => applySurround px (params.getD 0 (1.0 : Float32)) false
  | .rec2100SurroundInv => applySurround px (params.getD 0 (1.0 : Float32)) true

end Tocio
