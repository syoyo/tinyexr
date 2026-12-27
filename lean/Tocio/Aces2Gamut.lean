/-
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause

  Structural properties of the six chromatic cube corners used by the
  ACES 2.0 gamut table construction.
-/
import Tocio.Aces2Tone
import Tocio.Float32ModelOrder
import Tocio.Float32OrderKey

namespace Tocio.Aces2Gamut

def corner (i : Nat) : Bool × Bool × Bool :=
  ((i + 1) % 6 < 3, (i + 5) % 6 < 3, (i + 3) % 6 < 3)

theorem corner_values : (List.range 6).map corner =
    [(true,false,false), (true,true,false), (false,true,false),
     (false,true,true), (false,false,true), (true,false,true)] := by decide

def rotate (start i : Nat) : Nat := (i + start) % 6

theorem rotate_bounds (start i : Nat) : rotate start i < 6 := by
  exact Nat.mod_lt _ (by decide)

theorem rotate_injective (start i j : Nat) (hi : i < 6) (hj : j < 6)
    (h : rotate start i = rotate start j) : i = j := by
  unfold rotate at h
  omega

abbrev Point := Float32 × Float32 × Float32

def cube (i : Nat) (scale : Float32) : Point :=
  let (r, g, b) := corner i
  (if r then scale else 0, if g then scale else 0, if b then scale else 0)

def rgbAab (j : JMH) (v : Point) : List FB :=
  m3vec j.coneToAab ((m3vec j.rgbToCam [fbits v.1, fbits v.2.1, fbits v.2.2]).map coneFwd)

def rgbJmh (j : JMH) (v : Point) : Point :=
  -- The scalar RGB-to-JMh kernel only depends on the supplied JMH matrix.
  let aab := rgbAab j v
  let l := fuget aab 0
  if f32of l ≤ 0 then (0, 0, 0) else
    let a := f32of (fuget aab 1)
    let b := f32of (fuget aab 2)
    let h := 180 * Aces2Params.atan2 b a / 3.14159265358979
    (f32of (achromaticNToJ l j.cz), sqrtf (a*a + b*b), if h < 0 then h + 360 else h)

/-- The fuel cap bounds the model. C loops until the Float32 interval
    is at most 0.001 or the target is met. The differential checks below
    exercise termination for their fixture inputs. -/
def reachSearch (j : JMH) (limit : Float32) (i : Nat) : Nat → Float32 → Float32 → Option Float32
  | 0, _, _ => none
  | fuel + 1, lower, upper =>
    if !(upper - lower > 0.001) then some upper else
      let mid := (lower + upper) / 2
      let a := f32of (fuget (rgbAab j (cube i mid)) 0)
      if a == limit then some mid
      else if a < limit then reachSearch j limit i fuel mid upper
      else reachSearch j limit i fuel lower mid

/-- More fuel preserves a successful search and its exact result. -/
theorem reachSearch_stable (j : JMH) (limit : Float32) (i fuel : Nat)
    (lower upper result : Float32) (h : reachSearch j limit i fuel lower upper = some result)
    (extra : Nat) : reachSearch j limit i (fuel + extra) lower upper = some result := by
  induction fuel generalizing lower upper with
  | zero => simp [reachSearch] at h
  | succ fuel ih =>
    simp only [Nat.succ_add, reachSearch] at h ⊢
    split at h <;> split <;> simp_all
    all_goals split at h <;> split <;> simp_all
    all_goals split at h <;> split <;> simp_all

/-- A decreasing interval rank proves termination within the supplied fuel.
    The rank premise is explicit because Float32 operations are externs. -/
theorem reachSearch_terminates_of_rank (j : JMH) (limit : Float32) (i : Nat)
    (rank : Float32 → Float32 → Nat)
    (progress : ∀ lower upper,
      upper - lower > 0.001 →
      let mid := (lower + upper) / 2
      let value := f32of (fuget (rgbAab j (cube i mid)) 0)
      (value == limit) = false →
      (if value < limit then rank mid upper else rank lower mid) < rank lower upper)
    (fuel : Nat) (lower upper : Float32) (bound : rank lower upper < fuel) :
    ∃ result, reachSearch j limit i fuel lower upper = some result := by
  induction fuel generalizing lower upper with
  | zero => omega
  | succ fuel ih =>
    rw [reachSearch]
    split
    · exact ⟨upper, rfl⟩
    · rename_i active
      dsimp only
      split
      · exact ⟨_, rfl⟩
      · rename_i diff
        have hp := progress lower upper (by simpa using active)
        simp only at hp
        have hp := hp (by simpa using diff)
        split
        · apply ih
          simp_all
          omega
        · apply ih
          simp_all
          omega

/-- A rank only needs to decrease on reachable intervals. The invariant
    carries the finite, nonnegative and bounded-input facts needed by a
    concrete Float32 proof; it need not hold for arbitrary bit patterns. -/
theorem reachSearch_terminates_of_invariant_rank
    (j : JMH) (limit : Float32) (i : Nat)
    (inv : Float32 → Float32 → Prop) (rank : Float32 → Float32 → Nat)
    (step : ∀ lower upper, inv lower upper → upper - lower > 0.001 →
      let mid := (lower + upper) / 2
      let value := f32of (fuget (rgbAab j (cube i mid)) 0)
      (value == limit) = false →
      let next := if value < limit then (mid, upper) else (lower, mid)
      inv next.1 next.2 ∧ rank next.1 next.2 < rank lower upper)
    (fuel : Nat) (lower upper : Float32) (hinv : inv lower upper)
    (bound : rank lower upper < fuel) :
    ∃ result, reachSearch j limit i fuel lower upper = some result := by
  induction fuel generalizing lower upper with
  | zero => omega
  | succ fuel ih =>
    rw [reachSearch]
    split
    · exact ⟨upper, rfl⟩
    · rename_i active
      dsimp only
      split
      · exact ⟨_, rfl⟩
      · rename_i diff
        have hp := step lower upper hinv (by simpa using active)
          (by simpa using diff)
        split
        · apply ih <;> simp_all
          omega
        · apply ih <;> simp_all
          omega

/-- IEEE-754 binary32 bit patterns are strictly order-preserving on
 * nonnegative finite values with a clear sign bit (positive zero included,
 * negative zero excluded). Proved from Lean 4's `Float32.toModel` in
 * `Tocio.Float32ModelOrder.bitsMonotone_proved`. -/
def BitsMonotone : Prop :=
  ∀ a b : Float32, a.toBits.toNat < 0x80000000 → a < b → b.toBits.toNat < 0x80000000 →
    a.toBits.toNat < b.toBits.toNat

theorem bitsMonotone_of_model : BitsMonotone :=
  Float32ModelOrder.bitsMonotone_proved

/-- The midpoint used by `reachSearch` stays strictly inside an active
 * interval `[lower, upper]` of nonnegative finite input values. -/
def MidpointInterior : Prop :=
  ∀ lower upper : Float32, 0 ≤ lower → upper ≤ 1000 → upper - lower > 0.001 →
    let mid := (lower + upper) / 2
    0 ≤ mid ∧ mid ≤ 1000 ∧ lower < mid ∧ mid < upper

/-- Single remaining IEEE addition/rounding obligation behind
 * `MidpointInterior`: the exact-sum half-ULP bound on `(lower + upper) / 2`
 * for active search intervals. Unlike `MidpointInterior`, it does not ask
 * for the trivial outer bounds `0 ≤ mid` and `mid ≤ 1000`, which are proved
 * below from the strict-interior inequalities and the proved total order. -/
def AddHalfUlpBound : Prop :=
  ∀ lower upper : Float32, 0 ≤ lower → upper ≤ 1000 → upper - lower > 0.001 →
    let mid := (lower + upper) / 2
    lower < mid ∧ mid < upper

theorem MidpointInterior_of_add_bound (h : AddHalfUlpBound) : MidpointInterior := by
  intro lower upper hlo hhi hgap
  let mid := (lower + upper) / 2
  have hm := h lower upper hlo hhi hgap
  have hmid_nonNaN := _root_.Tocio.OrderKey.nonNaN_of_lt_right lower mid hm.1
  have hlow_nonNaN := _root_.Tocio.OrderKey.nonNaN_of_lt_left lower mid hm.1
  have hupp_nonNaN := _root_.Tocio.OrderKey.nonNaN_of_lt_right mid upper hm.2
  have hlo' : ¬ lower < 0 :=
    _root_.Tocio.OrderKey.not_gt_of_le_bool 0 lower
      _root_.Tocio.OrderKey.nonNaN_zero hlow_nonNaN hlo
  have hhi' : ¬ 1000 < upper :=
    _root_.Tocio.OrderKey.not_gt_of_le_bool upper 1000
      hupp_nonNaN _root_.Tocio.OrderKey.nonNaN_thousand hhi
  refine ⟨?_, ?_, hm.1, hm.2⟩
  · apply _root_.Tocio.OrderKey.le_bool_of_not_gt 0 mid
      _root_.Tocio.OrderKey.nonNaN_zero hmid_nonNaN
    intro hmid0
    exact hlo' (_root_.Tocio.OrderKey.lt_trans_all lower mid 0 hm.1 hmid0)
  · apply _root_.Tocio.OrderKey.le_bool_of_not_gt mid 1000
      hmid_nonNaN _root_.Tocio.OrderKey.nonNaN_thousand
    intro h1000
    exact hhi' (_root_.Tocio.OrderKey.lt_trans_all 1000 mid upper h1000 hm.2)

/-- Concrete bit-span rank: the number of binary32 encodings between the
 * interval endpoints. -/
def intervalRank (lower upper : Float32) : Nat :=
  upper.toBits.toNat - lower.toBits.toNat

/-- With a strictly interior midpoint and monotone binary32 bit encoding,
 * `reachSearch` terminates within `intervalRank lower upper + 1` fuel steps
 * on any interval in `[0, 1000]`, independent of the searched luminance. -/
theorem reachSearch_terminates_of_float32
    (hmid : MidpointInterior)
    (lower upper : Float32) (hlo : 0 ≤ lower) (hhi : upper ≤ 1000)
    (hlo_bit : lower.toBits.toNat < 0x80000000)
    (hhi_bit : upper.toBits.toNat < 0x80000000) :
    ∃ result, reachSearch j limit i (intervalRank lower upper + 1) lower upper = some result := by
  have hconv := reachSearch_terminates_of_invariant_rank j limit i
    (fun lower upper => 0 ≤ lower ∧ upper ≤ 1000 ∧
      lower.toBits.toNat < 0x80000000 ∧ upper.toBits.toNat < 0x80000000)
    intervalRank
    (by
      intro lo hi i0 hinv active _
      dsimp only at active ⊢
      have hm := hmid lo hi i0.1 i0.2.1 hinv
      have hac0 : (0 : Float32) ≤ active := by simpa [active] using hm.1
      have hac1 : active ≤ (1000 : Float32) := by simpa [active] using hm.2.1
      have hmlo : lo < active := by simpa [active] using hm.2.2.1
      have hmhi : active < hi := by simpa [active] using hm.2.2.2
      have hacbit : active.toBits.toNat < 0x80000000 :=
        Float32ModelOrder.sign_bit_of_lt lo active i0.2.2.1 hmlo
      have hamono := bitsMonotone_of_model lo active i0.2.2.1 hmlo hacbit
      have hbmono := bitsMonotone_of_model active hi hacbit hmhi i0.2.2.2
      intro _
      split
      · constructor
        · exact ⟨hac0, i0.2.1, hacbit, i0.2.2.2⟩
        · unfold intervalRank
          exact Nat.sub_lt_sub_left (Nat.lt_trans hamono hbmono) hamono
      · constructor
        · exact ⟨i0.1, hac1, i0.2.2.1, hacbit⟩
        · unfold intervalRank
          exact Nat.sub_lt_sub_right (Nat.le_of_lt hamono) hbmono)
    (intervalRank lower upper + 1) lower upper
    ⟨hlo, hhi, hlo_bit, hhi_bit⟩ (by omega)
  simpa using hconv

/-- Termination from the single IEEE add-rounding/midpoint bound. -/
theorem reachSearch_terminates_of_add_bound
    (hadd : AddHalfUlpBound)
    (lower upper : Float32) (hlo : 0 ≤ lower) (hhi : upper ≤ 1000)
    (hlo_bit : lower.toBits.toNat < 0x80000000)
    (hhi_bit : upper.toBits.toNat < 0x80000000) :
    ∃ result, reachSearch j limit i (intervalRank lower upper + 1) lower upper = some result :=
  reachSearch_terminates_of_float32 (MidpointInterior_of_add_bound hadd)
    lower upper hlo hhi hlo_bit hhi_bit

/-- A missing result denotes a search that used all its fuel. -/
def reachCorners (j : JMH) (limJ maxsrc : Float32) : Option (Array Point) := do
  let limA := Aces2Tone.achromatic limJ j
  let points ← (List.range 6).mapM fun i => do
    let upper ← reachSearch j limA i 64 0 maxsrc
    return rgbJmh j (cube i upper)
  return points.toArray

def limitingCorners (j : JMH) (peak : Float32) : Array Point :=
  (List.range 6).toArray.map fun i => rgbJmh j (cube i ((1 * peak) / 100))

def ordered (v : Array Point) : Array Point := Id.run do
  let mut mn := 0
  for i in [0:6] do
    if (v[i]?.getD (0,0,0)).2.2 < (v[mn]?.getD (0,0,0)).2.2 then mn := i
  let a := (List.range 6).map fun i => v[(i + mn) % 6]?.getD (0,0,0)
  let first := a.head!
  let last := a.getLast!
  return #[(last.1,last.2.1,last.2.2 - 360)] ++ a.toArray ++
    #[(first.1,first.2.1,first.2.2 + 360)]

/-- Merge the six nominal hue entries. Equal hues consume both inputs,
    matching extract_sorted_hues. The sentinel entries are not emitted. -/
def mergeHues : List Float32 → List Float32 → List Float32
  | [], ys => ys
  | xs, [] => xs
  | x :: xs, y :: ys =>
    if x == y then x :: mergeHues xs ys
    else if x < y then x :: mergeHues xs (y :: ys)
    else y :: mergeHues (x :: xs) ys
termination_by xs ys => xs.length + ys.length

/-- The merge cannot emit more entries than the two input lists contain. -/
theorem merge_length (xs ys : List Float32) :
    (mergeHues xs ys).length ≤ xs.length + ys.length := by
  induction xs, ys using mergeHues.induct with
  | case1 ys => simp [mergeHues]
  | case2 x xs => simp [mergeHues]
  | case3 x xs y ys heq ih =>
    simp only [mergeHues, heq, ↓reduceIte, List.length_cons]
    omega
  | case4 x xs y ys hne hlt ih =>
    simp [mergeHues, hne, hlt]
    simp only [List.length_cons] at *
    omega
  | case5 x xs y ys hne hlt ih =>
    simp [mergeHues, hne, hlt]
    simp only [List.length_cons] at *
    omega

/-- Two six-corner inputs fit the C buffer of twelve hues. -/
theorem merge_fits (xs ys : List Float32) (hx : xs.length = 6)
    (hy : ys.length = 6) : (mergeHues xs ys).length ≤ 12 := by
  have h := merge_length xs ys
  omega

/-- Every emitted hue comes from an input, even when equal heads coalesce. -/
theorem merge_mem (a b : List Float32) (x : Float32) :
    x ∈ mergeHues a b → x ∈ a ∨ x ∈ b := by
  induction a, b using mergeHues.induct with
  | case1 ys => simp [mergeHues]
  | case2 y ys => simp [mergeHues]
  | case3 y ys z zs heq ih =>
    simp only [mergeHues, heq, ↓reduceIte, List.mem_cons] at *
    intro h
    rcases h with rfl | h
    · exact Or.inl (Or.inl rfl)
    · rcases ih h with h | h <;> simp_all
  | case4 y ys z zs heq hlt ih =>
    simp [mergeHues, heq, hlt] at *
    intro h
    rcases h with rfl | h
    · exact Or.inl (Or.inl rfl)
    · rcases ih h with h | h <;> simp_all
  | case5 y ys z zs heq hlt ih =>
    simp [mergeHues, heq, hlt] at *
    intro h
    rcases h with rfl | h
    · exact Or.inr (Or.inl rfl)
    · rcases ih h with h | h <;> simp_all

/-- Sorting follows from explicit comparison laws on the input domain.
    The hypotheses isolate the Float32 primitive correspondence. -/
theorem merge_sorted (r : Float32 → Float32 → Prop) (valid : Float32 → Prop)
    (trans : ∀ a b c, valid a → valid b → valid c → r a b → r b c → r a c)
    (eqcmp : ∀ a b, valid a → valid b → (a == b) = true → r a b ∧ r b a)
    (ltcmp : ∀ a b, valid a → valid b → (a < b) → r a b)
    (gtcmp : ∀ a b, valid a → valid b → ¬(a == b) = true → ¬ a < b → r b a)
    (a b : List Float32) (ha : a.Pairwise r) (hb : b.Pairwise r)
    (va : ∀ x ∈ a, valid x) (vb : ∀ x ∈ b, valid x) :
    (mergeHues a b).Pairwise r := by
  induction a, b using mergeHues.induct with
  | case1 ys => simpa [mergeHues] using hb
  | case2 y ys => simpa [mergeHues] using ha
  | case3 x xs y ys heq ih =>
    have hx := List.pairwise_cons.mp ha
    have hy := List.pairwise_cons.mp hb
    have vx := List.forall_mem_cons.mp va
    have vy := List.forall_mem_cons.mp vb
    rw [mergeHues]
    simp only [heq, ↓reduceIte, List.pairwise_cons]
    refine ⟨?_, ih hx.2 hy.2 vx.2 vy.2⟩
    intro z hz
    rcases merge_mem xs ys z hz with hz | hz
    · exact hx.1 z hz
    · exact trans x y z vx.1 vy.1 (vb z (by simp [hz]))
        (eqcmp x y vx.1 vy.1 heq).1 (hy.1 z hz)
  | case4 x xs y ys heq hlt ih =>
    have hx := List.pairwise_cons.mp ha
    have vx := List.forall_mem_cons.mp va
    have vy := List.forall_mem_cons.mp vb
    rw [mergeHues]
    simp only [heq, Bool.false_eq_true, ↓reduceIte, hlt, List.pairwise_cons]
    refine ⟨?_, ih hx.2 hb vx.2 vb⟩
    intro z hz
    rcases merge_mem xs (y :: ys) z hz with hz | hz
    · exact hx.1 z hz
    · rcases List.mem_cons.mp hz with rfl | hz
      · exact ltcmp _ _ vx.1 vy.1 hlt
      · exact trans x y z vx.1 vy.1 (vb z (by simp [hz]))
          (ltcmp x y vx.1 vy.1 hlt) ((List.pairwise_cons.mp hb).1 z hz)
  | case5 x xs y ys heq hlt ih =>
    have hy := List.pairwise_cons.mp hb
    have vx := List.forall_mem_cons.mp va
    have vy := List.forall_mem_cons.mp vb
    rw [mergeHues]
    simp only [heq, Bool.false_eq_true, ↓reduceIte, hlt, List.pairwise_cons]
    refine ⟨?_, ih ha hy.2 va vy.2⟩
    intro z hz
    rcases merge_mem (x :: xs) ys z hz with hz | hz
    · rcases List.mem_cons.mp hz with rfl | hz
      · exact gtcmp _ _ vx.1 vy.1 heq hlt
      · exact trans y x z vy.1 vx.1 (va z (by simp [hz]))
          (gtcmp x y vx.1 vy.1 heq hlt) ((List.pairwise_cons.mp ha).1 z hz)
    · exact hy.1 z hz

/-- C's hue knot allocation and padded 360-entry interpolation table. -/
def hueTable (hues : List Float32) : Option (Vector Float32 363) := Id.run do
  if hues.isEmpty || hues.length > 12 then return none
  let h := hues.toArray
  let mut counts : Array Nat := #[]
  let mut previous := 0xffffffff
  let mut minimum := if h[0]! == 0 then 0 else 1
  for i in [:h.size] do
    let value := h[i]!
    if !(value ≥ 0 && value < 8388608) then return none
    let mut ni := (truncToIntF (value + 0.5)).toNat
    ni := min 359 (max minimum ni)
    if previous == ni then
      if i > 1 && counts[i-2]! != counts[i-1]! - 1 then
        counts := counts.set! (i-1) (counts[i-1]! - 1)
      else ni := ni + 1
    counts := counts.push (min ni 359)
    previous := ni
    minimum := ni
  let mut values : Array Float32 := #[]
  let mut total := 0
  for i in [:h.size] do
    let next := counts[i]!
    if next < total then return none
    let samples := next - total
    let low : Float32 := if i == 0 then 0 else h[i-1]!
    let delta := (h[i]! - low) / Float32.ofNat samples
    for k in [:samples] do
      values := values.push (low + Float32.ofNat k * delta)
    total := next
  let samples := 360 - total
  let low := h[h.size-1]!
  let delta := (360 - low) / Float32.ofNat samples
  for k in [:samples] do
    values := values.push (low + Float32.ofNat k * delta)
  if values.size != 360 then return none
  let result := #[values[359]! - 360] ++ values ++ #[values[0]! + 360, values[1]! + 360]
  if hsize : result.size = 363 then return some ⟨result, hsize⟩ else return none

def orderedRgb (peak : Float32) (j : JMH) : Array Point := Id.run do
  let v := limitingCorners j peak
  let mut mn := 0
  for i in [0:6] do
    if (v[i]?.getD (0,0,0)).2.2 < (v[mn]?.getD (0,0,0)).2.2 then mn := i
  let a := (List.range 6).map fun i => cube ((i + mn) % 6) (peak / 100)
  return #[a.getLast!] ++ a.toArray ++ #[a.head!]

def lerpPoint (a b : Point) (t : Float32) : Point :=
  ((b.1-a.1)*t+a.1, (b.2.1-a.2.1)*t+a.2.1, (b.2.2-a.2.2)*t+a.2.2)

def displayCusp (j : JMH) (rgb corners : Array Point) (hue : Float32)
    (prev : Nat × Float32) : Option ((Float32 × Float32) × (Nat × Float32)) := Id.run do
  let mut upper := 1
  for i in [1:8] do
    if (corners[i]?.getD (0,0,0)).2.2 > hue then
      upper := i
      break
  let lower := upper - 1
  let lc := corners[lower]?.getD (0,0,0)
  let uc := corners[upper]?.getD (0,0,0)
  if lc.2.2 == hue then return some ((lc.1, lc.2.1), prev)
  let cl := rgb[lower]?.getD (0,0,0)
  let cu := rgb[upper]?.getD (0,0,0)
  let mut lo := if upper == prev.1 then prev.2 else 0
  let mut hi : Float32 := 1
  for _ in [:64] do
    if !(hi - lo > 1e-7) then break
    let mid := (lo + hi) / 2
    let p := rgbJmh j (lerpPoint cl cu mid)
    if p.2.2 < lc.2.2 then hi := mid
    else if p.2.2 ≥ uc.2.2 then lo := mid
    else if p.2.2 > hue then hi := mid
    else lo := mid
  if hi - lo > 1e-7 then return none
  let mid := (lo + hi) / 2
  let p := rgbJmh j (lerpPoint cl cu mid)
  return some ((p.1, p.2.1), (upper, mid))

def cuspTable (j : JMH) (peak : Float32) (hues : Vector Float32 363) :
    Option (Vector (Float32 × Float32) 363) := Id.run do
  let rgb := orderedRgb peak j
  let corners := ordered (limitingCorners j peak)
  let mut values : Array (Float32 × Float32) := #[]
  let mut prev : Nat × Float32 := (0,0)
  for i in [1:361] do
    let some (v, next) := displayCusp j rgb corners hues[i]! prev | return none
    values := values.push (v.1, v.2 * (1 + 0.27 * 0.12))
    prev := next
  let out := #[values[359]!] ++ values ++ #[values[0]!, values[1]!]
  if h : out.size = 363 then return some ⟨out, h⟩ else return none

def maxF (a b : Float32) := if a > b then a else b
def minF (a b : Float32) := if a < b then a else b
def absF (a : Float32) := if a < 0 then -a else a
def lerp (a b t : Float32) := (b-a)*t+a

def focusGain (j threshold lim distance : Float32) : Float32 :=
  let gain := lim * distance
  if j > threshold then
    let adj := log2f ((lim-threshold) / maxF 0.0001 (lim-j)) * 0.30102999566398120
    gain * (adj*adj + 1)
  else gain

def intersect (j m focus maxJ gain : Float32) : Float32 :=
  let ms := m/gain
  let a := ms/focus
  if j < focus then
    let b := 1-ms
    let c := -j
    (-2)*c / (b + sqrtf (b*b - 4*a*c))
  else
    let b := -(1+ms+maxJ*a)
    let c := maxJ*ms+j
    (-2)*c / (b - sqrtf (b*b - 4*a*c))

def slope (j focus maxJ gain : Float32) : Float32 :=
  (if j < focus then j else maxJ-j) * (j-focus) / (focus*gain)

def boundaryM (j slope invGamma jmax mmax jref : Float32) : Float32 :=
  let shifted := jref * powf (j/jref) invGamma
  shifted*mmax/(jmax-slope*mmax)

def smoothMin (a b ref : Float32) : Float32 :=
  let ss := 0.12*ref
  let h := maxF (ss-absF (a-b)) 0 / ss
  minF a b - h*h*h*ss*(1/6)

def boundary (cj cm jmax top bottom jis sl jic : Float32) : Float32 :=
  let lower := boundaryM jis sl bottom cj cm jic
  let upper := boundaryM (jmax-jis) (-sl) top (jmax-cj) cm (jmax-jic)
  smoothMin lower upper cm

def gammaTable (p : JMH) (peak lim mid focusDist bottom : Float32)
    (hues : Vector Float32 363) (cusps : Vector (Float32 × Float32) 363) :
    Option (Vector Float32 363) := Id.run do
  let mut result : Array Float32 := #[]
  for i in [1:361] do
    let h := hues[i]!
    let (cj, cm) := cusps[i]!
    let threshold := lerp cj lim 0.3
    let focus := lerp cj mid (minF 1 (1.3-cj/lim))
    let tests := ([0.01,0.1,0.5,0.8,0.99] : List Float32).map fun t =>
      let j := lerp cj lim t
      let gain := focusGain j threshold lim focusDist
      let ji := intersect j cm focus lim gain
      (ji, slope ji focus lim gain, intersect cj cm focus lim gain)
    let outside := fun (g : Float32) => tests.all fun (ji,sl,jic) =>
      let m := boundary cj cm lim (1/g) bottom ji sl jic
      let j := ji + sl*m
      let (c,s) := Aces2Tone.trig h
      let a := Aces2Tone.achromatic j p
      (Aces2Tone.aabToRgb p a (m*c) (m*s)).any (fun x => f32of x > peak / 100)
    let mut low : Float32 := 0
    let mut high : Float32 := 0.4
    for _ in [:13] do
      if !(high < 5) || outside high then break
      low := high
      high := high + 0.4
    if high < 5 && !outside high then return none
    for _ in [:64] do
      if !(high-low > 1e-5) then break
      let x := (high+low)/2
      if outside x then high := x else low := x
    if high-low > 1e-5 then return none
    result := result.push (1/high)
  let out := #[result[359]!] ++ result ++ #[result[0]!, result[1]!]
  if hs : out.size = 363 then return some ⟨out, hs⟩ else return none

def searchRange (hues : Vector Float32 363) : Int × Int := Id.run do
  let mut lo : Int := 0
  let mut hi : Int := 1
  for i in [1:361] do
    let pos := 1 + (truncToIntF hues[i]!).toNat
    let delta := (Int.ofNat i) - Int.ofNat pos
    if delta < lo then lo := delta
    if delta + 1 > hi then hi := delta + 1
  return (lo, hi)

def hueIntervalRaw (h : Float32) (table : Vector Float32 363) (range : Int × Int) : Nat := Id.run do
  let hs := if !(h ≥ 0) then 0 else minF h 359
  let mut i := 1 + (truncToIntF hs).toNat
  let mut lo := max 0 (Int.ofNat i + range.1)
  let mut hi := min 361 (Int.ofNat i + range.2)
  for _ in [:16] do
    if !(lo + 1 < hi) then break
    if h > table[i]! then lo := Int.ofNat i else hi := Int.ofNat i
    i := ((lo + hi) / 2).toNat
  return hi.toNat

def hueInterval (h : Float32) (table : Vector Float32 363) (range : Int × Int) : Nat :=
  min 361 (max 1 (hueIntervalRaw h table range))

/-- One bisection step of `hueIntervalRaw`, with explicit Int indices. -/
def hueIntervalStep (h : Float32) (table : Vector Float32 363)
    (lo hi i : Int) : Int × Int × Int :=
  if h > table[i.toNat]! then
    let m := (i + hi) / 2
    (i, hi, m)
  else
    let m := (lo + i) / 2
    (lo, i, m)

/-- A bisection step keeps its indices inside the 363-element table and
 * never moves the upper endpoint past the previous one, whatever the
 * Float32 comparison returns. -/
theorem hueIntervalStep_bounds (h : Float32) (table : Vector Float32 363)
    (lo hi i : Int) (hlo : 0 ≤ lo) (hhi : hi ≤ 361) (hord : lo + 1 < hi)
    (hi0 : lo ≤ i) (ihi : i ≤ hi) :
    let s := hueIntervalStep h table lo hi i
    0 ≤ s.1 ∧ s.2.1 ≤ 361 ∧ s.1 ≤ s.2.2 ∧ s.2.2 ≤ s.2.1 := by
  by_cases hgr : h > table[i.toNat]! <;>
    simp [hueIntervalStep, hgr]
  all_goals omega

/-- The binary-search loop of `hueIntervalRaw` with explicit fuel and Int
 * indices, so its structural invariants are provable without any Float32
 * kernel equation. -/
def hueIntervalLoop (fuel : Nat) (h : Float32) (table : Vector Float32 363)
    (lo hi i : Int) : Nat :=
  match fuel with
  | 0 => hi.toNat
  | fuel + 1 =>
    if !(lo + 1 < hi) then hi.toNat
    else
      let s := hueIntervalStep h table lo hi i
      hueIntervalLoop fuel h table s.1 s.2.1 s.2.2

/-- Every reachable state of the hue binary search keeps its table indices
 * inside the 363-element table, whatever the Float32 comparison returns, and
 * every returned `hi` is in `0..361`. -/
theorem hueIntervalLoop_bounds (fuel : Nat) (h : Float32) (table : Vector Float32 363)
    (lo hi i : Int) (hlo : 0 ≤ lo) (hhi : hi ≤ 361)
    (hi0 : lo ≤ i) (ihi : i ≤ hi) :
    hueIntervalLoop fuel h table lo hi i ≤ 361 := by
  induction fuel generalizing lo hi i with
  | zero => simp [hueIntervalLoop]; omega
  | succ fuel ih =>
    rw [hueIntervalLoop]
    split
    · omega
    · rename_i hactive
      have hcond : lo + 1 < hi := by simpa using hactive
      have hs := hueIntervalStep_bounds h table lo hi i hlo hhi hcond hi0 ihi
      dsimp only
      exact ih _ _ _ hs.1 hs.2.1 hs.2.2.1 hs.2.2.2

/-- The saturated endpoint always has a valid predecessor and successor
    in the 363-element table, independent of float conversion behaviour. -/
theorem hueInterval_bounds (h : Float32) (table : Vector Float32 363)
    (range : Int × Int) : 1 ≤ hueInterval h table range ∧ hueInterval h table range ≤ 361 := by
  unfold hueInterval
  constructor <;> omega

/-- `hueIntervalLoop` started on the clamped hue and the `searchRange`
 * window (`range.1 ≤ 0 ≤ range.2`) returns a valid table index in `0..361`. -/
theorem hueIntervalLoop_start_bounds (h : Float32) (table : Vector Float32 363)
    (range : Int × Int) (fuel : Nat) (i0 : Int)
    (hr1 : range.1 ≤ 0) (hr2 : 0 ≤ range.2) (hi0_ge : 1 ≤ i0) (hi0_le : i0 ≤ 361) :
    hueIntervalLoop fuel h table (max 0 (i0 + range.1)) (min 361 (i0 + range.2)) i0 ≤ 361 := by
  apply hueIntervalLoop_bounds <;> omega

/-- Total-order laws of the extern Float32 comparisons used by the hue merge.
 * These hold for IEEE-754 binary32 comparisons (with canonical NaN absent
 * from the hue tables), but are not kernel equations in Lean 4.35. -/
structure Float32Order where
  beq_iff : ∀ a b : Float32, (a == b) = true ↔ ¬ a < b ∧ ¬ b < a
  total : ∀ a b : Float32, (a == b) = true ∨ a < b ∨ b < a
  lt_trans : ∀ a b c : Float32, a < b → b < c → a < c
  eq_lt : ∀ a b c : Float32, (a == b) = true → b < c → a < c
  lt_irrefl : ∀ a : Float32, ¬ a < a

/-- The non-strict order induced by Float32 `<`. -/
def hueLe (a b : Float32) : Prop := ¬ b < a

/-- `mergeHues` preserves pairwise sortedness for non-NaN inputs: the five
 * comparator laws are proved from Lean's `Float32.toModel` in
 * `Tocio.OrderKey`, with only the hue-table entries' non-NaN property
 * supplied here. -/
theorem mergeHues_pairwise_of_nonNaN
    (a b : List Float32) (ha : a.Pairwise hueLe) (hb : b.Pairwise hueLe)
    (va : ∀ x ∈ a, _root_.Tocio.OrderKey.NonNaN x)
    (vb : ∀ x ∈ b, _root_.Tocio.OrderKey.NonNaN x) :
    (mergeHues a b).Pairwise hueLe := by
  apply merge_sorted hueLe _root_.Tocio.OrderKey.NonNaN
  · intro x y z vx vy vz
    change ¬ y < x → ¬ z < y → ¬ z < x
    rw [_root_.Tocio.OrderKey.lt_iff_orderKey y x vy vx,
      _root_.Tocio.OrderKey.lt_iff_orderKey z y vz vy,
      _root_.Tocio.OrderKey.lt_iff_orderKey z x vz vx]
    omega
  · intro x y vx vy heq
    have h := (_root_.Tocio.OrderKey.beq_iff_not_lt x y vx vy).mp heq
    exact ⟨h.2, h.1⟩
  · intro x y vx vy hlt
    change ¬ y < x
    rw [_root_.Tocio.OrderKey.lt_iff_orderKey y x vy vx,
      _root_.Tocio.OrderKey.lt_iff_orderKey x y vx vy] at *
    omega
  · intro x y _ _ _ hnlt
    exact hnlt
  · exact ha
  · exact hb
  · exact va
  · exact vb

/-- Instantiate `merge_sorted` with the concrete `hueLe` order, reducing the
 * comparator obligations to the five `Float32Order` laws. -/
theorem mergeHues_pairwise_of_order (ord : Float32Order)
    (a b : List Float32) (ha : a.Pairwise hueLe) (hb : b.Pairwise hueLe) :
    (mergeHues a b).Pairwise hueLe := by
  apply merge_sorted hueLe (fun _ => True)
  · intro x y z _ _ _ hxy hyz hzx
    rcases ord.total y z with heq | hlt | hgt
    · exact hxy (ord.eq_lt y z x heq hzx)
    · exact hxy (ord.lt_trans y z x hlt hzx)
    · exact (hyz hgt).elim
  · intro x y _ _ heq
    have h := (ord.beq_iff x y).mp heq
    exact ⟨h.2, h.1⟩
  · intro x y _ _ hlt hyx
    exact ord.lt_irrefl y (ord.lt_trans y x y hyx hlt)
  · intro x y _ _ _ hnlt
    exact hnlt
  · exact ha
  · exact hb
  · intro x _; trivial
  · intro x _; trivial

def remap (m gamut reach : Float32) (inverse : Bool) : Float32 :=
  let prop := maxF (gamut/reach) 0.75
  let threshold := prop*gamut
  if m ≤ threshold || prop ≥ 1 then m else
    let moff := m-threshold
    let goff := gamut-threshold
    let roff := reach-threshold
    let scale := roff / ((roff/goff)-1)
    let nd := moff/scale
    threshold + (if inverse then if nd ≥ 1 then scale else scale*nd/(1-nd) else scale*nd/(1+nd))

def compressOne (j m h jx lim focusDist bottom gammaInv reach cj cm focus threshold top : Float32)
    (inverse : Bool) : Float32 × Float32 × Float32 :=
  let gain := focusGain jx threshold lim focusDist
  let ji := intersect j m focus lim gain
  let sl := slope ji focus lim gain
  let jc := intersect cj cm focus lim gain
  let gm := boundary cj cm lim top bottom ji sl jc
  if gm ≤ 0 then (j,0,h) else
    let rm := boundaryM ji sl gammaInv lim reach lim
    let newM := remap m gm rm inverse
    (ji + newM*sl, newM, h)

def compressGamut (st : Aces2Tone.State) (hues : Vector Float32 363)
    (cusps : Vector (Float32 × Float32) 363) (gammas : Vector Float32 363)
    (range : Int × Int) (mid focusDist bottom : Float32) (inverse : Bool)
    (j m h : Float32) : Float32 × Float32 × Float32 := Id.run do
  if j ≤ 0 then return (0,0,h)
  if m ≤ 0 || j > st.limitJ then return (j,0,h)
  let hi := hueInterval h hues range
  let t := (h-hues[hi-1]!) / (hues[hi]!-hues[hi-1]!)
  let c1 := cusps[hi-1]!
  let c2 := cusps[hi]!
  let cj := lerp c1.1 c2.1 t
  let cm := lerp c1.2 c2.2 t
  let top := lerp gammas[hi-1]! gammas[hi]! t
  let focus := lerp cj mid (minF 1 (1.3-cj/st.limitJ))
  let threshold := lerp cj st.limitJ 0.3
  let gammaInv := 1 / f32of modelGamma
  let reach := Aces2Tone.lookup st.reach h
  let first := compressOne j m h j st.limitJ focusDist bottom gammaInv reach cj cm focus threshold top true
  let jx := if inverse && j > threshold then first.1 else j
  return compressOne j m h jx st.limitJ focusDist bottom gammaInv reach cj cm focus threshold top inverse

/-- C validates finite, strictly rising wrapped corner hues before merging. -/
def huesAscend (xs : Array Point) : Bool := Id.run do
  if xs.size != 8 then return false
  for i in [:8] do
    let h := xs[i]!.2.2
    if !(absF h ≤ 720) then return false
    if i > 0 && !(xs[i-1]!.2.2 < h) then return false
  return true

structure GamutState where
  tone : Aces2Tone.State
  hues : Vector Float32 363
  cusps : Vector (Float32 × Float32) 363
  gammas : Vector Float32 363
  range : Int × Int
  mid : Float32
  focus : Float32
  bottom : Float32
  input : JMH
  output : JMH

/-- C rejects invalid corner ordering before allocating the gamut tables. -/
def makeHueTable (p : Aces2Params) : Option (Vector Float32 363) := do
  let input ← initJmh AP0_PRIM
  let output ← initJmh p.primaries
  let reach ← initJmh ap1Prim
  let lim := f32of (yToJ p.peak input)
  let rc ← (reachCorners reach lim (f32of (initTonescale p.peak).fwdLimit)).map ordered
  let lc := ordered (limitingCorners output (f32of p.peak))
  guard (huesAscend rc && huesAscend lc)
  let merge := mergeHues ((rc.toList.drop 1 |>.take 6).map (·.2.2)) ((lc.toList.drop 1 |>.take 6).map (·.2.2))
  hueTable merge

def makeGamutState (p : Aces2Params) : Option GamutState := do
  let tone ← Aces2Tone.init p.peak
  let input ← initJmh AP0_PRIM
  let output ← initJmh p.primaries
  let hues ← makeHueTable p
  let cusps ← cuspTable output (f32of p.peak) hues
  let sc := (aces2Scalars p.peak p.primaries).toArray
  let mid := f32of sc[17]!
  let focus := f32of sc[18]!
  let bottom := f32of sc[19]!
  let gammas ← gammaTable output (f32of p.peak) tone.limitJ mid focus bottom hues cusps
  return ⟨tone,hues,cusps,gammas,searchRange hues,mid,focus,bottom,input,output⟩

def applyGamut (st : GamutState) (inverse : Bool) (v : Point) : Point :=
  compressGamut st.tone st.hues st.cusps st.gammas st.range st.mid st.focus st.bottom inverse v.1 v.2.1 v.2.2

def applyStage (st : GamutState) (p : Aces2Params) (v : Point) : Point := Id.run do
  let mut aabLight : Float32 := 0
  let mut jmh := v
  if p.stage == 0 then
    let source := if p.inverse then st.output else st.input
    aabLight := f32of (fuget (rgbAab source v) 0)
    jmh := rgbJmh source v
  else jmh := (v.1,v.2.1,Aces2Tone.wrapHue v.2.2)
  if p.stage == 3 then return applyGamut st p.inverse jmh
  if p.inverse then jmh := applyGamut st true jmh
  let originalJ := jmh.1
  let mappedJ := Aces2Tone.toneJ st.tone p.inverse originalJ
  let mappedJ := if p.stage == 0 && !p.inverse then
    -- Full output uses achromatic A directly before tone mapping.
    let t := st.tone.tone
    let inp := st.input
    let y := Aces2Tone.coneInvAbs (f32of inp.aWJ * aabLight) / f32of inp.fLn
    let f := f32of t.m2 * powf (y / (y + f32of t.s2)) (f32of t.g)
    let yy := maxF 0 (f*f/(f+f32of t.t1)) * f32of t.nR
    let z := f32of (yToJAbs (fbits (absF yy)) inp)
    if aabLight < 0 then -absF z else absF z
    else mappedJ
  let (orig, ts) := if p.inverse then (mappedJ, originalJ) else (originalJ, mappedJ)
  let m := Aces2Tone.compress st.tone p.inverse orig ts jmh.2.1 jmh.2.2
  jmh := (mappedJ,m,jmh.2.2)
  if !p.inverse then jmh := applyGamut st false jmh
  if p.stage == 0 then
    let dest := if p.inverse then st.input else st.output
    let (c,s) := Aces2Tone.trig jmh.2.2
    let a := Aces2Tone.achromatic jmh.1 dest
    let rgb := Aces2Tone.aabToRgb dest a (jmh.2.1*c) (jmh.2.1*s)
    return (f32of (fuget rgb 0),f32of (fuget rgb 1),f32of (fuget rgb 2))
  return jmh

end Tocio.Aces2Gamut
