/-
  TinyEXR - verified JPEG XL ANS distribution header parsing and ANS symbol
  decoding.

  Mirrors `ans_read_u8`, `ans_read_prefix`, `ans_parse` and
  `nj_ans_read_symbol` in `deps/nanojpxl/src/nanojpxl_entropy.c` /
  `nanojpxl_internal.h`.  LZ77/cluster parsing and modular/MA headers remain
  separate payload-internal boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlEntropy

namespace Exr.JxlAns

open Exr Exr.JxlBits

private def u8 (x : Nat) : Nat := x % 256
private def u16 (x : Nat) : Nat := x % 65536
private def sub16 (a b : Nat) : Nat := (a + 65536 - (b % 65536)) % 65536

/-- ANS bucket entry (`nj_ans_bucket`). -/
structure AnsBucket where
  aliasSymbol : Nat
  aliasCutoff : Nat
  dist : Nat
  aliasOffset : Nat
  aliasDistXor : Nat
  deriving Repr, DecidableEq

/-- ANS histogram (`nj_ans_hist`) for a parsed distribution. -/
structure AnsHist where
  buckets : List AnsBucket
  nbuckets : Nat
  logBucketSize : Nat
  bucketMask : Nat
  deriving Repr, DecidableEq

/-- `ans_read_u8`: zero or `(1 << n) + v` with a 3-bit `n`. -/
def ansReadU8 (b : Bytes) (pos : Nat) : Option (Nat × Nat) :=
  match readBits b pos 1 with
  | none => none
  | some (flag, p1) =>
      if flag == 0 then some (0, p1)
      else
        match readBits b p1 3 with
        | none => none
        | some (n, p2) =>
            match readBits b p2 n with
            | none => none
            | some (v, p3) => some ((1 <<< n) + v, p3)

private def ansPrefixCase1 (b : Bytes) (pos : Nat) :
    Option (Nat × Nat) :=
  let vals := [4, 0, 11, 13]
  let rec go : Nat → Nat → Nat → Option (Nat × Nat)
    | 0, _, p => some (12, p)
    | fuel + 1, i, p =>
        match readBits b p 1 with
        | none => none
        | some (bit, p1) =>
            if bit == 1 then
              some (vals.getD i 0, p1)
            else go fuel (i + 1) p1
  go 4 0 pos

/-- `ans_read_prefix`: the small prefix-code distance distribution map. -/
def ansReadPrefix (b : Bytes) (pos : Nat) : Option (Nat × Nat) :=
  match readBits b pos 3 with
  | none => none
  | some (sel, p1) =>
      match sel with
      | 0 => some (10, p1)
      | 1 => ansPrefixCase1 b p1
      | 2 => some (7, p1)
      | 3 =>
          match readBits b p1 1 with
          | none => none
          | some (bit, p2) => some (if bit == 1 then 1 else 3, p2)
      | 4 => some (6, p1)
      | 5 => some (8, p1)
      | 6 => some (9, p1)
      | _ =>
          match readBits b p1 1 with
          | none => none
          | some (bit, p2) => some (if bit == 1 then 2 else 5, p2)

/-- Parse an ANS distribution into alias buckets (`ans_parse`). -/
def ansParse (b : Bytes) (pos0 logAlpha : Nat) : Option (AnsHist × Nat) := Id.run do
  if logAlpha > 8 then return none
  let tableSize := 1 <<< logAlpha
  let logBucket := 12 - logAlpha
  let bucketSize := 1 <<< logBucket
  let bucketMask := bucketSize - 1
  let mut dist := Array.replicate tableSize 0
  let mut alphabetSize := 0
  let mut pos := pos0
  let (f1, p1) ← match readBits b pos 1 with
    | none => return none
    | some v => v
  pos := p1
  if f1 != 0 then
    let (f2, p2) ← match readBits b pos 1 with
      | none => return none
      | some v => v
    pos := p2
    if f2 != 0 then
      -- two-symbol distribution with a 12-bit probability
      let (v0, q1) ← match ansReadU8 b pos with
        | none => return none
        | some v => v
      pos := q1
      let (v1, q2) ← match ansReadU8 b pos with
        | none => return none
        | some v => v
      pos := q2
      if v0 == v1 then return none
      alphabetSize := (if v0 > v1 then v0 else v1) + 1
      if alphabetSize > tableSize then return none
      let (prob, q3) ← match readBits b pos 12 with
        | none => return none
        | some v => v
      pos := q3
      dist := dist.set! v0 (u16 prob)
      dist := dist.set! v1 (u16 (4096 - prob))
    else
      -- single-symbol full-probability distribution
      let (val, q1) ← match ansReadU8 b pos with
        | none => return none
        | some v => v
      pos := q1
      alphabetSize := val + 1
      if alphabetSize > tableSize then return none
      dist := dist.set! val 4096
  else
    let (f3, p3) ← match readBits b pos 1 with
      | none => return none
      | some v => v
    pos := p3
    if f3 != 0 then
      -- flat distribution
      let (val, q1) ← match ansReadU8 b pos with
        | none => return none
        | some v => v
      pos := q1
      alphabetSize := val + 1
      if alphabetSize > tableSize then return none
      let base := 4096 / alphabetSize
      let leftover := 4096 % alphabetSize
      for i in [0:alphabetSize] do
        dist := dist.set! i (u16 (base + (if i < leftover then 1 else 0)))
    else
      -- complex prefix-coded distribution
      let mut len := 0
      let mut cont := true
      while len < 3 && cont do
        let (bit, q) ← match readBits b pos 1 with
          | none => return none
          | some v => v
        pos := q
        if bit == 1 then len := len + 1 else cont := false
      let (shiftBits, q) ← match readBits b pos len with
        | none => return none
        | some v => v
      pos := q
      let shift := shiftBits + (1 <<< len) - 1
      if shift > 13 then return none
      let (alphaVal, q) ← match ansReadU8 b pos with
        | none => return none
        | some v => v
      pos := q
      alphabetSize := alphaVal + 3
      if alphabetSize > tableSize then return none
      let mut repStart := Array.replicate 64 0
      let mut repEnd := Array.replicate 64 0
      let mut nrep := 0
      let mut omitLog := 0
      let mut omitPos : Option Nat := none
      let mut idx := 0
      while idx < alphabetSize do
        let (v, q) ← match ansReadPrefix b pos with
          | none => return none
          | some v => v
        pos := q
        if v == 13 then
          let (rcVal, q2) ← match ansReadU8 b pos with
            | none => return none
            | some r => r
          pos := q2
          let repeatCount := rcVal + 4
          if idx + repeatCount > alphabetSize then return none
          if nrep == 64 then return none
          repStart := repStart.set! nrep idx
          repEnd := repEnd.set! nrep (idx + repeatCount)
          nrep := nrep + 1
          idx := idx + repeatCount
        else
          dist := dist.set! idx v
          if omitPos.isNone || v > omitLog then
            omitLog := v
            omitPos := some idx
          idx := idx + 1
      let op ← match omitPos with
        | none => return none
        | some x => x
      if op + 1 < tableSize && dist.getD (op + 1) 0 == 13 then
        return none
      let mut acc := 0
      let mut prevDist := 0
      let mut repIdx := 0
      let mut i := 0
      let mut overflowed := false
      while i < tableSize && !overflowed do
        let mut code := dist.getD i 0
        let mut skip := false
        if repIdx < nrep && repStart.getD repIdx 0 <= i then
          if repEnd.getD repIdx 0 == i then
            repIdx := repIdx + 1
          else
            dist := dist.set! i prevDist
            acc := acc + prevDist
            if acc > 4096 then overflowed := true
            skip := true
        if !skip then
          if code == 0 then
            prevDist := 0
          else if i == op then
            prevDist := 0
          else
            if code > 1 then
              let zeros := code - 1
              let half := (12 - zeros) / 2
              let bc0 := if shift >= half then shift - half else 0
              let bc := if bc0 > zeros then zeros else bc0
              let (bits, q) ← match readBits b pos bc with
                | none => return none
                | some v => v
              pos := q
              code := u16 ((1 <<< zeros) + (bits <<< (zeros - bc)))
              dist := dist.set! i code
            prevDist := code
            acc := acc + code
            if acc > 4096 then overflowed := true
        i := i + 1
      if overflowed || acc > 4096 then return none
      dist := dist.set! op (4096 - acc)
  -- build alias buckets
  let mut singleSym : Option Nat := none
  for i in [0:tableSize] do
    if singleSym.isNone && dist.getD i 0 == 4096 then
      singleSym := some i
  let mut buckets := Array.replicate tableSize
    ({ aliasSymbol := 0, aliasCutoff := 0, dist := 0, aliasOffset := 0,
       aliasDistXor := 0 } : AnsBucket)
  match singleSym with
  | some sym =>
      for i in [0:tableSize] do
        let d := dist.getD i 0
        buckets := buckets.set! i
          { aliasSymbol := u8 sym, aliasCutoff := 0, dist := u16 d,
            aliasOffset := u16 (bucketSize * i),
            aliasDistXor := u16 (d ^^^ 4096) }
  | none =>
      let mut cutoff := Array.replicate tableSize 0
      let mut aliasSym := Array.replicate tableSize 0
      let mut aliasOff := Array.replicate tableSize 0
      let mut underfull := Array.replicate 256 0
      let mut overfull := Array.replicate 256 0
      let mut nunder := 0
      let mut nover := 0
      for i in [0:tableSize] do
        let d := dist.getD i 0
        cutoff := cutoff.set! i d
        aliasSym := aliasSym.set! i (if i < alphabetSize then i else 0)
        if d < bucketSize then
          if nunder < 256 then underfull := underfull.set! nunder i
          nunder := nunder + 1
        else if d > bucketSize then
          if nover < 256 then overfull := overfull.set! nover i
          nover := nover + 1
      while nover > 0 && nunder > 0 do
        nover := nover - 1
        nunder := nunder - 1
        let o := overfull.getD nover 0
        let u := underfull.getD nunder 0
        let byv := bucketSize - cutoff.getD u 0
        cutoff := cutoff.set! o (u16 (cutoff.getD o 0 - byv))
        aliasSym := aliasSym.set! u o
        aliasOff := aliasOff.set! u (cutoff.getD o 0)
        if cutoff.getD o 0 < bucketSize then
          if nunder < 256 then underfull := underfull.set! nunder o
          nunder := nunder + 1
        else if cutoff.getD o 0 > bucketSize then
          if nover < 256 then overfull := overfull.set! nover o
          nover := nover + 1
      for i in [0:tableSize] do
        let d := dist.getD i 0
        let c := cutoff.getD i 0
        if c == bucketSize then
          buckets := buckets.set! i
            { aliasSymbol := u8 i, aliasCutoff := 0, dist := u16 d,
              aliasOffset := 0, aliasDistXor := 0 }
        else
          let as := aliasSym.getD i 0
          let aoff := sub16 (aliasOff.getD i 0) c
          let axor := d ^^^ dist.getD as 0
          buckets := buckets.set! i
            { aliasSymbol := u8 as, aliasCutoff := u8 c, dist := u16 d,
              aliasOffset := u16 aoff, aliasDistXor := u16 axor }
  return some ({ buckets := buckets.toList, nbuckets := tableSize,
                 logBucketSize := logBucket, bucketMask := bucketMask }, pos)

/-- Decode one ANS symbol (`nj_ans_read_symbol`), returning
    `(symbol, newState, nextBitPos)`. -/
def ansReadSymbol (h : AnsHist) (b : Bytes) (pos state : Nat) :
    Option (Nat × Nat × Nat) :=
  let idx := state % 4096
  let i := idx / 2 ^ h.logBucketSize
  let bucketPos := idx % (h.bucketMask + 1)
  let bucket := h.buckets.getD i
    { aliasSymbol := 0, aliasCutoff := 0, dist := 0, aliasOffset := 0,
      aliasDistXor := 0 }
  let mapToAlias := bucketPos >= bucket.aliasCutoff
  let symbol := if mapToAlias then bucket.aliasSymbol else i
  let offset := (if mapToAlias then bucket.aliasOffset else 0) + bucketPos
  let dist := if mapToAlias then bucket.dist ^^^ bucket.aliasDistXor
              else bucket.dist
  let nextState := ((state / 4096) * dist + offset) % 2 ^ 32
  if nextState < 65536 then
    if pos + 16 ≤ 8 * b.size then
      let bits := peekBits b pos 16
      some (symbol, (nextState * 65536 + bits) % 2 ^ 32, pos + 16)
    else none
  else some (symbol, nextState, pos)

theorem ansReadU8_zero (b : Bytes) (pos : Nat)
    (h : readBits b pos 1 = some (0, pos + 1)) :
    ansReadU8 b pos = some (0, pos + 1) := by
  unfold ansReadU8
  rw [h]
  simp

theorem ansReadPrefix_sel0 (b : Bytes) (pos : Nat) (p1 : Nat)
    (h : readBits b pos 3 = some (0, p1)) :
    ansReadPrefix b pos = some (10, p1) := by
  simp [ansReadPrefix, h]

theorem ansReadPrefix_sel2 (b : Bytes) (pos : Nat) (p1 : Nat)
    (h : readBits b pos 3 = some (2, p1)) :
    ansReadPrefix b pos = some (7, p1) := by
  simp [ansReadPrefix, h]

theorem ansReadPrefix_sel4 (b : Bytes) (pos : Nat) (p1 : Nat)
    (h : readBits b pos 3 = some (4, p1)) :
    ansReadPrefix b pos = some (6, p1) := by
  simp [ansReadPrefix, h]

end Exr.JxlAns
