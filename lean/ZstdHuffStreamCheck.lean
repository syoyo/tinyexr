/-
  TinyEXR - Zstandard Huffman single-stream literal decoder differential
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
  if s == "-" then some ByteArray.empty
  else (parseHexList s.toList).map (fun l => ByteArray.mk (Array.mk l))

def natOf (s : String) : Option Nat := s.toNat?

def bytesToList (b : Bytes) : List UInt8 :=
  (List.range b.size).map fun i =>
    if h : i < b.size then b[i]'h else 0

def checkS (dhex shex countS remS outHex : String) : Bool :=
  match parseBytes dhex, parseBytes shex, natOf countS, natOf remS,
        parseBytes outHex with
  | some db, some sb, some count, some rem, some outb =>
      let expected := (bytesToList outb).map UInt8.toNat
      match parseHufTree db with
      | none => false
      | some tree =>
          match decodeHufStream tree sb count with
          | some (syms, rem') =>
              syms.length == count && syms == expected && rem' == rem
          | none => false
  | _, _, _, _, _ => false

def checkE (dhex shex countS : String) : Bool :=
  match parseBytes dhex, parseBytes shex, natOf countS with
  | some db, some sb, some count =>
      match parseHufTree db with
      | none => false
      | some tree =>
          match decodeHufStream tree sb count with
          | none => true
          | some _ => false
  | _, _, _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "S" :: dhex :: shex :: countS :: remS :: outHex :: [] =>
      checkS dhex shex countS remS outHex
  | "E" :: dhex :: shex :: countS :: [] =>
      checkE dhex shex countS
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/zstd_huf_stream_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 160}"
  IO.println s!"{ls.length} Zstd Huffman stream vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "Zstd Huffman stream differential mismatch")
