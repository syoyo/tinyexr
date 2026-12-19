/-
  TinyEXR - Zstandard Huffman direct-weight tree-description differential
  checker (nanozstd C oracle vs Lean model).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.ZstdHuff

open Exr Exr.ZstdHuff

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

def parseNatList : List String → Option (List Nat)
  | [] => some []
  | s :: rest => do
      let v ← natOf s
      let tl ← parseNatList rest
      pure (v :: tl)

def checkT (hex consS mbS : String) (entStrs : List String) : Bool :=
  match parseBytes hex, natOf consS, natOf mbS, parseNatList entStrs with
  | some b, some cons, some mb, some ents =>
      match parseHufTree b with
      | some tr =>
          tr.consumed == cons && tr.maxBits == mb && tr.table.length == ents.length &&
            tr.table == ents
      | none => false
  | _, _, _, _ => false

def checkX (hex : String) : Bool :=
  match parseBytes hex with
  | none => false
  | some b =>
      match parseHufTree b with
      | none => true
      | some _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "T" :: hex :: consS :: mbS :: ents => checkT hex consS mbS ents
  | "X" :: hex :: [] => checkX hex
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/zstd_huff_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 160}"
  IO.println s!"{ls.length} Zstd Huffman tree vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "Zstd Huffman tree differential mismatch")
