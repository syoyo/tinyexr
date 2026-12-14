/-
  TinyEXR - faithful executable model of the in-tree DEFLATE encoder's
  greedy hash-chain LZ77 parser (`lz_parse` in src/exr_deflate.c).

  Unlike `Exr.DeflateEncoder`, which models individual hash/match primitives,
  this module reproduces the *whole* parse: hash-table sizing, the 3-byte
  table and 4-byte chains (after libdeflate's hc_matchfinder), best-match
  selection, literal/match emission and hash insertion for covered bytes. `make deflate-enc-exact-diff` compares the emitted token stream
  byte-for-byte against the C encoder.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Exr.DeflateEncoder

namespace Exr.Deflate.Encoder.LZ

open Exr.Deflate.Encoder

set_option linter.unusedVariables false

/-- Hash tables: `none` stands for the C sentinel `INT32_MIN`. The C `prev`
    array is a ring no shorter than the window; chains are only followed
    inside the window, so an unbounded map has the same contents there. -/
abbrev Chain := Nat → Option Nat

structure State where
  head : Chain
  head3 : Chain
  prev : Chain

def initState : State := ⟨fun _ => none, fun _ => none, fun _ => none⟩

/-- The C `hbits` sizing loop: start at 10, grow while `2^(hbits+1) < n`,
    cap 16. -/
def hashBitsGo (n h : Nat) : Nat :=
  if h < 16 ∧ 2 ^ (h + 1) < n then hashBitsGo n (h + 1) else h
termination_by 16 - h

def hashBits (n : Nat) : Nat := hashBitsGo n 10

/-- The 3-byte table uses at most 15 bits. -/
def hash3Bits (n : Nat) : Nat := min (hashBits n) 15

/-- Common-prefix length with the same scalar semantics as `enc_match_len`. -/
def matchLen (src : List UInt8) (a b maxlen : Nat) : Nat :=
  Exr.Deflate.Encoder.matchLen src a b maxlen

/-- A candidate is inside the window when it is less than `window` back
    (C: `cand > i - ENC_WIN`). -/
def inWindow (i c : Nat) : Bool := i < c + window

/-- Second phase: only candidates that agree at both ends of a longer match.
    `depth` is the remaining C budget; each step to a predecessor costs one. -/
def extend (src : List UInt8) (i maxlen seq : Nat) (st : State) :
    Nat → Option Nat → Nat → Nat → Nat × Nat
  | 0, _, bl, bd => (bl, bd)
  | _ + 1, none, bl, bd => (bl, bd)
  | depth + 1, some c, bl, bd =>
      if !inWindow i c then (bl, bd)
      else if bl < maxlen && load32 src (c + bl - 3) == load32 src (i + bl - 3) &&
          load32 src c == seq then
        let l := 4 + matchLen src (c + 4) (i + 4) (maxlen - 4)
        if l > bl then
          if niceLen ≤ l then (l, i - c)
          else extend src i maxlen seq st depth (st.prev c) l (i - c)
        else extend src i maxlen seq st depth (st.prev c) bl bd
      else extend src i maxlen seq st depth (st.prev c) bl bd

/-- First phase: walk the chain to the first 4-byte match. `(bl, bd)` is the
    3-byte match found so far, if any. -/
def first (src : List UInt8) (i maxlen seq : Nat) (st : State) :
    Nat → Option Nat → Nat → Nat → Nat × Nat
  | 0, _, bl, bd => (bl, bd)
  | _ + 1, none, bl, bd => (bl, bd)
  | depth + 1, some c, bl, bd =>
      if !inWindow i c then (bl, bd)
      else if load32 src c == seq then
        let l := 4 + matchLen src (c + 4) (i + 4) (maxlen - 4)
        if niceLen ≤ l then (l, i - c)
        else extend src i maxlen seq st depth (st.prev c) l (i - c)
      else first src i maxlen seq st depth (st.prev c) bl bd

/-- The search at `i` (C `lz_parse` body): nothing unless the 3-byte bucket
    holds a candidate inside the window. `c3`/`c4` are the buckets before `i`
    is inserted. -/
def search (src : List UInt8) (i maxlen : Nat) (st : State) (c3 c4 : Option Nat) :
    Nat × Nat :=
  let seq := load32 src i
  match c3 with
  | none => (0, 0)
  | some c =>
      if !inWindow i c then (0, 0)
      else
        let (bl, bd) := if load32 src c % 16777216 == seq % 16777216 then (3, i - c)
          else (0, 0)
        first src i maxlen seq st maxChain c4 bl bd

/-- Local selection invariant: the second phase never discards a longer match
    than the best one already found. -/
theorem extend_bestLen_ge (src : List UInt8) (i maxlen seq : Nat) (st : State) :
    ∀ (depth : Nat) (cand : Option Nat) (bl bd : Nat),
    bl ≤ (extend src i maxlen seq st depth cand bl bd).1 := by
  intro depth
  induction depth with
  | zero => intro cand b d; simp [extend]
  | succ depth ih =>
      intro cand bl bd
      cases cand with
      | none => simp [extend]
      | some c =>
          simp only [extend]
          split_ifs with hw hm himp hn <;>
            first
            | exact le_refl _
            | omega
            | exact ih _ _ _
            | exact le_trans (le_of_lt himp) (ih _ _ _)

/-- Insert a position into both tables, mirroring `head3[h3] = i`,
    `prev[i] = head[h4]`, `head[h4] = i`. -/
def insert (src : List UInt8) (pos shift shift3 : Nat) (st : State) : State :=
  let h := hash4 src pos shift
  let h3 := hash3 src pos shift3
  { head := Function.update st.head h (some pos)
    head3 := Function.update st.head3 h3 (some pos)
    prev := Function.update st.prev pos (st.head h) }

/-- The full greedy parse of `src`, emitting the exact C token stream. A
    length-3 match is taken only within 4096 bytes. -/
def parse (src : List UInt8) : List Tok :=
  let n := src.length
  let shift := 32 - hashBits n
  let shift3 := 32 - hash3Bits n
  let maxlenOf (i : Nat) := min (n - i) maxMatch
  let rec go (fuel : Nat) (i : Nat) (st : State) (acc : List Tok) : List Tok :=
    match fuel with
    | 0 => acc.reverse
    | fuel + 1 =>
      if n ≤ i then acc.reverse
      else
        let (bestLen, bestDist, st1) :=
          if i + 5 ≤ n then
            let c3 := st.head3 (hash3 src i shift3)
            let c4 := st.head (hash4 src i shift)
            let stI := insert src i shift shift3 st
            let (l, d) := search src i (maxlenOf i) stI c3 c4
            (l, d, stI)
          else (0, 0, st)
        if minMatch ≤ bestLen && (3 < bestLen || bestDist ≤ 4096) then
          -- covered positions i+1 .. end-1, end = min(i+len, n-4)
          let stop := min (i + bestLen) (n - 4)
          let st2 := (List.range (bestLen - 1)).foldl (fun s j =>
            if i + (j + 1) < stop then insert src (i + (j + 1)) shift shift3 s else s) st1
          go fuel (i + bestLen) st2 ({ len := bestLen, dist := bestDist } :: acc)
        else
          go fuel (i + 1) st1 ({ len := 0, dist := (src.getD i 0).toNat } :: acc)
    termination_by fuel
  go (n + 1) 0 initState []


def copyGo (out : List UInt8) (n : Nat) (src : Nat) (acc : List UInt8) : List UInt8 :=
  match n with
  | 0 => acc
  | k + 1 => copyGo out k (src + 1) (acc ++ [(out ++ acc).getD src 0])
termination_by n

/-- Overlap copy against the already-emitted prefix. -/
def overlapCopy (out : List UInt8) (dist n : Nat) : Option (List UInt8) :=
  if dist = 0 || dist > out.length then none
  else some (out ++ copyGo out n (out.length - dist) [])

/-- Replay a token stream against an output prefix, reproducing overlap copies. -/
def replay : List Tok → List UInt8 → Option (List UInt8)
  | [], out => some out
  | t :: ts, out => do
      let out' ← if t.len = 0 then some (out ++ [UInt8.ofNat t.dist])
        else overlapCopy out t.dist t.len
      replay ts out'

def srcExample : List UInt8 := [97, 97, 98, 97, 97, 98].map UInt8.ofNat

def greedyExample : List Tok :=
  [Tok.mk 0 97, Tok.mk 0 97,
   Tok.mk 0 98, Tok.mk 0 97,
   Tok.mk 0 97, Tok.mk 0 98]

def alternativeExample : List Tok :=
  [Tok.mk 0 97, Tok.mk 0 97,
   Tok.mk 0 98, Tok.mk 3 3]

/-- A concrete counterexample: the greedy parser is not globally optimal.
    The alternative four-token stream is a valid parse of the same six bytes. -/
theorem greedy_not_globally_optimal :
    parse srcExample = greedyExample ∧
    replay alternativeExample [] = some srcExample ∧
    alternativeExample.length < greedyExample.length := by
  native_decide

def bitSrc (n bits : Nat) : List UInt8 :=
  (List.range n).map (fun i => UInt8.ofNat ((bits >>> i) &&& 1))

/-- Replay correctness on all binary inputs up to ten bytes: the emitted token
    stream always decodes back to the source. -/
theorem replay_parse_binary_small :
    ∀ n : Fin 11, ∀ bits : Fin 1024,
      replay (parse (bitSrc n.val bits.val)) [] = some (bitSrc n.val bits.val) := by
  native_decide

end Exr.Deflate.Encoder.LZ
