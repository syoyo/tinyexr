/-
  nanojpxl - model of the lossy chunk of TinyEXR's JPEG XL compression
  (version 3, written by src/exr_jxl.c): which channels are coded lossy, and
  their VarDCT stream. The streams of the other channels follow.

  Proved: the header reads back as written. The VarDCT image itself is not
  modelled. The other channels are stacked as in Exr.lean, with the rows of
  the coded channels left out, which `Exr.unstack_stack` covers.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

namespace NanoJpxl.Lossy

/-- "TJXL" as a little-endian number. -/
def magic : Nat := 0x4c584a54

def le32 (v : Nat) : List Nat :=
  [v % 256, v / 256 % 256, v / 65536 % 256, v / 16777216 % 256]

def rd32 : List Nat → Option (Nat × List Nat)
  | a :: b :: c :: d :: rest => some (a + 256 * b + 65536 * c + 16777216 * d, rest)
  | _ => none

theorem rd32_le32 (v : Nat) (rest : List Nat) (h : v < 2 ^ 32) :
    rd32 (le32 v ++ rest) = some (v, rest) := by
  simp only [le32, List.cons_append, List.nil_append, rd32, Option.some.injEq, Prod.mk.injEq,
    and_true]
  omega

def rdMany : Nat → List Nat → Option (List Nat × List Nat)
  | 0, s => some ([], s)
  | n + 1, s => do
    let (v, s) ← rd32 s
    let (vs, s) ← rdMany n s
    return (v :: vs, s)

theorem rdMany_le32 (vs rest : List Nat) (h : ∀ v ∈ vs, v < 2 ^ 32) :
    rdMany vs.length (vs.flatMap le32 ++ rest) = some (vs, rest) := by
  induction vs with
  | nil => rfl
  | cons v vs ih =>
    have hv : v < 2 ^ 32 := h v (by simp)
    have ht := ih (fun x hx => h x (by simp [hx]))
    simp only [List.length_cons, List.flatMap_cons, List.append_assoc, rdMany, rd32_le32 v _ hv,
      Option.bind_eq_bind, Option.bind_some, ht]
    rfl

structure Head where
  body : Nat          -- layout of the lossless streams: version 1 or 2
  chans : List Nat    -- R, G, B or Y
  stream : List Nat   -- the VarDCT file, one byte each

def Head.wf (h : Head) : Prop :=
  (h.body = 1 ∨ h.body = 2) ∧ (h.chans.length = 1 ∨ h.chans.length = 3) ∧
  h.chans.Nodup ∧ (∀ c ∈ h.chans, c < 2 ^ 32) ∧ h.stream.length < 2 ^ 32

def emit (h : Head) : List Nat :=
  le32 magic ++ (le32 3 ++ (le32 h.body ++ (le32 h.chans.length ++
    (h.chans.flatMap le32 ++ (le32 h.stream.length ++ h.stream)))))

/-- The header of a version 3 chunk, and what follows it. -/
def parse (s : List Nat) : Option (Head × List Nat) := do
  let (m, s) ← rd32 s
  let (version, s) ← rd32 s
  let (body, s) ← rd32 s
  let (n, s) ← rd32 s
  if m ≠ magic ∨ version ≠ 3 ∨ (body ≠ 1 ∧ body ≠ 2) ∨ (n ≠ 1 ∧ n ≠ 3) then none
  else
    let (chans, s) ← rdMany n s
    let (len, s) ← rd32 s
    if ¬chans.Nodup ∨ s.length < len then none
    else return (⟨body, chans, s.take len⟩, s.drop len)

theorem parse_emit (h : Head) (rest : List Nat) (w : h.wf) :
    parse (emit h ++ rest) = some (h, rest) := by
  obtain ⟨hbody, hn, hnodup, hc, hlen⟩ := w
  have h1 : h.body < 2 ^ 32 := by omega
  have h2 : h.chans.length < 2 ^ 32 := by omega
  have h3 : magic < 2 ^ 32 := by decide
  have h4 : (3 : Nat) < 2 ^ 32 := by decide
  have hbad : ¬(magic ≠ magic ∨ (3 : Nat) ≠ 3 ∨ (h.body ≠ 1 ∧ h.body ≠ 2) ∨
      (h.chans.length ≠ 1 ∧ h.chans.length ≠ 3)) := by omega
  have hbad2 : ¬(¬h.chans.Nodup ∨ (h.stream ++ rest).length < h.stream.length) := by
    simp [hnodup]
  simp only [parse, emit, List.append_assoc, rd32_le32 _ _ h3, rd32_le32 _ _ h4,
    rd32_le32 _ _ h1, rd32_le32 _ _ h2, rdMany_le32 _ _ hc, rd32_le32 _ _ hlen,
    Option.bind_eq_bind, Option.bind_some, ite_eq_right hbad, ite_eq_right hbad2, List.take_left,
    List.drop_left]
  rfl

end NanoJpxl.Lossy
