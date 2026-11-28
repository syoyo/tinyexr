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

end Exr.Deflate.Encoder.LZ
