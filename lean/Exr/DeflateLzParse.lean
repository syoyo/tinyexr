/-
  TinyEXR - faithful executable model of the in-tree DEFLATE encoder's
  greedy hash-chain LZ77 parser (`lz_parse` in src/exr_deflate.c).

  Unlike `Exr.DeflateEncoder`, which models individual hash/match primitives,
  this module reproduces the *whole* parse: hash-table sizing, chain probing,
  best-match selection, literal/match emission and hash insertion for covered
  bytes. `make deflate-enc-exact-diff` compares the emitted token stream
  byte-for-byte against the C encoder.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Exr.DeflateEncoder

namespace Exr.Deflate.Encoder.LZ

open Exr.Deflate.Encoder

set_option linter.unusedVariables false

/-- Hash-chain tables: `none` stands for the C sentinel `-1`. -/
abbrev Chain := Nat → Option Nat

structure State where
  head : Chain
  prev : Chain

def initState : State := ⟨fun _ => none, fun _ => none⟩

/-- The C `hbits` sizing loop: start at 10, grow while `2^hbits < n`, cap 17. -/
def hashBitsGo (n h : Nat) : Nat :=
  if h < 17 ∧ 2 ^ h < n then hashBitsGo n (h + 1) else h
termination_by 17 - h

def hashBits (n : Nat) : Nat := hashBitsGo n 10

/-- Common-prefix length with the same scalar semantics as `enc_match_len`. -/
def matchLen (src : List UInt8) (a b maxlen : Nat) : Nat :=
  Exr.Deflate.Encoder.matchLen src a b maxlen

/-- One greedy chain probe. `chain` is the remaining C `ENC_MAX_CHAIN` budget;
    the first branch consumes one and recurses with the predecessor candidate. -/
def probe (src : List UInt8) (i maxlen bestLen bestDist : Nat) (st : State) :
    Nat → Option Nat → Nat × Nat
  | 0, _ => (bestLen, bestDist)
  | chain + 1, none => (bestLen, bestDist)
  | chain + 1, some cand =>
      let d := i - cand
      if d > window then (bestLen, bestDist)
      else if src.getD (cand + bestLen) 0 != src.getD (i + bestLen) 0 then
        probe src i maxlen bestLen bestDist st chain (st.prev cand)
      else
        let l := matchLen src cand i maxlen
        if l > bestLen then
          if l >= maxlen || l >= niceLen then (l, d)
          else probe src i maxlen l d st chain (st.prev cand)
        else probe src i maxlen bestLen bestDist st chain (st.prev cand)

/-- Local selection invariant: chain probing never discards a longer match
    than the best one already found. -/
theorem probe_bestLen_ge (src : List UInt8) (i maxlen : Nat) (st : State) :
    ∀ (chain : Nat) (cand : Option Nat) (bestLen bestDist : Nat),
    bestLen ≤ (probe src i maxlen bestLen bestDist st chain cand).1 := by
  intro chain
  induction chain with
  | zero => intro cand b d; simp [probe]
  | succ chain ih =>
      intro cand bestLen bestDist
      cases cand with
      | none => simp [probe]
      | some c =>
          by_cases hwin : i - c > window
          · simp [probe, hwin]
          · by_cases hrej : src.getD (c + bestLen) 0 != src.getD (i + bestLen) 0
            · simp only [probe, hwin, hrej, ite_false]
              exact ih (st.prev c) bestLen bestDist
            · simp only [probe, hwin, hrej, ite_false]
              by_cases himp : matchLen src c i maxlen > bestLen
              · have hle : bestLen ≤ matchLen src c i maxlen := by omega
                simp [himp]
                by_cases hstop : maxlen ≤ matchLen src c i maxlen ∨
                    niceLen ≤ matchLen src c i maxlen
                · simpa [hstop] using hle
                · exact le_trans hle (by simpa [hstop] using ih (st.prev c) (matchLen src c i maxlen) (i - c))
              · simp [himp]
                exact ih (st.prev c) bestLen bestDist

/-- Insert a position into its hash chain, mirroring `head[h] = i; prev[i] = old`. -/
def insert (src : List UInt8) (pos shift : Nat) (st : State) : State :=
  let h := hash4 src pos shift
  { head := Function.update st.head h (some pos)
    prev := Function.update st.prev pos (st.head h) }

/-- The full greedy parse of `src`, emitting the exact C token stream. -/
def parse (src : List UInt8) : List Tok :=
  let n := src.length
  let hb := hashBits n
  let shift := 32 - hb
  let maxlenOf (i : Nat) := min (n - i) maxMatch
  let rec go (fuel : Nat) (i : Nat) (st : State) (acc : List Tok) : List Tok :=
    match fuel with
    | 0 => acc.reverse
    | fuel + 1 =>
      if n ≤ i then acc.reverse
      else
        let (bestLen, bestDist, st1) :=
          if i + 4 ≤ n then
            let h := hash4 src i shift
            let stI := insert src i shift st
            let (l, d) := probe src i (maxlenOf i) 0 0 stI maxChain (st.head h)
            (l, d, stI)
          else (0, 0, st)
        if minMatch ≤ bestLen then
          let st2 := (List.range (bestLen - 1)).foldl (fun s j =>
            if i + (j + 1) + 4 ≤ n then insert src (i + (j + 1)) shift s else s) st1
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
