/-
  nanozstd - OpenEXR ZSTD chunk container model.

  The container (compression 13) regroups a chunk into two segments
  (16-bit samples, then 32-bit samples), optionally stores each row as
  differences between neighbouring samples, and finally splits every
  segment into byte planes.  This file models the value transform that
  underlies it:

    encode = delta (per row) then byte-plane split
    decode = byte-plane join then delta undo

  and proves the delta undo is exact (the byte-plane split is a
  permutation of bytes; its inverse is modelled and tested by the C
  container differential, see `test/test_exr.c`).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import NanoZstd.Bitstream

namespace NanoZstd

/-- Modular subtraction used by the per-row delta: the previous sample is
    subtracted modulo the element width. -/
def deltaStep (mod v p : Nat) : Nat := (v + mod - p) % mod

/-- Undo one delta step. -/
def undoStep (mod w p : Nat) : Nat := (p + w) % mod

/-- One delta step is undone exactly (values are in range). -/
theorem undoStep_deltaStep (mod v p : Nat) (hv : v < mod)
    (hp : p < mod) : undoStep mod (deltaStep mod v p) p = v := by
  have h1 : (v + mod - p + p) % mod = v := by
    have h2 : v + mod - p + p = v + mod :=
      Nat.sub_add_cancel (Nat.le_trans (Nat.le_of_lt hp) (Nat.le_add_left mod v))
    rw [h2]
    rw [show v + mod = v + mod * 1 from by rw [Nat.mul_one]]
    rw [Nat.add_mul_mod_self_left, Nat.mod_eq_of_lt hv]
  unfold undoStep deltaStep
  rw [Nat.add_comm p ((v + mod - p) % mod)]
  rw [Nat.mod_add_mod]
  exact h1

/-- Delta transform of a list of samples. -/
def deltaEnc (mod : Nat) : List Nat → Nat → List Nat
  | [], _ => []
  | v :: vs, p => deltaStep mod v p :: deltaEnc mod vs v

/-- Inverse of `deltaEnc`. -/
def deltaDec (mod : Nat) : List Nat → Nat → List Nat
  | [], _ => []
  | w :: ws, p => undoStep mod w p :: deltaDec mod ws (undoStep mod w p)

theorem deltaDec_deltaEnc (mod : Nat) (vs : List Nat)
    (p : Nat) (hp : p < mod) (hvs : ∀ v ∈ vs, v < mod) :
    deltaDec mod (deltaEnc mod vs p) p = vs := by
  induction vs generalizing p with
  | nil => rfl
  | cons v vs ih =>
    have hv : v < mod := hvs v (List.mem_cons_self ..)
    have htail : ∀ x ∈ vs, x < mod :=
      fun x hx => hvs x (List.mem_cons_of_mem _ hx)
    simp only [deltaEnc, deltaDec]
    rw [undoStep_deltaStep mod v p hv hp]
    rw [ih v hv htail]

/-! ## Byte-plane split -/

/-- Byte-plane split of one segment: plane `b` holds byte `b` of every
    element.  `es = 0` is the identity (zero-width elements do not exist in
    the format; it keeps the induction total). -/
def splitPlanes : Nat → List Nat → List (List Nat)
  | 0, vs => [vs]
  | es + 1, vs =>
      vs.map (fun v => v % 256) :: splitPlanes es (vs.map (fun v => v / 256))

/-- Recombine one plane with the already joined higher planes. -/
def zipAdd : List Nat → List Nat → List Nat
  | a :: as, r :: rs => (a + 256 * r) :: zipAdd as rs
  | a :: as, [] => a :: zipAdd as []
  | [], _ => []

/-- Inverse of `splitPlanes`: lowest plane first. -/
def joinPlanes : List (List Nat) → List Nat
  | [] => []
  | p :: ps => zipAdd p (joinPlanes ps)

theorem splitPlanes_ne_nil (es : Nat) (vs : List Nat) :
    splitPlanes es vs ≠ [] := by
  cases es <;> simp [splitPlanes]

theorem zipAdd_nil (xs : List Nat) : zipAdd xs [] = xs := by
  induction xs with
  | nil => rfl
  | cons x xs ih => simp [zipAdd, ih]

theorem zipAdd_map_map (xs : List Nat) (f g : Nat → Nat) :
    zipAdd (xs.map f) (xs.map g) = xs.map (fun v => f v + 256 * g v) := by
  induction xs with
  | nil => rfl
  | cons x xs ih => simp [zipAdd, ih]

/-- Splitting a segment into byte planes and joining them back is the
    identity (elements narrower than `256 ^ es`). -/
theorem joinPlanes_splitPlanes (es : Nat) (vs : List Nat)
    (h : ∀ v ∈ vs, v < 256 ^ es) :
    joinPlanes (splitPlanes es vs) = vs := by
  induction es generalizing vs with
  | zero => simp [splitPlanes, joinPlanes, zipAdd_nil]
  | succ es ih =>
    cases vs with
    | nil => simp [splitPlanes, joinPlanes, zipAdd]
    | cons v vs =>
      have h' : ∀ x ∈ (v :: vs).map (fun v => v / 256), x < 256 ^ es := by
        intro x hx
        obtain ⟨y, hy, rfl⟩ := List.mem_map.mp hx
        have hyv : y < 256 ^ (es + 1) := h y hy
        rw [Nat.pow_succ] at hyv
        exact Nat.div_lt_of_lt_mul (by rwa [Nat.mul_comm] at hyv)
      simp only [splitPlanes, joinPlanes]
      rw [ih _ h', zipAdd_map_map]
      simp [Nat.mod_add_div]

end NanoZstd
