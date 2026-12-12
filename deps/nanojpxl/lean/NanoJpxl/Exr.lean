/-
  nanojpxl - model of the EXR chunk transform (src/nanojpxl_exr.c): split
  32-bit samples into 16-bit halves, gather each channel's rows into a plane,
  pad rows to the block width and cut the image into streams.

  Proved: every step is undone by its inverse.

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

end NanoJpxl.Exr
