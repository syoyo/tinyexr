/-
  nanojpxl - model of the EXR chunk transform (src/nanojpxl_exr.c): split
  32-bit samples into 16-bit halves, gather each channel's rows into a plane,
  pad rows to the block width and cut the image into streams.

  Proved: every step is undone by its inverse, and the bounds of the rounding
  that EXR_ATTR_JXL_MANTISSA_BITS asks for.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

namespace NanoJpxl.Exr

/-! ## High and low halves -/

def hi (v : Nat) : Nat := v / 65536
def lo (v : Nat) : Nat := v % 65536

theorem join_split (v : Nat) : hi v * 65536 + lo v = v := by
  unfold hi lo; omega

theorem halves_fit (v : Nat) (h : v < 2 ^ 32) : hi v < 2 ^ 16 ∧ lo v < 2 ^ 16 := by
  unfold hi lo; omega

/-! ## Padding rows -/

def pad (width : Nat) (row : List Nat) : List Nat :=
  row ++ List.replicate (width - row.length) (row.getLast?.getD 0)

theorem take_pad (width : Nat) (row : List Nat) : (pad width row).take row.length = row := by
  simp [pad]

theorem pad_length (width : Nat) (row : List Nat) (h : row.length ≤ width) :
    (pad width row).length = width := by
  simp [pad]; omega

/-! ## Gathering channel planes

A block is a list of lines, a line one row per channel; an absent row (a
subsampled line) is empty. A plane holds a channel's present rows. -/

abbrev Row := List Nat

def push (r : Row) (q : List Row) : List Row := if r = [] then q else r :: q

def stack (channels : Nat) : List (List Row) → List (List Row)
  | [] => List.replicate channels []
  | line :: rest => List.zipWith push line (stack channels rest)

/-- Take the next line off the planes; `counts` says which rows are present. -/
def takeLine : List Nat → List (List Row) → List Row × List (List Row)
  | n :: ns, q :: qs =>
    let (line, qs') := takeLine ns qs
    if n = 0 then ([] :: line, q :: qs')
    else (q.head?.getD [] :: line, q.tail :: qs')
  | _, qs => ([], qs)

def unstack : List (List Nat) → List (List Row) → List (List Row)
  | [], _ => []
  | counts :: rest, planes =>
    let (line, planes') := takeLine counts planes
    line :: unstack rest planes'

def shape (block : List (List Row)) : List (List Nat) := block.map (·.map List.length)

theorem takeLine_push (line : List Row) (qs : List (List Row))
    (h : line.length = qs.length) :
    takeLine (line.map List.length) (List.zipWith push line qs) = (line, qs) := by
  induction line generalizing qs with
  | nil =>
    cases qs with
    | nil => rfl
    | cons q qs => simp at h
  | cons r line ih =>
    cases qs with
    | nil => simp at h
    | cons q qs =>
      have := ih qs (by simpa using h)
      by_cases hr : r = []
      · subst hr; simp [push, takeLine, this]
      · have hl : r.length ≠ 0 := by simpa using hr
        simp [push, takeLine, this, hr]

theorem stack_length (channels : Nat) (block : List (List Row))
    (h : ∀ l ∈ block, l.length = channels) : (stack channels block).length = channels := by
  induction block with
  | nil => simp [stack]
  | cons l rest ih =>
    have := ih (fun x hx => h x (by simp [hx]))
    simp [stack, this, h l (by simp)]

/-- The planes give the block back. -/
theorem unstack_stack (channels : Nat) (block : List (List Row))
    (h : ∀ l ∈ block, l.length = channels) :
    unstack (shape block) (stack channels block) = block := by
  induction block with
  | nil => rfl
  | cons l rest ih =>
    have hr : ∀ x ∈ rest, x.length = channels := fun x hx => h x (by simp [hx])
    have hl : l.length = (stack channels rest).length := by
      rw [stack_length channels rest hr]; exact h l (by simp)
    have := takeLine_push l _ hl
    simp only [shape, List.map_cons, unstack, stack, this]
    exact congrArg (l :: ·) (ih hr)

/-! ## Cutting into streams -/

def cut (per : Nat) (rows : List Row) : List (List Row) :=
  match rows with
  | [] => []
  | r :: rest =>
    (r :: rest.take (per - 1)) :: cut per (rest.drop (per - 1))
termination_by rows.length
decreasing_by simp [List.length_drop]; omega

theorem flatten_cut (per : Nat) (rows : List Row) : (cut per rows).flatten = rows := by
  induction h : rows.length using Nat.strongRecOn generalizing rows with
  | ind n ih =>
    cases rows with
    | nil => simp [cut]
    | cons r rest =>
      rw [cut, List.flatten_cons,
        ih (rest.drop (per - 1)).length (by simp at h ⊢; omega) _ rfl]
      simp

/-! ## Sample types of version 2

Each image takes the rows of one sample type; the types say how to put a line
back together. -/

def group (k : Nat) : List Nat → List Row → List Row
  | t :: ts, r :: rs => if t = k then r :: group k ts rs else group k ts rs
  | _, _ => []

def merge : List Nat → (Nat → List Row) → List Row
  | [], _ => []
  | t :: ts, g =>
    (g t).head?.getD [] :: merge ts (fun k => if k = t then (g t).tail else g k)

theorem merge_group (types : List Nat) (line : List Row) (h : types.length = line.length) :
    merge types (fun k => group k types line) = line := by
  induction types generalizing line with
  | nil => cases line <;> simp_all [merge]
  | cons t ts ih =>
    cases line with
    | nil => simp at h
    | cons r rs =>
      have next : (fun k => if k = t then (group t (t :: ts) (r :: rs)).tail
          else group k (t :: ts) (r :: rs)) = fun k => group k ts rs := by
        funext k
        by_cases hk : k = t
        · subst hk; simp [group]
        · have : t ≠ k := fun e => hk e.symm
          simp [group, hk, this]
      simp only [merge, next, ih rs (by simpa using h)]
      simp [group]

/-! ## Quantisation

`m` is a sample's magnitude bits (exponent and mantissa), `inf` those of
infinity, `d` the number of low bits cleared. -/

/-- Round to the nearest multiple of `2 ^ d`, but down rather than to infinity. -/
def roundMag (d inf m : Nat) : Nat :=
  if d = 0 ∨ inf ≤ m then m
  else
    let r := (m + 2 ^ (d - 1)) / 2 ^ d * 2 ^ d
    if inf ≤ r then m / 2 ^ d * 2 ^ d else r

/-- The sign bit (`sign` is its weight) is kept. -/
def quantise (d inf sign v : Nat) : Nat := v / sign * sign + roundMag d inf (v % sign)

/-- Infinities and NaN are untouched. -/
theorem roundMag_special (d inf m : Nat) (h : inf ≤ m) : roundMag d inf m = m := by
  simp [roundMag, h]

/-- A finite value stays finite. -/
theorem roundMag_finite (d inf m : Nat) (h : m < inf) : roundMag d inf m < inf := by
  unfold roundMag
  split
  · exact h
  · dsimp only
    split
    · exact Nat.lt_of_le_of_lt (Nat.div_mul_le_self _ _) h
    · omega

/-- The low `d` bits of a rounded finite value are zero. -/
theorem roundMag_dvd (d inf m : Nat) (hd : d ≠ 0) (h : m < inf) :
    2 ^ d ∣ roundMag d inf m := by
  have hn : ¬ (d = 0 ∨ inf ≤ m) := by omega
  simp only [roundMag, ite_eq_right hn]
  split <;> exact Nat.dvd_mul_left _ _

/-- The error is below one step, and upwards at most half a step. -/
theorem roundMag_bound (d inf m : Nat) (hd : d ≠ 0) :
    roundMag d inf m ≤ m + 2 ^ (d - 1) ∧ m < roundMag d inf m + 2 ^ d := by
  have hs : 0 < 2 ^ d := Nat.two_pow_pos d
  have half : 2 ^ d = 2 * 2 ^ (d - 1) := by
    cases d with
    | zero => exact absurd rfl hd
    | succ n => rw [Nat.add_sub_cancel, Nat.pow_succ, Nat.mul_comm]
  have down : m < m / 2 ^ d * 2 ^ d + 2 ^ d := by
    have h1 := Nat.div_add_mod m (2 ^ d)
    have h2 := Nat.mod_lt m hs
    rw [Nat.mul_comm] at h1
    omega
  have near := Nat.div_add_mod (m + 2 ^ (d - 1)) (2 ^ d)
  have rest := Nat.mod_lt (m + 2 ^ (d - 1)) hs
  rw [Nat.mul_comm] at near
  unfold roundMag
  split
  · omega
  · dsimp only
    split
    · have := Nat.div_mul_le_self m (2 ^ d)
      omega
    · omega

/-- Quantising twice changes nothing more. -/
theorem roundMag_idem (d inf m : Nat) : roundMag d inf (roundMag d inf m) = roundMag d inf m := by
  by_cases h : d = 0 ∨ inf ≤ m
  · simp [roundMag, h]
  · have hd : d ≠ 0 := by omega
    have hm : m < inf := by omega
    have hf := roundMag_finite d inf m hm
    obtain ⟨q, hq⟩ := roundMag_dvd d inf m hd hm
    generalize roundMag d inf m = r at hf hq ⊢
    have hn : ¬ (d = 0 ∨ inf ≤ r) := by omega
    have hs : 0 < 2 ^ d := Nat.two_pow_pos d
    have hh : 2 ^ (d - 1) < 2 ^ d := Nat.pow_lt_pow_right (by omega) (by omega)
    have : (r + 2 ^ (d - 1)) / 2 ^ d = q := by
      rw [hq, Nat.mul_add_div hs, Nat.div_eq_of_lt hh, Nat.add_zero]
    have hr : (r + 2 ^ (d - 1)) / 2 ^ d * 2 ^ d = r := by rw [this, hq, Nat.mul_comm]
    have hlt : ¬ inf ≤ r := by omega
    simp only [roundMag, ite_eq_right hn, hr, ite_eq_right hlt]

end NanoJpxl.Exr
