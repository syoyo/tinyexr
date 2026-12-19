/-
  TinyEXR - JPEG XL container codestream extraction differential checker
  (C nanojpxl oracle vs Lean model).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlCodestream

open Exr Exr.JxlCodestream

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

def checkC (inHex outHex : String) : Bool :=
  match parseBytes inHex, parseBytes outHex with
  | some input, some expected =>
      match extractCodestream input with
      | none => false
      | some out => out.data.toList == expected.data.toList
  | _, _ => false

def checkX (inHex : String) : Bool :=
  match parseBytes inHex with
  | none => false
  | some input =>
      match extractCodestream input with
      | none => true
      | some _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "C" :: inHex :: "1" :: outHex :: [] => checkC inHex outHex
  | "X" :: inHex :: [] => checkX inHex
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_container_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 160}"
  IO.println s!"{ls.length} JPEG XL container vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "JPEG XL container differential mismatch")
