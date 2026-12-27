/-
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause

  ACES 2.0 reach table and standalone tone scale / chroma compression.
  Follows the Float32 evaluation order in sandbox/tocio/src/toc_aces2.c.
-/
import Tocio.Aces2

namespace Tocio.Aces2Tone

private def absF (x : Float32) := if x < 0 then -x else x
private def maxF (x y : Float32) := if x > y then x else y
private def minF (x y : Float32) := if x < y then x else y
private def signF (x y : Float32) := if y < 0 then -absF x else absF x

def wrapHue (h : Float32) : Float32 :=
  if !(absF h < 8e6) then 0 else
    let u := h - 360 * smallIntToF32 (truncToIntF (h / 360))
    if u < 0 then u + 360 else u

private def sinF (x : Float32) : Float32 :=
  let tau : Float32 := 6.28318530717958648
  let halfPi : Float32 := 1.57079632679489662
  let k := x * (1 / tau)
  let k := smallIntToF32 (truncToIntF (if k >= 0 then k + 0.5 else k - 0.5))
  let u := x - k * tau
  let v := if u > halfPi then 3.14159265358979 - u else
           if u < -halfPi then -3.14159265358979 - u else u
  let t := v * v
  v * (1 + t * (-1/6 + t * (1/120 + t * (-1/5040 + t * (1/362880)))))

def trig (h : Float32) : Float32 × Float32 :=
  let rad := 3.14159265358979 * h / 180
  (sinF (rad + 1.57079632679489662), sinF rad)

def coneInvAbs (v : Float32) : Float32 :=
  let a := minF v 0.99
  powf ((0.2713 * 100 * a) / (1 - a)) (1 / 0.42)

def achromatic (j : Float32) (p : JMH) := powf (j * (1/100)) (f32of p.invCz)

def aabToRgb (p : JMH) (a x y : Float32) : List FB :=
  let cone := m3vec p.aabToCone [fbits a, fbits x, fbits y]
  m3vec p.camToRgb (cone.map fun u =>
    let v := f32of u
    fbits (signF (coneInvAbs (absF v)) v))

/-- Probe 50,100,...,1250. At 1300 the C loop stops without a probe.
    A width of 50 first falls below 0.01 after 13 halvings. -/
def boundary (outside : Float32 → Bool) : Float32 := Id.run do
  let mut low : Float32 := 0
  let mut high : Float32 := 50
  for _ in [:25] do
    if outside high then break
    low := high
    high := high + 50
  for _ in [:13] do
    let mid := (high + low) / 2
    if outside mid then high := mid else low := mid
  return high

theorem bisection_resolution : 50 * 100 ≤ 2^13 ∧ 2^12 < 50 * 100 := by decide

def reachAt (p : JMH) (limitJ hue : Float32) : Float32 :=
  let (c, s) := trig hue
  let a := achromatic limitJ p
  boundary fun m => (aabToRgb p a (m*c) (m*s)).any (fun u => f32of u < 0)

abbrev Reach := Vector Float32 363

/-- The nominal samples occupy slots 1 through 360. -/
def padded (v : Vector Float32 360) : Reach :=
  Vector.ofFn fun i => v[(i.val + 359) % 360]'(Nat.mod_lt _ (by decide))

theorem padding (v : Vector Float32 360) :
    (padded v)[0] = v[359] ∧ (padded v)[361] = v[0] ∧ (padded v)[362] = v[1] := by
  simp [padded]

theorem nominal (v : Vector Float32 360) (i : Nat) (hi : i < 360) :
    (padded v)[i+1] = v[i] := by
  simp [padded]
  congr 1
  omega

def makeReach (p : JMH) (limitJ : Float32) : Reach :=
  padded (Vector.ofFn fun i => reachAt p limitJ (Float32.ofNat i.val))

/-- Keep the integer index bounded independently of the extern float primitives. -/
def base (u : Float32) := min 359 (truncToIntF u).toNat

theorem lookup_bounds (u : Float32) :
    1 ≤ base u + 1 ∧ base u + 1 ≤ 360 ∧ base u + 2 ≤ 361 := by
  unfold base
  omega

/-- The upper neighbour at the seam is sample zero. Both endpoints
    correspond to the nominal hue ring, for any computed base. -/
theorem lookup_pair (v : Vector Float32 360) (u : Float32) :
    let i := base u
    (padded v)[i + 1]'(by have := lookup_bounds u; omega) =
      v[i]'(by have := lookup_bounds u; omega) ∧
    (padded v)[i + 2]'(by have := lookup_bounds u; omega) =
      v[(i+1) % 360]'(Nat.mod_lt _ (by decide)) := by
  have := lookup_bounds u
  constructor
  · exact nominal v _ (by omega)
  · simp [padded]
    congr 1
    omega

def lookup (rt : Reach) (h : Float32) : Float32 :=
  let u := if !(h >= 0) then 0 else minF h (360 - 0.001)
  have := lookup_bounds u
  let a := rt[base u + 1]'(by omega)
  let b := rt[base u + 2]'(by omega)
  (b - a) * (u - Float32.ofNat (base u)) + a

structure State where
  input : JMH
  tone : ToneScale
  chroma : ChromaC
  limitJ : Float32
  reach : Reach

def init (peak : FB) : Option State := do
  let input ← initJmh AP0_PRIM
  let reach ← initJmh ap1Prim
  let limitJ := f32of (yToJ peak input)
  let t := initTonescale peak
  return ⟨input, t, initChroma peak t, limitJ, makeReach reach limitJ⟩

def toneJ (st : State) (inverse : Bool) (j : Float32) : Float32 :=
  let p := st.input
  let t := st.tone
  let a := achromatic (absF j) p
  let y := coneInvAbs (f32of p.aWJ * a) / f32of p.fLn
  let output := if inverse then
      let z := maxF 0 (minF (f32of t.invLimit) (y / 100))
      let f := 0.5 * (z + sqrtf (z * (z + 4 * f32of t.t1)))
      if f > 0 then f32of t.s2 / (powf (f32of t.m2 / f) (1 / f32of t.g) - 1) else 0
    else
      let f := f32of t.m2 * powf (y / (y + f32of t.s2)) (f32of t.g)
      maxF 0 (f*f / (f + f32of t.t1)) * f32of t.nR
  signF (f32of (yToJAbs (fbits (if inverse then output else absF output)) p)) j

def chromaNorm (h scale : Float32) : Float32 :=
  let (c, s) := trig h
  let c2 := 2*c*c - 1
  let s2 := 2*c*s
  let c3 := 4*c*c*c - 3*c
  let s3 := 3*s - 4*s*s*s
  (11.34072*c + 16.46899*c2 + 7.88380*c3 + 14.66441*s +
    (-6.37224)*s2 + 9.19364*s3 + 77.12896) * scale

def toe (inverse : Bool) (x limit k1in k2in : Float32) : Float32 :=
  if x > limit then x else
    let k2 := maxF k2in 0.001
    let k1 := sqrtf (k1in*k1in + k2*k2)
    let k3 := (limit + k1) / (limit + k2)
    if inverse then (x*x + k1*x) / (k3 * (x + k2)) else
      let mb := k3*x - k1
      let mac := k2*k3*x
      0.5 * (mb + sqrtf (mb*mb + 4*mac))

/-- j is the original lightness and ts is the tone-mapped lightness
    in both directions. The bypass differs for nonpositive j. -/
def compress (st : State) (inverse : Bool) (j ts m h : Float32) : Float32 :=
  if !(m != 0 && j > 0) then (if inverse then 0 else m) else
    let cc := st.chroma
    let norm := chromaNorm h (f32of cc.scale)
    let nj := ts / st.limitJ
    let sn := maxF 0 (1 - nj)
    let gammaInv := 1 / f32of modelGamma
    let limit := powf nj gammaInv * lookup st.reach h / norm
    let sat := fun v => limit - toe inverse (limit - v) (limit - 0.001)
      (sn * f32of cc.sat) (sqrtf (nj*nj + f32of cc.satThr))
    let comp := fun v => toe inverse v limit (nj * f32of cc.compr) sn
    if inverse then sat (comp (m / norm)) * norm * powf (j / ts) gammaInv
    else comp (sat (m * powf (ts / j) gammaInv / norm)) * norm

theorem nonpositive_lightness (st : State) (j ts m h : Float32) (hj : ¬ j > 0) :
    compress st false j ts m h = m ∧ compress st true j ts m h = 0 := by
  simp [compress, hj]

def apply (st : State) (inverse : Bool) (j m h : Float32) : Float32 × Float32 × Float32 :=
  let hue := wrapHue h
  let out := toneJ st inverse j
  let (orig, ts) := if inverse then (out, j) else (j, out)
  (out, compress st inverse orig ts m hue, hue)

end Tocio.Aces2Tone
