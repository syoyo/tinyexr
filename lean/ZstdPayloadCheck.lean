/-
  TinyEXR - Zstandard payload-internal differential checker (C vs Lean).
  Reads records produced by test/v3/zstd_payload_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.ZstdPayload

open Exr Exr.ZstdPayload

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
  else
    (parseHexList s.toList).map (fun l => ByteArray.mk (Array.mk l))

def natOf (s : String) : Option Nat := s.toNat?

def checkH (hex okS hsizeS winS hasS csS dictS chkS : String) : Bool :=
  match parseBytes hex, natOf okS, natOf hsizeS, natOf winS,
        natOf hasS, natOf csS, natOf dictS, natOf chkS with
  | some b, some ok, some hsize, some win, some has, some cs,
      some dict, some chk =>
      match parseFrameHeader b with
      | none => ok == 0
      | some hf =>
          ok == 1 &&
          hf.headerSize == hsize &&
          hf.windowSize == win &&
          hf.dictId == dict &&
          hf.checksum == (chk == 1) &&
          (match hf.contentSize with
           | some c => has == 1 && c == cs
           | none => has == 0)
  | _, _, _, _, _, _, _, _ => false

def checkB (frameHex payloadHex : String) : Bool :=
  match parseBytes frameHex, parseBytes payloadHex with
  | some frame, some payload =>
      match decodeRawRleFrame frame with
      | none => false
      | some out => out.data.toList == payload.data.toList
  | _, _ => false

def checkE (frameHex : String) : Bool :=
  match parseBytes frameHex with
  | none => false
  | some frame =>
      match decodeRawRleFrame frame with
      | none => true
      | some _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "H" :: hex :: okS :: hsizeS :: winS :: hasS :: csS :: dictS :: chkS :: [] =>
      checkH hex okS hsizeS winS hasS csS dictS chkS
  | "B" :: frameHex :: payloadHex :: [] => checkB frameHex payloadHex
  | "E" :: frameHex :: [] => checkE frameHex
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/zstd_payload_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 160}"
  IO.println s!"{ls.length} zstd payload vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "zstd payload differential mismatch")
