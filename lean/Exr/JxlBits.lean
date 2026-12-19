/-
  TinyEXR - verified JPEG XL codestream bit reader and header integer coding.

  Bits are read least-significant first from the codestream byte array,
  matching `deps/nanojpxl/src/nanojpxl_bits.c` (`nj_br_*`) and the JPEG XL
  profile used by nanojpxl: U32 fixed-selector fields, U64 variable-length
  fields, and the image size header (`nj_read_size`).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.Bytes

namespace Exr.JxlBits

open Exr

/-- Bit `i` of a byte array (LSB-first within each byte), false past the end. -/
def getBit (b : Bytes) (i : Nat) : Bool :=
  match getU8 b (i / 8) with
  | none => false
  | some byte => ((byte.toNat / 2 ^ (i % 8)) % 2) == 1

/-- Read the `n` bits starting at bit position `pos`, least-significant first. -/
def peekBits (b : Bytes) (pos : Nat) : Nat → Nat
  | 0 => 0
  | n + 1 => (getBit b pos).toNat + 2 * peekBits b (pos + 1) n

theorem peekBits_lt (b : Bytes) (pos n : Nat) :
    peekBits b pos n < 2 ^ n := by
  induction n generalizing pos with
  | zero => simp [peekBits]
  | succ n ih =>
      unfold peekBits
      have hbit : (getBit b pos).toNat ≤ 1 := by
        cases getBit b pos <;> simp
      have hrec := ih (pos + 1)
      have h2 : (2 : Nat) ^ (n + 1) = 2 * 2 ^ n := by omega
      rw [h2]
      omega

/-- Bounded little-endian bit read at `pos`: fails past the end. -/
def readBits (b : Bytes) (pos n : Nat) : Option (Nat × Nat) :=
  if pos + n ≤ 8 * b.size then
    some (peekBits b pos n, pos + n)
  else none

theorem readBits_none_of_gt (b : Bytes) (pos n : Nat)
    (h : 8 * b.size < pos + n) : readBits b pos n = none := by
  unfold readBits
  rw [ite_eq_right (by omega : ¬ pos + n ≤ 8 * b.size)]

theorem readBits_pos (b : Bytes) (pos n v pos' : Nat)
    (h : readBits b pos n = some (v, pos')) : pos' = pos + n := by
  unfold readBits at h
  split at h
  · simp only [Option.some.injEq, Prod.mk.injEq] at h
    exact h.2.symm
  · simp at h

theorem readBits_val_lt (b : Bytes) (pos n v pos' : Nat)
    (h : readBits b pos n = some (v, pos')) : v < 2 ^ n := by
  unfold readBits at h
  split at h
  · simp only [Option.some.injEq, Prod.mk.injEq] at h
    rw [← h.1]
    exact peekBits_lt b pos n
  · simp at h

/-- U32 fixed-selector integer coding (`nj_br_u32`):
    2 selector bits choose one constant offset and bit width. -/
def readU32 (b : Bytes) (pos : Nat)
    (c0 : Nat) (n0 : Nat) (c1 : Nat) (n1 : Nat)
    (c2 : Nat) (n2 : Nat) (c3 : Nat) (n3 : Nat) : Option (Nat × Nat) :=
  match readBits b pos 2 with
  | none => none
  | some (sel, pos1) =>
      let (c, n) :=
        match sel with
        | 0 => (c0, n0)
        | 1 => (c1, n1)
        | 2 => (c2, n2)
        | _ => (c3, n3)
      if n == 0 then some (c, pos1)
      else
        match readBits b pos1 n with
        | none => none
        | some (v, pos2) => some (c + v, pos2)

private def readU64Loop (b : Bytes) (value pos shift : Nat) :
    Nat → Option (Nat × Nat)
  | 0 => some (value, pos)
  | fuel + 1 =>
      match readBits b pos 1 with
      | none => none
      | some (bit, pos1) =>
          if bit == 0 then some (value, pos1)
          else if shift == 60 then
            match readBits b pos1 4 with
            | none => none
            | some (v, pos2) => some (value + v * 2 ^ shift, pos2)
          else
            match readBits b pos1 8 with
            | none => none
            | some (v, pos2) =>
                readU64Loop b (value + v * 2 ^ shift) pos2 (shift + 8) fuel

/-- U64 variable-length integer coding (`nj_br_u64`). -/
def readU64 (b : Bytes) (pos : Nat) : Option (Nat × Nat) :=
  match readBits b pos 2 with
  | none => none
  | some (sel, pos1) =>
      match sel with
      | 0 => some (0, pos1)
      | 1 =>
          match readBits b pos1 4 with
          | none => none
          | some (v, pos2) => some (v + 1, pos2)
      | 2 =>
          match readBits b pos1 8 with
          | none => none
          | some (v, pos2) => some (v + 17, pos2)
      | _ =>
          match readBits b pos1 12 with
          | none => none
          | some (v, pos2) => readU64Loop b v pos2 12 8

/-- JPEG XL image size header result. -/
structure SizeHeader where
  width : Nat
  height : Nat
  next : Nat
  deriving Repr, DecidableEq

/-- Parse the JPEG XL image size header (`nj_read_size`). -/
def readSizeHeader (b : Bytes) (pos : Nat) : Option SizeHeader :=
  match readBits b pos 1 with
  | none => none
  | some (div8bit, p1) =>
      let div8 := div8bit == 1
      let hfield :=
        if div8 then
          match readBits b p1 5 with
          | none => none
          | some (v, p2) => some (8 * (v + 1), p2)
        else
          readU32 b p1 1 9 1 13 1 18 1 30
      match hfield with
      | none => none
      | some (height, p2) =>
          match readBits b p2 3 with
          | none => none
          | some (ratio, p3) =>
              let wfield :=
                match ratio with
                | 0 =>
                    if div8 then
                      match readBits b p3 5 with
                      | none => none
                      | some (v, p4) => some (8 * (v + 1), p4)
                    else
                      readU32 b p3 1 9 1 13 1 18 1 30
                | 1 => some (height, p3)
                | 2 => some (height * 12 / 10, p3)
                | 3 => some (height * 4 / 3, p3)
                | 4 => some (height * 3 / 2, p3)
                | 5 => some (height * 16 / 9, p3)
                | 6 => some (height * 5 / 4, p3)
                | _ => some (height * 2, p3)
              match wfield with
              | none => none
              | some (width, p4) => some { width, height, next := p4 }

end Exr.JxlBits
