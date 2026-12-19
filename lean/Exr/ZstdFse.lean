/-
  TinyEXR - verified Zstandard FSE normalized-count decoding and decoding-table
  construction.

  Mirrors `nz_read_ncount` and `nz_fse_build_dtable` in
  `deps/nanozstd/src/nanozstd_decode.c`.  FSE bitstream state execution and
  sequence decoding remain separate payload-internal boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlBits

namespace Exr.ZstdFse

open Exr Exr.JxlBits

/-- FSE decoding table entry. -/
structure FseEntry where
  symbol : Nat
  nbBits : Nat
  newState : Nat
  deriving Repr, DecidableEq

/-- Result of decoding an FSE normalized-count description. -/
structure NCountResult where
  pos : Nat
  norm : List Int
  maxSymbol : Nat
  tableLog : Nat
  deriving Repr, DecidableEq

/-- Read repeated-zero 2-bit groups (`nz_read_ncount` previous0 loop). -/
private def readZeroRepeats (b : Bytes) (baseBit maxIn : Nat) :
    Nat → Nat → Nat → Option (Nat × Nat)
  | 0, _, _ => none
  | fuel + 1, bitpos, repeats =>
      let r := peekBits b (baseBit + bitpos) 2
      let bitpos1 := bitpos + 2
      let repeats1 := repeats + r
      if r == 3 then
        if repeats1 > 3 * (maxIn + 1) then none
        else readZeroRepeats b baseBit maxIn fuel bitpos1 repeats1
      else some (repeats1, bitpos1)

/-- One count symbol step after the previous0 skip. -/
private def decodeCount (b : Bytes) (baseBit : Nat) (threshold nbBits bitpos : Nat)
    (remaining : Int) : Int × Nat × Int :=
  let maxVal : Int := 2 * (threshold : Int) - 1 - remaining
  let pk := peekBits b (baseBit + bitpos) nbBits
  let low := pk % threshold
  let (count0, bitpos1) :=
    if (low : Int) < maxVal then
      ((low : Int), bitpos + (nbBits - 1))
    else
      let c := pk % (2 * threshold)
      let c1 : Int :=
        if (c : Int) ≥ (threshold : Int) then (c : Int) - maxVal else (c : Int)
      (c1, bitpos + nbBits)
  (count0 - 1, bitpos1, remaining)

private def ncountLoop (b : Bytes) (baseBit maxIn : Nat) (norm : Array Int)
    (charnum : Nat) (remaining : Int) (threshold nbBits bitpos : Nat)
    (previous0 : Bool) : Nat → Option (Nat × Array Int × Nat × Int)
  | 0 => none
  | fuel + 1 =>
      if previous0 then
        match readZeroRepeats b baseBit maxIn (maxIn + 2) bitpos 0 with
        | none => none
        | some (repeats, bp1) =>
            let c1 := charnum + repeats
            if c1 > maxIn then
              some (c1, norm, bp1, remaining)
            else
              ncountLoop b baseBit maxIn norm c1 remaining threshold nbBits bp1
                false fuel
      else
        let (count, bp1, _) :=
          decodeCount b baseBit threshold nbBits bitpos remaining
        let remaining1 : Int :=
          if count ≥ 0 then remaining - count else remaining + count
        let norm1 :=
          if charnum ≤ maxIn then norm.set! charnum count else norm
        let charnum1 := charnum + 1
        let prev1 := count == 0
        if remaining1 < (threshold : Int) then
          if remaining1 ≤ 1 then
            some (charnum1, norm1, bp1, remaining1)
          else
            let nbBits1 := Nat.log2 remaining1.toNat + 1
            let threshold1 := 1 <<< (nbBits1 - 1)
            if charnum1 > maxIn then
              some (charnum1, norm1, bp1, remaining1)
            else
              ncountLoop b baseBit maxIn norm1 charnum1 remaining1 threshold1
                nbBits1 bp1 prev1 fuel
        else
          if charnum1 > maxIn then
            some (charnum1, norm1, bp1, remaining1)
          else
            ncountLoop b baseBit maxIn norm1 charnum1 remaining1 threshold
              nbBits bp1 prev1 fuel

/-- Decode an FSE normalized-count description (`nz_read_ncount`). -/
def readNCount (b : Bytes) (pos0 maxIn maxTableLog : Nat) : Option NCountResult :=
  if pos0 > b.size then none else
  let baseBit := 8 * pos0
  let tl := peekBits b baseBit 4 + 5
  if tl > maxTableLog || tl > 15 then none else
  let norm := Array.replicate (maxIn + 1) (0 : Int)
  let remaining : Int := ((1 <<< tl) + 1 : Nat)
  let threshold := 1 <<< tl
  let nbBits := tl + 1
  match ncountLoop b baseBit maxIn norm 0 remaining threshold nbBits 4 false
      (4 * (maxIn + 2)) with
  | none => none
  | some (charnum, normOut, bitpos, remainingFinal) =>
      if remainingFinal != 1 then none
      else if charnum == 0 || charnum > maxIn + 1 then none
      else if (bitpos + 7) / 8 > b.size - pos0 then none
      else
        some { pos := pos0 + (bitpos + 7) / 8,
               norm := normOut.toList,
               maxSymbol := charnum - 1,
               tableLog := tl }

private def advancePos (pos step tableSize high : Nat) : Nat → Nat
  | 0 => pos
  | fuel + 1 =>
      if pos ≤ high then pos
      else advancePos ((pos + step) % tableSize) step tableSize high fuel

/-- Build an FSE decoding table from normalized counts (`nz_fse_build_dtable`). -/
def fseBuildDTable (tableLog : Nat) (norm : List Int) (maxSymbol : Nat) :
    Option (List FseEntry) := Id.run do
  if tableLog < 5 || tableLog > 9 then return none
  if maxSymbol ≥ 256 then return none
  if (List.range (maxSymbol + 1)).any (fun s => norm.getD s 0 < -1) then
    return none
  let tableSize := 1 <<< tableLog
  let mask := tableSize - 1
  let mut nxt := Array.replicate 256 (0 : Nat)
  for s in [0:maxSymbol + 1] do
    let v := norm.getD s 0
    nxt := nxt.set! s (if v == -1 then 1 else v.toNat)
  let lowSymbols := (List.range (maxSymbol + 1)).filter fun s =>
    norm.getD s 0 == -1
  let high := (tableSize : Int) - 1 - (lowSymbols.length : Int)
  if high < 0 then return none
  let highN := high.toNat
  let mut symbols := Array.replicate tableSize 0
  for k in [0:lowSymbols.length] do
    symbols := symbols.set! (mask - k) (lowSymbols.getD k 0)
  let step := tableSize / 2 + tableSize / 8 + 3
  let mut pos := 0
  if high == (mask : Int) then
    let mut order := Array.replicate tableSize 0
    let mut off := 0
    let mut fail := false
    for s in [0:maxSymbol + 1] do
      if !fail then
        let c := norm.getD s 0
        if c > 0 then
          let cn := c.toNat
          if cn > tableSize - off then fail := true
          else
            for k in [0:cn] do
              if off + k < tableSize then order := order.set! (off + k) s
            off := off + cn
    if fail || off != tableSize then return none
    for u in [0:tableSize] do
      symbols := symbols.set! pos (order.getD u 0)
      pos := (pos + step) % tableSize
  else
    for s in [0:maxSymbol + 1] do
      let v := norm.getD s 0
      if v > 0 then
        for _ in [0:v.toNat] do
          symbols := symbols.set! pos s
          pos := advancePos ((pos + step) % tableSize) step tableSize highN (tableSize + 1)
  if pos != 0 then return none
  let mut nxt2 := nxt
  let mut table := Array.replicate tableSize
    ({ symbol := 0, nbBits := 0, newState := 0 } : FseEntry)
  for u in [0:tableSize] do
    let s := symbols.getD u 0
    let ns := nxt2.getD s 0
    nxt2 := nxt2.set! s (ns + 1)
    let hb := if ns == 0 then 0 else Nat.log2 ns
    let nb := tableLog - hb
    let newState := (ns <<< nb) - tableSize
    table := table.set! u { symbol := s, nbBits := nb, newState }
  return some table.toList

theorem readNCount_none_of_pos_gt (b : Bytes) (pos maxIn maxLog : Nat)
    (h : b.size < pos) : readNCount b pos maxIn maxLog = none := by
  unfold readNCount
  rw [ite_eq_left (by omega : pos > b.size)]

theorem fseBuildDTable_none_of_low_log (tableLog : Nat) (norm : List Int)
    (maxSymbol : Nat) (h : tableLog < 5) :
    fseBuildDTable tableLog norm maxSymbol = none := by
  unfold fseBuildDTable
  simp [h]

theorem fseBuildDTable_none_of_high_log (tableLog : Nat) (norm : List Int)
    (maxSymbol : Nat) (h : 9 < tableLog) :
    fseBuildDTable tableLog norm maxSymbol = none := by
  unfold fseBuildDTable
  simp [h]

theorem fseBuildDTable_none_of_big_symbol (tableLog : Nat) (norm : List Int)
    (maxSymbol : Nat) (h : 256 ≤ maxSymbol) :
    fseBuildDTable tableLog norm maxSymbol = none := by
  unfold fseBuildDTable
  by_cases hl : tableLog < 5 || tableLog > 9
  · simp [hl]
  · simp [hl, h]

end Exr.ZstdFse
