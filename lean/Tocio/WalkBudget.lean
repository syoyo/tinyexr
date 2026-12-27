/-
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause

  The shared counter used by walk() and apply_looks() in toc_processor.c.
  This models accounting over an event trace. Connecting the trace to the
  processor recursion and the C execution is a separate obligation.
-/
namespace Tocio.WalkBudget

inductive Event where
  | walk | look
  deriving Repr, DecidableEq

def limit : Nat := 100000

def charge (remaining : Nat) : Option Nat :=
  if remaining = 0 then none else some (remaining - 1)

def run : Nat → List Event → Option Nat
  | n, [] => some n
  | n, _ :: events => (charge n).bind fun left => run left events

theorem charge_decreases {n m : Nat} (h : charge n = some m) : m < n := by
  unfold charge at h
  split at h <;> simp_all <;> omega

theorem run_exact (events : List Event) (n : Nat) :
    run n events = if events.length ≤ n then some (n - events.length) else none := by
  induction events generalizing n with
  | nil => simp [run]
  | cons e es ih =>
    cases n with
    | zero => simp [run, charge]
    | succ n => simp [run, charge, ih]

theorem run_remaining {events : List Event} {n m : Nat} (h : run n events = some m) : m ≤ n := by
  rw [run_exact] at h
  split at h <;> simp_all <;> omega

theorem at_limit (events : List Event) (h : events.length = limit) : run limit events = some 0 := by
  rw [run_exact, h]
  simp

theorem beyond_limit (events : List Event) (h : events.length > limit) : run limit events = none := by
  rw [run_exact]
  simp [Nat.not_le.mpr h]

end Tocio.WalkBudget
