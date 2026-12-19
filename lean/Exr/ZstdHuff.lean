/-
  TinyEXR - verified Zstandard Huffman tree description (direct 4-bit weights)
  and canonical Huffman decode table builder.

  Mirrors the direct-weight branch of `nz_huf_read_tree` and `nz_huf_build` in
  `deps/nanozstd/src/nanozstd_decode.c`.  FSE-compressed weight descriptions
  and Huffman bitstream decoding remain separate payload-internal boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.Bytes
import Exr.ZstdFse

namespace Exr.ZstdHuff

open Exr Exr.ZstdFse Exr.JxlBits

/-- Canonical Huffman decode table built from a direct-weight descriptor. -/
structure HufTree where
  consumed : Nat
  maxBits : Nat
  table : List Nat
  deriving Repr, DecidableEq

/-- Read `bytes` descriptor bytes as paired 4-bit weights (high nibble first),
    keeping the first `oSize` weights. -/
def readDirectWeights (b : Bytes) (bytes : Nat) : Nat → Nat → List Nat → Option (List Nat)
  | 0, _, acc => some acc
  | fuel + 1, k, acc =>
      match getU8 b (1 + k) with
      | none => none
      | some byte =>
          readDirectWeights b bytes fuel (k + 1)
            (acc ++ [byte.toNat / 16, byte.toNat % 16])

/-- Build the canonical Huffman table (`nz_huf_build`).  Entries are
    `symbol + 256 * codeLength` in canonical table-index order. -/
def hufBuild (weights : List Nat) : Option (Nat × List Nat) :=
  let nb := weights.length
  if nb > 255 then none
  else if weights.any (fun w => w > 11) then none
  else
    let weightTotal := (weights.map fun w =>
      if w == 0 then 0 else 1 <<< (w - 1)).foldl (· + ·) 0
    if weightTotal == 0 then none
    else
      let tableLog := Nat.log2 weightTotal + 1
      if tableLog > 11 then none
      else
        let total := 1 <<< tableLog
        let rest := total - weightTotal
        if rest == 0 || rest != (1 <<< Nat.log2 rest) then none
        else
          let lastWeight := Nat.log2 rest + 1
          let countAt := fun i => weights.count i + (if i == lastWeight then 1 else 0)
          if countAt 1 < 2 || countAt 1 % 2 != 0 then none
          else if (List.range 11 |>.any fun j =>
              let i := j + tableLog + 1
              i ≤ 11 && countAt i != 0) then none
          else
            let buckets : List (Nat × List Nat) :=
              (List.range tableLog).map fun j =>
                let i := j + 1
                let syms := (List.range nb).filter fun n =>
                  weights.getD n 0 == i
                let syms := if i == lastWeight then syms ++ [nb] else syms
                (i, syms)
            let tableTotal := (buckets.map fun (i, syms) =>
              syms.length * (1 <<< (i - 1))).foldl (· + ·) 0
            if tableTotal != total then none
            else
              let table := (buckets.flatMap fun (i, syms) =>
                let len := 1 <<< (i - 1)
                let bits := (tableLog + 1 - i) <<< 8
                syms.flatMap fun sym => List.replicate len (sym + bits))
              some (tableLog, table)

/-- Parse a direct-weight Huffman tree description (first byte `128..255`) and
    build its canonical table.  Returns `none` for FSE-compressed descriptors
    (first byte `< 128`), truncation, or invalid weight sets. -/
def parseHufTreeDirect (b : Bytes) : Option HufTree :=
  match getU8 b 0 with
  | none => none
  | some b0 =>
      if b0.toNat < 128 then none
      else
        let oSize := b0.toNat - 127
        let bytes := (oSize + 1) / 2
        if 1 + bytes > b.size then none
        else
          match readDirectWeights b bytes bytes 0 [] with
          | none => none
          | some allWeights =>
              let weights := allWeights.take oSize
              if weights.length != oSize then none
              else
                match hufBuild weights with
                | none => none
                | some (maxBits, table) =>
                    some { consumed := 1 + bytes, maxBits, table }

private def listGet? {α : Type} (xs : List α) (i : Nat) : Option α :=
  if h : i < xs.length then some (xs[i]) else none

/-- Reverse bitstream start: find the highest set end-marker bit in the last
    byte (`nz_rbits_start`). -/
def rbitsStart (stream : Bytes) : Option Nat :=
  if stream.size == 0 then none
  else
    match getU8 stream (stream.size - 1) with
    | none => none
    | some last =>
        if last.toNat == 0 then none
        else some (8 * (stream.size - 1) + Nat.log2 last.toNat)

/-- Peek `n` bits from a reverse bitstream (`nz_rbits_peek`). -/
def rbitsPeek (b : Bytes) (remaining n : Nat) : Nat :=
  if n == 0 then 0
  else if remaining ≥ n then peekBits b (remaining - n) n
  else (peekBits b 0 remaining) <<< (n - remaining)

/-- Consume `n` bits from a reverse bitstream, returning
    `(value, remaining, overflow)` (`nz_rbits_read`). -/
def rbitsRead (b : Bytes) (remaining n : Nat) : Nat × Nat × Bool :=
  let v := rbitsPeek b remaining n
  if n > remaining then (v, 0, true) else (v, remaining - n, false)

private def weightLoop (b : Bytes) (table : List FseEntry) (fuel : Nat)
    (out : List Nat) (s1 s2 remaining : Nat) : Option (List Nat) :=
  match fuel with
  | 0 => none
  | fuel + 1 =>
      match listGet? table s1, listGet? table s2 with
      | some e1, some e2 =>
          if out.length ≥ 255 then none
          else
            let out1 := out ++ [e1.symbol]
            let (v1, remA, ov1) := rbitsRead b remaining e1.nbBits
            let s1' := e1.newState + v1
            if ov1 then
              if out1.length ≥ 255 then none
              else some (out1 ++ [e2.symbol])
            else
              if out1.length ≥ 255 then none
              else
                let out2 := out1 ++ [e2.symbol]
                let (v2, remB, ov2) := rbitsRead b remA e2.nbBits
                let s2' := e2.newState + v2
                if ov2 then
                  match listGet? table s1' with
                  | none => none
                  | some e1' =>
                      if out2.length ≥ 255 then none
                      else some (out2 ++ [e1'.symbol])
                else weightLoop b table fuel out2 s1' s2' remB
      | _, _ => none

/-- Decode Huffman weights from the paired reverse FSE bitstreams
    (`nz_huf_read_tree` non-direct branch). -/
private def decodeHufWeights (table : List FseEntry) (tableSize : Nat)
    (stream : Bytes) (remaining : Nat) : Option (List Nat) :=
  let tl := Nat.log2 tableSize
  let (s1, rem1, ov1) := rbitsRead stream remaining tl
  let (s2, rem2, ov2) := rbitsRead stream rem1 tl
  if ov1 || ov2 || s1 ≥ tableSize || s2 ≥ tableSize then none
  else weightLoop stream table 300 [] s1 s2 rem2

/-- Parse an FSE-compressed Huffman weight description (first byte `< 128`)
    and build its canonical table. -/
def parseHufTreeFSE (b : Bytes) : Option HufTree :=
  match getU8 b 0 with
  | none => none
  | some b0 =>
      if b0.toNat ≥ 128 then none else
      let fseSize := b0.toNat
      if fseSize > b.size - 1 then none else
      let fse := b.extract 1 (1 + fseSize)
      match readNCount fse 0 255 6 with
      | none => none
      | some nc =>
          match fseBuildDTable nc.tableLog nc.norm nc.maxSymbol with
          | none => none
          | some table =>
              if nc.pos > fseSize then none
              else
                let stream := fse.extract nc.pos fseSize
                match rbitsStart stream with
                | none => none
                | some remaining =>
                    match decodeHufWeights table (1 <<< nc.tableLog)
                        stream remaining with
                    | none => none
                    | some weights =>
                        match hufBuild weights with
                        | none => none
                        | some (maxBits, tableOut) =>
                            some { consumed := 1 + fseSize, maxBits,
                                   table := tableOut }

/-- Full Huffman tree-description parser: direct nibble weights for first
    byte `128..255`, FSE-compressed weights for first byte `< 128`. -/
def parseHufTree (b : Bytes) : Option HufTree :=
  match getU8 b 0 with
  | none => none
  | some b0 =>
      if b0.toNat ≥ 128 then parseHufTreeDirect b else parseHufTreeFSE b

/-- Decode `count` literals from one reverse Huffman bitstream, mirroring
    `nz_huf_run`: look up `maxBits` peeked bits, reject zero code length, skip
    the entry's code length (failing on underflow), and return symbols in
    order with the remaining bit count. -/
def decodeHufStream (tree : HufTree) (stream : Bytes) (count : Nat) :
    Option (List Nat × Nat) :=
  let rec aux (remaining left : Nat) (acc : List Nat) :
      Option (List Nat × Nat) :=
    match left with
    | 0 => some (acc.reverse, remaining)
    | n + 1 =>
        let idx := rbitsPeek stream remaining tree.maxBits
        match listGet? tree.table idx with
        | none => none
        | some e =>
            let nb := e / 256
            let sy := e % 256
            if nb == 0 then none
            else if remaining < nb then none
            else aux (remaining - nb) n (sy :: acc)
  match rbitsStart stream with
  | none => none
  | some remaining => aux remaining count []

theorem decodeHufStream_none_of_empty (tree : HufTree) (count : Nat) :
    decodeHufStream tree ByteArray.empty count = none := by
  unfold decodeHufStream rbitsStart
  simp

theorem decodeHufStream_zero_count (tree : HufTree) (stream : Bytes) (rem : Nat)
    (hr : rbitsStart stream = some rem) :
    decodeHufStream tree stream 0 = some ([], rem) := by
  unfold decodeHufStream
  rw [hr]
  rfl

theorem parseHufTree_none_of_truncated_fse (b : Bytes) (b0 : UInt8)
    (hget : getU8 b 0 = some b0) (hlt : b0.toNat < 128)
    (hshort : b.size < 1 + b0.toNat) :
    parseHufTree b = none := by
  have hlt0 : 0 < b.size := getU8?_isSome_lt hget
  have hfse : parseHufTreeFSE b = none := by
    have hcond : b0.toNat > b.size - 1 := by omega
    simp [parseHufTreeFSE, hget, hcond]
  have hnotge : ¬ 128 ≤ b0.toNat := by omega
  simp [parseHufTree, hget, hnotge, hfse]

theorem parseHufTree_empty (b : Bytes) (h : b.size < 1) :
    parseHufTree b = none := by
  have hget : getU8 b 0 = none := by
    unfold getU8
    rw [getU8?_of_ge]
    omega
  simp [parseHufTree, hget]

theorem parseHufTreeDirect_empty (b : Bytes) (h : b.size < 1) :
    parseHufTreeDirect b = none := by
  have hget : getU8 b 0 = none := by
    unfold getU8
    rw [getU8?_of_ge]
    omega
  simp [parseHufTreeDirect, hget]

theorem parseHufTreeDirect_none_of_fse (b : Bytes) (b0 : UInt8)
    (hget : getU8 b 0 = some b0) (hlt : b0.toNat < 128) :
    parseHufTreeDirect b = none := by
  simp [parseHufTreeDirect, hget, hlt]

theorem parseHufTreeDirect_none_of_truncated (b : Bytes) (b0 : UInt8)
    (hget : getU8 b 0 = some b0) (hdirect : 128 ≤ b0.toNat)
    (hshort : b.size < 1 + ((b0.toNat - 127 + 1) / 2)) :
    parseHufTreeDirect b = none := by
  have hnotlt : ¬ b0.toNat < 128 := by omega
  simp [parseHufTreeDirect, hget, hnotlt, show 1 + ((b0.toNat - 127 + 1) / 2) > b.size by omega]

end Exr.ZstdHuff
