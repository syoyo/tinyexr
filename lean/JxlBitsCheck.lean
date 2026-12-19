/-
  TinyEXR - JPEG XL bit reader/U32/U64/size-header differential checker
  (nanojpxl C oracle vs Lean model).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlBits

open Exr Exr.JxlBits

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

def checkU (hex : String)
    (c0 n0 c1 n1 c2 n2 c3 n3 val bits : String) : Bool :=
  match parseBytes hex, natOf c0, natOf n0, natOf c1, natOf n1,
        natOf c2, natOf n2, natOf c3, natOf n3, natOf val, natOf bits with
  | some b, some c0, some n0, some c1, some n1, some c2, some n2,
      some c3, some n3, some v, some nb =>
      match readU32 b 0 c0 n0 c1 n1 c2 n2 c3 n3 with
      | some (rv, rp) => rv == v && rp == nb
      | none => false
  | _, _, _, _, _, _, _, _, _, _, _ => false

def checkW (hex val bits : String) : Bool :=
  match parseBytes hex, natOf val, natOf bits with
  | some b, some v, some nb =>
      match readU64 b 0 with
      | some (rv, rp) => rv == v && rp == nb
      | none => false
  | _, _, _ => false

def checkS (hex w h bits : String) : Bool :=
  match parseBytes hex, natOf w, natOf h, natOf bits with
  | some b, some w, some h, some nb =>
      match readSizeHeader b 0 with
      | some sh => sh.width == w && sh.height == h && sh.next == nb
      | none => false
  | _, _, _, _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "U" :: hex :: c0 :: n0 :: c1 :: n1 :: c2 :: n2 :: c3 :: n3 :: val :: bits :: [] =>
      checkU hex c0 n0 c1 n1 c2 n2 c3 n3 val bits
  | "W" :: hex :: val :: bits :: [] => checkW hex val bits
  | "S" :: hex :: w :: h :: bits :: [] => checkS hex w h bits
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_bits_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 160}"
  IO.println s!"{ls.length} JPEG XL bit/header vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "JPEG XL bit/header differential mismatch")
