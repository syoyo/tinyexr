/-
  TinyEXR - output bounds for one in-tree DEFLATE fast-loop iteration.
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Mathlib.Tactic

namespace Exr

/-- The fast loop can write two literals before a match, whose word copy may
    write seven extra bytes. The 320-byte entry margin covers all of them. -/
theorem deflate_fast_match_bound (op limit literals length : Nat)
    (margin : op + 320 ≤ limit) (hlit : literals ≤ 2)
    (hlen : length ≤ 258) : op + literals + length + 7 ≤ limit := by
  omega

/-- The literal-only path writes at most three bytes per iteration. -/
theorem deflate_fast_literals_bound (op limit literals : Nat)
    (margin : op + 320 ≤ limit) (hlit : literals ≤ 3) :
    op + literals ≤ limit := by
  omega

/-- A completed iteration preserves the precondition for unsigned subtraction
    at the next loop header; a depleted margin sends decoding to the exact loop. -/
theorem deflate_fast_next_op_bound (op limit literals length : Nat)
    (margin : op + 320 ≤ limit) (hlit : literals ≤ 2)
    (hlen : length ≤ 258) : op + literals + length ≤ limit := by
  omega

/-- Two eight-byte refills fit the input margin when the first advances by
    at most seven bytes. -/
theorem deflate_fast_refill_bound (pos input advance : Nat)
    (margin : pos + 16 ≤ input) (hadvance : advance ≤ 7) :
    pos + advance + 8 ≤ input := by
  omega

/-- Abstract bit-buffer state at a fast/exact handoff. `loaded` and `valid`
    count bits, and lookup of a pending symbol does not consume it. -/
structure DeflateCursor where
  loaded : Nat
  valid : Nat
  deriving Repr

def DeflateCursor.consumed (s : DeflateCursor) : Nat := s.loaded - s.valid

def DeflateCursor.refill (s : DeflateCursor) (bits : Nat) : DeflateCursor :=
  ⟨s.loaded + bits, s.valid + bits⟩

def DeflateCursor.consume (s : DeflateCursor) (bits : Nat) : DeflateCursor :=
  ⟨s.loaded, s.valid - bits⟩

theorem deflate_refill_preserves_cursor (s : DeflateCursor) (bits : Nat) :
    (s.refill bits).consumed = s.consumed := by
  simp only [DeflateCursor.refill, DeflateCursor.consumed]
  omega

theorem deflate_consume_advances_cursor (s : DeflateCursor) (bits : Nat)
    (hvalid : s.valid ≤ s.loaded) (hbits : bits ≤ s.valid) :
    (s.consume bits).consumed = s.consumed + bits := by
  simp only [DeflateCursor.consume, DeflateCursor.consumed]
  omega

/-- Prefetch only observes bits: handing the same buffer to the exact loop
    preserves the logical input position. -/
theorem deflate_prefetch_handoff (s : DeflateCursor) :
    s.consumed = s.loaded - s.valid := rfl

end Exr
