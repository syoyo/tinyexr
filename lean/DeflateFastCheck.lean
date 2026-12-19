/-
  TinyEXR - DEFLATE fast-table / fast-loop differential checker.

  T lines compare the C decode table's normalized effective lookup over all
  32768 15-bit prefixes (hash and valid/invalid counts) with the semantic
  `fastSymbol`/`tokenOf` model. S lines decode complete zlib streams through
  the fast-loop model (`fastRun` + exact handoff tail) and compare bytes with
  the in-tree C decoder's output.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.DeflateFast
import Exr.DeflateFastBits

open Exr
open Exr.DeflateFast

namespace DeflateFastCheck

def fields (s : String) : List String := (s.splitOn " ").filter (· != "")

def digitVal (c : Char) : Option Nat :=
  if '0' ≤ c && c ≤ '9' then some (c.toNat - '0'.toNat)
  else if 'a' ≤ c && c ≤ 'f' then some (c.toNat - 'a'.toNat + 10)
  else if 'A' ≤ c && c ≤ 'F' then some (c.toNat - 'A'.toNat + 10)
  else none

def parseBase (base : Nat) (s : String) : Option Nat :=
  s.toList.foldlM (fun acc c => do
    let d ← digitVal c
    if d < base then pure (acc * base + d) else none) 0

def parseDec (s : String) : Option Nat := parseBase 10 s
def parseHex (s : String) : Option Nat := parseBase 16 s

def parseBytes (s : String) : Option (List UInt8) := do
  let cs := s.toList
  if cs.length % 2 != 0 then none else
  (List.range (cs.length / 2)).mapM fun i => do
    let a ← digitVal (cs.getD (2*i) ' ')
    let b ← digitVal (cs.getD (2*i+1) ' ')
    if a < 16 && b < 16 then pure (UInt8.ofNat (a*16+b)) else none

def semanticSymbol (lens : List Nat) (idx : Nat) : Option (Nat × Nat) :=
  (List.range lens.length).findSome? fun sym =>
    let l := lens.getD sym 0
    if 0 < l ∧ l ≤ 15 then
      if revBits l (idx % 2^l) == huffCode lens sym then some (sym, l) else none
    else none

def tokFields : Token → Nat × Nat × Nat
  | .literal v => (1, v, 0)
  | .eob => (2, 0, 0)
  | .length base ex => (3, base, ex)
  | .distance base ex => (4, base, ex)
  | .precode sym => (5, sym, 0)
  | .invalid => (0, 0, 0)

def normEntry (lens : List Nat) (kind : TableKind) (idx : Nat) : Nat :=
  match semanticSymbol lens idx with
  | none => 0
  | some (sym, l) =>
      match tokenOf kind sym with
      | .invalid => 0
      | tok =>
          let (tag, val, ex) := tokFields tok
          ex % 32 + (l % 16) * 32 + tag * 512 + val * 8192

def countLoop (lens : List Nat) (kind : TableKind) :
    Nat → Nat → Nat → Nat → Nat × Nat
  | 0, _, h, valid => (h, valid)
  | n + 1, idx, h, valid =>
      let w := normEntry lens kind idx
      let h' := ((h ^^^ w) * 16777619) % 4294967296
      countLoop lens kind n (idx + 1) h' (valid + if w == 0 then 0 else 1)

def tableHash (lens : List Nat) (kind : TableKind) : Nat × Nat × Nat :=
  let (h, valid) := countLoop lens kind 32768 0 2166136261 0
  (h, valid, 32768 - valid)

def decodeFastBlock (litLens distLens : List Nat) (r : BitR) (o : List UInt8) :
    Option (List UInt8 × BitR) :=
  match fastRun litLens distLens 1000000 r o with
  | .done out rr => some (out, rr)
  | .handoff out rr => decodeSyms litLens distLens (r.data.length * 8 + 16) rr out
  | .failed => none

def inflateFastAux : Nat → BitR → List UInt8 → Option (List UInt8)
  | 0, _, _ => none
  | n + 1, r, o => do
      let (final, r1) ← readBit r
      let (btype, r2) ← readBitsLE r1 2
      let (out, r') ←
        if btype == 1 then decodeFastBlock fixedLitLen fixedDistLen r2 o
        else if btype == 2 then do
          let (lit, dist, r3) ← readDynamicTables r2
          decodeFastBlock lit dist r3 o
        else none
      if final == 1 then some out else inflateFastAux n r' out

def decodeZlibFast (data : List UInt8) : Option (List UInt8) :=
  if data.length < 6 then none else
  let hdr := (data.getD 0 0, data.getD 1 0)
  if !Zip.zlibHeaderValid hdr then none else
  let payload := (data.drop 2).take (data.length - 6)
  let trailer := data.drop (data.length - 4)
  match inflateFastAux (payload.length + 1) ⟨payload, 0, 0⟩ [] with
  | none => none
  | some out =>
      let want : Nat := ((trailer.getD 0 0).toNat <<< 24) |||
        ((trailer.getD 1 0).toNat <<< 16) |||
        ((trailer.getD 2 0).toNat <<< 8) ||| (trailer.getD 3 0).toNat
      if Zip.adler32 out == UInt32.ofNat want then some out else none

def checkBufInv (data : List UInt8) (off w bits cnt pos : Nat) : Bool :=
  off + cnt == pos * 8 && cnt < 64 && w ≤ 64 && cnt ≤ w &&
    bits == readValueFrom data off w

def checkBufLine (fs : List String) : Option Bool := do
  let data ← parseBytes (fs.getD 0 "")
  let off ← parseDec (fs.getD 1 "")
  let w ← parseDec (fs.getD 2 "")
  let bits ← parseHex (fs.getD 3 "")
  let cnt ← parseDec (fs.getD 4 "")
  let pos ← parseDec (fs.getD 5 "")
  let op ← parseDec (fs.getD 6 "")
  let arg ← parseDec (fs.getD 7 "")
  let nbits ← parseHex (fs.getD 8 "")
  let ncnt ← parseDec (fs.getD 9 "")
  let npos ← parseDec (fs.getD 10 "")
  let nw ← parseDec (fs.getD 11 "")
  let buf : FastBuf := ⟨bits, cnt, pos⟩
  if !checkBufInv data off w bits cnt pos then pure false else
  if op == 0 then
    if !(pos + 8 ≤ data.length) then pure false else
    let next := bufRefill data buf
    let ok := next.bits == nbits && next.cnt == ncnt && next.pos == npos &&
      nw == 64 && checkBufInv data off 64 next.bits next.cnt next.pos
    pure ok
  else if op == 1 then
    let k := arg &&& 63
    if !(k ≤ cnt) then pure false else
    let next := bufConsume buf arg
    let noff := off + k
    let ok := next.bits == nbits && next.cnt == ncnt && next.pos == npos &&
      nw == w - k && checkBufInv data noff (w - k) next.bits next.cnt next.pos
    pure ok
  else pure false

def checkLine (line : String) : Option Bool := do
  match fields line with
  | "T" :: kindS :: nS :: rest =>
      let kindN ← parseDec kindS
      let n ← parseDec nS
      if rest.length != n + 3 then none else
      let kind : TableKind ←
        if kindN == 0 then some .precode
        else if kindN == 1 then some .litlen
        else if kindN == 2 then some .dist
        else none
      let lens ← (rest.take n).mapM parseDec
      let hashV ← parseHex (rest.getD n "")
      let validV ← parseDec (rest.getD (n+1) "")
      let invalidV ← parseDec (rest.getD (n+2) "")
      let (h, v, iv) := tableHash lens kind
      pure (h == hashV && v == validV && iv == invalidV)
  | "S" :: streamS :: rawS :: [] =>
      let stream ← parseBytes streamS
      let raw ← parseBytes rawS
      match decodeZlibFast stream with
      | some out => pure (out == raw)
      | none => pure false
  | "R" :: streamS :: [] =>
      let stream ← parseBytes streamS
      pure (decodeZlibFast stream).isNone
  | "B" :: rest =>
      if rest.length != 12 then none else checkBufLine rest
  | _ => none

end DeflateFastCheck

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/deflate_fast_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    match DeflateFastCheck.checkLine line with
    | some true => pure ()
    | some false =>
        bad := bad + 1
        if bad ≤ 5 then IO.println s!"deflate-fast mismatch line {idx}: {line.take 120}"
    | none =>
        bad := bad + 1
        if bad ≤ 5 then IO.println s!"deflate-fast malformed line {idx}"
  IO.println s!"{ls.length} DEFLATE fast vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "DEFLATE fast differential mismatch")
