/-
  TinyEXR - Zstandard FSE normalized-count / decoding-table differential
  checker (nanozstd C oracle vs Lean model).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.ZstdFse

open Exr Exr.ZstdFse

def fields (s : String) : List String :=
  (s.splitOn " ").filter (· != "")

def hexDigit (c : Char) : Option Nat :=
  if '0' ≤ c && c ≤ '9' then some (c.toNat - '0'.toNat)
  else if 'a' ≤ c && c ≤ 'f' then some (c.toNat - 'a'.toNat + 10)
  else if 'A' ≤ c && c ≤ 'F' then some (c.toNat - 'A'.toNat + 10)
  else none

def parseHexList : List Char → Option (List UInt8)
  | [] => some []
  | a :: b :: rest => do
      let x ← hexDigit a
      let y ← hexDigit b
      let tl ← parseHexList rest
      pure ((x * 16 + y).toUInt8 :: tl)
  | _ => none

def parseBytes (s : String) : Option Bytes :=
  (parseHexList s.toList).map (fun l => ByteArray.mk (Array.mk l))

def natOf (s : String) : Option Nat := s.toNat?
def intOf (s : String) : Option Int := s.toInt?

def parseNatList : List String → Option (List Nat)
  | [] => some []
  | s :: rest => do
      let v ← natOf s
      let tl ← parseNatList rest
      pure (v :: tl)

def parseIntList : List String → Option (List Int)
  | [] => some []
  | s :: rest => do
      let v ← intOf s
      let tl ← parseIntList rest
      pure (v :: tl)

def checkN (hex : String) (pos0S maxInS maxLogS newPosS maxSymS tlS : String)
    (normStrs : List String) : Bool :=
  match parseBytes hex, natOf pos0S, natOf maxInS, natOf maxLogS,
        natOf newPosS, natOf maxSymS, natOf tlS, parseIntList normStrs with
  | some b, some pos0, some maxIn, some maxLog, some newPos, some maxSym,
      some tl, some norm =>
      match readNCount b pos0 maxIn maxLog with
      | some r => r.pos == newPos && r.maxSymbol == maxSym &&
          r.tableLog == tl && r.norm == norm
      | none => false
  | _, _, _, _, _, _, _, _ => false

def checkX (hex : String) (pos0S maxInS maxLogS : String) : Bool :=
  match parseBytes hex, natOf pos0S, natOf maxInS, natOf maxLogS with
  | some b, some pos0, some maxIn, some maxLog =>
      readNCount b pos0 maxIn maxLog == none
  | _, _, _, _ => false

def encodeEntry (e : FseEntry) : Nat :=
  e.symbol + 256 * e.nbBits + 65536 * e.newState

def decodeEntry (n : Nat) : FseEntry :=
  { symbol := n % 256, nbBits := (n / 256) % 256, newState := n / 65536 }

def checkTable (expectSome : Bool) (tlS msS : String) (rest : List String) : Bool :=
  match natOf tlS, natOf msS with
  | some tl, some ms =>
      let normStrs := rest.take (ms + 1)
      let tableStrs := rest.drop (ms + 1)
      if normStrs.length != ms + 1 then false else
      match parseIntList normStrs, parseNatList tableStrs with
      | some norm, some entries =>
          match fseBuildDTable tl norm ms with
          | some table =>
              expectSome && table.length == (1 <<< tl) &&
                table.map encodeEntry == entries
          | none => !expectSome
      | _, _ => false
  | _, _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "N" :: hex :: pos0 :: maxIn :: maxLog :: newPos :: maxSym :: tl :: norms =>
      checkN hex pos0 maxIn maxLog newPos maxSym tl norms
  | "X" :: hex :: pos0 :: maxIn :: maxLog :: [] =>
      checkX hex pos0 maxIn maxLog
  | "F" :: tl :: ms :: rest => checkTable true tl ms rest
  | "G" :: tl :: ms :: rest => checkTable false tl ms rest
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/zstd_fse_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 160}"
  IO.println s!"{ls.length} Zstd FSE vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "Zstd FSE differential mismatch")
